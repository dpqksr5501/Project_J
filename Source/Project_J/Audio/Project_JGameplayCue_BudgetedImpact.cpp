#include "Audio/Project_JGameplayCue_BudgetedImpact.h"
#include "Audio/Project_JCombatAudioBridge.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Sound/SoundBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "NiagaraComponent.h"
#include "NiagaraComponentPoolMethodEnum.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "NiagaraDataChannelPublic.h"
#include "NiagaraDataChannelAccessor.h"
#include "NiagaraDataChannel_Islands.h"
#include "NiagaraDataChannelVariable.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif
#include "Components/Project_JCombatPresentationComponent.h"
#include "System/Project_JPresentationBudgetSubsystem.h"

namespace
{
	TAutoConsoleVariable<int32> CVarRemoteImpactChannel(TEXT("ProjectJ.Combat.Presentation.GPUImpacts"), 0,
		TEXT("Opt in to authored Niagara island handlers for admitted remote hits."));

	bool MatchesImpactLayout(TConstArrayView<FNiagaraDataChannelVariable> Fields)
	{
		// Reject extra inputs too. Their default values are not an authored contract.
		const auto Has = [Fields](FName Name, const FNiagaraTypeDefinition& Type)
		{
			return Fields.ContainsByPredicate([&](const auto& Field)
				{ return Field.GetName() == Name && Field.GetType() == Type; });
		};
		return Fields.Num() == 4 && Has(TEXT("Position"), FNiagaraTypeDefinition::GetPositionDef()) &&
			Has(TEXT("Normal"), FNiagaraTypeDefinition::GetVec3Def()) &&
			Has(TEXT("Scale"), FNiagaraTypeDefinition::GetFloatDef()) &&
			Has(TEXT("Opacity"), FNiagaraTypeDefinition::GetFloatDef());
	}

	bool TryWriteImpact(UWorld& World, UNiagaraDataChannelAsset& Channel, const FVector& Position, FVector Normal,
		float Scale, float Opacity)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_RemoteImpactChannel);
		// GetSystems can wait for streaming in UE 5.9. Never enter it on a
		// cold asynchronous load. Use the original pooled system immediately.
		auto* Islands = Cast<UNiagaraDataChannel_Islands>(Channel.Get());
		if (!IsValid(Islands) || !Islands->IsValid() || IsAsyncLoading() || Scale <= 0.f ||
			!FMath::IsFinite(Opacity) || !MatchesImpactLayout(Islands->GetVariables())) return false;
		const auto Systems = Islands->GetSystems();
		if (Systems.Num() != 1 || !IsValid(Systems[0]) || !Systems[0]->IsReadyToRun() ||
			!Systems[0]->HasAnyGPUEmitters()) return false;
		// Island routing is per position. The handler reads all events in its
		// bounds together. CPU spawning and GPU particles both need the payload.
		auto* Writer = UNiagaraDataChannelLibrary::WriteToNiagaraDataChannel(&World, &Channel,
			FNiagaraDataChannelSearchParameters(Position), 1, false, true, true, TEXT("ProjectJ.Impact"));
		if (!Writer) return false;
		if (!Normal.Normalize()) Normal = FVector::UpVector;
		Writer->WritePosition(TEXT("Position"), 0, Position);
		Writer->WriteVector(TEXT("Normal"), 0, Normal);
		Writer->WriteFloat(TEXT("Scale"), 0, Scale);
		Writer->WriteFloat(TEXT("Opacity"), 0, Opacity);
		return true;
	}

	bool IsPlayerFeedback(const APawn* Pawn)
	{
		return IsValid(Pawn) && (Pawn->IsLocallyViewed() ||
			(Pawn->GetController<APlayerController>() && Pawn->IsLocallyControlled()));
	}

	ENCPoolMethod ResolveImpactPoolMethod()
	{
		static const IConsoleVariable* Var = nullptr;
		if (!Var) { Var = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.Combat.Presentation.Pool")); }
		return (!Var || Var->GetInt() != 0) ? ENCPoolMethod::AutoRelease : ENCPoolMethod::None;
	}

	float ResolveRemoteImpactOpacityScale()
	{
		static const IConsoleVariable* Var = nullptr;
		if (!Var) { Var = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.Combat.Presentation.OtherPlayerOpacityScale")); }
		return Var ? FMath::Clamp(Var->GetFloat(), 0.0f, 1.0f) : 1.0f;
	}
}

bool UProject_JGameplayCue_BudgetedImpact::OnExecute_Implementation(AActor* Target, const FGameplayCueParameters& Parameters) const
{
	UWorld* World = IsValid(Target) ? Target->GetWorld() : nullptr;
	if (!World || World->bIsTearingDown || World->GetNetMode() == NM_DedicatedServer || Parameters.Location.ContainsNaN()) return false;
	const AActor* InstigatorActor = Parameters.Instigator.Get();
	const EProject_JCombatAudioGroup Group = Project_J::Audio::ClassifyActorAudioGroup(InstigatorActor, false);
	bool bShown = false;
	if (ImpactEffect && FApp::CanEverRender() && !Parameters.Normal.ContainsNaN() && FMath::IsFinite(EffectScale))
	{
		const bool bLocalFeedback = IsPlayerFeedback(Cast<APawn>(Target));
		const bool bDirectAdmit = bLocalFeedback || Group == EProject_JCombatAudioGroup::LocalPlayer ||
			Group == EProject_JCombatAudioGroup::BossSFX;
		auto* Budget = bDirectAdmit ? nullptr : World->GetSubsystem<UProject_JPresentationBudgetSubsystem>();
		if (bDirectAdmit || (Budget && IsValid(InstigatorActor) &&
			Budget->TryAcquireOneShot(InstigatorActor->FindComponentByClass<UProject_JCombatPresentationComponent>())))
		{
			const FRotator Orientation = Parameters.Normal.IsNearlyZero() ? FRotator::ZeroRotator :
				FRotationMatrix::MakeFromZ(Parameters.Normal).Rotator();
			const bool bApplyRemoteOpacity = !bLocalFeedback && Group == EProject_JCombatAudioGroup::OtherPlayerSFX;
			static const FNiagaraVariableBase OpacityParam(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.OpacityScale"));
			// Pool reuse does not reset User.OpacityScale; always restore authored opacity for local/boss impacts.
			const auto AuthoredOpacity = ImpactEffect->GetExposedParameters().GetParameterOptionalValue<float>(OpacityParam);
			// World-space impacts do not have an attachment for Niagara's local-view
			// check. Capture the real player/observer link before pre-culling. An AI
			// controller alone never grants this exemption.
			const APawn* Source = Cast<APawn>(InstigatorActor);
			if (!Source && IsValid(InstigatorActor)) Source = InstigatorActor->GetInstigator();
			FFXSystemSpawnParameters Spawn;
			Spawn.WorldContextObject = Target;
			Spawn.SystemTemplate = ImpactEffect;
			Spawn.Location = Parameters.Location;
			Spawn.Rotation = Orientation;
			Spawn.Scale = FVector(EffectScale);
			Spawn.bAutoDestroy = true;
			Spawn.bAutoActivate = false;
			Spawn.PoolingMethod = ToPSCPoolMethod(ResolveImpactPoolMethod());
			Spawn.bPreCullCheck = true;
			Spawn.bIsPlayerEffect = bLocalFeedback || IsPlayerFeedback(Source);
			const float OpacityScale = bApplyRemoteOpacity ? ResolveRemoteImpactOpacityScale() : 1.0f;
			const float Opacity = AuthoredOpacity.Get(1.f) * OpacityScale;
			bShown = !bDirectAdmit && bApplyRemoteOpacity && !Spawn.bIsPlayerEffect &&
				World->GetNetMode() == NM_Client && IsValid(RemoteImpactChannel) &&
				CVarRemoteImpactChannel.GetValueOnGameThread() != 0 &&
				TryWriteImpact(*World, *RemoteImpactChannel, Parameters.Location, Parameters.Normal, EffectScale, Opacity);
			UNiagaraComponent* Spawned = bShown ? nullptr : UNiagaraFunctionLibrary::SpawnSystemAtLocationWithParams(Spawn);
			if (IsValid(Spawned))
			{
				// A pooled component may have been used by a different player or view.
				Spawned->SetForceLocalPlayerEffect(Spawn.bIsPlayerEffect);
				if (AuthoredOpacity.IsSet())
				{
					Spawned->SetVariableFloat(OpacityParam.GetName(), Opacity);
				}
				Spawned->Activate(true);
				bShown = true;
			}
		}
	}
	const bool bPlayed = ImpactSound && Project_J::Audio::PlayBudgetedAtLocation(Target, ImpactSound, Parameters.Location, Group);
	UE_LOG(LogAudio, Verbose, TEXT("ProjectJ impact cue=%s sound=%s group=%d admitted=%d"), *GameplayCueTag.ToString(),
		*GetNameSafe(ImpactSound), static_cast<int32>(Group), bPlayed);
	return bPlayed || bShown;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectJImpactChannelTest, "ProjectJ.Crowd.ImpactChannel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProjectJImpactChannelTest::RunTest(const FString&)
{
	TArray<FNiagaraDataChannelVariable> Fields;
	const auto Add = [&](FName Name, const FNiagaraTypeDefinition& Type)
	{
		auto& Field = Fields.AddDefaulted_GetRef();
		Field.SetName(Name);
		Field.SetType(Type);
	};
	Add(TEXT("Normal"), FNiagaraTypeDefinition::GetVec3Def());
	Add(TEXT("Position"), FNiagaraTypeDefinition::GetPositionDef());
	Add(TEXT("Opacity"), FNiagaraTypeDefinition::GetFloatDef());
	TestFalse(TEXT("Missing scale falls back"), MatchesImpactLayout(Fields));
	Add(TEXT("Scale"), FNiagaraTypeDefinition::GetFloatDef());
	TestTrue(TEXT("Named handler inputs can be reordered"), MatchesImpactLayout(Fields));
	Fields[1].SetType(FNiagaraTypeDefinition::GetVec3Def());
	TestFalse(TEXT("Position must preserve large-world coordinates"), MatchesImpactLayout(Fields));
	return true;
}
#endif
