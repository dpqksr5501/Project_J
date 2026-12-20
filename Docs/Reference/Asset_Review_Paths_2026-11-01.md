# 에셋 권리 검토 경로와 공개 이력

[에셋 현황과 판단 근거](../../THIRD_PARTY_ASSETS.md) · [문서 목차](../README.md)

## A01 · 현재 스펠블레이드

2026-12-20 교체본은 `Content/Characters/Spellblade`와 `Content/IdaFaber`의 몸체·재질, `Content/Anim_Assets/Spellblade`의 직업 동작, `Content/Weapons/Spellblade`의 독립 무기로 구성한다. [출처 목록](../Animation/Authoring/Data/SpellbladeCombatKit/MotionProvenance.json)과 [무기 제작 원본](../../SourceArt/Weapons/Calista/README.md)을 확인한다. 편집 가능한 구매본은 공개 사본에 없을 수 있다.

## 2026-11-01 당시 조사

이하 목록은 당시 원격 관측과 다른 콘텐츠의 표본이다. 원격 상태를 재확인할 때는 파일 경로와 객체 ID를 함께 비교한다. 이전 스펠블레이드 전용 파일의 전체 개별 목록은 교체 전 이 문서의 Git 이력에 보존되어 있다.

### 교체 전 GreatSword 경로와 공개 이력

아래는 로컬 `origin/main`과 인덱스에서 확인한 구 이름 경로 표본이다. 로컬 현재 파일이 없더라도 Git 이력의 검토 대상이므로 링크가 아닌 경로 문자열로 남긴다. 이 목록은 과거 파일 전수가 아니다.

| 정확한 이전 경로 | 현재 작업 트리 존재 | 근거 |
| --- | --- | --- |
| `Content/Characters/GreatSword/GreatSword_Woman.uasset` | 있음 | 로컬 인덱스 등록; origin/main 경로 검토 대상 |
| `Content/Characters/GreatSword/Clothes/cloak.uasset` | 있음 | 로컬 인덱스 등록; origin/main 경로 검토 대상 |
| `Content/Characters/GreatSword/Ch_Texture/pdw_00_nude_0001.uasset` | 없음 | 로컬 인덱스 등록; origin/main 경로 검토 대상 |
| `Content/GreatSword/Meshes/SK_GreatSword_Complete.uasset` | 없음 | 로컬 인덱스 등록; origin/main 경로 검토 대상 |
| `SourceArt/Characters/GreatSword/UE5/GreatSword_UE5_Rig.blend` | 없음 | 로컬 인덱스 등록; origin/main 경로 검토 대상 |
| `SourceArt/Characters/GreatSword/UE5/Comparison/UE5_GreatSword_Comparison.blend` | 없음 | 로컬 인덱스 등록; origin/main 경로 검토 대상 |
| `SourceArt/Characters/GreatSword/UE5/FBX/SK_GreatSword_Complete.fbx` | 없음 | 로컬 인덱스 등록; origin/main 경로 검토 대상 |
| `SourceArt/Characters/GreatSword/UE5/FBX/SK_GreatSword_weapon_longblade.fbx` | 없음 | 로컬 인덱스 등록; origin/main 경로 검토 대상 |

## 다른 콘텐츠: 정확한 표본과 검토 범위

다음은 범위별 현존 파일의 **대표 경로**이며 전체 파일 목록이나 동일 출처 판정이 아니다. 폴더 전체와 의존 자원을 함께 검토해야 한다. 원 제작자·출처·조건은 에셋 현황의 A02–A09 및 환경 표를 따른다.

| 범위 | 정확한 현존 표본 |
| --- | --- |
| A02 · Wyvern | [Content/Mount_Assets/Wyvern/FBX_Files/SK_Wyvern_Anim.uasset](../../Content/Mount_Assets/Wyvern/FBX_Files/SK_Wyvern_Anim.uasset) |
| A02 · Wyvern skeleton | [Content/Mount_Assets/Wyvern/FBX_Files/SK_Wyvern_Skeleton.uasset](../../Content/Mount_Assets/Wyvern/FBX_Files/SK_Wyvern_Skeleton.uasset) |
| A02 · Wyvern animation | [Content/Mount_Assets/Wyvern/Animation_Wyvern/Wyvern_Idle.uasset](../../Content/Mount_Assets/Wyvern/Animation_Wyvern/Wyvern_Idle.uasset) |
| A02 · Wyvern texture | [Content/Mount_Assets/Wyvern/Textures/T_Wyvern_Normal.uasset](../../Content/Mount_Assets/Wyvern/Textures/T_Wyvern_Normal.uasset) |
| A03 · Manny | [Content/Characters/Mannequins/Meshes/SKM_Manny_Simple.uasset](../../Content/Characters/Mannequins/Meshes/SKM_Manny_Simple.uasset) |
| A03 · UEFN 변환 | [Content/Animation_Logic/RTG_Player_UEFN_to_Manny.uasset](../../Content/Animation_Logic/RTG_Player_UEFN_to_Manny.uasset) |
| A04 · 원본 ZIP | [Archives/AnimationSources/UEFN_2026-10-21/Originals.zip](../../Archives/AnimationSources/UEFN_2026-10-21/Originals.zip) |
| A04 · Neutral ZIP | [Archives/AnimationSources/Neutral_2026-10-22/Originals.zip](../../Archives/AnimationSources/Neutral_2026-10-22/Originals.zip) |
| A06 · 전투 모션 | [Content/Anim_Assets/Great_Sword/Animations/Sword/Sword_Walk_Seq_Start.uasset](../../Content/Anim_Assets/Great_Sword/Animations/Sword/Sword_Walk_Seq_Start.uasset) |
| A07 · Basic 원본 | [SourceArt/Weapons/Greatsword/Basic/SM_GothicGreatsword_MMO.fbx](../../SourceArt/Weapons/Greatsword/Basic/SM_GothicGreatsword_MMO.fbx) |
| A07 · Basic texture | [SourceArt/Weapons/Greatsword/Basic/Textures/T_GothicGreatsword_MMO_BaseColor.png](../../SourceArt/Weapons/Greatsword/Basic/Textures/T_GothicGreatsword_MMO_BaseColor.png) |
| A07 · Basic runtime | [Content/Weapons/Greatsword/Basic/SM_Greatsword_Basic.uasset](../../Content/Weapons/Greatsword/Basic/SM_Greatsword_Basic.uasset) |
| A08 · SlashTrail | [Content/SlashTrail_SoftTofu/Resource/Texture/T_slash_Ribbon.uasset](../../Content/SlashTrail_SoftTofu/Resource/Texture/T_slash_Ribbon.uasset) |
| A09 · 영상 썸네일 | [Docs/Media/ProjectJ_Video_Thumbnail.jpg](../../Docs/Media/ProjectJ_Video_Thumbnail.jpg) |
| 외부 엔진 코드 · Mover | [Plugins/Mover/Source/Mover/Public/MoverComponent.h](../../Plugins/Mover/Source/Mover/Public/MoverComponent.h) |
| 외부 엔진 코드 · NP | [Plugins/NetworkPrediction/Source/NetworkPrediction/Public/NetworkPredictionWorldManager.h](../../Plugins/NetworkPrediction/Source/NetworkPrediction/Public/NetworkPredictionWorldManager.h) |
| Content/Characters/Mannequins/Animations/ | [Content/Characters/Mannequins/Animations/Locomotion/AimOffset/BS_Neutral_AO_Stand_NoSmoothing.uasset](../../Content/Characters/Mannequins/Animations/Locomotion/AimOffset/BS_Neutral_AO_Stand_NoSmoothing.uasset) |
| Content/Audio/Foley/SoundWaves/ | [Content/Audio/Foley/SoundWaves/Body/Foley_bs_1p_body_concrete_tumble_01.uasset](../../Content/Audio/Foley/SoundWaves/Body/Foley_bs_1p_body_concrete_tumble_01.uasset) |
| Content/GASP58Native/Audio/ | [Content/GASP58Native/Audio/DefaultAttenuation.uasset](../../Content/GASP58Native/Audio/DefaultAttenuation.uasset) |
| Content/Anim_Assets/Riding/ | [Content/Anim_Assets/Riding/ANIM_Rider_Idle.uasset](../../Content/Anim_Assets/Riding/ANIM_Rider_Idle.uasset) |

## 환경 팩: 2026-11-01 정리 전 파일 수와 표본

이 표는 2026-11-01 당시 디스크의 `rg --files` 집계와 원래 경로다. 프로젝트에서 사용하는 에셋은 이후 `Content/Map_Resource/main_1` 구조로 통합됐다. 현재 경로와 검증 결과는 [Map_Resource 정리 기록](../Maintenance/Map_Resource_Cleanup_2026-11-22.md)에서 확인한다. 당시 파일 수에는 숨김·ignore 파일이 빠질 수 있으며, 라이선스와 LFS 수신 여부는 각 자료에서 별도로 확인한다.

| 당시 디렉터리 | 당시 파일 수 | 당시 표본 경로 |
| --- | ---: | --- |
| `Content/Map_Resource/AncientTempleRuins/` | 507 | `Content/Map_Resource/AncientTempleRuins/Blueprints/Gameplay/BP_Door_Double_01.uasset` |
| `Content/Map_Resource/Brushify/` | 437 | `Content/Map_Resource/Brushify/AlphaBrushes/T_Brushify_DesertCliffs_A.uasset` |
| `Content/Map_Resource/Effects/` | 1 | `Content/Map_Resource/Effects/VolumeFog/Materials/T_Swirly_Noise_D1.uasset` |
| `Content/Map_Resource/ElderboomVillage/` | 411 | `Content/Map_Resource/ElderboomVillage/Meshes/SM_02_04.uasset` |
| `Content/Map_Resource/Iceland_Environment/` | 78 | `Content/Map_Resource/Iceland_Environment/Materials/LandscapeGrass/LG_A.uasset` |
| `Content/Map_Resource/LevelPrototyping/` | 27 | `Content/Map_Resource/LevelPrototyping/Interactable/Door/Meshes/SM_Door.uasset` |
| `Content/Map_Resource/MWLandscapeAutoMaterial/` | 88 | `Content/Map_Resource/MWLandscapeAutoMaterial/Meshes/Background/SM_MWAM_Clouds.uasset` |
| `Content/Map_Resource/MainWorld/` | 41 | `Content/Map_Resource/MainWorld/Generated/Review/T_LakeShoreDelta.uasset` |
| `Content/Map_Resource/Materials/` | 37 | `Content/Map_Resource/Materials/Functions/MF_Alebdo.uasset` |
| `Content/Map_Resource/MedCastle/` | 1311 | `Content/Map_Resource/MedCastle/Blueprints/BP_SplineLayoutWithDeform.uasset` |
| `Content/Map_Resource/MedievalVillage/` | 951 | `Content/Map_Resource/MedievalVillage/Meshes/Background/SM_Background_village_001.uasset` |
| `Content/Map_Resource/Megascans/` | 1137 | `Content/Map_Resource/Megascans/3D_Assets/Axe/MI_Axe.uasset` |
| `Content/Map_Resource/Meshes/` | 574 | `Content/Map_Resource/Meshes/Arrow/SM_Arrow.uasset` |
| `Content/Map_Resource/Nanite_Env_Bundle_1/` | 286 | `Content/Map_Resource/Nanite_Env_Bundle_1/StunningNaturalPlace/Materials/Landscape/LayerInfo/Layer_1_LayerInfo.uasset` |
| `Content/Map_Resource/PhysMat/` | 5 | `Content/Map_Resource/PhysMat/PM_Cobblestone.uasset` |
| `Content/Map_Resource/ProceduralNaturePack/` | 220 | `Content/Map_Resource/ProceduralNaturePack/EPIC_StarterContent/Blueprints/Assets/FogBrightnessLUT.uasset` |
| `Content/Map_Resource/SkyTown/` | 1188 | `Content/Map_Resource/SkyTown/Meshes/SM_AutumnTree01.uasset` |
| `Content/Map_Resource/ThirdParty/` | 151 | `Content/Map_Resource/ThirdParty/PN_interactiveSpruceForest/Materials/MasterMaterials/MA_Imposter.uasset` |
| `Content/Map_Resource/ThirdPerson/` | 1 | `Content/Map_Resource/ThirdPerson/MI_ThirdPersonColWay.uasset` |
| `Content/Map_Resource/UnrealNormandy/` | 468 | `Content/Map_Resource/UnrealNormandy/Blueprints/BP_Cloud_Master.uasset` |
| `Content/Map_Resource/Variants/` | 555 | `Content/Map_Resource/Variants/Assets/LevelPrototyping/Interactable/Door/Meshes/SM_Door.uasset` |
| `Content/Map_Resource/VillageScan/` | 175 | `Content/Map_Resource/VillageScan/Blueprints/CommentaryBox/Meshes/SM_TextBox_Border_Background.uasset` |

## 원격 공개 관측과 로컬 Git blob 표본

GitHub 연결 도구는 2026-11-01 public `main`의 GreatSword 캐릭터·SourceArt, Wyvern, 환경 디렉터리, 모션 ZIP 경로와 Mover 소스 본문을 조회했다. LFS 실물의 익명 다운로드는 실행하지 않았다. 아래 Git blob 값은 fetch하지 않은 로컬 `origin/main`(`7800a0892e8b8ba62b2f966c358238c0c99c0c9a`)에서 읽었다.

| 정확한 경로 | Git blob 형태 | 포인터가 기록한 원본 크기 |
| --- | --- | ---: |
| `Content/Characters/GreatSword/GreatSword_Woman.uasset` | LFS 포인터 | 10900677 |
| `SourceArt/Characters/GreatSword/UE5/GreatSword_UE5_Rig.blend` | LFS 포인터 | 22258692 |
| `Archives/AnimationSources/UEFN_2026-10-21/Originals.zip` | LFS 포인터 | 393590513 |
| `Content/Mount_Assets/Wyvern/ABP_Wyvern.uasset` | 일반 Git blob (465,415 bytes) | — |

`.gitattributes`가 LFS를 지정해도 기존 blob이 모두 변환된 것은 아니다. 일반 blob 공개와 LFS 포인터/실물 공개 모두 같은 권리 검토가 필요하다. 현재본 교체·이름 변경이 과거 Git/LFS 데이터의 처리를 대신하지 않는다.
