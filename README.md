# Project J

> [!WARNING]
> **외부 에셋을 가져가려면 먼저 이용 권한을 확인하세요.** 학생과 개인 개발자 모두 이 프로젝트의 코드와 문서를 보며 공부하실 수 있습니다. 직접 구현한 소스코드는 [MIT 라이선스](LICENSE)를 따릅니다.
>
> 캐릭터 모델·애니메이션·텍스처·음향 등 외부 에셋은 각 권리자의 조건을 따릅니다. 권한 없이 다른 프로젝트에 복사하거나 과제·공모전·판매용 게임에 포함하거나 재배포하면 라이선스 위반 또는 저작권 침해가 될 수 있습니다. 개인 학습용이라도 해당 에셋의 조건을 확인하세요. [출처와 이용 조건 확인하기](THIRD_PARTY_ASSETS.md)
>
> **칼리스타 모델과 의상**은 Ida Faber의 [Dark Knight Girl Calista](https://www.cgtrader.com/3d-models/character/woman/dark-knight-girl-calista-game-ready)에서 가져왔습니다. 이 저장소는 해당 에셋에 대한 이용권을 부여하지 않습니다. [CGTrader 이용 조건](https://www.cgtrader.com/pages/terms-and-conditions)을 확인하고 필요한 권한을 별도로 확보하세요.
>
> **Third-party assets are excluded from the project's MIT license.** Access to this repository does not grant permission to reuse or redistribute those assets. See [third-party credits and terms](THIRD_PARTY_ASSETS.md).

**Unreal Engine 5.9.0 · C++ · 개인 개발 3인칭 액션 MMORPG 프로토타입**

Project J는 온라인 액션 게임의 이동·전투·네트워크 시스템을 C++로 개발하는 개인 프로젝트입니다. GAS를 이용한 서버 권위형 전투, Mover 이동, Motion Matching 기반 포즈 검색, Mass와 비동기 처리를 실제 캐릭터 플레이에 연결하고 있습니다.

스펠블레이드와 대검의 이동·전투, 장비 시스템을 개발하며, MMORPG에 필요한 저장·월드·서버 간 상태 전달 구조를 확장하고 있습니다. 개인 학습·기술 연구·포트폴리오가 목적이며 현재 수익화 계획은 없습니다. 운영 인증·분산 서버·대규모 동시 접속은 후속 개발 범위입니다.

[게임플레이](#게임플레이-영상) · [핵심 구현](#핵심-구현) · [성능 자료](#성능) · [빌드](#빌드와-실행) · [에셋·라이선스](#저작권과-라이선스) · [문서 목차](Docs/README.md)

MainWorld B01에는 서버 권위 전투와 개인 보상을 연결했습니다. 로컬 UE·Nakama·PostgreSQL에서는 로그인, 우편, 퀘스트 보상, 차단·해제와 던전 왕복을 검증했습니다. 일반 변경은 모듈 계약·도구 회귀·문서 검사로 확인하고, Cook과 패키징은 패키지에서만 확인할 문제가 있을 때 수행합니다. [구현 현황과 실측 범위](Docs/Architecture/Planning/Project_J_PhaseAD_Codex_Audit_2026-11-25.md#제작런타임-적용-후속-점검)

## 게임플레이 영상

[![스펠블레이드의 교차 베기와 나이트폴, 대검의 횡베기와 지면 강타](Docs/Media/ProjectJ_Combat.webp)](https://media.githubusercontent.com/media/dpqksr5501/Project_J/main/Docs/Media/ProjectJ_Combat.mp4)

[▶ 전투 콤보 영상 보기](https://media.githubusercontent.com/media/dpqksr5501/Project_J/main/Docs/Media/ProjectJ_Combat.mp4) · [MP4 파일](Docs/Media/ProjectJ_Combat.mp4) · 49초 · 720p 60fps · 무음

- **00:00 스펠블레이드** — 네 방향으로 이동하며 베고, 교차 공격에서 연타와 나이트폴 폭발까지 이어지는 8개 연계를 보여줍니다.
- **00:33 대검** — 횡베기와 도약, 지면 강타를 조합한 4개 연계를 보여줍니다.

2026-12-21에 [`de45678e`](https://github.com/dpqksr5501/Project_J/commit/de45678ed38fd9219351f3695a88c2b7de6cb365)에서 촬영했습니다. UE 5.9 에디터의 테스트 지형에서 입력을 자동 재생한 장면입니다. 왼쪽 위에 현재 입력이 강조됩니다. [이전 개발 영상 · YouTube](https://youtu.be/lvEs-VPWUss)

## 핵심 구현

| 영역 | 엔진 기반 | 프로젝트에서 구현·확장한 부분 |
| --- | --- | --- |
| 전투·스킬 | GAS, Gameplay Tags, Montage | InputTag 입력, 공격 정의·콤보, 서버 권위 판정과 능력 부여·해제. [전투 구조](Docs/Combat/Architecture/Combat_Animation_System.md) |
| 장비·인벤토리 | PlayerState, Actor, FastArray | PlayerState의 ASC·인벤토리·장비 소유, Character 표현 분리, 소유자 전용 데이터와 공개 장비 상태 복제. [런타임 구조](Docs/Architecture/Runtime/README.md) |
| 이동·애니메이션 | Mover/NetworkPrediction, PoseSearch, Chooser, BlendStack, UAF | C++ 이동 상태·포즈 후보 계산, 공용 ABP의 재생과 호환 포즈의 UAF 평가, 몸체별 직접 재생/리타깃, 손 접촉 IK와 원격 표현. [로코모션 구조](Docs/Animation/Architecture/Player_Locomotion_Architecture.md) |
| NPC·병렬 처리 | UE::Tasks, ParallelFor, Mass, 비동기 Navigation | 판단 주기 분산, 값 스냅샷과 작업 상한, 늦은 결과의 취소·세대 검사, Mass 이동 인계와 Character 복귀. [설계·측정](Docs/Benchmarks/SystemsModernization.md) |
| 표현 비용 관리 | Animation Budget, Chaos Cloth, Niagara, LOD, PSO precache | 원격 표현 생성 분산, 전투 포즈 보호, 원격 Cloth 예산, 이펙트 생성 풀과 PSO 구성 보완. [성능 자료](Docs/Performance/README.md) |
| MMORPG 확장 | SQLiteCore, AssetManager, 네트워크 복제 | 요청 ID·handover 계약, 개발 단독 실행의 성장·퀘스트·소유물 저장, 커밋·복구·구버전 이관. [현재 범위](Docs/Review/Audits/Project_J_MMO_Architecture_Readiness_2026-11-04.md) |

스펠블레이드의 몸체·전투 대기·발도·공격은 [칼리스타 제작과 검증](Docs/Animation/Authoring/Spellblade_Calista.md)에서 확인합니다. [직업·장비 ID 호환](Docs/Animation/Authoring/Spellblade_Migration_2026-11-01.md)을 유지합니다.

## 기술 스택과 구조

게임플레이의 권한·상태·복제·작업 수명은 C++에서 관리하고, Blueprint·AnimBP·Data Asset으로 에셋 조합과 표현·튜닝을 구성합니다. 이동은 Mover, 포즈 선택은 C++ 상태와 PoseSearch/Chooser, 전투 재생은 GAS·Montage로 역할을 나눕니다. 네트워크에는 Iris/FastArray를 사용합니다.

```mermaid
flowchart TD
    S["GT: 게임 상태 읽기"] --> V["값 스냅샷 · 요청 세대"]
    V --> Q["작업 수·대기열 제한"]
    Q --> W["Worker: 값 계산"]
    W --> C["GT: 완료 수집"]
    C --> G{"Owner · 세대 · 취소 검사"}
    G -->|유효| A["게임 상태에 반영"]
    G -->|만료| X["결과 폐기"]
```

직접 제출하는 작업은 위 흐름을 따릅니다. Navigation·에셋 로딩·애니메이션은 엔진의 비동기 실행 경로를 사용하며, Mass는 스냅샷과 grid를 만든 뒤 chunk 계산·join·GT 적용으로 처리합니다. 현재 Mass 연동은 Character·ASC·장비를 유지하는 구조입니다.

[모듈·소유권](Docs/Overview/ProjectContext.md) · [비동기 처리 상세](Docs/Performance/Architecture/PerformanceOptimizationFoundation.md#gameplay-async-contract) · [애니메이션](Docs/Animation/README.md) · [네트워크](Docs/Networking/README.md)

## 성능

기존 보고서에서 대표 결과를 골랐습니다. 각 행은 별도 실험이며 측정 조건·지표가 다른 결과를 합산하지 않습니다.

| 실험 | 같은 실험 안의 Before → After | 조건·상세 자료 |
| --- | --- | --- |
| Cloth 예산 · 2026-10-26 | 이동 평균 Frame **1,827.67 → 63.09 ms**, 동시 공격 **2,123.51 → 79.75 ms** | 200개 캐릭터, 동일 바이너리 교대 4회. 망토 200개 시뮬레이션·로컬 품질 유지. [보고서](Docs/Performance/Reports/ProjectJ_Cloth_Budget_200_2026-10-25.md) |
| Mover 정책 복구 · 2026-10-22 | 이동·반전 평균 Frame **21.05 → 19.42 ms** | 200개 몸체, 같은 바이너리 ABBA. 동시 공격 30.10 → 30.08 ms는 개선 미확정. [보고서](Docs/Performance/Reports/ProjectJ_Mover_200_2026-10-22.md) |
| Mass 이동·간격 계산 · 2026-09-10 | CPU 구간 p95 **0.6342 → 0.2409 ms** | 2,048 moving agents의 직렬/병렬 계산 비교. [환경·원자료](Docs/Benchmarks/SystemsModernization.md#1-mass-이동과-간격-계산) |
| 네트워크 관심 영역 · 2026-09-10 | aggregate **18,786 → 13,223 B/s** | NPC 100개 + client 2개, AllRelevant/Spatial 비교. [벤치마크](Docs/Benchmarks/SystemsModernization.md) |

Cloth 실험은 D3D12 1280×720 Epic, producer 200개·표시 파츠 2,000개·Nanite 1,400개 조건이며 **실제 원격 연결은 0개**입니다. 원격 표현 199개에만 예산을 적용했고, 60FPS를 달성한 결과는 아닙니다. GPU 시간은 이동 6.40 → 9.97 ms·공격 9.61 → 10.16 ms로 증가했으며 초기 일괄 생성 지연도 남았습니다. 이후 별도 스모크의 이동 61.78/62.51 ms·공격 96.51/80.11 ms는 교대 평균에 포함하지 않았습니다.

[2026-12-16 성능 기준선](Docs/Performance/README.md#2026-12-16--현재-최적화-기준선기본-설정남은-병목)과 [애니메이션 예측·보간 보고서](Docs/Performance/Reports/ProjectJ_Forecast_2026-12-16.md)에 현재 채택된 최적화(직접 몸체, UAF 3, 밀집 평가 우선순위 자동 전환, 이동 모드별 예측 입력 단일화·지상 보간 최적화, 공간 스냅샷 비트맵 중복 제거, PushModel/Iris 무손실 차분), 기각된 실험과 남은 병목을 정리했습니다. 온라인 구성은 실시간 프로토콜 27과 SQL 036까지를 기준으로 하며, 설치 엔진 기준 단일 전장 정원은 127명입니다. 200인 혼합 전투(D3D12 1080p, 효과 3, 루프백 2클라이언트+AI 198+NPC 32+FX 128+) 기준선 3쌍 평균은 21.243ms / P95 24.818ms이며, 60fps 및 전원 수신 250ms 이내 상시 유지는 미달입니다.

**200개 캐릭터 시험은 200명 동시 접속 검증이 아닙니다.** Frame 경과시간·CPU 구간·worker 누적 시간·GPU 시간·FPS를 구분하며, Mover 전환 자체의 성능 증감도 별도 미측정입니다. LOD·Niagara·PSO와 검증 조건은 [성능 목차](Docs/Performance/README.md), [벤치마크·CSV/JSON](Docs/Benchmarks/SystemsModernization.md), [원자료 보관소](Archives/Validation/README.md)에 있습니다.

## 개발 상태

| 상태 | 내용 |
| --- | --- |
| 구현된 기반 | 이동·근접 전투, 장비/인벤토리 복제, 애니메이션·표현 예산, 개발 단독 실행의 성장·퀘스트·소유물 저장과 복구 |
| 개선 중 | 콘텐츠별 이동·전투 품질, 원격 표현과 군중 비용, VFX/PSO, 외부 에셋의 출처·배포 조건 확인 |
| 월드 제작 보류 | 시작 권역 8×8km 공간 블록아웃. 시각 품질과 실제 게임플레이 연결은 [월드 인수인계](Docs/World/WORLD_HANDOFF_2026-10-18.md)·[상태표](Docs/WorldGen/03_IMPLEMENTATION_STATUS.md) 참고 |
| 후속 목표 | 운영 인증/Gateway, 실제 존·채널 이전, 지속적인 사회·경제 서비스, 실제 연결 수·장시간 부하 검증 |

구체적인 구현·보류 범위는 [프로젝트 맥락](Docs/Overview/ProjectContext.md)과 [현재 아키텍처 범위](Docs/Review/Audits/Project_J_MMO_Architecture_Readiness_2026-11-04.md)를 따릅니다. 현재 합의한 필수 기반 작업은 마감했으며, 실제 운영 서비스 연동과 콘텐츠 규모의 성능·품질 검증은 후속 범위입니다. [구현·검증 기록](Docs/Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)에서 실제 실행 결과와 보류 항목을 구분합니다.

## 빌드와 실행

Unreal Engine **5.9.0 정식판 (CL 61469031)**, Win64 C++ 도구 체인과 Windows SDK, **Git LFS**가 필요합니다. [.vsconfig](.vsconfig)와 [Project_J.uproject](Project_J.uproject)에 도구·플러그인 구성이 있습니다. 프로젝트가 우선 로드하는 [Mover](Plugins/Mover/PROJECT_J_PATCH.md)와 [NetworkPrediction](Plugins/NetworkPrediction/PROJECT_J_PATCH.md)의 소스 기반은 5.9 Preview 2 (CL 60738873)입니다. 엔진 설치본의 판본과 두 프로젝트 플러그인의 소스 기반을 함께 확인합니다.

### 5.8에서 5.9로 전환

공개 개발 기준은 UE 5.9.0 정식판입니다. `Project_J.uproject`의 `EngineAssociation`은 `5.9`이며, 세부 빌드는 설치 엔진의 `Engine/Build/Build.version`에서 확인합니다. UE 5.8 작업본은 별도로 보존하고 해당 버전에서 엽니다. 5.9에서 저장한 프로젝트의 5.8 역호환은 지원 범위에 포함하지 않습니다. 5.8에서 제작된 외부 콘텐츠를 가져올 때는 5.9에서 의존 플러그인, 에셋 참조와 블루프린트 컴파일을 확인합니다. [Epic 엔진 업그레이드 안내](https://dev.epicgames.com/documentation/unreal-engine/updating-projects-to-newer-versions-of-unreal-engine)

정식판 Editor 빌드와 D3D12 집중 자동화 65건을 공개 통합 후보에서 확인했습니다. 정식판과 프로젝트의 Preview 2 기반 이동·복제 플러그인의 적용 범위, Windows Cook 및 운영 서버의 검증 상태는 [5.9 전환 기록](Docs/Review/Audits/Project_J_UE59_Integration_Audit_2026-11-30.md#2026-12-11-정식판-전환)을 따릅니다.

### 5.9에서 사용할 수 있는 기능

| 기능 | Project J에서 사용하는 방법 |
| --- | --- |
| 블루프린트 Graph DSL · Chooser Python API | 에디터에서 GameMode 그래프와 이동 애니메이션 Chooser를 읽을 수 있습니다. [실행 예제](Scripts/Validation/Verify-EditorToolsets.py)가 실제 프로젝트 에셋을 조회합니다. |
| MCP · Knowledge Base | 에디터를 연 뒤 로컬 MCP 클라이언트를 연결하면 프로젝트 설명을 받습니다. `ProjectJ` 지식 베이스에서 `Docs/Overview` 문서를 검색할 수 있습니다. |
| 지오메트리 · 테스트 · 진단 | Geometry Toolset으로 레벨 블록아웃을 제작하고 Modular Test Runner로 모듈 테스트를 실행할 수 있습니다. AllToolsets가 성능, 내비게이션, Rewind Debugger, UI 도구를 제공합니다. |
| 플레이어 UAF | `UE5.9/UAF`의 Editor·Game·Client에서 공용 Master ABP와 링크드 레이어가 재생을 관리하고 호환 포즈는 UAF가 기본으로 평가합니다. `ProjectJ.Animation.UAFBlendStack 0`으로 이전 포즈 평가를 비교할 수 있습니다. [새 직업·라이더 제작과 에셋 점검](Docs/Animation/Authoring/UAF_Presentation_Authoring.md) |
| MassCharacters · UAFMass | 시작 맵의 비전투 주민 한 명이 원거리 MassCharacters와 근거리 ABP를 전환합니다. 주민 UAFMass는 에디터 실험이며 2인 PIE의 보행·전환 기준을 통과하지 못했습니다. [적용 조건·측정 결과](Docs/Animation/Architecture/Ambient_NPC_Crowd_UE59.md) |
| UAF AnimGen · Kimodo | 에디터 시작 인수 `-EnablePlugins=ProjectJPreviewTools`로 [캐릭터 제작 도구](Plugins/ProjectJPreviewTools/ProjectJPreviewTools.uplugin)를 켭니다. UAF AnimGen은 학습된 컨트롤러를 평가하고, Kimodo는 Sequencer용 클립을 제작합니다. 이 프로젝트에서 컨트롤러·그래프 노드와 생성기 클래스 로드를 확인했습니다. 실제 프로젝트 클립은 별도 제작·품질 검증이 필요합니다. |
| PCG Biome Core · Smart Objects · Gameplay StateTree · Relative IK | 에디터에서 BiomeCore 에셋과 Smart Object·StateTree 오브젝트를 열고, 리타기터에 Proximity IK·Pelvis Volume·Limb Twist 연산을 추가하는 것을 확인했습니다. 실제 레벨·캐릭터에 사용하는 시점에 각 콘텐츠 경로를 검증합니다. [에디터 검사](Scripts/Validation/Verify-EditorToolsets.py) |
| 렌더링 · 월드 | 5.9의 기본 Nanite 컬링 분류와 World Partition 내비게이션 타일 풀 수정이 적용됩니다. 점진적 NavMesh 빌드는 월드별로 시험할 수 있습니다. 필드 NPC 경로 준비 시간은 해당 월드에서 측정해야 합니다. |

엔진의 기반 버전을 바꿀 때는 먼저 Mover·NetworkPrediction의 원본 변경과 프로젝트 패치를 비교한 뒤 두 플러그인을 포함해 Editor와 Game을 다시 빌드합니다. 블루프린트 컴파일, 위 도구 예제, MMO 샌드박스 PIE와 Windows Cook을 다시 실행합니다. 주민 표현을 바꾸기 전에는 기존 ABP·MassCharacters를 기준으로 2인 PIE의 발 움직임과 복귀, 같은 인원·배치의 프레임 시간 및 대상 렌더러를 확인합니다. [Epic 5.9 변경 내역](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-5-9-release-notes) · [Unreal MCP 사용법](https://dev.epicgames.com/documentation/unreal-engine/unreal-mcp-in-unreal-editor)

캐릭터 제작 도구를 처음 켜면 엔진의 Python 환경이 추가 패키지를 설치합니다. 이 Win64 설치본에서 CUDA용 PyTorch 패키지 하나의 다운로드 크기는 약 2.51 GB입니다. Fab과 Semantic Search는 호환 플러그인이 설치된 에디터에서 사용할 수 있습니다. Semantic Search의 검색 제공자 설정은 에디터 사용자별로 구성합니다. 이 저장소의 소스와 에셋 버전 관리는 Git과 Git LFS를 사용합니다.

이전 5.9 Preview 2 제작 도구 검사에서는 기본 에디터와 선택형 플러그인 구성으로 무기 외형 수명, 스킬 입력, 로코모션, 애니메이션 예산과 Kimodo 입력을 포함한 집중 자동화 22개가 통과했습니다.

플레이어 UAF는 별도의 Win64 Development 패키지에서 이동·정지·착지와 실제 스펠블레이드 Light01을 확인했습니다. 50·200명 밀집·분산의 한 비교에서 이동 Blend Stack 호출당 평균 CPU는 9.7~17.1% 줄었고 전체 병렬 비용은 배치에 따라 달랐습니다. 전용 서버의 스펠블레이드 실타격과 대검의 라이브 소켓 수명도 확인했습니다. [측정 조건과 남은 검증](Docs/Animation/Architecture/Player_Locomotion_Architecture.md#마스터-abp의-uaf-평가)

저장소 루트 PowerShell에서 실행합니다. 엔진 경로는 설치 위치에 맞추고, 에디터와 기존 빌드가 종료된 상태에서 진행합니다.

```powershell
git lfs pull
$engineRoot = 'C:/Program Files/Epic Games/UE_5.9'
$projectFile = (Resolve-Path './Project_J.uproject').Path
& "$engineRoot/Engine/Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.exe" `
    Project_JEditor Win64 Development "-Project=$projectFile" -WaitMutex
```

기본 시작 맵은 `Lvl_ThirdPerson`입니다. 외부 콘텐츠와 제작 원본을 포함한 새 PC의 전체 복원·실행은 미검증이며, 의존성과 이용 조건은 [에셋 문서](THIRD_PARTY_ASSETS.md)를 확인하세요. [빌드 작업 규칙](AGENTS.md) · [측정 재현 안내](Docs/Benchmarks/SystemsModernization.md#재현).

## 저작권과 라이선스

프로젝트 작성자가 권리를 보유한 자체 소스코드는 기존 [MIT LICENSE](LICENSE)를 따릅니다. 외부 모델·애니메이션·텍스처·음향·엔진 코드 등의 권리는 해당 권리자에게 있으며, 사용·수정·재배포는 각 콘텐츠의 유효한 라이선스에 따릅니다. 저장소 공개가 모든 파일의 재사용 허가를 뜻하지 않습니다.

현재 스펠블레이드는 구매한 Calista와 Combat Master Combat Anims Bundle, 프로젝트에서 제작한 검과 검집을 사용합니다. 현행 모델과 전투 모션의 출처, 팀원용 Git LFS 복원 절차와 이용 조건은 [외부 에셋과 라이선스](THIRD_PARTY_ASSETS.md)를 확인하세요.

저장소는 학습·기술 검증용 개발 스냅샷입니다. 5.9 통합분에는 검은맥 광산의 맵·보스와 스펠블레이드 회피·Zap의 제작 에셋이 포함됩니다. 편집 가능한 에셋의 Git/LFS 공유, 무료 테스트 빌드 배포, 공모전·상업적 사용에 적용되는 권리는 용도별로 확인합니다. [검은맥 광산](Docs/Architecture/Blueprints/BP01_Backend_Persistence_Dungeon_FieldBoss.md#검은맥-광산의-보스-전투) · [공개 범위와 권리 현황](THIRD_PARTY_ASSETS.md#2026-12-11-공개-브랜치와-제작-에셋) · [콘텐츠 도입·교체 기준](THIRD_PARTY_ASSETS.md#replacement)

## 문서와 기여

[문서 목차](Docs/README.md) · [기여·콘텐츠 제작 안내](CONTRIBUTING.md) · [작업 규칙](AGENTS.md)

C++ 시스템 개선, 캐릭터·애니메이션·장비·이펙트의 통합과 제작 가이드는 기여 안내에서 확인할 수 있습니다.
