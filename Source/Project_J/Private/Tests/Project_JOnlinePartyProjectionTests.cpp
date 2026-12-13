#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Game/Project_JPlayerState.h"
#include "Misc/AutomationTest.h"
#include "Network/Project_JMMOClientBridgeComponent.h"
#include "Social/Project_JSocialSubsystem.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJOnlinePartyProjectionTest, "ProjectJ.MMO.Social.OnlinePartyProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJOnlinePartyProjectionTest::RunTest(const FString&)
{
	TStrongObjectPtr<UGameInstance> GI(NewObject<UGameInstance>(GEngine));
	TStrongObjectPtr<UProject_JSocialSubsystem> Social(NewObject<UProject_JSocialSubsystem>(GI.Get()));
	TStrongObjectPtr<AProject_JPlayerState> A(NewObject<AProject_JPlayerState>()), B(NewObject<AProject_JPlayerState>());
	const auto Account = FProject_JAccountId::NewId();
	const auto First = FProject_JCharacterId::NewId();
	const auto Second = FProject_JCharacterId::NewId();
	A->SetIdentity(Account, First);
	B->SetIdentity(FProject_JAccountId::NewId(), Second);
	Social->bOnlinePartyAuthority = true;
	Social->BindPlayerState(A.Get());
	Social->BindPlayerState(B.Get());
	FProject_JSocialGroupSnapshot Group;
	Group.GroupId = FName(*FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower));
	Group.LeaderCharacterId = First.Value;
	Group.Members = {First.Value, Second.Value};
	Group.Revision = 2;
	TestFalse(TEXT("Local creation closed"), Social->CreateParty(A.Get()).bSucceeded);
	TestFalse(TEXT("Generic restore closed"), Social->RestoreGroupSnapshot(EProject_JSocialGroupKind::Party, Group));
	TestFalse(TEXT("Membership restore cannot join"), Social->RestoreMembership(A.Get(), Group.GroupId, NAME_None));
	TestTrue(TEXT("Attach authorized member"), Social->ApplyOnlineParty(First.Value, &Group));
	TestTrue(TEXT("A peer cannot attach another session"), B->GetPartyId_Implementation().IsNone());
	TestFalse(TEXT("Local join closed"), Social->JoinParty(B.Get(), Group.GroupId).bSucceeded);
	TestTrue(TEXT("Second member confirmed"), Social->ApplyOnlineParty(Second.Value, &Group));
	TestFalse(TEXT("Local leave closed"), Social->LeaveParty(A.Get()).bSucceeded);
	TestEqual(TEXT("Replicated roster has both members"), A->GetPartyRoster().Num(), 2);
	auto Conflict = Group;
	Conflict.LeaderCharacterId = Second.Value;
	TestFalse(TEXT("Same revision conflicting leader"), Social->ApplyOnlineParty(First.Value, &Conflict));
	++Conflict.Revision;
	TestTrue(TEXT("Leader transfer"), Social->ApplyOnlineParty(Second.Value, &Conflict));
	TestFalse(TEXT("Old HTTP reply rejected"), Social->ApplyOnlineParty(First.Value, &Group));
	TestTrue(TEXT("Delayed leave"), Social->ApplyOnlineParty(First.Value, nullptr));
	TestTrue(TEXT("Newer peer view remains refreshable"), Social->ApplyOnlineParty(First.Value, &Conflict));
	TestTrue(TEXT("Current leave"), Social->ApplyOnlineParty(First.Value, nullptr));
	TestTrue(TEXT("Departing player roster cleared"), A->GetPartyRoster().IsEmpty());
	TestFalse(TEXT("Peer cannot resurrect revoked revision"), Social->ApplyOnlineParty(Second.Value, &Conflict));
	++Conflict.Revision;
	Conflict.Members = {Second.Value};
	TestTrue(TEXT("Surviving member refresh"), Social->ApplyOnlineParty(Second.Value, &Conflict));
	TestFalse(TEXT("Outsider cannot attach"), Social->ApplyOnlineParty(First.Value, &Conflict));
	TestEqual(TEXT("Survivor roster refreshed"), B->GetPartyRoster().Num(), 1);
	Social->UnbindPlayerState(B.Get());
	TestTrue(TEXT("Unbound session cannot be resolved"), Social->GetPartyIdForCharacter(Second.Value).IsNone());
	Social->BindPlayerState(B.Get());
	TestTrue(TEXT("Reconnect needs its own projection"), B->GetPartyRoster().IsEmpty());
	TestTrue(TEXT("Unchanged revision after reconnect"), Social->ApplyOnlineParty(Second.Value, &Conflict));
	const auto* RPC = UProject_JMMOClientBridgeComponent::StaticClass()->FindFunctionByName(
		GET_FUNCTION_NAME_CHECKED(UProject_JMMOClientBridgeComponent, ServerPartyCommand));
	TestTrue(TEXT("Party action is an authoritative server RPC"), RPC && RPC->HasAllFunctionFlags(FUNC_NetServer | FUNC_NetReliable));
	Social->UnbindPlayerState(A.Get());
	Social->UnbindPlayerState(B.Get());
	return true;
}
#endif
