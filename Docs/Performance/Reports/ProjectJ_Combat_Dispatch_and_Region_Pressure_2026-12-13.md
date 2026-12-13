# 대규모 전투 포즈 평가와 실행 중 영역 재배치 · 2026-12-13

이후 [구역 이동과 장비·수신 검증](ProjectJ_Connected_World_2026-12-13.md)에서 접속을 유지한 구간과 새로운 워커에 합류한 구간을 구별하고 공격 시점의 수신 표본을 추가했다. 아래 표는 이 문서의 실행 시점 기준이다.

[기존 P1 실측과 미완료 조건](ProjectJ_MMO_P1_2026-12-13.md) 이후의 변경이다. 기존 실행과 신규 실행의 조건과 효과를 구별한다. 클라이언트와 서버는 소스·빌드 버전을 일치시키며, 운영 데이터 변경·패키징·배포는 수행하지 않았다.

## 원거리 전투의 업데이트와 평가 분리

이전 P1Adaptive에서 전원 동시 재생 17프레임에 보간 요청은 평균 54.9개였지만 평가 감소는 9.8개였다. 설치한 UE 5.9의 SkeletalMeshComponent.cpp에서 RefreshBoneTransforms는 본·곡선 캐시가 맞지 않으면 다시 평가하며, 보간만 수행하더라도 PostAnimEvaluation의 본 갱신과 부착물 처리가 남는다. 기존 로그에는 캐시가 무효화된 개별 이유가 없어 특정 곡선이나 에셋을 확정 원인으로 지목할 수 없다. [Epic의 애니메이션 최적화 지침](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-optimization-in-unreal-engine)과 실제 엔진 경로를 대조했다.

[프로젝트 메시 컴포넌트](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp)는 업데이트 후에 원격 시각 포즈만 한 프레임 유지할 수 있다. 엔진의 DispatchParallelTickPose가 업데이트 작업과 이벤트 전달을 끝낸다. 다음에는 반드시 본을 재평가한다. 애니메이션 속도, 몽타주 재생 시계, 노티파이, 서버 판정과 루트 모션 요구를 변경하지 않는다. 첫 프레임, LOD 변경, 일시 정지, 큰 프레임 지연, 역할·시점·타깃 보호, 게임플레이 소켓 요청, 긴급 갱신, 기존 외부 스케줄러 소유 시에는 정상 경로를 유지한다. 렌더링한 포즈가 한 프레임 늦어질 수 있어 반복 사용 전 공격 예고와 피격 판독성을 확인해야 한다.

[관찰자 검증기](../../../Scripts/Validation/Measure-Network.ps1)는 몽타주 200개가 동시에 실행될 때 실제 유지 수가 0이거나 보간이 섞이거나 유지와 평가 합계가 200을 넘으면 이 시험을 거부한다. [회귀](../../../Source/Project_JCharacter/Private/Tests/Project_JUpdateOwnershipTests.cpp)는 실제 캐릭터·공격을 사용해 만료된 허가와 새로운 게임플레이 요청을 검사한다.

## 클라이언트 실측과 수신 지연

Entry 맵, UE 5.9 Win64 Development Editor, 오프스크린 1280×720에서 전용 서버와 클라이언트 둘을 한 PC에서 실행했다. 관찰자는 자기 캐릭터와 다른 접속자 한 명, AI 조종 플레이어 캐릭터 198개를 표시한다. 일반 사용자의 밀집 지역 AOI 제한을 푼 시험 조건이다. 전원 표시와 네트워크 전송 상한을 운영 기본값으로 변경하지 않았다.

[수신 기록](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.Receipts.cpp)은 기존 3개 캐릭터 상세 관찰과 같은 기간에 199개의 원격 복제 캐릭터를 각각 집계한다. 추가 RPC는 없다. 관찰자 명단과 점프 단계에서의 바인딩, 식별자, 표본 수, 개별 몽타주 시작을 검사한다. [집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py)는 마지막으로 디코딩된 값의 경과 시간과 새로운 디코딩을 관찰한 시점 사이의 간격을 구분한다. 수신 전 표본은 경과 시간 0으로 바꾸지 않고 따로 센다. 디코딩 일련번호 차이는 패킷 손실을 뜻하지 않는다. 공격 시작 편차는 다음 단계에서 관찰된 첫 몽타주 시각의 최댓값과 최솟값 차이다. 서버 처리 지연이나 왕복 지연을 직접 측정한 수치는 아니다.

두 실행 모두 서버에 `-RenderedFullRoster -ServerPerformanceThreads -IrisCSV -ConnectionBytesPerSecond 500000 -IrisPacketsPerFullSend 16`을 요청했다. 로컬 천 반복 수의 상한은 10이다. 포즈 유지 실행은 `ProjectJ.AnimationBudget.RemotePosePopulation=32`, `ProjectJ.AnimationBudget.RemotePoseHold=1` 조합을 사용했다. 기본값은 둘 다 0이다.

| 실행 | 피벗 이동 ms | 동시 공격 프레임 ms | 게임 스레드 ms | GPU ms | 33.33ms 초과 |
|---|---:|---:|---:|---:|---:|
| P1DispatchControl · 전체 평가 | 20.43 / 22.78 | 55.89 / 70.65 | 51.00 / 73.36 | 9.78 / 13.36 | 11/11 |
| P1Dispatch01 · 한 프레임 유지 | 20.99 / 23.08 | 50.69 / 82.10 | 48.44 / 85.01 | 8.31 / 12.60 | 13/13 |

숫자는 중앙값 / p95다. 캡처와 직후 두 프레임을 제외한 전원 동시 재생 기준이다. 두 실행 모두 비접지 공격 0건이다. 캡처 포함 14프레임과 16프레임을 비교하면 캐릭터 200명 중 실제 평가 관측이 평균 200개에서 143.62개로 줄었다. 원격 유지 평균은 56.38개였고 보간 요청은 없었다. 게임플레이 포즈 요청은 1개, 원격 시각 요청은 199개였다. 궤적 수집의 게임 스레드 구간은 각각 평균 1.75ms와 1.66ms다.

한 번씩 측정한 결과이고 두 집단 모두 p95가 최댓값이다. 재사용 시 중앙값이 낮았지만 가장 느린 프레임은 더 길었다. 30fps에 도달하지 못했으므로 기본 동작은 유지한다. 한 PC의 프로세스 경합과 에디터 영향을 분리하고 동일 카메라에서 게임 스레드의 그래프 업데이트·본 평가·부착물·천 완료 대기를 같은 시간축으로 측정해야 한다. 평균 평가 감소로 최종 프레임 효과를 예측할 수 없다.

| 실행 | 캐릭터별 최대 수신 경과 p95 | 최대 관측 간격 p95 | 250ms 초과 캐릭터 | 첫 수신 전 관측 | 중간 디코딩 미관찰 | 첫 공격 관측 편차 |
|---|---:|---:|---:|---:|---:|---:|
| P1DispatchControl | 222.19ms | 224.21ms | 0/199 | 285 | 269 | 249.14ms |
| P1Dispatch01 | 227.07ms | 229.09ms | 0/199 | 390 | 270 | 236.68ms |

공격 단계 진입 직후 [보간 코드](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Public/Services/NetworkPredictionService_Interpolate.inl)가 출력한 MoverActor 로그에는 100ms를 넘은 늦은 표본이 있다. 가장 큰 시뮬레이션 시각 차이는 대조군 201ms, 유지군 228ms였다. 로그는 약 1초 단위 집계라 단계 경계의 표본이 섞일 수 있다. 점프 구간의 수신 검사와는 시각·대상·계산식이 다르다. 이 두 값만으로 Iris에 원인을 돌릴 수 없다. 후속 시험에서는 공격 순간 동일 연결·캐릭터의 송신 대기, 디코딩, 보간 시각, GT 정지와 서버 틱을 대조한다.

## 원거리 NPC의 전투 표시

[군중 서브시스템](../../../Source/Project_JCharacter/Private/Mass/Project_JAmbientCrowdSubsystem.cpp)은 [엔진의 런타임 변환 공급자](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Engine/UAnimRuntimeTransformProviderDat-?lang=en-US)와 설치 엔진 구현을 기준으로 완료된 공격 포즈를 GPU 인스턴스에 전달한다. 본의 현재·이전 행렬을 유지하고 원본 메시의 렌더링만 교체한다. 몽타주와 그래프는 CPU에서 계속 실행한다. 검증한 원격 NPC의 단일 공격, 동일한 본 구성·LOD와 재질이 필요하다. 장비, 타깃, 피격, 근거리 또는 지원하지 않는 상태에서는 원본으로 돌아간다. 플레이어 장비와 무기 소켓은 바꾸지 않는다.

`ProjectJ.NPC.AmbientCrowd`, `ProjectJ.NPC.CombatCrowd`, `ProjectJ.NPC.CombatCrowdMontage`를 함께 1로 지정한 경우에만 대상이다. 세 번째를 0으로 돌리면 공격 표시 확장만 끌 수 있다. `ProjectJ.NPC.AmbientCrowd.Dump`에서 공격 경로와 원본의 틱·렌더 프록시 상태를 같이 확인한다. CombatMontageProvider와 CombatProxyRestore 회귀는 실클립과 공급자, 원본 복구를 검사한다. GPU에서 공격 클립 자체를 샘플링하거나 200인 장비 조합을 렌더링해 비용과 형상을 검증한 결과는 없다.

## 서버 부하와 복구점의 소유권

[SQL 030](../../../Infra/migrations/030_live_region_recovery.sql)은 `pj_begin_live_region_cut`의 기존 7인수 호출을 유지한다. 8번째 인수는 워커를 옮길 수 있는 오프라인 복구점의 최대 개수다. 기본 0, 허용 범위 0~64다. 위치·세대·체크포인트 순번과 기존 소유자를 비교한 뒤 경계 확정과 같은 트랜잭션에서 복구 위치를 유지하고 이전 워커의 쓰기 권한을 제거한다. 다음 입장은 새 세대를 받는다. 진행 중인 쓰기·입장·스냅샷과 충돌하면 확정하지 않는다.

`pj_arm_live_region_cut`은 운영자가 지정한 한 곳에만 적용되는 일회성 부하 감시다. 양쪽 워커의 실제 틱 p95와 틱 누적 수를 받고 세 번 연속 조건이 맞아야 준비 단계에 들어간다. 제공 측이 기준 이상, 수신 측은 기준 미만이고 차이가 지정치 이상이어야 한다. 관찰 중에는 점유자에게 강제 이전을 요청하지 않는다. 인스턴스 ID·세대와 임대, 이동 중인 사용자와 AI 상태가 바뀌면 다시 검사한다. 아직 한 번도 생성되지 않은 일반 휴면 인카운터만 새 영역에서 활성화할 수 있다. 활성 AI와 보상·진행 상태는 인계하지 않는다.

[재생기](../../../Scripts/Validation/Replay-RegionBoundary.py)의 `--live-proposal --max-moves 0 --recovery-limit 3 --pressure-trigger 33000 5000 90`은 기존 격자와 레이아웃 인수에 더해 사용할 수 있는 예시다. 관찰 기록에서 이동할 활성 인원이 없어야 하며 최대 3개 오프라인 복구점, 33ms p95, 5ms 차이, 90초 유효기간에 맞는 함수명과 인수만 출력한다. 운영 임계값은 실측으로 정한다. [기존 경계 운영 절차](../../../Infra/deploy/agones/region-routing.md)의 취소·역방향 새 요청 원칙이 적용된다.

## 서버 경계 전투와 AI

기존 코드가 NPC의 Owner를 생성 담당 인카운터로 가정했다. AIController가 소유하면 이 관계가 사라져 상태 교환에서 빠질 수 있었다. [경계 서브시스템](../../../Source/Project_J/Network/Project_JRegionBoundarySubsystem.cpp)은 실제 인카운터가 보유한 활성 NPC를 사용한다. [일반 필드 인카운터](../../../Source/Project_J/World/Project_JWorldEncounter.cpp)는 이웃의 유효한 플레이어와 도착 예정자만 제한된 선행 활성화에 사용한다. AI끼리 활성화를 유지하지 않으며 실제 합류하지 않은 플레이어에게 공격·처치·보상을 만들지 않는다.

[SQL 031](../../../Infra/migrations/031_boundary_encounters.sql)은 가까운 두 플레이어가 반대 방향으로 동시에 경계를 넘을 때 쌍별 잠금으로 먼저 예약된 방향을 보존한다. 반대편은 일시적으로 대기한다. 실제 판정은 같은 서버에서 진행한다. 이 기능은 깊은 경계를 넘을 때 기존 티켓과 재접속을 사용한다. 원격 서버의 GAS 대상에 직접 피해를 주거나 AI 위협 목록과 실행 상태를 옮기는 방식은 지원하지 않는다.

## 서버 첫 임대 발행 시점

UE 전용 서버의 BeginPlay가 첫 임대를 발행하고 나서 에셋 검색이 게임 루프 진입을 막았다. 첫 시험은 두 워커 모두 채널 순번 1, 이웃 프레임 0에서 준비 검사가 끝났다. 준비 검사를 실제 갱신 이후로 옮기자 왕복은 성공했지만 에셋 검색 22.08초, 최초 HTTP 15초 시간 초과가 남았다. 따라서 준비 시간 연장만으로는 워커가 처리할 수 없는 동안 대기열에 보이는 문제를 해결할 수 없다.

[GameMode](../../../Source/Project_J/Game/Project_JGameMode.cpp)는 초기화 이후 기존 코어 틱에서 첫 임대와 후속 갱신을 발행한다. 엔진 종료와 드레인 경로를 구분하고 발행 시각 기준 30초 임대 검사는 유지한다. 시험은 양쪽 채널의 두 번째 이상 유효한 임대와 양쪽의 유효한 경계 프레임을 요구하고 임대 HTTP 시간 초과가 있으면 실패한다. 변경 직후 새 경로의 양쪽 에셋 검색이 32.15초와 32.92초 걸린 실행에서 최초 임대 요청 시간 초과가 사라졌다.

이 실행은 별도로 재분할 시작 시 공유 잠금과 경합했다. DB가 `BUSY / LAYOUT_IN_USE`를 반환하는 위치는 계획 생성 전이다. 시험은 이 응답에서만 최대 6회 시도하고 미확정 응답이나 다른 거부를 재시도하지 않는다. 이후 승인된 요청 ID의 상태를 추적한다. 운영자의 취소와 실패 처리도 [영역 운영 절차](../../../Infra/deploy/agones/region-routing.md)를 따른다.

## 실행과 검증 범위

같은 컴퓨터에서 한 번에 하나씩 독립 실행한다. 새 실행 이름을 사용한다. 기존 [로컬 DB 시험](../../../Infra/scripts/test-local-native-backend.ps1)에 `-VerifyBoundaryContinuity`를 추가하면 루프백 PostgreSQL, Nakama와 UE 서버 2개, 여행자 1개로 시험한다. 이 시험은 DB와 서버를 새 임시 경로에서 시작한다.

```powershell
$common = @('-Animation','-NoTrace','-RenderedCrowd','-ClientCount','2','-RenderedEndpoints','-Port','17964','-RenderedGroundCombat','-RenderedFullRoster','-ServerPerformanceThreads','-IrisCSV','-ConnectionBytesPerSecond','500000','-IrisPacketsPerFullSend','16','-RenderedLocalClothMax','10')
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName RepeatControl01 @common -RenderedFullPose
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName RepeatHold01 @common -RenderedRemotePosePopulation 32 -RenderedHoldPose
python -B Scripts/Validation/Summarize-MoverCrowd.py Saved/Validation/GroupD_20260910/RepeatHold01 --receipts-only
python -B -m unittest Scripts.Tests.test_mover_audit_tools Scripts.Tests.test_mover_crowd_evidence
python -B Scripts/Validation/Replay-RegionBoundary.py --self-test
```

- 실제 실행 자료는 `Saved/Validation/GroupD_20260910/<실행명>`의 manifest.json, verification.json, Client1/Rendered의 frames.csv, motion-observer-phase4.csv, remote-receipts.csv에 있다. 새 측정부터 전체 수신 기록 검증도 네트워크 시험 판정에 들어간다. 두 기존 실행은 저장된 결과를 같은 검사기로 다시 검사했다. 높은 지연은 측정치로 보존하고 명단·세대·관찰 불일치는 실패로 처리한다.
- PostgreSQL의 독립 세션 둘을 이용해 출발 예약을 미확정 상태로 유지하고 상대편이 같은 경계를 반대로 넘도록 했다. `pg_blocking_pids`로 대기를 관측하고 커밋 후 한쪽만 예약을 갖고 반대쪽은 BOUNDARY_ARRIVAL을 받는지 검사했다. 이전 경계 X=0에서 오프라인 복구점 X=−50cm 이동을 거부한 뒤 1개를 허용해 X=−100cm로 변경했다. 복구점과 기존 세션 세대 9를 보존하고 채널 2로 이전했으며 이전 워커 바인딩을 해제했다.
- 부하 연속 3회, 바뀐 복구점, 점유 및 임대 상실·재시도는 [DB 회귀](../../../Infra/scripts/check-live-region-recovery.sql)와 기존 시나리오에서 분리해 시험한다. 부하 유도에 사용한 수치는 합성 입력이다. 로컬 UE 두 대의 실제 왕복은 즉시 시작 함수를 사용했다. 실서버 부하에 의해 자동으로 발생한 재배치 실험은 남아 있다.

- direct UnrealBuildTool로 Project_JEditor Win64 Development 빌드 성공. P1Runtime03에서 UE 회귀 71개가 모두 통과했고 경고·실패·미실행은 각각 0개였다. Python 회귀 49개, 경계 재생기, 별도 PGlite의 마이그레이션과 영역·명령 회귀도 통과했다. 전투 A/B는 서버 첫 임대 변경 전 동일 바이너리에서 실행했다. 서버 첫 임대 변경은 온라인 워커에만 적용된다.

### 네이티브 최종 확인

PostgreSQL 16.16과 Nakama, 두 UE 워커를 띄운 `NativeBackend-4cc6c3e92d674c8898b67d2f3594a4ec`에서 초기 임대 HTTP 시간 초과와 Iris RPC 거부가 없었다. 경계 왕복, 양방향 얕은 체류, 오프라인 복구점 이동, 반대편 동시 예약 검사가 모두 통과했다. 최초 발행 시점 수정 후 서로 다른 두 초기화에서 임대 시간 초과가 재발하지 않았다. 시험 스크립트의 잠금 재시도는 독립 입력으로 거부 사유 보존, 두 차례 경합 후 승인, 여섯 차례 경합 후 종료를 검증했다.

| 순서 | X 위치 cm | 워커 채널 | 세션 세대 | 관찰 |
|---|---:|---:|---:|---|
| 입장 | −200 | 1 | 1 | 빙의 |
| 동쪽 얕은 체류 | 125 | 1 | 1 | 1.102초 연결 유지 |
| 동쪽 깊은 이동 | 350 | 2 | 2 | 티켓 사용 후 새 빙의 |
| 서쪽 얕은 체류 | −125 | 2 | 2 | 1.199초 연결 유지 |
| 서쪽 깊은 이동 | −350 | 1 | 3 | 새 빙의 후 DB와 일치 |

## 아직 종료할 수 없는 P1

| 영역 | 추가로 필요한 결과 |
|---|---|
| 다중 사용자 성능 | 실제 접속 200개 이상을 물리 호스트로 분리한 대규모 동시 공격·지속 전투·접속 폭주. 운영 AOI와 손실망에서 지연, 판정 일치, 프레임 꼬리 지연을 확인한다. |
| 표현 | 실제 장비 구성에서 원격 포즈·피격 복귀의 시각 비교, GPU 클립 샘플링과 개별 장비·천의 예산 검증이 필요하다. |
| 연속 이동 | 깊은 경계를 넘어도 연결과 예측 상태를 유지할 전송 계층, 인계 중 입력 순서와 실패 복귀가 필요하다. 현재 티켓 이전을 이 조건의 성공으로 계산하지 않는다. |
| 교전과 AI | 서로 다른 서버에서 관찰된 공격의 단일 판정, 어그로·이동·효과의 실행 중 인계, 중복 피해와 보상 차단을 실제 동시 전투로 검증해야 한다. |
| 점유·복구 | 부하가 높은 영역의 활성 플레이어와 실행 중인 인카운터를 옮기는 동시에 워커 손실·분할망·DB 장애를 주입해 세대, 확정 위치, 정산과 재로그인을 검증해야 한다. |

논문이나 엔진 기능만으로 성능과 판정 일치가 확보되지는 않는다. 미충족 조건은 기존 [전체 계획](../Planning/ProjectJ_MMO_Architecture_Plan_2026-12-12.md)과 함께 추적한다.
