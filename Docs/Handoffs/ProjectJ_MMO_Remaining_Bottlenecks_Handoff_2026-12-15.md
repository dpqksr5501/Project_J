# Project J MMORPG 잔여 성능 병목·아키텍처 개선 인계 문서 (2026-12-15)

> **이전 구조의 인계 기록** · 아래 실험·명령·작업 요청은 당시 기준이다. 현재 적용 상태는 [기본 몸체 검증 보고서](../Performance/Reports/ProjectJ_Direct_Body_Optimization_2026-12-15.md), 다음 조사 순서는 [종합 계획](../Performance/Planning/ProjectJ_MMO_System_Plan_2026-12-15.md)에서 확인한다.

이 문서는 **다른 AI 에이전트(또는 엔지니어)가 기존 최적화 성과를 훼손하지 않고 남아 있는 구조적 병목에 즉시 착수**할 수 있도록 원시 CSV 실측 근거, 실제 캐릭터/애니메이션 토폴로지, 재현·검증 명령어, 우선순위별 과제를 정리한 실행 인계서다.

---

## 1. 프로젝트·환경·기준선 상태

- **프로젝트 경로**: `C:\Users\I\Documents\GitHub\Project_J`
- **엔진**: 공식 설치형 Unreal Engine 5.9.0 (CL 61469031, `Development Editor`, Win64) — 엔진 바이너리/소스 수정 금지
- **규칙**: 반드시 [AGENTS.md](../../AGENTS.md)와 [Change_Completion_Policy.md](../Maintenance/Change_Completion_Policy.md) 준수 (direct `UnrealBuildTool.exe` 사용, 실행 중인 UE/UBT 프로세스 임의 종료 금지, 기존 사용자 변경사항 보존)
- **선행 완료 커밋 및 상세 보고서**:
  - `fb1203b9`: Dual-split `NPBlob` 델타 코덱(`RealtimeProtocolVersion 27→28`), 전용 서버 중복 공중 이벤트/`ForceNetUpdate()` 억제, Push Model(`Net.IsPushModelEnabled=1`), `BP_Spellblade` 비동기 프리스트림, 원격 `Mid(>=25m)` FootPlacement ControlRig / RBAN SecondaryMotion(`ABP_Spellblade_Body` opt-in) / 동기 GT `FootClearance` 게이팅, `SimulatedProxy` 공중 경계 단일 웨이크업
  - `be9f1a15`: 원격 플레이어 `FollowCamera` 틱 누수 수정(`Ticks/CameraComponent: 201 → 2`, `Ticks/Total: 1,442 → 1,234`)
  - 상세 실측 보고서: [ProjectJ_MMO_RootCause_And_Optimization_2026-12-15.md](../Performance/Reports/ProjectJ_MMO_RootCause_And_Optimization_2026-12-15.md)

### 1-1. 현재 기준선 실측 수치 (동일 PC, 전용 서버 30Hz + 소켓 클라 2 + 200명 + 32 NPC + 128+ VFX, 1080p)

| 항목 | 이전 (`PerfDec121`/`122`, @3) | 현재 (`PerfDec129`/`130`, @3) | 현재 Medium (`PerfDec131`, @1) |
|---|---:|---:|---:|
| 일반 이동 중앙값 / P95 | 15.17 / 17.09 · 15.23 / 16.91ms | **14.78 / 16.56 · 14.81 / 16.57ms** | 13.71 / 16.09ms (72.9 FPS) |
| 동시 이륙 최대 (Takeoff) | 31.49 · 30.27ms | **29.27 · 28.32ms** | 37.23ms |
| 동시 착지 최대 (Landing) | 35.66 · 34.11ms | **30.62 · 33.16ms** | 31.79ms |
| 혼합 전투 중앙값 / P95 / P99 | 31.09 / 36.34 / 39.49 · 30.90 / 35.29 / 42.44ms | **26.64 / 30.82 / 37.56 · 26.99 / 34.28 / 35.18ms** | **21.78 / 26.58 / 31.73ms** |
| 접속 초기 최대 프레임 / GT | 314.3 / 287.0 · 312.4 / 283.5ms | **276.2 / 101.8 · 278.9 / 102.1ms** | 488.4* / 108.8ms |
| 점프 `>250ms` 원격 인원 | 93명 · 84명 | **0명 · 0명** | **0명** |
| 공격 `>250ms` (`>266.7ms`) | 5(0) · 33(6) | 23(**0**) · 29(**0**) | **1 (0)** |
| `ControlRigEvaluate` 최대 | 80.83 · 87.55ms | **6.32 · 6.30ms** | — |
| `RigidBodyEval` 최대 | 18.68 · 19.29ms | **0.65 · 0.67ms** | — |
| 서버 `IrisPoll` (Worker / GT) | 3.25~3.29 / 1.16~1.18ms | **1.27 / 0.51~0.52ms** | — |

### 1-2. 이미 해결되어 건드리면 안 되는 영역 (회귀 금지 계약)

- **네트워크 8틱 공백(`>250ms = 0명`)**: `ProjectJNPBlobWordDelta.inl` 2-분할 델타 코덱 + `ProjectJ.Network.MoverLifecycleOwnsRemoteAirEvents=1` + `Project_JMoverPawn::FinalizePhysicalLifecycle` 단일 공중 경계 웨이크업.
- **0-프레임 공중 포즈 정합성(`fresh_remote_edges: {takeoff: 199, landing: 199}`)**: `Summarize-MoverCrowd.py`가 물리 공중/착지 전환 프레임의 포즈 정합성을 엄격히 검증한다. 단순 지연 스태거링은 `Invalid air pose` 실패를 유발한다.
- **원격 `Mid(>=25m)` 게이팅**: `FootPlacement` ControlRig, `ABP_Spellblade_Body` RBAN, 동기 GT `FootClearance`는 이미 25m 이상 원격에서 차단되어 있다(로컬·Near `<25m`·`GameplayPose`는 100% 보존).
- **거리 티어 주의**: `FProject_JAnimationBudgetSettings`는 `Near <25m`, `Mid 25~60m`, `Far >=60m`이며, 200인 크라우드 카메라(고도 ~49m)에서 **원격 199명 전원은 `Mid(dist_tier=1)`**이다(`Far`는 0명).

---

## 2. 실제 `BP_Spellblade` 메시·애니메이션 토폴로지 (오해 방지)

과거 클래스명(`UProject_JRetargetAnimInstance`, `ABP_Spellblade_Body`) 때문에 혼동하기 쉬우나, **2026-10-25 DirectRig 전환 이후 실시간 IK Retarget은 이미 0회**다([ProjectJ_DirectRig_200_2026-10-25.md](../Performance/Reports/ProjectJ_DirectRig_200_2026-10-25.md)). 현재 실제 구조는 다음과 같다:

1. **숨겨진 단일 포즈 프로듀서 (`Mesh` = `SK_Spellblade_Leader`, 318본, `UProject_JBudgetedSkeletalMeshComponent`)**
   - **Main AnimBP**: `ABP_Player_Master` (GASP Motion Matching / Pose Search / BlendStack)
   - **PostProcess AnimBP**: `ABP_Spellblade_Body` (`UProject_JRetargetAnimInstance` 기반이나 리타깃 0회 — 손 접점 IK `IK_Spellblade_Contact`, `FootClearance`, 헤어/치마 RBAN 2개 담당)
   - 즉 **단일 318본 메시 위에서 Main + PostProcess 2단계 AnimGraph**를 평가한다.
2. **화면에 렌더링되는 표시 파츠 10개 (`UProject_JModularMeshComponent`, `LeaderPoseComponent = SK_Spellblade_Leader`)**
   - 몸체 + 머리 + 의상 7종 + 망토 = 캐릭터당 10개 개별 `USkeletalMeshComponent`가 `LeaderPoseComponent`로 본 트랜스폼을 복사받는다(자체 AnimBP 없음, 단 망토 1개는 독립 Chaos Cloth 시뮬레이션 보유).
   - **핵심 문제**: 의상 7종 전부가 **단일 LOD(LOD 0 ONLY, 의상만으로 37,773 tris/캐릭터)**이고, 몸체 역시 현재 **전체 LOD 0**으로 렌더링되고 있다.

---

## 3. 남은 핵심 병목 및 아키텍처 과제 (우선순위 순)

### P0-1. 렌더링·LOD·드로우콜 폭발 (`2,343만 tris`, `7,000~7,384 DrawCalls`, `RT 26.8~33.0ms`)

- **실측 근거 (`PerfDec129`/`130` Client1 CSV)**:
  - `RHI/PrimitivesDrawn`: 평균 **23,431,874**, 최대 **24,412,360**
  - `RHI/DrawCalls`: 평균 **6,993**, 최대 **7,384** (`ShadowDepths 1,867~3,764`, `Basepass 1,851~3,732`, `RenderVelocities 1,850~3,730`, `BeginOcclusionTests 903~1,901`)
  - `GPUSceneInstanceCount`: **2,320~2,366**
  - **이륙·착지 피크 직격탄**: `PerfDec130` 착지 피크(`row=9505~9506`)에서 `GT 25.57ms`보다 **`RT 30.05~32.53ms`**가 더 느려 프레임 타임(`33.16ms`)을 직접 지배(`RT/EventWait/Visibility 4.7~18.5ms`, `RT/RenderOther 4.3~19.7ms`, `GPUSort 1.6~2.4ms`).
- **원인**: 의상 7종 단일 LOD(LOD 0 only) + 몸체 LOD 0 + 캐릭터당 10개 개별 `USkeletalMeshComponent`(머지 미사용)가 49m 거리에서도 전원 Shadow·Basepass·Velocity·Occlusion 패스를 개별 제출.
- **해결 방향**:
  1. Spellblade 몸체·머리·의상 7종에 **LOD 1~3 생성** 및 적절한 ScreenSize 임계치 설정 (49m `Mid` 거리에서 삼각형 70~90% 절감 목표).
  2. 원격 `Mid/Far(>=25m)` 캐릭터에 대해 **`FSkeletalMeshMerge` 통합 스켈레탈 메시(또는 거리별 장비 슬롯 합본)** 검토하여 캐릭터당 드로우콜/GPUSceneInstance를 ~10개 → 1~2개로 축소.
  3. 원격 `Mid/Far` 모듈러 파츠의 `ShadowDepth` / `RenderVelocities` / `Occlusion` 패스 간소화(예: 원거리 그림자 단일 프록시 또는 거리 컬링, 정지/저빈도 파츠 Velocity 패스 축소).
- **성공 기준**: `RHI/PrimitivesDrawn < 6,000,000`, `RHI/DrawCalls < 2,500`, 이륙·착지·전투 구간 `RT p95 < 16ms` (로컬·Near `<25m` 시각 품질 보존).

### P0-2. 이륙·착지 동시 93~100명 ABA 이탈 & 원격 318본 GASP Motion Matching 워커 폭주

- **실측 근거 (`PerfDec129`/`130`/`133`)**:
  - 평상시 이동(`Move`): `Tasks = 30`, `Worker = 21.2ms`, `AvgTask = 0.71ms`, `ExtractedAnims = 214`
  - 이륙 피크(`Takeoff`): `Tasks = 93~100`, `Worker = 116~177ms`, `AvgTask = 1.28~1.77ms`, `MaxTask = 4.81ms`, **`ExtractedAnims = 884` (캐릭터당 평균 9개 시퀀스 추출)**
  - 혼합 전투(`Combat @3`): `Tasks = 232`, `Worker = 186ms`, `GT Animation = 15.5~16.5ms` (`ProjectJLeaderTickPose = 10.2ms`), **`ExtractedAnims = 1,207`**
  - 공중 방향 전환 제거 실험(`PerfDec132 Steady`)에서도 이륙 `29.80ms` / 착지 `32.81ms`로 차이가 1ms 미만이었으므로 공중 방향 전환 Pose Search 재선택이 주원인이 아님.
- **원인**:
  1. 원격 49m `Mid` 캐릭터까지 318본 전체 스켈레톤 + GASP Motion Matching/BlendStack(9개 시퀀스 동시 추출) + PostProcess `ABP_Spellblade_Body`를 그대로 평가.
  2. `[EffectsQuality@2/@3]`(`Config/DefaultScalability.ini`)에서 `RemotePosePopulation=0`, `RemotePoseHold=0`이라 200명 동시 공격 시 원격 전투 포즈 쓰로틀링이 전혀 작동하지 않음(반면 `@1`에서는 혼합 전투 중앙값 `26.64 → 21.78ms`).
  3. 32기 NPC(`ABP_NPC_Mover_Unarmed`)의 `CR_Mannequin_FootIK`가 매 프레임 `ControlRigEvaluate = 4~5ms` 고정 소비.
- **해결 방향**:
  1. **원격 `Mid/Far(>=25m)` 전용 경량 로코모션 경로** 도입: 로컬/Near(`<25m`)만 GASP Motion Matching을 쓰고, 원격 `Mid/Far`는 단순 State Machine + BlendSpace(캐릭터당 추출 1~2개) 및 본 LOD(`RequiredBones` 318본 → 50~70본) 축소로 `AvgTask`를 `1.28ms → <0.25ms`로 단축.
  2. `ABP_NPC_Mover_Unarmed`에도 원격 `Mid/Far` FootIK 게이팅 적용.
  3. (선택, 사용자 협의 필요) `@2/@3`의 `RemotePosePopulation`/`RemotePoseHold` 정책을 거리 기반으로 세분화해 Near(`<25m`)는 100% 풀레이트 유지하면서 40m+ 원격 전투 군중만 안전하게 쓰로틀링.
- **주의**: `Project_JCharacterAnimInstance.Budget.cpp`에서 공중 단독 프레젠테이션을 `Near` 승격에서 제외하는 단순 수정은 효과가 없어(`PerfDec133`) 이미 롤백되었다. 같은 시도를 반복하지 말 것.

### P1-1. 전용 서버 전투 틱 30Hz 초과 (`33.49~33.69ms`) — 서버 `Animation 9.5ms` + `WorldPreActorTick 14.6ms`

- **실측 근거 (`PerfDec130` Server CSV)**:
  - 정상 이동 구간 서버 GT는 ~12.6ms로 여유로우나, **200명 동시 공격 틱(`srv_row 2322~2330`)**에서 **GT 합계 `33.49~33.69ms`**로 30Hz(33.33ms) 예산 초과.
  - 내역: `WorldPreActorTick = 12.92~14.57ms` + **`Animation = 9.29~9.50ms`** + `ServerReplicateActors = 4.09~6.65ms`.
  - 또한 스폰/파괴 시 `ActorSpawning = 49.28ms`, `ActorDestroying = 69.79ms`, 서버 시작 `FlushAsyncLoading = 2,552ms`.
- **해결 방향**:
  1. **다직업 공통 표준 스키마 기반 서버 공격 궤적/스윕 베이크 정식 설계**: 과거 임시 실험에서 서버 공격 애니메이션 -31% 효과가 확인됐으나 정확성·다직업 호환 미검증으로 제거됨. 로컬 공간 캡슐/스윕 키프레임 + 무기 리치 배수 + 캐릭터 스케일·경사 보정 + 라이브 소켓 대비 오차 자동 검증 테스트(`ProjectJ.Combat.*`)를 포함한 정식 데이터 자산으로 재설계해 서버 전투 `Animation 9.5ms → <1ms` 달성.
  2. 서버 200인+64NPC `Mover` 시뮬레이션(`WorldPreActorTick 14.6ms`)의 병렬화/공간 분할 가능성 검토.
  3. 200인+VFX 스폰/파괴 스파이크 완화를 위한 액터/컴포넌트 풀링 검토.

### P1-2. 로컬 플레이어 단 1명의 Chaos Cloth가 GameThread를 최대 `11.39ms` 블로킹

- **실측 근거 (`PerfDec129`/`130`)**:
  - `Ticks/SkeletalMeshComponentClothTick = 1` (로컬 1명만 활성; 원격 199명은 이미 `ParkRemoteVariants=1`로 파킹됨).
  - 그럼에도 `EventWait/Cloth` 평균 **`1.53ms`**, P95 **`2.22ms`**, 착지 직후(`PerfDec130 row=9507`) 최대 **`11.39ms`** (`GT 15.80ms`의 72%!), 전투 중 `ClothInternalSolve` 최대 **`17.21ms`**.
- **원인**: 로컬 망토 1벌이 **표면 Cloth 3개, 물리 버텍스 2,534개**([ProjectJ_Cloth_Budget_200_2026-10-25.md](../Performance/Reports/ProjectJ_Cloth_Budget_200_2026-10-25.md))이며 `[EffectsQuality@3]`에서 `LocalBaseIterationCap=0, LocalMaxIterations=0`으로 솔버 반복 제한 없음.
- **해결 방향**:
  1. 망토 Cloth 물리 메시를 단일 서피스 500~800 버텍스 수준으로 리토폴로지/경량화(시각 메시 유지, 시뮬레이션 프록시 메시만 축소).
  2. `[EffectsQuality@3]`에도 시각 품질 저하가 없는 선에서 합리적인 `LocalMaxIterations` / `SubdivisionCount` 상한 및 조기 디스패치(PrePhysics 우선순위) 검증.

### P2-1. 전용 서버 코스메틱/VFX 하드 레퍼런스 분리 (`LogMaterial` `/Game` 37건 + 서버 메모리/로딩)

- **실측 근거 (`PerfDec129/Server.log`)**:
  - `LogMaterial: Warning` 총 121건 = **84건 엔진/플러그인 내장 머티리얼**(언쿠킹 `UnrealEditor-Cmd -server` 한계, Cooked DS 빌드에서 자동 소멸) + **37건 프로젝트 `/Game` 머티리얼**(`/Game/Characters/Spellblade` 21, `/Game/Effects/ProjectJ` 8, `/Game/Free_Magic/Materials` 7, `/Game/Characters/Mannequins` 1).
- **원인**: `BP_Spellblade` SCS 모듈러 메쉬와 GameplayCue가 코스메틱 메시·머티리얼·Niagara를 하드 레퍼런스로 보유해 전용 서버가 불필요하게 로드(`FlushAsyncLoading = 2,552ms`).
- **해결 방향**: 코스메틱 의상·헤어·머티리얼·VFX를 클라이언트 전용 `TSoftObjectPtr` Presentation DataAsset으로 분리하고, 전용 서버에서는 로드를 건너뛰도록 정리(37건 경고 제거 + 서버 메모리·초기 로드 단축).

### P2-2. 접속 초기 RenderThread 스파이크 (`201~279ms`) 및 개별 컴포넌트 틱 난립 (`1,234 ticks`)

- **접속 초기 RT 스파이크**: `PerfDec129 row=23`에서 GT는 `39~102ms`까지 내려왔으나 **RT가 `254.09ms`**(첫 프레임 200인 씬 프록시 생성 + 초기 PSO/셰이더 컴파일). Bundled PSO Cache 프리컴파일 및 원격 캐릭터 렌더 프록시 생성 버짓 분산으로 해결 가능.
- **개별 틱 난립**: 클라이언트 `Ticks/Total = 1,234` (`MoverNetworkPredictionLiaisonComponent 396`, `Project_JBudgetedSkeletalMeshComponent 205~396`, `Project_JAnimationUpdateCoordinatorComponent 200`, `Project_JModularMeshComponent 200`, `Project_JPlayerCharacter 200`) → `Client WorldPreActorTick 3.8~8.3ms`, `TickActors 3.7~4.1ms`. `Coordinator`/`ModularMesh`를 중앙 Subsystem 배치 루프로 통합해 가상함수 호출·캐시 미스 절감 가능.
- **측정 하네스 참고**: `ProjectJRenderedCrowdObserver`가 GT에서 평균 `1.13ms`, P95 `1.53ms`, 최대 `21.14ms`를 소비하므로, 실게임 프레임 타임 해석 및 스파이크 분석 시 반드시 분리해서 볼 것.

---

## 4. 표준 빌드·벤치마크·회귀 검증 명령어

모든 변경은 **동일 조건 A/B 최소 2회 교차 측정**으로 검증하고, 성능이 악화되거나 기능/경고 회귀가 있으면 즉시 롤백한다.

```powershell
# 1. Direct UBT 빌드 (실행 중인 UE/UBT 프로세스 확인 후)
& 'C:\Program Files\Epic Games\UE_5.9\Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe' Project_JEditor Win64 Development -Project="C:\Users\I\Documents\GitHub\Project_J\Project_J.uproject" -WaitMutex -FromMsBuild

# 2. 200인 라이브 소켓 크라우드 벤치마크 (Epic @3, RunName/Port 매 실행 증가)
powershell -NoProfile -ExecutionPolicy Bypass -File Scripts/Validation/Measure-Network.ps1 -RunName PerfDec134 -Port 18801 -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -RenderedEffectsQuality 3 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0 -RenderedDeliveryTiming -RenderedNoScreenshots -RenderedHeight 1080 -RenderedMixedCombat -RenderedCrowdWork -1 -RenderedAirInput Original

# 3. 기준선(PerfDec129/130) 대비 요약 비교
python -B Scripts/Validation/Summarize-MoverCrowd.py Saved/Validation/GroupD_20260910/PerfDec129 Saved/Validation/GroupD_20260910/PerfDec130 Saved/Validation/GroupD_20260910/PerfDec134 --event-scopes --output Saved/Validation/GroupD_20260910/PerfDec134/summary_compare.json

# 4. 전체 C++ 로코모션/아키텍처 회귀 (192개 전원 통과, 경고 0 필수)
powershell -NoProfile -ExecutionPolicy Bypass -File Scripts/Validation/Run-PlayerLocomotionRegression.ps1 -RunName RegressionNext1

# 5. Python 검증 도구 단위 테스트 (125건 통과 필수)
python -B -m unittest discover -s Scripts/Tests -p "test_*.py" -q
```
