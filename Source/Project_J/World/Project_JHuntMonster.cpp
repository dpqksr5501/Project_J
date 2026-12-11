#include "World/Project_JHuntMonster.h"
#include "Audio/Project_JAudioBudgetSubsystem.h"
#include "World/Project_JCombatContact.h"
#include "World/Project_JWorldEncounter.h"
#include "Combat/Project_JMultiPartHitComponent.h"
#include "AI/Project_JThreatComponent.h"
#include "Backend/Project_JOnlineQuests.h"
#include "Backend/Project_JOnlineWorldSubsystem.h"
#include "CharacterClass/Project_JProgressionComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Components/Project_JNPCActionComponent.h"
#include "Components/Project_JCombatPresentationComponent.h"
#include "Combat/Project_JCombatPresentationSet.h"
#include "Components/Project_JNPCActivationComponent.h"
#include "Components/Project_JTargetScoringComponent.h"
#include "AbilitySystemComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Game/Project_JGameMode.h"
#include "Game/Project_JPlayerState.h"
#include "Game/Project_JQuestComponent.h"
#include "GameFramework/GameStateBase.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "Project_JAttributeSet.h"
#include "Sound/SoundBase.h"
#include "Animation/AnimMontage.h"

void UProject_JHuntAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
    Super::NativeUpdateAnimation(DeltaSeconds);
    const auto* Mob = Cast<AProject_JHuntMonster>(TryGetPawnOwner());
    const float Speed = Mob ? Mob->GetVelocity().Size2D() : 0.0f;
    const float Target = Mob ? FMath::Clamp(Speed / FMath::Max(1.f, Mob->WalkSpeed), 0.f, 1.f) : 0.f;
    WalkWeight = FMath::FInterpTo(WalkWeight, Target, DeltaSeconds, 10.f);
    const float Run = Mob && Mob->RunBlendFullSpeed > Mob->WalkSpeed
        ? FMath::GetMappedRangeValueClamped(FVector2f(Mob->WalkSpeed, Mob->RunBlendFullSpeed), FVector2f(0, 1), Speed) : 0.0f;
    RunWeight = FMath::FInterpTo(RunWeight, Run, DeltaSeconds, 7.f);
}

AProject_JHuntMonster::AProject_JHuntMonster()
{
    NPCNetCullDistance = 8500;
    auto* Action = CreateDefaultSubobject<UProject_JNPCActionComponent>(TEXT("HuntingAction"));
    Action->AttackRange = 115;
    Action->bRequireVisibleScoredTarget = true;
    CreateDefaultSubobject<UProject_JTargetScoringComponent>(TEXT("HuntingSenses"));
    CreateDefaultSubobject<UProject_JCombatPresentationComponent>(TEXT("HuntingPresentation"));
}

void AProject_JHuntMonster::BeginPlay()
{
    Super::BeginPlay();
    if (GetNetMode() != NM_DedicatedServer)
    {
        auto Attach = [this](UStaticMesh* Asset, FName Socket)
        {
            if (!Asset || !GetMesh()->DoesSocketExist(Socket)) return;
            auto* Part = NewObject<UStaticMeshComponent>(this);
            Part->SetStaticMesh(Asset);
            Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Part->SetCanEverAffectNavigation(false);
            Part->SetupAttachment(GetMesh(), Socket);
            Part->RegisterComponent();
        };
        Attach(RightHandMesh, RightHandSocket);
        Attach(LeftHandMesh, LeftHandSocket);
        if (ArmorMesh)
        {
            auto* Armor = NewObject<USkeletalMeshComponent>(this);
            Armor->SetSkeletalMeshAsset(ArmorMesh);
            Armor->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Armor->SetCanEverAffectNavigation(false);
            Armor->bUseAttachParentBound = true;
            Armor->SetupAttachment(GetMesh());
            Armor->SetLeaderPoseComponent(GetMesh());
            Armor->RegisterComponent();
        }
    }
    if (HasAuthority() && GetAttributeSet())
        LossHandle = GetAttributeSet()->OnConfirmedHealthGELoss.AddUObject(this, &ThisClass::HandleLoss);
}

void AProject_JHuntMonster::PostInitializeComponents()
{
    Super::PostInitializeComponents();
    FindComponentByClass<UProject_JCombatPresentationComponent>()->BasePresentationSet = AttackPresentationSet;
    GetCapsuleComponent()->SetCapsuleRadius(FMath::Min(BodyRadius, GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight()));
    if (auto* Action = FindComponentByClass<UProject_JNPCActionComponent>())
    {
        Action->AttackRange = MeleeReach;
        Action->AttackInterval = AttackInterval;
    }
    if (auto* Senses = FindComponentByClass<UProject_JTargetScoringComponent>(); Senses && BrainDefinition)
        Senses->Range = BrainDefinition->SightRadiusCm;
}

void AProject_JHuntMonster::EndPlay(EEndPlayReason::Type Reason)
{
    if (auto* Attributes = GetAttributeSet()) Attributes->OnConfirmedHealthGELoss.Remove(LossHandle);
    int32 UnsubmittedCount = 0;
    for (const FPendingCredit& Credit : PendingCredits) UnsubmittedCount += !Credit.bSubmitted;
    if (UnsubmittedCount > 0) UE_LOG(LogTemp, Error, TEXT("World retired before admission of %d hunt credits"), UnsubmittedCount);
    Super::EndPlay(Reason);
}

void AProject_JHuntMonster::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AProject_JHuntMonster, DeathServerTime);
}

void AProject_JHuntMonster::HandleLoss(const FProject_JConfirmedHealthGELoss& Loss)
{
    if (IsDefeated() || IsActorBeingDestroyed() || GetWorld()->bIsTearingDown || Loss.NewValue >= Loss.OldValue) return;
    const auto* Pawn = Cast<APawn>(Loss.Proof.SourceAvatar.Get());
    auto* Player = Cast<AProject_JPlayerState>(Loss.Proof.SourceOwner.Get());
    if (!Player && Pawn) Player = Pawn->GetPlayerState<AProject_JPlayerState>();
    if (!bEncounterOwnsRewards && !GetThreatComponent()->bIsEvading && Player && Player->GetCharacterId().IsValid())
        Contributors.Add(Player->GetCharacterId().Value, Player);

    const double Now = GetWorld()->GetTimeSeconds();
    if (Loss.NewValue <= 0)
    {
        DeathServerTime = Now;
        ForceNetUpdate();
        StopCombatActions();
        StopNavigation();
        OnRep_Death();
        if (!bEncounterOwnsRewards && !GetThreatComponent()->bIsEvading) PayContributors();
        Contributors.Reset();
    }
    else
    {
        const bool bStagger = Now >= NextStagger && Loss.OldValue - Loss.NewValue >= StaggerDamage;
        const bool bPlayImpact = Now >= NextHitCue;
        if (!bStagger && !bPlayImpact) return;
        if (bPlayImpact) NextHitCue = Now + .18;
        if (bStagger)
        {
            NextStagger = Now + StaggerImmunitySeconds;
            if (auto* Action = FindComponentByClass<UProject_JNPCActionComponent>())
                Action->InterruptCombatAttack(HitMontage ? HitMontage->GetPlayLength() : .25f);
        }
        FVector Impact = GetActorLocation();
        if (Pawn && bPlayImpact) Impact += (Pawn->GetActorLocation() - Impact).GetSafeNormal() * GetCapsuleComponent()->GetScaledCapsuleRadius();
        MulticastHit(Loss.Proof.ImpactPoint.Get(Impact), bStagger, bPlayImpact);
    }
}

void AProject_JHuntMonster::OnMeleeDamageDealt(const FVector& Contact)
{
    MulticastHit(Contact, false, true);
}

void AProject_JHuntMonster::MulticastHit_Implementation(FVector_NetQuantize Location, bool bReact, bool bPlayImpact)
{
    if (IsDefeated() || GetNetMode() == NM_DedicatedServer) return;
    if (auto* Anim = GetMesh()->GetAnimInstance(); bReact && Anim && HitMontage)
        Anim->Montage_Play(HitMontage);
    if (!bPlayImpact) return;
    if (HitSound)
    {
        if (auto* Budget = UGameInstance::GetSubsystem<UProject_JAudioBudgetSubsystem>(GetGameInstance()))
        {
            Budget->PlayBudgetedSoundAtLocation(this, HitSound, Location, EProject_JAudioGroup::BossSFX);
        }
        else
        {
            UGameplayStatics::PlaySoundAtLocation(this, HitSound, Location);
        }
    }
    Project_J::CombatContact::Play(*this, ImpactEffect, Location, .16f);
}

void AProject_JHuntMonster::OnRep_Death()
{
    if (!IsDefeated()) return;
    if (auto* Parts = FindComponentByClass<UProject_JMultiPartHitComponent>(); Parts && Parts->bRequirePartContact) Parts->DisablePartCollision();
    // Preserve floor blocking for Mover while allowing players through the corpse.
    GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
    GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
    if (GetNetMode() == NM_DedicatedServer) return;
    const auto* GS = GetWorld()->GetGameState();
    const double Age = GS ? FMath::Max(0., GS->GetServerWorldTimeSeconds() - DeathServerTime) : 0.;
    if (auto* Anim = GetMesh()->GetAnimInstance(); Anim && DeathMontage)
        Anim->Montage_Play(DeathMontage, 1.f, EMontagePlayReturnType::MontageLength,
            FMath::Clamp(float(Age), 0.f, FMath::Max(0.f, DeathMontage->GetPlayLength() - .01f)));
    if (DeathSound && Age < .4)
    {
        if (auto* Budget = UGameInstance::GetSubsystem<UProject_JAudioBudgetSubsystem>(GetGameInstance()))
        {
            Budget->PlayBudgetedSoundAtLocation(this, DeathSound, GetActorLocation(), EProject_JAudioGroup::BossSFX);
        }
        else
        {
            UGameplayStatics::PlaySoundAtLocation(this, DeathSound, GetActorLocation());
        }
    }
}

bool AProject_JHuntMonster::UpdateHuntingArea(AProject_JWorldEncounter& Area, bool bHasObservers)
{
    if (!bHasObservers) return false;
    auto* Threat = GetThreatComponent();
    const double Now = GetWorld()->GetTimeSeconds();
    if (Threat->bIsEvading)
    {
        // A valid path can lead away from home around an obstacle.
        if (FVector::DistSquared(GetActorLocation(), LastReturnLocation) >= FMath::Square(25.0))
        {
            LastReturnLocation = GetActorLocation();
            LastReturnMovementAt = Now;
        }
        return Now - LastReturnMovementAt < 12.0;
    }
    const auto* Action = FindComponentByClass<UProject_JNPCActionComponent>();
    if (Action && Action->GetIntentTarget()) LastEngagedAt = Now;
    const bool bDisengaged = LastEngagedAt >= 0 && Now - LastEngagedAt > 4.;
    const bool bStuck = Action && Action->GetIntentTarget() && Action->GetActionState() == EProjectJNPCActionState::Backoff;
    if (!bStuck) BackoffStart = -1;
    else if (BackoffStart < 0) BackoffStart = Now;
    if (!Threat->EvaluateLeashAndEvade(GetActorLocation(), bStuck ? float(Now - BackoffStart) : 0.f, !bDisengaged)) return true;
    LastEngagedAt = -1;
    Contributors.Reset();
    StopCombatActions();
    BackoffStart = -1;
    LastReturnMovementAt = Now;
    LastReturnLocation = GetActorLocation();
    const FVector Feet = Threat->HomeLocation - FVector(0,0,GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    return StartNavigationTo(Feet, 70, [Weak = TWeakObjectPtr<ThisClass>(this), Encounter = TWeakObjectPtr<AProject_JWorldEncounter>(&Area)](bool bArrived)
    {
        auto* Mob = Weak.Get();
        if (!Mob || Mob->IsActorBeingDestroyed() || Mob->IsDefeated() || Mob->GetWorld()->bIsTearingDown) return;
        if (bArrived && Encounter.IsValid() && Encounter->GetActiveNPC() == Mob)
        {
            Mob->GetThreatComponent()->FinishEvadeReset();
            if (Mob->StartCombatActions(Encounter->CombatDefinition.Get(), Encounter->CombatTeamId)) return;
        }
        Mob->Destroy();
    });
}

void AProject_JHuntMonster::PayContributors()
{
    auto* World = GetWorld();
    const bool bOnline = UProject_JOnlineWorldSubsystem::UsesOnlineBackend(World);
    for (const auto& [Character, WeakPlayer] : Contributors)
    {
        auto* Player = WeakPlayer.Get();
        if (!Player || Player->GetCharacterId().Value != Character) continue;
        auto* Growth = Player->FindComponentByClass<UProject_JProgressionComponent>();
        auto* Quests = Player->FindComponentByClass<UProject_JQuestComponent>();
        if (!Growth) continue;
        if (!bOnline)
        {
            const bool bPaid = Growth->GetNextLevelExperience() == 0 || Growth->GrantExperience(KillExperience);
            if (!bPaid) UE_LOG(LogTemp, Warning, TEXT("Hunt XP rejected for %s"), *Character.ToString());
            if (Quests && !QuestKillEventId.IsNone()) Quests->TryRecordObjective(QuestKillEventId, 1);
            continue;
        }
        const auto* Mode = World->GetAuthGameMode<AProject_JGameMode>();
        const int64 Epoch = Mode ? Mode->GetOnlineEpoch(Player) : 0;
        if (Epoch <= 0) continue;
        auto Body = MakeShared<FJsonObject>();
        TArray<FProject_JQuestProgressInput> Inputs;
        if (Quests && !QuestKillEventId.IsNone()) Quests->CaptureObjectiveProgress(QuestKillEventId, 1, Inputs);
        if (Inputs.Num() && !ProjectJ::OnlineQuests::PrepareProgress(*Quests, Inputs, *Body))
            UE_LOG(LogTemp, Warning, TEXT("Could not capture hunt objectives for %s"), *Character.ToString());
        if (!Body->HasField(TEXT("changes"))) Body->SetArrayField(TEXT("changes"), {});
        Body->SetStringField(TEXT("character_id"), UProject_JOnlineWorldSubsystem::GuidText(Character));
        Body->SetStringField(TEXT("session_epoch"), LexToString(Epoch));
        Body->SetStringField(TEXT("earned_at"), LexToString(FDateTime::UtcNow().ToUnixTimestamp()));
        Body->SetNumberField(TEXT("xp"), KillExperience);
        Body->SetNumberField(TEXT("cap"), FMath::Clamp(Growth->MaximumLevel, 1, 10000));
        TArray<TSharedPtr<FJsonValue>> Requirements;
        for (int64 XP : Growth->ExperienceRequirements)
            Requirements.Add(MakeShared<FJsonValueString>(LexToString(FMath::Clamp<int64>(XP, 1, MAX_int64 / 10000))));
        Body->SetArrayField(TEXT("requirements"), Requirements);
        PendingCredits.Add({FGuid::NewGuid(), Body});
    }
    AdmitPendingRewards();
}

bool AProject_JHuntMonster::AdmitPendingRewards()
{
    const TWeakObjectPtr<AProject_JHuntMonster> WeakMonster(this);
    for (int32 Index = PendingCredits.Num() - 1; Index >= 0; --Index)
    {
        FPendingCredit& Credit = PendingCredits[Index];
        if (Credit.bSubmitted) continue;
        Credit.bSubmitted = true;
        const FGuid Key = Credit.Key;
        const bool bAccepted = UProject_JOnlineWorldSubsystem::EnqueueDurableMutation(GetWorld(), TEXT("World"), TEXT("Hunt"),
            Credit.Terms, Key, TEXT("ordinary monster defeat"), {}, [WeakMonster, Key](bool bCommitted)
            {
                auto* Monster = WeakMonster.Get();
                if (!Monster) return;
                const int32 PendingIndex = Monster->PendingCredits.IndexOfByPredicate([Key](const FPendingCredit& Pending)
                {
                    return Pending.Key == Key;
                });
                if (PendingIndex == INDEX_NONE) return;
                if (bCommitted) Monster->PendingCredits.RemoveAtSwap(PendingIndex);
                else Monster->PendingCredits[PendingIndex].bSubmitted = false;
            });
        // An admitted memory-only entry may have called back inline and removed itself.
        if (!bAccepted) Credit.bSubmitted = false;
    }
    if (!bReportedBackpressure && PendingCredits.ContainsByPredicate([](const FPendingCredit& Credit) { return !Credit.bSubmitted; }))
    {
        bReportedBackpressure = true;
        UE_LOG(LogTemp, Warning, TEXT("Deferring hunt respawn pending outbox admission"));
    }
    return PendingCredits.IsEmpty();
}
