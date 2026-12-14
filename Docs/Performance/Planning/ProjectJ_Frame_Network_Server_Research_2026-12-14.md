# 200명 밀집 전투에서 다음에 줄일 비용과 별도 서버 연결 준비

> [한 PC의 추가 실험과 유지한 구조](../Reports/ProjectJ_MMO_PreGPU_2026-12-14.md)에서 관찰자 부하 대조, 직렬화 실험 세 가지와 캐릭터 CPU 작업의 결과를 확인할 수 있다.

> 조사 당시 가설과 실험 순서다. 이후 [프로토콜 27 실측과 적용 범위](../Reports/ProjectJ_MMO_Delivery_2026-12-14.md)를 반영해 아래 배포 버전을 갱신했다. 원격 장비와 실제 다중 접속 검증은 남아 있다.

2026-12-14 · UE 5.9 · 실시간 프로토콜 25 · [이번 서버 실측](../Reports/ProjectJ_MMO_Server_2026-12-14.md) · [이전 기술 검토와 기각한 시도](ProjectJ_MMO_Technology_Review_2026-12-13.md) · [접속 한도와 패킷 예산](ProjectJ_MMO_Dense_Combat_2026-12-13.md)

**다음 실험은 한 번의 공격이 서버에서 생성되고 화면에 반영되기까지 어디서 기다리는지 확인하는 것이다.** 현행 복제와 접속 경로를 유지한다. 이 글의 후보는 조사 결과이며 실행 설정, 인프라, 정원과 GPU 기본값을 추가로 바꾸지 않았다.

## 1. 결과에서 읽을 수 있는 범위

| 관찰 | 해석과 다음 대조 |
|---|---|
| 한 PC에서 Win64 Development Editor 전용 서버 프로세스(NullRHI), 실제 연결 2개와 AI 198명. 관찰자 D3D12 1280×720, 효과 품질 1 | 프로세스는 분리돼도 CPU 실행 시간·캐시·메모리 대역·저장장치·전력을 공유한다. 로컬 통신은 인터넷의 지연과 손실을 대표하지 않는다. 장비를 분리하면 몇 ms가 줄어들지 아직 모른다. |
| 재점검 17~19에서 점프 402~416ms, 공격 322~426ms. 공격 표본의 4.75~8.86%가 250ms 초과 | 관찰자 한 명이 본 199명의 **각자 가장 오래된 마지막 디코드 경과**의 p95다. 공격 판정 지연·RTT·일반적인 연속 패킷 간격과 구분한다. 상태가 그대로인 시간과 전송할 상태가 밀린 시간을 나눠야 한다. |
| 서버 전체 공격 단계 최대 47.22~57.22ms, 활성 p95 42.73~50.91ms. 복제 게임 스레드 평균 약 4.45~5.18ms | 30Hz 주기는 33.33ms다. 위 틱 간격에 대기·스케줄링 지연이 포함될 수 있다. 직렬 부분, 워커 완료 대기, 틱 제한 대기, 실행 가능하지만 CPU에 올라가지 못한 시간을 구분한다. 동시 실행된 워커 시간을 합산해 틱 비용으로 쓰지 않는다. |
| 전원 재생 표본의 클라이언트 게임 스레드 중앙값 28.69~33.10ms, GPU 5.98~6.11ms. 활성 프레임 p95 55.21~69.22ms | 이 장면에서는 게임 스레드와 동기화 대기를 먼저 확인한다. GPU 시간만 줄여 얻을 수 있는 이득은 제한적이다. 실제 해상도·광원·이펙트·장비 다양성이 커진 장면에서는 재측정한다. |
| 공격 단계 연결당 평균 86.5~87.1kB/s, 한도 100kB/s, 일반 패킷 3개 | 평균 여유가 있어도 한 틱에 몰린 갱신이 전부 들어간다는 보장은 없다. [실행기](../../../Scripts/Validation/Measure-Network.ps1#L343)의 `-RenderedFullRoster`는 [비예외 대상의 기본 상한 60](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp#L34)을 0으로 풀어 전체 표시를 시험한다. 공간 필터와 부하 제어가 남는다. 기본 정책과 전체 표시 정책을 따로 보고한다. |

### 250ms가 요구하는 처리량

변화하는 원격 199명 전부가 관찰자 1명에게 매 250ms 안에 한 번씩 전달되어야 한다고 가정하면 초당 최소 796건, 30Hz에서 평균 **26.53건/틱/연결**이 필요하다. 같은 간격의 정수 틱으로 보장하려면 이상적으로도 8틱은 266.7ms여서 길고 7틱(233.3ms) 안에 한 바퀴 돌아야 한다. 실제로는 틱 지연, 패킷 손실과 클라이언트 처리 지연만큼 여유가 더 필요하다.

재점검에서 두 연결을 합친 NP 직렬화 성공이 72.8~80.2건/서버 프레임이었다. 이 수에는 다른 프록시, 같은 대상의 반복과 연결 간 편차가 섞일 수 있다. **각 연결의 서로 다른 199명을 제때 갱신했는지**는 확인되지 않는다. 예를 들어 1건을 360비트로 놓으면 796건은 약 35.8kB/s다. 참조·헤더·다른 상태·재전송·초기 복제·몰림을 뺀 계산이므로 이 값으로 증설이나 정원 변경을 결정하지 않는다.

## 2. 다음 실험과 중단 기준

1. **측정의 영향부터 분리한다.** 정리 전후 빌드를 같은 입력·시점·배치로 A-B-B-A 순서로 교차한다. 먼저 캡처가 없는 성능 실행과 화면 확인용 실행을 나눈다. 다음으로 같은 연결 수에서 관찰자 렌더 유무를 비교한다. 마지막에 같은 패키지로 호스트만 바꾼다. 긴 추적은 원인 확인용 실행으로 제한한다. [AMD의 UE 측정 가이드](https://gpuopen.com/learn/unreal-engine-performance-guide/)와 [Epic Task Graph Insights](https://dev.epicgames.com/documentation/unreal-engine/task-graph-insights-in-unreal-engine-5?lang=en-US)를 따른다.
2. **변화가 실제로 있었던 구간을 잇는다.** 서버의 상태 변경·복제 후보 포함·선택·쓰기 성공 또는 공간 부족, 클라이언트 패킷 처리·NP 디코드·보간·표시를 분리한다. [Networking Insights](https://dev.epicgames.com/documentation/unreal-engine/networking-insights-in-unreal-engine)의 `-trace=net -NetTrace=1`과 [기존 집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py)를 우선 사용한다. 부족한 구간만 표본 추적한다. 같은 실행·연결·대상 세대·시뮬레이션 프레임과 패킷 순번의 대응을 확인한다. 서로 다른 프로세스의 로컬 일련번호가 같다고 가정하지 않는다.
3. **어느 단계에서 밀렸는지에 따라 한 가지만 바꾼다.** 상태가 그대로라면 원래 경과 지표를 보존하고 실제 좌표·모드·시각 오차를 함께 낸다. 후보 탈락이면 관심 필터, 후보 대기면 우선순위와 예산, 쓰기 실패면 항목 크기, 수신 후 대기면 프레임·디코드·보간 순으로 좁힌다. [19번](../Reports/ProjectJ_MMO_Server_2026-12-14.md#19번의-긴-공백과-화면-캡처)은 캡처 직후 120ms 사이 디코드가 바뀐 대상 0명, 다음 관찰에서 121명이었다. 캡처 전에 이미 긴 공백이 존재했다.
4. **검증 표본을 늘린다.** 제안 조건은 준비 후 60초 이상 연속 전투, 조건별 5회 이상, 실행별 p50·p95·p99·최대와 33.33ms 초과율, 연속 초과 길이, 250ms 초과 대상 수·표본 비율이다. 31~35프레임짜리 기존 활성 구간으로 p99 개선을 선언하지 않는다. 같은 캐릭터의 연속 프레임을 독립 실행으로 세지 않는다. 첫 진입과 재진입, 평상시·동시 공격·점프·취소·직업 혼합, 대규모 광역 피해를 따로 본다.
5. **채택 기준**은 반복 실행의 편차보다 큰 목표 개선과 정확성 유지다. 상대·소유자 보정, 첫 접촉·피해·취소 누락, 이동 오차, 늦게 들어온 대상 복구, 전송량·메모리·다른 프레임 지표도 함께 본다. 개선 폭이 재현되지 않으면 기본값을 유지한다. 손실 0·1·5·10%와 지연·변동·순서 변경은 단독 조건부터 분리한다. [UE 네트워크 에뮬레이션](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-network-emulation-in-unreal-engine)에서 `PktLag`와 `PktOrder`는 함께 쓰지 않는다. NP 모델만 통과한 결과를 실전 회복으로 간주하지 않는다.

## 3. 네트워크·서버에서 바꿔 볼 구조

| 조건 | 첫 대조와 함께 볼 실패 경로 | 근거 |
|---|---|---|
| 많은 후보 중 특정 대상만 늦음 | [기존 Iris 설정](../../../Config/DefaultEngine.ini#L6)과 [군중 필터](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp)를 사용한다. 연결별 250ms 창에서 고유 대상 수, 연속 미선택, 신규 진입·탈락, 소유자·공격자·피격자 그룹별 분포를 센다. 누적 우선순위가 있는데 별도로 같은 나이 점수를 더하지 않는다. 공격 시작·취소·위협 대상이 밀린 경우에만 일시 가중치와 만료를 대조한다. 전원에게 같은 가중치를 주는 대조도 남긴다. | [Iris 우선순위](https://dev.epicgames.com/documentation/unreal-engine/iris-prioritization-in-unreal-engine?lang=en-US) · [필터](https://dev.epicgames.com/documentation/en-us/unreal-engine/iris-filtering-in-unreal-engine) · [Donnybrook의 관심도 연구](https://www.microsoft.com/en-us/research/publication/donnybrook-enabling-large-scale-high-speed-peer-to-peer-games/) |
| 공간 검색·관심 집합 갱신이 비쌈 | 정적 영역 경계와 셀 인접 후보를 미리 계산하고 이동·텔레포트·경계 전환 때만 다시 찾는 비용을 비교한다. 공통 후보 조회를 공유하더라도 최종 가시성·권한·ACK는 각 연결에 남긴다. 모두가 한 셀에서 싸우면 공간 분할만으로 관계 수가 줄지 않는다. 경계 왕복 시 추가·제거·초기 복제량을 포함한다. | [공간 구독과 상태 계산 분리 연구, 2024](https://ir.cwi.nl/pub/34149/34149.pdf#page=21) · [Colyseus의 권위와 복제본 구분](https://www.usenix.org/conference/nsdi-06/colyseus-distributed-architecture-online-multiplayer-games) |
| 한꺼번에 전환하는 상태가 패킷을 채움 | 소유자 보정·공격 결과·취소, 최신 이동, 만료 가능한 장식의 점유 비트를 따로 센다. 기존 선택적 타격 효과 예산과 우선순위를 먼저 조절한다. 이동의 최신 유효 상태만 대체 가능하며 입력·판정·거래·세대 전환을 일괄 병합하지 않는다. 전송 채널을 추가하기 전에 낮은 우선순위의 장기 미선택과 재접속 폭주를 확인한다. | [Valve GameNetworkingSockets의 우선순위와 가중치](https://github.com/ValveSoftware/GameNetworkingSockets/blob/master/README.md) · [상태 동기화](https://gafferongames.com/post/state_synchronization/) |
| 차분이 커지거나 복구가 오래 걸림 | 연결별 승인된 기준의 나이, 전체 전송 전환율, 기준 저장 메모리와 CPU를 함께 센다. 2틱은 기준 생성 최소 간격이다. ACK 전 상태를 기준으로 쓰지 않는다. 좌표 양자화는 오차·텔레포트·이동 기반 변경과 보정 비용을 먼저 검증한다. 전송률을 올릴 때 경로 MTU와 혼잡을 확인한다. | [스냅샷 압축](https://gafferongames.com/post/snapshot_compression/) · [IETF RFC 8085](https://www.rfc-editor.org/rfc/rfc8085.html) · [OPODIS 2025의 롤백 정확성 요구](https://drops.dagstuhl.de/entities/document/10.4230/LIPIcs.OPODIS.2025.11) |
| 실제 회선의 바이트가 병목 | **Oodle Network 사전 생성**이 직접적인 오프라인 후보이다. 합성 계정으로 수집한 대표 패킷에서 사전을 만들고 다른 전투·이동·접속 자료로 검증한다. 양쪽 사전과 빌드 버전을 묶는다. 회선 바이트, 송수신 CPU, 메모리, 작은 패킷의 순손해를 측정한다. 설치본 `OodleNetworkHandlerComponent.cpp:1141`의 `Outgoing`은 이미 작성된 패킷을 받는다. 한 패킷을 압축해도 그 전에 Iris가 미선택한 대상을 채워 주지는 않는다. | [Epic Oodle Network](https://dev.epicgames.com/documentation/unreal-engine/oodle-network) · [패킷 분석](https://dev.epicgames.com/documentation/unreal-engine/networking-insights-in-unreal-engine) |
| 여러 연결에서 틱이 길어짐 | [기존 연결 병렬 처리](../../../Config/DedicatedServerEngine.ini)를 켠 상태와 끈 상태로 같은 접속 수를 비교한다. 후보 수집·변경 검사·쓰기·워커 합류를 분리한다. 읽기 전용 공통 데이터와 연결별 직렬화의 경계를 지킨다. 부하가 줄지 않으면 작업 수를 늘리기 전에 작은 일감의 배치 크기와 캐시 접근을 본다. | [UE Tasks](https://dev.epicgames.com/documentation/unreal-engine/tasks-systems-in-unreal-engine?lang=en-US) · [의존성과 임계 경로](https://dev.epicgames.com/documentation/unreal-engine/task-graph-insights-in-unreal-engine-5?lang=en-US) |

연구에서 가져오는 것은 비교할 알고리즘이다. P2P의 권한 모델이나 다른 전송 라이브러리를 추가할 계획은 없다. 현행 [프로토콜 27](../../../Source/Project_J/Project_J.h)과 Iris 안에서 먼저 검증한다. 지역 분산은 독립적인 여러 지역의 부하를 옮길 수 있다. 같은 접점에 전원이 모인 한 전투의 권위를 여러 프로세스로 쪼개면 경계 교차·단일 판정·복구 비용이 추가된다. [2025년 MMO 동적 부하 분산 연구](https://www.mdpi.com/2076-3417/15/12/6379)도 시뮬레이션이어서 그 개선율을 이 프로젝트에 대입하지 않는다.

## 4. 미리 계산해서 줄일 수 있는 일

| 대상 | 줄어들 수 있는 비용 | 제작·실패 조건 |
|---|---|---|
| 공격 판정 궤적 | 전용 서버의 반복 포즈 평가와 소켓 조회 | [대검 1타](../Reports/ProjectJ_MMO_Server_2026-12-14.md)에서 손은 움직이고 끝점의 메시 기준 이동은 0cm였다. 접점 원본과 장비 결합부터 수정·검증한다. 이후 스켈레톤·장비·클립·섹션·추출 버전별 로컬 궤적과 오차 상한을 생성한다. 서버 시각·현재 월드 변환과 실제 충돌 질의는 유지한다. 블렌드·워핑·동적 부착·버전 불일치는 기존 평가로 돌리고 첫 접촉, 피격자 집합, 취소와 빗나감을 대조한다. |
| 정적 월드와 이동 | 지형 검색, 경로 생성, 충돌 질의 | [Recast 정적 생성과 동적 수정자](https://dev.epicgames.com/documentation/unreal-engine/overview-of-how-to-modify-the-navigation-mesh-in-unreal-engine?lang=en-US) 및 [단순 충돌](https://dev.epicgames.com/documentation/unreal-engine/simple-versus-complex-collision-in-unreal-engine?lang=en-US)를 비교한다. 문·파괴·이동 지형과 생성 장애물은 동적 처리한다. 서버 Cook에 필요한 데이터와 경로 연결, 스트리밍 경계 통과를 검증한다. |
| 애니메이션과 메시 | 클립 메모리·압축 해제·배경 드로 호출 | [UE ACL](https://dev.epicgames.com/documentation/unreal-engine/animation-compression-library-in-unreal-engine)과 [ACL 공개 구현](https://github.com/nfrechette/acl)으로 트랙별 오차와 임의 시점 탐색을 본다. 메시 표면뿐 아니라 손·발·접점 오차도 검사한다. [HLOD](https://dev.epicgames.com/documentation/unreal-engine/world-partition-hierarchical-level-of-detail-in-unreal-engine)와 변환 텍스처는 정적 배경이나 제약된 군중부터 적용성을 확인한다. |
| 패킷과 전투 정의 | 반복되는 바이트, 참조·정적 정의의 전송 비용 | 패킷 사전과 별개로 양쪽 빌드가 공유하는 안정된 정의 ID로 대체할 반복 데이터가 실제 상위 항목인지 확인한다. 동적 위치·선택 결과·인증 정보는 미리 만들 수 없다. 버전 불일치를 거부하고 기존 참조 재사용과 중복 절감액을 합산하지 않는다. |

## 5. 클라이언트 전체 프레임과 서버 CPU

**UE 5.9에서 새로 검토할 후보는 원거리 군중의 레이어 애니메이션이다.** [UE 5.9 릴리스 노트](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-5-9-release-notes?application_version=5.9)의 Mass Animation and Movement는 실험 기능이다. 설치 엔진 `Engine/Plugins/Runtime/MassGameplay/Source/MassRepresentation/Private/MassRepresentationAnimationProcessor.cpp:21–34`에서 해당 소비자는 Client·Standalone에 한정되며 게임 스레드 실행을 요구한다. 블렌드 공간과 수동 레이어를 받지만 CPU 준비 비용이 자동으로 사라지지 않는다.

현행 [GPU 의상 경로](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L538)는 단일 시퀀스 제공자를 만들 수 있다. 기본값은 꺼져 있다. 새 대조는 같은 골격을 쓰는 배경 NPC 한 종류부터 시작한다. 근접 플레이어·직접 조작·판정용 본·정확한 소켓과 물리 의상이 필요한 대상은 제외한다. 전환 시 동작 ID, 시각, 위상, 방향, 장비와 LOD를 복원한다. 기존 CPU 그래프가 여전히 평가되는지와 이중 표시, 첫 진입 비용, 전환 깜박임을 함께 센다. GPU 결과를 같은 프레임에 읽어 서버 판정에 쓰지 않는다.

| 병목 신호 | 대조 후보와 확인 기준 |
|---|---|
| 애니메이션 게임 스레드 비용 | [Property Access](https://dev.epicgames.com/documentation/unreal-engine/property-access-in-unreal-engine?lang=en-US)로 읽을 상태를 모아 의존성이 없는 계산만 워커로 보낸다. [Animation Sharing](https://dev.epicgames.com/documentation/unreal-engine/animation-sharing-plugin-in-unreal-engine)은 위상·장비·블렌드가 같은 군중에서만 비교한다. [Animation Budget Allocator](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-budget-allocator-in-unreal-engine)와 프로젝트 자체 정책이 같은 메시의 갱신 주기를 동시에 결정하지 않게 한다. 이미 제거한 공격 슬롯 공유를 되살리기 전에 공유 가능한 실제 인원과 전환 손실을 센다. |
| GPU와 렌더 제출 비용 | [GPU Gems의 군중 인스턴싱](https://developer.nvidia.com/gpugems/gpugems3/part-i-geometry/chapter-2-animated-crowd-rendering)처럼 같은 메시·재질별로 묶되 배치 수, 가시 인원, 본 변환 업로드, VRAM과 그림자 패스를 같이 본다. [RDG](https://dev.epicgames.com/documentation/unreal-engine/render-dependency-graph-in-unreal-engine)에서 독립된 계산 패스와 그래픽 패스가 겹칠 때만 비동기 컴퓨트를 비교한다. [NVIDIA의 동시 실행 지침](https://developer.nvidia.com/blog/advanced-api-performance-async-compute-and-overlap/)대로 동기화와 대역 경쟁을 포함한 GPU 전체 완료 시간을 비교한다. |
| 광원·그림자·투명 효과 | [DX12·렌더 설정](../../../Config/DefaultEngine.ini#L244)과 실제 품질별 적용값을 구분한다. [VSM](https://dev.epicgames.com/documentation/unreal-engine/virtual-shadow-maps-in-unreal-engine?application_version=5.9) 페이지 무효화와 [Lumen](https://dev.epicgames.com/documentation/unreal-engine/lumen-performance-guide-for-unreal-engine?lang=en-US) 비용을 카메라·광원별로 측정한다. [Niagara 효과 유형과 가시성 예산](https://dev.epicgames.com/documentation/unreal-engine/scalability-and-best-practices-for-niagara?lang=en-US) 및 [경량 이미터](https://dev.epicgames.com/documentation/en-us/unreal-engine/niagara-lightweight-emitters-overview)는 장식성 효과부터 시험한다. 위험 범위·시전 예고의 표시 기한을 별도로 검사한다. |
| 화면 이름표·파티·피해 숫자 | [UMG 이벤트 갱신과 무효화](https://dev.epicgames.com/documentation/unreal-engine/optimization-guidelines-for-umg-in-unreal-engine?lang=en-US)를 대조한다. 위치 추적과 내용 변경을 분리하고 불필요한 레이아웃·텍스트 재구성과 위젯 생성을 센다. 재사용한 행의 이전 캐릭터 구독은 해제한다. |
| 첫 등장·순간 이동 시 멈춤 | [PSO 사전 캐시](https://dev.epicgames.com/documentation/unreal-engine/pso-precaching-for-unreal-engine) 누락, 에셋 로드와 컴포넌트 등록, 대규모 동시 생성, [메모리 할당](https://dev.epicgames.com/documentation/unreal-engine/memory-insights-in-unreal-engine)을 시간축에서 맞춘다. 첫 진입과 예열 후 실행을 따로 비교한다. [PIE 로딩 범위 조절](https://dev.epicgames.com/documentation/en-us/unreal-engine/dynamic-loading-range-scaling-in-unreal-engine)은 에디터 반복 시간에만 반영한다. |
| 주기적 정지와 서버 메모리 증가 | 반복 입퇴장 후 살아 있는 객체·델리게이트·타이머와 피크 메모리부터 확인한다. [증분 GC](https://dev.epicgames.com/documentation/unreal-engine/incremental-garbage-collection-in-unreal-engine?lang=en-US)는 참조 방식과 워커 접근을 감사한 뒤 별도 실험한다. GC를 미뤄 짧은 시험 구간 밖으로 밀지 않는다. |
| 실제 Linux 서버의 CPU 비용 | [AWS의 2026-12 Lyra 서버 사례](https://aws.amazon.com/blogs/gametech/faster-unreal-engine-servers-on-aws-graviton-with-amazon-gamelift-servers/)처럼 대표 전투 프로필을 이용한 PGO와 호스트당 프로세스 밀도를 비교할 수 있다. 사용 중인 플러그인의 Linux·아키텍처 지원, 재빌드 비용, CPU 할당과 동일 부하의 p99 및 세션당 비용부터 검증한다. 특정 클라우드나 ARM 채택을 전제로 하지 않는다. |

장기 참고로 [CrowdSplat(2025 개정)](https://arxiv.org/abs/2501.17792)은 관중 표현을, [실시간 머리카락 소프트웨어 래스터화 연구(2026)](https://arxiv.org/abs/2607.04230)는 근접 캐릭터 렌더링을 다룬다. 전자는 제작·장비 교체와 애니메이션 계약이 다르고 후자는 머리카락의 GPU 비용이 실측 병목일 때만 가치가 있다. 이번 후보에서 학습 기반 런타임과 전신 GPU 전환은 제외한다.

## 6. 물리 서버가 생기면 무엇을 바꾸는가

**클라이언트는 공개 로그인 주소만 알고, 로그인 응답이 지정한 게임 서버로 이동한다.** [기존 접속 코드](../../../Source/Project_J/Backend/Project_JOnlineWorldSubsystem.cpp#L1381)에서 이 흐름을 지원한다. 워커 호스트 교체는 등록 정보와 배포 설정에서 해결하는 구성이 적합하다. 개인 PC 주소를 게임 코드에 넣거나 별도 접속 관리자를 만들 필요가 없다. 주소만 입력하면 지금 당장 운영 가능한 상태까지 확인한 것은 아니다.

| 구간 | 현재 코드와 설정 | 호스트가 생겼을 때 인수 조건 |
|---|---|---|
| 로그인 | [클라이언트 Game 설정](../../../Source/Project_J/Backend/Project_JOnlineWorldSubsystem.h#L194)의 `NakamaClientUrl`을 읽는다. [로컬 시험](../../../Infra/scripts/test-local-native-backend.ps1#L421)은 실행 시 주입한다. 저장소의 Config에는 이 키의 배포값이 없다. | 스테이징·운영별 공개 HTTPS 주소를 패키지 Game 설정에 반영하고 최종 실행값을 확인한다. 로컬 루프백 HTTP 예외에 의존하지 않는다. [Blueprint 호출 가능 함수](../../../Source/Project_J/Backend/Project_JOnlineWorldSubsystem.h#L59)와 [시험 호출](../../../Source/Project_J/Testing/Project_JOnlineLoginFixture.cpp#L545)은 확인했다. 실제 로그인 화면의 인증·캐릭터 선택·대기열·취소 연결은 패키지에서 확인해야 한다. |
| 서버 등록 | [호스팅 모드](../../../Source/Project_J/Backend/Project_JNakamaServicePort.cpp#L12)에서 [게이트웨이](../../../Source/Project_J/Backend/Project_JGatewaySubsystem.cpp#L271)는 `PROJECT_J_GATEWAY_URL`을 사용한다. [GameMode](../../../Source/Project_J/Game/Project_JGameMode.cpp#L85)가 `PROJECT_J_CHANNEL`과 `PROJECT_J_ENDPOINT`를 읽는다. | 서버에서 접근 가능한 Nakama와 클라이언트에서 도달할 수 있는 게임 주소·외부 UDP 포트를 따로 검증한다. 잘못된 채널·주소, 임대 상실, 미준비 상태는 신규 입장이 차단되는지 확인한다. 키는 서버에만 주입한다. |
| 접속과 입장 | [로그인 응답 처리](../../../Source/Project_J/Backend/Project_JOnlineWorldSubsystem.cpp#L1495)에서 티켓과 목적지를 보관하고 이동한다. [도착 시점](../../../Source/Project_J/Backend/Project_JOnlineWorldSubsystem.cpp#L1585)에 연결 호스트와 포트가 일치할 때만 티켓을 제출한다. [서버 승인](../../../Source/Project_J/Game/Project_JGameMode.cpp#L260) 후 입장한다. | 실제 외부망에서 DNS 이름, 포트 변환, 접속을 검증한다. 목적지 불일치·티켓 만료·중복 사용·대기 중 이탈·재접속을 시험한다. [예약된 지역 이동](../../../Source/Project_J/Backend/Project_JOnlineWorldSubsystem.cpp#L1404)은 이미 받은 티켓을 사용한다. 전투 권위는 UE 서버 한 곳에 둔다. |
| 운영과 복구 | [워커 Compose](../../../Infra/deploy/compose.regions.yaml)에서 채널 11·12는 각각 외부 UDP 8111·8112를 내부 7777로 전달한다. 상태 포트 9111·9112는 루프백에 둔다. 영속 Saved와 SQLite Outbox는 채널별로 분리한다. | 두 호스트에 나눌 때는 각 호스트에서 해당 서비스만 실행한다. 중복 채널·볼륨 동시 쓰기를 금한다. 건강 검사 외에 실제 로그인과 첫 이동·피해·저장·재접속까지 확인한다. 미처리 저장·중복 보상과 임대 회수를 대조한다. |

다음은 클라이언트 패키지의 **설정 위치 예시**다. 예약 도메인이라 실제로 연결되지 않는다. 계정 토큰이나 서버 키를 넣지 않는다. 이 파일은 설정을 변경하지 않는다.

```ini
[/Script/Project_J.Project_JOnlineWorldSubsystem]
NakamaClientUrl=https://login.example.invalid
```

### 권장 검증 순서

1. **지금 한 PC에서** 기존 측정과 [로컬 백엔드 시나리오](../../../Infra/scripts/test-local-native-backend.ps1)를 구분한다. 성능용 자동 접속이 성공해도 온라인 티켓 입장이나 저장을 검증한 것은 아니다. 같은 장면으로 렌더 유무를 비교해 CPU 경쟁의 민감도를 본다. 에디터와 패키지, 물리 호스트를 동시에 바꾸면 원인을 분리하기 어렵다.
2. **배포물 준비**. [현재 엔진 및 Linux 패키징 조건](../../../Infra/deploy/agones/k3s-local-setup.md#L24)과 [Epic 전용 서버 절차](https://dev.epicgames.com/documentation/unreal-engine/setting-up-dedicated-servers-in-unreal-engine?lang=en-US)를 따른다. Launcher 설치본의 Editor `-server`와 [Project_JServer 타깃](../../../Source/Project_JServer.Target.cs)을 구분한다. Server 지원 엔진·Linux 도구·플러그인·SQLiteCore를 준비하고 지도 Cook, 클라이언트와 서버의 빌드 ID·콘텐츠 해시·프로토콜 27·Mover·NetworkPrediction을 맞춘다. 기존 2워커 구성을 쓸 때는 [스테이징 DB와 SQL 036, 인증·Nakama](../../../Infra/deploy/agones/region-routing.md#L153)를 먼저 준비한다.
3. **물리 호스트 한 대 추가**. 게임 서버를 옮긴 뒤 같은 패키지 클라이언트로 테스트 계정 두 개를 연결한다. 공개 로그인부터 티켓 승인과 첫 전투까지 추적한다. 실행 ID·빌드·채널·세대·서버 틱과 연결별 순번을 함께 남긴다. [현 집계기의 로컬 QPC 정렬](../../../Scripts/Validation/Summarize-MoverCrowd.py#L622)은 다른 PC에 적용하지 않는다. 같은 시계에서 잰 구간과 왕복 시간을 우선 사용한다. 시계 오차 범위가 확인되지 않으면 단방향 지연을 산출하지 않는다. 토큰·티켓 원문은 기록하지 않는다.
4. **실제 연결 수 확장**. 2→16→32→64→96→127을 제안한다. 각 단계에서 AI를 줄여 총 200명을 고정한 대조와 실제 인원만 늘리는 대조를 분리한다. 부하 생성기의 CPU·프레임·회선 포화도 확인한다. [전용 설정](../../../Config/DedicatedServerEngine.ini)과 [엔진 연결 한도](ProjectJ_MMO_Dense_Combat_2026-12-13.md#L193)를 존중한다. 127명을 넘는 단일 전장과 여러 채널의 접속 합계는 별도 목표다.
5. **장애와 교체**. [기존 종료 절차](../../../Infra/deploy/agones/region-routing.md#L174)대로 신규 입장 차단, 드레인, Outbox 소진을 확인한다. 120초가 지나도 미완료라면 볼륨을 보존하고 처리 키와 복구 결과를 대조한다. 실패하면 호환되는 클라이언트·서버·콘텐츠 세트를 함께 복구한다. DB 변경은 별도 복구 계획으로 관리한다. 실제 Linux 종료 신호와 재시작은 미검증이다.
6. **호스트가 여러 대가 될 때**. 고정 워커의 배치·장애 복구를 먼저 검증한다. 이후 독립 인스턴스 수요가 변동하면 [Agones GameServerAllocation](https://agones.dev/site/docs/reference/gameserverallocation/)과 [FleetAutoscaler의 준비 여유분](https://agones.dev/site/docs/reference/fleetautoscaler/)을 검토한다. 준비된 서버 할당, 캐릭터 입장권, 지역 소유권은 서로 다른 수명이다. 기존 임대와 영속 저장의 단일 작성자가 유지되는지 검증한 뒤 자동화한다. [Nakama의 권위형 매치](https://heroiclabs.com/docs/nakama/concepts/multiplayer/authoritative/)를 별도 전투 시뮬레이터로 추가하지 않는다.

**이번 범위**는 코드 검토와 로컬 측정, 자료 조사와 배포 경계 확인까지다. 새 배포, 외부 접속, DB 변경, 자동 증설, 엔진 패치, 패킷 사전 생성과 추가 GPU 실험은 수행하지 않았다.
