# 플레이어 전투 이펙트의 공통 최적화

## 콘텐츠 브라우저에서 찾기

다운로드 팩과 프로젝트 결과물은 로컬 컬렉션에서 `PJ_VFX_`로 검색한다. [시스템과 재료별 색인·갱신 방법](CombatVFXLibrary.md)

전투 이펙트의 루트는 `/Game/Effects/ProjectJ/Combat`이다. 아래는 2026-12-20 칼리스타 전환 후 폴더별 `.uasset` 파일 수다. 기술 하나가 여러 자원을 쓰고 같은 자원을 여러 기술이 공유한다.

| 폴더 | 에셋 | 관리 범위 |
| --- | ---: | --- |
| `Greatsword` | 128 | 대검 전용 `Materials`, `Meshes`, `Particles` |
| `Spellblade` | 168 | `Eclipse` 검기와 파편, `Lunar` 공간 연계, `Dodge` 회피, `Buffs` 지속 버프 |
| `Shared` | 86 | `Trails` 검 궤적, `ForwardSlash` 공통 검기, `SkillDetails` 세부 연출, `Surface` 지면 반응, `Impacts` 피격, `Zap` 번개, `Textures` 공용 텍스처, `Scalability` 나이아가라 예산 |

- 새 직업은 루트 아래에 직업 폴더를 만든다. 두 직업에서 쓰는 자원은 `Shared`에 한 번만 저장한다. 예를 들어 `T_SpellbladeDodgeWakeBreakup`은 대검과 지면 효과도 사용하므로 `Shared/Textures`에 있다. 원본 팩, 판정과 연출 프로필, GameplayCue는 기존 소유 경로에 둔다.
- [메시 제작 함수](../../../Scripts/Authoring/ForwardSlashAssets.py)는 각 효과 폴더의 `Meshes`에 직접 가져온다. 예를 들어 `Spellblade/Eclipse/Meshes`에서 검기를 찾는다. 재제작 전에 기존 메시 경로와 LOD를 확인한다.
- `NS_SeamBreak`와 지면 자원 6개는 [게임 설정](../../../Config/DefaultGame.ini)에서 불러오고 Cook 대상에 포함한다. 직접 참조가 없어도 유지한다. `Shared/Zap/NS_CombatZapBurst`는 [제작용 번개](../../Animation/Authoring/Spellblade_CombatKit.md)다. `Shared/ForwardSlash/Audio`의 음원 4개는 현재 패키지 참조가 없지만 대체본이나 폐기 근거를 확인하지 못해 보존했다.
- 버프 큐가 가리키는 `Spellblade/Buffs/NS_SpellbladeBuffSlash`는 유지했다. 이전 루트의 버프 복사본, Twin2의 소용돌이로 대체된 `SM_ArcTwin2`, 궤적 이미터 제거 후 남은 `M_BladeWakeSmoke`는 제거했다.
- [경로 검사](../../../Scripts/Tests/test_combat_effect_paths.py)로 폴더, 설정과 Cook 경로를 확인한다. 실제 이동 후에는 에디터를 다시 열고 참조가 새 패키지를 가리키는지, 리다이렉터가 남았는지 확인한다. 이번 이동에서는 172개 에셋과 참조 패키지 158개를 저장했다. 300개 모두 새로 불러왔고, 이름 변경과 폐기분을 반영해 레지스트리 참조 1,224건 및 의존성을 대조했다.

## 검기 단면과 재질 제작

- 본체의 날, 날 안의 반사광, 지면에 남는 자국을 따로 확인한다. 외곽과 가장 밝은 선은 기하에 고정한다. 노이즈와 시간 변화는 안쪽 결, 파편, 소멸에 쓴다. 낮은 카메라에서 단면이 사라지거나, 밝은 띠가 캐릭터를 가리거나, 원호가 마디마다 흔들리는지 확인한다.
- [스펠블레이드 표면 제작](../../../Scripts/Authoring/Polish-SpellbladeSurfaces.py)은 근접·공간·진행 방향·교차 검기 재질, 방향 메시 7종과 지면 충격 4종의 표면을 갱신한다. 진행 방향의 근·중거리 LOD는 각 궤적에 수직으로 단면을 접고 원거리 LOD는 간소화한다. 지면 충격은 기존 지형 투영과 동일한 좌표계에서 UV 4~6번의 중앙을 솟게 한다. `Shear`는 짧게 겹치는 보조 스프라이트라 가운데가 비치도록 한다.
- 대검의 붉은 날과 지면 파편은 [검격 재질](../../../Scripts/Authoring/GreatswordBurstMaterial.py), 먼지·불티는 [입자 제작](../../../Scripts/Authoring/GreatswordParticles.py)에서 관리한다. 지면 균열과 날이 분진에 묻히지 않는지 본다.
- 대검은 `GreatswordParticles.py -GSFrontsOnly`로 검격 메시와 재질을 함께 갱신한다. 대검·스펠블레이드 진행 방향 메시의 전환 거리 계산에는 [CombatEffectLOD.source_radius](../../../Scripts/Authoring/CombatEffectLOD.py)의 LOD0 반경을 사용한다. 다른 LOD가 로드되면 합쳐진 경계가 커져 같은 원본을 다시 저장할 수 있다. 검증할 때는 에디터 재시작 후 같은 제작 스크립트를 다시 실행해 불필요한 저장이 없는지 확인한다.
- 재제작 전 [Fab 텍스처 3개](../../../THIRD_PARTY_ASSETS.md#2026-12-21-전투-검기-표면)의 경로와 최대 크기를 확인한다. UE 전체 에디터에서 `-EnablePlugins=CascadeToNiagaraConverter,NiagaraToolsets`와 `-ExecutePythonScript=<제작 스크립트 절대 경로>`를 쓴다. 대검 재질만 바꿀 때는 `GreatswordParticles.py`에 `-GSMaterialsOnly`를 추가한다. 사용자 정의 입력 핀과 텍스처를 모두 연결한 뒤 컴파일한다. 저장 후 에디터를 다시 열어 재질 오류와 누락된 의존성을 검사한다.

### 2026-12-21 검증 범위

- 스펠블레이드 115개 동작 중 49개가 방향 메시 7종을 공유한다. 근접·공간 검기 및 지면 충격 적용 범위와 중복되므로 개수를 합산하지 않는다. 기본 3연타, 네 방향 이동, 교차 베기, 발차기 등을 포함한 플레이 9건과 나이트폴·피니셔·연계의 지형 및 카메라 비교 7건에서 입력 순서와 재생 몽타주를 대조했다.
- 대검은 24개 플레이 시나리오를 확인했다. 곡선 참격 30종의 단면과 굴곡을 조정하면서 검격 메시 100개 기준 근거리 삼각형 합계가 2,320개 증가했다. 중거리와 원거리 삼각형 합계는 유지했다. 각 메시의 LOD별 섹션과 삼각형 수를 다시 불러와 확인했다.
- 에디터 재시작 후 두 직업의 표면과 검격 메시를 다시 제작했을 때 추가 패키지 저장은 0건이었다. 입력·판정·복제 코드는 변경하지 않았다. 이 검증은 단독 PIE 기준이며 다중 접속 지연, GPU 프레임 비용, Cook은 측정하지 않았다.

## 실시간 처리

[전투 연출 컴포넌트](../../../Source/Project_JCharacter/Private/Components/Project_JCombatPresentationComponent.cpp)가 현재 공격의 월드 메시 유무를 한 번 기록한다. 원격 플레이어의 단발 효과는 기존 품질 옵션, 거리 제한과 [월드 재생 예산](../../../Source/Project_JCharacter/Private/System/Project_JPresentationBudgetSubsystem.cpp)을 사용한다. 직업별 분기는 없다.

- 한 프레임에 허용하는 시도는 기존 4회다. 대기 중인 소유자 몫을 뺀 마지막 한 자리를 보조 입자에 쓰지 않는다. 이때 `RejectedSupporting`이 증가한다. 거절한 단발 효과를 다음 프레임에 뒤늦게 재생하지 않는다.
- 월드 메시가 있는 플레이어 공격에서 메시 자체, 지면 지정, 사운드를 제외한 단발 입자가 보조 대상이다. 입자만 사용하는 공격은 기존 일반 예산을 쓴다. 본인·현재 관전 대상과 게임플레이 경고는 이 예산을 거치지 않는다. 반복 효과에는 기존 대기열과 취소 규칙을 유지한다.
- `NET_CombatSupport`는 나이아가라가 생성 시점에 확인하는 두 번째 제한이다. 기본 조건은 이 타입을 공유하는 활성 인스턴스 96개와 효과 위치 기준 55m다. 로컬 효과는 허용하며, 이미 재생 중인 효과를 거리 변화로 중단하거나 다시 시작하지 않는다. 일반 원격 효과의 기존 시전자 거리 옵션과 별개다.
- [이동 잔상](../../../Source/Project_JCharacter/Private/Combat/Project_JCombatSurfaceDetail.cpp)의 `TravelViewed`는 직접 보고 있는 캐릭터와 별도 카메라로 촬영하는 본인을 구분한다. 카메라 액터가 시점일 때는 로컬 컨트롤러가 조종하는 캐릭터이고 카메라와 거리가 24m 미만일 때만 추가로 허용한다. 주변 원격 캐릭터 전체에 이 예외가 적용되지 않는다.
- 전투 판정과 이동은 서버 로직을 유지한다. 원격 효과를 꺼도 경고와 피해 판정이 남아야 한다. 전용 서버에 이펙트 메시를 생성할 필요가 없다.

### 스펠블레이드 네 방향 이동

- [이동 연출](../../../Source/Project_JCharacter/Private/Combat/Project_JCombatSurfaceDetail.cpp)은 지정된 이동 중에만 진행 방향에 맞춰 짧은 흔적을 남긴다. `SM_CombatWake`의 표시 시간은 0.158초다. 보조 메시 풀은 본인 효과 기준 최대 16개, 한 프레임에 최대 6개를 허용한다. 원거리에서 줄여도 타격 경로나 입력은 달라지지 않는다. 전신 잔상에 쓸 포즈를 얻지 못할 때 원래 몸을 지우지 않는다.
- [동작별 방출](../../../Scripts/Authoring/EclipseRelease.py)은 전진·횡단·후퇴 방향에 맞는 메시를 기존 단발 큐에서 선택한다. [지면 파쇄](../../../Scripts/Authoring/SpellbladeCataclysm.py)는 [표면 표현](../../../Scripts/Authoring/EclipseImpact.py)과 함께 검토한다. 바닥의 색·경사와 검기의 실루엣을 비교하고 원경에서 파편부터 줄인다.

### 짧은 공격과 후속기

- [대검 표면](../../../Scripts/Authoring/GreatswordBurstMaterial.py)은 `T_MagicEnergy_Dark_02`와 `T_slash_Ribbon_01`로 열기와 파편의 끊기는 결을 나눈다. [스펠블레이드](../../../Scripts/Authoring/EclipseBrush.py)는 `T_MagicEnergy_Purple_01`과 `T_Ice_01`을 보라색 바탕과 청색 반사에 쓴다. [파열](../../../Scripts/Authoring/SpellbladeCataclysm.py)은 `T_Electric_4x4_M`에서 순간적으로 드러날 틈을 고른다. 원본 팩의 완성된 효과 전체를 중첩하지 않는다. 재질 샘플과 반투명 면적의 비용은 드로콜 수와 별개다.
- 가까이서 베거나 카메라를 향해 찌르면 검기 면이 좁아 보이기 쉽다. [검기 외곽 제작](../../../Scripts/Authoring/EclipseBrush.py)의 `ink_weight`는 동작과 형태에 맞춰 원래 궤적 바깥의 보조 검선과 파편에만 적용한다. 여러 타가 겹치는 E 연타의 첫 타와 둘째 타는 따로 조절한다. 길게 남는 수평선이나 물결을 만들지 않도록 원래 타격면, 손잡이 기준점, 지면 표본과 UV 시간 순서를 보존한다.
- [타격 형상](../../../Scripts/Authoring/LunarStroke.py)과 [효과 연결](../../../Scripts/Authoring/LunarBursts.py)에서는 발차기·어깨 타격·칼자루 타격·방어에 짧은 파편과 연무만 만든다. 세 LOD 모두 칼날을 그리는 UV 구간을 비운다. 발차기는 첫 앞꿈치 판정, 어깨 타격은 전방 접점에 둔다. 두 프로필은 공용 나이아가라 안의 나선·원형 채널도 선택적으로 끈다. 같은 시스템을 쓰는 버프에는 이 설정이 전달되지 않는다. 실제 회전 공격인 `Twin2`는 첫 맥동의 중심과 반경을 따른다.
- 137개 공격에 연출 항목 548개가 저장돼 있다. 이 중 검을 따라가는 리본은 공격 119개에 걸쳐 총 125구간이다. 한 공격에 검선이 여러 번 나오는 경우가 있다. 이 수치는 한 프레임에 동시에 보이는 효과 수와 구별한다.

### 검을 휘둘렀을 때와 검으로 공격했을 때

1. [이동표](SpellbladeMobility.csv)의 타격 방식과 연출로 검선 사용 여부를 결정한다. 단순 이동, 방어, 버프, 신체·칼자루 접점은 제외한다. 손목 속도나 입력 키로 검기를 켜지 않는다. 같은 원본 동작을 쓰더라도 다음 공격은 해당 몽타주와 프로필로 다시 판단한다.
2. 소켓을 따라가는 근접 공격은 타격 궤적과 해당 공격의 방출 시각을 [검선 접점 검사](../../../Scripts/Authoring/CombatBladeContact.py)에서 맞춘다. 이동 거리를 따라 판정하는 기술은 실제 이동 경로와 몽타주에 지정한 접촉면을 사용한다. 확대된 검기나 추가 파편의 크기로 서버의 피해 범위를 정하지 않는다.
3. 공간 연계 중 검을 쓰는 62개 기술은 [제작 단계](../../../Scripts/Authoring/BladeMotionWindow.py)에서 최종 자세와 장착된 검끝을 120Hz로 읽는다. 마지막 타격을 포함하고 검끝이 몸 앞에 연속으로 머무는 구간을 쓴다. 방출 전에는 시작하지 않는다. 베기는 타격 전 100ms·후 90ms, 찌르기는 전 120ms·후 50ms를 탐색 한도로 쓴다. 단위는 몽타주 시간이다. 재생률을 적용한 길이가 30Hz 한 프레임보다 짧거나 검끝이 타격 시점에 등 뒤라면 제작을 중단하고 자세를 확인한다.
4. 원본 근접 판정을 물려받은 이동 베기는 한 타로 끝나는 경우에 한해 [도착 시점](../../../Scripts/Authoring/BladeMotionWindow.py)을 따로 계산한다. 타격 구간의 시작부터 끝까지 78cm 넘게 이동한다면 남은 변위가 78cm 이내이고 재생률을 고려한 직전 30Hz 한 프레임의 변위가 90cm 이내인 첫 표본을 쓴다. 100cm를 넘는 급변 시 긴 선을 자르는 보호 장치에 닿지 않게 여유를 둔다. 검선이 타격보다 늦어지거나 마지막 한 프레임도 확보하지 못하면 제작을 중단한다. 여러 번 베는 기술은 각 타의 창을 보존한다.
5. [출처표](../../Animation/Authoring/Data/SpellbladeCombatKit/MotionProvenance.json)의 시퀀스 경로별 `bladeTrailSeconds`를 해당 몽타주의 `SkillAccent` 트랙에 저장한다. 실행 중에는 노티파이와 연출 프로필만 쓴다. 기존 검선은 동작 종료·전환 때 검에서 분리해 이미 찍힌 위치에서 사라진다. 회복 중 손이 움직여도 새 자국이 따라오지 않아야 한다.
6. [칼리스타 제작 순서](../../Animation/Authoring/Spellblade_Calista.md)에 따라 출처표를 갱신한다. UE 전체 에디터의 `-ExecutePythonScript`로 [SpellbladeEclipse.py](../../../Scripts/Authoring/SpellbladeEclipse.py)에 `-RefreshStrikeCues`를 넘기면 해당 리본, 근접 충격 형상과 채널만 갱신한다. 일부 검기 장식도 갱신하려면 `-RefreshAccents`를 쓴다. 근접 몽타주를 바꿨으면 [Build-SpellbladeArts.py](../../../Scripts/Authoring/Build-SpellbladeArts.py)에 `-RefreshTrajectories -FitBladeContacts`를 함께 넘겨 오래된 궤적 지문과 접점 표식을 갱신한다. 새 프로세스에서 `-KitCheck`로 구간·접점·형상·LOD·예산을 확인한다. [방향성 연출 검사](../../../Scripts/Validation/Verify-DirectedSkillEffectsPIE.py)와 실제 입력에서 발차기 단독, 어깨 타격, 방어, 칼자루, 다음 검격을 비교한다.

[연계 검사](../../../Scripts/Validation/Verify-SpellbladeBranchesPIE.py)의 `-Cardinal -CardinalTrail -UseFixedTimeStep -benchmark -FPS=60`은 [검선 관찰](../../../Scripts/Validation/SpellbladeTrail.py)을 사용한다. 30Hz에서도 반복한다. 실제 장착 프로필에서 리본을 실행하는 큐만 골라 캐릭터에 붙은 나이아가라를 센다. 예를 들어 `Release`는 기술에 따라 검선을 그리거나 바닥에 입자를 뿌린다. 직전 공격에서 이미 분리된 효과가 사라지는 동안 다음 공격의 검이 다시 빛나는지 확인한다. 노티파이와 관찰 시점 차이는 재생률을 반영한 한 프레임과 2ms까지 허용한다.

## 직업·전직 추가

1. 플레이어 세트를 `/Game/DataAssetSets/Presentation/` 아래에 두고 프로필에서 원격 예산을 기본으로 사용한다. 경고나 정확한 타이밍이 필요한 신호와 장식용 시스템을 별도로 제작한다.
2. [메시 제작 함수](../../../Scripts/Authoring/CombatEffectLOD.py)는 원본을 보존하고 화면 크기 기준으로 두 단계를 추가한다. 새 검기는 [기존 검기 제작 경로](../../../Scripts/Authoring/ForwardSlashAssets.py)를 사용한다. 대검은 [구간별 제작 함수](../../../Scripts/Authoring/GreatswordBursts.py)에서 파편·볼륨 수와 곡선 샘플을 줄인다. 새 형태는 고유한 UV 시간 코드, 중심선과 양 끝을 유지한 두 단계의 정점과 인덱스를 `bake`에 전달한다. 300삼각형 미만의 소형 메시는 그대로 둔다. 커스텀 LOD를 새로 가져올 때는 전체 에디터의 `-ExecutePythonScript`로 실행한다.
3. 세트 저장 후 [공통 검사](../../../Scripts/Authoring/CombatEffectPolicy.py)를 UE Python으로 실행한다. 기본은 읽기 전용이다. `"-EnablePlugins=CascadeToNiagaraConverter,NiagaraToolsets" -ApplyCombatFX`를 붙이면 프로젝트 소유의 적합한 보조 시스템 중 기존 타입이 없는 것에만 공통 타입을 연결한다. 타사 원본이나 기존 전용 타입은 교체하지 않는다. 등록된 다른 세트에서 주 효과나 반복·지면·소리·예산 예외로 공유되는 시스템은 제외한다. 직접 스폰하는 별도 호출자는 공유 전에 확인한다.
4. 별도 프로세스에서 저장 여부를 다시 검사한다. 현재 대검과 스펠블레이드의 `-KitCheck`에도 검사가 포함되어 있다. 새 제작 스크립트에서는 검증 시 `CombatEffectPolicy.run()`을 호출한다. 기존 보조 시스템을 새로 중요 신호와 공유했거나 큰 메시의 단계가 빠졌으면 제작 단계에서 해결한다.

## 검증 범위

2026-12-20 칼리스타 전환 후 저장본에서 세 세트의 공격 등록 241건을 검사했다. 대검 104건과 스펠블레이드 137건이다. 고유 월드 메시 212개 중 300삼각형 이상인 194개에 3단계 LOD를 확인한다. 이 기준보다 작은 근접 충격 4개도 별도로 각 254·94·28삼각형의 3단계와 단일 섹션을 검사한다. 나이아가라 시스템은 보호 대상 17개와 공통 타입을 사용하는 보조 23개를 확인했다. 재검사에서 변경이 필요한 에셋은 없었다. 이 검사는 연결과 콘텐츠 규칙을 확인하며 200인 동시 표시 성능은 별도 측정한다. 목록 개수는 다음 전직이 추가돼도 검증 조건으로 고정하지 않는다.

- 2026-12-20에 UE 5.9 Development Editor에서 전투·연출·스타일·군중 기본값 등 관련 자동 검사 42건을 통과했다. 이펙트 이동 후에는 스킬 구조와 원격 효과 풀 수명까지 포함해 51건을 다시 통과했다. `GameplayWarningLifetime`과 `PresentationRecovery`는 렌더링이 필요하므로 백그라운드 검증에도 `-RenderOffscreen`을 쓴다. `-nullrhi`에서는 두 검사가 제외된다.
- 오프라인 테스트는 `test_combat_effect_lod.py`, `test_greatsword_arts.py`, `test_spellblade_routes.py`, `test_crowd_optimization_defaults.py`를 사용한다. UE의 `ProjectJ.Integrated.GameplayWarningLifetime`은 예산 소진과 경고 수명을 함께 검증한다.
- [지반 뒤집기](GreatswordArts.md#64번-지반-뒤집기)의 자동 전환과 강제 단계를 비교한다. 시야각, 해상도, 화면 크기 배율, 월드 위치 오프셋에 따라 전환 거리가 달라진다.
- 삼각형 감소는 프레임 개선 수치가 아니다. 다인 성능 비교는 [기존 대규모 전투 측정 기준](../../Performance/Reports/ProjectJ_Optimization_2026-12-17.md)을 따른다. 실제 연결 수와 표시 수, 전송 한도와 품질을 고정하고 원격 재생 거절 수, 긴 프레임, CPU·GPU와 교전 지연을 함께 본다.
