#include "Animation/Project_JAnimNotify_DodgeWake.h"

#include "AbilitySystemComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Combat/Project_JDodgePresentationProfile.h"
#include "Components/SkeletalMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RandomStream.h"
#include "Movement/Project_JMontageDashMove.h"
#include "Movement/Project_JMoverComponent.h"
#include "MoverSimulationTypes.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "Project_JPlayerCharacter.h"
#include "Project_JGameplayTags.h"
#include "System/Project_JPresentationBudgetSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJDodgeWake, Log, All);

namespace
{
const FName WakeAgeParameter(TEXT("WakeAge"));
const FName StageAgeParameter(TEXT("StageAge"));
const FName OwnerVisibility(TEXT("OwnerVisibility"));
constexpr float SmokeLifetime = .72f;
constexpr float AccentSpacing = 58.f;
constexpr float KnotSpacing = 35.f;
constexpr int32 MaxKnots = 36;
constexpr int32 MeshRows = MaxKnots + 4;
constexpr int32 StripCount = 3;
constexpr int32 StripColumns = 5;
constexpr int32 VerticesPerRow = StripCount * StripColumns;
constexpr double WakeTailLength = 92.;
constexpr double WakeHeadLength = 27.;
constexpr double LaunchHeight = 18.;
constexpr float LaunchFollowTime = .045f;
constexpr float LaunchLifetime = .108f;
constexpr int32 MaxTravelDetailBursts = 4;
constexpr int32 MaxAccents = 34;
constexpr int32 AccentDataCount = 6;

const FCollisionObjectQueryParams WakeSurfaces = []
{
	FCollisionObjectQueryParams Surfaces(ECC_WorldStatic);
	Surfaces.AddObjectTypesToQuery(ECC_WorldDynamic);
	return Surfaces;
}();
}

void UProject_JDodgeWakeComponent::Play(AProject_JPlayerCharacter& Player, const FProject_JDodgePresentationStart& Start)
{
	auto* World = Player.GetWorld();
	if (!World || !World->IsGameWorld() || World->bIsTearingDown || World->GetNetMode() == NM_DedicatedServer
		|| !Start.Profile || !Start.Profile->HasPresentation() || !FMath::IsFinite(Start.TravelSeconds)
		|| Start.TravelSeconds <= 0.f || !FMath::IsFinite(Start.TravelDistance) || Start.Direction.IsNearlyZero()) return;

	auto* Previous = Player.FindComponentByClass<UProject_JDodgeWakeComponent>();
	if (Previous && Previous->DodgeSequence == Start.Sequence) return;

	const auto* View = World->GetFirstPlayerController();
	if (!View) return;
	const bool bLocalView = Player.IsLocallyControlled() || View->GetViewTarget() == &Player;
	const auto& Profile = *Start.Profile;
	bool bDetail = bLocalView;
	if (!bLocalView)
	{
		FVector Eye;
		FRotator ViewRotation;
		View->GetPlayerViewPoint(Eye, ViewRotation);
		const double DistanceSq = FVector::DistSquared(Eye, Player.GetActorLocation());
		if (DistanceSq > FMath::Square(Profile.RemoteDistance)) return;
		const bool bHasOptionalDetail = (Profile.Plane && Profile.Cinders) ||
			(Profile.Wake && (Profile.TravelSystem || Profile.TravelDetailBurst));
		if (bHasOptionalDetail && DistanceSq <= FMath::Square(Profile.RemoteDetailDistance))
		{
			auto* Budget = World->GetSubsystem<UProject_JPresentationBudgetSubsystem>();
			bDetail = Budget && Budget->TryAcquireOneShot(Player.GetCombatPresentationComponent());
		}
	}

	if (Previous) Previous->DestroyComponent();
	auto* Wake = NewObject<UProject_JDodgeWakeComponent>(&Player, NAME_None, RF_Transient);
	Player.AddInstanceComponent(Wake);
	Wake->RegisterComponent();
	Wake->Start(Start, bDetail, bLocalView);
}

UProject_JDodgeWakeComponent::UProject_JDodgeWakeComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.bAllowTickOnDedicatedServer = false;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

void UProject_JDodgeWakeComponent::CreateSmokeMesh(UMaterialInterface* Material)
{
	using namespace UE::Geometry;
	auto* Component = NewObject<UDynamicMeshComponent>(GetOwner(), NAME_None, RF_Transient);
	GetOwner()->AddInstanceComponent(Component);
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetAbsolute(true, true, true);
	Component->SetWorldLocation(SmokeOrigin);
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetCanEverAffectNavigation(false);
	Component->SetCastShadow(false);
	Component->SetReceivesDecals(false);
	Component->SetVisibility(false);
	SmokeMaterial = UMaterialInstanceDynamic::Create(Material, Component);
	Component->SetMaterial(0, SmokeMaterial);

	// All rows share the same topology. Unused rows collapse at the head so
	// advancing the smoke updates vertex data without rebuilding its render proxy.
	FDynamicMesh3 Mesh;
	Mesh.EnableAttributes();
	auto* UVs = Mesh.Attributes()->PrimaryUV();
	auto* Normals = Mesh.Attributes()->PrimaryNormals();
	Mesh.Attributes()->EnablePrimaryColors();
	auto* Colors = Mesh.Attributes()->PrimaryColors();
	for (int32 Index = 0; Index < MeshRows * VerticesPerRow; ++Index)
	{
		Mesh.AppendVertex(FVector3d::Zero());
		UVs->AppendElement(FVector2f::Zero());
		Normals->AppendElement(FVector3f::UnitZ());
		Colors->AppendElement(FVector4f(0, 0, 0, 1));
	}
	const auto AddFace = [&](FIndex3i Corners)
	{
		const int32 Face = Mesh.AppendTriangle(Corners);
		UVs->SetTriangle(Face, Corners);
		Normals->SetTriangle(Face, Corners);
		Colors->SetTriangle(Face, Corners);
	};
	for (int32 Row = 0; Row < MeshRows - 1; ++Row)
	{
		for (int32 Strip = 0; Strip < StripCount; ++Strip)
		{
			for (int32 Column = 0; Column < StripColumns - 1; ++Column)
			{
				const int32 A = Row * VerticesPerRow + Strip * StripColumns + Column;
				const int32 B = A + VerticesPerRow;
				AddFace(FIndex3i(A, A + 1, B));
				AddFace(FIndex3i(A + 1, B + 1, B));
			}
		}
	}
	Component->SetMesh(MoveTemp(Mesh));
	Component->RegisterComponent();
	SmokeMesh = Component;
}

void UProject_JDodgeWakeComponent::CreateAccents(UStaticMesh* Card, UMaterialInterface* Material)
{
	if (!Card || !Material) return;
	auto* Batch = NewObject<UInstancedStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
	GetOwner()->AddInstanceComponent(Batch);
	Batch->SetMobility(EComponentMobility::Movable);
	Batch->SetAbsolute(true, true, true);
	Batch->SetStaticMesh(Card);
	Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Batch->SetCanEverAffectNavigation(false);
	Batch->SetCastShadow(false);
	Batch->SetReceivesDecals(false);
	Batch->SetBoundsScale(2.4f);
	Batch->NumCustomDataFloats = AccentDataCount;
	AccentMaterial = UMaterialInstanceDynamic::Create(Material, Batch);
	Batch->SetMaterial(0, AccentMaterial);
	Batch->RegisterComponent();
	Batch->PreAllocateInstancesMemory(MaxAccents);
	AccentCards = Batch;
}

void UProject_JDodgeWakeComponent::EmitAccents(const FSmokePoint& Point, int32 Count, float Spread, float Lift)
{
	if (!AccentCards) return;
	const auto* Camera = GetWorld()->GetFirstPlayerController();
	if (!Camera) return;
	FVector Eye;
	FRotator View;
	Camera->GetPlayerViewPoint(Eye, View);
	const int32 CurrentCount = AccentCards->GetInstanceCount();
	Count = FMath::Min(Count, MaxAccents - CurrentCount);
	if (Count <= 0) return;

	const FVector Up = Point.Normal;
	const FVector Along = FVector::VectorPlaneProject(LastHeading, Up).GetSafeNormal();
	const FVector Cross = FVector::CrossProduct(Up, Along);
	FRandomStream Random(DodgeSequence * 67 + CurrentCount);
	TArray<FTransform> Transforms;
	Transforms.Reserve(Count);
	TArray<float, TInlineAllocator<12 * AccentDataCount>> Data;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const bool bAsh = (Index + CurrentCount) % 3 == 1;
		const float Side = Random.FRandRange(-1.f, 1.f);
		const FVector Origin = Point.Location - Along * Random.FRandRange(.04f, .76f) * Spread
			+ Cross * Side * Spread + Up * (Lift + Random.FRandRange(1.f, 27.f));
		const FVector Velocity = -Along * Random.FRandRange(34.f, 125.f) + Cross * Side * Random.FRandRange(12.f, 43.f)
			+ Up * Random.FRandRange(43.f, 105.f);
		const FVector Facing = (Eye - Origin).GetSafeNormal();
		FVector Axis = FVector::VectorPlaneProject(Velocity, Facing).GetSafeNormal();
		if (Axis.IsNearlyZero()) Axis = FVector::VectorPlaneProject(Up, Facing).GetSafeNormal();
		const FQuat Rotation = FRotationMatrix::MakeFromXZ(Axis, Facing).ToQuat();
		const float Length = bAsh ? Random.FRandRange(.071f, .136f) : Random.FRandRange(.116f, .219f);
		const float Width = Length * (bAsh ? .72f : .39f);
		Transforms.Emplace(Rotation, Origin, FVector(Length, Width, 1.));
		const float Particle[] = {Point.Born, Random.FRandRange(.27f, bAsh ? .60f : .52f), bAsh ? 1.f : 0.f,
			static_cast<float>(Velocity.X), static_cast<float>(Velocity.Y), static_cast<float>(Velocity.Z)};
		Data.Append(Particle, AccentDataCount);
	}
	const TArray<int32> Indices = AccentCards->AddInstances(Transforms, true, true, false);
	for (int32 Index = 0; Index < Indices.Num(); ++Index)
	{
		AccentCards->SetCustomData(Indices[Index], MakeArrayView(Data).Slice(Index * AccentDataCount, AccentDataCount),
			Index == Indices.Num() - 1);
	}
}

void UProject_JDodgeWakeComponent::Start(const FProject_JDodgePresentationStart& Start, bool bDetail, bool bLocalView)
{
	DodgeSequence = Start.Sequence;
	TravelDuration = FMath::Clamp(Start.TravelSeconds, .05f, 1.f);
	TravelDistanceLimit = Start.TravelDistance + FMath::Max(150.f, Start.TravelDistance * .20f);
	LaunchDistanceLimit = FMath::Clamp(Start.TravelDistance * .27f, 65.f, 300.f);
	Presentation = Start.Profile;
	bShowTravelDetail = bDetail || !Presentation->Wake;
	TravelDetailSpacing = FMath::Clamp(Presentation->TravelDetailSpacing, 150.f, 1000.f);
	NextTravelDetailDistance = TravelDetailSpacing;
	StartTime = GetWorld()->GetTimeSeconds();
	VisibilityScale = bLocalView ? 1.35f : 1.f;
	const auto* Player = CastChecked<AProject_JPlayerCharacter>(GetOwner());
	bRemoteObservation = Player->GetLocalRole() == ROLE_SimulatedProxy;
	const auto* Mover = Player->GetMover();
	auto* Mesh = Mover ? Cast<USkeletalMeshComponent>(Mover->GetPrimaryVisualComponent()) : nullptr;
	if (!Mesh) Mesh = Player->GetMesh();
	VisualMesh = Mesh;
	if (bRemoteObservation && Mesh)
	{
		VisualOffset = FVector(0, 0, GetOwner()->GetActorLocation().Z - Mesh->GetComponentLocation().Z);
	}
	LastFramePosition = GetObservedPosition();
	LastHeading = Start.Direction.GetSafeNormal2D();
	// A fresh start packet can arrive after interpolation has already advanced.
	// Restore the observed first segment only if the replicated start is nearby and aligned.
	const FVector FirstStep = LastFramePosition - Start.Origin;
	const double Forward = FVector::DotProduct(FirstStep, LastHeading);
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(ProjectJDodgeStartSegment), false, GetOwner());
	if (bRemoteObservation && Forward > 5. && FirstStep.SizeSquared() < FMath::Square(145.)
		&& (FirstStep - LastHeading * Forward).SizeSquared() < FMath::Square(45.)
		&& !GetWorld()->LineTraceTestByObjectType(Start.Origin, LastFramePosition, WakeSurfaces, Query))
	{
		LastFramePosition = Start.Origin;
	}
	bTracking = true;
	SmokeOrigin = LastFramePosition;
	Path.Reserve(MaxKnots);
	if (Presentation->Wake)
	{
		CreateSmokeMesh(Presentation->Wake);
		SmokeMaterial->SetScalarParameterValue(OwnerVisibility, VisibilityScale);
	}
	if (bDetail) CreateAccents(Presentation->Plane, Presentation->Cinders);
	if (SampleGround(LastFramePosition, 0.f, Head)) Path.Add(Head);
	UE_LOG(LogProjectJDodgeWake, Verbose, TEXT("Begin owner=%s sequence=%d localView=%d details=%d grounded=%d"),
		*GetNameSafe(GetOwner()), DodgeSequence, bLocalView, bDetail, !Path.IsEmpty());
	SetComponentTickEnabled(true);
}

bool UProject_JDodgeWakeComponent::SampleGround(FVector Position, float Age, FSmokePoint& OutPoint) const
{
	const auto* Player = CastChecked<AProject_JPlayerCharacter>(GetOwner());
	const FVector Feet = Position - FVector(0, 0, Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(ProjectJDodgeSmokeFloor), false, Player);
	FHitResult Floor;
	if (!GetWorld()->LineTraceSingleByObjectType(Floor, Feet + FVector(0, 0, 42), Feet - FVector(0, 0, 74), WakeSurfaces, Query)
		|| Floor.ImpactNormal.Z < .6f) return false;
	OutPoint.Location = Floor.ImpactPoint;
	OutPoint.Normal = Floor.ImpactNormal;
	OutPoint.Born = Age;
	return true;
}

UNiagaraComponent* UProject_JDodgeWakeComponent::SpawnStageSystem(UNiagaraSystem* System, FVector Position)
{
	if (!System) return nullptr;
	auto* Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, System, Position,
		LastHeading.Rotation(), FVector::OneVector, true, true, ENCPoolMethod::None, true);
	if (Component) StageSystems.Add(Component);
	return Component;
}

void UProject_JDodgeWakeComponent::SpawnLaunch(FVector Position, float Age)
{
	LaunchAge = Age;
	LastSmokeAge = Age;
	LaunchEmitter = SpawnStageSystem(Presentation->LaunchSystem, Position);
	if (!Presentation->LaunchPressure) return;

	using namespace UE::Geometry;
	auto* Component = NewObject<UDynamicMeshComponent>(GetOwner(), NAME_None, RF_Transient);
	GetOwner()->AddInstanceComponent(Component);
	Component->SetAbsolute(true, true, true);
	Component->SetWorldLocationAndRotation(Position + FVector(0, 0, LaunchHeight), LastHeading.Rotation());
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetCanEverAffectNavigation(false);
	Component->SetCastShadow(false);
	Component->SetReceivesDecals(false);
	Component->SetTranslucentSortPriority(1);
	LaunchMaterial = UMaterialInstanceDynamic::Create(Presentation->LaunchPressure, Component);
	LaunchMaterial->SetScalarParameterValue(OwnerVisibility, VisibilityScale);
	Component->SetMaterial(0, LaunchMaterial);
	FDynamicMesh3 Mesh;
	Mesh.EnableAttributes();
	auto* UVs = Mesh.Attributes()->PrimaryUV();
	constexpr int32 Arcs = 24;
	constexpr int32 Rows = 10;
	for (int32 Row = 0; Row <= Rows; ++Row)
	{
		const float T = static_cast<float>(Row) / Rows;
		for (int32 Arc = 0; Arc <= Arcs; ++Arc)
		{
			const float V = static_cast<float>(Arc) / Arcs;
			const double Angle = FMath::DegreesToRadians(FMath::Lerp(-124., 124., V));
			const double Sine = FMath::Sin(Angle);
			const double Spread = FMath::Lerp(.76, 1.64, T);
			const FVector Point(91. - T * 294. - 37. * FMath::Square(Sine),
				Sine * 84. * Spread, FMath::Cos(Angle) * 73. * Spread);
			Mesh.AppendVertex(Point);
			UVs->AppendElement(FVector2f(T, V));
		}
	}
	const auto AddFace = [&](FIndex3i Corners)
	{
		UVs->SetTriangle(Mesh.AppendTriangle(Corners), Corners);
	};
	for (int32 Row = 0; Row < Rows; ++Row)
	{
		for (int32 Arc = 0; Arc < Arcs; ++Arc)
		{
			const int32 A = Row * (Arcs + 1) + Arc;
			const int32 B = A + Arcs + 1;
			AddFace(FIndex3i(A, A + 1, B));
			AddFace(FIndex3i(A + 1, B + 1, B));
		}
	}
	Component->SetMesh(MoveTemp(Mesh));
	Component->RegisterComponent();
	LaunchMesh = Component;
}

void UProject_JDodgeWakeComponent::StopLaunch()
{
	if (LaunchMesh && LaunchMesh->IsVisible()) LaunchMesh->SetVisibility(false);
	if (auto* Emitter = LaunchEmitter.Get()) Emitter->DeactivateImmediate();
	LaunchEmitter.Reset();
}

void UProject_JDodgeWakeComponent::SpawnArrival(const FSmokePoint& Point)
{
	SpawnStageSystem(Presentation->ArrivalSystem, Point.Location);
	if (!Presentation->ArrivalAura || !Presentation->Plane) return;
	auto* Component = NewObject<UStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
	GetOwner()->AddInstanceComponent(Component);
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetAbsolute(true, true, true);
	Component->SetStaticMesh(Presentation->Plane);
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetCanEverAffectNavigation(false);
	Component->SetCastShadow(false);
	Component->SetReceivesDecals(false);
	Component->SetTranslucentSortPriority(1);
	const FVector Along = FVector::VectorPlaneProject(LastHeading, Point.Normal).GetSafeNormal();
	const float Size = FMath::Clamp(Presentation->ArrivalRadius, 20.f, 200.f) * .02f;
	Component->SetWorldTransform(FTransform(FRotationMatrix::MakeFromZX(Point.Normal, Along).ToQuat(),
		Point.Location + Point.Normal * 5., FVector(Size, Size, 1.)));
	AuraMaterial = UMaterialInstanceDynamic::Create(Presentation->ArrivalAura, Component);
	AuraMaterial->SetScalarParameterValue(OwnerVisibility, VisibilityScale);
	Component->SetMaterial(0, AuraMaterial);
	Component->RegisterComponent();
	AuraMesh = Component;
}

void UProject_JDodgeWakeComponent::RefreshSmokeMesh()
{
	if (!SmokeMesh) return;
	const int32 HeadRow = Path.Num() + 1;
	const auto PointAt = [&](int32 Row) -> const FSmokePoint&
	{
		return Row < HeadRow ? Path[FMath::Max(0, Row - 1)] : Head;
	};
	auto* Mesh = SmokeMesh->GetMesh();
	auto* UVs = Mesh->Attributes()->PrimaryUV();
	auto* Normals = Mesh->Attributes()->PrimaryNormals();
	auto* Colors = Mesh->Attributes()->PrimaryColors();

	for (int32 Row = 0; Row < MeshRows; ++Row)
	{
		const FSmokePoint& Point = PointAt(Row);
		const int32 NextRow = FMath::Min(HeadRow, FMath::Max(2, Row + 1));
		const FVector Tangent = PointAt(NextRow).Location - PointAt(Row - 1).Location;
		FVector Along = FVector::VectorPlaneProject(Tangent, Point.Normal).GetSafeNormal();
		if (Along.IsNearlyZero()) Along = FVector::VectorPlaneProject(LastHeading, Point.Normal).GetSafeNormal();
		const FVector Side = FVector::CrossProduct(Point.Normal, Along).GetSafeNormal();

		const double End = Row == 0 ? -1. : FMath::Clamp((Row - HeadRow) * .5, 0., 1.);
		const double Extension = End * (End < 0. ? WakeTailLength : WakeHeadLength);
		const float Envelope = static_cast<float>(1. - FMath::Square(End));
		const float U = (Point.Distance + static_cast<float>(Extension)) / 146.f;
		const double Tail = FMath::Clamp((Head.Distance - Point.Distance - Extension) / 925., 0., 1.);
		const double Curl = FMath::SmoothStep(.28, 1., Tail);
		const FVector PathCenter = Point.Location - SmokeOrigin + Along * Extension;
		// Three open sheets cross the accepted path. Each has a distinct
		// height, width and UV phase. Only the tail rises and fans outward.
		constexpr double Tilts[] = { 1.04, -.98, .54 };
		constexpr double Heights[] = { 112., 82., 47. };
		constexpr double Widths[] = { 69., 86., 80. };
		constexpr double TailLift[] = { 18., 14., 10. };
		constexpr double TailSpread[] = { 8., 0., -5. };
		for (int32 Strip = 0; Strip < StripCount; ++Strip)
		{
			const FVector Across = Side * FMath::Cos(Tilts[Strip]) + Point.Normal * FMath::Sin(Tilts[Strip]);
			const FVector Normal = FVector::CrossProduct(Along, Across).GetSafeNormal();
			const FVector Center = PathCenter + Point.Normal * (Heights[Strip] + TailLift[Strip] * Curl)
				+ Side * (TailSpread[Strip] * Curl);
			const double HalfWidth = Widths[Strip] * (1. - .30 * Curl);
			for (int32 Column = 0; Column < StripColumns; ++Column)
			{
				const float V = static_cast<float>(Column) / (StripColumns - 1);
				const double AcrossStrip = V * 2. - 1.;
				const int32 Id = Row * VerticesPerRow + Strip * StripColumns + Column;
				const FVector Position = Center + Across * (HalfWidth * AcrossStrip)
					+ Point.Normal * (6. * (1. - FMath::Square(AcrossStrip)));
				Mesh->SetVertex(Id, Position);
				UVs->SetElement(Id, FVector2f(U, V));
				Normals->SetElement(Id, FVector3f(Normal));
				Colors->SetElement(Id, FVector4f(Point.Born, Strip / 2.f, Envelope, 1.f));
			}
		}
	}
	SmokeMaterial->SetScalarParameterValue(TEXT("HeadDistance"), Head.Distance / 146.f);
	SmokeMesh->FastNotifyPositionsUpdated(true, true, true);
	if (!SmokeMesh->IsVisible()) SmokeMesh->SetVisibility(true);
}

void UProject_JDodgeWakeComponent::AppendSmokeSample(FSmokePoint Sample, float SegmentLength)
{
	if (Path.IsEmpty()) Path.Add(Sample);
	else
	{
		Sample.Distance = Head.Distance + SegmentLength;
		if (Path.Num() < MaxKnots && Head.Distance - Path.Last().Distance >= KnotSpacing) Path.Add(Head);
		while (AccentCards && NextAccentDistance <= Sample.Distance && NextAccentDistance < 930.f)
		{
			const float T = FMath::Clamp((NextAccentDistance - Head.Distance) / SegmentLength, 0.f, 1.f);
			FSmokePoint AccentPoint = Sample;
			AccentPoint.Location = FMath::Lerp(Head.Location, Sample.Location, T);
			AccentPoint.Born = FMath::Lerp(Head.Born, Sample.Born, T);
			EmitAccents(AccentPoint, 1, 32.f, 54.f);
			NextAccentDistance += AccentSpacing;
		}
		while (bShowTravelDetail && Presentation->TravelDetailBurst &&
			TravelDetailCount < MaxTravelDetailBursts && NextTravelDetailDistance <= Sample.Distance)
		{
			const float T = FMath::Clamp((NextTravelDetailDistance - Head.Distance) / SegmentLength, 0.f, 1.f);
			const FVector Location = FMath::Lerp(Head.Location, Sample.Location, T) + Sample.Normal * 96.;
			SpawnStageSystem(Presentation->TravelDetailBurst, Location);
			UE_LOG(LogProjectJDodgeWake, Verbose, TEXT("Travel detail owner=%s distance=%.1f"),
				*GetNameSafe(GetOwner()), NextTravelDetailDistance);
			NextTravelDetailDistance += TravelDetailSpacing;
			++TravelDetailCount;
		}
	}
	Head = Sample;
}

void UProject_JDodgeWakeComponent::UpdateSmoke(FVector Position, float Age)
{
	const FVector Previous = LastFramePosition;
	const FVector Move = Position - Previous;
	const double Distance = Move.Size();
	if (Distance < 2.)
	{
		const float StopDelay = bRemoteObservation ? .13f : .065f;
		if (Head.Distance > 26. && Age - LastMovementAge >= StopDelay) FinishMotion(Age, true);
		return;
	}
	const FVector Heading = Move.GetSafeNormal2D();
	const double Alignment = FVector::DotProduct(Heading, LastHeading);
	if ((Distance > 165. && Alignment < .35) || Head.Distance + Distance > TravelDistanceLimit)
	{
		// A prediction correction can arrive between activation and the first
		// visible root-motion sample. Start on the corrected side of the gap.
		if (LaunchAge < 0.f && Head.Distance <= 0.f && !bRebasedStart)
		{
			bRebasedStart = true;
			LastFramePosition = Position;
			LastMovementAge = Age;
			Path.Reset();
			Head = FSmokePoint{};
			if (SampleGround(Position, Age, Head)) Path.Add(Head);
			UE_LOG(LogProjectJDodgeWake, Verbose, TEXT("Rebased start owner=%s age=%.3f correction=%.1f"),
				*GetNameSafe(GetOwner()), Age, Distance);
			return;
		}
		UE_LOG(LogProjectJDodgeWake, Verbose, TEXT("Discontinuity owner=%s age=%.3f distance=%.1f limit=%.1f align=%.2f"),
			*GetNameSafe(GetOwner()), Age, Distance, TravelDistanceLimit, Alignment);
		FinishMotion(Age, false);
		return;
	}
	// A short prediction correction can be overtaken without drawing backward.
	if (Alignment < -.5) return;
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(ProjectJDodgeSmokeSweep), false, GetOwner());
	if (GetWorld()->LineTraceTestByObjectType(Previous, Position, WakeSurfaces, Query))
	{
		FinishMotion(Age, true);
		return;
	}

	if (!Heading.IsNearlyZero()) LastHeading = Heading;
	if (LaunchAge < 0.f && Distance >= 6.)
	{
		SpawnLaunch(Previous, Age);
		if (!Path.IsEmpty())
		{
			FSmokePoint StartPoint = Path[0];
			StartPoint.Born = Age;
			EmitAccents(StartPoint, 7, 22.f, 31.f);
		}
	}
	// Mover may finalize several steps between render frames. Project the span
	// onto the ground in smaller samples and retain each sample's birth time.
	const int32 Segments = FMath::Clamp(FMath::CeilToInt(Distance / 65.), 1, 24);
	if (Segments > 3)
	{
		UE_LOG(LogProjectJDodgeWake, Verbose, TEXT("Sampling catch-up owner=%s age=%.3f distance=%.1f samples=%d"),
			*GetNameSafe(GetOwner()), Age, Distance, Segments);
	}
	const float SegmentLength = static_cast<float>(Distance / Segments);
	const float PreviousAge = LastMovementAge;
	for (int32 Index = 1; Index <= Segments; ++Index)
	{
		const float Fraction = static_cast<float>(Index) / Segments;
		const FVector SamplePosition = FMath::Lerp(Previous, Position, Fraction);
		FSmokePoint Sample;
		if (!SampleGround(SamplePosition, FMath::Lerp(PreviousAge, Age, Fraction), Sample))
		{
			UE_LOG(LogProjectJDodgeWake, Verbose, TEXT("Unsupported ground owner=%s age=%.3f position=%s"),
				*GetNameSafe(GetOwner()), Age, *SamplePosition.ToCompactString());
			if (!Path.IsEmpty()) FinishMotion(Age, false);
			break;
		}
		AppendSmokeSample(Sample, SegmentLength);
		LastFramePosition = SamplePosition;
	}
	if (LastFramePosition == Previous) return;
	LastMovementAge = Age;
	LastSmokeAge = Age;
	RefreshSmokeMesh();
	if (!bTracking) return;
	const FVector DetailPosition = Head.Location + Head.Normal * 94.;
	if (!bTravelEmitterStarted && bShowTravelDetail && Presentation->TravelSystem)
	{
		bTravelEmitterStarted = true;
		// One world-space emitter follows the head; previously emitted particles stay in place.
		if (auto* Emitter = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, Presentation->TravelSystem,
			DetailPosition, LastHeading.Rotation(), FVector::OneVector, true, true, ENCPoolMethod::None, true))
		{
			TravelEmitter = Emitter;
			StageSystems.Add(Emitter);
		}
	}
	else if (auto* Emitter = TravelEmitter.Get())
	{
		Emitter->SetWorldLocationAndRotation(DetailPosition, LastHeading.Rotation());
	}
}

void UProject_JDodgeWakeComponent::FinishMotion(float Age, bool bEmitArrival)
{
	bTracking = false;
	StopLaunch();
	if (auto* Emitter = TravelEmitter.Get()) Emitter->Deactivate();
	if (bEmitArrival && !Path.IsEmpty() && Head.Distance >= 26.)
	{
		ArrivalAge = Age;
		LastSmokeAge = Age;
		SpawnArrival(Head);
		FSmokePoint EndPoint = Head;
		EndPoint.Born = Age;
		EmitAccents(EndPoint, 6, 24.f, 34.f);
	}
}

FVector UProject_JDodgeWakeComponent::GetObservedPosition() const
{
	if (bRemoteObservation)
		if (const auto* Mesh = VisualMesh.Get()) return Mesh->GetComponentLocation() + VisualOffset;
	return GetOwner()->GetActorLocation();
}

void UProject_JDodgeWakeComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Function)
{
	Super::TickComponent(DeltaTime, TickType, Function);
	const float Age = GetWorld()->GetTimeSeconds() - StartTime;
	if (bTracking)
	{
		const auto* Player = CastChecked<AProject_JPlayerCharacter>(GetOwner());
		const auto* ASC = Player->GetAbilitySystemComponent();
		const auto& Tags = FProject_JGameplayTags::Get();
		const auto* Mover = Player->GetMover();
		const auto* ActiveDash = Mover ? Mover->GetSyncState().LayeredMoves.FindActiveMove<FProject_JMontageDashMove>() : nullptr;
		const bool bMoverDash = ActiveDash != nullptr;
		bSawMoverDash |= bMoverDash;
		if (ActiveDash && LaunchAge < 0.f && Head.Distance <= 0.f)
		{
			const FVector SimulatedHeading = ActiveDash->TravelDirection.GetSafeNormal2D();
			if (!SimulatedHeading.IsNearlyZero()) LastHeading = SimulatedHeading;
		}

		const bool bInterrupted = ASC
			? ASC->HasMatchingGameplayTag(Tags.State_Dead) || ASC->HasMatchingGameplayTag(Tags.State_HitReacting) ||
				(!bRemoteObservation && Age > .065f && !ASC->HasMatchingGameplayTag(Tags.State_Dodging))
			: !bRemoteObservation;
		const float Slack = bRemoteObservation ? .22f : .075f;
		if (!bInterrupted) UpdateSmoke(GetObservedPosition(), Age);
		const bool bTravelEnded = (bSawMoverDash && !bMoverDash &&
			(!bRemoteObservation || (Age >= TravelDuration && Age - LastMovementAge >= .035f))) ||
			Age >= TravelDuration + Slack;
		if (bTracking && (bInterrupted || bTravelEnded)) FinishMotion(Age, !bInterrupted);
	}
	if (SmokeMaterial) SmokeMaterial->SetScalarParameterValue(WakeAgeParameter, Age);
	if (AccentMaterial) AccentMaterial->SetScalarParameterValue(WakeAgeParameter, Age);
	if ((LaunchMesh && LaunchMesh->IsVisible()) || LaunchEmitter.IsValid())
	{
		const float StageAge = Age - LaunchAge;
		if (StageAge >= LaunchLifetime || (StageAge >= .032f && Head.Distance >= LaunchDistanceLimit))
		{
			StopLaunch();
		}
		else if (LaunchMesh && LaunchMesh->IsVisible())
		{
			if (StageAge < LaunchFollowTime)
			{
				LaunchMesh->SetWorldLocation(LastFramePosition + FVector(0, 0, LaunchHeight));
			}
			const float Spread = FMath::SmoothStep(0.f, LaunchLifetime, StageAge);
			LaunchMesh->SetWorldScale3D(FVector(1., 1. + .34 * Spread, 1. + .24 * Spread));
			LaunchMaterial->SetScalarParameterValue(StageAgeParameter, StageAge);
		}
	}
	if (AuraMaterial && AuraMesh->IsVisible())
	{
		const float StageAge = Age - ArrivalAge;
		AuraMaterial->SetScalarParameterValue(StageAgeParameter, StageAge);
		if (StageAge >= .39f) AuraMesh->SetVisibility(false);
	}
	if (!bTracking && Age > LastSmokeAge + SmokeLifetime)
	{
		UE_LOG(LogProjectJDodgeWake, Verbose, TEXT("End owner=%s knots=%d arrival=%d distance=%.1f accents=%d launch=%d aura=%d"),
			*GetNameSafe(GetOwner()), Path.Num(), ArrivalAge >= 0.f, Head.Distance, AccentCards ? AccentCards->GetInstanceCount() : 0,
			IsValid(LaunchMesh), IsValid(AuraMesh));
		DestroyComponent();
	}
}

void UProject_JDodgeWakeComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	if (IsValid(SmokeMesh)) SmokeMesh->DestroyComponent();
	if (IsValid(AccentCards)) AccentCards->DestroyComponent();
	if (IsValid(LaunchMesh)) LaunchMesh->DestroyComponent();
	if (IsValid(AuraMesh)) AuraMesh->DestroyComponent();
	for (const auto& Entry : StageSystems)
	{
		if (auto* System = Entry.Get()) System->DestroyComponent();
	}
	Super::EndPlay(Reason);
}
