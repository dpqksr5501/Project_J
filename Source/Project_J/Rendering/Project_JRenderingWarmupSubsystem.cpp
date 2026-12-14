#include "Rendering/Project_JRenderingWarmupSubsystem.h"
#include "MaterialDomain.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "LocalVertexFactory.h"
#include "PSOPrecacheMaterial.h"
#include "Misc/App.h"
#if WITH_EDITOR
#include "Engine/AssetManager.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "Misc/ConfigCacheIni.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#endif

namespace
{
TAutoConsoleVariable<int32> CVarDefaultLightFunction(TEXT("ProjectJ.Rendering.PrecacheDefaultLightFunction"), 1,
    TEXT("Request engine default light-function PSOs at game-instance initialization. Set to 0 before startup for comparison."));
}

#if WITH_EDITOR
void UProject_JRenderingWarmupSubsystem::PrepareEditorClient(UGameInstance* Instance)
{
    if (Instance != GetGameInstance()) return;
    FWorldDelegates::OnStartGameInstance.RemoveAll(this);
    // This is a cold, direct editor -game connection, before gameplay frames.
    // Do not move a blocking editor graph rebuild into PIE, travel or a cooked build.
    const FWorldContext* Context = Instance->GetWorldContext();
    const auto* Stream = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectJ.World.StreamSharedPlayer"));
    if (!Context || !Context->PendingNetGame || !Stream || Stream->GetInt() == 0) return;
    TArray<FSoftObjectPath> Assets;
    for (const TCHAR* Key : {TEXT("SharedRig"), TEXT("GroundChooser")})
    {
        FString Path;
        if (!GConfig->GetString(TEXT("ProjectJ.EditorNetworkStartup"), Key, Path, GEngineIni)) continue;
        const FSoftObjectPath Asset(Path);
        if (Asset.IsValid() && !Asset.ResolveObject()) Assets.AddUnique(Asset);
    }
    if (Assets.IsEmpty()) return;
    TRACE_CPUPROFILER_EVENT_SCOPE(ProjectJ_EditorClientLocomotionStartup);
    const double Start = FPlatformTime::Seconds();
    EditorLocomotion = UAssetManager::GetStreamableManager().RequestSyncLoad(Assets);
    for (const auto& Asset : Assets)
    {
        if (!Asset.ResolveObject()) UE_LOG(LogStreaming, Warning, TEXT("ProjectJ failed to prepare %s"), *Asset.ToString());
    }
    UE_LOG(LogStreaming, Display, TEXT("ProjectJ EditorClientLocomotion requested=%d duration_ms=%.2f"),
        Assets.Num(), (FPlatformTime::Seconds() - Start) * 1000.);
}

void UProject_JRenderingWarmupSubsystem::Deinitialize()
{
    FWorldDelegates::OnStartGameInstance.RemoveAll(this);
    EditorLocomotion.Reset();
    Super::Deinitialize();
}
#endif

void UProject_JRenderingWarmupSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
#if WITH_EDITOR
    if (!GIsEditor && !IsRunningCommandlet() && !IsRunningDedicatedServer() && FApp::CanEverRender() &&
        !FPlatformProperties::RequiresCookedData() && !GIsRunning)
        FWorldDelegates::OnStartGameInstance.AddUObject(this, &ThisClass::PrepareEditorClient);
#endif
#if UE_WITH_PSO_PRECACHING
    if (!FApp::CanEverRender() || !IsComponentPSOPrecachingEnabled() || !CVarDefaultLightFunction.GetValueOnGameThread()) { return; }
    // UE 5.8 LightComponent only requests material PSOs when an authored light
    // function is assigned. TLV also uses the engine's default light function.
    // Reuse the public engine collector; do not duplicate renderer permutations.
    auto* Material = UMaterial::GetDefaultMaterial(MD_LightFunction);
    if (!Material) { return; }
    Material->ConditionalPostLoad();
    FMaterialInterfacePSOPrecacheParams Params;
    Params.Priority = EPSOPrecachePriority::High;
    Params.MaterialInterface = Material;
    Params.VertexFactoryDataList.Add(&FLocalVertexFactory::StaticType);
    TArray<FMaterialPSOPrecacheRequestID> Requests;
    FGraphEventArray Events;
    PrecacheMaterialPSOs({Params}, Requests, Events);
    // Engine material/PSO caches own request lifetime and deduplicate repeated
    // game instances. No callback captures this subsystem and no join is needed
    // on map teardown. First-frame readiness still needs runtime measurement.
#endif
}
