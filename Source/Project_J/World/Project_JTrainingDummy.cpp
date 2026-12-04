#include "World/Project_JTrainingDummy.h"

#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JAttributeSet.h"
#include "World/Project_JCombatContact.h"

#define LOCTEXT_NAMESPACE "ProjectJTrainingDummy"

AProject_JTrainingDummy::AProject_JTrainingDummy()
{
	bReplicates = true;
	SetReplicateMovement(false);
	SetNetUpdateFrequency(12.f);
	AutoPossessAI = EAutoPossessAI::Disabled;
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;

	HitBody = CreateDefaultSubobject<UCapsuleComponent>(TEXT("HitBody"));
	SetRootComponent(HitBody);
	HitBody->InitCapsuleSize(42.f, 86.f);
	HitBody->SetCollisionProfileName(TEXT("Pawn"));
	HitBody->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	HitBody->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	HitBody->SetGenerateOverlapEvents(false);
	HitBody->SetCanEverAffectNavigation(false);

	DisplayMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Scarecrow"));
	DisplayMesh->SetupAttachment(HitBody);
	DisplayMesh->SetRelativeLocation(FVector(0, 0, -86.f));
	DisplayMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	DisplayMesh->SetGenerateOverlapEvents(false);
	DisplayMesh->SetCanEverAffectNavigation(false);

	Readout = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Readout"));
	Readout->SetupAttachment(HitBody);
	Readout->SetRelativeLocation(FVector(0, 0, 118.f));
	Readout->SetHorizontalAlignment(EHTA_Center);
	Readout->SetVerticalAlignment(EVRTA_TextBottom);
	Readout->SetTextRenderColor(FColor(248, 232, 200));
	Readout->SetWorldSize(17.f);
	Readout->SetCullDistance(1700.f);

	AbilitySystem = CreateDefaultSubobject<UProject_JAbilitySystemComponent>(TEXT("AbilitySystem"));
	AbilitySystem->SetIsReplicated(true);
	AbilitySystem->SetReplicationMode(EGameplayEffectReplicationMode::Minimal);
	Attributes = CreateDefaultSubobject<UProject_JAttributeSet>(TEXT("Attributes"));
}

UAbilitySystemComponent* AProject_JTrainingDummy::GetAbilitySystemComponent() const { return AbilitySystem; }

FVector AProject_JTrainingDummy::GetCombatSocketLocation_Implementation(const FName& Name)
{
	return DisplayMesh->DoesSocketExist(Name) ? DisplayMesh->GetSocketLocation(Name) : GetActorLocation();
}

void AProject_JTrainingDummy::BeginPlay()
{
	Super::BeginPlay();
	RestRotation = DisplayMesh->GetRelativeRotation().Quaternion();
	AbilitySystem->AddAttributeSetSubobject(Attributes.Get());
	AbilitySystem->InitAbilityActorInfo(this, this);
	if (HasAuthority())
	{
		// A positive reference value supports existing GAS calculations and target filters.
		// The measurement sink prevents practice damage from consuming that value.
		Attributes->InitMaxHealth(100.f);
		Attributes->InitHealth(100.f);
		Attributes->MarkDefaultsInitialized();
		Attributes->PublishInitializedResources();
		Attributes->SetHealthDamageMeasurement(UProject_JAttributeSet::FOnMeasuredHealthDamage::CreateUObject(
			this, &ThisClass::HandleDamage));
	}
	RefreshReadout();
}

void AProject_JTrainingDummy::EndPlay(EEndPlayReason::Type Reason)
{
	Attributes->SetHealthDamageMeasurement({});
	AbilitySystem->ClearActorInfo();
	Super::EndPlay(Reason);
}

void AProject_JTrainingDummy::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AProject_JTrainingDummy, StrikeStats);
}

void AProject_JTrainingDummy::HandleDamage(const FProject_JHealthGEExecutionProof& Proof, float Damage)
{
	UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown || IsActorBeingDestroyed()) return;

	if (StrikeStats.HitCount < MAX_int32) ++StrikeStats.HitCount;
	StrikeStats.LastDamage = Damage;
	RefreshReadout();

	const double Now = World->GetTimeSeconds();
	if (Now < NextContactAt) return;
	NextContactAt = Now + .075;
	const FVector Center = GetActorLocation();
	const AActor* Source = Proof.SourceAvatar.Get();
	const FVector From = Source ? Source->GetActorLocation() : Proof.ImpactPoint.Get(Center);
	const FVector Away = (Center - From).GetSafeNormal2D(UE_SMALL_NUMBER, -GetActorForwardVector());
	const FVector Contact = Proof.ImpactPoint.Get(Center - Away * HitBody->GetScaledCapsuleRadius());
	MulticastContact(Contact, Away);
}

void AProject_JTrainingDummy::RefreshReadout()
{
	if (GetNetMode() == NM_DedicatedServer) return;
	if (StrikeStats.HitCount == 0)
	{
		Readout->SetText(LOCTEXT("UnlimitedReady", "TRAINING DUMMY\nHP UNLIMITED"));
		return;
	}
	Readout->SetText(FText::Format(LOCTEXT("UnlimitedHit", "TRAINING DUMMY\nHP UNLIMITED   LAST -{0}   HITS {1}"),
		FText::AsNumber(StrikeStats.LastDamage), FText::AsNumber(StrikeStats.HitCount)));
}

void AProject_JTrainingDummy::MulticastContact_Implementation(FVector_NetQuantize Point, FVector_NetQuantizeNormal Push)
{
	if (GetNetMode() == NM_DedicatedServer || IsActorBeingDestroyed()) return;
	Project_J::CombatContact::Play(*this, ContactEffect, Point);
	ReactionStart = DisplayMesh->GetRelativeRotation().Quaternion();
	const FVector LocalPush = GetActorQuat().UnrotateVector(Push);
	ReactionAxis = FVector::CrossProduct(FVector::UpVector, LocalPush).GetSafeNormal();
	ReactionAge = 0.f;
	SetActorTickEnabled(true);
}

void AProject_JTrainingDummy::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	constexpr float Duration = .40f;
	ReactionAge += DeltaSeconds;
	if (ReactionAge >= Duration)
	{
		DisplayMesh->SetRelativeRotation(RestRotation);
		SetActorTickEnabled(false);
		return;
	}

	const float Alpha = ReactionAge / Duration;
	const float Angle = FMath::DegreesToRadians(18.f) * FMath::Sin(2.f * PI * Alpha) * FMath::Exp(-3.f * Alpha);
	const FQuat Base = FQuat::Slerp(ReactionStart, RestRotation, FMath::SmoothStep(0.f, 1.f, Alpha));
	DisplayMesh->SetRelativeRotation(FQuat(ReactionAxis, Angle) * Base);
}

#undef LOCTEXT_NAMESPACE
