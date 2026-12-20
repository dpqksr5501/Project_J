# 플레이어 전투 이펙트의 공통 최적화

## 콘텐츠 브라우저에서 찾기

전투 이펙트의 루트는 `/Game/Effects/ProjectJ/Combat`이다. 아래 개수는 2026-12-20 정리 후 에셋 수다. 기술 하나가 여러 자원을 쓰고 같은 자원을 여러 기술이 공유한다.

| 폴더 | 에셋 | 관리 범위 |
| --- | ---: | --- |
| `Greatsword` | 128 | 대검 전용 `Materials`, `Meshes`, `Particles` |
| `Spellblade` | 88 | `Eclipse` 검기와 파편, `Lunar` 공간 연계, `Dodge` 회피, `Buffs` 지속 버프 |
| `Shared` | 84 | `Trails` 검 궤적, `ForwardSlash` 공통 검기, `SkillDetails` 세부 연출, `Surface` 지면 반응, `Impacts` 피격, `Zap` 번개, `Textures` 공용 텍스처, `Scalability` 나이아가라 예산 |

- 새 직업은 루트 아래에 직업 폴더를 만든다. 두 직업에서 쓰는 자원은 `Shared`에 한 번만 저장한다. 예를 들어 `T_SpellbladeDodgeWakeBreakup`은 대검과 지면 효과도 사용하므로 `Shared/Textures`에 있다. 원본 팩, 판정과 연출 프로필, GameplayCue는 기존 소유 경로에 둔다.
- [메시 제작 함수](../../../Scripts/Authoring/ForwardSlashAssets.py)는 각 효과 폴더의 `Meshes`에 직접 가져온다. 예를 들어 `Spellblade/Eclipse/Meshes`에서 검기를 찾는다. 재제작 전에 기존 메시 경로와 LOD를 확인한다.
- `NS_SeamBreak`와 지면 자원 6개는 [게임 설정](../../../Config/DefaultGame.ini)에서 불러오고 Cook 대상에 포함한다. 직접 참조가 없어도 유지한다. `Shared/Zap/NS_CombatZapBurst`는 [제작용 번개](../../Animation/Authoring/Spellblade_CombatKit.md)다. `Shared/ForwardSlash/Audio`의 음원 4개는 현재 패키지 참조가 없지만 대체본이나 폐기 근거를 확인하지 못해 보존했다.
- 버프 큐가 가리키는 `Spellblade/Buffs/NS_SpellbladeBuffSlash`는 유지했다. 이전 루트의 버프 복사본, Twin2의 소용돌이로 대체된 `SM_ArcTwin2`, 궤적 이미터 제거 후 남은 `M_BladeWakeSmoke`는 제거했다.
- [경로 검사](../../../Scripts/Tests/test_combat_effect_paths.py)로 폴더, 설정과 Cook 경로를 확인한다. 실제 이동 후에는 에디터를 다시 열고 참조가 새 패키지를 가리키는지, 리다이렉터가 남았는지 확인한다. 이번 이동에서는 172개 에셋과 참조 패키지 158개를 저장했다. 300개 모두 새로 불러왔고, 이름 변경과 폐기분을 반영해 레지스트리 참조 1,224건 및 의존성을 대조했다.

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
- 저장본 검사 수치는 프로필 3세트, 공격 241개, 메시 209개, 보조 효과 22개다. 이는 연결 검사 결과이며 200인 동시 표시 성능은 별도 측정한다.

## 직업·전직 추가

1. 플레이어 세트를 `/Game/DataAssetSets/Presentation/` 아래에 두고 프로필에서 원격 예산을 기본으로 사용한다. 경고나 정확한 타이밍이 필요한 신호와 장식용 시스템을 별도로 제작한다.
2. [메시 제작 함수](../../../Scripts/Authoring/CombatEffectLOD.py)는 원본을 보존하고 화면 크기 기준으로 두 단계를 추가한다. 새 검기는 [기존 검기 제작 경로](../../../Scripts/Authoring/ForwardSlashAssets.py)를 사용한다. 대검은 [구간별 제작 함수](../../../Scripts/Authoring/GreatswordBursts.py)에서 파편·볼륨 수와 곡선 샘플을 줄인다. 새 형태는 고유한 UV 시간 코드, 중심선과 양 끝을 유지한 두 단계의 정점과 인덱스를 `bake`에 전달한다. 300삼각형 미만의 소형 메시는 그대로 둔다. 커스텀 LOD를 새로 가져올 때는 전체 에디터의 `-ExecutePythonScript`로 실행한다.
3. 세트 저장 후 [공통 검사](../../../Scripts/Authoring/CombatEffectPolicy.py)를 UE Python으로 실행한다. 기본은 읽기 전용이다. `"-EnablePlugins=CascadeToNiagaraConverter,NiagaraToolsets" -ApplyCombatFX`를 붙이면 프로젝트 소유의 적합한 보조 시스템 중 기존 타입이 없는 것에만 공통 타입을 연결한다. 타사 원본이나 기존 전용 타입은 교체하지 않는다. 등록된 다른 세트에서 주 효과나 반복·지면·소리·예산 예외로 공유되는 시스템은 제외한다. 직접 스폰하는 별도 호출자는 공유 전에 확인한다.
4. 별도 프로세스에서 저장 여부를 다시 검사한다. 현재 대검과 스펠블레이드의 `-KitCheck`에도 검사가 포함되어 있다. 새 제작 스크립트에서는 검증 시 `CombatEffectPolicy.run()`을 호출한다. 기존 보조 시스템을 새로 중요 신호와 공유했거나 큰 메시의 단계가 빠졌으면 제작 단계에서 해결한다.

## 검증 범위

2026-12-20에 저장본의 세 세트에서 공격 등록 194건을 검사했다. 대검 기본 11건, 대검 기술 93건, 스펠블레이드 90건이다. 고유 월드 메시 160개 중 131개가 3단계 LOD이고 300삼각형 미만의 29개는 원본을 유지한다. 나이아가라 시스템은 보호 대상 16개와 공통 타입을 사용하는 보조 14개를 확인했다. 검사에서 변경이 필요한 에셋은 없었다. 목록 개수는 다음 전직이 추가돼도 검증 조건으로 고정하지 않는다.

- 2026-12-20에 UE 5.9 Development Editor에서 전투·연출·스타일·군중 기본값 등 관련 자동 검사 42건을 통과했다. 이펙트 이동 후에는 스킬 구조와 원격 효과 풀 수명까지 포함해 51건을 다시 통과했다. `GameplayWarningLifetime`과 `PresentationRecovery`는 렌더링이 필요하므로 백그라운드 검증에도 `-RenderOffscreen`을 쓴다. `-nullrhi`에서는 두 검사가 제외된다.
- 오프라인 테스트는 `test_combat_effect_lod.py`, `test_greatsword_arts.py`, `test_spellblade_routes.py`, `test_crowd_optimization_defaults.py`를 사용한다. UE의 `ProjectJ.Integrated.GameplayWarningLifetime`은 예산 소진과 경고 수명을 함께 검증한다.
- [지반 뒤집기](GreatswordArts.md#64번-지반-뒤집기)의 자동 전환과 강제 단계를 비교한다. 시야각, 해상도, 화면 크기 배율, 월드 위치 오프셋에 따라 전환 거리가 달라진다.
- 삼각형 감소는 프레임 개선 수치가 아니다. 다인 성능 비교는 [기존 대규모 전투 측정 기준](../../Performance/Reports/ProjectJ_Optimization_2026-12-17.md)을 따른다. 실제 연결 수와 표시 수, 전송 한도와 품질을 고정하고 원격 재생 거절 수, 긴 프레임, CPU·GPU와 교전 지연을 함께 본다.
