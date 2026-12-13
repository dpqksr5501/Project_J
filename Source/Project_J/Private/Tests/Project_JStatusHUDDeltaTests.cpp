#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "UI/Project_JPlayerHUDWidget.h"
#include "UI/Project_JPlayerUIComponent.h"
#include "AbilitySystemComponent.h"
#include "Components/Image.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Components/WrapBox.h"
#include "Engine/Texture2D.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJStatusHUDDeltaTest, "ProjectJ.UI.Extended.StatusHUDDelta",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJStatusHUDDeltaTest::RunTest(const FString&)
{
	TStrongObjectPtr<UProject_JPlayerHUDWidget> HUD(NewObject<UProject_JPlayerHUDWidget>());
	HUD->StatusEffectBox = NewObject<UWrapBox>(HUD.Get());
	HUD->StatusOverflow = NewObject<UTextBlock>(HUD.Get());
	auto* ASC = NewObject<UAbilitySystemComponent>();
	TArray<FProject_JStatusEffectState> Rows;
	for (int32 Index = 0; Index < 13; ++Index)
	{
		auto& Row = Rows.AddDefaulted_GetRef();
		Row.Handle = FActiveGameplayEffectHandle::GenerateNewHandle(ASC);
		Row.Name = FText::AsNumber(Index);
		Row.Duration = Row.Remaining = -1.f;
		if (Index == 12) continue;
		auto* Button = NewObject<UProject_JSkillButton>(HUD.Get());
		Button->SkillIcon = NewObject<UImage>(Button);
		Button->SkillLabel = NewObject<UTextBlock>(Button);
		Button->CooldownBar = NewObject<UProgressBar>(Button);
		HUD->StatusIcons.Add(Button);
	}
	Rows[0].Duration = 10.f;
	Rows[0].Remaining = 9.9f;
	HUD->PresentStatusEffects(Rows);
	auto* Timed = HUD->StatusIcons[0].Get();
	auto* Infinite = HUD->StatusIcons[1].Get();
	const FText TimedTip = Timed->GetToolTipText();
	const FText InfiniteTip = Infinite->GetToolTipText();
	TestFalse(TEXT("Status overflow visible"), HUD->StatusOverflow->GetText().IsEmpty());
	TestEqual(TEXT("Only visible rows retained"), HUD->PresentedStatuses.Num(), 12);
	Rows[0].Remaining = 9.5f;
	HUD->PresentStatusEffects(Rows);
	TestTrue(TEXT("Subsecond progress stays precise"), FMath::IsNearlyEqual(Timed->CooldownBar->GetPercent(), .95f));
	TestTrue(TEXT("Same displayed time preserves tooltip identity"), TimedTip.IdenticalTo(Timed->GetToolTipText()));
	Rows[0].Remaining = 9.f;
	HUD->PresentStatusEffects(Rows);
	TestFalse(TEXT("Displayed time boundary updates tooltip"), TimedTip.EqualTo(Timed->GetToolTipText()));
	TestTrue(TEXT("Countdown leaves the infinite row untouched"), InfiniteTip.IdenticalTo(Infinite->GetToolTipText()));
	Rows[1].Description = FText::FromString(TEXT("New metadata"));
	Rows[1].StackCount = 3;
	HUD->PresentStatusEffects(Rows);
	const auto Updated = Infinite->GetToolTipText();
	TestTrue(TEXT("Same handle refreshes metadata and stacks"), Updated.ToString().Contains(TEXT("New metadata")));
	Rows.Swap(0, 1);
	HUD->PresentStatusEffects(Rows);
	TestTrue(TEXT("Reordering refreshes the pooled button"), Updated.EqualTo(Timed->GetToolTipText()));
	// Simulate the retained brush left after NativeDestruct cleared its request.
	Infinite->SkillIcon->SetBrushFromTexture(NewObject<UTexture2D>(), false);
	Rows.SetNum(1);
	HUD->PresentStatusEffects(Rows);
	TestNull(TEXT("A retired pooled row no longer retains its texture"), Infinite->SkillIcon->GetBrush().GetResourceObject());
	TestTrue(TEXT("Overflow clears when slots shrink"), HUD->StatusOverflow->GetText().IsEmpty());
	HUD->PresentStatusEffects({});
	TestTrue(TEXT("Empty projection collapses the panel"), HUD->StatusEffectBox->GetVisibility() == ESlateVisibility::Collapsed);
	auto* Owner = NewObject<UProject_JPlayerUIComponent>();
	Owner->Screen = HUD.Get();
	Owner->StatusEffects = NewObject<UProject_JStatusEffectModel>(Owner);
	Owner->StatusEffects->States = Rows;
	Owner->RestoreStatusEffects(NewObject<UProject_JPlayerHUDWidget>());
	TestTrue(TEXT("Retired screen cannot trigger a replay"), HUD->PresentedStatuses.IsEmpty());
	Owner->RestoreStatusEffects(HUD.Get());
	TestTrue(TEXT("Reconstruction restores an idle infinite effect without a timer"),
		Timed->GetVisibility() == ESlateVisibility::Visible && Updated.EqualTo(Timed->GetToolTipText()));
	return !HasAnyErrors();
}
#endif
