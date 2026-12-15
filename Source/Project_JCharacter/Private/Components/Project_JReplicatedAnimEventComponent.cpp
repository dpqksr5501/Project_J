#include "Components/Project_JReplicatedAnimEventComponent.h"
#include "Components/Project_JCommandBudgetComponent.h"
#include "Movement/Project_JMovementQueries.h"

#include "Animation/Project_JLocomotionProfile.h"
#include "Components/Project_JAnimationUpdateCoordinatorComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Project_JLocomotionAnimStateComponent.h"
#include "Project_JPlayerCharacter.h"

namespace
{
using ProjectJ::Animation::IsSequenceNewer;

bool IsOrderBeforeOrEqual(int32 A, int32 B)
{
	return !IsSequenceNewer(A, B);
}

int32 WrapIncrement(int32& Counter)
{
	Counter = static_cast<int32>(static_cast<uint32>(Counter) + 1u);
	return Counter;
}

float GetServerWorldTimeSeconds(const UWorld* World)
{
	if (!World)
	{
		return 0.0f;
	}
	if (const AGameStateBase* GameState = World->GetGameState())
	{
		return GameState->GetServerWorldTimeSeconds();
	}
	return World->GetTimeSeconds();
}
}

UProject_JReplicatedAnimEventComponent::UProject_JReplicatedAnimEventComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UProject_JReplicatedAnimEventComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	FDoRepLifetimeParams Params;
	Params.Condition = COND_SkipOwner;
	Params.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(UProject_JReplicatedAnimEventComponent, ReplicatedAnimEvents, Params);
}

void UProject_JReplicatedAnimEventComponent::Initialize(
	UProject_JLocomotionAnimStateComponent* InLocomotionAnimStateComponent,
	UProject_JAnimationUpdateCoordinatorComponent* InAnimationUpdateCoordinator)
{
	LocomotionAnimStateComponent = InLocomotionAnimStateComponent;
	AnimationUpdateCoordinator = InAnimationUpdateCoordinator;
}

void UProject_JReplicatedAnimEventComponent::DispatchMoveStarted(bool bWasSprintingForStart)
{
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}
	if (Owner->HasAuthority())
	{
		ApplyMoveEvent(true, bWasSprintingForStart);
		ReplicateLatestState();
		return;
	}
	ServerDispatchMoveState(true, bWasSprintingForStart);
}

void UProject_JReplicatedAnimEventComponent::DispatchMoveStopped(bool bWasSprintingAtStop)
{
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}
	if (Owner->HasAuthority())
	{
		ApplyMoveEvent(false, bWasSprintingAtStop);
		ReplicateLatestState();
		return;
	}
	ServerDispatchMoveState(false, bWasSprintingAtStop);
}

void UProject_JReplicatedAnimEventComponent::DispatchFallOffStarted()
{
	DispatchEvent(EProject_JReplicatedAnimEventType::FallOffStart);
}

void UProject_JReplicatedAnimEventComponent::DispatchLandingStarted(
	float ImpactSpeed, bool bWasMoving, bool bWasSprinting, bool bWasHeavy)
{
	AActor* Owner = GetOwner();
	if (!Owner || !Owner->HasAuthority())
	{
		return;
	}
	ApplyLandingStart(ImpactSpeed, bWasMoving, bWasSprinting, bWasHeavy);
	// The next update already carries the timestamped landing to remote proxies.
	// Keep the multicast for local presentation on a listen server.
	ReplicateLatestState(Owner->GetNetMode() != NM_DedicatedServer);
}

void UProject_JReplicatedAnimEventComponent::DispatchLandingCancelled()
{
	DispatchEvent(EProject_JReplicatedAnimEventType::LandingCancel);
}


void UProject_JReplicatedAnimEventComponent::DispatchEvent(EProject_JReplicatedAnimEventType EventType, bool bFlag)
{
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}
	if (Owner->HasAuthority())
	{
		ApplyEvent(EventType, bFlag);
		ReplicateLatestState();
		return;
	}
	ServerDispatchEvent(EventType, bFlag);
}

void UProject_JReplicatedAnimEventComponent::ServerDispatchMoveState_Implementation(
	bool bIsMoving, bool bWasSprintingAtBoundary)
{
	if (!UProject_JCommandBudgetComponent::AdmitClientCommand(GetOwner()))
	{
		return;
	}
	ApplyMoveEvent(bIsMoving, bWasSprintingAtBoundary);
	ReplicateLatestState();
}

void UProject_JReplicatedAnimEventComponent::ServerDispatchEvent_Implementation(
	EProject_JReplicatedAnimEventType EventType, bool bFlag)
{
	if (!UProject_JCommandBudgetComponent::AdmitClientCommand(GetOwner()))
	{
		return;
	}
	// A predicted fall-off RPC can arrive after authoritative touchdown. Mover
	// owns physical air state; an old cosmetic request cannot reopen that episode.
	if (EventType == EProject_JReplicatedAnimEventType::FallOffStart &&
		!Project_J::Movement::ReadPhysicalFrame(GetOwner()).bInAir)
	{
		return;
	}
	if (EventType == EProject_JReplicatedAnimEventType::MoveStart ||
		EventType == EProject_JReplicatedAnimEventType::MoveStop ||
		EventType == EProject_JReplicatedAnimEventType::LandingStart)
	{
		return;
	}
	ApplyEvent(EventType, bFlag);
	ReplicateLatestState();
}


void UProject_JReplicatedAnimEventComponent::ApplyEvent(EProject_JReplicatedAnimEventType EventType, bool bFlag)
{
	switch (EventType)
	{
	case EProject_JReplicatedAnimEventType::MoveStart:
		ApplyMoveEvent(true, bFlag);
		break;
	case EProject_JReplicatedAnimEventType::MoveStop:
		ApplyMoveEvent(false, bFlag);
		break;
	case EProject_JReplicatedAnimEventType::FallOffStart:
		WrapIncrement(ReplicatedAnimEvents.FallOffStartCounter);
		ReplicatedAnimEvents.FallOffEventOrder = WrapIncrement(NextSemanticEventOrder);
		break;
	case EProject_JReplicatedAnimEventType::LandingCancel:
		ApplyLandingCancel();
		break;
	case EProject_JReplicatedAnimEventType::LandingStart:
	default:
		break;
	}
}



void UProject_JReplicatedAnimEventComponent::ApplyMoveEvent(bool bIsMoving, bool bWasSprintingAtBoundary)
{
	ReplicatedAnimEvents.bIsMoving = bIsMoving;
	// This captures gait at the edge; it is not a continuously replicated sprint flag.
	ReplicatedAnimEvents.bIsSprinting = bWasSprintingAtBoundary;
	ReplicatedAnimEvents.MoveServerTimeSeconds = GetServerWorldTimeSeconds(GetWorld());
	ReplicatedAnimEvents.MoveEventOrder = WrapIncrement(NextSemanticEventOrder);
	WrapIncrement(ReplicatedAnimEvents.MoveSequence);
}

void UProject_JReplicatedAnimEventComponent::ApplyLandingStart(
	float ImpactSpeed, bool bWasMoving, bool bWasSprinting, bool bWasHeavy)
{
	WrapIncrement(ReplicatedAnimEvents.LandingSequence);
	WrapIncrement(ReplicatedAnimEvents.LandingRevision);
	ReplicatedAnimEvents.LandingEventOrder = WrapIncrement(NextSemanticEventOrder);
	ReplicatedAnimEvents.LandingServerTimeSeconds = GetServerWorldTimeSeconds(GetWorld());
	ReplicatedAnimEvents.LandingImpactSpeed = FMath::Max(ImpactSpeed, 0.0f);
	ReplicatedAnimEvents.bLandingActive = true;
	ReplicatedAnimEvents.bLandingWasMoving = bWasMoving;
	ReplicatedAnimEvents.bLandingWasSprinting = bWasMoving && bWasSprinting;
	ReplicatedAnimEvents.bLandingWasHeavy = bWasHeavy;
}

void UProject_JReplicatedAnimEventComponent::ApplyLandingCancel()
{
	WrapIncrement(ReplicatedAnimEvents.LandingRevision);
	++ReplicatedAnimEvents.LandingCancelCounter;
	ReplicatedAnimEvents.LandingEventOrder = WrapIncrement(NextSemanticEventOrder);
	ReplicatedAnimEvents.LandingServerTimeSeconds = GetServerWorldTimeSeconds(GetWorld());
	ReplicatedAnimEvents.bLandingActive = false;
}

void UProject_JReplicatedAnimEventComponent::ReplicateLatestState(bool bMulticast)
{
	MARK_PROPERTY_DIRTY_FROM_NAME(UProject_JReplicatedAnimEventComponent, ReplicatedAnimEvents, this);
	if (AActor* Owner = GetOwner())
	{
		if (bMulticast)
		{
			MulticastAnimEventState(ReplicatedAnimEvents);
		}
		Owner->ForceNetUpdate();
	}
}

void UProject_JReplicatedAnimEventComponent::MulticastAnimEventState_Implementation(
	FProject_JReplicatedAnimEventState EventState)
{
	const AActor* Owner = GetOwner();
	if (!Owner || Owner->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	const APawn* PawnOwner = Cast<APawn>(Owner);
	if (PawnOwner && PawnOwner->IsLocallyControlled())
	{
		return;
	}
	ApplyReplicatedEvents(EventState);
}

void UProject_JReplicatedAnimEventComponent::OnRep_ReplicatedAnimEvents()
{
	ApplyReplicatedEvents(ReplicatedAnimEvents);
}

void UProject_JReplicatedAnimEventComponent::ApplyReplicatedEvents(
	const FProject_JReplicatedAnimEventState& CurrentState)
{
	if (!LocomotionAnimStateComponent)
	{
		return;
	}

	bool bMovePending = IsSequenceNewer(CurrentState.MoveSequence, LastAppliedMoveSequence);
	bool bLandingPending = IsSequenceNewer(CurrentState.LandingRevision, LastAppliedLandingRevision);
	bool bFallOffPending = IsSequenceNewer(CurrentState.FallOffStartCounter, LastAppliedFallOffCounter);

	// Apply coalesced state in the authoritative server order. This prevents an old
	// MoveStart from cancelling a newer landing when both arrive in one net update.
	while (bMovePending || bLandingPending || bFallOffPending)
	{
		const bool bMoveBeatsLanding = !bLandingPending || IsOrderBeforeOrEqual(CurrentState.MoveEventOrder, CurrentState.LandingEventOrder);
		const bool bMoveBeatsFallOff = !bFallOffPending || IsOrderBeforeOrEqual(CurrentState.MoveEventOrder, CurrentState.FallOffEventOrder);
		if (bMovePending && bMoveBeatsLanding && bMoveBeatsFallOff)
		{
			ApplyRemoteMoveState(CurrentState);
			bMovePending = false;
		}
		else if (bLandingPending && (!bFallOffPending || IsOrderBeforeOrEqual(CurrentState.LandingEventOrder, CurrentState.FallOffEventOrder)))
		{
			ApplyRemoteLandingState(CurrentState);
			bLandingPending = false;
		}
		else
		{
			ApplyRemoteFallOffState(CurrentState);
			bFallOffPending = false;
		}
	}
}

void UProject_JReplicatedAnimEventComponent::ApplyRemoteMoveState(const FProject_JReplicatedAnimEventState& State)
{
	LastAppliedMoveSequence = State.MoveSequence;
	if (!IsSequenceNewer(State.MoveEventOrder, LastAppliedSemanticEventOrder))
	{

		return;
	}
	LastAppliedSemanticEventOrder = State.MoveEventOrder;
	RequestUrgentRemoteAnimationUpdate();
	if (State.bIsMoving)
	{
		LocomotionAnimStateComponent->HandleReplicatedMoveStarted(State.bIsSprinting);
	}
	else
	{
		LocomotionAnimStateComponent->HandleReplicatedMoveStopped(State.bIsSprinting);
	}


}

void UProject_JReplicatedAnimEventComponent::ApplyRemoteLandingState(const FProject_JReplicatedAnimEventState& State)
{
	LastAppliedLandingRevision = State.LandingRevision;
	if (!IsSequenceNewer(State.LandingEventOrder, LastAppliedSemanticEventOrder))
	{

		return;
	}
	LastAppliedSemanticEventOrder = State.LandingEventOrder;
	RequestUrgentRemoteAnimationUpdate(State.bLandingActive);
	const float EventAge = ResolveServerEventAgeSeconds(State.LandingServerTimeSeconds);
	if (State.bLandingActive)
	{
		LocomotionAnimStateComponent->HandleReplicatedLandingStarted(
			State.LandingSequence, EventAge, State.LandingImpactSpeed,
			State.bLandingWasMoving, State.bLandingWasSprinting, State.bLandingWasHeavy);
	}
	else
	{
		LocomotionAnimStateComponent->HandleReplicatedLandingCancelled(State.LandingSequence);
	}


}

void UProject_JReplicatedAnimEventComponent::ApplyRemoteFallOffState(const FProject_JReplicatedAnimEventState& State)
{
	LastAppliedFallOffCounter = State.FallOffStartCounter;
	if (!IsSequenceNewer(State.FallOffEventOrder, LastAppliedSemanticEventOrder))
	{

		return;
	}
	LastAppliedSemanticEventOrder = State.FallOffEventOrder;
	RequestUrgentRemoteAnimationUpdate();
	LocomotionAnimStateComponent->HandleReplicatedFallOffStarted();
}


float UProject_JReplicatedAnimEventComponent::ResolveServerEventAgeSeconds(float ServerTimeSeconds) const
{
	return ServerTimeSeconds > 0.0f
		? FMath::Max(0.0f, GetServerWorldTimeSeconds(GetWorld()) - ServerTimeSeconds)
		: 0.0f;
}

void UProject_JReplicatedAnimEventComponent::RequestUrgentRemoteAnimationUpdate(bool bAirBoundary) const
{
	const AProject_JPlayerCharacter* PlayerCharacter = Cast<AProject_JPlayerCharacter>(GetOwner());
	if (!PlayerCharacter)
	{
		return;
	}
	if (!AnimationUpdateCoordinator)
	{
		return;
	}
	const UProject_JLocomotionProfile* Profile = PlayerCharacter->GetLocomotionProfile();
	const float Duration = Profile
		? Profile->RemoteVisualPolicy.UrgentOneShotAnimationUpdateDuration
		: 0.10f;
	using EPose = UProject_JAnimationUpdateCoordinatorComponent::EUrgentPose;
	AnimationUpdateCoordinator->RequestUrgentRemoteAnimationUpdate(Duration, bAirBoundary ? EPose::Landing : EPose::FullWindow);
}
