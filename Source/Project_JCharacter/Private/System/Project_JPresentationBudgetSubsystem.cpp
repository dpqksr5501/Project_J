#include "System/Project_JPresentationBudgetSubsystem.h"
#include "Components/Project_JWeaponPresentationComponent.h"
#include "Components/Project_JCombatPresentationComponent.h"
#include "Engine/World.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "GameFramework/Actor.h"
#include "UObject/StrongObjectPtr.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void UProject_JPresentationBudgetSubsystem::RefreshFrameBudget()
{
	if (Stats.Frame == GFrameCounter) { return; }
	Stats.Frame = GFrameCounter; Stats.FrameApplications = Stats.FrameVisits = 0; Stats.FrameQueueMilliseconds = 0;
}
bool UProject_JPresentationBudgetSubsystem::TryAcquireOneShot(UProject_JCombatPresentationComponent* Component, bool bSupporting)
{
	check(IsInGameThread()); RefreshFrameBudget();
	if (bStopped || !IsValid(Component) || !GetWorld() || GetWorld()->bIsTearingDown || Component->GetWorld() != GetWorld()
		|| !Component->CanAcceptPresentation())
	{ ++Stats.ImmediateRejected; ++Stats.RejectedInvalid; return false; }
	// Pending revisions coalesce by owner. Preserve the credits required to
	// service all existing owners before admitting any additional one-shot.
	if (Stats.FrameApplications >= MaxApplications)
	{ ++Stats.ImmediateRejected; ++Stats.RejectedFrameCap; return false; }
	if (Requests.Num() >= MaxApplications - Stats.FrameApplications)
	{ ++Stats.ImmediateRejected; ++Stats.RejectedReserved; return false; }
	// Protect one remaining unqueued attempt for the actual attack shape.
	if (bSupporting && Stats.FrameApplications + Requests.Num() >= MaxApplications - 1)
	{ ++Stats.ImmediateRejected; ++Stats.RejectedSupporting; return false; }
	// Charge before Niagara callbacks. Cancellation/reentry cannot refund this frame.
	++Stats.FrameApplications; ++Stats.ImmediateApplications;
	Stats.PeakFrameApplications = FMath::Max(Stats.PeakFrameApplications,Stats.FrameApplications);
	return true;
}
bool UProject_JPresentationBudgetSubsystem::Request(UProject_JWeaponPresentationComponent* Component, uint64 Revision)
{ return RequestComponent(Component, Revision); }
bool UProject_JPresentationBudgetSubsystem::Request(UProject_JCombatPresentationComponent* Component, uint64 Revision)
{ return RequestComponent(Component, Revision); }
bool UProject_JPresentationBudgetSubsystem::RequestComponent(UActorComponent* Component, uint64 Revision)
{
	check(IsInGameThread());
	if (bStopped || !IsValid(Component) || !GetWorld() || Component->GetWorld() != GetWorld() || GetWorld()->bIsTearingDown) { return false; }
	const FOwnerKey Key(Component);
	if (auto* Existing = Requests.Find(Key)) { Existing->Revision = Revision; ++Stats.Coalesced; return true; }
	if (Requests.Num() >= MaxPending) { ++Stats.Rejected; return false; }
	if (Requests.IsEmpty()) Head = Key;
	else Requests.FindChecked(Tail).Next = Key;
	Requests.Add(Key, FRequest{Revision, FPlatformTime::Seconds(), Tail, {}});
	Tail = Key;
	Stats.Pending = Requests.Num();
	return true;
}
bool UProject_JPresentationBudgetSubsystem::Unlink(FOwnerKey Key, FRequest& Removed)
{
	if (!Requests.RemoveAndCopyValue(Key, Removed)) return false;
	if (Key == Head) Head = Removed.Next;
	else Requests.FindChecked(Removed.Previous).Next = Removed.Next;
	if (Key == Tail) Tail = Removed.Previous;
	else Requests.FindChecked(Removed.Next).Previous = Removed.Previous;
	Stats.Pending = Requests.Num();
	return true;
}
void UProject_JPresentationBudgetSubsystem::Cancel(UProject_JWeaponPresentationComponent* Component)
{ CancelComponent(Component); }
void UProject_JPresentationBudgetSubsystem::Cancel(UProject_JCombatPresentationComponent* Component)
{ CancelComponent(Component); }
void UProject_JPresentationBudgetSubsystem::CancelComponent(UActorComponent* Component)
{
	check(IsInGameThread());
	FRequest Removed;
	if (Component && Unlink(FOwnerKey(Component), Removed)) ++Stats.Cancelled;
}
bool UProject_JPresentationBudgetSubsystem::DoesSupportWorldType(EWorldType::Type Type) const
{ return Type == EWorldType::Game || Type == EWorldType::PIE; }
bool UProject_JPresentationBudgetSubsystem::IsTickable() const
{ return !IsTemplate() && !bStopped && GetWorld() && !GetWorld()->bIsTearingDown && !Requests.IsEmpty(); }
TStatId UProject_JPresentationBudgetSubsystem::GetStatId() const
{ RETURN_QUICK_DECLARE_CYCLE_STAT(ProjectJPresentationBudget, STATGROUP_Tickables); }
void UProject_JPresentationBudgetSubsystem::Tick(float)
{
	check(IsInGameThread()); if (!IsTickable() || bTicking) { return; }
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TGuardValue<bool> Guard(bTicking, true);
	RefreshFrameBudget();
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_PresentationBudget_Apply);
	const double Start = FPlatformTime::Seconds(); Stats.LastApplications = 0;
	for (; !Requests.IsEmpty() && Stats.FrameVisits < 128 && !bStopped
		&& Stats.FrameApplications < MaxApplications && (Stats.FrameVisits == 0
			|| Stats.FrameQueueMilliseconds + (FPlatformTime::Seconds() - Start) * 1000 < 1.0);)
	{
		++Stats.FrameVisits;
		++Stats.QueueVisits;
		const FOwnerKey Key = Head;
		FRequest Request;
		// Finish unlinking before callbacks. A continuation or a readmission always
		// joins the tail behind every still-waiting owner, even after map growth.
		const bool bRemoved = Unlink(Key, Request);
		if (!ensure(bRemoved)) break;
		if (auto* Component = Key.ResolveObjectPtr())
		{
			TStrongObjectPtr<UActorComponent> PinnedComponent(Component);
			TStrongObjectPtr<AActor> PinnedOwner(Component->GetOwner());
			Stats.MaxQueueMilliseconds = FMath::Max(Stats.MaxQueueMilliseconds, (FPlatformTime::Seconds() - Request.QueuedAt) * 1000);
			++Stats.LastApplications; ++Stats.Applied; ++Stats.FrameApplications;
			Stats.PeakFrameApplications = FMath::Max(Stats.PeakFrameApplications,Stats.FrameApplications);
			if (auto* Weapon = Cast<UProject_JWeaponPresentationComponent>(Component))
			{ Weapon->ApplyBudgetedPresentation(Request.Revision); }
			else if (auto* Cues = Cast<UProject_JCombatPresentationComponent>(Component))
			{ Cues->ApplyBudgetedReadyLoop(Request.Revision); }
		}
	}
	Stats.Pending = Requests.Num(); Stats.LastMilliseconds = (FPlatformTime::Seconds() - Start) * 1000;
	Stats.FrameQueueMilliseconds += Stats.LastMilliseconds;
}
namespace ProjectJ::Burst
{
static bool Compatible(const FInt64Vector& CellA, const FVector& ValuesA, const FInt64Vector& CellB, const FVector& ValuesB)
{
	return CellA == CellB && ValuesA == ValuesB;
}

static FInt64Vector Cell(const FVector& P)
{
	// Rebase large worlds per 20 m cell and keep bounds local.
	return {FMath::FloorToInt64(P.X / 2000.), FMath::FloorToInt64(P.Y / 2000.), FMath::FloorToInt64(P.Z / 2000.)};
}
}

bool UProject_JPresentationBudgetSubsystem::TryInstanceBurst(UStaticMesh* Mesh, const FTransform& Transform,
	float Duration, float Opacity, TWeakObjectPtr<UInstancedStaticMeshComponent>& OutGroup, FPrimitiveInstanceId& OutId)
{
	check(IsInGameThread());
	auto* World = GetWorld();
	if (bStopped || !World || World->bIsTearingDown || World->GetNetMode() == NM_DedicatedServer ||
		!IsValid(Mesh) || Mesh->IsCompiling() || !Mesh->GetRenderData() || OutId.IsValid() || OutGroup.IsValid() ||
		!Transform.IsValid() || Transform.GetScale3D().GetMin() <= 0.f || !FMath::IsFinite(Duration) || Duration <= 0.f ||
		!FMath::IsFinite(Opacity) || Mesh->GetStaticMaterials().IsEmpty()) return false;
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_WorldBurstInstances);
	if (BurstFrame != GFrameCounter)
	{
		OpenBursts.Reset();
		BurstFrame = GFrameCounter;
	}
	const auto Cell = ProjectJ::Burst::Cell(Transform.GetLocation());
	const FVector Params(float(World->GetTimeSeconds()), Duration, Opacity);
	// All three custom primitive values are shared by a draw. Never merge
	// across start times, lifetimes, opacity groups, meshes, or spatial cells.
	for (const auto& Open : OpenBursts)
	{
		auto* Group = Open.Component.Get();
		if (Group && Group->IsRegistered() && Group->GetStaticMesh() == Mesh && ProjectJ::Burst::Compatible(Open.Cell, Open.Parameters, Cell, Params))
		{
			OutId = Group->AddInstanceById(Transform, true);
			if (!OutId.IsValid()) return false;
			OutGroup = Group;
			++Stats.BurstJoins;
			return true;
		}
	}
	if (ActiveBursts.Num() >= 128 || OpenBursts.Num() >= MaxApplications) return false;
	for (const auto& Slot : Mesh->GetStaticMaterials())
	{
		// A usage check that auto-enables material flags would trigger compilation
		// and dirty authored assets at the first impact.
		if (!Slot.MaterialInterface || (!Slot.MaterialInterface->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes) &&
			Slot.MaterialInterface.Get() != UMaterial::GetDefaultMaterial(MD_Surface))) return false;
	}
	auto* Group = NewObject<UInstancedStaticMeshComponent>(this, NAME_None, RF_Transient);
	Group->SetMobility(EComponentMobility::Movable);
	Group->SetCanEverAffectNavigation(false);
	Group->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Group->SetGenerateOverlapEvents(false);
	Group->SetCastShadow(false);
	Group->SetStaticMesh(Mesh);
	Group->SetWorldLocation(Transform.GetLocation());
	Group->SetCustomPrimitiveDataVector3(0, Params);
	OutId = Group->AddInstanceById(Transform, true);
	if (!OutId.IsValid()) { Group->DestroyComponent(); return false; }
	ActiveBursts.Add(Group);
	Group->RegisterComponentWithWorld(World);
	if (!Group->IsRegistered() || !Group->GetSceneProxy())
	{
		ActiveBursts.RemoveSingleSwap(Group);
		Group->DestroyComponent();
		OutId = {};
		return false;
	}
	OpenBursts.Add(FBurstBatch{Group, Cell, Params});
	OutGroup = Group;
	++Stats.BurstGroups;
	return true;
}

void UProject_JPresentationBudgetSubsystem::ReleaseBurst(TWeakObjectPtr<UInstancedStaticMeshComponent>& Group, FPrimitiveInstanceId& Id)
{
	auto* Component = Group.Get();
	const FPrimitiveInstanceId Old = Id;
	Id = {};
	Group.Reset();
	if (!Component || !ActiveBursts.Contains(Component) || !Old.IsValid() || !Component->IsValidId(Old)) return;
	Component->RemoveInstanceById(Old);
	++Stats.BurstReleases;
	if (Component->GetInstanceCount()) return;
	OpenBursts.RemoveAllSwap([Component](const FBurstBatch& B){ return B.Component.Get() == Component; });
	ActiveBursts.RemoveSingleSwap(Component);
	Component->DestroyComponent();
}

void UProject_JPresentationBudgetSubsystem::ResetBursts()
{
	OpenBursts.Reset();
	auto Retired = MoveTemp(ActiveBursts);
	for (auto& Group : Retired) if (IsValid(Group)) Group->DestroyComponent();
}

void UProject_JPresentationBudgetSubsystem::OnWorldEndPlay(UWorld& World)
{ bStopped = true; ResetBursts(); Requests.Reset(); Head = Tail = FOwnerKey(); Stats.Pending = 0; Super::OnWorldEndPlay(World); }
void UProject_JPresentationBudgetSubsystem::Deinitialize()
{ bStopped = true; ResetBursts(); Requests.Reset(); Head = Tail = FOwnerKey(); Stats.Pending = 0; Super::Deinitialize(); }

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJBurstInstanceTest, "ProjectJ.Crowd.GPUBurstInstances",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJBurstInstanceTest::RunTest(const FString&)
{
	using namespace ProjectJ::Burst;
	const auto A = Cell(FVector(-10., 10., 0.));
	const auto B = Cell(FVector(-11., 20., 0.));
	const auto C = Cell(FVector(10., 10., 0.));
	const FVector Params(10., .25, .5);
	TestTrue(TEXT("One island, same opacity and lifetime"), Compatible(A, Params, B, Params));
	TestFalse(TEXT("Negative coordinates stay separated"), Compatible(A, Params, C, Params));
	for (int32 I = 0; I < 3; ++I)
	{
		auto Changed = Params;
		Changed[I] += .001;
		TestFalse(TEXT("No shared custom data across different strokes"), Compatible(A, Params, B, Changed));
	}
	auto* Group = NewObject<UInstancedStaticMeshComponent>();
	const auto First = Group->AddInstanceById(FTransform::Identity);
	const auto Second = Group->AddInstanceById(FTransform(FVector(12., 0., 0.)));
	if (!TestTrue(TEXT("Two valid independent slots"), First.IsValid() && Second.IsValid() && !(First == Second))) return false;
	Group->RemoveInstanceById(First);
	TestTrue(TEXT("Removing an earlier slot preserves sibling id"), Group->IsValidId(Second));
	Group->RemoveInstanceById(Second);
	TestEqual(TEXT("Empty after last expiry"), Group->GetInstanceCount(), 0);
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Engine/Engine.h"
#include "GameFramework/WorldSettings.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJBurstRenderTest, "ProjectJ.Crowd.GPUBurstRender",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FProjectJBurstRenderTest::RunTest(const FString&)
{
	// Exercise real world registration, sharing and retirement without modifying a package.
	const auto* Shape = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	const auto* Description = Shape ? Shape->GetMeshDescription(0) : nullptr;
	if (!TestNotNull(TEXT("Read-only reference geometry"), Description)) return false;
	TStrongObjectPtr<UStaticMesh> Mesh(NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient));
	Mesh->GetStaticMaterials().Emplace(UMaterial::GetDefaultMaterial(MD_Surface));
	UStaticMesh::FBuildMeshDescriptionsParams Params;
	Params.bFastBuild = true;
	Params.bCommitMeshDescription = false;
	Params.bMarkPackageDirty = false;
	if (!TestTrue(TEXT("Transient render asset"), Mesh->BuildFromMeshDescriptions({Description}, Params))) return false;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL());
	World->GetWorldSettings()->NotifyBeginPlay();
	auto* Budget = World->GetSubsystem<UProject_JPresentationBudgetSubsystem>();
	TWeakObjectPtr<UInstancedStaticMeshComponent> Groups[3];
	FPrimitiveInstanceId Ids[3];
	if (TestNotNull(TEXT("Presentation budget"), Budget))
	{
		for (int32 I = 0; I < 3; ++I)
		{
			const FTransform At(FVector(110000. + I, -30., 100.));
			TestTrue(TEXT("Published to a registered GPU batch"), Budget->TryInstanceBurst(
				Mesh.Get(), At, .25f, I == 2 ? 1.f : .5f, Groups[I], Ids[I]));
		}
		TestTrue(TEXT("Both slots share one scene proxy"), Groups[0].IsValid() && Groups[0] == Groups[1]);
		TestTrue(TEXT("Separate opacity"), Groups[2].IsValid() && Groups[0] != Groups[2]);
		Budget->ReleaseBurst(Groups[0], Ids[0]);
		Budget->ReleaseBurst(Groups[0], Ids[0]);
		TestTrue(TEXT("One actor can leave without clearing another"), Groups[1].IsValid() && Groups[1]->IsValidId(Ids[1]));
		auto Last = Groups[1];
		Budget->ReleaseBurst(Groups[1], Ids[1]);
		TestTrue(TEXT("Final removal retires proxy"), !Last.IsValid() || !Last->IsRegistered());
		TestTrue(TEXT("Same-frame registration counters"), Budget->GetStats().BurstGroups == 2 &&
			Budget->GetStats().BurstJoins == 1 && Budget->GetStats().BurstReleases == 2);
	}
	World->BeginTearingDown();
	World->EndPlay(EEndPlayReason::Quit);
	World->DestroyWorld(false);
	GEngine->DestroyWorldContext(World);
	TestTrue(TEXT("World teardown retires outstanding slot"), !Groups[2].IsValid() || !Groups[2]->IsRegistered());
	return true;
}
#endif
