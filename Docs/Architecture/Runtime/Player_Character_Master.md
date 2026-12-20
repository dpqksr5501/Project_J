# 플레이어 캐릭터와 애니메이션 마스터

## 현재 제작 구조

2026-12-20 기준. 스펠블레이드의 기본 몸체는 **칼리스타 일체형 메시**다. 몸체·리그·장검·애니메이션을 교체할 때는 [칼리스타 제작과 검증](../../Animation/Authoring/Spellblade_Calista.md), 공격을 바꿀 때는 [전투 세트와 타격 궤적](../../Animation/Authoring/Spellblade_CombatKit.md)을 먼저 확인한다. [직업별 실행 경로](../../Animation/Authoring/Spellblade_Skill_Handoff.md)는 장비와 전투 스타일이 어떤 레이어·콤보를 선택하는지 설명한다.

```text
AProject_JMoverPawn → AProject_JBaseCharacter → AProject_JPlayerCharacter
  └─ /Game/Character_BPs/BP_Player_Master
       ├─ /Game/Character_BPs/Spellblade/BP_Spellblade
       └─ /Game/Character_BPs/GreatSword/BP_Greatsword

UProject_JPlayerAnimInstance
  └─ /Game/Animation_Logic/ABPs/ABP_Player_Master
       ├─ 전투 Linked Anim Layer
       └─ 탑승 Linked Anim Layer
```

캐릭터와 ABP의 상속 트리를 일대일로 복제하지 않는다. 플레이어의 공통 컴포넌트와 기본값은 `BP_Player_Master`, 공통 포즈 흐름은 `ABP_Player_Master`가 제공한다. 직업·장비·몸체 차이는 기존 프로필과 레이어로 공급한다. 사람형 NPC는 필요한 애니메이션 계약을 공유할 수 있지만 플레이어 입력·카메라·PlayerState 소유권까지 상속하지 않는다. 동물·탈것을 이 플레이어 부모 아래로 이동하지 않는다.

Master ABP는 상태와 재생, 공격 슬롯, 직업·탑승 레이어를 유지한다. 호환 포즈의 기본 UAF 평가는 마스터의 소스 메시에서 실행된다. 새 플레이어도 UE5 공유 본과 접촉 계약을 검증한 몸체에서만 직접 재생한다. 새 외형과 직업·라이더의 실제 연결은 [UAF 제작 가이드](../../Animation/Authoring/UAF_Presentation_Authoring.md)를 따른다.

`BP_Project_JGameMode.PlayerPawnClassesByJob`은 PlayerState에 확정된 직업으로 첫 스폰과 리스폰에 사용할 BP를 정한다. 직업이 정해지지 않은 기본 맵 세션은 `BP_Spellblade`로 시작한다. 칼리스타의 시작 세트는 가방과 장착 칸이 모두 비어 있는 신규 소유자에게 한 번 지급한다. `PrototypeStartingWeapon`과 `PrototypeStartingArmor`는 착용하고 `PrototypeStartingSpareEquipment`는 가방에만 넣는다. 장비를 벗은 뒤 리스폰하거나 직업을 바꿔도 빈칸을 채우지 않는다. 저장 프로필을 복원한 경우에는 비어 있는 칸도 보존한다. 온라인 신규 생성과 기존 프로필의 차이는 [장비 지급과 외형](../../Gameplay/Authoring/ModularCharacterEquipmentGuide.md)을 참조한다.

일반 점프의 발사 속도는 `AProject_JPlayerCharacter::GetEffectiveJumpLaunchSpeed`에서 612.37244cm/s로 정한다. 이 값은 기존 Spellblade BP 값과 같다. 플레이어 자식 BP의 직렬화된 이전 값은 런타임 점프에 사용되지 않는다. Mover 초기화가 같은 값을 서버 권위와 클라이언트 예측에 적용한다. NPC 등 비플레이어의 점프는 기존 `Non-Player Jump Launch Speed`를 사용한다. 스킬 루트 모션, 공중 제약, 중력 및 점프 수락 조건은 기존 경로에서 처리한다. 배포 시 서버와 클라이언트의 이동 튜닝 버전을 함께 갱신한다.

마우스 휠 줌은 공통 플레이어 컨트롤러가 게임 뷰포트에서 받고, 소유 플레이어의 카메라 컴포넌트가 처리한다. 한 칸은 목표 거리 25cm이고 범위는 200–650cm다. 전투 전후의 기본 거리에 같은 줌 오프셋을 더한 뒤 범위를 적용한다. 인벤토리·미니맵의 휠 처리와 Alt 커서 모드, 탑승·별도 시점의 입력 경계는 기존 경로를 사용한다. 줌은 로컬 표시 상태이며 서버에 복제하지 않는다.

## 책임과 데이터

| 위치 | 책임 |
| --- | --- |
| 플레이어 C++ 클래스와 컴포넌트 | Mover 입력과 예측, GAS 권한, 장비·표현 수명, 입력 바인딩과 시각 예산 |
| `BP_Player_Master` | 공용 기본 메시와 마스터 ABP, 입력 자원, 애니메이션 프로필과 컴포넌트 기본값 |
| `BP_Spellblade` | 칼리스타 몸체와 직업 프로필, 장검 `DA_Spellblade_Equip`, 전투 레이어 `ABP_Spellblade` |
| `BP_Greatsword` | 직업 ID `GreatSword`, Manny 몸체, 대검 `DA_Greatsword_Equip`, 전투 레이어 `ABP_Greatsword_Basic` |
| `CharacterAnimProfile` | 이동·전투·Foley·몸체 보정 프로필의 제작 진입점 |
| AnimInstance와 프록시 | 게임 스레드의 자료 수집, 워커에서 읽을 값과 전환·핀 계산 |
| 마스터 ABP와 Linked Layer | 포즈 연결, 노드별 콜백, 슬롯과 직업·탑승 표현 |

플레이어의 지속 상태와 능력 부여는 PlayerState와 직업 정의가 관리한다. 이동 프로필은 `CharacterAnimProfile`을 통해 해석한다. 별도 제작·테스트 경로에서 사용하는 C++ 기본값은 유지하며 자식 BP에 같은 값을 중복해 넣지 않는다.

### 스펠블레이드의 포즈와 무기

1. `CharacterMesh0`의 `/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader`가 포즈를 만들고 그 결과를 직접 그린다. 전용 골격 `SK_Spellblade_Character`는 151본이며 몸체·머리·갑옷·망토가 같은 메시의 LOD0~3을 사용한다. 이름의 `Leader`는 기존 참조를 보존하기 위한 것이다. 숨은 Manny와 별도 의상 컴포넌트는 필요 없다.
2. `ABP_Player_Master`가 포즈 이력과 Chooser로 이동을 선택하고, 장검 전투 스타일이 `ABP_Spellblade`와 공격 몽타주를 공급한다. 호환 동작을 직접 평가하므로 두 번째 몸체에서 매 프레임 리타깃하지 않는다.
3. `UProject_JBodyAnimInstance` 기반 `ABP_Spellblade_Body`가 같은 메시에서 입력 포즈를 받아 손목 목표를 계산한다. `IK_Spellblade_Contact`와 양팔 Guided IK는 같은 가중치가 반영된 목표를 사용한다. 머리카락 20본과 망토 10본은 각각 `PA_Spellblade_Hair`, `PA_Spellblade_Skirt`를 쓰는 RigidBody가 처리한다. 두 번째 자산의 이름에 `Skirt`가 남아 있다. 머리카락은 보조 움직임 예산을 따르고, 망토는 추가로 `GarmentMotionSlots` 중 한 면이라도 표시되어야 움직인다. 별도 Chaos Cloth를 중복 적용하지 않는다.
4. 장검은 별도 8본 골격이다. 납도 시 `spine_05`의 메시 소켓 `weapon_stow_r`, 발도 시 오른손 `hand_r`과 손바닥·손잡이 기준을 사용한다. 부착 소켓, 손 접촉, 칼끝 판정은 [각 기준점의 역할](../../Animation/Authoring/Weapon_Hand_Contact_System.md)을 확인한다. 몸체나 무기 소켓이 바뀌면 [근접 타격 궤적](../../Animation/Authoring/Spellblade_CombatKit.md#근접-타격-궤적-베이크)을 다시 검증한다.

비교용 `Project_JAuthoredAnimationFixture`와 일부 네트워크 부하 시험에서는 같은 `BP_Spellblade`에 대검을 장착한다. 이 경로에 필요한 `WeaponSocket_Back`과 `WeaponSocket_Greatsword_Combat`은 [소켓 제작 도구](../../../Scripts/Authoring/Fit-CalistaGrip.py)가 대검 프로필과 Manny의 본 로컬 변환을 읽어 몸체 메시에 만든다. 공유 골격이나 두 직업의 시작 장비를 바꾸지 않는다. 부하 시험의 대검 입력 결과와 실제 장검 플레이 결과를 따로 기록한다.

### 공통 손 접촉과 복귀

보정 전 입력 포즈와 무기의 상대 그립으로 손목 목표를 구한다. 무기 표현 계층이 손바닥에서 손목으로의 변환을 한 번 계산하고, 워커는 전달받은 값으로 푼다. 손 부착 모드에서는 보조손이 전달된 주손 목표를 따라간다. 독립 무기 동작은 보정이 끝난 팔을 다시 기준으로 읽으면 같은 프레임에 목표가 움직일 수 있다. 독립 기준 본과 일반 손 부착의 역할을 구분한다.

무기 표현의 애니메이션 목표는 엔진 프레임당 한 번 값으로 전달한다. 소비 뒤의 모션 노티파이는 다음 평가의 의도를 갱신하지만 늦은 Tick이 이미 소비된 무기 변환을 다시 바꾸지 않는다. 복귀도 같은 경계를 사용한다. 장착·복귀·진단은 `FindBodyContactController`로 기본 메시의 main 또는 Post Process의 실제 컨트롤러를 찾아 같은 보정 프로필·가중치를 읽는다. 장비 제거는 전달된 값과 프레임을 함께 비운다.

## 의상 포즈 연결

외형 선택과 서버 권한은 [포즈 소스와 외형 교체](../../Animation/Architecture/Pose_Owner_And_Wardrobe_2026-12-15.md), 교체 가능한 장비의 구성은 [모듈러 의상 제작](../../Gameplay/Authoring/ModularCharacterEquipmentGuide.md)을 따른다. 아래 규칙은 실제로 별도 메시를 단 캐릭터에 적용한다.

`UProject_JModularMeshComponent`에서 `bFollowAttachParentPose`를 켠 파츠는 등록 시 스켈레탈 부모의 LeaderPose를 따른다. 등록 해제·재등록·부모 교체·분리 시 이전 포즈 소유자를 해제한다. BP Construction Script에 같은 연결을 다시 추가하지 않는다. 공유 파츠는 뼈 포즈를 중복 평가하지 않고 일반적으로 컴포넌트 Tick도 끈다. 독립 Chaos Cloth가 실제로 허용된 파츠에는 표면 계산용 Tick이 필요하다. 전용 서버는 외형 전용 Cloth Tick을 켜지 않는다.

공통 본만 따라가는 파츠에는 LeaderPose를 사용한다. 파츠 자체의 추가 뼈를 독립적으로 평가해야 하면 자동 LeaderPose를 끄고 기존 `AttachAndCopyPose`와 해당 Post Process를 사용한다. `AttachAndSetLeader`로 생성한 장비도 동일한 수명 정책을 사용한다. 같은 source에 다시 연결할 때 강제 갱신하지 않아 물리 상태 재생성을 피한다. 장비의 mesh/pose source를 설치한 **뒤에** 등록하여 cloth/Post Process가 빈 source로 시작하지 않게 한다. 슬롯 교체는 기존 visual revision·lease 취소/해제 계약을 유지하고 표시 몸체의 AnimInstance나 전체 물리를 초기화하지 않는다. LeaderPose만으로 draw call이나 머티리얼 비용까지 제거되지는 않는다.

장비 로드 완료는 등록 전후에 같은 binding·visual revision·token·definition/path와 source/asset/attachment를 재확인한다. 등록은 실제 AnimInstance 초기화 콜백을 실행할 수 있으므로 mutable 슬롯 참조를 그 너머 보관하지 않는다. 아직 게시하지 않은 candidate는 호출이 소유하고, 퇴역 시 그 candidate만 파괴한다. 등록·게시 성공 후에는 컴포넌트의 reflected SkinnedAsset가 메시를 보유하므로 token을 먼저 떼고 공유 로더에 반환한다. 장착 해제는 게시된 컴포넌트를 정리하며 성공한 load lease를 계속 보유할 필요는 없다. 원래 preload consumer와 아직 끝나지 않은 native load 예약은 별도 수명을 유지한다. [121차 재현·인계 근거](../Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#121차-장비-등록-재진입과-자산-소유권-인계)를 따른다.

등록 해제에서는 엔진 `Super::OnUnregister()`로 Cloth 자원과 등록 상태를 먼저 해제한 뒤 LeaderPose를 비운다. `SetLeaderPoseComponent`는 `RecreatePhysicsState()`를 호출하므로 이 순서를 거꾸로 하면 엔진이 이미 제거한 물리 상태를 다시 만들 수 있다. 실제 회귀 후 다음 PIE에서 `FChaosScene → Cloak → /Temp/Untitled` 참조가 남는 GC ensure가 발생해 수정했다. 단순 검토 경고로 취급하거나 임시 월드를 강제 reset하는 방식으로 감추지 않는다. 회귀는 등록 해제 직후 physics state가 없는지와 실제 assembly 월드가 GC로 해제되는지 확인한다.

모듈 의상의 표면 Cloth는 기존 애니메이션 예산 서브시스템과 업데이트 코디네이터의 정책을 따른다. 외부에서 물성값을 갱신하는 장비와 미지원 의상은 기존 제외 조건을 유지한다. [과거 의상 비용 분석](../../Performance/Reports/ProjectJ_Cloth_Budget_200_2026-10-25.md)은 표면 Cloth를 별도 계산하는 구성의 비교 자료다.

## 애니메이션 확장과 비용

현재 마스터 ABP는 BP 자체 상태 변수 없이 native 계산을 소비한다. 직업마다 지상·공중 그래프를 복제하거나 모션 목록을 부모 BP의 분기문에 넣지 않는다. 후보·튜닝은 Chooser/PSD/프로필, 다른 포즈 동작은 기존 Animation Layer Interface와 레이어를 사용한다. 동일한 노드 함수라도 재생 시각·커브·NodeRef·레이어별 aim 한계가 다르면 결과를 전역 캐시로 합치지 않는다.

칼리스타처럼 표시 몸체가 직접 포즈를 만드는 경우에도 `bUseVisibleLeaderBudget`을 켜면 별도 의상 개수와 무관하게 원격 포즈 예산을 적용할 수 있다. 원격 클라이언트의 표시용 몽타주와 밀집 이동은 거리·시야·보호 조건을 함께 확인한다. 게임플레이가 명시적으로 요구한 포즈, 로컬 소유자, 숨은 포즈 소스와 전용 서버의 시간 갱신 조건은 각각 유지한다. 전용 서버에서는 머리카락·망토의 화면 보정을 생략해도 필요한 몽타주 시간과 전투 판정은 유지한다.

기존 `AnimationUpdateCoordinator`, source mesh budget, 장비 표시 큐와 프로필의 중요도 설정을 유지한다. 새 전역 manager·두 번째 Tick/예산 시스템·모든 레이어의 하드 참조 목록은 추가하지 않는다. 이번 부모 정리는 대규모 인원 성능 측정을 대신하지 않는다. 서버 판정과 시각 갱신 빈도는 별도 계약이다.

엔진 소스 패치 없이 프로젝트의 native 컴포넌트·프로필·에디터 도구를 사용한다. Mover·애니메이션 실험 기능의 변경은 해당 adapter와 회귀에서 확인하며, 미래 엔진 호환성을 보장하는 별도 프레임워크는 만들지 않는다.

## 제작 시 주의와 검증

새 플레이어 BP는 `BP_Player_Master`의 자식으로 만들고 기존 프로필을 지정한다. 값만 달라지는 직업마다 빈 native 클래스를 추가하지 않는다. 추가 런타임 행동이 실제로 필요한 경우에만 native 확장을 검토한다. NPC의 상태 소유권과 플레이어 부모를 혼동하지 않는다.

초기 부모 승격용 `PreparePlayerMaster`는 이관 완료 후 퇴역했다. 현재 자식 제작에 초기 프로토타입을 다시 설치하거나 기본값을 덮는 함수를 사용하지 않는다. 기존 프로필·컴포넌트와 상속 템플릿 보정 도구는 계속 사용한다. 로코모션 초기 설치 함수의 퇴역과 BP/ABP 실제 소비 검사는 [완료 후 정리 기록](../../Animation/Authoring/Player_Animation_Library.md#완료된-이관-코드-정리--2026-10-22)을 따른다.

옛 `/Game/ThirdPerson/Blueprints/BP_Player_Third`는 사용자 용도 폐기 확인과 hard/soft/search/management·실제 로드 참조 검사를 거쳐 제거했다. 공유 입력·Quinn Simple·기존 Unarmed 제작 자산은 함께 지우지 않는다. `ConfigureGameplayAvatar`의 삭제된 궤적 컴포넌트 이름 기반 정리 분기도 제거했으며, 현재 Mover·source mesh·상속 템플릿 구성 기능은 유지한다.

Mover의 class-owned inline mode는 자식 BP의 archetype이므로 `RF_Public | RF_ArchetypeObject` 계약을 지켜야 한다. 이전 제작 함수에서 public 플래그 누락을 수정했고, 기존 템플릿은 editor 전용 `FinalizePlayerAvatarTemplates`로 보정한다. 이동 모드 설정은 바꾸지 않으며 저장 검사를 끄지 않는다.

현재 검증은 실제 조립 상태와 역할별로 나눈다.

| 대상 | 확인할 내용 |
| --- | --- |
| `ProjectJ.PlayerLocomotion.PlayerMasterHierarchy` · `PlayerMasterAssembly` | 부모·자식의 설정, 컴포넌트 중복, 실제 몸체와 후처리, 월드 해제 |
| `ProjectJ.Animation.VisualBudget.Lifecycle` · `BodyMontageTiming` | 일체형 몸체의 예산 진입·해제, 원격 표시와 게임플레이 요청의 우선순위, 임시 장비를 붙였을 때 포즈 공유 |
| `ProjectJ.PlayerLocomotion.Modular` · `DedicatedCosmeticBounds` | 교체 가능한 파츠의 등록·분리·재등록, 충돌·물리 자산 보유 시 독립 경계, 추가 본과 Cloth의 처리 |
| 실제 캐릭터로 플레이 | 이동·점프·착지, 발도·납도, 전투 대기, 연타·취소·복귀, 무기와 양손 접촉, 머리카락·망토와 거리별 전환 |

모듈 테스트는 독립된 파츠와 임시 Cloth 자원을 사용한다. 이 테스트의 성공은 칼리스타의 실제 망토나 장검의 외형 품질을 보증하지 않는다. 새 몸체에서의 군중 성능과 네트워크 품질은 [현재 최적화 기준](../../Performance/Reports/ProjectJ_Optimization_2026-12-17.md)에 따라 표시 수·실제 연결 수·품질·부하를 고정해 측정한다. [직접 몸체 전환 보고서](../../Performance/Reports/ProjectJ_Direct_Body_And_Crowd_2026-12-15.md)는 교체 전 비교 조건을 설명한다.

- [로코모션 아키텍처](../../Animation/Architecture/Player_Locomotion_Architecture.md)
- [이동 콘텐츠 제작](../../Animation/Authoring/DataDrivenLocomotionExtensionGuide.md)
- [리깅과 UE5 후처리](../../Animation/Authoring/Character_Rigging_And_UE5_Postprocess_Playbook.md)

## 과거 검증과 이관 이력

**이 절의 수치와 자산명은 당시 조건에서만 유효하다.** 2026년 10월 자료의 `GreatSword`·`Complete`는 11월 1일 이름 이관을 거친 이전 스펠블레이드 몸체다. 현재 `GreatSword` 직업의 Manny나 12월 20일 칼리스타와 구별한다. `Bip01` 계열 본, 318본 골격, 부위별 의상과 독립 망토는 교체 전 구성이다. 과거 시험의 `Saved` 경로는 원자료 식별용이며 현재 설치나 배포에 필요하지 않다.

### 마스터 승격과 의상 물리 검증 (2026-10-21)

테스트용 `BP_Player`를 `BP_Player_Master`로 승격하고 로컬 AttributeSet과 기본 능력·속성 데이터를 정리했다. 당시 대검 BP는 기존 경로를 유지하면서 부모를 교체했다. `AProject_JGreatswordCharacter`는 C++ 테스트와 파생 검증에서 쓰는 타입으로 남겼다. 생산 BP는 위 상속 구조를 따른다.

부모 승격 회귀 76개는 당시 의상 8개와 상속 템플릿 저장까지 검사했다. 두 월드 1,278표본에서 확인한 것은 공통 본 연결이었다. 후속 검사에서 남아 있던 표면 Cloth 세 개가 RigidBody와 중복 동작한 사실을 확인해 정리했다. `PlayerMaster_20261021`에는 private archetype 저장 실패와 이전 캐릭터 타입 가정을 고친 과정이 포함됐다.

`SecondaryPhysics_20261021`에서 80개 회귀와 완료 포즈 1,266표본을 확인했다. 이 시점에는 망토·머리카락·치마가 RigidBody 세 개로 동작했다. 동적 본 30개, 중복 평가 0건, 원본과 사본 물리의 900프레임 비교를 기록했다. GUI에서 무거운 관측 중 나타난 `Independent Interpolation fell behind` 경고는 가벼운 재실행에서 재현되지 않았다. 원인은 확정되지 않았다.

### 몸통 관통 보완 (2026-10-23)

당시 Manny에서 리타깃한 몸체 아래에 8개 의상을 설치했다. `cloak_Physics`에 허리·골반·허벅지 지지대가 부족했고 `Bip01-Spine2`와 망토 본 한 쌍의 충돌이 제외돼 있었다. 해당 쌍과 몸통·하체 지지대 여섯 개, CCD와 시간 스텝을 조정했다. Projection을 끄면 체인 늘어짐이 커져 원복했다.

`CapeCollision_20261023`에서 일반 조건과 30fps 각각 596표본을 검사했다. 캡슐 중심의 최대 침투는 일반 약 0.036cm, 30fps는 0건이었다. 10Hz로 본 충돌 프록시가 통과해도 스킨 삼각형 사이의 관통이 남았다. `CapeLowerBody_20261024`의 프록시 확대와 질량·감쇠 조정만으로 심한 접힘을 없애지 못했다.

### 망토 표면 물리 전환과 감각 조정 (2026-10-24)

당시에는 망토의 본 물리를 제거하고 LOD0 세 섹션을 독립 Chaos Cloth로 전환했다. 단순 `BindToSkeletalMesh` 뒤 빌드 시 연결이 사라진 실패를 재현했고 `UClothingAssetFactory`의 봉제선 처리와 `AssignClothingToSection`으로 원본 섹션까지 갱신했다. 머리카락·치마만 두 RigidBody에 남겼다. [당시 Nanite 시험](../../Performance/Reports/ProjectJ_Character_Nanite_2026-10-24.md)도 이 의상 구성에서 측정했다.

`CapeWeight_20261024`의 세 패널은 674·633·1,227개 물리 정점과 89·144·656개 고정점을 썼다. 달리기에서 망토가 수평으로 뜬 원인을 분리해 Global Damping을 0.18에서 0.025로 낮추고 하단 12cm의 굽힘 강성을 0.55에서 0.45로 완화했다. 500cm/s에서 끝단 422개 정점의 평균 낙차가 약 21.1cm에서 52.0cm로 달라졌다. 당시 선호한 무게감에 대한 관찰이며 이 값은 칼리스타 RigidBody에 적용할 수 없다.

초기 545표본 중 후진·정지 복귀·일부 공격에서 표면 침투 후보가 남았다. 열린 장식은 법선 부호만으로 내부를 확정하기 어렵다. 마지막 22초 87표본과 재시작 후 저장값, 등록·해제 회귀 7개와 LOD·조립 회귀 4개를 확인했다. 조립 시험을 통과한 뒤에도 GC에서 월드 참조가 남았던 실패를 따로 추적해 위의 등록 해제 순서를 수정했다. `InspectSkinnedMeshSurface`로 확인한 일부 표면이나 3fps 백그라운드 관측은 전체 동작의 무관통 근거로 쓰지 않았다.

### UE5 리그 시험 범위 (2026-10-25)

`GreatSwordUE5_20261025`와 `GreatSwordFix_20261025`는 Manny 리타깃과 직접 재생을 비교한 초기 실험이다. `LiveContacts_102156.json`의 1.72/3.36cm는 리타깃 경로에서 측정했다. 최종 직접 재생 자료는 `GreatSwordDirect_20261025`로 구분했다.

당시 Complete는 Manny Simple·Quinn Simple과 공유한 89본, 추가 229본, 38개 메시와 88,053정점으로 구성됐다. UE가 내보낸 실제 바인드와 Blender 장면을 비교해 Skeleton만 보고 추정했던 -90도 기준을 폐기했다. 재임포트한 19개 스켈레탈 메시에서 기준 위치 차이가 0.000016cm 미만이었다. `LiveAudit.json`은 공통 마스터와 몸체 후처리, 포즈 공유 파츠 10개, 실시간 리타깃 프로세서 0개를 기록했다.

`FinishBodyMarkers.json`은 몸체 입력에서 5개 마커를 복사한 당시 구성을 설명한다. 일반 제작 도구의 기본값은 `ik_hand_gun`의 기존 동작을 보존한다. 보정 전 오른손을 무기 기준으로 쓰는 조건에서만 다섯 번째 복사를 켰다. 당시 `IK_GreatSword_Contact`와 `PA_GreatSword_*` 이름으로 기록한 리그와 물리 사본은 새 캐릭터에 설치할 목록에 포함되지 않는다.

`NativeBeforeFixture.json`의 65/66은 초기화 직후 아직 평가하지 않은 가중치를 가정했던 실패였다. 평가 순서를 고친 뒤 `NativeFinal/index.json`의 66개가 통과했다. `VerifyReload.json`은 저장 후의 목표·제약을 검사했다. UE 5.8의 솔버 설정 함수가 패키지 변경을 표시하지 않아 저장이 빠진 적이 있어 메모리 설정과 디스크 재로드를 따로 확인했다.

최종 실행 파일로 재시작한 뒤 반복한 `CoherentContacts_134657.json`도 7종/536표본으로 완료했다. 같은 full-alpha 기준 주손 평균/최대는 약 0.00055/0.00844cm, 보조손은 0.01622/0.62104cm다. 앞선 native 실패를 고친 변경은 fixture의 실제 초기화→포즈 평가 순서를 맞춘 것으로, 이 반복 검사 전 런타임 접촉 코드를 다시 바꾸지는 않았다.

지상 `Ground_20261025_133429_844090.json`은 1,546표본/18클립/OTM·Strafe, `AirSprintLanding_20261025_133531_436177.json`은 2,548표본/8조건/재선택 6회/무효 후보·재생 되감기 0회로 통과했다. 공중 fixture 종료 뒤 바닥을 복원하므로 다음 장기 검증은 새 PIE에서 시작한다. 원본 레벨을 확장하거나 저장하지 않는다.

`MontagePose_20261025_133624_196155.json`은 `DirectBodyInputAndFinalFeet` 모드로 전신 몽타주 6종/249표본을 검사했다. 몸체 접촉 IK가 골반·허벅지를 움직이는 것은 허용하며, 보정 전 입력의 발을 압축 클립의 root-relative 발과 비교하고 최종 발이 그 입력 anchor를 유지하는지도 검사한다. 최대 회전 차이는 0.07793도, 위치 차이는 0.00173cm 미만이다. 기존 `FinalLocalLegRotations` 검사와 측정 대상을 혼동하지 않는다. 두 모드 모두 GASP source clock의 진행과 montage 취소/slot 해제를 확인한다.

`Cosmetics_133430.json`의 85회 관측은 당시 망토의 물리 정점 2,534개, 머리카락 4본과 치마 2본 움직임을 확인했다. `Feet_133431.json`에는 신발 일부가 지면 아래로 약 4.24cm 내려간 표본이 있어 후속 검사를 진행했다.

### 신발 지지 표면 후속 보완

`GreatSwordFeet_20261025`는 이전 분리형 신발의 2,076정점과 가중치, 발·발볼 위치를 비교한 기록이다. 발 리그의 기준 높이만 제한해도 약 1.8cm의 관통이 남았다. 신발 표면의 `UProject_JFootContactData` 좌우 80점과 기존 몸체 후처리의 `FootClearance`를 사용했다. 당시 지지 표면·보정 상한·오차는 해당 신발과 클립에서만 유효하다.

초기 10cm 상한은 착지 포즈의 실제 필요량보다 작았다. 호출 시점만 옮긴 검사도 이를 해결하지 못했고, 저장하지 않는 50cm A/B에서 접지 잔여가 사라짐을 확인했다. 최종 설정은 clearance 0.15cm/허용 lift 30cm이며, 완료 포즈 진단의 실제 최대 필요량은 약 26.49581cm다. 이 값을 다른 체형에 복사하지 않는다. 준비는 기존 몸체 Proxy의 GT `PreEvaluateAnimation`, worker는 값 snapshot과 현재 입력 포즈만 사용한다. fallback retarget의 기존 `PreUpdate` 캡처 순서는 유지한다. point/influence 저장 공간을 재사용하고 활성 개수는 매번 비워 이전 장비 표본을 남기지 않는다.

최종 `Landing_155717.json`은 지상·착지 691회/공중 178회 표면 관측에서 최저 약 +0.14998cm, 음수 표본 0개다. `AirSprintLanding_20261025_155718_791481.json`은 1,840표본/8조건, 재선택 6회·무효 후보/되감기 0회로 통과했다. 모니터를 fixture보다 먼저 시작해 바닥 복원 뒤의 낙하를 관통 결과로 잘못 읽지 않았다. `Ground_20261025_155856_978342.json`은 1,607표본으로 통과했고 `Feet_155857.json`의 321회 표면 최저도 약 +0.14999cm다.

`BuildReusableSupport.log`의 direct Editor UBT는 532 actions/정상 종료다. 새 프로세스 `NativeSoleFinal/index.json`은 67개 통과, 경고·실패·미실행 0개다. `VerifySoleDisk.json`은 30cm 설정·80점 두 세트·몸체 노드 1개·리타깃 노드 없음의 디스크 재로드를 확인한다. `FinalAssetsAudit.json`의 19개 SKM/재질·Nanite·Cloth와 PA 보존, 실제 Skeleton/mesh bind 최대 차이 약 0.00001576cm도 확인했다. 이 검수는 새 군중 성능이나 Cook/Shipping 승인을 포함하지 않는다.

`CoherentContacts_160108.json`은 Equip·공격 7종/560표본, full-alpha에서 주손 평균/최대 약 0.00055/0.00848cm와 보조손 약 0.01356/0.44005cm다. `MontagePose_20261025_160328_711785.json`은 6종/223표본에서 입력 발의 변화량이 완료된 sole solve의 적용량과 일치하고, 최종 발 anchor·회전과 source clock/취소가 유지되는지 검사했다. 최대 회전 차이는 약 0.07228도다. `Feet_160329.json`의 234회 공격 표면 관측은 최저 약 +0.14976cm였다. 중간 `CoherentContacts_150730.json`의 montage 없는 전환 1표본에서 관측한 보조손 17.65cm는 최종 반복에서 재현되지 않았으며, 원인 확정·전환 전 범위 해결로 바꾸지 않고 미확정 검수 후보로 보존한다.

`FootVisibility.json`에서 표시·숨김·복원 시 지지 다리는 2→0→2개였다. 정지 8도 경사 `SlopeIsolated.json` 63표본의 최저는 약 +0.14999cm였다. 캐릭터가 밟은 뒤 바닥을 움직인 시험은 이동 베이스 효과가 섞여 제외했다.

native 회귀의 경고 0개와 GUI 세션 전체를 구분한다. 상세 관측 중 및 표면 관측을 뺀 `AirSprintLanding_20261025_161849_675300.json`(2,900표본 통과)에서도 전투 전환 부근 `Independent Interpolation fell behind` 경고가 있었다. 새 신발 데이터 기여를 끈 `AirSprintLanding_NoSole_20261025_162517_417893.json`도 2,716표본으로 기능 검사를 통과했지만 같은 경고가 재현됐다. 새 sole 처리가 있어야만 생기는 현상으로 볼 근거는 없으며, 이 비교로 전체 원인이나 군중 비용을 확정하지 않는다. 기존 전투 전환/네트워크 프레임 지연의 별도 프로파일링 후보로 남긴다.

### 리깅·후처리 전체 재점검 (2026-10-25)

`RigPostReview_20261025`에서 이전 몸체의 참조 포즈·스킨·FK/IK와 무기 기준을 확인했다. 접촉 IK를 128회에서 32회로 낮춰 저장했고, 7종 541표본의 최대 오차는 주손 0.02022cm, 보조손 0.64731cm였다. 20회 시험은 활성 몽타주에서 보조손 최대 2.331cm가 남아 채택하지 않았다. 일정이 다른 표본의 비교로 CPU 시간 절감률을 계산하지 않았다.

같은 공중 클립의 1.2167초에서 루트 대비 발볼 높이는 Manny -21.50cm, 이전 몸체 -21.41cm였다. 환경 보정량에는 원본 클립과 이동 위상도 영향을 준다. `SchemaAudit.json`은 검색 스키마 6개의 상위 채널을 조사했다. 본 매핑만으로 체형 차이가 정규화되거나 모든 검색 비용이 검증되지는 않는다.

`NativeVerified`의 68개가 통과했다. 초기 임시 그래프의 출력 핀 오지정으로 충돌한 실패도 기록에 남겼다. 실제 제작 자산에 저장하기 전 출력 핀의 타입과 연결을 검증하도록 보완했다.

### 무기 복귀 경계의 추가 원인 분리

32회 설정 재로드 뒤 실제 입력 7종/508표본의 활성 montage full-alpha 최대는 주손 0.09945cm·보조손 0.60926cm였고, 동일 PIE 신발 543표본의 최저는 +0.13385cm·관통 0이었다. 그러나 montage 없는 RMB 복귀의 보조손 27.15459cm를 성공에서 제외해 숨기지 않았다. 기존 고빈도 GuidedIK/GripTrace로 RMB 4회/323표본을 다시 측정해 종료 경계의 15.77131/14.16548cm 두 표본을 재현했다.

`TransitionBefore.log`에서 같은 프레임 31441의 두 손 solve/post-alpha contact는 0이었지만, 그 뒤 stopped montage의 늦은 NotifyBegin이 `MotionBegin`을 실행해 ContactRecovery를 취소했다. 무기 위치가 완료 포즈 뒤 바뀐 것이며 source bone/frame·부착 cache 차이나 사지 길이 부족으로 단정하지 않는다.

수정은 기존 `UProject_JAnimNotifyState_WeaponMotion::NotifyBegin`에 두었다. engine montage context의 정확한 실행 ID를 조회해 없는/비활성 인스턴스의 새 lease를 거부한다. 정상 실행·같은 asset 재실행·context-free 기존 sequence/editor 경로와 token 기반 Tick/End는 유지한다. 기존 PrimaryGripAttachment 회귀에는 outgoing pose weight가 남은 stopped 실행, 늦은 Begin, 새 실행·이전 End/없는 ID를 추가했다. 캐릭터별 ABP/리깅·profile·montage 데이터와 공통 상태/예산 소유권은 이 문제 때문에 바꾸지 않았다.

실행 ID 승인 수정 후 direct Editor UBT는 533 actions/358.31초로 통과했다. 새 프로세스 `NativeMotionFinal`의 **68개 회귀가 경고·실패·미실행 0건**이었다. 확장한 PrimaryGripAttachment는 단독과 전체에서 통과했다. 이후 RMB 네 번을 매 프레임 관측한 655표본에서는 full-alpha 최대 주손 0.00875cm·보조손 0.16185cm였고, montage 없는 보조손 38표본의 최대는 약 0.000000554cm였다. 이전 14~27cm의 복귀 표본은 이 반복에서 사라졌다. 실행 일정/관측 빈도가 달라 같은 frame lock-step A/B나 모든 clip 보장으로 부르지 않는다. 원자료는 `TraceContactsEveryFrame_180033.json`, `MotionAdmissionSummary.json`, `EditorMotionFinal.log`다.

최종 저장값 32회의 일반 7종 입력 재검사(`CoherentContacts_180125.json`)는 517표본이었다. full-alpha 주손 평균/최대 0.00126/0.09322cm, 보조손 평균/최대 0.03450/1.63430cm다. 활성 montage 보조손 최대는 0.67990cm였으며, **Q 복귀의 montage 없는 한 표본 1.63430cm도 전체 최대에 포함**했다. 해당 표본은 published goal에도 같은 도달 잔차가 있어 늦은 무기 재시작과 구분한다. 이 경계까지 모든 자세의 정확한 파지를 보장한다고 보고하지 않는다. 동시에 신발 553표본은 최저 +0.14238cm·관통 0이었다(`Landing_180126.json`, `FinalSummary.json`).

새 잔차를 근거로 저장하지 않은 64회/7종·556표본을 비교했지만, 보조손 최대 3.51861cm(T의 release/도달 자세)가 관측되어 일관된 개선을 확인하지 못했다. 64회는 저장하지 않고 기존 32회로 복원했다(`Solver64Comparison.json`). 두 실행은 frame-locked A/B가 아니므로 64가 항상 나쁘다는 결론도 내리지 않는다. 반복 수·stretch·몸체 변형으로 모든 도달 잔차를 감추지 않으며, 이후 무기/체형/원본 동작 검수에서 grip 간격·접촉 curve·회복 자세와 실제 도달 범위를 조정한다. 리깅 결함을 확인한 사례로 바꾸지 않는다.

### 이전 제작 경로의 정리

2026-10-29의 `GreatswordCleanup_20261029` 조사는 당시 패키지 145개 중 선택한 루트에서 105개를 찾았다. 참조가 보이지 않던 후보도 리타깃·LOD 검토·제작·테스트 용도를 따로 조사했다. 이 조사만으로 삭제를 승인하지 않았다. 11월에 사용한 이름과 제작 폴더는 [당시 이관 기록](../../Animation/Authoring/Spellblade_Migration_2026-11-01.md)과 `DesktopWeaponMove_20261129`의 이동 이력으로 구분한다.

12월 교체 시 이전 전용 패키지와 제작용 원본을 정리하고 LOD 검토 맵과 테스트를 전환했다. 같은 이름의 패키지에 다른 메시·동작이 들어갈 수 있으므로 자산 경로와 본 개수만으로 출처를 판단하지 않는다. 재제작에는 [현행 원본과 절차](../../Animation/Authoring/Spellblade_Calista.md#제작-순서)를 따른다.
