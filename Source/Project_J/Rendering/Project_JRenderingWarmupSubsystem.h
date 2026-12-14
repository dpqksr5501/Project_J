#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Project_JRenderingWarmupSubsystem.generated.h"

/** Queues engine PSOs. Uncooked direct clients can also prepare editor-only graph data at startup. */
UCLASS()
class UProject_JRenderingWarmupSubsystem final : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
#if WITH_EDITOR
    virtual void Deinitialize() override;
private:
    void PrepareEditorClient(UGameInstance* Instance);
    TSharedPtr<struct FStreamableHandle> EditorLocomotion;
#endif
};
