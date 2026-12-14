#pragma once
#include "MoverDataModelTypes.h"
#include "Engine/NetSerialization.h"
#include "Project_JMoverLifecycle.generated.h"

/** Prediction-owned physical episodes; gameplay consumes each completed sequence once. */
USTRUCT()
struct PROJECT_JCORE_API FProject_JMoverLifecycle : public FMoverDataStructBase
{
 GENERATED_BODY()
 uint64 AirSequence=0;
 uint32 JumpSequence=0;
 uint64 LandingSequence=0;
 bool bJumpEpisode=false;
 bool bStrafe=false;
 bool bSprint=false;
 // Simulation-owned replacement for the sample BP's 0.2 second landing delay.
 float LandingBrakingTimeMs=0.f;
 void AdvanceLandingBraking(const FProject_JMoverLifecycle* Previous,float StepMs)
 {
  LandingBrakingTimeMs=LandingSequence && (!Previous || Previous->LandingSequence!=LandingSequence)?200.f:
   FMath::Max(0.f,(Previous?Previous->LandingBrakingTimeMs:0.f)-StepMs);
 }
 FVector_NetQuantize10 LandingVelocity=FVector::ZeroVector;
 virtual FMoverDataStructBase* Clone() const override { return new FProject_JMoverLifecycle(*this); }
 virtual UScriptStruct* GetScriptStruct() const override { return StaticStruct(); }
 virtual bool NetSerialize(FArchive& Ar,UPackageMap* Map,bool& bSuccess) override
 {
  // The last completed episode normally equals the current one on the ground.
  // Keep the full 64-bit escape for long sessions and all rollback states.
  enum : uint8 { Jump=1, Strafe=2, Sprint=4, SameLanding=8, Braking=16, WideAir=32, WideLanding=64 };
  uint8 Flags=0;
  if (Ar.IsSaving())
  {
   Flags=(bJumpEpisode?Jump:0)|(bStrafe?Strafe:0)|(bSprint?Sprint:0)|
    (LandingSequence==AirSequence?SameLanding:0)|(LandingBrakingTimeMs!=0.f?Braking:0)|
    (AirSequence>MAX_uint32?WideAir:0)|(LandingSequence>MAX_uint32?WideLanding:0);
  }
  Ar.SerializeBits(&Flags,7);
  auto SerializeSequence=[&Ar](uint64& Sequence,bool bWide)
  {
   if (bWide) { Ar<<Sequence; return; }
   uint32 Value=uint32(Sequence);
   Ar.SerializeIntPacked(Value);
   if (Ar.IsLoading()) Sequence=Value;
  };
  SerializeSequence(AirSequence,(Flags&WideAir)!=0);
  Ar.SerializeIntPacked(JumpSequence);
  if (!(Flags&SameLanding)) SerializeSequence(LandingSequence,(Flags&WideLanding)!=0);
  if (Flags&Braking) Ar<<LandingBrakingTimeMs;
  if (Ar.IsLoading())
  {
   bJumpEpisode=(Flags&Jump)!=0; bStrafe=(Flags&Strafe)!=0; bSprint=(Flags&Sprint)!=0;
   if (Flags&SameLanding) LandingSequence=AirSequence;
   if (!(Flags&Braking)) LandingBrakingTimeMs=0.f;
  }
  return LandingVelocity.NetSerialize(Ar,Map,bSuccess);
 }
 virtual bool ShouldReconcile(const FMoverDataStructBase& Authority) const override
 {
  const auto& Other=static_cast<const FProject_JMoverLifecycle&>(Authority);
  return AirSequence!=Other.AirSequence || JumpSequence!=Other.JumpSequence || LandingSequence!=Other.LandingSequence || bJumpEpisode!=Other.bJumpEpisode || bStrafe!=Other.bStrafe || bSprint!=Other.bSprint || !FMath::IsNearlyEqual(LandingBrakingTimeMs,Other.LandingBrakingTimeMs,.1f);
 }
 virtual void Interpolate(const FMoverDataStructBase& From,const FMoverDataStructBase& To,float Pct) override
 { *this=static_cast<const FProject_JMoverLifecycle&>(Pct<.5f?From:To); }
};
template<> struct TStructOpsTypeTraits<FProject_JMoverLifecycle> : TStructOpsTypeTraitsBase2<FProject_JMoverLifecycle>
{ enum { WithCopy=true,WithNetSerializer=true }; };
