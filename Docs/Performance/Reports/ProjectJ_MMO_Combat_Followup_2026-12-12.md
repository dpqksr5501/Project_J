# 200명 동시 공격과 소셜 후속 검증 · 2026-12-12~13

[30개 과제](../Planning/ProjectJ_MMO_Architecture_Plan_2026-12-12.md) · [앞선 구현과 기준값](ProjectJ_MMO_Implementation_2026-12-12.md) · [서버 연결 절차](../../../Infra/deploy/agones/region-routing.md)

## 전투와 연출의 비용을 나누어 본 결과

기존 Spellblade R은 200명 모두 비행 모드로 바뀐다. 지상 공격은 기본 장비와 입력을 유지하고 좌클릭을 동시에 보내는 `-GroundCombat`으로 분리했다. 로컬 플레이어 1명과 AI 컨트롤러가 맡은 플레이어 캐릭터 199명이 참여한다. 독립 실행 월드라서 권위 충돌·GAS와 화면 연출이 함께 돈다. 이 시험으로 200개 실제 접속의 성능을 추정하지 않는다.

- [군중 시험](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp)과 [실행 스크립트](../../../Scripts/Validation/Measure-RenderedCrowd.ps1)는 요청 수, 관찰한 몽타주, 공격 중 지상 유지, 종료 후 몽타주 정리를 검사한다. 별도의 망토 시험이나 분산 입력을 지상 동시 공격에 섞을 수 없다.
- [집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py)의 `active_including_onset`은 동시 재생이 관찰된 첫 1초도 보존한다. 캡처 요청과 다음 두 프레임은 뺀다. 지상 공격의 대표값에는 이 구간을 쓰며 기존 R 대표값은 첫 1초를 제외한다. 양쪽 모두 스크린샷, 첫 1초, 전체 구간과 동시 재생 구간을 구별한다.
- 1280×720 D3D12 오프스크린, Dense, Near, Strafe, 원격용 망토, 로컬 기본 품질, 오디오 꺼짐. 밀리초 단위이며 모든 유효 표본에서 200명이 렌더링되고 공격 중 공중 판정은 0이었다. 20개 미만 표본의 최근접 순위 p95는 최댓값이다.

| 지상 200명 | 표본 | 프레임 중앙값 | 프레임 p95 | 게임 스레드 p95 | GPU p95 | 33.33ms 초과 |
|---|---:|---:|---:|---:|---:|---:|
| 변경 전 | 16 | 56.84 | 101.16 | 87.39 | 13.13 | 16 |
| 변경 후 | 19 | 50.94 | 75.97 | 67.51 | 12.47 | 19 |
| 변경 전 추적 | 20 | 50.40 | 71.01 | 59.05 | 15.06 | 19 |
| 변경 후 추적 | 22 | 48.74 | 59.07 | 50.68 | 12.63 | 22 |

[연출 컴포넌트](../../../Source/Project_JCharacter/Private/Components/Project_JCombatPresentationComponent.cpp)의 플레이어 판별은 AI가 이 프로세스에서 조종하는 캐릭터도 로컬 플레이어로 간주했다. 이제 기존 로컬 플레이어·탑승자 판별 함수를 이용한다. 로컬 시점, 위험 경고와 명시적으로 정확한 타이밍이 필요한 효과는 보호한다. NPC의 기존 정책은 유지한다. [수명 회귀](../../../Source/Project_JCharacter/Private/Tests/Project_JPresentationRecoveryTests.cpp)에서 AI 조종, 경고 종료와 예산 복귀를 확인했다.

- 변경 전 지상 추적에서 65.6863661~66.0277932초의 5틱에 근접 이벤트 6,601건, 서버 판정 함수 진입 3,305건, 연출 시작 통지 400건이 모였다. Niagara 컴파일 요청 1회에 약 11.82ms가 포함됐다. 실제 피해 건수와 구분한다.
- 변경 후에도 연출 시작 통지 400건이 있었다. 새 추적 구간에 원격 예산 진입 398건, Niagara 생성 시도 33건이 기록됐다. 생성 시도는 첫 틱 5건, 이후 7틱에 4건씩이었다. 메시·오디오 경로와 재시도, 만료된 루프가 있어 400에서 33을 뺀 값을 누락 건수로 쓸 수 없다. 근접 이벤트는 7,336건, 서버 판정 함수 진입은 3,958건이었다. 서로 다른 틱 수와 충돌 결과, 에디터 컴파일 영향 때문에 순수 성능 향상률을 주장하지 않는다. 전투 판정이나 다른 GAS 리스너에게 전달되는 이벤트를 임의로 생략하지 않았다.
- **200명 30fps는 미달이다.** 짧은 공격에서 효과가 끝나기 전에 대기 중인 선택 연출을 얼마나 표시할 수 있는지, 혼합 직업·실제 카메라에서 잔상과 실루엣이 충분한지는 추가로 봐야 한다.

## 예측과 병렬 대기

비행 공격은 같은 빌드에서 기본, 병렬, 병렬, 기본 순으로 실행했다. 활성 표본에 대한 p95다. 게임 스레드에서 관측한 궤적 시간은 카운터 구간 차이이며, 지연 측정된 게임 스레드 전체 시간에서 빼지 않는다.

| 비행 200명 | 표본 | 궤적 GT | 전체 GT | 프레임 |
|---|---:|---:|---:|---:|
| 기본 1 | 67 | 2.53 | 44.87 | 66.89 |
| 비행도 병렬 1 | 71 | 1.23 | 44.86 | 55.46 |
| 비행도 병렬 2 | 71 | 1.23 | 49.14 | 63.90 |
| 기본 2 | 66 | 2.62 | 51.20 | 58.21 |

[예측 모드](../../../Source/Project_JCharacter/Private/Animation/Project_JPreparedAnimTrajectory.cpp) 2는 두 번 모두 궤적의 GT 점유를 줄였다. 전체 프레임 p95 개선은 역순에서 재현되지 않았다. 모드 1을 유지한다.

- 별도 비행 추적에서 78틱의 프레임당 평균은 게임 스레드의 `Calc SkelMesh Bounds` 5,450회·독점 시간 5.01ms, `PreUpdateAnimation` 600회·1.53ms, 리타겟 스냅샷 200회·1.11ms였다. 공격이 끝난 189틱의 바운드 계산은 352회·0.39ms였다. 작업자 CPU나 중첩 구간을 더해 프레임 시간으로 쓰지 않는다.
- [Epic의 틱 우선순위 설명](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Engine/FTickFunction?application_version=5.8)을 참고해 로컬 망토 틱 우선순위를 실험했다. 1.2초 이후 동시 재생이 안정적인 76틱과 67틱에서 시작 시점은 틱 시작 후 평균 21.14→24.32ms, 완료 내부 대기는 9.91→10.51ms였다. 첫 1초까지 포함해 인접 행도 유효한 새 집계 방식은 99틱과 86틱, 대기 9.63→10.46ms였다. 실행을 앞당기지 못해 변경을 원복했다. 포즈 선행 의존성은 유지한다.
- 물리 병렬 실행을 끈 진단 실행에서 프레임 p95가 111.23ms, 공유 바운드 캐시를 켠 실행에서 55.44ms였다. 기본 정책을 유지한다. [Lister 등의 군중 렌더링 논문](https://diglib.eg.org/server/api/core/bitstreams/c66ca1da-10ec-4743-99fa-0dd66f434919/content#page=1)은 GPU 변형 결과 재사용을, [ozz-animation의 샘플링 구현](https://github.com/guillaumeblanc/ozz-animation/blob/master/src/animation/runtime/sampling_job.cc)은 변경된 트랙을 골라 갱신하는 방식을 다룬다. 이 프로젝트에서 포즈·물리 자산·수명 검사가 필요한 바운드 공유의 실제 비용은 별도로 측정했다. 원거리 비전투군의 GPU 인스턴싱 손익은 아직 확인하지 못했다.

## HUD와 오라

- [HUD](../../../Source/Project_J/UI/Project_JPlayerHUDWidget.cpp)는 최대 12행의 표시값을 비교한다. 같은 표시 초 안에서는 진행률만 바꾸고 숨긴 아이콘의 요청과 텍스처 참조를 해제한다. 화면 재구성 때 다음 통보가 없는 무한 효과도 현재 모델에서 다시 채운다. [행 교체·표시 회귀](../../../Source/Project_J/Private/Tests/Project_JStatusHUDDeltaTests.cpp)와 카운트다운, 수명, 아이콘 시험을 통과했다.
- [지속 오라](../../../Source/Project_JCharacter/Private/Combat/Project_JGameplayCue_PersistentAura.cpp)는 완료한 로딩 토큰을 오라 종료까지 붙들던 문제를 수정했다. 전달 중 자산 보호와 실제 재생 컴포넌트의 참조는 유지한다. [콜드 로드 시험](../../../Source/Project_JCharacter/Private/Tests/Project_JSkillArchitectureTests.cpp)에서 50개 활성화의 99개 사운드 요청은 한 로드 그룹을 공유했고 전달 후 토큰과 그룹이 모두 0이었다. 재생 호출은 시험용 오디오 브리지에서 검증했다.

## MainWorld 이동과 메모리

[PIE 이동 시험](../../../Scripts/Validation/Measure-MainWorldFlight.py)에 관측 시각, 실제 탑승 클래스, 스트리밍 미완료 구간과 마지막 상태를 추가했다. [별도 실행기](../../../Scripts/Validation/Measure-FlightPressure.ps1)는 대상 에디터 프로세스만 외부에서 250ms 간격으로 관찰한다. 탑승 후 32초간 상승·선회·강하·회복·순항을 수행했다. 각 실행은 별도의 에디터 세션이며 에셋이나 맵을 저장하지 않았다.

| 로컬 스트리밍 속도 제한 | 이동 거리 | 최고 속도 | 미완료 표본 | 전용 메모리 시작 / 최대 / 종료 | 작업 집합 최대 |
|---|---:|---:|---:|---:|---:|
| 기본 경로 | 577.17m | 32.90m/s | 0 / 125 | 15.19 / 15.25 / 14.58GiB | 8.22GiB |
| 시험 옵션 켬 | 577.67m | 32.84m/s | 0 / 125 | 14.47 / 14.54 / 13.70GiB | 7.95GiB |

두 실행에서 시뮬레이션 약 0.25초마다 World Partition을 확인했다. 이동 중 메모리 표본은 각각 120개이며 관측 간격 최댓값은 270ms와 269ms였다. 상승 구간의 에디터 프레임 간격 p95는 15.73ms와 15.74ms였다. 메모리는 에디터 전체 수치다. 실제로 제한이 발동했는지나 메모리 차이의 원인을 이 비교로 특정할 수 없다. 두 실행에서 `r.PSOPrecaching=1`을 읽었다. 짧은 관찰 사이의 미완료, PSO 누락·지연, 장시간 GC 정지와 셀 상주 상한은 확인하지 못했다.

실행 이름은 `MMO1213Flight`와 `MMO1213FlightClamp`다. `Saved/Validation/Continuation_20261014` 아래 각 실행의 `flight.json`, `editor-memory.csv`, `route-pressure.json`에 원본·표본 수·해시를 기록했다.

## 서버와 데이터

- [024 길드 명부](../../../Infra/migrations/024_guild_chat_membership.sql)는 같은 길드 재가입도 구별한다. 채팅 릴레이와 로그인 기능 버전이 켜진 환경에서 같은 워커의 길드원과 발신자도 한 경로로 처리한다. 발송과 DB 인출 시 자격·세션·차단을 검사하고 UE는 수신자 세션과 가입 ID를 대조한다. 32건 단위 인출, 5초 만료, 재가입·워커 교체·차단 회귀를 확인했다. 장애 시 메시지 유실 가능성은 기존과 같다. 인출 직후의 탈퇴를 이미 보낸 패킷에 소급 적용하지 못한다. 온라인 가입 변경은 재로그인으로 갱신한다.
- [025 파티 명부](../../../Infra/migrations/025_party_membership.sql)는 캐릭터당 파티 하나, 최대 8인, 60초 초대, 리더 이양과 가입 순서 승계, 최종 탈퇴의 삭제 버전을 보존한다. 같은 키 재전송 시 최신 명부를 동봉한다. 기존 `Party_N`과 DB UUID는 별도다. [Nakama 3.25](https://github.com/heroiclabs/nakama/blob/v3.25.0/server/runtime_javascript.go)에서 조건문 안의 RPC 등록은 실제 시작 시 핸들러 식별에 실패했다. [서버 모듈](../../../Infra/nakama/modules/project_j_mmo.js)의 직접 등록과 서버 인증 후 환경 확인으로 고쳤다. `PROJECT_J_PARTY_API=1`이 없으면 `DISABLED`를 반환한다. 이 API는 UE 파티 명부·채팅·던전 권위로 아직 사용하지 않는다.
- [네이티브 통합 시험](../../../Infra/scripts/test-local-native-backend.ps1)에서 `-VerifyPartyApi`는 격리된 PostgreSQL과 Nakama를 사용한다. 두 캐릭터의 다른 워커 ID를 입장 계약으로 발급하고 초대 한 건에 수락 두 건을 경합시켰다. 한 번만 반영됐고 생성 영수증 재전송에서도 최신 두 명이 보였다. 양 서비스 재시작 후 옛 세션 차단, 새 로그인 명부, 이양·강퇴·삭제 버전 5를 확인했다. 두 물리 서버나 두 UE 파티 화면 시험은 아니다. 기본 꺼짐 상태의 `-VerifyGameChat`은 실 UE 두 클라이언트와 DB를 사용했다. 수신 화면의 길드 메시지와 DB에 기록한 수신자·발신자 각 한 건을 대조했다. 발신자 화면에서 한 건을 직접 세지는 않았다.
- [호스트 검증](../../../Scripts/Validation/Run-SplitHostCohort.ps1)은 통신량 누락·반올림, 틱 시간축, 부하 실패, 연결 ID·원격 주소·실행명·시작과 종료, 최종 보스 체력 확인 수를 대조한다. [합성 시험 23건](../../../Scripts/Validation/Test-SplitHostCohort.ps1)과 앞선 8인 루프백 두 기록을 통과했다. 1인당 초당 송신량 59,600바이트 기준에서는 59,544.079와 59,618.028 중 뒤 기록이 초과하여 전체 실패가 됐다. 60,000에서는 둘 다 통과했다. 이 기준은 검증용이다. 로그로 양 호스트의 ID를 일대일 대응시키거나 개별 효과 수신을 증명할 수 없다.
- [영역 재생기](../../../Scripts/Validation/Replay-RegionBoundary.py)는 기존 한 방향 입력을 유지하면서 두 직사각형의 가로·세로 경계를 비교한다. `--grid 4 3 --axis x --split 2 --spawns 0 0 3 2 --budget-us 100`은 첫 좌표부터 행 우선으로 펼친 12개 셀의 `work_us`, `occupants`, `move_us`와 `edge_us`의 축별 절단 비용 배열 `x` 세 개와 `y` 두 개가 필요하다. 각 절단 비용은 장거리 상호작용을 포함한 해당 경계의 총 추가 비용이다. 축 전환 때도 기존과 새 소유권이 다른 셀만 이동으로 계산한다. 두 워커의 시작 위치를 보존하고 한도·최소 개선율·연속 관찰·대기 시간을 모두 적용한다. 한 시점당 계산량은 셀 수에 선형이고 실제 배치는 바꾸지 않는다. `--self-test`는 4×3 격자의 모든 시작점과 가능한 경계 조합을 직접 소유권 계산과 대조한다.

## 재현과 남은 범위

1. 설치 엔진의 direct UBT로 `Project_JEditor Win64 Development` 빌드에 성공했다. `MMO1212NextVerify/Automation/index.json`에서 선택한 49건의 이름을 모두 대조했다. 실패·경고 동반 성공·미실행은 0개다. PGlite 전체 12개 출력 그룹, PostgreSQL 16 반복 적용, 네이티브 파티·채팅 통합도 통과했다.
2. `Saved/Validation/WholeProjectAudit_20261013` 아래 `MMO1212Next` 접두사 뒤에 지상은 `Ground`, `GroundBudget`, `GroundTrace`, `GroundBudgetTrace`, 비행은 `FinalControl`, `FinalPredict`, `PredictRepeat`, `ControlRepeat`를 붙인다. 우선순위 대조는 `Trace`와 `EarlyTrace`다. 시험용 우선순위 변경은 이후 제거했다. 각 실행의 manifest와 검증 결과를 함께 사용한다. 다음 예시는 새 이름으로 실행한다.

```powershell
pwsh -File Scripts/Validation/Measure-RenderedCrowd.ps1 -RunName NewGround200 -Count 200 -Movement -LocalPlayer -CrowdLayout Dense -LocomotionMetrics -MemoryReserveMiB 4096 -Attackers 200 -TrajectoryMetrics -RemoteVariants -GroundCombat -Trace
python -B Scripts/Validation/Summarize-MoverCrowd.py Saved/Validation/WholeProjectAudit_20261013/NewGround200 --output Saved/Validation/WholeProjectAudit_20261013/NewGround200/summary.json
```

3. 망토 분석에는 해당 추적에서 아래 명령으로 내보낸 `Schedule/Dispatch.csv`를 넣고 집계기에 `--schedule`을 추가한다. 경로는 실행별 절대 경로로 지정한다. 게임 스레드 틱 수·시간차, 인접 활성 표본, 망토 작업 한 건과 완료·월드 갱신 순서를 검사한다. 완료 안에 포함된 대기만 합치고 중첩은 한 번만 센다. 단일 로컬 망토가 있는 시험에 한정된다.

```text
TimingInsights.ExportTimingEvents "Schedule/Dispatch.csv" -threads="GameThread" -timers="*FEngineLoop*Tick*,*ClothTickFunction*ExecuteTick*,*EndParallelClothTask*,*WaitUntilTasksComplete*,*World*SendAllEndOfFrameUpdates*" -columns="TimerName,StartTime,EndTime,Depth"
```

4. `Saved/Validation/Continuation_20261014/MMO1212NextLive`에서 전용 서버, 렌더링 클라이언트 하나, 헤드리스 연결 셋을 사용했다. Iris 4연결·4타격, 효과 품질 3, 원격 천 정지, 지상 경고와 지연 경고 검사가 통과했다.
5. **미완료** 항목은 200명 30fps, 혼합 직업·실제 전장과 오디오 장치, 장거리 월드의 메모리·GC·PSO·GPU 패스 측정, 재접속 없는 경계 이전과 양쪽 가시성·전투·AI 동기화, 실측 셀 비용과 동적 권위 이전·복구, 파티 API의 UE 연동과 온라인 길드 변경, 여러 물리 호스트의 장시간 부하·장애 회복이다. 앞선 보고서의 다른 미검증 조건도 유지한다. 패키징·Cook·운영 배포는 실행하지 않았다.
