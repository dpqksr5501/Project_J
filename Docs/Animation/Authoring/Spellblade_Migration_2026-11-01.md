# Spellblade 이름·무기 이주

## 5.9 공중 공격과 본 이름 점검

구형 `Spellblade_Woman`과 `RTG_Spellblade_LegacyToManny`·`RTG_Spellblade_LegacyToCharacter`는 Bip01 원본 FBX를 재현하고 변환하는 제작 경로다. `RTG_Spellblade_Manny`는 반대 방향의 기존 호환 구성이며, `DA_RetargetFamily_Mannequin_Bip01`과 구형 ABP가 참조한다. 기본 플레이어의 화면에서는 `SK_Spellblade_Leader`의 UE5 골격을 관측했다.

UE 5.9에서 [보조 본 85개](Data/SpellbladeMigration_20261101/ProposedAuxiliaryBoneNames.csv)를 실제 에셋에 이관했다. 변형 본은 `deform_index_01_r`, 무기 구동 본은 `weapon_motion_r`처럼 역할을 이름에 쓴다. `index_01_r`, `hand_r`, `pelvis`를 포함한 UE5 표준 본 이름을 보존했다. 공동 골격·독립 무기 골격·모듈 메시·IK Rig·Control Rig·소켓·의상·물리·전투 데이터에 같은 매핑을 반영했다. Control Rig의 본 참조 핀 44개를 갱신하고 다시 컴파일했다. 리타기터의 대상 쪽은 갱신된 IK Rig를 사용하며 구형 FBX 원본을 읽는 리그는 기존 이름을 계속 사용한다.

이관 에셋을 새 에디터에서 로드해 메시 29개의 본 인덱스·부모 관계·로컬 기준 자세·LOD 수·LOD0 본별 스킨 가중치 집계가 이관 전과 일치하는 것을 확인했다. Blender 제작 원본과 캐릭터 FBX 19개, 독립 무기 FBX 4개도 새 이름으로 만들었다. FBX의 형상·본 변환·스킨 가중치·연결은 기존 데이터와 같았고, 재계산된 탄젠트 성분 차이의 최댓값은 0.00000024였다. 소스 맵과 기존 에셋 경로는 유지한다.

공유 골격 변경 후 UE가 다시 바인딩한 시퀀스 21개는 RAW 모션 지문을 대조한 뒤 저장했다. 장착 중인 Longblade 공격 26개의 기존 판정 창 28개를 재베이크했다. 기존 833개 판정 키의 시간은 일치했고 좌표 차이는 최대 0.000153cm였다. 저장본을 새 에디터에서 다시 검증해 공격 26개 모두 오류·경고 없이 통과했다. UE 5.9의 리타깃·이동·무기 수명·스킬 판정 자동화 65개도 통과했다.

최종 D3D12 PIE에서 무기 장착 후 AirLight 두 번과 AirHeavy 한 번을 확인했다. 129개 샘플에서 오른손과 검 그립 위치 차이는 최대 0.000004cm였다. 저장된 AirLight의 0.067초 RAW 손목 굽힘은 61.92°였다. 구형 AirLight FBX로 Manny와 Spellblade 대상에 각각 170프레임을 다시 변환해 포즈를 평가했다. Unreal MCP 조회에서 망토·머리·치마의 물리 바디 20개와 제약 10개의 본 이름이 새 대표 메시에서 해석됐다.

무기 부착 후속 점검에서 `DA_Spellblade_Presentation`의 납도 본 이름을 `weapon_stow_r`로 바로잡았다. 초기 이관 때 남은 `Bip_Weapon_R_Attach_In` 참조 때문에 등에 붙이는 호출이 실패했다. D3D12 플레이에서 초기 납도 이동과 발도 후 재납도 이동을 모두 검증했고, 대표 메시의 납도 본과 무기 위치가 일치했다. 운영 프로필의 납도 기준 본을 대표 메시에서 찾을 수 있는지도 기존 자동화에 추가했다. 캐릭터의 수납 본이 부착 위치를 소유하고, 독립 무기 골격의 `weapon_motion_r`는 무기 메시 자체의 기준이다.

대표 메시와 모듈 메시 19개의 재임포트 위치를 저장소 `SourceArt/Characters/Spellblade/UE5/FBX`에 다시 연결했다. 새 에디터에서 각 원본 경로가 존재하고 기준 자세, 본 계층, LOD 및 LOD0 가중치 집계가 동일한지 검증했다. `BP_Spellblade_Weapon`은 `SourceArt/Weapons/Spellblade/FBX`의 독립 8본 검과 장식 파츠를 사용한다. Greatsword의 로컬 Gothic v74 GameReady는 본과 스킨이 없는 LOD0–3 정적 원본이다. 운영 Greatsword Basic은 저장소의 MMO 정적 메시 하나로 발도와 납도를 표현한다.

### Spellblade 납도 검 LOD

`SK_Spellblade_longblade_in`에 [기존 메시 LOD 제작 도구](Mesh_LOD_Authoring.md)의 Surface 정책으로 LOD1·2를 생성했다. 발도 검과 같은 화면 크기 기준 0.35/0.18과 히스테리시스를 사용한다. 납도 검의 삼각형은 LOD0/1/2에서 3,567/1,782/890개다. 생성 전후에 LOD0의 렌더 데이터, 기준 자세, 소켓, 스킨, 재질 및 재임포트 경로의 지문을 대조했다. 하위 LOD도 LOD0의 필수 본 배열을 사용한다. 등 부착은 캐릭터의 `weapon_stow_r`, 발도는 기존 `hand_r`과 PalmGrip 보정이 소유한다. 같은 액터와 메시 컴포넌트에서 외형만 전환한다. 장식 파츠는 기존 메시를 사용한다.

[렌더링 PIE 검사](../../../Scripts/Validation/Validate-SpellbladeBladeLOD.py)에서 검 중심까지 약 230–280cm, 610–650cm, 1,710–1,750cm 거리로 이동해 납도와 발도 각각 LOD0→1→2→0을 관측했다. 모든 표본에서 강제 LOD 값은 0이었다. 이동 중 발도·납도 4회에서 무기 액터와 검 컴포넌트가 그대로였고, 등 기준점 오차와 손바닥–검 그립 좌표 오차는 모두 0.001cm 이하였다. LOD 기준은 화면 크기이므로 실제 거리는 FOV와 화면 구성에 따라 달라진다. `PROJECT_J_BLADE_LOD_REPORT`에 Saved/Validation 보고서 경로를, `PROJECT_J_BLADE_LOD_LOG`에 `-ABSLOG`로 전달한 에디터 로그 경로를 지정해 재현할 수 있다. 검증에는 `ProjectJ.Combat.WeaponSkeletalVisualLifecycle`을 현재 빌드에 포함한 에디터가 필요하다. [Epic 스켈레탈 메시 LOD](https://dev.epicgames.com/documentation/unreal-engine/skeletal-mesh-lods-in-unreal-engine), [meshoptimizer 정점 속성 보존](https://github.com/zeux/meshoptimizer/blob/master/README.md#simplification), [Garland·Heckbert 원 논문](https://publications.ri.cmu.edu/surface-simplification-using-quadric-error-metrics)

후속 작업의 이전 프로필과 재임포트 메타데이터는 중앙 보관소의 `SpellbladeSheathedProfileBefore_20261129.zip`, `SpellbladeReimportPathsBefore_20261129.zip`에 있다. 전체 골격 이관도 함께 복원할 경우 이 두 후속 복구본을 먼저 적용한다.

복구본은 중앙 보관소 `05_AssetAndRecoveryBackups`의 `SpellbladeAuxiliaryBoneNamesBefore_20261129.zip`, `SpellbladeAuxiliaryBoneSourceBefore_20261129.zip`, `SpellbladeAuxiliaryBoneTrajectoriesBefore_20261129.zip`에 있다. ZIP 안 `Manifest.json`에 프로젝트 상대 경로와 이전 SHA-256이 있다. 전체 이관을 되돌릴 때는 현재 파일을 따로 보존한 후 판정·시퀀스 복구본을 먼저, 이름 이관 복구본을 두 번째로 원래 경로에 돌린다. Blender와 FBX 원본 복구본은 제작 경로에 돌린다. 겹치는 공격 패키지의 최종 복원 기준은 이름 이관 전 해시다.

구형 원본은 손가락 시작 마디는 제공하지만 독립 손허리뼈 8개를 제공하지 않는다. 두 제작 리타기터에서 손가락 마디 매핑은 보존하고, 대응하는 원본 채널이 없는 손허리뼈는 대상의 기준 자세에 맡긴다. 개별 손바닥 말림이 필요한 경우 UE5 대상 골격의 손허리뼈 트랙을 별도로 제작한다.

UE 5.9에서 대표 메시, 공유 스켈레톤의 이전 이름 두 개, 제작 리타기터 두 개의 옛 소프트 오브젝트 경로가 각각 현재 에셋으로 해석되는 것을 확인했다. Unreal MCP의 에셋 도구로 대표 메시 참조자와 AirLight 몽타주의 의존 관계도 확인했다.

Manny 공용 라이브러리의 기존 스켈레톤 정책 지문을 Preview 2의 정책으로 갱신했다. 시퀀스 575개에서 압축 포즈 총 2,875개를 대조했다. Relative IK의 Limb Twist를 AirLight와 AirHeavy 사본에서 시험했으며 두 클립의 손과 무기 정렬 개선을 확인하지 못해 운영 리타기터에는 연결하지 않았다.

Spellblade 직접 스킬 입력의 `T`와 `CapsLock+T`를 각각 저장된 제스처대로 구분한다. 이름만 남아 있고 엔진에 등록되지 않은 수정 키는 데이터 검증 오류로 표시하며, 스킬 입력 시 해당 바인딩을 선택하지 않는다.

AirLight의 오른손목 굽힘은 0.067초에 원본 43.95°에서 Manny 변환 69.57°로 커졌다. 원본에도 0.15초 부근에 빠른 회전이 있어 원본의 공격 타이밍을 유지하고, 과도하게 굽혀진 초반 오른팔 키 세 개에서 팔꿈치를 손 고정 조건으로 보정했다. 최고 차이 지점은 61.92°까지 줄었으며 루트 키, 프레임 수, 노티파이 계약은 보존했다. AirHeavy는 원본과 변환의 각도 차이가 더 작았고 기존 클립을 사용한다.

AirLight 원본을 다시 변환할 때는 초기 0.033–0.100초의 변환 결과를 확인하고, 어깨와 오른손 변환을 고정한 상태에서 팔꿈치가 손등 방향으로 과하게 접히는 구간을 보정한다. 저장본은 120Hz 구간 샘플에서 보정 전 대비 오른손 위치 차이 최대 0.42cm, 회전 차이 최대 0.68°였다. 게임 입력을 넣은 D3D12 PIE에서 AirLight 두 번과 AirHeavy 한 번이 발동했고, 모델의 `PalmGrip_R`과 `WeaponGrip_R_Aligned` 위치 차이는 최대 0.000004cm 이하였다. UE 5.9 자동화에서 리타깃, 모션 매칭 이동, 스킬 히트 윈도우, 검 궤적 및 손 접촉 테스트 63개가 통과했다.

2026-11-25 이름 정리에서 UE 마네킹 기본 대검의 전투 스타일·공격·콤보·커맨드·연출 및 대검 기반 Canonical 검증 에셋을 `Greatsword`로 정리했다. Spellblade 롱블레이드 에셋에는 `Spellblade_Longblade`를 쓰고 전투 경로는 `Longblade`로 옮겼다. 캐릭터 몸체용 `DirectBody`와 공용 기준 모션을 각각 보존했다. 제작 리타기터는 `Characters/Spellblade/Animation/Retarget`에 있다.

`SK_Spellblade_Leader`는 모듈 파츠에 애니메이션 포즈를 전달하는 대표 메시다. 2026-11-26에 공유 스켈레톤을 `SK_Spellblade_Character`로 정리했다. 이전 `SKEL_Spellblade_Character`와 `SK_Spellblade_Complete_Skeleton` 경로는 각각 최종 경로로 연결된다. 대표 메시의 재임포트 원본은 `SK_Spellblade_Complete.fbx`다.

옛 소프트 오브젝트 경로는 `DefaultEngine.ini`의 Core Redirects, 이름이 바뀐 Primary Asset ID는 `DefaultGame.ini`의 Asset Manager 리디렉트가 처리한다. UE 마네킹 기본 대검의 기존 `DA_CombatStyle_Spellblade` ID는 새 `DA_CombatStyle_Greatsword`로 연결된다. 직업 ID, 장비 ID와 Gameplay Tag는 보존한다. 이전 패키지와 SHA-256은 중앙 보관소의 `GreatswordNamingBefore_20261125.zip`, `SpellbladeCombatNamingBefore_20261125.zip`, `SpellbladeRigNamingBefore_20261125.zip` 내부 `Manifest.json`에 있다. 복원 시 해당 매핑의 새 패키지를 따로 보존한 뒤 이전 패키지와 참조자를 원래 경로에 풀고 같은 변경의 경로 및 리디렉트 설정도 되돌린다.

이름 이관 후 에디터 빌드와 직업·장비 복원 등 집중 테스트 4개가 통과했다. 스켈레톤 접두사 변경 후에는 이전 경로 두 개와 대표 메시·머리·기본 의상의 참조를 새 Unreal 프로세스에서 확인했다. 마지막 접두사 변경 전 스켈레톤과 참조 패키지는 `SpellbladeSkeletonPrefixNamingBefore_20261126.zip`에 보관했다. 렌더링 PIE와 Cook은 이번 검증 범위에 포함하지 않았다.

현재 캐릭터와 전용 제작 자원의 이름은 **Spellblade**로 통일한다. 기존 Basic 대검은 별도 장비로 보존한다. 파일 이름, 저장 데이터의 식별자, 게임플레이 태그는 서로 다른 계약이므로 일괄 문자열 치환 대상으로 취급하지 않는다.

## 이름과 보존 경계

| 대상 | 현재 이름·경로 | 보존하는 계약 |
| --- | --- | --- |
| 캐릭터 BP | `/Game/Character_BPs/Spellblade/BP_Spellblade` | 공통 Player Master 상속·Mover·GAS |
| 전용 몸체·Skeleton·ABP·Control/IK Rig·프로필 | `/Game/Characters/Spellblade/**` | UE5 코어 본, 추가 얼굴·머리·의상 본, 기존 후처리 역할 |
| 기존 몸체·의상 제작 자원 | `/Game/Characters/Spellblade/**` | 제작·실시간 리타깃 대체 경로 |
| 전투 애니메이션·전용 DA | Spellblade 폴더·에셋 이름 | 기존 공격 데이터·태그·노티파이의 역할 |
| native 호환 fixture | `AProject_JSpellbladeCharacter` | 이전 클래스는 CoreRedirect로 연결 |
| 캐릭터 제작 원본 | `SourceArt/Characters/Spellblade/UE5/Spellblade_UE5_Rig.blend` | `Armature` 318본, `CTRL_Spellblade` 제작 컨트롤 |
| 새 무기·장식 | `/Game/Weapons/Spellblade/**` | 원본 drawn/sheath 4종의 메시·스킨 |
| 새 장착 아이템 | `DA_Spellblade_Equip`, `Spellblade.Starter` | Spellblade 전용 스타일과 전투 레이어 |
| 기존 Basic 대검 | `/Game/Weapons/Greatsword/Basic/**`, 기존 무기 BP·장착 DA·프레젠테이션 | `Greatsword.Starter`와 기존 인벤토리 의미 |
| 저장된 직업 ID | `GreatSword`, `Spellblade` | 기존 `GreatSword` profile·진행도 의미를 유지하고 `Spellblade`는 별도 ID 사용 |
| 기존 전투 태그 | `Combo/Attack/Command/CombatStyle.Greatsword.*` 등 | 저장·명령·전투 의미의 안정 식별자 |

225개 에셋의 실제 package 대응은 [AssetMappings.csv](Data/SpellbladeMigration_20261101/AssetMappings.csv)에 있다. `AssetTools.rename_assets`를 사용하고 참조를 저장한다. UObject 파일을 파일 탐색기로 옮기거나 바이너리 문자열을 수정하지 않는다. PrimaryAsset ID에는 명시적인 이전→현재 리다이렉트를 둔다. 과거 성능 보고서·원자료의 이름과 해시는 당시 실행의 근거이므로 유지한다.

후속 분리에서 기존 대검의 애니메이션 패키지 60개는 CSV의 이주 전 `Great_Sword/Animations/Sword` 경로로 돌아갔다. 현재 작업 경로는 [스킬 인계 문서](Spellblade_Skill_Handoff.md#원본과-프로젝트-경로)를 따른다.

2026-11-09에 별도 `/Game/Spellblade/` 아래의 45개 에셋을 기존 `/Game/Characters/Spellblade/`로 옮겼다. 폴더와 에셋 이름의 나머지 부분은 그대로이므로, 예를 들어 `Meshes/SK_Spellblade_Complete`는 새 루트 아래 같은 위치에 있다. 캐릭터 BP·전투 레이어·모션·무기·Asset Manager 데이터는 기존 담당 폴더에서 참조한다. 위 CSV와 모션 출처의 이전 경로는 당시 기록이다.

이동은 Unreal AssetTools로 수행했다. 이동 후 새 프로세스에서 45개 목적지와 외부 참조 패키지 80개를 확인했다. 저장된 참조는 새 경로를 가리키고 이전 루트의 리디렉터는 0개다. 제작 도구·미리보기·테스트에 직접 적힌 경로도 새 루트로 갱신했다. 이동 전 패키지와 참조의 복구본은 중앙 보관소의 `SpellbladeConsolidationBefore.zip`에 있으며 내부 명세에서 프로젝트 상대 경로와 SHA-256을 확인할 수 있다.

에디터 빌드와 애니메이션·Blend Space 미리보기 205개를 확인했다. 평지 PIE는 새 경로의 몸체와 양손 소켓을 사용해 발도·납도, 정지 가드와 이동 전환을 통과했다. 비교용 `ABP_Spellblade_Secondary`에는 이동 전 로드 시에도 legacy 손 본을 찾지 못하는 경고가 있었다.

후속 BP·ABP 참조 점검에서 비교용 `ABP_Spellblade_Secondary`의 저장된 패키지 참조와 코드·설정·제작 도구 호출이 없음을 확인했다. 패키지 하나를 로컬 중앙 보관소로 옮겼다. 복구 시 에디터를 닫고 `ArchiveLocations.json`에 기록된 `centralPath`의 SHA-256을 확인한 뒤, 비어 있는 원래 경로 `Content/Characters/Spellblade/Animation/ABP_Spellblade_Secondary.uasset`에 복사한다. `ABP_Spellblade_Body`는 Complete 메시의 후처리이고, Basic 대검 레이어는 `ABP_Greatsword_Basic`으로 이름을 바꿨다. `ABP_Spellblade_Retarget`과 `ABP_Spellblade_Woman_RunTIme`은 호환 경로와 검증에서 명시적으로 로드하므로 유지한다. 별도 캐릭터 BP와 직업 정의는 [직업별 실행 경로](Spellblade_Skill_Handoff.md#직업별-실행-경로)에 정리했다.

### 자동 PIE 종료 검증

Windows의 UE 5.8.4에서 렌더링 PIE의 플레이 검사가 끝난 뒤 프로세스가 `0xC0000005`를 반환했다. 종료 스택에서 Core Ticker 큐가 남은 콜백을 파괴하고, 그 콜백이 잡고 있던 `SRichTextBlock`의 ICU 방향 분석 객체가 ICU 전역 정리 이후 해제되는 경로를 확인했다. 최초 콜백을 등록한 작업의 식별자는 확인하지 못했다. 알림을 꺼도 재현됐고, `OnExit`에서 큐를 비우는 첫 시도 후에도 재현됐다.

프로젝트 에디터 모듈에서 Windows 5.8.4의 일반 에디터 종료에 한해 마지막 로그 정리 시점에 남은 Core Ticker 콜백을 해제한다. 모듈과 작업 스레드 종료 이후이며 ICU 종료 직전이다. 알림을 켠 동일 렌더링 PIE를 두 번 실행해 모두 종료 코드 0을 확인했다. 자동 재현의 종료 경로에 대한 호환 처리이며 다른 종료 경로나 엔진 버전은 별도 검증 범위다. 로컬 중앙 보관소에서 `SpellbladeRigExitOwnerTrace`와 `SpellbladeRigExitSkinFinal`로 스택과 재현 기록을 찾을 수 있다.

후속 검증에서 현행·이전 Blend Space와 현행의 다섯 가드 시퀀스를 실제 Persona 탭으로 열고 닫았다. 탭을 열린 채 자동화가 `QUIT_EDITOR`를 직접 부르면 메인 프레임의 자산 편집기 종료 경로를 건너뛰며 별도의 AnimationEditor 접근 위반이 재현됐다. 같은 Blend Space를 열어 둔 채 `CLOSE_SLATE_MAINFRAME`을 사용한 검증은 정상 종료했다. 자동화도 사용자와 같은 메인 프레임 닫기 경로를 사용한다.

새 이름은 구 클라이언트에 새 BP 경로를 자동 제공하지 않는다. 실시간 네트워크 프로토콜은 **8→9**로 올려 이전 배포물과 혼합 접속하지 않게 한다. 현재/호환 버전을 함께 갱신하고 이전 8의 엔진 checksum 거절을 시험한다. 저장 스키마 버전과 네트워크 버전은 별개다. 새 Cook·Shipping·구 Stage82와의 실제 소켓 시험은 별도 검증 대상이다.

## 무기 리그와 실행 경로

```mermaid
flowchart LR
    I[장착 Item ID] --> P[Weapon Presentation Profile]
    P --> V[클라이언트 전용 Weapon Actor]
    V --> S[기존 Static Mesh]
    V --> K[독립 무기 스킨 파츠]
    K --> D[Drawn / Sheathed 메시 선택]
    P --> M[부착 / 독립 궤적 / 접촉 복귀]
    A[서버 정본 캐릭터 포즈] --> H[권위 타격 판정]
```

| 항목 | 설계 |
| --- | --- |
| 캐릭터 리그 | 기존 UE5 직접 ABP / 비호환 실시간 리타깃 두 경로 유지 |
| 독립 무기 리그 | `Bip_Weapon_R` 루트 + `_01..03` + `B_Add_b_00..03`, 총 8본 |
| 무기 루트 | 원본 drawn 또는 sheath 기준의 **bind 공간**으로 정규화. 캐릭터 전체 318본을 복제하지 않음 |
| 장식 가중치 | drawn aiguillette의 루트·4개 보조본, 나머지 3종의 루트 가중치 보존 |
| 변형 선택 | 같은 파츠 컴포넌트의 drawn/sheath 메시 교체. 장비 변경·파괴는 기존 Actor 수명 경로 사용 |
| 그립 기준 | 루트에 작성한 `WeaponGrip_R/L`. 고정 부착 계산은 reference pose만 읽고 움직이는 보조본/이전 world pose는 거절 |
| 타격 권위 | 기존 정본 캐릭터의 서버 추적. 장식 스킨·클라이언트 무기가 판정 권위를 갖지 않음 |
| 기존 BP 호환 | native `WeaponMesh`의 이름과 `UStaticMeshComponent` 타입 유지. 선택적인 skeletal 파츠를 추가 |
| 프레임 비용 | 무기별 캐릭터 ABP·모션매칭·실시간 리타깃 없음. reference pose의 단일 LOD는 반복 tick 없음. 다중 LOD는 엔진 LOD 갱신 tick 유지 |
| 2차 움직임 | 현재 파츠는 reference pose 모드. 본 보존이 자동 물리 시뮬레이션을 뜻하지 않음. 독립 흔들림이 필요하면 명시적인 실행·예산 정책과 별도 품질 검증이 필요 |

이 8본은 **이번 원본 무기의 제작 규칙**이다. 모든 미래 무기가 8본이어야 한다는 공통 규격은 아니다. 런타임은 메시·기준점·draw/sheath 선택을 데이터로 소비한다. 다른 무기는 필요한 본·VFX anchor·가중치와 무게 중심을 검수하고 자기 제작 리그에서 정규화한다. 몸체용 Leader Pose와 독립 무기 Actor의 변환을 동시에 적용해 이중 변환을 만들지 않는다.

기준점의 역할도 구분한다. 손에 고정하는 root reference grip, 독립 공격 궤적, 움직이는 장식 본과 VFX 기준은 서로 바꿔 쓰지 않는다. 파츠에 post-process ABP를 작성했는데 reference pose 모드가 이를 조용히 중지하는 구성은 제작 검증에서 오류로 처리한다.

## 실제로 발견한 제작 문제

**숨긴 컬렉션에서 FBX 메시가 누락됐다.** 기존 exporter는 객체의 `hide_set(False)`만 바꿨다. 무기 컬렉션의 `hide_viewport=True` 때문에 메시가 선택되지 않아, 네 FBX가 각각 303,148바이트의 뼈대만 포함한 파일로 생성됐다. 원본 무기 본·Armature modifier·스킨 가중치는 정상이라 재리깅으로 해결할 문제가 아니었다.

`ExportMeshes.py`는 대상의 collection/view layer 제외·숨김·선택 잠금을 임시 해제하고 **요청한 armature+mesh 집합과 실제 선택 집합이 일치하는지** 확인한다. 빈 geometry·무가중 메시를 거절하고 성공·실패 모두 기존 표시/선택 상태를 복원한다. Complete+18개 파츠의 제작 FBX는 기존 318본으로 내보낸다.

`ExportWeaponRig.py`는 원본을 바꾸지 않고 필요한 무기 가지와 스킨을 복제해 독립 8본 FBX 4개를 만든다. drawn/sheath의 서로 다른 bind mount를 각각 사용한다. Blender의 통상 `Armature` object 이름을 사용해 UE legacy importer가 불필요한 별도 아홉 번째 root를 삽입하지 않게 한다. [무기 내보내기 manifest](../../../SourceArt/Weapons/Spellblade/FBX/ExportManifest.json)에 source mount·정점 수·가중 그룹·변환을 기록한다.

수입 뒤에는 FBX 성공 여부만 보지 않는다. Unreal의 실제 reference skeleton, LOD0 정점·삼각형, section BoneMap을 통한 실제 가중 본, 잘못된 influence와 무가중 정점도 검사한다. Blender 정점과 Unreal 정점 수는 UV/normal seam 분할 때문에 다를 수 있으므로 단순 동일 개수만으로 스킨 보존을 판정하지 않는다.

| 실제 UE LOD0 | 정점 | 삼각형 | 가중 본 | 잘못된 influence / 무가중 정점 |
| --- | ---: | ---: | ---: | ---: |
| longblade | 3,669 | 3,568 | 1 | 0 / 0 |
| longblade_in | 3,664 | 3,567 | 1 | 0 / 0 |
| aiguillette | 1,394 | 1,808 | 5 | 0 / 0 |
| aiguillette_in | 1,386 | 1,804 | 1 | 0 / 0 |

**메시 저장과 Skeleton 저장도 구분한다.** 이번 자동 FBX 수입은 메시를 저장했지만 생성된 Skeleton은 메모리에만 남았다. 수입 직후 확인은 성공했으나 새 프로세스의 컴포넌트 초기화에서 `has no skeleton` 경고가 발생했다. 동일 reference pose·본 이름·부모를 검수한 4종에 공유 `SK_Spellblade_Weapon_Skeleton`을 만들고 Skeleton과 모든 메시를 명시적으로 저장했다. 제작 검증과 native 회귀가 영구 Skeleton의 존재와 8본 공유 계약을 확인하게 했다. 이 문제를 ABP 후처리나 경고 숨김으로 덮지 않는다.

재임포트 원본은 프로젝트의 실제 `SourceArt` 파일로 갱신한다. 과거 메타데이터의 상대 경로가 엔진 설치 폴더 기준으로 해석되는 경우를 발견했으므로, 이동 후 새 프로세스에서 경로의 실제 존재를 확인한다. 몸체를 이름만 옮길 때는 LOD·cloth 보존을 위해 불필요한 재임포트를 하지 않는다.

## 재질·품질·검증 경계

BaseColor와 Normal은 최대 2K·스트리밍·무기 TextureGroup을 사용한다. `_m`은 RGB 영역 마스크이며 ORM이라고 단정하지 않는다. `_sp`도 원본 채널 계약이 확인되지 않아 보존한다. 현재 UE 재질은 BaseColor/Normal과 조정 가능한 Metallic/Roughness 기본값을 사용한다. 원본 게임과 동일한 PBR 표현이나 최종 아트 승인을 의미하지 않는다.

에디터 빌드, 에셋 연결 재열기, 직접 ABP/retarget 경로, 고정 그립의 공간 불변성, 기존 Basic 수명, 새 스킨 파츠의 draw/sheath·재구성·해제를 집중 검증한다. 실제 전투 화면·모든 스킬·납도 간섭·장식 물리·200명 성능·Cook/Shipping은 수행한 실행과 미수행 범위를 구분해 기록한다. 이전 Basic 200명 수치를 새 외형의 실측으로 인용하지 않는다.

이번 환경의 AssetTools redirector fixup은 화면 없는 commandlet에서 Slate assertion, 전체 에디터의 unattended Python에서는 확인창 취소 후 `TOptional` assertion을 냈다. 에셋 이동·저장 실패와는 구분한다. 임시 wrapper는 제거했다. [Epic의 공식 정리 절차](https://dev.epicgames.com/documentation/en-us/unreal-engine/asset-redirectors-in-unreal-engine)는 참조 재저장 후 삭제하는 방식이며, 강제 파일 삭제를 대체 절차로 쓰지 않는다.

현재 옛 `Characters/GreatSword`의 몸체·의상 9개는 작은 `ObjectRedirector` 호환 별칭으로 보존한다. 새 메시를 복제한 것이 아니다. 제작 맵·컬렉션·외부 소비를 확인하고 명시적으로 재저장한 뒤 정리할 수 있다. 나머지 216개 이주 경로에는 옛 package가 남지 않았다. 이전 이름이 보인다는 이유만으로 실제 무기·안정 ID·검증 원자료나 별칭을 함께 지우지 않는다.

검증 중이며 최종 실행 결과는 마감 시 이 문서와 연결 근거에 갱신한다.
