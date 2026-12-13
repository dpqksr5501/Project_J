#include "Network/Project_JIpNetDriver.h"

#include "Engine/NetworkDelegates.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#if UE_WITH_IRIS
#include "Engine/GameInstance.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "Game/Project_JPlayerState.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Network/Project_JCrowdDensityNetObjectFilter.h"
#include "Optimization/Project_JServerLoadGovernorSubsystem.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JNPCCharacter.h"
#include "Social/Project_JSocialSubsystem.h"
#endif

FProjectJImpactDispatch FProjectJImpactDispatch::Send(TConstArrayView<uint32> Recipients, TFunctionRef<bool(uint32)> SendOne)
{
	FProjectJImpactDispatch Result;
	for (const uint32 Id : Recipients)
	{
		if (SendOne(Id)) ++Result.Handled;
		else
		{
			++Result.Rejected;
			// Until the first accepted RPC a native multicast is still safe.
			// A later failure must not starve the rest of either party.
			if (!Result.Handled) break;
		}
	}
	return Result;
}

namespace
{
#if UE_WITH_IRIS
DEFINE_LOG_CATEGORY_STATIC(LogProjectJImpactAudience, Log, All);
TAutoConsoleVariable<int32> CVarBudgetImpactRecipients(
	TEXT("ProjectJ.Net.BudgetImpactRecipients"), 1,
	TEXT("Use the previous Iris crowd audience for optional hit effects on dedicated servers."));

bool ProtectImpactParty(APawn* Pawn, UReplicationSystem* System, UProject_JSocialSubsystem* Social,
	FProjectJImpactRecipients& Recipients)
{
	if (!IsValid(Pawn) || Pawn->IsActorBeingDestroyed()) return false;
	auto* State = Pawn->GetPlayerState<AProject_JPlayerState>();
	if (!State) return Pawn->IsA<AProject_JNPCCharacter>() && !Pawn->GetNetConnection();
	if (State->GetPawn() != Pawn) return false;
	const auto Include = [&](AProject_JPlayerState* Player)
	{
		const auto* Controller = Cast<APlayerController>(Player->GetOwner());
		auto* Connection = Controller ? Controller->GetNetConnection() : nullptr;
		if (!IsValid(Connection) || Connection->GetConnectionState() != USOCK_Open ||
			!Connection->GetConnectionHandle().IsValid() || Controller->GetPlayerState<AProject_JPlayerState>() != Player) return false;
		const uint32 Id = Connection->GetConnectionHandle().GetParentConnectionId();
		if (!Id || System->GetConnectionUserData(Id) != Connection) return false;
		Recipients.AddUnique(Id);
		return true;
	};
	if (!Include(State)) return false;
	const FName PartyId = State->GetPartyId_Implementation();
	if (PartyId.IsNone()) return true;
	FProject_JSocialGroupSnapshot Group;
	if (!Social || !Social->GetGroupSnapshot(EProject_JSocialGroupKind::Party, PartyId, Group) ||
		Group.bDeleted || Group.Members.Num() > ProjectJMaxPartyRosterMembers ||
		!Group.Members.Contains(State->GetCharacterId().Value)) return false;
	for (const FGuid& Character : Group.Members)
		if (auto* Member = Social->ResolveOnlineMember(Character); Member && !Include(Member)) return false;
	return true;
}

bool TrySendImpact(UProject_JIpNetDriver& Driver, AActor* Actor, UFunction* Function, void* Parameters,
	UProject_JAbilitySystemComponent* ASC)
{
	auto* Target = ASC ? Cast<APawn>(ASC->GetForwardedImpactTarget()) : nullptr;
	auto* Source = ASC ? Cast<APawn>(ASC->GetAvatarActor()) : nullptr;
	if (!Target || !Source || !IsValid(Actor) || Actor != ASC->GetOwner() || Actor->IsActorBeingDestroyed() ||
		Actor->GetTearOff() || Actor->GetNetDriver() != &Driver || !Actor->HasAuthority() ||
		Source->GetWorld() != Driver.GetWorld() || Target->GetWorld() != Driver.GetWorld() ||
		Driver.GetWorld()->GetNetMode() != NM_DedicatedServer || !CVarBudgetImpactRecipients.GetValueOnGameThread()) return false;
	auto* System = Driver.GetReplicationSystem();
	auto* GI = Driver.GetWorld()->GetGameInstance();
	auto* Governor = GI ? GI->GetSubsystem<UProject_JServerLoadGovernorSubsystem>() : nullptr;
	if (!System || !System->IsServer() || !Governor) return false;
	const int32 Limit = Governor->GetCombatFeedbackMaxNearbyRecipients();
	if (!FProjectJImpactDispatch::NeedsSelection(Driver.ClientConnections.Num(), 0, Limit)) return false;
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Impact_ResolveAndDispatch);
	auto* Filter = Cast<UProject_JCrowdDensityNetObjectFilter>(
		System->GetFilter(UProject_JCrowdDensityNetObjectFilter::FilterName_CrowdDensity));
	if (!Filter) return false;
	auto* Social = GI->GetSubsystem<UProject_JSocialSubsystem>();
	FProjectJImpactRecipients Recipients;
	if (!ProtectImpactParty(Source, System, Social, Recipients) || !ProtectImpactParty(Target, System, Social, Recipients) ||
		!FProjectJImpactDispatch::NeedsSelection(Driver.ClientConnections.Num(), Recipients.Num(), Limit) ||
		!Filter->AppendNearbyImpactRecipients(Source, Limit, Recipients)) return false;
	if (Recipients.IsEmpty()) return true; // All optional viewers were deliberately skipped.

	// Preserve the original GAS prediction key, parameter serializer, ASC
	// subobject and Iris scope checks. Never replay an already queued RPC.
	const auto Result = FProjectJImpactDispatch::Send(Recipients, [&](uint32 Id)
	{
		return System->SendRPC(Id, Actor, ASC, Function, Parameters);
	});
	UE_LOG(LogProjectJImpactAudience, VeryVerbose,
		TEXT("ImpactDispatch frame=%llu connections=%d limit=%d selected=%d handled=%d rejected=%d multicast=%d"),
		uint64(GFrameCounter), Driver.ClientConnections.Num(), Limit, Recipients.Num(), Result.Handled, Result.Rejected,
		int32(!Result.Handled));
	return Result.Handled != 0;
}
#endif

class FIncomingCapacityNotify final : public FNetworkNotify
{
public:
	FIncomingCapacityNotify(UProject_JIpNetDriver& InDriver, FNetworkNotify& InNext, int32 InCapacity)
		: Driver(InDriver), Next(InNext), Capacity(InCapacity) {}

	EAcceptConnection::Type NotifyAcceptingConnection() override
	{
		return Driver.ClientConnections.Num() < Capacity ? Next.NotifyAcceptingConnection() : EAcceptConnection::Ignore;
	}
	void NotifyAcceptedConnection(UNetConnection* Connection) override { Next.NotifyAcceptedConnection(Connection); }
	bool NotifyAcceptingChannel(UChannel* Channel) override { return Next.NotifyAcceptingChannel(Channel); }
	void NotifyControlMessage(UNetConnection* Connection, uint8 Type, FInBunch& Data) override
	{
		Next.NotifyControlMessage(Connection, Type, Data);
	}

private:
	UProject_JIpNetDriver& Driver;
	FNetworkNotify& Next;
	int32 Capacity;
};
}

void UProject_JIpNetDriver::ProcessRemoteFunction(AActor* Actor, UFunction* Function, void* Parameters,
	FOutParmRec* OutParms, FFrame* Stack, UObject* SubObject)
{
#if UE_WITH_IRIS
	static const FName ImpactFunction(TEXT("NetMulticast_InvokeGameplayCueExecuted_WithParams"));
	if (SubObject && Function && Function->GetFName() == ImpactFunction && Function->GetOuterUClass() == UAbilitySystemComponent::StaticClass() &&
		Function->HasAnyFunctionFlags(FUNC_NetMulticast) && !Function->HasAnyFunctionFlags(FUNC_NetReliable | FUNC_HasOutParms) &&
		!OutParms && IsInGameThread() && GetWorld() && !GetWorld()->bIsTearingDown &&
#if !UE_BUILD_SHIPPING
		!SendRPCDel.IsBound() &&
#endif
		TrySendImpact(*this, Actor, Function, Parameters, Cast<UProject_JAbilitySystemComponent>(SubObject)))
	{
		++TotalRPCsCalled;
		return;
	}
#endif
	Super::ProcessRemoteFunction(Actor, Function, Parameters, OutParms, Stack, SubObject);
}

FProjectJConnectionLimits UProject_JIpNetDriver::GetConnectionLimits() const
{
#if UE_WITH_IRIS
	if (const auto* Replication = GetReplicationSystem())
		return FProjectJConnectionLimits::ForIris(Replication->GetMaxConnectionCount(), MaxBattlePlayers);
	// Between Iris destruction and recreation there is no table to accept an ID.
	if (IsUsingIrisReplication())
		return { FMath::Clamp(MaxBattlePlayers, 1, 127), 0 };
#endif
	return { MAX_int32, MAX_int32 };
}

void UProject_JIpNetDriver::TickDispatch(float DeltaSeconds)
{
	const int32 Capacity = GetConnectionLimits().Sockets;
	if (!Notify || ServerConnection || Capacity == MAX_int32)
	{
		Super::TickDispatch(DeltaSeconds);
		return;
	}
	FNetworkNotify* Original = Notify;
	FIncomingCapacityNotify Capped(*this, *Original, Capacity);
	Notify = &Capped;
	ON_SCOPE_EXIT { if (Notify == &Capped) Notify = Original; };
	Super::TickDispatch(DeltaSeconds);
}
