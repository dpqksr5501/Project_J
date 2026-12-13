#include "Combat/Project_JMeleeSweep.h"
#include "Combat/Project_JMultiPartHitComponent.h"
#include "Engine/World.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

FCollisionQueryParams Project_J::Combat::MakeMeleeSweepParams(const AActor* IgnoredOwner)
{
 check(IsInGameThread());
 static const FName QueryName(TEXT("SphereTraceMultiForObjects"));
 FCollisionQueryParams Params(QueryName, SCENE_QUERY_STAT_ONLY(KismetTraceUtils), false);
 Params.AddIgnoredActor(IgnoredOwner);
 Params.bReturnPhysicalMaterial = true;
 Params.bReturnFaceIndex = !UPhysicsSettings::Get()->bSuppressFaceRemapTable;
 return Params;
}

void Project_J::Combat::SweepMeleeSphere(UWorld& World, const FCollisionQueryParams& Params, const FVector& Start,
 const FVector& End, float Radius, TArray<FHitResult>& OutHits)
{
 check(IsInGameThread());
 TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_Combat_MeleeSweep);
 OutHits.Reset();
 FCollisionObjectQueryParams ObjectParams(ECC_Pawn);
 ObjectParams.AddObjectTypesToQuery(UProject_JMultiPartHitComponent::PartObjectChannel);
 World.SweepMultiByObjectType(OutHits, Start, End, FQuat::Identity, ObjectParams,
  FCollisionShape::MakeSphere(Radius), Params);
 OutHits.RemoveAll([](FHitResult& Hit)
 {
     const auto* Actor = Hit.GetActor();
     const auto* Parts = Actor ? Actor->FindComponentByClass<UProject_JMultiPartHitComponent>() : nullptr;
     return Parts && Parts->bRequirePartContact && !Parts->GetPhysicalContact(Hit.GetComponent(), Hit.BoneName);
 });
}
