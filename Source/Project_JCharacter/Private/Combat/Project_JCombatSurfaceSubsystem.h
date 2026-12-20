#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Project_JCombatSurfaceSubsystem.generated.h"

class UDecalComponent;
class UAnimMontage;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UNiagaraComponent;
class UNiagaraSystem;
class UPoseableMeshComponent;
class UMeshComponent;
class USkeletalMeshComponent;
class UStaticMeshComponent;
struct FStreamableHandle;
namespace ProjectJGroundPath { struct FSurfacePath; }

/** Short-lived local impressions. No game state, actor tick, replicated fields or per-particle queries. */
UCLASS(Config=Game)
class UProject_JCombatSurfaceSubsystem final : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

    void Follow(AActor& Source, UNiagaraComponent& System, float Spacing, FLinearColor Response, float VanishSpeed, bool bDirectionalWake);
    void FollowDodge(USkeletalMeshComponent& Body, const UAnimMontage& Montage, float EndPosition, FLinearColor Response);
    void Release(const AActor& Source, const FVector& Point, float Radius, FLinearColor Response, const FVector* GroundNormal, bool bSurfaceOnly);
    void EndFollow(const UNiagaraComponent* System);
    void Seam(const AActor& Source, FVector From, FVector To, bool bDetonate);

    void Sweep(const AActor& Source, const UStaticMesh& Mesh, const FTransform& Released, float Duration, FLinearColor Response);
    void Wave(const AActor& Source, UNiagaraComponent& System, const ProjectJGroundPath::FSurfacePath& Path, float HalfWidth, FLinearColor Response);
    void Burst(const AActor& Source, UNiagaraComponent& System, FVector Origin, FVector Normal, float Radius, float Spread, FLinearColor Response);

private:
    UPROPERTY(Config)
    TSoftObjectPtr<UMaterialInterface> Imprint;
    UPROPERTY(Config)
    TSoftObjectPtr<UMaterialInterface> EchoMaterial;
    UPROPERTY(Config)
    TSoftObjectPtr<UMaterialInterface> TravelMaterial;
    UPROPERTY(Config)
    TSoftObjectPtr<UStaticMesh> Energy;
    UPROPERTY(Config)
    TSoftObjectPtr<UStaticMesh> Wake;
    UPROPERTY(Config)
    TSoftObjectPtr<UMaterialInterface> SeamImprint;
    UPROPERTY(Config)
    TSoftObjectPtr<UNiagaraSystem> SeamBurst;
    UPROPERTY(Config)
    TSoftObjectPtr<UStaticMesh> Fragments;
    // Physical material asset names, then the configured physical surface name.
    UPROPERTY(Config)
    TMap<FName,FLinearColor> Pigments;
    UPROPERTY(Config)
    TMap<FName,float> SurfaceHardness;
    FName SurfaceKey(const FHitResult& Hit) const;

    TSharedPtr<FStreamableHandle> Load;
    struct FImpression
    {
        TWeakObjectPtr<UDecalComponent> Decal;
        TWeakObjectPtr<const AActor> MarkOwner;
    };
    TArray<FImpression> Active;
    uint64 Frame = MAX_uint64;
    int32 Used = 0;
    bool Admit(const AActor& Source, int32 Cost, float Opacity, bool bSeam = false);
    bool Probe(const AActor& Source, FVector Point, double Above, double Below, FHitResult& Hit) const;
    enum class EShape : uint8 { Sweep, Wave, Burst, Step, Mark, Rupture };
    struct FTravel
    {
        TWeakObjectPtr<UNiagaraComponent> System;
        TWeakObjectPtr<AActor> Source;
        FVector Previous;
        FLinearColor Response;
        float Spacing;
        float Distance;
        double Start;
        int32 Samples;
        TWeakObjectPtr<UMaterialInstanceDynamic> Veil;
        struct FSurface
        {
            TWeakObjectPtr<USkeletalMeshComponent> Mesh;
            bool RestoreNanite;
        };
        TArray<FSurface,TInlineAllocator<12>> Surfaces;
        float VanishSpeed = 0.f;
        TWeakObjectPtr<APlayerController> Viewer;
        TArray<TWeakObjectPtr<UPrimitiveComponent>,TInlineAllocator<4>> Concealed;
        TWeakObjectPtr<USkeletalMeshComponent> DodgeBody;
        TWeakObjectPtr<const UAnimMontage> DodgeMontage;
        float DodgeEnd = 0.f;
        double EchoUntil = 0.;
        TOptional<FVector> WakeOrigin;
        void Reveal();
        void ClearVeil();
    };
    struct FPose
    {
        TArray<TWeakObjectPtr<UPoseableMeshComponent>> Parts;
        TWeakObjectPtr<UStaticMeshComponent> RigidWeapon;
        double Until = 0.;
    };
    struct FVolume
    {
        TWeakObjectPtr<UStaticMeshComponent> Mesh;
        double Until = 0.;
    };
    TArray<FTravel> Trails;
    FPose Poses[2];
    TArray<FVolume> Volumes;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMeshComponent>> Pool;
    FDelegateHandle PostActors;
    uint64 DetailFrame = MAX_uint64;
    int32 DetailUsed = 0;
    void Watch();
    void AfterActors(UWorld* World, ELevelTick Tick, float Delta);
    double Capture(AActor& Source, USkeletalMeshComponent* Body, FLinearColor Color, bool bRigidEcho, float Speed);
    void Phase(FTravel& Entry, USkeletalMeshComponent* Body, float Speed);
    void Volume(UStaticMesh* Asset, const FTransform& Transform, FLinearColor Color, FLinearColor Tint, float Duration, bool bLocal);
    void Scatter(const AActor& Source, const FHitResult& Hit, FVector Axis, float Size, FLinearColor Response);
    void ShutdownDetails();
    FLinearColor Pigment(const FHitResult& Hit) const;
    void Project(const FHitResult& Hit, FVector Axis, FVector Size, EShape Shape, FLinearColor Response, float Life, float Travel,
        float Delay = 0.f, const AActor* MarkOwner = nullptr);
};
