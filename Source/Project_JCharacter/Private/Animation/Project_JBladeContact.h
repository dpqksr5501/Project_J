#pragma once

#include "Animation/Project_JAttackRecoveryFrame.h"

namespace Project_J::Animation
{
	// Solve a single angular DOF around the wrist. For each forward vertex,
	// z(theta) = forward*sin(theta) + height*cos(theta). The most restrictive
	// angle keeps the whole cutting surface above the authored plane.
	inline FQuat BladeContactRotation(const FProject_JBladePlane& Plane, const FTransform& Hand)
	{
		if (!Plane.Shape || Plane.Shape->Samples.IsEmpty() || !(Plane.Weight > 0.f)) return FQuat::Identity;
		const FVector N = Plane.Normal;
		const double Gap = Hand.GetLocation().Dot(N) - Plane.PlaneOffset;
		const FVector Tip = Hand.TransformVector(Plane.Shape->Samples[0]);
		const FVector Projected = FVector::VectorPlaneProject(Tip, N);
		const double Length = Tip.Size();
		if (Length < 10. || Gap < 0. || Gap >= Length || !FMath::IsFinite(Gap)) return FQuat::Identity;
		const double Horizontal = Projected.Size();
		// No stable bend axis at the apex. Do not pull the wind-up into contact.
		const double Fade = FMath::SmoothStep(0.45, 0.8, Horizontal / Length);
		if (Fade <= 0.) return FQuat::Identity;
		const FVector Forward = Projected / Horizontal;
		const FVector F = Hand.InverseTransformVectorNoScale(Forward);
		const FVector Up = Hand.InverseTransformVectorNoScale(N);
		const FVector Scale = Hand.GetScale3D();
		// Compare tan(theta/2) directly. On the forward branch this is monotone,
		// so only the limiting vertex needs an inverse trig operation.
		double HalfTangent = -UE_DOUBLE_BIG_NUMBER;
		for (const FVector& Sample : Plane.Shape->Samples)
		{
			const FVector V = Sample * Scale;
			const double X = V.Dot(F);
			if (X <= 0.) continue;
			const double Z = V.Dot(Up);
			const double R2 = X*X + Z*Z;
			if (R2 <= Gap*Gap) continue;
			const double Candidate = -(Z + Gap) / (X + FMath::Sqrt(R2 - Gap*Gap));
			HalfTangent = FMath::Max(HalfTangent, Candidate);
		}
		if (HalfTangent == -UE_DOUBLE_BIG_NUMBER) return FQuat::Identity;
		const double Angle = 2. * FMath::Atan(HalfTangent);
		const double Limit = FMath::DegreesToRadians(45.);
		return FQuat(Forward.Cross(N), FMath::Clamp(Angle, -Limit, Limit) * Fade * Plane.Weight);
	}
}
