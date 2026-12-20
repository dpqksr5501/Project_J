#pragma once
#include "GameplayTagContainer.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Project_JAssetMigrationLibrary.generated.h"
class USkeletalMesh;
class USkeletalMeshComponent;
class USkeleton;
class UAnimBlueprint;
class UAnimMontage;
class UDataAsset;
class UAnimSequence;
class UBlendSpace;
class UIKRetargeter;
class APlayerController;
class UInputAction;
class UProject_JAttackDefinition;
class UPhysicsAsset;
class UNiagaraSystem;
class UStaticMesh;

/** Bounded authoring operations used by reviewed asset migrations. */
UCLASS()
class PROJECT_JCHARACTEREDITOR_API UProject_JAssetMigrationLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    /** Offline body preparation. No runtime retarget, extra pose owner or save. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring")
    static bool PrepareCalistaBody(USkeletalMesh* Mesh, USkeletalMesh* Foundation, UAnimBlueprint* PostProcess,
        UPhysicsAsset* Hair, UPhysicsAsset* Mantle);

    /** Offline surface correspondence. Read source faces in their exact MeshDescription order. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring")
    static bool ReadOutfitSurface(USkeletalMesh* Mesh, TArray<FVector>& Positions,
        TArray<int32>& Triangles, TArray<FName>& MaterialSlots);

    /** Partition an existing skinned outfit and append only its missing foundation surfaces.
     * Face arrays use indexes into SlotNames. INDEX_NONE removes a face. Never saves assets. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring")
    static bool BuildOutfitSections(USkeletalMesh* Mesh, USkeletalMesh* Foundation,
        const TArray<FName>& SlotNames, const TArray<int32>& OutfitFaces, const TArray<int32>& FoundationFaces);

    /** Replace authored local transforms without changing sequence time, notifies or external references.
     * Keys are bone-major, then frame-major (tx,ty,tz,qx,qy,qz,qw). Scale is identity. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring")
    static bool ReplaceMotionTracks(UAnimSequence* Sequence, USkeletalMesh* Preview, const TArray<FName>& Bones,
        const TArray<float>& Keys);

    /** Rebind all segments of a single-clip montage copy and its attack-owned contacts. Never saves. */
    UFUNCTION(BlueprintCallable, Category="Project J|Combat")
    static bool RebindAttackVariant(UProject_JAttackDefinition* Attack, UAnimMontage* Montage, UAnimSequence* Clip);

    /** Rebuild a single-slot variant from a window of an authored motion. Clears inherited events. */
    UFUNCTION(BlueprintCallable, Category="Project J|Combat")
    static bool BuildAttackWindow(UAnimMontage* Montage, UAnimSequence* Clip, float Start, float End, float Blend);

    /** Check a freshly loaded definition using the native authoring contract. */
    UFUNCTION(BlueprintCallable, Category="Project J|Combat")
    static bool ValidateCombatAsset(UDataAsset* Asset);
    /** Bake the lower edge of each third of an imported blade accent as cooked mesh sockets. */
    UFUNCTION(BlueprintCallable, Category="Project J|Combat")
    static bool BakeBladeFloorSockets(UStaticMesh* Mesh);

    /** Configure a project-owned, duplicated Niagara system to keep spawned particles in attachment space. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Niagara")
    static bool ConfigureLocalSpaceNiagara(UNiagaraSystem* System);

    /** Retire body setups with no collision shapes and repair their asset indices. Never saves. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Physics")
    static int32 RemoveEmptyPhysicsAssetBodies(UPhysicsAsset* Asset);

    /** Layer Winger motion over the body input pose. Optionally use phase-matched run and sprint samples. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Animation")
    static bool InstallWingerWingMotions(UAnimBlueprint* Blueprint, USkeletalMesh* Target, const TArray<UAnimSequence*>& Motions,
        UBlendSpace* RunBlend = nullptr, UAnimSequence* Sprint = nullptr);

    /** Add bounded secondary motion to the existing weighted Winger cloth chains. Never saves. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Animation")
    static bool InstallWingerClothMotion(UAnimBlueprint* Blueprint, USkeletalMesh* Target);

    /** Connect Winger's partial torso inheritance to the existing wing pose. Never saves. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Animation")
    static bool InstallWingerWingInheritance(UAnimBlueprint* Blueprint, USkeletalMesh* Target);

    /** Reskin the far LOD's wing branch to the first authored idle pose and remove its bones from that LOD. Never saves. */
    UFUNCTION(BlueprintCallable, Category="Project J|Asset Migration")
    static FString BakeWingerFarWings(USkeletalMesh* Mesh, UAnimSequence* Idle);

    /** Count bind transforms that differ between the Winger mesh and its separate Skeleton asset. */
    UFUNCTION(BlueprintCallable, Category="Project J|Asset Migration")
    static int32 CountWingerBindDifferences(USkeletalMesh* Mesh);

    /** Copy only the validated local bind transforms into Winger's own Skeleton. Never saves. */
    UFUNCTION(BlueprintCallable, Category="Project J|Asset Migration")
    static bool UpdateWingerSkeletonBind(USkeletalMesh* Mesh);

    /** Align offline UE5 IK markers to their baked FK limbs, preserving the root and weapon tracks. Never saves. */
    UFUNCTION(BlueprintCallable, Category="Project J|Asset Migration")
    static bool RepairOfflineLimbMarkers(UAnimSequence* Sequence, USkeletalMesh* Mesh);

    /** Inject an Enhanced Input action into the local controller during an editor play test. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Testing")
    static bool InjectPIEInput(APlayerController* Controller, const UInputAction* Action, FVector Value);

    /** Read-only preview mount for a standalone skeletal weapon mesh. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Combat")
    static bool ResolveSkeletalWeaponGripPreview(USkeletalMeshComponent* Body, USkeletalMesh* Weapon,
        FName GripSocket, FTransform& OutWorldMount);

    /** Bake one forward, non-looping native melee window from RAW sequence poses.
     * Mesh-component gameplay geometry; excludes blended poses, IK and cloth.
     * Dry-run never edits. Execute replaces only the selected attack's path;
     * save writes only its package. Unsupported sources fail without fallback.
     */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Combat")
    static FString BakeCanonicalMeleeTrajectory(UProject_JAttackDefinition* Attack, USkeletalMesh* SourceMesh, bool bExecute=false, bool bSave=false);

    /** Place an unfiltered, server-authoritative warning ahead of a montage hit. Never saves. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Animation")
    static bool AddMontageGameplayWarning(UAnimMontage* Montage, FGameplayTag CueTag, float Start, float End);

    /** Selected non-MM Unarmed template recipe. Dry-run is read-only; execute/save
     * are explicit. Saves only a new target package and never binds an NPC asset.
     * Returns bounded JSON result/threshold/validation evidence, including failures.
     */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Migration")
    static FString CreateNPCMoverUnarmed(UAnimBlueprint* Template, const FString& DestinationPackage, bool bExecute=false, bool bSave=false);

    /** Populate a fresh hunt graph with looping idle/walk and a combat montage slot. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Animation")
    static bool BuildHuntLocomotion(UAnimBlueprint* Blueprint, UAnimSequence* Idle, UAnimSequence* Walk,
        bool bMountainDragonIK = false, UAnimSequence* Run = nullptr);

    /** Build a box brush and navigation for an authored bounds actor in an editor level. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Navigation")
    static bool BuildHuntNavigation(class ANavMeshBoundsVolume* Bounds, FVector Size);
    /** Initialize a persistent skeleton for identical imported reference rigs; refuse unrelated assignments. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Migration")
    static USkeleton* CreateSharedSkeleton(const TArray<USkeletalMesh*>& Meshes, const FString& PackageName);

    UFUNCTION(BlueprintPure, Category="Project J|Authoring|Migration")
    static FString InspectReferenceSkeleton(USkeletalMesh* Mesh);

    /** Mesh-only socket; shared skeleton users are unaffected. Refuse conflicting sockets. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Migration")
    static bool AddMeshSocket(USkeletalMesh* Mesh, FName Name, FName Bone, FTransform Relative);

    /** Rebuild the runtime interpolation data after a scripted sample edit. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Animation")
    static bool RebuildBlendSpaceInterpolation(UBlendSpace* BlendSpace);

    /** Match the default compression sample rate to the authored sequence rate. Refuses conflicting platform overrides and never saves. */
    UFUNCTION(BlueprintCallable, Category="Project J|Authoring|Animation")
    static bool MatchAnimationPlaybackToAuthoredRate(UAnimSequence* Sequence);
};
