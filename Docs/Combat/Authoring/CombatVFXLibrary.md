# 전투 VFX 재료 찾기와 유지보수

콘텐츠 브라우저의 **컬렉션**에서 `PJ_VFX_`를 검색한다. 먼저 직업이나 효과를 고르고, 그 안에서 이름을 검색한다. 같은 이름이 양쪽 검기 팩에 있으므로 거래처·팩·전체 패키지 경로를 기록한다. 기존 `VFX_Fab_Combat`은 별도 공유 컬렉션이다. [제작 가이드](CombatVFXTemplate.md) · [조합과 운동](CombatVFXComposition.md)

## 기본 템플릿에서 실제로 꺼낸 재료

[정확한 패키지 경로와 순서](../../../Scripts/Validation/CombatVFXPreview/Materials.json)로 확인한다. 첫 번째 검격 텍스처는 붓결 마스크, 두 번째 추상 노이즈는 결의 끊김과 농도, 세 번째 폭발 팩의 연무는 불규칙한 밀도, 네 번째 피격광은 국소 발광 마스크로 쓴다. 완제품의 스케일을 바꾸지 않고, 새로 만든 공간과 시간에 재료를 샘플링했다. [재질 입력과 실행](../../../Scripts/Validation/CombatVFXPreview/README.md)을 참조한다.

다른 기술을 만들 때는 각 재료의 원본 경로·사용 채널·색 공간·반복 방향·압축과 밉·변형본 위치를 기록한다. 마법사는 같은 노이즈를 결정의 균열에, 궁수는 공기의 분리에 시험할 수 있다. 역할이 바뀌면 먼저 마스크만 흑백으로 확인한다. 시연용 경로가 유효해도 실제 패키징·권한과 의존성은 별도로 확인한다.

## 무엇을 어디서 찾는가

2026-12-24의 로컬 작업본 기준이다. 원본 패키지 경로를 유지하고 컬렉션에서 실제 사용 목적별로 묶었다.

| 로컬 컬렉션 | 시스템 수 | 설치한 전체 패키지 | 패키지 루트 |
|---|---:|---:|---|
| `PJ_VFX_Slash_1` | 280 | 1,272 | `/Game/Sword_Slashes` |
| `PJ_VFX_Slash_2` | 280 | 1,337 | `/Game/Sword_Slashes_Vol_2` |
| `PJ_VFX_Aura` | 10 | 67 | `/Game/MegaMagicVFXBundle/VFX` |
| `PJ_VFX_Shockwaves` | 84 | 120 | `/Game/Vefects/Easy_Shockwaves_VFX` |
| `PJ_VFX_ProjectJ` | 51 | 383 | `/Game/Effects/ProjectJ/Combat`의 기존 제작물 전체 |

위 네 팩의 시스템은 각 팩 컬렉션에서, 재료는 같은 접두어의 `Textures` 332개, `Meshes` 43개, `Materials` 26개, `Instances` 1,554개, `Curves` 167개에서 찾는다. `Review` 20개는 외부 참조를 확인할 재질 인스턴스다. 로컬 전체 목록은 프로젝트 기준 `Saved/AssetIntake/VFXPacks/Catalog.csv`다. 팩, UE 클래스, 전체 오브젝트 경로, 누락된 /Game 하드·소프트 참조 열을 필터링할 수 있다.

### 작업별로 먼저 볼 재료

| 만들 장면 | 출발점 | 무엇을 뽑아 어떻게 바꿀까 |
|---|---|---|
| 대검 QA의 속결과 소멸 | Vol. 1 `/Game/Sword_Slashes/Textures/Sword_Slashes/T_Sword_Slash_01` · Vol. 2 `/Game/Sword_Slashes_Vol_2/Textures/Noises/Abstract_Noises/Abstract_Noise_001-256x256` | 실제 사용한 두 텍스처다. 마스크는 결의 분포, 크기가 다른 노이즈는 침식과 농도를 맡았다. 직업마다 단면과 힘의 진행을 새로 잡는다. [재질과 생성식](GreatswordQA02/Source.md) |
| 전방 파동·원거리 사격 | Vol. 2 `SM_Sword_Slash_Wave_Head`, `SM_Sword_Slash_Wave_Trail_2`, 두 팩의 `MM_Spark` | 앞점과 후류를 따로 본다. 탄 속도에 맞춰 압축 방향과 수명을 바꾸고 피격 전용 입자를 분리한다. |
| 수막·보호·빙결 | Aura `N_Tsunami`, `N_MagicalBarrier`, `N_EnergyShield`, `T_Caustics` | 얇은 경계와 내부 투명도를 따로 시험한다. 보호 대상에 붙는 층과 방어 성공 위치에서 한 번만 번지는 층을 나눈다. |
| 낙하·화염·공간 마법 | Aura `N_Meteor`, `N_RingOfFlames`, `N_GalacticField`, `T_Fire_SubUV`, `T_SmokeSubUV` | 생성 위치·플립북 진행·연기 수명을 따로 뽑아 쓴다. `MagicalExplosionsVFX/Essentials`도 이 팩에 포함된 공용 재료다. |
| 충격파·굴절 | Shockwaves `VFX_Shockwave_Distortion_01_1s`, `SM_VFX_In_Out_Cyl_01`, `T_VFX_Easy_Shockwaves_Radial_Glow_01` | 수평 확산과 세워진 압력면을 구별한다. 링 전체를 발광시키기 전에 마스크, 왜곡 세기, 진행 속도를 따로 확인한다. |
| 기존 직업과 연결 | `Shared/Surface`, `Shared/Impacts`, `Shared/Trails`, `Spellblade/Eclipse/NS_SeamBreak` | 기존 표면·피격·이동 경로에서 재사용 가능한 부분과 새 직업의 고유한 정점을 결정한다. |

후속 [두께·분해 방식 비교](GreatswordQA02/QualityQA04.md)에서 아우라 팩의 `T_TiledSmoke`와 검기 1권의 `T_Glow_Impact_1`도 사용했다. 그 밖의 외부 재료 조합은 제작 제안이다. 시스템에서 방출기 하나씩 분리 재생해 발생 위치, 속도, 크기·색 곡선과 렌더러를 기록한다. 메시 UV와 재질 인스턴스의 부모, 패킹된 텍스처 채널과 색 공간을 확인한 뒤 필요한 기능만 파생본에 옮긴다.

## 채택과 갱신

1. 기존 직업 결과물은 `/Game/Effects/ProjectJ/Combat/<직업>`, 실제로 공유되는 재료는 같은 루트의 `Shared`에서 찾는다. 프로필과 큐는 기존 소유 경로에 둔다. 원본의 이름·경로는 팩 간 연결을 위해 유지한다. [제작 경로와 검사](CombatEffectScalability.md)
2. 원본 시스템에서 필요한 부분을 고르고 참조 뷰어로 부모 재질, 텍스처, 메시와 연쇄 의존성을 본다. 외부 프로젝트에서 가져올 때는 이주 목록에서 필요한 경로를 대조한다. 같은 이름이 이미 있으면 전체 경로와 내용을 먼저 비교한다. [Epic의 에셋 이주](https://dev.epicgames.com/documentation/unreal-engine/migrating-assets-in-unreal-engine?application_version=5.9) · [참조 뷰어](https://dev.epicgames.com/documentation/en-us/unreal-engine/reference-viewer-in-unreal-engine)
3. 로컬 원본 팩은 Git에서 제외된다. 공유되는 제작물은 새 체크아웃에도 필요한 입력이 존재하는지 확인한다. 적용하려는 재료의 출처와 공유 범위, 준비 방법, 실제 참조 경로를 남긴다. [외부 에셋 기록](../../../THIRD_PARTY_ASSETS.md)
4. 재료를 채택하면 아래 한 줄을 기술의 제작 기록에 추가한다. 같은 입력을 다른 직업에서 사용하면 원본 한 건에 사용처를 연결한다.

~~~text
팩·버전 / 전체 경로 / 사용한 채널·모듈 / 바꾼 값과 이유 / 파생본·직업·스킬 / 로드·화면·비용 검수 / 보류 사유
~~~

### 새 PC와 재색인

[시연](../../../Scripts/Validation/CombatVFXPreview/README.md)에는 검기 두 팩과 Magic Aura의 [텍스처 네 개](../../../Scripts/Validation/CombatVFXPreview/Materials.json)를 사용한다. 폴더 이름을 보존하고 프로젝트 루트에서 `.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -CheckOnly`로 확인한다. 네 번째 팩인 Shockwaves는 전체 라이브러리를 다시 색인할 때 준비한다. 문서의 비교 사진만 볼 때는 어떤 팩도 필요 없다.

다운로드한 280 Sword Slashes 두 권의 각 `Content`에서 `Sword_Slashes`와 `Sword_Slashes_Vol_2`를 가져온다. 각 `Map`, `Splash`와 Vol. 1의 옛 리다이렉터 `Effects/Sword_Slash_01/Sword_Slash_01_01/NS_Sword_Slash_01.uasset`은 제외했다. Magic Aura의 중복된 폴더 이름 중 **안쪽** `MegaMagicVFXBundle/VFX`를 사용한다. Vefects에서는 `Easy_Shockwaves_VFX/Shared`와 `VFX`를 사용한다. 네 경로 모두 표의 패키지 루트에서 `/Game`이 프로젝트의 `Content`에 해당한다. 다운로드한 원본 압축본은 그대로 보관한다.

네 팩이 준비된 상태에서 에디터를 닫고 프로젝트 루트의 PowerShell에서 아래 명령을 실행한다. 스크립트가 `Saved/Collections/PJ_VFX_*`와 CSV를 재생성한다. 직접 선별한 목록은 다른 이름의 컬렉션에 둔다. 다음 에디터 실행에서 로컬 컬렉션을 볼 수 있다. [색인 스크립트](../../../Scripts/Authoring/Index-CombatVFX.py)

~~~powershell
$projectFile = (Resolve-Path Project_J.uproject).Path
$indexScript = (Resolve-Path Scripts/Authoring/Index-CombatVFX.py).Path
& 'C:/Program Files/Epic Games/UE_5.9/Engine/Binaries/Win64/UnrealEditor-Cmd.exe' $projectFile -run=pythonscript "-script=$indexScript" -nullrhi -unattended -NoSound -NoP4
~~~

**정리 및 확인 범위.** 2,981개 패키지 중 데모 맵 8개를 포함한 전시용 구성 94개, 독립 오디오 90개와 리다이렉터 1개는 프로젝트·이펙트에서 들어오는 참조를 점검한 뒤 제외했다. 남은 2,796개를 원본 해시와 비교했다. UE 5.9에서 정리 전후 모두 나이아가라 시스템 654개가 로드됐다. 색인을 재실행해 컬렉션의 내용과 수정 시각이 유지되는 것도 확인했다.

검기 Vol. 2의 `MI_Sword_Slash_XX_14_3` 20개는 `/Game/ParagonTerra/Characters/Heroes/Terra/Textures/T_Swirly_Noise`에 대한 소프트 참조가 남아 있다. 재질 자체는 로드됐다. 채택 시 부모 재질의 해당 텍스처 매개변수와 실제 화면을 먼저 비교한다. 레지스트리 기준 누락된 /Game 하드 참조는 0건이다. 이 검사는 NullRHI 로드까지이며 렌더링, 개별 시스템 재생과 Cook은 별도 검수 대상이다.
