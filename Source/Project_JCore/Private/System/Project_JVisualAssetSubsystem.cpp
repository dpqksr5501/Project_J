#include "System/Project_JVisualAssetSubsystem.h"
#include "System/Project_JAssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Components/ActorComponent.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/StrongObjectPtr.h"

struct FProjectJVisualAssetGroup
{
	FSoftObjectPath Path;
	TSharedPtr<FStreamableHandle> Handle;
	FProjectJVisualAssetGroup* Previous = nullptr;
	FProjectJVisualAssetGroup* Next = nullptr;
	int32 Consumers = 0;
	double StartedAt = 0;
	bool bStarted = false, bReady = false;
};
namespace
{
	bool IsVisualOwnerAlive(UObject* Owner)
	{
		if (!IsValid(Owner)) { return false; }
		if (const auto* Component = Cast<UActorComponent>(Owner))
		{
			return !Component->IsBeingDestroyed() && IsValid(Component->GetOwner()) && !Component->GetOwner()->IsActorBeingDestroyed();
		}
		if (const auto* Actor = Cast<AActor>(Owner)) { return !Actor->IsActorBeingDestroyed(); }
		return true;
	}
}

bool UProject_JVisualAssetSubsystem::DoesSupportWorldType(EWorldType::Type Type) const { return Type == EWorldType::Game || Type == EWorldType::PIE; }
void UProject_JVisualAssetSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection); bAccepting = true;
	TearDownHandle = FWorldDelegates::OnWorldBeginTearDown.AddUObject(this, &ThisClass::OnTearDown);
}
bool UProject_JVisualAssetSubsystem::AllowRemotePrefetch(const FSoftObjectPath& Path)
{
	check(IsInGameThread());
	// Loads already coalesce by path. Avoid paying for hundreds of optional
	// per-avatar pins and callbacks as well. Leave room for live demand.
	constexpr int32 SharedPathLimit = MaxLeases / MaxGroups;
	const auto Group = GroupsByPath.FindRef(Path);
	if (Leases.Num() >= MaxLeases - MaxGroups || (Group && Group->Consumers >= SharedPathLimit))
	{
		++Stats.SkippedPrefetch;
		return false;
	}
	return true;
}

uint64 UProject_JVisualAssetSubsystem::Request(UObject* Owner, FSoftObjectPath Path, TFunction<void(UObject*)> Apply,
	bool* bDeferredForCapacity)
{
	check(IsInGameThread());
	if (bDeferredForCapacity) *bDeferredForCapacity = false;
	if (!bAccepting || !IsVisualOwnerAlive(Owner) || !GetWorld() || GetWorld()->bIsTearingDown
		|| Owner->GetWorld() != GetWorld() || GetWorld()->GetNetMode() == NM_DedicatedServer || IsRunningDedicatedServer()
		|| !Path.IsValid()) { ++Stats.Rejected; return 0; }
	const double Now = FPlatformTime::Seconds();
	// A healthy arrival must not sweep unrelated failures for every visual lease.
	// Expire the requested path here; reclaim other expired entries only when a new failure needs room.
	if (const double* Until = FailedUntil.Find(Path))
	{
		if (*Until > Now) { ++Stats.Rejected; ++Stats.BackoffRejected; return 0; }
		FailedUntil.Remove(Path);
	}
	const TObjectKey<UObject> OwnerKey(Owner);
	const int32 OwnerLeases = OwnerLeaseCounts.FindRef(OwnerKey);
	if (OwnerLeases >= MaxLeasesPerOwner) { ++Stats.Rejected; return 0; }
	TSharedPtr<FProjectJVisualAssetGroup> Group = GroupsByPath.FindRef(Path);
	if (Leases.Num() >= MaxLeases || (!Group && GroupsByPath.Num() >= MaxGroups))
	{
		if (bDeferredForCapacity) *bDeferredForCapacity = true;
		++Stats.Rejected;
		return 0;
	}
	if (!Group)
	{
		Group = MakeShared<FProjectJVisualAssetGroup>(); Group->Path = MoveTemp(Path);
		Group->Previous = PendingLast;
		if (PendingLast) PendingLast->Next = Group.Get();
		else PendingFirst = Group.Get();
		PendingLast = Group.Get();
		GroupsByPath.Add(Group->Path, Group);
	}
	auto& Lease = Leases.AddDefaulted_GetRef();
	// Zero means rejected. A counter wrap must not alias a still-live lease.
	do { ++NextToken; } while (!NextToken || LeaseSlots.Contains(NextToken));
	Lease.Token = NextToken;
	Lease.Owner = Owner; Lease.OwnerKey = OwnerKey; Lease.Group = Group; Lease.Apply = MoveTemp(Apply); ++Group->Consumers;
	Lease.Deadline = Now + RequestLifetimeSeconds;
	if (!LeaseCursorToken)
	{
		LeaseCursorToken = Lease.Token;
		Lease.PreviousToken = Lease.NextToken = Lease.Token;
	}
	else
	{
		// New arrivals join behind every current consumer, including across a
		// wrap. A continuous arrival burst cannot extend the cursor's frontier.
		auto& Next = Leases[LeaseSlots.FindChecked(LeaseCursorToken)];
		auto& Tail = Leases[LeaseSlots.FindChecked(Next.PreviousToken)];
		Lease.PreviousToken = Tail.Token; Lease.NextToken = Next.Token;
		Tail.NextToken = Lease.Token; Next.PreviousToken = Lease.Token;
	}
	LeaseSlots.Add(Lease.Token, Leases.Num() - 1);
	++OwnerLeaseCounts.FindOrAdd(Lease.OwnerKey); ++Stats.Accepted;
	++PendingLeases;
	return Lease.Token;
}
void UProject_JVisualAssetSubsystem::UnlinkPending(FProjectJVisualAssetGroup& Group)
{
	check(!Group.bStarted);
	if (Group.Previous) Group.Previous->Next = Group.Next;
	else PendingFirst = Group.Next;
	if (Group.Next) Group.Next->Previous = Group.Previous;
	else PendingLast = Group.Previous;
	Group.Previous = Group.Next = nullptr;
}

void UProject_JVisualAssetSubsystem::BeginLoad(const TSharedPtr<FProjectJVisualAssetGroup>& Group, double Now)
{
	check(ActiveLoads.Num() < MaxLoadsInFlight);
	UnlinkPending(*Group);
	Group->bStarted = true;
	Group->StartedAt = Now;
	ActiveLoads.Add(Group);
}

void UProject_JVisualAssetSubsystem::Release(uint64 Token)
{
	check(IsInGameThread());
	const int32* Slot = LeaseSlots.Find(Token);
	if (!Slot) { return; }
	const int32 Index = *Slot;
	if (!ensureMsgf(Leases.IsValidIndex(Index) && Leases[Index].Token == Token,
		TEXT("Visual asset lease index must resolve the current token"))) { return; }
	// Defer destruction of the callback until the registry is consistent for reentrant cancellation.
	const auto Lease = MoveTemp(Leases[Index]);
	// Order is independent of physical storage. A swap cannot move an unvisited
	// consumer behind the cursor during repeated cosmetic replacement/cancellation.
	if (Leases.Num() == 1) { LeaseCursorToken = 0; }
	else
	{
		Leases[LeaseSlots.FindChecked(Lease.PreviousToken)].NextToken = Lease.NextToken;
		Leases[LeaseSlots.FindChecked(Lease.NextToken)].PreviousToken = Lease.PreviousToken;
		if (LeaseCursorToken == Token) LeaseCursorToken = Lease.NextToken;
	}
	if (!Lease.bDelivered) { --PendingLeases; }
	if (int32* Count = OwnerLeaseCounts.Find(Lease.OwnerKey))
	{
		if (--*Count == 0) { OwnerLeaseCounts.Remove(Lease.OwnerKey); }
	}
	LeaseSlots.Remove(Token);
	Leases.RemoveAtSwap(Index, 1, EAllowShrinking::No);
	if (Leases.IsValidIndex(Index)) { LeaseSlots.FindChecked(Leases[Index].Token) = Index; }
	// Keep routine churn allocation-free, but release a large burst's high-water capacity at idle.
	if (Leases.IsEmpty() && Leases.Max() > MaxLeaseVisitsPerTick) { Leases.Empty(); }
	checkSlow(LeaseSlots.Num() == Leases.Num());
	const auto Group = Lease.Group;
	if (--Group->Consumers == 0)
	{
		// Preserve an in-flight reservation until completion. Otherwise cancellation churn
		// could launch new package work faster than the admission limit accounts for.
		if (!Group->bStarted || Group->bReady)
		{
			if (!Group->bStarted) UnlinkPending(*Group);
			else ActiveLoads.RemoveSingleSwap(Group, EAllowShrinking::No);
			Stats.InFlight = ActiveLoads.Num();
			GroupsByPath.Remove(Group->Path);
			if (Group->Handle) { Group->Handle->CancelHandle(); Group->Handle.Reset(); }
		}
		else
		{
			NextOrphanExpiry = FMath::Min(NextOrphanExpiry, Group->StartedAt + RequestLifetimeSeconds);
		}
	}
}
void UProject_JVisualAssetSubsystem::Tick(float DeltaTime)
{
	check(IsInGameThread());
	if (!IsTickable() || bTicking || !GetWorld() || GetWorld()->bIsTearingDown) { return; }
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	TGuardValue<bool> TickGuard(bTicking, true);
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_VisualAssets_LoadAndApply);
	const double Started = FPlatformTime::Seconds();
	++Stats.ExecutedTicks;
	Stats.LastTickLeaseVisits = 0;
	const bool bIdleSweep = PendingLeases == 0;
	if (bIdleSweep && IdleSweepRemaining == 0) IdleSweepRemaining = Leases.Num();
	else if (!bIdleSweep) IdleSweepRemaining = 0;
	bGroupCleanupNeeded = false;
	const auto WithinBudget = [&]() { return (FPlatformTime::Seconds() - Started) * 1000.0 < ApplyBudgetMilliseconds; };
	NextOrphanExpiry = TNumericLimits<double>::Max();
	Stats.LastTickLoadVisits = ActiveLoads.Num();
	TArray<TSharedPtr<FStreamableHandle>, TInlineAllocator<MaxLoadsInFlight>> Cancellations;
	for (int32 Index = ActiveLoads.Num()-1; Index >= 0; --Index)
	{
		const auto& Group = ActiveLoads[Index];
		if (Group->Consumers == 0)
		{
			const double ExpiresAt = Group->StartedAt + RequestLifetimeSeconds;
			if (!Group->bReady && Started < ExpiresAt)
			{
				NextOrphanExpiry = FMath::Min(NextOrphanExpiry, ExpiresAt);
				continue;
			}
			if (Group->Handle) Cancellations.Add(MoveTemp(Group->Handle));
			GroupsByPath.Remove(Group->Path);
		}
		else if (!Group->bReady) continue;
		ActiveLoads.RemoveAtSwap(Index, 1, EAllowShrinking::No);
	}
	// Retire every index before entering any potentially reentrant code.
	for (const auto& Handle : Cancellations) Handle->CancelHandle();
	for (int32 Starts = 0; bAccepting && PendingFirst && ActiveLoads.Num() < MaxLoadsInFlight
		&& Starts < MaxStartsPerTick && WithinBudget(); ++Starts)
	{
		const auto G = GroupsByPath.FindChecked(PendingFirst->Path);
		BeginLoad(G, Started);
		++Stats.Loads;
		TWeakPtr<FProjectJVisualAssetGroup> WeakGroup(G);
		TWeakObjectPtr<ThisClass> WeakThis(this);
		G->Handle = UProject_JAssetManager::Get().GetStreamableManager().RequestAsyncLoad(G->Path,
			FStreamableDelegate::CreateLambda([WeakGroup, WeakThis]()
			{
				check(IsInGameThread());
				if (const auto Group = WeakGroup.Pin()) { Group->bReady = true; }
				if (auto* Self = WeakThis.Get(); Self && Self->bAccepting) Self->bGroupCleanupNeeded = true;
			}));
		if (!G->Handle) { G->bReady = true; }
		if (G->bReady) ActiveLoads.RemoveSingleSwap(G, EAllowShrinking::No);
	}
	Stats.InFlight = ActiveLoads.Num(); Stats.PeakInFlight = FMath::Max(Stats.PeakInFlight, Stats.InFlight);
	Stats.LastTickApplications = 0;
	const int32 VisitLimit = FMath::Min(Leases.Num(), MaxLeaseVisitsPerTick);
	for (int32 Visit = 0; bAccepting && Visit < VisitLimit && !Leases.IsEmpty()
		&& Stats.LastTickApplications < MaxApplicationsPerTick && WithinBudget(); ++Visit)
	{
		const uint64 Token = LeaseCursorToken;
		auto& Lease = Leases[LeaseSlots.FindChecked(Token)];
		LeaseCursorToken = Lease.NextToken;
		++Stats.LastTickLeaseVisits;
		if (bIdleSweep) IdleSweepRemaining = FMath::Max(0, IdleSweepRemaining - 1);
		if (!IsVisualOwnerAlive(Lease.Owner.Get())) { Release(Lease.Token); continue; }
		const bool bExpired = !Lease.Group->bReady && FPlatformTime::Seconds() >= Lease.Deadline;
		if (Lease.bDelivered || (!Lease.Group->bReady && !bExpired)) { continue; }
		Lease.bDelivered = true;
		--PendingLeases;
		const auto Group = Lease.Group; // pins the handle even if Apply releases the token.
		UObject* Asset = !bExpired && Group->Handle ? Group->Handle->GetLoadedAsset() : nullptr;
		TStrongObjectPtr<UObject> PinnedAsset(Asset);
		if (Asset)
		{
			FailedUntil.Remove(Group->Path);
		}
		else
		{
			++Stats.Failed; Stats.TimedOut += bExpired ? 1 : 0;
			// Bound the negative cache; record before callbacks can request the same missing asset again.
			const double FailureNow = FPlatformTime::Seconds();
			if (FailedUntil.Num() >= MaxGroups && !FailedUntil.Contains(Group->Path))
			{
				for (auto It = FailedUntil.CreateIterator(); It; ++It)
				{
					if (It.Value() <= FailureNow) { It.RemoveCurrent(); }
				}
			}
			if (FailedUntil.Num() < MaxGroups || FailedUntil.Contains(Group->Path))
			{ FailedUntil.Add(Group->Path, FailureNow + FailureBackoffSeconds); }
		}
		auto Apply = MoveTemp(Lease.Apply);
		TStrongObjectPtr<UObject> PinnedOwner(Lease.Owner.Get());
		++Stats.LastTickApplications; ++Stats.Delivered;
		if (Apply) { Apply(Asset); }
		// Failed leases never pin a failed group; callers may explicitly retry.
		// Apply can release this lease, compact slots, grow the array or stop the world.
		if (!Asset) { Release(Token); }
	}
	if (PendingLeases == 0 && IdleSweepRemaining == 0) NextIdleSweep = FPlatformTime::Seconds() + IdleSweepIntervalSeconds;
	check(PendingLeases >= 0 && PendingLeases <= Leases.Num());
	Stats.LastTickMilliseconds = (FPlatformTime::Seconds() - Started) * 1000.0;
}
void UProject_JVisualAssetSubsystem::Stop()
{
	check(IsInGameThread()); bAccepting = false;
	auto Retired = MoveTemp(Leases);
	auto RetiredGroups = MoveTemp(GroupsByPath);
	PendingFirst = PendingLast = nullptr;
	ActiveLoads.Reset();
	LeaseSlots.Empty(); OwnerLeaseCounts.Empty(); FailedUntil.Empty();
	LeaseCursorToken = 0; Stats.InFlight = 0;
	PendingLeases = IdleSweepRemaining = 0; NextIdleSweep = 0; bGroupCleanupNeeded = false;
	NextOrphanExpiry = TNumericLimits<double>::Max();
	for (const auto& Entry : RetiredGroups) { if (Entry.Value->Handle) Entry.Value->Handle->CancelHandle(); }
	Retired.Empty();
}
void UProject_JVisualAssetSubsystem::OnTearDown(UWorld* World) { if (World == GetWorld()) { Stop(); } }
void UProject_JVisualAssetSubsystem::OnWorldEndPlay(UWorld& World) { Stop(); Super::OnWorldEndPlay(World); }
void UProject_JVisualAssetSubsystem::Deinitialize() { Stop(); FWorldDelegates::OnWorldBeginTearDown.Remove(TearDownHandle); Super::Deinitialize(); }
bool UProject_JVisualAssetSubsystem::IsTickable() const
{
	if (IsTemplate() || !bAccepting || GroupsByPath.IsEmpty()) { return false; }
	if (PendingLeases > 0 || bGroupCleanupNeeded || IdleSweepRemaining > 0) { return true; }
	const double NextWake = Leases.IsEmpty() ? NextOrphanExpiry : FMath::Min(NextIdleSweep, NextOrphanExpiry);
	return NextWake != TNumericLimits<double>::Max() && FPlatformTime::Seconds() >= NextWake;
}
TStatId UProject_JVisualAssetSubsystem::GetStatId() const { RETURN_QUICK_DECLARE_CYCLE_STAT(ProjectJVisualAssets, STATGROUP_Tickables); }

#if WITH_DEV_AUTOMATION_TESTS
void UProject_JVisualAssetSubsystem::ExpireForTest(uint64 Token)
{
	const int32* Slot = LeaseSlots.Find(Token);
	if (!Slot) { return; }
	auto& Lease = Leases[*Slot];
	Lease.Deadline = -1;
	if (!Lease.Group->bStarted)
	{
		BeginLoad(Lease.Group, FPlatformTime::Seconds());
	}
}

void UProject_JVisualAssetSubsystem::AgeOrphanForTest(const FSoftObjectPath& Path)
{
	for (const auto& Group : ActiveLoads)
	{
		if (Group->Path == Path && Group->Consumers == 0 && Group->bStarted && !Group->bReady)
		{
			Group->StartedAt = FPlatformTime::Seconds() - RequestLifetimeSeconds;
			NextOrphanExpiry = Group->StartedAt + RequestLifetimeSeconds;
			return;
		}
	}
}
#endif
