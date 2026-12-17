# 공격·캐스팅 후 순수 런타임 생체역학 회복 아키텍처

갱신일 2026-12-18

12월 18일 [마스터의 가속 보정](Player_Locomotion_Architecture.md)을 0.40으로 조정한 후 공격 회복 전환, 양손 접촉, 원격 포즈를 포함한 UE 자동화 검사를 다시 통과했다. 아래 수치와 녹화는 가속 보정 0.35의 기록이다. 로컬 확인 영상 `Saved/Spellblade-Recovery.mp4`에는 좌클릭 2타·3타, 우클릭, 3타 후 전진과 이동 후 정지가 차례로 들어 있다. 영상과 그 중간 프레임은 저장소에 포함하지 않는다.

## 12월 17일 검증

Spellblade 로컬 PIE에서 동일 입력 순서로 회복 시작(`bSettle`)부터 1.6초간 96개 샘플을 비교했다. 가속·감속 보정은 0.35와 0.20이다. 월드 무기 회전의 연속 쿼터니언 사이 최소각을 합산하고 최대값도 확인했다. 아래 수치는 각 조건 한 회의 기록이다.

| 행동 | 프레임 최대각 변경 전 → 후 | 누적각 변경 전 → 후 |
| --- | --- | --- |
| 제자리 좌클릭 1타 | 5.0° → 5.0° | 273° → 224° |
| 제자리 좌클릭 2타 | 4.7° → 3.1° | 166° → 155° |
| 제자리 좌클릭 3타 | 5.5° → 5.0° | 312° → 217° |
| 3타 후 전진 | 30.2° → 12.4° | 585° → 455° |
| 3타 후 전진하다 정지 | 33.6° → 13.7° | 424° → 348° |

별도 평지 60Hz 재생에서 좌클릭 1~3타, 우클릭, 전진·정지·측면·후진을 포함한 9개 사례를 확인했다. 재접촉 시간 수정 전 전진·측면·후진의 `PalmGrip_L`과 `WeaponGrip_L` 간격이 각각 19.3·20.7·20.3cm에서 한 프레임에 0으로 바뀌었다. 수정 후 같은 프레임에서 각각 18.0·19.2·18.5cm가 남았고 회복 시작 약 0.95초 후 0.1cm까지 좁혀졌다. 첫 공격 중 물리 루트 구간 부재로 근접 판정 경로가 종료된 경고가 있어 적중 여부는 별도 검증 대상이다. 이 측정으로 메시 관통 여부, 다른 직업의 시각 품질, 다중 접속 성능을 판정하지 않는다.

## 12월 17일 회복 경로 변경

공격마다 `UProject_JMontageLocomotionHandoff.AuthoredReturn`으로 원본이 담당하는 부위를 지정할 수 있다. 기존 에셋은 `Auto`로 아래의 길이·가속 테일·종료 자세 판별을 사용한다. `None`은 절차적 회복을 선택한다. `UpperBody`는 원본 척추·쇄골·팔을 유지하고 허용된 경우에만 다리와 골반을 정리한다. `LowerBody`는 다리와 골반을 건드리지 않고 상체 회복을 적용한다. `FullBody`는 해당 공격에서 절차적 회복을 시작하지 않는다. 어느 선택도 이동 잠금, 루트 모션, 콤보 허용 시점이나 피격 취소 조건을 바꾸지 않는다. 상체와 하체가 서로 다른 시점에 복귀하는 클립은 기존 `RecoveryStart`와 실제 슬롯 페이드 구간을 함께 확인한다.

제자리에서 대기 자세를 캐시한 경우 공격 종료 시점과 대기 자세의 두 회전을 기준으로 칼의 복귀 방향을 정한다. 매 프레임 달라지는 팔 자세에서 최단 회전 방향을 다시 선택하면 180° 근처에서 방향이 바뀔 수 있다. 이동 중이거나 캐시가 없으면 관절별 FK를 사용한다. 외측 경로와 칼날 회피를 적용한 뒤 `ApplyArmContinuity`에서 최종 관절 회전을 기록한다.

주손은 정지 시 컴포넌트 공간에서, 이동을 시작하면 직전 자세에 가슴 회전 차이를 적용한 공간에서 따라간다. 프레임당 한도는 주손 정지 298.5°/s, 이동 420°/s, 쇄골과 윗팔 로컬 회전 240°/s, 아래팔과 보조 손목 로컬 회전 540°/s에 평가 시간(최대 1/30초)을 곱한다. 월드 공간의 칼 회전에는 몸통, 액터와 소켓 변환도 포함된다. 회복 진행률이 끝나도 남은 관절 차이를 해소한 뒤 종료한다. 취소·새 공격·프로필 변경·지원하지 않는 LOD에서는 기존 방문의 기록을 재사용하지 않는다.

발이 들려 있는지는 보폭을 정할 때 한 번 판정한다. 목표 발 높이가 변해도 같은 스텝 도중에 조기 착지와 뒤늦은 지지발 정비를 오가지 않는다. 이동으로 하체 회복 비중이 0이 될 때 골반의 위치와 회전은 현재 입력 포즈에 수렴한다.

직접 몸체에서 양손 대기 자세로 돌아갈 때는 수동 보조손 접촉을 억제한 뒤 분리 상태에서 다시 시작한다. 이동하면 제자리의 보조손 FK 동작은 해제하되 재접촉 판정은 유지한다. 공격이 직접 지시하는 양손 접촉은 이 수동 접촉 절차에서 제외한다. 회복 기록은 애니메이션 인스턴스 내부에만 유지하며 추가 복제나 RPC가 없다.

UE 5.9의 `FAnimNode_SkeletalControlBase`는 입력 포즈를 먼저 평가하고 같은 호출에서 골격 제어를 평가한다. `HandContactGoals`는 입력 포즈 평가 중 건너뛴 경우에만 누적 시간을 비우고 정상 경로에서는 골격 제어가 한 번 소비한다. 손잡이가 멀어서 운반 자세의 접촉 가중치가 0이 되면 분리 상태로 전환한다. 운반 자세가 끝나도 프로필의 전방 거리, 도달 범위, 몸통 차폐, 재접촉 확인 시간을 통과한 뒤 접촉 비중을 올린다.

`FProject_JAnimNode_AttackRecovery`는 별도 차용 리턴 모캡 없이 **순수 런타임 C++ 생체역학 솔버**로 공격·캐스팅 직후 포즈에서 전투 대기(Idle) 또는 이동(Motion Matching)으로 자연스럽게 이어 주는 공용 플레이어 애니메이션 계층이다. 공용 마스터의 본 체인과 그립 프로필에서 주손, 보조손 역할과 회복 템포를 읽는다. 리타깃 팔로워에서는 마스터의 회복 포즈를 대상 몸체의 손 접촉과 합성한다.

## 1. 핵심 설계 원칙

- **Zero Borrowed Mocap (`Mode 1` 기본값):** 다른 공격 클립의 리턴 모션을 잘라 붙이지 않는다. `ProjectJ.Animation.AttackRecoveryPose = 1`이 기본값이며, `0`으로 비교/바이패스할 수 있다.
- **표현 전용:** 루트 모션, 이동 입력, GAS 콤보 창과 판정은 기존 소유자가 처리한다. 전용 서버, 모든 메시의 예상 LOD 2 이상, 원격 `NearCompactMM` 초과에서는 소스 포즈를 통과시킨다. 전용 서버와 제외 LOD에서도 엔진의 소스 그래프는 자체 정책대로 평가한다.
- **스레드 경계:** 엔진의 GT 애니메이션 갱신에서 몽타주와 장비를 읽고, 그래프 업데이트 전에 `FProject_JCharacterAnimInstanceProxy`에 프레임을 게시한다. AnimGraph의 기존 `RecoveryFrame` 핀은 저장된 마스터와의 호환성을 위해 남긴다. 네이티브 솔버는 프록시에서 복사한 프레임을 읽는다.
- **평가 시계:** URO가 업데이트와 평가를 다르게 실행할 때 업데이트 델타를 합산하고 실제 평가 때 한 번 소비한다. 평가당 회복 진행 시간은 최대 100ms다. 정지 회복은 팔 IK와 몸통 보정 후의 주손 컴포넌트 회전을 평가당 최대 9.95°로 제한한다. 무기 부착·리타깃과 액터 회전은 최종 월드 칼날 각도에 별도로 기여한다.
- **데이터 에셋 최소화:** 물리 솔버 내부 상수(필터 시간상수, 회피 반경 등)는 C++ 내부에서 캡슐화하고, [Project_JHandGripProfile.h](../../../Source/Project_JCharacter/Public/Animation/Project_JHandGripProfile.h)에는 디자이너가 직업별 템포와 보조손 스타일만 고를 수 있는 고수준 옵션(`FProject_JAttackRecoverySettings`, `EProject_JOffHandReadyStyle`, `RecoveryOffHandRejoinStartPhase`, `RecoveryPassiveGripSuppressEndPhase`)만 노출한다.

## 2. 다직업·다무기 무충돌 공존 구조 (3-Tier 자동 판별)

몽타주의 제작 리턴 길이와 유효한 마스터 본 체인, 실제 종료 포즈로 경로를 선택한다.

| 직업 / 공격 유형 | 자동 판별 조건 | 런타임 동작 |
| :--- | :--- | :--- |
| **전신 제작 리턴 보유** (향후 추가 직업) | 유효한 다리·팔 체인 + `bAuthoredUpperReturn` + `HipDrop < 4cm` + `MaxFootSpan < 7cm` + `HandTravel < 14cm` | `bRecoveryBypassedAlreadyIdle = true`로 **첫 분류 뒤 솔버 바이패스** (제작 리턴 보존) |
| **상체만 제작 리턴 보유** (예: 대검 `LMB2`/`RMB2`) | 가속 테일 없고 `AuthoredReturnLen >= 0.55s` 또는 `bKeepReturnTravelUntilMoveInput` | 상체 외측 IK 스킵(`bSkipOuterIK`), **하체 1스텝 + 허리 점진적 기립**(`1.05~1.35s`)만 수행해 Motion Matching Idle 급끌림 방지 |
| **리턴 없음 / 가속 테일** (예: 스펠블레이드 `BasicCut01`/`RightAttack`, 대검 `LMB1`) | 가속 테일(`SegRate > 1.25x`) 또는 짧은 복귀 구간 | **전신 순수 런타임 회복**(`1.40~1.65s` Effort 자동 스케일) + 무기 3D 회피 + 보조손 순수 FK → `85%..99%` 소켓 캐치 |
| **한손 / 쌍수 / 방패 / 맨손 / 왼손잡이** | 보조 그립 소켓 유효 여부, 가드 손 간격 24cm, `CounterBalanceSide`/`KeepOwnIdle`, 주손 본 또는 손바닥 소켓 | 양손 지연 캐치 비활성(고유 Idle로 직접 Dead Blend), 무기 팁 소켓 미존재 시 손목/전완 회피로 안전 폴백 |

## 3. 파이프라인 및 핵심 솔버

1. **Idle 패시브 캐시 + 몽타주 잔여 마스킹:**
   - 전투 Idle 정지 중 `CachedIdle*`를 약 8Hz(`IdleCacheCooldown = 0.125s`)로 패시브 캐싱하고, 스타일·무기·몸체 변경 또는 복귀 경로 재활성화 시 무효화한다.
   - 회복 초입에 `DefaultSlot`의 가속 몽타주 테일(`MontageSlotWeight`)이 남아 있더라도 `CachedIdle`과 가중 블렌드해 회복 타깃 오염과 검 튐을 원천 차단한다.
2. **5-Spine 연속 Dead Blending (`spine_01..spine_05`, `neck_01`, `clavicle_l/r`) 및 전정안구(Head/Gaze) 시선 안정화:**
   - UE5 5-Spine(Manny/Quinn)과 3-Spine 커스텀 리그를 모두 자동 지원하며, 최상단 유효 흉추(`TopSpineBone`)를 기준으로 `BuildTorsoFrame`을 계산한다.
   - `BuildTorsoFrame`은 레퍼런스 포즈에서 1회 도출한 `RefForwardCrossSign`과 `Cross(Right, Up)` 외적으로 가슴 전방을 계산하므로, 90°~180° 비틀림·급선회에서도 좌표계 180° 반전이 발생하지 않는다.
   - `spine_01..spine_05`는 회전뿐 아니라 로컬 위치(`AnchorSpineLocalPos`/`CachedIdleSpineLocalPos`)도 함께 마스킹·블렌딩해, 바닥에 무릎 꿇는 몽타주(`BasicCut03Ground` 등)의 테일 이동이 골반과 겹쳐 상체가 짧아지는 현상을 차단한다.
   - 깊은 무릎 꿇기/낮은 런지(`HipDrop` 최대 `85cm`까지 하체 회복 유지, `DeepCrouchFactor`)에서는 **척추 기립을 선행(`SpineEndFrac` 단축, 본당 외삽 `1.0~2.4°` 분산 제한)하고 골반 상승을 살짝 뒤따르게(`HipRiseHold`)** 동기화해 하체만 먼저 펴지며 상체가 접히는 현상을 방지한다.
   - `neck_01`·`neck_02`·`head`의 로컬 회전까지 모두 앵커·Idle 캐시에 포함해 회복 첫 프레임 `0.0°` 연속성을 보장하며, 이미 준비된 `ArmCS`를 재사용해(추가 포즈 복사 0회) 컴포넌트 공간 머리 회전이 공격 직후 `0..34%`(이동 시 `0..24%`) 구간에서 정면 Idle 시선으로 선행 복귀하도록 `neck_01`(45%)·`neck_02`(20%)·`head`(35%)(1-neck 리그는 55%/45%)에 해부학적 상한 `40°` 이내의 역회전을 `84%` 강도로 분배한다. 덕분에 무기를 감아 돌릴 때 고개가 무기를 따라 과도하게 돌아가지 않으면서도 `~16%`의 미세한 자연 추종감을 유지한다.
3. **하체 발 고정 1스텝 & Soft-IK 기립:**
   - 정지 회복 시 `SwingFoot`을 4단계(관성 흡수 → 체중 이동 + 외측 1스텝 → 지지발 정리 → Soft-IK 기립)로 복귀해 무릎 팝과 발 미끄러짐을 억제한다.
   - 이동 입력이나 공중 전환 시 즉시 `bLowerBodyReleased = true`를 래치해 하체를 모션 매칭에 부드럽게 넘기고 상체만 회복한다. 같은 방문 안의 착지나 입력 해제는 하체를 재획득하지 않는다. 다리 솔버만 제외된 정지 포즈는 정지 상체 시계와 손목 상한을 유지한다.
   - 스텝은 소스의 컴포넌트 공간 발목 높이와 이동 곡선을 사용한다. 마스터의 기존 FootPlacement 경로 및 표시 몸체의 FootClearance는 지형 접촉을 처리한다. 모델의 양 끝 발목 높이 중 최솟값을 재적용하던 `FloorZ`는 지형을 읽지 않아 제거했다. Soft-IK는 컴포넌트 공간에서 다리 길이와 수평 오프셋으로 최대 골반 높이를 구한다. 캡처에서 지지발도 높이 들려 있으면 스윙이 체중을 넘기기 전에 지지발부터 내린다.
4. **무기손 Torso-Relative 외측 아크 + 전완·3D 칼날 실린더 회피:**
   - 공격/회복 활성 구간에서만 캐시된 `UProject_JWeaponPresentationComponent`에서 `WeaponGroundProbe_Tip` 소켓을 조회해 실제 칼날 축(`WeaponBladeAxisInHandLocal`)과 길이를 얻는다(평상시 이동/Idle 게임 스레드 비용 0).
   - `EvaluateOuterArcHandPosition`이 가슴 바깥쪽으로 손목 목표를 만든다. 가드가 유한 높이 구간으로 잘린 실제 전체 칼날 선분의 최소 방사 거리를 구하고, 필요할 때 최대 24° 팁 편향과 위치 보정을 적용한다. 그 뒤 손과 어깨 사이의 원위 구간을 다시 검사한다. 전완 폴과 팔 길이, 목표 필터 및 최종 FK/IK 혼합을 통과한 메시의 관통 여부는 별도 측정 대상이다.
   - 단일 라이브 `FCSPose`를 시작 노력도와 목표 읽기에 공유한다. 골반 아래 다리와 상완 아래 팔은 해당 체인만 FK로 합성하고, 솔브 결과를 부모 기준 로컬 변환으로 되돌린다. 정지 전신 회복의 전체 포즈 복사는 종전 정상 4회에서 2회로 줄었으며, 양쪽 사지 경로의 전체 로컬 변환 순회를 제거했다. `ProjectJ_AttackRecovery_Evaluate`와 `ProjectJ_AttackRecovery_Solve`로 CPU 추적에서 확인할 수 있다.
5. **역방향 급선회(`90°~180°`) 이동 회복:**
   - `ActorYaw`와 라이브 상체 전방 회전(`MaxTurnDeg`)을 동시 측정해 급선회 시 `0.28~0.42s` 템포로 단조 진행(`UpperProgress`)하며, 윗등(`spine_03..05`)·쇄골(`clavicle`)·무기 팔 FK 완료 시점을 함께 가속한다.
   - 이동·급선회 중에는 손목 회전을 컴포넌트 공간 `GoalPrimaryHand`로 이중 `Slerp`하지 않고 로컬 FK 손목 회전(`InHand`)을 유지해 180° 최단 보간이 하방으로 꺾이는 현상을 차단하며, 순수 수평 외측 클리어런스와 **Torso-Relative 손목 각속도 가드(`<= 14°/eval`, `420°/s`)**로 몸통 회전에는 지연 없이 1:1 추종하면서 단일 프레임 손목 튐·칼날 낙하를 방지한다.
6. **보조손 100% 순수 FK + 85% 지연 소켓 캐치:**
   - `AttackRecovery`는 보조손을 FK로 평가한다. 하류 손 접촉 노드가 무기 소켓 IK를 담당한다.
   - 정지 양손 무기는 기본 설정에서 58%부터 FK 대기 자세에 합류한다. 솔버가 해당 포즈의 `UpperProgress`를 게시한다. 직접 몸체의 `HandContactGoals`는 입력 포즈의 속성에서 그 페이즈를 읽고, 팔로워는 리더의 마지막 완료 평가를 사용한다. 기본 85%부터 패시브 그립만 부드럽게 켜며 99%에 완료한다. 짧은 홀드나 LOD 건너뜀에 별도 명목 시계를 적용하지 않는다.
   - 직접 몸체에서 목표 마커가 도달 가드를 적용했다면 뒤의 Guided IK는 같은 목표에 가드를 재적용하지 않는다. 마커 없이 직접 타깃을 받는 Guided IK는 거리, 몸통 차폐, 양손 대칭과 히스테리시스를 적용한다.
   - 키 기반 독립 무기 모션과 주손을 직접 덮는 노티파이는 접촉을 소유하며, 마스터는 그동안 소스 포즈를 캡처한다. 소스 포즈를 따르는 자동 무기 모션과 몽타주 가중치 기반 `ContactRecovery`에는 마스터 회복이 계속 공급된다. 보조손 전용 노티파이는 기존 접촉을 유지하고 캐치 곡선은 패시브 접촉에 적용한다.
7. **MMO 네트워킹 및 캐스팅 지원:**
   - 원격 프록시(`!bIsLocallyControlled`)는 로컬 입력 부재를 보완해 `GroundSpeed >= 35`, `0.06s` 임계치로 이동 전환을 동기화한다.
   - `CastUpperBody`의 보행 허리 커플링은 별도로 평가한다. 기존 정지 다리 포즈 창이 있는 캐스트의 정지 지지는 저작 경로가 소유한다.

## 4. 주요 소스 위치

- [Project_JHandGripProfile.h](../../../Source/Project_JCharacter/Public/Animation/Project_JHandGripProfile.h): 회복 템포·보조손 준비 스타일·85% 캐치 비율 설정
- [Project_JBiomechanicalRecovery.h](../../../Source/Project_JCharacter/Private/Animation/Project_JBiomechanicalRecovery.h) / [Project_JBiomechanicalRecovery.cpp](../../../Source/Project_JCharacter/Private/Animation/Project_JBiomechanicalRecovery.cpp): Dead Blending, `BuildTorsoFrame`, 외측 아크, 전완·3D 칼날 회피, 해부학적 팔꿈치 폴, Soft-IK 골반 클램프
- [Project_JAnimNode_AttackRecovery.h](../../../Source/Project_JCharacter/Public/Animation/Project_JAnimNode_AttackRecovery.h) / [Project_JAnimNode_AttackRecovery.cpp](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNode_AttackRecovery.cpp): 워커 스레드 애니메이션 노드 본체
- [Project_JPlayerAnimInstance.h](../../../Source/Project_JCharacter/Public/Animation/Project_JPlayerAnimInstance.h) / [Project_JPlayerAnimInstance.cpp](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp): GT 스냅샷 수집, 다직업 자동 판별, 무기 팁 지연 조회, 소유권 페이즈 제공
- [Project_JBodyAnimInstance.cpp](../../../Source/Project_JCharacter/Private/Animation/Project_JBodyAnimInstance.cpp): `85%..99%` 보조손 소켓 캐치 인계

## 5. 감사와 검증

### 코드와 에셋 대조

- 몽타주 방문과 장비 식별자가 바뀌면 이전 회복 및 접촉 소유권을 폐기한다. 동일 마스터의 LOD 0↔1에서 사용 본 체인이 같으면 캡처를 유지한다. LOD 2, 사망, 탑승, 피격, 회피에서 제외된 방문은 복귀 후 다시 시작하지 않는다. 늦은 첫 평가가 같은 활성 방문의 캡처 구간을 놓친 경우 현재 소스 포즈에서 시작한다.
- `2087e9ef`의 일곱 변경 에셋은 현재 로컬 SHA-256이 LFS 포인터와 모두 일치한다. 변경 범위는 대검 몽타주 네 개와 시퀀스 하나, 스펠블레이드 캐스트 시퀀스 하나, 공용 마스터 하나다.
- 폐기된 Plan A 차용 모캡 5개(`Content/Anim_Assets/Shared/Recovery/`)와 `Scripts/Authoring/Build-SharedRecoveryArchetypes.py`는 소스·설정·스크립트·제작 문서 및 PIE 에셋 레지스트리에서 하드·소프트·관리 참조 0건을 재확인한 뒤 제거했다.

### 회귀 기준

- `2087e9ef` 문서는 기존 빌드와 자동화 7종의 성공, 스펠블레이드 30fps PIE에서 정지 검 1프레임 변화량 9.9°~10.0°, 정지 중심선 이격 `hand_r >= 38.0cm`, `elbow_r >= 20.1cm`, `hand_l >= 27.4cm`을 기록했다. 이 수치는 감사 변경 전 기준이다.
- 신규 `ProjectJ.Animation.BiomechanicalRecovery` 테스트는 360° 몸통 축, 양손 교차 아크와 칼날 선분, 데드블렌드와 Soft-IK, 보조손 히스테리시스, 회복 방문·중단·히치·바이패스를 검사한다.

### 감사 변경의 검증 상태

- 공백 오류 검사와 제작 스크립트 두 개의 Python 구문 검사를 통과했다. 독립 수치 대조에서 양손 교차 궤적 50표본의 최소 방사 이격은 손목 목표 44.81cm, 팔 원위부 목표 16.66cm, 전체 칼날 목표 0.10cm였다.
- 설치된 UE 5.9의 직접 `UnrealBuildTool.exe Project_JEditor Win64 Development -WaitMutex -NoUBA` 빌드가 통과했다. 최초 UBA 세션 폴더 생성 오류를 기록하고 사용자 승인 후 해당 UBT만 종료했다. 최종 네이티브 자동화는 기존 7종과 신규 5종 모두 성공했고, 테스트 실패와 경고는 0건이다. 빌드 로그 `Saved/Validation/BiomechanicalRecoveryAudit_20261206/BuildNoUBA_SupportFoot.log` · 자동화 결과 `Saved/Validation/BiomechanicalRecoveryAudit_20261206/AutomationSupportFoot/index.json`
- 30fps 실제 PIE 입력으로 스펠블레이드 `BasicCut01`·`RightAttack`과 대검 `LMB1`·`LMB2`·`RMB2`를 평지 정지, 방향 반전, 12° 경사와 계단에서 11개 실행했다. 정지 프레임 최대 칼날 방향 변화량은 평지 `BasicCut01 8.52°`, `RightAttack 9.91°`, 대검 `LMB1 9.50°`, `LMB2 1.42°`, `RMB2 0.84°`였다. 12° 경사 `BasicCut01 8.53°`과 계단 `LMB1 9.52°`를 확인했다. 최종 PIE 지표 `Saved/Validation/BiomechanicalRecoveryAudit_20261206/PIE_Mode1_FinalMetrics.json`
- 스펠블레이드 150° 역방향 급선회에서는 소스 무기 모션에서 몽타주 가중치 기반 `ContactRecovery`를 거쳐 파지로 인계했다. Mode 0 대비 캐릭터 기준 각도 변화량은 45.15°에서 25.07°로 감소했다. 대검 `LMB1` 급선회는 캐릭터 기준 27.71°에서 24.39°로 줄었으며, 월드 기준 최대 변화량은 38.20°에서 40.06°였다. 대조한 열한 경로의 마지막 공격 활성 표본은 일치했다. Mode 0/1 대조 `Saved/Validation/BiomechanicalRecoveryAudit_20261206/PIE_Final_Flat_A_B.json`
- 12° 경사에서 지지발 착지 수정 후 회복 0.22~0.53초 구간의 지면에 가까운 발볼 높이 중앙값은 3.25cm였다. 수정 전 평면 추정치는 18.42cm였다. 같은 시작 높이의 지형 대조에서는 12° 경사의 마지막 발볼 높이가 Mode 0과 Mode 1에서 모두 약 2.34~2.58cm였다. 계단의 마지막 발볼은 두 모드 모두 충돌면 아래 약 17cm였다. 테스트 대검 몸체의 계단 접촉 제약은 남아 있다. 지형 충돌 트레이스 `Saved/Validation/BiomechanicalRecoveryAudit_20261206/PIE_Grounded_Terrain_A_B.json`
- 동일한 최종 시계와 무기 인계를 사용한 지지발 수정 직전 단일 PIE 트레이스에서 회복 솔버 514회, 회당 평균 약 11μs, 최대 112μs를 관찰했다. 원격 군중이나 전용 서버의 부하 수치에는 해당하지 않는다.
- 스펠블레이드는 `ABP_Spellblade_Body` 직접 후처리 경로를 실행했다. 대검 테스트는 `SKM_Manny_Simple` 마스터 직접 몸체에서 수행했다. 테스트 픽스처에서 대검 발도 몽타주가 자연 부착을 완료하지 않아, 공격 검증 시작 전에 발도 소켓을 명시적으로 연결했다. 현재 체크아웃에서 대검의 이전 Bip01 표시 몸체 패키지를 찾지 못했다. Bip01 팔로워, 새 무기 유형, 원격 복제 지연, 실제 LOD 왕복, 전용 서버와 대규모 교전은 별도 런타임 검증 범위다. 표시 메시의 피부 관통은 수학 테스트의 목표 선분과 구분해서 평가해야 한다.
- **2026-12-07 고개 시선 안정화, 깊은 무릎 꿇기 기립, 전환 멈칫 제거 및 급회전 팔·손목 추종 개선 검증:** `BasicCut03Ground`(좌클릭 3타)와 `RightAttack`의 30fps PIE 실측에서 `bValidHipSpan` 상한 `85cm` 확대, `DeepCrouchFactor` 척추 선행 기립, 5-Spine 외삽 분산 축소, `spine_01..05` 로컬 위치 마스킹·블렌딩, `neck_01`/`neck_02`/`head` 로컬 앵커 + 전정안구 시선 안정화를 반영했다. 또한 Dead Blending·팔 페이즈의 3차 `SmoothStep` 전환과 초반 홀드(`HipRiseHold`/`SpineHold`/`HoldArm`) 축소로 공격 종료 직후의 멈칫 구간을 제거했고, 급회전(`PivotTurnWeight`) 시 `EffectiveUpperDur(0.28~0.42s)`·무기 팔 FK·`spine_03..05`/`clavicle` 추종 가속과 이동 중 로컬 FK 손목 유지 + Torso-Relative 손목 각속도 가드를 적용해 급선회 중 칼날 1프레임 급변(`63.7° → 46.1°` 월드 기준) 및 손목 하방 꺾임을 해소했다. 최신 30fps PIE 포트폴리오 캡처에서 정지 `BasicCut01`/`RightAttack` 칼날 1프레임 변화량 `8.6°~10.0°`·몸통 이격 `hand_r >= 38.8cm`·`elbow_r >= 20.1cm`, 급회전 이격 `hand_r >= 31.9cm`를 확인했으며, direct `UnrealBuildTool.exe` 빌드와 네이티브 자동화 테스트 통과(`TESTS_EXIT=0`, 실패 0건)를 재확인했다.
