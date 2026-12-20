#include "Animation/Project_JAnimNode_FootClearance.h"
#include "Animation/Project_JAnimationQualityPolicy.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JBodyAnimInstance.h"
#include "HAL/IConsoleManager.h"
#include "Movement/Project_JMovementQueries.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "TwoBoneIK.h"

namespace
{
TAutoConsoleVariable<int32> CVarRemoteMidFootClearance(TEXT("ProjectJ.AnimationQuality.RemoteMidFootClearance"), 0,
	TEXT("0 disables synchronous GT FootClearance ground raycasts and sole IK on Mid/Far remote avatars (>=25m) while preserving Local, Near (<25m), and GameplayPose. 1 keeps legacy behavior."));

float AccumulateRequiredLift(float Required, const FVector& Position, const FPlane& Plane, float Clearance)
{
	return FMath::Max(Required, Clearance - float(Plane.PlaneDot(Position)));
}
}

void FProject_JAnimNode_FootClearance::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	FAnimNode_SkeletalControlBase::Initialize_AnyThread(Context);
	Legs.Reset();
}

void FProject_JAnimNode_FootClearance::FPreparedLeg::AppendPoint(const TArray<FProject_JFootSupportInfluence>& Incoming)
{
	if (PointCount == Data.Points.Num()) Data.Points.AddDefaulted();
	auto& Previous = Data.Points[PointCount++].Influences;
	// In-place calibration edits can change the bone mapping or invalidate
	// a weight sum without changing the asset pointer or the point count.
	bool bSame = Previous.Num() == Incoming.Num();
	for (int32 I = 0; bSame && I < Incoming.Num(); ++I)
	{
		const auto& A = Previous[I];
		const auto& B = Incoming[I];
		bSame = A.Bone == B.Bone && A.Weight == B.Weight && A.Position == B.Position;
	}
	if (!bSame)
	{
		bBonesResolved = false;
		Previous = Incoming;
	}
}

bool ProjectJ::Animation::KeepRemoteMidFootClearance()
{
	return CVarRemoteMidFootClearance.GetValueOnGameThread() != 0;
}

void FProject_JAnimNode_FootClearance::PrepareContact(const UAnimInstance* Instance, uint8 Mode)
{
	ContactMode = Mode;
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_FootClearance_Prepare);
	// Keep point/influence storage between evaluations; copying an asset's
	// nested arrays afresh would allocate once per support vertex, per avatar.
	for(auto& Leg:Legs)
	{
		Leg.bActive=Leg.bValid=false;Leg.PointCount=0;
#if WITH_EDITOR
		Leg.DebugRequiredLift=Leg.DebugAppliedLift=-1.f;
#endif
	}
	const auto* Body=Cast<UProject_JBodyAnimInstance>(Instance);
	auto* Mesh=Instance?Instance->GetSkelMeshComponent():nullptr;
	auto* Pawn=Mesh?Cast<APawn>(Mesh->GetOwner()):nullptr;
	auto* World=Mesh?Mesh->GetWorld():nullptr;
	if(!Body || !Mesh || !Pawn || !World || World->GetNetMode()==NM_DedicatedServer ||
		!Body->bTierAllowsFootIK || Body->CurrentQualityTier==EProject_JAnimBudgetTier::Hidden)return;
	if (!ProjectJ::Animation::KeepRemoteMidFootClearance() && !ProjectJ::Animation::IsLocalPlayerAvatar(Pawn))
	{
		const auto* BudgetMesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(Mesh);
		const bool bGameplayPose = BudgetMesh && BudgetMesh->HasGameplayPoseDemand();
		const bool bMidOrFar = Body->CurrentQualityTier >= EProject_JAnimBudgetTier::Mid
			|| (BudgetMesh && BudgetMesh->GetAnimationDistanceTier() >= 1.f);
		if (!bGameplayPose && bMidOrFar) return;
	}
	// Physical movement owns contact admission. The main animation snapshot can
	// still describe the airborne frame when this post-process prepares landing.
	const auto Physical=Project_J::Movement::ReadPhysicalFrame(Pawn);
	const auto* Capsule=Project_J::Movement::FindCapsule(Pawn);
	// Descending poses may reach the surface before the capsule lands. This is
	// depenetration only: points already above the plane always produce zero lift.
	const bool bDescending=Physical.Mode==MOVE_Falling && Physical.Velocity.Z<0;
	if(!Physical.bValid || (!Physical.bGrounded && !bDescending) || !Capsule)return;
	const FTransform ToWorld=Mesh->GetComponentTransform();
	const FVector MeshScale=ToWorld.GetScale3D();
	if(MeshScale.X<=0 || !MeshScale.AllComponentsEqual(.001))return;
	TInlineComponentArray<USkeletalMeshComponent*> Parts(Pawn);
	for(auto* Part:Parts)
	{
		if(!Part->IsRegistered() || !Part->IsVisible() || Part->bHiddenInGame ||
			(Part!=Mesh && Part->LeaderPoseComponent.Get()!=Mesh))continue;
		auto* Asset=Part->GetSkeletalMeshAsset();
		const auto* Data=Asset?Cast<UProject_JFootContactData>(Asset->GetAssetUserDataOfClass(UProject_JFootContactData::StaticClass())):nullptr;
		if(!Data || !Part->GetComponentTransform().Equals(Mesh->GetComponentTransform(),.001))continue;
		for(const auto& Sole:Data->Soles)
		{
			if (!Sole.MaterialSlot.IsNone())
			{
				// Outfit coverage is applied to every LOD. Resolve against LOD0,
				// whose section indices were used when sampling the mesh.
				const int32 Material = Part->GetMaterialIndex(Sole.MaterialSlot);
				if (Material == INDEX_NONE || !Part->IsMaterialSectionShown(Material, 0)) continue;
			}
			if(Sole.Points.IsEmpty() || Sole.Points.Num()>UProject_JFootContactData::MaxPointsPerLeg ||
				!FMath::IsFinite(Sole.Clearance) || Sole.Clearance<0 || !FMath::IsFinite(Sole.MaxLift) || Sole.MaxLift<=0)continue;
			auto* Leg=Legs.FindByPredicate([&](const auto& L){return L.bActive && L.Data.Foot==Sole.Foot;});
			if(!Leg)
			{
				Leg=Legs.FindByPredicate([](const auto& L){return !L.bActive;});
				if(!Leg)Leg=&Legs.AddDefaulted_GetRef();
				Leg->bActive=true;Leg->Data.Foot=Sole.Foot;Leg->Data.Calf=Sole.Calf;Leg->Data.Thigh=Sole.Thigh;
				Leg->Data.Clearance=Sole.Clearance;Leg->Data.MaxLift=Sole.MaxLift;
			}
			else if(Leg->Data.Thigh==Sole.Thigh && Leg->Data.Calf==Sole.Calf)
			{
				Leg->Data.Clearance=FMath::Max(Leg->Data.Clearance,Sole.Clearance);
				Leg->Data.MaxLift=FMath::Min(Leg->Data.MaxLift,Sole.MaxLift);
			}
			else {Leg->Data.MaxLift=0;continue;}
			if(Leg->PointCount+Sole.Points.Num()>UProject_JFootContactData::MaxPointsPerLeg){Leg->Data.MaxLift=0;continue;}
			for (const auto& Point : Sole.Points) Leg->AppendPoint(Point.Influences);
		}
	}
	TOptional<FCollisionQueryParams> Query;
	const double Scale=MeshScale.X;
	const double CapsuleZ=Capsule->GetComponentLocation().Z;
	const double BottomZ=CapsuleZ-Capsule->GetScaledCapsuleHalfHeight();
	for(auto& Leg:Legs)
	{
		if(!Leg.bActive || Leg.PointCount==0 || Leg.Data.MaxLift<=0 || !Mesh->DoesSocketExist(Leg.Data.Foot))continue;
		if (!Query.IsSet())
		{
			Query.Emplace(SCENE_QUERY_STAT(ProjectJFootClearance), false, Pawn);
			TArray<AActor*> Attached;
			Pawn->GetAttachedActors(Attached);
			Query->AddIgnoredActors(Attached);
		}
		FVector Start=Mesh->GetSocketLocation(Leg.Data.Foot),End=Start;
		// Keep foot XY, but trace around the physical capsule's support height.
		// A raised foot from the previous airborne pose must not miss the floor
		// just as the new landing pose reaches it.
		Start.Z=CapsuleZ+40*Scale;End.Z=BottomZ-80*Scale;
		FHitResult Hit;
		if(!World->LineTraceSingleByChannel(Hit,Start,End,ECC_Visibility,Query.GetValue()) ||
			Hit.bStartPenetrating || Hit.ImpactNormal.Z<.5)continue;
		const FVector Point=ToWorld.InverseTransformPosition(Hit.ImpactPoint);
		const FVector Normal=ToWorld.InverseTransformVectorNoScale(Hit.ImpactNormal).GetSafeNormal();
		Leg.Plane=FPlane(Point,Normal);Leg.bValid=true;
	}
}

bool FProject_JAnimNode_FootClearance::IsValidToEvaluate(const USkeleton*,const FBoneContainer& Bones)
{
	const uint16 BoneSerial = Bones.GetSerialNumber();
	auto Resolve=[&](FName Name){FBoneReference R;R.BoneName=Name;R.Initialize(Bones);return R.IsValidToEvaluate(Bones)?R.GetCompactPoseIndex(Bones):FCompactPoseBoneIndex(INDEX_NONE);};
	bool Any=false;
	for(auto& Leg:Legs)
	{
		if(!Leg.bValid)continue;
		const bool bCacheMatch = Leg.bBonesResolved && Leg.CachedBoneSerial == BoneSerial
			&& Leg.CachedThighName == Leg.Data.Thigh && Leg.CachedCalfName == Leg.Data.Calf
			&& Leg.CachedFootName == Leg.Data.Foot && Leg.CachedPointCount == Leg.PointCount;
		if(!bCacheMatch)
		{
			Leg.Thigh=Resolve(Leg.Data.Thigh);Leg.Calf=Resolve(Leg.Data.Calf);Leg.Foot=Resolve(Leg.Data.Foot);
			bool bResolvedValid=Leg.Thigh!=INDEX_NONE && Leg.Calf!=INDEX_NONE && Leg.Foot!=INDEX_NONE
				&& Bones.GetParentBoneIndex(Leg.Foot)==Leg.Calf && Bones.GetParentBoneIndex(Leg.Calf)==Leg.Thigh;
			Leg.SupportBones.Reset();
			if(bResolvedValid)
			{
				if(Leg.InfluenceSlots.Num()<Leg.PointCount)Leg.InfluenceSlots.SetNum(Leg.PointCount);
				for(int32 P=0;P<Leg.PointCount;++P)
				{
					const auto& Point=Leg.Data.Points[P];
					auto& InfluenceSlots=Leg.InfluenceSlots[P];
					InfluenceSlots.Reset();
					float Sum=0;
					for(const auto& Influence:Point.Influences)
					{
						const auto Index=Resolve(Influence.Bone);
						InfluenceSlots.Add(Leg.SupportBones.AddUnique(Index));
						bool Descendant=false;for(auto Parent=Index;Parent!=INDEX_NONE;Parent=Bones.GetParentBoneIndex(Parent))if(Parent==Leg.Foot){Descendant=true;break;}
						bResolvedValid&=Descendant && !Influence.Position.ContainsNaN() && FMath::IsFinite(Influence.Weight) && Influence.Weight>0;
						Sum+=Influence.Weight;
					}
					bResolvedValid&=FMath::IsNearlyEqual(Sum,1.f,.001f);
				}
			}
			Leg.CachedBoneSerial = BoneSerial;
			Leg.CachedThighName = Leg.Data.Thigh;
			Leg.CachedCalfName = Leg.Data.Calf;
			Leg.CachedFootName = Leg.Data.Foot;
			Leg.CachedPointCount = Leg.PointCount;
			Leg.bBonesResolved = true;
			Leg.bBonesValid = bResolvedValid;
		}
		Leg.bValid = Leg.bBonesValid;
		Any|=Leg.bValid;
	}
	return Any;
}

float FProject_JAnimNode_FootClearance::RequiredLift(TConstArrayView<FVector> Positions,const FPlane& Plane,float Clearance,float MaxLift)
{
	float Lift=0;
	for(const FVector& Point:Positions)Lift=AccumulateRequiredLift(Lift,Point,Plane,Clearance);
	return FMath::Clamp(Lift,0.f,MaxLift);
}

FPlane FProject_JAnimNode_FootClearance::SupportProjection(const FTransform& Support, const FPlane& Plane)
{
	// N dot (R * (S * p) + T) in bone space. Subtract the surface's W
	// once after blending, including for non-unit sums of authored weights.
	const FVector Normal(Plane.X, Plane.Y, Plane.Z);
	return FPlane(Support.GetRotation().UnrotateVector(Normal) * Support.GetScale3D(),
		-FVector::DotProduct(Normal, Support.GetTranslation()));
}

void FProject_JAnimNode_FootClearance::EvaluateSkeletalControl_AnyThread(FComponentSpacePoseContext& Output,TArray<FBoneTransform>& Transforms)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_FootClearance_Solve);
	for(auto& Leg:Legs)
	{
		if(!Leg.bValid)continue;
		// These references stay valid for this solve. The base control applies
		// the resulting bone transforms after this node returns.
		TArray<const FTransform*, TInlineAllocator<8>> SupportTransforms;
		SupportTransforms.Reserve(Leg.SupportBones.Num());
		for (const FCompactPoseBoneIndex Bone : Leg.SupportBones)
		{
			SupportTransforms.Add(&Output.Pose.GetComponentSpaceTransform(Bone));
		}
		auto ReferenceLift = [&]()
		{
			float Required = 0.f;
			for(int32 P=0;P<Leg.PointCount;++P)
			{
				FVector Position=FVector::ZeroVector;const auto& Point=Leg.Data.Points[P];
				for(int32 I=0;I<Point.Influences.Num();++I)
					Position+=SupportTransforms[Leg.InfluenceSlots[P][I]]->TransformPosition(Point.Influences[I].Position)*Point.Influences[I].Weight;
				Required = AccumulateRequiredLift(Required, Position, Leg.Plane, Leg.Data.Clearance);
			}
			return Required;
		};
		float Required = 0.f;
		if (ContactMode & 2)
		{
			TArray<FPlane, TInlineAllocator<8>> Projection;
			Projection.Reserve(SupportTransforms.Num());
			for (const auto* Support : SupportTransforms) Projection.Add(SupportProjection(*Support, Leg.Plane));
			for (int32 P = 0; P < Leg.PointCount; ++P)
			{
				double Height = 0.;
				const auto& Influences = Leg.Data.Points[P].Influences;
				for (int32 I = 0; I < Influences.Num(); ++I)
					Height += Projection[Leg.InfluenceSlots[P][I]].PlaneDot(Influences[I].Position) * Influences[I].Weight;
				Required = FMath::Max(Required, Leg.Data.Clearance - float(Height - Leg.Plane.W));
			}
#if !UE_BUILD_SHIPPING
			if (ContactMode & 4)
			{
				const float Baseline = ReferenceLift();
				if (!ensureAlwaysMsgf(FMath::IsNearlyEqual(Required, Baseline, .0001f), TEXT("Remote sole projection mismatch")))
					Required = Baseline;
			}
#endif
		}
		else Required = ReferenceLift();
		const float Lift = FMath::Clamp(Required, 0.f, Leg.Data.MaxLift);
#if WITH_EDITOR
		Leg.DebugRequiredLift=Required;
		Leg.DebugAppliedLift=Lift;
#endif
		if(Lift<=UE_SMALL_NUMBER)continue;
		auto Upper=Output.Pose.GetComponentSpaceTransform(Leg.Thigh),Lower=Output.Pose.GetComponentSpaceTransform(Leg.Calf),Foot=Output.Pose.GetComponentSpaceTransform(Leg.Foot);
		const FQuat Rotation=Foot.GetRotation();
		const FVector A=Upper.GetLocation(),B=Lower.GetLocation(),C=Foot.GetLocation();
		const FVector Axis=(C-A).GetSafeNormal();FVector Pole=B-(A+Axis*FVector::DotProduct(B-A,Axis));
		if(!Pole.Normalize())Pole=Upper.GetRotation().GetAxisY();
		AnimationCore::SolveTwoBoneIK(Upper,Lower,Foot,B+Pole*100.,C+Leg.Plane.GetNormal()*Lift,false,1.,1.);
		Foot.SetRotation(Rotation);
		Transforms.Emplace(Leg.Thigh,Upper);Transforms.Emplace(Leg.Calf,Lower);Transforms.Emplace(Leg.Foot,Foot);
	}
	Transforms.Sort([](const auto& A,const auto& B){return A.BoneIndex<B.BoneIndex;});
}

#if WITH_EDITOR
TArray<FProject_JAnimNode_FootClearance::FContactDebug> FProject_JAnimNode_FootClearance::GetContactDebugData() const
{
	TArray<FContactDebug> Result;
	for(const auto& Leg:Legs)if(Leg.bActive)Result.Add({Leg.Data.Foot,Leg.bValid,Leg.DebugRequiredLift,Leg.DebugAppliedLift});
	return Result;
}
#endif
