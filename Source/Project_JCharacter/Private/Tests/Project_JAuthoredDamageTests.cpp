#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Tests/Project_JPlayerMaturityFixtures.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JAttributeSet.h"
#include "Project_JGameplayTags.h"
#include "GameplayEffect.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifyQueue.h"
#include "Animation/Project_JAnimNotify_GroundStrike.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJAuthoredDamageTest, "ProjectJ.Combat.AuthoredDamageContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FProjectJAuthoredDamageTest::RunTest(const FString&)
{
    auto* World = UWorld::CreateWorld(EWorldType::Game, false);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    auto MakeActor = [&](const FVector& Position) {
        auto* Actor = World->SpawnActor<AProject_JPlayerMaturityASCFixture>(); Actor->SetActorLocation(Position);
        Actor->SetActorEnableCollision(false);
        auto* ASC = NewObject<UProject_JAbilitySystemComponent>(Actor);
        Actor->CurrentASC = ASC; ASC->RegisterComponent(); ASC->InitAbilityActorInfo(Actor, Actor);
        auto* Attributes = NewObject<UProject_JAttributeSet>(Actor); ASC->AddAttributeSetSubobject(Attributes);
        ASC->SetNumericAttributeBase(UProject_JAttributeSet::GetMaxHealthAttribute(), 100);
        ASC->SetNumericAttributeBase(UProject_JAttributeSet::GetHealthAttribute(), 100);
        return Actor;
    };
    auto* Floor = World->SpawnActor<AActor>();
    auto* Surface = NewObject<UBoxComponent>(Floor);
    Floor->SetRootComponent(Surface);
    Surface->InitBoxExtent(FVector(1000, 1000, 25));
    Surface->SetCollisionProfileName(TEXT("BlockAll"));
    Surface->RegisterComponent();
    Floor->SetActorLocation(FVector(0, 0, -25));
    World->InitializeActorsForPlay(FURL());
    auto* Attacker = MakeActor(FVector(0, 0, 100));
    auto* Target = MakeActor(FVector(100, 0, 100));
    auto* Hit = NewObject<UProject_JCombatHitValidationComponent>(Attacker); Hit->RegisterComponent();
    const auto* Reference = LoadObject<UProject_JAttackDefinition>(nullptr,
        TEXT("/Game/DataAssetSets/AttackDefinition/GreatSword/DA_Attack_Greatsword_LMB1.DA_Attack_Greatsword_LMB1"));
    if (!TestNotNull(TEXT("Existing working prototype attack"), Reference) || !Reference->DamageEffect) { return false; }
    const auto* Effect = Reference->DamageEffect->GetDefaultObject<UGameplayEffect>();
    float HealthDelta = 0;
    for (const auto& Modifier : Effect->Modifiers)
    {
        if (Modifier.Attribute == UProject_JAttributeSet::GetHealthAttribute() && Modifier.ModifierOp == EGameplayModOp::Additive)
        { float Magnitude = 0; if (Modifier.ModifierMagnitude.GetStaticMagnitudeIfPossible(1.f, Magnitude)) { HealthDelta += Magnitude; } }
    }
    if (!TestTrue(TEXT("Working reference is instant and reduces health"), Effect->DurationPolicy == EGameplayEffectDurationType::Instant && HealthDelta < 0)) { return false; }
    for (const TCHAR* Name : {TEXT("LMB1"), TEXT("LMB2"), TEXT("LMBRMB"), TEXT("LR1"), TEXT("LR2"),
        TEXT("Q1"), TEXT("Q2"), TEXT("R"), TEXT("RMB1"), TEXT("RMB2"), TEXT("T")})
    {
        const FString Path = FString::Printf(TEXT("/Game/DataAssetSets/AttackDefinition/GreatSword/DA_Attack_Greatsword_%s.DA_Attack_Greatsword_%s"), Name, Name);
        auto* Definition = LoadObject<UProject_JAttackDefinition>(nullptr, *Path);
        if (!TestNotNull(Path, Definition)) { continue; }
        // Each definition must demonstrate damage against a living target; the
        // final attack must not pass merely because earlier hits reached zero.
        Target->CurrentASC->SetNumericAttributeBase(UProject_JAttributeSet::GetHealthAttribute(), 100);
        const float Before = Target->CurrentASC->GetNumericAttribute(UProject_JAttributeSet::GetHealthAttribute());
        const bool bGround = Definition->GroundStrike.Placement != EProject_JCombatGroundPlacement::None;
        Attacker->SetActorEnableCollision(bGround);
        Target->SetActorEnableCollision(bGround);
        Hit->BeginAttackNode(Definition->AttackTag, Definition);
        Hit->SetHitWindowOpen(true);
        Hit->RecordAuthoritativeTrace(FVector(20, 0, 100), Target->GetActorLocation());
        if (bGround)
        {
            // A ground wave has exactly one damage owner. Exercise the actual
            // montage notify against a pawn intersecting the first station.
            TestFalse(TEXT("A terrain attack cannot also hit through the weapon"), Hit->ProcessAuthorityHit(Target));
            const auto Contact = Hit->GetGroundContact();
            TestTrue(TEXT("Ground release has a floor under the attacker"), Contact.State == FProject_JCombatCueGroundContact::HasSurface);
            if (Definition->GroundStrike.PathLengthCm > 0.f)
            {
                TestNotNull(TEXT("Ground wave builds the supported path"), Hit->GetGroundPath());
            }
            auto* Montage = Definition->Montage.Get();
            int32 Releases = 0;
            if (Montage)
            {
                for (const auto& Event : Montage->Notifies)
                {
                    auto* Release = Cast<UProject_JAnimNotify_GroundStrike>(Event.Notify.Get());
                    if (!Release || !Event.bTriggerOnDedicatedServer || (!Definition->MontageSectionName.IsNone() &&
                        Montage->GetSectionName(Montage->GetSectionIndexFromPosition(Event.GetTime())) != Definition->MontageSectionName)) continue;
                    ++Releases;
                    const FAnimNotifyEventReference Ref(&Event, Montage);
                    Release->Notify(Attacker->GetMesh(), Montage, Ref);
                    Release->Notify(Attacker->GetMesh(), Montage, Ref);
                }
            }
            TestEqual(FString::Printf(TEXT("%s has one server ground release"), Name), Releases, 1);
        }
        else
        {
            TestTrue(FString::Printf(TEXT("%s server hit accepted"), Name), Hit->ProcessAuthorityHit(Target));
        }
        TestEqual(FString::Printf(TEXT("%s applies the existing authored health damage"), Name),
            Target->CurrentASC->GetNumericAttribute(UProject_JAttributeSet::GetHealthAttribute()), FMath::Max(0.f, Before + HealthDelta));
        TestFalse(TEXT("Damage does not grant persistent combat mode to the victim"), Target->CurrentASC->HasMatchingGameplayTag(FProject_JGameplayTags::Get().State_CombatMode));
        TestFalse(TEXT("Same swing cannot damage twice"), Hit->ProcessAuthorityHit(Target)); Hit->EndAttack();
    }
    return true;
}
#endif
