# 런타임 적용과 회귀 점검

2026-12-15 · 공식 UE 5.9.0 CL 61469031 · Win64 Development Editor

[직전 200명 측정](ProjectJ_MMO_AirCompletion_2026-12-15.md)에서 사용한 이륙·착지 갱신 반납과 접속 선로딩을 유지했다. 354.14ms는 에디터 접속 도중의 패키지 처리 경과 시간이다. 별도 표본의 공용 Control Rig 로드가 대부분을 차지했다. 이 비용 일부를 첫 플레이 프레임 앞으로 옮긴 조치다. 엔진 설치는 바꾸지 않았다. 프로젝트에서 관리하는 Mover와 NetworkPrediction 플러그인은 설치본과 구분한다.

## 실제 오류와 검사 오류

- [게이트웨이](../../../Source/Project_J/Backend/Project_JGatewaySubsystem.cpp)는 응답 본문을 제한된 수신 버퍼 하나로 읽는다. 이전에는 한도를 넘긴 청크의 수신 길이를 0으로 바꿔 curl이 소켓 쓰기 실패로 처리했다. 이제 처음 넘을 때 메모리를 반환하고 HTTP 작업으로 취소한다. 이후 청크와 부분 결과는 버린다. 스트림 잠금 안에서 취소하거나 변경 요청을 임의로 재전송하지 않는다. [로컬 HTTP 검사](../../../Source/Project_J/Private/Tests/Project_JGatewayHTTPTests.cpp)는 본문 일부만 보내고 대기하는 피어가 먼저 연결 종료를 관측하는지와 변경 요청의 결과 미확정 처리까지 검사한다.
- NPC PrototypeCleave의 저장된 원본 식별값이 현재 제작 입력과 달랐다. 원래 LFS 객체의 SHA-256은 `251c8301571070624642b7ea2df5b034db607005b1d5482f57ea5794a2ad7092`다. 같은 골격에서 키 34개가 모두 일치했다. 별도 프로세스에서 다시 계산한 식별값까지 확인한 뒤 기존 RAW 베이크 도구로 해당 공격 하나만 저장했다. 식별값은 `ed092db9…`에서 `0e6ecfe4…`로 갱신됐다. 과거에 바뀐 입력 하나를 특정할 수는 없다. 에디터 재실행 후 원본 검증과 전체 구조 비교를 모두 통과했다.
- [공격 피해 검사](../../../Source/Project_JCharacter/Private/Tests/Project_JAuthoredDamageTests.cpp)는 LR1을 검 궤적 경로로 판정하고 있었다. 공격 정의에 따라 실제 몽타주의 지면 발동 노티파이를 호출한다. 바닥과 캡슐이 있어야 하며 검 중복 판정은 거부돼야 한다. 노티파이를 두 번 호출해도 체력은 100에서 90으로 한 번만 감소한다. 이 검사는 노티파이 디스패치를 직접 호출하므로 애니메이션 전체 재생과 구분한다.
- [전투 연속성 검사](../../../Source/Project_J/Testing/Project_JAnimationBudgetCombatTests.inl)는 단일 Mover 프레임을 주입한 후 바닥 없이 추락하고 위치를 외부에서 덮어썼다. 완료 시 Z 변화량 −2666cm가 이동 성공 조건에 포함됐다. 바닥에 안착한 두 캐릭터로 검사하고 중단 조건과 성공 기준에 수평 이동만 사용한다. 예산 적용 전후 모두 완료 시 X 126.657cm, Z 0cm, 피해 1회, 콤보 창 1회였다. 중단 시험은 X 11.045cm에 도달한 뒤 실행됐다. 시험용 0.1ms 설정은 해당 프로세스에만 전달한다.

## 원격 포즈와 보간 수명

- [지상 상태 선택](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.Logic.cpp)에서 예측 데이터 생성과 ABP Pose History 노드의 실제 게시 사이에 다음 단계의 검색이 먼저 실행될 수 있었다. 온라인 채팅 접속 중 TraversalTransitions가 0.23초 미래를 빈 이력으로 질의했다. 원본 이력 노드를 유지하며 준비 중인 상태만 보류하고 다음 유효한 갱신에서 현재 상태로 선택한다. 공중 경로 진입과 재초기화·해제 때 대기 상태를 버린다. 서버에 추가 예측을 요구하지 않는다.
- [온라인 접속 시험](../../../Source/Project_J/Testing/Project_JOnlineLoginFixture.cpp)의 빈 Entry 맵에는 채팅 참여자 두 명을 받기 위한 바닥과 출발 지점이 부족했다. 최초 바닥 추가만으로는 출발점 하나가 점유됐을 때 두 번째 플레이어가 발판 밑에 생길 수 있었다. 실제 서버 Z는 4898.150cm와 −40853.687cm였다. 파티 결성 전에 각 클라이언트에서 상대가 사라졌고, 마지막 수신 시각 22224ms에서 시계가 멈췄다. 파티 예외로 재진입할 때 16926·16960ms의 버퍼 차이가 보고됐다. 같은 조건에서도 두 명 모두 위에 생성되는 경우가 있어 재현이 확률적이다. 로그인과 채팅에는 원점 높이에서도 지지되는 바닥을 양측에 설치하고 채팅 시작 지점을 분리했다. 채팅 차단 해제 후 파티를 만들기 전에 두 클라이언트가 서로의 실제 Pawn을 지상에서 관측해야 한다.
- [프로젝트 NetworkPrediction](../../../Plugins/NetworkPrediction/PROJECT_J_PATCH.md)은 보간 대상이 0이 되어도 모델 서비스가 남는다. 클라이언트가 네트워크 조정과 지연된 등록을 끝낸 시점에 모든 모델의 원격 보간 인스턴스가 없을 때만 두 표시 시각을 반납한다. 다음 첫 수신은 기존 늦은 입장 처리를 거친다. 한 모델이라도 남아 있으면 수신 중단과 250ms 초과 경고를 유지한다. 고정 틱, 입력 전송, 롤백, 서버 판정, 실시간 프로토콜을 변경하지 않았다.

## 온라인 검증 환경

[네이티브 백엔드 검증](../../../Infra/scripts/test-local-native-backend.ps1)은 실행마다 분리한 PostgreSQL 16.16과 Nakama 3.25.0을 사용한다. 36개 SQL 마이그레이션이 있는 이 저장소의 검증 도구를 사용했다. 운영 주소나 실제 사용자 데이터에는 접근하지 않았다.

- 무렌더 로그인 클라이언트의 프레임 제한을 해제하면 40초 안에 인벤토리 검사가 끝나지 않았고 Iris의 MaxPreQueueCount 4096 한도에 걸렸다. 별도 계측 시 분할과 퀘스트 청구는 각각 1회였다. 이동 입력 ServerReceiveClientInput은 8192회를 넘겼다. UE 5.9의 NetRPC.cpp와 AttachmentReplication.cpp에서 단일 대상 Ordered RPC도 ReliableQueue를 경유하는 것을 확인했다. 임시 계측은 제거했다. 무렌더 실행 속도를 바꾸는 비교에서 성공했지만 큐 안의 4096개를 개별 추적한 결과는 아니다.
- 로그인·월드 이동 검사 클라이언트는 120fps, 채팅·경계 검사는 기존 30fps로 실행한다. 이는 무제한 시험 부하에 대한 통제다. 제품의 사용자 프레임 제한, Iris 한도와 이동 입력 수를 그대로 두었다. 무제한 고주사율 제품의 장시간 포화 여부는 따로 봐야 한다.
- 전용 서버에 `-useperfthreads`를 전달하고 기존 비대화식 시험 호스트 설정을 공유한다. 편집기 바이너리의 네트워크 시험에서 엔진이 나중에 로드하는 모듈을 Iris 생성 전에 준비한다. 채팅과 경계 검사에 쓰던 가상 코어 수 제한을 제거했다. 수집하지 않는 Trace Server를 동시에 시작하지 않는다. 일반 편집기와 운영 서버 설정은 바꾸지 않았다. UE 로그의 오류·ensure, 모듈 순서, 빈 궤적과 큐 초과를 성공 보고 전 확인한다.

## 검증 증거

- `Scripts/Validation/Validate-MMOArchitecture.py`가 카탈로그 205개 정의, 20개 도메인, 프로젝트 모듈 8개의 의존 관계를 확인했다. 카탈로그 개수는 완성된 게임 기능 수를 뜻하지 않는다. `python -B -m unittest discover -s Scripts/Tests -p "test_*.py" -q`에서 125개가 통과했다.
- `Saved/Validation/PlayerLocomotion/PerfDecReview2/Automation/index.json`은 636개 중 일반 통과 628개, 경고 포함 통과 1개, 실패 7개였다. 이 중 5개는 전용 예산 조건 누락이다. 3차의 게이트웨이 검사와 5차의 전투 연속성·LR1·NPC 검사로 같은 fullTestPath의 결과를 교체하면 636개가 모두 경고 없이 통과한다. 단일 실행 성적과 구분한다. 이후 최종 빌드의 [이동 회귀](../../../Scripts/Validation/Run-PlayerLocomotionRegression.ps1) 6차 190개와 렌더링을 켠 7차 23개가 각각 경고·실패·미실행 없이 통과했다. 6차는 LR1과 저장된 NPC 궤적, 마지막 원격 대상 이탈 후 재진입을 포함한다. 7차는 예산 0.1ms에서 전투 종료 경로 5종과 HTTP·NetworkPrediction을 포함한다.
- `PerfDec109`는 상한을 해제하지 않고 전용 서버, 소켓 클라이언트 두 개, 실제 애니메이션·퀘스트·월드 시계·파티 로스터로 실행했다. 병렬 드라이버와 태스크 허용, 최소 연결 수 2, 실제 필터에서 추적 2명, 상한 60, 허용된 관측 쌍 4개 중 예외 2개였다. 앞의 숫자는 실행 여부를 보여준다. 상한을 넘어선 뒤 누가 제외되는지까지 이 두 명으로 검증할 수는 없다.
- 109차 `Client1/party-summary.csv`와 `Client2/party-summary.csv`는 원거리 파티 합류 22, 이탈 24, 재합류 25단계에서 상대 Pawn이 1→0→1로 바뀌었다. HUD 패널은 최대 8행, 외부 명단 행은 0이었다. 소유자 명단은 서버와 각 17행, 25행이 일치했다. 접속 종료 후에도 남은 화면의 명단은 8행이었다. `animation-observations.csv`에서 전환 후 실제 Neutral 클립과 완료 프레임을 확인했다.
- 로컬 전용 DB와 Nakama 검증은 파티 초대·동시 수락·리더 변경·서버 재시작, 거래소 동시 구매와 길드 출금, 전직 경쟁과 재시도, 채널 변경·복귀를 포함했다. `NativeBackend-edb53a783e8045e387063242627c2cb4`는 `-VerifyPartyApi -VerifyMarketScale`이다.
- `NativeBackend-fa97db4ef5aa4a7c8aff2984410a70a0`은 최종 빌드로 `-VerifyGameChat -VerifyGameLogin -VerifyDungeonAdvancement`를 함께 실행했다. 전용 서버와 클라이언트는 각각 4개 프로세스를 시나리오별로 나눠 실행했다. 양측에 지상 캐릭터가 1명씩 보이는 상태에서 월드 채팅·차단·해제·귓속말·파티·길드·거래소 구매와 우편 1회 지급을 확인했다. 로그인 대기열, 아이템 분할, 퀘스트 보상 40 XP 합계와 완료 이력 2개가 DB와 일치했다. 전직은 출발 시 이력 2개와 활성 2개, 던전 진입과 원위치 복귀 후 이력 3개와 활성 1개였다. 클라이언트 로그 4개에서 경고와 오류가 각각 0건이었다. 서버 경고는 재질에 한정됐다.
- 최초 조건에서 다음 실행에도 이탈이 항상 발생하지는 않았다. 두 명이 모두 같은 바닥에 생성된 실행 중 초기 수신 간격 때문에 667ms 경고도 한 차례 관측했다. 16초 공백과 다른 현상이다. 최종 실행에서는 둘 다 재현되지 않았다. 보간 시계 수정만의 효과는 재현한 타임스탬프를 넣은 단위 검사로 구분하고 실제 연결에서는 109차의 이탈·복귀 결과와 함께 판단한다.

- 8차는 렌더링 가능한 에디터에서 110차 서버 로그를 직접 읽어 재질을 대조하고 전투·NPC·이동·게이트웨이·NetworkPrediction 등 126개를 경고·실패·미실행 없이 통과했다. 2·3·5·6·7·8차에서 동일한 fullTestPath의 최신 결과를 모으면 서로 다른 640개가 모두 성공이다. 6~8차 개수에는 중복된 항목이 있다.

## 200명 혼합 전투 재검증

같은 PC에 전용 서버, 실제 소켓 클라이언트 두 개, AI 소유 플레이어 198명으로 실행했다. 첫 클라이언트는 1080p 렌더링과 효과 품질 3, 두 번째는 무렌더였다. 200명이 보이도록 시험 프로세스의 일반 원격 표시 상한을 해제했다. 109차의 기본 필터 조건과 구분한다. 이전 108차와 같은 입력·그래픽 옵션이다. 동시 표본에서 플레이어 몽타주 200개, NPC 몽타주 32개, Niagara 컴포넌트 132개 중 활성 128개를 관측했다.

시간 단위는 ms다. 혼합 전투와 GPU 열은 중앙값 / p95다. 수신 열은 원격 199명 중 한 번이라도 상태 나이가 250ms를 초과한 인원이며 점프 구간 / 공격 구간 순서다. 네트워크 왕복 시간과는 다르다.

| 시험 | 이동 중앙 | 이륙 최대 | 착지 최대 | 혼합 전투 | 혼합 GPU | 수신 250ms 초과 |
|---|---:|---:|---:|---:|---:|---:|
| 이전 108 | 15.21 | 36.18 | 29.37 | 30.96 / 36.35 | 8.51 / 9.86 | 67 / 14 |
| 110 | 15.18 | 35.95 | 32.72 | 30.62 / 36.60 | 8.36 / 10.00 | 24 / 36 |
| 111 | 14.88 | 36.53 | 34.96 | 30.01 / 36.26 | 8.48 / 10.17 | 36 / 39 |

110·111차의 혼합 전투 동시 구간은 각각 31·33프레임이었다. 33.33ms 초과는 6·4프레임이었다. 111차 착지 최대는 108차보다 5.59ms 늘었다. 혼합 구간 GT p95는 38.61·33.96ms였다. 이전 결과 대비 뚜렷한 프레임 개선으로 판정하지 않았다. GPU에 보간이나 권위 판정을 옮길 근거도 없다. 기능 수정은 유지하고 추가 품질 하향이나 정원 확대는 보류한다.

- [관측 코드](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp)의 InPhase 4가 점프, 5가 공격이다. 110·111차 모두 점프 종료 시 250ms 초과 잔류 인원은 0명이고 공격 중 300ms 초과는 0명이었다. 250ms 목표는 두 구간 모두 미달했다.
- 공격에서 199명 각각의 가장 긴 갱신 간격을 뽑은 뒤 p95를 계산했다. 110차는 서버 송신 묶음 248.58ms, 클라이언트 디코드 264.57ms, 관측 267.39ms다. 111차는 각각 240.71·257.51·257.96ms였다. 111차에서 연속 송신 묶음 쌍 중 250ms 초과는 0건, 디코드 간격은 39건이었다. 송신 간격 자체가 상한에 가까운 상태에서 수신 처리 시점이 영향을 준다. 이 표로 외부망 지연을 추정할 수 없다.
- 두 실행 모두 실시간 클라이언트 로그에는 경고·오류가 없었다. 서버에는 각각 재질 121건과 부하 단계 상승 2건이 남았다. 서버는 p95 20.72·26.86ms, 21.11·26.92ms에서 각각 단계 1·2에 진입했다. 첫 시작 표본을 제외한 접속 구간 최대 프레임은 309.43·322.73ms다. 공용 리그의 기존 354.14ms 경고가 재현되지 않았어도 접속 끊김은 남는다.

### 재현과 한계

새 실행 이름과 사용 가능한 포트를 지정한다. UE 빌드나 다른 에디터 실행과 겹치지 않게 순서대로 실행한다. 전체 네트워크 시험 전에 프로젝트용 PostgreSQL과 Nakama 실행 경로를 준비한다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Run-PlayerLocomotionRegression.ps1 -RunName RuntimeCheckA
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName PartyCheckA -Port 18761 -ClientCount 2 -ServerPerformanceThreads -NoTrace -Animation -PartyRoster -WorldClock -Quests
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName RuntimeMixA -Port 18762 -ClientCount 2 -ServerPerformanceThreads -NoTrace -Animation -RenderedCrowd -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster -IrisCSV -RenderedEffectsQuality 3 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0 -RenderedDeliveryTiming -RenderedNoScreenshots -RenderedHeight 1080 -RenderedMixedCombat -RenderedCrowdWork -1 -RenderedAirInput Original
python -B Scripts/Validation/Summarize-MoverCrowd.py Saved/Validation/GroupD_20260910/RuntimeMixA --event-scopes --output Saved/Validation/GroupD_20260910/RuntimeMixA/summary.json
```

[서버 재질 대조](../../../Source/Project_JCharacterEditor/Private/Tests/Project_JServerMaterialTests.cpp)는 110차 서버 경고의 재질 121개와 클라이언트 전용 표현식 1632개의 소유 관계·제외 표시를 확인했다. 설치 엔진의 재질 진단과 과부하 단계 상승 경고는 남는다. 로그 수준이나 임계치를 바꾸지 않았다. 실제 200개 독립 접속, 외부망·고손실 환경, 패키징, 장시간 서비스, 모든 직업별 제작 에셋과 신규 직업의 실제 지급·해제는 확인하지 않았다. 실험용 GPU 외형, Mass로의 플레이어 전환, 시험용 인원 상한 해제를 제품 기본값으로 설정하지 않았다.

[중앙 보관 규칙](../../Maintenance/Local_Archive_Policy.md)에 따라 PerfDec109~111의 측정 CSV 26개, 논리 크기 78,369,430바이트를 02_Measurements에 등록했다. INDEX.csv와 Deduplicated.jsonl에서 원래 경로와 중앙 위치, 크기 및 SHA-256을 대조한다. 원래 경로가 없을 때만 검증된 중앙 파일의 NTFS 하드링크로 같은 볼륨에 복원하고 동일 파일 여부와 해시를 다시 확인한다. 임시 DB와 로그인 환경은 보관 대상에 포함하지 않았다.
