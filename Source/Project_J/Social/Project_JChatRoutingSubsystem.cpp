#include "Social/Project_JChatRoutingSubsystem.h"
#include "Backend/Project_JOnlineWorldSubsystem.h"
#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Game/Project_JGameMode.h"
#include "Game/Project_JPlayerState.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Network/Project_JMMOClientBridgeComponent.h"
#include "Social/Project_JSocialSubsystem.h"
#include "TimerManager.h"

bool UProject_JChatRoutingSubsystem::GatherLocal(FVector Origin, TArray<FGuid>& Out)
{
	using namespace ProjectJ::TargetScoring;
	UWorld* World = GetWorld();
	Out.Reset();
	if (!World || World->GetNumPlayerControllers() < 32) return false;
	if (SnapshotFrame != GFrameCounter)
	{
		SnapshotFrame = GFrameCounter;
		Characters.Reset();
		TArray<FSpatialTarget> Values;
		Values.Reserve(FMath::Min(World->GetNumPlayerControllers(), FTargetSpatialSnapshot::MaxEntries));
		for (auto It = World->GetPlayerControllerIterator(); It; ++It)
		{
			const auto* PC = It->Get();
			const auto* PS = PC ? PC->GetPlayerState<AProject_JPlayerState>() : nullptr;
			if (!PS || !PC->GetPawn() || !PS->GetCharacterId().Value.IsValid()) continue;
			if (Values.Num() >= FTargetSpatialSnapshot::MaxEntries) { bReady = false; return false; }
			const int32 Id = Characters.Add(PS->GetCharacterId().Value);
			Values.Add({Id, PC->GetPawn()->GetActorLocation(), 0});
		}
		bReady = Positions.Build(MoveTemp(Values), LocalRadius);
	}
	TArray<int32> Indices;
	FSpatialQueryStats Stats;
	if (!bReady || !Positions.Query(Origin, LocalRadius, 1, Indices, Stats)) return false;
	Out.Reserve(Indices.Num());
	for (const int32 Index : Indices)
		Out.Add(Characters[Positions.GetTargets()[Index].Id]);
	return true;
}

void UProject_JChatRoutingSubsystem::StartRelay()
{
	if (PollTimer.IsValid() || !GetWorld() || GetWorld()->GetNetMode() != NM_DedicatedServer ||
		!FParse::Param(FCommandLine::Get(), TEXT("ProjectJChatRelay"))) return;
	GetWorld()->GetTimerManager().SetTimer(PollTimer, this, &ThisClass::Poll, .25f, true);
	Poll();
}

void UProject_JChatRoutingSubsystem::Deinitialize()
{
	if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(PollTimer);
	PollTimer.Invalidate();
	Super::Deinitialize();
}

void UProject_JChatRoutingSubsystem::Poll()
{
	auto* Mode = GetWorld()->GetAuthGameMode<AProject_JGameMode>();
	if (bReceiving || !Mode || Mode->IsServerDraining() || !Mode->HasOnlineChannelLease() ||
		FPlatformTime::Seconds() < RetryAt || Mode->GetNumPlayers() == 0) return;
	const FGuid Worker = Mode->GetOnlineIncarnation();
	auto Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("worker"), UProject_JOnlineWorldSubsystem::GuidText(Worker));
	const auto* Social = GetWorld()->GetGameInstance()->GetSubsystem<UProject_JSocialSubsystem>();
	if (Social && Social->UsesOnlineParties()) Body->SetNumberField(TEXT("party_version"), 1);
	bReceiving = true;
	if (!UProject_JOnlineWorldSubsystem::Submit(GetWorld(), TEXT("World"), TEXT("Chat_Receive"), Body, FGuid::NewGuid(),
		[Weak = TWeakObjectPtr<ThisClass>(this), Worker](const TSharedPtr<FJsonObject>& Response)
		{
			if (auto* Router = Weak.Get()) Router->Deliver(Response, Worker);
		}))
	{
		Deliver(nullptr, Worker);
	}
}

bool UProject_JChatRoutingSubsystem::Publish(FGuid Sender, int64 Epoch, EProject_JChatChannel Channel,
	FGuid Target, const FString& Message, bool bByMembership, int64 PartyRevision)
{
	auto* Mode = GetWorld()->GetAuthGameMode<AProject_JGameMode>();
	if (!PollTimer.IsValid() || PendingSends >= 16 || !Mode || !Mode->HasOnlineChannelLease() ||
		Mode->IsServerDraining() || FPlatformTime::Seconds() < RetryAt) return false;
	if (Channel != EProject_JChatChannel::World && Channel != EProject_JChatChannel::Whisper &&
		Channel != EProject_JChatChannel::Guild && Channel != EProject_JChatChannel::Party) return false;
	auto Body = MakeShared<FJsonObject>();
	if (Channel == EProject_JChatChannel::Party)
	{
		if (!Target.IsValid() || PartyRevision <= 0 || !bByMembership) return false;
		Body->SetNumberField(TEXT("party_version"), 1);
		Body->SetStringField(TEXT("expected_revision"), LexToString(PartyRevision));
	}
	Body->SetStringField(TEXT("worker"), UProject_JOnlineWorldSubsystem::GuidText(Mode->GetOnlineIncarnation()));
	Body->SetStringField(TEXT("character_id"), UProject_JOnlineWorldSubsystem::GuidText(Sender));
	Body->SetStringField(TEXT("session_epoch"), LexToString(Epoch));
	Body->SetStringField(TEXT("message"), Message);
	Body->SetStringField(TEXT("kind"), Channel == EProject_JChatChannel::World ? TEXT("world") :
		Channel == EProject_JChatChannel::Whisper ? TEXT("whisper") :
		Channel == EProject_JChatChannel::Party ? TEXT("party") :
		bByMembership ? TEXT("guild_member") : TEXT("guild"));
	if (Channel != EProject_JChatChannel::World)
		Body->SetStringField(TEXT("target"), UProject_JOnlineWorldSubsystem::GuidText(Target));
	++PendingSends;
	if (!UProject_JOnlineWorldSubsystem::Submit(GetWorld(), TEXT("World"), TEXT("Chat_Send"), Body, FGuid::NewGuid(),
		[Weak = TWeakObjectPtr<ThisClass>(this), Sender, Epoch, bByMembership](const TSharedPtr<FJsonObject>& Response)
		{
			auto* Router = Weak.Get();
			if (!Router) return;
			--Router->PendingSends;
			FString Status;
			if (!bByMembership || (Response && Response->TryGetStringField(TEXT("status"), Status)
				&& Status == TEXT("OK"))) return;
			auto* World = Router->GetWorld();
			auto* GI = World && !World->bIsTearingDown ? World->GetGameInstance() : nullptr;
			const auto* Social = GI ? GI->GetSubsystem<UProject_JSocialSubsystem>() : nullptr;
			auto* PS = Social ? Social->ResolveOnlineMember(Sender) : nullptr;
			auto* PC = PS ? Cast<APlayerController>(PS->GetOwner()) : nullptr;
			if (!PC || PC->GetWorld() != World || PC->PlayerState != PS) return;
			auto* Bridge = PC->FindComponentByClass<UProject_JMMOClientBridgeComponent>();
			if (Bridge && Bridge->SessionEpoch == Epoch && Bridge->HasCurrentOnlineChat(World->GetAuthGameMode<AProject_JGameMode>(), PS))
				Bridge->ClientNotifyMMOActionResult(TEXT("Chat"), false, Status == TEXT("DENIED") ? TEXT("Denied") : TEXT("Unavailable"));
		}))
	{
		--PendingSends;
		return false;
	}
	return true;
}

void UProject_JChatRoutingSubsystem::Deliver(const TSharedPtr<FJsonObject>& Response, FGuid Worker)
{
	bReceiving = false;
	UWorld* World = GetWorld();
	auto* Mode = World ? World->GetAuthGameMode<AProject_JGameMode>() : nullptr;
	if (!PollTimer.IsValid() || !Mode || Mode->GetOnlineIncarnation() != Worker || World->bIsTearingDown ||
		!Mode->HasOnlineChannelLease() || Mode->IsServerDraining()) return;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (!Response || !Response->TryGetArrayField(TEXT("messages"), Rows) || Rows->Num() > 32)
	{
		Backoff = FMath::Min(Backoff * 2., 5.);
		RetryAt = FPlatformTime::Seconds() + Backoff;
		return;
	}
	Backoff = .25;
	int32 Expired = 0, Filtered = 0, RemainingMs = MAX_int32;
	Response->TryGetNumberField(TEXT("expired"), Expired);
	Response->TryGetNumberField(TEXT("filtered"), Filtered);
	Response->TryGetNumberField(TEXT("min_remaining_ms"), RemainingMs);
	if (Expired > 0 || Filtered > 0 || RemainingMs < 1000)
		UE_LOG(LogTemp, Verbose, TEXT("Chat relay expired=%d filtered=%d remaining_ms=%d"),
			Expired, Filtered, Rows->IsEmpty() ? -1 : RemainingMs);
	if (Rows->IsEmpty()) return;
	const auto* Social = World->GetGameInstance()->GetSubsystem<UProject_JSocialSubsystem>();
	if (!Social) return;
	TArray<FGuid> Audience;
	bool bCollected = false;
	for (const auto& Row : *Rows)
	{
		const TSharedPtr<FJsonObject>* Object;
		FString Text, Message;
		FGuid Sender;
		bool bGuild = false;
		if (!Row || !Row->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("sender"), Text) ||
			!FGuid::Parse(Text, Sender) || !Sender.IsValid() || !(*Object)->TryGetBoolField(TEXT("guild"), bGuild) ||
			!(*Object)->TryGetStringField(TEXT("message"), Message) || Message.IsEmpty() || Message.Len() > 512) continue;
		FGuid Recipient, Membership, Party;
		int64 PartyRevision = 0;
		const bool bParty = (*Object)->HasField(TEXT("party")) && !(*Object)->HasTypedField<EJson::Null>(TEXT("party"));
		if (bParty && (bGuild || !(*Object)->TryGetStringField(TEXT("party"), Text) || !FGuid::Parse(Text, Party) ||
			!Party.IsValid() || !(*Object)->TryGetStringField(TEXT("party_revision"), Text) ||
			!LexTryParseString(PartyRevision, *Text) || PartyRevision <= 0)) continue;
		if (bGuild && (*Object)->TryGetStringField(TEXT("guild_membership"), Text))
			FGuid::Parse(Text, Membership);
		int64 Epoch = 0;
		const bool bWorld = (*Object)->HasTypedField<EJson::Null>(TEXT("recipient")) &&
			(*Object)->HasTypedField<EJson::Null>(TEXT("epoch")) && !bGuild && !bParty;
		if (!bWorld && (!(*Object)->TryGetStringField(TEXT("recipient"), Text) || !FGuid::Parse(Text, Recipient) ||
			!Recipient.IsValid() || !(*Object)->TryGetStringField(TEXT("epoch"), Text) ||
			!LexTryParseString(Epoch, *Text) || Epoch <= 0)) continue;
		const auto Send = [&](const FGuid& Id)
		{
			auto* PS = Social->ResolveOnlineMember(Id);
			auto* PC = PS ? Cast<APlayerController>(PS->GetOwner()) : nullptr;
			if (!PC || PC->GetWorld() != World || PC->PlayerState != PS || (Id == Sender && !bGuild && !bParty)) return;
			auto* Bridge = PC->FindComponentByClass<UProject_JMMOClientBridgeComponent>();
			if (!Bridge || !Bridge->HasCurrentOnlineChat(Mode, PS) || (!bWorld && Bridge->SessionEpoch != Epoch) ||
				(bGuild && Bridge->bUseGuildRoster && (!Membership.IsValid() || Bridge->GuildMembership != Membership)) ||
				(bParty && !Bridge->IsCurrentParty(Party, PartyRevision)) ||
				Bridge->BlockedSenders.Contains(Sender) || Bridge->UnconfirmedMute == Sender) return;
			Bridge->ClientReceiveChatMessage(Sender, bWorld ? EProject_JChatChannel::World :
				bGuild ? EProject_JChatChannel::Guild : bParty ? EProject_JChatChannel::Party : EProject_JChatChannel::Whisper, Message);
		};
		if (!bWorld) { Send(Recipient); continue; }
		if (!bCollected)
		{
			for (auto It = World->GetPlayerControllerIterator(); It; ++It)
				if (const auto* PC = It->Get())
					if (const auto* PS = PC->GetPlayerState<AProject_JPlayerState>()) Audience.Add(PS->GetCharacterId().Value);
			bCollected = true;
		}
		for (const auto& Id : Audience) Send(Id);
	}
}
