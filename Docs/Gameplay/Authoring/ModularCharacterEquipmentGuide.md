# 캐릭터와 장비의 포즈 공유 및 의상 제작

장비를 바꿀 때 몸체가 계산하는 포즈, 장비가 독립적으로 변형할 부분, 게임플레이 장착 상태를 구분한다. 상속과 프로필은 [플레이어 마스터](../../Architecture/Runtime/Player_Character_Master.md), 원본의 본 축·가중치·임포트 문제는 [리깅과 UE5 후처리](../../Animation/Authoring/Character_Rigging_And_UE5_Postprocess_Playbook.md)를 참고한다.

## 1. 현재 스펠블레이드

`BP_Player_Master → BP_Spellblade`의 기본 외형은 [칼리스타](../../Animation/Authoring/Spellblade_Calista.md)다. 의상까지 포함한 한 메시와 별도 장비 액터가 각자의 역할을 맡는다.

| 구성 | 경로와 소유권 |
| --- | --- |
| 몸체·얼굴·머리카락·갑옷·망토 | 보이는 `CharacterMesh0` 하나에 `/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader`를 지정한다. 이름에 `Leader`가 있어도 이 몸체 자체의 Leader Pose 연결은 비어 있다. |
| 골격과 포즈 | `SK_Spellblade_Character`에서 `ABP_Player_Master`를 직접 재생하고 `ABP_Spellblade_Body`가 손 접촉과 보조 움직임을 처리한다. 숨은 포즈 소스, 런타임 리타깃, 두 번째 몸체가 필요 없다. |
| 머리카락·망토 | 몸체 후처리의 `PA_Spellblade_Hair`와 `PA_Spellblade_Skirt`를 쓴다. 두 번째 에셋은 `cloak_*` 망토 본을 구동한다. 전 LOD에서 별도 천 바인딩과 원격 망토 파츠가 없다. |
| 검·검집·보석 | `DA_Spellblade_Equip`이 `DA_Spellblade_Presentation`을 참조하고 `BP_Spellblade_Weapon`이 발도형과 납도형 메시를 바꾼다. 몸체에 장비 리그를 병합하지 않는다. |

장착된 외형의 실제 경로는 [포즈 경로 검사](../../../Scripts/Validation/Validate-SpellbladePoseRoutes.py)의 `SingleBody` 기준과 맞춘다. 이 검사는 200체 비교용 CSV를 읽는다. `--archived-modular`는 이전 분리형 캡처를 해석할 때만 쓴다. 현재 구성을 복원할 때 구형 의상 슬롯을 다시 추가하면 몸과 장비가 겹치고 평가 비용도 달라진다.

### 착용·해제·교체

스펠블레이드의 무기와 방어구는 같은 가방에서 관리한다. 신규 스펠블레이드의 초기 상태는 다음과 같다. 장착된 장비도 가방에서 한 칸을 차지한다. 기존 프로필에 없던 장비를 복원 시 새로 만들어 넣지 않는다.

| 장비 정의 | 아이템 ID | 최초 상태 | 외형 |
| --- | --- | --- | --- |
| `DA_Spellblade_Equip` | `Spellblade.Starter` | 장착 | 별도 장검, 검집과 장식 |
| `DA_Calista_Chest` | `Spellblade.Calista.Chest` | 장착 | 흉갑·어깨, 상체와 기본 상의 가림 |
| `DA_Calista_Hands` | `Spellblade.Calista.Hands` | 장착 | 좌우 완갑, 팔뚝 가림 |
| `DA_Calista_Legs` | `Spellblade.Calista.Legs` | 장착 | 벨트·하의·무릎, 다리와 기본 하의 가림 |
| `DA_Calista_Feet` | `Spellblade.Calista.Feet` | 장착 | 발목·장화, 종아리와 발 가림 |
| `DA_Calista_Back` | `Spellblade.Calista.Back` | 장착 | 좌우 망토 |
| `DA_Calista_HalfMantle` | `Spellblade.Calista.HalfMantle` | 미착용 | 같은 등 슬롯에 오른쪽 망토만 표시 |

기본 키는 `I`가 가방, `K`가 장비 창이다. 가방에서 예비 반망토를 우클릭하거나 더블클릭하면 기존 망토와 교체한다. 장비 창의 해당 슬롯에서 같은 조작으로 해제한다. 가방의 초록색 `E`는 착용 중, `L`은 일반 잠금이다. 착용 중인 항목도 가방에서는 잠겨 있어 합치거나 옮길 수 없다. 드래그는 현재 항목의 인스턴스 ID로 요청한다. 서버가 소유권·슬롯·잠금 상태를 확인하며, 예전 망토를 집어 든 뒤 교체가 먼저 완료됐다면 그 요청으로 새 망토를 해제할 수 없다. 그림은 비동기로 불러오며 로딩 중에는 부위명을 표시한다. 방어구에는 새로운 스탯, 스킬, 직업 제한을 추가하지 않았다. 거래나 보상에 연결할 때에는 대상 직업의 표시 슬롯과 서버의 착용 조건을 함께 결정한다.

- 로컬 신규 지급은 [장비 관리자](../../../Source/Project_JCharacter/Private/Components/Project_JEquipmentManagerComponent.cpp)의 `InitializeStartingEquipment`가 맡는다. 시작 무기·장착 방어구·예비 장비를 하나의 가방과 슬롯 묶음으로 검증한다. 잘못된 정의, 중복 ID, 중복 착용 슬롯, 가방 초과를 먼저 거른다. 저장 프로필, 리스폰, 전직 시에는 기존 상태가 우선이다. 세트를 정의하지 않은 직업은 기존 시작 무기 경로를 사용한다.
- 온라인 지급은 신뢰된 서버의 [캐릭터 생성 절차](../../../Infra/character-creation.md)에서만 수행한다. `037`을 배포하고 생성 서비스가 `pj_create_character_with_starter_kit`을 호출할 때 동작한다. 로그인·리스폰·마이그레이션을 기존 캐릭터 보상 수단으로 사용하지 않는다. 서버 카탈로그의 ID·버전·슬롯을 확인하고, 기존 유저의 장비 보상은 별도 정책으로 다룬다.
- 소유자는 PlayerState의 비공개 장비와 가방을 받는다. 다른 플레이어에게는 Pawn의 공개 장비 목록에 슬롯과 정의만 보낸다. [장비 런타임](../../../Source/Project_JCharacter/Private/Components/Project_JEquipmentRuntimeComponent.cpp)이 양쪽을 같은 표시 상태로 수렴시킨다. 몸체 부위, 가려진 재질, 관절 위치를 추가로 복제하지 않는다. 전용 서버는 외형 계산과 로딩을 건너뛴다.

### 일체형 장비와 다른 직업

[외형 컴포넌트](../../../Source/Project_JCharacter/Private/Components/Project_JAvatarAppearanceComponent.cpp)는 캐릭터당 하나만 둔다. 같은 본과 재질을 공유하는 장비는 `IntegratedAppearance`와 `Regions`를 연결한다. `Part=Body`는 현재 포즈를 만드는 메시를 가리킨다. 봉합 부위를 포함한 14개 영역은 [제작 표](../../../Scripts/Authoring/CalistaOutfit.py)에서 관리한다.

1. `RequiredEquipment`와 일치하는 장비의 재질 슬롯이 실제로 존재할 때만 그 장비를 표시한다. `CoveredAppearanceRegions`의 합집합으로 가릴 부위를 결정한다. 장비가 없거나 표시할 수 없으면 기본 속옷과 해당 피부가 남는다.
2. 허리와 종아리의 경계는 `HideWhenAllCovered`에 양옆의 영역을 명시한다. 두 조건을 모두 충족할 때만 숨긴다. 다른 경계 판정의 출력에 재귀적으로 의존하지 않는다. 전체 표시 결과를 먼저 계산하고 LOD별로 달라진 부분만 바꾼다.
3. 별도 장비 메시의 경우 `EquipmentMesh`를 사용한다. `IntegratedAppearance`와 혼용하지 않는다. 슬롯이 바뀌거나 비동기 로드가 취소된 경우 이전 결과를 설치하지 않는다. 실제로 등록한 이후에만 기본 외형을 가린다. 모듈러 장비, 소켓 장비, 독립 본 물리는 아래 기준을 따른다.
4. 공격 잔상은 생성 순간의 부위 표시 상태를 복사한다. 풀 재사용 시 이전 캐릭터의 장비나 가려진 피부가 남지 않아야 한다. 상·하의 모두 해제 시 기본 속옷이 유지되는지, 장비 전환 중 원본과 잔상이 일치하는지 확인한다.

[실제 장착·복제 검사](../../../Scripts/Validation/Verify-CalistaEquipmentPIE.py)는 리슨 서버와 클라이언트 둘에서 기본 5부위의 32가지 조합, 반망토 교체, 늦은 해제 요청과 가방 비공개, 애니메이션 인스턴스 유지, 망토 물리, LOD 네 단계의 표시 상태를 검사한다. 월드별로 복제가 도착하기까지 기다린다. `-ComboLag=65 -ComboLoss=2`를 넣으면 왕복이 필요한 요청과 공개 복제를 지연·손실 환경에서 확인할 수 있다. 이는 대규모 접속 부하 시험과 목적이 다르다.

### 1.1. 새 의상과 장비를 나눌 기준

| 장비의 요구 | 연결 방법 | 확인할 항목 |
| --- | --- | --- |
| 기본 외형과 본·가중치를 공유하는 복장 | 하나의 스킨 메시와 독립적으로 숨길 수 있는 재질 슬롯으로 제작 | 형상·가중치, 가려진 면, 전체 LOD에서 실루엣 유지 |
| 손이나 등에 고정되는 장비 | 소켓 부착과 장비 표현 프로필 | 발도와 납도 시 좌표, 상대 변환, 자체 LOD와 장착 해제 |
| 몸체가 계산한 본을 공유하는 교체형 의상 | `UProject_JModularMeshComponent`와 Leader Pose | 공유 본의 이름·부모·기준 자세, 몸체와의 경계, 부모 교체와 재등록 |
| 새 본이 독립적으로 움직이는 파츠 | Copy Pose와 장비별 후처리 | 원본 포즈의 선행 평가, 추가 본의 초기 자세·물리, 숨김·재표시와 부모 해제 |
| 천 표면이 연속적으로 변형되는 의상 | 필요한 섹션에 Chaos Cloth 바인딩 | 고정 영역, 몸체 충돌, 표시 LOD와 시뮬레이션 LOD, 원격 예산 |

### 1.2. 파츠를 추가할 때

1. 캐릭터의 기준 자세와 움직이는 자세에서 공유 본의 축·길이·스케일, 피부와 의상의 맞물림, 목·손목·발목의 경계를 확인한다. 같은 스켈레톤 이름만으로 승인하지 않는다.
2. [모듈러 컴포넌트](../../../Source/Project_JCharacter/Private/Components/Project_JModularMeshComponent.cpp)의 `Follow Attach Parent Pose`를 켠 파츠는 최종 포즈를 만드는 부모의 자식으로 배치한다. 등록·재등록·부모 교체 때 기본 연결을 사용한다. Construction Script에서 부착을 반복하지 않는다.
3. 독립 본이나 장비 자체의 후처리가 필요하면 자동 Leader Pose를 끄고 원본을 먼저 평가한다. 같은 장식 본이나 천 표면을 두 곳에서 시뮬레이션하지 않는다.
4. 의상을 교체하려면 기존 일체형 의상의 어떤 면을 대체할지 먼저 정한다. 가려지는 피부와 장비 범위를 기록하고 탈착·장비 로드 실패·다른 외형으로 교체할 때 복원한다. 잘못된 가중치나 기준 자세는 원본에서 고친다.

### 1.3. 장착 상태와 표현 생성

장비 상태·GAS 변경은 서버 GT의 순서를 유지하고 소유자 인벤토리와 공개 장비 상태를 구분해 복제한다. 원격 비전투 캐릭터의 시각 오브젝트 생성은 프레임별 예산으로 분산하며 기존 표현 해제는 즉시 처리한다.

```mermaid
flowchart LR
    I["장착 / 해제 요청"] --> A["서버 GT: 장비 상태 · Ability 수명 갱신"]
    A --> R["소유자 인벤토리 / 공개 장비 상태 복제"]
    R --> C{"표현 갱신의 긴급성"}
    C -->|로컬 · 공격 · Draw| F["GT 즉시 처리"]
    C -->|원격 비전투 생성| Q["World FIFO · 최신 revision 병합"]
    Q --> B["프레임별 생성 예산"]
    B --> V["Owner / revision 재검증 후 표현 적용"]
```

구현은 [표현 예산 Subsystem](../../../Source/Project_JCharacter/Private/System/Project_JPresentationBudgetSubsystem.cpp)을 따른다. 제작 원본·파생 메시·텍스처의 공개 조건은 [에셋 문서](../../../THIRD_PARTY_ASSETS.md)에서 별도로 확인한다.

## 2. 재질과 텍스처

`SK_Spellblade_Leader`의 슬롯과 실제 재질 인스턴스를 함께 확인한다. `MAT_CALISTA_BODY`, `MAT_CALISTA_HEAD`, `MAT_CALISTA_HAIR`, `MAT_CALISTA_LASHES`, `MAT_CALISTA_CLOTHES`, `MAT_CALISTA_CLOTHES_sim` 등은 구매본에서 이어진 슬롯 이름이다. `_sim` 이름만으로 현재 천 바인딩이 켜져 있다고 판단하지 않는다. LOD가 달라지면 렌더 섹션이 합쳐지거나 사라질 수 있으므로 슬롯 번호를 다른 메시나 단계에 그대로 적용하지 않는다.

- 피부·눈·속눈썹은 근접 얼굴에서 가려지는 면과 투명도 정렬을 확인한다. 헤어 카드는 정면과 역광에서 숱과 가장자리를 살피고, 망토는 앞뒤와 원거리에서 뒷면 누락을 살핀다.
- 새 텍스처는 UV, 색 공간, 채널별 마스크와 원본 재질 명세를 확인한다. 이전 몸체의 투명도 임계값과 아틀라스 대응표는 다른 자산의 제작값으로 옮기지 않는다.
- 장검과 검집은 [별도 제작 원본](../../../SourceArt/Weapons/Calista/README.md)을 사용한다. `M_CalistaSteel`의 기본색은 sRGB이고 선형 `T_CalistaSteel_MRE`의 R/G/B는 금속성·거칠기·발광량이다.

## 3. 무기와 접촉

`/Game/Weapons/Spellblade/`의 `SK_Spellblade_longblade`와 `SK_Spellblade_aiguillette`가 한 쌍이다. 납도할 때는 두 메시 모두 `_in` 변형을 쓴다. 같은 액터와 컴포넌트를 유지하며 검집과 보석이 함께 교체되는지 확인한다.

- 발도 시 `hand_r`에 부착하고 `PalmGrip_R`과 `WeaponGrip_R_Aligned`를 맞춘다. 왼손은 양손 파지와 전투 대기 자세의 보조 접촉 조건에 따라 `WeaponGrip_L`을 따른다.
- 납도 시 `spine_05`에 있는 `weapon_stow_r` 소켓에 부착한다. 급회전·달리기·납도 직후 검집이 머리카락과 망토를 가르는지 확인한다.
- 재장착, 연계 중 취소, 한손 복귀는 [무기 파지와 손 접촉](../../Animation/Authoring/Weapon_Hand_Contact_System.md)을 따른다. 장비 외형 갱신이 공격 판정이나 스킬 상태를 새로 시작하지 않게 한다.

## 4. LOD와 보조 움직임

몸체는 LOD0–3, 검과 검집은 LOD0–2, 보석은 단일 LOD다. [메시 LOD 제작](../../Animation/Authoring/Mesh_LOD_Authoring.md)의 몸체 강제 전환 검사와 무기 자동 전환 검사를 나눠 실행한다. 보조 움직임은 [머리카락·망토 제작](../../Animation/Authoring/Secondary_Motion_Authoring.md)에서 실제 본, 앵커, 충돌 조합과 원격 거리별 재진입을 검수한다. 새로운 의상의 원격 경량 메시를 쓰면 소유권이 로컬로 변경될 때 원본 복원도 확인한다.

## 5. 이전 자료를 읽을 때

2026년 10~11월의 분리형 외형, 파츠별 리더 포즈와 원격 망토 Cloth 수치는 [당시 비교 기록](../../Performance/Reports/ProjectJ_Spellblade_Secondary_Motion_2026-11-24.md)에 한정한다. 지금 설치한 칼리스타의 품질과 비용을 평가할 때는 일체형 몸체로 다시 측정한다.

## 6. 점검 체크리스트

1. [ ] 리깅·왕복·raw clip 검수를 통과했는가? 남은 문제가 처음 생긴 단계가 기록돼 있는가?
2. [ ] 파츠 역할에 맞게 socket/LeaderPose/CopyPose/Cloth를 선택했으며 같은 변형을 중복 평가하지 않는가?
3. [ ] 실제 공유 본·bind/scale·장비 fit·seam이 맞는가? 같은 Skeleton 이름만으로 승인하지 않았는가?
4. [ ] 파츠별 실제 슬롯·UV·텍스처 채널·투명도·양면 표시와 셰이딩이 현재 원본에 맞는가?
5. [ ] 추가 본을 producer가 계산하는지 파츠가 독립 계산하는지 정했으며, 필요한 source 선행 평가·Tick이 유지되는가?
6. [ ] 물리 anchor·body mode·shape/constraint frame·초기 충돌과 skin을 검수했는가? 두께/damping으로 원본 결함을 감추지 않았는가?
7. [ ] 움직임·착지·공격·교체/해제·숨김/재표시·LOD 전환에서 실제 완료 포즈·표면을 확인했는가?
8. [ ] 실제 cloth/교정/morph/필수 본의 LOD별 연결과 원격/군중 비용을 확인했으며, 미검증 범위는 구분했는가?
