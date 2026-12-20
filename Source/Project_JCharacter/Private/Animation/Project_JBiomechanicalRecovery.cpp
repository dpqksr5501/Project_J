#include "Animation/Project_JBiomechanicalRecovery.h"
#include "BoneContainer.h"
#include "BonePose.h"
#include "Misc/MemStack.h"

namespace Project_J::Animation::BioRecovery
{
	namespace
	{
		FCompactPoseBoneIndex ResolveReachBone(const FBoneContainer& Bones, const TCHAR* Name)
		{
			FBoneReference Ref(Name);
			Ref.Initialize(Bones);
			return Ref.IsValidToEvaluate(Bones) ? Ref.GetCompactPoseIndex(Bones) : FCompactPoseBoneIndex(INDEX_NONE);
		}
	}

	void ResolveReachTorsoBones(const FBoneContainer& Bones, FCompactPoseBoneIndex& Pelvis, FCompactPoseBoneIndex& Spine)
	{
		Pelvis = ResolveReachBone(Bones, TEXT("pelvis"));
		if (Pelvis == INDEX_NONE) { Pelvis = ResolveReachBone(Bones, TEXT("Bip01-Pelvis")); }
		Spine = FCompactPoseBoneIndex(INDEX_NONE);
		for (const TCHAR* Name : {TEXT("spine_05"), TEXT("spine_04"), TEXT("spine_03"), TEXT("spine_02"),
			TEXT("Bip01-Spine3"), TEXT("Bip01-Spine2"), TEXT("Bip01-Spine1")})
		{
			Spine = ResolveReachBone(Bones, Name);
			if (Spine != INDEX_NONE) { break; }
		}
	}

	double ResolveReachForwardSign(const FBoneContainer& Bones, FCompactPoseBoneIndex Left, FCompactPoseBoneIndex Right)
	{
		if (Left == INDEX_NONE || Right == INDEX_NONE) { return 1.0; }
		FMemMark Mark(FMemStack::Get());
		FCompactPose Ref;
		Ref.ResetToRefPose(Bones);
		FCSPose<FCompactPose> Pose;
		Pose.InitPose(MoveTemp(Ref));
		const FVector Width = Pose.GetComponentSpaceTransform(Right).GetLocation() - Pose.GetComponentSpaceTransform(Left).GetLocation();
		auto Foot = ResolveReachBone(Bones, TEXT("foot_l"));
		auto Toe = ResolveReachBone(Bones, TEXT("ball_l"));
		if (Foot == INDEX_NONE || Toe == INDEX_NONE)
		{
			Foot = ResolveReachBone(Bones, TEXT("Bip01-L-Foot"));
			Toe = ResolveReachBone(Bones, TEXT("Bip01-L-Toe0"));
		}
		const FVector Forward = Foot != INDEX_NONE && Toe != INDEX_NONE
			? Pose.GetComponentSpaceTransform(Toe).GetLocation() - Pose.GetComponentSpaceTransform(Foot).GetLocation()
			: FVector::YAxisVector;
		return FVector::DotProduct(FVector::CrossProduct(Width, FVector::UpVector), Forward) < 0.0 ? -1.0 : 1.0;
	}

	FVector ComputeClampedAngularVelocity(const FQuat& Prev, const FQuat& Curr, float Delta, double MaxRadPerSec)
	{
		if (Delta <= UE_SMALL_NUMBER) { return FVector::ZeroVector; }
		const FQuat SafeCurr = EnsureSameHemisphere(Curr.GetNormalized(), Prev.GetNormalized());
		const FQuat Diff = (SafeCurr * Prev.Inverse()).GetNormalized();
		FVector Axis;
		float Angle = 0.f;
		Diff.ToAxisAndAngle(Axis, Angle);
		if (Angle > PI) { Angle -= TWO_PI; }
		const double Rate = FMath::Clamp(static_cast<double>(Angle) / static_cast<double>(Delta), -MaxRadPerSec, MaxRadPerSec);
		return Axis * Rate;
	}

	FVector ReferenceKneePole(const FVector& Bend, const FVector& LegAxis, const FVector& Fallback)
	{
		if (LegAxis.IsNearlyZero()) return Fallback;
		const FVector Pole = FQuat::FindBetweenNormals(LegAxis, FVector::DownVector).RotateVector(Bend);
		return Pole.GetSafeNormal2D(UE_SMALL_NUMBER, Fallback);
	}

	FVector RecoveryKneePole(const FVector& Start, const FVector& End, const FVector& LegAxis,
		const FVector& Outward, float Phase)
	{
		// A 3D guide projected onto a moving thigh-to-ankle axis can vanish
		// and reverse during a deep pivot. Turn in one fixed plane and rotate
		// that plane rigidly onto the leg so even a folded knee keeps its side.
		const double T = FMath::Clamp(double(Phase), 0., 1.);
		const double Dot = FVector::DotProduct(Start, End);
		const double Cross = Start.X * End.Y - Start.Y * End.X;
		const double Angle = Dot < 0. && FMath::Abs(Cross) < 1.e-6
			? FMath::Sign(Outward.X * End.Y - Outward.Y * End.X) * UE_DOUBLE_PI
			: FMath::Atan2(Cross, Dot);
		const FVector Guide = FQuat(FVector::UpVector, Angle * T).RotateVector(Start);
		if (LegAxis.IsNearlyZero()) return Guide;
		return FQuat::FindBetweenNormals(FVector::DownVector, LegAxis).RotateVector(Guide);
	}

	int32 SelectRecoveryLead(const FVector& Left, const FVector& Right, const FVector& GoalL,
		const FVector& GoalR, double Clearance, int32 Preferred)
	{
		// Test both the moving sole against the planted foot and the second
		// step against the first landing. Height is provided by the step arc.
		const auto Gap = [](const FVector& From, const FVector& To, const FVector& Support)
		{
			const FVector2D Step(To - From);
			const FVector2D Offset(Support - From);
			const double T = FMath::Clamp((Step | Offset) / FMath::Max(UE_DOUBLE_SMALL_NUMBER, Step.SizeSquared()), 0., 1.);
			return (Offset - Step * T).SizeSquared();
		};
		const double LeftFirst = FMath::Min(Gap(Left, GoalL, Right), Gap(Right, GoalR, GoalL));
		const double RightFirst = FMath::Min(Gap(Right, GoalR, Left), Gap(Left, GoalL, GoalR));
		if (FMath::Min(LeftFirst, RightFirst) >= FMath::Square(Clearance)
			|| FMath::Abs(LeftFirst - RightFirst) < FMath::Square(Clearance) * .15)
		{
			return Preferred;
		}
		return LeftFirst > RightFirst ? 0 : 1;
	}

	FQuat LimitBladeDip(const FQuat& Hand, const FVector& LocalAxis, double Length, double HandHeight)
	{
		if (Length <= 0. || HandHeight >= Length + 6.) return Hand;
		const FVector Dir = Hand.RotateVector(LocalAxis);
		const double Tip = HandHeight + Dir.Z * Length;
		if (Tip >= 6. || Dir.SizeSquared2D() < UE_SMALL_NUMBER) return Hand;
		// Match the baked clearance with a soft transition. Preserve the
		// horizontal cutting direction and leave the wrist rate budget intact.
		const double Lift = Tip > -3. ? FMath::Square(6. - Tip) / 18. : 1.5 - Tip;
		const double Z = FMath::Clamp(Dir.Z + Lift / Length, -1., 1.);
		FVector Raised = Dir.GetSafeNormal2D() * FMath::Sqrt(FMath::Max(0., 1. - Z * Z));
		Raised.Z = Z;
		return (FQuat::FindBetweenNormals(Dir, Raised) * Hand).GetNormalized();
	}

	FVector RecoveryFootDrift(const FVector& Velocity, float Height, float Age)
	{
		if (Height <= 5.f || Age <= 0.f || Velocity.IsNearlyZero()) return FVector::ZeroVector;
		// A swing can be cut mid-flight. Preserve its initial derivative, but
		// keep the heel clear and leave planted pivots exactly where they were.
		const double Tau = 0.046;
		const double Seconds = Tau * (1. - FMath::Exp(-Age / Tau)) * SmootherStep(5.f, 12.f, Height);
		FVector Offset = Velocity * Seconds;
		if (Offset.Z < 0.)
		{
			const double Clearance = Height * .48;
			Offset.Z /= FMath::Sqrt(1. + FMath::Square(Offset.Z / Clearance));
		}
		return Offset;
	}

	FVector DeadBlendPositionStaged(const FVector& StartPos, const FVector& StartVel, const FVector& TargetPos,
		float Age, float HoldDuration, float TotalDuration, float HalfLife)
	{
		if (TotalDuration <= UE_SMALL_NUMBER || Age >= TotalDuration) { return TargetPos; }
		const double Lambda = 0.69314718056 / FMath::Max(0.015, static_cast<double>(HalfLife));
		const double DecayIntegral = (1.0 - FMath::Exp(-Lambda * static_cast<double>(FMath::Max(0.f, Age)))) / Lambda;
		// Extrapolate momentum smoothly with bounded displacement so high attack velocities settle cleanly.
		const FVector Travel = StartVel * DecayIntegral;
		const FVector ExtrapOffset = Travel / FMath::Sqrt(1. + Travel.SizeSquared() / FMath::Square(12.));
		const FVector Extrapolated = StartPos + ExtrapOffset;
		const float Blend = SmoothStep(HoldDuration, TotalDuration, Age);
		return FMath::Lerp(Extrapolated, TargetPos, Blend);
	}

	FQuat GuardReturnRotation(const FQuat& Start, const FQuat& Guard, const FVector& AngularVelocity,
		float Age, float Phase)
	{
		// Critically damp the initial component-space rotation relative to a fixed
		// shortest arc. t*exp(-t/tau) starts with unit derivative and has a
		// bounded peak of tau/e, independent of frame rate or montage length.
		const float Progress = FMath::Clamp(Phase, 0.f, 1.f);
		const FQuat Arc = FQuat::Slerp(Start, EnsureSameHemisphere(Guard, Start), Progress).GetNormalized();
		if (Progress >= 1.f || Age <= 0.f || !FMath::IsFinite(Age) || AngularVelocity.ContainsNaN()) return Arc;
		const double Speed = AngularVelocity.Size();
		if (Speed <= UE_DOUBLE_SMALL_NUMBER) return Arc;
		constexpr double DecaySeconds = 0.067;
		const double Excursion = FMath::Min(Speed, 9.) * Age * FMath::Exp(-Age / DecaySeconds) * (1. - Progress);
		return (FQuat(AngularVelocity / Speed, Excursion) * Arc).GetNormalized();
	}

	FQuat ExtrapolateRecoveryRotation(const FQuat& StartRot, const FVector& StartAngVel,
		float Age, float HalfLife, double MaxExtrapDegrees)
	{
		const FQuat SafeStart = StartRot.ContainsNaN() ? FQuat::Identity : StartRot.GetNormalized();
		if (!FMath::IsFinite(Age) || Age <= 0.f) { return SafeStart; }
		const double SafeHalfLife = FMath::IsFinite(HalfLife) ? FMath::Max(0.015, static_cast<double>(HalfLife)) : 0.11;
		const double Lambda = 0.69314718056 / SafeHalfLife;
		const double DecayIntegral = (1.0 - FMath::Exp(-Lambda * static_cast<double>(Age))) / Lambda;
		const FVector ScaledAxis = StartAngVel.ContainsNaN() ? FVector::ZeroVector : StartAngVel * DecayIntegral;
		const double MaxAngle = FMath::IsFinite(MaxExtrapDegrees) ? FMath::DegreesToRadians(FMath::Max(0., MaxExtrapDegrees)) : 0.;
		// Preserve entry velocity and continuously brake toward the excursion
		// limit. A hard clamp changes angular speed to zero in a single sample.
		const double Travel = ScaledAxis.Size();
		const double Angle = MaxAngle > UE_DOUBLE_SMALL_NUMBER
			? Travel / FMath::Sqrt(1. + FMath::Square(Travel / MaxAngle)) : 0.;
		FQuat Extrapolated = SafeStart;
		if (Angle > UE_DOUBLE_SMALL_NUMBER)
		{
			Extrapolated = (FQuat(ScaledAxis.GetSafeNormal(), Angle) * Extrapolated).GetNormalized();
		}
		return Extrapolated;
	}

	FQuat DeadBlendRotationStaged(const FQuat& StartRot, const FVector& StartAngVel, const FQuat& TargetRot,
		float Age, float HoldDuration, float TotalDuration, float HalfLife, double MaxExtrapDegrees, ERotationPath Path)
	{
		const FQuat SafeEnd = TargetRot.ContainsNaN()
			? (StartRot.ContainsNaN() ? FQuat::Identity : StartRot.GetNormalized()) : TargetRot.GetNormalized();
		if (!FMath::IsFinite(TotalDuration) || TotalDuration <= UE_SMALL_NUMBER || Age >= TotalDuration) { return SafeEnd; }
		const FQuat Extrapolated = ExtrapolateRecoveryRotation(StartRot, StartAngVel, Age, HalfLife, MaxExtrapDegrees);
		if (!FMath::IsFinite(Age) || Age <= 0.f) { return Extrapolated; }
		const float LastHold = FMath::Max(0.f, TotalDuration - 0.015f);
		const float Hold = FMath::IsFinite(HoldDuration) ? FMath::Clamp(HoldDuration, 0.f, LastHold) : 0.f;
		const float Blend = SmoothStep(Hold, TotalDuration, Age);
		// Recomputing the shortest path from the advancing extrapolation flips
		// a half-turn when it crosses 180 degrees. Keep the tracked endpoint.
		if (Path == ERotationPath::ContinuousTarget)
		{
			const double Dot = Extrapolated | SafeEnd;
			// Antipodal quaternions represent the same pose and have no unique full arc.
			if (Dot < 0. && Dot > -1. + UE_DOUBLE_KINDA_SMALL_NUMBER)
			{
				return FQuat::SlerpFullPath(Extrapolated, SafeEnd, Blend);
			}
		}
		return FQuat::Slerp(Extrapolated, SafeEnd, Blend);
	}

	FTorsoFrame BuildTorsoFrame(const FVector& PelvisPos, const FVector& SpineTopPos,
		const FVector& LeftShoulderPos, const FVector& RightShoulderPos,
		const FVector& RefForwardHint, double ForwardCrossSign)
	{
		FTorsoFrame Frame;
		if (PelvisPos.ContainsNaN() || SpineTopPos.ContainsNaN() || LeftShoulderPos.ContainsNaN() || RightShoulderPos.ContainsNaN())
		{
			return Frame;
		}
		const FVector SpineVec = SpineTopPos - PelvisPos;
		const FVector ShoulderVec = RightShoulderPos - LeftShoulderPos;
		if (SpineVec.SizeSquared() < 1.0 || ShoulderVec.SizeSquared() < 1.0)
		{
			return Frame;
		}
		Frame.Up = SpineVec.GetSafeNormal();
		FVector Right = ShoulderVec - Frame.Up * FVector::DotProduct(ShoulderVec, Frame.Up);
		if (!Right.Normalize()) { return Frame; }
		Frame.Right = Right;
		// In UE's left-handed coordinate system, Cross(Right, Up) * ForwardCrossSign ALWAYS points out of
		// the character's true chest front regardless of spine twist or 180-deg pivot turns!
		// Never flip by Dot(Forward, RefForwardHint) < 0, which caused 180-deg frame flips whenever a slash
		// twisted the torso past 90 degrees!
		const double Sign = (ForwardCrossSign < 0.0) ? -1.0 : 1.0;
		FVector Forward = (FVector::CrossProduct(Frame.Right, Frame.Up) * Sign).GetSafeNormal();
		if (Forward.IsNearlyZero())
		{
			Forward = RefForwardHint.GetSafeNormal();
		}
		Frame.Forward = Forward;
		Frame.Center = FMath::Lerp(PelvisPos, SpineTopPos, 0.56);
		Frame.SpineTop = SpineTopPos;
		const double ShoulderHalf = 0.5 * ShoulderVec.Size();
		Frame.Radius = FMath::Clamp(ShoulderHalf * 0.72 + 5.0, 13.0, 24.0);
		Frame.MinZ = FMath::Min(PelvisPos.Z, SpineTopPos.Z) - 8.0;
		// Extend cylinder up through neck and head so weapons NEVER cut across throat or face!
		Frame.MaxZ = FMath::Max(LeftShoulderPos.Z, RightShoulderPos.Z) + 38.0;
		Frame.bValid = true;
		return Frame;
	}

	FVector EvaluateOuterArcHandPosition(const FVector& StartHandPos, const FVector& TargetHandPos,
		const FTorsoFrame& Torso, bool bIsRightArm, float Phase, double HandClearance)
	{
		const float W = SmootherStep(0.f, 1.f, Phase);
		if (!Torso.bValid)
		{
			return FMath::Lerp(StartHandPos, TargetHandPos, W);
		}
		auto ToCyl = [&Torso](const FVector& P, double& OutAngle, double& OutRadius, double& OutHeight)
		{
			const FVector D = P - Torso.Center;
			const double F = FVector::DotProduct(D, Torso.Forward);
			const double R = FVector::DotProduct(D, Torso.Right);
			OutHeight = FVector::DotProduct(D, Torso.Up);
			OutAngle = FMath::Atan2(R, F); // 0=Forward, +PI/2=Right, -PI/2=Left
			OutRadius = FMath::Sqrt(F * F + R * R);
		};

		double A0 = 0.0, R0 = 0.0, H0 = 0.0;
		double A1 = 0.0, R1 = 0.0, H1 = 0.0;
		ToCyl(StartHandPos, A0, R0, H0);
		ToCyl(TargetHandPos, A1, R1, H1);

		// Constrain angle unwrapping to each arm's anatomically reachable front/lateral hemisphere.
		// Use a generous 148-deg limit on the opposite side so wide cross-body follow-throughs (e.g. -120 deg)
		// ALWAYS sweep cleanly across the FRONT of the chest instead of wrapping behind the back!
		const double OppWrapLimit = FMath::DegreesToRadians(148.0);
		const double SameMaxLimit = FMath::DegreesToRadians(162.0);
		if (bIsRightArm)
		{
			while (A0 < -OppWrapLimit) { A0 += TWO_PI; }
			while (A1 < -OppWrapLimit) { A1 += TWO_PI; }
			A0 = FMath::Clamp(A0, -OppWrapLimit, SameMaxLimit);
			A1 = FMath::Clamp(A1, -OppWrapLimit, SameMaxLimit);
		}
		else
		{
			while (A0 > OppWrapLimit) { A0 -= TWO_PI; }
			while (A1 > OppWrapLimit) { A1 -= TWO_PI; }
			A0 = FMath::Clamp(A0, -SameMaxLimit, OppWrapLimit);
			A1 = FMath::Clamp(A1, -SameMaxLimit, OppWrapLimit);
		}

		const double Angle = FMath::Lerp(A0, A1, static_cast<double>(W));
		// Smooth C2 cross-centerline factor: triggers both when A0 & A1 straddle 0 AND when the arm starts
		// on the opposite side of the torso even if Guard Idle sits near A1 = 0!
		const double CrossStraddle = static_cast<double>(SmootherStep(-0.08f, 0.30f, static_cast<float>(-A0 * A1)));
		const double OppSideStart = bIsRightArm
			? static_cast<double>(SmootherStep(0.10f, -0.55f, static_cast<float>(A0)))
			: static_cast<double>(SmootherStep(-0.10f, 0.55f, static_cast<float>(A0)));
		const double CrossFactor = FMath::Max(CrossStraddle, OppSideStart);
		const double AngleSweep = FMath::Min(1.0, FMath::Abs(A1 - A0) / PI);

		// Sweep generously outward & slightly lower when crossing chest centerline so both forearm and longblade clear cleanly!
		const double DipCm = 1.5 + 4.0 * CrossFactor + 1.5 * AngleSweep;
		const double Height = FMath::Lerp(H0, H1, static_cast<double>(W))
			- FMath::Sin(PI * static_cast<double>(W)) * DipCm;

		const double ArcBump = FMath::Sin(PI * static_cast<double>(W)) * (16.5 * CrossFactor + 6.0 * AngleSweep);
		const double MinMidRadius = Torso.Radius + HandClearance + (6.5 * CrossFactor) * FMath::Sin(PI * static_cast<double>(W));
		const double Radius = FMath::Max(FMath::Lerp(R0, R1, static_cast<double>(W)) + ArcBump, MinMidRadius);

		const FVector Candidate = Torso.Center
			+ Torso.Forward * (Radius * FMath::Cos(Angle))
			+ Torso.Right * (Radius * FMath::Sin(Angle))
			+ Torso.Up * Height;

		return EnforceTorsoClearance(Candidate, Torso, bIsRightArm, HandClearance);
	}

	FVector EnforceTorsoClearance(const FVector& HandPos, const FTorsoFrame& Torso,
		bool bIsRightArm, double HandClearance)
	{
		if (!Torso.bValid)
		{
			return HandPos;
		}
		// Smooth C2 vertical envelope instead of hard MinZ/MaxZ cutoff cliffs!
		const double ZWeight = static_cast<double>(
			SmootherStep(static_cast<float>(Torso.MinZ - 8.0), static_cast<float>(Torso.MinZ + 6.0), static_cast<float>(HandPos.Z))
			* (1.f - SmootherStep(static_cast<float>(Torso.MaxZ - 8.0), static_cast<float>(Torso.MaxZ + 6.0), static_cast<float>(HandPos.Z))));
		if (ZWeight <= UE_DOUBLE_SMALL_NUMBER)
		{
			return HandPos;
		}
		const FVector D = HandPos - Torso.Center;
		const double Height = FVector::DotProduct(D, Torso.Up);
		FVector Planar = D - Torso.Up * Height;
		const double Dist = Planar.Size();
		// Smooth C2 neck/chin clearance ramp over 20cm (eliminates hard cliffs!)
		const double NeckBonus = 5.5 * static_cast<double>(
			SmootherStep(static_cast<float>(Torso.SpineTop.Z - 14.0), static_cast<float>(Torso.SpineTop.Z + 6.0), static_cast<float>(HandPos.Z)));
		const double MinRadius = Torso.Radius + HandClearance + NeckBonus;
		if (Dist >= MinRadius)
		{
			return HandPos;
		}
		const double SideSign = bIsRightArm ? 1.0 : -1.0;
		const FVector SafeSideOut = (Torso.Forward * 0.65 + Torso.Right * (SideSign * 0.76)).GetSafeNormal();
		FVector OutDir = (Dist > 1.0) ? (Planar / Dist) : SafeSideOut;
		// Smoothly redirect rear-facing normals toward front-side exterior (zero instant direction flip!)
		const double BackBlend = static_cast<double>(
			SmootherStep(-0.05f, -0.55f, static_cast<float>(FVector::DotProduct(OutDir, Torso.Forward))));
		if (BackBlend > UE_DOUBLE_SMALL_NUMBER)
		{
			OutDir = FMath::Lerp(OutDir, SafeSideOut, BackBlend).GetSafeNormal();
		}
		const FVector PushedPos = Torso.Center + OutDir * MinRadius + Torso.Up * Height;
		return FMath::Lerp(HandPos, PushedPos, ZWeight);
	}

	namespace
	{
		// Closest radial point on the segment portion inside the cylinder's vertical band.
		bool FindCylinderClosestPoint(const FTorsoFrame& Torso, const FVector& Start, const FVector& End,
			FVector& OutRadial, double& OutT)
		{
			const FVector Segment = End - Start;
			double MinT = 0., MaxT = 1.;
			if (FMath::Abs(Segment.Z) > UE_DOUBLE_SMALL_NUMBER)
			{
				const double A = (Torso.MinZ - Start.Z) / Segment.Z;
				const double B = (Torso.MaxZ - Start.Z) / Segment.Z;
				MinT = FMath::Max(MinT, FMath::Min(A, B));
				MaxT = FMath::Min(MaxT, FMath::Max(A, B));
				if (MinT > MaxT) { return false; }
			}
			else if (Start.Z < Torso.MinZ || Start.Z > Torso.MaxZ)
			{
				return false;
			}

			const FVector RadialStart = FVector::VectorPlaneProject(Start - Torso.Center, Torso.Up);
			const FVector RadialDir = FVector::VectorPlaneProject(Segment, Torso.Up);
			const double LengthSq = RadialDir.SizeSquared();
			OutT = LengthSq > UE_DOUBLE_SMALL_NUMBER
				? FMath::Clamp(-FVector::DotProduct(RadialStart, RadialDir) / LengthSq, MinT, MaxT) : MinT;
			OutRadial = RadialStart + RadialDir * OutT;
			return true;
		}

		FVector GetCylinderPenetration(const FTorsoFrame& Torso, const FVector& Start, const FVector& End,
			const FVector& SafeOut, double Radius, double& OutT)
		{
			FVector Radial;
			if (!FindCylinderClosestPoint(Torso, Start, End, Radial, OutT)) { return FVector::ZeroVector; }
			const double Dist = Radial.Size();
			if (Dist >= Radius) { return FVector::ZeroVector; }
			FVector Direction = Dist > UE_DOUBLE_SMALL_NUMBER ? Radial / Dist : SafeOut;
			if (Dist <= UE_DOUBLE_SMALL_NUMBER)
			{
				const FVector Tangent = FVector::CrossProduct(End - Start, Torso.Up).GetSafeNormal();
				if (!Tangent.IsNearlyZero())
				{
					Direction = FVector::DotProduct(Tangent, SafeOut) >= 0. ? Tangent : -Tangent;
				}
			}
			return Direction * (Radius - Dist);
		}
	}

	FVector EnforceBladeAndTorsoClearance(const FVector& HandPos, const FQuat& HandRot, const FTorsoFrame& Torso,
		bool bIsRightArm, double HandClearance,
		const FVector* BladeAxisInHandLocal, float BladeLengthCm, FQuat* InOutHandRot,
		const FVector* ShoulderPos)
	{
		FVector SafeHand = EnforceTorsoClearance(HandPos, Torso, bIsRightArm, HandClearance);
		if (!Torso.bValid)
		{
			return SafeHand;
		}

		const double SideSign = bIsRightArm ? 1.0 : -1.0;
		const FVector SafeOut = (Torso.Forward * 0.78 + Torso.Right * (SideSign * 0.62)).GetSafeNormal();

		// 1. Forearm-chord clearance: if the shoulder-to-hand segment cuts through the chest cylinder
		// (happens whenever the right hand crosses to the left side), push the wrist forward-outward
		// so the entire forearm & elbow stay cleanly IN FRONT of the ribcage!
		if (ShoulderPos)
		{
			const double ForearmKeepOut = Torso.Radius + 8.5;
			FVector ForearmPush = FVector::ZeroVector;
			const double ChordSamples[2] = { 0.46, 0.72 };
			for (int32 SIdx = 0; SIdx < 2; ++SIdx)
			{
				const FVector ChordPt = FMath::Lerp(*ShoulderPos, SafeHand, ChordSamples[SIdx]);
				const double ZWeight = static_cast<double>(
					SmootherStep(static_cast<float>(Torso.MinZ - 8.0), static_cast<float>(Torso.MinZ + 6.0), static_cast<float>(ChordPt.Z))
					* (1.f - SmootherStep(static_cast<float>(Torso.MaxZ - 8.0), static_cast<float>(Torso.MaxZ + 6.0), static_cast<float>(ChordPt.Z))));
				if (ZWeight <= UE_DOUBLE_SMALL_NUMBER) { continue; }
				const FVector D = ChordPt - Torso.Center;
				const FVector Planar = D - Torso.Up * FVector::DotProduct(D, Torso.Up);
				const double Dist = Planar.Size();
				if (Dist < ForearmKeepOut)
				{
					const double Pen = (ForearmKeepOut - Dist) * ZWeight;
					const FVector Away = (Dist > 1.0 && FVector::DotProduct(Planar / Dist, Torso.Forward) > -0.15)
						? FMath::Lerp(Planar / Dist, SafeOut, 0.60).GetSafeNormal()
						: SafeOut;
					ForearmPush += Away * (Pen * 1.40);
				}
			}
			if (!ForearmPush.IsNearlyZero())
			{
				SafeHand += ForearmPush.GetClampedToMaxSize(24.0);
				SafeHand = EnforceTorsoClearance(SafeHand, Torso, bIsRightArm, HandClearance);
			}
		}

		// 2. Real 3D blade-segment clearance (O(1) segment-to-cylinder closest point + outward tip tilt)
		const bool bHasBlade = BladeAxisInHandLocal && !BladeAxisInHandLocal->ContainsNaN()
			&& !BladeAxisInHandLocal->IsNearlyZero() && FMath::IsFinite(BladeLengthCm) && BladeLengthCm > 15.f;
		const FVector BladeAxis = bHasBlade ? BladeAxisInHandLocal->GetSafeNormal() : FVector::ZeroVector;
		FVector BladeDir = bHasBlade ? HandRot.RotateVector(BladeAxis).GetSafeNormal() : FVector::ZeroVector;
		if (bHasBlade)
		{
			double UnusedT = 0.;
			const FVector SoftPush = GetCylinderPenetration(Torso, SafeHand, SafeHand + BladeDir * BladeLengthCm,
				SafeOut, Torso.Radius + 11.5, UnusedT);
			const double Penetration = SoftPush.Size();
			if (Penetration > 0.5)
			{
				const FVector TargetDir = (BladeDir * 0.62 + SafeOut * 0.38).GetSafeNormal();
				const FVector Axis = FVector::CrossProduct(BladeDir, TargetDir).GetSafeNormal();
				if (InOutHandRot && !Axis.IsNearlyZero())
				{
					const double Deflection = FMath::DegreesToRadians(24.0 * FMath::Clamp(Penetration / 16.0, 0.0, 1.0));
					*InOutHandRot = (FQuat(Axis, Deflection) * HandRot).GetNormalized();
					BladeDir = InOutHandRot->RotateVector(BladeAxis).GetSafeNormal();
				}
				SafeHand = EnforceTorsoClearance(SafeHand + (SoftPush * 0.78).GetClampedToMaxSize(20.), Torso, bIsRightArm, HandClearance);
			}
		}

		// Correct residual penetration after the soft bias. Limit the work to fixed passes;
		// the IK solver still constrains the final pose to real arm length.
		for (int32 Pass = 0; Pass < 3; ++Pass)
		{
			double T = 0.;
			FVector Push = FVector::ZeroVector;
			if (ShoulderPos)
			{
				const FVector ChordStart = FMath::Lerp(*ShoulderPos, SafeHand, 0.20);
				Push = GetCylinderPenetration(Torso, ChordStart, SafeHand, SafeOut, Torso.Radius + 0.1, T);
				SafeHand += (Push / FMath::Lerp(0.20, 1.0, T)).GetClampedToMaxSize(24.);
			}
			if (bHasBlade)
			{
				const FVector BladePush = GetCylinderPenetration(Torso, SafeHand, SafeHand + BladeDir * BladeLengthCm,
					SafeOut, Torso.Radius + 0.1, T);
				SafeHand += BladePush;
				if (BladePush.IsNearlyZero() && Push.IsNearlyZero()) { break; }
			}
			else if (Push.IsNearlyZero()) { break; }
		}
		return SafeHand;
	}

	FVector ComputeAnatomicalElbowPole(const FVector& ShoulderPos, const FVector& ElbowPos,
		const FVector& HandPos, const FTorsoFrame& Torso, bool bIsRightArm)
	{
		const double SideSign = bIsRightArm ? 1.0 : -1.0;
		// When the hand crosses in front of the chest to the opposite side, bias the elbow pole FORWARD-OUTWARD-DOWN
		// instead of backward so the elbow NEVER stabs into the ribcage!
		double CrossChest = 0.0;
		if (Torso.bValid)
		{
			const double SameSideCoord = FVector::DotProduct(HandPos - Torso.Center, Torso.Right * SideSign);
			CrossChest = static_cast<double>(SmootherStep(8.0f, -18.0f, static_cast<float>(SameSideCoord)));
		}
		const double FwdWeight = FMath::Lerp(-0.30, 0.56, CrossChest);
		const FVector DefaultPole = Torso.bValid
			? (Torso.Right * (SideSign * 0.68) - Torso.Up * 0.56 + Torso.Forward * FwdWeight).GetSafeNormal()
			: FVector(-SideSign * 0.72, -0.30, -0.56).GetSafeNormal();

		const FVector ArmAxis = (HandPos - ShoulderPos).GetSafeNormal();
		if (ArmAxis.IsNearlyZero()) { return DefaultPole; }

		FVector RawBend = (ElbowPos - ShoulderPos) - ArmAxis * FVector::DotProduct(ElbowPos - ShoulderPos, ArmAxis);
		if (!RawBend.Normalize()) { return DefaultPole; }

		const double DefaultWeight = FMath::Lerp(0.45, 0.72, CrossChest);
		FVector Pole = (RawBend * (1.0 - DefaultWeight) + DefaultPole * DefaultWeight).GetSafeNormal();
		if (Torso.bValid)
		{
			// Prevent elbow collapsing inward into the ribcage
			const double Inward = FVector::DotProduct(Pole, Torso.Right * (-SideSign));
			if (Inward > 0.20)
			{
				Pole = (Pole + Torso.Right * (SideSign * (Inward + 0.05)) + Torso.Forward * (0.35 * CrossChest) - Torso.Up * 0.25).GetSafeNormal();
			}
			// Prevent upward "chicken-wing" elbow inversion above the shoulder!
			const double Upward = FVector::DotProduct(Pole, Torso.Up);
			if (Upward > 0.05)
			{
				Pole = (Pole - Torso.Up * (Upward + 0.30) + Torso.Right * (SideSign * 0.22)).GetSafeNormal();
			}
		}
		return Pole.IsNearlyZero() ? DefaultPole : Pole;
	}

	FVector ApplySoftIKPelvisClamp(const FVector& DesiredPelvis, const FVector& HipToThighL,
		const FVector& HipToThighR, const FVector& FootL, const FVector& FootR,
		double MaxLegLenL, double MaxLegLenR, const FVector& UpAxis, double SoftRatio)
	{
		if (DesiredPelvis.ContainsNaN()) { return FVector::ZeroVector; }
		if (UpAxis.ContainsNaN() || !FMath::IsFinite(SoftRatio) || SoftRatio <= 0.) { return DesiredPelvis; }
		const FVector Up = UpAxis.GetSafeNormal();
		if (Up.IsNearlyZero()) { return DesiredPelvis; }

		const auto Lowering = [&](const FVector& HipToThigh, const FVector& Foot, double MaxLen)
		{
			if (!FMath::IsFinite(MaxLen) || MaxLen <= 1.0 || HipToThigh.ContainsNaN() || Foot.ContainsNaN()) { return 0.0; }
			const FVector Offset = DesiredPelvis + HipToThigh - Foot;
			const double Height = FVector::DotProduct(Offset, Up);
			const double Limit = MaxLen * FMath::Min(SoftRatio, 1.0);
			const double HorizontalSq = (Offset - Height * Up).SizeSquared();
			const double ReachableHeight = FMath::Sqrt(FMath::Max(0., Limit * Limit - HorizontalSq));
			// An already raised foot cannot be made more reachable by lowering the hips past it.
			return FMath::Max(0., Height - ReachableHeight);
		};
		// Invalid or laterally unreachable goals must not collapse the stance.
		constexpr double MaxLowering = 35.0;
		const double RequiredLowering = FMath::Max(Lowering(HipToThighL, FootL, MaxLegLenL),
			Lowering(HipToThighR, FootR, MaxLegLenR));
		return DesiredPelvis - Up * FMath::Min(RequiredLowering, MaxLowering);
	}

	FOffHandReachabilityResult EvaluateOffHandReachability(
		const FVector& ShoulderPos,
		const FVector& TargetPos,
		double MaxArmLength,
		const FTorsoFrame& Torso,
		double ShoulderWidth,
		bool bIsRightOffHand,
		const FProject_JOffHandReachabilitySettings& Settings,
		EProject_JOffHandReachMode ModeOverride,
		float DeltaTime,
		FOffHandReachabilityState& InOutState)
	{
		FOffHandReachabilityResult Out;
		const bool bForceDetach = ModeOverride == EProject_JOffHandReachMode::ForceDetach;
		if (!bForceDetach && (ModeOverride == EProject_JOffHandReachMode::UnconstrainedLegacy
			|| (ModeOverride == EProject_JOffHandReachMode::UseProfileDefault && !Settings.bEnableReachabilityGate)))
		{
			InOutState = {};
			return Out;
		}
		if (ShoulderPos.ContainsNaN() || TargetPos.ContainsNaN() || !FMath::IsFinite(MaxArmLength) || MaxArmLength <= 1.0)
		{
			InOutState = {};
			Out.bDetached = true;
			Out.GateAlpha = 0.f;
			return Out;
		}
		const FProject_JOffHandReachabilitySettings DefaultSettings;
		const auto& SafeSettings = Settings.IsValid() ? Settings : DefaultSettings;

		const float ReachBoost = (ModeOverride == EProject_JOffHandReachMode::ExtendedReach) ? 0.06f : 0.0f;
		const float ForwardMargin = (ModeOverride == EProject_JOffHandReachMode::ExtendedReach) ? 8.0f : 0.0f;

		const double Dist = FVector::Distance(ShoulderPos, TargetPos);
		const float ReachRatio = static_cast<float>(Dist / MaxArmLength);
		Out.ReachRatio = ReachRatio;

		const float DetachReach = FMath::Clamp(SafeSettings.DetachReachRatio + ReachBoost, 0.65f, 1.15f);
		const float ReattachReach = FMath::Clamp(FMath::Min(SafeSettings.ReattachReachRatio + ReachBoost * 0.5f, DetachReach - 0.04f), 0.55f, 1.05f);

		bool bShouldDetach = bForceDetach || (ReachRatio > DetachReach);
		bool bCanReattach = !bForceDetach && (ReachRatio <= ReattachReach);

		// Torso, behind-head, cross-body & occlusion checks (skipped gracefully on minimal test skeletons without torso bones)
		if (Torso.bValid && !bForceDetach)
		{
			const FVector Delta = TargetPos - ShoulderPos;
			const double Forward = FVector::DotProduct(Delta, Torso.Forward);
			const double Up = FVector::DotProduct(Delta, Torso.Up);
			// Positive Inward = crossing toward the opposite shoulder across the chest
			const double InwardSign = bIsRightOffHand ? -1.0 : 1.0;
			const double Inward = FVector::DotProduct(Delta, Torso.Right) * InwardSign;
			const double SafeShoulderW = FMath::Max(20.0, ShoulderWidth);

			// 1. Behind shoulder plane (wrapping behind the back)
			const bool bBehindBackDetach = Forward < static_cast<double>(SafeSettings.MinForwardOffsetCm - ForwardMargin);
			const bool bBehindBackSafe = Forward >= static_cast<double>(SafeSettings.ReattachForwardOffsetCm - ForwardMargin * 0.5f);

			// 2. Behind / above head (left arm whipping behind the head/ear during high swings & recoveries!)
			const bool bBehindHeadDetach = (Up > static_cast<double>(SafeSettings.BehindHeadHeightCm))
				&& (Forward < static_cast<double>(SafeSettings.BehindHeadForwardCm - ForwardMargin));
			const bool bBehindHeadSafe = (Up <= static_cast<double>(SafeSettings.BehindHeadHeightCm - 3.0f))
				|| (Forward >= static_cast<double>(SafeSettings.BehindHeadForwardCm + 6.0f));

			// 3. Extreme cross-body pull behind opposite shoulder
			const bool bCrossDetach = (Inward > SafeShoulderW * static_cast<double>(SafeSettings.MaxCrossBodyRatio + ReachBoost))
				&& (Forward < 14.0);
			const bool bCrossSafe = (Inward <= SafeShoulderW * static_cast<double>(SafeSettings.MaxCrossBodyRatio - 0.14f))
				|| (Forward >= 20.0);

			// 4. Arm segment slicing deep through torso / neck / head cylinder
			bool bOccludedDetach = false;
			bool bOccludedSafe = true;
			if (SafeSettings.TorsoOcclusionRatio > UE_SMALL_NUMBER && Forward < 18.0)
			{
				const FVector AxisBottom = Torso.Center - Torso.Up * 18.0;
				const FVector AxisTop = Torso.SpineTop + Torso.Up * 34.0;
				FVector OnArm, OnTorso;
				// Exclude the shoulder attachment and use exact closest points on the remaining reach.
				FMath::SegmentDistToSegmentSafe(FMath::Lerp(ShoulderPos, TargetPos, 1.0 / 6.0),
					TargetPos, AxisBottom, AxisTop, OnArm, OnTorso);
				const double MinAxisDist = FVector::Distance(OnArm, OnTorso);
				const double DetachRadius = Torso.Radius * static_cast<double>(SafeSettings.TorsoOcclusionRatio);
				const double ReattachRadius = Torso.Radius * static_cast<double>(SafeSettings.TorsoOcclusionRatio + 0.14f);
				bOccludedDetach = MinAxisDist < DetachRadius;
				bOccludedSafe = MinAxisDist >= ReattachRadius;
			}

			bShouldDetach |= (bBehindBackDetach || bBehindHeadDetach || bCrossDetach || bOccludedDetach);
			bCanReattach &= (bBehindBackSafe && bBehindHeadSafe && bCrossSafe && bOccludedSafe);
		}

		// Hysteresis state update
		const float SafeDt = FMath::Min(SanitizeRecoveryDelta(DeltaTime), MaxRecoveryEvaluationDelta);
		if (!InOutState.bInitialized)
		{
			InOutState.bInitialized = true;
			InOutState.bDetached = bShouldDetach;
			InOutState.SmoothedGateAlpha = bShouldDetach ? 0.0f : 1.0f;
			InOutState.ReattachConfirmTimer = 0.0f;
		}
		else if (bShouldDetach)
		{
			InOutState.bDetached = true;
			InOutState.ReattachConfirmTimer = 0.0f;
		}
		else if (InOutState.bDetached)
		{
			if (bCanReattach)
			{
				InOutState.ReattachConfirmTimer += SafeDt;
				if (InOutState.ReattachConfirmTimer >= SafeSettings.ReattachConfirmSeconds)
				{
					InOutState.bDetached = false;
					InOutState.ReattachConfirmTimer = 0.0f;
				}
			}
			else
			{
				InOutState.ReattachConfirmTimer = 0.0f;
			}
		}

		const float TargetAlpha = InOutState.bDetached ? 0.0f : 1.0f;
		if (SafeDt > UE_SMALL_NUMBER)
		{
			const float Rate = (TargetAlpha < InOutState.SmoothedGateAlpha)
				? (1.0f / FMath::Max(0.01f, SafeSettings.DetachBlendTime))
				: (1.0f / FMath::Max(0.02f, SafeSettings.ReattachBlendTime));
			InOutState.SmoothedGateAlpha = FMath::FInterpConstantTo(InOutState.SmoothedGateAlpha, TargetAlpha, SafeDt, Rate);
		}

		// Apply smoothstep shaping for silky C1 release & re-grip
		const float ShapedAlpha = SmootherStep(0.0f, 1.0f, InOutState.SmoothedGateAlpha);
		Out.GateAlpha = ShapedAlpha;
		Out.bDetached = InOutState.bDetached;
		// Subtle organic clavicle protraction right before detaching (80%..94% reach)
		Out.ClavicleProtractAlpha = SmootherStep(SafeSettings.ClavicleProtractStartRatio, DetachReach, ReachRatio) * ShapedAlpha;
		return Out;
	}
}
