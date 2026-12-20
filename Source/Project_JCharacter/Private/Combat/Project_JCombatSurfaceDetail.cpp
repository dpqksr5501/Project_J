// Client presentation. All transforms come from the rendered actor and the
// surface subsystem. No animation graphs, simulation actors or gameplay traces.
#include "Combat/Project_JCombatSurfaceSubsystem.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Camera/CameraActor.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/DecalComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/Project_JWeaponPresentationComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicsEngine/PhysicsSettings.h"
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#endif

namespace
{
    TAutoConsoleVariable<int32> EchoQuality(TEXT("ProjectJ.Combat.PoseEcho"),1,
        TEXT("Full pose echoes for the viewed pawn. Zero disables only the pose."), ECVF_Scalability);
    TAutoConsoleVariable<int32> TravelQuality(TEXT("ProjectJ.Combat.TravelPhase"),1,
        TEXT("Transform the viewed pawn at high speed during a travel cue."), ECVF_Scalability);
    TAutoConsoleVariable<int32> EnergyQuality(TEXT("ProjectJ.Combat.EnergyDetail"),1,
        TEXT("Short 3D releases and surface particles. Zero preserves primary actions and warnings."), ECVF_Scalability);

    bool Viewed(const AActor& Actor)
    {
        const APawn* Pawn = Cast<APawn>(&Actor);
        return Pawn && Pawn->IsLocallyViewed();
    }

    // A directed camera replaces the view target. Keep only its nearby possessed
    // performer eligible. Spectators and other pawns retain the normal budget.
    bool TravelViewed(const AActor& Source)
    {
        if (Viewed(Source)) return true;
        const auto* Pawn=Cast<APawn>(&Source);
        const auto* PC=Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
        if (!PC || !PC->IsLocalController() || PC->GetPawn()!=Pawn || !Cast<ACameraActor>(PC->GetViewTarget())) return false;
        FVector Eye;
        FRotator Rotation;
        PC->GetPlayerViewPoint(Eye,Rotation);
        return FVector::DistSquared(Eye,Source.GetActorLocation()) < FMath::Square(2400.);
    }

    bool NearViewer(const AActor& Source, const FVector& Point, const FVector* End = nullptr)
    {
        if (Viewed(Source)) return true;
        if (!Source.WasRecentlyRendered(.22f)) return false;
        const auto* Controller = Source.GetWorld()->GetFirstPlayerController();
        if (!Controller || !Controller->IsLocalController()) return false;
        FVector Eye;
        FRotator Aim;
        Controller->GetPlayerViewPoint(Eye,Aim);
        const FVector Nearest = End ? FMath::ClosestPointOnSegment(Eye,Point,*End) : Point;
        return FVector::DistSquared(Eye,Nearest) < FMath::Square(2400.);
    }

    void Configure(UMeshComponent* Mesh, FName Label)
    {
        Mesh->ComponentTags.Add(Label);
        Mesh->SetMobility(EComponentMobility::Movable);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetGenerateOverlapEvents(false);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetCastShadow(false);
        Mesh->SetReceivesDecals(false);
        Mesh->SetVisibleInRayTracing(false);
        Mesh->SetVisibility(false);
    }

    void Stamp(UMeshComponent* Mesh, float Now, float Life, FLinearColor Color, FLinearColor Tint)
    {
        const float Data[] = {Now,Life,Color.A,0.f,Color.R,Color.G,Color.B,1.f,Tint.R,Tint.G,Tint.B,Tint.A};
        Mesh->SetCustomPrimitiveDataFloatArray(0,MakeArrayView(Data));
        Mesh->SetVisibility(true);
    }

    // Snapshots share the skin asset, but visibility is per component, per LOD.
    // The echo can render a different LOD from the pawn. Copy only the resolved
    // slot masks, never the component's skin weights or other LOD resources.
    bool SyncEchoMaterialVisibility(const USkeletalMeshComponent& Part, UPoseableMeshComponent& Echo)
    {
        checkSlow(Part.GetSkinnedAsset() && Part.GetSkinnedAsset() == Echo.GetSkinnedAsset());
        Echo.InitLODInfos();
        bool bChanged = false;
        for (int32 LOD = 0; LOD < Echo.LODInfo.Num(); ++LOD)
        {
            auto& Mask = Echo.LODInfo[LOD].HiddenMaterials;
            if (Part.LODInfo.IsValidIndex(LOD) && !Part.LODInfo[LOD].HiddenMaterials.IsEmpty())
            {
                const auto& SourceMask = Part.LODInfo[LOD].HiddenMaterials;
                if (Mask == SourceMask) continue;
                Mask = SourceMask;
            }
            else
            {
                // A fresh wearer may never have called ShowMaterialSection.
                if (Mask.IsEmpty()) continue;
                Mask.Reset();
            }
            bChanged = true;
        }
        // FSkeletalMeshObject::InitLODInfos takes the whole snapshot at proxy
        // creation. Rebuild once for a changed batch instead of enqueuing a
        // complete mask for each slot. Unregistered echoes get it on register.
        if (bChanged && Echo.IsRegistered()) Echo.MarkRenderStateDirty();
        return bChanged;
    }
}

void UProject_JCombatSurfaceSubsystem::Watch()
{
    if (!PostActors.IsValid())
        PostActors=FWorldDelegates::OnWorldPostActorTick.AddUObject(this,&ThisClass::AfterActors);
}

void UProject_JCombatSurfaceSubsystem::ShutdownDetails()
{
    FWorldDelegates::OnWorldPostActorTick.Remove(PostActors);
    PostActors.Reset();
    for (FTravel& Entry : Trails) Entry.ClearVeil();
    Trails.Reset();
    Volumes.Reset();
    for (FPose& Pose : Poses) Pose.Parts.Reset();
    for (auto& Part : Pool) if (IsValid(Part)) Part->DestroyComponent();
    Pool.Reset();
}

void UProject_JCombatSurfaceSubsystem::Follow(AActor& Source, UNiagaraComponent& System, float Spacing, FLinearColor Response, float VanishSpeed, bool bDirectionalWake)
{
    if (!TravelViewed(Source) || Response.A <= .01f || GetWorld()->bIsTearingDown) return;
    EndFollow(&System);
    if (Trails.Num()>=2) return;
    Trails.Add({&System,&Source,Source.GetActorLocation(),Response,FMath::Clamp(Spacing,65.f,400.f),0.f,GetWorld()->GetTimeSeconds(),0,{},{},VanishSpeed,{},{},{},{},0.f,0.,{}});
    if (bDirectionalWake) Trails.Last().WakeOrigin=Source.GetActorLocation();
    Watch();
}

void UProject_JCombatSurfaceSubsystem::FollowDodge(USkeletalMeshComponent& Body, const UAnimMontage& Montage, float EndPosition, FLinearColor Response)
{
    auto* Source=Body.GetOwner();
    if (!Source || !TravelViewed(*Source) || EndPosition<=0.f || GetWorld()->bIsTearingDown) return;
    // Dodge cancels the attack. Drop its overlay before taking ownership.
    for (int32 I=Trails.Num()-1; I>=0; --I)
        if (Trails[I].Source.Get()==Source)
        {
            Trails[I].ClearVeil();
            Trails.RemoveAtSwap(I);
        }
    if (Trails.Num()>=2) return;
    Trails.Add({{},Source,Source->GetActorLocation(),Response,93.f,0.f,GetWorld()->GetTimeSeconds(),0,{},{},0.f,{},{},&Body,&Montage,EndPosition,0.,{}});
    Watch();
}

void UProject_JCombatSurfaceSubsystem::EndFollow(const UNiagaraComponent* System)
{
    for (int32 I=Trails.Num()-1; I>=0; --I)
    {
        if (!System || Trails[I].System.Get()!=System) continue;
        Trails[I].ClearVeil();
        Trails.RemoveAtSwap(I);
    }
}

void UProject_JCombatSurfaceSubsystem::FTravel::Reveal()
{
    if (auto* PC=Viewer.Get())
        for (const auto& Item : Concealed) PC->HiddenPrimitiveComponents.RemoveSingleSwap(Item);
    Concealed.Reset();
    Viewer.Reset();
}

void UProject_JCombatSurfaceSubsystem::FTravel::ClearVeil()
{
    Reveal();
    EchoUntil=0.;
    // Appearance, equipment and status effects retain ownership of their own materials.
    for (const auto& Surface : Surfaces)
    {
        if (auto* Part=Surface.Mesh.Get())
        {
            if (Veil.IsValid() && Part->GetOverlayMaterial()==Veil.Get()) Part->SetOverlayMaterial(nullptr);
            if (Surface.RestoreNanite) Part->SetForceDisableNanite(false);
        }
    }
    Veil.Reset();
    Surfaces.Reset();
}

void UProject_JCombatSurfaceSubsystem::Phase(FTravel& Entry, USkeletalMeshComponent* Body, float Speed)
{
    const float Weight=FMath::SmoothStep(480.f,1470.f,Speed)*Entry.Response.A;
    if (!TravelQuality.GetValueOnGameThread() || !IsValid(Body) || Weight<=.01f)
    {
        if (!Entry.Surfaces.IsEmpty()) Entry.ClearVeil();
        return;
    }
    auto* Material=Entry.Veil.Get();
    if (!Material)
    {
        if (!TravelMaterial.IsValid() || TravelMaterial->IsCompiling()) return;
        Material=UMaterialInstanceDynamic::Create(TravelMaterial.Get(),this);
        if (!Material) return;
        Entry.Veil=Material;
        Material->SetVectorParameterValue(TEXT("TravelColor"),Entry.Response);
        auto Apply=[&](USkeletalMeshComponent* Part)
        {
            if (!IsValid(Part) || !Part->IsVisible() || Part->bHiddenInGame || !Part->GetSkinnedAsset() ||
                Part->GetOverlayMaterial() || Entry.Surfaces.Num()>=12) return;
            // The skinned Nanite pass does not emit a translucent overlay.
            // Switch only participating local parts for the lifetime of this layer.
            const bool SwapSkinning=!Part->IsForceDisableNanite() && Part->HasValidNaniteData();
            if (SwapSkinning) Part->SetForceDisableNanite(true);
            Part->SetOverlayMaterial(Material);
            Entry.Surfaces.Add({Part,SwapSkinning});
        };
        Apply(Body);
        for (USceneComponent* Child : Body->GetAttachChildren())
        {
            auto* Part=Cast<USkeletalMeshComponent>(Child);
            if (Part && Part->LeaderPoseComponent.Get()==Body) Apply(Part);
        }
        if (auto* Gear=Body->GetOwner()->FindComponentByClass<UProject_JWeaponPresentationComponent>())
            if (auto* Weapon=Gear->GetSpawnedWeapon(); IsValid(Weapon) && !Weapon->IsHidden())
                for (auto* Part : TInlineComponentArray<USkeletalMeshComponent*>(Weapon)) Apply(Part);
    }
    Material->SetScalarParameterValue(TEXT("TravelWeight"),Entry.VanishSpeed>0.f ? Weight*.84f : Weight);
    if (Entry.VanishSpeed <= 0.f) return;

    // Restrict to the local camera and only while the wake is live. Keep the actual
    // components visible for pose evaluation, weapon sampling and the rest of the world.
    auto* PC=GetWorld()->GetFirstPlayerController();
    auto* Owner=Entry.Source.Get();
    const bool Hide=PC && PC->IsLocalController() && Owner && (PC->GetViewTarget()==Owner || PC->GetPawn()==Owner) &&
        Speed >= Entry.VanishSpeed*(Entry.Concealed.IsEmpty() ? 1.f : .83f) &&
        EchoQuality.GetValueOnGameThread() && Entry.EchoUntil>GetWorld()->GetTimeSeconds() && Entry.Response.A>.3f && !Entry.Surfaces.IsEmpty();
    if (!Hide || PC!=Entry.Viewer.Get()) Entry.Reveal();
    if (!Hide || !Entry.Concealed.IsEmpty()) return;
    Entry.Viewer=PC;
    auto Conceal=[&](UPrimitiveComponent* Part)
    {
        if (!IsValid(Part) || !Part->IsVisible() || Part->bHiddenInGame) return;
        TWeakObjectPtr<UPrimitiveComponent> Item(Part);
        if (!PC->HiddenPrimitiveComponents.Contains(Item))
        {
            PC->HiddenPrimitiveComponents.Add(Item);
            Entry.Concealed.Add(Item);
        }
    };
    for (const auto& Surface : Entry.Surfaces) Conceal(Surface.Mesh.Get());
    if (auto* Gear=Owner->FindComponentByClass<UProject_JWeaponPresentationComponent>())
        if (auto* Weapon=Gear->GetSpawnedWeapon(); IsValid(Weapon))
            for (auto* Part : TInlineComponentArray<UStaticMeshComponent*>(Weapon))
                if (Part->GetStaticMesh()) Conceal(Part);
}

void UProject_JCombatSurfaceSubsystem::AfterActors(UWorld* World, ELevelTick Tick, float Delta)
{
    if (World!=GetWorld() || World->bIsTearingDown) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_LocalCombatDetails);
    const double Now=World->GetTimeSeconds();
    bool Busy=false;
    for (FVolume& Slot : Volumes)
    {
        if (Slot.Until>Now) Busy=true;
        else if (Slot.Until>0.)
        {
            if (auto* Mesh=Slot.Mesh.Get()) Mesh->SetVisibility(false);
            Slot.Until=0.;
        }
    }
    for (FPose& Pose : Poses)
    {
        if (Pose.Until>Now) Busy=true;
        else if (Pose.Until>0.)
        {
            for (auto& Part : Pose.Parts) if (Part.IsValid()) Part->SetVisibility(false);
            if (auto* Weapon=Pose.RigidWeapon.Get()) Weapon->SetVisibility(false);
            Pose.Until=0.;
        }
    }
    for (int32 I=Trails.Num()-1; I>=0; --I)
    {
        FTravel& Entry=Trails[I];
        UNiagaraComponent* System=Entry.System.Get();
        AActor* Source=Entry.Source.Get();
        const bool Dodge=Entry.DodgeEnd>0.f;
        auto* Body=Dodge ? Entry.DodgeBody.Get() : (System ? Cast<USkeletalMeshComponent>(System->GetAttachParent()) : nullptr);
        auto* Anim=Dodge && Body ? Body->GetAnimInstance() : nullptr;
        const auto* Montage=Entry.DodgeMontage.Get();
        const bool Live=Dodge ? Anim && Montage && Anim->Montage_IsPlaying(Montage) &&
            Anim->Montage_GetPosition(Montage)<Entry.DodgeEnd : System && System->IsActive();
        if (!Live || !Source || !Body || Body->GetOwner()!=Source || !TravelViewed(*Source) || Now-Entry.Start>1.5)
        {
            Entry.ClearVeil();
            Trails.RemoveAtSwap(I);
            continue;
        }
        const FVector Location=Source->GetActorLocation();
        const FVector Step=Location-Entry.Previous;
        Entry.Previous=Location;
        const float Distance=Step.Size2D();
        // Drop corrections and hitch gaps. Never catch up with a burst of stale copies.
        if (Distance>620.f || FMath::Abs(Step.Z)>100. || Delta>.12f || Delta<=UE_SMALL_NUMBER)
        {
            Entry.ClearVeil();
            Entry.Distance=0.f;
            if (Entry.WakeOrigin) Entry.WakeOrigin=Location;
            continue;
        }
        const float Speed=Distance/Delta;
        Phase(Entry,Body,Speed);
        if (Entry.WakeOrigin)
        {
            const FVector From=Entry.WakeOrigin.GetValue();
            const FVector Segment=Location-From;
            const double Length=Segment.Size();
            // One ribbon section per completed stretch, only while the pose is
            // travelling. Never bridge across a correction, stop or sudden turn.
            if (Speed<1700.f || Length>960. || FMath::Abs(Segment.Z)>100. || Segment.Dot(Step)<0.)
                Entry.WakeOrigin=Location;
            else if (Length>=FMath::Clamp(Entry.Spacing*1.32f,175.f,335.f))
            {
                Entry.WakeOrigin=Location;
                const float Width=FMath::Clamp(Speed/7300.f,.62f,1.28f);
                Volume(Wake.Get(),FTransform(Segment.ToOrientationQuat(),From,FVector(Length/360.,Width,Width)),
                    Entry.Response,FLinearColor::White,.158f,true);
            }
        }
        const float MinSpeed=Dodge || Entry.Spacing<=87.f ? 480.f : 750.f;
        if (Entry.Samples>=(Entry.VanishSpeed>0.f ? 12 : 8) || Distance<1.f || Distance<Delta*MinSpeed) continue;
        Entry.Distance+=Distance;
        if (Entry.Distance<Entry.Spacing) continue;
        Entry.Distance=FMath::Fmod(Entry.Distance,Entry.Spacing);
        ++Entry.Samples;
        if (EchoQuality.GetValueOnGameThread())
            Entry.EchoUntil=FMath::Max(Entry.EchoUntil,Capture(*Source,Body,Entry.Response,Dodge || Entry.VanishSpeed>0.f,Speed));
        if (Dodge || Entry.Samples>8 || !Admit(*Source,1,Entry.Response.A)) continue;
        FHitResult Hit;
        const FVector Foot=Location-FVector(0,0,Source->GetSimpleCollisionHalfHeight());
        if (!Probe(*Source,Foot,36.,64.,Hit)) continue;
        const float Span=FMath::Clamp(Entry.Spacing*.59f,64.f,155.f);
        Project(Hit,Step,FVector(12.,54.,Span),EShape::Step,Entry.Response,.43f,0.f);
        if (Entry.Samples%2==1) Scatter(*Source,Hit,Step,65.f,Entry.Response);
    }
    if (!Busy && Trails.IsEmpty())
    {
        FWorldDelegates::OnWorldPostActorTick.Remove(PostActors);
        PostActors.Reset();
    }
}

double UProject_JCombatSurfaceSubsystem::Capture(AActor& Source, USkeletalMeshComponent* Body, FLinearColor Color, bool bRigidEcho, float Speed)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CombatPoseEcho);
    if (!EchoMaterial.IsValid() || EchoMaterial->IsCompiling() || !IsValid(Body) || !Body->GetSkinnedAsset() ||
        !Body->IsRegistered() || Body->IsRunningParallelEvaluation() || Body->IsPostEvaluatingAnimation()) return 0.;
    // Sample only finalized poses. The leader is the sole body pose owner, even for modular gear.
    FPose& Pose=Poses[0].Until<=Poses[1].Until ? Poses[0] : Poses[1];
    const double Now=GetWorld()->GetTimeSeconds();
    if (Pose.Until>Now) return 0.;
    // Maintain two spaced silhouettes even on the fastest charges. Never recycle a live pose.
    const float Life=bRigidEcho ? FMath::Clamp(640.f/Speed,.093f,.19f) : .155f;
    int32 Count=0;
    auto Snapshot=[&](USkeletalMeshComponent* Part, UPoseableMeshComponent* Leader)->UPoseableMeshComponent*
    {
        if (!IsValid(Part) || !Part->IsRegistered() || !Part->GetSkinnedAsset() ||
            (!Leader && (Part->IsRunningParallelEvaluation() || Part->IsPostEvaluatingAnimation()))) return nullptr;
        if (!Pose.Parts.IsValidIndex(Count)) Pose.Parts.AddDefaulted();
        auto* Ghost=Pose.Parts[Count].Get();
        if (!Ghost)
        {
            Ghost=NewObject<UPoseableMeshComponent>(this,NAME_None,RF_Transient);
            Configure(Ghost,TEXT("CombatPoseEcho"));
            Ghost->SetForceDisableNanite(true);
            Pool.Add(Ghost);
            Pose.Parts[Count]=Ghost;
        }
        ++Count;
        if (Ghost->GetSkinnedAsset()!=Part->GetSkinnedAsset())
        {
            Ghost->SetLeaderPoseComponent(nullptr);
            Ghost->SetSkinnedAssetAndUpdate(Part->GetSkinnedAsset());
            Ghost->SetForcedLOD(3);
            for (int32 Index=0; Index<Ghost->GetNumMaterials(); ++Index) Ghost->SetMaterial(Index,EchoMaterial.Get());
        }
        if (Ghost->LeaderPoseComponent.Get()!=Leader) Ghost->SetLeaderPoseComponent(Leader);
        SyncEchoMaterialVisibility(*Part, *Ghost);
        Ghost->SetWorldTransform(Part->GetComponentTransform());
        if (!Ghost->IsRegistered())
        {
            Ghost->RegisterComponentWithWorld(GetWorld());
            Ghost->SetComponentTickEnabled(false);
        }
        if (!Leader)
        {
            Ghost->CopyPoseFromSkeletalComponent(Part);
            Ghost->RefreshBoneTransforms();
        }
        Stamp(Ghost,Now,Life,Color,FLinearColor::White);
        if (!Part->IsVisible() || Part->bHiddenInGame) Ghost->SetVisibility(false);
        return Ghost;
    };
    auto* Root=Snapshot(Body,nullptr);
    if (!Root) return 0.;
    for (USceneComponent* Child : Body->GetAttachChildren())
    {
        auto* Part=Cast<USkeletalMeshComponent>(Child);
        if (Count>=10) break;
        if (Part && Part->LeaderPoseComponent.Get()==Body && Part->IsVisible() && !Part->bHiddenInGame)
            Snapshot(Part,Root);
    }
    if (auto* Equipment=Source.FindComponentByClass<UProject_JWeaponPresentationComponent>())
    {
        // The presentation actor may have a scene root, a blade and secondary ornaments.
        // Copy only its dominant visible skinned part. Never evaluate accessory physics here.
        if (auto* Actor=Equipment->GetSpawnedWeapon(); IsValid(Actor) && !Actor->IsHidden())
        {
            TInlineComponentArray<USkeletalMeshComponent*> Parts(Actor);
            USkeletalMeshComponent* Weapon=nullptr;
            for (auto* Part : Parts)
                if (Part->IsVisible() && !Part->bHiddenInGame && Part->GetSkinnedAsset() &&
                    (!Weapon || Weapon->Bounds.SphereRadius<Part->Bounds.SphereRadius)) Weapon=Part;
            if (Weapon) Snapshot(Weapon,nullptr);
            else if (bRigidEcho && Count<11)
            {
                UStaticMeshComponent* Blade=nullptr;
                for (auto* Part : TInlineComponentArray<UStaticMeshComponent*>(Actor))
                    if (Part->IsVisible() && !Part->bHiddenInGame && Part->GetStaticMesh() &&
                        (!Blade || Part->Bounds.SphereRadius>Blade->Bounds.SphereRadius)) Blade=Part;
                if (Blade)
                {
                    auto* Echo=Pose.RigidWeapon.Get();
                    if (!Echo)
                    {
                        Echo=NewObject<UStaticMeshComponent>(this,NAME_None,RF_Transient);
                        Configure(Echo,TEXT("CombatWeaponEcho"));
                        Echo->SetForceDisableNanite(true);
                        Pool.Add(Echo);
                        Pose.RigidWeapon=Echo;
                    }
                    if (Echo->GetStaticMesh()!=Blade->GetStaticMesh())
                    {
                        Echo->SetStaticMesh(Blade->GetStaticMesh());
                        for (int32 Index=0; Index<Echo->GetNumMaterials(); ++Index) Echo->SetMaterial(Index,EchoMaterial.Get());
                    }
                    Echo->SetWorldTransform(Blade->GetComponentTransform());
                    if (!Echo->IsRegistered()) Echo->RegisterComponentWithWorld(GetWorld());
                    Stamp(Echo,Now,Life,Color,FLinearColor::White);
                }
            }
        }
    }
    Pose.Until=Now+Life;
    return Pose.Until;
}

void UProject_JCombatSurfaceSubsystem::Volume(UStaticMesh* Asset, const FTransform& Transform, FLinearColor Color,
    FLinearColor Tint, float Duration, bool bLocal)
{
    if (!Asset || Asset->IsCompiling() || Color.A<=.01f || !EnergyQuality.GetValueOnGameThread() || GetWorld()->bIsTearingDown) return;
    if (DetailFrame!=GFrameCounter) { DetailFrame=GFrameCounter; DetailUsed=0; }
    if (DetailUsed >= (bLocal ? 6 : 2)) return;
    const int32 Limit=bLocal ? 16 : 9;
    int32 Index=0;
    while (Index<Volumes.Num() && Index<Limit && Volumes[Index].Until>0.) ++Index;
    if (Index>=Limit) return;
    ++DetailUsed;
    if (Index==Volumes.Num()) Volumes.AddDefaulted();
    auto& Slot=Volumes[Index];
    auto* Mesh=Slot.Mesh.Get();
    if (!Mesh)
    {
        Mesh=NewObject<UStaticMeshComponent>(this,NAME_None,RF_Transient);
        Configure(Mesh,TEXT("CombatVolume"));
        Pool.Add(Mesh);
        Slot.Mesh=Mesh;
    }
    if (Mesh->GetStaticMesh()!=Asset) Mesh->SetStaticMesh(Asset);
    Mesh->SetWorldTransform(Transform);
    if (!Mesh->IsRegistered()) Mesh->RegisterComponentWithWorld(GetWorld());
    const double Now=GetWorld()->GetTimeSeconds();
    Stamp(Mesh,Now,Duration,Color,Tint);
    Slot.Until=Now+Duration;
    Watch();
}

void UProject_JCombatSurfaceSubsystem::Seam(const AActor& Source, FVector From, FVector To, bool bDetonate)
{
    // A newer mark retires every patch of its predecessor even if the new
    // position is out of view, has no floor, or the frame budget is spent.
    Active.RemoveAllSwap([&](const FImpression& Item)
    {
        if (Item.MarkOwner.Get()!=&Source) return false;
        if (auto* Decal=Item.Decal.Get()) Decal->DestroyComponent();
        return true;
    });

    const FVector Path=To-From;
    const double Length=Path.Size2D();
    if (Length<1. || !NearViewer(Source,From,&To)) return;
    const bool Local=Viewed(Source);
    const FLinearColor Color(.64f,.086f,1.72f,Local ? 1.f : .48f);
    const int32 Count=FMath::Clamp(FMath::CeilToInt(Length/455.),1,Local ? 5 : 2);
    if (!Admit(Source,Count,Color.A,true)) return;
    const double Span=FMath::Min(331.,Length*.62/Count);
    const bool Detail=bDetonate && EnergyQuality.GetValueOnGameThread();
    FHitResult Nearest;
    double Best=TNumericLimits<double>::Max();
    for (int32 I=0; I<Count; ++I)
    {
        const FVector Point=From+Path*((I+.5)/Count);
        FHitResult Hit;
        if (!Probe(Source,Point,5.,155.,Hit)) continue;
        // Shallow projection prevents bleeding onto lower floors. Missing
        // stations stay empty. Never substitute the caster's current ground.
        Project(Hit,Path,FVector(13.,bDetonate ? 162. : 118.,Span),bDetonate ? EShape::Rupture : EShape::Mark,
            Color,bDetonate ? .54f : 3.5f,0.f,0.f,bDetonate ? nullptr : &Source);
        const double Dist=FVector::DistSquared(Source.GetActorLocation(),Hit.ImpactPoint);
        if (Detail && Dist<Best) { Best=Dist; Nearest=Hit; }
    }
    if (!Nearest.bBlockingHit) return;
    Scatter(Source,Nearest,Path,105.f,Color);
    // One short-lived, pooled emitter system on the viewed player's
    // nearest supported patch. Remote cuts use the existing fragment pool.
    if (Local && SeamBurst.IsValid())
    {
        const FVector Normal=Nearest.ImpactNormal;
        UNiagaraFunctionLibrary::SpawnSystemAtLocation(GetWorld(),SeamBurst.Get(),
            Nearest.ImpactPoint+Normal*6.,FRotationMatrix::MakeFromZX(Normal,Path).Rotator(),
            FVector::OneVector,true,true,ENCPoolMethod::AutoRelease,true);
    }
}

void UProject_JCombatSurfaceSubsystem::Release(const AActor& Source, const FVector& Point, float Radius, FLinearColor Response, const FVector* GroundNormal, bool bSurfaceOnly)
{
    if (Radius<=0.f || Response.A<=.01f || (!bSurfaceOnly && !Energy.IsValid()) || !EnergyQuality.GetValueOnGameThread() ||
        !NearViewer(Source,Point)) return;
    const bool Local=Viewed(Source);
    if (DetailFrame==GFrameCounter && DetailUsed>=(Local ? 6 : 2)) return;
    FVector Base=Point;
    // Ranged strikes already resolved their surface. Never probe the caster or
    // select a different layer of a bridge when reusing the same contact.
    FVector Normal=GroundNormal ? *GroundNormal : FVector::UpVector;
    const FVector Axis=Source.GetActorForwardVector();
    FHitResult Hit;
    const bool Contact=!GroundNormal && Probe(Source,Point,10.,136.,Hit);
    if (Contact)
    {
        Base=Hit.ImpactPoint;
        Normal=Hit.ImpactNormal;
    }
    const double Scale=FMath::Clamp(Radius/200.f,.25f,2.f);
    if (!bSurfaceOnly)
    {
        Volume(Energy.Get(),FTransform(FRotationMatrix::MakeFromZX(Normal,Axis).ToQuat(),Base,
            FVector(Scale,Scale,FMath::Sqrt(Scale))),Response,FLinearColor::White,.46f,Local);
    }
    if (Contact && Admit(Source,1,Response.A))
    {
        Project(Hit,Axis,FVector(18.,Radius*.78f,Radius*.78f),EShape::Burst,Response,.54f,.16f);
        Scatter(Source,Hit,Axis,Radius*.63f,Response);
    }
}

void UProject_JCombatSurfaceSubsystem::Scatter(const AActor& Source,const FHitResult& Hit,FVector Axis,float Size,FLinearColor Response)
{
    if (!NearViewer(Source,Hit.ImpactPoint) || !Fragments.IsValid()) return;
    FLinearColor Tint=Pigment(Hit);
    const float Scale=FMath::Clamp(Size/115.f,.42f,1.55f);
    // Hard surfaces throw sharper, higher flakes. Loose surfaces spread a low fan.
    const auto* Physical=Hit.PhysMaterial.Get();
    const FName Name=Physical ? Physical->GetFName() : NAME_None;
    const float* Value=SurfaceHardness.Find(Name);
    if (!Value) Value=SurfaceHardness.Find(SurfaceKey(Hit));
    const float Hardness=Value ? FMath::Clamp(*Value,0.f,1.f) : .45f;
    Tint.A=Hardness;
    Volume(Fragments.Get(),FTransform(FRotationMatrix::MakeFromZX(Hit.ImpactNormal,Axis).ToQuat(),Hit.ImpactPoint,
        FVector(Scale,Scale,Scale*(.55f+Hardness*.95f))),Response,Tint,.39f,Viewed(Source));
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJPoseEchoVisibilityTest, "ProjectJ.Combat.PoseEcho.MaterialVisibility",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJPoseEchoVisibilityTest::RunTest(const FString&)
{
    // No render resources, live world or project assets are needed for the per-LOD contract.
    auto MakeSkin = [](int32 Slots)
    {
        auto* Skin = NewObject<USkeletalMesh>();
        Skin->GetMaterials().SetNum(Slots);
        Skin->AddLODInfo();
        Skin->AddLODInfo();
        return Skin;
    };
    auto* Skin = MakeSkin(3);
    auto* Body = NewObject<USkeletalMeshComponent>();
    auto* Next = NewObject<USkeletalMeshComponent>();
    auto* Echo = NewObject<UPoseableMeshComponent>();
    Body->SetSkinnedAssetAndUpdate(Skin);
    Next->SetSkinnedAssetAndUpdate(Skin);
    Echo->SetSkinnedAssetAndUpdate(Skin);
    Body->ShowMaterialSection(1, INDEX_NONE, false, 0);
    Body->ShowMaterialSection(2, INDEX_NONE, false, 1);
    TestTrue(TEXT("Initial coverage is copied"), SyncEchoMaterialVisibility(*Body, *Echo));
    TestTrue(TEXT("LOD coverage stays independent"), !Echo->IsMaterialSectionShown(1, 0) &&
        Echo->IsMaterialSectionShown(1, 1) && Echo->IsMaterialSectionShown(2, 0) && !Echo->IsMaterialSectionShown(2, 1));
    TestFalse(TEXT("An identical capture needs no render update"), SyncEchoMaterialVisibility(*Body, *Echo));
    Body->ShowMaterialSection(2, INDEX_NONE, true, 1);
    TestFalse(TEXT("An existing echo remains frozen until reuse"), Echo->IsMaterialSectionShown(2, 1));
    SyncEchoMaterialVisibility(*Body, *Echo);
    TestTrue(TEXT("Same-mesh unequip restores only the released slot"),
        Echo->IsMaterialSectionShown(2, 1) && !Echo->IsMaterialSectionShown(1, 0));
    SyncEchoMaterialVisibility(*Next, *Echo);
    TestTrue(TEXT("A wearer with no masks clears prior coverage"), Echo->IsMaterialSectionShown(1, 0));

    // Same LOD count, different asset and material table. InitLODInfos alone
    // retains the previous arrays in this case.
    SyncEchoMaterialVisibility(*Body, *Echo);
    auto* Gear = MakeSkin(2);
    Next->SetSkinnedAssetAndUpdate(Gear);
    Echo->SetSkinnedAssetAndUpdate(Gear);
    Next->ShowMaterialSection(0, INDEX_NONE, false, 1);
    SyncEchoMaterialVisibility(*Next, *Echo);
    TestTrue(TEXT("A recycled modular part takes its own slots"),
        Echo->IsMaterialSectionShown(1, 0) && !Echo->IsMaterialSectionShown(0, 1) && Echo->IsMaterialSectionShown(1, 1));
    return !HasAnyErrors();
}
#endif
