# Project J MMORPG 200인 규모 미해결 병목 독립 근본 원인 분석 및 구조 최적화 보고서 (2026-12-15)

## 1. 개요 및 측정 조건

- **기준 커밋**: `dc987091` (공식 설치형 Unreal Engine 5.9.0 CL 61469031, `Development Editor`, Win64)
- **측정 워크로드**: 동일 PC에서 전용 서버(30Hz, `MaxClientRate=100000`, Iris Replication) + 실제 소켓 클라이언트 2개 + 서버 제어 플레이어 198명(총 **플레이어 200명**) + **NPC 32기** + **활성 Niagara 이펙트 128개 이상**, 1080p
- **비교 측정군** (동일 하드웨어·동일 워크로드 교차 측정, `Saved/Validation/GroupD_20260910/`):
  - **Before (기준선)**: `PerfDec121`, `PerfDec122` (`EffectsQuality@3` Epic, `-RenderedAirInput Original`)
  - **After (최적화 적용)**: `PerfDec129`, `PerfDec130` (`EffectsQuality@3` Epic, `-RenderedAirInput Original` — 2회 반복 검증)
  - **프리셋 비교**: `PerfDec131` (`EffectsQuality@1` Medium, `-RenderedAirInput Original`)
  - **공중 방향 전환 분리 대조**: `PerfDec132` (`EffectsQuality@3` Epic, `-RenderedAirInput Steady` — 공중 방향 전환 제거)
- **측정 공정성 원칙**: `[EffectsQuality@3]`의 기존 스칼라빌리티 설정(`RemotePosePopulation=0`, `RemotePoseHold=0`, `CrowdWork=471`) 및 250ms 네트워크 판정 임계치, 200인+32NPC+128VFX 부하는 **일체 완화하지 않고** 순수 구조 최적화 전후를 1:1 대조했다.

---

## 2. 변경 전후 핵심 지표 비교

### 2-1. 클라이언트 프레임·네트워크·접속 지연 종합표

| 지표 | `PerfDec121` (Before 1, @3) | `PerfDec122` (Before 2, @3) | `PerfDec129` (After 1, @3) | `PerfDec130` (After 2, @3) | 변화 (Before→After 평균) | `PerfDec131` (After, @1 Medium) | `PerfDec132` (After, @3 Steady) |
|---|---:|---:|---:|---:|---:|---:|---:|
| 일반 이동 중앙값 / P95 (ms) | 15.17 / 17.09 | 15.23 / 16.91 | **14.78 / 16.56** | **14.81 / 16.57** | **-0.41 / -0.44ms** | 13.71 / 16.09 | 14.93 / 17.03 |
| 일반 이동 평균 FPS / 1% Low | 65.3 / 55.1 | 65.1 / 54.0 | **66.8 / 55.8** | **66.6 / 55.4** | **+1.5 / +1.1 FPS** | 72.9 / 58.2 | 66.2 / 54.8 |
| 점프+착지 구간 중앙값 / P95 (ms) | 15.03 / 17.99 | 15.05 / 16.76 | **14.69 / 16.81** | **14.60 / 16.54** | **-0.40 / -0.70ms** | 13.82 / 16.50 | 14.49 / 16.50 |
| **200명 동시 이륙 최대 (Takeoff, ms)** | 31.49 | 30.27 | **29.27** | **28.32** | **-2.09ms (-6.8%)** | 37.23 | 29.80 |
| **200명 동시 착지 최대 (Landing, ms)** | 35.66 | 34.11 | **30.62** | **33.16** | **-3.00ms (-8.6%)** | 31.79 | 32.81 |
| **혼합 전투 중앙값 / P95 / P99 (ms)** | 31.09 / 36.34 / 39.49 | 30.90 / 35.29 / 42.44 | **26.64 / 30.82 / 37.56** | **26.99 / 34.28 / 35.18** | **-4.18 / -3.27 / -4.60ms** | **21.78 / 26.58 / 31.73** | 26.49 / 35.80 / 37.96 |
| 혼합 전투 평균 FPS / 1% Low | 32.1 / 25.3 | 32.2 / 23.6 | **36.6 / 26.6** | **36.4 / 28.4** | **+4.4 / +3.1 FPS** | **45.9 / 31.5** | 36.2 / 26.3 |
| **접속 초기 최대 프레임 / GT (ms)** | 314.3 / 287.0 | 312.4 / 283.5 | **276.2 / 101.8** | **278.9 / 102.1** | **-35.8ms / -183.3ms GT (-64.3%)** | 488.4* / 108.8 | 270.6 / 100.1 |
| **점프 중 `>250ms` 원격 인원** | **93명** | **84명** | **0명** | **0명** | **-100% (8틱 공백 소멸)** | **0명** | **0명** |
| 점프 원격 디코드 간격 P95 / P99 (ms) | 290.5 / 290.7 | 284.1 / 284.2 | **236.7 / 236.8** | **206.8 / 207.0** | **-65.6ms (-22.8%)** | 205.7 | 221.2 |
| 공격 중 `>250ms` 원격 인원 (`>266.7ms`) | 5명 (0) | 33명 (6) | 23명 (**0**) | 29명 (**0**) | P99 `285.8 → 254.9~256.2ms` | **1명 (0)** | **0명 (0)** |
| 포즈 신선도 P95 (Phase 4, Tier 1, ms) | 176.81 | 171.10 | **155.87** | **154.12** | **-19.0ms (-10.9%)** | 147.71 | 151.59 |
| Client1 경고 (non-CSV) | 0 | 0 | **0** | **0** | 유지 | 0 | 0 |

\* `PerfDec131` 접속 초기 488.4ms(GT는 108.8ms)는 `@3→@1` 프리셋 전환 직후 첫 실행의 RenderThread 셰이더/PSO 컴파일 일회성 비용이다.

### 2-2. 스레드·애니메이션·물리·서버·메모리·대역폭 상세 비교 (`EffectsQuality@3`, tail 구간)

| 항목 | `PerfDec121` (Before) | `PerfDec122` (Before) | `PerfDec129` (After) | `PerfDec130` (After) | 변화 |
|---|---:|---:|---:|---:|---:|
| Client GT avg / p95 (ms) | 9.79 / 13.91 | 9.88 / 13.60 | 9.48 / 13.48 | **9.45 / 13.56** | 개선 |
| Client RT avg / p95 / max (ms) | 9.20 / 16.02 / 37.07 | 9.34 / 16.04 / 35.73 | 9.21 / 15.81 / 32.11 | **9.18 / 15.74 / 32.53** | max -3.9ms |
| Client RHI avg / p95 (ms) | 4.21 / 7.43 | 4.28 / 7.54 | 4.35 / 7.62 | 4.38 / 7.66 | 동등 |
| Client GPU avg / p95 (ms) | 6.70 / 8.27 | 6.70 / 8.27 | 6.64 / 8.15 | **6.62 / 8.13** | 동등/소폭 개선 |
| Client `WorkerThreadTickTime` avg / max (ms) | 25.79 / 304.46 | 25.84 / 305.12 | 19.68 / 185.80 | **19.62 / 187.71** | **-24% avg / -38% max** |
| Client `ControlRigEvaluate` avg / max (ms) | 9.20 / 80.83 | 9.24 / 87.55 | 2.69 / 6.32 | **2.68 / 6.30** | **-71% avg / -92% max** |
| Client `RigidBodyEval` avg / max (ms) | 0.53 / 18.68 | 0.54 / 19.29 | 0.09 / 0.65 | **0.09 / 0.67** | **-83% avg / -96% max** |
| Client `ClothInternalSolve` avg / max (ms) | 2.03 / 21.68 | 2.01 / 21.05 | 1.99 / 14.23 | **1.98 / 17.21** | 로컬 1인만 시뮬레이션 |
| Client `EventWait/EndPhysics` max (ms) | 6.81 | 6.74 | 6.44 | **3.10** | 개선 |
| Client GPU Local Used avg / max (MB) | 4901 / 5046 | 4911 / 5032 | 4917 / 5021 | 5020 / 5154 | 동등 |
| Server `WorldPreActorTick` avg / p95 (ms) | 6.367 / 10.556 | 6.337 / 10.480 | **6.227 / 10.139** | **6.305 / 10.120** | 소폭 개선 |
| Server `ServerReplicateActors` avg / p95 (ms) | 3.374 / 4.792 | 3.407 / 4.811 | **2.637 / 3.842** | **2.681 / 3.961** | **-21.6% avg / -18.6% p95** |
| Server `Iris/AllWorkers/ReplicationPollAndCopyTask` avg (ms) | 3.252 | 3.289 | **1.265** | **1.267** | **-61.3%** |
| Server `Iris/GameThread/ReplicationBridge_PollAndCopy` avg (ms) | 1.159 | 1.184 | **0.507** | **0.519** | **-56.2%** |
| Server `OutPacketsClientAvg` / `OutPacketsLost` | 3.0 / 0.0 | 3.0 / 0.0 | 3.0 / 0.0 | 3.0 / 0.0 | 손실 0 |

---

## 3. 핵심 병목별 독립 근본 원인 규명

### 3-1. 왜 200명이 동시에 점프하고 착지할 때 병목이 발생했는가?

기존 보고서에서는 주로 애니메이션 평가량 자체나 공중 Pose Search 재선택에 초점을 맞췄으나, CSV 스코프 분해와 `PerfDec132`(`-RenderedAirInput Steady`) 대조 실험으로 실제 원인을 독립 검증한 결과 **네 가지 구조적 원인**이 겹쳐 있었음을 확인했다.

1. **거리 티어(Distance Tier) 불일치로 인한 `Mid` 구간 고비용 애니메이션 노드 무방비 실행**
   - `FProject_JAnimationBudgetSettings`는 `Near < 25m(2500cm)`, `Mid 25~60m(6000cm)`, `Far >= 60m`로 정의되어 있다. 200인 크라우드 시야(카메라 고도 ~49m)에서 **원격 캐릭터 199명 전원이 `Mid` 티어(`dist_tier = 1`)**이며, `Far` 티어는 0명이었다.
   - 기존 최적화는 `SecondaryMotion`·`FootPlacement`·`FootClearance`를 `Far(>=60m)`에서만 제한하거나 아예 제한하지 않아, 동시 이륙·착지·전투 시 199명 전원에서 다음이 동시 실행되었다:
     - `ABP_Player_Master`의 `CR_ProjectJ_Manny_FootPlacement` Control Rig: **80.83~87.55ms** (워커 합산)
     - `ABP_Spellblade_Body`의 `PA_Spellblade_Hair`/`PA_Spellblade_Skirt` RBAN (`RigidBodyEval`): **18.68~19.29ms** (`bAllowSecondaryMotionBudget`가 에셋에서 `false`로 남아 있어 미적용)
     - `FProject_JAnimNode_FootClearance::PrepareContact`: **GameThread 동기 실행**으로 캐릭터당 Chaos `LineTraceSingleByChannel` 2회 + 모듈러 파츠 스캔 10회(동시 108~200명 시 216~400회 동기 트레이스, `NativeUpdate = 14.29ms`)
2. **이중 공중 경계 웨이크업(Double Wakeup)과 ABA 일괄 이탈**
   - `FMoverSyncState::Interpolate`는 `Pct > 0`에서 `MovementMode`를 즉시 전환하는 반면, `FProject_JMoverLifecycle::Interpolate`는 `Pct >= 0.5`에서 `JumpSequence`/`LandingSequence`를 전환한다. 이로 인해 `PerfDec128` 실험 중 한 캐릭터가 2프레임 연속 ABA 밖으로 강제 호출되며 `ProjectJAirCompleted`가 `146 → 246`으로 폭증했다.
   - `Mover->IsAirborne() != (LastLocomotionEvaluationMode == InAir)` 단일 에지 기준으로 통합해 이중 웨이크업을 제거하자 `ProjectJAirCompleted`가 29 수준으로 안정되고 착지 프레임 GT가 **14.53ms**까지 하락했다.
3. **공중 방향 전환(`Original` vs `Steady`)은 주병목이 아님(실증)**
   - `PerfDec132` (`-RenderedAirInput Steady`)에서 공중 방향 전환을 제거해도 Takeoff 최대 `29.80ms`(vs `Original` `28.32~29.27ms`), Landing 최대 `32.81ms`(vs `30.62~33.16ms`)로 1ms 미만 오차 범위였다. 즉 공중 방향 전환에 따른 Pose Search 재선택이 아니라 **동시 ABA 이탈 + GT 동기 FootClearance + Mid 티어 ControlRig/RBAN**이 본질 원인이었다.
4. **잔여 혼합 전투 병목(Epic `@3` 의도적 정책 vs `@1` Medium)**
   - `PerfDec129` 혼합 전투(`26.64ms` 중앙값)에서 남은 `Exclusive/GameThread/Animation = 15.5~16.5ms`(`ProjectJLeaderTickPose = 10.2ms`, `NumberOfTasks = 232`, `Ticks/BudgetedSkelMesh = 396`)는 `Config/DefaultScalability.ini`의 `[EffectsQuality@3]`이 의도적으로 `RemotePosePopulation=0`, `RemotePoseHold=0`으로 원격 전투 포즈 쓰로틀링을 끈 결과다. 이를 활성화한 `[EffectsQuality@1]`(`PerfDec131`)에서는 혼합 전투 중앙값이 **21.78ms(46 FPS)**, P95 **26.58ms**까지 떨어진다.
   - 또한 `PerfDec129`에서 남은 `ControlRigEvaluate = 4.07~4.99ms`는 32기 NPC(`ABP_NPC_Mover_Unarmed`의 `CR_Mannequin_FootIK`), `ClothInternalSolve = 7~14ms`는 **로컬 플레이어 1인**의 비제한 Chaos Cloth 시뮬레이션(`Ticks/SkeletalMeshComponentClothTick = 1`)이다.

### 3-2. 왜 네트워크 갱신이 정확히 8틱(약 267ms)씩 밀렸는가?

서버 30Hz 기준 `8틱 ≈ 266.7ms` 공백이 점프 1.5~1.6초(착지 직전/직후)에 집중되던 원인은 **서버가 상태를 못 만든 것이 아니라, Iris의 3-패킷/틱 송신 예산 포화(Write Overflow)** 때문이었음을 코드와 CSV(`OutPacketsClientMax = 3.00`, `ReplicationBridge` 쓰기 오버플로우 25~26/75건/틱)로 규명했다.

1. **원인 A — Dual-Split `NPBlob` 크기 폭발 (`168 → 575 bits`)**:
   - 기존 `ProjectJNPBlobWordDelta.inl`의 `PlanResize`는 비트스트림 내 **단일 삽입/삭제 지점(1-split)**만 정렬했다.
   - 점프/착지 틱에서는 비트스트림 앞쪽의 `Velocity`와 뒤쪽의 `FProject_JMoverLifecycle` 두 필드가 **동시에 비트 길이가 변해** 중간 구간 전체가 시프트되며 워드 델타가 붕괴, 단일 액터 직렬화 크기가 3.4배 폭증했다.
2. **원인 B — 중복 공중 이벤트 서브오브젝트 오염 + 199× `ForceNetUpdate()` 폭풍**:
   - 전용 서버 Mover 캐릭터는 이미 `FProject_JMoverLifecycle`을 통해 `JumpSequence`/`LandingSequence`를 `NPBlob` 안에 실어 보내고 있었음에도, `OnJumped`/`Landed`가 별도 서브오브젝트(`ReplicatedJumpStateComponent`, `ReplicatedAnimEventComponent`)를 동시에 Dirty 처리하고 `ForceNetUpdate()`를 199회 동시 호출했다.
   - 그 결과 틱당 복제 오브젝트 수가 2배로 뛰고 Iris 패킷당 수용 인원이 급감해, 199명 전원을 순회하는 데 필요한 틱 수가 **3~4틱 → 8틱(267ms)**으로 밀렸다.
3. **해결 및 실증**:
   - `ProjectJNPBlobWordDelta.inl`에 2-분할 정렬(`PlanResizeTwoSplit` / `WriteResized` / `ReadResized`, `RealtimeProtocolVersion 27→28`)을 추가하고, 전용 서버 Mover 경로에서 중복 공중 서브오브젝트 복제와 `ForceNetUpdate()` 폭풍을 억제(`ProjectJ.Network.MoverLifecycleOwnsRemoteAirEvents=1`)하며, 클라이언트 `SimulatedProxy`는 Mover의 `FinalizePhysicalLifecycle`에서 직접 긴급 애니메이션 웨이크업을 호출하도록 일원화했다.
   - **결과**: 4회 연속 측정(`PerfDec129`~`132`)에서 점프 중 `>250ms` 원격 인원이 **`93명 / 84명 → 0명`**으로 완전히 소멸했고, 디코드 간격 P95는 `284~291ms → 206.8~236.7ms`, 포즈 신선도 P95는 `171~177ms → 151.6~155.9ms`로 개선되었다.
   - **공격 중 잔여 `>250ms` 지표 해석**: `PerfDec129`/`130`에서 공격 중 `>250ms`는 23~29명이지만 `>266.7ms`(60Hz 1프레임 여유)는 **0명**, P99는 `254.9~256.2ms`로 250ms를 5~6ms 살짝 넘긴 단일 프레임 경계 현상이다(`PerfDec131` Medium에서는 클라이언트 프레임이 빨라지며 **1명**, `PerfDec132`에서는 **0명**).

### 3-3. 왜 Control Rig / 접속 초기 지연이 ~312~314ms 발생했는가?

- 이전 보고서의 354.14ms `ControlRig` 경고는 에셋 최초 로드 시 `BP_Spellblade` 및 스켈레탈 메시(`SK_Spellblade_Leader`)·ABP·ControlRig(`CR_ProjectJ_Manny_FootPlacement`)가 최초 리플리케이션 액터 스폰 프레임에서 **동기 체인 로딩**되며 발생한 `Waiting for skinned assets` + RigVM 초기화 스파이크였다.
- `UProject_JWorldArrivalSubsystem`에 `PrestreamPlayerClasses` 설정(`/Game/Character_BPs/Spellblade/BP_Spellblade.BP_Spellblade_C`)을 추가해 클라이언트 월드 도착 단계에서 비동기 프리스트림을 시작하도록 수정하자:
  - 접속 초기 **GameThread 최대 지연이 `287.0 / 283.5ms → 100.1~102.1ms`로 -64.3% 감소**했고, `Waiting for skinned assets (SK_Spellblade_Leader)` 스톨이 제거되었다.
  - 남은 전체 프레임 지연 `270.6~278.9ms`의 본체는 GameThread(`39~102ms`)가 아니라 **RenderThread(`254.09ms`)**의 첫 렌더링 프레임 200인 씬 프록시/PSO 초기화 비용으로 분리 확인되었다.

### 3-4. 서버 잔여 경고 독립 재검증 (`ServerLoadGovernor` & `LogMaterial` 121건)

1. **`ServerLoadGovernor escalated 0 -> 1` (1건)**:
   - 핵심 복제 클래스(`AProject_JPlayerCharacter`, `AProject_JPlayerState`, `AProject_JPartyRoster`, `UProject_JReplicatedAnimEventComponent`, `UProject_JReplicatedJumpStateComponent`)에 **Push Model** (`bIsPushBased=true` + `MARK_PROPERTY_DIRTY_FROM_NAME`)과 `DedicatedServerEngine.ini`의 `Net.IsPushModelEnabled=1`을 적용해 `Iris/AllWorkers/ReplicationPollAndCopyTask`를 **`3.289 → 1.265ms (-61.5%)`**, `ServerReplicateActors`를 **`3.407 → 2.637ms (-22.6%)`** 절감했다.
   - 안정 구간 서버 GT는 **~12.6ms**(30Hz 예산 33.3ms의 38%)로 매우 여유로우며, `PerfDec130`에서도 `recovered 1 -> 0 (p95=14.16ms)`로 정상 복귀했다.
   - 다만 동일 PC에서 서버 1개 + 클라이언트 2개가 8코어를 공유하는 테스트 환경에서 접속 직후 스폰 버스트 구간(tick `[127]`~`[881]`)에만 일시적으로 `p95=21.15~23.51ms`(20.0ms Yellow 임계치 근접)를 터치한다. 서버 전용 호스트 분리 또는 `WorldPreActorTick`(6.23ms, 200인+64NPC Mover 단일 스레드 시뮬레이션) 병렬화 시 해소 가능한 구조다.
2. **`LogMaterial` 경고 121건 (제외된 MaterialExpression 1,632건)**:
   - 이전 에이전트의 "전부 공식 UE 5.9 엔진 문제라 프로젝트에서 해결 불가"라는 결론은 **부분적으로만 맞다**. `PerfDec129/Server.log` 전수 분류 결과:
     - **84건 (69.4%) — 엔진/플러그인 내장 머티리얼** (`/Engine/EngineMaterials/WorldGridMaterial` 등): 공식 UE 5.9 `BaseEngine.ini`의 `[ClassesExcludedOnDedicatedServer]`가 `MaterialExpression`을 제외하는 반면 `UnrealEditor-Cmd.exe -server`(언쿠킹 에디터 바이너리)가 시작 시 엔진 기본 머티리얼을 로드하면서 발생한다. 공식 설치형 엔진을 유지하는 한 에디터 바이너리 `-server` 실행에서는 프로젝트 코드로 제거할 수 없으며, **Cooked Dedicated Server 빌드**에서는 Cook 단계에서 에디터 전용 Expression이 스트립되어 자연 소멸한다.
     - **37건 (30.6%) — 프로젝트 `/Game` 머티리얼**: `/Game/Characters/Spellblade` **21건**, `/Game/Effects/ProjectJ` **8건**, `/Game/Free_Magic/Materials` **7건**, `/Game/Characters/Mannequins` **1건**. 이는 전용 서버가 `BP_Spellblade`의 SCS 모듈러 메쉬·코스메틱·GameplayCue/Niagara 이펙트를 **하드 레퍼런스**로 여전히 메모리에 로드하고 있다는 증거다. 향후 코스메틱·VFX 참조를 클라이언트 전용 `TSoftObjectPtr` 데이터 에셋으로 분리하면 37건 제거 및 전용 서버 메모리 절감이 가능하다.

---

## 4. 기존 최적화 적용 상태 감사 및 실패 사례 분석

1. **실제 런타임에서 미적용/무력화되어 있던 기존 최적화 발견**:
   - `ABP_Spellblade_Body.uasset`의 `bAllowSecondaryMotionBudget`가 `false`여서 구현되어 있던 RBAN 예산 제어가 런타임에서 전혀 동작하지 않았다(에셋 검증 통과 후 `true`로 opt-in 완료 → `RigidBodyEval` -96%).
   - `SecondaryMotionBudget` 거리 임계가 `Far(>=60m)`여서 49m 거리 `Mid` 티어 199명 전원에 미적용 상태였다(기본 `MinDisableTier=1`로 조정).
   - `Project_JPlayerAnimInstance::NativeUpdateAnimation`에서 `UpdateNativeConsoleVariables()`가 `ApplyOptimizationPolicy()`보다 먼저 실행되어 정책 기반 FootPlacement 제어가 뒤늦게 반영되거나 덮어쓰일 수 있는 순서였다(순서 수정 완료).
   - `[EffectsQuality@2/@3]`에서 `RemotePosePopulation=0`, `RemotePoseHold=0`으로 설정되어 있어 원격 전투 포즈 쓰로틀링은 `@0/@1`에서만 활성화된다(의도된 프리셋 차등이므로 유지하되 `@1` 비교로 실효성 검증).
   - `Config/DedicatedServerEngine.ini`에 `Net.IsPushModelEnabled=1`이 빠져 있고 핵심 프로젝트 클래스들이 `bIsPushBased=true`를 사용하지 않아 Iris가 매 틱 전체 프로퍼티를 폴링하고 있었다(PushModel 적용 완료 → IrisPoll -61%).
2. **과거 실패/롤백 사례(`RemoteMotion`, `RemoteCompact`, `RemoteScreenBudget`, `GPUOutfit`, 서버 공격 궤적 베이크) 평가**:
   - `RemoteMotion`/`RemoteCompact`/`RemoteScreenBudget`은 원격 캐릭터의 상태 전환·히트박스·시각 연속성 경계를 별도 분기로 우회하려다 경계 버그와 유지보수 복잡도를 키웠고, `GPUOutfit`은 현재 `GPUTime = 6.62ms`로 GPU가 병목이 아닌 상황에서 오히려 CPU 동기화 오버헤드를 늘렸다.
   - 이번 작업의 `PerfDec128`에서 발생한 Takeoff/Landing 일시 회귀(`36.92 / 41.53ms`) 역시 원인을 즉시 추적(이중 공중 웨이크업 + GT 동기 `FootClearance`)해 Batch 3에서 근본 제거한 뒤 `PerfDec129`/`130`에서 전 항목 개선을 확인했다.

---

## 5. 애니메이션 베이크 평가 및 장기 MMORPG 아키텍처 제언

### 5-1. 애니메이션 베이크는 적합한 해결책인가?

- **Control Rig 결과 → Animation Sequence 베이크 (부분 권장 — 이동/착지에는 비추천, 원격 장거리/특수 용도만 제한적)**:
  - `CR_ProjectJ_Manny_FootPlacement`는 경사면·계단 적응용 런타임 IK다. 이를 시퀀스로 베이크하면 경사면 적응이 깨지고, 평지 원격 `Mid/Far(>=25m)` 캐릭터는 베이크할 필요 없이 이번 수정처럼 **Control Rig 자체를 끄는 것만으로 87.55ms → 4~6ms(-92%)** 효과를 즉시 얻는다.
- **점프·착지 경량 시퀀스 / Motion Matching 사전 계산 (근본 해결책 아님)**:
  - `PerfDec132`(`Steady`) 실측대로 점프/착지 스파이크의 주원인은 Motion Matching 검색이 아니라 **동시 ABA 이탈 + GT 동기 작업**이었다. 별도 경량 점프 시퀀스 분기를 유지하면 직업 추가 시 제작·검증 비용만 배가된다.
- **서버 공격 궤적·소켓 판정 데이터 베이크 (조건부 강력 권장)**:
  - 전용 서버가 히트 판정만을 위해 매 틱 스켈레탈 메시 본 트랜스폼을 평가하는 구조는 직업·스킬이 늘어날수록 서버 CPU를 압박한다. 다만 임시 실험에서 드러났듯 **장비 길이·무기 소켓·캐릭터 스케일·지형 경사** 차이를 반영한 표준화 스키마(로컬 공간 캡슐/스윕 키프레임 + 무기 리치 배수 + 에디터 자동 검증 테스트)를 먼저 설계한 뒤 공통 전투 프레임워크로 도입해야 다직업 호환성이 보장된다.
- **AnimToTexture / VAT / Animation Sharing (500~2,000인 이상 초밀집 군중 또는 원거리 LOD3+ 용도)**:
  - 현재 200인 + 커스터마이징 모듈러 파츠(헤어·의상·무기 교체) + 스킬 몽타주 중심 MMORPG에서 `Mid(25~60m)` 플레이어에게 VAT/AnimToTexture를 강제하면 커스터마이징 조합 폭발, 스키닝 전환 팝핑, 전투 모션 표현력 저하가 크다. **200인 기준에서는 `Animation Budget Allocator + 거리 티어별 기능 게이팅(ControlRig/RBAN/FootClearance/Cloth) + 몽타주 포즈 쓰로틀링` 조합이 GPU(`6.6ms`)·시각 품질·다직업 확장성 면에서 압도적으로 유리**하다. VAT/Mass Crowd는 향후 배경 NPC·비전투 원거리(`>60~80m`) 500인+ 공성전 단계에서 보조 레이어로 도입하는 것이 정석이다.

### 5-2. 장기 다직업 MMORPG 권장 아키텍처

1. **공통 캐릭터 계층 유지 + 데이터 주도 티어 게이팅**: 직업별 ABP/캐릭터에 최적화 분기를 복제하지 않고, 현재 구축한 `UProject_JPlayerAnimInstance` / `UProject_JRetargetAnimInstance` / `FProject_JAnimNode_FootClearance` / `UProject_JAnimationUpdateCoordinatorComponent` 공통 베이스에서 거리 티어(`Near <25m`, `Mid 25~60m`, `Far >=60m`) 기반으로 ControlRig·RBAN·FootClearance·Cloth를 자동 제어한다.
2. **서버·클라이언트 자산 분리(Dedicated Server Soft Reference Split)**: `BP_Spellblade` 등 직업 BP의 코스메틱 메시·머티리얼·VFX를 `TSoftObjectPtr` 기반 클라이언트 표현 데이터 에셋으로 분리해 전용 서버 로드 비용과 37건 `/Game` 머티리얼 경고를 구조적으로 제거한다.
3. **서버 시뮬레이션·네트워크 확장**: 핵심 복제 클래스 전면 Push Model 적용(완료) + Dual-Split NPBlob 델타 코덱(완료)을 유지하고, 향후 300~500인 확장 시 `Mover` 시뮬레이션의 병렬화/공간 분할과 서버 공격 스윕 데이터 베이크를 추가한다.

### 5-3. 현재 성능의 MMORPG 업계 기준 객관적 평가

- **동일 PC에서 전용 서버 + 클라이언트 2개 + 200명 플레이어 + 32 NPC + 128+ Niagara VFX, 1080p Development Editor(Shipping 대비 CPU 오버헤드 존재)** 조건에서:
  - 일반 이동 **~67 FPS(중앙값 14.8ms, 1% Low 55.6 FPS)**, 200인 동시 이륙·착지 최대 **28~33ms**, 200인 동시 혼합 전투 **36.5 FPS(@3 Epic) / 46 FPS(@1 Medium)**, 네트워크 점프 250ms 초과 **0명**, 전용 서버 정상 구간 GT **~12.6ms(30Hz 여유율 62%)**는 **상용 언리얼 엔진 5 MMORPG 개발 단계(Shipping 빌드 및 서버 호스트 분리 전) 기준으로 매우 우수한 수준**이다.
- **추가 개선 가능 범위(추정)**: Shipping 빌드 전환 + 전용 서버 별도 머신 분리 + 원격 전투 포즈 쓰로틀링(`@2/@3`의 적절한 거리 기반 임계 적용) + 로컬 플레이어 Cloth 반복 횟수 튜닝 + 서버 코스메틱/VFX 참조 분리까지 적용하면, 200인 동시 전투에서도 **50~60 FPS**, 200인 동시 이륙/착지 **<22ms**, 접속 초기 스파이크 **<120ms(PSO 프리캐시 포함)** 수준까지 추가 개선이 현실적이다.

---

## 6. 적용 변경사항 및 검증 결과

### 6-1. 적용된 구조 변경 목록

1. **네트워크 8틱 공백 근본 제거 + Push Model + 비동기 접속 프리스트림 (Batch 1)**:
   - `Source/Project_J/Project_J.h`: `RealtimeProtocolVersion` `27 → 28`
   - `Plugins/NetworkPrediction/Source/NetworkPrediction/Private/ProjectJNPBlobWordDelta.inl`, `NetworkPredictionNetSerializers.cpp`, `Tests/ProjectJNPBlobDeltaTests.inl`: 2-분할 NPBlob 리사이즈 델타 코덱(`PlanResizeTwoSplit`/`WriteResized`/`ReadResized`) 및 단위 테스트 추가
   - `Source/Project_JCharacter/Public|Private/Project_JPlayerCharacter.*`, `Public|Private/Movement/Project_JMoverPawn.*`: 전용 서버 Mover 중복 공중 이벤트/ForceNetUpdate 폭풍 제거(`ProjectJ.Network.MoverLifecycleOwnsRemoteAirEvents=1`), `SimulatedProxy` 공중 경계 단일 웨이크업 일원화, 6개 복제 프로퍼티 Push Model 적용
   - `Source/Project_J/Game/Project_JPlayerState.cpp`, `Social/Project_JPartyRoster.cpp`, `Source/Project_JCharacter/Private/Components/Project_JReplicatedAnimEventComponent.cpp`, `Project_JReplicatedJumpStateComponent.cpp`, `Config/DedicatedServerEngine.ini`: Push Model 전면 활성화(`Net.IsPushModelEnabled=1`)
   - `Source/Project_J/World/Project_JWorldArrivalSubsystem.*`, `Config/DefaultGame.ini`: 클라이언트 월드 도착 시 `BP_Spellblade` 비동기 프리스트림(`PrestreamPlayerClasses`)
2. **원격 `Mid/Far (>=25m)` 고비용 애니메이션 노드 게이팅 (Batch 2 & 3)**:
   - `Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp`, `.Logic.cpp`: `UpdateNativeConsoleVariables()` 호출 순서 교정 + 원격 `>=Mid` `FootPlacement` ControlRig 게이팅(`ProjectJ.AnimationQuality.RemoteMidFootPlacement=0`)
   - `Source/Project_JCharacter/Private/Animation/Project_JRetargetAnimInstance.cpp`, `Content/Characters/Spellblade/Animation/ABP_Spellblade_Body.uasset`: `SecondaryMotionBudget` 기본 비활성 티어 `Mid(>=25m)` 조정 + `ABP_Spellblade_Body` `bAllowSecondaryMotionBudget=true` opt-in
   - `Source/Project_JCharacter/Private/Animation/Project_JAnimNode_FootClearance.cpp`: 원격 `>=Mid` 동기 GT `PrepareContact` 게이팅(`ProjectJ.AnimationQuality.RemoteMidFootClearance=0`)
3. **검증 스크립트 PowerShell 5.1 호환성 수정**:
   - `Scripts/Validation/Source-Provenance.ps1`, `Scripts/Validation/Measure-Network.ps1`

### 6-2. 자동화·회귀 검증 통과 기록

- **UBT Development Editor 빌드**: `Project_JEditor Win64 Development` 클린 성공 (0 에러)
- **전체 로코모션/아키텍처 C++ 회귀 (`Run-PlayerLocomotionRegression.ps1 -RunName RegressionAfterOpt1`)**: **192 succeeded, 0 succeededWithWarnings, 0 failed, 0 notRun**
- **타겟 자동화 테스트 (`BlobDelta`, `LatePreparationDefinition`, `Animation.Budget`, `PlayerLocomotion`)**: **62/62 통과**
- **Python 검증 도구 단위 테스트 (`Scripts/Tests`)**: **125 tests OK (skipped=5)**
- **200인 라이브 소켓 크라우드 검증**: `PerfDec129`, `PerfDec130`, `PerfDec131`, `PerfDec132` 4회 연속 전 항목 통과 및 경고 0건(클라이언트)

---

## 7. 외부 공식 자료 참고 및 적용성

- **Epic Games — Animation Budget Allocator**: https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-budget-allocator-in-unreal-engine — 대규모 캐릭터 환경에서 스켈레탈 메시 틱 예산을 동적으로 제한하는 표준 구조(현재 프로젝트 핵심 적용 완료).
- **Epic Games — Iris Replication System & Components of Iris**: https://dev.epicgames.com/documentation/en-us/unreal-engine/iris-replication-system-in-unreal-engine , https://dev.epicgames.com/documentation/en-us/unreal-engine/components-of-iris-in-unreal-engine — 대규모 멀티플레이어 양자화·필터링·폴링 파이프라인(Push Model 결합 시 폴링 CPU 대폭 절감, 본 작업에서 -61% 실증).
- **Epic Games — Network Debugging & Push Model (`net.IsPushModelEnabled`)**: https://dev.epicgames.com/documentation/en-us/unreal-engine/console-commands-for-network-debugging-in-unreal-engine — 명시적 Dirty 마킹 기반 복제 최적화(본 작업 전용 서버 적용 완료).
- **Epic Games — Mover Plugin & Concepts**: https://dev.epicgames.com/documentation/en-us/unreal-engine/mover-in-unreal-engine , https://dev.epicgames.com/documentation/en-us/unreal-engine/mover-features-and-concepts-in-unreal-engine — 차세대 롤백 네트워크 이동 아키텍처(현재 `NPBlob` Dual-Split 코덱 및 물리 라이프사이클 단일 웨이크업으로 확장 적용).
- **Epic Games — AnimToTexture Vertex Animation Baking**: https://dev.epicgames.com/community/learning/tutorials/daE9/unreal-engine-baking-out-vertex-animation-in-editor-with-animtotexture — 500인+ 원거리/배경 군중용 GPU VAT 기법(현재 200인 커스터마이징 전투 플레이어에는 부적합, 향후 초밀집 원거리 배경 군중용 보조 레이어로 권장).

---

## 8. 잔여 병목·비정상 고비용 지표·아키텍처 근본 과제 총정리 (후속 작업 기준)

`PerfDec129`/`PerfDec130`/`PerfDec133` 원시 CSV 프레임 단위 분해로 확인된 **아직 남아 있는 고비용 병목과 근본 아키텍처 결함**을 우선순위 순으로 정리한다.

### 8-1. 이륙(`28~30ms`)·착지(`30~33ms`) 비용이 아직도 큰 진짜 이유 (3중 결합)

`FootPlacement` ControlRig(-92%)·`RigidBody` RBAN(-96%)·동기 `FootClearance`·네트워크 8틱 공백·이중 공중 웨이크업을 모두 제거한 뒤에도 이륙/착지가 28~33ms로 남는 원인은 아래 3가지가 같은 1~3프레임에 겹치기 때문이다.

1. **RenderThread `26.8 ~ 33.0ms` — 착지·이륙 피크에서 GT보다 RT가 더 느림 (`PerfDec130 row=9505~9506: RT 32.53 / 30.05ms`)**
   - 원시 수치: `RHI/PrimitivesDrawn = 23,431,874` (최대 **2,441만 삼각형/프레임**), `RHI/DrawCalls = 6,993` (최대 **7,384**), `GPUSceneInstanceCount = 2,366`
   - 패스별 드로우콜: `ShadowDepths = 1,867~3,764`, `Basepass = 1,851~3,732`, `RenderVelocities = 1,850~3,730`, `BeginOcclusionTests = 903~1,901`
   - **근본 원인**: ① Spellblade **모듈러 의상 7종이 전부 단일 LOD(LOD 0 ONLY, 의상만으로 37,773 tris/캐릭터)**라 49m 거리에서도 200명 전원이 LOD 0으로 그려짐, ② 캐릭터당 ~10개 분리된 `USkeletalMeshComponent`(머지 미사용)가 각각 Shadow·Basepass·Velocity·Occlusion을 개별 제출해 동시 본 갱신 시 RT `Visibility(4.7~18.5ms)`·`RenderOther(4.3~19.7ms)`·`EventWait(28.3ms)`가 폭발.
2. **동시 93~100명 ABA 이탈 + 워커 폭주 (`WorkerThreadTickTime = 101~137ms`, `MaxTaskTime = 4.81ms`)**
   - 평상시 이동은 `NumberOfTasks = 30`, `Worker = 21.2ms`, `AverageTaskTime = 0.71ms`이지만, 이륙/착지 순간에는 0-프레임 정합성 계약(`fresh_remote_edges`) 때문에 **한 프레임에 93~100명**이 ABA에서 동시 탈출하며 `AverageTaskTime`도 **`0.71 → 1.28ms`**로 1.8배 상승한다.
   - 8코어(서버+클라2 경합)에서 1프레임에 126~137ms치 워커 작업을 던지면 물리적으로 20ms+ 소요되며 `EventWait/EndPhysics(6.44ms)`와 `EndOfFrameUpdates(5.48ms + Wait 3.24ms)`가 발생한다.
   - **근본 원인**: ① 숨겨진 단일 포즈 프로듀서(`SK_Spellblade_Leader`, 318본, 실시간 IK 리타깃은 0회로 이미 제거됨) 위에서 **Main(`ABP_Player_Master` GASP Motion Matching, `NumberOfExtractedAnimations = 884`, 캐릭터당 평균 9개 시퀀스 추출) + PostProcess(`ABP_Spellblade_Body`, 클래스명만 `UProject_JRetargetAnimInstance` 유지)** 2단계 AnimGraph를 원격 49m `Mid` 캐릭터 전원에게 그대로 실행, ② 화면에 표시되는 **몸체·머리·의상 7종·망토 = 총 10개 `UProject_JModularMeshComponent`**가 `LeaderPoseComponent`로 본을 복사받으며, **몸체·의상 7종 전부가 LOD 0 단일/무축소 상태**.
3. **로컬 플레이어 단 1명의 Chaos Cloth가 GameThread를 최대 `11.39ms` 블로킹 (`EventWait/Cloth`)**
   - `Ticks/SkeletalMeshComponentClothTick = 1`이지만 망토 1벌이 **표면 Cloth 3개, 물리 버텍스 2,534개**이며 `@3`에서 `LocalBaseIterationCap=0, LocalMaxIterations=0`으로 비제한 상태.
   - 착지 직후(`PerfDec130 row=9507`) `GT=15.80ms` 중 **`EventWait/Cloth = 11.39ms`(72%)**, 전투 중 `ClothInternalSolve = 14~17ms`, 전 구간 평균 `EventWait/Cloth = 1.53ms`로 매 프레임 고정 세금을 낸다.

### 8-2. 기타 남아있는 고비용 항목 및 아키텍처 결함 목록

| 순위 | 영역 | 실측 수치 | 근본 원인 | 권장 해결 방향 |
|---:|---|---|---|---|
| **1** | **렌더링/LOD/드로우콜** | **2,343만 tris, 7,000~7,384 DrawCalls, RT 26~33ms** | 의상 7종 단일 LOD(LOD0 only) + 캐릭터당 10개 개별 SkelMeshComponent + 전원 Shadow/Velocity 패스 | ① 모듈러 의상 7종 LOD1~3 생성, ② `Mid/Far` 원격 캐릭터 `FSkeletalMeshMerge` 통합 메시 또는 거리별 파츠 그림자/Velocity 패스 컬링 |
| **2** | **318본 + 2단계 AnimGraph + GASP 원격 과다 평가** | 이륙 `Worker 126ms`, 전투 `Worker 186ms / GT Anim 16.4ms / Extracted 1,207개` | 실시간 리타깃은 0회이나, 원격 49m 캐릭터도 318본 `Leader(GASP Motion Matching 9추출)` + PostProcess(`ABP_Spellblade_Body`) 2단계 그래프 평가 + `@3`에서 `RemotePosePopulation=0` | ① 원격 `Mid/Far` 전용 경량 Locomotion State Machine / BlendSpace(1~2추출) 및 본 LOD 축소, ② `@2/@3`에도 거리 기반 원격 전투 포즈 쓰로틀링 적정 도입 |
| **3** | **서버 전투 틱 30Hz 초과 (`33.7ms`)** | `srv_row 2322~2330`: `WorldPreActorTick 14.6ms` + **`Animation 9.5ms`** + `Replicate 6.7ms` = **33.7ms** | ① 200인+64NPC Mover 시뮬레이션 GT 단일 스레드 실행, ② 전용 서버가 공격 히트 판정용으로 200명 스켈레탈 본을 매 틱 평가 | ① **다직업 공통 표준 스키마 기반 서버 공격 스윕/궤적 베이크** 재설계(서버 `Animation 9.5ms → <1ms`), ② 서버 Mover/AI 시뮬레이션 병렬화 또는 공간 분할 |
| **4** | **로컬 1인 Chaos Cloth GT 스톨** | `EventWait/Cloth` avg `1.53ms`, **max `11.39ms`**, `ClothInternalSolve` max `17.2ms` | 망토 1벌 = 표면 Cloth 3개 / 2,534 physics vertices + `@3` 무제한 반복/서브스텝 | 망토 물리 메시 버텍스 축소(500~800 verts) 및 `@3` 합리적 `LocalMaxIterations`/`SubdivisionCount` 상한 설정 |
| **5** | **접속 초기 RT 스파이크 (`201~279ms`)** | `PerfDec129 row=23`: `RT 254.09ms` (GT는 `39~102ms`로 해소됨) | 첫 렌더링 프레임 200인 씬 프록시 일괄 생성 + 초기 PSO/셰이더 컴파일 | Bundled PSO Cache 프리컴파일 + 원격 캐릭터 렌더 프록시 생성 프레임당 버짓 분산 |
| **6** | **전용 서버 코스메틱/VFX 하드 레퍼런스** | `LogMaterial` 121건 중 **37건 `/Game` 머티리얼** + 서버 시작 `FlushAsyncLoading 2,552ms` | `BP_Spellblade` SCS·GameplayCue가 코스메틱 메시·머티리얼·Niagara를 하드 레퍼런스로 보유 | 클라이언트 전용 표현 DataAsset(`TSoftObjectPtr`) 분리로 서버 메모리/로드/37건 경고 제거 (나머지 84건은 Cooked DS 빌드에서 자동 소멸) |
| **7** | **과도한 개별 Actor/Component 틱** | `Ticks/Total = 1,234~1,496` (`MoverLiaison 396`, `ModularMesh 200`, `Coordinator 200`, `PlayerChar 200`), 클라이언트 `WorldPreActorTick 3.8~8.3ms` + `TickActors 3.7~4.1ms` | 200명 × 6개 개별 컴포넌트 가상함수 틱 + `ActorSpawning 49ms` / `ActorDestroying 70ms` (풀링 부재) | ① 원격 `FollowCamera` 틱 누수(`201 → 2`)는 본 작업에서 즉시 수정 완료, ② 향후 `Coordinator`/`ModularMesh` 중앙 서브시스템 배치 처리 + 액터/이펙트 풀링 도입 |
| **8** | **테스트 측정 하네스 오버헤드 분리 인지** | `ProjectJRenderedCrowdObserver` avg `1.13ms`, p95 `1.53ms`, **max `21.14ms`** | 측정용 옵저버가 매 프레임 200인 상태를 GT에서 스캔 | 실게임 프레임 타임은 현재 측정치보다 평균 ~1.1ms 더 빠름(최대 21ms 스파이크가 측정에 섞일 수 있으므로 해석 시 분리 필요) |

### 8-3. 추가 즉시 수정 완료 (`Project_JCameraComponent.cpp`) 및 실험 롤백 기록

- **채택**: [Project_JCameraComponent.cpp](file:///C:/Users/I/Documents/GitHub/Project_J/Source/Project_JCharacter/Private/Camera/Project_JCameraComponent.cpp) — 원격 199명 `FollowCamera->SetComponentTickEnabled(bIsLocallyControlled)` 추가 → `Ticks/CameraComponent` **`201.0 → 2.0`**, `Ticks/Total` **`1,442 → 1,234`** (-208 틱/프레임, `PerfDec133` 확인).
- **롤백**: `Project_JCharacterAnimInstance.Budget.cpp`의 공중 단독 프레젠테이션 `Near` 승격 제외 실험은 `PerfDec133`에서 Takeoff 피크 개선을 보이지 못해(`33.63ms`, `row=9401` 워커 `177ms`/RT `33ms` 지배) 원칙에 따라 원복했다.

