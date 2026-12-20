# 플레이어 애니메이션 폴더와 실제 재생 경로 찾기

먼저 바꾸려는 동작을 어느 캐릭터까지 공유할지 정한다. 공용 달리기는 같은 결과를 쓰는 직업이 함께 참조한다. 손잡이 위치나 공격 타이밍을 따로 조정해야 하는 파생본은 해당 무기·직업에서 관리한다. 스케일·골격·노티파이·루트 이동·후처리가 다른 결과물은 같은 원본에서 만들었어도 독립적으로 검증한다.

## 콘텐츠 브라우저에서 찾기

아래 경로 앞에 `/Game/`을 붙인다. 파일 시스템에서는 프로젝트의 `Content/` 아래다.

| 바꾸려는 동작 | 제작 위치 | 연결을 확인할 곳 |
| --- | --- | --- |
| 여러 직업이 쓰는 정지·이동·점프 | `Characters/Mannequins/Animations/{Locomotion,ProjectJump}` | `Animation_Logic/ABPs/ABP_Player_Master`, Chooser, `Animation_Logic/PoseSearch`와 [공용 카탈로그](Player_Animation_Library.md) |
| 무기 장착·그립·소켓 | `DataAssetSets/Animation_Profiles/{Equip,WeaponProfiles}` | 장착 아이템이 선택한 무기 프로필과 [손 접촉 기준](Weapon_Hand_Contact_System.md) |
| 스펠블레이드 전투 자세 | `Animation_Logic/ABPs/Spellblade`, `Animation_Logic/BSs/Spellblade/Longblade` | 직업 레이어 `ABP_Spellblade`, 속도별 `BS_Spellblade_Longblade`, 가산 보정 `AS_Spellblade_ReadyPosture` |
| 체형에 종속된 보정 | `Characters/Spellblade/Animation` | 몸체 후처리 `ABP_Spellblade_Body`, 전용 IK 리그와 리타기터 |
| 장검 모션·발도·납도 | `Anim_Assets/Spellblade/Animations/Sword/Longblade/Sequences` | `DirectBody/Equipment`의 발도·납도, `Locomotion/Guard`의 `Stance_Ready`와 `Stance_Forward` |
| 실제 몽타주와 공격 판정 | `Anim_Assets/Spellblade/Animations/Sword/Montage/Longblade` | 전투 스타일 → 콤보 노드 → 공격 정의 → 슬롯별 시퀀스·노티파이와 [타격 궤적](Spellblade_CombatKit.md) |
| 검기·환경 반응 | `DataAssetSets/Presentation/Spellblade`, `Effects/ProjectJ/Combat/{Shared,Spellblade}` | 공격 태그에 연결된 프로필과 [공용·직업별 효과](../../Combat/Authoring/CombatEffectScalability.md#콘텐츠-브라우저에서-찾기) |

전투 레이어, 몸체 후처리, 가산 자세는 각자 다른 시점에 적용된다. `Stance_Ready`와 `Stance_Forward`가 현재 서기와 이동 표본이다. 다른 방향의 제작용 포즈도 같은 폴더에 남는다. 실제 선택은 [자세 제작 코드](../../../Source/Project_JCharacterEditor/Private/Authoring/Project_JSpellbladeStance.inl)와 [UAF 레이어](UAF_Presentation_Authoring.md)에서 확인한다.

## 이름으로 찾고 실제 연결 확인하기

프로젝트 루트에서 [패키지 검사 도구](../../../Scripts/Audit/Check-SpellbladePackages.py)를 실행한다. 기본 검사는 파일 경로와 [동작 출처표](Data/SpellbladeCombatKit/MotionProvenance.json)를 읽으며 Git LFS 포인터만 있는 작업 트리에서도 경로를 찾을 수 있다. `--find`는 정확한 이름 또는 전체 패키지 경로를 받는다. 공용 이동은 기존 [플레이어 카탈로그](../../../Scripts/Authoring/Data/PlayerAnimationLibrary.json)에서 찾는다.

```powershell
python -B Scripts/Audit/Check-SpellbladePackages.py --find M_Neutral_Stand_Idle_Loop
python -B Scripts/Audit/Check-SpellbladePackages.py --find AS_DGS_GetSword
python -B Scripts/Audit/Check-SpellbladePackages.py --duplicates
```

공격을 수정할 때는 같은 저장 상태에서 만든 두 보고서를 함께 사용한다. [제작 절차](Spellblade_Calista.md#제작-순서)의 `Capture-CalistaContract.py`는 장검 시퀀스와 몽타주 세그먼트를 `Saved/CalistaStudy.json`에 기록한다. [전투 검사](../../Combat/Authoring/SpellbladeArts.md)의 `Build-SpellbladeArts.py -KitCheck`는 환경 변수 `PROJECT_J_HUNT_PACK_REPORT`에 지정한 JSON의 `packages`에 각 노드의 공격·연출·몽타주와 고유 시퀀스를 실제 슬롯에서 읽은 순서대로 기록한다. 아래 `KitCheck.json`은 파일명 예시다. UE 프로세스가 성공한 최신 결과를 사용한다.

```powershell
python -B Scripts/Audit/Check-SpellbladePackages.py --kit Saved/KitCheck.json --contract Saved/CalistaStudy.json --find Light02
```

- **좌클릭 2타**를 찾을 때 `Light02`라는 접미사가 여러 곳에 등장한다. 출력의 `Node`에서 공격과 프로필을 찾고 번호가 매겨진 실제 시퀀스를 연다. `Direct_BasicCut02`는 좌클릭 2타에 쓰이고 `Direct_Light02`는 E 연타에 쓰인다. `Sequence` 아래에는 요청한 이름과 일치하는 제작용 결과도 함께 표시된다.
- **연타 뒤에 별도 복귀 클립이 있을 때** 같은 시퀀스의 배속 구간은 한 경로로 표시한다. `Flurry_4`처럼 공격과 복귀가 다른 시퀀스를 쓰면 두 경로를 모두 확인한다. 구간별 시간과 반복 횟수는 계약의 `segments`를 본다.
- **동명 또는 같은 해시일 때** `Bash1`의 장검 제작 원형과 `Arts` 파생본은 역할이 같아도 별개 패키지다. 출처표 SHA-256은 베이크한 트랙 바이트를 식별한다. 일치하면 소비자·스켈레톤·커브·타이밍·장비·보존 용도를 비교한다. 도구는 후보를 표시하며 이동·병합·삭제하지 않는다.

파일 경로 검사는 LFS 실체화, 패키지 로드, 플레이 결과를 보증하지 않는다. 캡처는 수집 당시 상태다. 에셋 이동 전후에는 에디터 참조 뷰어, 소프트 경로, Asset Manager와 Cook 설정, 리다이렉터, 제작 원형·테스트를 함께 검토하고 [출처 검사](../../../Scripts/Validation/Audit-SpellbladeSources.py)와 해당 동작의 플레이 검증을 수행한다.

## 제작 범위와 확장

[장검 제작 경로](../../../Scripts/Authoring/SpellbladePackages.py)를 캡처·베이크·설치·스킬 제작에서 공유한다. 장검 제작기는 지정한 시퀀스와 몽타주 폴더를 읽는다. `Arts` 생성 몽타주의 모든 구간이 해당 경로의 시퀀스를 가리켜야 한다. 캐릭터 공용 모션이나 다른 무기·작업용 시퀀스는 이 베이크 대상으로 넣지 않는다.

네 방향의 `GuardReady{Forward,Backward,Left,Right}_Grip`은 접미사 없는 동일 방향 시퀀스로 통합했다. 골격·모델 지문·노티파이·곡선·재생 설정과 에셋 레지스트리 역참조를 대조했다. 이전 두 세대 경로 8개는 [프로젝트 리다이렉트](../../../Config/DefaultEngine.ini)에서 최종 경로로 바로 연결한다. 이전 경로로 새 에셋을 만들지 않는다. `ForkL` 비교용, 루트 이동 정책이 다른 복귀 시퀀스와 제작 원형은 보존한다.

베이크의 식별자는 전체 패키지 경로다. 중간 파일 `Saved/CalistaTracks/<에셋 이름>.bin`은 한 폴더를 쓰므로 서로 다른 시퀀스의 파일명이 대소문자만 달라도 작업 전에 충돌을 보고한다. 설치 대상이 다른 패키지로 리다이렉트되면 그 대상을 저장하지 않는다.

새 직업이 동일한 재생 계약을 쓰면 기존 공용 에셋을 그대로 참조한다. 서로 다른 체형의 파생 결과나 새 무기의 전용 타이밍이 필요하면 해당 제작 범위와 프로필을 분리하고 실제 노드에서 선택한 경로로 검증한다. 런타임에서는 기존 장비 프로필·전투 스타일·링크드 레이어가 선택한다. 제작용 Python과 검사 보고서는 클라이언트나 서버에서 읽지 않는다.
