#include "Animation/Project_JBiomechanicalRecovery.h"

namespace Project_J::Animation::BioRecovery
{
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

	FVector DeadBlendPosition(const FVector& StartPos, const FVector& StartVel, const FVector& TargetPos,
		float Age, float Duration, float HalfLife)
	{
		return DeadBlendPositionStaged(StartPos, StartVel, TargetPos, Age, 0.f, Duration, HalfLife);
	}

	FVector DeadBlendPositionStaged(const FVector& StartPos, const FVector& StartVel, const FVector& TargetPos,
		float Age, float HoldDuration, float TotalDuration, float HalfLife)
	{
		if (TotalDuration <= UE_SMALL_NUMBER || Age >= TotalDuration) { return TargetPos; }
		const double Lambda = 0.69314718056 / FMath::Max(0.015, static_cast<double>(HalfLife));
		const double DecayIntegral = (1.0 - FMath::Exp(-Lambda * static_cast<double>(FMath::Max(0.f, Age)))) / Lambda;
		// Extrapolate momentum smoothly with bounded displacement so high attack velocities settle cleanly.
		const FVector ExtrapOffset = (StartVel * DecayIntegral).GetClampedToMaxSize(12.0);
		const FVector Extrapolated = StartPos + ExtrapOffset;
		const float Blend = SmootherStep(HoldDuration, TotalDuration, Age);
		return FMath::Lerp(Extrapolated, TargetPos, Blend);
	}

	FQuat DeadBlendRotation(const FQuat& StartRot, const FVector& StartAngVel, const FQuat& TargetRot,
		float Age, float Duration, float HalfLife)
	{
		return DeadBlendRotationStaged(StartRot, StartAngVel, TargetRot, Age, 0.f, Duration, HalfLife);
	}

	FQuat DeadBlendRotationStaged(const FQuat& StartRot, const FVector& StartAngVel, const FQuat& TargetRot,
		float Age, float HoldDuration, float TotalDuration, float HalfLife, double MaxExtrapDegrees)
	{
		if (TotalDuration <= UE_SMALL_NUMBER || Age >= TotalDuration) { return TargetRot.GetNormalized(); }
		const double Lambda = 0.69314718056 / FMath::Max(0.015, static_cast<double>(HalfLife));
		const double DecayIntegral = (1.0 - FMath::Exp(-Lambda * static_cast<double>(FMath::Max(0.f, Age)))) / Lambda;
		const FVector ScaledAxis = StartAngVel * DecayIntegral;
		const double Angle = FMath::Min(ScaledAxis.Size(), FMath::DegreesToRadians(MaxExtrapDegrees));
		FQuat Extrapolated = StartRot.GetNormalized();
		if (Angle > UE_DOUBLE_SMALL_NUMBER)
		{
			Extrapolated = (FQuat(ScaledAxis.GetSafeNormal(), Angle) * Extrapolated).GetNormalized();
		}
		const FQuat SafeTarget = EnsureSameHemisphere(TargetRot.GetNormalized(), Extrapolated);
		const float Blend = SmootherStep(HoldDuration, TotalDuration, Age);
		return FQuat::Slerp(Extrapolated, SafeTarget, Blend).GetNormalized();
	}

	FTorsoFrame BuildTorsoFrame(const FVector& PelvisPos, const FVector& SpineTopPos,
		const FVector& LeftShoulderPos, const FVector& RightShoulderPos,
		const FVector& RefForwardHint, double ForwardCrossSign)
	{
		FTorsoFrame Frame;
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
		const double BladeKeepOut = Torso.Radius + 11.5;
		FVector PushAccum = FVector::ZeroVector;
		double MaxPenetration = 0.0;

		if (BladeAxisInHandLocal && !BladeAxisInHandLocal->IsNearlyZero() && BladeLengthCm > 15.f)
		{
			const FVector BladeDir = HandRot.RotateVector(BladeAxisInHandLocal->GetSafeNormal()).GetSafeNormal();
			const double CheckLen = static_cast<double>(FMath::Clamp(BladeLengthCm * 0.82f, 20.f, 115.f));
			const FVector RelStart = SafeHand - Torso.Center;
			const FVector PlanarStart = RelStart - Torso.Up * FVector::DotProduct(RelStart, Torso.Up);
			const FVector PlanarDir = BladeDir - Torso.Up * FVector::DotProduct(BladeDir, Torso.Up);
			const double PlanarDirSq = PlanarDir.SizeSquared();
			const double BestS = (PlanarDirSq > UE_DOUBLE_SMALL_NUMBER)
				? FMath::Clamp(-FVector::DotProduct(PlanarStart, PlanarDir) / PlanarDirSq, 0.0, CheckLen)
				: 0.0;

			const double SampleS[2] = { BestS, FMath::Min(CheckLen, 36.0) };
			for (int32 Idx = 0; Idx < 2; ++Idx)
			{
				const FVector BladePt = SafeHand + BladeDir * SampleS[Idx];
				const double ProbeZWeight = static_cast<double>(
					SmootherStep(static_cast<float>(Torso.MinZ - 8.0), static_cast<float>(Torso.MinZ + 6.0), static_cast<float>(BladePt.Z))
					* (1.f - SmootherStep(static_cast<float>(Torso.MaxZ - 8.0), static_cast<float>(Torso.MaxZ + 6.0), static_cast<float>(BladePt.Z))));
				if (ProbeZWeight <= UE_DOUBLE_SMALL_NUMBER) { continue; }
				const FVector D = BladePt - Torso.Center;
				const FVector Planar = D - Torso.Up * FVector::DotProduct(D, Torso.Up);
				const double Dist = Planar.Size();
				if (Dist < BladeKeepOut)
				{
					const double Pen = (BladeKeepOut - Dist) * ProbeZWeight;
					MaxPenetration = FMath::Max(MaxPenetration, Pen);
					const FVector Away = (Dist > 1.0 && FVector::DotProduct(Planar / Dist, Torso.Forward) > -0.1)
						? FMath::Lerp(Planar / Dist, SafeOut, 0.58).GetSafeNormal()
						: SafeOut;
					PushAccum += Away * (Pen * 0.78) - Torso.Up * (Pen * 0.12);
				}
			}

			// Gently tilt the blade tip outward away from the chest/neck (up to 24 deg) so the sword clears naturally!
			if (InOutHandRot && MaxPenetration > 0.5)
			{
				const double DeflectRatio = FMath::Clamp(MaxPenetration / 16.0, 0.0, 1.0);
				const FVector TargetBladeDir = (BladeDir * 0.62 + SafeOut * 0.38).GetSafeNormal();
				const FVector RotAxis = FVector::CrossProduct(BladeDir, TargetBladeDir).GetSafeNormal();
				if (!RotAxis.IsNearlyZero())
				{
					const double DeflectRad = FMath::DegreesToRadians(24.0 * DeflectRatio);
					*InOutHandRot = (FQuat(RotAxis, DeflectRad) * (*InOutHandRot)).GetNormalized();
				}
			}
		}
		else
		{
			const FVector ProbeAxes[2] = { HandRot.GetAxisY(), HandRot.GetAxisZ() };
			for (int32 AxisIdx = 0; AxisIdx < 2; ++AxisIdx)
			{
				const FVector BladePt = SafeHand + ProbeAxes[AxisIdx] * 30.0;
				const double ProbeZWeight = static_cast<double>(
					SmootherStep(static_cast<float>(Torso.MinZ - 8.0), static_cast<float>(Torso.MinZ + 6.0), static_cast<float>(BladePt.Z))
					* (1.f - SmootherStep(static_cast<float>(Torso.MaxZ - 8.0), static_cast<float>(Torso.MaxZ + 6.0), static_cast<float>(BladePt.Z))));
				if (ProbeZWeight <= UE_DOUBLE_SMALL_NUMBER) { continue; }
				const FVector D = BladePt - Torso.Center;
				const FVector Planar = D - Torso.Up * FVector::DotProduct(D, Torso.Up);
				const double Dist = Planar.Size();
				if (Dist < BladeKeepOut)
				{
					const double Pen = (BladeKeepOut - Dist) * ProbeZWeight;
					PushAccum += SafeOut * (Pen * 0.58) - Torso.Up * (Pen * 0.14);
				}
			}
		}

		if (!PushAccum.IsNearlyZero())
		{
			SafeHand += PushAccum.GetClampedToMaxSize(20.0);
			SafeHand = EnforceTorsoClearance(SafeHand, Torso, bIsRightArm, HandClearance);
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

	FQuat ClampAnatomicalJointRotation(const FQuat& CandidateLocal, const FQuat& RefLocal,
		const FQuat& PrevLocal, const FVector& TwistAxis, float MaxSwingDegrees, float MaxTwistDegrees)
	{
		const FQuat SafeRef = RefLocal.GetNormalized();
		const FQuat SafeCand = EnsureSameHemisphere(CandidateLocal.GetNormalized(), SafeRef);
		const FQuat Delta = (SafeRef.Inverse() * SafeCand).GetNormalized();

		const FVector Axis = TwistAxis.GetSafeNormal();
		const FVector QVec(Delta.X, Delta.Y, Delta.Z);
		const FVector Proj = Axis * FVector::DotProduct(QVec, Axis);
		FQuat Twist(Proj.X, Proj.Y, Proj.Z, Delta.W);
		if (Twist.SizeSquared() < UE_DOUBLE_SMALL_NUMBER)
		{
			Twist = FQuat::Identity;
		}
		else
		{
			Twist.Normalize();
		}
		FQuat Swing = (Delta * Twist.Inverse()).GetNormalized();

		{
			FVector TAxis;
			float TAngle = 0.f;
			Twist.ToAxisAndAngle(TAxis, TAngle);
			if (TAngle > PI) { TAngle -= TWO_PI; }
			const float MaxT = FMath::DegreesToRadians(MaxTwistDegrees);
			if (FMath::Abs(TAngle) > MaxT)
			{
				Twist = FQuat(TAxis, FMath::Clamp(TAngle, -MaxT, MaxT));
			}
		}
		{
			FVector SAxis;
			float SAngle = 0.f;
			Swing.ToAxisAndAngle(SAxis, SAngle);
			if (SAngle > PI) { SAngle -= TWO_PI; }
			const float MaxS = FMath::DegreesToRadians(MaxSwingDegrees);
			if (FMath::Abs(SAngle) > MaxS)
			{
				Swing = FQuat(SAxis, FMath::Clamp(SAngle, -MaxS, MaxS));
			}
		}

		const FQuat Clamped = (SafeRef * Swing * Twist).GetNormalized();
		return EnsureSameHemisphere(Clamped, PrevLocal.GetNormalized());
	}

	FVector ApplySoftIKPelvisClamp(const FVector& DesiredPelvis, const FVector& HipToThighL,
		const FVector& HipToThighR, const FVector& FootL, const FVector& FootR,
		double MaxLegLenL, double MaxLegLenR, const FVector& UpAxis, double SoftRatio)
	{
		FVector Pelvis = DesiredPelvis;
		const auto ClampOne = [&](const FVector& HipToThigh, const FVector& Foot, double MaxLen)
		{
			if (MaxLen <= 1.0) { return; }
			const FVector ThighPos = Pelvis + HipToThigh;
			const double Dist = FVector::Distance(ThighPos, Foot);
			const double Limit = MaxLen * SoftRatio;
			if (Dist > Limit)
			{
				const double Excess = Dist - Limit;
				Pelvis -= UpAxis * (Excess * 1.04);
			}
		};
		ClampOne(HipToThighL, FootL, MaxLegLenL);
		ClampOne(HipToThighR, FootR, MaxLegLenR);
		return Pelvis;
	}

	namespace
	{
		double SegmentToVerticalAxisMinDistance(const FVector& SegA, const FVector& SegB,
			const FVector& AxisBottom, const FVector& AxisTop)
		{
			const FVector AxisVec = AxisTop - AxisBottom;
			const double AxisLenSq = AxisVec.SizeSquared();
			if (AxisLenSq <= UE_DOUBLE_SMALL_NUMBER)
			{
				return FMath::PointDistToSegment(AxisBottom, SegA, SegB);
			}
			// Sample 5 interior points along the arm reach segment (0.15..0.85) against the torso/neck/head segment.
			double BestDistSq = TNumericLimits<double>::Max();
			for (int32 I = 1; I <= 5; ++I)
			{
				const double T = static_cast<double>(I) / 6.0;
				const FVector P = FMath::Lerp(SegA, SegB, T);
				const double U = FMath::Clamp(FVector::DotProduct(P - AxisBottom, AxisVec) / AxisLenSq, 0.0, 1.0);
				const FVector Q = AxisBottom + AxisVec * U;
				const double DistSq = FVector::DistSquared(P, Q);
				if (DistSq < BestDistSq) { BestDistSq = DistSq; }
			}
			return FMath::Sqrt(BestDistSq);
		}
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

		// Handle explicit animator overrides first
		if (ModeOverride == EProject_JOffHandReachMode::UnconstrainedLegacy
			|| (ModeOverride == EProject_JOffHandReachMode::UseProfileDefault && !Settings.bEnableReachabilityGate)
			|| MaxArmLength <= 1.0)
		{
			InOutState.bDetached = false;
			InOutState.SmoothedGateAlpha = 1.0f;
			InOutState.ReattachConfirmTimer = 0.0f;
			InOutState.bInitialized = true;
			return Out;
		}

		const bool bForceDetach = (ModeOverride == EProject_JOffHandReachMode::ForceDetach);
		const float ReachBoost = (ModeOverride == EProject_JOffHandReachMode::ExtendedReach) ? 0.06f : 0.0f;
		const float ForwardMargin = (ModeOverride == EProject_JOffHandReachMode::ExtendedReach) ? 8.0f : 0.0f;

		const double Dist = FVector::Distance(ShoulderPos, TargetPos);
		const float ReachRatio = static_cast<float>(Dist / MaxArmLength);
		Out.ReachRatio = ReachRatio;

		const float DetachReach = FMath::Clamp(Settings.DetachReachRatio + ReachBoost, 0.65f, 1.15f);
		const float ReattachReach = FMath::Clamp(FMath::Min(Settings.ReattachReachRatio + ReachBoost * 0.5f, DetachReach - 0.04f), 0.55f, 1.05f);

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
			const bool bBehindBackDetach = Forward < static_cast<double>(Settings.MinForwardOffsetCm - ForwardMargin);
			const bool bBehindBackSafe = Forward >= static_cast<double>(Settings.ReattachForwardOffsetCm - ForwardMargin * 0.5f);

			// 2. Behind / above head (left arm whipping behind the head/ear during high swings & recoveries!)
			const bool bBehindHeadDetach = (Up > static_cast<double>(Settings.BehindHeadHeightCm))
				&& (Forward < static_cast<double>(Settings.BehindHeadForwardCm - ForwardMargin));
			const bool bBehindHeadSafe = (Up <= static_cast<double>(Settings.BehindHeadHeightCm - 3.0f))
				|| (Forward >= static_cast<double>(Settings.BehindHeadForwardCm + 6.0f));

			// 3. Extreme cross-body pull behind opposite shoulder
			const bool bCrossDetach = (Inward > SafeShoulderW * static_cast<double>(Settings.MaxCrossBodyRatio + ReachBoost))
				&& (Forward < 14.0);
			const bool bCrossSafe = (Inward <= SafeShoulderW * static_cast<double>(Settings.MaxCrossBodyRatio - 0.14f))
				|| (Forward >= 20.0);

			// 4. Arm segment slicing deep through torso / neck / head cylinder
			bool bOccludedDetach = false;
			bool bOccludedSafe = true;
			if (Settings.TorsoOcclusionRatio > UE_SMALL_NUMBER && Forward < 18.0)
			{
				const FVector AxisBottom = Torso.Center - Torso.Up * 18.0;
				const FVector AxisTop = Torso.SpineTop + Torso.Up * 34.0;
				const double MinAxisDist = SegmentToVerticalAxisMinDistance(ShoulderPos, TargetPos, AxisBottom, AxisTop);
				const double DetachRadius = Torso.Radius * static_cast<double>(Settings.TorsoOcclusionRatio);
				const double ReattachRadius = Torso.Radius * static_cast<double>(Settings.TorsoOcclusionRatio + 0.14f);
				bOccludedDetach = MinAxisDist < DetachRadius;
				bOccludedSafe = MinAxisDist >= ReattachRadius;
			}

			bShouldDetach |= (bBehindBackDetach || bBehindHeadDetach || bCrossDetach || bOccludedDetach);
			bCanReattach &= (bBehindBackSafe && bBehindHeadSafe && bCrossSafe && bOccludedSafe);
		}

		// Hysteresis state update
		const float SafeDt = FMath::Clamp(DeltaTime, 0.0f, 0.10f);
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
				if (InOutState.ReattachConfirmTimer >= Settings.ReattachConfirmSeconds)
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
				? (1.0f / FMath::Max(0.01f, Settings.DetachBlendTime))
				: (1.0f / FMath::Max(0.02f, Settings.ReattachBlendTime));
			InOutState.SmoothedGateAlpha = FMath::FInterpConstantTo(InOutState.SmoothedGateAlpha, TargetAlpha, SafeDt, Rate);
		}
		else
		{
			InOutState.SmoothedGateAlpha = TargetAlpha;
		}

		// Apply smoothstep shaping for silky C1 release & re-grip
		const float ShapedAlpha = SmootherStep(0.0f, 1.0f, InOutState.SmoothedGateAlpha);
		Out.GateAlpha = ShapedAlpha;
		Out.bDetached = InOutState.bDetached;
		// Subtle organic clavicle protraction right before detaching (80%..94% reach)
		Out.ClavicleProtractAlpha = SmootherStep(Settings.ClavicleProtractStartRatio, DetachReach, ReachRatio) * ShapedAlpha;
		return Out;
	}
}
