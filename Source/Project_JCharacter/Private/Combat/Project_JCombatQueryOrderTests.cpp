#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Animation/AnimMontage.h"
#include "Combat/Project_JAreaContacts.h"
#include "Combat/Project_JMeleeTrajectory.h"
#include "Components/Project_JCombatHitValidationComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJAreaContactOrderTest, "ProjectJ.Combat.AreaContactOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJAreaContactOrderTest::RunTest(const FString&)
{
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	auto* Source = World->SpawnActor<AActor>();
	auto* Hit = NewObject<UProject_JCombatHitValidationComponent>(Source);
	Hit->RegisterComponent();
	FProject_JHitQuerySpec Query;
	Query.Kind = EProject_JHitQueryKind::AoEDonut;
	Query.bRequireLineOfSight = false;
	Query.TargetPaddingCm = 0.f;
	Query.InnerRadius = 60.f;
	Query.OuterRadius = 280.f;
	TArray<AActor*> Reference;
	TSet<TWeakObjectPtr<AActor>> Previous;
	for (int32 I = 0; I < 50; ++I)
	{
		auto* Actor = World->SpawnActor<AActor>();
		auto* Body = NewObject<USphereComponent>(Actor);
		Actor->SetRootComponent(Body);
		Body->InitSphereRadius(2.f);
		// Equal distances with distinct contacts, ordered independently of overlap traversal.
		Body->SetWorldLocation(FVector((I % 2 ? -1 : 1) * (250 - 10 * (I / 2)), 0, 0));
		Body->SetCollisionObjectType(ECC_Pawn);
		Body->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Body->SetCollisionResponseToAllChannels(ECR_Block);
		Body->RegisterComponent();
		if (I == 38) Previous.Add(Actor);
		else Reference.Add(Actor);
	}
	Reference.Sort([&](const AActor& A, const AActor& B)
	{
		const double DA = FVector::DistSquared(A.GetActorLocation(), Query.Origin);
		const double DB = FVector::DistSquared(B.GetActorLocation(), Query.Origin);
		return DA == DB ? A.GetUniqueID() < B.GetUniqueID() : DA < DB;
	});
	for (const int32 Cap : {1, 4, 16, 32, 64})
	{
		Query.MaxTargets = Cap;
		TArray<AActor*> Targets, Expected;
		TArray<FVector> Contacts, ExpectedContacts;
		TArray<float> Multipliers;
		Hit->ServerExecuteHitQuery(Query, Reference, Expected, Multipliers, -1., &ExpectedContacts);
		const int32 Count = Project_J::Combat::CollectAreaContacts(*Hit, Query, FVector(300.), Targets, Contacts, &Previous);
		TestEqual(TEXT("Report all unique candidates even after a lazy cutoff"), Count, Reference.Num());
		TestEqual(TEXT("Ten closer bodies in the hole cannot use eligible slots"), Targets.Num(), FMath::Min(Cap, 39));
		TestTrue(TEXT("Both ordering paths match the full actor sort"), Targets == Expected && Contacts == ExpectedContacts);
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJMeleeCursorTest, "ProjectJ.Combat.MeleeSegmentCursor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FProjectJMeleeCursorTest::RunTest(const FString&)
{
	FProject_JMeleeTrajectory Path;
	Path.bEnabled = true;
	Path.SourceMesh = GetMutableDefault<USkeletalMesh>();
	Path.SourceMontage = GetMutableDefault<UAnimMontage>();
	Path.NotifyIndex = 0;
	Path.SocketName = TEXT("Tip");
	Path.SourceStamp = TEXT("Fixture");
	Path.WindowEnd = 63.f;
	for (int32 I = 0; I < 64; ++I)
	{
		auto& Key = Path.Keys.AddDefaulted_GetRef();
		Key.MontageTime = float(I);
		Key.MeshPosition = FVector(I, I * I, 100.);
		Key.BladeDirection = FVector::UpVector;
	}
	TArray<FProject_JAuthoritativeTraceSegment> Segments;
	const FTransform Identity = FTransform::Identity;
	for (const float Start : {0.f, 2.f, 2.25f, 62.75f})
	{
		if (!TestTrue(TEXT("Clipped baked interval"), Path.BuildWorldSegments(0, 63, Start, 63, Identity, Identity, Identity, Segments)))
			return false;
		const int32 First = FMath::FloorToInt(Start);
		if (!TestEqual(TEXT("Exact key boundaries are emitted once"), Segments.Num(), 63 - First)) return false;
		FVector Previous = FMath::Lerp(Path.Keys[First].MeshPosition, Path.Keys[First + 1].MeshPosition, double(Start - First));
		for (int32 I = 0; I < Segments.Num(); ++I)
		{
			const FVector End = Path.Keys[First + I + 1].MeshPosition;
			if (!TestTrue(TEXT("No skipped, duplicated or disconnected pieces"), Segments[I].TraceStart == Previous && Segments[I].TraceEnd == End))
				return false;
			Previous = End;
		}
	}
	Path.bUseBladeTipOffset = true;
	Path.Keys[1].BladeDirection = FVector::ZeroVector;
	TestFalse(TEXT("Exact start still validates the preceding blade direction"),
		Path.BuildWorldSegments(0, 63, 2, 3, Identity, Identity, Identity, Segments, 8.f));
	TestTrue(TEXT("Failed clipped path is empty"), Segments.IsEmpty());
	return !HasAnyErrors();
}
#endif
