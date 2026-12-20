# 스펠블레이드 스킬 구현·개선 인계

2026-12-20. 시작점은 [칼리스타 제작과 검증](Spellblade_Calista.md)이다. 전투 방향은 [스킬과 검흔](../../Combat/Authoring/SpellbladeArts.md), [기동과 대규모 연출](../../Combat/Authoring/SpellbladeMobility.md), [입력과 모든 후속](../../Combat/Authoring/SpellbladeChainGuide.md)을 따른다.

## 직업별 실행 경로

| 직업 ID | 캐릭터 BP | 시작 무기 | 전투 스타일 DA | 전투 레이어 |
| --- | --- | --- | --- | --- |
| `Spellblade` | `BP_Spellblade` | `DA_Spellblade_Equip` | `DA_CombatStyle_Spellblade_Longblade` | `ABP_Spellblade` |
| `GreatSword` | `BP_Greatsword` | `DA_Greatsword_Equip` | `DA_CombatStyle_Greatsword` | `ABP_Greatsword_Basic` |

두 캐릭터는 `BP_Player_Master`와 `ABP_Player_Master`를 공유한다. 각 직업의 기본 전투 스타일은 자신의 시작 무기와 동일한 DA를 사용하며 각자 입력 매핑, 커맨드, 콤보, 공격 정의와 몽타주를 선택한다. `GA_Spellblade`는 두 스타일의 데이터를 실행하는 공통 근접 어빌리티다. `GA_Spellblade_MovementDash`는 Spellblade 스타일만 부여한다. `GreatSword` 저장 ID는 유지한다. 기본 대검 전투 에셋의 옛 경로와 ID는 현재 `Greatsword` 이름으로 리디렉트된다.

`BP_Project_JGameMode.PlayerPawnClassesByJob`이 PlayerState에 확정된 직업의 첫 스폰과 리스폰을 결정한다. 시작 무기는 저장 프로필이 연결되지 않은 빈 슬롯의 초기값이다. 저장된 장비를 가진 캐릭터의 무기를 다시 지급하거나 덮어쓰지 않는다. 직업을 정하지 않은 기본 맵 세션은 `BP_Spellblade`로 시작한다.

## 원본과 프로젝트 경로

| 대상 | 위치 |
| --- | --- |
| 몸체·접촉·후처리 | `/Game/Characters/Spellblade`. `SK_Spellblade_Leader`, `DA_HGP_Spellblade_UE5`, `ABP_Spellblade_Body` |
| 무기 | `/Game/Weapons/Spellblade`와 [편집 원본](../../../SourceArt/Weapons/Calista/README.md) |
| 시퀀스 | `/Game/Anim_Assets/Spellblade/Animations/Sword/Longblade/Sequences` |
| 몽타주 | `/Game/Anim_Assets/Spellblade/Animations/Sword/Montage/Longblade` |
| 공격 정의 | `/Game/DataAssetSets/AttackDefinition/Spellblade`의 `Longblade`, `Arts`와 별도 능력 |
| 사용 동작 | [원본 경로와 베이크 기록](Data/SpellbladeCombatKit/MotionProvenance.json) |
| 연출 | `/Game/DataAssetSets/Presentation/Spellblade`와 `/Game/Effects/ProjectJ/Combat/Spellblade` |

## 현재 플레이에서 사용 중

장착 그래프에는 시작 가능한 62개를 포함한 137개 노드와 877개 입력 전이가 있다. 공격 정의 개수와 구분한다. 115개 기동 분기와 기본 공격을 같은 런타임이 실행한다. 독립 대시, 전투 모드, 버프 등은 별도 입력 경로도 확인한다. 공중 좌·우클릭처럼 이미 제공된 진입을 유지하되 공중에서 긴 연계를 강제하지 않는다.

- `좌 → 좌 → 좌 → F`는 3타 뒤 추격으로 넘어간다. 3타에서 멈추면 자연스러운 가드 복귀, 전진 유지 시에는 하체에 이동이 넘어가는지를 확인한다.
- `E → A+G → 좌 → D+G → E`는 좌우 위치를 바꾸며 다시 공격한다. `V → Q → Q`는 전진 연계다. 전후좌우 입력과 카메라 방향은 연계 시작 때의 조건을 읽는다.
- `Caps Lock+V → F → R → R`, `E → W+E → E → T`는 이동·도착과 큰 마무리를 함께 점검한다. T와 Shift+T는 별개다. [검증기](../../../Scripts/Validation/Verify-SpellbladeBranchesPIE.py)의 예상 노드열과 실제 서버 수락을 대조한다.

## 이어서 작업할 때 유지할 계약

- 이동 중에도 빠르게 공격과 방향 전환을 이어 간다. 같은 포즈를 재사용할 때는 준비 길이, 이동 시작·도착, 피격 위치와 연출 역할을 맞춘다. 지면과 동떨어진 등속 미끄러짐을 큰 이펙트로 가리지 않는다.
- `DefaultSlot`은 지상 행동, `WeaponArms`는 발도·납도, `CastUpperBody`는 시전, `UpperBody`는 공중 동작처럼 해당 몽타주가 선언한 슬롯을 사용한다. 실제 배속과 몽타주 초를 분리한다.
- 다음 공격과 회피 취소는 서로 다른 규칙을 갖는다. 강공격의 확정 구간은 지키고 연타 중에는 한 칸만 예약한다. 예약 시점의 방향을 임의로 고정하지 않는다. 취소·장비 교체·사망·재소유와 늦게 온 응답에서도 이전 실행의 입력, 노티파이와 손 가중치가 남지 않아야 한다.
- 칼끝의 손바닥 기준 오프셋, 독립 무기 소켓과 공격 궤적은 [동일한 제작 절차](Spellblade_CombatKit.md#근접-타격-궤적-베이크)로 갱신한다. `WeaponSource_Longblade`와 `PalmGrip_R`의 역할을 혼용하지 않는다.
- 발도 중 오른손은 등에 있는 검에 닿은 뒤에 넘겨받는다. 반대 손은 검이 몸 앞으로 들어온 뒤 접근한다. 발도·납도, 짧은 턴, 좌우 전환과 이동을 이어서 본다. [손 접촉](Weapon_Hand_Contact_System.md)과 [UAF](UAF_Presentation_Authoring.md)가 공통 구현이다.

## 복귀 재작업 기준

공격의 판정 종료, 다음 행동 허용, 시각적 자세 복귀는 다른 시점이다. 스펠블레이드는 전용 회수 클립이 없는 구간에서 현재 공격의 끝 자세, 움직임 방향과 지지발을 바탕으로 가드로 연결한다. 별도 클립이 있는 다른 직업은 그 클립의 자연스러운 끝 자세와 슬롯을 우선한다. 일괄적인 후딜 타이머나 고정 프레임으로 바꾸지 않는다.

1. **제자리**에서는 골반과 무릎이 펴지는 동안 지지발을 유지한다. 넓어진 보폭은 체중 이동과 짧은 되디딤으로 정리한다. 발이 닿은 채로 옆으로 끌리지 않는지 양쪽 발볼을 본다.
2. **이동·반전**에서는 Mover의 실제 루트 인계와 `Project_JMontageLocomotionHandoff`를 함께 확인한다. 이동이 시작되면 하체가 첫걸음을 만들고 상체는 진행 중인 회수를 마친다. 너무 이른 걷기 합성과 이중 전진을 모두 경계한다.
3. **손목·몸통**에서는 흉곽과 팔꿈치 바깥 여유, 오른손 기준 회전, 검의 장축과 왼손 접촉 순서를 함께 본다. 총 회전이 작아도 칼끝 하나가 한 프레임에 크게 이동할 수 있다.
4. **검수**에는 실제 플레이 중 종료·연타·전환·피격·회피·이동과 원격 재생을 포함한다. [전환 검사](../../../Scripts/Validation/Verify-CalistaLocomotionPIE.py)는 몸체, 실제 재생 에셋, 손·발, 검과 캡슐을 함께 기록한다. 이전 외형에서 측정한 여유 거리와 팔 회전 수치를 새 모델의 합격선으로 쓰지 않는다.

#### F 발차기 이동 잠금

독립 F는 새 모션의 오른발 `ball_r`로 타격하고 왼발로 지지한다. `bLockLocomotionDuringAction`과 실제 하체 인계 여부를 확인한다. 달리기 관성으로 지지발이 미끄러지거나 일찍 들어 올려지는 경우 캡슐과 루트 오프셋, 걷기 합성을 먼저 나눠 본다. 연계 F는 추격기 등 다른 동작이 될 수 있다.

## 제작 원본과 기록의 경계

일부 장비·공격 파일은 다른 기술을 만들 때 복사하는 원본이다. 합쳐진 `ForkL`도 활성 그래프에서 빠진 비교 자료로 남아 있으며 자세 데이터는 새 원본으로 재작성했다. `GroundPulse`는 별도 능력이다. 이름이나 직접 연결 수만으로 삭제하지 않는다. 이전 외형의 리깅 절차, 원본 파일 조사와 손 관절 재작성 절차는 현 제작 경로에서 제거했다. 과거 복구가 필요하면 전환 직전의 로컬 Git 이력을 격리된 작업 트리에서 확인한다.
