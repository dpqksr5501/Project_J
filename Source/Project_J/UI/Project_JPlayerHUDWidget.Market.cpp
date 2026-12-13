#include "UI/Project_JPlayerHUDWidget.h"
#include "UI/Project_JHUDWindow.h"
#include "Blueprint/WidgetTree.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "GameFramework/PlayerController.h"

#define LOCTEXT_NAMESPACE "ProjectJMarket"

void UProject_JPlayerHUDWidget::BuildMarketWindow()
{
	auto* Panel = AddWindow(TEXT("Market"), LOCTEXT("Title", "거래소 · 길드 창고"), FVector2D(490, 468))->BodyBox.Get();
	auto* Tabs = WidgetTree->ConstructWidget<UHorizontalBox>();
	Panel->AddChildToVerticalBox(Tabs);
	Tabs->AddChildToHorizontalBox(MakeHUDCommand(TEXT("MarketBuy"), LOCTEXT("Buy", "구매")));
	Tabs->AddChildToHorizontalBox(MakeHUDCommand(TEXT("MarketSell"), LOCTEXT("Sell", "판매 등록")));
	Tabs->AddChildToHorizontalBox(MakeHUDCommand(TEXT("MarketBank"), LOCTEXT("Bank", "길드 창고")));
	Tabs->AddChildToHorizontalBox(MakeHUDCommand(TEXT("Mail"), LOCTEXT("Mail", "우편함")));
	auto* Search = WidgetTree->ConstructWidget<UHorizontalBox>();
	Panel->AddChildToVerticalBox(Search)->SetPadding(FMargin(0, 6));
	MarketSearch = WidgetTree->ConstructWidget<UEditableTextBox>();
	MarketSearch->SetHintText(LOCTEXT("SearchHint", "아이템 ID로 검색 · 비우면 전체 목록"));
	Search->AddChildToHorizontalBox(MarketSearch)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	Search->AddChildToHorizontalBox(MakeHUDCommand(TEXT("MarketRefresh"), LOCTEXT("Refresh", "검색")));
	Search->AddChildToHorizontalBox(MakeHUDCommand(TEXT("MarketNext"), LOCTEXT("Next", "다음")));
	MarketPrice = WidgetTree->ConstructWidget<UEditableTextBox>();
	MarketPrice->SetHintText(LOCTEXT("PriceHint", "묶음 판매가 입력 후 물품 선택 · 24시간 등록"));
	Panel->AddChildToVerticalBox(MarketPrice);
	MarketStatus = MakeHUDText(FText::GetEmpty(), 12);
	MarketStatus->SetAutoWrapText(true);
	Panel->AddChildToVerticalBox(MarketStatus)->SetPadding(FMargin(0, 6));
	MarketList = WidgetTree->ConstructWidget<UScrollBox>();
	Panel->AddChildToVerticalBox(MarketList)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	MarketConfirm = MakeHUDCommand(TEXT("MarketConfirm"), LOCTEXT("Confirm", "위 내용으로 거래 확정"));
	Panel->AddChildToVerticalBox(MarketConfirm);
}

void UProject_JPlayerHUDWidget::ReleaseMarket()
{
	if (auto* Bridge = MarketBridge.Get())
	{
		Bridge->OnMarketPage.RemoveAll(this);
		Bridge->OnMMOActionResult.RemoveDynamic(this, &ThisClass::HandleMarketAction);
	}
	MarketBridge.Reset();
	MarketRequest.Invalidate();
	PendingMarketAction = NAME_None;
	MarketSelection = INDEX_NONE;
	MarketRows.Reset();
	bMoreMarketRows = false;
	if (MarketList) MarketList->ClearChildren();
	if (MarketStatus) MarketStatus->SetText(FText::GetEmpty());
	if (MarketPrice) MarketPrice->SetText(FText::GetEmpty());
	if (MarketConfirm) MarketConfirm->SetVisibility(ESlateVisibility::Collapsed);
}

void UProject_JPlayerHUDWidget::ReadMarket(bool bNext)
{
	auto* Bridge = MarketBridge.Get();
	if (!Bridge || MarketRequest.IsValid() || !PendingMarketAction.IsNone()) return;
	const FString Filter = MarketSearch->GetText().ToString().TrimStartAndEnd();
	bNext &= Filter == MarketFilter;
	if (bNext && (!bMoreMarketRows || MarketRows.IsEmpty())) return;
	const auto PageCursor = bNext ? MarketRows.Last() : FProject_JMarketEntry();
	MarketFilter = Filter;
	MarketRows.Reset();
	MarketSelection = INDEX_NONE;
	MarketList->ClearChildren();
	MarketConfirm->SetVisibility(ESlateVisibility::Collapsed);
	MarketPrice->SetVisibility(MarketTab == EProject_JMarketTab::Bag ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (Filter.Len() > 64)
	{
		bMoreMarketRows = false;
		MarketStatus->SetText(LOCTEXT("FilterSize", "아이템 ID는 64자까지 입력하세요."));
		return;
	}
	MarketStatus->SetText(LOCTEXT("Loading", "불러오는 중…"));
	MarketRequest = FGuid::NewGuid();
	Bridge->ServerRequestMarketPage(MarketRequest, MarketTab, Filter, PageCursor.Price, PageCursor.Id);
}

void UProject_JPlayerHUDWidget::ExecuteMarketCommand(FName Command)
{
	if (Command == TEXT("Market"))
	{
		if (!MarketList && ScreenCanvas && WidgetTree) BuildMarketWindow();
		if (!MarketList) return;
		ToggleWindow(Command);
		if (!WindowStack.Contains(Command)) return;
		ReleaseMarket();
		auto* PC = GetOwningPlayer();
		auto* Source = PC ? PC->FindComponentByClass<UProject_JMMOClientBridgeComponent>() : nullptr;
		if (!Source || !Source->bMarketAvailable)
		{
			MarketPrice->SetVisibility(ESlateVisibility::Collapsed);
			MarketStatus->SetText(LOCTEXT("Disabled", "현재 서버에서는 온라인 거래를 이용할 수 없습니다."));
			return;
		}
		MarketBridge = Source;
		Source->OnMarketPage.AddUniqueDynamic(this, &ThisClass::ShowMarketPage);
		Source->OnMMOActionResult.AddUniqueDynamic(this, &ThisClass::HandleMarketAction);
		MarketTab = EProject_JMarketTab::Auction;
		ReadMarket(false);
		return;
	}
	auto* Bridge = MarketBridge.Get();
	if (!Bridge || !Bridge->bMarketAvailable || !WindowStack.Contains(TEXT("Market")) ||
		MarketRequest.IsValid() || !PendingMarketAction.IsNone()) return;
	const FString Input = Command.ToString();
	if (Input.StartsWith(TEXT("MarketPick.")))
	{
		MarketSelection = INDEX_NONE;
		MarketConfirm->SetVisibility(ESlateVisibility::Collapsed);
		const int32 Index = FCString::Atoi(*Input.RightChop(11));
		if (!MarketRows.IsValidIndex(Index) || MarketRows[Index].bOwn) return;
		const auto& Row = MarketRows[Index];
		const FText Item = FText::Format(LOCTEXT("Item", "{0} +{1} ×{2}"), FText::FromString(Row.Definition),
			FText::AsNumber(Row.Level), FText::AsNumber(Row.Quantity));
		if (MarketTab == EProject_JMarketTab::Bag)
		{
			const FString Price = MarketPrice->GetText().ToString().TrimStartAndEnd();
			if (Price.IsEmpty() || Price.Len() > 18 || !Price.IsNumeric() || !LexTryParseString(ConfirmedPrice, *Price) ||
				ConfirmedPrice < 1 || LexToString(ConfirmedPrice) != Price)
			{
				MarketStatus->SetText(LOCTEXT("Price", "판매가에 양의 정수를 입력한 뒤 물품을 선택하세요."));
				return;
			}
			MarketStatus->SetText(FText::Format(LOCTEXT("List", "{0} · 24시간 판매가 {1}골드 · 등록비 {2}골드 · 낙찰 수수료 5% (최소 1골드)"),
				Item, FText::AsNumber(ConfirmedPrice), FText::AsNumber(FMath::Max<int64>(1, ConfirmedPrice / 20))));
		}
		else if (MarketTab == EProject_JMarketTab::Bank)
			MarketStatus->SetText(FText::Format(LOCTEXT("Take", "길드 창고에서 {0} 인출 · 우편 수령"), Item));
		else MarketStatus->SetText(FText::Format(LOCTEXT("Purchase", "{0} · 총 {1}골드에 구매 · 우편 수령"), Item, FText::AsNumber(Row.Price)));
		MarketSelection = Index;
		MarketConfirm->SetVisibility(ESlateVisibility::Visible);
		return;
	}
	if (Command == TEXT("MarketConfirm"))
	{
		if (!MarketRows.IsValidIndex(MarketSelection)) return;
		const auto Row = MarketRows[MarketSelection];
		MarketSelection = INDEX_NONE;
		MarketConfirm->SetVisibility(ESlateVisibility::Collapsed);
		if (MarketTab == EProject_JMarketTab::Bag && MarketPrice->GetText().ToString().TrimStartAndEnd() != LexToString(ConfirmedPrice))
		{
			MarketStatus->SetText(LOCTEXT("Changed", "변경한 가격으로 물품을 다시 선택하세요."));
			return;
		}
		MarketStatus->SetText(LOCTEXT("Sending", "거래 확인 중…"));
		if (MarketTab == EProject_JMarketTab::Bag)
		{
			PendingMarketAction = TEXT("AuctionList");
			Bridge->ServerCreateAuctionListing(FGuid::NewGuid(), Row.Id, ConfirmedPrice, 0, 86400.f);
		}
		else if (MarketTab == EProject_JMarketTab::Bank)
		{
			PendingMarketAction = TEXT("GuildWithdraw");
			Bridge->ServerWithdrawGuildBank(Row.Guild, Row.Slot, Row.Revision);
		}
		else
		{
			PendingMarketAction = TEXT("AuctionBuy");
			Bridge->ServerBuyAuctionListing(FGuid::NewGuid(), Row.Id);
		}
		return;
	}
	if (Command == TEXT("MarketBuy")) MarketTab = EProject_JMarketTab::Auction;
	else if (Command == TEXT("MarketSell")) MarketTab = EProject_JMarketTab::Bag;
	else if (Command == TEXT("MarketBank")) MarketTab = EProject_JMarketTab::Bank;
	ReadMarket(Command == TEXT("MarketNext"));
}

void UProject_JPlayerHUDWidget::ShowMarketPage(FGuid Request, const TArray<FProject_JMarketEntry>& Rows, bool bMore, bool bSuccess)
{
	if (!MarketRequest.IsValid() || Request != MarketRequest || !MarketBridge.IsValid()) return;
	MarketRequest.Invalidate();
	bMoreMarketRows = bMore;
	if (!bSuccess) { MarketStatus->SetText(LOCTEXT("Failed", "조회하지 못했습니다. 다시 검색하세요.")); return; }
	MarketRows = Rows;
	MarketStatus->SetText(Rows.IsEmpty() ? LOCTEXT("Empty", "표시할 물품이 없습니다.") :
		MarketTab == EProject_JMarketTab::Bag ? LOCTEXT("SelectSell", "가방 · 판매가를 입력하고 물품을 선택하세요.") :
		MarketTab == EProject_JMarketTab::Bank ? LOCTEXT("SelectBank", "길드 창고 · 인출할 물품을 선택하세요.") :
		LOCTEXT("SelectBuy", "거래소 · 낮은 가격순 · 구매할 물품을 선택하세요."));
	for (int32 I = 0; I < Rows.Num(); ++I)
	{
		const auto& Row = Rows[I];
		FText Label = FText::Format(LOCTEXT("Item", "{0} +{1} ×{2}"), FText::FromString(Row.Definition),
			FText::AsNumber(Row.Level), FText::AsNumber(Row.Quantity));
		if (MarketTab == EProject_JMarketTab::Auction)
			Label = FText::Format(LOCTEXT("Quote", "{0}    {1}골드 {2}"), Label, FText::AsNumber(Row.Price),
				Row.bOwn ? LOCTEXT("Own", "(내 물품)") : FText::GetEmpty());
		auto* Button = MakeHUDCommand(FName(*FString::Printf(TEXT("MarketPick.%d"), I)), Label);
		Button->SetIsEnabled(!Row.bOwn);
		MarketList->AddChild(Button);
	}
	MarketList->ScrollToStart();
}

void UProject_JPlayerHUDWidget::HandleMarketAction(FName Action, bool bSuccess, FName)
{
	if (PendingMarketAction.IsNone() || Action != PendingMarketAction) return;
	PendingMarketAction = NAME_None;
	MarketRows.Reset();
	MarketList->ClearChildren();
	bMoreMarketRows = false;
	MarketStatus->SetText(bSuccess ? (Action == TEXT("AuctionList") ? LOCTEXT("Listed", "판매 등록이 완료되었습니다. 검색으로 새로 고침하세요.") :
		LOCTEXT("Delivered", "거래가 완료되었습니다. 우편함에서 물품을 받으세요.")) :
		LOCTEXT("Unconfirmed", "거래를 확인하지 못했습니다. 우편함과 목록을 새로 고침하세요."));
}

#undef LOCTEXT_NAMESPACE
