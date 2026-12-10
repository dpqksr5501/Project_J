#pragma once

#include "Engine/DataAsset.h"
#include "Project_JDodgePresentationProfile.generated.h"

class UMaterialInterface;
class UNiagaraSystem;
class UStaticMesh;

/** Optional cosmetic stages driven by the observed movement of a dodge. */
UCLASS(BlueprintType, Const)
class PROJECT_JCHARACTER_API UProject_JDodgePresentationProfile : public UDataAsset
{
	GENERATED_BODY()

public:
	bool HasPresentation() const
	{
		return LaunchPressure || LaunchSystem || Wake || TravelSystem || TravelDetailBurst || ArrivalSystem
			|| (Plane && (Cinders || ArrivalAura));
	}

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Launch") TObjectPtr<UMaterialInterface> LaunchPressure;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Launch") TObjectPtr<UNiagaraSystem> LaunchSystem;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Travel") TObjectPtr<UMaterialInterface> Wake;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Travel") TObjectPtr<UMaterialInterface> Cinders;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Travel") TObjectPtr<UNiagaraSystem> TravelSystem;
	/** Optional close-range burst emitted at accepted positions along the dodge path. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Travel") TObjectPtr<UNiagaraSystem> TravelDetailBurst;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Travel", meta=(ClampMin="150", ClampMax="1000", Units="cm"))
	float TravelDetailSpacing = 310.f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Arrival") TObjectPtr<UMaterialInterface> ArrivalAura;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Arrival") TObjectPtr<UNiagaraSystem> ArrivalSystem;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Arrival", meta=(ClampMin="20", ClampMax="200"))
	float ArrivalRadius = 92.f;
	/** Unit plane used by the cinders and the ground aura. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Rendering") TObjectPtr<UStaticMesh> Plane;
	/** Main effects keep their silhouette beyond the detail range. Distances are in cm. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Rendering", meta=(ClampMin="1000"))
	float RemoteDistance = 8500.f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Rendering", meta=(ClampMin="0"))
	float RemoteDetailDistance = 4500.f;
};
