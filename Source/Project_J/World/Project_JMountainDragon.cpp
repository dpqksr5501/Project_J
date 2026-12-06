#include "World/Project_JMountainDragon.h"
#include "AI/Project_JThreatComponent.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Combat/Project_JMultiPartHitComponent.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

AProject_JMountainDragon::AProject_JMountainDragon()
{
    bEncounterOwnsRewards = true;
    NPCNetCullDistance = 24000;
    BodyRadius = 240;
    GetCapsuleComponent()->InitCapsuleSize(BodyRadius, 270);
    GetMesh()->SetRelativeLocation(FVector(0, 0, -270));
    GetMesh()->SetRelativeScale3D(FVector(1.35));
    WalkSpeed = 280;
    MeleeReach = 820;
    AttackInterval = 3.4f;
    StaggerDamage = 250;
    StaggerImmunitySeconds = 10;
    HitAuthority = CreateDefaultSubobject<UProject_JCombatHitValidationComponent>(TEXT("DragonHitAuthority"));
    auto* Parts = CreateDefaultSubobject<UProject_JMultiPartHitComponent>(TEXT("DragonHitParts"));
    Parts->bRequirePartContact = true;
    auto Part = [Parts](FName Name, const TCHAR* Bone, float Radius, float Offset = 0.f, const TCHAR* Prefix = TEXT("MOUNTAIN_DRAGON_-"))
    {
        auto& Spec = Parts->HitParts.AddDefaulted_GetRef();
        Spec.PartName = Name;
        Spec.SocketOrBoneName = FName(FString(Prefix) + Bone);
        Spec.SphereRadius = Radius;
        Spec.LocalOffset.X = Offset;
    };
    Part(TEXT("Head"), TEXT("Head"), 94, 35);
    Part(TEXT("Neck"), TEXT("Neck3"), 75);
    Part(TEXT("Chest"), TEXT("Spine2"), 151);
    Part(TEXT("Body"), TEXT("Pelvis"), 145);
    Part(TEXT("LeftArm"), TEXT("L-Forearm"), 80, 30);
    Part(TEXT("RightArm"), TEXT("R-Forearm"), 80, 30);
    Part(TEXT("LeftClaw"), TEXT("L-Hand"), 75, 22);
    Part(TEXT("RightClaw"), TEXT("R-Hand"), 75, 22);
    Part(TEXT("LeftHindLeg"), TEXT("L-HorseLink"), 77);
    Part(TEXT("RightHindLeg"), TEXT("R-HorseLink"), 77);
    Part(TEXT("TailBase"), TEXT("Tail1"), 96);
    Part(TEXT("Tail"), TEXT("Tail3"), 90);
    Part(TEXT("TailMid"), TEXT("Tail5"), 85);
    Part(TEXT("TailOuter"), TEXT("Tail7"), 82);
    Part(TEXT("TailEnd"), TEXT("Tail10"), 66);
    Part(TEXT("TailTip"), TEXT("Tail13"), 44);
    const TCHAR* WingPrefix = TEXT("MOUNTAIN_DRAGON_WING_");
    Part(TEXT("LeftWingArm"), TEXT("L_FOREARM"), 82, 0, WingPrefix);
    Part(TEXT("RightWingArm"), TEXT("R_FOREARM"), 82, 0, WingPrefix);
    Part(TEXT("LeftWingJoint"), TEXT("L_HAND"), 72, 0, WingPrefix);
    Part(TEXT("RightWingJoint"), TEXT("R_HAND"), 72, 0, WingPrefix);
}

void AProject_JMountainDragon::BeginPlay()
{
    Super::BeginPlay();
    if (HasAuthority()) GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    if (HasAuthority()) GetThreatComponent()->OnEvadeStarted.AddDynamic(this, &ThisClass::ResetCycle);
}

void AProject_JMountainDragon::ResetCycle()
{
    LastAttackPhase = NextAttackIndex = 0;
}

UProject_JAttackDefinition* AProject_JMountainDragon::ChooseCombatAttack(UProject_JAttackDefinition* Granted) const
{
    const int32 Phase = GetThreatComponent()->CurrentBossPhase;
    if (!PhaseCycles.IsValidIndex(Phase - 1)) return Granted;
    const auto& Attacks = PhaseCycles[Phase - 1].Attacks;
    const int32 Index = Phase == LastAttackPhase ? NextAttackIndex : 0;
    return Attacks.IsValidIndex(Index) && Attacks[Index] ? Attacks[Index].Get() : Granted;
}

double AProject_JMountainDragon::GetCombatCommitRange(double DefaultRange) const
{
    const auto* Attack = HitAuthority ? HitAuthority->GetActiveAttackDefinition() : nullptr;
    if (!Attack) Attack = ChooseCombatAttack(nullptr);
    return Attack && Attack->NPCCommitRangeCm >= 50.f && Attack->NPCCommitRangeCm <= 2000.f ? Attack->NPCCommitRangeCm : DefaultRange;
}

void AProject_JMountainDragon::OnCombatAttackStarted(const UProject_JAttackDefinition* Attack)
{
    const int32 Phase = GetThreatComponent()->CurrentBossPhase;
    if (!PhaseCycles.IsValidIndex(Phase - 1)) return;
    const auto& Attacks = PhaseCycles[Phase - 1].Attacks;
    const int32 Index = LastAttackPhase == Phase ? NextAttackIndex : 0;
    if (Attacks.IsValidIndex(Index) && Attacks[Index] == Attack)
    {
        LastAttackPhase = Phase;
        NextAttackIndex = (Index + 1) % Attacks.Num();
    }
}

void AProject_JMountainDragon::ShowBreath(const FVector& Mouth, const FVector& End, float Radius)
{
    if (GetNetMode() == NM_DedicatedServer || !FApp::CanEverRender() || IsDefeated() || !BreathCone || !BreathMaterial) { HideBreath(); return; }
    const FBoxSphereBounds Bounds = BreathCone->GetBounds();
    if (Bounds.BoxExtent.X <= UE_SMALL_NUMBER || Bounds.BoxExtent.Y <= UE_SMALL_NUMBER || Bounds.BoxExtent.Z <= UE_SMALL_NUMBER
        || !FMath::IsFinite(Radius) || Radius <= 0.f || Mouth.ContainsNaN() || End.ContainsNaN())
    {
        HideBreath();
        return;
    }
    if (!BreathVisual)
    {
        BreathVisual = NewObject<UStaticMeshComponent>(this);
        BreathVisual->SetStaticMesh(BreathCone);
        BreathVisual->SetMaterial(0, BreathMaterial);
        BreathVisual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        BreathVisual->SetCanEverAffectNavigation(false);
        BreathVisual->SetCastShadow(false);
        BreathVisual->SetupAttachment(GetRootComponent());
        BreathVisual->RegisterComponent();
    }
    const FVector Beam = End - Mouth;
    const FQuat Rotation = FRotationMatrix::MakeFromZ(-Beam.GetSafeNormal()).ToQuat();
    const FVector Scale(Radius / Bounds.BoxExtent.X, Radius / Bounds.BoxExtent.Y, Beam.Size() / (2 * Bounds.BoxExtent.Z));
    BreathVisual->SetWorldTransform(FTransform(Rotation, (End + Mouth) * .5 - Rotation.RotateVector(Bounds.Origin * Scale), Scale));
    BreathVisual->SetVisibility(!Beam.IsNearlyZero());
}

void AProject_JMountainDragon::HideBreath()
{
    if (BreathVisual) BreathVisual->SetVisibility(false);
}

void UProject_JDragonBreathNotify::AdjustLiveSweep(USkeletalMeshComponent& Mesh, FVector& Start, FVector& End) const
{
    const auto* Dragon = Cast<AProject_JMountainDragon>(Mesh.GetOwner());
    if (!Dragon) return;
    Start = Mesh.GetSocketLocation(SocketName);
    const FVector Neck = Mesh.GetSocketLocation(TEXT("MOUNTAIN_DRAGON_-Neck5"));
    FVector Facing = (Start - Neck).GetSafeNormal2D();
    if (Facing.IsNearlyZero()) Facing = Dragon->GetActorForwardVector();
    End = Start + Facing * Reach;
    End.Z = Dragon->GetActorLocation().Z - Dragon->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 45;
    FHitResult Wall;
    if (const UWorld* World = Mesh.GetWorld(); World && !World->bIsTearingDown
        && World->LineTraceSingleByObjectType(Wall, Start, End, FCollisionObjectQueryParams(ECC_WorldStatic),
            FCollisionQueryParams(SCENE_QUERY_STAT(DragonBreathOcclusion), false, Dragon))) End = Wall.ImpactPoint;
}

void UProject_JDragonBreathNotify::NotifyTick(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Anim, float Delta, const FAnimNotifyEventReference& Event)
{
    Super::NotifyTick(Mesh, Anim, Delta, Event);
    if (auto* Dragon = Mesh ? Cast<AProject_JMountainDragon>(Mesh->GetOwner()) : nullptr;
        IsValid(Dragon) && Dragon->GetNetMode() != NM_DedicatedServer)
    {
        FVector Start, End;
        AdjustLiveSweep(*Mesh, Start, End);
        Dragon->ShowBreath(Start, End, PlumeRadius);
    }
}

void UProject_JDragonBreathNotify::NotifyEnd(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Anim, const FAnimNotifyEventReference& Event)
{
    Super::NotifyEnd(Mesh, Anim, Event);
    if (auto* Dragon = Mesh ? Cast<AProject_JMountainDragon>(Mesh->GetOwner()) : nullptr) Dragon->HideBreath();
}

void UProject_JMountainDragonAnimInstance::NativeUpdateAnimation(float Delta)
{
    Super::NativeUpdateAnimation(Delta);
    auto* Dragon = Cast<AProject_JMountainDragon>(TryGetPawnOwner());
    auto* Mesh = GetSkelMeshComponent();
    if (!Dragon || !Mesh || Dragon->GetNetMode() == NM_DedicatedServer) return;
    static const FName Feet[] = {TEXT("MOUNTAIN_DRAGON_-L-Hand"), TEXT("MOUNTAIN_DRAGON_-R-Hand"),
        TEXT("MOUNTAIN_DRAGON_-L-Foot"), TEXT("MOUNTAIN_DRAGON_-R-Foot")};
    FTransform* Offsets[] = {&FrontLeft, &FrontRight, &RearLeft, &RearRight};
    const bool bGround = !Dragon->IsDefeated() && Mesh->GetPredictedLODLevel() <= 1 && Mesh->WasRecentlyRendered(.35f);
    TimeUntilSample -= Delta;
    const bool bTrace = bGround && TimeUntilSample <= 0;
    if (bTrace) TimeUntilSample = .08f;
    const double Floor = Dragon->GetActorLocation().Z - Dragon->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    for (int32 Index = 0; Index < 4; ++Index)
    {
        if (!bGround && FMath::IsNearlyZero(Smoothed[Index])) { Goal[Index] = 0; continue; }
        const FTransform Foot = Mesh->GetSocketTransform(Feet[Index]);
        if (bTrace)
        {
            FVector From = Foot.GetLocation();
            From.Z = Floor + 170;
            FHitResult Hit;
            const UWorld* World = Mesh->GetWorld();
            Goal[Index] = World && !World->bIsTearingDown
                && World->LineTraceSingleByObjectType(Hit, From, From - FVector(0,0,340),
                    FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(DragonFootIK), false, Dragon))
                && Hit.ImpactNormal.Z > .55 ? FMath::Clamp(float(Hit.ImpactPoint.Z - Floor), -85.f, 85.f) : 0.f;
        }
        Smoothed[Index] = FMath::FInterpTo(Smoothed[Index], bGround ? Goal[Index] : 0.f, Delta, 10.f);
        Offsets[Index]->SetTranslation(Foot.InverseTransformVector(FVector(0,0,Smoothed[Index])));
    }
}
