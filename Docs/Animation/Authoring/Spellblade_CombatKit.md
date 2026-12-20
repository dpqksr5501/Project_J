# 스펠블레이드 전투 세트

[칼리스타 제작 순서](Spellblade_Calista.md) · [실행 경로와 복귀](Spellblade_Skill_Handoff.md) · [전체 입력과 후속](../../Combat/Authoring/SpellbladeChainGuide.md)

## 동작 선택과 재사용

입력과 파생 관계는 [SpellbladeRoutes](../../../Scripts/Authoring/SpellbladeRoutes.py), 전후좌우 이동과 궤적은 [SpellbladeMobility](../../../Scripts/Authoring/SpellbladeMobility.py), 포즈와 원본 구간은 [CalistaMotionPlan](../../../Scripts/Authoring/CalistaMotionPlan.py)이 설명한다. 런타임은 저장된 장비와 콤보·공격·몽타주 데이터를 읽는다. 애니메이션 파일 수와 플레이 중 선택할 수 있는 기술 수는 다르다.

| 상황 | 제작 선택 |
| --- | --- |
| 좌클릭 1→2→3 | `BasicCut01/02/03Ground`에 `Anim_DK_Combo_D01_RM`부터 `D03_RM`까지 순서대로 맞췄다. 칼이 나가는 방향과 마지막 지상 지지를 먼저 본다. |
| E 연타 | `Flurry_1`의 두 타격 구간을 보존한다. `Direct_Light01` 같은 파일명보다 실제 노드와 몽타주 세그먼트를 확인한다. |
| F | `AS_HK_Kick1`의 오른발을 사용한다. 발차기 파생 입력과 독립 F가 같은 결과를 보장하지 않는다. |
| 전투 대기 | 마스터가 고른 지상 자세에 직업의 [대기 자세](Spellblade_Calista.md#전투-대기와-움직임)를 합성한다. `Anim_DK2_Idle_RM`은 제작용 바탕이다. `Anim_HS1_JumpAttack1`에서 쇄골 아래만 한 자세로 샘플링해 팔을 맞췄다. 방어 자세는 별도 기준을 쓴다. |
| 발도·납도 | `AS_DGS_GetSword`와 `AS_DGS_PutSword`를 새 검·검집과 실제 오른손 궤도에 맞췄다. |
| T와 Shift+T | `Finisher`와 `Nightfall`은 공격 시점, 커맨드와 연출 프로필이 다르다. 같은 원본을 써도 준비·도착·타격과 카메라에서 역할이 읽혀야 한다. |

[동작별 원본 목록](Data/SpellbladeCombatKit/MotionProvenance.json)의 `source`는 기본 동작, `overlay`는 일부 구간의 보조 자세다. 보조 자세를 전체 동작으로 재생하지 않는다. [CalistaMotionTiming](../../../Scripts/Authoring/CalistaMotionTiming.py)은 기술마다 준비, 타격, 정리와 끝 구간을 해당 몽타주 시간으로 옮긴다. 루트는 공급사 이동을 버리고 게임 이동 곡선을 적용한다. 속도 조정만으로 전진 거리나 타격 구간을 만들지 않는다.

## 콤보·복귀·연출 제작 기준

아래는 저장된 몽타주 시간의 예다. 실제 재생 시간은 재생 배속과 섹션에 따라 달라진다. 선입력은 의도 하나를 보관한다. 후속 시작은 실제로 해당 연결이 열리고 조건을 만족했을 때만 일어난다. 노티파이 시작과 전환 허용 시점이 약간 다를 수 있다.

| 현재 → 다음 | 마지막 근접 타격 종료 | 예약 가능 시작 | 실제 전환 하한 |
| --- | ---: | ---: | ---: |
| 좌 1 → 좌 2 | 0.690초 | 0.354초 | 0.702초 |
| 좌 2 → 좌 3 | 0.720초 | 0.375초 | 0.732초 |
| 좌 3 → F 추격 | 0.560초 | 0.4075초 | 0.764초 |
| E 1 → Flurry_2의 Primary 연결 | 0.990초 | 0.5664초 | 1.002초 |
| R → T | 0.910초 | 0.835초 | 1.125초 |

- 커맨드가 원시 입력을 해석하고 그래프가 목적지를 정한다. 모든 기술에 같은 예약 프레임을 강제하지 않는다. 종결기, 회피 취소, 자원·쿨다운·검흔·방어 조건은 해당 정의에서 확인한다.
- 같은 클립을 다시 시작해도 이전 공격의 대기 중 노티파이를 새 공격에 적용하지 않는다. 몽타주 실행 식별자·섹션, 취소와 자연 블렌드아웃을 구분한다.
- 이동과 판정은 서버에서도 실행 가능해야 한다. 파티클 수, 잔상 유무, 물리 후처리, 카메라 및 원격 표시 단계가 공격 횟수나 사거리를 결정하지 않는다.
- 선입력 품질은 [ComboTiming](../../../Scripts/Validation/Verify-ComboTimingPIE.py)과 [분기 검사](../../../Scripts/Validation/Verify-SpellbladeBranchesPIE.py)로 확인한다. 전투 템포와 발도 이동 연출은 [기동 전투](../../Combat/Authoring/SpellbladeMobility.md) 기준을 따른다.

## 발도·납도

`WeaponArms` 몽타주의 전환 노티파이는 발도 0.700초, 납도 1.06667초다. 전환 중 상체 기여도는 재생 중인 몽타주 가중치와 함께 증가한다. 검은 해당 노티파이에서 이동하고, 중단·재장착·원격 갱신 때 이전 몽타주의 종료가 새 장비를 재부착하지 않아야 한다. [장비·손 접촉](Weapon_Hand_Contact_System.md)에서 오른손, 왼손, 칼끝과 납도 소켓을 각각 확인한다.

## 공격 루트 모션

- [기본 이동](../../../Scripts/Authoring/SpellbladeBaseTravel.py)과 [분기 제작](../../../Scripts/Authoring/Build-SpellbladeArts.py)의 역할을 분리했다. [기본 동작 검사](../../../Scripts/Authoring/Refine-SpellbladeRootMotion.py)는 13개 루트 프로필의 실제 키를 읽는다. 루트 트랙을 덮어쓰지 않는다.
- 직선 이동은 지형 충돌, 새 대상과의 교차, 제한 거리, 돌진 종료 시 보행 인계까지 확인한다. 준비 구간의 지지발을 수십 미터 이동시키지 않는다. 새 파생 기술에는 원본 타격의 손·팔과 루트 키를 중복으로 더하지 않는다.

## 근접 타격 궤적 베이크

`DA_Spellblade_Equip`에서 장착 전투 스타일, 콤보 노드와 추가 공격을 따른다. 맨손·발차기·효과 전용 스킬을 일괄 검 판정으로 바꾸지 않는다. 검은 `PalmGrip_R` 기준의 칼끝, 발차기는 `ball_r`, 팔이 주체인 동작은 `lowerarm_r`를 사용한다. 한 몽타주에 창이 여럿이면 `MeleeTrajectory`와 `AdditionalMeleeTrajectories` 순서를 모두 검증한다.

**검선은 판정과 별도로 검증한다.** [검선 제작 기준](../../Combat/Authoring/CombatEffectScalability.md#검을-휘둘렀을-때와-검으로-공격했을-때)에 따라 몽타주와 프로필을 함께 읽는다. 예를 들어 발차기에서는 발에 타격 효과가 발생하고, 직후 우클릭 베기에서 검선이 켜진다. 단일 이동 베기의 리본을 앞뒤로 옮길 때도 몽타주 지문이 바뀔 수 있다. `-RefreshTrajectories -FitBladeContacts`로 갱신한 뒤 `-KitCheck`와 이전 저장본의 소켓·타격 구간·표본 좌표 비교를 함께 수행한다.

이번 저장본은 활성 그래프 137개 중 근접 베이크가 설정된 63개 공격의 69개 타격 구간과 2,004개 키를 포함한다. 나머지 74개에는 해당 근접 노티파이가 없다. 제작 원본까지 포함한 프로젝트 내 검사 범위는 공격 정의 146개, 타격 구간 76개, 키 2,197개다. 별도 지면 판정과 투사체·연출은 해당 경로에서 검증한다.

1. 수동 선별 작업에는 [근접 베이크 도구](../../../Scripts/Editor/Bake-SpellbladeMeleeTrajectories.py)를 쓴다. 환경 변수 `PROJECT_J_SPELLBLADE_BAKE_OUTPUT`은 `Saved` 아래 작업 폴더다. `PROJECT_J_SPELLBLADE_BAKE_MODE=preflight`에서 `Longblade`와 `Arts` 양쪽을 검사한다. `Preflight.json`의 활성 창, 시각·소켓·키 수와 압축 기준 차이를 확인한다. 첫 창의 노티파이 번호는 저장된 `MeleeTrajectory.NotifyIndex`에서 읽는다. 추가 창의 번호는 보고서에도 기록된다.
2. 승인할 경로와 모든 창의 `source_stamp` 배열을 `Approved.json`에 기록한다. `apply`는 원본을 백업하고 검토한 정의만 저장한다. 새 편집기에서 `verify`를 실행해 저장된 값과 데이터 유효성을 검사한다.
3. 몸체나 공통 원본을 바꿀 때는 `Build-SpellbladeArts.py -RebakeBase -RefreshTrajectories -FitBladeContacts`로 기본·파생 궤적과 검기 접촉을 순서대로 갱신한다. 장착한 Eclipse 스타일이 준비된 상태에서 실행한다. `PROJECT_J_HUNT_PACK_REPORT`에 별도의 JSON 출력 경로를 준다. 재실행 검사는 새 에디터에서 `-KitCheck`만 지정한다. 옵션 없이 실행하면 그래프를 작성하므로 검증과 구별한다.
4. 시퀀스 지문, 소켓 전체 목록, 기준 골격, 노티파이 또는 배속이 달라지면 재검사가 필요하다. 재생 속도 조정 대상만 고르면 공중 공격·피니셔·제작 원본이 빠진다. 새 도구는 Longblade의 모든 기존 창과 파생 동작의 추가 창까지 대조한다.

실제 판정은 메시 로컬 키와 관측된 물리 루트의 운동을 합친다. 압축 포즈, 블렌드·IK와 물리 후처리를 거친 화면상의 칼끝이 모든 프레임에서 저장된 키와 완전히 같지는 않다. 접촉한 적, 스쳐 지나간 적, 차단 지형과 취소 시점을 별도로 검사한다.

### 빠른 회전에서 칼끝 오차를 읽는 법

칼리스타 교체 후 차이가 4.5cm를 넘는 11개 구간은 같은 시각의 압축 전후 포즈와 인접 키 사이의 중점을 나눠서 비교했다. `T` 피니셔와 `Shift+T`의 `Nightfall`은 같은 시각의 압축 차이가 0.11cm 이하였다. 반면 저장된 두 키를 직선으로 연결한 중점과 칼끝이 그린 호 사이의 차이는 약 10.38cm였다. 빠른 회전의 시간 샘플링 차이가 지배적이었다.

이 값만으로 실제 빗맞음이나 추가 명중을 판단할 수 없다. 현행 구간당 최대 64키와 해당 판정 반경 50cm를 유지했다. 경계에서 문제가 재현되면 대상의 충돌체와 권위 루트 위치, 검사한 두 키의 시각, 그 중간의 실제 소켓을 함께 기록한다. 압축 설정이나 판정 반경부터 일괄 변경하지 않는다.
