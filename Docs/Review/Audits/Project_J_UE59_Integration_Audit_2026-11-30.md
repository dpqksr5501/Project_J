# Project J UE 5.9 Preview 2 통합 감사

2026-11-30 · `5.9` 브랜치 `d1711fb9` 및 이 감사의 워킹트리 변경 · 설치 엔진 CL 60738873. 엔진 전환 범위 `c29fe2e5..d1711fb9`의 변경과 전투, 네트워크, 월드, 온라인 저장의 현재 소비 경로를 확인했다. 이전 감사의 적용 조건과 결과는 [프로젝트 맥락](../../Overview/ProjectContext.md)과 [Phase A~D 감사](../../Architecture/Planning/Project_J_PhaseAD_Codex_Audit_2026-11-25.md)에 있다. 이번 감사는 담당 모듈과 위험 경계를 표본 검토했다.

Preview 2의 추가 실행은 [2026-12-01 로컬 후속](#2026-12-01-로컬-후속)에 기록했다. 현재 개발 엔진과 공개 반영의 기준은 아래 정식판 전환을 따른다.

## 2026-12-11 정식판 전환

공개 통합은 UE 5.9.0 정식판 (CL 61469031)에서 검증한 원격 `5.9`의 게임 코드와 설정을 기준으로 한다. 이전 공개 `main`의 UE 5.8 기준점은 `c29fe2e5`다. 운영 데이터를 복구하거나 엔진을 되돌릴 때는 이전 커밋, 그에 맞는 엔진 및 클라이언트·서버 빌드, 확인된 데이터 백업을 함께 사용한다. [Epic 정식 릴리스](https://forums.unrealengine.com/t/unreal-engine-5-9-released/2880274) · [프로젝트 업그레이드 안내](https://dev.epicgames.com/documentation/unreal-engine/updating-projects-to-newer-versions-of-unreal-engine)

- Winger의 Run/Sprint Blend Space 제작은 정식판의 `UBlendSpaceController`를 사용한다. 에디터 게임 월드의 지상 Pose Search는 비동기 인덱스 준비 뒤 선택을 시작한다. [Winger 제작 코드](../../../Source/Project_JCharacterEditor/Private/Authoring/Project_JAssetMigrationLibrary.Retarget.cpp) · [로코모션 구조](../../Animation/Architecture/Player_Locomotion_Architecture.md)
- 엔진 설치본에는 Mover의 새 이동 효과 오버로드 등 API 차이가 있다. 공개 후보는 Preview 2 (CL 60738873) 기반의 프로젝트 Mover·NetworkPrediction을 함께 컴파일한다. 정식판의 순정 플러그인으로 교체할 때는 프로젝트 롤백·시계·Iris 변경을 다시 대조하고 접속 수명까지 검증한다. [Mover 패치](../../../Plugins/Mover/PROJECT_J_PATCH.md) · [NetworkPrediction 패치](../../../Plugins/NetworkPrediction/PROJECT_J_PATCH.md) · [Epic 5.9 변경 내역](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-5-9-release-notes)
- Fab과 Semantic Search는 Editor 전용 선택 플러그인이다. Fab은 엔진과 동일한 빌드의 모듈을 사용하고, Semantic Search 제공자 설정은 에디터 사용자별로 관리한다. [프로젝트 설정](../../../Project_J.uproject)

| 검증 경계 | 결과 |
| --- | --- |
| 공개 통합의 실행 코드·에셋 `8b7f71d6` | Windows Editor 직접 UBT 성공. D3D12 집중 자동화 65건 무경고·무실패, Python 81건 및 문서 검사 통과. 컴파일에는 기존 Pose Search 실험 API 경고 2건이 있었다. 로컬 결과는 중앙 보관소의 `UE59_Publish_PublicEditor.log`, `UE59_Publish_PublicAutomation/index.json`에 있다. |
| 검은맥 광산 및 회피·Zap을 포함한 제작본 `3b11210d` | Windows Editor 직접 UBT 성공. D3D12 집중 자동화 6건에서 던전 목록·입장·복귀, 월드 포털, 부활, 전투 권위, 회피 VFX와 주민을 확인했다. 중앙 보관소의 `UE59_Publish_WorkingEditor.log`, `UE59_Publish_WorkingAutomation/index.json`에 결과가 있다. |
| 광산 포털 후속 수정 | Windows Editor 직접 UBT 성공. 게임 인스턴스가 없는 월드의 포털 입장 거부, 던전 목록·입장·복귀, 부활과 회피 연출을 다룬 D3D12 자동화 4건이 경고·실패 없이 통과했다. 중앙 보관소의 `UE59_Publish_PortalReviewEditor.log`, `UE59_Publish_PortalReviewAutomation/index.json`에 결과가 있다. |
| 같은 엔진에서의 선행 검증 | 별도 후보에서 4개 맵, 3,655개 패키지의 Windows Cook이 오류·경고 없이 통과했다. Iris 객체 수명은 무손실 두 번, 지연·손실 한 번의 로컬 소켓 검증에서 두 클라이언트의 관측 완료와 정상 종료를 확인했다. 이 결과의 소스·바이너리 증거는 `UE59_MainPreparation` 실행에 속한다. |
| 운영 배포와 재접속 | 공개 `5.9`의 배포용 Windows 패키지, 정식판 Linux 전용 서버 패키지, 운영 DB 마이그레이션과 장시간 재접속·부하는 배포 단계의 검증 대상이다. 운영 서버와 클라이언트에는 같은 엔진과 커밋으로 만든 빌드를 사용한다. [Linux 전용 서버와 배포](../../../Infra/deploy/agones/k3s-local-setup.md) |

후속 `5.9` 통합에는 검은맥 광산 맵·보스와 회피·Zap 연출이 포함된다. 광산에서 실서비스로 연결되는 워커 등록과 보상·복귀의 운영 검증은 위 배포 범위를 따른다. [광산의 입장과 복귀](../../Architecture/Blueprints/BP01_Backend_Persistence_Dungeon_FieldBoss.md#검은맥-광산-입장과-복귀) · [공개·제작 에셋 범위](../../../THIRD_PARTY_ASSETS.md#2026-12-11-공개-브랜치와-제작-에셋)

## 수정한 결함

| 경계 | 발생 조건과 조치 |
| --- | --- |
| 무기 외형과 발도/납도 | 장착 위치를 찾기 전에 메시 변형을 교체하므로 소켓을 찾을 수 없으면 칼은 이전 소켓에서 새 모습으로 남았다. 실패 시 마지막 외형을 복원하고, 소켓 구성이 복구되면 기존 갱신에서 같은 무기 액터에 요청을 적용한다. 손 IK와 자동 공격 연출은 실제 적용된 외형 상태를 읽는다. [구현](../../../Source/Project_JCharacter/Private/Components/Project_JWeaponPresentationComponent.cpp) · [저장된 Spellblade 무기 회귀](../../../Source/Project_JCharacter/Private/Tests/Project_JWeaponSkeletalVisualTests.cpp) |
| 주민 원거리 표현 | MassCharacters 전환이 원본 메시의 숨김과 사용자의 틱 요청을 변경했다. 활성 인스턴스가 외부 가시성 변경을 재확인하지 않아 독립 프록시가 남을 수 있었다. 원거리 표현은 원본 메시의 렌더 프록시와 실제 틱만 중지한다. 원본 가시성, 숨김, 틱 또는 소재가 바뀌면 계약에 따라 인스턴스를 해제한다. ABA 등록은 기존 메시가 관리한다. 에디터 UAFMass 복귀 콜백은 한 번만 실행하며 같은 애니메이션 인스턴스와 월드 수명을 확인한다. [구현](../../../Source/Project_JCharacter/Private/Mass/Project_JAmbientCrowdSubsystem.cpp) · [2인 PIE 검사](../../../Scripts/Validation/Validate-AmbientCrowdPIE.py) |
| MCP 반복 호출과 재시작 | Python은 RPC마다 세션을 열고 종료하지 않았다. PowerShell은 에디터 재시작으로 무효화된 ID를 파일에서 다시 읽었다. 두 진입점을 같은 루프백 클라이언트에 연결하고, 프로토콜 협상 → 초기화 알림 → 1회 호출 → HTTP `DELETE`로 세션을 관리한다. 결과가 불분명한 작업도 자동 재시도하지 않는다. [클라이언트](../../../Scripts/Editor/World-MCP.py) · [도구 회귀](../../../Scripts/Tests/test_source_audit_tools.py) |
| 전투 측정의 MCP 포트 충돌 | Editor 실행 파일의 `-server`와 `-game`도 편집기 설정대로 MCP 서버를 시작했다. 첫 24인 실행에서 서버와 클라이언트 생성기가 같은 8000 포트를 요청해 생성기에서 바인딩 오류가 기록됐다. 루프백·분리 호스트 및 같은 Editor 실행 경로를 쓰는 네트워크·던전·백엔드 러너는 실행 인수로 MCP 자동 시작을 끈다. [루프백 러너](../../../Scripts/Validation/Run-LoopbackCohort.ps1) · [분리 호스트 러너](../../../Scripts/Validation/Run-SplitHostCohort.ps1) · [던전 러너](../../../Scripts/Validation/Run-LocalDungeonTravel.ps1) |
| 에디터 도구의 Game 의존성 | 이전 5.9 Windows Stage의 UFS에 `AIAssistant`, `EditorToolset`, `AutomationTestToolset`, `ToolsetRegistry`의 descriptor와 Registry 데이터 7개가 포함됐다. 직접 활성화한 제작 플러그인 세 개의 대상을 Editor로 제한했다. 새 Game 영수증과 Stage에서 네 descriptor가 빠졌다. 엔진 Editor 모듈의 Cook 규칙이 생성 데이터 7개를 여전히 추가한다. 프로젝트의 플러그인 폴더 제외를 시도했을 때 `AssetReferenceRestrictions`가 같은 경로의 도메인 중복을 보고해 제외 설정을 되돌렸다. [프로젝트 설정](../../../Project_J.uproject) |
| CommonUI 재진입 회귀 | 5.9 CommonUI는 컨트롤러 연결 시 월드의 컨트롤러 목록에서 Enhanced Input을 찾아 입력 모드 태그를 적용한다. 기존 테스트는 월드의 액터 초기화 전에 컨트롤러를 연결했다. 테스트에서 월드를 준비하고 컨트롤러가 등록된 뒤 플레이어를 연결한다. 종료·재진입 후 모델 폐기와 재생성 검사를 실행한다. [UI 회귀](../../../Source/Project_J/Private/Tests/Project_JReauditDataContractsTests.cpp) |
| 보조 물리 검증 | 순간이동을 넣는 두 회귀에서 본 리비전이 포즈 완료와 함께 바뀐다고 가정했다. 5.9는 리비전을 모션 벡터 리셋에도 사용한다. 각 틱에서 두 메시의 본 포즈 완료 델리게이트를 세도록 바꿨다. LOD·물리 활성과 900개 포즈 비교를 같은 조건으로 실행한다. [당시 물리 회귀](https://github.com/dpqksr5501/Project_J/blob/1f4364fc720237ba909ba4a3a752c4f22de0ffcb/Source/Project_J/Testing/Project_JSecondaryPhysicsRuntime.cpp) |
| 서버 배포 안내 | 현재 5.9 프로젝트에 5.8 소스를 지정하던 안내를 엔진 판본 확인과 직접 `Project_JServer` 빌드 순서로 갱신했다. [Linux 전용 서버 안내](../../../Infra/deploy/agones/k3s-local-setup.md) |

## 영역별 판단과 우선순위

| 영역 | 확인한 경로와 후속 검증 |
| --- | --- |
| **P1 · 실제 다인 전투와 운영 정원** | 이번 5.9 실행은 Iris Spellblade 24명에서 권위 공격·피해 수신·정상 종료를 확인했다. 서버가 보고한 입장 한도는 **127**이다. 100~200인의 운영 판단에는 소스 엔진 슬롯 설정, 서버와 생성기 호스트 분리, 반복 교전과 보상 저장, 실제 렌더 클라이언트가 필요하다. [이전 5.8.4 비교 기준과 배포 근거](../../Architecture/Planning/Project_J_PhaseAD_Codex_Audit_2026-11-25.md#후속-조치-및-로컬-운영-재검증) |
| **P1 · 월드 스트리밍과 경로 복구** | 5.8.4에서는 MainWorld 572m 비행의 Landscape PSO ensure와 최대 702.46ms 프레임을 확인했고, 호환 처리 후 578m 경로 3회에서 최대 13.71~16.94ms를 기록했다. 5.9에서는 엔진 수정에 맞춰 해당 호환 코드가 빌드에서 제외된다. 이번 5.9 패키지에서 같은 경로를 세 번 통과했고 최대 13.27~14.19ms, 50ms 초과 0회를 관측했다. 다른 비행 경로·스트리밍 해제와 최초 내비게이션 쿼리 성능은 별도 조건이다. [이전 재현과 조치](../../Architecture/Planning/Project_J_PhaseAD_Codex_Audit_2026-11-25.md#제작런타임-적용-후속-점검) |
| **P1 · 전투 판정과 애니메이션 경계** | 전용 서버 라이브 소켓은 `GameplayPose`, 검증된 베이크는 `MontageTiming`을 사용한다. 베이크 데이터와 노티파이 창·스켈레탈 소스의 연결을 대조했다. 이전 Spellblade 베이크 근거는 26공격·28창과 실제 `Light01` 2클라이언트다. 대검의 2클라이언트 피해 확정은 이전 시도에서 관측 시간 초과였으며, 물리 래그돌에서 일어나기와 LOD1 이상 캐릭터 외형 품질도 남아 있다. [전투 계약](../../Combat/README.md) · [UAF·대검 검증](../../Animation/Architecture/Player_Locomotion_Architecture.md#마스터-abp의-uaf-평가) |
| **P1 · 패키지·전용 서버·저장 복구** | Win64 Game과 Editor `-server` 실행은 각기 다른 타깃과 실행 경로를 검증한다. Server 타깃은 엔진 지원이 필요하며, Linux SQLite unix VFS가 로드되고 Outbox가 준비된 뒤 입장 가능한지를 실제 컨테이너에서 확인해야 한다. 현재 복구 보장의 경계는 SQLite 커밋이다. 호스트 교체는 영속 볼륨을 포함해 검증해야 한다. [배포 안내](../../../Infra/deploy/agones/k3s-local-setup.md) |
| **P2 · UAF와 군중 프레임** | 기존 5.9 Win64 Development 50·200체 비교의 UAF Blend Stack 호출당 CPU는 9.7~17.1% 감소했다. 200체의 초당 누적 워커 CPU는 배치에 따라 +2.4~3.6%였고, 근거리 동시 공격 단계가 프레임 p95에 영향을 줬다. 실제 접속, 스킨드 메시 LOD, 그림자·의상과 공격의 영향은 같은 장면의 고정 조건과 순서 교환 반복으로 분리한다. [측정 조건과 수치](../../Animation/Architecture/Player_Locomotion_Architecture.md#마스터-abp의-uaf-평가) |
| **P2 · 다인 복제 필터 작업량** | Iris Top-K는 연결별 원격 후보의 결과 수를 제한한다. 각 연결이 후보 전체를 순회하며 소유자·보스·파티·길드 예외는 순위 한도에서 빠진다. 500개 후보의 자동화는 선택과 예외 계약을 검증한다. 100인 이상에서 후보 순회, 예외, 실제 대역폭을 함께 측정해야 공간 인덱스 변경의 필요를 판단할 수 있다. [Iris 필터](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp) · [500후보 회귀](../../../Source/Project_J/Private/Tests/Project_JAAAServerInfraTests.cpp) |
| **P2 · 예측 롤백 통지** | Preview 2 Mover의 동기 `DispatchPendingSimulationEvents()`는 NetworkPrediction 롤백 전후의 동일한 시뮬레이션 이벤트를 중복 발행할 수 있다고 엔진 코드에 명시돼 있다. 프로젝트 플레이어의 점프·착지 이벤트는 별도의 복제 시퀀스에서 소비한다. Mover 원본 델리게이트를 직접 구독하는 BP의 영향은 미확인이다. [Mover 이벤트 처리](../../../Plugins/Mover/Source/Mover/Private/MoverComponent.cpp) · [프로젝트 착지 수명](../../../Source/Project_JCharacter/Private/Movement/Project_JMoverPawn.cpp) |
| **P2 · 제작 도구 실패 복구** | UAF 라이더/직업 제작 도구는 그래프 핀 포인터를 편집 후 컴파일과 저장을 거쳐 복구 때 사용한다. 재구성으로 핀이 교체되는 실패 조건은 정적 위험이며 재현 근거가 없다. 기존 라이더 CDO 충돌과 UAF 본 인덱스 65535 예외에는 이미 고유 복제 이름, 타입 일치 종료 조건이 적용되어 있다. [UAF 제작 코드](../../../Source/Project_JCharacterEditor/Private/Animation/Project_JUAFSequencePreview.cpp) · [UAF 포즈 평가](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNode_UAFSequenceSample.cpp) |
| **P2 · 엔진 진단 메뉴의 입력 보존** | Preview 2의 `np2.DevMenu`가 숫자 키에 `setbind`를 적용한다. 동일 키·수식어의 기존 디버그 바인딩은 `UPlayerInput::SetBind()`에서 덮어써서 저장한다. 메뉴 종료는 자기 명령을 지우므로 이전 명령은 복원되지 않는다. 기본 게임 입력의 피해는 재현하지 않았다. [NetworkPrediction 진단 메뉴](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Private/NetworkPredictionSettings.cpp) |
| **P2 · 배포 회귀 자동화** | CI는 모듈·Python·SQL·문서 계약을 검사한다. 선택 에셋의 지문과 Cook 승인 PowerShell 모의 검사는 로컬 실행으로 확인했다. 실제 UBT·Cook·패키지 이행과 5.9 전용 서버는 별도 환경이 필요하다. [CI 구성](../../../.github/workflows/mmo-foundation.yml) |
| **온라인 시스템·UI** | 캐릭터 세션, 대기열, 차단, 우편·가방·장비, 퀘스트·던전·보상·재시작 회귀를 확인했다. 이번 SQL 검증은 새 PGlite DB를 사용했다. 운영 Nakama/PostgreSQL 동시성, 서비스 배포, 실제 사용자 HUD와 장시간 재접속은 별도 실행 조건이다. [SQL 하네스](../../../Infra/scripts/check-mmo-commands.mjs) |

## 이번 실행

- 아키텍처 검사에서 8모듈 DAG, 20도메인, 205기능 통과. Python 도구 회귀 81개와 문서 링크 단위 테스트 2개 통과.
- CI와 같은 PGlite 0.3.10을 임시 경로에 받아 registry SHA-512를 확인했다. 새 DB에 현재 마이그레이션을 적용하고 재시작을 포함한 `check-mmo-commands.mjs`를 통과했다.
- 직접 UBT Win64 Development Editor 빌드 성공. 설치된 Fab 모듈의 ToolsetRegistry 의존성 선언 경고와 기존 UBA 세션 폴더의 접근 메시지가 로그에 남았다.
- 첫 전체 D3D12 `ProjectJ` 실행은 597개 중 588개 성공, 경고 동반 성공 6개, 실패 3개였다. 3개 실패는 위 CommonUI 및 보조 물리 테스트에서 발생했다. 새 무기 회귀, 대검 전용 서버 포즈, UAF 라이더 제작을 포함한 나머지 594개가 이 실행에서 통과했다. `Saved/Validation/Continuation_20261014/UE59IntegrationAudit_FullRHI_20261130/index.json`
- 테스트 수명 수정 후 Editor 재빌드 성공. D3D12 집중 재시험에서 CommonUI 재진입, 두 물리 사례와 무기 장착 복구까지 4개가 경고 없이 통과했다. 첫 집중 실행은 이전 UI 경고를 기대하는 검사가 남아 UI만 실패했다. 실제 초기화 순서에서 경고가 사라진 것을 확인하고 그 기대를 제거했다. `Saved/Validation/Continuation_20261014/UE59IntegrationAudit_FixtureFinal_20261130/index.json`
- 실제 로컬 MCP에서 프로토콜 `2025-11-25`와 프로젝트 지침, 12회 도구 조회 및 도구 세트 검색을 확인했다. 이미 닫은 세션 14개에 대한 종료 요청은 서버가 모두 거부했고, 에디터 재시작 후 Python·PowerShell 진입점이 동작했다. 같은 에디터에서 지식 베이스 3건, GameMode Graph DSL과 Chooser 10행을 읽었다. `Saved/Validation/UE59IntegrationAudit_20261130/McpClientFinal.json`
- 5.9의 `Test_MMO_Sandbox`에서 `-server`와 NullRHI ThinClient 생성기를 같은 호스트에서 실행했다. 기본 24인과 군중 한도 8의 24인 실행 모두 권위 타격 24/24, 체력 수신 24/24, 정상 종료 24/24와 위반 0을 기록했다. Burst 월드 틱 처리 p95는 각각 **5.040ms**, **4.046ms**, 33.3ms 초과는 두 번 모두 0이었다. 군중 한도 실행은 서버/생성기 MCP 리스너의 시작·충돌 로그가 없었고, 마지막 필터 패스에서 연결·객체 조합 264쌍을 허용하고 336쌍을 제외했다. 두 실행은 그룹 구성과 한도가 다르다. `Saved/Validation/Continuation_20261014/UE59IntegrationAudit_Field24{,CrowdCap}_20261130/verification.json`
- D3D12 2인 PIE에서 저장된 동일 주민의 근거리 ABP·원거리 MassCharacters 교대, 소재 변경, `SetVisibility`, `SetHiddenInGame`, 외부 틱 요청과 각각의 복귀를 통과했다. 664표본과 두 관찰자의 6개 직접 캡처를 남겼다. 추가 검사에서 12초에 카메라 접근 구간이 되풀이되던 테스트 코드를 수정했고, 캡처를 격리 `-UserDir`의 실제 Saved 경로에 기록했다. `Saved/Validation/UE59IntegrationAudit_20261130/AmbientUserWithCaptures/Saved/Validation/AmbientPIEWithCaptures.json`
- Editor 서버 두 개로 로컬 던전 입장, 연결 끊김, 유예 시간 안 재접속, 원래 위치 복귀와 정상 종료를 확인했다. 테스트 서버와 클라이언트의 MCP 시작·충돌 로그는 0건이다. 이 실행은 Entry 맵의 네이티브 테스트 경로를 사용했다. `Saved/Validation/Continuation_20261014/UE59IntegrationAudit_DungeonTravel_20261130/verification.json`
- Win64 Development Game 직접 UBT 성공. `Project_JServer Win64 Development`는 이 Launcher 배포판이 Server 타깃을 지원하지 않아 컴파일 전에 UBT 코드 6으로 종료했다. `Saved/Validation/UE59IntegrationAudit_20261130/{GameUBT,ServerUBT}.log`
- 최종 선택 에셋 8개와 선언한 입력 13개를 검증했다. 시작 맵, MainWorld, MMO 샌드박스, Entry를 포함한 Win64 Development Cook은 패키지 3,377개, 오류·경고 각 0건이었고 Stage가 성공했다. Game 영수증에서 에디터 도구 플러그인과 런타임 파일이 빠졌으며, Stage에는 엔진의 ToolsetRegistry 생성 패키지 7개가 남았다. `Saved/Validation/Continuation_20261014/UE59IntegrationAudit_StageAccepted_20261130/process.json` · `Saved/Validation/UE59IntegrationAudit_20261130/PackageBoundaryAccepted.json`
- D3D12 1280×720 Development 패키지의 MainWorld 상승·선회·하강 비행에서 576.6~579.3m를 이동했다. 세 실행의 프레임 p99는 11.10~11.27ms였고 최종 패키지는 최대 13.27ms와 스트리밍 미완료 표본 0을 기록했다. 앞선 B 실행에서는 미완료 표본 1개가 있었다. `Saved/Validation/UE59IntegrationAudit_20261130/MainWorldFlight{A,B,Accepted}/flight.json`
- 런타임과 빌드 원자료는 `Saved/Validation/UE59IntegrationAudit_20261130` 및 각 기존 검증 러너의 결과 경로에 기록한다.

공용 ABP는 재생과 상태를 소유하고 UAF는 호환 포즈를 평가한다. Mover와 GAS는 서버 판정에 필요한 상태를 소유한다. NPC의 근거리 ABP와 원거리 표현은 같은 이동 데이터를 소비한다. 엔진 후보의 변경 내역은 [Epic UE 5.9 릴리스 노트](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-5-9-release-notes)를 참조했다.

## 2026-12-01 로컬 후속

### 코드와 검증 도구

| 항목 | 수정 및 확인 |
| --- | --- |
| Mover 롤백 통지 | NetworkPrediction 서비스가 실제 인스턴스의 첫 재생 프레임과 시각을 Mover에 전달한다. 복구 경계에서 이전 미발행 이벤트를 버리고 현재 입력으로 재생성한다. 클라이언트는 예측 64프레임 범위의 이미 발행된 일회성 이벤트를 기억한다. 이동 모드가 실제로 복구되거나 재진입하면 그 전환은 발행된다. 네이티브 회귀에서 미발행 무효 데이터 폐기, 재생 중 새 이벤트, 역전환과 재전환을 확인했다. [Mover 패치 계약](../../../Plugins/Mover/PROJECT_J_PATCH.md) |
| UAF 제작 실패 복구 | 재구성된 엔진 핀을 ID로 찾고 원래 소비자를 복원한다. 제작 명령의 복구 컴파일까지 확인하며, 연결을 복구할 수 없으면 미저장 상태와 구체적인 오류를 남긴다. 라이더 회귀는 저장 실패를 주입해 실제 핀 재구성, 복구, 정상 재실행을 확인했다. 과거 다중 패키지 `InstallUAF*`는 에셋별 저장 경계를 가진다. [현재 제작 명령](../../Animation/Authoring/UAF_Presentation_Authoring.md) |
| NP 개발 HUD 입력 | 첫 로컬 게임 컨트롤러가 개발 메뉴가 열렸을 때만 수식어 없는 숫자 키를 메뉴에 전달한다. 같은 키의 반복·해제 수명을 처리하고 저장 바인딩은 건드리지 않는다. 저장된 프로젝트 컨트롤러 회귀에서 메뉴 열기·선택·닫기, 다른 로컬 컨트롤러, Ctrl 조합, 이전 바인딩과 해제 전달을 확인했다. [NetworkPrediction 패치 계약](../../../Plugins/NetworkPrediction/PROJECT_J_PATCH.md) |
| 에셋 및 Cook CI | 기존 에셋 검사 49개와 Cook 승인 14개가 Windows CI의 PowerShell 단계에서 실행된다. 두 검사 모두 로컬에서 통과했다. 실행은 엔진과 LFS 데이터 없이 모의 네이티브 종료 코드, 영수증 및 변경된 입력의 거부를 확인한다. [CI 구성](../../../.github/workflows/mmo-foundation.yml) |

### 로컬 런타임 관측

| 항목 | 결과 |
| --- | --- |
| 대검 라이브 소켓 | 두 개의 실제 Iris 루프백 연결로 각각 저장된 `BP_Greatsword`와 기본 대검을 장착했다. 두 소유자가 평소 LMB1로 공격해 권위 GAS 체력이 25,000 → 24,990 → 24,980으로 줄었다. 두 클라이언트가 복제 체력을 받고 정상 종료했다. 서버 입력 단계부터 타격 창까지 701.03~702.12ms, 피해 확정부터 체력 수신까지 3.15~3.16ms였다. `Saved/Validation/Continuation_20261014/UE59GreatswordLiveSockets_20261201/verification.json` |
| 전신 래그돌과 기상 | 마스터 ABP의 공중·지상 래그돌 포즈 분기와 기존 보조 물리 회귀를 확인했다. 게임에서 전신 물리를 시작하고 포즈를 보존하며 기상 후 캡슐·Mover에 제어를 돌려주는 경로를 찾지 못했다. 부착 의상·머리카락 물리 회귀는 통과했다. 전신 진입과 기상은 미검증으로 남긴다. [런타임 상태 발행](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp) |
| 스펠블레이드 몸체 LOD | D3D12 PIE에서 보이는 `Body`를 0 → 1 → 2 → 0으로 바꾸고 걷는 중 발도·납도를 반복했다. 두 실행의 3,120표본씩으로 손/발 본 좌표와 발 움직임, 같은 무기의 소켓 전환을 기록했다. 첫 실행의 안정 구간에서 발 간격 변화는 약 81.6~82.9cm, 발도 손잡이 접촉 오차는 두 번 모두 0.001cm 미만이었다. 현재 숨은 `Leader`와 `Hand`/`Foot` 모델은 LOD0만 제작돼 있어 몸체 LOD1/2 동안 LOD0 손발의 추종을 확인했다. [몸체 검사](../../../Scripts/Validation/Validate-SpellbladeBodyLOD.py) · `Saved/Validation/Continuation_20261014/UE59LocalPortable_20261201-Body/BodyLOD.json` |
| 대체 월드 경로 | D3D12 Editor 게임 모드에서 RidgeRoute03 포털, 지상 교량 5,933~6,370표본의 지면 검출 누락 0, 비행, 원본 언로드 후 프록시 표시, 원본 재진입을 두 번 확인했다. 표현 전환 3,789~4,132표본 중 양쪽 모두 최근 렌더링 기록이 없던 표본은 두 실행에 각각 2개였다. 현재 수락한 패키지에는 RidgeRoute 맵이 없으며, 이 경로는 Editor 실행 결과다. `Saved/Validation/Continuation_20261014/UE59LocalPortable_20261201-Ridge/Run.log` |
| 첫 내비게이션 | 저장된 Recast가 있는 `Lvl_ThirdPerson`을 두 새 PIE에서 실행했다. PIE 요청부터 준비 관측까지 147.71~157.43ms, 처음 307.35cm 완전 경로 쿼리는 0.08~0.86ms, 같은 경로의 후속 쿼리는 0.01~0.02ms였다. 시간에는 Python/Blueprint 호출이 포함되며 OS 캐시나 다른 액터의 내부 쿼리는 제어하지 않았다. RidgeRoute에는 이 측정의 저장 Recast 조건이 없다. `Saved/Validation/UE59IntegrationAudit_20261130/UE59LocalNavigation_20261201.json` · `Saved/Validation/Continuation_20261014/UE59LocalPortable_20261201-Navigation/Navigation.json` |
| 장시간 재접속 | 목적지에서 로그아웃을 기록한 뒤 **120.009초**에 원래 인스턴스용 재접속 티켓을 발행했다. 새 클라이언트 입장, 보상 청구 경로, 출발 위치 복귀와 네 프로세스의 종료 코드 0을 확인했다. 기본 유예 180초와 티켓 수명 60초를 사용했다. 두 Editor 서버의 로컬 던전이며 외부 인증, 호스트 재시작, 유예 만료 경계는 별도다. [러너](../../../Scripts/Validation/Run-LocalDungeonTravel.ps1) · `Saved/Validation/Continuation_20261014/UE59LocalDungeonReconnect120_20261201/verification.json` |
| 실제 파티 HUD | Iris 2클라이언트의 생산 HUD에서 입장, 체력 갱신, 탈퇴·재합류, 오프라인 6행과 접속 종료를 통과했다. 960×540 캡처에서 파티장 80%, 멤버 60%, 연결 정보 없는 나머지 6행을 확인했다. 상대의 비공개 파티 목록 행은 0이었다. 기본 군중 필터는 거리 밖 같은 파티원의 Pawn을 복제하며, 파티를 떠나면 다시 거리 제한이 적용됐다. 기존 테스트의 초기 배치를 교정했고 `-PartyGridReference`에서도 먼 Pawn이 없는 상태로 같은 HUD 계약과 캡처를 통과했다. [러너](../../../Scripts/Validation/Measure-Network.ps1) · `Saved/Validation/GroupD_20260910/UE59LocalParty{HUDDefault,Grid}_20261201/verification.json` |

### 50체 근거리 렌더링

기존 11월 30일 Win64 Development 패키지 한 개를 고정했다. Ryzen 7 9800X3D와 RX 9070 XT, 1280×720 D3D12 오프스크린, 로컬 50체 Dense/Strafe다. 같은 공격 단계의 2.0~4.4초에 실제 몽타주 50개와 해상도·에셋이 일치하는 표본을 집계했다. 첫 캡처가 요청된 프레임은 제외했다.

| 조건 | 공격 프레임 중앙값 / p95 (ms) | 관측 |
| --- | --- | --- |
| UAF 3, 동적 그림자/천 켬 | 41.87 / 45.01 | 몸체 50, 의상 파트 500, 등록된 천 시뮬레이션 50 |
| UAF 0 | 44.44 / 50.63 | 몸체와 천 수가 동일했다. 각 조건의 1회 실행이므로 고정 컷 또는 병렬 CPU 개선율로 해석하지 않는다. |
| 천 시뮬레이션 끔 | 6.54 / 9.70 | 몸체 50과 의상 파트 500은 동일하다. 로컬로 구성한 모든 천 물리를 끄는 실험이며 원거리 정책과 의상 메시 렌더링 비용은 별도다. |
| 동적 그림자 끔 | 40.95 / 45.71 | 최근 렌더링 계측 중앙값이 45체로 줄어 50체 품질 게이트가 실패했다. 동일 품질 비용 비교에서는 제외한다. |
| 방향광 VSM SMRT 광선 8 → 0 | 43.00 / 49.65 | 동적 그림자, 몸체 50, 의상 파트 500과 천 시뮬레이션 50을 유지했다. GPU 중앙값 3.69 → 3.70ms로 이 실행에서 이득은 관측되지 않았다. |

같은 트레이스의 전체 수집 구간에서 UAF 0 → 3의 `ProjectJ_UAF_StackEvaluate` 호출 평균은 0.119 → 0.104ms였으며 호출 수는 6,099 → 6,029회였다. `FParallelAnimationEvaluationTask` 전체 누적 시간은 8.29 → 8.35초였다. UAF 3에서 같은 단계의 50개 공격 중 게임 스레드 중앙값은 15.35ms, 몽타주가 끝난 5.0~7.0초에는 12.86ms였다. 같은 구간의 총 프레임 중앙값은 41.87ms와 43.33ms였다. 게임 스레드 작업 증가가 관측됐고, 전체 프레임의 독립적인 공격 비용은 이 구간 비교로 확정할 수 없다. 기본 렌더링과 품질 설정은 그대로 사용한다. `Saved/Validation/UE59IntegrationAudit_20261130/LocalCrowdSummary_20261201.json` · `Saved/Validation/WholeProjectAudit_20261013/UE59LocalCrowd{Baseline,NoUAF,NoCloth}_20261201/LocalCostTimers.csv`

### 같은 체크아웃에서 재실행

PowerShell 7.4 이상에서 `Scripts/Validation/Run-LocalVisualChecks.ps1 -RunName <새-실행명>`으로 월드·내비게이션·몸체를 각각 격리 실행할 수 있다. 시각 검사 러너의 엔진 선택 순서는 `-UnrealEditor`, `-EngineRoot`, `PROJECT_J_ENGINE_ROOT`, 기본 설치 위치다. 대검과 던전 러너도 `-UnrealEditor`를 지원한다. 프로젝트 루트는 스크립트 상대 경로로 찾고 사용자 데이터는 체크아웃별 OS Temp에 격리한다. 작업 레벨·에셋을 저장하지 않고, 로그와 JSON은 `Saved/Validation`에 기록한다. 런타임 검증에는 UE 5.9 설치와 정상 LFS 에셋이 필요하다. [시각 검사 러너](../../../Scripts/Validation/Run-LocalVisualChecks.ps1) · [전투 러너](../../../Scripts/Validation/Run-LoopbackCohort.ps1) · [던전 러너](../../../Scripts/Validation/Run-LocalDungeonTravel.ps1)

- 최종 Win64 Development Editor와 Game 직접 UBT가 성공했다. Editor에서 기존 Fab 의존성 선언 경고가 남았다. `Saved/Validation/Continuation_20261014/UE59LocalFollowup_{EditorRoster,Game}_20261201/process.json`
- 최종 D3D12 집중 자동화 20개가 경고 없이 통과했다. 에셋/Cook PowerShell 63개와 Python 도구 회귀 81개가 통과했다. `Saved/Validation/Continuation_20261014/UE59LocalFollowup_FinalRHI_20261201/index.json`

### 추가 로컬 회귀와 원격 망토

- 던전 재접속의 180초 경계를 합성 시계로 고정했다. 직전에 발급한 티켓의 유효 기간도 최초 로그아웃 기준으로 제한된다. 중복 로그아웃은 유예를 연장하지 않으며 만료 시점부터 재발급과 입장이 거부된다. Mover는 같은 프레임을 두 번 복구해도 이미 발행한 착지를 중복 재생하지 않고, 재계산 중 발견한 새 연출은 한 번 발행한다. 두 회귀는 NullRHI로 통과했고, D3D12 의상 회귀 3개와 함께 다시 통과했다. `Saved/Validation/Continuation_20261014/UE59RemoteCape_{CoreContracts,FinalRHI}_20261201/index.json`
- 직접 UBT 빌드와 자동화 러너는 새 PC에서 `-EngineRoot` 또는 `PROJECT_J_ENGINE_ROOT` 설정으로 같은 명령을 사용할 수 있다. 공백과 대괄호가 있는 엔진 경로, 우선순위, 엔진 실행 파일 누락을 모의 파일로 확인한 8개 검사를 Windows CI에 연결했다. 이 검사는 엔진·LFS·로컬 에셋에 접근하지 않는다. [러너 안내](../../../Scripts/Audit/README.md) · [경로 검사](../../../Scripts/Tests/Test-ContinuationEnginePaths.ps1)
- 화면의 원격 스펠블레이드 망토는 일반 Effects 품질 0~3에서 천을 페이드아웃한 후 기존 망토 본으로 이동 흔들림을 표현한다. 같은 깊이의 회전을 재사용해 본 모션 함수 호출당 비용도 줄였다. 비교에서 근거리 몸체는 LOD0이고 소유 망토의 천 물리가 활성 상태였다. 6연결 Iris 루프백과 50체 렌더링 비교는 [원격 망토 성능 기록](../../Performance/README.md#스펠블레이드-원격-망토의-본-기반-경량-모션--2026-12-01)에 있다.
- 이 변경을 포함한 Win64 Development Editor와 Game 직접 UBT 빌드가 종료 코드 0으로 끝났다. 성능 수치는 D3D12 Editor 런타임의 것이다. `Saved/Validation/Continuation_20261014/UE59RemoteCape_{FinalEditor,FinalGame}_20261201/process.json`
