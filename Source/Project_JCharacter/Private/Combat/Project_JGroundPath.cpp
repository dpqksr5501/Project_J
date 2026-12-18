#include "Combat/Project_JGroundPath.h"

#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Combat/Project_JBladeClearance.h"
#include "GameFramework/Actor.h"
#include "NiagaraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameViewportClient.h"
#include "SceneView.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectJGroundPath, Log, All);

namespace
{
	struct FGroundProbe
	{
		const UWorld& World;
		FCollisionQueryParams Query;
		FCollisionObjectQueryParams Objects;

		explicit FGroundProbe(const AActor& Owner)
			: World(*Owner.GetWorld()), Query(SCENE_QUERY_STAT(CombatGroundLine), false, &Owner), Objects(ECC_WorldStatic)
		{
			Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
		}

		bool FloorAt(FVector From, FVector To, FHitResult& Hit) const
		{
			return World.LineTraceSingleByObjectType(Hit, From, To, Objects, Query) &&
				!Hit.bStartPenetrating && Hit.ImpactNormal.Z >= .60f;
		}

		bool Advance(const FVector& Previous, const FVector& XYStep, FHitResult& Floor) const
		{
			const FVector Next = Previous + XYStep;
			// Prefer a connected surface below an overhang. Retry from above a climbable riser.
			for (const double Height : {9., 82.})
			{
				if (!FloorAt(Next + FVector(0,0,Height), Next - FVector(0,0,215.), Floor)) { continue; }
				const double Clearance = FMath::Max(Previous.Z, Floor.ImpactPoint.Z) + 8.;
				const FVector Start(Previous.X,Previous.Y,Clearance), End(Next.X,Next.Y,Clearance);
				if (!World.LineTraceTestByObjectType(Start, End, Objects, Query)) { return true; }
			}
			return false;
		}
	};
}

FProject_JCombatCueGroundContact ProjectJGroundPath::Resolve(const AActor& Owner, EProject_JCombatGroundPlacement Placement, float Range, float Length)
{
	using EPlacement = EProject_JCombatGroundPlacement;
	FProject_JCombatCueGroundContact Contact;
	if (Placement == EPlacement::None) { return Contact; }
	Contact.State = FProject_JCombatCueGroundContact::NoSurface;
	const UWorld* World = Owner.GetWorld();
	if (!World || !FMath::IsFinite(Range) || Range <= 0.f) { return Contact; }

	const FVector Origin = Owner.GetActorLocation();
	const double Reach = FMath::Clamp(static_cast<double>(Range), 25.0, 800.0);
	FCollisionObjectQueryParams Objects;
	Objects.AddObjectTypesToQuery(ECC_WorldStatic);
	Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
	FCollisionQueryParams Query(SCENE_QUERY_STAT(CombatSkillGround), false, &Owner);
	FVector Heading = Owner.GetActorForwardVector().GetSafeNormal2D();
	FVector Target = Origin + Heading * Reach;
	const bool bLock = Placement == EPlacement::LockedCameraCenter;
	FHitResult Floor;
	if (Length > 0.f)
	{
		if (!ProjectJGroundPath::FindStart(Owner, Heading, Range, Floor)) { return Contact; }
		Contact.State = FProject_JCombatCueGroundContact::HasSurface;
		Contact.Point = Floor.ImpactPoint + FVector(0,0,4.);
		Contact.Normal = Floor.ImpactNormal;
		Contact.HeadingYaw = FRotator::CompressAxisToShort(Heading.Rotation().Yaw);
		return Contact;
	}
	bool bExactFloor = false;
	if (Placement == EPlacement::CameraCenter || bLock)
	{
		FVector Eye = Origin;
		FRotator Aim = Owner.GetActorRotation();
		if (const APawn* Pawn = Cast<APawn>(&Owner))
		{
			Eye = Pawn->GetPawnViewLocation();
			Aim = Pawn->GetBaseAimRotation();
			if (const auto* PC = Cast<APlayerController>(Pawn->GetController()); PC)
			{
				if (PC->IsLocalController())
				{
					PC->GetPlayerViewPoint(Eye, Aim);
					if (bLock)
					{
						const ULocalPlayer* Local = PC->GetLocalPlayer();
						FSceneViewProjectionData Projection;
						if (Local && Local->ViewportClient && Local->ViewportClient->Viewport &&
							Local->GetProjectionData(Local->ViewportClient->Viewport, Projection))
						{
							const FIntRect Rect = Projection.GetConstrainedViewRect();
							FVector Direction;
							const FVector2D ScreenCenter = (FVector2D(Rect.Min) + FVector2D(Rect.Max)) * .5;
							FSceneView::DeprojectScreenToWorld(ScreenCenter, Rect,
								Projection.ComputeViewProjectionMatrix().InverseFast(), Eye, Direction);
							Aim = Direction.Rotation();
						}
					}
				}
				else if (bLock && Pawn->HasAuthority() && PC->PlayerCameraManager)
				{
					// Reuse the normal camera update channel for the server's cosmetic contact.
					// Apply the same reach, slope and obstruction limits to received viewpoints.
					const auto* Camera = PC->PlayerCameraManager.Get();
					const double Age = World->GetTimeSeconds() - Camera->GetCameraCacheTime();
					const FVector CameraLocation = Camera->GetCameraLocation();
					const FRotator CameraRotation = Camera->GetCameraRotation();
					if (Camera->GetCameraCacheTime() > 0. && Age >= 0. && Age <= .25 &&
						!CameraLocation.ContainsNaN() && !CameraRotation.ContainsNaN() &&
						FVector::DistSquared(CameraLocation, Origin) < FMath::Square(1200.))
					{
						Eye = CameraLocation;
						Aim = CameraRotation;
					}
				}
			}
		}
		if (!Aim.ContainsNaN() && !Eye.ContainsNaN())
		{
			Heading = FRotator(0, Aim.Yaw, 0).Vector();
			FHitResult AimHit;
			const double RayDistance = bLock ? 3500. : Reach + FVector::Distance(Eye, Origin);
			FVector Offset = Heading * (Reach * .7);
			if (World->LineTraceSingleByObjectType(AimHit, Eye, Eye + Aim.Vector() * RayDistance, Objects, Query))
			{
				Offset = AimHit.ImpactPoint - Origin;
				Offset.Z = 0;
				if (bLock)
				{
					const bool bFloorHit = AimHit.ImpactNormal.Z >= .60;
					const double DeltaZ = AimHit.ImpactPoint.Z - Origin.Z;
					bExactFloor = bFloorHit && Offset.SizeSquared() <= Reach*Reach && DeltaZ >= -550. && DeltaZ <= 120.;
					if (bExactFloor) { Floor = AimHit; }
					else if (bFloorHit && Offset.SizeSquared() <= Reach*Reach) { return Contact; }
					if (!bFloorHit) { Offset = Offset.GetSafeNormal() * FMath::Max(0., Offset.Size() - 35.); }
				}
			}
			else if (bLock) { return Contact; }
			Target = Origin + Offset.GetClampedToMaxSize(Reach);
		}
	}

	// Keep the one-shot on walkable terrain and on the near side of intervening walls.
	// Limit the vertical probe so aiming over a cliff cannot light up a distant floor.
	if ((!bExactFloor && !World->LineTraceSingleByObjectType(Floor, Target + FVector(0, 0, 120),
		Target - FVector(0, 0, 550), Objects, Query)) || Floor.ImpactNormal.Z < .60f)
	{
		return Contact;
	}
	const FVector Point = Floor.ImpactPoint + Floor.ImpactNormal * 4.f;
	FHitResult Obstruction;
	if (World->LineTraceSingleByObjectType(Obstruction, Origin, Point + FVector(0, 0, 35), Objects, Query)
		&& Obstruction.ImpactNormal.Z < .60f)
	{
		return Contact;
	}
	Contact.State = FProject_JCombatCueGroundContact::HasSurface;
	Contact.Point = Point;
	Contact.Normal = Floor.ImpactNormal;
	Contact.HeadingYaw = FRotator::CompressAxisToShort(Heading.Rotation().Yaw);
	return Contact;
}

float ProjectJGroundPath::BladeClearance(const AActor& Owner, const UStaticMesh& Mesh, const FTransform& WorldTransform)
{
	TArray<FVector,TInlineAllocator<3>> Edges;
	for (const FName Name : ProjectJBladeClearance::Sockets())
		if (const auto* Socket = Mesh.FindSocket(Name))
			Edges.Add(WorldTransform.TransformPosition(Socket->RelativeLocation));
	return BladeClearance(Owner, Edges);
}

float ProjectJGroundPath::BladeClearance(const AActor& Owner, TConstArrayView<FVector> WorldEdges)
{
	const FGroundProbe Probe(Owner);
	const double FeetZ = Owner.GetActorLocation().Z - Owner.GetSimpleCollisionHalfHeight();
	double Lift = 0.;
	for (const FVector& Edge : WorldEdges)
	{
		if (Edge.Z > FeetZ + 100.) continue;
		FHitResult Floor;
		if (Probe.FloorAt(FVector(Edge.X, Edge.Y, FeetZ + 92.), FVector(Edge.X, Edge.Y, FeetZ - 40.), Floor))
			Lift = FMath::Max(Lift, Floor.ImpactPoint.Z + 12. - Edge.Z);
	}
	return static_cast<float>(FMath::Min(Lift, MaxBladeLiftCm));
}

bool ProjectJGroundPath::FindStart(const AActor& Owner, const FVector& Heading, float Range, FHitResult& Floor)
{
	if (!Owner.GetWorld() || !(Range > 0.f && Range <= 120.f)) { return false; }
	const FGroundProbe Probe(Owner);
	const FVector Feet = Owner.GetActorLocation() - FVector(0,0,Owner.GetSimpleCollisionHalfHeight());
	if (!Probe.FloorAt(Feet + FVector(0,0,32.), Feet - FVector(0,0,96.), Floor)) { return false; }
	const int32 Steps = FMath::CeilToInt(Range / 35.f);
	const FVector Step = Heading * (Range / Steps);
	for (int32 Index = 0; Index < Steps; ++Index)
	{
		const FVector Previous = Floor.ImpactPoint;
		if (!Probe.Advance(Previous, Step, Floor)) { return false; }
	}
	return true;
}

ProjectJGroundPath::FSurfacePath ProjectJGroundPath::Sample(const AActor& Owner, const FVector& Origin, const FVector& Heading, float Length)
{
	const FGroundProbe Probe(Owner);
	FSurfacePath Path;
	Path.Spacing = FMath::Clamp(Length,1.f,480.f) / Intervals;
	Path.Points.Add(Origin);
	FVector Previous = Origin - FVector(0,0,4.);
	for (int32 Index = 1; Index <= Intervals; ++Index)
	{
		FHitResult Mid, End;
		const FVector HalfStep = Heading * (Path.Spacing * .5f);
		if (!Probe.Advance(Previous, HalfStep, Mid) || !Probe.Advance(Mid.ImpactPoint, HalfStep, End)) { break; }
		if (FMath::Abs(End.ImpactPoint.Z - Origin.Z) > Length) { break; }
		if (Index == 1)
		{
			const FVector Lateral(-Heading.Y, Heading.X, 0.);
			Path.LateralSlope = float(-FVector::DotProduct(Mid.ImpactNormal,Lateral) / Mid.ImpactNormal.Z);
		}
		Previous = End.ImpactPoint;
		Path.Points.Add(Previous + FVector(0,0,4.));
	}
	return Path;
}

void ProjectJGroundPath::Apply(UNiagaraComponent& Effect, const FVector& Origin, const FVector& Heading, const FSurfacePath& Path)
{
	const float Step = Path.Spacing;
	float Data[16] = {float(Origin.X),float(Origin.Y),float(Heading.X),float(Heading.Y),Step,
		(Path.Points.Num()-1)*Step, Path.LateralSlope,4.f};
	for (int32 Index = 1; Index < Path.Points.Num(); ++Index)
	{
		Data[7+Index] = float(Path.Points[Index].Z - Origin.Z);
	}
	Effect.SetCustomPrimitiveDataFloatArray(DataIndex, MakeArrayView(Data));
	Data[7] = 0.f; // report relative heights without the render-only root offset
	UE_LOG(LogProjectJGroundPath, Verbose, TEXT("GroundLine frame=%llu interval=%.2f travel=%.2f heights=%s"),
		GFrameCounter, Step, Data[5], *FString::JoinBy(MakeArrayView(Data).Slice(7,9), TEXT(","),
			[](float Value) { return FString::Printf(TEXT("%.2f"), Value); }));
}

void ProjectJGroundPath::ResetIfUsed(UNiagaraComponent& Effect)
{
	constexpr int32 SpacingSlot = DataIndex + 4;
	const auto& Data = Effect.GetCustomPrimitiveData().Data;
	if (Data.IsValidIndex(PigmentIndex+3) && Data[PigmentIndex+3] > 0.f)
	{
		Effect.SetCustomPrimitiveDataVector4(PigmentIndex,FVector4(0.,0.,0.,0.));
	}
	if (Data.IsValidIndex(SpacingSlot) && Data[SpacingSlot] != 0.f)
	{
		Effect.SetCustomPrimitiveDataFloat(SpacingSlot,0.f);
	}
}
