#include "Network/Project_JMMOClientBridgeComponent.h"
#include "Backend/Project_JOnlineWorldSubsystem.h"
#include "Dom/JsonObject.h"
#include "Game/Project_JGameMode.h"
#include "Game/Project_JPlayerState.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"

namespace
{
constexpr int32 MarketPageSize = 12;

bool DecodeMarketRow(const TSharedPtr<FJsonValue>& Value, EProject_JMarketTab Tab, FProject_JMarketEntry& Row)
{
	const TSharedPtr<FJsonObject>* Record = nullptr;
	FString Text;
	if (!Value || !Value->TryGetObject(Record) || !Record || !Record->IsValid() ||
		!(*Record)->TryGetStringField(TEXT("id"), Text) || !FGuid::Parse(Text, Row.Id) || !Row.Id.IsValid() ||
		!(*Record)->TryGetStringField(TEXT("item"), Row.Definition) || Row.Definition.IsEmpty() || Row.Definition.Len() > 128 ||
		!(*Record)->TryGetNumberField(TEXT("quantity"), Row.Quantity) || Row.Quantity <= 0 ||
		!(*Record)->TryGetNumberField(TEXT("level"), Row.Level) || Row.Level < 0) return false;
	if (Tab == EProject_JMarketTab::Auction)
		return (*Record)->TryGetBoolField(TEXT("own"), Row.bOwn) && (*Record)->TryGetStringField(TEXT("price"), Text) &&
			LexTryParseString(Row.Price, *Text) && Row.Price > 0;
	if (Tab == EProject_JMarketTab::Bank)
		return (*Record)->TryGetStringField(TEXT("guild"), Text) && FGuid::Parse(Text, Row.Guild) && Row.Guild.IsValid() &&
			(*Record)->TryGetNumberField(TEXT("slot"), Row.Slot) && Row.Slot >= 0 && Row.Slot < 256 &&
			(*Record)->TryGetStringField(TEXT("revision"), Text) && LexTryParseString(Row.Revision, *Text) && Row.Revision > 0;
	return Tab == EProject_JMarketTab::Bag;
}
}

void UProject_JMMOClientBridgeComponent::ServerRequestMarketPage_Implementation(FGuid Request, EProject_JMarketTab Tab,
	const FString& Search, int64 AfterPrice, FGuid AfterId)
{
	FGuid Actor;
	if (!AdmitAuthoritativePlayer(false, Actor) || !bMarketAvailable || !Request.IsValid() || PendingMarket.IsValid() ||
		Search.Len() > 64 || Tab > EProject_JMarketTab::Bank || AfterPrice < 0 ||
		((AfterPrice > 0) != (AfterId.IsValid() && Tab == EProject_JMarketTab::Auction)))
	{
		ClientReceiveMarketPage(Request, {}, false, false);
		return;
	}
	auto* Player = CastChecked<APlayerController>(GetOwner())->GetPlayerState<AProject_JPlayerState>();
	const auto* Mode = GetWorld()->GetAuthGameMode<AProject_JGameMode>();
	if (!Mode || Actor != SessionCharacter || SessionEpoch <= 0 || Mode->GetOnlineEpoch(Player) != SessionEpoch)
	{
		ClientReceiveMarketPage(Request, {}, false, false);
		return;
	}
	auto Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("character_id"), UProject_JOnlineWorldSubsystem::GuidText(Actor));
	Body->SetStringField(TEXT("session_epoch"), LexToString(SessionEpoch));
	Body->SetStringField(TEXT("kind"), Tab == EProject_JMarketTab::Auction ? TEXT("auction") :
		Tab == EProject_JMarketTab::Bag ? TEXT("bag") : TEXT("bank"));
	Body->SetStringField(TEXT("search"), Search);
	Body->SetStringField(TEXT("after_price"), LexToString(AfterPrice));
	if (AfterId.IsValid()) Body->SetStringField(TEXT("after_id"), UProject_JOnlineWorldSubsystem::GuidText(AfterId));
	const FGuid Token = PendingMarket = FGuid::NewGuid();
	if (!UProject_JOnlineWorldSubsystem::Submit(GetWorld(), TEXT("World"), TEXT("Market_Page"), Body, {},
		[Weak = TWeakObjectPtr<ThisClass>(this), State = TWeakObjectPtr<AProject_JPlayerState>(Player),
			Lease = Player->CaptureServerSession(), Token, Request, Tab](const TSharedPtr<FJsonObject>& Response)
		{
			auto* Bridge = Weak.Get();
			if (!Bridge || Bridge->PendingMarket != Token) return;
			Bridge->PendingMarket.Invalidate();
			if (!State.IsValid() || State->GetOwner() != Bridge->GetOwner() || !State->IsServerSessionCurrent(Lease)) return;
			const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
			FString Status;
			TArray<FProject_JMarketEntry> Rows;
			bool bSuccess = Response && Response->TryGetStringField(TEXT("status"), Status) && Status == TEXT("OK") &&
				Response->TryGetArrayField(TEXT("entries"), Entries) && Entries->Num() <= MarketPageSize + 1;
			for (int32 I = 0; bSuccess && I < FMath::Min(Entries->Num(), MarketPageSize); ++I)
				bSuccess = DecodeMarketRow((*Entries)[I], Tab, Rows.AddDefaulted_GetRef());
			if (!bSuccess) Rows.Reset();
			Bridge->ClientReceiveMarketPage(Request, Rows, bSuccess && Entries->Num() > MarketPageSize, bSuccess);
		}))
	{
		PendingMarket.Invalidate();
		ClientReceiveMarketPage(Request, {}, false, false);
	}
}

void UProject_JMMOClientBridgeComponent::ClientReceiveMarketPage_Implementation(FGuid Request,
	const TArray<FProject_JMarketEntry>& Rows, bool bMore, bool bSuccess)
{
	OnMarketPage.Broadcast(Request, Rows, bMore, bSuccess);
}
