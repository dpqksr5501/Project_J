#include "Animation/Project_JCrowdAttackPose.h"

#include "Mass/Project_JPlayerGPUOutfitSubsystem.h"
#include "Animation/Project_JBudgetedSkeletalMeshComponent.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Project_JRetargetAnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/AnimationPoseData.h"
#include "BoneContainer.h"
#include "Components/Project_JCombatPresentationComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/MemStack.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Project_JPlayerCharacter.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include <atomic>

namespace ProjectJ::Outfit
{
#if PROJECT_J_WITH_AMBIENT_MASS
bool CanRepresentPlayer(AProject_JPlayerCharacter& Player, UProject_JBudgetedSkeletalMeshComponent& Leader);
#endif
}

namespace ProjectJ::VisualAttack
{
static TAutoConsoleVariable<int32> Mode(TEXT("ProjectJ.AnimationBudget.CrowdAttackPose"), 0,
	TEXT("Distant visual attacks only. 0 authored, 1 compare authored graph inputs, 2 reuse independently verified inputs."));

struct FWorkerTotals
{
	std::atomic<int32> Hits{0}, Diverged{0}, Compared{0}, MaxAnchorMM{0}, MaxBoneMM{0}, MaxAngleCD{0};
	static void Observe(std::atomic<int32>& Peak, double Value)
	{
		const int32 Candidate = FMath::IsFinite(Value) ? FMath::CeilToInt(FMath::Clamp(Value, 0., 10000000.)) : 10000000;
		int32 Old = Peak.load(std::memory_order_relaxed);
		while (Old < Candidate && !Peak.compare_exchange_weak(Old, Candidate, std::memory_order_relaxed)) {}
	}
};
}

// Only one publisher writes storage. Readers observe it after release/acquire.
// A second, independent graph evaluation must agree before reuse is allowed.
// No worker waits on a peer. Late divergence retires the entry for this frame.
struct FProjectJCrowdPoseSample
{
	enum class EState : uint8 { Empty, Publishing, Checking, Verified, Rejected };
	std::atomic<EState> State{EState::Empty};
	TArray<FBoneIndexType> Layout;
	TArray<FTransform> Local;
	FBlendedHeapCurve Curves;
	UE::Anim::FHeapAttributeContainer Attributes;
	TArray<int32, TInlineAllocator<16>> Anchors;
	TSharedPtr<ProjectJ::VisualAttack::FWorkerTotals> Totals;
	int32 LinkID = INDEX_NONE;
	float Clock = 0.f;
	float Delta = 0.f;
	bool bExtractRootMotion = false;
	bool bCompare = true;

	bool Initialize(const FBoneContainer& Required)
	{
		if (!Required.IsValid()) return false;
		const auto& Indices = Required.GetBoneIndicesArray();
		if (Indices.IsEmpty() || Indices.Num() > 512 || Indices[0] != 0) return false;
		Layout = Indices;
		if (bCompare)
		{
			const auto& Ref = Required.GetReferenceSkeleton();
			for (int32 I = 0; I < Layout.Num(); ++I)
			{
				const FString Name = Ref.GetBoneName(Layout[I]).ToString().ToLower();
				if (Name == TEXT("head") || Name.EndsWith(TEXT("_head")) || Name.EndsWith(TEXT("hand_l")) ||
					Name.EndsWith(TEXT("hand_r")) || Name.EndsWith(TEXT("foot_l")) || Name.EndsWith(TEXT("foot_r")) ||
					Name.EndsWith(TEXT("pelvis"))) Anchors.Add(I);
			}
		}
		return true;
	}

	bool Matches(const FPoseContext& Output) const
	{
		return Layout.Num() == Output.Pose.GetBones().Num() && Layout == Output.Pose.GetBoneContainer().GetBoneIndicesArray();
	}

	bool Equivalent(const FPoseContext& Output) const
	{
		if (Curves.Num() != Output.Curve.Num() || Attributes.Num() != Output.CustomAttributes.Num()) return false;
		for (int32 I = 0; I < Local.Num(); ++I)
			if (!Local[I].Equals(Output.Pose.GetBones()[I], UE_SMALL_NUMBER)) return false;
		bool bSame = true;
		// Find() can lazily sort its owner. Only search the current worker's private values.
		Curves.ForEachElement([&](const auto& E)
		{
			bool bFound = false;
			if (Output.Curve.Get(E.Name, bFound) != E.Value || !bFound || Output.Curve.GetFlags(E.Name) != E.Flags) bSame = false;
		});
		if (!bSame || !Attributes.Num()) return bSame;
		UE::Anim::FStackAttributeContainer Copy;
		Copy.CopyFrom(Attributes);
		return Copy == Output.CustomAttributes;
	}

	void ObserveError(const FPoseContext& Output) const;

	void Validate(bool bMatches)
	{
		Totals->Compared.fetch_add(1, std::memory_order_relaxed);
		if (!bMatches)
		{
			Totals->Diverged.fetch_add(1, std::memory_order_relaxed);
			State.store(EState::Rejected, std::memory_order_release);
			return;
		}
		auto Previous = EState::Checking;
		State.compare_exchange_strong(Previous, EState::Verified, std::memory_order_release);
	}
};

struct FProjectJCrowdPoseCache
{
	// Resolve the configured soft paths at most once per world frame. An
	// asset which finishes loading mid-frame is eligible next frame.
	struct FResolvedRule
	{
		TWeakObjectPtr<UObject> Leader, Master, Post, Montage, Clip;
	};
	TArray<FResolvedRule, TInlineAllocator<4>> Rules;
	struct FKey
	{
		TObjectKey<USkeletalMesh> Mesh;
		TObjectKey<UAnimMontage> Montage;
		float Time;
		int32 LOD;
		float Delta = 0.f;
		bool bExtractRootMotion = false;
		int32 Rule = INDEX_NONE;
		bool operator==(const FKey&) const = default;
		friend uint32 GetTypeHash(const FKey& Key)
		{
			const auto Asset = HashCombineFast(GetTypeHash(Key.Mesh), GetTypeHash(Key.Montage));
			const auto Phase = HashCombineFast(GetTypeHash(Key.Time), GetTypeHash(Key.Delta));
			return HashCombineFast(HashCombineFast(Asset, Phase), HashCombineFast(GetTypeHash(Key.Rule), GetTypeHash(Key.LOD * 2 + Key.bExtractRootMotion)));
		}
	};
	uint64 Frame = MAX_uint64;
	int32 Mode = 0;
	bool bReported = false;
	FProjectJCrowdPoseStats Stats;
	TSharedPtr<ProjectJ::VisualAttack::FWorkerTotals> Totals;
	TMap<FKey, TSharedPtr<FProjectJCrowdPoseSample>> Samples;
	void Begin(int32 InMode, TConstArrayView<FProjectJCrowdAttackRule> Config = {})
	{
		if (Frame == GFrameCounter && Mode == InMode) return;
		Samples.Reset();
		Rules.Reset();
		for (const auto& Rule : Config)
			Rules.Add(FResolvedRule{Rule.Leader.ResolveObject(), Rule.MasterClass.ResolveObject(),
				Rule.PostClass.ResolveObject(), Rule.Montage.ResolveObject(), Rule.Sequence.ResolveObject()});
		Stats = {};
		Frame = GFrameCounter;
		Mode = InMode;
		Totals = MakeShared<ProjectJ::VisualAttack::FWorkerTotals>();
	}
};

int32 UProject_JPlayerGPUOutfitSubsystem::CrowdPoseMode()
{
#if PROJECT_J_WITH_AMBIENT_MASS
	const int32 Value = ProjectJ::VisualAttack::Mode.GetValueOnGameThread();
	return Value == 1 || Value == 2 ? Value : 0;
#else
	return 0;
#endif
}

TSharedPtr<FProjectJCrowdPoseSample> UProject_JPlayerGPUOutfitSubsystem::PrepareCrowdPose(
	UProject_JBudgetedSkeletalMeshComponent& Source)
{
#if PROJECT_J_WITH_AMBIENT_MASS
	check(IsInGameThread());
	const int32 Policy = CrowdPoseMode();
	if (!Policy || Source.GetWorld() != GetWorld() || GetWorld()->GetNetMode() != NM_Client ||
		!Source.HasRemoteVisualPoseDemand() || Source.HasGameplayPoseDemand() || Source.IsRunningParallelEvaluation() ||
		Source.ComponentHasTag(TEXT("NoVisualBudget")) || Source.GetRefPoseOverride()) return {};
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CrowdAttackPrepare);
	if (!PoseCache) PoseCache = MakeShared<FProjectJCrowdPoseCache>();
	PoseCache->Begin(Policy, RemoteAttackPoses);
	++PoseCache->Stats.Candidates;
	auto* Player = Cast<AProject_JPlayerCharacter>(Source.GetOwner());
	auto* Anim = Cast<UProject_JPlayerAnimInstance>(Source.GetAnimInstance());
	auto* Post = Cast<UProject_JRetargetAnimInstance>(Source.GetPostProcessInstance());
	auto* Mesh = Source.GetSkeletalMeshAsset();
	if (!PoseCache->bReported && Anim && Anim->GetCurrentActiveMontage())
	{
		const auto* Active = Anim->GetCurrentActiveMontage();
		const auto* Part = Active->SlotAnimTracks.IsEmpty() ? nullptr :
			Active->SlotAnimTracks[0].AnimTrack.GetSegmentAtTime(Anim->Montage_GetPosition(Active));
		UE_LOG(LogTemp, Display, TEXT("ProjectJ crowd pose mode=%d rules=%d leader=%s master=%s post=%s montage=%s segment=%s root=%d"),
			Policy, RemoteAttackPoses.Num(), *GetNameSafe(Mesh), *GetNameSafe(Anim->GetClass()),
			Post ? *Post->GetClass()->GetName() : TEXT("None"), *GetNameSafe(Active),
			*GetNameSafe(Part ? Part->GetAnimReference().Get() : nullptr), Source.IsPlayingRootMotion());
		PoseCache->bReported = true;
	}
	if (!Player || !Mesh || Mesh->IsCompiling() || !Anim || !Post || !Source.ShouldEvaluatePostProcessInstance() ||
		!ProjectJ::Outfit::CanRepresentPlayer(*Player, Source) || Post->IsAnyMontagePlaying() ||
		Source.IsPlayingRootMotionFromEverything()) return {};
	const auto* Montage = Anim->GetCurrentActiveMontage();
	const auto* Presentation = Player->FindComponentByClass<UProject_JCombatPresentationComponent>();
	if (!Presentation || !Presentation->GetActiveAttackTag().IsValid() || !Montage || Anim->MontageInstances.Num() != 1 ||
		Montage->SlotAnimTracks.Num() != 1 || !Montage->SyncGroup.IsNone() || !Anim->Montage_IsPlaying(Montage)) return {};
	const auto* Playing = Anim->GetActiveMontageInstance();
	if (!Playing || Playing->Montage != Montage || Playing->GetWeight() != 1.f ||
		Playing->GetDesiredWeight() != 1.f || Playing->GetActiveBlendProfile()) return {};
	const auto& Slot = Montage->SlotAnimTracks[0];
	if (Anim->GetSlotMontageGlobalWeight(Slot.SlotName) < 1.f - UE_SMALL_NUMBER) return {};
	const float Clock = Anim->Montage_GetPosition(Montage);
	const auto* Segment = FMath::IsFinite(Clock) ? Slot.AnimTrack.GetSegmentAtTime(Clock) : nullptr;
	auto* Clip = Segment ? Cast<UAnimSequence>(Segment->GetAnimReference().Get()) : nullptr;
	if (!Clip || Clip->IsValidAdditive()) return {};
	const int32 Rule = PoseCache->Rules.IndexOfByPredicate([&](const auto& R)
	{
		return R.Leader.Get() == Mesh && R.Master.Get() == Anim->GetClass() && R.Post.Get() == Post->GetClass() &&
			R.Montage.Get() == Montage && R.Clip.Get() == Clip;
	});
	if (Rule == INDEX_NONE) return {};
	// Use the actual montage clock, not just the sequence time. A repeated
	// segment can have different montage curves. UE still extracts root motion.
	const FBoneContainer& Bones = Anim->GetRequiredBones();
	if (!Bones.IsValid() || Bones.GetSkeletalMeshAsset() != Mesh) return {};
	const float Delta = Playing->DeltaTimeRecord.Delta;
	if (!FMath::IsFinite(Delta)) return {};
	const bool bExtract = Montage->HasRootMotion() && Anim->RootMotionMode != ERootMotionMode::NoRootMotionExtraction;
	const FProjectJCrowdPoseCache::FKey Key{Mesh, Montage, Clock, Source.GetPredictedLODLevel(), Delta, bExtract, Rule};
	if (const auto* Found = PoseCache->Samples.Find(Key))
	{
		if ((*Found)->Layout != Bones.GetBoneIndicesArray()) return {};
		++PoseCache->Stats.Reused;
		return *Found;
	}
	// Worst case: 64 distinct phases, each capped at 512 transforms.
	if (PoseCache->Samples.Num() >= 64) { ++PoseCache->Stats.Full; return {}; }
	auto Sample = MakeShared<FProjectJCrowdPoseSample>();
	Sample->Totals = PoseCache->Totals;
	Sample->bCompare = Policy == 1;
	Sample->Clock = Clock;
	Sample->Delta = Delta;
	Sample->bExtractRootMotion = bExtract;
	if (!Sample->Initialize(Bones)) return {};
	PoseCache->Samples.Add(Key, Sample);
	++PoseCache->Stats.Sampled;
	return Sample;
#else
	return {};
#endif
}

void UProject_JPlayerGPUOutfitSubsystem::RetireCrowdPoses()
{
	// A skipped actor tick, idle period or a disabled experiment cannot keep
	// the previous crowd resident. Running jobs only retain their own snapshot.
	if (PoseCache && (PoseCache->Frame != GFrameCounter || !CrowdPoseMode())) PoseCache.Reset();
}

FProjectJCrowdPoseStats UProject_JPlayerGPUOutfitSubsystem::GetCrowdPoseStats() const
{
	if (!PoseCache || PoseCache->Frame != GFrameCounter) return {};
	auto Stats = PoseCache->Stats;
	const auto& T = *PoseCache->Totals;
	Stats.Hits = T.Hits.load();
	Stats.Diverged = T.Diverged.load();
	Stats.Compared = T.Compared.load();
	Stats.MaxBoneMM = T.MaxBoneMM.load();
	Stats.MaxAnchorMM = T.MaxAnchorMM.load();
	Stats.MaxAngleCD = T.MaxAngleCD.load();
	return Stats;
}

void FProjectJCrowdPoseInput::Capture(UAnimInstance* Instance)
{
	Sample.Reset();
	if (!UProject_JPlayerGPUOutfitSubsystem::CrowdPoseMode()) return;
	auto* Mesh = Cast<UProject_JBudgetedSkeletalMeshComponent>(Instance->GetSkelMeshComponent());
	if (Mesh && Instance == Mesh->GetAnimInstance()) Sample = Mesh->GetCrowdPoseForEvaluation();
}

bool FProjectJCrowdPoseInput::Evaluate(int32 LinkID, FPoseContext& Output,
	const FAnimExtractContext& Extraction, TFunctionRef<bool()> EvaluateSlot)
{
	auto Entry = Sample.Pin();
	Sample.Reset();
	if (!Entry || LinkID == INDEX_NONE || Extraction.CurrentTime != double(Entry->Clock) ||
		Extraction.DeltaTimeRecord.Delta != Entry->Delta || Extraction.bExtractRootMotion != Entry->bExtractRootMotion ||
		!Entry->Matches(Output)) return EvaluateSlot();
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CrowdAttackInput);
	using EState = FProjectJCrowdPoseSample::EState;
	auto Status = Entry->State.load(std::memory_order_acquire);
	if (Status == EState::Empty && Entry->State.compare_exchange_strong(Status, EState::Publishing))
	{
		if (!EvaluateSlot())
		{
			Entry->State.store(EState::Rejected, std::memory_order_release);
			return false;
		}
		if (!Entry->Matches(Output) || Output.Pose.ContainsNaN() || !Output.Pose.IsNormalized())
		{
			Entry->State.store(EState::Rejected, std::memory_order_release);
			return true;
		}
		Entry->LinkID = LinkID;
		Entry->Local = Output.Pose.GetBones();
		Entry->Curves.CopyFrom(Output.Curve);
		Entry->Attributes.CopyFrom(Output.CustomAttributes);
		Entry->State.store(EState::Checking, std::memory_order_release);
		return true;
	}
	if (Status == EState::Publishing || (Status == EState::Rejected && !Entry->bCompare) ||
		Entry->LinkID != LinkID) return EvaluateSlot();
	if (!Entry->bCompare && Status == EState::Verified)
	{
		Output.Pose.CopyBonesFrom(Entry->Local);
		Output.Curve.CopyFrom(Entry->Curves);
		Output.CustomAttributes.CopyFrom(Entry->Attributes);
		Entry->Totals->Hits.fetch_add(1, std::memory_order_relaxed);
		return true;
	}
	if (!EvaluateSlot()) return false;
	if (!Entry->Matches(Output)) { Entry->Validate(false); return true; }
	Entry->Validate(Entry->Equivalent(Output));
	if (Entry->bCompare) Entry->ObserveError(Output);
	return true;
}

void FProjectJCrowdPoseSample::ObserveError(const FPoseContext& Output) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_CrowdAttackCompare);
	TArray<FTransform, TMemStackAllocator<>> A, B;
	A.Append(Local);
	B.Append(Output.Pose.GetBones());
	double MaxCM = 0., AnchorCM = 0., MaxAngle = 0.;
	for (int32 I = 0; I < A.Num(); ++I)
	{
		const int32 Parent = Output.Pose.GetParentBoneIndex(FCompactPoseBoneIndex(I)).GetInt();
		if (Parent != INDEX_NONE)
		{
			if (Parent < 0 || Parent >= I) return;
			A[I] *= A[Parent];
			B[I] *= B[Parent];
		}
		const double CM = FVector::Distance(A[I].GetTranslation(), B[I].GetTranslation());
		MaxCM = FMath::Max(MaxCM, CM);
		if (Anchors.Contains(I)) AnchorCM = FMath::Max(AnchorCM, CM);
		MaxAngle = FMath::Max(MaxAngle, A[I].GetRotation().AngularDistance(B[I].GetRotation()));
	}
	Totals->Observe(Totals->MaxBoneMM, MaxCM * 10.);
	Totals->Observe(Totals->MaxAnchorMM, Anchors.IsEmpty() ? 10000000. : AnchorCM * 10.);
	Totals->Observe(Totals->MaxAngleCD, FMath::RadiansToDegrees(MaxAngle) * 100.);
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJCrowdAttackPoseTest, "ProjectJ.Crowd.SharedAttackPose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJCrowdAttackPoseTest::RunTest(const FString&)
{
	auto* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader.SK_Spellblade_Leader"));
	auto* Montage = LoadObject<UAnimMontage>(nullptr, TEXT("/Game/Anim_Assets/Great_Sword/Animations/Sword/Montage/AM_Greatsword_LMB1.AM_Greatsword_LMB1"));
	if (!TestNotNull(TEXT("Visual leader"), Mesh) || !TestNotNull(TEXT("First ground attack"), Montage) ||
		!TestEqual(TEXT("One slot"), Montage->SlotAnimTracks.Num(), 1)) return false;
	const auto& Track = Montage->SlotAnimTracks[0].AnimTrack;
	if (Track.AnimSegments.IsEmpty() || !Mesh->GetResourceForRendering() || Mesh->GetResourceForRendering()->LODRenderData.IsEmpty()) return false;
	auto* Clip = Cast<UAnimSequence>(Track.AnimSegments[0].GetAnimReference().Get());
	if (!TestNotNull(TEXT("Ground sequence"), Clip)) return false;
	AddInfo(FString::Printf(TEXT("CrowdAttack pilot slot=%s segments=%d root=%d sequence=%s"), *Montage->SlotAnimTracks[0].SlotName.ToString(),
		Track.AnimSegments.Num(), Montage->HasRootMotion(), *Clip->GetPathName()));
	TArray<FBoneIndexType> AllBones;
	for (int32 I = 0; I < Mesh->GetRefSkeleton().GetNum(); ++I) AllBones.Add(I);
	FBoneContainer Required;
	Required.InitializeTo(AllBones,
		UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::None), *Mesh);
	TSharedPtr<FProjectJCrowdPoseSample> Pose = MakeShared<FProjectJCrowdPoseSample>();
	Pose->bCompare = true;
	if (!TestTrue(TEXT("Valid compact layout"), Pose->Initialize(Required))) return false;
	TestTrue(TEXT("Has tracked anchors"), Pose->Anchors.Num() >= 4);
	TestTrue(TEXT("Config covers the real attack"), GetDefault<UProject_JPlayerGPUOutfitSubsystem>()->RemoteAttackPoses.ContainsByPredicate(
		[&](const auto& R){ return R.Leader.ResolveObject() == Mesh && R.Montage.ResolveObject() == Montage && R.Sequence.ResolveObject() == Clip; }));
	FMemMark Mark(FMemStack::Get());
	FPoseContext Output(Required);
	FAnimationPoseData Data(Output);
	Clip->GetAnimationPose(Data, FAnimExtractContext(.15, true));
	Pose->Local = Output.Pose.GetBones();
	Pose->Curves.CopyFrom(Output.Curve);
	Pose->Attributes.CopyFrom(Output.CustomAttributes);
	TestTrue(TEXT("Snapshot includes curves and attributes"), Pose->Equivalent(Output));
	Output.Pose[FCompactPoseBoneIndex(1)].AddToTranslation(FVector(1., 0., 0.));
	TestFalse(TEXT("Reject altered local transform"), Pose->Equivalent(Output));
	Output.Pose.CopyBonesFrom(Pose->Local);
	Output.Curve.Set(TEXT("TestDifference"), .5f);
	TestFalse(TEXT("Reject different curve"), Pose->Equivalent(Output));
	Pose->Totals = MakeShared<ProjectJ::VisualAttack::FWorkerTotals>();
	using EState = FProjectJCrowdPoseSample::EState;
	Pose->State = EState::Checking;
	Pose->Validate(true);
	TestTrue(TEXT("Independent match authorizes use"), Pose->State.load() == EState::Verified);
	Pose->Validate(false);
	Pose->Validate(true);
	TestTrue(TEXT("A late completion cannot clear rejection"), Pose->State.load() == EState::Rejected);
	auto Trial = MakeShared<FProjectJCrowdPoseSample>();
	Trial->bCompare = false;
	Trial->Totals = MakeShared<ProjectJ::VisualAttack::FWorkerTotals>();
	if (!Trial->Initialize(Required)) return false;
	FProjectJCrowdPoseInput Ticket;
	FAnimExtractContext Extraction(double(.15f), true);
	Trial->Clock = .15f;
	Trial->Delta = Extraction.DeltaTimeRecord.Delta;
	Trial->bExtractRootMotion = true;
	int32 Executions = 0;
	auto Run = [&]()
	{
		FPoseContext Actual(Required);
		Ticket.Sample = Trial;
		const bool bOk = Ticket.Evaluate(1, Actual, Extraction, [&]()
		{
			++Executions;
			Actual.Pose.CopyBonesFrom(Pose->Local);
			Actual.Curve.CopyFrom(Pose->Curves);
			Actual.CustomAttributes.CopyFrom(Pose->Attributes);
			return true;
		});
		return bOk && !Ticket.HasTicket() && Pose->Equivalent(Actual);
	};
	TestTrue(TEXT("First writer"), Run());
	TestTrue(TEXT("Independent check"), Run());
	TestTrue(TEXT("Reuse exact value"), Run());
	TestEqual(TEXT("Only two decodes for three equal inputs"), Executions, 2);
	Extraction.CurrentTime = .16;
	TestTrue(TEXT("Changed clock evaluates normally"), Run());
	TestEqual(TEXT("No stale reuse"), Executions, 3);
	FProjectJCrowdPoseCache Cache;
	Cache.Begin(1);
	const FProjectJCrowdPoseCache::FKey Key{Mesh, Montage, .15f, 0};
	Cache.Samples.Add(Key, Pose);
	auto Other = Key;
	Other.Time += .000001f;
	TestFalse(TEXT("Never round independent phases"), Cache.Samples.Contains(Other));
	Other = Key;
	Other.Delta = .01f;
	TestFalse(TEXT("Distinct root motion interval"), Cache.Samples.Contains(Other));
	Other = Key;
	Other.Rule = 1;
	TestFalse(TEXT("Distinct authoring contract"), Cache.Samples.Contains(Other));
	Other = Key;
	Other.LOD = 1;
	TestFalse(TEXT("Distinct LOD"), Cache.Samples.Contains(Other));
	Cache.Begin(2);
	TestTrue(TEXT("Policy switch invalidates shadow samples"), Cache.Samples.IsEmpty());
	Cache.Samples.Add(Key, Pose);
	Ticket.Sample = Pose;
	Pose.Reset();
	Cache.Frame = MAX_uint64;
	Cache.Begin(2);
	TestTrue(TEXT("New frame owns another bank"), Cache.Samples.IsEmpty() && !Ticket.HasTicket());
	return true;
}
#endif
