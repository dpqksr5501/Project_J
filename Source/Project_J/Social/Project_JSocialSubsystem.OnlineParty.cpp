#include "Social/Project_JSocialSubsystem.h"
#include "Game/Project_JPlayerState.h"

void UProject_JSocialSubsystem::DetachOnlineParty(const FGuid& Actor)
{
	FName Old;
	ConfirmedPartyRevisions.Remove(Actor);
	if (!CharacterParties.RemoveAndCopyValue(Actor, Old)) return;
	SynchronizeOnlineMember(Actor);
	if (auto* PS = ResolveOnlineMember(Actor))
	{
		PS->StopPartySummaryObservation();
		PS->ApplyPartyRoster({});
	}
	ReconcilePartyRoster(Old);
}

bool UProject_JSocialSubsystem::ApplyOnlineParty(const FGuid& Actor, const FProject_JSocialGroupSnapshot* Snapshot)
{
	if (bEnding || !Actor.IsValid()) return false;
	const FName Old = CharacterParties.FindRef(Actor);
	const FName Next = Snapshot ? Snapshot->GroupId : NAME_None;
	const auto* Existing = Parties.Find(Next);
	if (Snapshot)
	{
		if (Next.IsNone() || Snapshot->Version != 1 || Snapshot->bDeleted ||
			Snapshot->Revision <= RevokedPartyRevisions.FindRef(Next) || Snapshot->Revision == MAX_int64 ||
			Snapshot->Members.Num() > ProjectJMaxPartyRosterMembers || !Snapshot->Members.Contains(Actor) ||
			!Snapshot->Members.Contains(Snapshot->LeaderCharacterId)) return false;
		for (int32 Idx = 0; Idx < Snapshot->Members.Num(); ++Idx)
			if (!Snapshot->Members[Idx].IsValid() || Snapshot->Members.Find(Snapshot->Members[Idx]) != Idx) return false;
		if (Existing && (Snapshot->Revision < Existing->Revision ||
			(Snapshot->Revision == Existing->Revision && (Existing->LeaderCharacterId != Snapshot->LeaderCharacterId ||
				Existing->Members != Snapshot->Members)))) return false;
		if (!Existing && Parties.Num() >= FMath::Clamp(MaxTrackedGroupsPerKind, 0, 1048576)) return false;
		if (Next == Old && Existing && Existing->Revision == Snapshot->Revision)
		{
			ConfirmedPartyRevisions.Add(Actor, Snapshot->Revision);
			return true;
		}
	}
	else if (Old.IsNone()) return true;

	// Only the actor's own serialized response can attach a live session.
	// A peer's newer roster can revoke a binding but never resurrect it.
	TSet<FGuid> Changed;
	if (!Old.IsNone() && Next != Old)
	{
		if (const auto* Prior = Parties.Find(Old))
		{
			// A peer may already have seen the actor rejoin. Never revoke
			// a revision later than the actor's last confirmed read.
			const int64 Confirmed = ConfirmedPartyRevisions.FindRef(Actor);
			RevokedPartyRevisions.Add(Old, FMath::Max(Confirmed, RevokedPartyRevisions.FindRef(Old)));
			for (const FGuid& Id : Prior->Members)
				if (CharacterParties.FindRef(Id) == Old && (Id == Actor || Prior->Revision <= Confirmed))
				{
					CharacterParties.Remove(Id);
					ConfirmedPartyRevisions.Remove(Id);
					Changed.Add(Id);
				}
		}
	}
	if (Snapshot)
	{
		if (Existing)
			for (const auto& Id : Existing->Members)
				if (CharacterParties.FindRef(Id) == Next && !Snapshot->Members.Contains(Id))
				{
					CharacterParties.Remove(Id);
					ConfirmedPartyRevisions.Remove(Id);
					Changed.Add(Id);
				}
		Parties.Add(Next, *Snapshot);
		CharacterParties.Add(Actor, Next);
		ConfirmedPartyRevisions.Add(Actor, Snapshot->Revision);
		for (const auto& Id : Snapshot->Members)
			if (CharacterParties.FindRef(Id) == Next) Changed.Add(Id);
	}
	for (const FGuid& Id : Changed)
	{
		SynchronizeOnlineMember(Id);
		if (!CharacterParties.Contains(Id))
			if (auto* PS = ResolveOnlineMember(Id))
			{
				PS->StopPartySummaryObservation();
				PS->ApplyPartyRoster({});
			}
	}
	if (Old != Next && !Old.IsNone()) ReconcilePartyRoster(Old);
	if (!Next.IsNone()) ReconcilePartyRoster(Next);
	return true;
}
