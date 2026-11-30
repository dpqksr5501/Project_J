#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequence.h"
#include "Animation/AnimationPoseData.h"
#include "BoneContainer.h"
#include "DataRegistry.h"
#include "Engine/SkeletalMesh.h"
#include "EvaluationVM/EvaluationVM.h"
#include "Factory/AnimGraphFactory.h"
#include "Factory/AnimNextFactoryParams.h"
#include "GenerationTools.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "Graph/AnimNextGraphInstance.h"
#include "InstanceTaskContext.h"
#include "Misc/AutomationTest.h"
#include "Misc/MemStack.h"
#include "TraitCore/TraitStackBinding.h"
#include "TraitInterfaces/IEvaluate.h"
#include "TraitInterfaces/ITimeline.h"
#include "TraitInterfaces/IUpdate.h"
#include "Traits/SequencePlayerTraitData.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJUAFSpellbladeSequencePoseTest,
	"ProjectJ.Animation.UAF.SpellbladeSequencePose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJUAFSpellbladeSequencePoseTest::RunTest(const FString&)
{
	using namespace UE::UAF;
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr,
		TEXT("/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader.SK_Spellblade_Leader"));
	if (!TestNotNull(TEXT("Spellblade source mesh"), Mesh))
	{
		return false;
	}

	const FDataHandle Reference = FDataRegistry::Get()->GetOrGenerateReferencePose(Mesh);
	const UE::UAF::FReferencePose& ReferencePose = Reference.GetRef<UE::UAF::FReferencePose>();
	struct FSample
	{
		const TCHAR* Path;
		float StartTime;
	};
	// Actual idle, start and landing choices in the Spellblade ABP baseline.
	const FSample Samples[] = {
		{ TEXT("/Game/Characters/Mannequins/Animations/Locomotion/Idle/M_Relaxed_Stand_Idle_Loop.M_Relaxed_Stand_Idle_Loop"), 0.25f },
		{ TEXT("/Game/Characters/Mannequins/Animations/Locomotion/Run/M_Neutral_Run_Start_F_Lfoot.M_Neutral_Run_Start_F_Lfoot"), 0.15f },
		{ TEXT("/Game/Characters/Mannequins/Animations/Locomotion/Run/M_Neutral_Run_Stop_F_Lfoot.M_Neutral_Run_Stop_F_Lfoot"), 0.30f },
		{ TEXT("/Game/Characters/Mannequins/Animations/Locomotion/Sprint/M_Neutral_Sprint_Stop_F_Rfoot.M_Neutral_Sprint_Stop_F_Rfoot"), 0.30f },
		{ TEXT("/Game/Characters/Mannequins/Animations/Locomotion/Jump/M_Neutral_Jump_F_Land_Run_Heavy_Rfoot.M_Neutral_Jump_F_Land_Run_Heavy_Rfoot"), 0.983f },
	};
	const FName ProbeBones[] = { TEXT("root"), TEXT("pelvis"), TEXT("foot_l"), TEXT("foot_r"), TEXT("hand_r") };
	FAnimNextFactoryParams SequenceLayout;
	SequenceLayout.AddTraitStruct<FSequencePlayerData>(ETraitVariableMapping::All, 0);
	const UUAFAnimGraph* Graph = FAnimGraphFactory::BuildGraph(SequenceLayout.GetBuilder());
	if (!TestNotNull(TEXT("Shared UAF sequence graph builds"), Graph))
	{
		return false;
	}

	for (const FSample& Sample : Samples)
	{
		UAnimSequence* Sequence = LoadObject<UAnimSequence>(nullptr, Sample.Path);
		if (!TestNotNull(Sample.Path, Sequence) || !TestTrue(TEXT("Authored start time is in range"), Sample.StartTime < Sequence->GetPlayLength()))
		{
			return false;
		}
		const bool bHadCompressedData = Sequence->IsCompressedDataValid();
		Sequence->WaitOnExistingCompression();
		if (!Sequence->IsCompressedDataValid())
		{
			Sequence->CacheDerivedDataForCurrentPlatform();
		}
		const bool bHasCompressedData = Sequence->IsCompressedDataValid();
		const bool bVirtualBonesMatch = Sequence->GetSkeletonVirtualBoneGuid() == Sequence->GetSkeleton()->GetVirtualBoneGuid();
		AddInfo(FString::Printf(TEXT("%s compressed data on load: %d, after wait: %d, virtual-bone GUID match: %d"),
			*Sequence->GetName(), bHadCompressedData, bHasCompressedData, bVirtualBonesMatch));
		if (!TestTrue(TEXT("Compressed sequence and matching virtual bones are available"), bHasCompressedData && bVirtualBonesMatch))
		{
			return false;
		}

		// The factory caches graph layout. Animation asset and start time belong to this instance.
		FAnimNextFactoryParams Parameters = SequenceLayout;
		Parameters.AddInitializeTask([Sequence, StartTime = Sample.StartTime](const FInstanceTaskContext& Context)
		{
			Context.AccessVariablesStruct<FSequencePlayerData>([Sequence, StartTime](FSequencePlayerData& Player)
			{
				Player.AnimSequence = Sequence;
				Player.StartPosition = StartTime;
				Player.LoopMode = EAnimAssetLoopMode::ForceNonLoop;
			});
		});
		const TSharedPtr<FAnimNextGraphInstance> Instance = Graph->AllocateInstance({}, MoveTemp(Parameters));
		if (!TestTrue(TEXT("UAF sequence graph allocates"), Instance && Instance->IsValid()))
		{
			return false;
		}

		float ExpectedTime = Sample.StartTime;
		for (const float DeltaTime : {0.f, 1.f / 60.f})
		{
			FUpdateGraphContext UpdateContext(*Instance, DeltaTime);
			UpdateGraph(UpdateContext);
			ExpectedTime = FMath::Clamp(ExpectedTime + DeltaTime * Sequence->RateScale, 0.f, Sequence->GetPlayLength());
			const FExecutionContext Execution(*Instance);
			FTraitStackBinding Stack;
			TTraitBinding<ITimeline> Timeline;
			FTimelineState TimelineState;
			if (!TestTrue(TEXT("UAF exposes the active sequence timeline"), Execution.GetStack(Instance->GetGraphRootPtr(), Stack)
				&& Stack.GetInterface(Timeline) && Timeline.GetState(Execution, TimelineState)))
			{
				return false;
			}
			TestEqual(TEXT("UAF uses this instance's clip"), TimelineState.GetDebugName(), Sequence->GetFName());
			TestTrue(FString::Printf(TEXT("%s expected playhead %.6f, got %.6f"), *Sequence->GetName(), ExpectedTime, TimelineState.GetPosition()),
				FMath::IsNearlyEqual(TimelineState.GetPosition(), ExpectedTime));

			for (const int32 LOD : {0, 1})
			{
				FMemMark Mark(FMemStack::Get());
				TArray<FBoneIndexType> RequiredBones(ReferencePose.GetLODBoneIndexToMeshBoneIndexMap(LOD));
				if (!TestTrue(TEXT("Spellblade LOD has required bones"), !RequiredBones.IsEmpty()))
				{
					return false;
				}
				RequiredBones.Sort();
				FBoneContainer Bones;
				Bones.InitializeTo(RequiredBones, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::None), *Mesh);
				const FEvaluationProgram Program = EvaluateGraph(FEvaluateGraphContext(*Instance, ReferencePose, LOD));
				FEvaluationVM VM(EEvaluationFlags::All, ReferencePose, LOD);
				Program.Execute(VM);
				TUniquePtr<FKeyframeState> Keyframe;
				if (!TestTrue(TEXT("UAF emits a keyframe"), VM.PopValue(KEYFRAME_STACK_NAME, Keyframe) && Keyframe.IsValid()))
				{
					return false;
				}
				TArray<FTransform> UAFPose = Mesh->GetRefSkeleton().GetRefBonePose();
				FGenerationTools::RemapPose(Keyframe->Pose, UAFPose);
				FCompactPose SequencePose;
				SequencePose.SetBoneContainer(&Bones);
				FBlendedCurve Curves;
				Curves.InitFrom(Bones);
				UE::Anim::FStackAttributeContainer Attributes;
				FAnimationPoseData PoseData(SequencePose, Curves, Attributes);
				Sequence->GetAnimationPose(PoseData, FAnimExtractContext(double(ExpectedTime), true));

				for (FName Bone : ProbeBones)
				{
					const int32 BoneIndex = Mesh->GetRefSkeleton().FindBoneIndex(Bone);
					if (!TestTrue(FString::Printf(TEXT("LOD%d includes %s"), LOD, *Bone.ToString()), RequiredBones.Contains(BoneIndex)))
					{
						return false;
					}
					const FTransform& Expected = SequencePose[Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(BoneIndex))];
					const FTransform& Actual = UAFPose[BoneIndex];
					const double PositionError = FVector::Dist(Actual.GetTranslation(), Expected.GetTranslation());
					const double RotationError = FMath::RadiansToDegrees(Actual.GetRotation().AngularDistance(Expected.GetRotation()));
					TestTrue(FString::Printf(TEXT("%s LOD%d at %.3fs %s: %.4f cm / %.4f deg"),
						*Sequence->GetName(), LOD, ExpectedTime, *Bone.ToString(), PositionError, RotationError),
						PositionError <= 0.1 && RotationError <= 0.1);
				}
			}
		}
	}
	return true;
}

#endif
