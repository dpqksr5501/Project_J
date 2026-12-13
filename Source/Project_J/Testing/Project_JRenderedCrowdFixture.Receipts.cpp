#include "Testing/Project_JRenderedCrowdFixture.h"

#include "Project_JPlayerCharacter.h"
#include "NetworkPredictionComponent.h"
#include "Misc/FileHelper.h"
#include "UObject/UnrealType.h"

void UProject_JRenderedCrowdFixture::ObserveRemoteReceipt(int32 Index, const AProject_JPlayerCharacter& Player, bool bAttack)
{
#if !UE_BUILD_SHIPPING
	static const auto* Simulated = FindFProperty<FStructProperty>(UNetworkPredictionComponent::StaticClass(), TEXT("ReplicationProxy_Simulated"));
	auto& Receipt = RemoteReceipts[Index];
	if (Receipt.bInvalid) return;
	if (!bAttack && NetworkMotionWitness[200 + Index].Samples == 0)
		Receipt.Component = Player.FindComponentByClass<UNetworkPredictionComponent>();
	auto* Component = Receipt.Component.Get();
	if (!Simulated || !Component || Component->GetOwner() != &Player || !Component->IsRegistered() ||
		Player.GetLocalRole() != ROLE_SimulatedProxy || !FReplicationProxy::IsModelWireObservationEnabled() ||
		FReplicationProxy::HasUnsupportedModelWireThread())
	{
		Receipt.bInvalid = true;
		return;
	}
	const auto Wire = Simulated->ContainerPtrToValuePtr<FReplicationProxy>(Component)->GetModelWireObservation();
	const double Now = FPlatformTime::Seconds();
	if (Wire.Status == ENPModelWireStatus::AwaitingReceive || Wire.Status == ENPModelWireStatus::BeforeCapture ||
		(Wire.Status == ENPModelWireStatus::ReceiveApplied && Wire.EventSeconds < RemoteReceiptStart))
	{
		if (Receipt.Serial) Receipt.bInvalid = true;
		return;
	}
	if (Wire.Status != ENPModelWireStatus::ReceiveApplied || !Wire.EventSerial || !Wire.BindingEpoch || Wire.SimID <= 0 ||
		!FMath::IsFinite(Wire.EventSeconds) || Wire.EventSeconds > Now || Wire.EventSeconds < Receipt.LastDecode ||
		Wire.EventSerial < Receipt.Serial || (Wire.EventSerial == Receipt.Serial && Wire.EventSeconds != Receipt.LastDecode) ||
		(Receipt.Serial && (Receipt.SimID != Wire.SimID || Receipt.Epoch != Wire.BindingEpoch)))
	{
		Receipt.bInvalid = true;
		return;
	}
	if (bAttack)
	{
		// Keep the original jump window immutable. The process-wide metadata
		// level, restored by the focused capture, continues without scalar IO.
		if (!Receipt.Serial || Wire.EventSerial < Receipt.AttackSerial || Wire.EventSeconds < Receipt.AttackDecode ||
			(Wire.EventSerial == Receipt.AttackSerial && Wire.EventSeconds != Receipt.AttackDecode))
		{
			Receipt.bInvalid = true;
			return;
		}
		const double Age = (Now - Wire.EventSeconds) * 1000.;
		if (!Receipt.AttackSamples) Receipt.OnsetAgeMS = Age;
		else if (Receipt.AttackSerial != Wire.EventSerial)
		{
			++Receipt.AttackChanges;
			++CombatReceiptFrame.Changed;
		}
		++CombatReceiptFrame.Observed;
		CombatReceiptFrame.Over250 += Age > 250.;
		CombatReceiptFrame.PeakMS = FMath::Max(CombatReceiptFrame.PeakMS, Age);
		Receipt.AttackSerial = Wire.EventSerial;
		Receipt.AttackDecode = Wire.EventSeconds;
		Receipt.AttackMaxAgeMS = FMath::Max(Receipt.AttackMaxAgeMS, Age);
		++Receipt.AttackSamples;
		return;
	}
	if (Receipt.Serial != Wire.EventSerial)
	{
		if (Receipt.Serial)
		{
			Receipt.Coalesced += Wire.EventSerial - Receipt.Serial - 1;
			Receipt.MaxGapMS = FMath::Max(Receipt.MaxGapMS, (Wire.EventSeconds - Receipt.LastDecode) * 1000.);
		}
		++Receipt.Distinct;
		Receipt.Serial = Wire.EventSerial;
		Receipt.Epoch = Wire.BindingEpoch;
		Receipt.SimID = Wire.SimID;
		Receipt.LastDecode = Wire.EventSeconds;
	}
	const double AgeMS = (Now - Receipt.LastDecode) * 1000.;
	++Receipt.Observations;
	Receipt.MaxAgeMS = FMath::Max(Receipt.MaxAgeMS, AgeMS);
	Receipt.bEndedStale = AgeMS > 250.;
	Receipt.Over250 += Receipt.bEndedStale;
#endif
}

bool UProject_JRenderedCrowdFixture::WriteRemoteReceipts() const
{
	if (RemoteReceipts.Num() != 200 || NetworkMotionWitness.Num() != 400 || Players.Num() != 200) return false;
	FString Data = TEXT("actor_id,role,stable,total,observed,distinct,coalesced,max_age_ms,max_gap_ms,over250,ended_stale,first_montage_s\n");
	if (bCombatReceipts)
	{
		Data.RemoveFromEnd(TEXT("\n"));
		Data += TEXT(",attack_samples,attack_changes,onset_age_ms,attack_max_age_ms\n");
	}
	for (int32 Index = 1; Index < 200; ++Index)
	{
		const auto& Witness = NetworkMotionWitness[200 + Index];
		const auto& Sample = RemoteReceipts[Index];
		const auto* Player = Players[Index].Get();
		const bool bStable = !Sample.bInvalid && Witness.bIdentityStable && !Witness.InvalidSamples && Player &&
			Witness.ObjectKey == FObjectKey(Player) && Player->GetLocalRole() == ROLE_SimulatedProxy;
		Data += FString::Printf(TEXT("%llu,%d,%d,%d,%d,%d,%llu,%.6f,%.6f,%d,%d,%.9f\n"),
			Witness.ActorId, Witness.Role, bStable, Witness.Samples, Sample.Observations, Sample.Distinct, Sample.Coalesced,
			Sample.MaxAgeMS, Sample.MaxGapMS, Sample.Over250, Sample.bEndedStale, Sample.FirstMontageSeconds);
		if (bCombatReceipts)
		{
			if (!bStable || Sample.AttackSamples <= 0) return false;
			Data.RemoveFromEnd(TEXT("\n"));
			Data += FString::Printf(TEXT(",%d,%d,%.6f,%.6f\n"), Sample.AttackSamples, Sample.AttackChanges,
				Sample.OnsetAgeMS, Sample.AttackMaxAgeMS);
		}
	}
	return FFileHelper::SaveStringToFile(Data, *(Output / TEXT("remote-receipts.csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
