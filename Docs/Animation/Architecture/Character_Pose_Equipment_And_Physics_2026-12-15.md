# 플레이어의 포즈, 장비 교체와 보조 물리

> 이전 비교 실험 기록이다. 현재 운영 BP와 신규 직업 제작 기준은 [기본 몸체 전환과 혼합 부하 검증](../../Performance/Reports/ProjectJ_Direct_Body_And_Crowd_2026-12-15.md)을 따른다. 이 문서의 숨김 리더·리타깃 관련 경로와 실험 명령은 당시 상태다.

2026-12-15 · UE 5.9.0 CL 61469031 · [선행 인계서](../../Handoffs/ProjectJ_MMO_Remaining_Bottlenecks_Handoff_2026-12-15.md) · [공통 플레이어](../../Architecture/Runtime/Player_Character_Master.md)

## 결론

이 문서는 초기 진단을 보존한다. 이후의 실제 후보 선택, 공통 외형 컴포넌트 사용법과 적용 한계는 [포즈 소스와 외형 교체 실험](Pose_Owner_And_Wardrobe_2026-12-15.md)을 따른다.

**한 캐릭터가 한 번 만든 몸체 포즈를 여러 장비가 공유하는 구조를 유지한다.** 장비 슬롯을 통해 외형을 바꿀 수 있게 하려면 교체 단위와 가려질 표면을 데이터로 정의해야 한다. 물리는 그 후에 어떤 부분을 독립적으로 움직일지 결정한다. 제작용 뼈, 포즈를 계산하는 메시, 렌더 메시, 충돌 형상의 수는 서로 다르다.

이번에 변경한 동작은 몸체 컨트롤러 명칭과 참조, 장비의 포즈 호환성 검사, 초기 장비 알림, 보조 물리 거리 기준과 진단이다. 아래 외형 교체 계획과 표시 비용 개선안은 설계 단계다. 시작 의상, 원본 에셋, 그래픽 프리셋, 전투 판정과 이동 복제는 유지했다.

## 실제로 무엇이 두 겹인가

```text
BP_Spellblade
└─ CharacterMesh0 · SK_Spellblade_Leader · 리더 자체는 숨김
   ├─ ABP_Player_Master → ABP_Spellblade_Body → 최종 본 변환
   │                     손발 접촉, 머리카락과 의상 보조 본
   ├─ Leader Pose 공유 → Body, Head, Lower, Sho, Hel, Upper, Foot, Hand, Inner
   └─ Leader Pose 공유 → Cloak → Chaos Cloth 표면 변형
```

- **데이터**. 숨긴 리더에도 삼각형 91,372개, 섹션 17개가 있다. 같은 외형의 표면 정보가 리더와 개별 파츠 양쪽에 존재한다. 의상 데이터·재질 참조·메모리·초기 로드는 조사 대상이다. 200명이 같은 에셋을 공유하므로 정적 에셋 크기에 200을 곱해 상주 메모리를 추산해서는 안 된다.
- **포즈**. 리더에 메인과 후처리 두 그래프가 직렬로 있다. 메인과 후처리에 컴파일된 실시간 리타깃 노드는 각각 0개, 비호환 골격 시험용 `ABP_Spellblade_Retarget`에는 1개다. [이전 트레이스](../../Performance/Reports/ProjectJ_DirectRig_200_2026-10-25.md)에서도 당시 직접 경로의 IK Retarget 실행은 0회였다. 318은 메시의 참조 본 수다. 매 프레임 318개 전부를 계산했다는 증거는 아니다.
- **표시**. 실제 BP를 생성한 검사에서 10개 파츠가 리더의 버퍼를 공유했다. 별도 메인·후처리 인스턴스는 모두 없었다. 파츠는 개별 씬 프록시와 재질·패스 비용을 남긴다. [Epic 모듈형 캐릭터](https://dev.epicgames.com/documentation/unreal-engine/working-with-modular-characters-in-unreal-engine)도 모든 외형을 교체하려면 작은 숨은 리더를 사용할 수 있다고 설명한다.
- **장비**. [장비 관리자](../../../Source/Project_JCharacter/Private/Components/Project_JEquipmentManagerComponent.cpp)가 논리 슬롯을 검증한다. [외형 런타임](../../../Source/Project_JCharacter/Private/Components/Project_JEquipmentRuntimeComponent.cpp)은 정의에 `EquipmentMesh`가 있으면 비동기로 새 컴포넌트를 생성한다. 실제 [스캔 경로](../../../Config/DefaultGame.ini)인 `/Game/DataAssetSets`와 `/Game/UI/Gameplay`에서 장비 정의 클래스와 파생 클래스를 조회했다. `DA_Spellblade_Equip`, `DA_Greatsword_Equip`, `DA_Greatsword_CanonicalEquip` 3개 모두 Weapon, EquipmentMesh 비어 있음. 무기는 별도 Presentation이 담당한다. 동적 생성·다른 경로의 테스트 아이템까지 부정하는 결과는 아니다.

## 실제 파츠와 물리 소유자

[조립 검사](../../../Source/Project_JCharacterEditor/Private/Tests/Project_JPlayerMasterTests.cpp)는 에디터의 실제 BP에서 입력 LOD0의 양수 스킨 가중치와 각 본의 상위 체인을 물리 노드의 시뮬레이션 본과 교차 확인한다. 아래의 직접 가중 본 수에는 가중치가 없는 상위 본을 더하지 않았다. 입력 삼각형 수에는 가시성, 패스, Nanite 클러스터 선택이 반영되지 않는다.

| 컴포넌트 | 입력 삼각형 | 섹션 | 직접 가중 본 | 메시 LOD 수 | 렌더·물리 |
| --- | ---: | ---: | ---: | ---: | --- |
| Head | 44,852 | 5 | 53 | 1 | 일반 스키닝, Hair |
| Body | 7,716 | 2 | 68 | 3 | 일반 스키닝, StarterOutfit |
| Cloak | 4,344 | 3 | 39 | 1 | 일반 스키닝과 Chaos Cloth |
| Upper | 10,500 | 2 | 24 | 1 | Nanite |
| Sho | 6,741 | 3 | 24 | 1 | Nanite, Skirt |
| Hand | 6,353 | 1 | 39 | 1 | Nanite |
| Lower | 6,169 | 2 | 49 | 1 | Nanite, StarterOutfit |
| Inner | 3,313 | 2 | 20 | 1 | Nanite |
| Foot | 2,926 | 1 | 6 | 1 | Nanite |
| Hel | 1,270 | 2 | 3 | 1 | Nanite |

### 머리카락과 천은 어떻게 움직이나

1. 스킨 가중치가 각 정점에 영향을 주는 본을 고른다. 뼈가 있는 상태에서 포즈만 공유하면 몸과 함께 따라간다. 관성, 휘어짐, 신체 접촉은 이 단계에서 자동 생성되지 않는다.
2. 리더의 [RigidBody](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-blueprint-rigid-body-in-unreal-engine) 두 개가 보조 본을 움직인다. Hair는 동적 4개 / 총 5개 / 관절 4개다. Skirt는 동적 2개 / 총 7개 / 관절 6개다. **Skirt의 영향을 받는 가중치가 확인된 파츠는 Sho다.** Lower와의 직접 연결은 확인되지 않았다. 이름으로 하의를 교체할 때 물리를 끄면 다른 부위까지 멈출 수 있다. 두 PA의 시뮬레이션 본은 서로 겹치지 않았고, 지정한 핵심 본·접점의 상위 체인도 침범하지 않았다. 두 노드 모두 월드 지오메트리 충돌이 꺼져 있다. Hair의 키네마틱 앵커는 `deform_head` 하나다. Skirt는 골반·척추·왼쪽 쇄골·왼쪽 위팔과 전용 앵커를 쓴다. 실제 골격에 맞게 분류하고 파일명만 보고 삭제하지 않는다.
3. Cloak은 본을 공유하면서 별도 천 표면을 계산한다. 로컬 세 섹션의 물리 정점은 674 + 633 + 1,227 = 2,534개다. 세 섹션이 같은 `PA_Spellblade_ClothCollision`을 참조하고 여기에 8개 바디가 있다. 바디 하나에 여러 충돌 형상이 있을 수 있다. [이전 보고서의 캡슐 수](../../Performance/Reports/ProjectJ_Spellblade_Secondary_Motion_2026-11-24.md)와 다른 단위다. 원격 망토도 렌더 4,344개 삼각형으로, 물리 프록시와 표시 메시 예산은 독립적이다.
4. PA와 제약은 특정 본과 충돌 조합에만 작동한다. 머리카락과 모든 갑옷·망토의 상호 충돌이나 천 자체 충돌, 벽 충돌, 네트워크 판정까지 보장하지 않는다. 동작 검수는 [보조 움직임 제작 절차](../Authoring/Secondary_Motion_Authoring.md)를 따른다.

### 방식 선택 기준

| 장비가 필요한 동작 | 선택 | 확인할 조건 |
| --- | --- | --- |
| 장갑, 신발, 상하의가 몸 관절과 함께 변형 | Leader Pose | 실제 리더에 대상 본과 동일 부모 체인이 존재해야 한다. 기준 자세·축·크기·피부 경계는 제작 검수 |
| 단단한 장식, 모자, 등에 매는 물건이 한 점만 따라감 | 소켓 | 피벗, 부모 본, 표시 메시 우선순위, 로컬 변환, 누락 시 실패. 소켓은 관절 변형을 해주지 않는다 |
| 자주 쓰는 머리카락·의상 체인이 같은 골격에 있음 | 리더 후처리 + Leader Pose | 소비하는 파츠와 물리 작성자가 일치해야 한다. 모든 직업의 모든 보조 본을 공통 골격에 계속 추가하지 않는다 |
| 특정 외형에만 독립적인 꼬리·긴 장식 본이 있음 | 해당 파츠만 Copy Pose + 전용 후처리 | 공통 부모 체인, 원본 선행 틱, 추가 본만 독립 평가. 누락 본에 물리를 자동 부여하지 않는다 |
| 넓고 유연한 망토·긴 천 | 고정점 스키닝 + 별도 저해상도 시뮬레이션 표면 + 충돌 PA | 화면용 메시와 분리, 갑옷 두께·어깨·등·다리 충돌, 회전·순간이동·복귀 시 연속성 |
| 비율·골격이 실제로 다름 | 제작 단계 변환 우선, 필요 시 독립 몸체에 실시간 리타깃 | 별도 Family/Body, 체형 보정과 포즈·소켓 오차 시험 |

## 코드와 진단에서 바로잡은 점

- [몸체 클래스](../../../Source/Project_JCharacter/Public/Animation/Project_JBodyAnimInstance.h)와 프록시, 손발 노드, 무기 표현, 에디터 제작기, 검증 코드가 `UProject_JBodyAnimInstance`를 사용한다. 독립된 표시 몸체 조회는 `GetVisualBodyFollowerMesh`로 바꿨다. 기존 BP의 네이티브 부모와 함수 참조는 [Core Redirects](https://dev.epicgames.com/documentation/unreal-engine/core-redirects-in-unreal-engine)로 보존한다. 별도 구 클래스는 만들지 않았다. 외부 C++이나 Python이 옛 심볼을 직접 호출하면 새 이름을 사용해야 한다.
- [프록시](../../../Source/Project_JCharacter/Private/Animation/Project_JBodyAnimInstanceProxy.cpp)는 리타깃 노드가 존재하는 그래프에만 해당 프로필을 적용한다. `RetargetBodyProfile`, `RetargetFamilyProfile`, 비호환 골격 ABP, 기존 `RetargetFollower` 태그, 자산 경로 리다이렉트는 실제 호환 기능이다. 무조건 삭제하면 별도 골격 제작과 회귀 검사, 기존 BP 로드가 깨질 수 있다.
- 이전 [무기 외형 알림](../../../Source/Project_JCharacter/Private/Components/Project_JWeaponPresentationComponent.cpp)의 구독자 없음 경로는 포즈 리더를 제외하고 다른 메시의 메인 인스턴스만 봤다. 이제 실제 리더와 별도 표시 몸체에서 접촉 컨트롤러를 찾아 초기화된 인스턴스에 한 번 전달한다. 장기 구독과 해제는 몸체의 초기화·갱신·종료가 함께 소유한다.
- [장비 포즈 선택](../../../Source/Project_JCharacter/Private/Animation/Project_JPresentationMeshResolver.cpp)은 Skeleton 자산이 같은 경우에도 실제 메시의 원본 본과 부모를 검사한다. Leader Pose는 대상 본이 모두 있어야 한다. Copy Pose는 공통 본의 부모를 지키면서 별도 가지를 허용한다. 기존처럼 명시된 호환 관계를 확인하고, 하나의 후보가 맞지 않으면 다른 후보도 검사한다. 소켓 장착에는 이 검사를 강제하지 않는다. 이 검사는 아이템 외형 경로에서 수행한다. 임의 BP에서 엔진의 바인딩 API를 직접 호출하는 것까지 막지는 않는다.
- [보조 물리 정책](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimationQualityPolicy.cpp)에 `MinDisableTier`를 일원화했다. 예전에는 정책에서 2 이상을 먼저 끄고 실행 코드가 한 번 더 껐다. 설정 3에서도 2가 꺼지던 문제를 수정했다. 기본 1은 그대로 유지한다. Local, Near, 관측 불명, 비참여 자산, 예산 제외와 비활성화는 회귀 검사한다. 일반 게임플레이에 필요한 포즈와 보조 동작의 허용은 독립적이다.
- [관측 코드](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp)는 클래스별로 컴파일된 메인·후처리의 리타깃 노드 수를 확인한다. `pose_routes.csv`에 등록 시점의 메시 LOD 수, 숨김, 숨은 그림자, 실제 Nanite 객체도 기록한다. 노드 보유 여부로 실행 횟수를 단정하지 않는다. 이전 trace 타이머도 접촉 비용인 `body_graph`로 읽는다. 실제 리타깃 시간은 엔진 processor 이벤트에서 확인한다.
- UE 5.9 설치 소스에서 `FAnimNode_RigidBody::EvaluateSkeletalControl_AnyThread`의 출력 루프는 `bIsSimulated` 조건으로 본 변환을 출력한다. `EvaluationResetTime`은 마지막 평가와 누적 델타로 설명되지 않는 공백에 대한 조건이다. 0.01초라는 수치만으로 60fps 전 프레임에서 리셋된다고 해석하면 안 된다. 기존 진단의 UE 5.8 줄 번호 표기를 함수 계약으로 바꿨다.

## 갈아입기 구조 제안

**논리 슬롯, 실제 표면, 포즈 소유자와 충돌을 따로 결정한다.** 현재 9개 슬롯이 제공하는 장착·해제, 소유권, 지속 저장과 능력치는 유지한다. 장비가 아예 없거나 외형 로드가 실패해도 유효한 시작 복장을 유지하는 것이 목표다.

1. 기존 `EquipmentSlot`은 서버가 장착 가능 여부와 능력치를 판정하는 키로 둔다. 클라이언트는 이미 전달받는 공개 장비 정의와 체형을 기준으로 외형을 결정한다. 직업 이름으로 분기하지 않는다. 장비의 외형 데이터는 기존 정의의 소프트 참조를 우선 사용한다. 단일 메시로 표현할 수 없는 경우에만 외형 세트에 대한 선택 참조를 추가한다.
2. 외형 세트는 체형과 장비에 대해 교체할 파츠, 함께 비울 파츠, 가려질 몸체 표면, 소켓과 포즈 방식, 보조 물리 요구사항을 명시한다. 스킨 갑옷은 가중치로 맞고, 단단한 부착물은 [소켓](https://dev.epicgames.com/documentation/en-us/unreal-engine/skeletal-mesh-sockets-in-unreal-engine)과 피벗으로 맞는다. 머리 슬롯의 투구가 얼굴 전체를 숨기지 않도록 얼굴·두피·긴 머리·장식을 구분한다. 귀·목·손목·발목 경계와 LOD 간 이음새도 점검한다.
3. **시작 복장의 Body와 Lower는 원자적으로 바꾸는 세트다.** [제작 기록](../Authoring/Spellblade_CombatKit.md)과 실제 렌더 섹션에서 Body에 `MT_Lower` 501 / 223 / 111개 삼각형이 LOD별로 들어간 것을 확인했다. Upper와 Lower 중 무엇이 이 표면을 덮을지는 제작 데이터로 명시한다. 임의로 Lower만 끄거나 이 섹션만 숨겨 피부에 구멍을 만들지 않는다. 범용 몸체와 새 의상 세트를 함께 준비해야 한다.
4. [외형 런타임](../../../Source/Project_JCharacter/Private/Components/Project_JEquipmentRuntimeComponent.cpp)의 기존 요청 토큰과 revision 검증을 사용한다. 바뀐 슬롯 하나만 보고 즉시 숨기지 말고, 전체 장착 상태에서 목표 표면 집합을 다시 계산한다. 교체 대상 소프트 로드 → 본·소켓·충돌 프로필 검사 → 숨긴 임시 파츠 등록 → 최신 세트 확인 → 같은 프레임에 교체 → 이전 동적 파츠 해제 순서다. 두 슬롯이 같은 표면을 가리면 둘 다 해제된 뒤에만 원본을 복원한다. 오래된 콜백, 연속 교체, 취소, 액터 파괴, 재접속 시 토큰과 기존 외형 소유권을 분리한다. 숨긴 파츠가 계속 천을 계산하거나 가시성 수요를 만들지 않도록 한다.
5. 첫 제작 검증은 두 세트로 제한한다. 시작 복장 ↔ 대체 상하의와 몸체, 긴 머리 ↔ 투구를 조합한다. 로컬·원격·재접속·복귀·장비 해제에서 중복 표면, 구멍, 무기/손 접점, 부위별 물리, 타인의 공개 외형을 동시에 확인한다. 같은 규칙을 다른 체형과 다른 직업에도 통과시킨 뒤 일반화한다. 이번 조사에서는 대체 외형을 임의로 생성하거나 저장하지 않았다.


## 성능 자료를 다시 해석한 결과

### 의상보다 먼저 살펴볼 머리

- 의상 7개 원본 합계는 **37,272**개 삼각형이다. 옛 수치와의 차이 501개는 오늘날 Body 쪽에 있는 하의 영역 크기와 같다. 등록 시점에 이 일곱 파츠는 전원 Nanite였다. [Epic의 Nanite 스켈레탈 메시 설명](https://dev.epicgames.com/documentation/unreal-engine/working-with-naniteenabled-content)에 따르면 해당 경로에서 애니메이션 LOD와 Nanite의 기하 선택을 구분해야 한다. 에셋의 LOD 수로 49m에서의 실제 제출 삼각형 수나 드로우콜을 추론할 수 없다. 비 Nanite 경로·대체 메시도 별도로 검수한다.
- Head의 일반 스키닝 섹션 중 마스크 재질 `MT_Hair` 한 개가 **38,820 / 44,852개, 86.55%**다. 원격 199명이 이 섹션을 한 번씩 제출한다고 가정한 입력만 7,725,180개다. 5개 섹션 중 반투명 `MT_Eyedeco` 등은 별개다. Body도 실제로 7,716 → 3,856 → 1,928개인 세 단계가 있다. 등록 정보만으로 프레임마다 선택된 Body LOD는 알 수 없다.
- [2026-12-13 병합 실험](../../Performance/Reports/ProjectJ_MMO_P1_2026-12-13.md)에서 임시 메시가 16 → 15개 섹션을 유지했고 이동 중앙값이 16.92 → 20.56ms로 악화됐다. 원본 프록시가 남은 조건이었다. [이전 Nanite 실험](../../Performance/Reports/ProjectJ_Character_Nanite_2026-10-24.md)도 함께 고려했다. 파츠 개수를 줄이거나 일반 메시로 병합할 때 기존 Nanite 경로와 섹션·재질·스키닝·그림자 비용을 같이 비교해야 한다.

### 머리카락이 프레임 전체에 미치는 영향

공식 설치형 Development Editor, 한 PC의 30Hz 전용 서버와 소켓 클라이언트 2개, 플레이어 200명 중 나머지 198명은 부하용 캐릭터다. 1080p, Effects 3, 공중 원래 입력, 전체 명단, 화면 예산과 실험용 GPU 의상은 끈 상태다. 점프와 혼합 전투는 별도 구간이다. 전투는 NPC 32기와 활성 Niagara 128개 이상이 함께 잡힌 프레임으로 제한했다. 서로 다른 기기 200명의 회선 품질이나 패키지 성능을 나타내지 않는다.

[측정 스크립트](../../../Scripts/Validation/Measure-Network.ps1)의 `-RenderedOmitMaterial MT_Hair`는 관측 클라이언트에서만 임시로 해당 섹션을 숨기는 에디터 진단이다. 로컬은 유지했다. 실험군은 보조 본이나 의상 시뮬레이션을 제거하지 않는다. 원격 헤어가 통째로 사라지므로 화질을 유지한 LOD 절감량으로 쓰면 과대 추산한다. 예비 135회에서 관측 종료 전에 액터가 사라져 124개만 복구가 확인됐다. 이 결과는 제외했다. 관측 종료 순서를 바꾼 뒤 136·139에서 각각 199개 제외와 199개 복원을 로그로 대조했다.

```powershell
# 각 실행은 종료와 검증을 확인하고 새 이름과 포트로 순차 실행한다. 대조군에서는 마지막 옵션을 생략한다.
./Scripts/Validation/Measure-Network.ps1 -RunName <새이름> -Port <빈포트> -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -RenderedEffectsQuality 3 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0 -RenderedDeliveryTiming -RenderedNoScreenshots -RenderedHeight 1080 -RenderedMixedCombat -RenderedCrowdWork -1 -RenderedAirInput Original -RenderedOmitMaterial MT_Hair
```

다음은 최종 동일 빌드의 제외 → 원본 → 원본 → 제외 순서다. 시간 단위는 ms, 이동은 프레임 중앙값 / P95, GPU와 RT는 이동 중앙값, 이륙·착지는 각각 사건 구간의 최대다. 전투는 중앙값 / P95 / P99와 표본 수다. 마지막 두 열은 공격 구간에 마지막 로컬 디코드 이후 경과 시간이 임계값을 넘은 캐릭터 수다.

| PerfDec | 원격 헤어 | 이동 | GPU | RT | 이륙 | 착지 | 혼합 전투 | 표본 | >250 | >266.7 |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 136 | 제외 | 14.46 / 16.80 | 6.73 | 14.43 | 32.85 | 29.24 | 26.31 / 33.32 / 36.83 | 36 | 2 | 0 |
| 137 | 원본 | 14.56 / 16.24 | 8.09 | 14.56 | 33.18 | 29.03 | 26.51 / 33.03 / 36.49 | 37 | 5 | 5 |
| 138 | 원본 | 14.61 / 16.85 | 8.07 | 14.60 | 34.23 | 30.59 | 27.51 / 33.18 / 34.77 | 35 | 0 | 0 |
| 139 | 제외 | 14.62 / 17.47 | 6.73 | 14.55 | 29.14 | 31.37 | 26.13 / 30.95 / 34.15 | 38 | 0 | 0 |

**원격 헤어를 숨기는 옵션은 게임에 적용하지 않는다.** GPU 이동 중앙값은 약 1.35ms 줄었고 혼합 전투 GPU도 8.24 → 6.88~6.89ms로 변했다. 반면 이동 프레임 중앙값 두 실행의 평균은 14.585 → 14.540ms다. 이륙·착지 최대와 전투 꼬리 지연의 개선도 일관되지 않았다. 2회씩의 집계는 동등성이나 회귀 부재를 증명하기에 부족하다. 네 실행 모두 기존 성능 최적화를 유지한 상태다. 이 교차 시험은 새 명칭이나 버그 수정 전후의 성능 비교가 아니다.

- Client1 프로파일의 `Cmd: ProjectJ.CaptureMoverBuffers 120` 이전 300~31행, 동일하게 270개 행의 중앙값을 사용했다. `RHI/PrimitivesDrawn`은 원본 두 회 모두 23,401,378개, 제외 두 회 모두 7,962,594개로 **65.97%** 감소했다. `RHI/DrawCalls`는 7,121 → 6,524개로 8.38% 감소했다. Basepass 1,866 → 1,667, ShadowDepths 1,882 → 1,683, RenderVelocities 1,865 → 1,666으로 각 199개 차이다. 각 열은 긴 EVENTS 헤더에서 해당 이름이 처음 나오는 열을 사용했다. RHI 카운터는 여러 패스의 일을 포함한다. 3개 패스의 호출 수 감소를 3배의 삼각형 감소로 환산하지 않는다.
- **인계서의 Body LOD 판독을 수정한다.** [관측 코드](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp)의 `body_lod0`은 접촉 컨트롤러를 소유한 메시의 예측 LOD다. 여기서는 200개 모두 숨은 리더다. 한편 `render_lod*_parts`는 표시 중인 다중 LOD 메시의 예측값이다. 등록 표에서 다중 LOD 파츠는 Body뿐이다. 로컬 LOD0, 원격 199개 LOD2는 136~139에서 4,352/4,361, 4,323/4,331, 4,345/4,353, 4,344/4,353프레임이었다. 예외는 모두 초기 phase 1이다. 이 값은 렌더 스레드가 최종 제출한 개별 삼각형 계측과 구별한다.
- `pose_routes.csv`는 실행당 2,200행으로 200개의 숨은 리더에서 숨은 그림자도 꺼졌다. `frames.csv`의 직접 몸체 200, 별도 리타깃 몸체 0, Nanite 파츠 1,400을 확인했다. 초기 전환 후 원격 망토 199개는 parked였다. 로컬의 보조 물리 정책을 끈 표본은 0개였다. 원격용 망토 자산 선택과 물리 계산 실행은 서로 다른 상태다.
- [기존 경량 이동](../../Performance/Reports/ProjectJ_MMO_Remote_Motion_2026-12-14.md)과 [전투 경량 경로](../../Performance/Reports/ProjectJ_MMO_Remote_Animation_2026-12-14.md)는 아직 선택 사항이다. `ground_graphs`, `compact_candidates`, `body_anchors`, `shared_wrists`, `foot_projections`, `gpu_outfit_parts`, `remote_pose_holds`가 모두 0이다. [품질 설정](../../../Config/DefaultScalability.ini)에서 Effects 2·3의 원격 전투 홀드 기본값은 0이다. 이전 비교에서 일관된 이득이 없던 스위치는 켜지 않았다. 보조 물리·접촉 선별과 리더 예산은 별개다.

### 점프·공격·서버를 분리한 진단

1. **점프**. 네 회 모두 이륙·착지 경계에서 새 포즈가 확인된 원격은 각각 199/199명, 점프 구간 250ms 초과 인원은 0명이다. 이륙 최대는 원본에서 33.18~34.23ms로 [앞선 129·130](../../Performance/Reports/ProjectJ_MMO_RootCause_And_Optimization_2026-12-15.md)의 28.32~29.27ms보다 높았다. 변경 전 바이너리를 교차 실행하지 않아 버전 차이와 실행 편차의 몫은 나눌 수 없다. 착지 최대 29.03~30.59ms도 60fps의 16.67ms 예산을 넘는다. **스파이크가 해결됐다고 판정하지 않는다.**
2. **프레임 원인**. 130차 Client1 원자료에서 약 33.16ms 착지 프레임은 GT 25.57, RT 30.05, GPU 8.18ms였다. 그 직전 RT도 32.53ms였다. 주요 세 패스 호출 수는 1,866 / 1,882 / 1,865로 통상 이동 표본과 같았다. GT의 Cloth 대기 11.39ms는 다음 행에 잡혔다. 렌더 병렬 작업과 완료 대기, 동시 포즈 평가가 겹치는 구간이다. 같은 행의 GPU·GT·RT 시간이 동일 작업을 가리킨다고 가정하거나 워커 합산 시간을 프레임 길이와 더하지 않는다. [기존 공중 입력 비교](../../Handoffs/ProjectJ_MMO_Remaining_Bottlenecks_Handoff_2026-12-15.md)와 이번 결과는 방향 전환, 헤어 표면, 천 한 가지로 전체 피크를 설명하기 어렵다는 근거다.
3. **공격 중 갱신 간격**. [분석기](../../../Scripts/Validation/Summarize-MoverCrowd.py)의 동일 PC 배치 시각을 연속 serial에 대응시켰다. 137차 250ms 초과 5명 모두 동일한 `server_ms` 77,269 → 77,536 사이 **8틱**을 건넜다. 해당 두 배치의 발송 시각 차는 275.11ms, 디코드 간격은 284.77~284.84ms다. 136차 2명도 77,635 → 77,900으로 8틱, 발송 배치 간격 275.67ms였다. 두 경우 모두 그 사이 7번의 서버 배치가 존재하며 마지막 패킷 번호가 매번 증가했다. 따라서 한 프레임 동안 서버 전체가 멈췄다는 설명은 맞지 않는다. 개별 복제 대상의 상태 변경, 우선순위, 폴링·전송 예산과 전송 결과를 해당 틱별로 구분해야 한다. 배치의 마지막 패킷이 해당 액터를 실었다는 증거는 없고, 전송 스케줄의 어느 단계가 원인인지도 확정되지 않았다.
4. **관측 지연**. 반대로 138차는 공격 시 서버 배치 간격과 디코드 간격에서 250ms 초과가 각각 0건이지만 관측 간격만 27건이다. 로컬 디코드 후 경과 시간, 연속 수신 간격, 게임 프레임에서 읽은 간격, 보간기 out-of-sync 로그는 각기 다르다. 이들을 RTT나 패킷 손실률로 해석하지 않는다. 136~139의 공격 구간 서버 프레임 P95는 34.04~34.09ms다. 30Hz 페이싱을 포함한 프레임 간격으로 CPU 사용 시간은 따로 계측해야 한다.
5. **서버 로드**. 네 회 모두 서버 `LogMaterial` 경고 121건과 `LogProjectJServerGovernor` 부하 단계 상승 경고 1건이 남았다. 두 클라이언트 로그에 Warning·Error는 없었다. 136차 서버의 재질 패키지를 실제 Asset Registry의 하드 참조와 대조했다. 121건 중 37건이 `/Game`이며 21건이 Spellblade다. `BP_Spellblade`는 리더와 시작 외형 10개를 모두 직접 참조한다. **리더가 직접 참조하는 재질 17개 전부가 21개 경고 패키지에 포함된다.** 리더의 직접 참조 밖에는 MT_Cloak, MT_Inner_Down, MT_Inner_Up, MT_Upper_Side가 남는다. 표시 메시만 소프트 참조로 바꿔도 17개로 가는 다른 경로는 유지된다. 이 관계만으로 로드 시간 전체를 배분하거나 쿠킹 뒤의 경고 소멸을 단정할 수 없다.
6. **접속 시 망토 재생성**. 네 회 모두 Client1의 `Recreating Clothing Actors`는 기본 Cloak 200건, 원격 Cloak 199건이다. [모듈러 컴포넌트](../../../Source/Project_JCharacter/Private/Components/Project_JModularMeshComponent.cpp)는 등록·BeginPlay·역할·PlayerState를 확인한 뒤 원격용 자산을 비동기로 요청한다. 기본 의상 등록 이후 교체가 발생하는 구조다. 이는 원격 199명이 항상 물리를 두 번 계산했다는 뜻이 아니다. 가능하다면 최초 표시가 확정되기 전에 올바른 변형을 미리 준비하고, 역할이 모호한 경우 기존 안전한 전환을 보존한다. 초기 PSO, 소프트 로드, 컴포넌트 등록과 첫 병렬 평가 비용을 분리하기 전에는 어느 한쪽이 접속 피크 전체를 만든다고 판정하지 않는다.

## 자료 조사와 적용 순서

### 외형의 일관성을 먼저 보장하는 설계

- [Epic Lyra의 장비 수명과 인벤토리](https://dev.epicgames.com/documentation/unreal-engine/lyra-inventory-and-equipment-in-unreal-engine)에서 소유 중인 아이템과 장착 중인 표현 객체를 분리한 점을 참고한다. 오픈소스 [UMA의 의상·피부 제작 규칙](https://github.com/umasteeringgroup/UMA/blob/master/UMAProject/Assets/UMA/Docs/ContentCreation.md)에서 가림·교체를 제작 데이터로 둔 점도 참고할 만하다. Project J는 기존 서버 슬롯을 유지하며, 표시 파츠가 바뀌는 최소 단위를 클라이언트가 결정한다. UMA는 다른 엔진의 구현 사례다.
- [Epic Mutable](https://dev.epicgames.com/documentation/en-us/unreal-engine/mutable-skeletal-mesh-generation-in-unreal-engine)은 캐릭터 조합에 따라 표면·재질을 생성하는 후보로 남긴다. 같은 모습이 충분히 반복되고 원본 파츠를 완전히 해제할 수 있으며 첫 생성 지연·캐시 용량·교체 중 공간과 재질 섹션 수까지 유리할 때 시험한다. 200명 모두 고유 외형인 경우도 포함한다. 현 단계에서 별도 플러그인이나 병합 경로를 기본으로 추가할 근거가 없다.
- [Epic Chaos Cloth의 시뮬레이션·렌더 메시 분리](https://dev.epicgames.com/documentation/unreal-engine/panel-cloth-editor-overview)처럼 고정 경계, 접힘선과 몸에 닿는 부위에 물리 정점을 배분한다. 여러 옷의 관통은 [ContourCraft 논문](https://doi.org/10.1145/3641519.3657408)과 [공개 구현](https://github.com/Dolorousrtur/ContourCraft)에서도 별도의 문제로 다룬다. 프로젝트에서는 먼저 체형별 충돌체와 겹치는 표면 제거로 검증한다. 학습 기반 솔버의 실시간 도입은 이번 범위에서 근거가 부족하다.

### 검증 순서와 중단 기준

1. **측정의 우선순위는 동시 포즈와 공격 복제다.** 같은 이륙·착지 변화를 기준으로 캐릭터별 필수 본 수, 실제 클립 추출 횟수, GT 준비와 병렬 평가·완료 대기, RT 가시성, 로컬 천 대기 및 관찰자 자체 시간을 같은 타임라인에서 본다. 318본과 총 워커 시간만으로 본 감축 목표를 정하지 않는다. 등록·모드 전환에만 필요한 일을 분리한 다음 접점·필수 소켓에 닿지 않는 보조 가지부터 시험한다. 신규 지상 전용 그래프를 다시 만들어도 공중 경계의 비용이 줄어든다는 보장이 없다. NPC 32기의 FootIK는 별도 대조군을 두고 실측한다. 서버는 앞서 검출된 8틱 대상에 한해 Iris의 대상별 변경·대기·쓰기 결과를 확인한다. 서버 판정 베이크나 GPU 이관은 이 증거로 정당화되지 않는다.
2. **아트 제작은 일반 스키닝 Head의 원격 LOD부터**. [Skeletal Mesh LOD](https://dev.epicgames.com/documentation/unreal-engine/skeletal-mesh-lods-in-unreal-engine)와 [MetaHuman LODSync 사례](https://dev.epicgames.com/documentation/en-us/metahuman/lodsync-component-for-unreal-engine)처럼 부위별 감축량을 다르게 둔다. 기존 [코디네이터](../../../Source/Project_JCharacter/Private/Components/Project_JAnimationUpdateCoordinatorComponent.cpp)의 표시 LOD 결정이 Head에도 확장될 때 새 제어기와 충돌하지 않게 한다. 로컬·근거리와 얼굴 외곽은 보존하고 중거리·원거리 머리카락의 내부 중첩, 마스크 오버드로, 평면 수, 측면 실루엣과 그림자를 함께 시험한다. [Strands2Cards 연구](https://kenji-tojo.github.io/publications/strns2cards/)와 [Epic Hair Card Generator](https://dev.epicgames.com/documentation/unreal-engine/creating-hair-cards-and-lods-using-hair-card-generator)는 원본 스트랜드가 있는 경우의 제작 후보이다. 현재 스킨 메시의 마스크 재질만으로 원본 Groom의 존재를 가정하거나 자동 변환하지 않는다.
3. **서버와 접속 비용은 숨은 리더에서 시작**. 렌더용 전체 표면과 재질을 줄인 최소 리더의 복사본을 제작 환경에서 비교한다. 동일한 기준 자세, 본 인덱스 매핑, 곡선과 소켓, 물리·접촉, 필수 본, bounds, 숨겨진 채 틱하는 조건을 검증한다. 이어 BP에서 표시용 의상과 이펙트의 직접 참조를 분리한다. 전용 서버의 참조 그래프, 실제 로드 패키지와 냉시작 메모리·시간을 각각 비교한다. 서버에서 BeginPlay 이후 컴포넌트를 숨기거나 경고 수준만 바꿔도 앞선 에셋 로드는 취소되지 않는다.
4. **기본값 채택 조건**. 원본·후보를 같은 장비, 같은 카메라와 입력, 같은 설정으로 교차 실행한다. 로컬·근거리의 손발과 무기 접점, LOD 전환의 머리·의상 끊김, 천 복귀, 그림자와 속도 버퍼, 교체 중 구멍·겹침을 영상으로 검수한다. 이륙·착지 첫 프레임 199/199 유지, 점프 250ms 초과 0명, 공격 전달 지연·프레임 꼬리·초기 접속·서버 비용도 같이 본다. 이득이 작거나 악화되면 기존 기본값으로 남긴다. 일반 이동, 점프, 혼합 전투는 별도의 예산이다.

## 검증 범위와 재현 자료

- 공식 설치형 UE 5.9의 직접 UnrealBuildTool로 Development Editor 빌드 성공. `BodyRigAudit2` 기본 회귀 193건, `BodyRigRendered1` 렌더링 포함 집중 검사 13건이 각각 실패·경고 없이 통과했다. 두 집합에는 공통 검사가 있다. Python `Scripts/Tests` 125건 성공. 새 네이티브 클래스 경로와 팔로워 조회 함수의 Python 노출도 실물 에디터에서 확인했다.
- 로컬 `Saved/Validation/PlayerLocomotion/BodyRigAudit1/Probe1.log`는 에셋별 섹션·재질·장비 정의, `Probe2.log`는 직접 의존성 대조다. `Saved/Validation/GroupD_20260910/PerfDec134~139`는 예비와 최종 관측 원본이다. CSV 60개와 에디터 로그 4개의 로컬 보존 위치·크기·SHA-256은 [중앙 보관 규칙](../../Maintenance/Local_Archive_Policy.md)에 따라 기록했다. 동일한 등록 표는 보존본을 공유한다.
- 캐릭터·장비 에셋을 저장하거나 패키징하지 않았다. 장비 정의를 추가해야 가능한 방어구 세트 실착과 조합 전체의 천 관통·다른 직업 대규모 배치, 원거리 품질 비교, WAN·실기 200클라이언트, 쿠킹된 전용 서버는 미검증이다. 이번 네트워크 실험은 시각 비교용 캡처를 끈 시간 측정이다.
