# 공격·캐스팅 후 순수 런타임 생체역학 회복 아키텍처

갱신일: 2026-12-06.

`FProject_JAnimNode_AttackRecovery`는 별도 차용 리턴 모캡 없이 **순수 런타임 C++ 생체역학 솔버**로 공격·캐스팅 직후 포즈에서 전투 대기(Idle) 또는 이동(Motion Matching)으로 자연스럽게 이어 주는 공용 플레이어 애니메이션 계층이다. 특정 직업(예: Spellblade) 전용이 아니라 공통 `ABP_Player_Master` + `UProject_JPlayerAnimInstance` + `UProject_JHandGripProfile` 계약을 통해 **모든 현재·미래 직업(양손·한손·쌍수·방패·스태프·활·맨손·왼손잡이 포함)**에 동일하게 적용된다.

## 1. 핵심 설계 원칙

- **Zero Borrowed Mocap (`Mode 1` 기본값):** 다른 공격 클립의 리턴 모션을 잘라 붙이지 않는다. `ProjectJ.Animation.AttackRecoveryPose = 1`이 기본값이며, `0`으로 비교/바이패스할 수 있다.
- **게임플레이·물리 비침투:** 루트 모션, 이동 입력, GAS 콤보 윈도우, 타격 판정 수명을 절대 변경하지 않으며, 전용 서버(`NM_DedicatedServer`)와 원거리 LOD(`LOD > 1` 또는 `RemoteLocomotionLOD > NearCompactMM`)에서는 즉시 0ms 바이패스한다.
- **제로 힙 할당 & 100% 워커 스레드 안전:** `UProject_JPlayerAnimInstance::UpdateAttackRecoveryPresentation`이 게임 스레드에서 불변 스냅샷(`FProject_JAttackRecoveryFrame`)을 게시하고, 모든 솔버 연산은 `Evaluate_AnyThread`의 고정 스택 메모리(`TStaticArray`, `TInlineAllocator`)만으로 수행한다.
- **데이터 에셋 최소화:** 물리 솔버 내부 상수(필터 시간상수, 회피 반경 등)는 C++ 내부에서 캡슐화하고, [Project_JHandGripProfile.h](../../../Source/Project_JCharacter/Public/Animation/Project_JHandGripProfile.h)에는 디자이너가 직업별 템포와 보조손 스타일만 고를 수 있는 고수준 옵션(`FProject_JAttackRecoverySettings`, `EProject_JOffHandReadyStyle`, `RecoveryOffHandRejoinStartPhase`, `RecoveryPassiveGripSuppressEndPhase`)만 노출한다.

## 2. 다직업·다무기 무충돌 공존 구조 (3-Tier 자동 판별)

향후 제작 방식이 서로 다른 직업·무기가 추가되어도 별도 분기 하드코딩이나 충돌 없이 자동으로 동작한다.

| 직업 / 공격 유형 | 자동 판별 조건 | 런타임 동작 |
| :--- | :--- | :--- |
| **전신 제작 리턴 보유** (향후 추가 직업) | `bAuthoredUpperReturn` + `HipDrop < 4cm` + `MaxFootSpan < 7cm` + `HandTravel < 14cm` | `bRecoveryBypassedAlreadyIdle = true`로 **즉시 0ms 바이패스** (제작 리턴 보존) |
| **상체만 제작 리턴 보유** (예: 대검 `LMB2`/`RMB2`) | 가속 테일 없고 `AuthoredReturnLen >= 0.55s` 또는 `bKeepReturnTravelUntilMoveInput` | 상체 외측 IK 스킵(`bSkipOuterIK`), **하체 1스텝 + 허리 점진적 기립**(`1.05~1.35s`)만 수행해 Motion Matching Idle 급끌림 방지 |
| **리턴 없음 / 가속 테일** (예: 스펠블레이드 `BasicCut01`/`RightAttack`, 대검 `LMB1`) | 가속 테일(`SegRate > 1.25x`) 또는 짧은 복귀 구간 | **전신 순수 런타임 회복**(`1.40~1.65s` Effort 자동 스케일) + 무기 3D 회피 + 보조손 순수 FK → `85%..99%` 소켓 캐치 |
| **한손 / 쌍수 / 방패 / 맨손 / 왼손잡이** | `GoalHand` 간격 `>= 24cm` 또는 `CounterBalanceSide`/`KeepOwnIdle`, `PrimaryArm.Hand` 기반 주손 자동 판별 | 양손 지연 캐치 비활성(고유 Idle로 직접 Dead Blend), 무기 팁 소켓 미존재 시 손목/전완 회피로 안전 폴백 |

## 3. 파이프라인 및 핵심 솔버

1. **Idle 패시브 캐시 + 몽타주 잔여 마스킹:**
   - 전투 Idle 정지 중 `CachedIdle*`를 약 8Hz(`IdleCacheCooldown = 0.125s`)로 패시브 캐싱하고, 스타일/무기 교체(`StyleCacheKey`) 시 즉시 무효화한다.
   - 회복 초입에 `DefaultSlot`의 가속 몽타주 테일(`MontageSlotWeight`)이 남아 있더라도 `CachedIdle`과 가중 블렌드해 회복 타깃 오염과 검 튐을 원천 차단한다.
2. **5-Spine 연속 Dead Blending (`spine_01..spine_05`, `neck_01`, `clavicle_l/r`):**
   - UE5 5-Spine(Manny/Quinn)과 3-Spine 커스텀 리그를 모두 자동 지원하며, 최상단 유효 흉추(`TopSpineBone`)를 기준으로 `BuildTorsoFrame`을 계산한다.
   - `BuildTorsoFrame`은 레퍼런스 포즈에서 1회 도출한 `RefForwardCrossSign`과 `Cross(Right, Up)` 외적으로 가슴 전방을 계산하므로, 90°~180° 비틀림·급선회에서도 좌표계 180° 반전이 발생하지 않는다.
3. **하체 발 고정 1스텝 & Soft-IK 기립:**
   - 정지 회복 시 `SwingFoot`을 4단계(관성 흡수 → 체중 이동 + 외측 1스텝 → 지지발 정리 → Soft-IK 기립)로 복귀해 무릎 팝과 발 미끄러짐을 억제한다.
   - 이동 입력이나 공중 전환 시 즉시 `bLowerBodyReleased = true`를 래치해 하체를 모션 매칭에 부드럽게 넘기고 상체만 회복한다.
4. **무기손 Torso-Relative 외측 아크 + 전완·3D 칼날 실린더 회피:**
   - 공격/회복 활성 구간에서만 캐시된 `UProject_JWeaponPresentationComponent`에서 `WeaponGroundProbe_Tip` 소켓을 조회해 실제 칼날 축(`WeaponBladeAxisInHandLocal`)과 길이를 얻는다(평상시 이동/Idle 게임 스레드 비용 0).
   - `EvaluateOuterArcHandPosition`은 반대측 `148°` 한계 내 앞쪽 반구 원통 궤적으로 이동시키며, `EnforceBladeAndTorsoClearance`가 $O(1)$ 연산으로 **손목 + 어깨~손목 전완 선분 + 3D 칼날 선분**의 몸통/목/머리 실린더 침투를 막고 필요 시 칼끝을 외측으로 최대 `24°` 자연스럽게 비켜 세운다.
   - `ComputeAnatomicalElbowPole`을 `SolveGuidedArm`의 `ExplicitElbowGuide`로 블렌드 전달해 교차 슬래시 직후에도 팔꿈치가 흉곽 안쪽으로 파고들지 않으며, `TorsoQuat` 기준 지수 필터 + 선속도/각속도 상한으로 단발 튐을 차단한다.
5. **역방향 급선회(`90°~180°`) 이동 회복:**
   - `ActorYaw`와 라이브 상체 전방 회전(`MaxTurnDeg`)을 동시 측정해 `0.48~0.58s` 템포로 단조 진행(`UpperProgress`)하며, 무기쪽 골반 바깥을 낮게 감아 도는 스윕 궤적과 선형 `UpperPhase` 종료 페이드(`0.54..0.94` / `0.76..1.00`)로 이동 캐리 자세에 매끄럽게 합류한다.
6. **보조손 100% 순수 FK + 85% 지연 소켓 캐치:**
   - `AttackRecovery` 내부에서는 보조손 IK를 일절 실행하지 않는다(치킨윙·이중 IK 충돌 원천 제거).
   - 정지 양손 무기 시 `0..58%` 순수 FK(몸통 침투 시에만 `upperarm_off` 단일 본 로컬 스윙 `<= 26°` 가드) → `58..96%` 대기 포즈 합류 후, 하류 `UProject_JRetargetAnimInstance`가 `85%..99%` 구간에서 `WeaponSocket_LeftHand` IK를 부드럽게 인계받는다. 이동 시작 시에는 보조손을 즉시 해제해 달리기 팔 스윙에 합류시킨다.
7. **MMO 네트워킹 및 캐스팅 지원:**
   - 원격 프록시(`!bIsLocallyControlled`)는 로컬 입력 부재를 보완해 `GroundSpeed >= 35`, `0.06s` 임계치로 이동 전환을 동기화한다.
   - `CastUpperBody` 슬롯 캐스팅은 독립적으로 정지 지지 스탠스 및 보행 허리 커플링(`EvaluateCastStanceBrace`)을 제공한다.

## 4. 주요 소스 위치

- [Project_JHandGripProfile.h](../../../Source/Project_JCharacter/Public/Animation/Project_JHandGripProfile.h): 회복 템포·보조손 준비 스타일·85% 캐치 비율 설정
- [Project_JBiomechanicalRecovery.h](../../../Source/Project_JCharacter/Private/Animation/Project_JBiomechanicalRecovery.h) / [Project_JBiomechanicalRecovery.cpp](../../../Source/Project_JCharacter/Private/Animation/Project_JBiomechanicalRecovery.cpp): Dead Blending, `BuildTorsoFrame`, 외측 아크, 전완·3D 칼날 회피, 해부학적 팔꿈치 폴, Soft-IK 골반 클램프
- [Project_JAnimNode_AttackRecovery.h](../../../Source/Project_JCharacter/Public/Animation/Project_JAnimNode_AttackRecovery.h) / [Project_JAnimNode_AttackRecovery.cpp](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNode_AttackRecovery.cpp): 워커 스레드 애니메이션 노드 본체
- [Project_JPlayerAnimInstance.h](../../../Source/Project_JCharacter/Public/Animation/Project_JPlayerAnimInstance.h) / [Project_JPlayerAnimInstance.cpp](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp): GT 스냅샷 수집, 다직업 자동 판별, 무기 팁 지연 조회, 소유권 페이즈 제공
- [Project_JRetargetAnimInstance.cpp](../../../Source/Project_JCharacter/Private/Animation/Project_JRetargetAnimInstance.cpp): `85%..99%` 보조손 소켓 캐치 인계

## 5. 검증 요약 (2026-12-06)

- Direct `UnrealBuildTool.exe` `Project_JEditor Win64 Development` 증분 빌드 통과 (0 errors).
- 네이티브 자동화 테스트 **7/7 통과**: `HandContactConversion`, `HandContactRig`, `SecondaryHandContact`, `ComboBlendOutWindows`, `ComboInputSubscription`, `WeaponAttackLifetime`, `ProductionGraph`.
- 스펠블레이드 30fps 고정 타임스텝 PIE 텔레메트리 및 전 프레임 육안 검수(`BasicCut01` 정지, `RightAttack` 정지, `BasicCut01` 150° 역방향 급선회 이동):
  - 정지 회복 최대 칼날 1프레임 변화량: `9.9°~10.0°` (수정 전 `92.8°~131.4°`)
  - 정지 회복 중심선 최소 이격 거리: `hand_r >= 38.0cm`, `elbow_r >= 20.1cm`, `hand_l >= 27.4cm` (수정 전 `elbow_r` 최소 `4.8cm`)
- **남은 검증 범위:** 시각 PIE 캡처는 스펠블레이드 기준이며, 대검 및 향후 추가될 전신 제작 리턴/왼손잡이/쌍수 직업의 최종 시각 외형은 해당 직업 PIE 시점에 추가 검수한다.
