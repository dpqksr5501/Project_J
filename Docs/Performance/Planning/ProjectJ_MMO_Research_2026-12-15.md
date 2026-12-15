# Project J MMO 성능 연구 자료와 설계 판단 · 2026-12-15

[종합 계획](ProjectJ_MMO_System_Plan_2026-12-15.md) · [실험과 채택 기준](../CaptureGuides/ProjectJ_MMO_System_Validation_2026-12-15.md) · [기존 CPU·GPU 조사](ProjectJ_MMO_Client_CPU_GPU_2026-12-14.md) · [기존 프레임·네트워크 조사](ProjectJ_Frame_Network_Server_Research_2026-12-14.md)

공개 자료와 프로젝트 소스를 대조한 설계 노트다. 자료가 뒷받침하는 원리, Project J에서 시험할 질문, 결과를 옮겨 쓸 수 없는 조건을 구분했다. 아래 비교는 UE 5.9를 기준으로 하며, Epic의 기본 문서 링크와 오픈소스 기본 브랜치는 바뀔 수 있다. 구현 전 설치 버전의 소스와 실제 실행 분기를 다시 대조한다.

## 먼저 읽을 다섯 가지

| 판단 | 우선 자료 | 우리 프로젝트에 적용할 질문 |
|---|---|---|
| GT·워커 대기 | [Epic Task Graph Insights](https://dev.epicgames.com/documentation/unreal-engine/task-graph-insights-in-unreal-engine-5?lang=en-US) | 혼합 표본의 232개 중 어느 결과가 다음 단계 시작을 가장 늦췄나 |
| 연결별 공개 | [Iris Filtering](https://dev.epicgames.com/documentation/unreal-engine/iris-filtering-in-unreal-engine) · [Prioritization](https://dev.epicgames.com/documentation/unreal-engine/iris-prioritization-in-unreal-engine?lang=en-US) | 누락된 대상이 송신 후보가 되었나. 후보가 된 후 얼마나 기다렸나 |
| 시스템별 예산 | [Riot의 서버 최적화 사례](https://technology.riotgames.com/news/valorants-128-tick-servers) | 같은 장면에서 복제, 판정, 이동, 표현, 저장 중 어느 단계가 늘었나 |
| 과부하 복구 | [CCP의 HED-GP 사후 분석](https://www.eveonline.com/news/view/what-a-hed-ache) | 폭주 뒤 가장 오래 밀린 작업이 언제 정상으로 돌아왔나 |
| 반복과 신뢰도 | [Kalibera·Jones의 벤치마크 연구](https://doi.org/10.1145/2464157.2464160) | 한 실행에서 프레임을 더 모을지, 프로세스를 다시 시작해 비교할지 결정했나 |

## 1. 논문과 실제 운영 사례

### 병렬 처리와 긴 지연

- Dean·Barroso, [The Tail at Scale](https://research.google/pubs/the-tail-at-scale/), 2013. 여러 응답을 기다리는 서비스에서는 드문 지연도 합쳐지며 전체 응답을 좌우할 수 있다. 동시 공격에서 여러 작업의 평균과 마지막 완료의 차이를 조사하는 근거다. 분산 서비스의 복제 요청 기법을 게임 판정·저장에 적용하면 중복 실행 위험이 있다.
- Kalibera·Jones, [Rigorous Benchmarking in Reasonable Time 원문](https://petertsehsun.github.io/soen691/current/papers/reasonable_benchmarking.pdf#page=2), ISMM 2013. 변동이 생기는 수준에 맞춰 반복을 배치하고 불확실성을 보고한다. Project J에서는 한 전투의 연속 프레임, 반복 전투, 프로세스 재시작, 빌드 변경을 구분한다. 45프레임의 P99로 변경을 확정하지 않는 이유다.
- Riot, [VALORANT’s 128-Tick Servers](https://technology.riotgames.com/news/valorants-128-tick-servers). 서버가 사용할 시간과 하위 시스템 예산을 잡고 변경에 따른 비용을 추적한 구현 사례다. 여기서는 서버 30Hz의 대기와 계산을 구분하고, 복제·판정·이동·기타 작업의 비용을 따로 본다. 다른 게임의 틱과 동시 인원을 목표로 가져오지 않는다.
- CCP, [HED-GP Technical Retrospective](https://www.eveonline.com/news/view/what-a-hed-ache)와 [Time Dilation](https://www.eveonline.com/news/view/time-dilation-hows-that-going). CPU가 포화된 이후 밀린 실행 시각과 회복을 따로 관찰했다. 부하 단계와 NPC 요청·네트워크 송신·보상 발신함의 최고령을 함께 기록할 이유다. 액션 입력과 콤보 시간을 느리게 만드는 변경은 보류한다.

### 관심 범위, 이동, 군중

- Boulanger·Kienzle·Verbrugge, [Comparing Interest Management Algorithms for Massively Multiplayer Games](https://doi.org/10.1145/1230040.1230069), NetGames 2006. [공개 초록](https://www.researchgate.net/publication/221391497_Comparing_interest_management_algorithms_for_massively_multiplayer_games)에서 장애물을 고려한 관심 관리와 계산 비용의 관계를 확인했다. 시야가 열린 보스전과 벽이 많은 도시를 나눠 비교한다. 가림 처리로 타격 위협이나 소유권 복제를 끊으면 안 된다. 논문 수치를 절감 예측에 쓰지 않았다.
- Bharambe 외, [Donnybrook](https://www.microsoft.com/en-us/research/publication/donnybrook-enabling-large-scale-high-speed-peer-to-peer-games/), SIGCOMM 2008. 플레이어가 주목할 대상에 따라 갱신 빈도를 구분하는 사례다. 거리와 함께 표적·공격 관계·장기 미갱신을 고려하는 실험을 뒷받침한다. P2P 전제와 권한 배분 방식은 Project J의 서버 판정과 다르다.
- van den Berg 외, [Optimal Reciprocal Collision Avoidance](https://gamma-web.iacs.umd.edu/ORCA/)와 [RVO2 구현](https://github.com/snape/RVO2). 서로 회피에 참여하는 다수 에이전트의 국소 속도 결정을 다룬다. 병목이 경로 탐색인지, 이웃 검색인지, 회피인지 먼저 구분한다. 넉백·고정 시전·이동 불가·비협조 플레이어가 있는 전투에서는 상호 양보 가정이 성립하지 않을 수 있다.
- Holden 외, [Learned Motion Matching](https://static-wordpress.ubisoft.com/montreal.ubisoft.com/wp-content/uploads/2020/07/09154101/Learned_Motion_Matching.pdf), 2020. 공개 검색에서 확인한 논문 발췌와 아래 예제 구현을 참고했다. 동작 데이터의 특징 표현과 검색·포즈 생성을 학습하는 접근이다. 데이터 세트가 커져 메모리와 검색 비용이 실제 병목일 때만 검토한다. 재학습·새 무기 추가·품질 검증 비용이 있으며 GT 작업 준비·완료 감소는 별도로 입증해야 한다.

## 2. UE 5.9에서 확인할 구현 지점

### 원인 추적과 부하 시험

| 자료 | 가져올 방법 | 해석 한계 |
|---|---|---|
| [5.9 릴리스 노트](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-5-9-release-notes) · [Tasks System](https://dev.epicgames.com/documentation/unreal-engine/tasks-systems-in-unreal-engine?lang=en-US) · [Task Graph Insights](https://dev.epicgames.com/documentation/unreal-engine/task-graph-insights-in-unreal-engine-5?lang=en-US) | 생성·스케줄·실행·선행 작업 관계와 가장 긴 실행 사슬을 살핀다. | 선택한 작업 그래프 밖의 OS 대기·다른 큐·GPU는 별도 추적한다. |
| [Networking Insights](https://dev.epicgames.com/documentation/unreal-engine/networking-insights-in-unreal-engine) · [Network Emulation](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-network-emulation-in-unreal-engine) | 패킷 안의 객체·프로퍼티·RPC를 분리하고 지연·손실을 통제한다. | 디코드 시각과 실제 화면 반영은 게임 측 기록이 필요하다. 인공 회선 시험은 실제 WAN과 분리한다. |
| [Gauntlet](https://dev.epicgames.com/documentation/unreal-engine/gauntlet-automation-framework-overview-in-unreal-engine) | 서버·여러 클라이언트 역할 및 실행 수명 주기 조정의 참고 구현이다. | 기존 PowerShell 하네스가 충족하는 범위는 유지한다. Gauntlet 도입만으로 200연결이 검증되지 않는다. |
| [Memory Insights](https://dev.epicgames.com/documentation/unreal-engine/memory-insights-in-unreal-engine) · [비동기 자산 로딩](https://dev.epicgames.com/documentation/unreal-engine/asynchronous-asset-loading-in-unreal-engine?lang=en-US) · [PSO Precaching](https://dev.epicgames.com/documentation/unreal-engine/pso-precaching-for-unreal-engine) | 사용 전 요청, 메모리 할당·반납, 첫 렌더 파이프라인 준비를 각각 측정한다. | 파일 읽기가 끝나도 후처리와 렌더 준비가 남을 수 있다. 메모리 추적 실행의 프레임 시간을 일반 실행과 분리한다. |

[World Partition](https://dev.epicgames.com/documentation/unreal-engine/world-partition-in-unreal-engine)과 [HLOD](https://dev.epicgames.com/documentation/unreal-engine/world-partition-hierarchical-level-of-detail-in-unreal-engine)도 함께 확인한다. [프로젝트의 스트리밍 컴포넌트](../../../Source/Project_J/World/Project_JWorldStreamingComponent.cpp)가 요청하는 셀과 실제 활성 시점, 이동 후 지면·충돌 준비, 원경 교체 비용을 구분한다. HLOD는 배경의 제출 비용을 줄일 후보이며 동적 플레이어의 판정·표현을 대신하지 않는다.

### 이동·복제·판정

- [Iris Filtering](https://dev.epicgames.com/documentation/unreal-engine/iris-filtering-in-unreal-engine)은 연결별 복제 대상, [Iris Prioritization](https://dev.epicgames.com/documentation/unreal-engine/iris-prioritization-in-unreal-engine?lang=en-US)은 제한된 대역폭 안에서 상대적인 우선순위를 다룬다. [프로젝트 필터](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp)의 거리·상한·예외와 송신 큐를 나눠 본다. 우선순위를 높여도 정해진 시간 내 전달이 보장되지는 않는다.
- [Mover 5.9 이전 안내](https://dev.epicgames.com/documentation/unreal-engine/upgrade-to-mover-plugin-5-9-in-unreal-engine)와 [Chaos Visual Debugger의 Scene Queries](https://dev.epicgames.com/documentation/unreal-engine/data-visualization-flags-in-chaos-visual-debugger)는 버전별 입력·운동 처리와 바닥 스윕·레이·겹침 조회를 확인할 출발점이다. 실험 기능의 변경 가능성을 고려한다. 화면에 쿼리가 많이 보이는 현상과 물리 대기 시간의 인과는 Insights로 따로 확인한다.
- [Gameplay Abilities](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-gameplay-abilities-in-unreal-engine)와 [Lyra의 GAS 구현](https://dev.epicgames.com/documentation/unreal-engine/abilities-in-lyra-in-unreal-engine?lang=en-US)은 능력 부여, 활성화, 중단, 태그 및 장착 수명 주기를 연결하는 사례다. [프로젝트 전투 표현](../../../Source/Project_JCharacter/Private/Components/Project_JCombatPresentationComponent.cpp)의 공개 상태, 판정용 Gameplay Effect와 장식 Cue를 분리한다. 샘플의 플레이어 수와 복제 구성이 지금의 부하를 보장하지 않는다.
- [Mass Gameplay](https://dev.epicgames.com/documentation/unreal-engine/overview-of-mass-gameplay-in-unreal-engine), [Mass Avoidance](https://dev.epicgames.com/documentation/unreal-engine/mass-avoidance-overview-in-unreal-engine), [City Sample](https://dev.epicgames.com/documentation/unreal-engine/city-sample-project-unreal-engine-demonstration?lang=en-US)로 엔티티 시뮬레이션과 표현 LOD를 비교한다. [기존 NPC 경로](../../../Source/Project_JCharacter/Private/Mass/Project_JAmbientCrowdSubsystem.cpp)에서 동작별 적격률과 전환 비용이 우선이다. 도시 보행자 사례가 로컬 플레이어 예측·전투 몽타주·장비의 동등성을 증명하지 않는다.

### 렌더링·효과·UI

- [Mesh Drawing Pipeline](https://dev.epicgames.com/documentation/unreal-engine/mesh-drawing-pipeline-in-unreal-engine)과 [Skeletal Mesh Rendering Paths](https://dev.epicgames.com/documentation/unreal-engine/skeletal-mesh-rendering-paths-in-unreal-engine)는 드로 명령과 스키닝 경로를 나눠 보여 준다. Skin Cache는 GPU에서 정점 데이터를 계산해 재사용한다. GT의 행동 선택, 몽타주 시계, Notify, 장비 컴포넌트 완료까지 자동으로 이전하지 않는다. 장비 종류가 늘어날수록 캐시 메모리와 실제 적용 경로를 측정한다.
- [Virtual Shadow Maps](https://dev.epicgames.com/documentation/unreal-engine/virtual-shadow-maps-in-unreal-engine?application_version=5.9)에서는 움직이는 형상과 광원, 렌더 상태 변경으로 그림자 캐시가 무효화될 수 있다. 캐시 페이지와 그림자 패스를 보며 장비 교체·헤어·망토·다중 광원을 비교한다. 임의로 바운드를 줄이면 가림과 그림자 오류가 생길 수 있다.
- [Niagara 확장성 지침](https://dev.epicgames.com/documentation/unreal-engine/scalability-and-best-practices-for-niagara)과 [Systems as a Service](https://dev.epicgames.com/documentation/en-us/unreal-engine/niagara-systems-as-a-service)는 인스턴스·이미터 수와 파티클 수를 구분한다. GPU 시뮬레이션에서도 시스템·이미터 스크립트에 CPU 작업이 남는다. 묶음 효과가 공간 경계를 넓혀 가려져야 할 효과까지 갱신하지 않는지 확인한다.
- [UMG 최적화](https://dev.epicgames.com/documentation/unreal-engine/optimization-guidelines-for-umg-in-unreal-engine?lang=en-US), [Slate 무효화](https://dev.epicgames.com/documentation/en-us/unreal-engine/invalidation-in-slate-and-umg-for-unreal-engine)는 프레임마다 값을 읽는 바인딩과 레이아웃 변경을 줄일 근거다. 이름표의 화면 위치는 이동에 맞춰 갱신해도 체력·직업 문자열까지 다시 만들 필요가 있는지 따로 본다. [Sound Concurrency](https://dev.epicgames.com/documentation/unreal-engine/sound-concurrency-reference-guide?lang=en-US)의 그룹 우선순위, 보이스 제한과 프로젝트 예산이 중복으로 거절하는지 실제 소리를 들어 확인한다.

### 애니메이션과 제작 자료

| 자료 | 현재 구조에서의 판단 |
|---|---|
| [Animation Optimization](https://dev.epicgames.com/documentation/unreal-engine/animation-optimization-in-unreal-engine) · [Animation Budget Allocator](https://dev.epicgames.com/documentation/unreal-engine/animation-budget-allocator-in-unreal-engine) | GT 이벤트와 스레드 안전한 데이터 갱신을 구분한다. 기존 자체 예산과 엔진 예산을 동시에 활성화하면 누가 업데이트를 생략했는지 먼저 검증해야 한다. |
| [모듈식 캐릭터](https://dev.epicgames.com/documentation/unreal-engine/working-with-modular-characters-in-unreal-engine) · [Animation Sharing](https://dev.epicgames.com/documentation/unreal-engine/animation-sharing-plugin-in-unreal-engine) | 몸체 리더는 개별 부위의 애니메이션 작업을 줄인다. 모듈별 렌더 비용은 남는다. 추가 뼈나 독립 물리가 필요한 부위와 캐릭터 간 동일 동작 공유는 각각 다른 문제다. |
| [Motion Matching](https://dev.epicgames.com/documentation/en-us/unreal-engine/motion-matching-in-unreal-engine) · [Distance Matching](https://dev.epicgames.com/documentation/en-us/unreal-engine/distance-matching-in-unreal-engine) · [Animation Modifiers](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-modifiers-in-unreal-engine) | 클립 고유의 거리·접촉 정보와 현재 입력·환경에서 만드는 질의를 구분한다. 새 곡선을 제작하기 전 기존 곡선의 이름·단위·실제 소비와 성능을 확인한다. |
| [Animation Compression Library](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-compression-library-in-unreal-engine) · [Derived Data Cache](https://dev.epicgames.com/documentation/unreal-engine/using-derived-data-cache-in-unreal-engine?lang=en-US) | 런타임 압축·스트리밍, 제작 파생 데이터, 서버 판정용 궤적을 구분한다. 각각 디코드와 오차·메모리, 파생 자료 재생성, 서버 판정 동등성으로 검증한다. |
| [Asset Management](https://dev.epicgames.com/documentation/unreal-engine/asset-management-in-unreal-engine) · [Data Validation](https://dev.epicgames.com/documentation/unreal-engine/data-validation-in-unreal-engine) | 실제 선택 가능한 데이터와 번들에서 출발해 대상 목록을 만든다. 현재 검증기의 대상 조건 밖에 빠진 항목까지 대조한 뒤 검증한다. 에디터에서 참조가 풀렸다는 사실만으로 배포본 포함을 보장하지 않는다. |

## 3. 참고할 수 있는 구현

| 자료 | 살펴볼 부분 | 이식 한계 |
|---|---|---|
| [Recast Navigation · DetourPathQueue.cpp](https://github.com/recastnavigation/recastnavigation/blob/main/DetourCrowd/Source/DetourPathQueue.cpp) | `dtPathQueue::update`가 제한된 반복 횟수를 여러 탐색 단계에 배분한다. | 반복 횟수와 실제 시간은 다르다. 프로젝트의 기존 NPC 작업 예산과 중복 제한을 만들지 않는다. |
| [RVO2](https://github.com/snape/RVO2) | 이웃, 목표 속도, 장애물과 에이전트 갱신을 분리한 예시다. | 2D 회피와 UE의 지형·밀기·네트워크 정정은 독립적으로 검증해야 한다. |
| [Gaffer의 Snapshot Interpolation](https://gafferongames.com/post/snapshot_interpolation/) · [Mirror의 독립 보간 시뮬레이션](https://mirror-networking.gitbook.io/docs/manual/components/network-transform/snapshot-interpolation) | 간격 변동, 패킷 손실, 오래 멈춘 뒤 복귀를 기록된 입력으로 재생하는 방법이다. | 더 큰 버퍼는 표시 지연을 늘릴 수 있다. Mover 보간 위에 중복 버퍼를 추가하지 않는다. |
| [NVIDIA GPU Gems 3, Animated Crowd Rendering](https://developer.nvidia.com/gpugems/gpugems3/part-i-geometry/chapter-2-animated-crowd-rendering) | 동일 메시·여러 동작을 묶어 제출하고 GPU에서 애니메이션 데이터를 읽는 사례다. | 오래된 DirectX 예제다. 현재 Nanite·스켈레탈·재질·천·장비의 측정값으로 대체할 수 없다. |
| [orangeduck/Motion-Matching](https://github.com/orangeduck/Motion-Matching) | 특징 벡터 구성, 검색, 학습 기반 경로를 소규모 코드에서 대조할 수 있다. | UE의 PSD, 커스텀 Pose Search, 네트워크 시계와 동등하지 않다. 알고리즘 비교용으로만 사용한다. |
| [wrk2](https://github.com/giltene/wrk2) | 지정한 발생률을 유지하고 응답이 늦을 때 생기는 측정 누락을 다루는 예시다. | HTTP 부하 도구다. UE 소켓·입력·상태·인증을 대신할 수 없다. |

## 4. 온라인 서비스와 데이터베이스

- [Nakama 지표](https://heroiclabs.com/docs/nakama/getting-started/metrics/)와 [공식 벤치마크](https://heroiclabs.com/docs/nakama/getting-started/benchmarks/)는 배포 구성, 요청 종류와 부하 조건을 분리해서 읽는다. 사용자 인증, 실시간 세션, 전투 보상 저장과 조회, UE 월드 접속은 각각 다른 처리량이다. [프로젝트의 기존 기능 시험](../Reports/ProjectJ_Runtime_Application_2026-12-15.md)은 Nakama 3.25.0과 PostgreSQL 16.16을 격리해 사용했다.
- [Transactional Outbox 패턴](https://docs.aws.amazon.com/prescriptive-guidance/latest/cloud-design-patterns/transactional-outbox.html)은 상태 변경과 발신 기록 사이의 실패, 중복 전달을 다룬다. 로컬 발신함, 외부 적용 키, 처리 영수증, 다시 읽은 원장 결과를 비교한다. 메시지 전달 횟수와 사용자 잔액 변화 횟수는 다를 수 있다.
- [PostgreSQL 16 pg_stat_statements](https://www.postgresql.org/docs/16/pgstatstatements.html)로 정규화된 질의의 호출 수·총 실행 시간·읽은 블록을 보고 [EXPLAIN](https://www.postgresql.org/docs/16/sql-explain.html)으로 실행 계획을 확인한다. 집계 평균에서 사용자 P99를 복원할 수 없으므로 애플리케이션 요청 기록과 대조한다. `EXPLAIN ANALYZE`는 문장을 실제 실행하므로 쓰기 시험은 격리된 데이터로 제한한다.

## 5. 적용 우선순위에 관한 해석

- 지금 재사용할 것은 측정법, 대상별 수명 추적, 기존 분기 확인과 데이터 검증 방법이다. 새 모듈이나 외부 코드를 도입하지 않아도 시작할 수 있다.
- 지금 바로 추천하기 어려운 선택은 엔진 전체 교체, 모든 플레이어 Mass화, 모든 이동 클립 베이크, 무조건적인 송신량 증가, 동시성 제한 완화다. 각 선택이 줄일 수 있는 비용과 기존 실패 결과를 [종합 계획](ProjectJ_MMO_System_Plan_2026-12-15.md)에서 대응시켰다.
- 외부 사례의 목표 FPS·서버 틱·처리 인원은 설정이 다른 별개 결과다. 채택 판단에는 [Project J 전용 실험](../CaptureGuides/ProjectJ_MMO_System_Validation_2026-12-15.md)의 동일 조건 반복만 사용한다.
