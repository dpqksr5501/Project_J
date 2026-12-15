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
