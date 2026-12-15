# 200인 혼합 전투 · Unreal Insights 작업 추적

[이전 실측](ProjectJ_MMO_Runtime_Trials_2026-12-15.md) 이후 `5d329742`의 조건을 유지했다. UE 5.9 Development Editor, 1080p, 효과 3, Original, 화면 예산 0, 운영 밀집 상한 해제, 루프백 2개와 AI 198명, NPC 시전자 32기와 활성 FX 128개다. [공식 Task Graph Insights](https://dev.epicgames.com/documentation/unreal-engine/task-graph-insights-in-unreal-engine-5)의 선행·예약·실행·완료 구분과 [애니메이션 최적화](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-optimization-in-unreal-engine)의 GT·워커 구분을 사용했다. 설치 엔진의 TaskTrace.cpp와 SkeletalMeshComponent.cpp에서 실제 이벤트 호출과 의미를 확인했다.

## 재현

[Measure-Network.ps1](../../../Scripts/Validation/Measure-Network.ps1)에 아래 인자를 사용한다. 실행명과 포트는 매번 새로 지정한다. 관찰자만 점프 종료 직전부터 공격 3초까지 파일을 소유한다. `-NoTrace`는 전체 시동·서버·두 번째 클라이언트의 장시간 추적을 제외한다.

```powershell
$run = 'CombatTraceExample'
$path = "Saved/Validation/GroupD_20260910/$run"
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName $run -Port 18890 -ClientCount 2 -ServerPerformanceThreads -NoTrace -Animation -RenderedCrowd -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster -IrisCSV -RenderedEffectsQuality 3 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0 -RenderedDeliveryTiming -RenderedNoScreenshots -RenderedHeight 1080 -RenderedMixedCombat -RenderedCrowdWork -1 -RenderedAirInput Original -RenderedEvaluationOwners -RenderedTaskTrace
pwsh -NoProfile -File Scripts/Validation/Export-CombatTasks.ps1 -RunRoot $path
python -B Scripts/Validation/Summarize-CombatTasks.py $path
```

[내보내기](../../../Scripts/Validation/Export-CombatTasks.ps1)는 UnrealInsights.exe로 CPU 스레드·타이머·세 스레드의 타이밍을 추출하고, 에디터 전용 TraceAnalysis 명령렛으로 같은 파일의 TaskTrace 원본과 메시 표식을 내보낸다. [요약기](../../../Scripts/Validation/Summarize-CombatTasks.py)가 해시, 기존 CSV 검증, 같은 프레임의 실제 가시 인원·시전자·효과, 역할, 고유 메시, 작업 재사용과 시작·종료 순서를 확인한다. 메시 키는 실행 내부에서만 유효하다. 워커는 소유자 객체에 접근하지 않는다. CPU 대기는 WaitForTasks와 FTaskBase::WaitImpl_StateChangeEvent_WaitFor 구간의 합집합이다. 엔진의 모든 잠금이나 OS 비실행 시간을 뜻하지 않는다. TaskTrace 대기는 개별 대상 ID 목록의 대기 구간이며 내부 작업 실행과 중첩 가능하다. 두 수치는 더하지 않는다.

## 239·240차

- 239차 73,458,906바이트, 동시 38프레임 25.95 / 34.27 / 58.53ms 평균 / P95 / 최대. GT 표식 8,816개 중 선행 관계 8,813개만 직접 확인했다. 이미 끝난 작업은 엔진의 AddSubsequent가 관계를 기록하지 않을 수 있으나 3건의 정확한 이유는 판정하지 않았다. 이 실행에는 워커 표식이 없어 최종 양방향 검사에 사용하지 않는다.
- 240차 75,306,742바이트, 동시 40프레임 24.43 / 30.59 / 46.17ms. **매 프레임 1 + 199 + 32, 총 9,280쌍 전부** 동일 메시 워커 평가와 GT 완료의 중첩된 작업 ID, 직접 선행 관계까지 일치했다. 로컬 / 원격 / NPC 작업 평균은 0.743 / 0.329 / 0.048ms다. 추적 실행은 성능 채택용으로 사용하지 않는다.

| 240차 구간 | 단위 | 평균 ms | P95 ms | 최대 ms |
|---|---|---:|---:|---:|
| 워커 예약→시작 | 작업 | 0.219 | 1.421 | 3.213 |
| 워커 시작→종료 | 작업 | 0.292 | 0.592 | 5.744 |
| GT 완료 준비→실행 | 작업 | 3.988 | 6.568 | 8.082 |
| GT 완료 실행 | 작업 | 0.0154 | 0.0231 | 1.186 |
| 워커 실행 합계 | GT 프레임 | 67.719 | 115.928 | 121.152 |
| 첫 워커 시작→마지막 종료 | GT 프레임 | 10.630 | 12.268 | 14.342 |
| GT 완료 작업 합계 | GT 프레임 | 3.574 | 4.152 | 6.386 |
| GT CPU 대기 | GT 프레임 | 0.232 | 0.634 | 0.773 |
| RT CPU 대기 | GT 프레임 | 13.761 | 19.243 | 38.231 |
| RHI CPU 대기 | GT 프레임 | 12.791 | 16.024 | 42.216 |

- 9213 프레임에서 원격 작업 11594264는 스레드 15에서 82.5193429~82.5250867초, 완료 11594265는 GT에서 82.5250971~82.5251399초에 실행됐다. GT 대기 82.5245867~82.5251480초와 겹쳤고 마지막 대상 11593426이 82.5251469초에 완료됐다. 관측한 GT TaskTrace 대기 81개 구간 중 이 한 곳에서만 선행 그래프에 해당 애니메이션이 있었다. GT 큐 체류를 GT가 멈춘 시간으로 볼 수 없다.
- 9198 프레임의 GT Frame은 82.1223395~82.1685047초였다. RT의 InitViews → ProcessVisibilityTasks → WaitForVisibilityTasks에서 GraphEvent 11554254를 82.1181221~82.1581837초 기다렸다. RHI는 82.1196670~82.1587751초 동안 WaitForTasks였다. GT는 82.132초에 메시 틱을 실행 중이었다. SceneVisibility.cpp의 DynamicMeshElementsPipe 대기와 일치한다. RT의 615개 대기 구간에서 애니메이션 완료에 이르는 관측된 선행 관계는 없었다. RHI에는 대기 목록 이벤트가 없어 해당 실행을 깨운 정확한 신호를 모른다. OS 수준의 선점과 GPU 펜스 원인도 미확정이다.
- GT 배타 시간 평균은 USkeletalMeshComponent_CompleteParallelAnimationEvaluation 2.847, USkinnedMeshComponent_TickComponent 1.393, 관찰자 1.312, MoverTrajectoryGenerate 1.216, WeaponPresentationComponent 0.894, Bounds_SharedKey 0.549, Bounds_SharedMiss 0.328ms다. 전 추적 범위의 키 생성 12,302회, 공유 미스 5,508회, 재사용 356회다. 239차도 준비된 지상 예측 13,712회와 고정 운동 조기 완료 71회였다. 240차는 각 14,061 / 69회였다.
- 직접 UBT 성공, 내보내기·분석 성공, Python 태스크 검사 2건과 군중 검사 38건 통과. 분석 자료는 원래 실행명 아래 Saved에만 보관한다.

## 실험 채택 조건

동일 바이너리에서 추적과 소유자 계측을 끄고 A/B, B/A, A/B로 대조한다. 동시 인원·시야·역할·공격·장비·포즈·이동 경로를 유지한다. 목표 비용, 혼합 프레임, 이륙과 착지, RT·RHI·GPU, 서버 및 원격 수신을 같이 판정한다. 일관된 이득이 없거나 주요 지표의 반복 악화가 있으면 기본 동작을 유지한다.

## 241~246차 · 반복 요청이 있을 때만 공유하는 후보를 기각

기존 1은 동일 포즈의 파츠들이 물리 바운드를 공유하려면 매번 본과 물리 값을 대조하고 미스 때 원본 계산 전후로 재검증한다. 실험값 2는 리더별로 마지막 요청 프레임과 두 번째 요청을 받은 프레임만 기록했다. 현재나 직전 프레임의 반복 요청이 없는 동안 첫 요청은 엔진에서 직접 계산했다. 프레임 사이에 바운드 값을 재사용하지 않았다. 직접 UBT 성공, MMOTaskBounds1 회귀 184건 통과. 아래 시간은 ms이고 바운드는 GT에서 리더가 유효한 파츠의 로컬·월드 캐시 미스 구간이다.

| 순서 | 정책 | 프레임 수 | 바운드 평균 | 혼합 평균 / P95 / 최대 | GT 평균 / P95 | RT / RHI / GPU 평균 | 이륙 / 착지 P95 | 33.33ms 초과 |
|---|---|---|---|---|---|---|---|---|
| 241 | 1 | 40 | 0.956 | 24.860 / 34.427 / 59.430 | 23.595 / 30.352 | 14.240 / 10.645 / 8.290 | 22.791 / 27.890 | 3 |
| 242 | 2 | 39 | 0.787 | 24.532 / 30.805 / 38.414 | 24.309 / 30.863 | 14.782 / 11.015 / 8.187 | 21.979 / 26.122 | 1 |
| 243 | 2 | 39 | 0.732 | 25.694 / 33.674 / 33.873 | 25.418 / 33.812 | 14.637 / 11.224 / 8.172 | 21.748 / 25.476 | 2 |
| 244 | 1 | 39 | 1.009 | 25.248 / 32.688 / 32.932 | 25.145 / 33.452 | 13.321 / 11.096 / 8.181 | 25.657 / 27.453 | 0 |
| 245 | 1 | 40 | 0.957 | 25.636 / 32.971 / 53.621 | 24.683 / 31.587 | 15.697 / 11.271 / 8.241 | 26.440 / 26.850 | 2 |
| 246 | 2 | 45 | 0.709 | 22.261 / 26.856 / 29.471 | 22.083 / 26.519 | 12.926 / 10.133 / 8.165 | 22.172 / 25.833 | 0 |

- 동일 실행 파일로 순서를 반전했다. 각 쌍의 후보−기준 바운드 비용은 −0.169 / −0.277 / −0.247ms다. GT 평균은 +0.714 / +0.274 / −2.600ms, RT 평균은 +0.542 / +1.316 / −2.771ms다. 마지막 쌍에서는 이동 평균도 2.114ms 줄었다. 국소 이득만으로 프레임 개선을 확정할 수 없어 수요 기록, 실험값 2와 전용 회귀 코드를 제거했다.
- 전부 실측 232개, 직접 몸체·시야·몸체 LOD0·장비·Cloth 시뮬레이션 각 200, Nanite 파츠 1,600, 기존 원격 Cloth 감소 199, 게임플레이 1과 원격 시각 포즈 199, 포즈 보류·로컬 Cloth 제작 불일치·compact 불일치 0이었다. 화면 캡처 없이 수집한 카운터로 픽셀 일치를 보증하지 않는다.
- [비교 도구](../../../Scripts/Validation/Compare-MixedClient.py)는 두 쌍 이상과 순서 반전, 서로 다른 실행명, 같은 바이너리·설정·소스 목록, 추적 비활성, 실제 혼합 프레임과 인원 분포를 확인한다. 중앙값은 각 쌍의 차이를 먼저 계산한다. 표의 P95는 실행별로 짧은 혼합 구간을 집계한 값이다. 241~246은 보존된 실행을 대상으로만 분석할 수 있다.

```powershell
$roots = 241..246 | ForEach-Object { "Saved/Validation/GroupD_20260910/PerfDec$_" }
python -B Scripts/Validation/Compare-MixedClient.py --axis renderedBoundsReuse @roots
```

## 엔진 기본 계산과 분리 비교

247차부터는 동일한 실행 인자에서 `-RenderedEvaluationOwners -RenderedTaskTrace`를 빼고 관찰자에만 `-RenderedBoundsReuse 1` 또는 `-RenderedBoundsReuse 0`을 준다. 실제 콘솔 적용값을 검사한다. 0은 엔진 기본 물리 바운드를 사용하며 네이티브 로컬·월드 캐시, Nanite와 애니메이션 정책을 유지한다. 두 경로의 공통 CSV 구간은 GT에서 캐시가 무효인 파츠의 정책 검사 직전부터 반환까지로 넓혔다. 앞 표와 절대 비용을 직접 비교하지 않는다.

| 순서 | 정책 | 프레임 수 | 바운드 평균 | 혼합 평균 / P95 / 최대 | GT 평균 / P95 | RT / RHI / GPU 평균 | 이륙 / 착지 P95 | 33.33ms 초과 |
|---|---|---|---|---|---|---|---|---|
| 247 | 1 | 37 | 0.993 | 25.525 / 30.103 / 31.104 | 25.246 / 29.120 | 13.594 / 11.039 / 8.214 | 29.551 / 27.788 | 0 |
| 248 | 0 | 38 | 0.746 | 26.196 / 35.534 / 57.378 | 24.820 / 31.411 | 16.356 / 12.341 / 8.341 | 23.822 / 23.470 | 4 |
| 249 | 0 | 40 | 0.748 | 25.627 / 33.326 / 48.097 | 24.554 / 32.319 | 17.052 / 12.329 / 8.500 | 23.753 / 25.429 | 2 |
| 250 | 1 | 42 | 0.988 | 24.123 / 30.221 / 31.443 | 23.715 / 29.825 | 14.676 / 11.136 / 8.157 | 20.998 / 22.865 | 0 |
| 251 | 1 | 40 | 0.987 | 25.188 / 30.111 / 36.607 | 24.741 / 30.893 | 14.933 / 11.105 / 8.233 | 20.974 / 23.948 | 2 |
| 252 | 0 | 39 | 0.780 | 25.137 / 32.031 / 35.945 | 24.950 / 29.856 | 14.520 / 11.310 / 8.206 | 23.428 / 24.568 | 1 |

- 247~252 차이의 중앙값은 바운드 −0.240ms, 혼합 평균 +0.671ms, P95 +3.105ms, RT P95 +7.828ms, 원격 수신 최대 age의 P95 +18.873ms다. 혼합 P95와 RT P95, 수신 P95가 세 쌍 모두 증가했다. 카운터 조건은 앞 표와 같았다. 바운드 외 변화의 인과는 불확실하지만 사용자 체감 개선이 없어 기본 1을 유지했다.

## 240차 워커 대기와 가시성 작업 추가 대조

기존 내보내기의 해시를 검증한 뒤 같은 트레이스로 다음을 한 번 더 실행한다. 기존 파일을 덮어쓰지 않는다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Export-CombatTasks.ps1 -RunRoot $path -WorkerWaitsOnly
python -B Scripts/Validation/Summarize-CombatTasks.py $path --worker-waits
```

- 실행에 참여한 19개 워커에서 평가 작업 시작과 종료 사이에 겹친 TaskTrace 대기와 선택한 CPU 대기 타이머가 각각 0 / 9,280건이다. 내보낸 타이머는 ParallelFor.Wait, Tasks::Wait, WaitForTasks, WaitUntilTasksComplete, FTaskBase::WaitImpl_StateChangeEvent_WaitFor, SyncPoint_Wait, GPU 가림 쿼리 및 RHI 결과 대기다. 같은 스레드에서 겹친 구간을 합치고 작업 구간과 교차시켰다. OS 선점은 이 집계에 포함되지 않는다.
- 가시성 작업에서는 13건의 SyncPoint_Wait를 확인했다. 모든 워커의 해당 시간 구간을 합쳐 GT 프레임별로 자르면 평균 1.876 / P95 6.059 / 최대 35.178ms다. 가장 긴 원본 구간은 GT 프레임 경계를 넘는다. 아래는 동일한 9198 프레임 주변의 절대 추적 시각이다.

| 초 | 관측한 실행 |
|---|---|
| 82.1168498~82.1578304 | 워커 6의 OcclusionCullPipe 11554269. 내부 GPUBound_WaitingForGPUForOcclusionQueries_SeeGPUTrack → RHIGetRenderQueryResult_GPU_Wait → SyncPoint_Wait는 82.1168547~82.1575179로 40.663ms다. |
| 82.1578120 | 같은 워커가 앞 작업 안에서 RelevancePipe 11555946을 발행했다. |
| 82.1580542~82.1580622 | 워커 9의 RelevancePipe 11556021 안에서 ComputeRelevance 작업 11556025를 발행했다. 두 RelevancePipe의 직접 선행 간선은 미확인이다. |
| 82.1580913~82.1581718 | 워커 15가 11556025를 실행하고 RT의 목표 GraphEvent 11554254를 완료했다. 이 이벤트에서 이어진 11554332가 RT 대기 끝 2.0µs 뒤 시작됐다. |
| 82.1581770~82.1587561 | 11556025 → 11554251 → 11554245 → FinalizeRelevance 11554263 → 11554188 → FRDGBuilder::AddCommandListSetupTask 11554277은 기록된 선행 관계다. 마지막 작업이 워커 18에서 11554275를 발행했다. |
| 82.1587647~82.1587768 | 11554275의 후속 작업 11554287 안에서 워커 18이 11556068을 큐에 넣었다. RHI 대기 종료 82.1587751에서 1.7µs 뒤 시작된 첫 작업이다. |

CPU에서 GPU 가림 결과를 기다린 위치는 확인했다. GPU 자체의 처리 시간, 제출 지연, 운영체제 스케줄링의 기여율과 RHI를 깨운 신호는 분리할 수 없다. [엔진 가시성 설정](https://dev.epicgames.com/documentation/en-us/unreal-engine/visibility-and-occlusion-culling-reference-in-unreal-engine)과 설치 소스 SceneVisibility.cpp를 함께 확인했다. 가림 판정과 결과를 적용하는 프레임은 그대로 뒀다.
