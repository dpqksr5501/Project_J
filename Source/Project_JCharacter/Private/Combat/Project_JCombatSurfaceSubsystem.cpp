#include "Combat/Project_JCombatSurfaceSubsystem.h"
#include "Combat/Project_JBladeClearance.h"
#include "Combat/Project_JGroundPath.h"
#include "Components/DecalComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicsEngine/PhysicsSettings.h"

namespace
{
    TAutoConsoleVariable<int32> SurfaceDetail(TEXT("ProjectJ.Combat.SurfaceDetail"), 1,
        TEXT("Near-field cosmetic ground reactions. Does not change hits, warning markers or base effects."), ECVF_Scalability);
}

bool UProject_JCombatSurfaceSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
    const UWorld* World = Cast<UWorld>(Outer);
    return Super::ShouldCreateSubsystem(Outer) && World && World->GetNetMode()!=NM_DedicatedServer && FApp::CanEverRender();
}

void UProject_JCombatSurfaceSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    TArray<FSoftObjectPath> Paths;
    for (auto Path : {Imprint.ToSoftObjectPath(), EchoMaterial.ToSoftObjectPath(), TravelMaterial.ToSoftObjectPath(),
                      Energy.ToSoftObjectPath(), Wake.ToSoftObjectPath(), Fragments.ToSoftObjectPath(), SeamImprint.ToSoftObjectPath(), SeamBurst.ToSoftObjectPath()})
        if (!Path.IsNull()) Paths.AddUnique(Path);
    if (Paths.IsEmpty()) return;
    FStreamableDelegate Ready;
#if WITH_EDITOR
    // PIE may load an incomplete decal shader map. Start any remaining jobs
    // before combat without blocking the render thread on the first step.
    Ready = FStreamableDelegate::CreateWeakLambda(this, [this]
    {
        for (auto* Material : {Imprint.Get(),TravelMaterial.Get(),SeamImprint.Get()})
            if (Material && !Material->IsCompiling() && !Material->IsComplete())
                Material->CacheShaders();
    });
#endif
    Load = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths, MoveTemp(Ready));
}

void UProject_JCombatSurfaceSubsystem::Deinitialize()
{
    ShutdownDetails();
    for (auto& Entry : Active)
        if (auto* Decal = Entry.Decal.Get()) Decal->DestroyComponent();
    Active.Reset();
    Load.Reset();
    Super::Deinitialize();
}

bool UProject_JCombatSurfaceSubsystem::Admit(const AActor& Source, int32 Cost, float Opacity, bool bSeam)
{
    auto* Material = bSeam ? SeamImprint.Get() : Imprint.Get();
    if (!SurfaceDetail.GetValueOnGameThread() || !(Opacity > .01f) || !Material || Material->IsCompiling() ||
        !Material->IsComplete() || GetWorld()->bIsTearingDown || GetWorld()->GetNetMode()==NM_DedicatedServer) return false;
    if (GFrameCounter!=Frame)
    {
        Frame=GFrameCounter;
        Used=0;
        Active.RemoveAllSwap([](const auto& Item){ return !Item.Decal.IsValid(); });
    }
    const auto* Pawn = Cast<APawn>(&Source);
    const bool Local = Pawn && Pawn->IsLocallyViewed();
    if (Used+Cost > (Local ? 8 : 4) || Active.Num()+Cost > (Local ? 32 : 24)) return false;
    Used+=Cost;
    return true;
}

bool UProject_JCombatSurfaceSubsystem::Probe(const AActor& Source, FVector Point, double Above, double Below, FHitResult& Hit) const
{
    FCollisionQueryParams Query(SCENE_QUERY_STAT(CombatSurface),false,&Source);
    Query.bReturnPhysicalMaterial = true;
    FCollisionObjectQueryParams Objects(ECC_WorldStatic);
    Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
    return GetWorld()->LineTraceSingleByObjectType(Hit,Point+FVector(0,0,Above),Point-FVector(0,0,Below),Objects,Query)
        && !Hit.bStartPenetrating && Hit.ImpactNormal.Z>=.60;
}

void UProject_JCombatSurfaceSubsystem::Project(const FHitResult& Hit, FVector Axis, FVector Size, EShape Shape,
    FLinearColor Response, float Life, float Travel, float Delay, const AActor* MarkOwner)
{
    const FVector N = Hit.ImpactNormal;
    const FRotator Orientation = FRotationMatrix::MakeFromXZ(-N,Axis).Rotator();
    const bool bSeam = Shape==EShape::Mark || Shape==EShape::Rupture;
    auto* Material = UMaterialInstanceDynamic::Create(bSeam ? SeamImprint.Get() : Imprint.Get(),this);
    if (!Material) return;
    Material->SetVectorParameterValue(TEXT("Radiance"),Response);
    Material->SetVectorParameterValue(TEXT("Pigment"),Pigment(Hit));
    Material->SetVectorParameterValue(TEXT("Shape"),FLinearColor(GetWorld()->GetTimeSeconds()+Delay,float(Shape),Response.A));
    const float Seed = bSeam ? float(GetTypeHash(Hit.ImpactPoint) & 1023u)/1024.f : 0.f;
    Material->SetVectorParameterValue(TEXT("Timing"),FLinearColor(Life,Travel,Seed));
    auto* Decal = UGameplayStatics::SpawnDecalAtLocation(GetWorld(),Material,Size,Hit.ImpactPoint,Orientation,Life+Travel+Delay+.05f);
    if (!Decal) return;
    Active.Add(FImpression{Decal,MarkOwner});
    if (bSeam) Decal->ComponentTags.Add(Shape==EShape::Mark ? FName(TEXT("CombatSeamMark")) : FName(TEXT("CombatSeamBreak")));
    Decal->SetFadeScreenSize(.006f);
    // The server records a world-space seam. A moving platform must not
    // carry its visual away from the volume that can still be triggered.
    if (auto* Base = Hit.GetComponent(); !bSeam && Base && Base->Mobility==EComponentMobility::Movable)
        Decal->AttachToComponent(Base,FAttachmentTransformRules::KeepWorldTransform);
}

FName UProject_JCombatSurfaceSubsystem::SurfaceKey(const FHitResult& Hit) const
{
    const auto* Phys = Hit.PhysMaterial.Get();
    if (Phys)
    {
        const auto Type = UPhysicalMaterial::DetermineSurfaceType(Phys);
        for (const auto& Entry : UPhysicsSettings::Get()->PhysicalSurfaces)
            if (Entry.Type==Type) return Entry.Name;
    }
    return NAME_None;
}

FLinearColor UProject_JCombatSurfaceSubsystem::Pigment(const FHitResult& Hit) const
{
    const auto* Phys = Hit.PhysMaterial.Get();
    const auto* Color = Phys ? Pigments.Find(Phys->GetFName()) : nullptr;
    if (!Color) Color=Pigments.Find(SurfaceKey(Hit));
    return Color ? *Color : FLinearColor(.23f,.205f,.175f);
}

void UProject_JCombatSurfaceSubsystem::Sweep(const AActor& Source, const UStaticMesh& Mesh,
    const FTransform& Released, float Duration, FLinearColor Response)
{
    const auto Names=ProjectJBladeClearance::Sockets();
    FVector Edge[3];
    for (int32 I=0; I<3; ++I)
    {
        const auto* Socket=Mesh.FindSocket(Names[I]);
        if (!Socket) return;
        Edge[I]=Released.TransformPosition(Socket->RelativeLocation);
    }
    if (!Admit(Source,1,Response.A)) return;
    const FVector Chord=Edge[2]-Edge[0];
    int32 Nearest=1;
    for (int32 I : {0,2}) if (Edge[I].Z+24.<Edge[Nearest].Z) Nearest=I;
    FHitResult Hit;
    if (!Probe(Source,Edge[Nearest],5.,125.,Hit)) return;
    const float Gap=FMath::Max(0.,Edge[Nearest].Z-Hit.ImpactPoint.Z);
    const float Weight=1.f-FMath::SmoothStep(12.f,125.f,Gap);
    if (Weight<.04f) return;
    const double Span=FMath::Clamp(Chord.Size2D()*(Nearest==1 ? .52 : .24),38.,200.);
    Response.A*=Weight;
    Project(Hit,Chord,FVector(14.,77.+.14*Gap,Span),EShape::Sweep,Response,Duration,0.f);
    if (Weight>.45f) Scatter(Source,Hit,Chord,Span*.65f,Response);
}

void UProject_JCombatSurfaceSubsystem::Wave(const AActor& Source, UNiagaraComponent& System, const ProjectJGroundPath::FSurfacePath& Path,
    float HalfWidth, FLinearColor Response)
{
    const int32 Last=Path.Points.Num()-1;
    if (Last<1 || !Admit(Source,FMath::DivideAndRoundUp(Last,3),Response.A)) return;
    bool bAssigned = false;
    // Reuse only supported spans. Never paint the nominal length across a cliff.
    for (int32 I=0; I<Last; I+=3)
    {
        const int32 End=FMath::Min(I+3,Last);
        const FVector Delta=Path.Points[End]-Path.Points[I];
        const FVector Mid=(Path.Points[End]+Path.Points[I])*.5;
        FHitResult Hit;
        if (!Probe(Source,Mid,28.,36.,Hit)) continue;
        if (!bAssigned)
        {
            System.SetCustomPrimitiveDataVector4(ProjectJGroundPath::PigmentIndex,FVector4(Pigment(Hit)));
            Scatter(Source,Hit,Delta,HalfWidth,Response);
            bAssigned=true;
        }
        const float Length=Delta.Size2D();
        Project(Hit,Delta,FVector(22.,HalfWidth*1.48,Length*.57),EShape::Wave,Response,.91f,Length/1200.f,I*Path.Spacing/1200.f);
    }
}

void UProject_JCombatSurfaceSubsystem::Burst(const AActor& Source, UNiagaraComponent& System, FVector Origin,
    FVector Normal, float Radius, float Spread, FLinearColor Response)
{
    // The residual fade is independent of decal capacity. A pitch of -1
    // carries timing only, without sampling or reusing a pooled height grid.
    const float Release = GetWorld()->GetTimeSeconds();
    FHitResult Center;
    if (Normal.Z<.60 || !Admit(Source,1,Response.A) || !Probe(Source,Origin,12.,24.,Center))
    {
        const float TimingOnly[] = {float(Origin.X),float(Origin.Y),Release,Spread,-1.f};
        System.SetCustomPrimitiveDataFloatArray(ProjectJGroundPath::DataIndex,MakeArrayView(TimingOnly));
        return;
    }
    System.SetCustomPrimitiveDataVector4(ProjectJGroundPath::PigmentIndex,FVector4(Pigment(Center)));
    const float Pitch=FMath::Clamp(Radius*.78f,60.f,315.f);
    // CPD 16..31: negative pitch selects a patch. Invalid corners attenuate
    // the material instead of stretching geometry down an unsupported drop.
    float Data[16]={float(Origin.X),float(Origin.Y),Release,Spread,-Pitch,4.f};
    for (int32 I=0; I<9; ++I)
    {
        if (I==4) continue;
        FVector Offset((I%3-1)*Pitch,(I/3-1)*Pitch,0.);
        Offset.Z=-FVector::DotProduct(Offset,Normal)/Normal.Z;
        const FVector Target=Center.ImpactPoint+Offset;
        FHitResult Hit;
        Data[7+I]=Probe(Source,Target,68.,96.,Hit) ? float(Hit.ImpactPoint.Z-Target.Z) : 1000.f;
    }
    System.SetCustomPrimitiveDataFloatArray(ProjectJGroundPath::DataIndex,MakeArrayView(Data));
    Project(Center,Source.GetActorForwardVector(),FVector(40.,Radius,Radius),EShape::Burst,Response,1.18f,Spread);
    Scatter(Source,Center,Source.GetActorForwardVector(),FMath::Min(Radius,180.f),Response);
}
