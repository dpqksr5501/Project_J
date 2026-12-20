#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Combat/Project_JGroundStrikeTypes.h"
#include "GameplayTagContainer.h"
#include "Project_JCombatPresentationSet.generated.h"

class UNiagaraSystem;
class UStaticMesh;
class USoundBase;

/** Attachment target for a cosmetic combat cue. Gameplay authority never reads this. */
UENUM(BlueprintType)
enum class EProject_JCombatVFXAttachmentTarget : uint8
{
	Weapon,
	CharacterMesh,
	World
};

/** Timing producer owns importance. Profiles only select optional cosmetic payloads. */
UENUM(BlueprintType)
enum class EProject_JCombatCuePurpose : uint8
{
    Cosmetic,
    /** Baseline attention on every relevant rendered client until the exact warning lease ends. */
    GameplayWarning
};

/** One authored effect at an animation-facing presentation cue. */
USTRUCT(BlueprintType)
struct PROJECT_JCHARACTER_API FProject_JCombatVFXCueDefinition
{
	GENERATED_BODY()

	/** Semantic timing name, for example PresentationCue.Combat.Trail. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX")
	FGameplayTag CueTag;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX")
	// Keep the stable serialized field name; only the client loads the payload.
	TSoftObjectPtr<UNiagaraSystem> NiagaraSystem;

	/** Alternative one-shot payload. Custom primitive data: start, duration, opacity. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX|World Burst")
	TSoftObjectPtr<UStaticMesh> WorldBurstMesh;

	static constexpr float MaxBurstSeconds = 1.25f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX|World Burst", meta=(ClampMin="0.05", ClampMax="1.25"))
	float BurstSeconds = .32f;

	/** Positive for a blade arc. RelativeTransform locates its grip pivot in pose-source
	 * space. The drawn base/tip socket distance adjusts for cosmetic weapon variants. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX|World Burst", meta=(ClampMin="0"))
	float SampledBladeLengthCm = 0.f;

	FSoftObjectPath PayloadPath() const
	{
		return NiagaraSystem.IsNull() ? WorldBurstMesh.ToSoftObjectPath() : NiagaraSystem.ToSoftObjectPath();
	}

	FSoftObjectPath SoundPath() const
	{
		return Sound.ToSoftObjectPath();
	}

	bool HasVisualPayload() const
	{
		return !NiagaraSystem.IsNull() || !WorldBurstMesh.IsNull();
	}

	bool HasAudioPayload() const
	{
		return !Sound.IsNull();
	}

	bool HasAnyPayload() const
	{
		return HasVisualPayload() || HasAudioPayload();
	}

	/** Optional client-only skill sound played through the 48-voice audio budget (never loaded on dedicated server). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Audio")
	TSoftObjectPtr<USoundBase> Sound;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "4.0"))
	float SoundVolumeMultiplier = 1.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Audio", meta = (ClampMin = "0.25", ClampMax = "4.0"))
	float SoundPitchMultiplier = 1.0f;

	/** Optional +/- random pitch jitter per play so rapid combos sound organic. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Audio", meta = (ClampMin = "0.0", ClampMax = "0.5"))
	float SoundPitchVariance = 0.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX")
	EProject_JCombatVFXAttachmentTarget AttachmentTarget = EProject_JCombatVFXAttachmentTarget::Weapon;

	/** Weapon sockets such as the existing Base/Tip sockets are authored on the weapon mesh. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX")
	FName AttachSocketName = NAME_None;

	/** On a tip-attached ribbon, this base socket supplies the blade axis for the attack's extra reach. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="VFX")
	FName BladeBaseSocket = NAME_None;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX")
	FTransform RelativeTransform = FTransform::Identity;

	/** One-shot world cue relative to the gameplay contact frame. */
	UPROPERTY(EditDefaultsOnly, Category="Presentation")
	bool bUseContactFrame = false;

	/** World one-shots can project to walkable ground within this range from the attacker. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX|Placement")
	EProject_JCombatGroundPlacement GroundPlacement = EProject_JCombatGroundPlacement::None;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX|Placement", meta=(ClampMin="0", ClampMax="800"))
	float GroundRangeCm = 0.f;

	/** Travel beyond the first ground contact for a terrain-deformed line. Zero is a point burst. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="VFX|Placement", meta=(ClampMin="0", ClampMax="480"))
	float GroundPathLengthCm = 0.f;

	/** Linear reflected light and optional surface response opacity. Alpha zero opts out. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="VFX|Appearance")
	FLinearColor SurfaceRadiance = FLinearColor(.51f,.07f,1.f,1.f);

	/** Optional visual spacing on a character travel loop. Does not drive movement or contact. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="VFX|Appearance", meta=(ClampMin="0", ClampMax="400"))
	float EchoSpacingCm = 0.f;

	/** Opt in to a camera-only high speed disappearance with rigid weapon echoes. Zero keeps the regular overlay. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="VFX|Appearance", meta=(ClampMin="0"))
	float VanishSpeedCmPerSec = 0.f;

	/** Add a short, local plume over distance actually crossed by this character. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="VFX|Appearance")
	bool bDirectionalWake = false;

	/** Cosmetic 3D release envelope, anchored to the resolved one-shot position. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="VFX|Appearance", meta=(ClampMin="0", ClampMax="400"))
	float EnergyRadiusCm = 0.f;

	/** Use the surface response without the shared energy mesh when the skill
	 * owns its volume. Requires a non-grounded world burst with a probe radius. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="VFX|Appearance", meta=(EditCondition="EnergyRadiusCm > 0"))
	bool bSurfaceOnlyRelease = false;

	/** Niagara user parameters applied before activation. Effects can share a system across attack families. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="VFX|Appearance")
	TMap<FName, FLinearColor> ColorOverrides;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="VFX|Appearance")
	TMap<FName, float> FloatOverrides;

	/**
	 * Keeps this spawned Niagara component alive until the matching notify state ends
	 * (or until the attack is cancelled). The Niagara system itself must be authored
	 * to loop; this flag owns component lifetime, not Niagara's internal loop mode.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX|Lifetime", meta = (DisplayName = "Keep Alive Until Notify End"))
	bool bLooping = false;

	/** Remote cosmetics share the world's spawn-attempt budget. Disable only for authored exact-timing cues.
	 * Locally controlled/viewed owners remain immediate; one-shots denied at their instant are never replayed late. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX|Budget")
	bool bUseRemoteSpawnBudget = true;

	/**
	 * Removes any surviving particles at notify end instead of allowing their Niagara
	 * lifetime/fade to finish. Use for trails that must end exactly with the swing.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX|Lifetime", meta = (EditCondition = "bLooping", DisplayName = "Destroy Immediately On Notify End"))
	bool bDestroyImmediatelyOnStop = false;

	/** Finite weapon ribbons only. Stop sampling and finish existing points in world space. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX|Lifetime", meta = (EditCondition = "bLooping && !bDestroyImmediatelyOnStop"))
	bool bFinishTrailInPlace = false;
};

/** All cosmetic cues for one reusable AttackTag. */
UCLASS(BlueprintType, Const)
class PROJECT_JCHARACTER_API UProject_JAttackPresentationProfile : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "VFX")
	TArray<FProject_JCombatVFXCueDefinition> Cues;

	const FProject_JCombatVFXCueDefinition* FindCue(FGameplayTag CueTag) const;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};

/** Maps stable gameplay attack identity to client-only presentation data. */
USTRUCT(BlueprintType)
struct PROJECT_JCHARACTER_API FProject_JCombatAttackPresentationEntry
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Presentation")
	FGameplayTag AttackTag;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Presentation")
	TObjectPtr<UProject_JAttackPresentationProfile> Profile = nullptr;
};

/**
 * Base style, advancement, and weapon-skin sets share this type. Later sets
 * override only the cues they explicitly provide; no attack gameplay data is copied.
 */
UCLASS(BlueprintType, Const)
class PROJECT_JCHARACTER_API UProject_JCombatPresentationSet : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Presentation")
	TArray<FProject_JCombatAttackPresentationEntry> AttackPresentations;

	/** Large local move lists can warm the selected attack during its windup, within the existing lease cap. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Presentation")
	bool bPrefetchSelectedAttack = false;

	const UProject_JAttackPresentationProfile* FindProfile(FGameplayTag AttackTag) const;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif
	virtual void PostLoad() override;

private:
	void RebuildProfileIndex() const;
	mutable TMap<FGameplayTag, int32> ProfileIndexByTag;
	mutable int32 CachedEntryCount = INDEX_NONE;
};
