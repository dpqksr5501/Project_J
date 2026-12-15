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

## 과거 급증과 현재 기준의 구분

PerfDec240의 원본 SHA-256과 태스크·워커·CPU 내보내기의 압축 해제 해시를 확인했다. 별도로 그래픽 큐의 `ViewOcclusionTests`와 82.045~82.195초 구간의 GPU·제출·인터럽트 타이머를 추출했다. 기존 시각과 같은 초 단위다.

| 구간 | 관측 |
|---|---|
| 82.098214~82.098500 | 그래픽 큐의 GPUSkinCache 범위다. 그 다음 깊이 2 표식은 82.152170초에 나타난다. |
| 82.098220~82.152206 | 컴퓨트 큐의 GPUSkinCache 범위가 53.986ms에 걸쳐 있다. 두 GPU 큐 모두 82.108~82.145초에 새로 시작한 범위가 없다. 같은 시간 제출 스레드에는 ExecuteCommandList 101개가 시작했다. |
| 82.116855~82.157518 | 워커의 가림 결과 대기다. RT 가시성 대기는 82.118125초, RHI 대기는 82.119667초에 시작했다. 셋이 약 37.851ms 겹쳤다. |
| 82.149326~82.166181 | GT 9198의 `Sync_RenderingThread` 안에 `GameThreadWaitForTask`가 16.856ms 걸렸다. 앞선 세 구간과 동시에 겹친 시간은 8.192ms다. |
| 82.157073~82.157319 | 이 시간에 관측된 그래픽 큐의 가림 연산은 0.246ms다. 종료 후 0.199ms 뒤 워커 대기가 끝났다. |

GT는 동기화 중 다른 작업을 처리할 수 있어 위 구간을 전부 CPU 유휴 시간으로 세지 않는다. 240차의 40프레임에서 해당 GT 구간은 평균 0.677ms, P95 1.4185ms, 최대 16.856ms다. 네 구간의 교집합은 평균 0.205ms, P95 0ms, 최대 8.192ms다. 283차의 44프레임에서는 같은 GT 구간과 네 구간의 교집합 모두 관측되지 않았다.

GPU 범위에는 큐의 유휴·동기화 구간도 포함될 수 있다. 53.986ms 전부를 스키닝 연산으로 계산하거나 CPU 제출과 GPU 범위를 펜스 단위로 대응시키지 않았다. 하드웨어 실행·드라이버 제출·스케줄링의 개별 비중은 미확인이다. 240차의 40프레임에서 워커 가림 결과와 RT 가시성 대기의 교집합은 평균 1.541ms이고 RHI 대기까지 포함한 교집합은 1.284ms다. 283차는 각각 0.013ms와 0ms다. 283차 RT의 WorldTick 표식 안에서 대기는 평균 9.900ms였고 그중 RHI 대기와 5.312ms가 겹쳤다. 두 실행의 코드와 부하 시점이 달라 정책 효과로 귀속하지 않는다.

## 명령 변환 한도 비교

실행당 평균과 P95를 각각 같은 비중으로 평균했다. 단위는 ms다. 284→285→286→287→288→289차로 진행했다. 두 비교가 같은 기준 실행을 공유한다. 모든 혼합 프레임의 평가 작업은 232개다.

| 한도와 실행 | 혼합 프레임 수 | 혼합 평균 / P95 | GT / RT / RHI / GPU 평균 | RT / RHI P95 | 이동 전체 가시성 대기 / 프레임 평균 | 33.33ms 초과 |
|---|---:|---|---|---|---|---:|
| 기본 256 · 284, 289 | 89 | 22.770 / 27.555 | 22.728 / 11.267 / 10.291 / 8.156 | 13.866 / 11.706 | 2.490 / 14.028 | 1 |
| 64 · 285, 288 | 85 | 23.446 / 29.224 | 23.333 / 11.482 / 10.531 / 8.200 | 13.653 / 11.423 | 2.477 / 14.318 | 2 |
| 1024 · 286, 287 | 85 | 23.591 / 29.749 | 23.520 / 11.476 / 10.428 / 8.133 | 14.458 / 11.797 | 2.403 / 14.453 | 2 |

64는 RT·RHI P95가 두 쌍에서 줄었으나 혼합 평균은 +0.961 / +0.392ms, P95는 +0.395 / +2.942ms다. 1024는 혼합 평균 +0.001 / +1.641ms, P95 −1.050 / +5.437ms다. 양쪽 모두 이동 프레임 평균은 두 쌍에서 늘었다. 서버 P95는 약 34ms로 비슷했고 원격 최대 수신 경과 시간 P95는 기본 239.825, 64에서 248.120, 1024에서 251.543ms였다. 두 한도 모두 기본값으로 채택하지 않는다.

```powershell
$base = 'Saved/Validation/GroupD_20260910'
$small = 284,285,288,289 | ForEach-Object { "$base/PerfDec$_" }
$large = 284,286,287,289 | ForEach-Object { "$base/PerfDec$_" }
python -B Scripts/Validation/Compare-MixedClient.py --axis renderedTranslateLimit @small
python -B Scripts/Validation/Compare-MixedClient.py --axis renderedTranslateLimit @large
```

## HZB 비교 방법

한도를 기본으로 유지하고 `-RenderedOcclusionMethod Inherit`과 `HZB`를 비교한다. 전자는 하드웨어 쿼리 모드인 r.HZBOcclusion 0, 후자는 플랫폼 지원 여부를 존중하는 r.HZBOcclusion 1을 확인한다. HZB는 보수적으로 더 많은 항목을 표시할 수 있고 SceneOcclusion.cpp의 MapResults에서 이전 프레임의 텍스처 읽기를 기다릴 수 있다. 이동·점프·공격은 전체 단계별로 CSV를 각각 맞춘다. RT의 가시성 대기와 GPUQuery 유휴 시간은 별도 열로 남겨 대기가 옮겨 갔는지 확인한다. 전체 단계에는 동시 공격 구간 전후가 포함된다.

## HZB 결과와 최종 판단

290→291→292→293차 순서로 실행했다. 291−290, 292−293 순서로 차이를 계산했다. 각 칸은 실행별 통계 두 개의 산술평균이다. 시간 단위는 ms다.

| 방식 | 혼합 프레임 수 | 혼합 평균 / P95 / 최대의 평균 | GT / RT / RHI / GPU 평균 | RT / RHI P95 | 드로콜 평균 | 33.33ms 초과 |
|---|---:|---|---|---|---:|---:|
| 기본 · 290, 293 | 89 | 22.258 / 27.057 / 31.081 | 22.232 / 11.587 / 10.124 / 8.133 | 13.770 / 11.606 | 5722.0 | 0 |
| HZB · 291, 292 | 88 | 22.633 / 26.479 / 33.136 | 22.509 / 11.700 / 10.254 / 7.962 | 15.290 / 11.400 | 4972.6 | 1 |

GPU 평균은 두 쌍에서 0.143 / 0.198ms 줄었다. 혼합 프레임 평균 차이는 +0.981 / −0.230ms, P95 차이는 +0.491 / −1.648ms로 방향이 갈렸다. 최대는 +3.441 / +0.668ms로 두 쌍 모두 늘었다. 서버 P95는 34.018→34.011ms, 원격 최대 수신 경과 시간 P95는 245.911→232.884ms다.

| 전체 단계 | RT 가시성 대기 평균 | RT GPUQuery 유휴 평균 | RT 평균 | RHI 평균 | 프레임 평균 |
|---|---|---|---|---|---|
| 이동·회전 | 2.473→0.006 | 0→3.866 | 13.623→11.001 | 6.565→6.640 | 14.048→15.199 |
| 점프·착지 | 2.563→0.009 | 0→4.096 | 14.212→11.296 | 6.908→6.969 | 14.555→15.567 |
| 공격 전후 포함 | 2.272→0.009 | 0→4.205 | 13.250→11.174 | 7.029→7.375 | 14.254→16.239 |

가시성 대기가 줄어든 동시에 GPUQuery 유휴가 생겼다. 이 두 카운터를 합산해 프레임 비용으로 환산하지 않았다. 별도로 잘라 본 이동 구간 P95는 15.213→16.841ms, 공격 후 회복 구간 P95는 14.437→17.238ms다. 이동은 +1.116 / +2.139ms, 회복은 +3.436 / +2.166ms로 두 쌍 모두 느려졌다. HZB를 기본으로 적용하지 않는다.

```powershell
$base = 'Saved/Validation/GroupD_20260910'
$hzb = 290..293 | ForEach-Object { "$base/PerfDec$_" }
python -B Scripts/Validation/Compare-MixedClient.py --axis renderedOcclusionMethod @hzb
```

**결론**은 기존 하드웨어 쿼리와 변환 한도 256 유지다. 세 후보 모두 클라이언트 프레임 개선을 재현하지 못했다. 추가한 GPU 추적과 설정 비교는 명시적으로 선택한 검증 실행에만 사용한다. 가림 결과를 더 오래 재사용하거나 가림을 끄는 방식은 가시성 조건이 바뀌므로 적용하지 않았다. 현재 기준에서 GT 평균은 프레임 간격과 매우 가깝다. 다음 조사에서는 평상시 GT에서 프레임을 만드는 작업과 급증 시 D3D12 제출 이후 GPU 실행까지의 공백을 구분한다. 드라이버·GPU 큐별 원인과 장시간 재발 빈도는 아직 모른다.

## 검증과 보관

- 직접 UBT로 Editor를 빌드하고 추적 1회와 무추적 비교 10회를 마쳤다. [실행별 36개 지표](Data/ProjectJ_Render_Sync_Statistics_2026-12-15.csv)에 표본 수·평균·최소·최대·중앙값·P95·P99를 기록했다. 무추적 혼합 436프레임 모두 평가 작업이 232개였다. 인원·장비·포즈 지표를 대조했다. 픽셀 일치, 다른 GPU, 패키지 빌드, 별도 기기 200대는 검증하지 않았다.
- `python -B -m unittest discover -s Scripts/Tests`에서 144개가 통과했다. GT 동기화 안팎의 동명 이벤트, 다른 스레드, CPU 유휴 구분, 프레임 경계 절단과 중첩 제거를 검사했다. 중앙의 240차 자료로 작업 9,280쌍 및 교집합을 다시 계산했다.
- [전체 트레이스 통계](Data/ProjectJ_Trace_Frame_Statistics_2026-12-15.csv)에 283차 게임·렌더 각 228프레임을 추가했다. 240차 추가 내보내기 및 283~293차 원자료 279건은 `Saved/StorageCleanup_20261104/ArchiveStore/INDEX.csv`에 등록했다. 789,315,920바이트에서 중복 재사용·압축 후 중앙 파일 합계는 205,745,385바이트다. 세부 매핑과 검증 기록은 상위 폴더의 `LocalSpace_20261215_RenderSync.jsonl`, `Deduplicated.jsonl`, `Compressed.jsonl`에 있다.
- 기존 실행을 다시 분석할 때는 [중앙 보관 절차](../../Maintenance/Local_Archive_Policy.md)에 따라 INDEX의 `oldPath`에서 해당 실행을 찾고 누락된 입력만 `./Scripts/Maintenance/Restore-LocalArchive.ps1 -OriginalPath <원래 절대 경로>`로 복원한 뒤 위 비교 명령을 사용한다. 283차 `Client1.utrace`와 291차 `Client1/Rendered/frames.csv`를 실제 복원해 SHA-256 일치를 확인하고 검증용 사본을 제거했다.
