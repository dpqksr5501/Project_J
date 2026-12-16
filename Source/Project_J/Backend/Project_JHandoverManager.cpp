#include "Backend/Project_JHandoverManager.h"
#include "Backend/Project_JHandoverTransport.h"
#include "GameFramework/Actor.h"
#include "Misc/Crc.h"
#include "Network/Project_JHandoverSerializable.h"
#include "Project_J.h"
#include "Async/Async.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include <atomic>

namespace { constexpr double AllowedEnvelopeFutureSkewSeconds = 3.0; }

bool UProject_JHandoverManager::HasValidTimingConfiguration() const
{
	// Config metadata is authoring guidance; ini/native input still needs the
	// same bounded replay contract. An unlimited envelope cannot outlive a
	// bounded in-memory receipt and still promise idempotency.
	return FMath::IsFinite(MaxEnvelopeAgeSeconds) && MaxEnvelopeAgeSeconds > 0.0f &&
		FMath::IsFinite(AckTimeoutSeconds) && AckTimeoutSeconds >= 0.05f &&
		FMath::IsFinite(RetryDelaySeconds) && RetryDelaySeconds >= 0.0f &&
		FMath::IsFinite(TerminalRecordTtlSeconds) && TerminalRecordTtlSeconds >= 1.0f;
}

void UProject_JHandoverManager::Initialize(FSubsystemCollectionBase& Collection)
{
	++LifetimeRevision;
	Super::Initialize(Collection);
	bShuttingDown = false;
}

void UProject_JHandoverManager::EnsureTickerRunning()
{
	if (!bShuttingDown && !TickHandle.IsValid())
	{
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &UProject_JHandoverManager::Tick));
	}
}

void UProject_JHandoverManager::StopTickerIfIdle()
{
	if (TickHandle.IsValid() && HandoverStates.IsEmpty() && AppliedTransferIds.IsEmpty() && ApplyingTransferIds.IsEmpty())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
}

void UProject_JHandoverManager::Deinitialize()
{
	check(IsInGameThread());
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	++LifetimeRevision;
	bShuttingDown = true;
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	// Detach state before cancellation can invoke a transport completion.
	auto OldStates = MoveTemp(HandoverStates);
	auto OldTransport = MoveTemp(Transport);
	AppliedTransferIds.Reset();
	ApplyingTransferIds.Reset();
	if (OldTransport)
	{
		for (const auto& Pair : OldStates) { OldTransport->Cancel(Pair.Key); }
	}
	Super::Deinitialize();
}

void UProject_JHandoverManager::InitiateHandover(AActor* ActorToHandover, const FString& TargetServerNodeId)
{
	if (!ActorToHandover || TargetServerNodeId.IsEmpty())
	{
		return;
	}

	if (!ActorToHandover->HasAuthority())
	{
		UE_LOG(LogProject_J, Warning, TEXT("Ignoring handover for %s because this node does not have authority."), *GetNameSafe(ActorToHandover));
		return;
	}

	if (!Cast<IProject_JHandoverSerializable>(ActorToHandover))
	{
		UE_LOG(LogProject_J, Warning, TEXT("Actor %s does not implement Project_JHandoverSerializable."), *GetNameSafe(ActorToHandover));
		return;
	}

	FProject_JHandoverEnvelope Envelope;
	if (!BuildEnvelope(ActorToHandover, TargetServerNodeId, Envelope))
	{
		UE_LOG(LogProject_J, Warning, TEXT("Failed to build handover envelope for %s."), *GetNameSafe(ActorToHandover));
		return;
	}

	StartEnvelopeTransfer(Envelope, ActorToHandover);
}

bool UProject_JHandoverManager::StartEnvelopeTransfer(const FProject_JHandoverEnvelope& Envelope, AActor* SourceActor)
{
	return StartEnvelopeTransferChecked(Envelope, SourceActor) == EProject_JHandoverAdmission::Accepted;
}

EProject_JHandoverAdmission UProject_JHandoverManager::StartEnvelopeTransferChecked(const FProject_JHandoverEnvelope& Envelope, AActor* SourceActor)
{
	check(IsInGameThread());
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	if (bShuttingDown || !Envelope.TransferId.IsValid() || !HasValidTimingConfiguration())
	{
		return bShuttingDown ? EProject_JHandoverAdmission::Closed : EProject_JHandoverAdmission::Invalid;
	}
	if (SourceActor && (!IsValid(SourceActor) || SourceActor->IsActorBeingDestroyed() || !SourceActor->HasAuthority()))
	{ return EProject_JHandoverAdmission::Invalid; }
	TStrongObjectPtr<AActor> PinnedSource(SourceActor);
	const uint64 Revision = LifetimeRevision;
	if (HandoverStates.Contains(Envelope.TransferId))
	{
		return EProject_JHandoverAdmission::Duplicate;
	}
	if (SourceActor && HasActiveTransferForActor(SourceActor))
	{
		return EProject_JHandoverAdmission::Duplicate;
	}
	int32 ActiveCount = 0;
	int64 PendingBytes = 0;
	for (const auto& Pair : HandoverStates)
	{
		const auto State = Pair.Value.State;
		if (State != EProject_JHandoverState::Completed && State != EProject_JHandoverState::Failed && State != EProject_JHandoverState::Cancelled)
		{
			++ActiveCount;
			PendingBytes += Pair.Value.Envelope.Payload.Num();
		}
	}
	if (HandoverStates.Num() >= FMath::Max(1, MaxTrackedRecords) || ActiveCount >= FMath::Max(1, MaxActiveTransfers) ||
		PendingBytes + Envelope.Payload.Num() > FMath::Max<int64>(1, MaxPendingPayloadBytes))
	{
		return EProject_JHandoverAdmission::Overloaded;
	}
	const bool bValid = ValidateEnvelope(Envelope) == EProject_JHandoverValidationFailure::None;

	FProject_JHandoverRecord& Record = HandoverStates.Add(Envelope.TransferId);
	EnsureTickerRunning();
	Record.Actor = SourceActor;
	Record.bHasTrackedActor = (SourceActor != nullptr);
	// Invalid input remains diagnosable without retaining an arbitrary payload.
	if (bValid) { Record.Envelope = Envelope; }
	else { Record.Envelope.TransferId = Envelope.TransferId; }
	Record.State = EProject_JHandoverState::None;
	if (!bValid)
	{
		SetRecordState(
			Record,
			EProject_JHandoverState::Failed,
			EProject_JHandoverFailureReason::InvalidEnvelope);
		return EProject_JHandoverAdmission::Invalid;
	}
	const FGuid TransferId = Envelope.TransferId;
	SetRecordState(Record, EProject_JHandoverState::Preparing);
	// Notifications can cancel, add records (rehashing the map), or shut down.
	if (bShuttingDown || Revision != LifetimeRevision) { return EProject_JHandoverAdmission::Closed; }
	if (GetHandoverState(TransferId) == EProject_JHandoverState::Preparing)
	{
		DispatchTransfer(TransferId);
	}
	return EProject_JHandoverAdmission::Accepted;
}

bool UProject_JHandoverManager::IsHandoverInProgress(AActor* Actor) const
{
	// Terminal records remain for diagnostics. A previous transfer must not hide
	// a later active transfer for the same actor.
	return HasActiveTransferForActor(Actor);
}

EProject_JHandoverState UProject_JHandoverManager::GetHandoverState(const FGuid& TransferId) const
{
	if (const FProject_JHandoverRecord* Record = HandoverStates.Find(TransferId))
	{
		return Record->State;
	}
	return EProject_JHandoverState::None;
}

bool UProject_JHandoverManager::GetHandoverRecord(const FGuid& TransferId, FProject_JHandoverRecord& OutRecord) const
{
	if (const FProject_JHandoverRecord* Record = HandoverStates.Find(TransferId))
	{
		OutRecord = *Record;
		return true;
	}
	return false;
}

void UProject_JHandoverManager::CancelHandover(AActor* Actor)
{
	check(IsInGameThread());
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	if (!Actor)
	{
		return;
	}

	TArray<FGuid> TransfersToCancel;
	for (const auto& Pair : HandoverStates)
	{
		if (Pair.Value.Actor.Get() == Actor)
		{
			TransfersToCancel.Add(Pair.Key);
		}
	}
	for (const FGuid& TransferId : TransfersToCancel)
	{
		CancelHandoverByTransferId(TransferId);
	}
}

void UProject_JHandoverManager::CancelHandoverByTransferId(const FGuid& TransferId)
{
	check(IsInGameThread());
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	FProject_JHandoverRecord* Record = HandoverStates.Find(TransferId);
	if (!Record ||
		Record->State == EProject_JHandoverState::Completed ||
		Record->State == EProject_JHandoverState::Failed ||
		Record->State == EProject_JHandoverState::Cancelled)
	{
		return;
	}

	const FGuid CancelledId = TransferId;
	const auto ActiveTransport = Transport;
	SetRecordState(*Record, EProject_JHandoverState::Cancelled, EProject_JHandoverFailureReason::Cancelled);
	if (ActiveTransport) { ActiveTransport->Cancel(CancelledId); }
}

bool UProject_JHandoverManager::BuildEnvelope(
	AActor* ActorToHandover,
	const FString& TargetServerNodeId,
	FProject_JHandoverEnvelope& OutEnvelope) const
{
	check(IsInGameThread());
	if (bShuttingDown || !HasValidTimingConfiguration() || !IsValid(ActorToHandover) || ActorToHandover->IsActorBeingDestroyed() || !ActorToHandover->HasAuthority()) return false;
	TStrongObjectPtr<UProject_JHandoverManager> PinnedThis(const_cast<UProject_JHandoverManager*>(this));
	TStrongObjectPtr<AActor> PinnedActor(ActorToHandover);
	const uint64 Revision = LifetimeRevision;
	IProject_JHandoverSerializable* SerializableActor = Cast<IProject_JHandoverSerializable>(ActorToHandover);
	if (!SerializableActor || TargetServerNodeId.IsEmpty())
	{
		return false;
	}

	FProject_JHandoverEnvelope Candidate;
	Candidate.ActorClassPath = ActorToHandover->GetClass()->GetPathName();
	Candidate.SourceNodeId = LocalNodeId;
	Candidate.TargetNodeId = TargetServerNodeId;
	SerializableActor->SerializeForHandover(Candidate.Payload);
	if (bShuttingDown || Revision != LifetimeRevision || !IsValid(ActorToHandover) || ActorToHandover->IsActorBeingDestroyed() ||
		!ActorToHandover->HasAuthority() || Candidate.SourceNodeId != LocalNodeId || Candidate.Payload.Num() > FMath::Max(1, MaxPayloadBytes))
	{
		return false;
	}

	Candidate.TransferId = FGuid::NewGuid();
	Candidate.Timestamp = FDateTime::UtcNow();
	Candidate.PayloadChecksum = CalculatePayloadChecksum(Candidate.Payload);
	if (ValidateEnvelope(Candidate) != EProject_JHandoverValidationFailure::None) return false;
	OutEnvelope = MoveTemp(Candidate);
	return true;
}

EProject_JHandoverValidationFailure UProject_JHandoverManager::ValidateEnvelope(
	const FProject_JHandoverEnvelope& Envelope) const
{
	if (!HasValidTimingConfiguration()) { return EProject_JHandoverValidationFailure::InvalidConfiguration; }
	if (Envelope.Version != 1)
	{
		return EProject_JHandoverValidationFailure::UnsupportedVersion;
	}
	if (!Envelope.TransferId.IsValid())
	{
		return EProject_JHandoverValidationFailure::InvalidTransferId;
	}
	if (Envelope.ActorClassPath.IsEmpty() || Envelope.ActorClassPath.Len() > 512)
	{
		return EProject_JHandoverValidationFailure::InvalidActorClass;
	}
	if (Envelope.SourceNodeId.IsEmpty() || Envelope.TargetNodeId.IsEmpty() || Envelope.SourceNodeId.Len() > 256 || Envelope.TargetNodeId.Len() > 256)
	{
		return EProject_JHandoverValidationFailure::InvalidNode;
	}
	if (Envelope.Timestamp == FDateTime::MinValue())
	{
		return EProject_JHandoverValidationFailure::InvalidTimestamp;
	}

	const FTimespan EnvelopeAge = FDateTime::UtcNow() - Envelope.Timestamp;
	if (EnvelopeAge.GetTotalSeconds() < -AllowedEnvelopeFutureSkewSeconds ||
		(MaxEnvelopeAgeSeconds > 0.0f && EnvelopeAge.GetTotalSeconds() > MaxEnvelopeAgeSeconds))
	{
		return EProject_JHandoverValidationFailure::InvalidTimestamp;
	}
	if (Envelope.Payload.Num() > FMath::Max(1, MaxPayloadBytes))
	{
		return EProject_JHandoverValidationFailure::PayloadTooLarge;
	}
	if (Envelope.PayloadChecksum != CalculatePayloadChecksum(Envelope.Payload))
	{
		return EProject_JHandoverValidationFailure::ChecksumMismatch;
	}

	return EProject_JHandoverValidationFailure::None;
}

bool UProject_JHandoverManager::ApplyEnvelope(
	AActor* DestinationActor,
	const FProject_JHandoverEnvelope& Envelope)
{
	const auto Result = ApplyEnvelopeChecked(DestinationActor, Envelope);
	return Result == EProject_JHandoverApplyResult::Applied || Result == EProject_JHandoverApplyResult::AlreadyApplied;
}

EProject_JHandoverApplyResult UProject_JHandoverManager::ApplyEnvelopeChecked(
	AActor* DestinationActor, const FProject_JHandoverEnvelope& Envelope)
{
	check(IsInGameThread());
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	const uint64 Revision = LifetimeRevision;
	if (bShuttingDown || !IsValid(DestinationActor) || DestinationActor->IsActorBeingDestroyed() || !DestinationActor->HasAuthority())
	{
		return EProject_JHandoverApplyResult::Rejected;
	}
	TStrongObjectPtr<AActor> PinnedActor(DestinationActor);
	if (ValidateEnvelope(Envelope) != EProject_JHandoverValidationFailure::None)
	{
		return EProject_JHandoverApplyResult::Rejected;
	}
	// Own the bounded validated packet before calling an external apply implementation.
	const FProject_JHandoverEnvelope Snapshot = Envelope;

	PruneReplayWindow();
	if (Snapshot.TargetNodeId != LocalNodeId ||
		Snapshot.ActorClassPath != DestinationActor->GetClass()->GetPathName())
	{
		return EProject_JHandoverApplyResult::Rejected;
	}
	const FSHAHash Digest = FSHA1::HashBuffer(Snapshot.Payload.GetData(), Snapshot.Payload.Num());
	if (const FApplyReceipt* Receipt = AppliedTransferIds.Find(Snapshot.TransferId))
	{
		return Receipt->Destination.Get() == DestinationActor && Receipt->Digest == Digest && Receipt->SourceNodeId == Snapshot.SourceNodeId
			? EProject_JHandoverApplyResult::AlreadyApplied : EProject_JHandoverApplyResult::Rejected;
	}
	if (ApplyingTransferIds.Contains(Snapshot.TransferId)) { return EProject_JHandoverApplyResult::InProgress; }
	if (AppliedTransferIds.Num() + ApplyingTransferIds.Num() >= FMath::Max(1, MaxApplyReceipts))
	{
		return EProject_JHandoverApplyResult::Overloaded;
	}

	IProject_JHandoverSerializable* SerializableActor = Cast<IProject_JHandoverSerializable>(DestinationActor);
	if (!SerializableActor)
	{
		return EProject_JHandoverApplyResult::Rejected;
	}

	const FGuid TransferId = Snapshot.TransferId;
	ApplyingTransferIds.Add(TransferId);
	const FString SourceNodeId = Snapshot.SourceNodeId;
	ON_SCOPE_EXIT { if (Revision == LifetimeRevision) ApplyingTransferIds.Remove(TransferId); };
	if (!SerializableActor->TryApplyHandoverSnapshot(Snapshot.Payload) || bShuttingDown || Revision != LifetimeRevision ||
		!IsValid(DestinationActor) || DestinationActor->IsActorBeingDestroyed() || !DestinationActor->HasAuthority())
	{
		return EProject_JHandoverApplyResult::Rejected;
	}
	AppliedTransferIds.Add(TransferId, { FDateTime::UtcNow(), Digest, DestinationActor, SourceNodeId });
	EnsureTickerRunning();
	return EProject_JHandoverApplyResult::Applied;
}

int32 UProject_JHandoverManager::CalculatePayloadChecksum(const TArray<uint8>& Payload) const
{
	return static_cast<int32>(FCrc::MemCrc32(Payload.GetData(), Payload.Num()));
}

void UProject_JHandoverManager::SetTransport(TSharedPtr<IProject_JHandoverTransport> InTransport)
{
	if (bShuttingDown) { return; }
	Transport = MoveTemp(InTransport);
}

void UProject_JHandoverManager::TickHandover(float DeltaSeconds)
{
	check(IsInGameThread());
	if (bShuttingDown || bTicking || !HasValidTimingConfiguration() || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds < 0.0f) { return; }
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	const uint64 Revision = LifetimeRevision;
	TGuardValue<bool> TickGuard(bTicking, true);
	const float SafeDeltaSeconds = FMath::Max(0.0f, DeltaSeconds);
	if (const auto ActiveTransport = Transport)
	{
		ActiveTransport->Tick(SafeDeltaSeconds);
	}
	if (bShuttingDown || Revision != LifetimeRevision) { return; }

	if (!HandoverStates.IsEmpty())
	{
		TArray<FGuid> TransfersToDispatch;
		TArray<FGuid> TransfersToTimeout;
		TArray<FGuid> RecordsToRemove;

		TArray<FGuid> TransferIds;
		HandoverStates.GetKeys(TransferIds);
		for (const FGuid& TransferId : TransferIds)
		{
			FProject_JHandoverRecord* Found = HandoverStates.Find(TransferId);
			if (!Found) { continue; }
			FProject_JHandoverRecord& Record = *Found;
			Record.StateElapsedTime = static_cast<float>(FMath::Min(double(Record.StateElapsedTime) + double(SafeDeltaSeconds), double(MAX_flt)));

			// Commit cancellation before notifying transport or external listeners.
			if (Record.bHasTrackedActor && !Record.Actor.IsValid() &&
				Record.State != EProject_JHandoverState::Completed &&
				Record.State != EProject_JHandoverState::Failed &&
				Record.State != EProject_JHandoverState::Cancelled)
			{
				CancelHandoverByTransferId(TransferId);
				continue;
			}

			// Retain lightweight terminal metadata for diagnostics, then expire it.
			if (Record.State == EProject_JHandoverState::Completed ||
				Record.State == EProject_JHandoverState::Failed ||
				Record.State == EProject_JHandoverState::Cancelled)
			{
				if (Record.StateElapsedTime >= FMath::Max(1.0f, TerminalRecordTtlSeconds))
				{
					RecordsToRemove.Add(TransferId);
				}
				continue;
			}

			if (Record.State == EProject_JHandoverState::Preparing && Record.RetryDelayRemaining > 0.0f)
			{
				Record.RetryDelayRemaining -= SafeDeltaSeconds;
				if (Record.RetryDelayRemaining <= 0.0f)
				{
					TransfersToDispatch.Add(TransferId);
				}
			}
			else if (Record.State == EProject_JHandoverState::AwaitingAck &&
				Record.StateElapsedTime >= FMath::Max(0.05f, AckTimeoutSeconds))
			{
				TransfersToTimeout.Add(TransferId);
			}
		}

		for (const FGuid& TransferId : RecordsToRemove)
		{
			HandoverStates.Remove(TransferId);
		}
		for (const FGuid& TransferId : TransfersToDispatch)
		{
			DispatchTransfer(TransferId);
		}
		for (const FGuid& TransferId : TransfersToTimeout)
		{
			if (FProject_JHandoverRecord* Record = HandoverStates.Find(TransferId))
			{
				if (const auto ActiveTransport = Transport)
				{
					ActiveTransport->Cancel(TransferId);
				}
				Record = HandoverStates.Find(TransferId);
				if (Record && Record->State == EProject_JHandoverState::AwaitingAck)
				{
					ScheduleRetry(*Record, EProject_JHandoverFailureReason::TimedOut);
				}
			}
		}
	}

	ReplayPruneAccumulator += SafeDeltaSeconds;
	if (!AppliedTransferIds.IsEmpty() && ReplayPruneAccumulator >= 5.0f)
	{
		ReplayPruneAccumulator = 0.0f;
		PruneReplayWindow();
	}
}

bool UProject_JHandoverManager::Tick(float DeltaSeconds)
{
	TickHandover(DeltaSeconds);
	if (HandoverStates.IsEmpty() && AppliedTransferIds.IsEmpty() && ApplyingTransferIds.IsEmpty())
	{
		TickHandle.Reset();
		return false;
	}
	return true;
}

void UProject_JHandoverManager::DispatchTransfer(const FGuid& TransferId)
{
	check(IsInGameThread());
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	// The caller may pass an ID stored inside the map. Own it across notifications.
	const FGuid Id = TransferId;
	FProject_JHandoverRecord* Record = HandoverStates.Find(Id);
	if (!Record || Record->State != EProject_JHandoverState::Preparing)
	{
		return;
	}
	if (!Transport)
	{
		FailTransfer(*Record, EProject_JHandoverFailureReason::TransportUnavailable);
		return;
	}

	++Record->AttemptCount;
	SetRecordState(*Record, EProject_JHandoverState::Sending);
	Record = HandoverStates.Find(Id);
	if (!Record || Record->State != EProject_JHandoverState::Sending) { return; }

	FProject_JHandoverTransportRequest Request;
	Request.Envelope = Record->Envelope;
	Request.Attempt = Record->AttemptCount;
	SetRecordState(*Record, EProject_JHandoverState::AwaitingAck);
	Record = HandoverStates.Find(Id);
	if (!Record || Record->State != EProject_JHandoverState::AwaitingAck) { return; }
	const auto ActiveTransport = Transport;
	if (!ActiveTransport) { FailTransfer(*Record, EProject_JHandoverFailureReason::TransportUnavailable); return; }
	// Bind this callback to its own request before dispatch. Adapters may deliver
	// from workers or reenter inline; one matching response or dispatch failure
	// claims the attempt before any GT task is queued. Unrelated packets do not.
	const int32 Attempt = Request.Attempt;
	const auto CompletionClaimed = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
	const bool bDispatched = ActiveTransport->Send(
		Request,
		[WeakThis = TWeakObjectPtr<UProject_JHandoverManager>(this), Revision = LifetimeRevision, Id, Attempt, CompletionClaimed](
			const FProject_JHandoverTransportResponse& Response)
		{
			// Value-only checks on the invoking thread. Resolve UObjects only on GT.
			if (Response.TransferId != Id || Response.Attempt != Attempt || CompletionClaimed->exchange(true)) { return; }
			if (IsInGameThread())
			{
				if (UProject_JHandoverManager* Manager = WeakThis.Get(); Manager && Manager->LifetimeRevision == Revision)
				{
					Manager->HandleTransportResponse(Response);
				}
				return;
			}

			AsyncTask(ENamedThreads::GameThread, [WeakThis, Response, Revision]()
			{
				if (UProject_JHandoverManager* Manager = WeakThis.Get(); Manager && Manager->LifetimeRevision == Revision)
				{
					Manager->HandleTransportResponse(Response);
				}
			});
		});

	// A matching worker response may already be queued when Send reports false.
	// Let that claimed completion win, just like the existing inline response.
	if (!bDispatched && !CompletionClaimed->exchange(true))
	{
		Record = HandoverStates.Find(Id);
		if (Record && Record->State == EProject_JHandoverState::AwaitingAck && Record->AttemptCount == Request.Attempt)
		{
			ScheduleRetry(*Record, EProject_JHandoverFailureReason::DispatchFailed);
		}
	}
}

void UProject_JHandoverManager::HandleTransportResponse(
	const FProject_JHandoverTransportResponse& Response)
{
	check(IsInGameThread());
	TStrongObjectPtr<ThisClass> PinnedThis(this);
	FProject_JHandoverRecord* Record = HandoverStates.Find(Response.TransferId);
	if (!Record ||
		Record->State != EProject_JHandoverState::AwaitingAck ||
		Response.Attempt != Record->AttemptCount)
	{
		return;
	}

	switch (Response.Outcome)
	{
	case EProject_JHandoverTransportOutcome::Accepted:
		CompleteTransfer(*Record);
		break;
	case EProject_JHandoverTransportOutcome::Rejected:
		FailTransfer(*Record, EProject_JHandoverFailureReason::Rejected);
		break;
	case EProject_JHandoverTransportOutcome::TransportError:
	default:
		ScheduleRetry(*Record, EProject_JHandoverFailureReason::DispatchFailed);
		break;
	}
}

void UProject_JHandoverManager::ScheduleRetry(
	FProject_JHandoverRecord& Record,
	EProject_JHandoverFailureReason FailureReason)
{
	if (Record.AttemptCount > FMath::Max(0, MaxRetryCount))
	{
		FailTransfer(Record, FailureReason);
		return;
	}

	const FGuid Id = Record.Envelope.TransferId;
	Record.RetryDelayRemaining = FMath::Max(0.0f, RetryDelaySeconds);
	SetRecordState(Record, EProject_JHandoverState::Preparing, FailureReason);
	const FProject_JHandoverRecord* Current = HandoverStates.Find(Id);
	if (Current && Current->State == EProject_JHandoverState::Preparing && Current->RetryDelayRemaining <= 0.0f)
	{
		DispatchTransfer(Id);
	}
}

void UProject_JHandoverManager::CompleteTransfer(FProject_JHandoverRecord& Record)
{
	const FGuid Id = Record.Envelope.TransferId;
	SetRecordState(Record, EProject_JHandoverState::Ghosting);
	FProject_JHandoverRecord* Current = HandoverStates.Find(Id);
	if (!Current || Current->State != EProject_JHandoverState::Ghosting) { return; }
	SetRecordState(*Current, EProject_JHandoverState::SwitchingAuthority);
	Current = HandoverStates.Find(Id);
	if (!Current || Current->State != EProject_JHandoverState::SwitchingAuthority) { return; }
	SetRecordState(*Current, EProject_JHandoverState::Completed);
}

void UProject_JHandoverManager::FailTransfer(
	FProject_JHandoverRecord& Record,
	EProject_JHandoverFailureReason FailureReason)
{
	SetRecordState(Record, EProject_JHandoverState::Failed, FailureReason);
}

void UProject_JHandoverManager::SetRecordState(
	FProject_JHandoverRecord& Record,
	EProject_JHandoverState NewState,
	EProject_JHandoverFailureReason FailureReason)
{
	Record.State = NewState;
	Record.FailureReason = FailureReason;
	Record.StateElapsedTime = 0.0f;

	// Release the large payload immediately while retaining diagnostic metadata.
	if (NewState == EProject_JHandoverState::Completed ||
		NewState == EProject_JHandoverState::Failed ||
		NewState == EProject_JHandoverState::Cancelled)
	{
		Record.Envelope.Payload.Empty();
	}

	OnHandoverStateChanged.Broadcast(
		Record.Envelope.TransferId,
		NewState,
		FailureReason);
}

bool UProject_JHandoverManager::HasActiveTransferForActor(const AActor* Actor) const
{
	if (!Actor)
	{
		return false;
	}

	for (const auto& Pair : HandoverStates)
	{
		const FProject_JHandoverRecord& Record = Pair.Value;
		if (Record.Actor.Get() == Actor &&
			(Record.State == EProject_JHandoverState::Preparing ||
				Record.State == EProject_JHandoverState::Sending ||
				Record.State == EProject_JHandoverState::AwaitingAck ||
				Record.State == EProject_JHandoverState::Ghosting ||
				Record.State == EProject_JHandoverState::SwitchingAuthority))
		{
			return true;
		}
	}
	return false;
}

void UProject_JHandoverManager::PruneReplayWindow()
{
	const FDateTime ReplayCutoff = FDateTime::UtcNow() - FTimespan::FromSeconds(
		FMath::Max(60.0, static_cast<double>(MaxEnvelopeAgeSeconds) + AllowedEnvelopeFutureSkewSeconds));
	for (auto It = AppliedTransferIds.CreateIterator(); It; ++It)
	{
		if (It.Value().AppliedAt < ReplayCutoff)
		{
			It.RemoveCurrent();
		}
	}
}
