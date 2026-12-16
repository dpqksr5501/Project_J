#pragma once

#include "IpNetDriver.h"
#include "Project_JIpNetDriver.generated.h"

/** Iris indexes parent IDs directly. Zero is invalid and pending sockets are not player seats. */
struct FProjectJConnectionLimits
{
	// The driver supplies the table size. Operational seat limits belong to the server profile.
	static constexpr int32 TransitionSlots = 31;
	int32 Players = 0;
	int32 Sockets = 0;

	static FProjectJConnectionLimits ForIris(uint32 Slots, int32 PlayerLimit)
	{
		const int32 Usable = Slots > 0 ? static_cast<int32>(FMath::Min(Slots - 1, uint32(MAX_int32))) : 0;
		const int32 Approved = FMath::Min(Usable, FMath::Max(1, PlayerLimit));
		return { Approved, Approved + FMath::Min(TransitionSlots, Usable - Approved) };
	}
};

/** SendRPC's return value means handled by Iris. It is not an acknowledgement. */
struct FProjectJImpactDispatch
{
	int32 Handled = 0;
	int32 Rejected = 0;
	static bool NeedsSelection(int32 Connections, int32 Protected, int32 Limit)
	{
		return Limit > 0 && Connections - Protected > Limit;
	}
	static FProjectJImpactDispatch Send(TConstArrayView<uint32> Recipients, TFunctionRef<bool(uint32)> SendOne);
};

/** Applies the installed replication system's capacity before socket admission allocates an ID. */
UCLASS(Transient, Config=Engine)
class UProject_JIpNetDriver : public UIpNetDriver
{
	GENERATED_BODY()

public:
	virtual void TickDispatch(float DeltaSeconds) override;
	virtual void ProcessRemoteFunction(AActor* Actor, UFunction* Function, void* Parameters, FOutParmRec* OutParms,
		FFrame* Stack, UObject* SubObject = nullptr) override;
	FProjectJConnectionLimits GetConnectionLimits() const;

private:
	/** Validated seats, independent of any extra ID space provided by a source engine. */
	UPROPERTY(Config)
	int32 MaxBattlePlayers = 127;
};
