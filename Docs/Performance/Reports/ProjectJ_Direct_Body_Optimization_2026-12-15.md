# 기본 몸체 기반 200인 MMO 다단계 최적화 검증 · 2026-12-15

## 개요

기본 몸체 전환 직후 기준선(`PerfDec194`·`PerfDec195`, [전환 보고서](ProjectJ_Direct_Body_And_Crowd_2026-12-15.md))에서 남아 있던 200인 혼합 전투 GT/워커 병목, 동시 이륙·착지 꼬리 지연, 렌더 스레드 DrawCall, 접속 시 중복 Cloth 생성, 구버전 `SK_Spellblade_Leader` 스탬프 불일치 및 서버 Iris 폴링 낭비를 단계별로 재분석하고 A/B 검증 후 반영했다.

성능이 악화되거나 검증 조건을 깨뜨린 실험(`SK_Spellblade_head` Nanite, `EffectsQuality@2/@3` 원격 전투 보간 `RemotePosePopulation=32`)은 즉시 롤백해 기본 경로에 남기지 않았다.

## 채택한 변경과 근거

1. **전투·점프 원격 애니메이션 완료 최적화 및 티어 분리 (`PerfDec196`, `PerfDec204`)**
   - `Project_JCharacterAnimationBudgetSubsystem.cpp`: `ApplyRemoteCompletionPolicy`를 `CanUseBudget()`(공중·몽타주 구간에서 `false`)에서 분리해 점프·전투 중에도 원격 `SimulatedProxy` 가시 메시의 `bUpdateOverlapsOnAnimationFinalize=false`, `bDeferKinematicBoneUpdate=true`, `bSkipKinematicUpdateWhenInterpolating=true`, `bSkipBoundsUpdateWhenInterpolating=true`를 유지하도록 수정했다. 오버랩·쿼리·물리 시뮬레이션·`NoVisualBudget` 보호 조건을 유지한다.
   - `Project_JCharacterAnimInstance.Budget.cpp`: 원격 시각 몽타주(`RemoteVisualPose`/`MontageTiming`)를 `Input.bGameplayPose`에서 분리하고 `Input.bVisualMontage`로 분류해 원격 중·원거리(`Mid/Far`) 티어 판정과 `bEnableHandIK/FootIK` 계약을 동시에 보존했다.
   - `Project_JBudgetedSkeletalMeshComponent.cpp`: 클라이언트 측 원격 공격 NPC(`ROLE_SimulatedProxy`)가 `GameplayPose` 대신 `RemoteVisualPose`를 요청하도록 수정했다.
   - `Project_JBodyAnimInstance.cpp`: `ProjectJ.AnimationQuality.RemoteMidHandIK`(기본 `0`)로 비로컬 `Mid/Far(≥25m)` 비-게임플레이 프록시의 GT 무기 그립 스냅샷과 워커 HandIK를 건너뛰고, 프레임당 `FindComponentByClass` 대신 `GetCachedAnimationUpdateCoordinator()`를 재사용한다.
   - `Project_JWeaponPresentationComponent.cpp`: 동일 프레임(`AnimationGripTargetsFrame == GFrameCounter`)의 중복 `UpdateGripTargets()` 호출을 제거하고, `UpdateTickState()`에서 독립 무기 모션 지원 여부를 점검한다.
   - `Project_JPlayerAnimInstance.cpp`: `UpdateAttackRecoveryPresentation`에 로컬 또는 `Near` 티어 가드를 추가해 Nanite `LOD 0`에서 원격 199명에게 복구 연산이 재활성화되지 않게 했다.

2. **리더 메시 Nanite 활성화 및 공유 물리 바운드 캐시 (`PerfDec198`)**
   - `Content/Characters/Spellblade/Ch_MT/MT_Body.uasset`: `used_with_nanite = True` 설정.
   - `Content/Characters/Spellblade/Meshes/SK_Spellblade_Leader.uasset`: `nanite_settings.enabled = True` 활성화(`nanite_candidates=1600`, `nanite_parts=1600`, 클라이언트 경고 0건).
   - `Config/DefaultEngine.ini`: `ProjectJ.Bounds.SharedPhysicsCache=1` 활성화.
   - `Project_JAnimationUpdateCoordinatorComponent.h/.cpp`: 로컬 `LOD 0` 보호를 다중 LOD 파츠(`OwnedLocalFollowerLODs`)까지 확장하고 해제 시 복원하도록 정리했다.
   - 결과: `RHI/DrawCalls` `7,128 → 5,726(-1,402)`, `PrimitivesDrawn` `22.81M → 22.02M`, 이동 `14.12 → 13.71ms`.

3. **Nanite 리더 `LOD 0`에 따른 원격 PostProcessAnimBlueprint 비활성화 및 NPC ControlRig LOD 게이트 (`PerfDec202`~`PerfDec204`)**
   - `SK_Spellblade_Leader`를 Nanite로 전환하자 원격 199명의 `GetPredictedLODLevel()`이 `0`으로 보고되면서 `PostProcessAnimBlueprint`(`ABP_Spellblade_Body`)가 원격 전원에게 다시 실행됐다(`PerfDec196 → PerfDec198` `NativeUpdate +0.62ms`).
   - `Project_JBudgetedSkeletalMeshComponent.h/.cpp` · `Project_JCharacterAnimationBudgetSubsystem.cpp` · `Project_JBodyAnimInstance.cpp` · `Project_JAnimNode_FootClearance.cpp` · `Project_JAnimationQualityPolicy.h`: `ProjectJ.AnimationQuality.RemoteMidPostProcess`(기본 `0`), `ApplyRemotePostProcessPolicy()`, `CanSkipRemoteBodyPostProcess()`, `KeepRemoteMidFootClearance()`를 구성해 `bAllowSecondaryMotionBudget`에 옵트인된 몸체 그래프가 HandIK·FootClearance·SecondaryMotion이 모두 비활성인 `Mid/Far(≥25m)` 비로컬·비게임플레이 원격 프록시일 때만 `SetDisablePostProcessBlueprint(true)`를 적용하도록 했다. 후처리 그래프가 일시 중지된 상태에서도 `SecondaryMotionBudget.*`·`RemoteMidHandIK`·`RemoteMidFootClearance`의 실시간 CVar 변경이나 코디네이터 옵트아웃을 매 프레임 재평가해 즉시 그래프를 깨우며, 근거리·게임플레이 복귀 및 등록 해제 시 원래 값을 복원한다.
   - `Project_JCharacterAnimInstance.h/.cpp` · `Project_JPlayerAnimInstance.h`: `ABP_NPC_Mover_Unarmed` 등 비플레이어 AnimInstance의 `FAnimNode_ControlRig`에 `ProjectJ.AnimationQuality.RemoteMidNPCControlRig`(기본 `0`)를 적용해 전용 서버·`Hidden`·비게임플레이 `Mid/Far(≥25m)` 원격 NPC에서 `LODThreshold = -2`로 ControlRig 평가를 생략하고 근거리·종료 시 원래 임계값을 복원한다. 혼합 전투 `AW/ControlRigEvaluate`가 `4.36 → 0.11ms(-97.5%)`로 감소했다.

4. **접속 시 중복 Cloth 생성 제거 (`399 → 200`) (`PerfDec202`~`PerfDec204`)**
   - 기존에는 원격 폰 199명이 `OnRegister()`에서 기본 `SK_Spellblade_cloak` Cloth 액터를 먼저 만든 뒤, `BeginPlay()`에서 `PlayerState` 도착을 기다렸다가 `SK_Spellblade_cloak_remote`로 교체하면서 총 `399`회 Cloth 액터를 생성·파괴했다.
   - `Project_JModularMeshComponent.h/.cpp`: `NM_Client`의 `ROLE_SimulatedProxy` 원격 폰은 `PlayerState` 대기 없이 원격 메시로 판정하고, `OnRegister()`에서 이미 로드된 원격 망토가 있으면 `Super::OnRegister()` 전에 즉시 교체한다. 원격 메시가 아직 미로드(`!LoadedRemote`)일 때만 `bDeferredAuthoredClothForRemote`로 임시 Cloth 생성을 유예해 이미 로드된 비호환 원격 메시에서는 원본 Cloth를 끄지 않으며, `RestoreDeferredAuthoredCloth()`를 통해 원격 메시 미지정·비동기 로드 실패/거절/스켈레톤 불일치·로컬 복귀 등 모든 종료 경로에서 `SetAllowClothActors(true)`, `RecreateClothingActors()`, `RefreshSharedPoseTick()`으로 원본 Cloth를 안전하게 복구한다.
   - 결과: 접속 Cloth 생성 `399 → 200`(플레이어당 정확히 1회), 로컬 `cloth_tick_parts = 1.0`, `local_cloth_reduced_parts = 0.0`, `local_cloth_iterations = 3.08` 유지.

5. **Spellblade 근접 타격 궤적 26종 재베이크 및 전투/장비 PushModel 전환 (`PerfDec202`~`PerfDec204`)**
   - `SK_Spellblade_Leader` 직접 몸체 전환 이후 기존 Spellblade 공격 정의 25종의 `MeleeTrajectory.SourceStamp`가 구버전과 불일치하고 `Twin2`는 비활성 상태였음을 확인했다.
   - 공식 `Scripts/Editor/Bake-SpellbladeMeleeTrajectories.py`(`preflight → apply → verify`)로 Spellblade 근접 공격 26종(타격 창 28개)을 현재 `SK_Spellblade_Leader` 기준으로 재베이크하고 별도 프로세스에서 스탬프 일치와 Data Validation(`VALID`, 오류·경고 0건)을 통과했다. (`DA_Attack_Greatsword_LMB1`은 `ProjectJ.Combat.DedicatedLiveSocketWindows` 비베이크 실소켓 회귀 계약을 유지하기 위해 변경하지 않았다.)
   - `Project_JCombatPresentationComponent.cpp`(`ReplicatedPresentationState`)와 `Project_JEquipmentRuntimeComponent.cpp`(`PublicEquipment`)를 PushModel(`bIsPushBased = true`, `MARK_PROPERTY_DIRTY_FROM_NAME`)로 전환해 서버 Phase 5 `ServerReplicateActors` 최대치를 `8.34 → 5.11ms(-39%)`, `ReplicationPollAndCopyTask` 평균을 `1.45 → 1.22ms(-16%)`로 줄였다.

## 기각·롤백한 실험

- **`SK_Spellblade_head` Nanite (`PerfDec199`)**: `MT_Eyedeco` 반투명 블렌드 때문에 실제 Nanite 전환이 실패(`nanite_cand=1800, nanite_parts=1600`, 클라이언트 경고 3건)하고 이동(`13.71 → 14.79ms`)·GPU(`7.89 → 8.55ms`)가 악화되어 `Saved/Validation/Stage2Backup_20261215/` 백업에서 즉시 원복했다.
- **`EffectsQuality@2/@3` 원격 전투 보간 `RemotePosePopulation=32, RemotePoseHold=0` (`PerfDec200`)**: UE 네이티브 외부 보간(`EnableExternalInterpolation(true)`)이 여전히 231개 병렬 평가 태스크를 그대로 발행하면서 GT `ProjectJLeaderRefresh`가 `+0.27ms`, `GT/Animation`이 `+0.30ms` 악화되고 `Measure-Network.ps1`의 프로파일 계약을 위반해 즉시 롤백했다.

## 측정 환경과 A/B 비교 결과

공식 설치형 UE 5.9 Development Editor, 단일 PC 전용 서버(30Hz) + 루프백 소켓 클라이언트 2개, 총 플레이어 200명 + 전투 NPC 32기 + 활성 Niagara 128개 이상, 1080p `EffectsQuality@3`(Epic), `ScreenBudget=0`, 로컬 Cloth 무감소 조건에서 동일 스크립트(`Measure-Network.ps1`)로 측정했다.

| 지표 (ms, 낮을수록 좋음) | 기준 `PerfDec195` | 1단계 `PerfDec196` | 2단계 `PerfDec198` | 통합 `PerfDec202` | 교차 `PerfDec203` | 최종 `PerfDec204` | 기준 대비 (`195 → 204`) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 이동 평균 / P95 | 14.12 / 15.94 | 14.18 / 16.16 | 13.71 / 15.16 | 13.45 / 15.26 | 13.48 / 15.10 | **13.49 / 15.20** | **-0.63 / -0.74** |
| 점프 전체 평균 / P95 | 14.44 / 17.63 | 14.33 / 17.37 | 14.12 / 17.07 | 13.73 / 16.05 | 13.89 / 16.06 | **13.71 / 16.58** | **-0.73 / -1.05** |
| 이륙 평균 / P95 / 최대 | 16.5 / 25.7 / 28.9 | 15.6 / 20.0 / 25.0 | 15.7 / 23.3 / 24.3 | 14.9 / 20.8 / 23.2 | 14.8 / 21.6 / 23.5 | **14.8 / 19.6 / 22.7** | **-1.7 / -6.1 / -6.2** |
| 착지 평균 / P95 / 최대 | 16.8 / 29.3 / 34.1 | 15.4 / 24.9 / 27.3 | 15.5 / 23.1 / 28.8 | 14.9 / 22.4 / 27.3 | 16.7 / 23.8 / 30.4 | **15.1 / 24.2 / 27.8** | **-1.7 / -5.1 / -6.3** |
| 혼합 전투 평균 / P95 / P99 | 27.36 / 33.32 / 33.86 | 25.36 / 29.35 / 34.63 | 26.05 / 31.41 / 36.12 | 22.23 / 26.18 / 34.99 | 23.94 / 30.00 / 44.92 | **22.27 / 27.21 / 29.38** | **-5.09 / -6.11 / -4.48** |
| 혼합 전투 GT 평균 / P95 | 26.98 / 32.98 | 25.30 / 29.77 | 26.07 / 30.89 | 22.14 / 29.16 | 23.32 / 26.60 | **22.03 / 27.53** | **-4.95 / -5.45** |
| 혼합 전투 GPU 평균 / P95 | 8.49 / 9.74 | 8.33 / 8.73 | 8.20 / 8.52 | 8.16 / 8.31 | 8.20 / 8.29 | **8.13 / 8.22** | **-0.36 / -1.52** |
| 혼합 전투 `GT/Animation` | 15.37 | 13.48 | 13.90 | 10.72 | 10.93 | **10.39** | **-4.98 (-32.4%)** |
| 혼합 전투 `LeaderTickPose` | 9.86 | 7.95 | 8.65 | 6.02 | 6.02 | **5.60** | **-4.26 (-43.2%)** |
| 혼합 전투 `NativeUpdate` | 5.06 | 3.36 | 3.98 | 3.20 | 3.23 | **2.75** | **-2.31 (-45.7%)** |
| 혼합 전투 `WorkerThreadTick` | 117.69 | 91.37 | 90.92 | 69.63 | 72.03 | **71.15** | **-46.54 (-39.5%)** |
| 혼합 전투 `ControlRigEvaluate` | 4.36 | 4.40 | 4.44 | 0.11 | 0.12 | **0.11** | **-4.25 (-97.5%)** |
| `RHI/DrawCalls` (이동/전투) | 7,128 / 7,165 | 7,127 / 7,167 | 5,726 / 5,741 | 5,729 / 5,722 | 5,729 / 5,722 | **5,728 / 5,722** | **-1,400 / -1,443** |
| 접속 Cloth 생성 횟수 | 399 | 399 | 399 | **200** | **200** | **200** | **-199 (-49.9%)** |
| 점프 / 공격 `>250ms` 원격 인원 | 0 / 4 | 0 / 0 | 0 / 28 | 0 / 1 | 0 / 7 | **0 / 0** | **0 / 0** |
| 서버 공격 평균 / 최대 | 33.40 / 36.66 | 33.41 / 35.41 | 33.40 / 35.16 | 33.38 / 35.87 | 33.33 / 34.52 | **33.39 / 35.91** | -0.01 / -0.75 |

## 수행 검증과 미검증 범위

- **수행 검증**
  - 직접 `UnrealBuildTool.exe` `Project_JEditor Win64 Development` 빌드 최신 상태 확인(`Target is up to date`, 오류·경고 0건).
  - C++ 자동화 회귀 `Scripts/Validation/Run-PlayerLocomotionRegression.ps1 -RunName DirectBodyOptFix1`: **184/184 통과**, 경고 0건, 실패 0건(`ProjectJ.Animation.BodyMontageTiming`의 후처리 CVar·옵트아웃 복귀 검증 및 `ProjectJ.PlayerLocomotion.ModularClothTickLifecycle`의 유예 Cloth 복원 검증 포함, 직전 `DirectBodyOptFinal2` 184/184도 통과).
  - Python 단위 테스트 `python -B -m unittest discover -s Scripts/Tests -p "test_*.py" -q`: **126/126 통과**(skipped=5, 오류·실패 0건).
  - Spellblade 근접 공격 26종 재베이크 및 별도 프로세스 Data Validation 검증(`Saved/Validation/BakeCheck_20261215/Verified.json`, 26/26 `VALID`).
  - 동일 조건 200인 네트워크 교차 측정 3회(`PerfDec202`, `PerfDec203`, `PerfDec204` — 후속 버그 수정 2건은 직전 200인 측정 이후 반영되어 184개 C++ 자동화 회귀로 검증했으며 200인 네트워크 재측정은 미수행).
- **원복·보관 자료**
  - `Saved/Validation/Stage2Backup_20261215/`: `SK_Spellblade_Leader.uasset`, `MT_Body.uasset` 및 롤백 완료된 Head 관련 에셋의 SHA-256 백업.
  - `Saved/Validation/BakeCheck_20261215/Backups.json`: 재베이크 전 Spellblade 공격 DA 26종 원본 백업 및 SHA-256 매니페스트.
- **미검증·잔여 과제**
  - 패키징 빌드, 실제 외부망 200개 독립 소켓 연결, 장시간 멀티 직업 실플레이 및 육안 품질 검수는 별도 검증 범위다.
  - 클라이언트 로그에 단일 `Independent Interpolation fell behind (BufferedMS: 259~260)` 경고가 간헐적으로 나타나며, 에디터 전용 서버의 기존 UE 5.9 재질 표현식 경고 121건과 초기화 구간 Governor 상승(1회)은 기존 범위대로 남아 있다.
  - 200인 벤치마크의 Phase 5 공격은 회귀 계약을 유지하는 비베이크 `DA_Attack_Greatsword_LMB1`을 사용하므로, 서버의 비베이크 실소켓 구간(`WorldPreActorTick` 피크)은 별도 벤치마크/구조 과제로 남는다.
