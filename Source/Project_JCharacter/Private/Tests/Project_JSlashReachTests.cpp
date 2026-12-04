#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimMontage.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Engine/SkeletalMesh.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJSlashReachTest, "ProjectJ.Combat.SlashReach",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJSlashReachTest::RunTest(const FString&)
{
    FProject_JComboHitSpec Spec;
    Spec.TraceRadius = 30.f;
    Spec.CanonicalBladeTipOffset = FVector(0,0,100);
    Spec.bUseCanonicalBladeTipOffset = true;
    FProject_JMeleeTrajectory Path;
    Path.bEnabled = true;
    Path.SourceMesh = GetMutableDefault<USkeletalMesh>();
    Path.SourceMontage = GetMutableDefault<UAnimMontage>();
    Path.NotifyIndex = 0;
    Path.SocketName = TEXT("Tip");
    Path.SourceStamp = TEXT("test");
    Path.WindowEnd = 1;
    Path.bUseBladeTipOffset = true;
    Path.BladeTipOffset = Spec.CanonicalBladeTipOffset;
    for (const float Time : {0.f,.5f,1.f})
    {
        auto& Key = Path.Keys.AddDefaulted_GetRef();
        Key.MontageTime = Time;
        Key.MeshPosition = FVector(Time * 80,0,100);
        Key.BladeDirection = FVector::UpVector;
    }
    const FTransform Identity = FTransform::Identity;
    for (const float Reach : {0.f,18.f,28.f,35.f,42.f,60.f})
    {
        Spec.SlashReachCm = Reach;
        TArray<FProject_JAuthoritativeTraceSegment> Segments;
        if (!TestTrue(TEXT("Build gameplay path"),Path.BuildWorldSegments(0,1,0,1,Identity,Identity,Identity,Segments,Reach))
            || !TestEqual(TEXT("No extra sweeps"),Segments.Num(),2)) return false;
        TestTrue(TEXT("Live socket and baked blade agree"), Spec.GetSweepTipOffset().Equals(Segments[0].TraceStart));
        const auto Hits = [&](double Z)
        {
            return FMath::PointDistToSegment(FVector(20,0,Z),Segments[0].TraceStart,Segments[0].TraceEnd) <= Spec.GetSweepRadius();
        };
        TestTrue(TEXT("Original inner boundary retained"),Hits(70));
        TestTrue(TEXT("Visible new outer edge hits"),Hits(130+Reach));
        TestFalse(TEXT("One cm past authored edge misses"),Hits(131+Reach));
    }
    for (auto& Key : Path.Keys) Key.BladeDirection = FVector::ZeroVector;
    TArray<FProject_JAuthoritativeTraceSegment> Segments;
    TestTrue(TEXT("Original zero-reach curves remain usable"),Path.BuildWorldSegments(0,1,0,1,Identity,Identity,Identity,Segments));
    TestFalse(TEXT("Missing directions cannot silently widen a canonical path"),Path.BuildWorldSegments(0,1,0,1,Identity,Identity,Identity,Segments,42));
    return true;
}
#endif
