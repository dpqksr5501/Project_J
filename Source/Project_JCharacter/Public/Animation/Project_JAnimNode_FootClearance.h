#pragma once

#include "CoreMinimal.h"
#include "BoneControllers/AnimNode_SkeletalControlBase.h"
#include "Animation/Project_JFootContactData.h"
#include "Project_JAnimNode_FootClearance.generated.h"

/** Minimal sole-plane depenetration before hand/body contact. Uses the existing foot quality policy. */
USTRUCT(BlueprintInternalUseOnly)
struct PROJECT_JCHARACTER_API FProject_JAnimNode_FootClearance : public FAnimNode_SkeletalControlBase
{
	GENERATED_BODY()
public:
	// The body's proxy prepares this immediately before evaluation, after movement.
	// Ordinary PreUpdate can run early to extract animation for Mover/root motion.
	virtual bool HasPreUpdate() const override { return false; }
	void PrepareContact(const UAnimInstance* Instance, uint8 Mode);
#if !UE_BUILD_SHIPPING
	bool HasPreparedSupport() const { return Legs.ContainsByPredicate([](const auto& Leg) { return Leg.bValid; }); }
#endif
	virtual void Initialize_AnyThread(const FAnimationInitializeContext& Context) override;
	virtual void InitializeBoneReferences(const FBoneContainer&) override {}
	virtual bool IsValidToEvaluate(const USkeleton*, const FBoneContainer& Bones) override;
	virtual void EvaluateSkeletalControl_AnyThread(FComponentSpacePoseContext& Output,TArray<FBoneTransform>& Transforms) override;
	static float RequiredLift(TConstArrayView<FVector> Positions, const FPlane& Plane, float Clearance, float MaxLift);
#if WITH_EDITOR
	struct FContactDebug
	{
		FName Foot;
		bool bPrepared = false;
		float RequiredLift = -1.f, AppliedLift = -1.f;
	};
	TArray<FContactDebug> GetContactDebugData() const;
#endif
private:
	friend class FProjectJFootClearanceTest;
	struct FPreparedLeg
	{
		FProject_JFootSupportSole Data;
		FPlane Plane;
		FCompactPoseBoneIndex Thigh{INDEX_NONE},Calf{INDEX_NONE},Foot{INDEX_NONE};
		TArray<FCompactPoseBoneIndex, TInlineAllocator<8>> SupportBones;
		TArray<TArray<int32>> InfluenceSlots;
		int32 PointCount = 0;
		bool bActive = false;
		bool bValid = false;
		void AppendPoint(const TArray<FProject_JFootSupportInfluence>& Incoming);
		uint16 CachedBoneSerial = 0;
		FName CachedThighName = NAME_None, CachedCalfName = NAME_None, CachedFootName = NAME_None;
		int32 CachedPointCount = 0;
		bool bBonesResolved = false;
		bool bBonesValid = false;
#if WITH_EDITOR
		float DebugRequiredLift = -1.f, DebugAppliedLift = -1.f;
#endif
	};
	uint8 ContactMode = 0;
	static FPlane SupportProjection(const FTransform& Support, const FPlane& Plane);
	TArray<FPreparedLeg> Legs;
};
