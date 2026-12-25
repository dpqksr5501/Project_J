#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/Project_JBiomechanicalRecovery.h"
#include "Animation/Project_JBladeContact.h"
#include "Animation/Project_JAnimNode_AttackRecovery.h"
#include "Animation/Project_JAnimNode_FootClearance.h"
#include "Animation/Project_JCharacterAnimInstanceProxy.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/MemStack.h"
#include "ReferenceSkeleton.h"
#include <limits>

namespace
{
	using namespace Project_J::Animation::BioRecovery;
	constexpr auto RecoveryTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	FTorsoFrame MakeTestTorso(const FQuat& Rotation = FQuat::Identity)
	{
		return BuildTorsoFrame(FVector::ZeroVector, Rotation.RotateVector(FVector(0, 0, 52)),
			Rotation.RotateVector(FVector(-23, 0, 48)), Rotation.RotateVector(FVector(23, 0, 48)),
			FVector::YAxisVector, -1.0);
	}

	double SampleCylinderClearance(const FTorsoFrame& Torso, const FVector& Start, const FVector& End)
	{
		double Clearance = TNumericLimits<double>::Max();
		for (int32 Sample = 0; Sample <= 256; ++Sample)
		{
			const FVector Point = FMath::Lerp(Start, End, Sample / 256.0);
			if (Point.Z >= Torso.MinZ && Point.Z <= Torso.MaxZ)
			{
				const double Radial = FVector::VectorPlaneProject(Point - Torso.Center, Torso.Up).Size();
				Clearance = FMath::Min(Clearance, Radial - Torso.Radius);
			}
		}
		return Clearance;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJBladePlaneTest, "ProjectJ.Animation.BiomechanicalRecovery.BladePlane", RecoveryTestFlags)
bool FProjectJBladePlaneTest::RunTest(const FString&)
{
	using Project_J::Animation::BladeContactRotation;
	const FTransform Hand(FQuat::Identity, FVector(0, 0, 28));
	FProject_JBladePlane Plane;
	TestTrue(TEXT("Absent profile preserves the wrist"), BladeContactRotation(Plane, Hand).IsIdentity());
	auto Shape = MakeShared<FProject_JBladeShape, ESPMode::ThreadSafe>();
	Shape->Samples.Add(FVector(190, 0, 0));
	Shape->Samples.Add(FVector(120, 0, -37));
	Plane.Shape = Shape;
	TestTrue(TEXT("Outside a window preserves the wrist"), BladeContactRotation(Plane, Hand).IsIdentity());
	Plane.Weight = 1.f;
	for (double Slope : {-0.2, 0., 0.2})
	{
		Plane.Normal = FVector(Slope, 0., 1.).GetSafeNormal();
		for (double Offset : {-6., 0., .5})
		{
			Plane.PlaneOffset = Offset;
			const FQuat Q = BladeContactRotation(Plane, Hand);
			double Minimum = 1000.;
			for (const FVector& Point : Shape->Samples)
			{
				Minimum = FMath::Min(Minimum, Plane.Normal.Dot(Hand.GetLocation()+Q.RotateVector(Point)));
			}
			TestTrue(TEXT("Wide edge respects depth on a slope"), FMath::Abs(Minimum-Offset)<.001);
		}
	}
	Plane.Normal = FVector::UpVector;
	const FTransform Vertical(FQuat(FVector::YAxisVector, UE_DOUBLE_HALF_PI), Hand.GetLocation());
	TestTrue(TEXT("A vertical swing has no stable correction axis"), BladeContactRotation(Plane, Vertical).IsIdentity());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJRecoveryTorsoTest, "ProjectJ.Animation.BiomechanicalRecovery.TorsoFrame", RecoveryTestFlags)

bool FProjectJRecoveryTorsoTest::RunTest(const FString&)
{
	FVector PrevForward = FVector::YAxisVector;
	for (int32 Degree = 0; Degree <= 360; ++Degree)
	{
		const FQuat Twist(FVector::UpVector, FMath::DegreesToRadians(static_cast<double>(Degree)));
		const FQuat Tilt(FVector::XAxisVector, 0.31);
		const FTorsoFrame Torso = MakeTestTorso(Twist * Tilt);
		TestTrue(TEXT("Torso front follows the rotated basis"), Torso.bValid
			&& FVector::DotProduct(Torso.Forward, (Twist * Tilt).RotateVector(FVector::YAxisVector)) > 0.99999);
		if (Degree > 0)
		{
			TestTrue(TEXT("Adjacent degree samples never reverse"), FVector::DotProduct(PrevForward, Torso.Forward) > 0.999);
		}
		PrevForward = Torso.Forward;
	}
	TestFalse(TEXT("Collapsed shoulders cannot create a torso"), BuildTorsoFrame(FVector::ZeroVector,
		FVector::UpVector * 52.0, FVector::ZeroVector, FVector::ZeroVector, FVector::YAxisVector).bValid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJRecoveryClearanceTest, "ProjectJ.Animation.BiomechanicalRecovery.MirroredClearance", RecoveryTestFlags)

bool FProjectJRecoveryClearanceTest::RunTest(const FString&)
{
	const FTorsoFrame Torso = MakeTestTorso();
	const FVector BladeAxis = FVector::XAxisVector;
	for (const double Sign : {-1.0, 1.0})
	{
		const FVector Shoulder(Sign * 23., 0., 48.);
		const FVector Start(-Sign * 46., 36., 54.);
		const FVector End(Sign * 30., 53., 43.);
		for (int32 Step = 0; Step <= 24; ++Step)
		{
			const FVector Arc = EvaluateOuterArcHandPosition(Start, End, Torso, Sign > 0., Step / 24.f, 14.);
			TestTrue(TEXT("Cross-body arc keeps the wrist outside"), SampleCylinderClearance(Torso, Arc, Arc) >= 0.);
			// The distal tip intersects the head cylinder beyond the old truncated blade probe.
			const FVector BladeDirection = (FVector(0., -20., 76.) - Arc).GetSafeNormal();
			const FQuat Initial = FQuat::FindBetweenNormals(BladeAxis, BladeDirection);
			FQuat Deflected = Initial;
			const FVector Wrist = EnforceBladeAndTorsoClearance(Arc, Initial, Torso, Sign > 0., 14.,
				&BladeAxis, 132.f, &Deflected, &Shoulder);
			const FVector ForearmStart = FMath::Lerp(Shoulder, Wrist, 0.46);
			const float BladeClearance = static_cast<float>(SampleCylinderClearance(Torso, Wrist, Wrist + Deflected.RotateVector(BladeAxis) * 132.));
			TestTrue(TEXT("Wrist remains outside after blade correction"), SampleCylinderClearance(Torso, Wrist, Wrist) >= -0.03);
			TestTrue(TEXT("Distal arm chord clears the cylinder"), SampleCylinderClearance(Torso, ForearmStart, Wrist) >= -0.03);
			TestTrue(*FString::Printf(TEXT("Full blade clears at sample %d side %.0f (%.3f cm)"), Step, Sign, BladeClearance),
				BladeClearance >= -0.03f);
			TestTrue(TEXT("Blade deflection stays within its angular budget"),
				FMath::RadiansToDegrees(Initial.AngularDistance(Deflected)) <= 24.001);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJRecoveryBlendTest, "ProjectJ.Animation.BiomechanicalRecovery.BlendAndSoftIK", RecoveryTestFlags)

bool FProjectJRecoveryBlendTest::RunTest(const FString&)
{
	const FQuat Start = FQuat::Identity;
	const FQuat Target(FVector::UpVector, FMath::DegreesToRadians(155.));
	const FVector Velocity(1, -2, 3);
	const auto Blend = [&](float Age) { return DeadBlendRotationStaged(Start, Velocity, -Target, Age, .15f, .8f, .11f); };
	TestTrue(TEXT("Frame zero retains the capture"), Blend(0.f).Equals(Start));
	const FQuat Initial = GuardReturnRotation(Start, -Target, Velocity, .001f, 0.f);
	TestTrue(TEXT("The blade departs with the measured component-space velocity"),
		(ComputeClampedAngularVelocity(Start, Initial, .001f) - Velocity).Size() < .08);
	TestTrue(TEXT("The planted return terminates on guard even with outstanding velocity"),
		GuardReturnRotation(Start, -Target, Velocity, .1f, 1.f).Equals(Target));
	for (int32 Hz : { 30, 60, 120 })
	{
		const FQuat End(FVector::RightVector, FMath::DegreesToRadians(179.));
		FQuat Last = Start;
		for (int32 Frame = 1; Frame <= Hz; ++Frame)
		{
			const float Time = float(Frame) / Hz;
			const float Phase = SmoothStep(0.f, 1.f, Time);
			const FQuat Rot = GuardReturnRotation(Start, -End, -FVector::RightVector * 32., Time, Phase);
			TestTrue(TEXT("A fast reverse cut cannot choose the other guard arc"),
				Rot.IsNormalized() && Rot.AngularDistance(Last) <= 10. / Hz &&
				Rot.AngularDistance(FQuat::Slerp(Start, End, Phase)) < FMath::DegreesToRadians(13.));
			Last = Rot;
		}
	}
	// Both the residual turn and the idle pose cross the half-turn. Preserve
	// the captured winding even if a target sample arrives as -Q.
	for (const int32 Hz : { 30, 60, 120 })
	{
		for (const double Sign : { -1., 1. })
		{
			const FVector Axis = FVector::UpVector * Sign;
			const FVector Momentum = Axis * .65;
			const FQuat Predicted = ExtrapolateRecoveryRotation(Start, Momentum, 1.f, .11f, 4.5);
			FQuat Tracked = EnsureSameHemisphere(FQuat(Axis, FMath::DegreesToRadians(183.)), Predicted);
			FQuat Previous = Start;
			for (int32 Tick = 1; Tick <= Hz; ++Tick)
			{
				const float Age = float(Tick) / Hz;
				const FQuat Goal(Axis, FMath::DegreesToRadians(183. - 5. * Age));
				Tracked = EnsureSameHemisphere(Tick % 2 ? -Goal : Goal, Tracked);
				const FQuat Solved = DeadBlendRotationStaged(Start, Momentum, Tracked, Age, 0.f, 1.f, .11f, 4.5,
					ERotationPath::ContinuousTarget);
				const FVector Turn = ComputeClampedAngularVelocity(Previous, Solved, 1.f / Hz);
				TestTrue(TEXT("A returning pelvis keeps the selected arc through a moving half-turn"),
					Solved.IsNormalized() && Solved.AngularDistance(Previous) < 6. / Hz &&
					FVector::DotProduct(Turn, Axis) > -.12);
				Previous = Solved;
			}
			TestTrue(TEXT("A tracked pivot reaches the live stance"), Previous.Equals(FQuat(Axis, FMath::DegreesToRadians(178.)), 1.e-5));
		}
	}
	TestTrue(TEXT("Coincident endpoints cannot cause an antipodal spin"),
		DeadBlendRotationStaged(Start, FVector::ZeroVector, -Start, .5f, 0.f, 1.f, .11f, 4.5, ERotationPath::ContinuousTarget).Equals(Start));
	TestTrue(TEXT("End reaches the target across quaternion hemispheres"), Blend(.8f).Equals(Target));
	for (float Boundary : { .15f, .8f })
	{
		TestTrue(TEXT("Dead blend is continuous across stage boundaries"),
			Blend(Boundary - 0.0001f).AngularDistance(Blend(Boundary + 0.0001f)) < 0.001);
	}
	const float NaN = std::numeric_limits<float>::quiet_NaN();
	FQuat Invalid = FQuat::Identity;
	Invalid.X = NaN;
	TestTrue(TEXT("Invalid quaternion and timing remain finite"),
		!DeadBlendRotationStaged(Invalid, Velocity, Target, NaN, NaN, .8f, NaN).ContainsNaN());
	TestEqual(TEXT("Descending smoother step begins at zero"), SmootherStep(.85f, .05f, .85f), 0.f);
	TestEqual(TEXT("Descending smoother step is smooth halfway"), SmootherStep(.85f, .05f, .45f), 0.5f, 0.00001f);
	TestEqual(TEXT("Descending smoother step ends at one"), SmootherStep(.85f, .05f, .05f), 1.f);

	for (double Sign : {-1., 1.})
	{
		const FVector Outward = Sign * FVector::RightVector;
		const FVector EndPole = (FVector::ForwardVector + 0.25 * Outward).GetSafeNormal();
		for (const FVector& First : {(Outward - .12 * FVector::ForwardVector).GetSafeNormal(), -EndPole})
		{
			FVector Previous = First;
			for (int32 I = 0; I <= 60; ++I)
			{
				const FVector Knee = RecoveryKneePole(First, EndPole, FVector::DownVector, Outward, I / 60.f);
				TestTrue(TEXT("Side-facing support does not flip as the hips turn"),
					Knee.IsNormalized() && FMath::Abs(Knee.Z) < 1.e-5 && FVector::DotProduct(Knee, Previous) > .998);
				Previous = Knee;
			}
			TestTrue(TEXT("Knee arrives at the ready angle"), Previous.Equals(EndPole, 1.e-5));
		}

		// A deep pivot where a direct 3D interpolation crosses the leg axis.
		const FVector StartAxis = FVector(-0.6, 0.08 * Sign, -0.8).GetSafeNormal();
		const FVector ThighToKnee(-44., -6. * Sign, -7.);
		const FVector Bend = FVector::VectorPlaneProject(ThighToKnee, StartAxis).GetSafeNormal();
		const FVector Flat = ReferenceKneePole(ThighToKnee, StartAxis, EndPole);
		FVector Previous = Bend;
		for (int32 I = 0; I <= 60; ++I)
		{
			const float T = I / 60.f;
			const FVector Axis = FMath::Lerp(StartAxis, FVector::DownVector, T).GetSafeNormal();
			const FVector Solved = RecoveryKneePole(Flat, EndPole, Axis, Outward, T);
			TestTrue(TEXT("Changing leg pitch preserves bend length and turn continuity"),
				Solved.IsNormalized() && FMath::Abs(Solved | Axis) < 1.e-6 && (Solved | Previous) > .997);
			if (I == 0) TestTrue(TEXT("Reference transfer preserves the captured knee"), Solved.Equals(Bend, 1.e-6));
			Previous = Solved;
		}
		TestTrue(TEXT("A straight departing leg has a stable pole"),
			ReferenceKneePole(51. * StartAxis, StartAxis, EndPole).Equals(EndPole));
	}

	const FVector CrossL(-3., 14., 12.), CrossR(-8., -32., 12.);
	const FVector HomeL(22., -20., 8.), HomeR(-16., 20., 8.);
	TestEqual(TEXT("Avoid stepping through the other forefoot on a crossed exit"),
		SelectRecoveryLead(CrossL, CrossR, HomeL, HomeR, 20., 1), 0);
	TestEqual(TEXT("Reversing sides reverses the preferred support"),
		SelectRecoveryLead(CrossR, CrossL, HomeR, HomeL, 20., 0), 1);
	TestEqual(TEXT("A clear or stationary path respects the planned lead"),
		SelectRecoveryLead(HomeL, HomeR, HomeL, HomeR, 20., 0), 0);
	const FVector AxisLocal = FVector::ForwardVector;
	const FQuat LowCut(FVector::RightVector, .48);
	const FQuat Raised = LimitBladeDip(LowCut, AxisLocal, 157., 68.);
	TestTrue(TEXT("A falling blade keeps sole clearance without reversing the slash"),
		68. + Raised.RotateVector(AxisLocal).Z * 157. >= 1.499
		&& Raised.AngularDistance(LowCut) < FMath::DegreesToRadians(4.));
	TestTrue(TEXT("The rest of the arc is unchanged"),
		LimitBladeDip(LowCut, AxisLocal, 157., 94.).Equals(LowCut));

	const FVector DroppingFoot(80., 300., -490.);
	TestTrue(TEXT("A planted foot never inherits swing momentum"),
		RecoveryFootDrift(DroppingFoot, 4.f, .2f).IsZero());
	TestTrue(TEXT("A descending foot preserves its initial velocity"),
		(RecoveryFootDrift(DroppingFoot, 18.f, 0.0001f) / 0.0001).Equals(DroppingFoot, 1.));
	const FVector Drift = RecoveryFootDrift(DroppingFoot, 18.f, .4f);
	TestTrue(TEXT("Carried motion cannot drive the foot below its support"),
		Drift.Y > 0. && Drift.Z < 0. && Drift.Z > -9.);
	const FVector L(-15, 0, 0), R(15, 15, 12), LHip(-10, 0, 0), RHip(10, 0, 0);
	const auto Clamp = [&](double Z, double Length) {
		return ApplySoftIKPelvisClamp(FVector(0, 0, Z), LHip, RHip, L, R, Length, 91., FVector::UpVector, .97);
	};
	const FVector Pelvis = Clamp(115., 95.);
	TestTrue(TEXT("Both leg reaches are satisfied on different foot heights"),
		FVector::Distance(Pelvis + LHip, L) <= 95. * .97 + 1.e-6 && FVector::Distance(Pelvis + RHip, R) <= 91. * .97 + 1.e-6);
	TestTrue(TEXT("A reachable pelvis remains unchanged"), Clamp(75., 95.).Equals(FVector(0, 0, 75.)));
	const double Edge = FMath::Sqrt(FMath::Square(95. * .97) - 25.);
	TestTrue(TEXT("Extension clamp is continuous"), FVector::Distance(Clamp(Edge - .001, 95.), Clamp(Edge + .001, 95.)) < .0021);
	TestFalse(TEXT("A nonfinite leg length cannot corrupt pose"), Clamp(110., NaN).ContainsNaN());
	const FVector Unreachable = ApplySoftIKPelvisClamp(FVector(0, 0, 100), LHip, RHip, FVector(-180, 0, 0),
		R, 95., 91., FVector::UpVector, .97);
	TestTrue(TEXT("A laterally unreachable goal cannot collapse the pelvis"), Unreachable.Z >= 65.);
	const double Slope = FMath::DegreesToRadians(12.0);
	const FPlane Floor(FVector::ZeroVector, FVector(0, -FMath::Sin(Slope), FMath::Cos(Slope)));
	const FVector Contact(0, 30, 30 * FMath::Tan(Slope));
	const FVector SwingSole[] = {Contact + FVector::UpVector * 6.0};
	TestEqual(TEXT("Downstream floor clearance does not lift a swing foot twice on a 12-degree slope"),
		FProject_JAnimNode_FootClearance::RequiredLift(SwingSole, Floor, 0.3f, 10.f), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJRecoveryReachTest, "ProjectJ.Animation.BiomechanicalRecovery.OffHandReachability", RecoveryTestFlags)

bool FProjectJRecoveryReachTest::RunTest(const FString&)
{
	const FTorsoFrame Torso = MakeTestTorso();
	const FProject_JOffHandReachabilitySettings Settings;
	for (const double Sign : {-1.0, 1.0})
	{
		FOffHandReachabilityState State;
		const FVector Shoulder(Sign * 23., 0., 48.);
		const auto Step = [&](const FVector& Target, float Dt, EProject_JOffHandReachMode Mode = EProject_JOffHandReachMode::DynamicReachGate) {
			return EvaluateOffHandReachability(Shoulder, Target, 70., Torso, 46., Sign > 0., Settings, Mode, Dt, State);
		};
		const FVector Ready = Shoulder + FVector(0, 38, 0);
		const FVector Cross = Shoulder + FVector(-Sign * 57, -4, 0);
		TestEqual(TEXT("Reachable front contact starts attached"), Step(Ready, .03f).GateAlpha, 1.f);
		BeginPassiveRegrip(State);
		TestTrue(TEXT("Recovery cannot attach on a single reachable frame"), Step(Ready, .01f).bDetached);
		TestEqual(TEXT("Back swing cancels passive rejoin"), Step(Cross, .03f).GateAlpha, 0.f);
		for (int32 Tick = 0; Tick < 20; ++Tick) { Step(Ready, .03f); }
		TestEqual(TEXT("Guarded passive catch finishes"), Step(Ready, .03f).GateAlpha, 1.f);
		const auto Detach = Step(Cross, .02f);
		TestTrue(TEXT("Mirrored cross-chest target detaches smoothly"), Detach.bDetached && Detach.GateAlpha < 1.f);
		TestEqual(TEXT("Zero delta does not teleport the blend"), Step(Cross, 0.f).GateAlpha, Detach.GateAlpha);
		TestTrue(TEXT("One safe sample does not bypass confirmation"), Step(Ready, .01f).bDetached);
		for (int32 Tick = 0; Tick < 20; ++Tick) { Step(Ready, .03f); }
		TestEqual(TEXT("Sustained safe position regains contact"), Step(Ready, .03f).GateAlpha, 1.f);
		TestTrue(TEXT("An explicit detach is honored"), Step(Ready, .02f, EProject_JOffHandReachMode::ForceDetach).bDetached);
		TestEqual(TEXT("Legacy override clears hysteresis"), Step(Cross, .02f, EProject_JOffHandReachMode::UnconstrainedLegacy).GateAlpha, 1.f);
	}
	TestTrue(TEXT("Bip01 left-hand role is recognized"), FProject_JGripArmBones::IsLeftHandBone(TEXT("Bip01-L-Hand")));
	TestTrue(TEXT("Manny left-hand role is recognized"), FProject_JGripArmBones::IsLeftHandBone(TEXT("hand_l")));
	TestFalse(TEXT("Bip01 right-hand role is distinct"), FProject_JGripArmBones::IsLeftHandBone(TEXT("Bip01-R-Hand")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJAttackRecoveryTransitionsTest, "ProjectJ.Animation.BiomechanicalRecovery.AttackRecoveryTransitions", RecoveryTestFlags)

bool FProjectJAttackRecoveryTransitionsTest::RunTest(const FString&)
{
	FMemMark Mark(FMemStack::Get());
	USkeleton* Skeleton = NewObject<USkeleton>();
	const FName Names[] = {TEXT("root"), TEXT("pelvis"), TEXT("spine_01"), TEXT("spine_02"), TEXT("spine_03"),
		TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r"),
		TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l"), TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r")};
	const int32 Parents[] = {INDEX_NONE, 0, 1, 2, 3, 4, 5, 6, 4, 8, 9, 1, 11, 12, 1, 14, 15};
	const FVector Positions[] = {{0,0,0}, {0,0,96}, {0,0,15}, {0,0,15}, {0,0,15},
		{-23,0,0}, {0,20,-10}, {15,20,0}, {23,0,0}, {0,20,-10}, {-15,20,0},
		{-10,0,0}, {0,7,-44}, {0,-7,-44}, {10,0,0}, {0,7,-44}, {0,-7,-44}};
	TArray<FBoneIndexType> Required;
	{
		FReferenceSkeletonModifier Modifier(Skeleton);
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Names); ++Index)
		{
			Modifier.Add(FMeshBoneInfo(Names[Index], Names[Index].ToString(), Parents[Index]), FTransform(Positions[Index]));
			Required.Add(Index);
		}
	}
	auto* Mesh = NewObject<USkeletalMeshComponent>();
	auto* Instance = NewObject<UProject_JPlayerAnimInstance>(Mesh);
	FProject_JCharacterAnimInstanceProxy Proxy(Instance);
	Proxy.GetRequiredBones().InitializeTo(Required, UE::Anim::FCurveFilterSettings(), *Skeleton);
	FProject_JAnimNode_AttackRecovery Node;
	Node.RecoveryProxy = &Proxy;
	Node.Initialize_AnyThread(FAnimationInitializeContext(&Proxy));
	Node.CacheBones_AnyThread(FAnimationCacheBonesContext(&Proxy));
	FPoseContext Output(&Proxy);
	auto Evaluate = [&](float Dt) {
		Node.PendingDelta = Dt;
		Output.ResetToRefPose();
		Output.CustomAttributes.Empty();
		Node.Evaluate_AnyThread(Output);
	};
	Node.Frame.Mode = 1;
	Node.Frame.bHasSecondaryGrip = true;
	Node.Frame.bCanCacheIdle = true;
	Node.Frame.StyleCacheKey = 1;
	Evaluate(.03f);
	TestTrue(TEXT("Idle is cached"), Node.bHasCachedIdle);
	Node.Frame.bCanCacheIdle = false;
	Node.Frame.Visit = 10;
	Node.Frame.bCapture = true;
	Node.Frame.bGroundedStance = true;
	Evaluate(.03f);
	TestEqual(TEXT("Capture belongs to the montage visit"), Node.CapturedVisit, 10);
	Node.Frame.bSettle = true;
	Node.Frame.bAuthoredUpperReturn = true;
	Evaluate(.03f);
	TestTrue(TEXT("Full authored return bypass leaves the settled pose untouched"),
		Node.bRecoveryBypassedAlreadyIdle && Output.Pose[Node.Hip].Equals(Proxy.GetRequiredBones().GetRefPoseTransform(Node.Hip)));
	TestFalse(TEXT("An authored bypass does not own the late catch"), Node.PoseOwnership.Matches(Node.Frame));

	Node.Frame.Visit = 11;
	Node.Frame.bAuthoredUpperReturn = false;
	Evaluate(.22f);
	TestEqual(TEXT("URO skip seeds the new visit"), Node.CapturedVisit, 11);
	TestEqual(TEXT("Missed capture sample starts with zero progress"), Node.UpperProgress, 0.f);
	Evaluate(.22f);
	TestTrue(TEXT("Hitch retains recovery and bounds progress"), Node.UpperProgress > 0.f && Node.UpperProgress < .1f);
	TestTrue(TEXT("The captured pose was already emitted. Advance by one bounded sample before publishing the catch"),
		Node.PoseOwnership.Matches(Node.Frame)
		&& FMath::IsNearlyEqual(Node.PoseOwnership.UpperPhase, MaxRecoveryEvaluationDelta / Node.UpperDuration)
		&& FMath::IsNearlyEqual(Node.PoseOwnership.UpperPhase, Node.UpperProgress));
	const auto* PosePhase = Output.CustomAttributes.Find<FNonBlendableFloatAnimationAttribute>(
		UE::Anim::FAttributeId(RecoveryUpperPhaseAttribute, FCompactPoseBoneIndex(0)));
	TestTrue(TEXT("The direct body receives the same phase on its input pose"), PosePhase
		&& FMath::IsNearlyEqual(PosePhase->Value, Proxy.GetEvaluatedAttackRecovery().UpperPhase));

	TestEqual(TEXT("Only the evaluated planted visit can request clean locomotion"),
		Proxy.GetEvaluatedAttackRecovery().PlantedVisit, Node.Frame.Visit);
	const float PhaseBeforeRebind = Node.UpperProgress;
	Node.CacheBones_AnyThread(FAnimationCacheBonesContext(&Proxy));
	TestEqual(TEXT("Rebuilding the same recovery bone layout retains the current phase"), Node.UpperProgress, PhaseBeforeRebind);
	Node.Frame.bIsMoving = true;
	Node.Frame.bGroundedStance = false;
	Evaluate(.03f);
	TestTrue(TEXT("Movement releases the legs while the passive grip follows the evaluated upper phase"),
		Node.bLowerBodyReleased && Node.PoseOwnership.Matches(Node.Frame)
		&& Proxy.GetEvaluatedAttackRecovery().PlantedVisit == INDEX_NONE
		&& Node.UpperProgress > PhaseBeforeRebind
		&& FMath::IsNearlyEqual(Node.PoseOwnership.UpperPhase, Node.UpperProgress));
	// Exercise evaluated poses with a large wrist discontinuity. A guard whose
	// history is reset by the stationary path would accept the entire turn.
	const FQuat BeforeTurn = Node.PreviousWristCS;
	const auto WristIndex = Node.Arms[1][2];
	const FQuat Original = Output.Pose[WristIndex].GetRotation();
	const FQuat Jump = (Original * FQuat(FVector::UpVector, 2.0)).GetNormalized();
	for (int32 FrameIndex = 0; FrameIndex < 2; ++FrameIndex)
	{
		Output.Pose[WristIndex].SetRotation(Jump);
		FCSPose<FCompactPose> CS;
		CS.InitPose(Output.Pose);
		Node.Delta = 1.f / 60.f;
		Node.ApplyArmContinuity(Output.Pose, CS);
		TestTrue(TEXT("Moving wrist retains bounded progress"),
			FMath::IsNearlyEqual(FMath::RadiansToDegrees(BeforeTurn.AngularDistance(Node.PreviousWristCS)),
				7.0 * (FrameIndex + 1), .01) && Node.bArmsNeedCatchup);
	}
	Node.Frame.bIsMoving = false;
	Node.Frame.bGroundedStance = true;
	Evaluate(.03f);
	TestTrue(TEXT("Returning to ground in the same visit cannot reacquire the legs"), Node.bLowerBodyReleased);
	Node.Frame.bWeaponOwnsGrip = true;
	Evaluate(.03f);
	TestTrue(TEXT("Independent weapon contact owns the pose until release"),
		Node.CapturedVisit == 11 && Node.UpperProgress == 0.f && !Node.bArmDepartCaptured);
	Node.Frame.bWeaponOwnsGrip = false;
	Evaluate(.03f);
	TestTrue(TEXT("Runtime recovery can resume from the weapon handoff capture"), Node.UpperProgress > 0.f);
	Node.Frame.bInterrupted = true;
	Evaluate(0.f);
	TestTrue(TEXT("Interrupted recovery clears anchor and filter validity even at zero delta"),
		Node.CapturedVisit == INDEX_NONE && !Node.bArmDepartCaptured && !Node.bArmsNeedCatchup && !Node.PoseOwnership.Matches(Node.Frame));
	Node.Frame.bInterrupted = false;
	Node.Frame.StyleCacheKey = 2;
	Evaluate(.03f);
	TestTrue(TEXT("Equipment change drops old idle and seeds a fresh anchor"), !Node.bHasCachedIdle && Node.CapturedVisit == 11);
	// An explicitly authored upper return is preserved even when the legs
	// still need a procedural step. Inject a non-idle hip to avoid auto bypass.
	Node.Frame.Visit = 12;
	Node.Frame.bPreserveUpperPose = Node.Frame.bAuthoredUpperReturn = true;
	Evaluate(.03f);
	Node.AnchorHipPos.Z -= 30.;
	const FQuat Authored = (Original * FQuat(FVector::ForwardVector, .7)).GetNormalized();
	Output.ResetToRefPose();
	Output.Pose[WristIndex].SetRotation(Authored);
	Node.Delta = .03f;
	Node.EvaluateRecovery(Output);
	TestTrue(TEXT("Authored upper leaves the arms untouched while the legs recover"),
		Output.Pose[WristIndex].GetRotation().Equals(Authored) && Node.UpperProgress == 1.f &&
		Node.LowerProgress > 0.f && Node.LowerProgress < 1.f && !Node.bArmsNeedCatchup);
	Node.Frame.Mode = 0;
	Evaluate(0.f);
	TestTrue(TEXT("Disabling presentation clears both clocks and all cached pose state"),
		Node.CapturedVisit == INDEX_NONE && Node.UpperProgress == 0.f && !Node.bHasCachedIdle);

	Node.Frame = {};
	Node.Frame.Mode = 1;
	// Publish the new equipment identity before seeding its outgoing pose.
	Node.Frame.StyleCacheKey = 3;
	Evaluate(.016f);
	Node.Frame.Visit = 21;
	Output.ResetToRefPose();
	const FQuat Base = Output.Pose[WristIndex].GetRotation();
	const FQuat Turn(FVector::UpVector, 2.6);
	Output.Pose[WristIndex].SetRotation(Turn * Base);
	Node.RememberRecoveryPose(Output.Pose);
	Node.Frame.Visit = Node.Frame.IncomingVisit = 22;
	Evaluate(.016f);
	TestTrue(TEXT("The incoming attack starts at the displayed wrist without inheriting the old grip"),
		Output.Pose[WristIndex].GetRotation().Equals(Turn * Base, .0001) && Node.PoseOwnership.Visit == INDEX_NONE);
	Node.Frame.IncomingWeight = .5f;
	Evaluate(.016f);
	TestTrue(TEXT("Only the remaining correction follows incoming montage weight"),
		Output.Pose[WristIndex].GetRotation().Equals(FQuat(FVector::UpVector, 1.3) * Base, .0001));
	Node.Frame.IncomingWeight = 1.f;
	Evaluate(.016f);
	TestTrue(TEXT("Full ownership removes the correction"), Node.ReturnOwner == INDEX_NONE &&
		Output.Pose[WristIndex].GetRotation().Equals(Base));
	Node.RememberRecoveryPose(Output.Pose);
	Node.Frame.Visit = Node.Frame.IncomingVisit = INDEX_NONE;
	Evaluate(.016f);
	TestEqual(TEXT("Cancellation cannot leave an offset for the next action"), Node.ReturnOwner, INDEX_NONE);
	Node.Frame.Visit = 23;
	Node.RememberRecoveryPose(Output.Pose);
	Node.Frame.Visit = Node.Frame.IncomingVisit = 24;
	Node.Frame.IncomingWeight = .1f;
	++Node.Frame.StyleCacheKey;
	Evaluate(.016f);
	TestEqual(TEXT("Changing equipment invalidates an outgoing pose before blending"), Node.ReturnOwner, INDEX_NONE);

	TestEqual(TEXT("Passive catch starts at the evaluated phase"), EvaluatePassiveGripScale(.85f, .85f), 0.f);
	TestEqual(TEXT("Passive catch reaches full weight at 99 percent"), EvaluatePassiveGripScale(.85f, .99f), 1.f);
	TestTrue(TEXT("An intermediate pose has a partial catch"), EvaluatePassiveGripScale(.85f, .92f) > .45f
		&& EvaluatePassiveGripScale(.85f, .92f) < .55f);
	FVector Wrist = FVector::ZeroVector;
	FQuat WristRotation = FQuat::Identity;
	const FQuat LargeRotation(FVector::UpVector, FMath::DegreesToRadians(160.));
	LimitWristTargetStep(Wrist, WristRotation, FVector(90, 0, 0), LargeRotation, .22f, false);
	TestTrue(TEXT("Stationary wrist-target step remains within the single-evaluation cap"),
		Wrist.Size() <= 220. / 28. + 1.e-5 && FMath::RadiansToDegrees(FQuat::Identity.AngularDistance(WristRotation)) <= 10.0001);
	return true;
}

#endif
