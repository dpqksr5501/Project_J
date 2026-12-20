#include "Components/Project_JWeaponPresentationComponent.h"
#include "Components/Project_JCombatPresentationComponent.h"
#include "GameFramework/Pawn.h"
#include "Movement/Project_JMovementQueries.h"

#include "Animation/AnimMontage.h"
#include "Animation/AnimInstance.h"
#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/Project_JCharacterAnimProfile.h"
#include "Animation/Project_JHandContact.h"
#include "Animation/Project_JPresentationMeshResolver.h"
#include "Animation/Project_JBodyAnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JCombatStyleDefinition.h"
#include "Equipment/Project_JWeaponPresentationProfile.h"
#include "Equipment/Project_JWeaponPresentationActor.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Engine/SkeletalMeshSocket.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "GameFramework/Character.h"
#include "HAL/IConsoleManager.h"
#include "Project_JPlayerCharacter.h"
#include "Project_JBaseCharacter.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "System/Project_JPresentationBudgetSubsystem.h"
#include "System/Project_JVisualAssetSubsystem.h"



#include "Components/Project_JWeaponPresentationDiagnostics.h"

DEFINE_LOG_CATEGORY(LogProjectJWeaponPresentation);

namespace Project_J::WeaponPresentation
{
	// Resolve rigid authoring data without consulting the previous mount's world
	// scale/pose. Even StaticMesh GetSocketTransform(RTS_Component) takes a world
	// round trip, which is unsuitable for calibrating the next attachment.
	bool ResolveRigidGripInRoot(const USceneComponent* GripComponent, FName GripName,
		const USceneComponent* Root, FTransform& OutGrip, FName& OutReason)
	{
		OutGrip = FTransform::Identity;
		if (!Root) { OutReason = TEXT("MissingWeaponRoot"); return false; }
		if (!GripComponent) { OutReason = TEXT("MissingWeaponGrip"); return false; }
		if (GripComponent != Root && !GripComponent->IsAttachedTo(Root))
		{ OutReason = TEXT("GripOutsideWeaponRoot"); return false; }
		FTransform Grip;
		if (const auto* Skinned=Cast<USkeletalMeshComponent>(GripComponent))
		{
			const auto* Asset=Skinned->GetSkeletalMeshAsset();
			// Only a fixed root reference socket can define the mount. Never feed
			// animated ornament bones or last frame's solved/world grip back into IK.
			if (!Asset || !Project_J::Animation::ResolveFixedSkeletalGripInRoot(*Asset, GripName, Grip))
			{ OutReason=TEXT("SkeletalGripRequiresRootSocket"); return false; }
		}
		else
		{
			const auto* Mesh=Cast<UStaticMeshComponent>(GripComponent);
			const auto* Socket=Mesh ? Mesh->GetSocketByName(GripName) : nullptr;
			if (!Socket) { OutReason=TEXT("UnsupportedWeaponGripComponent"); return false; }
			Grip=FTransform(Socket->RelativeRotation,Socket->RelativeLocation,Socket->RelativeScale);
		}
		for (const USceneComponent* Child = GripComponent; Child != Root; Child = Child->GetAttachParent())
		{
			if (Child->GetAttachSocketName() != NAME_None) { OutReason = TEXT("SocketMountedWeaponChild"); return false; }
			if (!Project_J::Animation::IsPositiveUniformContactScale(Child->GetRelativeScale3D()))
			{ OutReason = TEXT("UnsupportedWeaponChildScale"); return false; }
			if (Child->IsUsingAbsoluteLocation() || Child->IsUsingAbsoluteRotation() || Child->IsUsingAbsoluteScale())
			{ OutReason = TEXT("AbsoluteWeaponChild"); return false; }
			Grip = Grip * Child->GetRelativeTransform();
		}
		OutGrip = Grip;
		return true;
	}

	static TAutoConsoleVariable<int32> CVarBudgetRemote(TEXT("ProjectJ.Presentation.BudgetRemote"), 1,
		TEXT("Budget non-combat remote weapon creation on GT; authority, local and draw-notify work stay immediate."));
}

UProject_JWeaponPresentationComponent::UProject_JWeaponPresentationComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UProject_JWeaponPresentationComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (bRetryBudget && FPlatformTime::Seconds() >= NextBudgetRetry)
	{ bRetryBudget = false; QueueBudgetedPresentation(); }

	if (!SpawnedWeapon)
	{
		CancelContactRecovery();
		bIndependentMotionActive = false;
		bNotifyOwnsMotion = false;
		bAutoAttackMotionActive = false;
		ActiveMotionKeys.Reset();
		ActiveMotionDurationSeconds = 0.0f;
		ActiveEntryBlendSeconds = 0.0f;
		ActiveExitBlendSeconds = 0.0f;
		ActivePrimaryGripIKAlpha = 0.0f;
		ActiveSecondaryGripIKAlpha = 0.0f;
		LastMotionEvaluationFrame = MAX_uint64;
		AnimationGripTargetsFrame = MAX_uint64;
		AnimationGripTargets = {};
		ActiveMotionReturnMesh.Reset();
		ActiveMotionReturnSocket = NAME_None;
		GroundContactStateCount = 0;
		GroundContactNotifyTokens.Reset();
		GripTargets = FProject_JWeaponGripTargets();
		UpdateTickState();
		if (bRetryBudget) { SetComponentTickEnabled(true); }
		return;
	}
	const auto* MotionSource = RefreshAttackMotion();

	if (bIndependentMotionActive)
	{
		if (LastMotionEvaluationFrame != GFrameCounter)
		{
			UpdateIndependentMotion(DeltaTime, MotionSource);
			LastMotionEvaluationFrame = GFrameCounter;
		}
	}
	else
	{
		if (bContactRecoveryActive) { UpdateContactRecovery(GetWorld()->GetTimeSeconds()); }
		// Avoid duplicating UpdateGripTargets() on the same frame when BodyAnimInstance already pulled it.
		if (AnimationGripTargetsFrame != GFrameCounter)
		{
			UpdateGripTargets();
		}
	}

	if (Project_J::WeaponPresentation::IsDebugEnabled())
	{
		WeaponPresentationDebugElapsedSeconds += DeltaTime;
		if (WeaponPresentationDebugElapsedSeconds >= 0.5f)
		{
			WeaponPresentationDebugElapsedSeconds = 0.0f;
			LogWeaponPresentationDebug(TEXT("Tick"));
		}
	}
	if (Project_J::WeaponPresentation::IsGripTraceEnabled())
	{
		SampleGripTrace();
	}
	else
	{
		bGripTraceHasPreviousSample = false;
		GripTraceNextSampleTime = 0.0;
		AttachmentTraceNextSampleTime = 0.0;
	}

	// Active motion and recovery already own this tick. Re-evaluate polling
	// when they release it, including completion inside this tick.
	if ((!bIndependentMotionActive && !bContactRecoveryActive) || !CanCreatePresentation())
		UpdateTickState();
}

void UProject_JWeaponPresentationComponent::InvalidateOwnerWeaponPresentationCache() const
{
	if (AActor* Owner = GetOwner())
	{
		if (auto* Presentation = Owner->FindComponentByClass<UProject_JCombatPresentationComponent>())
		{
			Presentation->InvalidateWeaponPresentationCache();
		}
	}
}

void UProject_JWeaponPresentationComponent::OnRegister()
{
	Super::OnRegister();
	InvalidateOwnerWeaponPresentationCache();
}

void UProject_JWeaponPresentationComponent::OnUnregister()
{
	Super::OnUnregister();
	InvalidateOwnerWeaponPresentationCache();
}

void UProject_JWeaponPresentationComponent::BeginPlay()
{
	bEndingPlay = false;
	Super::BeginPlay();
	if (GetNetMode() == NM_DedicatedServer)
	{
		SetComponentTickEnabled(false);
	}
}

bool UProject_JWeaponPresentationComponent::CanCreatePresentation() const
{
	return !bEndingPlay && !IsBeingDestroyed() && IsValid(GetOwner()) && !GetOwner()->IsActorBeingDestroyed()
		&& FApp::CanEverRender() && GetWorld() && !GetWorld()->bIsTearingDown && GetWorld()->GetNetMode() != NM_DedicatedServer;
}

void UProject_JWeaponPresentationComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	bEndingPlay = true;
	ReleaseWeaponClassLease();
	DestroyWeaponPresentation();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void UProject_JWeaponPresentationComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	bEndingPlay = true;
	ReleaseWeaponClassLease();
	EndIndependentMotion();
	DestroyWeaponPresentation();
	Super::EndPlay(EndPlayReason);
}

void UProject_JWeaponPresentationComponent::EnterCombatPresentation()
{
	bCombatPresentationActive = true;
	UE_LOG(LogProjectJWeaponPresentation, Verbose, TEXT("EnterCombatPresentation: Owner=%s"), *GetNameSafe(GetOwner()));
	// The draw notify owns the exact hand-transfer frame.  Entering combat only
	// guarantees that an equipped weapon exists at its stable sheathed socket.
	if (!SpawnedWeapon)
	{
		RefreshPresentation();
	}
}

void UProject_JWeaponPresentationComponent::ExitCombatPresentation()
{
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TStrongObjectPtr<AActor> PinnedOwner(GetOwner());
	bCombatPresentationActive = false;
	EndIndependentMotion();
	TwoHandGripRequests.Reset();
	WeaponPresentationDebugElapsedSeconds = 0.0f;
	AttachWeaponToSheathedSocket();
	UpdateTickState();
}

void UProject_JWeaponPresentationComponent::BeginSheathePresentation()
{
	// Do not destroy yet: an authored montage notify will move this actor from
	// the hand to the back socket at the intended animation frame.
	bCombatPresentationActive = false;
	EndIndependentMotion();
}

void UProject_JWeaponPresentationComponent::AttachWeaponToSheathedSocket()
{
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TStrongObjectPtr<AActor> PinnedOwner(GetOwner());
	EndIndependentMotion();
	CurrentPresentationSocket = EProject_JWeaponPresentationSocket::Sheathed;
	if (!SpawnedWeapon) { RefreshPresentation(); }
	if (!CanCreatePresentation() || !IsValid(SpawnedWeapon) || SpawnedWeapon->IsActorBeingDestroyed()) { return; }
	TStrongObjectPtr<const UProject_JWeaponPresentationProfile> Profile(GetCurrentPresentationProfile());
	if (Profile.IsValid())
	{
		AttachWeaponToSocket(Profile->SheathedSocketName, TEXT("Sheathe"));
	}
	if (CanCreatePresentation()) { UpdateGripTargets(); }
}

void UProject_JWeaponPresentationComponent::AttachWeaponToDrawnSocket()
{
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TStrongObjectPtr<AActor> PinnedOwner(GetOwner());
	TGuardValue<bool> ImmediateGuard(bApplyingBudget, true); // Warm authored draw frames stay immediate.
	CurrentPresentationSocket = EProject_JWeaponPresentationSocket::Drawn;
	if (!SpawnedWeapon) { RefreshPresentation(); }
	if (!CanCreatePresentation() || !IsValid(SpawnedWeapon) || SpawnedWeapon->IsActorBeingDestroyed()) { return; }
	TStrongObjectPtr<const UProject_JWeaponPresentationProfile> Profile(GetCurrentPresentationProfile());
	if (Profile.IsValid())
	{
		AttachWeaponToSocket(Profile->DrawnSocketName, TEXT("Draw"), true);
	}
	if (CanCreatePresentation()) { UpdateGripTargets(); }
}

void UProject_JWeaponPresentationComponent::SetWeaponPresentationSocket(EProject_JWeaponPresentationSocket Socket)
{
	if (Socket == EProject_JWeaponPresentationSocket::Drawn)
	{
		AttachWeaponToDrawnSocket();
	}
	else
	{
		AttachWeaponToSheathedSocket();
	}
}

void UProject_JWeaponPresentationComponent::RefreshPresentation()
{
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_WeaponPresentation_Refresh);
	if (bRefreshingPresentation) { QueueBudgetedPresentation(); return; }
	// Keep the guard's storage and its owner alive across actor destruction,
	// construction and Niagara/rig callbacks that can reenter and collect garbage.
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TStrongObjectPtr<AActor> PinnedOwner(GetOwner());
	TWeakObjectPtr<UWorld> OriginalWorld(GetWorld());
	TGuardValue<bool> RefreshGuard(bRefreshingPresentation, true);
	const auto OwnerIsCurrent = [this, &PinnedOwner, OriginalWorld]
	{
		return CanCreatePresentation() && GetOwner() == PinnedOwner.Get() && GetWorld() == OriginalWorld.Get();
	};
	if (!CanCreatePresentation()) { ReleaseWeaponClassLease(); DestroyWeaponPresentation(); return; }

	TStrongObjectPtr<const UProject_JWeaponPresentationProfile> PinnedProfile(GetCurrentPresentationProfile());
	APawn* OwnerCharacter = Cast<APawn>(PinnedOwner.Get());
	TStrongObjectPtr<USkeletalMeshComponent> PinnedMesh(OwnerCharacter ? Project_J::Movement::FindPoseSource(OwnerCharacter) : nullptr);
	const UProject_JWeaponPresentationProfile* PresentationProfile = PinnedProfile.Get();
	USkeletalMeshComponent* Mesh = PinnedMesh.Get();
	if (WeaponClassLease && (WeaponClassProfile.Get() != PresentationProfile || !PresentationProfile ||
		WeaponClassPath != PresentationProfile->WeaponActorClass.ToSoftObjectPath() ||
		!WeaponClassLoader.IsValid() || WeaponClassLoader->GetWorld() != GetWorld())) { ReleaseWeaponClassLease(); }
	const bool bSameEquipment = PresentationProfile && IsValid(SpawnedWeapon) && !SpawnedWeapon->IsActorBeingDestroyed() && Mesh
		&& AppliedProfile.Get() == PresentationProfile && AppliedActorClass.Get() == PresentationProfile->WeaponActorClass.Get()
		&& AppliedCharacterMesh.Get() == Mesh;
	if (bSameEquipment && AppliedSkeletalMesh.Get() != Mesh->GetSkeletalMeshAsset() &&
		!bIndependentMotionActive && !bContactRecoveryActive && SpawnedWeapon->GetRootComponent())
	{
		// A new body on the same skeleton can have its own palm offsets.
		// Remount the existing actor so its component state survives the change.
		const USkeletalMesh* PreviousBody = AppliedSkeletalMesh.Get();
		USkeletalMesh* NewBody = Mesh->GetSkeletalMeshAsset();
		const bool bDrawn = CurrentPresentationSocket == EProject_JWeaponPresentationSocket::Drawn;
		if (PreviousBody && NewBody && NewBody->GetSkeleton() && PreviousBody->GetSkeleton() == NewBody->GetSkeleton() &&
			ResolveAttachment(bDrawn).IsValid())
		{
			bAttachmentRefreshRequested = false;
			const FName Socket = bDrawn ? PresentationProfile->DrawnSocketName : PresentationProfile->SheathedSocketName;
			const TWeakObjectPtr<AActor> ExistingActor(SpawnedWeapon.Get());
			if (AttachWeaponToSocket(Socket, TEXT("BodyChange"), bDrawn) && OwnerIsCurrent() &&
				ExistingActor.IsValid() && ExistingActor.Get() == SpawnedWeapon.Get() &&
				GetCurrentPresentationProfile() == PresentationProfile &&
				Project_J::Movement::FindPoseSource(OwnerCharacter) == Mesh && Mesh->GetSkeletalMeshAsset() == NewBody)
			{
				AppliedSkeletalMesh = NewBody;
				CancelBudgetedPresentation();
				UpdateGripTargets();
			}
			return;
		}
	}
	if (bSameEquipment && AppliedSkeletalMesh.Get() == Mesh->GetSkeletalMeshAsset())
	{
		// Preserve notify-owned motion and weapon-local VFX on repeated callbacks.
		// The character body can change after the visual actor was spawned.
		if (!bIndependentMotionActive && !bContactRecoveryActive)
		{
			const bool bDrawn = CurrentPresentationSocket == EProject_JWeaponPresentationSocket::Drawn;
			const FName SourceSocket = bDrawn ? PresentationProfile->DrawnSocketName : PresentationProfile->SheathedSocketName;
			const auto* Weapon = Cast<AProject_JWeaponPresentationActor>(SpawnedWeapon);
			const bool bVariantMismatch = Weapon && Weapon->IsPresentationDrawn() != bDrawn;
			const FProject_JResolvedWeaponAttachment Desired = ResolveAttachment(bDrawn);
			bAttachmentRefreshRequested = false;
			USkeletalMeshComponent* DesiredMesh = Desired.Mesh.Get();
			if (bVariantMismatch || (DesiredMesh && SpawnedWeapon->GetRootComponent() &&
				(SpawnedWeapon->GetRootComponent()->GetAttachParent() != DesiredMesh ||
					SpawnedWeapon->GetRootComponent()->GetAttachSocketName() != Desired.Socket ||
					!SpawnedWeapon->GetRootComponent()->GetRelativeTransform().Equals(Desired.Relative) ||
					bPrimaryContactAttachment != Desired.bPrimaryContact)))
			{
				AttachWeaponToSocket(SourceSocket, TEXT("Refresh"), bDrawn);
				if (OwnerIsCurrent() && GetCurrentPresentationProfile() == PinnedProfile.Get() &&
					Project_J::Movement::FindPoseSource(OwnerCharacter) == PinnedMesh.Get()) { UpdateGripTargets(); }
			}
		}
		if (OwnerIsCurrent() && GetCurrentPresentationProfile() == PinnedProfile.Get() &&
			Project_J::Movement::FindPoseSource(OwnerCharacter) == PinnedMesh.Get()) { CancelBudgetedPresentation(); }
		return;
	}
	if (!PresentationProfile || SpawnedWeapon) { DestroyWeaponPresentation(); }
	if (!OwnerIsCurrent()) { return; }
	// A nested Refresh is suppressed by the existing guard. Resolve its latest
	// selection once here instead of using stale pre-destruction B or recursing.
	PinnedProfile.Reset(GetCurrentPresentationProfile());
	PinnedMesh.Reset(Project_J::Movement::FindPoseSource(OwnerCharacter));
	PresentationProfile = PinnedProfile.Get(); Mesh = PinnedMesh.Get();
	if (!PresentationProfile) { ReleaseWeaponClassLease(); CancelBudgetedPresentation(); return; } // A callback unequipped the slot.
	if (PresentationProfile->WeaponActorClass.IsNull() || !Mesh)
	{
		ReleaseWeaponClassLease();
		CancelBudgetedPresentation();
		UE_LOG(LogProjectJWeaponPresentation, Warning, TEXT("[ProjectJ][WeaponPresentation] Refresh failed: Owner=%s Profile=%s ActorClass=%s Mesh=%s World=%s"),
			*GetNameSafe(OwnerCharacter),
			*GetNameSafe(PresentationProfile),
			*PresentationProfile->WeaponActorClass.ToString(),
			*GetNameSafe(Mesh),
			*GetNameSafe(GetWorld()));
		return;
	}
	TStrongObjectPtr<UClass> PinnedActorClass(ResolveWeaponActorClass(PresentationProfile));
	if (!PinnedActorClass.IsValid()) { return; } // Accepted cold load, admission backoff, or terminal authoring failure.
	if (ShouldBudgetPresentation())
	{
		QueueBudgetedPresentation();
		return;
	}

	UClass* SelectedActorClass = PinnedActorClass.Get();
	const USkeletalMesh* SelectedMeshAsset = Mesh->GetSkeletalMeshAsset();
	const auto SelectionIsCurrent = [this, &OwnerIsCurrent, &PinnedProfile, &PinnedMesh, OwnerCharacter, SelectedActorClass, SelectedMeshAsset]
	{
		return OwnerIsCurrent() && GetCurrentPresentationProfile() == PinnedProfile.Get() &&
			Project_J::Movement::FindPoseSource(OwnerCharacter) == PinnedMesh.Get() &&
			PinnedProfile->WeaponActorClass.Get() == SelectedActorClass && PinnedMesh->GetSkeletalMeshAsset() == SelectedMeshAsset;
	};
	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = OwnerCharacter;
	SpawnParams.Instigator = OwnerCharacter;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_WeaponPresentation_Spawn);
		SpawnedWeapon = GetWorld()->SpawnActor<AActor>(SelectedActorClass, OwnerCharacter->GetActorLocation(), OwnerCharacter->GetActorRotation(), SpawnParams);
	}
	if (!SelectionIsCurrent() || (SpawnedWeapon && (!IsValid(SpawnedWeapon) || SpawnedWeapon->IsActorBeingDestroyed())))
	{ DestroyWeaponPresentation(); QueueBudgetedPresentation(); return; }
	if (SpawnedWeapon)
	{
		AppliedProfile = PresentationProfile;
		AppliedActorClass = SelectedActorClass;
		AppliedCharacterMesh = Mesh;
		AppliedSkeletalMesh = Mesh->GetSkeletalMeshAsset();
		SetWeaponPresentationSocket(CurrentPresentationSocket);
		if (!SelectionIsCurrent() || !IsValid(SpawnedWeapon) || SpawnedWeapon->IsActorBeingDestroyed()) { DestroyWeaponPresentation(); QueueBudgetedPresentation(); return; }
		ReleaseWeaponClassLease(); // The spawned actor now owns its class/CDO payload.
		// A nested request already satisfied by this current spawn needs no apply.
		CancelBudgetedPresentation();
		UpdateSocketComponentCache();
		UpdateGripTargets();
		NotifyWeaponTargetChanged(SpawnedWeapon->GetRootComponent());
		if (const UProject_JCombatPresentationComponent* CombatPresentation =
			OwnerCharacter->FindComponentByClass<UProject_JCombatPresentationComponent>())
		{
			SetActiveAttackPresentation(CombatPresentation->GetActiveAttackTag());
		}
		UE_LOG(LogProjectJWeaponPresentation, Verbose, TEXT("[ProjectJ][WeaponPresentation] Spawn success: Weapon=%s SocketState=%d"),
			*GetNameSafe(SpawnedWeapon), static_cast<int32>(CurrentPresentationSocket));

		if (Project_J::WeaponPresentation::IsDebugEnabled())
		{
			WeaponPresentationDebugElapsedSeconds = 0.0f;
			SetComponentTickEnabled(true);
			LogWeaponPresentationDebug(TEXT("DrawAttach"));
		}
	}
	else
	{
		ReleaseWeaponClassLease(); CancelBudgetedPresentation();
		UE_LOG(LogProjectJWeaponPresentation, Warning, TEXT("[ProjectJ][WeaponPresentation] Draw failed: SpawnActor returned null for class %s."),
			*GetNameSafe(SelectedActorClass));
	}
}

void UProject_JWeaponPresentationComponent::RefreshAttachmentCalibration()
{
	check(IsInGameThread());
	InvalidateSocketComponentCache();
	bAttachmentRefreshRequested = true;
	if (!bIndependentMotionActive && !bContactRecoveryActive) { RefreshPresentation(); }
}

FProject_JResolvedWeaponAttachment UProject_JWeaponPresentationComponent::ResolveAttachment(bool bDrawn) const
{
	check(IsInGameThread());
	FProject_JResolvedWeaponAttachment Result;
	const APawn* Character = Cast<APawn>(GetOwner());
	const UProject_JWeaponPresentationProfile* Profile = GetCurrentPresentationProfile();
	if (!Character) { Result.Reason = TEXT("MissingOwner"); return Result; }
	if (!Profile) { Result.Reason = TEXT("MissingWeaponProfile"); return Result; }
	const FName SourceSocket = bDrawn ? Profile->DrawnSocketName : Profile->SheathedSocketName;
	Result.Mesh = Project_J::Animation::ResolveWeaponAttachmentMesh(*Character, SourceSocket, Result.Socket);
	Result.Reason = bDrawn ? TEXT("ConfiguredSocket") : TEXT("SheathedSocket");
	if (!Result.IsValid()) { Result.Reason = TEXT("MissingAttachmentSocket"); }
	if (!bDrawn || Profile->DrawnAttachmentMode != EProject_JDrawnAttachmentMode::PrimaryGripContact) { return Result; }
	USkeletalMeshComponent* Body = Project_J::Movement::FindPoseSource(Character);
	const UProject_JBodyAnimInstance* Anim = Project_J::Animation::FindBodyContactController(Body);
	const FProject_JHandGripCalibration Calibration = Anim ? Anim->GetHandGripCalibration()
		: Project_J::Animation::ResolveHandGripCalibration(Character, nullptr);
	// Contact mounting requires a real Palm; wrist-origin compatibility is for old IK graphs only.
	const auto Contact = Body ? Project_J::Animation::ResolveHandContact(*Body,
		Calibration.PrimaryPalmSocketName, Calibration.PrimaryArm.Hand, false) : Project_J::Animation::FResolvedHandContact();
	const FName GripName = Profile->MotionPresentation.PrimaryGripSocketName;
	USceneComponent* GripComponent = FindWeaponSocketComponent(GripName);
	const USceneComponent* Root = SpawnedWeapon ? SpawnedWeapon->GetRootComponent() : nullptr;
	// Animated skeletal grip bones need explicit source-driven/custom mount ownership.
	// A fixed mount must not be calibrated from a moving weapon bone or solved hand world pose.
	if (!Contact.IsValid())
	{
		Result.Reason = Contact.Status == Project_J::Animation::EHandContactStatus::InvalidHand ? TEXT("InvalidPalmHand")
			: (Contact.Status == Project_J::Animation::EHandContactStatus::InvalidOffset ? TEXT("InvalidPalmTransform") : TEXT("MissingPalm"));
		return Result;
	}
	FTransform GripInRoot;
	if (!Project_J::WeaponPresentation::ResolveRigidGripInRoot(GripComponent, GripName, Root, GripInRoot, Result.Reason)) { return Result; }
	if (Root->IsUsingAbsoluteLocation() || Root->IsUsingAbsoluteRotation() || Root->IsUsingAbsoluteScale())
	{ Result.Reason = TEXT("AbsoluteWeaponRoot"); return Result; }
	if (!Project_J::Animation::IsPositiveUniformContactScale(Body->GetComponentScale()))
	{ Result.Reason = TEXT("UnsupportedBodyScale"); return Result; }
	// Root world scale belongs to the outgoing sheath/source/Visual mount, not
	// the authored weapon. The new root scale is normalized by the Snap policy.
	if (!Project_J::Animation::IsPositiveUniformContactScale(Body->GetBoneTransform(Contact.Hand, RTS_World).GetScale3D()))
	{ Result.Reason = TEXT("UnsupportedHandScale"); return Result; }
	FTransform RootInHand;
	if (!Project_J::Animation::MakePrimaryGripAttachment(GripInRoot, Contact.PalmInHand,
		Calibration.PrimaryHandOffset, RootInHand)) { Result.Reason = TEXT("InvalidContactTransform"); return Result; }
	Result.Mesh = Body;
	Result.Socket = Contact.Hand;
	Result.Relative = RootInHand;
	Result.bPrimaryContact = true;
	Result.Reason = TEXT("PrimaryGripContact");
	return Result;
}

bool UProject_JWeaponPresentationComponent::AttachWeaponToSocket(FName SourceSocketName,
	const TCHAR* Context, bool bDrawn)
{
	// Replicated combat exits and montage callbacks also run without a cosmetic
	// world (dedicated server / teardown). Reuse the spawn admission contract
	// before resolving sockets; absence of a weapon there is intentional.
	if (!CanCreatePresentation()) { return false; }
	APawn* OwnerCharacter = Cast<APawn>(GetOwner());
	const UProject_JWeaponPresentationProfile* Profile = GetCurrentPresentationProfile();
	auto* Weapon = Cast<AProject_JWeaponPresentationActor>(SpawnedWeapon);
	const bool bPreviousDrawn = Weapon && Weapon->IsPresentationDrawn();
	if (Weapon)
	{
		Weapon->SetPresentationDrawnState(bDrawn);
		InvalidateSocketComponentCache();
	}
	// The requested mesh may supply a different grip. Use it for calibration,
	// but leave the last applied visual in place if the new mount fails.
	const auto RestoreVisualVariant = [this, Weapon, bPreviousDrawn, bDrawn]
	{
		if (bPreviousDrawn != bDrawn && SpawnedWeapon.Get() == Weapon && IsValid(Weapon)
			&& !Weapon->IsActorBeingDestroyed() && Weapon->IsPresentationDrawn() == bDrawn)
		{
			Weapon->SetPresentationDrawnState(bPreviousDrawn);
			InvalidateSocketComponentCache();
		}
	};
	const FProject_JResolvedWeaponAttachment Attachment = ResolveAttachment(bDrawn);
	USkeletalMeshComponent* Mesh = Attachment.Mesh.Get();
	if (!SpawnedWeapon || !Mesh)
	{
		LogAttachmentTrace(TEXT("AttachFailed"), true, static_cast<int32>(bDrawn ? EProject_JWeaponPresentationSocket::Drawn : EProject_JWeaponPresentationSocket::Sheathed));
		UE_LOG(LogProjectJWeaponPresentation, Warning,
			TEXT("[ProjectJ][WeaponPresentation] %s failed: no presentation mesh owns source socket '%s'. Owner=%s"),
			Context, *SourceSocketName.ToString(), *GetNameSafe(OwnerCharacter));
		RestoreVisualVariant();
		return false;
	}

	if (bDrawn && Profile && Profile->DrawnAttachmentMode == EProject_JDrawnAttachmentMode::PrimaryGripContact && !Attachment.bPrimaryContact)
	{
		UE_LOG(LogProjectJWeaponPresentation, Warning,
			TEXT("[ProjectJ][WeaponAttachment] Palm mount unavailable; using compatibility socket. reason=%s Owner=%s Profile=%s"),
			*Attachment.Reason.ToString(), *GetNameSafe(OwnerCharacter), *GetNameSafe(Profile));
	}
	if (!SpawnedWeapon->AttachToComponent(Mesh, FAttachmentTransformRules::SnapToTargetIncludingScale, Attachment.Socket))
	{
		LogAttachmentTrace(TEXT("AttachToComponentFailed"), true, static_cast<int32>(bDrawn ? EProject_JWeaponPresentationSocket::Drawn : EProject_JWeaponPresentationSocket::Sheathed));
		RestoreVisualVariant();
		return false;
	}
	SpawnedWeapon->GetRootComponent()->SetRelativeTransform(Attachment.Relative);
	CancelContactRecovery();
	bPrimaryContactAttachment = Attachment.bPrimaryContact;
	bAttachmentRefreshRequested = false;
	LogAttachmentTrace(TEXT("AttachmentResolved"), true, static_cast<int32>(bDrawn ? EProject_JWeaponPresentationSocket::Drawn : EProject_JWeaponPresentationSocket::Sheathed));
	return true;
}

void UProject_JWeaponPresentationComponent::DestroyWeaponPresentation()
{
	CancelBudgetedPresentation();
	InvalidateSocketComponentCache();
	AppliedProfile.Reset();
	AppliedActorClass.Reset();
	AppliedCharacterMesh.Reset();
	AppliedSkeletalMesh.Reset();
	EndIndependentMotion();
	CancelContactRecovery();
	bPrimaryContactAttachment = false;
	bAttachmentRefreshRequested = false;
	TwoHandGripRequests.Reset();
	if (SpawnedWeapon)
	{
		NotifyWeaponTargetChanged(nullptr);
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_WeaponPresentation_Destroy);
		TStrongObjectPtr<AActor> PreviousWeapon(IsValid(SpawnedWeapon) ? SpawnedWeapon.Get() : nullptr);
		SpawnedWeapon = nullptr;
		if (PreviousWeapon.IsValid() && !PreviousWeapon->IsActorBeingDestroyed()) { PreviousWeapon->Destroy(); }
	}
	GripTargets = FProject_JWeaponGripTargets();
	AnimationGripTargets = {};
	AnimationGripTargetsFrame = MAX_uint64;
}

bool UProject_JWeaponPresentationComponent::ShouldBudgetPresentation() const
{
	if (bApplyingBudget || bCombatPresentationActive || bIndependentMotionActive) { return false; }
#if WITH_DEV_AUTOMATION_TESTS
	if (bForceBudgetForTest) { return true; }
#endif
	const auto* Pawn = Cast<APawn>(GetOwner());
	return Project_J::WeaponPresentation::CVarBudgetRemote.GetValueOnGameThread() != 0 && Pawn
		&& GetNetMode() == NM_Client && !Pawn->IsLocallyControlled();
}
void UProject_JWeaponPresentationComponent::SchedulePresentationRetry()
{
	// Admission rejection alone retries. A delivered missing/invalid class is terminal until an explicit refresh.
	bRetryBudget = true;
	NextBudgetRetry = FPlatformTime::Seconds() + 0.1 + (GetUniqueID() % 17) * 0.003;
	SetComponentTickEnabled(true);
}

void UProject_JWeaponPresentationComponent::QueueBudgetedPresentation()
{
	if (!CanCreatePresentation()) { return; }
	auto* Budget = GetWorld()->GetSubsystem<UProject_JPresentationBudgetSubsystem>();
	bRetryBudget = !Budget || !Budget->Request(this, ++PresentationRevision);
	if (bRetryBudget) { SchedulePresentationRetry(); }
}

void UProject_JWeaponPresentationComponent::ReleaseWeaponClassLease()
{
	++WeaponClassRevision;
	const uint64 PreviousLease = WeaponClassLease;
	WeaponClassLease = 0;
	WeaponClassProfile.Reset(); WeaponClassPath.Reset();
	if (auto* Loader = WeaponClassLoader.Get()) { Loader->Release(PreviousLease); }
	WeaponClassLoader.Reset();
}

void UProject_JWeaponPresentationComponent::PreloadEquippedClass()
{
	check(IsInGameThread());
	if (WeaponClassLease || bRefreshingPresentation || bRetryBudget || !CanCreatePresentation()) { return; }
	const auto* Profile = GetCurrentPresentationProfile();
	if (IsValid(Profile) && Profile->WeaponActorClass.IsPending())
	{
		// Share the normal owner, revision and completion path. Class admission
		// is asynchronous. Only RefreshPresentation can replace a live actor.
		ResolveWeaponActorClass(Profile);
	}
}

UClass* UProject_JWeaponPresentationComponent::ResolveWeaponActorClass(const UProject_JWeaponPresentationProfile* Profile)
{
	const FSoftObjectPath Path = Profile->WeaponActorClass.ToSoftObjectPath();
	if (!Path.IsValid()) { ReleaseWeaponClassLease(); CancelBudgetedPresentation(); return nullptr; }
	if (WeaponClassProfile.Get() != Profile || WeaponClassPath != Path || (WeaponClassLease && !WeaponClassLoader.IsValid()) ||
		(WeaponClassLoader.IsValid() && WeaponClassLoader->GetWorld() != GetWorld()))
	{
		ReleaseWeaponClassLease(); WeaponClassProfile = Profile; WeaponClassPath = Path;
	}
	if (UClass* ActorClass = Profile->WeaponActorClass.Get())
	{
		if (ActorClass->IsChildOf(AActor::StaticClass()) && !ActorClass->HasAnyClassFlags(CLASS_Abstract)) { return ActorClass; }
		ReleaseWeaponClassLease(); CancelBudgetedPresentation(); return nullptr;
	}
	if (WeaponClassLease) { CancelBudgetedPresentation(); return nullptr; }
	auto* Loader = GetWorld()->GetSubsystem<UProject_JVisualAssetSubsystem>();
	if (!Loader) { CancelBudgetedPresentation(); return nullptr; } // Unsupported preview worlds cannot gain loader capacity.
	WeaponClassLoader = Loader;
	const uint64 Revision = ++WeaponClassRevision;
	TWeakObjectPtr<ThisClass> WeakThis(this);
	TWeakObjectPtr<AActor> WeakOwner(GetOwner());
	TWeakObjectPtr<UWorld> WeakWorld(GetWorld());
	TWeakObjectPtr<const UProject_JWeaponPresentationProfile> WeakProfile(Profile);
	WeaponClassLease = Loader->Request(this, Path, [WeakThis, WeakOwner, WeakWorld, WeakProfile, Path, Revision](UObject* Asset)
	{
		TStrongObjectPtr<ThisClass> Self(WeakThis.Get());
		TStrongObjectPtr<AActor> Owner(WeakOwner.Get());
		if (!Self.IsValid() || Self->WeaponClassRevision != Revision) { return; }
		if (!Self->CanCreatePresentation() || Self->GetOwner() != Owner.Get() || Self->GetWorld() != WeakWorld.Get() ||
			Self->GetCurrentPresentationProfile() != WeakProfile.Get() || !WeakProfile.IsValid() ||
			WeakProfile->WeaponActorClass.ToSoftObjectPath() != Path)
		{ Self->ReleaseWeaponClassLease(); return; }
		auto* ActorClass = Cast<UClass>(Asset);
		if (!ActorClass || !ActorClass->IsChildOf(AActor::StaticClass()) || ActorClass->HasAnyClassFlags(CLASS_Abstract))
		{ Self->ReleaseWeaponClassLease(); Self->CancelBudgetedPresentation(); return; }
		// Loading and physical creation retain their existing independent budgets.
		Self->QueueBudgetedPresentation();
	});
	if (!WeaponClassLease) { SchedulePresentationRetry(); }
	else { CancelBudgetedPresentation(); }
	return nullptr;
}

void UProject_JWeaponPresentationComponent::CancelBudgetedPresentation()
{
	++PresentationRevision; bRetryBudget = false;
	if (auto* Budget = GetWorld() ? GetWorld()->GetSubsystem<UProject_JPresentationBudgetSubsystem>() : nullptr) { Budget->Cancel(this); }
}
void UProject_JWeaponPresentationComponent::ApplyBudgetedPresentation(uint64 Revision)
{
	if (Revision != PresentationRevision || !CanCreatePresentation()) { return; }
	TGuardValue<bool> Guard(bApplyingBudget, true); RefreshPresentation();
}

bool UProject_JWeaponPresentationComponent::BeginIndependentMotion(const TArray<FProject_JWeaponMotionKey>& MotionKeys, float PrimaryGripIKAlpha, float SecondaryGripIKAlpha, float MotionDurationSeconds, float EntryBlendSeconds, float ExitBlendSeconds)
{
	if (bEndingPlay || IsBeingDestroyed()) return false;
	// No keys mean an identity offset: follow the authored source socket for
	// this whole state, which preserves the original montage weapon arc.
	if (const FName Failure = Project_J::WeaponMotion::GetValidationFailure(MotionKeys, PrimaryGripIKAlpha,
		SecondaryGripIKAlpha, MotionDurationSeconds, EntryBlendSeconds, ExitBlendSeconds); !Failure.IsNone())
	{
		UE_LOG(LogProjectJWeaponPresentation, Warning, TEXT("[ProjectJ][WeaponPresentation] Invalid Weapon Motion %s; state was not changed."), *Failure.ToString());
		return false;
	}

	if (bIndependentMotionActive)
	{
		if (bAutoAttackMotionActive && !bNotifyOwnsMotion)
		{
			USceneComponent* WeaponRoot = SpawnedWeapon ? SpawnedWeapon->GetRootComponent() : nullptr;
			if (!WeaponRoot) { return false; }
			// The montage state overrides the attack default without attaching the
			// weapon back to a hand between two source-driven segments.
			ActiveMotionEntryWorld = WeaponRoot->GetComponentTransform();
			ActiveMotionKeys = MotionKeys;
			ActiveMotionNormalizedTime = 0.0f;
			ActiveMotionDurationSeconds = FMath::Max(MotionDurationSeconds, 0.0f);
			ActiveEntryBlendSeconds = FMath::Max(EntryBlendSeconds, 0.0f);
			ActiveExitBlendSeconds = FMath::Max(ExitBlendSeconds, 0.0f);
			ActivePrimaryGripIKAlpha = FMath::Clamp(PrimaryGripIKAlpha, 0.0f, 1.0f);
			ActiveSecondaryGripIKAlpha = FMath::Clamp(SecondaryGripIKAlpha, 0.0f, 1.0f);
			bAutoAttackMotionActive = false;
			bNotifyOwnsMotion = true;
			LastMotionEvaluationFrame = MAX_uint64;
			UpdateIndependentMotion(0.0f);
			LogGripTraceEvent(TEXT("NotifyOverridesAuto"));
		}
		return true;
	}

	const UProject_JWeaponPresentationProfile* PresentationProfile = GetCurrentPresentationProfile();
	APawn* OwnerCharacter = Cast<APawn>(GetOwner());
	USkeletalMeshComponent* CharacterMesh = OwnerCharacter ? Project_J::Movement::FindPoseSource(OwnerCharacter) : nullptr;
	USceneComponent* WeaponRoot = SpawnedWeapon ? SpawnedWeapon->GetRootComponent() : nullptr;
	if (!PresentationProfile || !PresentationProfile->MotionPresentation.bSupportsIndependentMotion || !OwnerCharacter || !CharacterMesh || !WeaponRoot ||
		OwnerCharacter->GetNetMode() == NM_DedicatedServer)
	{
		return false;
	}

	if (PresentationProfile->DrawnSocketName.IsNone() || !CharacterMesh->DoesSocketExist(PresentationProfile->DrawnSocketName))
	{
		UE_LOG(LogProjectJWeaponPresentation, Warning, TEXT("[ProjectJ][WeaponPresentation] Weapon Motion requires drawn socket '%s' on Mesh=%s."),
			*PresentationProfile->DrawnSocketName.ToString(), *GetNameSafe(CharacterMesh->GetSkeletalMeshAsset()));
		return false;
	}

	ActiveMotionEntryWorld = WeaponRoot->GetComponentTransform();
	CancelContactRecovery(); // A new attack owns the current pose, including an interrupted recovery.
	// The authored motion remains relative to the source skeleton's drawn socket.
	// Capture the normal rendered attachment so the motion can enter and leave
	// at the visible hand even when its skeleton differs from the source.
	const FProject_JResolvedWeaponAttachment Return = ResolveAttachment(true);
	ActiveMotionReturnMesh = Return.Mesh;
	ActiveMotionReturnSocket = Return.Socket;
	ActiveMotionReturnRelative = Return.Relative;
	WeaponRoot->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
	WeaponRoot->AttachToComponent(CharacterMesh, FAttachmentTransformRules::KeepWorldTransform, PresentationProfile->DrawnSocketName);
	SmoothedGroundCorrectionComponentSpace = FVector::ZeroVector;
	ActiveMotionKeys = MotionKeys;
	ActiveMotionNormalizedTime = 0.0f;
	ActiveMotionDurationSeconds = FMath::Max(MotionDurationSeconds, 0.0f);
	ActiveEntryBlendSeconds = FMath::Max(EntryBlendSeconds, 0.0f);
	ActiveExitBlendSeconds = FMath::Max(ExitBlendSeconds, 0.0f);
	ActivePrimaryGripIKAlpha = FMath::Clamp(PrimaryGripIKAlpha, 0.0f, 1.0f);
	ActiveSecondaryGripIKAlpha = FMath::Clamp(SecondaryGripIKAlpha, 0.0f, 1.0f);
	bIndependentMotionActive = true;
	bNotifyOwnsMotion = true;
	bAutoAttackMotionActive = false;
	LastMotionEvaluationFrame = MAX_uint64;
	UpdateIndependentMotion(0.0f);
	UpdateTickState();
	LogGripTraceEvent(TEXT("MotionBegin"));
	ActiveNotifyMotionToken = 0;
	return true;
}

uint64 UProject_JWeaponPresentationComponent::BeginNotifyIndependentMotion(
	const TArray<FProject_JWeaponMotionKey>& Keys, float PrimaryAlpha, float SecondaryAlpha,
	float Duration, float EntryBlend, float ExitBlend)
{
	if (!BeginIndependentMotion(Keys, PrimaryAlpha, SecondaryAlpha, Duration, EntryBlend, ExitBlend)) { return 0; }
	RefreshIndependentMotionKeys(Keys, PrimaryAlpha, SecondaryAlpha, Duration, EntryBlend, ExitBlend);
	ActiveNotifyMotionToken = ++NextNotifyMotionToken;
	return ActiveNotifyMotionToken;
}

bool UProject_JWeaponPresentationComponent::IsNotifyIndependentMotionCurrent(uint64 Token) const
{
	return Token != 0 && Token == ActiveNotifyMotionToken && bIndependentMotionActive && bNotifyOwnsMotion;
}

void UProject_JWeaponPresentationComponent::EndNotifyIndependentMotion(uint64 Token)
{
	if (IsNotifyIndependentMotionCurrent(Token)) { EndNotifyIndependentMotion(); }
}

void UProject_JWeaponPresentationComponent::EndNotifyIndependentMotion()
{
	ActiveNotifyMotionToken = 0;
	if (!bNotifyOwnsMotion)
	{
		return;
	}
	bNotifyOwnsMotion = false;
	float PrimaryAlpha = 0.0f;
	float SecondaryAlpha = 0.0f;
	if (GetAutoAttackMotionSettings(PrimaryAlpha, SecondaryAlpha))
	{
		USceneComponent* WeaponRoot = SpawnedWeapon ? SpawnedWeapon->GetRootComponent() : nullptr;
		if (!WeaponRoot)
		{
			EndIndependentMotion();
			return;
		}
		const UProject_JWeaponPresentationProfile* Profile = GetCurrentPresentationProfile();
		const float EntrySeconds = Profile ? FMath::Max(0.0f, Profile->MotionPresentation.AttackEntryBlendSeconds) : 0.0f;
		ActiveMotionEntryWorld = WeaponRoot->GetComponentTransform();
		ActiveMotionKeys.Reset();
		ActiveMotionNormalizedTime = 0.0f;
		ActiveMotionDurationSeconds = EntrySeconds;
		ActiveEntryBlendSeconds = EntrySeconds;
		ActiveExitBlendSeconds = 0.0f;
		ActivePrimaryGripIKAlpha = PrimaryAlpha;
		ActiveSecondaryGripIKAlpha = SecondaryAlpha;
		bAutoAttackMotionActive = true;
		LastMotionEvaluationFrame = MAX_uint64;
		UpdateIndependentMotion(0.0f);
		LogGripTraceEvent(TEXT("NotifyResumesAuto"));
		return;
	}
	EndIndependentMotion();
}

void UProject_JWeaponPresentationComponent::EndIndependentMotion()
{
	ActiveNotifyMotionToken = 0;
	GroundContactStateCount = 0;
	GroundContactNotifyTokens.Reset();
	if (!bIndependentMotionActive)
	{
		return;
	}
	LogGripTraceEvent(TEXT("MotionEndBeforeHandoff"));
	UpdateGripTargets();
	const FProject_JWeaponGripTargets ExitGrip = GripTargets;
	UAnimInstance* EndingSourceAnim = bAutoAttackMotionActive ? AutoAttackSourceAnim.Get() : nullptr;
	const FAnimMontageInstance* EndingMontage = EndingSourceAnim
		? EndingSourceAnim->GetMontageInstanceForID(AutoAttackSourceInstanceID) : nullptr;

	bIndependentMotionActive = false;
	bNotifyOwnsMotion = false;
	bAutoAttackMotionActive = false;
	ActiveMotionKeys.Reset();
	ActiveMotionNormalizedTime = 0.0f;
	ActiveMotionDurationSeconds = 0.0f;
	ActiveEntryBlendSeconds = 0.0f;
	ActiveExitBlendSeconds = 0.0f;
	ActivePrimaryGripIKAlpha = 0.0f;
	ActiveSecondaryGripIKAlpha = 0.0f;
	SmoothedGroundCorrectionComponentSpace = FVector::ZeroVector;
	LastMotionEvaluationFrame = MAX_uint64;
	USkeletalMeshComponent* ReturnMesh = ActiveMotionReturnMesh.Get();
	FName ReturnSocket = ActiveMotionReturnSocket;
	FTransform ReturnRelative = ActiveMotionReturnRelative;
	// Re-resolve anatomy at the ownership boundary: an equipment/body swap must
	// not finish against a stale mesh or profile captured by the previous attack.
	const FProject_JResolvedWeaponAttachment Return = ResolveAttachment(true);
	if (Return.IsValid())
	{
		ReturnMesh = Return.Mesh.Get();
		ReturnSocket = Return.Socket;
		ReturnRelative = Return.Relative;
	}
	bPrimaryContactAttachment = Return.bPrimaryContact;
	ActiveMotionReturnMesh.Reset();
	ActiveMotionReturnSocket = NAME_None;
	ActiveMotionReturnRelative = FTransform::Identity;
	GripTargets = FProject_JWeaponGripTargets();

	if (USceneComponent* WeaponRoot = SpawnedWeapon ? SpawnedWeapon->GetRootComponent() : nullptr)
	{
		WeaponRoot->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
		const UProject_JWeaponPresentationProfile* Profile = GetCurrentPresentationProfile();
		const APawn* Character = Cast<APawn>(GetOwner());
		const bool bContactHandoff = !bEndingPlay && GetWorld() && Profile && Profile->MotionPresentation.bUseContactHandoff &&
			CurrentPresentationSocket == EProject_JWeaponPresentationSocket::Drawn && ReturnMesh &&
			Character && (ReturnMesh != Project_J::Movement::FindPoseSource(Character) || bPrimaryContactAttachment) &&
			!ReturnSocket.IsNone() && ReturnMesh->DoesSocketExist(ReturnSocket) &&
			FMath::IsFinite(Profile->MotionPresentation.ContactRecoverySeconds) &&
			Profile->MotionPresentation.ContactRecoverySeconds > UE_KINDA_SMALL_NUMBER;
		if (bContactHandoff && WeaponRoot->AttachToComponent(ReturnMesh, FAttachmentTransformRules::KeepWorldTransform, ReturnSocket))
		{
			ContactRecoveryMesh = ReturnMesh;
			ContactRecoverySocket = ReturnSocket;
			ContactRecoveryAttachment = WeaponRoot->GetRelativeTransform();
			ContactRecoveryDestination = ReturnRelative;
			ContactRecoveryGripComponent = ExitGrip.PrimaryGripWorldTransform.GetRelativeTransform(ReturnMesh->GetComponentTransform());
			ContactRecoveryDurationSeconds = FMath::Clamp(Profile->MotionPresentation.ContactRecoverySeconds, 0.0f, 1.0f);
			ContactRecoveryStartSeconds = GetWorld()->GetTimeSeconds();
			ContactRecoveryAlpha = 0.0f;
			// Montage_IsActive becomes false at blend-out START, not when its pose
			// contribution reaches zero. Use that same instance and weight through
			// the return to Idle, including pauses and per-attack blend curves.
			const bool bFollowEndingMontage = Profile->MotionPresentation.bFollowMontageBlendOut && EndingMontage &&
				EndingMontage->IsStopped() && EndingMontage->GetWeight() > UE_KINDA_SMALL_NUMBER;
			auto* SourceMesh = bFollowEndingMontage ? Project_J::Movement::FindPoseSource(Character) : nullptr;
			if (SourceMesh && SourceMesh->GetAnimInstance() == EndingSourceAnim && SourceMesh->DoesSocketExist(Profile->DrawnSocketName))
			{
				ContactRecoverySourceAnim = EndingSourceAnim;
				ContactRecoverySourceInstanceID = AutoAttackSourceInstanceID;
				ContactRecoverySourceStartWeight = EndingMontage->GetWeight();
				ContactRecoverySourceMesh = SourceMesh;
				ContactRecoverySourceSocket = Profile->DrawnSocketName;
				const FTransform SourceSocketWorld = SourceMesh->GetSocketTransform(Profile->DrawnSocketName, RTS_World);
				ContactRecoveryWeaponInSourceSocket = WeaponRoot->GetComponentTransform().GetRelativeTransform(SourceSocketWorld);
				ContactRecoveryGripInSourceSocket = ExitGrip.PrimaryGripWorldTransform.GetRelativeTransform(SourceSocketWorld);
			}
			const UProject_JBodyAnimInstance* Anim = Project_J::Animation::FindBodyContactController(ReturnMesh);
			ContactRecoveryPrimaryAlpha = ExitGrip.bHasPrimaryGrip
				? FMath::Clamp(Anim ? Anim->RightGripAlpha : ExitGrip.PrimaryIKAlpha, 0.0f, 1.0f) : 0.0f;
			ContactRecoverySecondaryAlpha = ExitGrip.bHasSecondaryGrip
				? FMath::Clamp(Anim ? Anim->LeftGripAlpha : ExitGrip.SecondaryIKAlpha, 0.0f, 1.0f) : 0.0f;
			bContactRecoveryActive = true;
			UpdateGripTargets();
			LogGripTraceEvent(TEXT("ContactRecoveryBegin"));
		}
		else
		{
			AttachWeaponToDrawnSocket();
		}
	}
	UpdateTickState();
	LogGripTraceEvent(TEXT("MotionEndAfterHandoff"));
}

void UProject_JWeaponPresentationComponent::CancelContactRecovery()
{
	bContactRecoveryActive = false;
	ContactRecoveryMesh.Reset();
	ContactRecoverySocket = NAME_None;
	ContactRecoveryAlpha = 0.0f;
	ContactRecoverySourceMesh.Reset();
	ContactRecoverySourceAnim.Reset();
	ContactRecoverySourceSocket = NAME_None;
	ContactRecoverySourceInstanceID = INDEX_NONE;
	ContactRecoverySourceStartWeight = 0.0f;
}

void UProject_JWeaponPresentationComponent::UpdateContactRecovery(double NowSeconds)
{
	USceneComponent* Root = SpawnedWeapon ? SpawnedWeapon->GetRootComponent() : nullptr;
	USkeletalMeshComponent* Mesh = ContactRecoveryMesh.Get();
	if (!bContactRecoveryActive) { return; }
	if (!Root || !Mesh || Root->GetAttachParent() != Mesh ||
		Root->GetAttachSocketName() != ContactRecoverySocket || !Mesh->DoesSocketExist(ContactRecoverySocket))
	{
		CancelContactRecovery();
		RefreshAttachmentCalibration();
		return;
	}
	if (AnimationGripTargetsFrame == GFrameCounter) return;
	// Use absolute cosmetic time: animation pull and late tick cannot advance twice;
	// skipped/URO updates still complete at the finite deadline.
	FTransform Relative;
	if (ContactRecoverySourceInstanceID != INDEX_NONE)
	{
		UAnimInstance* SourceAnim = ContactRecoverySourceAnim.Get();
		const FAnimMontageInstance* Instance = SourceAnim
			? SourceAnim->GetMontageInstanceForID(ContactRecoverySourceInstanceID) : nullptr;
		USkeletalMeshComponent* SourceMesh = ContactRecoverySourceMesh.Get();
		const bool bSourceValid = Instance && SourceMesh && SourceMesh->GetAnimInstance() == SourceAnim &&
			SourceMesh->DoesSocketExist(ContactRecoverySourceSocket);
		ContactRecoveryAlpha = FMath::Max(ContactRecoveryAlpha, bSourceValid
			? Project_J::WeaponMotion::EvaluateMontageContactRecoveryAlpha(Instance->GetWeight(), ContactRecoverySourceStartWeight)
			: 1.0f);
		if (bSourceValid)
		{
			const FTransform SourceWorld = ContactRecoveryWeaponInSourceSocket *
				SourceMesh->GetSocketTransform(ContactRecoverySourceSocket, RTS_World);
			// Recompute after the body evaluation in the late tick as well.
			// The hand goal below only reads SourceMesh, so this introduces no
			// primary-hand -> weapon -> primary-hand feedback loop.
			Relative.Blend(SourceWorld.GetRelativeTransform(Mesh->GetSocketTransform(ContactRecoverySocket, RTS_World)),
				ContactRecoveryDestination, ContactRecoveryAlpha);
		}
		else { Relative = ContactRecoveryDestination; }
	}
	else
	{
		ContactRecoveryAlpha = Project_J::WeaponMotion::EvaluateContactRecoveryAlpha(
			NowSeconds - ContactRecoveryStartSeconds, ContactRecoveryDurationSeconds);
		Relative.Blend(ContactRecoveryAttachment, ContactRecoveryDestination, ContactRecoveryAlpha);
	}
	Root->SetRelativeTransform(Relative, false, nullptr, ETeleportType::TeleportPhysics);
	if (ContactRecoveryAlpha >= 1.0f)
	{
		CancelContactRecovery();
		if (bAttachmentRefreshRequested) { RefreshAttachmentCalibration(); }
		LogGripTraceEvent(TEXT("ContactRecoveryEnd"));
	}
}

void UProject_JWeaponPresentationComponent::SetIndependentMotionPosition(float NormalizedTime)
{
	if (bIndependentMotionActive && FMath::IsFinite(NormalizedTime))
	{
		ActiveMotionNormalizedTime = FMath::Clamp(NormalizedTime, 0.0f, 1.0f);
		LastMotionEvaluationFrame = MAX_uint64;
	}
}

void UProject_JWeaponPresentationComponent::RefreshIndependentMotionKeys(const TArray<FProject_JWeaponMotionKey>& MotionKeys, float PrimaryGripIKAlpha, float SecondaryGripIKAlpha, float MotionDurationSeconds, float EntryBlendSeconds, float ExitBlendSeconds)
{
	if (!bIndependentMotionActive || !Project_J::WeaponMotion::GetValidationFailure(MotionKeys, PrimaryGripIKAlpha,
		SecondaryGripIKAlpha, MotionDurationSeconds, EntryBlendSeconds, ExitBlendSeconds).IsNone())
	{
		return;
	}

	bool bKeysMatch = MotionKeys.Num() == ActiveMotionKeys.Num();
	for (int32 Index = 0; bKeysMatch && Index < MotionKeys.Num(); ++Index)
	{
		bKeysMatch = FMath::IsNearlyEqual(MotionKeys[Index].NormalizedTime, ActiveMotionKeys[Index].NormalizedTime) &&
			MotionKeys[Index].RelativeTransform.Equals(ActiveMotionKeys[Index].RelativeTransform);
	}

	const float ClampedPrimaryAlpha = FMath::Clamp(PrimaryGripIKAlpha, 0.0f, 1.0f);
	const float ClampedSecondaryAlpha = FMath::Clamp(SecondaryGripIKAlpha, 0.0f, 1.0f);
	const float ClampedDuration = FMath::Max(MotionDurationSeconds, 0.0f);
	const float ClampedEntryBlend = FMath::Max(EntryBlendSeconds, 0.0f);
	const float ClampedExitBlend = FMath::Max(ExitBlendSeconds, 0.0f);
	if (!bKeysMatch || !FMath::IsNearlyEqual(ClampedPrimaryAlpha, ActivePrimaryGripIKAlpha) || !FMath::IsNearlyEqual(ClampedSecondaryAlpha, ActiveSecondaryGripIKAlpha) ||
		!FMath::IsNearlyEqual(ClampedDuration, ActiveMotionDurationSeconds) || !FMath::IsNearlyEqual(ClampedEntryBlend, ActiveEntryBlendSeconds) || !FMath::IsNearlyEqual(ClampedExitBlend, ActiveExitBlendSeconds))
	{
		ActiveMotionKeys = MotionKeys;
		ActivePrimaryGripIKAlpha = ClampedPrimaryAlpha;
		ActiveSecondaryGripIKAlpha = ClampedSecondaryAlpha;
		ActiveMotionDurationSeconds = ClampedDuration;
		ActiveEntryBlendSeconds = ClampedEntryBlend;
		ActiveExitBlendSeconds = ClampedExitBlend;
		LastMotionEvaluationFrame = MAX_uint64;
	}
}

void UProject_JWeaponPresentationComponent::BeginGroundContact()
{
	// Notify states on separate Montage tracks can begin in either order.
	// Retain the count until the matching Weapon Motion state becomes active.
	++GroundContactStateCount;
}

void UProject_JWeaponPresentationComponent::EndGroundContact()
{
	GroundContactStateCount = FMath::Max(0, GroundContactStateCount - 1);
}

uint64 UProject_JWeaponPresentationComponent::BeginGroundContactNotify()
{
	if (bEndingPlay || IsBeingDestroyed()) return 0;
	const uint64 Token = ++NextGroundContactNotifyToken;
	GroundContactNotifyTokens.Add(Token);
	return Token;
}

void UProject_JWeaponPresentationComponent::EndGroundContactNotify(uint64 Token)
{
	GroundContactNotifyTokens.Remove(Token);
}

void UProject_JWeaponPresentationComponent::BeginTwoHandGrip(float SecondaryIKAlpha, float PrimaryIKAlpha, bool bOverridePrimaryIK)
{
	BeginTwoHandGripNotify(INDEX_NONE, SecondaryIKAlpha, PrimaryIKAlpha, bOverridePrimaryIK);
}

void UProject_JWeaponPresentationComponent::EndTwoHandGrip()
{
	EndTwoHandGripNotify(INDEX_NONE);
}

void UProject_JWeaponPresentationComponent::BeginTwoHandGripNotify(int32 NotifyInstanceID, float SecondaryIKAlpha,
	float PrimaryIKAlpha, bool bOverridePrimaryIK, EProject_JOffHandReachMode ReachModeOverride)
{
	check(IsInGameThread());
	const int32 Existing = NotifyInstanceID == INDEX_NONE ? INDEX_NONE
		: TwoHandGripRequests.IndexOfByPredicate([NotifyInstanceID](const FTwoHandGripRequest& Request)
			{ return Request.NotifyInstanceID == NotifyInstanceID; });
	FTwoHandGripRequest& Request = Existing == INDEX_NONE ? TwoHandGripRequests.AddDefaulted_GetRef() : TwoHandGripRequests[Existing];
	Request.NotifyInstanceID = NotifyInstanceID;
	Request.SecondaryAlpha = FMath::IsFinite(SecondaryIKAlpha) ? FMath::Clamp(SecondaryIKAlpha, 0.0f, 1.0f) : 0.0f;
	Request.PrimaryAlpha = FMath::IsFinite(PrimaryIKAlpha) ? FMath::Clamp(PrimaryIKAlpha, 0.0f, 1.0f) : 0.0f;
	Request.bOverridePrimary = bOverridePrimaryIK;
	Request.ReachMode = ReachModeOverride;
	UpdateGripTargets();
	LogGripTraceEvent(TEXT("TwoHandGripBegin"));
}

void UProject_JWeaponPresentationComponent::EndTwoHandGripNotify(int32 NotifyInstanceID)
{
	check(IsInGameThread());
	const int32 Index = TwoHandGripRequests.FindLastByPredicate([NotifyInstanceID](const FTwoHandGripRequest& Request)
		{ return Request.NotifyInstanceID == NotifyInstanceID; });
	if (Index != INDEX_NONE)
	{
		TwoHandGripRequests.RemoveAt(Index);
		UpdateGripTargets();
		LogGripTraceEvent(TEXT("TwoHandGripEnd"));
	}
}

void UProject_JWeaponPresentationComponent::UpdateIndependentMotion(float DeltaTime, const USkeletalMeshComponent* MotionSource)
{
	if (!FMath::IsFinite(DeltaTime) || DeltaTime < 0.f) return;
	// Source notifies can dispatch after a direct post process has consumed its
	// goals. Keep the committed motion for that pose; the new intent is evaluated
	// at the next animation pull.
	if (AnimationGripTargetsFrame == GFrameCounter) return;
	if (bAutoAttackMotionActive && ActiveMotionDurationSeconds > UE_KINDA_SMALL_NUMBER)
	{
		ActiveMotionNormalizedTime = FMath::Clamp(ActiveMotionNormalizedTime +
			FMath::Max(DeltaTime, 0.0f) / ActiveMotionDurationSeconds, 0.0f, 1.0f);
	}
	const UProject_JWeaponPresentationProfile* PresentationProfile = GetCurrentPresentationProfile();
	USceneComponent* WeaponRoot = SpawnedWeapon ? SpawnedWeapon->GetRootComponent() : nullptr;
	if (!PresentationProfile || !PresentationProfile->MotionPresentation.bSupportsIndependentMotion || !WeaponRoot)
	{
		EndIndependentMotion();
		return;
	}

	const APawn* OwnerCharacter = Cast<APawn>(GetOwner());
	const auto* CharacterMesh = MotionSource ? MotionSource : Project_J::Movement::FindPoseSource(OwnerCharacter);
	if (!CharacterMesh || !CharacterMesh->DoesSocketExist(PresentationProfile->DrawnSocketName))
	{
		EndIndependentMotion();
		return;
	}
	const FTransform SourceSocketWorld = CharacterMesh->GetSocketTransform(PresentationProfile->DrawnSocketName, RTS_World);
	if (SourceSocketWorld.ContainsNaN() || !SourceSocketWorld.IsRotationNormalized() || ActiveMotionEntryWorld.ContainsNaN()) return;
	const bool bContactHandoff = PresentationProfile->MotionPresentation.bUseContactHandoff;
	const USkeletalMeshComponent* ReturnMesh = ActiveMotionReturnMesh.Get();
	// A direct-body FK attack already animates the outgoing hand and the
	// source socket on the same pose. A frozen entry transform lets the
	// blade lag behind that hand while it accelerates into the montage.
	const bool bLiveEntry = bContactHandoff && bAutoAttackMotionActive && ActiveMotionKeys.IsEmpty()
		&& ActivePrimaryGripIKAlpha <= UE_SMALL_NUMBER && ReturnMesh == CharacterMesh;
	FTransform ReturnSocketWorld = SourceSocketWorld;
	if ((!bContactHandoff || bLiveEntry) && ReturnMesh && !ActiveMotionReturnSocket.IsNone())
	{
		if (ReturnMesh == CharacterMesh && ActiveMotionReturnSocket == PresentationProfile->DrawnSocketName)
			ReturnSocketWorld = ActiveMotionReturnRelative * SourceSocketWorld;
		else if (ReturnMesh->DoesSocketExist(ActiveMotionReturnSocket))
			ReturnSocketWorld = ActiveMotionReturnRelative * ReturnMesh->GetSocketTransform(ActiveMotionReturnSocket, RTS_World);
	}
	const FTransform EntryWorld = bLiveEntry ? ReturnSocketWorld : ActiveMotionEntryWorld;
	auto EvaluateWorld = [&](const FVector& Correction)
	{
		return bContactHandoff
			? Project_J::WeaponMotion::EvaluateContactDrivenWorldTransform(ActiveMotionKeys,
				ActiveMotionNormalizedTime, ActiveMotionDurationSeconds, ActiveEntryBlendSeconds,
				SourceSocketWorld, EntryWorld, Correction)
			: Project_J::WeaponMotion::EvaluatePresentationWorldTransform(ActiveMotionKeys,
				ActiveMotionNormalizedTime, ActiveMotionDurationSeconds, ActiveEntryBlendSeconds, ActiveExitBlendSeconds,
				SourceSocketWorld, ReturnSocketWorld, Correction);
	};
	const FTransform UncorrectedWorld = EvaluateWorld(FVector::ZeroVector);
	const FTransform UncorrectedRelative = UncorrectedWorld.GetRelativeTransform(SourceSocketWorld);
	if (UncorrectedWorld.ContainsNaN() || UncorrectedRelative.ContainsNaN()) return;
	// Compare with the live transform, not the previous authored key. Parent
	// motion, a corrected pose or an external edit can invalidate equal keys.
	auto ApplyPose = [WeaponRoot](const FTransform& Relative, const FTransform& World)
	{
		if (WeaponRoot->GetRelativeTransform().Equals(Relative, UE_SMALL_NUMBER) &&
			WeaponRoot->GetComponentTransform().Equals(World, UE_SMALL_NUMBER) &&
			!WeaponRoot->IsSimulatingPhysics()) return;
		WeaponRoot->SetRelativeTransform(Relative, false, nullptr, ETeleportType::TeleportPhysics);
	};
	ApplyPose(UncorrectedRelative, UncorrectedWorld);

	FVector GroundCorrectionComponentSpace = FVector::ZeroVector;
	if ((GroundContactStateCount > 0 || !GroundContactNotifyTokens.IsEmpty()) && TryGetGroundCorrection(DeltaTime, GroundCorrectionComponentSpace))
	{
		const FVector GroundCorrectionWorld = CharacterMesh->GetComponentTransform().TransformVectorNoScale(GroundCorrectionComponentSpace);
		const FTransform CorrectedWorld = EvaluateWorld(GroundCorrectionWorld);
		const FTransform CorrectedRelative = CorrectedWorld.GetRelativeTransform(SourceSocketWorld);
		if (!CorrectedWorld.ContainsNaN() && !CorrectedRelative.ContainsNaN())
			ApplyPose(CorrectedRelative, CorrectedWorld);
	}

	UpdateGripTargets();
}

void UProject_JWeaponPresentationComponent::InvalidateSocketComponentCache()
{
	CachedSocketComponents.Reset();
	MissingSocketNames.Reset();
	CachedPrimaryGripSocket = NAME_None;
	CachedSecondaryGripSocket = NAME_None;
}

void UProject_JWeaponPresentationComponent::UpdateSocketComponentCache()
{
	InvalidateSocketComponentCache();

	if (!SpawnedWeapon)
	{
		return;
	}

	const UProject_JWeaponPresentationProfile* PresentationProfile = GetCurrentPresentationProfile();
	if (!PresentationProfile)
	{
		return;
	}

	const FProject_JWeaponMotionPresentation& Motion = PresentationProfile->MotionPresentation;
	CachedPrimaryGripSocket = Motion.PrimaryGripSocketName.IsNone() ? TEXT("WeaponGrip_R") : Motion.PrimaryGripSocketName;
	CachedSecondaryGripSocket = Motion.bEnableSecondaryGripContact
		? (Motion.SecondaryGripSocketName.IsNone() ? FName(TEXT("WeaponGrip_L")) : Motion.SecondaryGripSocketName) : NAME_None;

	FindWeaponSocketComponent(CachedPrimaryGripSocket);
	if (!CachedSecondaryGripSocket.IsNone()) { FindWeaponSocketComponent(CachedSecondaryGripSocket); }
}

void UProject_JWeaponPresentationComponent::UpdateGripTargets()
{
	if (!SpawnedWeapon)
	{
		return;
	}

	const UProject_JWeaponPresentationProfile* PresentationProfile = GetCurrentPresentationProfile();
	if (!PresentationProfile)
	{
		return;
	}

	const FProject_JWeaponMotionPresentation& Motion = PresentationProfile->MotionPresentation;
	const FName PrimarySocket = Motion.PrimaryGripSocketName.IsNone() ? TEXT("WeaponGrip_R") : Motion.PrimaryGripSocketName;
	const FName SecondarySocket = Motion.bEnableSecondaryGripContact
		? (Motion.SecondaryGripSocketName.IsNone() ? FName(TEXT("WeaponGrip_L")) : Motion.SecondaryGripSocketName) : NAME_None;
	if (CachedPrimaryGripSocket != PrimarySocket || CachedSecondaryGripSocket != SecondarySocket)
	{
		UpdateSocketComponentCache();
	}

	GripTargets.bHasPrimaryGrip = FindWeaponSocketTransform(PrimarySocket, GripTargets.PrimaryGripWorldTransform);
	GripTargets.SecondaryGripWorldTransform = FTransform::Identity;
	GripTargets.bHasSecondaryGrip = !SecondarySocket.IsNone() && FindWeaponSocketTransform(SecondarySocket, GripTargets.SecondaryGripWorldTransform);
	GripTargets.DriveMode = bIndependentMotionActive ? EProject_JWeaponGripDriveMode::AuthoredWeaponMotion
		: EProject_JWeaponGripDriveMode::BodySocket;
	GripTargets.bHasPrimaryHandSpaceGrip = false;
	GripTargets.bPrimaryIKSuppressedByAttachment = false;
	GripTargets.bContactRecovery = false;
	GripTargets.SourcePoseBone = NAME_None;
	GripTargets.PrimaryGripInSourcePose = GripTargets.SecondaryGripInSourcePose = FTransform::Identity;
	GripTargets.PrimaryHandBoneName = NAME_None;
	GripTargets.SecondaryGripInPrimaryHandSpace = FTransform::Identity;
	const bool bWeaponDrawn = IsWeaponDrawn();
	bool bHandDrivenAttachment = false;
	if (!bIndependentMotionActive && bWeaponDrawn)
	{
		const APawn* Character = Cast<APawn>(GetOwner());
		const USceneComponent* WeaponRoot = SpawnedWeapon->GetRootComponent();
		const USkeletalMeshComponent* AttachMesh = WeaponRoot
			? Cast<USkeletalMeshComponent>(WeaponRoot->GetAttachParent()) : nullptr;
		if (Character && AttachMesh && (AttachMesh != Project_J::Movement::FindPoseSource(Character) || bPrimaryContactAttachment))
		{
			bHandDrivenAttachment = true;
			GripTargets.DriveMode = EProject_JWeaponGripDriveMode::PrimaryHand;
			const FName HandBone = AttachMesh->GetSocketBoneName(WeaponRoot->GetAttachSocketName());
			if (GripTargets.bHasSecondaryGrip && !HandBone.IsNone() && AttachMesh->GetBoneIndex(HandBone) != INDEX_NONE)
			{
				GripTargets.PrimaryHandBoneName = HandBone;
				GripTargets.SecondaryGripInPrimaryHandSpace = GripTargets.SecondaryGripWorldTransform.GetRelativeTransform(
					AttachMesh->GetBoneTransform(HandBone, RTS_World));
				GripTargets.bHasPrimaryHandSpaceGrip = true;
			}
		}
	}

	if (bIndependentMotionActive)
	{
		GripTargets.PrimaryIKAlpha = GripTargets.bHasPrimaryGrip ? ActivePrimaryGripIKAlpha : 0.0f;
		GripTargets.SecondaryIKAlpha = GripTargets.bHasSecondaryGrip ? ActiveSecondaryGripIKAlpha : 0.0f;
	}
	else
	{
		if (bWeaponDrawn)
		{
			GripTargets.PrimaryIKAlpha = GripTargets.bHasPrimaryGrip ? Motion.DefaultDrawnPrimaryIKAlpha : 0.0f;
			GripTargets.SecondaryIKAlpha = GripTargets.bHasSecondaryGrip ? Motion.DefaultDrawnSecondaryIKAlpha : 0.0f;
		}
		else
		{
			GripTargets.PrimaryIKAlpha = GripTargets.bHasPrimaryGrip ? Motion.DefaultSheathedPrimaryIKAlpha : 0.0f;
			GripTargets.SecondaryIKAlpha = GripTargets.bHasSecondaryGrip ? Motion.DefaultSheathedSecondaryIKAlpha : 0.0f;
		}
	}

	// Hand-contact windows are orthogonal to weapon trajectory ownership. Apply
	// the latest surviving window after the source/Motion/default base alphas.
	GripTargets.SecondaryReachMode = EProject_JOffHandReachMode::UseProfileDefault;
	if (bWeaponDrawn && !TwoHandGripRequests.IsEmpty())
	{
		const FTwoHandGripRequest& Request = TwoHandGripRequests.Last();
		GripTargets.SecondaryIKAlpha = GripTargets.bHasSecondaryGrip ? Request.SecondaryAlpha : 0.0f;
		GripTargets.SecondaryReachMode = Request.ReachMode;
		if (Request.bOverridePrimary) { GripTargets.PrimaryIKAlpha = GripTargets.bHasPrimaryGrip ? Request.PrimaryAlpha : 0.0f; }
	}

	// When the weapon is attached to the rendered hand, solving that same hand
	// back toward a socket on the weapon creates a feedback loop. Independent
	// weapon motion has its own authored target and remains unaffected.
	if (bHandDrivenAttachment && (bPrimaryContactAttachment || !Motion.bAllowPrimaryIKOnVisualAttachment))
	{
		GripTargets.PrimaryIKAlpha = 0.0f;
		GripTargets.bPrimaryIKSuppressedByAttachment = true;
	}
	if (bContactRecoveryActive && ContactRecoveryMesh.IsValid())
	{
		// Never sample the primary target from the weapon that follows this hand.
		GripTargets.PrimaryGripWorldTransform = ContactRecoveryGripComponent * ContactRecoveryMesh->GetComponentTransform();
		if (const USkeletalMeshComponent* SourceMesh = ContactRecoverySourceMesh.Get();
			ContactRecoverySourceInstanceID != INDEX_NONE && SourceMesh && SourceMesh->DoesSocketExist(ContactRecoverySourceSocket))
		{
			GripTargets.PrimaryGripWorldTransform = ContactRecoveryGripInSourceSocket *
				SourceMesh->GetSocketTransform(ContactRecoverySourceSocket, RTS_World);
		}
		GripTargets.PrimaryIKAlpha = ContactRecoveryPrimaryAlpha * (1.0f - ContactRecoveryAlpha);
		GripTargets.SecondaryIKAlpha = GripTargets.bHasSecondaryGrip
			? FMath::Lerp(ContactRecoverySecondaryAlpha, GripTargets.SecondaryIKAlpha, ContactRecoveryAlpha) : 0.0f;
		GripTargets.bPrimaryIKSuppressedByAttachment = false;
		GripTargets.bContactRecovery = true;
		GripTargets.DriveMode = EProject_JWeaponGripDriveMode::ContactRecovery;
	}
	if (bIndependentMotionActive || bContactRecoveryActive)
	{
		const APawn* Character = Cast<APawn>(GetOwner());
		const USkeletalMeshComponent* Source = Project_J::Movement::FindPoseSource(Character);
		const USkeletalMeshSocket* Socket = Source ? Source->GetSocketByName(PresentationProfile->DrawnSocketName) : nullptr;
		const FName Bone = Socket ? Socket->BoneName : NAME_None;
		const auto* ContactController=Project_J::Animation::FindBodyContactController(Source);
		const auto Calibration = ContactController ? ContactController->GetHandGripCalibration()
			: Project_J::Animation::ResolveHandGripCalibration(Character, nullptr);
		auto InArm = [Source, Bone](const FProject_JGripArmBones& Arm)
		{
			return !Arm.Shoulder.IsNone() && (Bone == Arm.Shoulder || Source->BoneIsChildOf(Bone, Arm.Shoulder));
		};
		// Never derive a direct body's source trajectory from either solved arm.
		// The independent marker is authored upstream of contact/secondary work.
		if (Source && !Calibration.PrimaryArm.Shoulder.IsNone() &&
			Source->GetBoneIndex(Calibration.PrimaryArm.Shoulder) != INDEX_NONE &&
			Source->GetBoneIndex(Bone) != INDEX_NONE && !InArm(Calibration.PrimaryArm) && !InArm(Calibration.SecondaryArm))
		{
			const FTransform Anchor = Source->GetBoneTransform(Bone, RTS_World);
			if (Project_J::Animation::IsPositiveUniformContactScale(Anchor.GetScale3D()))
			{
				GripTargets.SourcePoseBone = Bone;
				GripTargets.PrimaryGripInSourcePose = GripTargets.PrimaryGripWorldTransform.GetRelativeTransform(Anchor);
				GripTargets.SecondaryGripInSourcePose = GripTargets.SecondaryGripWorldTransform.GetRelativeTransform(Anchor);
			}
		}
	}
}

void UProject_JWeaponPresentationComponent::SetActiveAttackPresentation(const FGameplayTag AttackTag)
{
	if (ActiveAttackPresentationTag == AttackTag)
	{
		return;
	}
	ActiveAttackPresentationTag = AttackTag;
	LogGripTraceEvent(AttackTag.IsValid() ? TEXT("AttackSet") : TEXT("AttackCleared"));
	ResolvedAttackPresentationTag = FGameplayTag();
	ResolvedAttackStyle.Reset();
	ResolvedAttackDefinition.Reset();
	if (!AttackTag.IsValid() && bIndependentMotionActive)
	{
		EndIndependentMotion();
	}
	UpdateTickState();
}

bool UProject_JWeaponPresentationComponent::IsWeaponDrawn() const
{
	if (const auto* Weapon = Cast<AProject_JWeaponPresentationActor>(SpawnedWeapon))
	{
		return Weapon->IsPresentationDrawn();
	}
	return CurrentPresentationSocket == EProject_JWeaponPresentationSocket::Drawn;
}

const UProject_JAttackDefinition* UProject_JWeaponPresentationComponent::ResolveMotionAttack(
	const UProject_JWeaponPresentationProfile* Profile)
{
	if (!Profile || !Profile->MotionPresentation.bSupportsIndependentMotion) return nullptr;
	const AProject_JPlayerCharacter* Player = Cast<AProject_JPlayerCharacter>(GetOwner());
	const AProject_JBaseCharacter* Base = Cast<AProject_JBaseCharacter>(GetOwner());
	const UProject_JCombatStyleDefinition* Style = Player ? Player->GetCombatStyleDefinition()
		: (PresentationCombatStyle ? PresentationCombatStyle.Get() : (Base ? Base->GetClassCombatStyleDefinition() : nullptr));
	if (!Style) return nullptr;
	if (ResolvedAttackPresentationTag != ActiveAttackPresentationTag || ResolvedAttackStyle.Get() != Style)
	{
		ResolvedAttackPresentationTag = ActiveAttackPresentationTag;
		ResolvedAttackStyle = Style;
		const UProject_JAttackSet* AttackSet = Style->GetRuntimeAttackSet();
		ResolvedAttackDefinition = AttackSet ? AttackSet->FindAttack(ActiveAttackPresentationTag) : nullptr;
	}
	const UProject_JAttackDefinition* Attack = ResolvedAttackDefinition.Get();
	return Attack && Attack->bMontageDriven && Attack->Montage &&
		Attack->WeaponDrive != EProject_JAttackWeaponDrive::VisualHand &&
		(Attack->WeaponDrive != EProject_JAttackWeaponDrive::WeaponDefault || Profile->MotionPresentation.bSourceDrivenMontageAttacks)
		? Attack : nullptr;
}

const USkeletalMeshComponent* UProject_JWeaponPresentationComponent::GetAutoAttackMotionSettings(float& OutPrimaryAlpha, float& OutSecondaryAlpha)
{
	if (!bCombatPresentationActive || !ActiveAttackPresentationTag.IsValid() || !SpawnedWeapon || !IsWeaponDrawn())
	{
		return nullptr;
	}
	const auto* Profile = GetCurrentPresentationProfile();
	const auto* Attack = ResolveMotionAttack(Profile);
	if (!Attack) return nullptr;
	const APawn* Character = Cast<APawn>(GetOwner());
	const auto* Source = Project_J::Movement::FindPoseSource(Character);
	UAnimInstance* Anim = Source ? Source->GetAnimInstance() : nullptr;
	const auto* Instance = Anim ? Anim->GetActiveInstanceForMontage(Attack->Montage) : nullptr;
	if (!Instance) return nullptr;
	AutoAttackSourceAnim = Anim;
	AutoAttackSourceInstanceID = Instance->GetInstanceID();
	OutPrimaryAlpha = Attack->bOverrideGripIK ? FMath::Clamp(Attack->PrimaryGripIKAlpha, 0.0f, 1.0f)
		: Profile->MotionPresentation.DefaultAttackPrimaryIKAlpha;
	OutSecondaryAlpha = Attack->bOverrideGripIK ? FMath::Clamp(Attack->SecondaryGripIKAlpha, 0.0f, 1.0f)
		: Profile->MotionPresentation.DefaultAttackSecondaryIKAlpha;
	return Source;
}

const USkeletalMeshComponent* UProject_JWeaponPresentationComponent::RefreshAttackMotion()
{
	if (bNotifyOwnsMotion)
	{
		return nullptr;
	}
	float PrimaryAlpha = 0.0f;
	float SecondaryAlpha = 0.0f;
	const auto* Source = GetAutoAttackMotionSettings(PrimaryAlpha, SecondaryAlpha);
	if (!Source)
	{
		if (bAutoAttackMotionActive)
		{
			EndIndependentMotion();
		}
		return nullptr;
	}
	if (!bAutoAttackMotionActive)
	{
		const UProject_JWeaponPresentationProfile* Profile = GetCurrentPresentationProfile();
		const float EntrySeconds = Profile ? FMath::Max(0.0f, Profile->MotionPresentation.AttackEntryBlendSeconds) : 0.0f;
		if (BeginIndependentMotion({}, PrimaryAlpha, SecondaryAlpha, EntrySeconds, EntrySeconds, 0.0f))
		{
			bNotifyOwnsMotion = false;
			bAutoAttackMotionActive = true;
			LogGripTraceEvent(TEXT("AutoAttackBegin"));
		}
		// Attachment changes may have dispatched callbacks. Resolve again
		// after a transition, even when it began and ended in one frame.
		return nullptr;
	}
	ActivePrimaryGripIKAlpha = PrimaryAlpha;
	ActiveSecondaryGripIKAlpha = SecondaryAlpha;
	return Source;
}

bool UProject_JWeaponPresentationComponent::FindWeaponSocketTransform(FName SocketName, FTransform& OutWorldTransform) const
{
	if (!SpawnedWeapon || SocketName.IsNone())
	{
		return false;
	}

	if (USceneComponent* Component = FindWeaponSocketComponent(SocketName))
	{
		OutWorldTransform = Component->GetSocketTransform(SocketName, RTS_World);
		return true;
	}
	return false;
}

USceneComponent* UProject_JWeaponPresentationComponent::FindWeaponSocketComponent(FName SocketName) const
{
	if (!SpawnedWeapon || SocketName.IsNone() || MissingSocketNames.Contains(SocketName))
	{
		return nullptr;
	}
	if (const TWeakObjectPtr<USceneComponent>* Cached = CachedSocketComponents.Find(SocketName))
	{
		if (USceneComponent* Component = Cached->Get())
		{
			return Component;
		}
		CachedSocketComponents.Remove(SocketName);
	}

	TInlineComponentArray<USceneComponent*> SceneComponents(SpawnedWeapon);
	SpawnedWeapon->GetComponents(SceneComponents);
	for (USceneComponent* Component : SceneComponents)
	{
		if (Component && Component->DoesSocketExist(SocketName))
		{
			CachedSocketComponents.Add(SocketName, Component);
			return Component;
		}
	}
	MissingSocketNames.Add(SocketName);
	return nullptr;
}

bool UProject_JWeaponPresentationComponent::GetWeaponSocketTransform(FName SocketName, FTransform& OutWorldTransform) const
{
	return FindWeaponSocketTransform(SocketName, OutWorldTransform);
}

USceneComponent* UProject_JWeaponPresentationComponent::GetWeaponVFXAttachmentComponent(const FName SocketName) const
{
	if (!SpawnedWeapon)
	{
		return nullptr;
	}

	if (USceneComponent* Component = FindWeaponSocketComponent(SocketName))
	{
		return Component;
	}

	return SpawnedWeapon->GetRootComponent();
}

bool UProject_JWeaponPresentationComponent::TryGetGroundCorrection(float DeltaTime, FVector& OutComponentSpaceCorrection)
{
	OutComponentSpaceCorrection = FVector::ZeroVector;
	const UProject_JWeaponPresentationProfile* PresentationProfile = GetCurrentPresentationProfile();
	APawn* OwnerCharacter = Cast<APawn>(GetOwner());
	USkeletalMeshComponent* CharacterMesh = OwnerCharacter ? Project_J::Movement::FindPoseSource(OwnerCharacter) : nullptr;
	UWorld* World = GetWorld();
	if (!PresentationProfile || !CharacterMesh || !World)
	{
		return false;
	}

	const FProject_JWeaponGroundContactSettings& Settings = PresentationProfile->MotionPresentation.GroundContact;
	if (!Settings.bEnableGroundContact || !Settings.GetValidationFailure().IsNone() ||
		(Settings.bOnlyTraceWhenRecentlyRendered && !CharacterMesh->WasRecentlyRendered(Settings.RecentlyRenderedToleranceSeconds)))
	{
		return false;
	}

	FVector WorldCorrection = FVector::ZeroVector;
	const auto TryProbeCorrection = [this, OwnerCharacter, World, &Settings, &WorldCorrection](FName ProbeSocketName)
	{
		FTransform ProbeTransform;
		if (ProbeSocketName.IsNone() || !FindWeaponSocketTransform(ProbeSocketName, ProbeTransform))
		{
			return false;
		}

		const FVector ProbeLocation = ProbeTransform.GetLocation();
		const FVector TraceStart = ProbeLocation + FVector::UpVector * Settings.TraceStartHeight;
		const FVector TraceEnd = ProbeLocation - FVector::UpVector * Settings.TraceLength;
		if (TraceStart.ContainsNaN() || TraceEnd.ContainsNaN()) { return false; }
		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WeaponGroundContact), false, OwnerCharacter);
		QueryParams.AddIgnoredActor(SpawnedWeapon);

		FHitResult Hit;
		if (World->LineTraceSingleByChannel(Hit, TraceStart, TraceEnd, Settings.TraceChannel, QueryParams))
		{
			WorldCorrection = Hit.ImpactPoint + Hit.ImpactNormal * Settings.SurfaceClearance - ProbeLocation;
			return true;
		}

		return false;
	};

	// A sword is a rigid visual: averaging two distant contacts pulls a slanted
	// blade away from its intended tip. Primary is the authored contact point;
	// secondary is a migration/fallback socket only.
	if (!TryProbeCorrection(Settings.PrimaryProbeSocketName) && !TryProbeCorrection(Settings.SecondaryProbeSocketName))
	{
		SmoothedGroundCorrectionComponentSpace = FVector::ZeroVector;
		return false;
	}

	WorldCorrection = WorldCorrection.GetClampedToMaxSize(Settings.MaxTranslationCorrection);

	const FVector TargetComponentSpaceCorrection = CharacterMesh->GetComponentTransform().InverseTransformVectorNoScale(WorldCorrection);
	SmoothedGroundCorrectionComponentSpace = FMath::VInterpTo(
		SmoothedGroundCorrectionComponentSpace,
		TargetComponentSpaceCorrection,
		DeltaTime,
		Settings.CorrectionInterpolationSpeed);
	OutComponentSpaceCorrection = SmoothedGroundCorrectionComponentSpace;
	return true;
}

void UProject_JWeaponPresentationComponent::UpdateTickState()
{
	const bool bEnable = CanCreatePresentation() &&
		(bRetryBudget || bIndependentMotionActive || bContactRecoveryActive ||
		 (SpawnedWeapon && (Project_J::WeaponPresentation::IsGripTraceEnabled() ||
			Project_J::WeaponPresentation::IsDebugEnabled() ||
			(ActiveAttackPresentationTag.IsValid() && ResolveMotionAttack(GetCurrentPresentationProfile())))));
	if (IsComponentTickEnabled() != bEnable) SetComponentTickEnabled(bEnable);
}

const UProject_JWeaponPresentationProfile* UProject_JWeaponPresentationComponent::GetCurrentPresentationProfile() const
{
	const AProject_JPlayerCharacter* PlayerCharacter = Cast<AProject_JPlayerCharacter>(GetOwner());
	// A player's replicated equipment configuration is the source of truth.
	// Other owners (including isolated presentation fixtures) may keep their
	// explicitly applied profile until a replacement is supplied.
	return PlayerCharacter ? PlayerCharacter->GetCurrentWeaponPresentationProfile()
		: (OwnerPresentationProfile ? OwnerPresentationProfile.Get() : AppliedProfile.Get());
}

FProject_JWeaponGripTargets UProject_JWeaponPresentationComponent::GetWeaponGripTargets()
{
	if (!bIndependentMotionActive && SpawnedWeapon)
	{
		UpdateGripTargets();
	}
	return GripTargets;
}

FProject_JWeaponGripTargets UProject_JWeaponPresentationComponent::GetWeaponGripTargetsForAnimation(float DeltaSeconds)
{
	check(IsInGameThread());
	if (bAttachmentRefreshRequested && !bIndependentMotionActive && !bContactRecoveryActive) { RefreshPresentation(); }
	if (AnimationGripTargetsFrame == GFrameCounter) return AnimationGripTargets;
	// Turning diagnostics on in Idle must wake the existing late sample tick.
	if (Project_J::WeaponPresentation::IsGripTraceEnabled() && !IsComponentTickEnabled()) { UpdateTickState(); }
	const auto* MotionSource = RefreshAttackMotion();
	if (bIndependentMotionActive && LastMotionEvaluationFrame != GFrameCounter)
	{
		UpdateIndependentMotion(DeltaSeconds, MotionSource);
		LastMotionEvaluationFrame = GFrameCounter;
	}
	else if (!bIndependentMotionActive && SpawnedWeapon)
	{
		if (bContactRecoveryActive && GetWorld()) { UpdateContactRecovery(GetWorld()->GetTimeSeconds()); }
		UpdateGripTargets();
	}
	AnimationGripTargets = GripTargets;
	AnimationGripTargetsFrame = GFrameCounter;
	return AnimationGripTargets;
}

void UProject_JWeaponPresentationComponent::RegisterBodyAnimInstance(UProject_JBodyAnimInstance* InAnimInstance)
{
	if (InAnimInstance)
	{
		RegisteredBodyAnimInstances.AddUnique(InAnimInstance);
		// NativeInitialize may precede assignment to Mesh->AnimScriptInstance.
		// Resolve the new body override on the next animation pull, not recursively here.
		bAttachmentRefreshRequested = true;

		if (SpawnedWeapon)
		{
			const UProject_JWeaponPresentationProfile* Profile = GetCurrentPresentationProfile();
			const FName PrimarySocket = Profile ? Profile->MotionPresentation.PrimaryGripSocketName : TEXT("WeaponGrip_R");
			InAnimInstance->UpdateWeaponTarget(SpawnedWeapon->GetRootComponent(), PrimarySocket);
		}
	}
}

void UProject_JWeaponPresentationComponent::UnregisterBodyAnimInstance(UProject_JBodyAnimInstance* InAnimInstance)
{
	RegisteredBodyAnimInstances.Remove(InAnimInstance);
}

void UProject_JWeaponPresentationComponent::NotifyWeaponTargetChanged(USceneComponent* InWeaponComponent)
{
	const UProject_JWeaponPresentationProfile* Profile = GetCurrentPresentationProfile();
	const FName PrimarySocket = Profile ? Profile->MotionPresentation.PrimaryGripSocketName : TEXT("WeaponGrip_R");

	for (auto It = RegisteredBodyAnimInstances.CreateIterator(); It; ++It)
	{
		if (UProject_JBodyAnimInstance* AnimInst = It->Get())
		{
			AnimInst->UpdateWeaponTarget(InWeaponComponent, PrimarySocket);
		}
		else
		{
			It.RemoveCurrent();
		}
	}

	if (RegisteredBodyAnimInstances.IsEmpty())
	{
		if (const APawn* OwnerChar = Cast<APawn>(GetOwner()))
		{
			if (const auto* Mesh = Project_J::Movement::FindPoseSource(OwnerChar))
			{
				auto* Body = Project_J::Animation::FindBodyContactController(Mesh);
				if (IsValid(Body) && Body->IsInitialized())
				{
					Body->UpdateWeaponTarget(InWeaponComponent, PrimarySocket);
				}
			}
		}
	}
}

