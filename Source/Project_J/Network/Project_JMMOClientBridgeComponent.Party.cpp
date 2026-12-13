#include "Network/Project_JMMOClientBridgeComponent.h"

#include "Backend/Project_JOnlineWorldSubsystem.h"
#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Game/Project_JGameMode.h"
#include "Game/Project_JPlayerState.h"
#include "GameFramework/PlayerController.h"
#include "Social/Project_JSocialSubsystem.h"
#include "TimerManager.h"

namespace ProjectJ::OnlineParty
{
	static bool ReadGuid(const FJsonObject& Object, const TCHAR* Field, FGuid& Out)
	{
		FString Value;
		return Object.TryGetStringField(Field, Value) && FGuid::ParseExact(Value, EGuidFormats::DigitsWithHyphens, Out)
			&& Out.IsValid();
	}

	static bool ReadRevision(const FJsonObject& Object, int64& Out)
	{
		FString Value;
		return Object.TryGetStringField(TEXT("revision"), Value) && Value.Len() <= 19 &&
			LexTryParseString(Out, *Value) && Out > 0 && Out < MAX_int64 && LexToString(Out) == Value;
	}

	static bool Decode(const FJsonObject& Reply, FGuid Actor, FProject_JOnlinePartyView& View,
		FProject_JSocialGroupSnapshot& Group, FGuid& Guild)
	{
		int32 Protocol = 0;
		const TArray<TSharedPtr<FJsonValue>>* Invitations = nullptr;
		if (!Reply.TryGetNumberField(TEXT("party_version"), Protocol) || Protocol != 1 ||
			(!Reply.HasTypedField<EJson::Null>(TEXT("guild_membership")) && !ReadGuid(Reply, TEXT("guild_membership"), Guild)) ||
			!Reply.TryGetArrayField(TEXT("invites"), Invitations) || Invitations->Num() > 8) return false;
		for (const auto& Value : *Invitations)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			auto& Invite = View.Invites.AddDefaulted_GetRef();
			if (!Value || !Value->TryGetObject(Row) || !Row || !*Row ||
				!ReadGuid(**Row, TEXT("invite_id"), Invite.InviteId) || !ReadGuid(**Row, TEXT("group_id"), Invite.GroupId) ||
				!ReadGuid(**Row, TEXT("leader_character_id"), Invite.Leader) || !ReadRevision(**Row, Invite.Revision) ||
				!(*Row)->TryGetStringField(TEXT("expires_at"), Invite.ExpiresAt) || Invite.ExpiresAt.Len() > 64) return false;
		}
		if (!Reply.HasTypedField<EJson::Null>(TEXT("group")))
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Members = nullptr;
			if (!Reply.TryGetObjectField(TEXT("group"), Row) || !Row || !*Row ||
				!(*Row)->TryGetNumberField(TEXT("version"), Group.Version) || Group.Version != 1 ||
				!(*Row)->TryGetBoolField(TEXT("deleted"), Group.bDeleted) || Group.bDeleted ||
				!ReadGuid(**Row, TEXT("group_id"), View.GroupId) || !ReadRevision(**Row, View.Revision) ||
				!ReadGuid(**Row, TEXT("leader_character_id"), Group.LeaderCharacterId) ||
				!(*Row)->TryGetArrayField(TEXT("members"), Members) || Members->Num() > ProjectJMaxPartyRosterMembers) return false;
			for (const auto& Member : *Members)
			{
				FGuid Id;
				FString Text;
				if (!Member || !Member->TryGetString(Text) || !FGuid::ParseExact(Text, EGuidFormats::DigitsWithHyphens, Id)
					|| !Id.IsValid() || Group.Members.Contains(Id)) return false;
				Group.Members.Add(Id);
			}
			if (!Group.Members.Contains(Actor) || !Group.Members.Contains(Group.LeaderCharacterId)) return false;
			Group.GroupId = FName(*UProject_JOnlineWorldSubsystem::GuidText(View.GroupId));
			Group.Revision = View.Revision;
		}
		View.bReady = true;
		return true;
	}
}

void UProject_JMMOClientBridgeComponent::StartOnlineParty()
{
	PendingParty.Invalidate();
	OnlineParty = {};
	auto* World = GetWorld();
	if (!World) return;
	World->GetTimerManager().ClearTimer(PartyRefreshTimer);
	auto* Social = World->GetGameInstance()->GetSubsystem<UProject_JSocialSubsystem>();
	if (!Social || !Social->UsesOnlineParties() || !SessionCharacter.IsValid() || SessionEpoch <= 0) return;
	Social->DetachOnlineParty(SessionCharacter);
	// Spread reads across frames. The periodic read also reconciles a lost
	// mutation acknowledgement without writing or replaying on a new lease.
	const float Period = 3.f + static_cast<float>(GetTypeHash(SessionCharacter) % 2000) / 1000.f;
	World->GetTimerManager().SetTimer(PartyRefreshTimer, this, &ThisClass::RefreshOnlineParty, Period, true);
	RefreshOnlineParty();
}

void UProject_JMMOClientBridgeComponent::RefreshOnlineParty()
{
	if (!PendingParty.IsValid()) SubmitParty(FGuid::NewGuid(), EProject_JOnlinePartyAction::Snapshot, {}, 0, {});
}

bool UProject_JMMOClientBridgeComponent::IsCurrentParty(FGuid GroupId, int64 Revision) const
{
	if (!OnlineParty.bReady || OnlineParty.GroupId != GroupId || OnlineParty.Revision != Revision) return false;
	const auto* Social = GetWorld()->GetGameInstance()->GetSubsystem<UProject_JSocialSubsystem>();
	if (!Social || !Social->UsesOnlineParties()) return false;
	const FName Bound = Social->GetPartyIdForCharacter(SessionCharacter);
	if (!GroupId.IsValid()) return Bound.IsNone() && Revision == 0;
	FProject_JSocialGroupSnapshot Group;
	return Bound == FName(*UProject_JOnlineWorldSubsystem::GuidText(GroupId), FNAME_Find) &&
		Social->GetGroupSnapshot(EProject_JSocialGroupKind::Party, Bound, Group) &&
		Group.Revision == Revision && Group.Members.Contains(SessionCharacter);
}

void UProject_JMMOClientBridgeComponent::ServerPartyCommand_Implementation(FGuid Request, EProject_JOnlinePartyAction Action,
	FGuid GroupId, int64 ExpectedRevision, FGuid TargetOrInvite)
{
	FGuid Actor;
	if (!AdmitAuthoritativePlayer(false, Actor) || Actor != SessionCharacter ||
		!SubmitParty(Request, Action, GroupId, ExpectedRevision, TargetOrInvite))
		ClientNotifyMMOActionResult(TEXT("Party"), false, TEXT("Unavailable"));
}

bool UProject_JMMOClientBridgeComponent::SubmitParty(FGuid Request, EProject_JOnlinePartyAction Action,
	FGuid GroupId, int64 Revision, FGuid Target)
{
	using EAction = EProject_JOnlinePartyAction;
	auto* World = GetWorld();
	auto* Mode = World ? World->GetAuthGameMode<AProject_JGameMode>() : nullptr;
	auto* PC = Cast<APlayerController>(GetOwner());
	auto* PS = PC ? PC->GetPlayerState<AProject_JPlayerState>() : nullptr;
	auto* Social = Mode ? World->GetGameInstance()->GetSubsystem<UProject_JSocialSubsystem>() : nullptr;
	if (!Request.IsValid() || PendingParty.IsValid() || !Social || !Social->UsesOnlineParties() ||
		!PS || Social->ResolveOnlineMember(SessionCharacter) != PS || Mode->GetOnlineEpoch(PS) != SessionEpoch ||
		SessionEpoch <= 0 || !Mode->HasOnlineChannelLease() || Mode->IsServerDraining() || World->bIsTearingDown) return false;
	static const TCHAR* const Actions[] = { TEXT("snapshot"), TEXT("create"), TEXT("invite"), TEXT("accept"),
		TEXT("leave"), TEXT("kick"), TEXT("transfer") };
	const int32 Index = static_cast<int32>(Action);
	const bool bRead = Action == EAction::Snapshot;
	if (Index >= static_cast<int32>(UE_ARRAY_COUNT(Actions))) return false;
	if (Action == EAction::Accept)
	{
		if (!IsCurrentParty({}, 0) || !OnlineParty.Invites.ContainsByPredicate([&](const auto& Invite)
			{ return Invite.InviteId == Target && Invite.GroupId == GroupId && Invite.Revision == Revision; })) return false;
	}
	else if (!bRead && (!IsCurrentParty(GroupId, Revision) || (Action == EAction::Create) == GroupId.IsValid())) return false;
	const auto Guid = [](FGuid Id) { return UProject_JOnlineWorldSubsystem::GuidText(Id); };
	const FGuid Worker = Mode->GetOnlineIncarnation();
	auto Body = MakeShared<FJsonObject>();
	Body->SetNumberField(TEXT("party_version"), 1);
	Body->SetStringField(TEXT("action"), Actions[Index]);
	Body->SetStringField(TEXT("worker"), Guid(Worker));
	Body->SetStringField(TEXT("character_id"), Guid(SessionCharacter));
	Body->SetStringField(TEXT("session_epoch"), LexToString(SessionEpoch));
	if (!bRead && Action != EAction::Create)
	{
		Body->SetStringField(TEXT("group_id"), Guid(GroupId));
		Body->SetStringField(TEXT("expected_revision"), LexToString(Revision));
		if (Action != EAction::Leave)
		{
			if (!Target.IsValid()) return false;
			Body->SetStringField(Action == EAction::Accept ? TEXT("invite_id") : TEXT("target"), Guid(Target));
		}
	}
	const FGuid Fence = FGuid::NewGuid();
	PendingParty = Fence;
	const auto Lease = PS->CaptureServerSession();
	const bool bStarted = UProject_JOnlineWorldSubsystem::Submit(World, TEXT("World"), TEXT("Party"), Body,
		bRead ? FGuid() : Request, [Weak = TWeakObjectPtr<ThisClass>(this), State = TWeakObjectPtr<AProject_JPlayerState>(PS),
			Fence, Worker, Lease, Epoch = SessionEpoch, bRead](const TSharedPtr<FJsonObject>& Reply)
		{
			auto* Self = Weak.Get();
			auto* Player = State.Get();
			if (!Self || Self->PendingParty != Fence) return;
			Self->PendingParty.Invalidate();
			auto* CurrentWorld = Self->GetWorld();
			auto* Game = CurrentWorld ? CurrentWorld->GetAuthGameMode<AProject_JGameMode>() : nullptr;
			auto* Service = Game ? CurrentWorld->GetGameInstance()->GetSubsystem<UProject_JSocialSubsystem>() : nullptr;
			if (!Service || CurrentWorld->bIsTearingDown || !Player || !Player->IsServerSessionCurrent(Lease) ||
				Player->GetOwner() != Self->GetOwner() || Self->SessionEpoch != Epoch || Game->GetOnlineEpoch(Player) != Epoch ||
				Game->GetOnlineIncarnation() != Worker || Service->ResolveOnlineMember(Lease.CharacterId) != Player) return;
			FString Status;
			if (Reply) Reply->TryGetStringField(TEXT("status"), Status);
			FProject_JOnlinePartyView View;
			FProject_JSocialGroupSnapshot Group;
			FGuid Guild;
			const bool bValid = Reply && Game->HasOnlineChannelLease() && !Game->IsServerDraining() &&
				ProjectJ::OnlineParty::Decode(*Reply, Lease.CharacterId, View, Group, Guild) &&
				Service->ApplyOnlineParty(Lease.CharacterId, View.GroupId.IsValid() ? &Group : nullptr);
			if (!Player->IsServerSessionCurrent(Lease) || Self->SessionEpoch != Epoch) return;
			if (bValid)
			{
				Self->OnlineParty = MoveTemp(View);
				if (Self->bUseGuildRoster) Self->GuildMembership = Guild;
			}
			else if (bRead || Status.IsEmpty() || Status == TEXT("STALE_SESSION") || Status == TEXT("DISABLED"))
			{
				Self->OnlineParty = {};
				Service->DetachOnlineParty(Lease.CharacterId);
			}
			if (Status == TEXT("DISABLED") || Status == TEXT("STALE_SESSION"))
				CurrentWorld->GetTimerManager().ClearTimer(Self->PartyRefreshTimer);
			if (!bRead)
			{
				const bool bSuccess = bValid && (Status == TEXT("COMMITTED") || Status == TEXT("REPLAYED"));
				Self->ClientNotifyMMOActionResult(TEXT("Party"), bSuccess,
					bSuccess ? TEXT("Committed") : Status == TEXT("STALE") ? TEXT("Stale") : TEXT("NotConfirmed"));
			}
		});
	if (!bStarted) PendingParty.Invalidate();
	return bStarted;
}
