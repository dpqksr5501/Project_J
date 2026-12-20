#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Project_JAvatarAppearanceComponent.generated.h"

class UProject_JModularMeshComponent;
class UProject_JVisualAssetSubsystem;
class USkeletalMesh;
class USkeletalMeshComponent;
class UMaterialInstanceDynamic;

USTRUCT(BlueprintType)
struct FProject_JAppearanceSelection
{
	GENERATED_BODY()
	/** IDs in the avatar's authored catalogue only. One style per group. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FName> Styles;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) TMap<FName, FColor> Colors;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) TMap<FName, uint8> Shapes;
};

USTRUCT(BlueprintType)
struct FProject_JAppearancePart
{
	GENERATED_BODY()
	/** Stable component tag or authored SCS variable name. Never a path supplied by a client. */
	UPROPERTY(EditAnywhere) FName Part;
	UPROPERTY(EditAnywhere) TSoftObjectPtr<USkeletalMesh> Mesh;
};

USTRUCT(BlueprintType)
struct FProject_JAppearanceStyle
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) FName Group;
	/** One soft-loaded batch, e.g. both body and fitted sleeve. */
	UPROPERTY(EditAnywhere) TArray<FProject_JAppearancePart> Parts;
	UPROPERTY(EditAnywhere) TArray<FName> CoveredRegions;
};

USTRUCT(BlueprintType)
struct FProject_JAppearanceRegion
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) FName Part;
	/** Empty for a whole modular follower. Use an explicit slot on the pose owner. */
	UPROPERTY(EditAnywhere) FName MaterialSlot;
	/** A fitted garment section is visible only while its item is presented. */
	UPROPERTY(EditAnywhere) FName RequiredEquipment;
	/** A seam stays covered by skin until all adjacent coverage regions are occupied. */
	UPROPERTY(EditAnywhere) TArray<FName> HideWhenAllCovered;
};

USTRUCT(BlueprintType)
struct FProject_JAppearanceTint
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) FName Part;
	UPROPERTY(EditAnywhere) FName MaterialSlot;
	/** Shader owns the mask (e.g. iris only, never the entire eye). */
	UPROPERTY(EditAnywhere) FName VectorParameter;
};

USTRUCT(BlueprintType)
struct FProject_JAppearanceShape
{
	GENERATED_BODY()
	/** Body and clothing use the same named deformation within this rig family. */
	UPROPERTY(EditAnywhere) FName Morph;
	UPROPERTY(EditAnywhere) float Minimum = 0.f;
	UPROPERTY(EditAnywhere) float Maximum = 1.f;
};

USTRUCT()
struct FProject_JAppearanceColorEntry
{
	GENERATED_BODY()
	UPROPERTY() FName Key;
	UPROPERTY() FColor Color = FColor::White;
};
USTRUCT()
struct FProject_JAppearanceShapeEntry
{
	GENERATED_BODY()
	UPROPERTY() FName Key;
	UPROPERTY() uint8 Value = 0;
};

/** Bounded public snapshot. No object references, file paths or client RPC. */
USTRUCT()
struct FProject_JAppearanceSnapshot
{
	GENERATED_BODY()
	UPROPERTY() TArray<FName> Styles;
	UPROPERTY() TArray<FProject_JAppearanceColorEntry> Colors;
	UPROPERTY() TArray<FProject_JAppearanceShapeEntry> Shapes;
};

USTRUCT()
struct FProject_JAppearanceMeshOverride
{
	GENERATED_BODY()
	UPROPERTY() TWeakObjectPtr<UProject_JModularMeshComponent> Component;
	UPROPERTY() TObjectPtr<USkeletalMesh> Original;
	UPROPERTY() TObjectPtr<USkeletalMesh> Installed;
};

USTRUCT()
struct FProject_JAppearanceMaterialOverride
{
	GENERATED_BODY()
	UPROPERTY() TWeakObjectPtr<USkeletalMeshComponent> Component;
	UPROPERTY() TWeakObjectPtr<USkeletalMesh> Mesh;
	UPROPERTY() TObjectPtr<class UMaterialInterface> Previous;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> Installed;
	int32 Slot = INDEX_NONE;
};

/** Optional on the authored avatar. No tick or loading on a dedicated server.
 * Presentation only. An authoritative caller retains ownership of unlocks and persistence. */
UCLASS(ClassGroup=(Character), meta=(BlueprintSpawnableComponent))
class PROJECT_JCHARACTER_API UProject_JAvatarAppearanceComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UProject_JAvatarAppearanceComponent();
	UPROPERTY(EditDefaultsOnly, Category="Appearance") TMap<FName, FProject_JAppearanceStyle> Styles;
	UPROPERTY(EditDefaultsOnly, Category="Appearance") TMap<FName, FProject_JAppearanceRegion> Regions;
	UPROPERTY(EditDefaultsOnly, Category="Appearance") TMap<FName, FProject_JAppearanceTint> Tints;
	UPROPERTY(EditDefaultsOnly, Category="Appearance") TMap<FName, FProject_JAppearanceShape> Shapes;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Appearance")
	bool SetAppearance(const FProject_JAppearanceSelection& Selection);
	UFUNCTION(BlueprintPure, Category="Appearance")
	FProject_JAppearanceSelection GetAppearance() const;
	UFUNCTION(BlueprintCallable, Category="Appearance")
	void RefreshAppearance();
	void RefreshEquipment();
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FProjectJAppearanceContract;
	UPROPERTY(ReplicatedUsing=RefreshAppearance) FProject_JAppearanceSnapshot Requested;
	FProject_JAppearanceSnapshot Applied;
	UPROPERTY(Transient) TArray<FProject_JAppearanceMeshOverride> InstalledParts;
	UPROPERTY(Transient) TArray<FProject_JAppearanceMaterialOverride> Materials;
	struct FHidden
	{
		TWeakObjectPtr<USkeletalMeshComponent> Part;
		TWeakObjectPtr<USkeletalMesh> Mesh;
		int32 Slot, LOD;
		bool operator==(const FHidden&) const = default;
	};
	struct FMorph
	{
		TWeakObjectPtr<USkeletalMeshComponent> Part;
		TWeakObjectPtr<USkeletalMesh> Mesh;
		FName Key;
		float Before, After;
	};
	TArray<FHidden> Hidden;
	TArray<FMorph> Morphs;
	TArray<uint64> Tokens;
	TWeakObjectPtr<UProject_JVisualAssetSubsystem> Service;
	uint64 Generation = 0;
	int32 Waiting = 0;
	bool bActive = false;
	bool bUpdating = false;
	bool bRefreshPending = false;
	bool Validate(const FProject_JAppearanceSnapshot& Snapshot) const;
	void Cancel();
	void Stop();
	void RestoreDetails(bool bRestoreCoverage = true);
	void ApplyCoverage(const TSet<FName>& Covered);
	void RestoreParts();
	void Commit(uint64 Revision);
	USkeletalMeshComponent* ResolvePart(FName Key) const;
};
