#include "Animation/Project_JAnimNode_UAFSequenceSample.h"

#if PROJECT_J_WITH_UAF_LOCOMOTION
#include "Animation/Project_JCharacterAnimInstance.h"
#include "Animation/Project_JCharacterAnimInstanceProxy.h"
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimBoneCompressionCodec.h"
#include "Animation/AnimBoneDecompressionData.h"
#include "Animation/AnimCompressionTypes.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimMontageEvaluationState.h"
#include "Animation/AnimNode_AssetPlayerBase.h"
#include "Animation/AnimNode_ApplyMeshSpaceAdditive.h"
#include "Animation/AnimNode_Root.h"
#include "Animation/AnimNode_SequencePlayer.h"
#include "Animation/AnimNodeSpaceConversions.h"
#include "Animation/AnimRootMotionProvider.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceDecompressionContext.h"
#include "Animation/BlendSpace.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/SkeletonRemappingRegistry.h"
#include "AnimationRuntime.h"
#include "AnimNodes/AnimNode_Slot.h"
#include "AnimNodes/AnimNode_BlendSpacePlayer.h"
#include "AnimNodes/AnimNode_SequenceEvaluator.h"
#include "BlendStack/AnimNode_BlendStack.h"
#include "BlendStack/AnimNode_BlendStackInput.h"
#include "BoneControllers/AnimNode_CopyBone.h"
#include "BoneControllers/AnimNode_OrientationWarping.h"
#include "BoneControllers/AnimNode_ResetRoot.h"
#include "BoneControllers/AnimNode_Steering.h"
#include "BoneControllers/AnimNode_StrideWarping.h"
#include "DataRegistry.h"
#include "IAnimGraphRuntime_SequencerMixerTargetConnector.h"
#include "EvaluationVM/Tasks/DecompressionTools.h"
#include "RetargetingTools.h"
#include "TransformArrayOperations.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProperties.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJUAFSequence, Log, All);

namespace
{
#if WITH_EDITOR
TAutoConsoleVariable<int32> CVarProjectJUAFSequenceSamples(TEXT("ProjectJ.Animation.UAFSequenceSamples"), 0,
	TEXT("Use direct UAF bone decompression for supported Blend Stack sequence samples in the editor preview."));
TAutoConsoleVariable<int32> CVarProjectJUAFCompareSamples(TEXT("ProjectJ.Animation.UAFCompareSamples"), 0,
	TEXT("Compare UAF and native sequence evaluation for the same live sample. Disable for CPU measurements."));
#endif
TAutoConsoleVariable<int32> CVarProjectJUAFBlendStack(TEXT("ProjectJ.Animation.UAFBlendStack"), 3,
	TEXT("Player pose backend. 0: stock ABP. 1: reference UAF movement. 2: reference UAF for multi-sample movement. 3: optimized UAF movement and eligible presentation nodes."));
TAutoConsoleVariable<bool> CVarProjectJUAFMeshSpaceAdditive(TEXT("ProjectJ.Animation.UAFMeshSpaceAdditive"), false,
	TEXT("In mode 3, use the UAF mesh-space additive kernel instead of the authored engine node."));
#if !UE_BUILD_SHIPPING
TAutoConsoleVariable<bool> CVarProjectJUAFDecodeAudit(TEXT("ProjectJ.Animation.UAFDecodeAudit"), false,
	TEXT("Compare planned and reference UAF decoding in cooked validation runs. Disable for CPU measurements."));
TAutoConsoleVariable<bool> CVarProjectJUAFSlotAudit(TEXT("ProjectJ.Animation.UAFSlotAudit"), false,
	TEXT("Compare UAF slots with the engine slot evaluator using the same source pose. Disable for CPU measurements."));
TAutoConsoleVariable<bool> CVarProjectJUAFAdditiveAudit(TEXT("ProjectJ.Animation.UAFAdditiveAudit"), false,
	TEXT("Compare UAF mesh-space additives with the engine using identical input poses. Disable for CPU measurements."));
#endif

template<typename NodeType>
NodeType* GetLinkedNode(FAnimInstanceProxy& Proxy, const FPoseLinkBase& Link)
{
	const IAnimClassInterface* AnimClass = Proxy.GetAnimClassInterface();
	if (!AnimClass || Link.LinkID == INDEX_NONE)
	{
		return nullptr;
	}
	return Proxy.GetMutableNodeFromIndex<NodeType>(AnimClass->GetAnimNodeProperties().Num() - 1 - Link.LinkID);
}

#if WITH_EDITOR
void CompareSequenceSample(FPoseLink& Source, const UAnimSequence& Sequence, double Time, FPoseContext& Output)
{
	FPoseContext Legacy(Output);
	Source.Evaluate(Legacy);

	float PeakTranslation = 0.0f;
	float PeakRotation = 0.0f;
	float PeakScale = 0.0f;
	int32 TranslationBone = INDEX_NONE;
	int32 RotationBone = INDEX_NONE;
	for (const FCompactPoseBoneIndex Bone : Output.Pose.ForEachBoneIndex())
	{
		const FTransform& A = Output.Pose[Bone];
		const FTransform& B = Legacy.Pose[Bone];
		const float Translation = FVector::Dist(A.GetTranslation(), B.GetTranslation());
		const FQuat Delta = A.GetRotation().Inverse() * B.GetRotation();
		const float Rotation = FMath::RadiansToDegrees(2.0 * FMath::Atan2(FVector(Delta.X, Delta.Y, Delta.Z).Size(), FMath::Abs(Delta.W)));
		PeakScale = FMath::Max(PeakScale, float((A.GetScale3D() - B.GetScale3D()).GetAbsMax()));
		if (Translation > PeakTranslation)
		{
			PeakTranslation = Translation;
			TranslationBone = Bone.GetInt();
		}
		if (Rotation > PeakRotation)
		{
			PeakRotation = Rotation;
			RotationBone = Bone.GetInt();
		}
	}
	float PeakCurve = 0.0f;
	FName Curve;
	int32 MissingCurves = 0;
	UE::Anim::FNamedValueArrayUtils::Union(
		static_cast<const FBlendedCurve&>(Output.Curve), static_cast<const FBlendedCurve&>(Legacy.Curve),
		[&](const UE::Anim::FCurveElement& A, const UE::Anim::FCurveElement& B, UE::Anim::ENamedValueUnionFlags Flags)
		{
			const bool bBoth = EnumHasAllFlags(Flags, UE::Anim::ENamedValueUnionFlags::ValidArg0 | UE::Anim::ENamedValueUnionFlags::ValidArg1);
			MissingCurves += !bBoth;
			const float Difference = FMath::Abs(A.Value - B.Value);
			if (Difference > PeakCurve)
			{
				PeakCurve = Difference;
				Curve = A.Name;
			}
		});
	const bool bSameAttributes = Output.CustomAttributes == Legacy.CustomAttributes;
	UE_LOG(LogProjectJUAFSequence, VeryVerbose, TEXT("SampleCompared clip=%s time=%.6f"), *Sequence.GetName(), Time);
	if (PeakTranslation > 0.001f || PeakRotation > 0.01f || PeakScale > 0.0001f || PeakCurve > 0.0001f
		|| MissingCurves || !bSameAttributes)
	{
		const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
		const auto BoneName = [&Bones](int32 Index)
		{
			return Index == INDEX_NONE ? NAME_None : Bones.GetReferenceSkeleton().GetBoneName(
				Bones.GetBoneIndicesArray()[Index]);
		};
		UE_LOG(LogProjectJUAFSequence, Display,
			TEXT("SampleDifference clip=%s time=%.6f pos_cm=%.6f pos_bone=%s rot_deg=%.6f rot_bone=%s scale=%.6f curve=%.6f curve_name=%s missing_curves=%d attributes_equal=%d"),
			*Sequence.GetName(), Time, PeakTranslation, *BoneName(TranslationBone).ToString(), PeakRotation,
			*BoneName(RotationBone).ToString(), PeakScale, PeakCurve, *Curve.ToString(), MissingCurves, bSameAttributes);
	}
}
#endif

struct FStackDecodePlan
{
	TWeakObjectPtr<const UAnimSequence> Sequence;
	const FTrackToSkeletonMap* Tracks = nullptr;
	BoneTrackArray RotationAndScale;
	BoneTrackArray Translation;
	BoneTrackArray Skeleton;
	BoneTrackArray AnimationScaled;
	BoneTrackArray AnimationRelative;
	BoneTrackArray OrientAndScale;
	bool bRootTrack = false;
#if !UE_BUILD_SHIPPING
	bool bReportedAudit = false;
#endif
};

struct FStackDecodePlans
{
	TArray<FStackDecodePlan, TInlineAllocator<4>> Plans;
	int32 Replacement = 0;

	FStackDecodePlan& FindOrBuild(const UAnimSequence& Sequence, const FCompressedAnimSequence& Compressed,
		const UE::UAF::FLODPose& Pose, const FSkeletonRemapping& Remapping)
	{
		const auto& Tracks = Compressed.CompressedTrackToSkeletonMapTable;
		for (FStackDecodePlan& Plan : Plans)
		{
			if (Plan.Sequence.Get() == &Sequence && Plan.Tracks == Tracks.GetData())
			{
				return Plan;
			}
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_StackBuildDecodePlan);
		FStackDecodePlan& Plan = Plans.Num() < 4 ? Plans.AddDefaulted_GetRef() : Plans[Replacement];
		Replacement = (Replacement + 1) % 4;
		Plan = FStackDecodePlan();
		Plan.Sequence = &Sequence;
		Plan.Tracks = Tracks.GetData();
		Plan.bRootTrack = Compressed.GetSkeletonIndexFromTrackIndex(0) == 0;
		const auto BoneMap = Pose.GetRefPose().GetSkeletonBoneIndexToLODBoneIndexMap();
		const USkeleton* SourceSkeleton = Sequence.GetSkeleton();
		const USkeleton* TargetSkeleton = Pose.GetSkeletonAsset();
		const bool bUseSourceModes = TargetSkeleton->GetUseRetargetModesFromCompatibleSkeleton();
		for (int32 Track = Plan.bRootTrack ? 1 : 0; Track < Tracks.Num(); ++Track)
		{
			const int32 SourceBone = Compressed.GetSkeletonIndexFromTrackIndex(Track);
			const int32 TargetBone = Remapping.IsValid() ? Remapping.GetTargetSkeletonBoneIndex(SourceBone) : SourceBone;
			const int32 Local = BoneMap.IsValidIndex(TargetBone) ? BoneMap[TargetBone] : INDEX_NONE;
			if (Local < 0 || Local >= Pose.GetNumBones())
			{
				continue;
			}
			Plan.RotationAndScale.Emplace(Local, Track);
			const auto Mode = FAnimationRuntime::GetBoneTranslationRetargetingMode(
				bUseSourceModes, SourceBone, TargetBone, SourceSkeleton, TargetSkeleton, false);
			if (Mode == EBoneTranslationRetargetingMode::Skeleton)
			{
				Plan.Skeleton.Emplace(Local, Track);
				continue;
			}
			Plan.Translation.Emplace(Local, Track);
			switch (Mode)
			{
			case EBoneTranslationRetargetingMode::AnimationScaled: Plan.AnimationScaled.Emplace(Local, SourceBone); break;
			case EBoneTranslationRetargetingMode::AnimationRelative: Plan.AnimationRelative.Emplace(Local, SourceBone); break;
			case EBoneTranslationRetargetingMode::OrientAndScale: Plan.OrientAndScale.Emplace(Local, SourceBone); break;
			default: break;
			}
		}
		return Plan;
	}
};

void DecodeTracks(const FStackDecodePlan& Plan, const UAnimBoneCompressionCodec& Codec,
	FAnimSequenceDecompressionContext& Context, UE::UAF::FLODPose& Pose)
{
	if (Codec.SupportsPoseFormat(EAnimationPoseFormatType::UAF))
	{
		auto& View = Pose.LocalTransformsView;
		Codec.DecompressPose(Context, UE::Anim::FAnimPoseDecompressionData(
			Plan.RotationAndScale, Plan.Translation, Plan.RotationAndScale, View.Rotations, View.Translations, View.Scales3D));
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_StackDecodeLegacyCodec);
	// Legacy codecs require FTransform. Pack and unpack once per bone instead of
	// traversing the complete pose separately for translation, rotation and scale.
	FMemMark Mark(FMemStack::Get());
	TArray<FTransform, TMemStackAllocator<>> Atoms;
	Atoms.SetNumUninitialized(Pose.GetNumBones());
	Pose.CopyTransformsTo(Atoms);
	TArrayView<FTransform> Output(Atoms);
	Codec.DecompressPose(Context, Plan.RotationAndScale, Plan.Translation, Plan.RotationAndScale, Output);
	Pose.CopyTransformsFrom(Atoms);
}

void DecodeWithPlan(FStackDecodePlan& Plan, const UAnimSequence& Sequence, const FCompressedAnimSequence& Compressed,
	FAnimSequenceDecompressionContext& Context, const FAnimExtractContext& Extraction,
	const FRootMotionReset& RootReset, const FSkeletonRemapping& Remapping, UE::UAF::FLODPose& Pose)
{
	using namespace UE::UAF;
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_StackDecodeWithPlan);
	const USkeleton* SourceSkeleton = Sequence.GetSkeleton();
	const USkeleton* TargetSkeleton = Pose.GetSkeletonAsset();
	const bool bUseSourceModes = TargetSkeleton->GetUseRetargetModesFromCompatibleSkeleton();
	const auto& Ref = Pose.GetRefPose();
	const auto& RetargetTransforms = Sequence.GetRetargetTransforms();
	Context.Seek(Extraction.CurrentTime);
	if (Plan.bRootTrack)
	{
		FTransform Root = Pose.LocalTransformsView[0];
		Compressed.BoneCompressionCodec->DecompressBone(Context, 0, Root);
		if (Remapping.RequiresReferencePoseRetarget())
		{
			Root.SetRotation(Remapping.RetargetBoneRotationToTargetSkeleton(0, Root.GetRotation()));
			if (FAnimationRuntime::GetBoneTranslationRetargetingMode(bUseSourceModes, 0, 0, SourceSkeleton, TargetSkeleton, false)
				!= EBoneTranslationRetargetingMode::Skeleton)
			{
				Root.SetTranslation(Remapping.RetargetBoneTranslationToTargetSkeleton(0, Root.GetTranslation()));
			}
		}
		FRetargetingTools::RetargetBoneTransform(Ref, SourceSkeleton, TargetSkeleton, Context.AnimName, RetargetTransforms, Root, 0, 0, false, false);
		Pose.LocalTransformsView[0] = Root;
	}
	if (!Plan.RotationAndScale.IsEmpty())
	{
		DecodeTracks(Plan, *Compressed.BoneCompressionCodec, Context, Pose);
	}
	FRetargetingTools::ReferencePoseRetarget(SourceSkeleton, TargetSkeleton, Remapping, bUseSourceModes, false, AAT_None, Pose);
	if ((Extraction.bExtractRootMotion && RootReset.bEnableRootMotion) || RootReset.bForceRootLock)
	{
		FTransform Root = Pose.LocalTransformsView[0];
		RootReset.ResetRootBoneForRootMotion(Root, Ref.GetRefPoseTransform(0));
		Pose.LocalTransformsView[0] = Root;
	}
	FRetargetingTools::RetargetPose(Ref, Remapping, Plan.Skeleton, Plan.AnimationScaled, Plan.AnimationRelative,
		Plan.OrientAndScale, RetargetTransforms, Pose, false);
}

bool DecodeSequenceBones(
	const UAnimSequence& Sequence, const FAnimExtractContext& ExtractionContext,
	const FBoneContainer& Bones, UE::UAF::FLODPose& Pose, FStackDecodePlans* Plans = nullptr)
{
	using namespace UE::UAF;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_DecodeBones);
		const bool bForceRootLock = Sequence.bForceRootLock
#if WITH_EDITOR
			&& !ExtractionContext.bIgnoreRootLock
#endif
			;
		// RefPose and Zero root locks never read the authored first frame.
		const bool bNeedsFirstFrame = (bForceRootLock || (Sequence.bEnableRootMotion && ExtractionContext.bExtractRootMotion))
			&& Sequence.RootMotionRootLock == ERootMotionRootLock::AnimFirstFrame;
		FTransform FirstFrame = FTransform::Identity;
		if (bNeedsFirstFrame)
		{
			FAnimExtractContext RootContext = ExtractionContext;
			RootContext.CurrentTime = 0.0;
			FirstFrame = Sequence.ExtractRootTrackTransform(RootContext, &Bones);
		}
		const auto CompressedHandle = Sequence.GetCompressedData(ExtractionContext);
		const FCompressedAnimSequence& Compressed = CompressedHandle.Get();
		if (!Compressed.IsValid(&Sequence))
		{
			return false;
		}
		if (!Compressed.CompressedTrackToSkeletonMapTable.IsEmpty())
		{
			const USkeleton* Skeleton = Sequence.GetSkeleton();
			const FFrameRate Rate = Sequence.GetSamplingFrameRate();
			const FRootMotionReset RootMotionReset(Sequence.bEnableRootMotion, Sequence.RootMotionRootLock,
				bForceRootLock, FirstFrame, false);
			FAnimSequenceDecompressionContext DecompressionContext(Rate, Rate.AsFrameTime(Sequence.GetPlayLength()).RoundToFrame().Value,
				ExtractionContext.InterpolationOverride.Get(Sequence.Interpolation), Sequence.GetRetargetTransformsSourceName(),
				*Compressed.CompressedDataStructure, Skeleton->GetRefLocalPoses(), Compressed.CompressedTrackToSkeletonMapTable,
				Skeleton, false, AAT_None);
			if (Plans)
			{
				const auto& Remapping = UE::Anim::FSkeletonRemappingRegistry::Get().GetRemapping(Skeleton, Pose.GetSkeletonAsset());
				auto& Plan = Plans->FindOrBuild(Sequence, Compressed, Pose, Remapping);
				DecodeWithPlan(Plan, Sequence, Compressed, DecompressionContext, ExtractionContext, RootMotionReset, Remapping, Pose);
#if !UE_BUILD_SHIPPING
				if (CVarProjectJUAFDecodeAudit.GetValueOnAnyThread())
				{
					TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_StackDecodeAudit);
					FLODPoseStack Reference;
					Reference.PrepareForLOD(Pose.GetRefPose(), Pose.LODLevel, true, false);
					FDecompressionTools::DecompressPose(Reference, Compressed, ExtractionContext, DecompressionContext,
						Sequence.GetRetargetTransforms(), RootMotionReset);
					for (int32 Bone = 0; Bone < Pose.GetNumBones(); ++Bone)
					{
						const FTransform Expected = Reference.LocalTransformsView[Bone];
						if (!Expected.Equals(FTransform(Pose.LocalTransformsView[Bone]), 0.00001))
						{
							UE_LOG(LogProjectJUAFSequence, Error, TEXT("DecodeParity mismatch clip=%s lod=%d bone=%d time=%.6f"),
								*Sequence.GetName(), Pose.LODLevel, Bone, ExtractionContext.CurrentTime);
							return false;
						}
					}
					if (!Plan.bReportedAudit)
					{
						UE_LOG(LogProjectJUAFSequence, Display, TEXT("DecodeParity pass clip=%s lod=%d bones=%d same_skeleton=%d native_uaf_codec=%d"),
							*Sequence.GetName(), Pose.LODLevel, Pose.GetNumBones(), Skeleton == Pose.GetSkeletonAsset(),
							Compressed.BoneCompressionCodec->SupportsPoseFormat(EAnimationPoseFormatType::UAF));
						Plan.bReportedAudit = true;
					}
				}
#endif
			}
			else
			{
				FDecompressionTools::DecompressPose(Pose, Compressed, ExtractionContext, DecompressionContext,
					Sequence.GetRetargetTransforms(), RootMotionReset);
			}
		}
	}
	return true;
}

void EvaluateSequenceChannels(const UAnimSequence& Sequence, const FAnimExtractContext& ExtractionContext,
	FAnimationPoseData& Channels)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_CompactCurvesAndAttributes);
	Sequence.EvaluateCurveData(Channels.GetCurve(), ExtractionContext);
	Sequence.EvaluateAttributes(Channels, ExtractionContext, false);
	if (Sequence.HasRootMotion()
#if WITH_EDITOR
		&& ExtractionContext.bExtractWithRootMotionProvider
#endif
		)
	{
		if (const UE::Anim::IAnimRootMotionProvider* Provider = UE::Anim::IAnimRootMotionProvider::Get())
		{
			Provider->SampleRootMotion(ExtractionContext.DeltaTimeRecord, Sequence,
				ExtractionContext.bLooping, Channels.GetAttributes());
		}
	}
}

void PublishPose(const UE::UAF::FLODPose& Pose, TConstArrayView<FCompactPoseBoneIndex> CompactBoneIndices, FCompactPose& Output)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_ToCompactPose);
	for (int32 Index = 0; Index < CompactBoneIndices.Num(); ++Index)
	{
		Output[CompactBoneIndices[Index]] = Pose.LocalTransformsView[Index];
	}
}

#if WITH_EDITOR
bool EvaluateDirect(
	const UAnimSequence& Sequence, const FAnimExtractContext& ExtractionContext, const UE::UAF::FReferencePose& Reference,
	int32 LOD, TConstArrayView<FCompactPoseBoneIndex> CompactBoneIndices, FPoseContext& Output)
{
	UE::UAF::FLODPoseStack Pose;
	Pose.PrepareForLOD(Reference, LOD, true, false);
	if (!DecodeSequenceBones(Sequence, ExtractionContext, Output.Pose.GetBoneContainer(), Pose))
	{
		return false;
	}
	PublishPose(Pose, CompactBoneIndices, Output.Pose);
	FAnimationPoseData Channels(Output);
	EvaluateSequenceChannels(Sequence, ExtractionContext, Channels);
	return true;
}

bool TryEvaluateUAFSequence(FPoseLink& Source, FPoseContext& Output)
{
	using namespace UE::UAF;
	if (CVarProjectJUAFSequenceSamples.GetValueOnAnyThread() <= 0 || Source.LinkID == INDEX_NONE)
	{
		return false;
	}

	FAnimInstanceProxy& Proxy = *Output.AnimInstanceProxy;
	const IAnimClassInterface* AnimClass = Proxy.GetAnimClassInterface();
	if (!AnimClass)
	{
		return false;
	}

	// Pose links store the property index. GetNodeFromIndex expects the inverse allocation index.
	const int32 InputIndex = AnimClass->GetAnimNodeProperties().Num() - 1 - Source.LinkID;
	const auto* Input = Proxy.GetNodeFromIndex<FAnimNode_BlendStackInput>(InputIndex);
	if (!Input || Input != Source.GetLinkNode())
	{
		return false;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_SequenceCandidate);
	FBlendStackAnimPlayer* Player = Input->Player ? *Input->Player : nullptr;
	if (!Player || Player->GetMirror() || Player->OverrideCurve.Num() != 0 || Output.ExpectsAdditivePose())
	{
		return false;
	}

	const UAnimSequence* Sequence = Cast<UAnimSequence>(Player->GetAnimationAsset());
	const FAnimNode_AssetPlayerBase* AssetPlayer = Player->GetAssetPlayerNode();
	const FDeltaTimeRecord* Delta = AssetPlayer ? AssetPlayer->GetDeltaTimeRecord() : nullptr;
	if (!Delta || !Sequence || !Sequence->GetSkeleton() || Sequence->IsValidAdditive()
		|| !Sequence->IsCompressedDataValid() || Sequence->GetSkeletonVirtualBoneGuid() != Sequence->GetSkeleton()->GetVirtualBoneGuid())
	{
		return false;
	}

	const FBoneContainer& BoneContainer = Output.Pose.GetBoneContainer();
	const FAnimExtractContext ExtractionContext(
		Player->GetAccumulatedTime(), Proxy.ShouldExtractRootMotion(), *Delta, Player->IsLooping());
	if (BoneContainer.GetDisableRetargeting() || BoneContainer.ShouldUseRawData() || BoneContainer.ShouldUseSourceData()
		|| FDecompressionTools::ShouldUseRawData(Sequence, ExtractionContext))
	{
		return false;
	}

	const USkeletalMeshComponent* MeshComponent = Proxy.GetSkelMeshComponent();
	USkeletalMesh* Mesh = MeshComponent ? MeshComponent->GetSkeletalMeshAsset() : nullptr;
	if (!Mesh || Mesh->IsCompiling())
	{
		return false;
	}

	const FDataHandle Handle = FDataRegistry::Get()->GetOrGenerateReferencePose(Mesh);
	if (!Handle.IsValid())
	{
		return false;
	}
	const UE::UAF::FReferencePose& Reference = Handle.GetRef<UE::UAF::FReferencePose>();
	if (!Reference.IsValid())
	{
		return false;
	}
	const int32 LOD = Proxy.GetLODLevel();
	const auto LODBones = Reference.GetLODBoneIndexToMeshBoneIndexMap(LOD);
	if (LODBones.IsEmpty() || LODBones.Num() != Output.Pose.GetNumBones())
	{
		return false;
	}
	TArray<FCompactPoseBoneIndex, TMemStackAllocator<>> CompactBoneIndices;
	CompactBoneIndices.Reserve(LODBones.Num());
	for (const FBoneIndexType Bone : LODBones)
	{
		const auto SkeletonIndex = BoneContainer.GetSkeletonPoseIndexFromMeshPoseIndex(FMeshPoseBoneIndex(Bone));
		if (!SkeletonIndex.IsValid())
		{
			return false;
		}
		const FCompactPoseBoneIndex CompactIndex = BoneContainer.GetCompactPoseIndexFromSkeletonPoseIndex(SkeletonIndex);
		if (!CompactIndex.IsValid())
		{
			return false;
		}
		CompactBoneIndices.Add(CompactIndex);
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_DirectSequenceSample);
		if (!EvaluateDirect(*Sequence, ExtractionContext, Reference, LOD, CompactBoneIndices, Output))
		{
			return false;
		}
	}
	if (CVarProjectJUAFCompareSamples.GetValueOnAnyThread() != 0)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_CompareSequenceSample);
		CompareSequenceSample(Source, *Sequence, ExtractionContext.CurrentTime, Output);
	}
	return true;
}
#endif

// Reuse Blend Stack's curve and attribute rules without converting any sample's bone pose.
struct FBlendStackChannels : FAnimNode_BlendStack_Standalone
{
	using FAnimNode_BlendStack_Standalone::BlendWithPose;
	using FAnimNode_BlendStack_Standalone::BlendWithPosePerBone;
};

enum class EStackControl : uint8
{
	CopyBone, Steering, StrideWarp, OrientationWarp, ResetRoot
};

struct FStackControl
{
	EStackControl Type;
	FAnimNode_SkeletalControlBase* Node;
};

struct FStackSample
{
	const UAnimSequence* Sequence = nullptr;
	FAnimExtractContext Extraction;
	const FBlendStackAnimPlayer* Player = nullptr;
	TConstArrayView<FStackControl> Controls;
};

using FStackControls = TArray<FStackControl, TInlineAllocator<8>>;
}

struct FProject_JUAFBlendStackCache
{
	struct FLayout
	{
		FStackControls Controls;
		bool bResolved = false;
		bool bSupported = false;
	};

	const FAnimInstanceProxy* Owner = nullptr;
	TArray<FLayout, TInlineAllocator<8>> Layouts;
	UE::UAF::FDataHandle Reference;
	TWeakObjectPtr<USkeletalMesh> Mesh;
	const FBoneContainer* Bones = nullptr;
	uint16 BoneSerial = 0;
	int32 LOD = INDEX_NONE;
	bool bTracedActor = false;
	TArray<FCompactPoseBoneIndex> CompactIndices;
	TArray<FBoneIndexType> CompactParentIndices;
	FStackDecodePlans DecodePlans;
#if !UE_BUILD_SHIPPING
	TWeakObjectPtr<const UAnimMontage> LastAuditedMontage;
#endif
};

namespace
{
bool ResolveSampleControls(const FPoseLink& SampleLink, FStackControls& Controls, FAnimInstanceProxy& Proxy)
{
	const FPoseLink* Local = &SampleLink;
	if (const auto* Root = GetLinkedNode<FAnimNode_Root>(Proxy, *Local))
	{
		Local = &Root->Result;
	}
	const FComponentSpacePoseLink* Component = nullptr;
	for (int32 Depth = 0; Depth < 16; ++Depth)
	{
		if (Local)
		{
			if (GetLinkedNode<FAnimNode_BlendStackInput>(Proxy, *Local))
			{
				return true;
			}
			const auto* ToLocal = GetLinkedNode<FAnimNode_ConvertComponentToLocalSpace>(Proxy, *Local);
			if (!ToLocal)
			{
				return false;
			}
			Component = &ToLocal->ComponentPose;
			Local = nullptr;
		}

		if (const auto* ToComponent = GetLinkedNode<FAnimNode_ConvertLocalToComponentSpace>(Proxy, *Component))
		{
			Local = &ToComponent->LocalPose;
			continue;
		}
		const auto Add = [&Controls, &Component](EStackControl Type, FAnimNode_SkeletalControlBase* Control)
		{
			Controls.Add({Type, Control});
			Component = &Control->ComponentPose;
		};
		if (auto* Copy = GetLinkedNode<FAnimNode_CopyBone>(Proxy, *Component))
		{
			Add(EStackControl::CopyBone, Copy);
		}
		else if (auto* Steering = GetLinkedNode<FAnimNode_Steering>(Proxy, *Component))
		{
			Add(EStackControl::Steering, Steering);
		}
		else if (auto* Stride = GetLinkedNode<FAnimNode_StrideWarping>(Proxy, *Component))
		{
			Add(EStackControl::StrideWarp, Stride);
		}
		else if (auto* Orientation = GetLinkedNode<FAnimNode_OrientationWarping>(Proxy, *Component))
		{
			Add(EStackControl::OrientationWarp, Orientation);
		}
		else if (auto* Reset = GetLinkedNode<FAnimNode_ResetRoot>(Proxy, *Component))
		{
			Add(EStackControl::ResetRoot, Reset);
		}
		else
		{
			return false;
		}
	}
	return false;
}

void ApplySampleRootReset(float Alpha, const FBoneContainer& Bones, UE::UAF::FLODPose& Pose)
{
	if (Alpha < ZERO_ANIMWEIGHT_THRESH)
	{
		return;
	}
	// Reset Root keeps each direct child's original component transform. In local space
	// only those children and the root change. The remaining local transforms stay intact.
	const FTransform OriginalRoot = Pose.LocalTransformsView[0];
	const FTransform& ResetRoot = Bones.GetRefPoseTransform(FCompactPoseBoneIndex(0));
	const auto Parents = Pose.GetLODBoneIndexToParentLODBoneIndexMap();
	for (int32 Index = 1; Index < Parents.Num(); ++Index)
	{
		if (Parents[Index] == 0)
		{
			const FTransform Original = Pose.LocalTransformsView[Index];
			FTransform Reset = (Original * OriginalRoot).GetRelativeTransform(ResetRoot);
			if (Alpha < 1.f - ZERO_ANIMWEIGHT_THRESH)
			{
				Reset.BlendWith(Original, 1.f - Alpha);
			}
			Pose.LocalTransformsView[Index] = Reset;
		}
	}
	FTransform BlendedRoot = ResetRoot;
	if (Alpha < 1.f - ZERO_ANIMWEIGHT_THRESH)
	{
		BlendedRoot.BlendWith(OriginalRoot, 1.f - Alpha);
	}
	Pose.LocalTransformsView[0] = BlendedRoot;
}

FTransform GetComponentTransform(const UE::UAF::FLODPose& Pose, TConstArrayView<FBoneIndexType> Parents, int32 Index)
{
	const FTransform Local = Pose.LocalTransformsView[Index];
	const FBoneIndexType Parent = Parents[Index];
	return Parent == FBoneIndexType(INDEX_NONE) ? Local : Local * GetComponentTransform(Pose, Parents, Parent);
}

void ApplyCopyBone(FAnimNode_CopyBone& Copy, const FBoneContainer& Bones, UE::UAF::FLODPose& Pose)
{
	const float Alpha = FMath::Clamp(Copy.ActualAlpha, 0.f, 1.f);
	if (Alpha < ZERO_ANIMWEIGHT_THRESH || !Copy.IsValidToEvaluate(Bones.GetSkeletonAsset(), Bones)
		|| (!Copy.bCopyTranslation && !Copy.bCopyRotation && !Copy.bCopyScale))
	{
		return;
	}
	const auto& Ref = Pose.GetRefPose();
	const auto& MeshIndices = Bones.GetBoneIndicesArray();
	const int32 Source = Ref.GetLODBoneIndexFromMeshBoneIndex(MeshIndices[Copy.SourceBone.GetCompactPoseIndex(Bones).GetInt()]);
	const int32 Target = Ref.GetLODBoneIndexFromMeshBoneIndex(MeshIndices[Copy.TargetBone.GetCompactPoseIndex(Bones).GetInt()]);
	const auto Parents = Pose.GetLODBoneIndexToParentLODBoneIndexMap();
	check(Parents.IsValidIndex(Source) && Parents.IsValidIndex(Target));
	const FTransform OriginalSource = GetComponentTransform(Pose, Parents, Source);
	FTransform Copied = GetComponentTransform(Pose, Parents, Target);
	if (Copy.bCopyTranslation) Copied.SetTranslation(OriginalSource.GetTranslation());
	if (Copy.bCopyRotation) Copied.SetRotation(OriginalSource.GetRotation());
	if (Copy.bCopyScale) Copied.SetScale3D(OriginalSource.GetScale3D());
	if (Parents[Target] != FBoneIndexType(INDEX_NONE))
	{
		Copied = Copied.GetRelativeTransform(GetComponentTransform(Pose, Parents, Parents[Target]));
	}
	if (Alpha < 1.f - ZERO_ANIMWEIGHT_THRESH)
	{
		Copied.BlendWith(FTransform(Pose.LocalTransformsView[Target]), 1.f - Alpha);
	}
	Pose.LocalTransformsView[Target] = Copied;
}

void BeginWarpWorkspace(FComponentSpacePoseContext& Workspace, const FBoneContainer& Bones,
	TConstArrayView<FCompactPoseBoneIndex> CompactIndices, const UE::UAF::FLODPose& Pose)
{
	FCompactPose Scratch;
	Scratch.SetBoneContainer(&Bones);
	for (int32 Index = 0; Index < CompactIndices.Num(); ++Index)
	{
		Scratch[CompactIndices[Index]] = Pose.LocalTransformsView[Index];
	}
	Workspace.Pose.InitPose(MoveTemp(Scratch));
}

template<typename WarpType>
bool EvaluateWarp(WarpType& Warp, FComponentSpacePoseContext& Workspace, TArray<FBoneTransform>& Transforms)
{
	Transforms.Reset();
	Warp.EvaluateSkeletalControl_AnyThread(Workspace, Transforms);
	if (!Transforms.IsEmpty())
	{
		Workspace.Pose.LocalBlendCSBoneTransforms(Transforms, FMath::Clamp(Warp.ActualAlpha, 0.f, 1.f));
	}
	return !Transforms.IsEmpty();
}

void RebaseWarpWorkspace(FCSPose<FCompactPose>& Workspace)
{
	const auto& Flags = Workspace.GetComponentSpaceFlags();
	const FCompactPose& Pose = Workspace.GetPose();
	for (int32 Index = Pose.GetNumBones() - 1; Index > 0; --Index)
	{
		const FCompactPoseBoneIndex Bone(Index);
		if (Flags[Bone])
		{
			Workspace.GetComponentSpaceTransform(Pose.GetParentBoneIndex(Bone));
			Workspace.ConvertBoneToLocalSpace(Bone);
		}
	}
}

void EndWarpWorkspace(FComponentSpacePoseContext& Workspace, TConstArrayView<FCompactPoseBoneIndex> CompactIndices,
	UE::UAF::FLODPose& Pose, bool bLocalWrites, bool bComponentWrites)
{
	if (!bLocalWrites && !bComponentWrites)
	{
		return;
	}
	const auto& Flags = Workspace.Pose.GetComponentSpaceFlags();
	for (int32 Index = 0; Index < CompactIndices.Num(); ++Index)
	{
		const FCompactPoseBoneIndex Bone = CompactIndices[Index];
		// Orientation edits component-space bones directly. A stride blend can also
		// change local-space bones, so keep the complete export when it ran.
		if (bLocalWrites || Flags[Bone])
		{
			Pose.LocalTransformsView[Index] = Workspace.Pose.GetLocalSpaceTransform(Bone);
		}
	}
}

void ApplySampleControls(const FStackSample& Sample, FAnimInstanceProxy& Proxy, const FBoneContainer& Bones,
	TConstArrayView<FCompactPoseBoneIndex> CompactIndices, UE::UAF::FLODPose& Pose,
	UE::Anim::FStackAttributeContainer& Attributes, bool bBatchWarp)
{
	for (int32 Index = Sample.Controls.Num() - 1; Index >= 0; --Index)
	{
		const FStackControl& Control = Sample.Controls[Index];
		if (!FAnimWeight::IsRelevant(Control.Node->ActualAlpha))
		{
			continue;
		}
		switch (Control.Type)
		{
		case EStackControl::CopyBone:
			ApplyCopyBone(*static_cast<FAnimNode_CopyBone*>(Control.Node), Bones, Pose);
			break;
		case EStackControl::ResetRoot:
			ApplySampleRootReset(FMath::Clamp(Control.Node->ActualAlpha, 0.f, 1.f), Bones, Pose);
			break;
		case EStackControl::Steering:
		{
			FComponentSpacePoseContext Channels(&Proxy);
			Channels.CustomAttributes.MoveFrom(Attributes);
			TArray<FBoneTransform> UnexpectedBoneWrites;
			static_cast<FAnimNode_Steering*>(Control.Node)->EvaluateSkeletalControl_AnyThread(Channels, UnexpectedBoneWrites);
			check(UnexpectedBoneWrites.IsEmpty());
			Attributes.MoveFrom(Channels.CustomAttributes);
			break;
		}
		case EStackControl::StrideWarp:
		case EStackControl::OrientationWarp:
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_StackWarpScratch);
			FComponentSpacePoseContext Workspace(&Proxy);
			TArray<FBoneTransform> Transforms;
			bool bInitialized = false;
			bool bLocalWrites = false;
			bool bComponentWrites = false;
			for (;;)
			{
				const FStackControl& Warp = Sample.Controls[Index];
				const bool bOrientation = Warp.Type == EStackControl::OrientationWarp;
				auto* Orientation = bOrientation ? static_cast<FAnimNode_OrientationWarping*>(Warp.Node) : nullptr;
				auto* Stride = bOrientation ? nullptr : static_cast<FAnimNode_StrideWarping*>(Warp.Node);
				if (FAnimWeight::IsRelevant(Warp.Node->ActualAlpha)
					&& (Orientation ? Orientation->IsValidToEvaluate(Proxy.GetSkeleton(), Bones)
						: Stride->IsValidToEvaluate(Proxy.GetSkeleton(), Bones)))
				{
					if (!bInitialized)
					{
						BeginWarpWorkspace(Workspace, Bones, CompactIndices, Pose);
						Workspace.CustomAttributes.MoveFrom(Attributes);
						bInitialized = true;
					}
					else if (bLocalWrites || bComponentWrites)
					{
						// Match the LocalToComponent boundary between the authored solvers
						// without packing the intermediate into SoA and unpacking it again.
						RebaseWarpWorkspace(Workspace.Pose);
						bLocalWrites = true;
					}
					bLocalWrites |= Orientation ? EvaluateWarp(*Orientation, Workspace, Transforms)
						: EvaluateWarp(*Stride, Workspace, Transforms);
					bComponentWrites |= bOrientation;
				}
				if (!bBatchWarp || Index == 0
					|| (Sample.Controls[Index - 1].Type != EStackControl::StrideWarp
						&& Sample.Controls[Index - 1].Type != EStackControl::OrientationWarp))
				{
					break;
				}
				--Index;
			}
			if (bInitialized)
			{
				EndWarpWorkspace(Workspace, CompactIndices, Pose, bLocalWrites || (bComponentWrites && !bBatchWarp), bComponentWrites);
				Attributes.MoveFrom(Workspace.CustomAttributes);
			}
			break;
		}
		}
	}
}

void BlendStackSample(UE::UAF::FLODPose& Accumulated, const UE::UAF::FLODPose& Incoming, const FBlendStackAnimPlayer& Player,
	FAnimationPoseData& AccumulatedChannels, const FAnimationPoseData& IncomingChannels, const FBoneContainer& BoneContainer,
	TConstArrayView<FCompactPoseBoneIndex> CompactIndices)
{
	using namespace UE::UAF;
	auto& Target = Accumulated.LocalTransformsView;
	const auto& Source = Incoming.LocalTransformsView;
	const int32 WeightCount = Player.GetBlendInWeightsNum();
	if (!WeightCount)
	{
		const float OldWeight = 1.f - Player.GetBlendInWeight();
		BlendOverwriteWithScale(Target, Target, OldWeight);
		BlendAddWithScale(Target, Source, 1.f - OldWeight);
		NormalizeRotations(Target);
		FBlendStackChannels::BlendWithPose(AccumulatedChannels, IncomingChannels, OldWeight);
		return;
	}

	TArray<float, TMemStackAllocator<>> SkeletonWeights;
	SkeletonWeights.SetNumUninitialized(WeightCount);
	Player.GetBlendInWeights(SkeletonWeights);
	TArray<float, TMemStackAllocator<>> CompactWeights;
	CompactWeights.SetNumUninitialized(CompactIndices.Num());
	for (int32 Bone = 0; Bone < CompactIndices.Num(); ++Bone)
	{
		const FCompactPoseBoneIndex Index = CompactIndices[Bone];
		const int32 SkeletonIndex = BoneContainer.GetSkeletonPoseIndexFromCompactPoseIndex(Index).GetInt();
		const float Weight = SkeletonWeights.IsValidIndex(SkeletonIndex) ? SkeletonWeights[SkeletonIndex] : 0.f;
		CompactWeights[Index.GetInt()] = Weight;
		if (FAnimationRuntime::IsFullWeight(Weight))
		{
			Target[Bone] = FTransform(Source[Bone]);
		}
		else if (FAnimationRuntime::HasWeight(Weight))
		{
			FTransform Blended = Target[Bone];
			Blended *= ScalarRegister(1.f - Weight);
			Blended.AccumulateWithShortestRotation(FTransform(Source[Bone]), ScalarRegister(Weight));
			Target[Bone] = Blended;
		}
	}
	NormalizeRotations(Target);
	FBlendStackChannels::BlendWithPosePerBone(AccumulatedChannels, IncomingChannels, CompactWeights);
}

bool EnsureUAFPoseMapping(FProject_JUAFBlendStackCache& Cache, FAnimInstanceProxy& Proxy, USkeletalMesh* Mesh,
	const FBoneContainer& Bones, int32 NumBones)
{
	using namespace UE::UAF;
	const int32 LOD = Proxy.GetLODLevel();
	if (Cache.Mesh.Get() != Mesh || Cache.Bones != &Bones || Cache.BoneSerial != Bones.GetSerialNumber() || Cache.LOD != LOD)
	{
		Cache.Reference = FDataRegistry::Get()->GetOrGenerateReferencePose(Mesh);
		Cache.CompactIndices.Reset();
		Cache.DecodePlans = {};
		if (!Cache.Reference.IsValid())
		{
			return false;
		}
		const auto& Reference = Cache.Reference.GetRef<UE::UAF::FReferencePose>();
		if (!Reference.IsValid())
		{
			return false;
		}
		const auto LODBones = Reference.GetLODBoneIndexToMeshBoneIndexMap(LOD);
		if (LODBones.IsEmpty() || LODBones.Num() != NumBones)
		{
			return false;
		}
		Cache.CompactIndices.Reserve(LODBones.Num());
		for (const FBoneIndexType Bone : LODBones)
		{
			const auto Skeleton = Bones.GetSkeletonPoseIndexFromMeshPoseIndex(FMeshPoseBoneIndex(Bone));
			const auto Compact = Skeleton.IsValid() ? Bones.GetCompactPoseIndexFromSkeletonPoseIndex(Skeleton) : FCompactPoseBoneIndex(INDEX_NONE);
			if (!Compact.IsValid())
			{
				return false;
			}
			Cache.CompactIndices.Add(Compact);
		}
		Cache.Mesh = Mesh;
		Cache.Bones = &Bones;
		Cache.BoneSerial = Bones.GetSerialNumber();
		Cache.LOD = LOD;
	}
	return true;
}

bool EnsureUAFAssetPoseMapping(FPoseContext& Output, TSharedPtr<FProject_JUAFBlendStackCache>& Cache)
{
	FAnimInstanceProxy& Proxy = *Output.AnimInstanceProxy;
	const USkeletalMeshComponent* Component = Proxy.GetSkelMeshComponent();
	USkeletalMesh* Mesh = Component ? Component->GetSkeletalMeshAsset() : nullptr;
	const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
	if (!Mesh || Mesh->IsCompiling() || Component->GetNetMode() == NM_DedicatedServer
		|| Bones.GetDisableRetargeting() || Bones.ShouldUseRawData() || Bones.ShouldUseSourceData())
	{
		return false;
	}
	if (!Cache || Cache->Owner != &Proxy)
	{
		Cache = MakeShared<FProject_JUAFBlendStackCache>();
		Cache->Owner = &Proxy;
	}
	return EnsureUAFPoseMapping(*Cache, Proxy, Mesh, Bones, Output.Pose.GetNumBones());
}

bool CanDecodeUAFSequence(const UAnimSequence* Sequence, const FAnimExtractContext& Extraction)
{
	return Sequence && Sequence->GetSkeleton() && !Sequence->IsValidAdditive()
		&& Sequence->GetSkeletonVirtualBoneGuid() == Sequence->GetSkeleton()->GetVirtualBoneGuid()
		&& !UE::UAF::FDecompressionTools::ShouldUseRawData(Sequence, Extraction);
}

FStackDecodePlans* GetCookedDecodePlans(FProject_JUAFBlendStackCache& Cache)
{
	return FPlatformProperties::RequiresCookedData() ? &Cache.DecodePlans : nullptr;
}

bool TryEvaluateUAFMeshSpaceAdditive(FPoseLink& Link, FPoseContext& Output, TSharedPtr<FProject_JUAFBlendStackCache>& Cache)
{
	using namespace UE::UAF;
	FAnimInstanceProxy& Proxy = *Output.AnimInstanceProxy;
	auto* Node = GetLinkedNode<FAnimNode_ApplyMeshSpaceAdditive>(Proxy, Link);
	const USkeletalMeshComponent* Component = Proxy.GetSkelMeshComponent();
	if (!Node || Node->bRootSpaceAdditive || !FAnimWeight::IsRelevant(Node->ActualAlpha)
		|| !Component || Component->GetNetMode() == NM_DedicatedServer || Output.ExpectsAdditivePose())
	{
		return false;
	}

	const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
	if (!Cache || Cache->Owner != &Proxy)
	{
		Cache = MakeShared<FProject_JUAFBlendStackCache>();
		Cache->Owner = &Proxy;
	}
	if (Cache->Bones != &Bones || Cache->BoneSerial != Bones.GetSerialNumber())
	{
		Cache->Bones = &Bones;
		Cache->BoneSerial = Bones.GetSerialNumber();
		Cache->CompactParentIndices.Reset();
		const int32 Count = Bones.GetCompactPoseNumBones();
		if (Count <= 0 || Count - 1 > TNumericLimits<FBoneIndexType>::Max())
		{
			return false;
		}
		Cache->CompactParentIndices.Reserve(Count);
		Cache->CompactParentIndices.Add(0); // The parent of the root is never read.
		for (int32 Index = 1; Index < Count; ++Index)
		{
			const int32 Parent = Bones.GetParentBoneIndex(FCompactPoseBoneIndex(Index)).GetInt();
			if (Parent < 0 || Parent >= Index)
			{
				Cache->CompactParentIndices.Reset();
				return false;
			}
			Cache->CompactParentIndices.Add(static_cast<FBoneIndexType>(Parent));
		}
	}
	if (Cache->CompactParentIndices.IsEmpty())
	{
		return false;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_MeshSpaceAdditive);
	FPoseContext Additive(Output, true);
	Node->Base.Evaluate(Output);
	Node->Additive.Evaluate(Additive);

#if !UE_BUILD_SHIPPING
	const bool bAudit = CVarProjectJUAFAdditiveAudit.GetValueOnAnyThread();
	FCompactPose StockPose;
	if (bAudit)
	{
		StockPose.CopyBonesFrom(Output.Pose);
		FBlendedCurve StockCurve;
		UE::Anim::FStackAttributeContainer StockAttributes;
		FAnimationPoseData StockData(StockPose, StockCurve, StockAttributes);
		const FAnimationPoseData AdditiveData(Additive);
		FAnimationRuntime::AccumulateAdditivePose(StockData, AdditiveData, Node->ActualAlpha, AAT_RotationOffsetMeshSpace);
		StockPose.NormalizeRotations();
	}
#endif
	// Compact poses already use contiguous transforms. Apply the UAF kernel in place.
	const auto BaseView = Output.Pose.GetMutableBones();
	BlendWithIdentityAndAccumulateMesh(BaseView, MakeArrayView(Additive.Pose.GetBones()),
		MakeArrayView(Cache->CompactParentIndices), Node->ActualAlpha);
	NormalizeRotations(BaseView);
	Output.Curve.Accumulate(Additive.Curve, Node->ActualAlpha);
	UE::Anim::Attributes::AccumulateAttributes(Additive.CustomAttributes, Output.CustomAttributes,
		Node->ActualAlpha, AAT_RotationOffsetMeshSpace);
#if !UE_BUILD_SHIPPING
	if (bAudit)
	{
		double MaxPosition = 0.0;
		double MaxAngle = 0.0;
		double MaxScale = 0.0;
		for (const FCompactPoseBoneIndex Bone : Output.Pose.ForEachBoneIndex())
		{
			const FTransform& A = Output.Pose[Bone];
			const FTransform& B = StockPose[Bone];
			const FQuat Delta = A.GetRotation().Inverse() * B.GetRotation();
			MaxPosition = FMath::Max(MaxPosition, FVector::Dist(A.GetTranslation(), B.GetTranslation()));
			MaxAngle = FMath::Max(MaxAngle, FMath::RadiansToDegrees(
				2.0 * FMath::Atan2(FVector(Delta.X, Delta.Y, Delta.Z).Size(), FMath::Abs(Delta.W))));
			MaxScale = FMath::Max(MaxScale, (A.GetScale3D() - B.GetScale3D()).GetAbsMax());
		}
		if (MaxPosition > 0.001 || MaxAngle > 0.01 || MaxScale > 0.0001)
		{
			UE_LOG(LogProjectJUAFSequence, Error, TEXT("AdditiveParity mismatch alpha=%f pos_cm=%f rot_deg=%f scale=%f"),
				Node->ActualAlpha, MaxPosition, MaxAngle, MaxScale);
			Output.Pose = MoveTemp(StockPose);
		}
		else if (!Cache->bTracedActor)
		{
			UE_LOG(LogProjectJUAFSequence, Display, TEXT("AdditiveParity pass alpha=%f pos_cm=%f rot_deg=%f scale=%f"),
				Node->ActualAlpha, MaxPosition, MaxAngle, MaxScale);
			Cache->bTracedActor = true;
		}
	}
#endif
	return true;
}

bool TryEvaluateUAFAssetPlayer(FPoseLink& Link, FPoseContext& Output, TSharedPtr<FProject_JUAFBlendStackCache>& Cache)
{
	using namespace UE::UAF;
	FAnimInstanceProxy& Proxy = *Output.AnimInstanceProxy;
	const auto* Player = GetLinkedNode<FAnimNode_SequencePlayer>(Proxy, Link);
	const auto* Evaluator = Player ? nullptr : GetLinkedNode<FAnimNode_SequenceEvaluator>(Proxy, Link);
	const FAnimNode_AssetPlayerBase* AssetPlayer = Player ? static_cast<const FAnimNode_AssetPlayerBase*>(Player) : Evaluator;
	const auto* Sequence = AssetPlayer ? Cast<UAnimSequence>(AssetPlayer->GetAnimAsset()) : nullptr;
	const FDeltaTimeRecord* Delta = AssetPlayer ? AssetPlayer->GetDeltaTimeRecord() : nullptr;
	if (!Sequence || !Delta || Output.ExpectsAdditivePose())
	{
		return false;
	}
	// A sequence evaluator's public time override returns the exposed input, not its evaluated (e.g. synced) time.
	const float Time = Evaluator ? Evaluator->FAnimNode_AssetPlayerBase::GetAccumulatedTime() : Player->GetAccumulatedTime();
	FAnimExtractContext Extraction(Time, Proxy.ShouldExtractRootMotion(), *Delta, AssetPlayer->IsLooping());
	if (!CanDecodeUAFSequence(Sequence, Extraction) || !EnsureUAFAssetPoseMapping(Output, Cache))
	{
		return false;
	}
	FLODPoseStack Pose;
	Pose.PrepareForLOD(Cache->Reference.GetRef<UE::UAF::FReferencePose>(), Cache->LOD, true, false);
	if (!DecodeSequenceBones(*Sequence, Extraction, Output.Pose.GetBoneContainer(), Pose, GetCookedDecodePlans(*Cache)))
	{
		return false;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_JobSequenceEvaluate);
	FAnimationPoseData Channels(Output);
	EvaluateSequenceChannels(*Sequence, Extraction, Channels);
	PublishPose(Pose, Cache->CompactIndices, Output.Pose);
#if WITH_EDITOR
	if (CVarProjectJUAFCompareSamples.GetValueOnAnyThread() != 0)
	{
		CompareSequenceSample(Link, *Sequence, Time, Output);
	}
#endif
	return true;
}

const FAnimTickRecord* FindBlendSpaceRecord(FAnimInstanceProxy& Proxy, const UBlendSpace& Asset, const FDeltaTimeRecord* Delta)
{
	const auto Matches = [&Asset, Delta](const FAnimTickRecord& Record)
	{
		return Record.SourceAsset == &Asset && Record.DeltaTimeRecord == Delta;
	};
	if (const auto* Record = Proxy.GetUngroupedActivePlayersRead().FindByPredicate(Matches))
	{
		return Record;
	}
	for (const auto& Group : Proxy.GetSyncGroupMapRead())
	{
		if (const auto* Record = Group.Value.ActivePlayers.FindByPredicate(Matches))
		{
			return Record;
		}
	}
	return nullptr;
}

bool TryEvaluateUAFJobBlendSpace(FPoseLink& Link, FPoseContext& Output, TSharedPtr<FProject_JUAFBlendStackCache>& Cache)
{
	using namespace UE::UAF;
	FAnimInstanceProxy& Proxy = *Output.AnimInstanceProxy;
	const auto* Player = GetLinkedNode<FAnimNode_BlendSpacePlayer>(Proxy, Link);
	const UBlendSpace* Asset = Player ? Player->GetBlendSpace() : nullptr;
	const FDeltaTimeRecord* Delta = Player ? Player->GetDeltaTimeRecord() : nullptr;
	if (!Asset || !Delta || Asset->IsValidAdditive() || Output.ExpectsAdditivePose())
	{
		return false;
	}
	const FAnimTickRecord* Record = FindBlendSpaceRecord(Proxy, *Asset, Delta);
	if (!Record && Proxy.GetMainInstanceProxy() && Proxy.GetMainInstanceProxy() != &Proxy)
	{
		Record = FindBlendSpaceRecord(*Proxy.GetMainInstanceProxy(), *Asset, Delta);
	}
	if (!Record || !Record->BlendSpace.BlendSampleDataCache || Record->BlendSpace.BlendSampleDataCache->IsEmpty())
	{
		return false;
	}

	const auto& LiveSamples = *Record->BlendSpace.BlendSampleDataCache;
	const auto& AssetSamples = Asset->GetBlendSamples();
	TArray<const UAnimSequence*, TInlineAllocator<8>> Sequences;
	TArray<FAnimExtractContext, TInlineAllocator<8>> Extractions;
	TArray<float, TInlineAllocator<8>> Weights;
	for (const FBlendSampleData& Live : LiveSamples)
	{
		if (!AssetSamples.IsValidIndex(Live.SampleDataIndex) || !Live.PerBoneBlendData.IsEmpty())
		{
			return false;
		}
		const auto& Sample = AssetSamples[Live.SampleDataIndex];
		const UAnimSequence* Sequence = Sample.Animation;
		if (!Sequence || Sample.bMirror)
		{
			return false;
		}
		const FAnimExtractContext Extraction(FMath::Clamp(Live.Time, 0.0f, Sequence->GetPlayLength()),
			Proxy.ShouldExtractRootMotion(), Live.DeltaTimeRecord, Player->IsLooping());
		if (!CanDecodeUAFSequence(Sequence, Extraction))
		{
			return false;
		}
		Sequences.Add(Sequence);
		Extractions.Add(Extraction);
		Weights.Add(Live.GetClampedWeight());
	}
	if (!EnsureUAFAssetPoseMapping(Output, Cache))
	{
		return false;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_JobBlendSpaceEvaluate);
	const auto& Reference = Cache->Reference.GetRef<UE::UAF::FReferencePose>();
	const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
	if (Sequences.Num() == 1 && Weights[0] == 1.0f)
	{
		FLODPoseStack Pose;
		Pose.PrepareForLOD(Reference, Cache->LOD, true, false);
		if (!DecodeSequenceBones(*Sequences[0], Extractions[0], Bones, Pose, GetCookedDecodePlans(*Cache)))
		{
			return false;
		}
		NormalizeRotations(Pose.LocalTransformsView);
		FBlendedCurve Curve;
		Curve.InitFrom(Output.Curve);
		UE::Anim::FStackAttributeContainer Attributes;
		FAnimationPoseData Channels(Output.Pose, Curve, Attributes);
		EvaluateSequenceChannels(*Sequences[0], Extractions[0], Channels);
		Output.Curve.MoveFrom(Curve);
		const UE::Anim::FStackAttributeContainer* Sources[] = { &Attributes };
		UE::Anim::Attributes::BlendAttributes(Sources, MakeArrayView(Weights), Output.CustomAttributes);
		PublishPose(Pose, Cache->CompactIndices, Output.Pose);
		return true;
	}
	TArray<FLODPoseStack, TInlineAllocator<8>> Poses;
	Poses.SetNum(Sequences.Num());
	for (int32 Index = 0; Index < Sequences.Num(); ++Index)
	{
		Poses[Index].PrepareForLOD(Reference, Cache->LOD, true, false);
		if (!DecodeSequenceBones(*Sequences[Index], Extractions[Index], Bones, Poses[Index], GetCookedDecodePlans(*Cache)))
		{
			return false;
		}
	}

	TArray<FBlendedCurve, TInlineAllocator<8>> Curves;
	TArray<UE::Anim::FStackAttributeContainer, TInlineAllocator<8>> Attributes;
	TArray<const FBlendedCurve*, TInlineAllocator<8>> CurvePtrs;
	TArray<const UE::Anim::FStackAttributeContainer*, TInlineAllocator<8>> AttributePtrs;
	Curves.SetNum(Sequences.Num());
	Attributes.SetNum(Sequences.Num());
	auto& Accumulated = Poses[0].LocalTransformsView;
	BlendOverwriteWithScale(Accumulated, Accumulated, Weights[0]);
	for (int32 Index = 0; Index < Sequences.Num(); ++Index)
	{
		Curves[Index].InitFrom(Output.Curve);
		FAnimationPoseData Channels(Output.Pose, Curves[Index], Attributes[Index]);
		EvaluateSequenceChannels(*Sequences[Index], Extractions[Index], Channels);
		CurvePtrs.Add(&Curves[Index]);
		AttributePtrs.Add(&Attributes[Index]);
		if (Index > 0)
		{
			BlendAddWithScale(Accumulated, Poses[Index].LocalTransformsView, Weights[Index]);
		}
	}
	NormalizeRotations(Accumulated);
	::BlendCurves(CurvePtrs, Weights, Output.Curve);
	UE::Anim::Attributes::BlendAttributes(AttributePtrs, Weights, Output.CustomAttributes);
	PublishPose(Poses[0], Cache->CompactIndices, Output.Pose);
	return true;
}

struct FSlotPoseSample
{
	const UAnimMontage* Montage = nullptr;
	const UAnimSequence* Sequence = nullptr;
	FAnimExtractContext MontageTime;
	FAnimExtractContext SequenceTime;
	float Weight = 0.0f;
	FBlendedCurve Curve;
	UE::Anim::FStackAttributeContainer Attributes;
};

#if !UE_BUILD_SHIPPING
void AuditSlotPose(FAnimInstanceProxy& Proxy, const FName SlotName, const FAnimationPoseData& Base,
	const FSlotNodeWeightInfo& Weights, const UAnimMontage& Montage, FProject_JUAFBlendStackCache& Cache, FPoseContext& Output)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_SlotAudit);
	FPoseContext Reference(Output);
	FAnimationPoseData ReferenceData(Reference);
	Proxy.SlotEvaluatePose(SlotName, Base, Weights.SourceWeight, ReferenceData, Weights.SlotNodeWeight, Weights.TotalNodeWeight);
	double MaxLocation = 0.0;
	double MaxRotation = 0.0;
	double MaxScale = 0.0;
	for (const FCompactPoseBoneIndex Bone : Output.Pose.ForEachBoneIndex())
	{
		const FTransform& A = Output.Pose[Bone];
		const FTransform& B = Reference.Pose[Bone];
		const FQuat D = A.GetRotation().Inverse() * B.GetRotation();
		MaxLocation = FMath::Max(MaxLocation, FVector::Dist(A.GetTranslation(), B.GetTranslation()));
		MaxRotation = FMath::Max(MaxRotation, FMath::RadiansToDegrees(2.0 * FMath::Atan2(FVector(D.X, D.Y, D.Z).Size(), FMath::Abs(D.W))));
		MaxScale = FMath::Max(MaxScale, (A.GetScale3D() - B.GetScale3D()).GetAbsMax());
	}
	float MaxCurve = 0.0f;
	bool bSameCurves = true;
	UE::Anim::FNamedValueArrayUtils::Union(static_cast<const FBlendedCurve&>(Output.Curve), static_cast<const FBlendedCurve&>(Reference.Curve),
		[&](const UE::Anim::FCurveElement& A, const UE::Anim::FCurveElement& B, UE::Anim::ENamedValueUnionFlags Flags)
		{
			bSameCurves &= EnumHasAllFlags(Flags, UE::Anim::ENamedValueUnionFlags::ValidArg0 | UE::Anim::ENamedValueUnionFlags::ValidArg1);
			MaxCurve = FMath::Max(MaxCurve, FMath::Abs(A.Value - B.Value));
		});
	const bool bParity = MaxLocation <= 0.001 && MaxRotation <= 0.01 && MaxScale <= 0.0001
		&& MaxCurve <= 0.0001f && bSameCurves && Output.CustomAttributes == Reference.CustomAttributes;
	if (!bParity)
	{
		UE_LOG(LogProjectJUAFSequence, Error, TEXT("SlotParity mismatch slot=%s montage=%s pos_cm=%f rot_deg=%f scale=%f curve=%f attrs=%d"),
			*SlotName.ToString(), *Montage.GetName(), MaxLocation, MaxRotation, MaxScale, MaxCurve,
			Output.CustomAttributes == Reference.CustomAttributes);
		Output.Pose = MoveTemp(Reference.Pose);
		Output.Curve = MoveTemp(Reference.Curve);
		Output.CustomAttributes.MoveFrom(Reference.CustomAttributes);
	}
	else if (Cache.LastAuditedMontage.Get() != &Montage)
	{
		UE_LOG(LogProjectJUAFSequence, Display, TEXT("SlotParity pass slot=%s montage=%s lod=%d"),
			*SlotName.ToString(), *Montage.GetName(), Cache.LOD);
		Cache.LastAuditedMontage = &Montage;
	}
}
#endif

bool TryEvaluateUAFMontageSlot(FPoseLink& Link, FPoseContext& Output, TSharedPtr<FProject_JUAFBlendStackCache>& Cache)
{
	using namespace UE::UAF;
	FAnimInstanceProxy& Proxy = *Output.AnimInstanceProxy;
	auto* Slot = GetLinkedNode<FAnimNode_Slot>(Proxy, Link);
	if (!Slot || Output.ExpectsAdditivePose() || !Cast<UProject_JCharacterAnimInstance>(Proxy.GetAnimInstanceObject()))
	{
		return false;
	}
	const auto& MontageStates = static_cast<const FProject_JCharacterAnimInstanceProxy&>(Proxy).GetPresentationMontages();
	if (MontageStates.IsEmpty())
	{
		return false;
	}
	FSlotNodeWeightInfo Weights;
	Proxy.GetSlotWeight(Slot->SlotName, Weights.SlotNodeWeight, Weights.SourceWeight, Weights.TotalNodeWeight);
	if (!FAnimWeight::IsRelevant(Weights.SlotNodeWeight) || !FAnimWeight::IsRelevant(Weights.TotalNodeWeight))
	{
		return false;
	}

	TArray<FSlotPoseSample, TInlineAllocator<4>> Samples;
	for (const FMontageEvaluationState& State : MontageStates)
	{
		const UAnimMontage* Montage = State.Montage.Get();
		if (!Montage)
		{
			return false;
		}
		if (!Montage->IsValidSlot(Slot->SlotName))
		{
			continue;
		}
		const FAnimTrack* Track = Montage->GetAnimationData(Slot->SlotName);
		if (!Track || State.ActiveBlendProfile || Track->IsAdditive())
		{
			return false;
		}
		const float TrackTime = FMath::Clamp(State.MontagePosition, 0.f, Track->GetLength());
		const FAnimSegment* Segment = Track->GetSegmentAtTime(TrackTime);
		float SequenceTime = 0.0f;
		const UAnimSequence* Sequence = Segment && Segment->IsValid()
			? Cast<UAnimSequence>(Segment->GetAnimationData(TrackTime, SequenceTime)) : nullptr;
		if (!Sequence)
		{
			return false;
		}
		FSlotPoseSample& Sample = Samples.AddDefaulted_GetRef();
		Sample.Montage = Montage;
		Sample.Sequence = Sequence;
		const bool bRootMotion = Montage->HasRootMotion() && Proxy.GetRootMotionMode() != ERootMotionMode::NoRootMotionExtraction;
		Sample.MontageTime = FAnimExtractContext(State.MontagePosition, bRootMotion, State.DeltaTimeRecord);
		Sample.MontageTime.InterpolationOverride = Proxy.GetInterpolationOverride();
		Sample.SequenceTime = Sample.MontageTime;
		Sample.SequenceTime.CurrentTime = SequenceTime;
		Sample.SequenceTime.DeltaTimeRecord.SetPrevious(SequenceTime - State.DeltaTimeRecord.Delta);
		Sample.SequenceTime.bExtractRootMotion &= Sequence->HasRootMotion();
		Sample.SequenceTime.bLooping = Segment->LoopingCount > 1;
		if (!CanDecodeUAFSequence(Sequence, Sample.SequenceTime))
		{
			return false;
		}
		Sample.Weight = State.BlendInfo.GetBlendedValue();
		if (Weights.TotalNodeWeight > 1.f + ZERO_ANIMWEIGHT_THRESH)
		{
			Sample.Weight /= Weights.TotalNodeWeight;
		}
	}
	if (Samples.IsEmpty() || !EnsureUAFAssetPoseMapping(Output, Cache))
	{
		return false;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_SlotEvaluate);
	// The shared value ends before the per-instance Sequencer mixer. No graph
	// source, additive layer, audit, or partially blended slot may be skipped.
	auto EvaluateSlot = [&]() -> bool
	{
		const auto& Reference = Cache->Reference.GetRef<UE::UAF::FReferencePose>();
		const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
		TArray<FLODPoseStack, TInlineAllocator<4>> Poses;
		Poses.SetNum(Samples.Num());
		for (int32 Index = 0; Index < Samples.Num(); ++Index)
		{
			FSlotPoseSample& Sample = Samples[Index];
			Poses[Index].PrepareForLOD(Reference, Cache->LOD, true, false);
			if (!DecodeSequenceBones(*Sample.Sequence, Sample.SequenceTime, Bones, Poses[Index], GetCookedDecodePlans(*Cache)))
			{
				return false;
			}
		}

		// Evaluate the source only once. A late incompatible sample has already fallen
		// back above, before touching any stateful source controls or writing attributes.
		FPoseContext Base(Output);
		const float BaseWeight = FMath::Clamp(Weights.SourceWeight, 0.f, 1.f);
		const bool bIncludeBase = BaseWeight > ZERO_ANIMWEIGHT_THRESH;
		if (bIncludeBase)
		{
			Slot->Source.Evaluate(Base);
		}
		TArray<const FBlendedCurve*, TInlineAllocator<8>> Curves;
		TArray<const UE::Anim::FStackAttributeContainer*, TInlineAllocator<8>> Attributes;
		TArray<float, TInlineAllocator<8>> BlendWeights;
		for (FSlotPoseSample& Sample : Samples)
		{
			Sample.Curve.InitFrom(Bones);
			FAnimationPoseData SequenceChannels(Output.Pose, Sample.Curve, Sample.Attributes);
			EvaluateSequenceChannels(*Sample.Sequence, Sample.SequenceTime, SequenceChannels);
			FBlendedCurve MontageCurve;
			MontageCurve.InitFrom(Bones);
			Sample.Montage->EvaluateCurveData(MontageCurve, Sample.MontageTime);
			Sample.Curve.Combine(MontageCurve);
			Curves.Add(&Sample.Curve);
			Attributes.Add(&Sample.Attributes);
			BlendWeights.Add(Sample.Weight);
		}
		auto& Accumulated = Poses[0].LocalTransformsView;
		BlendOverwriteWithScale(Accumulated, Accumulated, BlendWeights[0]);
		for (int32 Index = 1; Index < Poses.Num(); ++Index)
		{
			BlendAddWithScale(Accumulated, Poses[Index].LocalTransformsView, BlendWeights[Index]);
		}
		if (bIncludeBase)
		{
			FLODPoseStack BasePose;
			BasePose.PrepareForLOD(Reference, Cache->LOD, false, false);
			for (int32 Index = 0; Index < Cache->CompactIndices.Num(); ++Index)
			{
				BasePose.LocalTransformsView[Index] = Base.Pose[Cache->CompactIndices[Index]];
			}
			BlendAddWithScale(Accumulated, BasePose.LocalTransformsView, BaseWeight);
			Curves.Add(&Base.Curve);
			Attributes.Add(&Base.CustomAttributes);
			BlendWeights.Add(BaseWeight);
		}
		if (BlendWeights.Num() > 1)
		{
			NormalizeRotations(Accumulated);
		}
		::BlendCurves(Curves, BlendWeights, Output.Curve);
		UE::Anim::Attributes::BlendAttributes(Attributes, BlendWeights, Output.CustomAttributes);
		PublishPose(Poses[0], Cache->CompactIndices, Output.Pose);
#if !UE_BUILD_SHIPPING
		if (CVarProjectJUAFSlotAudit.GetValueOnAnyThread())
		{
			const FAnimationPoseData BaseData(Base);
			AuditSlotPose(Proxy, Slot->SlotName, BaseData, Weights, *Samples[0].Montage, *Cache, Output);
		}
#endif
		return true;
	};
	auto& Shared = static_cast<FProject_JCharacterAnimInstanceProxy&>(Proxy).GetCrowdPoseInput();
	const bool bPureSlot = Shared.HasTicket() && Samples.Num() == 1 && MontageStates.Num() == 1 &&
		Samples[0].Weight == 1.f && Weights.SourceWeight == 0.f && Weights.SlotNodeWeight == 1.f &&
		Weights.TotalNodeWeight == 1.f && MontageStates[0].bIsPlaying && MontageStates[0].bIsActive &&
		!Proxy.GetInterpolationOverride().IsSet() && Output.Pose.GetBoneContainer().GetCurveFilter().IsEmpty()
#if !UE_BUILD_SHIPPING
		&& !CVarProjectJUAFSlotAudit.GetValueOnAnyThread() && !CVarProjectJUAFDecodeAudit.GetValueOnAnyThread()
#endif
		;
	if (!(bPureSlot ? Shared.Evaluate(Link.LinkID, Output, Samples[0].MontageTime, EvaluateSlot) : EvaluateSlot()))
		return false;
	if (const auto* Mixer = IAnimGraphRuntime_SequencerMixerTargetConnector::Get())
	{
		Mixer->ApplySequencerMixedPose(Output, Slot->SlotName);
	}
	return true;
}

bool TryEvaluateUAFBlendStack(FPoseLink& Link, FPoseContext& Output, TSharedPtr<FProject_JUAFBlendStackCache>& Cache)
{
	using namespace UE::UAF;
	const int32 Mode = CVarProjectJUAFBlendStack.GetValueOnAnyThread();
	if (Mode <= 0 || Output.ExpectsAdditivePose())
	{
		return false;
	}
	static const IConsoleVariable* BlendStackEnabled = IConsoleManager::Get().FindConsoleVariable(TEXT("a.AnimNode.BlendStack.Enable"));
	if (BlendStackEnabled && !BlendStackEnabled->GetBool())
	{
		return false;
	}

	FAnimInstanceProxy& Proxy = *Output.AnimInstanceProxy;
	auto* Stack = GetLinkedNode<FAnimNode_BlendStack>(Proxy, Link);
	if (!Stack || Stack != Link.GetLinkNode() || Stack->AnimPlayers.IsEmpty()
		|| Stack->AnimPlayers.Num() > FMath::Max(1, Stack->GetMaxActiveBlends()))
	{
		// Stock evaluation owns overflow, including storage of the collapsed outgoing pose.
		return false;
	}
	if (Mode == 2 && Stack->AnimPlayers.Num() == 1)
	{
		return false;
	}

	const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
	const USkeletalMeshComponent* Component = Proxy.GetSkelMeshComponent();
	USkeletalMesh* Mesh = Component ? Component->GetSkeletalMeshAsset() : nullptr;
	if (!Mesh || Mesh->IsCompiling() || Component->GetNetMode() == NM_DedicatedServer
		|| Bones.GetDisableRetargeting() || Bones.ShouldUseRawData() || Bones.ShouldUseSourceData())
	{
		return false;
	}
	if (!Cache || Cache->Owner != &Proxy || Cache->Layouts.Num() != Stack->PerSampleGraphPoseLinks.Num())
	{
		Cache = MakeShared<FProject_JUAFBlendStackCache>();
		Cache->Owner = &Proxy;
		Cache->Layouts.SetNum(Stack->PerSampleGraphPoseLinks.Num());
	}

	TArray<FStackSample, TInlineAllocator<8>> Samples;
	for (int32 Index = Stack->AnimPlayers.Num() - 1; Index >= 0; --Index)
	{
		FBlendStackAnimPlayer& Player = Stack->AnimPlayers[Index];
		if (Player.IsPostponed())
		{
			if (Samples.IsEmpty())
			{
				return false;
			}
			continue;
		}
		const UAnimSequence* Sequence = Cast<UAnimSequence>(Player.GetAnimationAsset());
		const FAnimNode_AssetPlayerBase* AssetPlayer = Player.GetAssetPlayerNode();
		const FDeltaTimeRecord* Delta = AssetPlayer ? AssetPlayer->GetDeltaTimeRecord() : nullptr;
		if (!Delta || !Sequence || !Sequence->GetSkeleton() || Sequence->IsValidAdditive() || Player.HasValidPoseContext()
			|| Player.GetMirror() || Player.OverrideCurve.Num() != 0
			|| Sequence->GetSkeletonVirtualBoneGuid() != Sequence->GetSkeleton()->GetVirtualBoneGuid())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_StackUnsupportedAsset);
			return false;
		}
		FStackSample& Sample = Samples.AddDefaulted_GetRef();
		Sample.Sequence = Sequence;
		Sample.Player = &Player;
		Sample.Extraction = FAnimExtractContext(Player.GetAccumulatedTime(), Proxy.ShouldExtractRootMotion(), *Delta, Player.IsLooping());
		if (FDecompressionTools::ShouldUseRawData(Sequence, Sample.Extraction))
		{
			return false;
		}
		const int32 LinkIndex = Player.GetPoseLinkIndex();
		if (!Stack->PerSampleGraphPoseLinks.IsEmpty() && LinkIndex != INDEX_NONE)
		{
			if (!Cache->Layouts.IsValidIndex(LinkIndex))
			{
				return false;
			}
			auto& Layout = Cache->Layouts[LinkIndex];
			if (!Layout.bResolved)
			{
				Layout.bSupported = ResolveSampleControls(Stack->PerSampleGraphPoseLinks[LinkIndex], Layout.Controls, Proxy);
				Layout.bResolved = true;
			}
			if (!Layout.bSupported)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_StackUnsupportedSampleGraph);
				return false;
			}
			Sample.Controls = Layout.Controls;
			for (const FStackControl& Control : Sample.Controls)
			{
				if (Control.Type == EStackControl::CopyBone && FAnimWeight::IsRelevant(Control.Node->ActualAlpha)
					&& static_cast<const FAnimNode_CopyBone*>(Control.Node)->ControlSpace != BCS_ComponentSpace)
				{
					return false;
				}
			}
		}
	}
	if (Mode == 2 && Samples.Num() < 2)
	{
		return false;
	}

	if (!EnsureUAFPoseMapping(*Cache, Proxy, Mesh, Bones, Output.Pose.GetNumBones()))
	{
		return false;
	}
	const int32 LOD = Cache->LOD;
	const auto& Reference = Cache->Reference.GetRef<UE::UAF::FReferencePose>();
	const auto& CompactIndices = Cache->CompactIndices;

	// Stage all bone decoding before invoking stateful steering. An unavailable clip can
	// still fall back here without advancing a spring or publishing a partial result.
	TArray<FLODPoseStack, TInlineAllocator<8>> Poses;
	Poses.SetNum(Samples.Num());
	// Editor compression payloads and retarget modes may be edited live. Cache only
	// cooked data, and invalidate the plans with the required-bones / LOD mapping.
	FStackDecodePlans* Plans = FPlatformProperties::RequiresCookedData() && Mode == 3 ? &Cache->DecodePlans : nullptr;
	for (int32 Index = 0; Index < Samples.Num(); ++Index)
	{
		Poses[Index].PrepareForLOD(Reference, LOD, true, false);
		if (!DecodeSequenceBones(*Samples[Index].Sequence, Samples[Index].Extraction, Bones, Poses[Index], Plans))
		{
			return false;
		}
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_StackFused);
	FAnimationPoseData AccumulatedChannels(Output);
	EvaluateSequenceChannels(*Samples[0].Sequence, Samples[0].Extraction, AccumulatedChannels);
	ApplySampleControls(Samples[0], Proxy, Bones, CompactIndices, Poses[0], Output.CustomAttributes, Mode == 3);
	if (Samples.Num() > 1)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_StackMultiSample);
		FCompactPose MetadataOnly;
		MetadataOnly.SetBoneContainer(&Bones);
		MetadataOnly.MoveBones().Reset();
		FAnimationPoseData BlendChannels(MetadataOnly, Output.Curve, Output.CustomAttributes);
		for (int32 Index = 1; Index < Samples.Num(); ++Index)
		{
			FBlendedCurve Curve;
			Curve.InitFrom(Output.Curve);
			UE::Anim::FStackAttributeContainer Attributes;
			FAnimationPoseData Incoming(Output.Pose, Curve, Attributes);
			const FStackSample& Sample = Samples[Index];
			EvaluateSequenceChannels(*Sample.Sequence, Sample.Extraction, Incoming);
			ApplySampleControls(Sample, Proxy, Bones, CompactIndices, Poses[Index], Attributes, Mode == 3);
			BlendStackSample(Poses[0], Poses[Index], *Sample.Player, BlendChannels, Incoming, Bones, CompactIndices);
		}
	}
	PublishPose(Poses[0], CompactIndices, Output.Pose);
	static const bool bTraceCrowdActors = FParse::Param(FCommandLine::Get(), TEXT("ProjectJRenderedCrowdFixture"));
	if (bTraceCrowdActors && !Cache->bTracedActor)
	{
		UE_LOG(LogProjectJUAFSequence, Display, TEXT("ProjectJ_UAF_Actor %p"), Component);
		Cache->bTracedActor = true;
	}
	return true;
}
}
#endif

void FProject_JAnimNode_UAFSequenceSample::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
#if PROJECT_J_WITH_UAF_LOCOMOTION
	BlendStackCache.Reset();
#endif
	Source.Initialize(Context);
}

void FProject_JAnimNode_UAFSequenceSample::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
#if PROJECT_J_WITH_UAF_LOCOMOTION
	BlendStackCache.Reset();
#endif
	Source.CacheBones(Context);
}

void FProject_JAnimNode_UAFSequenceSample::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	Source.Update(Context);
}

void FProject_JAnimNode_UAFSequenceSample::Evaluate_AnyThread(FPoseContext& Output)
{
#if PROJECT_J_WITH_UAF_LOCOMOTION
	if (bBlendStackOutput)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_StackEvaluate);
		if (!TryEvaluateUAFBlendStack(Source, Output, BlendStackCache))
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_StackLegacy);
			Source.Evaluate(Output);
		}
		return;
	}
	if (bMeshSpaceAdditiveOutput)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_MeshSpaceAdditiveEvaluate);
		if (CVarProjectJUAFBlendStack.GetValueOnAnyThread() != 3
			|| !CVarProjectJUAFMeshSpaceAdditive.GetValueOnAnyThread()
			|| !TryEvaluateUAFMeshSpaceAdditive(Source, Output, BlendStackCache))
		{
			Source.Evaluate(Output);
		}
		return;
	}
	if (bMontageSlotOutput || bJobAnimationOutput)
	{
		if (CVarProjectJUAFBlendStack.GetValueOnAnyThread() == 3
			&& (bMontageSlotOutput ? TryEvaluateUAFMontageSlot(Source, Output, BlendStackCache)
				: (TryEvaluateUAFAssetPlayer(Source, Output, BlendStackCache)
					|| TryEvaluateUAFJobBlendSpace(Source, Output, BlendStackCache))))
		{
			return;
		}
		Source.Evaluate(Output);
		return;
	}
#if WITH_EDITOR
	if (TryEvaluateUAFSequence(Source, Output))
	{
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_UAF_LegacySequenceSample);
#endif
#endif
	Source.Evaluate(Output);
}

void FProject_JAnimNode_UAFSequenceSample::GatherDebugData(FNodeDebugData& DebugData)
{
	Source.GatherDebugData(DebugData);
}
