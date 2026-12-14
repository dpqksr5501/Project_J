# UE 5.9 빌드와 200명 네트워크 시험의 경고 · 2026-12-15

[직전 클라이언트 시험](ProjectJ_MMO_Client_2026-12-15.md)의 `PerfDec85`와 `PerfDecRHI14`에서 시작했다. 경고를 줄이기 위해 부하 기준·로그 수준·서버 역할·재질 에셋을 변경하지 않았다.

## 궤적 이력과 컴파일

[준비된 궤적](../../../Source/Project_JCharacter/Private/Animation/Project_JPreparedAnimTrajectory.cpp)의 C4996은 `UpdateHistory_TransformHistoryWithRotation`에 붙은 `UE_EXPERIMENTAL`에서 나왔다. 안정 API `UpdateHistory_TransformHistory`로 샘플 간격과 평행 이동을 계산한다. 직전 월드 회전과 현재 월드 회전 차이에서 Mover의 각속도에 의한 회전을 빼고, 남은 발판 회전만 현재 위치를 중심으로 과거 위치와 방향에 적용한다. 회전 이력을 생략하지 않는다. `ProjectJ.Mover.TrajectoryHistory`에서 자체 회전과 발판 이동, 이력 샘플을 추가하는 경우와 유지하는 경우를 검사하고 엔진 예측기와 시각·위치·방향을 대조한다.

## 실행 환경

[시험 호스트](../../../Scripts/Validation/EditorFixtureHost.ps1)는 명시적으로 선택한 비대화식 에디터 프로세스에서만 적용한다.

- [네트워크 시험](../../../Scripts/Validation/Measure-Network.ps1)은 게임과 전용 서버에서 편집기 위젯을 등록하던 TEDS 초기화를 제외한다. `TEDS.Enable`은 읽기 전용이므로 모듈 시작 전에 전달한다. 기존 세 도구를 개별 제외해도 `AllToolsets → TextureGraphToolset → TextureGraph` 의존성이 런타임 모듈을 다시 가져왔다. 두 하위 플러그인만 추가로 제외한 Probe1에서 재현했고 상위 도구 묶음을 제외한 Probe2에서 해소됐다.
- [이동 회귀](../../../Scripts/Validation/Run-PlayerLocomotionRegression.ps1)는 UnifiedError와 StructuredLogFormat이 영문 리터럴을 검증하므로 해당 프로세스를 영어로 시작한다. 테스트마다 한영 현지화 리소스를 교체할 필요가 없다. 편집기 Python 테스트 탐색에 필요한 `BlueprintToolsets`는 명시한다. 15차의 결과표에는 통과로 나온 탐색 오류를 16차에서 시작 로그까지 확인했다. 평소 한국어 에디터와 MCP, 패키징 구성은 유지한다.

## 전용 서버의 재질 경고

UE 5.9의 `BaseEngine.ini`는 `MaterialExpression`을 서버 제외 클래스로 둔다. 저장된 패키지에 `bNotForServer`가 기록된다. 에디터 전용 서버에서 `FLinker::FilterExport`는 이 플래그와 `bNotAlwaysLoadedForEditorGame`을 보고 해당 객체를 읽지 않는다. 한편 `UMaterial::PostLoad`가 null을 제거할 때 `LogDroppedMaterialExpressions`는 이 경우도 누락된 클래스로 보고한다. NullRHI를 쓴 두 번째 클라이언트에는 같은 경고가 없었다.

[서버 재질 검사](../../../Source/Project_JCharacterEditor/Private/Tests/Project_JServerMaterialTests.cpp)는 렌더링 에디터에서 실제 표현식을 읽어 소속 재질과 서버 제외 플래그를 확인한다. `PerfDecRHI17`에서 `-ProjectJMaterialServerLog=<PerfDec86의 Server.log 절대 경로>`와 `Automation RunTests ProjectJ.Warnings.ServerMaterialExports`로 **재질 121개 각각의 수량과 표현식 1,632개**를 대조했다. 이 중 프로젝트 재질은 37개다. 옵션이 없으면 엔진 기본 WorldGridMaterial 하나만 검사한다.

[UE 5.9 소스 엔진용 수정안](../../../Scripts/Maintenance/UE5.9-DedicatedMaterialExpressions.patch)은 전용 서버 링크 필터와 실제 필터 표시, 소유 재질, 이미 로드된 표현식 타입, 개수 일치, 실패한 내보내기와 누락 클래스가 없음을 요구한다. 불일치와 일반 에디터 경로에서는 원래 진단이 남는다. 설치 엔진 소스에 대해 `git apply --check --ignore-space-change`만 검증했다. 설치된 바이너리를 수정하지 않았으므로 실제 전용 서버 로그에는 여전히 121건이 나온다. 이 패치는 소스 엔진에서 컴파일·실행 및 실제 클래스 누락 회귀 확인이 필요하다. 진단을 없애려고 저장된 에셋이나 서버 제외 목록을 바꾸지 않는다.

## 접속 중 패키지 처리

`PerfDec86`의 추가 계측으로 368.98ms 지연이 한 번의 지연된 PostLoad 처리에서 발생함을 확인했다. `PerfDec87`은 자산 이름을 출력하는 CPU 채널이 빠졌고, 실행 중 소스 엔진용 패치 파일이 추가돼 전후 파일 일치 검사가 실패했다. 결과에서 제외했다.

`PerfDec88`은 [이전 시험](ProjectJ_MMO_Client_2026-12-15.md)의 기본 프리셋 명령에 `-RenderedClientTrace -RenderedAssetLoadTrace`를 함께 추가했다. 로딩 경고를 자세히 계측하는 옵션은 평상시에 꺼진다. Unreal Insights의 GameThread에서 시작 후 18.243초 부근의 `ProcessAsyncLoading` 359.382ms 중 `/Game/Animation_Logic/Rigs/CR_ProjectJ_Manny_FootPlacement` 359.352ms, 그 안의 `ControlRigBlueprint_PostLoad` 359.314ms였다. 각 시간은 중첩된다. 다른 시점의 같은 리그 클래스 Preload도 182.131ms였다. 이 결과는 에디터의 비쿠킹 경로다. 패키징된 클라이언트에도 동일한 비용이 발생한다고 보지 않는다.

`PerfDec89`에서 이 리그만 5.9로 다시 저장한 뒤 진단 옵션 없이 같은 네트워크 시험을 실행했다. 뼈·부모·기준 로컬 변환 161개, 그래프 43개, 노드 1,236개, 연결 1,253개, 상위 핀 경로·형식·기본값의 비교 기록이 일치했으나 354.14ms 경고가 재현됐다. 단순 버전 재저장은 해결책에서 제외하고 원본 SHA-256 `fb549b3bce72d96cb7f7f76567cb91151f819c4bfc4aebd0ddd6777ab11fc8f7`으로 복원했다. 리그나 선요청을 제거하거나 동기 로딩으로 지연을 옮기지 않았다.

## 검증 범위

- 설치 엔진의 UnrealBuildTool로 `Project_JEditor Win64 Development` 빌드 성공. `PerfDecRHI16` 렌더링 26개와 `PerfDecAuto16` 이동 회귀 185개에서 실패·경고 포함 성공·미실행이 없고 두 시작 로그에서도 경고와 오류가 없었다. 두 시험 집합은 겹친다. 이후 재질 검사 추가 빌드와 `PerfDecRHI17`의 개별 검사도 성공했다.
- 전용 서버와 로컬 클라이언트 두 개, 복제 플레이어 200명, 공격 NPC 32기, 관찰자 Niagara 132개 조건이다. 서버의 부하 상승 알림은 실제 p95와 유지 시간을 검사하는 운영 신호다. 86에서 20.70ms와 27.46ms에 단계가 올랐다. 경고를 일반 로그로 내리거나 임계치를 완화하지 않았다.
- 대화식 에디터와 외부망, 패키징, 엔진 소스 빌드는 검사하지 않았다. 시작 도구 구성은 위 실행기의 시험 프로세스만 바꿨다. 로딩 시간 측정을 켠 실행은 추가 경고가 나오며 성능 비교용으로 사용하지 않는다.

실제 네트워크 시험 86·88·89는 통과했고 87은 실패로 보존했다. 이동 회귀 실행기에 결과표 밖의 Python 탐색 오류 및 해당 시작 경고를 거부하는 검사를 추가했다. 보존한 15차 로그에서 거부, 16차 로그에서 통과를 확인했다. 원본 리그로 복원한 뒤 최종 `PerfDecAuto18` 186개 전부가 통과했다. 실패·경고 포함 성공·미실행은 각 0건으로, 프로세스 로그에도 경고와 오류가 없었다.

[중앙 보관 규칙](../../Maintenance/Local_Archive_Policy.md)에 따라 UE 5.9 경고 진단 PerfDec86~89의 측정 CSV 및 로딩 트레이스 37개, 논리 크기 1,137,415,005바이트를 01_PerformanceTraces와 02_Measurements에 등록했다. 87은 전후 검사 실패 기록이며 검증에서 제외한다. INDEX.csv의 oldPath·중앙 위치·크기·SHA-256을 Deduplicated.jsonl의 original·preserved·bytes·sha256과 대조한다. 원본 경로가 비어 있을 때만 해시 확인 후 동일 볼륨 하드링크를 복원하고 파일 동일성과 해시를 재확인한다.
