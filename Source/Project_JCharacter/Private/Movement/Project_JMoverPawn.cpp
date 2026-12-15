#include "Movement/Project_JMoverPawn.h"
#include "Movement/Project_JMoverComponent.h"
#include "Movement/Project_JMoverLifecycle.h"
#include "Movement/Project_JMoverInputs.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "DefaultMovementSet/CharacterMoverSimulationTypes.h"
#include "DefaultMovementSet/NavMoverComponent.h"
#include "DefaultMovementSet/Settings/CommonLegacyMovementSettings.h"
#include "DefaultMovementSet/InstantMovementEffects/BasicInstantMovementEffects.h"
#include "MoveLibrary/BasedMovementUtils.h"
#include "GameFramework/Controller.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/Project_JPlayerAnimInstance.h"
#include "Animation/Project_JPlayerLocomotionTypes.h"
#include "Animation/Project_JLocomotionProfile.h"
#include "Chooser.h"
#include "Curves/CurveFloat.h"
#include "Engine/World.h"
#include "EnumColumn.h"
#include "HAL/IConsoleManager.h"
#include "ObjectChooser_Asset.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionLayeredMove.h"
#if WITH_EDITOR
#include "Project_JCharacter.h"
#endif

namespace
{
TAutoConsoleVariable<int32> CVarCacheStrafeRotationCurve(
 TEXT("ProjectJ.Mover.CacheStrafeRotationCurve"), 1,
 TEXT("Reuse the last deterministic Strafe rotation curve. 0 evaluates the Chooser per command."));

bool SupportsStrafeCurveReuse(const UChooserTable& Table)
{
 // Restrict reuse to the typed input and fixed curve results. Dynamic columns or
 // result types continue through normal Chooser evaluation on every command.
 const auto Context = Table.GetContextData();
 if (Table.GetRootChooser() != &Table || Context.Num() != 1 || Table.ColumnsStructs.Num() != 2) return false;
 const auto* Query = Context[0].GetPtr<FContextObjectTypeStruct>();
 if (!Query || Query->Struct != FProject_JPlayerRotationOffsetQuery::StaticStruct()) return false;

 const auto BindsField = [](const FInstancedStruct& Data, FName Field)
 {
  if (Data.GetScriptStruct() != FEnumColumn::StaticStruct()) return false;
  const auto& Parameter = Data.Get<FEnumColumn>().InputValue;
  if (Parameter.GetScriptStruct() != FEnumContextProperty::StaticStruct()) return false;
  const auto& Binding = Parameter.Get<FEnumContextProperty>().Binding;
  return Binding.ContextIndex == 0 && Binding.PropertyBindingChain.Num() == 1 && Binding.PropertyBindingChain[0] == Field;
 };
 const FName Mode = GET_MEMBER_NAME_CHECKED(FProject_JPlayerRotationOffsetQuery, MovementMode);
 const FName Direction = GET_MEMBER_NAME_CHECKED(FProject_JPlayerRotationOffsetQuery, MovementDirection);
 const auto& First = Table.ColumnsStructs[0];
 const auto& Second = Table.ColumnsStructs[1];
 if (!((BindsField(First, Mode) && BindsField(Second, Direction)) ||
       (BindsField(First, Direction) && BindsField(Second, Mode)))) return false;

 const auto IsFixedCurve = [](const FInstancedStruct& Result)
 {
  return Result.GetScriptStruct() == FAssetChooser::StaticStruct() &&
   Cast<UCurveFloat>(Result.Get<FAssetChooser>().Asset.Get()) != nullptr;
 };
 const TArray<FInstancedStruct>& Results =
#if WITH_EDITORONLY_DATA
  !Table.IsCookedData() ? Table.ResultsStructs :
#endif
  Table.CookedResults;
 return (!Table.FallbackResult.IsValid() || IsFixedCurve(Table.FallbackResult)) &&
  !Results.ContainsByPredicate([&](const FInstancedStruct& Result) { return !IsFixedCurve(Result); });
}
}

const FName AProject_JMoverPawn::MeshComponentName(TEXT("CharacterMesh0"));
const FProject_JStrafeDirectionPolicy& AProject_JMoverPawn::GetStrafeDirectionPolicy() const
{
 static const FProject_JStrafeDirectionPolicy Default;
 return Default;
}
AProject_JMoverPawn::AProject_JMoverPawn(const FObjectInitializer& OI):Super(OI)
{
 bReplicates=true; SetReplicatingMovement(false); bUseControllerRotationYaw=false;
 Capsule=CreateDefaultSubobject<UCapsuleComponent>(TEXT("CapsuleComponent"));
 Capsule->InitCapsuleSize(34.f,90.f); Capsule->SetCollisionProfileName(TEXT("Pawn")); SetRootComponent(Capsule);
 Mesh=CreateDefaultSubobject<USkeletalMeshComponent>(MeshComponentName); Mesh->SetupAttachment(Capsule);
 Mesh->ComponentTags.AddUnique(TEXT("ProjectJ.PoseSource"));
 Mesh->SetRelativeLocation(FVector(0,0,-90)); Mesh->SetRelativeRotation(FRotator(0,-90,0)); Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
 Mover=CreateDefaultSubobject<UProject_JMoverComponent>(TEXT("CharacterMover")); Mover->bGatherInputFromAllInputProducerComponents=false; Mover->bSyncInputsForSimProxy=true; Mover->SetHandleStanceChanges(false);
 NavMover=CreateDefaultSubobject<UNavMoverComponent>(TEXT("NavMover"));
 RotationOffsetChooser=LoadObject<UChooserTable>(nullptr,TEXT("/Game/Animation_Logic/PlayerMovement/CHT_RotationOffsetCurve.CHT_RotationOffsetCurve"));
}
void AProject_JMoverPawn::PostInitializeComponents()
{
 Super::PostInitializeComponents(); Mover->InputProducer=this; Mover->SetUpdatedComponent(Capsule); Mover->SetPrimaryVisualComponent(Mesh);
 Mesh->ComponentTags.AddUnique(TEXT("ProjectJ.PoseSource")); Mesh->AddTickPrerequisiteComponent(Mover); Capsule->SetCanEverAffectNavigation(bCanAffectNavigationGeneration);
 if(auto* Settings=Mover->FindSharedSettings_Mutable<UCommonLegacyMovementSettings>())
 {
  Settings->MaxSpeed=800.f; Settings->Acceleration=Settings->Deceleration=4000.f; Settings->TurningRate=500.f;
  const float EffectiveJumpSpeed = GetEffectiveJumpLaunchSpeed();
  if (ensureMsgf(FMath::IsFinite(EffectiveJumpSpeed) && EffectiveJumpSpeed > 0.f, TEXT("Invalid jump launch speed on %s"), *GetName()))
   Settings->JumpUpwardsSpeed=EffectiveJumpSpeed;
 }
}
void AProject_JMoverPawn::BeginPlay()
{
 Super::BeginPlay(); Mover->OnPostFinalizeNative.AddUObject(this,&ThisClass::FinalizePhysicalLifecycle);
 Mover->OnBasedMovementApplied.AddUniqueDynamic(this,&ThisClass::UpdateBasedOrientation);
 LastOrientation=GetActorForwardVector();
}
void AProject_JMoverPawn::EndPlay(const EEndPlayReason::Type Reason)
{
 Mover->OnPostFinalizeNative.RemoveAll(this); Mover->OnBasedMovementApplied.RemoveAll(this);
 bJumpPressed=bJumpJustPressed=bJumpEpisode=false; Super::EndPlay(Reason);
}
void AProject_JMoverPawn::UpdateBasedOrientation(const FTransform& Delta,const FMoverTimeStep&)
{
 const auto* Settings=Mover->FindSharedSettings<UCommonLegacyMovementSettings>();
 if (Settings && Settings->bIgnoreBaseRotation) return;
 // Both modes retain their previous orientation on a rotating base while idle.
 LastOrientation=FVector::VectorPlaneProject(Delta.GetRotation().RotateVector(LastOrientation),Mover->GetUpDirection()).GetSafeNormal();
}
FVector AProject_JMoverPawn::GetVelocity() const { return Mover?Mover->GetVelocity():FVector::ZeroVector; }
FVector AProject_JMoverPawn::GetNavAgentLocation() const { return NavMover?NavMover->GetFeetLocation():GetActorLocation(); }
void AProject_JMoverPawn::UpdateNavigationRelevance() { if(Capsule) Capsule->SetCanEverAffectNavigation(bCanAffectNavigationGeneration); }
FVector AProject_JMoverPawn::GetBaseTranslationOffset() const { return Mesh->GetRelativeLocation(); }
FQuat AProject_JMoverPawn::GetBaseRotationOffset() const { return Mesh->GetRelativeRotation().Quaternion(); }
void AProject_JMoverPawn::Jump() { SetJumpPressed(true); }
void AProject_JMoverPawn::StopJumping() { SetJumpPressed(false); }
void AProject_JMoverPawn::SetJumpPressed(bool Value)
{
 if (Value && !bJumpPressed)
 {
  if (const auto* Life=Mover->GetSyncState().SyncStateCollection.FindDataByType<FProject_JMoverLifecycle>())
   if(int32(Life->JumpSequence-JumpRequestId)>0) JumpRequestId=Life->JumpSequence;
  if(++JumpRequestId==0) ++JumpRequestId;
  bJumpJustPressed=true;
 }
 bJumpPressed=Value;
}
bool AProject_JMoverPawn::CanJumpInternal_Implementation() const { return Mover&&Mover->CanActorJump(); }
void AProject_JMoverPawn::OnJumped_Implementation() {}
void AProject_JMoverPawn::Landed(const FHitResult& Hit) { K2_OnLanded(Hit); }
void AProject_JMoverPawn::FinalizePhysicalLifecycle(const FMoverSyncState& State,const FMoverAuxStateContext&)
{
 const auto* Life=State.SyncStateCollection.FindDataByType<FProject_JMoverLifecycle>();
 if (!Life) return;
 bJumpEpisode=Life->bJumpEpisode;
 // A jump callback can replace the active Mover frame. Read its landing
 // values before invoking gameplay, never dereference the block afterwards.
 const uint64 LandingSequence=Life->LandingSequence;
 const FVector LandingVelocity=Life->LandingVelocity;
 const bool bGameplayRecipient=HasAuthority() || IsLocallyControlled();
 if (int32(Life->JumpSequence-ConsumedJumpSequence)>0)
 {
  ConsumedJumpSequence=Life->JumpSequence;
  if (bGameplayRecipient) OnJumped();
 }
 if (IsActorBeingDestroyed()) return;
 const bool bJumpLanding=(LandingSequence&1)!=0;
 const uint32 LandingId=uint32(LandingSequence>>1);
 uint32& ConsumedLanding=bJumpLanding?ConsumedJumpLanding:ConsumedFallLanding;
 if (LandingSequence && int32(LandingId-ConsumedLanding)>0)
 {
  ConsumedLanding=LandingId;
  LastLandingVelocity=LandingVelocity;
  if (bGameplayRecipient)
  {
   if (const auto* Mode=Cast<UProject_JFallingMode>(Mover->MovementModes.FindRef(DefaultModeNames::Falling))) Landed(Mode->GetLastLandingHit());
  }
 }
 if (!bGameplayRecipient && GetLocalRole() == ROLE_SimulatedProxy && !IsActorBeingDestroyed())
 {
  // FMoverSyncState::Interpolate advances MovementMode to To->MovementMode at Pct > 0,
  // while FProject_JMoverLifecycle::Interpolate steps at Pct >= 0.5. Wake ABA exactly once
  // when MovementMode crosses OnGround <-> InAir relative to the last evaluated pose.
  if (const auto* PlayerAnim = Cast<UProject_JPlayerAnimInstance>(Mesh ? Mesh->GetAnimInstance() : nullptr))
  {
   if (PlayerAnim->GetLastLocomotionEvaluationFrame() != MAX_uint64)
   {
    const bool bNowAirborne = Mover && Mover->IsAirborne();
    const bool bEvaluatedAirborne = PlayerAnim->GetLastLocomotionEvaluationMode() == EProject_JPlayerMovementMode::InAir;
    if (bNowAirborne && !bEvaluatedAirborne)
    {
     HandleSimulatedPhysicalJump(ConsumedJumpSequence, GetVelocity());
    }
    else if (!bNowAirborne && bEvaluatedAirborne)
    {
     HandleSimulatedPhysicalLanding(ConsumedLanding, LandingVelocity, bJumpLanding);
    }
   }
  }
 }
}

FString AProject_JMoverPawn::InspectPhysicalLifecycle() const
{
 const auto* Life=Mover->GetSyncState().SyncStateCollection.FindDataByType<FProject_JMoverLifecycle>();
 return Life?FString::Printf(TEXT("Air=%llu Jump=%u Land=%llu JumpEpisode=%d Accepted=%d/%d Consumed=%u/%u/%u Impact=%s"),Life->AirSequence,Life->JumpSequence,Life->LandingSequence,Life->bJumpEpisode,Life->bStrafe,Life->bSprint,ConsumedJumpSequence,ConsumedJumpLanding,ConsumedFallLanding,*FVector(Life->LandingVelocity).ToCompactString()):TEXT("No physical lifecycle");
}

float AProject_JMoverPawn::GetMoverMaxSpeed(bool) const
{
 const auto* Settings=Mover->FindSharedSettings<UCommonLegacyMovementSettings>();
 const float Speed=Settings?Settings->MaxSpeed:500.f;
 return FMath::IsFinite(Speed) && Speed>=0.f?Speed:0.f;
}

FProject_JMoverPolicy AProject_JMoverPawn::ResolveMoverPolicy(const FProject_JMoverInputs& Requested,const FCharacterDefaultInputs*) const
{
 FProject_JMoverPolicy Policy;
 Policy.MaxSpeed=GetMoverMaxSpeed(Requested.bSprint);
 Policy.bStrafe=Requested.bStrafe;Policy.bSprint=Requested.bSprint;Policy.bAllowJump=true;
 return Policy;
}

void AProject_JMoverPawn::FaceGameplayDirection(FRotator Facing)
{
 LastOrientation=Facing.Vector();
 CastChecked<UProject_JMoverComponent>(Mover)->QueueGameplayFacing(Facing);
}
float AProject_JMoverPawn::PlayAnimMontage(UAnimMontage* Montage,float Rate,FName StartSection)
{
 auto* Anim=Mesh?Mesh->GetAnimInstance():nullptr; if(!Anim||!Montage) return 0.f;
 const float Duration=Anim->Montage_Play(Montage,Rate);
 if(Duration>0.f)
 {
  if(!StartSection.IsNone()) Anim->Montage_JumpToSection(StartSection,Montage);
  CastChecked<UProject_JMoverComponent>(Mover)->FollowGameplayMontage(Montage);
 }
 return Duration;
}
void AProject_JMoverPawn::StopAnimMontage(UAnimMontage* Montage)
{
 if(auto* Anim=Mesh?Mesh->GetAnimInstance():nullptr) if(auto* Active=Montage?Montage:Anim->GetCurrentActiveMontage())
 {
  Anim->Montage_Stop(Active->BlendOut.GetBlendTime(),Active);
  CastChecked<UProject_JMoverComponent>(Mover)->StopGameplayMontageRootMotion(Active);
 }
}
UAnimMontage* AProject_JMoverPawn::GetCurrentMontage() const { auto* Anim=Mesh?Mesh->GetAnimInstance():nullptr; return Anim?Anim->GetCurrentActiveMontage():nullptr; }
void AProject_JMoverPawn::LaunchCharacter(FVector Velocity,bool bXYOverride,bool bZOverride)
{
 const FVector Current=GetVelocity(); if(!bXYOverride){Velocity.X+=Current.X;Velocity.Y+=Current.Y;} if(!bZOverride) Velocity.Z+=Current.Z;
 auto Effect=MakeShared<FApplyVelocityEffect>(); Effect->VelocityToApply=Velocity; Effect->bAdditiveVelocity=false; Effect->ForceMovementMode=DefaultModeNames::Falling; Mover->QueueInstantMovementEffect(Effect);
}
void AProject_JMoverPawn::ProduceInput_Implementation(int32,FMoverInputCmdContext& InputCmd)
{
 FVector Direction=ConsumeMovementInputVector();
 float Speed=bSprint&&!bStrafe?750.f:500.f;
 if(NavMover&&NavMover->ConsumeNavMovementData(NavIntent,NavVelocity))
 {
  const auto* Settings=Mover->FindSharedSettings<UCommonLegacyMovementSettings>();
  const float MaxSpeed=Settings?Settings->MaxSpeed:Speed;
  if(!NavVelocity.IsNearlyZero()) { Speed=FMath::Min(NavVelocity.Size(),MaxSpeed); Direction=NavVelocity.GetSafeNormal(); }
  else { Speed=MaxSpeed; Direction=NavIntent.GetClampedToMaxSize(1.f); }
 }
 if(!MoveIntent.IsNearlyZero()) Direction=FRotator(0,GetControlRotation().Yaw,0).RotateVector(FVector(MoveIntent.Y,MoveIntent.X,0));
 PopulateMoverInput(InputCmd,Direction.GetClampedToMaxSize(1.f),bStrafe,bSprint,Speed);
}

float AProject_JMoverPawn::EvaluateStrafeRotationOffset(FProject_JPlayerRotationOffsetQuery& Query, float Angle)
{
 UChooserTable* Table = RotationOffsetChooser.Get();
 bool bReuse = IsInGameThread() && CVarCacheStrafeRotationCurve.GetValueOnGameThread() != 0;
#if WITH_EDITOR
 bReuse = bReuse && !Table->HasDebugTarget() && !Table->GetEnableDebugTesting();
#endif
 const uint16 Key = (uint16(Query.MovementMode) << 8) | uint16(Query.MovementDirection);
 if (bReuse)
 {
  bool bRefresh = CachedStrafeChooser.Get() != Table;
#if WITH_EDITOR
  const uint64 Revision = FProject_JCharacterModule::GetChooserAuthoringRevision();
  bRefresh |= CachedStrafeChooserRevision != Revision;
  CachedStrafeChooserRevision = Revision;
#endif
  if (bRefresh)
  {
   CachedStrafeChooser = Table;
   CachedStrafeCurve.Reset();
   bStrafeChooserSupportsReuse = SupportsStrafeCurveReuse(*Table);
  }
  bReuse = bStrafeChooserSupportsReuse;
  if (bReuse && CachedStrafeQuery == Key)
  {
   // Reuse the selected asset while still sampling the current input angle.
   if (const UCurveFloat* Curve = CachedStrafeCurve.Get()) return Curve->GetFloatValue(Angle);
  }
 }

 UCurveFloat* SelectedCurve = nullptr;
 float Offset = 0.f;
 FChooserEvaluationContext Context;
 Context.AddStructParam(Query);
 UChooserTable::EvaluateChooser(Context, Table, FObjectChooserBase::FObjectChooserIteratorCallback::CreateLambda(
  [&](UObject* Object)
  {
   if (auto* Curve = Cast<UCurveFloat>(Object))
   {
    SelectedCurve = Curve;
    Offset = Curve->GetFloatValue(Angle);
    return FObjectChooserBase::EIteratorStatus::Stop;
   }
   return FObjectChooserBase::EIteratorStatus::Continue;
  }));
 if (bReuse && SelectedCurve)
 {
  CachedStrafeQuery = Key;
  CachedStrafeCurve = SelectedCurve;
 }
 return Offset;
}

void AProject_JMoverPawn::PopulateMoverInput(FMoverInputCmdContext& InputCmd,FVector WorldIntent,bool bUseStrafe,bool bUseSprint,float Speed,bool bAllowJump,bool bUseVelocityInput,float AnalogAmount,bool bLockFacing)
{
 auto& Input=InputCmd.InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
 auto& Intent=InputCmd.InputCollection.FindOrAddMutableDataByType<FProject_JMoverInputs>(); Input=FCharacterDefaultInputs(); Intent=FProject_JMoverInputs();
 // Unpossessed/attached authority pawns still participate in simulation. An
 // Invalid input type is not a neutral move, and old edges cannot cross owners.
 Input.SetMoveInput(EMoveInputType::DirectionalIntent,FVector::ZeroVector);
 if(!Controller) { bJumpPressed=bJumpJustPressed=false; return; }
 Input.ControlRotation=Controller->GetControlRotation(); Intent.bStrafe=bUseStrafe; Intent.bSprint=bUseSprint;Intent.JumpRequestId=JumpRequestId;
 // Velocity requests are appropriate for path following, which must stop at its
 // destination. Player intent must retain acceleration/braking and air momentum.
 const EMoveInputType InputType=bUseVelocityInput?EMoveInputType::Velocity:EMoveInputType::DirectionalIntent;
 Input.SetMoveInput(InputType,bUseVelocityInput?WorldIntent*Speed:WorldIntent);
 if(bLockFacing || Mover->HasFeaturesWithTag(Mover_AnimRootMotion_Montage,false)) LastOrientation=GetActorForwardVector();
 else if(bUseStrafe && (!WorldIntent.IsNearlyZero() || Mover->IsAirborne())) LastOrientation=FRotator(0,Input.ControlRotation.Yaw,0).Vector();
 else if(!bUseStrafe && !WorldIntent.IsNearlyZero()) LastOrientation=WorldIntent.GetSafeNormal();
 Input.OrientationIntent=LastOrientation; Input.bIsJumpPressed=bJumpPressed&&bAllowJump; Input.bIsJumpJustPressed=bJumpJustPressed&&Input.bIsJumpPressed;
 if(LastControlFrame!=GFrameCounter)
 {
  const float Analog=FMath::Clamp(AnalogAmount>=0.f?AnalogAmount:WorldIntent.Size(),0.f,1.f);
  SmoothedAnalogInputAmount=FMath::FInterpConstantTo(SmoothedAnalogInputAmount,Analog,GetWorld()->GetDeltaSeconds(),Analog>SmoothedAnalogInputAmount?100.f:2.f);
  ControlYawRate=LastControlFrame==MAX_uint64?0.f:FMath::FindDeltaAngleDegrees(LastControlYaw,Input.ControlRotation.Yaw)/FMath::Max(GetWorld()->GetDeltaSeconds(),UE_SMALL_NUMBER);
  LastControlFrame=GFrameCounter;LastControlYaw=Input.ControlRotation.Yaw;
 }
 // Cache registrations, not values: input generation is a per-command hot path.
 // Retry an absent data-driven registration and preserve live editor tuning.
 static IConsoleVariable* AnalogStyle=nullptr;
 if(!AnalogStyle) AnalogStyle=IConsoleManager::Get().FindConsoleVariable(TEXT("DDCvar.AnalogInputStyle"));
 Intent.bWalk=bWalk || (!bUseVelocityInput && (!AnalogStyle || AnalogStyle->GetInt()==1) && SmoothedAnalogInputAmount<=.7f);
 Intent.ControlRotationRate=bLockFacing?0.f:ControlYawRate;
 const FVector Direction=Mover->IsAirborne()?GetVelocity().GetSafeNormal2D():WorldIntent;
 if(!bLockFacing && bUseStrafe && !Direction.IsNearlyZero() && RotationOffsetChooser)
 {
  TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_MoverStrafeRotationCurve);
  float Angle=FMath::FindDeltaAngleDegrees(LastOrientation.Rotation().Yaw,Direction.Rotation().Yaw);
  // Source ClampAngleToPreventConstantFlippingAt180, only while previously forward.
  if(LastMovementDirection==0)
  {
   const float PreviousOffset=LastRotationOffset==0.f?FMath::FindDeltaAngleDegrees(LastOrientation.Rotation().Yaw,GetActorRotation().Yaw):LastRotationOffset;
   if(PreviousOffset>0.f && Angle>=-180.f && Angle<=-170.f) Angle=179.f;
   else if(PreviousOffset<=0.f && Angle>=170.f && Angle<=180.f) Angle=-179.f;
  }
  Intent.MovementDirection=uint8(bUseSprint?EProject_JPlayerMovementDirection::Forward:
   GetStrafeDirectionPolicy().Resolve(Angle,static_cast<EProject_JPlayerMovementDirection>(LastMovementDirection)));
  FProject_JPlayerRotationOffsetQuery Query;
  Query.MovementMode=Mover->IsAirborne()?EProject_JPlayerMovementMode::InAir:EProject_JPlayerMovementMode::OnGround;
  Query.MovementDirection=static_cast<EProject_JPlayerMovementDirection>(Intent.MovementDirection);
  Intent.RotationOffset = EvaluateStrafeRotationOffset(Query, Angle);
 }
 LastRotationOffset=Intent.RotationOffset;LastMovementDirection=Intent.MovementDirection;
 if(auto* Base=Mover->GetMovementBase())
 {
  const FName Bone=Mover->GetMovementBaseBoneName(); FVector RelativeMove,RelativeOrientation;
  UBasedMovementUtils::TransformWorldDirectionToBased(Base,Bone,Input.GetMoveInput(),RelativeMove); UBasedMovementUtils::TransformWorldDirectionToBased(Base,Bone,Input.OrientationIntent,RelativeOrientation);
  Input.SetMoveInput(InputType,RelativeMove); Input.OrientationIntent=RelativeOrientation; Input.bUsingMovementBase=true; Input.MovementBase=Base; Input.MovementBaseBoneName=Bone;
 }
 bJumpJustPressed=false;
}
