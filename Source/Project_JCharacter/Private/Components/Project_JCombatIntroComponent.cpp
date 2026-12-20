#include "Components/Project_JCombatIntroComponent.h"
#include "GameFramework/Pawn.h"
#include "Movement/Project_JMovementQueries.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"

void UProject_JCombatIntroComponent::BeginPlay()
{
	bEndingPlay = false;
	Super::BeginPlay();
}

UProject_JCombatIntroComponent::UProject_JCombatIntroComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UProject_JCombatIntroComponent::PublishState()
{
	bIsPlayingIntro = IsPlayingIntro();
	OnTransitionStateChanged.Broadcast();
}

void UProject_JCombatIntroComponent::ClearPendingCombatMode()
{
	bPendingCombatMode = false;
	PublishState();
}

bool UProject_JCombatIntroComponent::PlayIntro(APawn& CharacterOwner, UAnimMontage* Montage, float PlayRate)
{
	return PlayTransition(CharacterOwner, Montage, PlayRate, EProject_JCombatTransitionPhase::Drawing);
}

bool UProject_JCombatIntroComponent::PlayOutro(APawn& CharacterOwner, UAnimMontage* Montage, float PlayRate)
{
	return PlayTransition(CharacterOwner, Montage, PlayRate, EProject_JCombatTransitionPhase::Sheathing);
}

bool UProject_JCombatIntroComponent::PlayTransition(APawn& CharacterOwner, UAnimMontage* Montage, float PlayRate, EProject_JCombatTransitionPhase NewPhase)
{
	if (bEndingPlay || !Montage || Phase != EProject_JCombatTransitionPhase::Idle || !FMath::IsFinite(PlayRate) || PlayRate <= 0) { return false; }
	auto* Anim = Project_J::Movement::FindPoseSource(&CharacterOwner) ? Project_J::Movement::FindPoseSource(&CharacterOwner)->GetAnimInstance() : nullptr;
	if (!Anim) { return false; }
	const uint64 BeforePlay = TransitionRevision;
	if (Anim->Montage_Play(Montage, PlayRate) <= 0) { return false; }
	// Montage playback can synchronously invoke callbacks from the previous montage.
	if (bEndingPlay || TransitionRevision != BeforePlay) { return false; }
	Phase = NewPhase;
	bPendingCombatMode = NewPhase == EProject_JCombatTransitionPhase::Drawing;
	bOutroNeedsSourcePose = false;
	ActiveTransitionMontage = Montage;
	MontageOwner = &CharacterOwner;
	const uint64 Revision = ++TransitionRevision;
	FOnMontageEnded EndDelegate;
	EndDelegate.BindUObject(this, &ThisClass::HandleMontageEnded, Revision);
	Anim->Montage_SetEndDelegate(EndDelegate, Montage);
	if (IsPlayingOutro())
	{
		const auto* Instance = Anim->GetActiveInstanceForMontage(Montage);
		bOutroNeedsSourcePose = Instance && Instance->GetBlendTime() > UE_SMALL_NUMBER && Instance->GetWeight() < 1.f;
		if (bOutroNeedsSourcePose)
		{
			FOnMontageBlendedInEnded BlendedIn;
			BlendedIn.BindUObject(this, &ThisClass::ReleaseOutroSourcePose, Revision);
			Anim->Montage_SetBlendedInDelegate(BlendedIn, Montage);
			auto BlendingOut = FOnMontageBlendingOutStarted::CreateWeakLambda(this,
				[this, Revision](UAnimMontage* InterruptedMontage, bool)
				{
					ReleaseOutroSourcePose(InterruptedMontage, Revision);
				});
			Anim->Montage_SetBlendingOutDelegate(BlendingOut, Montage);
		}
	}
	PublishState();
	return TransitionRevision == Revision && Phase == NewPhase;
}

void UProject_JCombatIntroComponent::CancelIntro(APawn& CharacterOwner, UAnimMontage*)
{
	CancelTransition(CharacterOwner, EProject_JCombatTransitionPhase::Drawing);
}

void UProject_JCombatIntroComponent::CancelOutro(APawn& CharacterOwner)
{
	CancelTransition(CharacterOwner, EProject_JCombatTransitionPhase::Sheathing);
}

void UProject_JCombatIntroComponent::CancelTransition(APawn& CharacterOwner, EProject_JCombatTransitionPhase ExpectedPhase)
{
	if (Phase != ExpectedPhase || Phase == EProject_JCombatTransitionPhase::Idle) { return; }
	UAnimMontage* Montage = ActiveTransitionMontage;
	const auto PreviousOwner = MontageOwner;
	Phase = EProject_JCombatTransitionPhase::Idle;
	bPendingCombatMode = false;
	ActiveTransitionMontage = nullptr;
	MontageOwner.Reset();
	const uint64 CancelRevision = ++TransitionRevision; // Retire callbacks before stopping playback.
	if (auto* Source = Project_J::Movement::FindPoseSource(PreviousOwner.IsValid() ? PreviousOwner.Get() : &CharacterOwner))
		if (auto* Anim = Source->GetAnimInstance()) Anim->Montage_Stop(Montage ? Montage->BlendOut.GetBlendTime() : 0.f, Montage);
	if (TransitionRevision != CancelRevision) { return; }
	PublishState();
	if (bEndingPlay || TransitionRevision != CancelRevision) { return; }
	if (ExpectedPhase == EProject_JCombatTransitionPhase::Drawing) { OnCombatIntroEnded.Broadcast(Montage, true); }
	else { OnCombatOutroEnded.Broadcast(Montage, true); }
}

void UProject_JCombatIntroComponent::ReleaseOutroSourcePose(UAnimMontage* Montage, uint64 ExpectedRevision)
{
	if (bEndingPlay || ExpectedRevision != TransitionRevision || Montage != ActiveTransitionMontage || !IsBlendingIntoOutro()) { return; }
	bOutroNeedsSourcePose = false;
	PublishState();
}

float UProject_JCombatIntroComponent::GetIncomingPoseWeight(const UAnimInstance* Anim, const UAnimMontage* Montage)
{
	// The linked combat layer sits below the weapon slot. Publishing it at full
	// weight as soon as the draw starts would expose a frame of armed idle.
	// The slot masks its base as it blends in. Once it fades out the base must
	// stay armed, even if the owning player has not completed the draw yet.
	const auto* Instance = Anim && Montage ? Anim->GetActiveInstanceForMontage(Montage) : nullptr;
	if (!Instance || Instance->IsStopped() || Instance->GetBlendTime() <= UE_SMALL_NUMBER) { return 1.f; }
	return FMath::Square(FMath::Clamp(Instance->GetWeight(), 0.f, 1.f));
}

float UProject_JCombatIntroComponent::GetOutgoingPoseWeight() const
{
	const auto* Source = IsBlendingIntoOutro() ? Project_J::Movement::FindPoseSource(MontageOwner.Get()) : nullptr;
	const auto* Anim = Source ? Source->GetAnimInstance() : nullptr;
	const auto* Instance = Anim ? Anim->GetActiveInstanceForMontage(ActiveTransitionMontage) : nullptr;
	if (!Instance) { return 0.f; }
	const float MontageWeight = FMath::Clamp(Instance->GetWeight(), 0.f, 1.f);
	// The slot also fades its source. Keep more of the armed base early in
	// that crossfade while still reaching zero before the linked layer retires.
	return 1.f - FMath::Square(MontageWeight);
}

void UProject_JCombatIntroComponent::HandleMontageEnded(UAnimMontage* Montage, bool bInterrupted, uint64 ExpectedRevision)
{
	if (bEndingPlay || ExpectedRevision != TransitionRevision || Montage != ActiveTransitionMontage) { return; }
	const auto CompletedPhase = Phase;
	Phase = EProject_JCombatTransitionPhase::Idle;
	ActiveTransitionMontage = nullptr;
	MontageOwner.Reset();
	if (bInterrupted) { bPendingCombatMode = false; }
	PublishState();
	if (bEndingPlay || ExpectedRevision != TransitionRevision) { return; }
	if (CompletedPhase == EProject_JCombatTransitionPhase::Drawing) { OnCombatIntroEnded.Broadcast(Montage, bInterrupted); }
	else { OnCombatOutroEnded.Broadcast(Montage, bInterrupted); }
	// An unhandled completion must not leak pending gameplay into a later transition.
	if (ExpectedRevision == TransitionRevision) { ClearPendingCombatMode(); }
}

void UProject_JCombatIntroComponent::StopTransitions()
{
	if (bEndingPlay) { return; }
	bEndingPlay = true;
	if (auto* Character = MontageOwner.Get()) { CancelTransition(*Character, Phase); }
	Phase = EProject_JCombatTransitionPhase::Idle;
	bPendingCombatMode = false;
	ActiveTransitionMontage = nullptr;
	MontageOwner.Reset();
	++TransitionRevision;
	PublishState();
}

void UProject_JCombatIntroComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	StopTransitions();
	Super::EndPlay(Reason);
}

void UProject_JCombatIntroComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	StopTransitions();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
