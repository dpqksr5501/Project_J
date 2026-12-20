#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectKey.h"
#include "Combat/Project_JCombatCommandSet.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "Project_JSkillInputExecutionComponent.generated.h"

class AProject_JPlayerCharacter;
class UProject_JAbilitySystemComponent;

/**
 * Executes resolved skill InputTags against GAS.
 *
 * SkillInputRouter owns raw input and chord resolution; this component owns the
 * gameplay side of press/release handling.
 */
UCLASS(ClassGroup=(Input), meta=(BlueprintSpawnableComponent))
class PROJECT_JCHARACTER_API UProject_JSkillInputExecutionComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UProject_JSkillInputExecutionComponent();

	void Initialize(AProject_JPlayerCharacter* InPlayerCharacter);
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

	UFUNCTION(BlueprintCallable, Category = "Combat|Input")
	void HandleInputTagPressed(FGameplayTag InputTag);

	UFUNCTION(BlueprintCallable, Category = "Combat|Input")
	void HandleInputTagReleased(FGameplayTag InputTag);
	/** Each local UI/device source releases only its own captured press. */
	void HandleInputTagPressedFromSource(FGameplayTag InputTag, const UObject* Source, uint64 Receipt);
	void HandleInputTagReleasedFromSource(FGameplayTag InputTag, const UObject* Source, uint64 Receipt);

	/** Replays raw ASC intent. A nonempty source requires an exact in-flight reservation context. */
	void ReceiveAuthorityCombatInput(FGameplayTag InputTag, double ClientTimestamp, uint32 InputSequence,
		FGameplayTag SourceNode = {}, int16 ActivationKey = 0);

	/** Clears command history after weapon/state changes that invalidate a sequence. */
	UFUNCTION(BlueprintCallable, Category = "Combat|Input")
	void ClearCommandInputHistory();

private:
	friend class FProjectJCommandReleaseTest;
	void RefreshInputAbilitySystem();
	void ReleaseAllDispatchedInputs();
	void RetireInput();
	bool bEnding = false;
	uint64 BindingRevision = 0;
	TWeakObjectPtr<UProject_JAbilitySystemComponent> InputAbilitySystem;
	struct FInputSourceKey
	{
		FGameplayTag RawTag;
		FObjectKey Source;
		uint64 Receipt = 0;
		bool operator==(const FInputSourceKey& Other) const { return RawTag == Other.RawTag && Source == Other.Source && Receipt == Other.Receipt; }
		friend uint32 GetTypeHash(const FInputSourceKey& Key)
		{ return HashCombineFast(HashCombineFast(GetTypeHash(Key.RawTag), GetTypeHash(Key.Source)), GetTypeHash(Key.Receipt)); }
	};
	// Aliases are captured per source, including independent sources of the same raw tag.
	TMap<FInputSourceKey, FGameplayTagContainer> ActiveDispatchTags;
	bool IsDispatchTagHeld(FGameplayTag Tag) const;
	void ReleaseInputTagSource(FGameplayTag InputTag, const UObject* Source, uint64 Receipt, bool bLegacyFallback);
	FGameplayTag ResolveDispatchInputTag(FGameplayTag RawInputTag, double TimestampSeconds, bool& bOutConsumeRawInput);
	void DispatchInputTag(FGameplayTag InputTag, bool bAllowAbilityActivation = true);
	/**
	 * Combo follow-up inputs must be delivered to the active melee ability as
	 * Gameplay Events only. Re-running generic ability activation here could
	 * activate a second spec sharing the input tag and restart the combo at L1.
	 */
	bool ShouldRouteInputToActiveComboOnly(FGameplayTag InputTag) const;
	double GetSynchronizedInputTimestamp() const;
	void RecordRawInput(FGameplayTag RawInputTag, double TimestampSeconds, const UProject_JCombatCommandSet* CommandSet);
	FGameplayTagContainer GetOwnerGameplayTags() const;

	UPROPERTY(Transient)
	TObjectPtr<AProject_JPlayerCharacter> BoundPlayerCharacter = nullptr;

	TArray<FProject_JCombatCommandInputEntry> CommandInputHistory;
	double LastInputTimestampSeconds = -1.0;
	TWeakObjectPtr<const UProject_JCombatCommandSet> LastCommandSet;

	/** Hard cap protects the server against an unexpectedly large authored command sequence. */
	UPROPERTY(EditDefaultsOnly, Category = "Combat|Input", meta = (ClampMin = "1", ClampMax = "16"))
	int32 MaximumCommandHistoryEntries = 8;
	struct FInputCopy
	{
		FGameplayTag Raw, SourceNode, Target;
		double Timestamp;
		uint32 Sequence;
		int16 ActivationKey;
	};
	void SendInputCopy(FInputCopy Copy);
	void ClearPendingInputCopy();
	FDelegateHandle PendingInputCopy;
	uint32 LocalInputSequence = 0;
	uint32 LastServerInputSequence = 0;
	double ServerRateWindowStart = 0.0;
	int32 ServerInputsInRateWindow = 0;

	UPROPERTY(EditDefaultsOnly, Category = "Combat|Input|Security", meta = (ClampMin = "1", ClampMax = "120"))
	int32 MaxServerInputsPerSecond = 30;

	UPROPERTY(EditDefaultsOnly, Category = "Combat|Input|Security", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float MaxAcceptedInputAge = 0.75f;

};
