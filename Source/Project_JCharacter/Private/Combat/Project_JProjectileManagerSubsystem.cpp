#include "Combat/Project_JProjectileManagerSubsystem.h"
#include "AbilitySystemComponent.h"
#include "Project_JAbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Async/ParallelFor.h"
#include "Combat/Project_JCombatQueryTypes.h"
#include "Combat/Project_JMultiPartHitComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameplayEffect.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CountersTrace.h"

TRACE_DECLARE_INT_COUNTER(ProjectJProjectileLaunched, TEXT("ProjectJ/Projectile/Launched"));
TRACE_DECLARE_INT_COUNTER(ProjectJProjectileCombatLaunched, TEXT("ProjectJ/Projectile/CombatLaunched"));
TRACE_DECLARE_INT_COUNTER(ProjectJProjectileAsyncQueued, TEXT("ProjectJ/Projectile/AsyncQueued"));
TRACE_DECLARE_INT_COUNTER(ProjectJProjectileAsyncFallback, TEXT("ProjectJ/Projectile/AsyncFallback"));
TRACE_DECLARE_INT_COUNTER(ProjectJProjectileRechecks, TEXT("ProjectJ/Projectile/PassThroughRechecks"));

namespace
{
TAutoConsoleVariable<int32> CVarProjectileParallelThreshold(
	TEXT("ProjectJ.Projectile.ParallelThreshold"),
	64,
	TEXT("Minimum active projectile count before ballistic kinematics use ParallelFor across worker threads."));

TAutoConsoleVariable<int32> CVarProjectileUseAsyncSweep(
	TEXT("ProjectJ.Projectile.UseAsyncSweep"),
	0,
	TEXT("Opt-in Chaos AsyncSweepByChannel pipeline for massive projectile storms (>= AsyncSweepThreshold). 0: deterministic same-tick sweep (default)."));

TAutoConsoleVariable<int32> CVarProjectileAsyncSweepThreshold(
	TEXT("ProjectJ.Projectile.AsyncSweepThreshold"),
	128,
	TEXT("Minimum active projectile count before opt-in AsyncSweepByChannel engages."));
}

void UProject_JProjectileManagerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	ActiveProjectiles.Reserve(128);
	ReusableSteps.Reserve(128);
	ReusableQueryParams = FCollisionQueryParams(SCENE_QUERY_STAT(ProjectJ_PooledProjectile), false);
}

void UProject_JProjectileManagerSubsystem::Deinitialize()
{
	ActiveProjectiles.Reset();
	ReusableSteps.Reset();
	ReusablePendingHits.Reset();
	MultiHitCooldowns.Reset();
	Super::Deinitialize();
}

TStatId UProject_JProjectileManagerSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UProject_JProjectileManagerSubsystem, STATGROUP_Tickables);
}

uint64 UProject_JProjectileManagerSubsystem::SpawnProjectile(
	AActor* Instigator,
	const FVector& Origin,
	const FVector& Velocity,
	float CollisionRadius,
	float MaxLifeSeconds,
	int32 MaxPierces,
	float GravityScale,
	FProjectJOnProjectileHit OnHit)
{
	check(IsInGameThread());
	const UWorld* World = GetWorld();
	if (!IsInitialized() || !World || World->bIsTearingDown || World->GetNetMode() == NM_Client
		|| (Instigator && (!IsValid(Instigator) || Instigator->IsActorBeingDestroyed() || Instigator->GetWorld() != World))
		|| ActiveProjectiles.Num() >= MaxProjectiles || Origin.ContainsNaN() || Velocity.ContainsNaN()
		|| Velocity.IsNearlyZero() || !FMath::IsFinite(CollisionRadius) || CollisionRadius <= 0.0f
		|| !FMath::IsFinite(MaxLifeSeconds) || MaxLifeSeconds <= 0.0f || !FMath::IsFinite(GravityScale))
	{
		return 0;
	}

	TRACE_COUNTER_INCREMENT(ProjectJProjectileLaunched);
	FProject_JActiveProjectile& Proj = ActiveProjectiles.AddDefaulted_GetRef();
	Proj.Id = ++NextProjectileId;
	Proj.Instigator = Instigator;
	Proj.Location = Origin;
	Proj.Velocity = Velocity;
	Proj.CollisionRadius = CollisionRadius;
	Proj.GravityScale = GravityScale;
	Proj.RemainingLifeSeconds = FMath::Min(MaxLifeSeconds, 30.0f);
	Proj.RemainingPierces = FMath::Max(0, MaxPierces);
	Proj.OnHit = MoveTemp(OnHit);
	return Proj.Id;
}

int64 UProject_JProjectileManagerSubsystem::SpawnCombatProjectile(
	AActor* Instigator,
	const FVector& Origin,
	const FVector& Velocity,
	float CollisionRadius,
	float MaxLifeSeconds,
	int32 MaxPierces,
	float GravityScale,
	TSubclassOf<UGameplayEffect> DamageEffect,
	FGameplayTag DamageSetByCallerTag,
	float DamageMagnitude,
	FGameplayTag ImpactCueTag)
{
	if (!IsValid(Instigator) || !Instigator->HasAuthority() || !DamageEffect)
	{
		return 0;
	}
	TWeakObjectPtr<AActor> WeakInstigator(Instigator);
	TSubclassOf<UGameplayEffect> EffectClass = DamageEffect;
	const uint64 Id = SpawnProjectile(
		Instigator, Origin, Velocity, CollisionRadius, MaxLifeSeconds, MaxPierces, GravityScale,
		FProjectJOnProjectileHit::CreateLambda([WeakInstigator, EffectClass, DamageSetByCallerTag, DamageMagnitude, ImpactCueTag, CollisionRadius](uint64, AActor* HitActor, const FHitResult& Hit)
		{
			AActor* Source = WeakInstigator.Get();
			if (!IsValid(Source) || !Source->HasAuthority() || !IsValid(HitActor) || !EffectClass)
			{
				return;
			}
			UAbilitySystemComponent* SourceASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Source);
			UAbilitySystemComponent* TargetASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(HitActor);
			if (!SourceASC || !TargetASC || !Project_J::Combat::CanAffectCombatTarget(Source, HitActor, TargetASC))
			{
				return;
			}
			float PartMultiplier = 1.0f;
			if (const auto* MultiPart = HitActor->FindComponentByClass<UProject_JMultiPartHitComponent>())
			{
				FName PartName;
				float Mult = 1.0f;
				FVector Center;
				const double Now = HitActor->GetWorld() ? HitActor->GetWorld()->GetTimeSeconds() : 0.0;
				if (MultiPart->GetPhysicalContact(Hit.GetComponent(), PartName, Mult) ||
					MultiPart->VerifyRewoundSegmentHit(Now, Hit.TraceStart, Hit.ImpactPoint, CollisionRadius, PartName, Mult, Center))
				{
					PartMultiplier = FMath::IsFinite(Mult) ? FMath::Max(0.1f, Mult) : 1.0f;
				}
			}
			FGameplayEffectContextHandle Ctx = SourceASC->MakeEffectContext();
			Ctx.AddHitResult(Hit);
			Ctx.AddInstigator(Source, Source);
			const FGameplayEffectSpecHandle Spec = SourceASC->MakeOutgoingSpec(EffectClass, 1.0f, Ctx);
			if (Spec.IsValid())
			{
				if (DamageSetByCallerTag.IsValid() && FMath::IsFinite(DamageMagnitude))
				{
					Spec.Data->SetSetByCallerMagnitude(DamageSetByCallerTag, DamageMagnitude * PartMultiplier);
				}
				SourceASC->ApplyGameplayEffectSpecToTarget(*Spec.Data.Get(), TargetASC);
				if (ImpactCueTag.IsValid() && IsValid(SourceASC) && IsValid(HitActor))
				{
					FGameplayCueParameters CueParams;
					CueParams.Location = !Hit.ImpactPoint.ContainsNaN() && !Hit.ImpactPoint.IsZero()
						? FVector(Hit.ImpactPoint) : HitActor->GetActorLocation();
					CueParams.Normal = !Hit.ImpactNormal.ContainsNaN() && !Hit.ImpactNormal.IsNearlyZero()
						? FVector(Hit.ImpactNormal) : FVector::UpVector;
					CueParams.Instigator = Source;
					CueParams.EffectCauser = Source;
					UProject_JAbilitySystemComponent::ExecuteImpactCue(*SourceASC, HitActor, ImpactCueTag, CueParams);
				}
			}
		}));
	if (Id) { TRACE_COUNTER_INCREMENT(ProjectJProjectileCombatLaunched); }
	return static_cast<int64>(Id);
}

bool UProject_JProjectileManagerSubsystem::CancelProjectile(uint64 ProjectileId)
{
	check(IsInGameThread());
	const int32 Index = ActiveProjectiles.IndexOfByPredicate([ProjectileId](const FProject_JActiveProjectile& P) { return P.Id == ProjectileId; });
	if (Index != INDEX_NONE)
	{
		ActiveProjectiles.RemoveAtSwap(Index, EAllowShrinking::No);
		return true;
	}
	return false;
}

void UProject_JProjectileManagerSubsystem::Tick(float DeltaSeconds)
{
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_ProjectileManager_Tick);
	UWorld* World = GetWorld();
	if (bTicking || !IsInitialized() || !World || World->bIsTearingDown || World->GetNetMode() == NM_Client
		|| !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.0f)
	{
		return;
	}
	TGuardValue<bool> TickGuard(bTicking, true);

	if ((++TickCounter % 60u) == 0u && !MultiHitCooldowns.IsEmpty())
	{
		PruneStaleMultiHitCooldowns();
	}

	const int32 Count = ActiveProjectiles.Num();
	if (Count == 0)
	{
		return;
	}

	const float Dt = FMath::Min(DeltaSeconds, 0.1f);
	const float GravityZ = World->GetGravityZ();
	ReusablePendingHits.Reset();
	ReusableSteps.SetNumUninitialized(Count, EAllowShrinking::No);

	// Phase 1: Pure POD ballistic kinematics — parallelized via ParallelFor during massive ranged/AoE storms.
	const int32 ParallelThreshold = FMath::Max(16, CVarProjectileParallelThreshold.GetValueOnGameThread());
	auto IntegrateOne = [&](int32 Index)
	{
		FProject_JActiveProjectile& Proj = ActiveProjectiles[Index];
		FProjectileStep& Step = ReusableSteps[Index];
		Proj.RemainingLifeSeconds -= Dt;
		if (Proj.RemainingLifeSeconds <= 0.0f)
		{
			Step.bExpired = true;
			return;
		}
		Step.bExpired = false;
		Proj.Velocity.Z += GravityZ * Proj.GravityScale * Dt;
		Step.Displacement = Proj.Velocity * Dt;
	};

	if (Count >= ParallelThreshold)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_ProjectileManager_ParallelKinematics);
		ParallelFor(Count, IntegrateOne);
	}
	else
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_ProjectileManager_SerialKinematics);
		for (int32 i = 0; i < Count; ++i)
		{
			IntegrateOne(i);
		}
	}

	const bool bUseAsyncSweep = CVarProjectileUseAsyncSweep.GetValueOnGameThread() != 0
		&& Count >= FMath::Max(1, CVarProjectileAsyncSweepThreshold.GetValueOnGameThread());

	// Resolve the previous segment before issuing this frame's segment. Keep the
	// projectile at the unresolved start until the engine result is consumed.
	for (int32 i = Count - 1; i >= 0; --i)
	{
		FProject_JActiveProjectile& Proj = ActiveProjectiles[i];
		if (Proj.Instigator.IsStale())
		{
			ActiveProjectiles.RemoveAtSwap(i, EAllowShrinking::No);
			continue;
		}

		if (Proj.PendingAsyncTraceHandle)
		{
			const FTraceHandle Pending = Proj.PendingAsyncTraceHandle.GetValue();
			Proj.PendingAsyncTraceHandle.Reset();
			if (!ResolveSweep(*World, Proj, Proj.PendingAsyncEndLocation, &Pending))
			{
				ActiveProjectiles.RemoveAtSwap(i, EAllowShrinking::No);
				continue;
			}
		}

		const FProjectileStep& Step = ReusableSteps[i];
		if (Step.bExpired)
		{
			ActiveProjectiles.RemoveAtSwap(i, EAllowShrinking::No);
			continue;
		}

		const FVector NextLocation = Proj.Location + Step.Displacement;
		if (bUseAsyncSweep)
		{
			TRACE_COUNTER_INCREMENT(ProjectJProjectileAsyncQueued);
			PrepareSweep(Proj);
			Proj.PendingAsyncEndLocation = NextLocation;
			Proj.PendingAsyncTraceHandle = World->AsyncSweepByChannel(
				EAsyncTraceType::Single, Proj.Location, NextLocation, FQuat::Identity, ECC_Pawn,
				FCollisionShape::MakeSphere(Proj.CollisionRadius), ReusableQueryParams);
		}
		else if (!ResolveSweep(*World, Proj, NextLocation, nullptr))
		{
			ActiveProjectiles.RemoveAtSwap(i, EAllowShrinking::No);
		}
	}

	// Callbacks can spawn, cancel, or destroy targets. Resolve all pending state
	// before notifying gameplay code.
	if (ReusablePendingHits.IsEmpty()) return;
	// A hit callback may synchronously tear down the subsystem and clear its member arrays.
	// Keep this delivery batch alive until the current delegate returns.
	auto PendingHits = MoveTemp(ReusablePendingHits);
	for (const FPendingHitCallback& Pending : PendingHits)
	{
		if (!IsInitialized() || World->bIsTearingDown) break;
		Pending.Callback.ExecuteIfBound(Pending.ProjectileId, Pending.HitActor.Get(), Pending.Hit);
	}
	if (IsInitialized())
	{
		PendingHits.Reset();
		ReusablePendingHits = MoveTemp(PendingHits);
	}
}

void UProject_JProjectileManagerSubsystem::PrepareSweep(const FProject_JActiveProjectile& Proj)
{
	ReusableQueryParams.ClearIgnoredSourceObjects();
	ReusableQueryParams.ClearIgnoredComponents();
	if (AActor* Owner = Proj.Instigator.Get())
	{
		ReusableQueryParams.AddIgnoredActor(Owner);
	}
	for (const TWeakObjectPtr<AActor>& Ignored : Proj.AlreadyHitActors)
	{
		if (AActor* Actor = Ignored.Get())
		{
			ReusableQueryParams.AddIgnoredActor(Actor);
		}
	}
}

bool UProject_JProjectileManagerSubsystem::ResolveSweep(
	UWorld& World, FProject_JActiveProjectile& Proj, const FVector& NextLocation, const FTraceHandle* Handle)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_ProjectileManager_ResolveSweep);
	FHitResult Hit;
	bool bParamsPrepared = false;
	const auto SweepSync = [&]()
	{
		if (!bParamsPrepared)
		{
			PrepareSweep(Proj);
			bParamsPrepared = true;
		}
		return World.SweepSingleByChannel(Hit, Proj.Location, NextLocation, FQuat::Identity, ECC_Pawn,
			FCollisionShape::MakeSphere(Proj.CollisionRadius), ReusableQueryParams);
	};

	bool bHit = false;
	if (Handle)
	{
		// Only the opt-in async path needs trace storage. A stale result must
		// resolve the original segment synchronously before the next step.
		FTraceDatum Datum;
		if (!World.QueryTraceData(*Handle, Datum))
		{
			TRACE_COUNTER_INCREMENT(ProjectJProjectileAsyncFallback);
			bHit = SweepSync();
		}
		else if (!Datum.OutHits.IsEmpty())
		{
			Hit = MoveTemp(Datum.OutHits[0]);
			bHit = Hit.bBlockingHit;
			// The queried component can disappear between dispatch and delivery.
			if (bHit && !IsValid(Hit.GetComponent()))
			{
				TRACE_COUNTER_INCREMENT(ProjectJProjectileAsyncFallback);
				bHit = SweepSync();
			}
		}
	}
	else
	{
		bHit = SweepSync();
	}

	constexpr int32 MaxFriendlyPassesPerStep = 8;
	for (int32 Passes = 0; bHit && Cast<APawn>(Hit.GetActor()) && Proj.Instigator.IsValid(); ++Passes)
	{
		const auto* Parts = Hit.GetActor()->FindComponentByClass<UProject_JMultiPartHitComponent>();
		const bool bMovementShape = Parts && Parts->bRequirePartContact && !Parts->GetPhysicalContact(Hit.GetComponent(), Hit.BoneName);
		UAbilitySystemComponent* TargetASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Hit.GetActor());
		if (!bMovementShape && Project_J::Combat::CanAffectCombatTarget(Proj.Instigator.Get(), Hit.GetActor(), TargetASC)) break;
		if (Passes == MaxFriendlyPassesPerStep)
		{
			Proj.Location = Hit.Location;
			return true;
		}
		if (!bParamsPrepared) { PrepareSweep(Proj); bParamsPrepared = true; }
		if (bMovementShape) ReusableQueryParams.AddIgnoredComponent(Hit.GetComponent());
		else { ReusableQueryParams.AddIgnoredActor(Hit.GetActor()); Proj.AlreadyHitActors.Add(Hit.GetActor()); }
		TRACE_COUNTER_INCREMENT(ProjectJProjectileRechecks);
		bHit = SweepSync();
	}

	if (!bHit)
	{
		Proj.Location = NextLocation;
		return true;
	}

	AActor* HitActor = Hit.GetActor();
	const bool bTerminal = !Cast<APawn>(HitActor) || Proj.RemainingPierces == 0;
	if (Proj.OnHit.IsBound())
	{
		// Only a surviving projectile needs another copy of the bound delegate.
		auto& Pending = ReusablePendingHits.AddDefaulted_GetRef();
		Pending.ProjectileId = Proj.Id;
		Pending.HitActor = HitActor;
		Pending.Hit = Hit;
		if (bTerminal) Pending.Callback = MoveTemp(Proj.OnHit);
		else Pending.Callback = Proj.OnHit;
	}
	if (bTerminal)
	{
		return false;
	}

	Proj.Location = Hit.Location;
	Proj.AlreadyHitActors.Add(HitActor);
	--Proj.RemainingPierces;
	return true;
}

bool UProject_JProjectileManagerSubsystem::AdmitMultiHitTarget(uint64 ChannelId, AActor* Target, double NowSeconds, float CooldownSeconds)
{
	check(IsInGameThread());
	if (!ChannelId || !IsValid(Target) || !FMath::IsFinite(NowSeconds) || !FMath::IsFinite(CooldownSeconds) || CooldownSeconds < 0.0f)
	{
		return false;
	}
	const UWorld* World = GetWorld();
	if (!IsInitialized() || !World || World->bIsTearingDown || World->GetNetMode() == NM_Client
		|| Target->IsActorBeingDestroyed() || Target->GetWorld() != World)
	{
		return false;
	}
	const double WorldNow = World->GetTimeSeconds();
	if (const auto* Map = MultiHitCooldowns.Find(ChannelId))
	{
		if (const FMultiHitCooldown* Previous = Map->Find(Target))
		{
			if (WorldNow < Previous->WorldExpiry && NowSeconds >= Previous->LastHit && NowSeconds < Previous->EndTime)
			{
				return false;
			}
		}
	}
	if (CooldownSeconds > 0.0f)
	{
		MultiHitCooldowns.FindOrAdd(ChannelId).Add(Target,
			{NowSeconds, NowSeconds + CooldownSeconds, WorldNow + CooldownSeconds});
	}
	return true;
}

void UProject_JProjectileManagerSubsystem::ClearMultiHitChannel(uint64 ChannelId)
{
	check(IsInGameThread());
	MultiHitCooldowns.Remove(ChannelId);
}

int32 UProject_JProjectileManagerSubsystem::PruneStaleMultiHitCooldowns()
{
	check(IsInGameThread());
	const double Now = GetWorld()->GetTimeSeconds();
	int32 Removed = 0;
	for (auto ChanIt = MultiHitCooldowns.CreateIterator(); ChanIt; ++ChanIt)
	{
		for (auto TargetIt = ChanIt.Value().CreateIterator(); TargetIt; ++TargetIt)
		{
			if (!TargetIt.Key().IsValid() || Now >= TargetIt.Value().WorldExpiry)
			{
				TargetIt.RemoveCurrent();
				++Removed;
			}
		}
		if (ChanIt.Value().IsEmpty())
		{
			ChanIt.RemoveCurrent();
		}
	}
	return Removed;
}
