# 캐릭터·의상·장비 LOD 제작

신규 표면 메시의 공통 도구는 LOD가 없는 에셋에 축소 단계를 만든다. 이미 제작된 체인은 보존한다. 현재 스펠블레이드의 몸체와 무기는 각각 전용 제작 단계에서 검증한 체인을 사용한다. 텍스처 해상도·압축·스트리밍 기준은 [무기 메시·텍스처 제작 규격](../../Combat/Authoring/Weapon_Asset_Standards.md)을 참고한다.

## 칼리스타의 몸체와 장비

[칼리스타 교체 절차](Spellblade_Calista.md)의 표시 몸체는 `/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader` 하나다. 몸·얼굴·머리카락·갑옷·망토가 함께 전환된다. `CharacterMesh0`에서 직접 재생하며 몸체를 따라가는 별도 의상 메시가 없다.

| 몸체 단계 | LOD0 대비 목표 | 화면 크기 | 전체 면 / 기본 착용 시 표시 면 | 전체 / 표시 섹션 | 제작 설정 |
| --- | ---: | ---: | ---: | ---: | --- |
| LOD0 | 100% | 기준 | 86,121 / 70,999 | 22 / 14 | 스킨과 표정 모프 원본 |
| LOD1 | 52.5% | 0.36 | 45,212 / 36,900 | 22 / 14 | 정점당 최대 8본, 모프 재매핑 |
| LOD2 | 22.3% | 0.16 | 19,204 / 15,908 | 22 / 14 | 정점당 최대 4본 |
| LOD3 | 11.3% | 0.068 | 9,731 / 7,848 | 21 / 13 | 눈 안쪽 작은 면이 줄어든다. 정점당 최대 4본 |

[Prepare-CalistaBody](../../../Scripts/Authoring/Prepare-CalistaBody.py)는 기준 몸체를 만든다. 최종 비율은 [Build-CalistaOutfit](../../../Scripts/Authoring/Build-CalistaOutfit.py)의 `reduce_clothing`에서 대체 부위까지 합친 메시를 기준으로 적용한다. 각 단계를 LOD0에서 직접 축소하며 본 경계를 보존한다. LOD1부터 히스테리시스는 0.012다. `SectionsToPrioritize`로 기본 의상 상·하의를 보호해 먼 거리의 피부 관통을 줄인다. 번호는 LOD0 슬롯명에서 찾아야 한다. [Epic의 메시 축소 설명](https://dev.epicgames.com/documentation/unreal-engine/skeletal-mesh-lods-in-unreal-engine)과 [보조 움직임 정책](Secondary_Motion_Authoring.md)을 참고한다.

전체 면에는 가려진 대체 형상도 포함된다. 표시 면은 가장 흔한 갑옷·양쪽 망토 착용 상태에서 표시되는 섹션을 더한 값이다. 렌더 패스마다 드로 콜 수가 다르고 데이터가 상주하므로 가려진 면 수만으로 비용을 추정하지 않는다. 별도 장검·검집은 아래 표에 구분한다.

재임포트 시 원본 72,287면 중 손톱에 반복된 1,288면을 정리한 과정을 확인한다. `RemoveRepeatedFaces`는 `MAT_CALISTA_BODY` 안에서 원본 정점 ID와 진행 방향, 재질 그룹, UV, 노멀·탄젠트, 색상과 모프 노멀을 대조한다. 정점 ID가 스킨 가중치와 모프 위치를 소유하므로 좌표만 같은 정점을 합치지 않는다. 원본 판본이나 중복 조건이 달라지면 축소 전에 새로 검수한다.

[장검과 검집 제작](../../../SourceArt/Weapons/Calista/README.md)에서 발도형 `SK_Spellblade_longblade`와 납도형 `SK_Spellblade_longblade_in`은 LOD0 삼각형이 각각 2,440개와 3,660개다. 둘 다 LOD1/2의 목표는 50%/25%, 화면 크기는 0.35/0.18이다. 보석 장식 두 종류는 각각 432개 삼각형의 단일 LOD다. 장비는 별도 스켈레톤의 기준 포즈를 사용한다. 여러 LOD가 있는 무기 컴포넌트에는 자동 전환에 필요한 틱을 유지한다.

## 공통 데이터와 실행 책임

공통 기본 체인은 **LOD0–2**다. 새 몸체·의상·헤어는 품질과 실제 전환 비용을 검수한 뒤 적용 범위를 결정한다. 2026-10-24 의상 7개에 적용한 [스켈레탈 Nanite 비교](../../Performance/Reports/ProjectJ_Character_Nanite_2026-10-24.md)는 당시 별도 의상의 시험 기록이다.

- 공통 설정: `/Game/DataAssetSets/Editor/LOD/DA_MeshLOD_Default`. Editor 전용 `Project_JMeshLODSettings`가 **native USkeletalMeshLODSettings를 소유**하고 정적 장비용 native `FStaticMeshReductionOptions`도 함께 저장한다. native class의 비공개 export 제한 때문에 상속하지 않고 구성한다.
- SkeletalLODs는 native 설정, StaticMeshLODs는 정적 메시 설정이다. 기본 LOD1/2의 목표 삼각형은50%/25%, 화면 크기는0.35/0.18이다. 다른 제작 묶음은 설정 에셋을 복제해 선택할 수 있다. 설정 변경이 이미 제작된 메시를 소급 재생성하지 않는다.
- LOD0에는 공통 설정을 적용하지 않는다. skeletal influence 한도는 원본을 유지하며 뼈 제거·bake pose·특정 skeleton/section 우선순위가 있는 공통 설정을 거절한다. native per-level 설정만 새 LOD에 복사하고 MinLOD/streaming 정책이나 런타임 profile 참조를 새로 연결하지 않는다.
- 이미2개 이상 LOD가 있으면 그 전체 체인을 보존한다. 목표 개수가 더 많아도 자동 추가/재생성하지 않는다. 재임포트 후 기존 LOD의 품질·유효성을 전수 승인한다는 뜻은 아니다.
- 공통 제작 도구는 skeletal에 엔진 `FLODUtilities`를, static에 엔진 source model·reduction 설정과 메시 빌드를 사용한다. 런타임에서 지오메트리를 다시 축소하지 않는다.

## 추가할 때의 순서

1. 임포트한 에셋을 Content Browser에서 선택하고 **Project J → Inspect Mesh LODs**로 검사한다. 한 번에 최대 32개를 명시적으로 선택한다.
2. 엔진 Data Validation은 `ValidationRoots` 안에서 읽기 전용으로 진단한다. [기본 검사 범위](../../../Source/Project_JCharacterEditor/Private/Authoring/Project_JMeshLODSettings.cpp)에 캐릭터·무기·장비 경로를 등록한다. 칼리스타의 몸체와 장검은 각각 `/Game/Characters/`와 `/Game/Weapons/`에 속한다. 검사는 메시를 생성·저장하지 않으며 의도된 단일 LOD를 자동 실패로 처리하지 않는다.
3. 일반 몸체·일반 의상·정적 장비의 표면 메시인지 검수한 뒤 `Surface`로 명시해 Preview한다. hair/fur/card를 파일 이름으로 추측해 자동 분류하지 않는다. 애매하면 `Unclassified`나 `Hair`로 유지한다.
4. 에디터·빌드·검증이 정상 종료된 뒤 Apply한다. 설정 에셋을 지정하지 않으면 공통 기본값을 사용한다.
5. 저장된 에셋을 다시 열어 전환·재질·변형·접촉을 확인하고 기존 장착 경로에 연결한다. 생성 성공은 제작 품질 승인과 다르다.

### 새 캐릭터의 표현 예산 확인

| 항목 | 기존 제작·검사 경로 |
| --- | --- |
| 메시·LOD | `Inspect Mesh LODs`로 원본의 단계 수와 수동 검수 대상을 확인한다. 캐릭터 BP에서 표시 메시의 Forced LOD, Leader Pose와 부모 LOD 동기화를 확인하고, 원격 카메라 거리 변화로 실제 전환을 본다. |
| Cloth | 의상 컴포넌트의 `Allow Cloth Quality Budget`, 유효한 Leader Pose와 `NoVisualBudget` 태그를 확인한다. 실행 예산에서 정지·복귀까지 허용하는 옵션은 품질 예산과 별도다. 메인 메시 자체의 Cloth는 메시의 Cloth LOD 매핑과 실제 평가 비용을 검수한다. |
| 본 기반 움직임과 Cloth 충돌 | 파츠의 실제 Physics Asset, 시뮬레이션 본·앵커·충돌 조합과 Cloth 바인딩을 [보조 움직임 제작 기준](Secondary_Motion_Authoring.md)으로 점검한다. |
| 전투 FX | 실제 공격에서 사용하는 `AttackPresentationProfile`의 큐를 열어 `Use Remote Spawn Budget`, Niagara System의 Effect Type 및 반복 효과 종료 정책을 확인한다. 생성 예산과 이미 활성화된 Niagara의 거리·수량 제한은 각각 확인한다. GameplayWarning은 기존 필수 경고 경로에서 검수한다. |

모듈러 의상 예산은 Leader Pose가 있는 파츠를 대상으로 한다. [Winger](Winger_UE5_Export_2026-11-11.md#긴-뒤쪽-천의-chaos-cloth)는 메인 메시에서 LOD0의 Cloth와 LOD1·2의 해제를 확인한다. 칼리스타는 일체형 몸체의 모든 LOD에서 Cloth 바인딩이 비어 있어야 한다. [2026-11월 분리형 망토 200체 실측](../../Performance/Reports/ProjectJ_Spellblade_Secondary_Motion_2026-11-24.md)은 당시 구성에 한정한다.

신규 BP를 검수할 때는 `Inspect-CharacterPresentationBudget.py`로 상속된 컴포넌트 템플릿의 메시 LOD, Cloth 예산 허용 플래그, `NoVisualBudget`을 한 번에 읽는다. 기본 Combat Presentation Set은 자동 검사한다. 장착·공격에 따라 고르는 Set 또는 Profile은 `ProjectJBudgetPresentations`에 쉼표로 구분해 지정한다. 보고서는 `Saved/PresentationBudgetInspection/<실행명>/report.json`에 저장된다. 에셋과 맵은 읽기 전용으로 연다.

```powershell
$root = (Get-Location).Path
$editor = 'C:/Program Files/Epic Games/UE_5.9/Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
& $editor "$root/Project_J.uproject" -run=pythonscript -unattended -NullRHI -NoLiveCoding -nop4 `
    '-DisablePlugins=EditorToolset,AutomationTestToolset,ToolsetRegistry' `
    "-script=$root/Scripts/Authoring/Inspect-CharacterPresentationBudget.py" `
    '-ProjectJBudgetRun=SpellbladeWingerReview' `
    '-ProjectJBudgetBlueprints=/Game/Character_BPs/Spellblade/BP_Spellblade,/Game/Characters/Winger/Blueprints/BP_Winger' `
    '-ProjectJBudgetPresentations=/Game/DataAssetSets/Presentation/Spellblade/Longblade/DA_AP_Spellblade_Longblade_SwordCues'
```

`modular_candidate_requires_runtime_leader`는 실행 중 Leader Pose 연결을 확인할 후보를 가리킨다. `mesh_owned_cloth_outside_modular_budget`은 메인 메시의 Cloth LOD 매핑을 검수할 대상이다. 실제 Cloth 등록, 동적 장착, Niagara 거리 제한과 필수 경고 타이밍은 플레이 중 확인한다.

저장소 루트에서 실행 예:

```powershell
$meshes = @('/Game/Characters/NewBody/SK_NewBody.SK_NewBody',
            '/Game/Equipment/NewSet/SM_NewSword.SM_NewSword')
./Scripts/Authoring/Invoke-MeshLODAuthoring.ps1 -Action Inspect -Assets $meshes
./Scripts/Authoring/Invoke-MeshLODAuthoring.ps1 -Action Preview -Role Surface -Assets $meshes
./Scripts/Authoring/Invoke-MeshLODAuthoring.ps1 -Action Apply -Role Surface -Assets $meshes
```

프로젝트 EngineAssociation의 설치 경로를 찾지 못하면 `-EditorExecutable`에 해당 엔진의 `UnrealEditor-Cmd.exe`를 지정한다. 다른 설정은 `-Policy /Game/.../DA_Other.DA_Other`로 선택한다. 공통 설정은 저장소에 포함하므로 일반 사용자가 매번 생성할 필요가 없다. 누락된 새 환경에서만 `-Action CreatePolicy`를 사용하며 기존 설정은 덮어쓰지 않는다.

직접 호출 진입점은 `-run=Project_JMeshLOD -unattended`다. `Action`, `Assets`(쉼표 구분 명시 목록), `Role`, `Policy`, `Report`를 받는다. raw commandlet 종료0은 완료,2는 검수 대상 보존,1은 오류다. 스크립트는 검수 대상을 경고하고 실제 종료 값은 `process.json`에 남긴다. 보고서의 입력 수와 실제 처리 수가 맞지 않으면 스크립트도 실패한다.

## 자동 생성에서 제외하는 경우

| 경우 | 처리 |
| --- | --- |
| 기존 LOD 체인 | 보존. 별도 재임포트/전환 품질 검수 |
| 활성·미바인딩 Clothing asset, Cloth 바인딩 | 원본 보존·검수. native Clothing LOD 매핑·전환/시뮬레이션 검수 |
| Groom·Groom Binding | native Groom LOD·binding 제작 경로 사용 |
| 카드 헤어·퍼·WPO 의상 등 | `Hair` 또는 공통 설정의 `ManualReviewAssets`로 명시. 일반 표면 자동 축소에서 제외 |
| morph target | 보존·검수. native morph remap과 표정/극단 변형 검수가 필요하며 이 경로가 임의 삭제하거나 자동 remap하지 않음 |
| alternate skin weight profile·mesh deformer | 보존·검수. 해당 소비/LOD 매핑 확인 |
| Nanite·기존 skeletal LODSettings·static LODGroup | 기존 native 정책 보존·검수 |
| 단일LOD에 남은0이 아닌 플랫폼/품질 MinLOD | 생성 후 최소값이 새로 활성화되어 로컬 품질을 바꿀 수 있으므로 보존·검수 |
| 너무 작은 메시·실제 삼각형 감소가 없는 후보 | 생성 검증 실패. 단계 수만 늘린 결과를 저장하지 않음 |
| 미저장 변경·읽기 전용·분리 sidecar 패키지·redirector·중복/프로젝트 밖 경로 | 자동 저장 거절 |

새 에셋의 의미·WPO·custom deformer를 이름이나 형상만으로 완전히 알아낼 수 없다. `Surface` 선언은 제작자의 일반 표면 검수를 뜻하며 모든 예외의 자동 탐지 보장이 아니다. 검수된 의상과 헤어를 임의로 같은 그룹에 묶지 않는다.

`ManualReviewAssets`에 명시한 에셋은 저장 시 일반 LOD 경고 대신 정보 메시지를 남긴다. 자동 축소 제외와 inspector/commandlet의 `Review` 판정은 유지한다. 이전 분리형 망토의 예외는 교체 때 정리했다. 신규 파츠는 실제 Cloth·헤어·모프 등 수동 검수 사유로 등록한다. 명시하지 않은 단일 LOD/Cloth 메시의 검토 경고, LOD0 누락 오류와 플랫폼·품질 MinLOD 경고는 유지한다.

이 경로의 `Surface`는 표시용 geometry다. canonical 게임플레이 pose를 생성하는 메시의 LOD나, 실제 ABP/PP graph의 IK·RigidBody `LODThreshold`까지 에셋 단독으로 보장하지 않는다. 연결 후 실제 node의 LOD별 실행·physics 참여·소켓을 확인한다. 동일 mesh를 다른 graph나 독립적인 장비 액터에 사용하는 경우에도 해당 소비 계약을 검수한다.

## 저장·실패·품질 보존

Preview는 transient 복제본만 생성하고 원본을 바꾸지 않는다. Apply는 **격리된 unattended commandlet**에서만 실행한다. 복제본을 먼저 검증하고 원본을 백업한 뒤 같은 native 경로로 생성한다. 보호 값 비교와 임시 패키지 저장이 성공하고 원본 파일 지문도 같을 때만 선택한 패키지를 교체한다. 파일 교체 실패 시 백업 복구·지문 확인을 시도하고 보고서에 결과를 남긴다. 여러 에셋은 개별 commit이며 일괄 transaction이 아니다. 강제 종료/전원 장애나 복구 실패는 보고한 원본 백업으로 복구해야 한다. live editor의 Save All에 실패한 반쪽 결과를 남기지 않는다.

`Saved/MeshLODAuthoring`에 실행별 보고서·실제 process 종료 값·원본 백업이 남는다. 운영 원본·관련 없는 에셋·Config·공유 Cook 저장소를 이 도구가 일괄 수정하지 않는다. Cook 자체를 실행하지 않는다.

검사는 LOD0 정점/법선/UV/색/인덱스·가중치·section bone map·required/active bone 배열·reference skeleton·재질/소켓·물리 참조·원본 제작 설정을 보호하고, 실제 LOD 수·삼각형 감소·정확한 required-bone 배열을 확인한다. 엔진이 새 LOD를 반영해 다시 계산하는 **자동 UV streaming density**는 authored material/slot과 구분한다. 수동 density override는 보존한다. 수치 검사가 시각 품질을 대신하지 않는다.

공용 표시 몸체와 LeaderPose 의상은 기존 로컬 품질 경로를 사용한다. 2026-10-24 무기 예산 조정 후 공용 `Project_JWeaponPresentationActor`의 정적 무기는 **로컬·원격 모두 엔진의 화면 크기 기반 LOD**를 사용한다. 로컬 소유만으로 LOD0에 고정하던 대여 상태와 Controller 변경 delegate·등록/해제 경로를 제거했다. authored/다른 시스템의 명시 forced LOD는 유지하며 추가 actor tick·RPC·복제 상태는 없다. 이 변경은 몸체·LeaderPose 의상이나 canonical 게임플레이 pose/socket 정책을 바꾸지 않는다. 독자적인 장비 액터·Groom·LODSync·컴포넌트 override는 해당 표시 경로의 품질 계약도 별도 확인한다.

근접 로컬 품질, 원격 LOD 전환, 장비/망토 관통·손발 접촉, 뼈/소켓, 머티리얼/WPO, morph 극단값, 화면 복귀·재장착·avatar 교체를 실제 연결에서 검수한다. 서버 CMC·GAS·SSR 판정은 canonical pose/socket 권위를 유지하며 시각 LOD에 맞춰 판정 정확도를 낮추지 않는다.

## 에디터에서 LOD 비교와 적용 판단

`/Game/Developers/LODReview/L_MeshLODReview`에서 캐릭터 12개를 세 방향과 네 단계로 비교한다. 기존 카메라와 Outliner 이름을 유지했다. `Camera_BareFront`는 갑옷을 입은 사선, `Camera_DressedFront`는 정면, `Camera_DressedBack`은 머리카락과 망토가 보이는 후면이다. `Camera_Overview`에서 전체를 볼 수 있다.

각 줄의 `Forced LOD Model` 1/2/3/4가 실제 LOD0/1/2/3에 대응하고 0은 자동 선택이다. 이 장면은 컴포넌트의 Post Process와 물리를 꺼서 기준 포즈의 윤곽·재질·헤어 카드·망토·손가락을 비교한다. [Create-MeshLODReview.py](../../../Scripts/Authoring/Create-MeshLODReview.py)의 `-ProjectJVerifyLODReview`로 저장된 맵을 다시 열어 배치, 단계, 중복 파츠 부재와 원본 파일 보존을 검사한다.

실행 중에는 다음 두 검사를 구분한다. 2026-12-20 두 PIE 검사 모두 발도와 납도에서 같은 무기 액터가 유지됐다.

- [몸체 LOD 검사](../../../Scripts/Validation/Validate-SpellbladeBodyLOD.py)는 0 → 1 → 2 → 3 → 0을 강제하며 이동·발도·재납도 과정의 표시 단계와 소켓 오차를 확인했다. 이 검사는 거리 기반 자동 전환을 측정하지 않는다.
- [장검 LOD 검사](../../../Scripts/Validation/Validate-SpellbladeBladeLOD.py)는 카메라 거리를 바꾸며 검과 검집 모두 `forced=0`, `rendered=1`에서 0 → 1 → 2 → 0으로 전환되는 것을 확인했다. 칼끝·손가락 접촉과 복귀 품질은 [무기 파지 가이드](Weapon_Hand_Contact_System.md)를 따라 실제 동작에서도 확인한다.

2026-10-16에 채택한 이전 몸체 3단계와 10월의 의상·물리 표본은 [당시 LOD와 Cloth 검증](../../Performance/Reports/ProjectJ_Cloth_Budget_200_2026-10-25.md)에서 구분해 읽는다. 새 몸체의 군중 성능과 원격 전환 품질은 현재 구성으로 측정한다.
