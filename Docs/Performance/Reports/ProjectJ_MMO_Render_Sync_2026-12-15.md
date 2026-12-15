# 200인 혼합 전투의 GPU 가림 결과 대기와 렌더 동기화

[앞선 분석](ProjectJ_MMO_Task_Insights_2026-12-15.md)의 PerfDec240에서 가림 결과 대기 한 번이 40.663ms였다. 그 뒤 평가 우선순위가 바뀌었다. 당시 값은 현재 기본 동작과의 A/B 기준으로 사용하지 않는다.

## 계측

- UE 5.9 Windows Development Editor, D3D12, Ryzen 7 9800X3D, Radeon RX 9070 XT. 실제 RHI 오프스크린 1920×1080, 루프백 클라이언트 둘, 198명은 AI다. 플레이어 200명·NPC 시전자 32기·활성 효과 128개 이상이 겹친 프레임만 비교한다.
- [Epic의 가시성 설정](https://dev.epicgames.com/documentation/unreal-engine/visibility-and-occlusion-culling-reference-in-unreal-engine)과 설치 엔진의 SceneVisibility.cpp, SceneOcclusion.cpp, D3D12Query.cpp, D3D12Submission.cpp, RHICommandList.cpp를 대조했다. 가림을 유지하고 이전 결과를 한 프레임 더 재사용하지 않는다. 기본값은 가림 버퍼 1, 하드웨어 쿼리 켬, HZB 가림 0, 병렬 명령 변환 켬, 변환 완료 후 즉시 순서대로 제출이다.
- FGPUOcclusionParallel::AddPrimitives에서 마지막 쿼리를 읽을 때 D3D12의 CPU 가시 동기화 지점이 미완료면 대기한다. 그래픽 큐 ViewOcclusionTests, 워커의 가림 → RHI 결과 → SyncPoint_Wait 중첩, RT WaitForVisibilityTasks 안의 대기와 RHI 대기를 별도로 집계한다. GT 프레임마다 시간축을 자르고 겹치는 구간은 합집합으로 한 번만 센다. 시간 교집합으로 GPU 펜스 ID나 스레드를 깨운 원인을 단정하지 않는다.
- PerfDec283은 현재 기본 정책을 계측했다. 44프레임에서 평가와 완료 10,208쌍의 직접 선행 관계를 확인했다. GPU의 가림 구간은 프레임당 평균 0.209ms, P95 0.258ms다. 워커의 결과 대기는 한 번 1.686ms였고 그중 RT 가시성 대기와 겹친 시간은 0.562ms, RHI 대기까지 동시에 겹친 시간은 0ms다. RT·RHI의 전체 대기 평균 12.388 / 12.209ms를 가림 판정의 절감 여지로 해석하지 않는다.

## 재현과 판정

```powershell
$case = 'PerfDec283'
$path = "Saved/Validation/GroupD_20260910/$case"
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName $case -Port 18783 -ClientCount 2 -ServerPerformanceThreads -NoTrace -Animation -RenderedCrowd -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster -IrisCSV -RenderedEffectsQuality 3 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0 -RenderedDeliveryTiming -RenderedNoScreenshots -RenderedHeight 1080 -RenderedMixedCombat -RenderedCrowdWork -1 -RenderedAirInput Original -RenderedEvaluationPriority Dense -RenderedTranslateLimit Baseline -RenderedEvaluationOwners -RenderedTaskTrace -RenderedGpuTrace
./Scripts/Validation/Export-CombatTasks.ps1 -RunRoot $path
./Scripts/Validation/Export-CombatTasks.ps1 -RunRoot $path -WorkerWaitsOnly
python -B Scripts/Validation/Summarize-CombatTasks.py $path --worker-waits
```

실행명과 포트는 매번 새로 정한다. 시간 비교에서는 마지막 세 추적·소유자 인자를 빼고 같은 바이너리에서 순서를 뒤집어 반복한다. `-RenderedTranslateLimit Baseline`은 기본 한도 256을 조회한다. 64는 변환 작업을 더 일찍 마칠 수 있는 대신 제출 횟수가 늘 수 있고, 1024는 작업 수를 줄이는 대신 일부 명령을 더 오래 묶을 수 있다. 설정은 렌더 관찰자에만 전달한다. `Compare-MixedClient.py --axis renderedTranslateLimit`에서 실제 설정, 명세, 애니메이션 작업 수, 장비·포즈·가시 인원, 다른 단계와 서버 지표까지 대조한다. 개선이 반복되지 않거나 주요 비용을 다른 곳으로 옮기면 기본값을 유지한다.
