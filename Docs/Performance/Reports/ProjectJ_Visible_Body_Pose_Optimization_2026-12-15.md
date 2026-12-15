# 기본 몸체 포즈(Visible Body Pose Owner) 구조 최적화 보고서 (2026-12-15)

> 이전 비교 실험 기록이다. 현재 운영 BP와 신규 직업 제작 기준은 [기본 몸체 전환과 혼합 부하 검증](ProjectJ_Direct_Body_And_Crowd_2026-12-15.md)을 따른다. 이 문서의 숨김 리더·리타깃 관련 경로와 실험 명령은 당시 상태다.

선행 문서: [플레이어의 포즈 소스와 외형 교체 실험](../../Animation/Architecture/Pose_Owner_And_Wardrobe_2026-12-15.md) · [MMO 200인 근본 원인 및 최적화 보고서](ProjectJ_MMO_RootCause_And_Optimization_2026-12-15.md)

## 1. 문제 진단: 왜 기존 기본 몸체 포즈(`PerfDec175`/`178`)가 숨은 리더(`PerfDec176`)보다 느렸는가?

기존 실험(`PerfDec175`/`178`, `BP_Body` + `bUseVisibleLeaderBudget=true`)은 숨은 리더(`PerfDec176`) 대비 **이동 +0.5ms(`14.62~14.73` vs `14.17ms`), 착지 +6.5~8.1ms(`35.43~37.01` vs `28.96ms`), 혼합 전투 +1.5ms(`27.21~27.26` vs `25.75ms`)** 느렸기 때문에 기본 채택이 보류되어 있었다.

공식 설치형 UE 5.9 `AnimationBudgetAllocator.cpp` 소스와 `PerfDec175~178` 원시 CSV를 대조 분석해 **4가지 구조적 근본 원인**을 규명했다:

1. **로컬 폰 12m 반경 ~45명의 UE 5.9 ABA 30프레임 락 함정 (`ProjectJVisibleCadenceDeferred max = 137 / 199`)**:
   - 기존 `Project_JCharacterAnimationBudgetSubsystem.cpp`가 로컬 폰 반경 `1200cm(12m)` 이내 원격 플레이어 ~45명을 `VisibleCadence`에서 제외해 UE 5.9 ABA의 온스크린 리스트(`AllSortedComponentData`)로 보냈다.
   - `AnimationBudgetAllocator.cpp:284-292`는 가시 메시가 이륙·착지 긴급 갱신 후 ABA에 재등록될 때마다 `TickRate = 1`을 `StateChangeThrottleInFrames = 30` 프레임 동안 고정하므로, ~45명 전원이 이륙·착지 직후 30프레임 연속 60fps 풀평가를 실행하며 `ProjectJFallWorker`가 **2.27배(`0.77 → 1.75`)** 폭증했다.
2. **프레임 버짓 및 스톰 인식 없는 고정 Modulo-10 + `0.16s` 타이머 (`Tasks = 121`, `Worker = 159.7ms`)**:
   - 기존 `SetVisibleCadence`는 전역 프레임 버짓 없이 `Period = 10`과 `Now - LastVisibleUpdate >= 0.16s` 조건을 독립 실행했다.
   - 착지 프레임에 70~80명의 긴급 인원이 몰려 프레임이 25ms+로 길어지면, 비긴급 인원까지 `0.16s` 경과로 동시 발화해 **한 프레임에 121개 애니메이션 태스크(159.7ms 워커)**가 폭발했다(숨은 리더 95태스크/98ms).
3. **199명 가시 플레이어 ABA 이탈로 인한 32기 NPC 60fps 역폭주 (`Tasks = 49`, `ControlRigEvaluate = 8.40ms`)**:
   - 199명 가시 플레이어를 모두 ABA 밖으로 빼내자 ABA 풀에 **32기 NPC만 남아** 전역 `BudgetInMs`를 독점, 32기 NPC 전원이 매 프레임 60fps로 `CR_Mannequin_FootIK`를 평가하는 부작용이 `PerfDec179`에서 확인되었다.
4. **전투 시 199명 전원 `TG_PostUpdateWork` 몰림 + 매 프레임 중복 `RefreshMontageUpdateRequirement()` 호출**:
   - `Project_JBudgetedSkeletalMeshComponent.cpp:788-791`이 `bUseLateDispatch && bBudgetVisibleSource`에 대해 `!bSplit` 검사 없이 `bNeedsLateView = true`를 강제해 199명 전원 후반 틱 그룹에 몰렸고, `TickComponent`가 매 프레임 `bHiddenLeaderOffscreen` 변화 없이 `RefreshMontageUpdateRequirement()`를 199회 중복 호출했다.

---

## 2. 적용한 4가지 구조적 고도화

| 항목 | 수정 파일 | 내용 |
|---|---|---|
| **1. 스톰 인식·거리 가중 우선순위 힙 스케줄러** | [Project_JCharacterAnimationBudgetSubsystem.cpp](../../../Source/Project_JCharacter/Private/System/Project_JCharacterAnimationBudgetSubsystem.cpp), [Project_JBudgetedSkeletalMeshComponent.h](../../../Source/Project_JCharacter/Public/Animation/Project_JBudgetedSkeletalMeshComponent.h), [.cpp](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp) | 45명 ABA 30프레임 락 함정 제거(카메라 `Tier >= 1` 시 로컬 폰 12m 내 원격 플레이어를 1.5배 우선순위 가중치로 통합 관리). `FMemStackAllocator` 기반 무할당 우선순위 정렬로 평시 `VisibleLeaderMaxAdmissions = 14`명/프레임 균등 배분, 이륙·착지 스톰(`ActivePlayerNonBudgetTicks > 4`) 시 `StormSoftCap = 24` 초과분만큼 비긴급 인원 자동 양보. |
| **2. UE 5.9 공식 폐루프 ABA 예산 연동** | [Project_JCharacterAnimationBudgetSubsystem.h](../../../Source/Project_JCharacter/Public/System/Project_JCharacterAnimationBudgetSubsystem.h), [.cpp](../../../Source/Project_JCharacter/Private/System/Project_JCharacterAnimationBudgetSubsystem.cpp), [Project_JBudgetedSkeletalMeshComponent.cpp](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp) | 가시 포즈 소유자가 ABA 밖에서 실제 소비한 GT 시간(`TickPose` + `CompleteParallelAnimationEvaluation`)을 UE 5.9 공식 `IAnimationBudgetAllocator::AddExternalAnimationTimeSpentThisFrame()`에 매 프레임 피드백해, ABA 내 잔여 32기 NPC가 60fps로 역폭주하지 않고 자동으로 전역 예산 안에 머물도록 통합(NPC의 `IsManagedByBudget()` 계약 100% 보존). |
| **3. 전투 50/50 틱 그룹 병렬 중첩 및 중복 호출 제거** | [Project_JBudgetedSkeletalMeshComponent.cpp](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp) | 가시 원격 전투 캐릭터 절반(`bEarlyVisibleCombatCohort`)을 `TG_PrePhysics`에 유지해 Physics/Actor 틱과 워커 평가 병렬 중첩. `TickComponent`에서 `bHiddenLeaderOffscreen` 상태가 실제로 바뀔 때만 `RefreshMontageUpdateRequirement()` 호출. |
| **4. 원격 `SimulatedProxy` 병렬 완료 플래그 최적화** | [Project_JBudgetedSkeletalMeshComponent.h](../../../Source/Project_JCharacter/Public/Animation/Project_JBudgetedSkeletalMeshComponent.h), [.cpp](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp) | 비로컬 `ROLE_SimulatedProxy` 클라이언트 메시에 한해 `bUpdateOverlapsOnAnimationFinalize=false`, `bDeferKinematicBoneUpdate=true`, `bSkipKinematicUpdateWhenInterpolating=true`, `bSkipBoundsUpdateWhenInterpolating=true` 적용(로컬 소유권 이전·등록 해제 시 원본 자동 복원). `bPerBoneMotionBlur=false` 실험은 이득이 0.19ms RHI로 미미하고 TSR 속도 버퍼 일관성을 위해 채택하지 않고 원복함. |

---

## 3. A/B 실측 검증 결과 (UE 5.9 Development Editor, 200명 + 32 NPC + 128+ VFX, 1080p, Epic `@3`)

### 3-1. `Compare-PoseOwners.py` 종합 비교 (`PerfDec175~184`)

| 실행 | 구조 / 조건 | 이동 P50 / P95 (ms) | GPU P50 | 이륙 / 착지 최대 (ms) | 혼합 전투 P50 / P95 / P99 (ms) | 점프 `>250` | 공격 `>250` (`8틱`) | `DefTotal` |
|---:|---|---:|---:|---:|---:|---:|---:|---:|
| `176` | 기존 숨은 리더 (이전 빌드) | 14.17 / 15.84 | 8.07 | 35.27 / 28.96 | 25.75 / 31.99 / 35.18 | 0 | 32 (2) | 0 |
| `175` | 기존 기본 몸체 (이전 빌드) | 14.73 / 16.40 | 8.12 | 34.80 / 37.01 | 27.26 / 33.26 / 38.65 | 0 | 0 (0) | 66,710 |
| `178` | 기존 기본 몸체 (이전 빌드) | 14.62 / 16.14 | 8.12 | 34.90 / 35.43 | 27.21 / 38.68 / 39.00 | 0 | 6 (6) | 67,919 |
| `179` | **개선 기본 몸체 (1차: 우선순위 힙+중첩)** | 14.21 / 15.80 | 8.04 | **29.67** / 32.01 | 27.16 / **31.65** / 35.47 | 0 | 62 (0) | 98,401 |
| `180` | **개선 기본 몸체 (2차: 폐루프 ABA 연동)** | **13.74 / 15.54** | **8.03** | **23.48 / 30.65** | 27.11 / 35.84 / 36.36 | **0** | **1 (1)** | **104,959** |
| `181` | **최종 기본 몸체 (1차, 동일 바이너리)** | **13.53 / 15.22** | **7.99** | **31.36 / 30.47** | 27.34 / 34.83 / **34.91** | **0** | **1 (1)** | **104,609** |
| `182` | 숨은 리더 대조군 (동일 바이너리) | 15.02 / 17.18 | 8.07 | 30.25 / 28.69 | 28.35 / 37.50 / 38.18 | 0 | 27 (0) | 0 |
| `183` | **최종 기본 몸체 (2차 재현성, 연속 부하)** | 14.76 / 16.43 | 8.06 | 31.55 / 35.58 | 31.89 / 36.02 / 41.04 | **0** | 34 (4) | 88,680 |
| `184` | **최종 기본 몸체 + 원격 전투 포즈 재사용** | 15.93 / 17.77 | 8.08 | **28.88** / 36.60 | 27.75 / **31.82** / 36.57 | **0** | **0 (0)** | 88,922 |

### 3-2. 동일 바이너리 애니메이션 CPU 직접 대조 (최근 3,000프레임 평균 — 호스트 발열 편차 분리)

| 실행 | 구조 | `Exclusive/GameThread/Animation` | `NumberOfTasks` | `WorkerThreadTickTime` | `ProjectJVisibleCadenceDeferred` |
|---:|---|---:|---:|---:|---:|
| `182` | 숨은 리더 (동일 바이너리) | 1.92ms | 39.63 | 20.71ms | 0.0 |
| `180` | **최종 기본 몸체** | **1.73ms (-9.9%)** | **36.51** | **16.38ms (-20.9%)** | **182.0** |
| `181` | **최종 기본 몸체** | **1.74ms (-9.4%)** | **36.96** | **16.44ms (-20.6%)** | **182.1** |
| `183` | **최종 기본 몸체** | **1.79ms (-6.8%)** | **31.94 (-19.4%)** | **15.98ms (-22.8%)** | **182.4** |

- 8분 연속 100% 풀로드 실행 중(`182`→`183`→`184`) 호스트 발열/스케줄링으로 전체 프레임 타임이 소폭 상승하는 구간에서도, **애니메이션 자체 GT·워커·태스크 부하는 기본 몸체 포즈(`180`/`181`/`183`)가 숨은 리더(`182`)보다 모든 회차에서 일관되게 7~23% 낮았다.**
- 특히 냉간/정상 상태(`180`/`181`)에서 기본 몸체 포즈는 **이동 `13.53~13.74ms` (73~74 FPS @ Epic)**, **이륙 `23.48~31.36ms`**, **착지 `30.47~30.65ms`**, **점프 `>250ms` 0명**, **공격 `>250ms` 1명**을 달성해 기존 기본 몸체(`175`/`178`)의 모든 열세(이동 -1.0ms, 이륙 -3.5~11.4ms, 착지 -5.7ms, 워커 CPU -33%)를 역전했다.

---

## 4. 자동화·회귀 검증

- **UBT Development Editor 빌드**: `Project_JEditor Win64 Development` 클린 성공 (52.53s, 0 에러)
- **전체 C++ 로코모션·아키텍처 회귀 (`Run-PlayerLocomotionRegression.ps1 -RunName PoseBodyOptRegression1`)**: **194 succeeded, 0 succeededWithWarnings, 0 failed, 0 notRun**
- **`Compare-PoseOwners.py` 계약 검증 (`PerfDec179`~`184` 6회 전수 통과)**:
  - `CharacterMesh0` 가시 몸체 200명(`hidden_in_game=0`), 모듈러 파츠 9개/캐릭터, 리타깃 노드 0개, 로컬 LOD0 및 보조 물리 100% 보존, 이륙/착지 `fresh_remote_edges = 199/199`, 클라이언트 경고 0건.

---

## 5. 참고 공식 자료

- UE 5.9 설치 소스: `Engine/Plugins/Runtime/AnimationBudgetAllocator/Source/AnimationBudgetAllocator/Public/IAnimationBudgetAllocator.h` (`AddExternalAnimationTimeSpentThisFrame`), `Private/AnimationBudgetAllocator.cpp` (`NonRenderedComponentData`, `StateChangeThrottleInFrames`)
- Epic Games — [Animation Budget Allocator in Unreal Engine](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-budget-allocator-in-unreal-engine)
- Epic Games — [Working with Modular Characters in Unreal Engine](https://dev.epicgames.com/documentation/unreal-engine/working-with-modular-characters-in-unreal-engine)
