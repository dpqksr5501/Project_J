#pragma once

#include "CoreMinimal.h"

struct FPoseContext;
class UAnimInstance;
struct FProjectJCrowdPoseSample;

struct FAnimExtractContext;

/** One dispatch ticket. A completed worker publishes its upstream pose,
 * concurrent workers never wait and the rest of each graph stays per-actor. */
struct FProjectJCrowdPoseInput
{
	void Capture(UAnimInstance* Instance);
	bool HasTicket() const { return Sample.IsValid(); }
	bool Evaluate(int32 LinkID, FPoseContext& Output, const FAnimExtractContext& Extraction, TFunctionRef<bool()> EvaluateSlot);
	void Reset() { Sample.Reset(); }
private:
	friend class FProjectJCrowdAttackPoseTest;
	TWeakPtr<FProjectJCrowdPoseSample> Sample;
};
