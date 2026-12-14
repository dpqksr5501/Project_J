#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Animation/Project_JAnimNode_FootClearance.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJFootClearanceTest,"ProjectJ.Animation.FootClearance",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FProjectJFootClearanceTest::RunTest(const FString&)
{
	const FPlane Floor(FVector::ZeroVector,FVector::UpVector);
	TArray<FVector> Points={{0,0,3},{2,0,-4},{-2,0,-1}};
	TestEqual(TEXT("Lowest sole point determines minimal lift"),FProject_JAnimNode_FootClearance::RequiredLift(Points,Floor,.15f,10.f),4.15f);
	for(auto& Point:Points)Point.Z+=4.15;
	TestTrue(TEXT("A corrected sole has no repeated offset accumulation"),FProject_JAnimNode_FootClearance::RequiredLift(Points,Floor,.15f,10.f)<.0001f);
	for(auto& Point:Points)Point.Z+=50;
	TestEqual(TEXT("Swinging feet above the floor are preserved"),FProject_JAnimNode_FootClearance::RequiredLift(Points,Floor,.15f,10.f),0.f);
	Points={{0,0,-30}};
	TestEqual(TEXT("Exceptional poses cannot move the leg without a bound"),FProject_JAnimNode_FootClearance::RequiredLift(Points,Floor,.15f,10.f),10.f);
	const FVector Normal=FVector(0,1,1).GetSafeNormal();const FPlane Slope(FVector(0,0,10),Normal);
	Points={FVector(0,0,10)-Normal*2};
	TestTrue(TEXT("Contact clearance is normal to the traced slope"),FMath::IsNearlyEqual(FProject_JAnimNode_FootClearance::RequiredLift(Points,Slope,.15f,10.f),2.15f,.0001f));
	const FTransform Heel(FRotator(8,-40,13), FVector(10,20,15), FVector(1.2,.9,1.1));
	const FTransform Toe(FRotator(-4,12,-6), FVector(2,-3,1), FVector(.9,.8,.7));
	const FVector P(-2,3,8), Q(4,-5,1);
	const double Reference = Slope.PlaneDot(Heel.TransformPosition(P)*.45 + Toe.TransformPosition(Q)*.54999);
	const double Projected = FProject_JAnimNode_FootClearance::SupportProjection(Heel,Slope).PlaneDot(P)*.45
		+ FProject_JAnimNode_FootClearance::SupportProjection(Toe,Slope).PlaneDot(Q)*.54999 - Slope.W;
	TestTrue(TEXT("Multi-bone sole projection preserves distance on an offset slope"),FMath::IsNearlyEqual(Reference,Projected,1.e-8));
	FProject_JAnimNode_FootClearance::FPreparedLeg Leg;
	TArray<FProject_JFootSupportInfluence> Samples;
	auto& First = Samples.AddDefaulted_GetRef();
	First.Bone = TEXT("foot_l");
	First.Weight = 1.f;
	Leg.AppendPoint(Samples);
	Leg.AppendPoint(Samples);
	Leg.PointCount = 0;
	Leg.bBonesResolved = true;
	const auto* Storage = Leg.Data.Points[0].Influences.GetData();
	Leg.AppendPoint(Samples);
	Leg.AppendPoint(Samples);
	TestTrue(TEXT("Stable contacts reuse the same slots and storage"), Leg.bBonesResolved && Leg.Data.Points[0].Influences.GetData() == Storage);
	Samples[0].Weight = .5f;
	Samples.AddDefaulted();
	Samples[1].Weight = .5f;
	Samples[1].Bone = TEXT("ball_l");
	Leg.PointCount = 0;
	Leg.AppendPoint(Samples);
	Leg.AppendPoint({Samples[0]});
	TestFalse(TEXT("Same point count, different bone layout invalidates slots"), Leg.bBonesResolved);
	TestTrue(TEXT("Point sizes refreshed"), Leg.Data.Points[0].Influences.Num() == 2 && Leg.Data.Points[1].Influences.Num() == 1);
	Leg.PointCount = 0;
	Leg.bBonesResolved = true;
	Samples[1].Bone = TEXT("toe_l");
	Leg.AppendPoint(Samples);
	TestFalse(TEXT("In-place remap invalidates indices"), Leg.bBonesResolved);
	TestEqual(TEXT("Shorter contact uses only the active prefix"), Leg.PointCount, 1);
	Leg.PointCount = 0;
	Leg.bBonesResolved = true;
	Samples[1].Weight = 0.f;
	Leg.AppendPoint(Samples);
	TestFalse(TEXT("Weight edits require revalidation"), Leg.bBonesResolved);
	return !HasAnyErrors();
}
#endif
