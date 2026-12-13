# 밀집 전투 애니메이션과 점유 구역의 부하 이전

2026-12-13 · Project_JEditor Win64 Development · UE 5.9 · 단일 PC 로컬 시험

[직전 구역·장비·수신 시험](ProjectJ_Connected_World_2026-12-13.md)과 [이전 P1 분석](ProjectJ_MMO_P1_2026-12-13.md)의 미완료 항목을 이어서 검증했다. 공격 표본은 짧고 서버와 클라이언트가 한 PC의 CPU를 공유한다. 아래 숫자로 접속자 상한이나 서비스 프레임을 예측할 수 없다.

## 200캐릭터 전투

UE 전용 서버, 클라이언트 2개, 추가 서버 구동 캐릭터 198개를 사용했다. 관찰자는 D3D12 1280×720, 로컬 캐릭터 1명과 원격 199명이다. 지상 공격과 전체 명단을 유지했다. 연결당 500000바이트/초와 Iris 일반 전송당 16패킷 설정은 이 실험에 한정된다. 아래 표는 동시에 몽타주 200개가 실행되고 캡처 영향 프레임을 제외한 표본이며 단위는 ms다. GT는 게임 스레드다.

| 실행 | 표본 | 프레임 p50 / p95 | GT p50 | GPU p50 | 33.33ms 초과 | 포즈 유지 / 몽타주 전용 p50 |
|---|---:|---:|---:|---:|---:|---:|
| GridFull01 전체 포즈 | 11 | 55.98 / 95.94 | 51.04 | 9.87 | 11 | 0 / 0 |
| GridClock02 명시적 설정 | 15 | 39.82 / 67.61 | 39.01 | 9.59 | 15 | 72 / 34 |
| GridClock03 동일 몽타주 인스턴스 확인 추가 | 16 | 40.56 / 71.67 | 36.09 | 9.86 | 14 | 68 / 30.5 |
| GridMediumFull05 중간 품질 전체 포즈 | 13 | 52.15 / 71.36 | 49.46 | 9.61 | 13 | 0 / 0 |
| GridMedium05 중간 품질 자동 적용 | 16 | 44.31 / 66.91 | 41.42 | 9.82 | 16 | 67 / 14 |

최종 빌드에서 중간 효과 품질만 적용했을 때 콘솔 조회 결과 두 설정 모두 `LastSetBy: Scalability`였다. 대조군은 같은 품질에서 포즈 재사용만 껐다. 중간 품질 시험은 자동 적용을 먼저 실행했다. 전체 포즈 대비 프레임 중앙값은 15.0%, GT 중앙값은 16.2% 짧았다. GT 애니메이션은 21.28→19.36ms, 프레임 종료 갱신은 10.58→7.45ms였다. 동시 공격 표본 구간은 0.86초와 0.94초이며 두 실행 모두 모든 측정 프레임이 30fps 예산을 초과했다. 원격 199명 중 공격 중 한 번이라도 250ms가 넘은 인원은 100명에서 150명으로 늘었다. 표시 시간이 다른 단일 시행에서 원인을 분리할 수 없으므로 통신 개선 또는 악화로 단정하지 않는다.

### 원인 및 변경

기존 포즈 유지 방식에서도 원격 캐릭터의 애니메이션 그래프 갱신은 계속됐다. 첫 시도인 `GridClock01`은 몽타주 전용 갱신 수가 0이어서 실패했다. 공격 몽타주의 노티파이 상태까지 일반 그래프 상태로 취급하는 조건을 분리했다. 설치 엔진의 `UAnimInstance::UpdateAnimation`, `FAnimMontageInstance::HandleEvents`, `USkeletalMeshComponent::TickAnimation`에서 갱신·마커·이벤트 전달 순서를 대조했다.

- [월드 예산](../../../Source/Project_JCharacter/Private/System/Project_JCharacterAnimationBudgetSubsystem.cpp)이 뷰포트·물리적 근거리·주목 대상·파티를 제외하고 원격 표시 수요를 선별한다. [메시](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp)는 직전 평가의 몽타주 인스턴스와 LOD가 동일한지 확인한다. 중간에 끝나고 같은 몽타주가 다시 시작해도 새로운 인스턴스의 첫 평가를 생략하지 않는다.
- 최근 렌더링되지 않은 숨은 원본에 단일 슬롯의 완전한 가중치가 있고 그래프 노티파이, 연동 몽타주, 동기화 그룹, 루트 모션 요청, 긴급 갱신이 없으면 UE의 몽타주 전용 갱신을 한 프레임 사용한다. 활성 노티파이가 수요를 바꾸면 원래 정책을 복원하고 게임플레이 요구를 다시 확인한다. 포즈 유지가 연속 두 프레임 발생하지 않게 한다. 표시 포즈는 한 프레임 늦어질 수 있다.
- [효과 품질 설정](../../../Config/DefaultScalability.ini)에서 낮음·중간은 대상 32명 이상일 때 이 정책을 허용한다. 높음·에픽·시네마틱은 기존 갱신을 유지한다. `ProjectJ.AnimationBudget.RemotePosePopulation 0`으로 끌 수 있다. 대상 수를 지정했을 때 `ProjectJ.AnimationBudget.RemotePoseHold` 값 0은 보간, 1은 한 프레임 포즈 유지, 2는 조건부 몽타주 갱신도 사용한다.
- [UE의 애니메이션 예산 할당기](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-budget-allocator-in-unreal-engine)가 관리 중인 메시에는 중복 적용하지 않는다. 기존 관리자가 소유한 틱, 전투 판정과 일반 클라이언트 표시를 분리했다.

초기 비교에서 GT 애니메이션 구간 중앙값은 21.32에서 16.16ms, 프레임 종료 갱신은 12.29에서 6.77ms로 내려갔다. 전체 워커의 병렬 평가 누적 시간은 162.74에서 102.48ms였다. 이 합계는 여러 코어에서 동시에 실행되므로 프레임 시간에 더할 수 없다. 이동 구간도 21.95에서 18.21ms로 달라졌다. 이 비교에는 실행 간 부하 변동이 포함되며 개선량 전부를 한 조건에 귀속할 수 없다.

### 수신 상태와 서버 가시성

[수신 기록](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.Receipts.cpp)은 관찰자에게 디코드된 상태가 마지막으로 바뀐 시각을 사용한다. 왕복 지연이나 피해 판정 지연을 직접 측정한 값으로 해석하지 않는다.

| 실행 | 이동 시 최대 경과시간의 p95 | 공격 시 최대 경과시간의 p95 | 공격 중 250ms 초과 캐릭터 | 첫 공격 표시 시차 |
|---|---:|---:|---:|---:|
| GridFull01 | 198.22 | 311.70 | 132 | 216.80 |
| GridClock02 | 255.88 | 336.43 | 98 | 274.75 |
| GridClock03 | 234.73 | 281.15 | 115 | 282.08 |
| GridMediumFull05 | 231.02 | 276.69 | 100 | 202.34 |
| GridMedium05 | 226.43 | 260.98 | 150 | 203.44 |

중간 품질 두 시험에서 첫 공격 표시에 250ms를 넘은 원격 캐릭터는 없었다. 개별 캐릭터가 공격 중 마지막으로 디코드된 상태를 관찰한 횟수의 중앙값은 18회와 21회, 디코드 일련번호 변경 중앙값은 각각 5회였다. 최대 경과시간이 250ms를 넘은 100명과 150명 중 266.67ms(250ms에 60Hz 한 프레임을 더한 값)를 넘은 인원은 각각 88명과 8명이다. 283.33ms를 넘은 인원은 0명과 8명이고 300ms 초과는 두 시험 모두 0명이다. 250ms 기준은 유지한다. 원본은 개별 최댓값만 남기므로 같은 시각에 전체가 멈췄는지나 원인이 송신·전송·수신 중 어디인지는 이 값으로 판정할 수 없다.

[UE Iris 필터](https://dev.epicgames.com/documentation/en-us/unreal-engine/iris-filtering-in-unreal-engine)는 전송 대상을 정하고 [우선순위](https://dev.epicgames.com/documentation/en-us/unreal-engine/iris-prioritization-in-unreal-engine)는 대상 내 전송 순서에 관여한다. [군중 필터](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp)는 NPC의 유효한 공격 소유권과 준비·공격 대상을 한 프레임에 한 번만 읽는다. 해당 플레이어의 제한된 자리 안에서 직접 위협을 거리·이전 프레임 유지 보너스보다 먼저 비교한다. 소유자 전용 범위, 거리, 전체 상한은 유지한다. 전투 참가자 모두가 등장하는 렌더 시험은 이 상한을 해제하므로 위 표에서 이 변경의 통신 효과를 추정하지 않았다.

[경계 시야 검사](../../../Source/Project_J/Network/Project_JBoundarySight.h)는 최대 96명의 관찰자에게 96회 질의를 분배한다. 한쪽이 남긴 예산은 다음 관찰자가 사용할 수 있다. 한 교환에 X축 순서를 한 번 정하고 3차원 거리로 가까운 최대 12개를 뽑는다. 모두 가려졌으면 다음 교환에서 다른 후보를 먼저 살핀다. 관찰자에게는 시야 검사를 통과한 익명 좌표와 표시 종류만 전달한다. [아군 판별](../../../Source/Project_JCharacter/Private/Components/Project_JCombatHitValidationComponent.cpp)은 경계 교전 유지와 실제 공격이 공유한다. 파티·팀 판단과 세션 권한 검사를 분리해 아직 받지 않은 체류 허가를 다시 요구하는 순환을 피했다.

## 점유 구역 이전

[035 마이그레이션](../../../Infra/migrations/035_occupied_pressure.sql)과 [운영 절차](../../../Infra/deploy/agones/region-routing.md)를 함께 사용한다. [Jiang과 Chang의 동적 부하 분산 연구](https://staff.csie.ncu.edu.tw/jrjiang/publication/MMOG-LBv6.pdf)에서 서버별 수용 능력을 함께 고려하는 방식을 참고했다. 이 구현은 직사각형 두 영역이 한 변 전체를 공유하는 기존 제약과 권위 세대를 유지한다.

1. 운영자가 승인한 방향과 끝점 안에서 보낼 수 있는 가장 깊은 경계를 계산한다. 수신 여유와 복구 한도를 보고 같은 정수 cm의 사용자 묶음을 모두 남기거나 함께 옮긴다. 하위 질의는 정렬 후 최대 복구 한도보다 한 건 더 읽어 잘린 묶음도 제외한다. 후보 계산은 계획을 요청할 때만 한다. 원본 채널의 후보 검색 비용은 보관된 체크포인트 수에 영향을 받는다.
2. [워커](../../../Source/Project_J/Game/Project_JGameModeRegions.cpp)는 실제 인계와 같은 조건으로 출발 가능 여부를 확인한다. 관측 중에 컨트롤러를 놓거나 체크포인트를 바꾸지 않는다. 서로 다른 128틱 이상의 측정 구간 세 쌍이 연속으로 임계값을 넘고 두 워커가 준비돼야 인계 단계가 열린다. 관측 중 새 교전이나 저장이 시작되면 이후 확인 단계에서 거부할 수 있다.
3. 수신 준비, 출발 확인, 세대 교체와 티켓 발급은 기존 032 절차를 사용한다. 관측을 완료한 답변이 발신 측에 곧바로 출발 허가를 보내지 않게 했다. 수신 측이 새 세대를 확인한 뒤에만 도착 정보를 사용한다.

### 실제 로컬 왕복

새 임시 PostgreSQL, Nakama, Entry 맵의 UE 전용 서버 2개와 클라이언트 1개로 두 차례 실험했다. [시험 도구](../../../Infra/scripts/test-local-native-backend.ps1)에서 `-VerifyOccupiedPressure`를 선택했다. 한쪽 시험 컨트롤러에서만 프레임당 최대 8ms 목표, 16,384회 상한의 물리 질의를 실행했다. 감시기에 가짜 측정값을 넣지 않았다. 기준은 p95 3,000µs와 격차 1,500µs다. 실제 서비스의 인구·PvP 부하는 별도 측정 대상이다.

| 실행 식별자 앞 8자 | 경계 선택 | 내주는 쪽 / 받는 쪽 p95 | 첫 접속 | 이동 / 복귀 시 빙의 |
|---|---|---:|---:|---:|
| 51f1096f | 고정 끝점 | 8.823 / 0.486ms | 3,079ms | 304 / 305ms |
| e104bb05 | 인원과 수용량으로 선택 | 8.909 / 0.542ms | 3,051ms | 371 / 337ms |

X=−3000에서 1400cm까지 44m를 걸을 때는 경계를 0에서 1800cm까지 옮겨 최초 연결과 세션을 유지했다. 이후 기존 위치에서 경계를 −100cm로 옮기고 채널 2로 이전했다. 세션 세대는 1에서 3으로 바뀌었다. X=−125cm에서 잠시 같은 연결을 유지한 뒤 X=−500cm에서 채널 1, 세대 4로 돌아왔다. 두 실행 모두 새 서버 입장 때 캐릭터 클래스를 재사용했고 DB와 Nakama 재시작 검사도 통과했다. 표의 빙의 시간은 클라이언트가 새 주소 접속을 시작한 후부터이며, 부하 관찰과 준비에 걸린 시간은 포함하지 않는다.

## 재현과 검증 범위

- [렌더 시험](../../../Scripts/Validation/Measure-Network.ps1)의 공통 인수는 다음과 같다. 새 실행 이름과 사용하지 않는 포트를 고른다. 중간 품질 대조군에는 `-RenderedFullPose`를 추가한다. 초기 명시적 비교에서는 `-RenderedEffectsQuality 1` 대신 `-RenderedRemotePosePopulation 32 -RenderedMontageClock` 또는 `-RenderedFullPose`를 사용했다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName GridMediumRepeat -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -Port 17964 -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -ConnectionBytesPerSecond 500000 -IrisPacketsPerFullSend 16 -RenderedLocalClothMax 10 -RenderedEffectsQuality 1 -RenderedClientCSV
```

- [집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py)는 동시 공격에서 몽타주 전용 실행이 없는 경우, 원격 표시 수요보다 많이 재사용한 경우, 품질·모드가 일치하지 않는 경우를 거부한다. 이전 형식의 일반 비교 자료도 계속 읽는다.
- 최종 증분 빌드 성공. UE 자동화 `GridIntegration04`와 `GridIntegration05`에서 각각 75개 통과, 실패·미실행·경고 포함 성공은 0개였다. 회귀에는 애니메이션 수명, 공격·투사체, 천, VFX·오디오, UI, 월드 준비, 파티·길드, Iris, 경계 시야와 아군 보호가 포함된다. 앞선 전체 의존성 빌드에서는 기존 실험적 Pose Search API의 C4996 경고를 확인했다.
- 이동·군중 Python 검사 53개, 구역 재생과 경계 통신·복구 검사, 모듈 20개 도메인과 205개 기능의 의존성 검사가 통과했다.
- [점유 경계 SQL 회귀](../../../Infra/scripts/check-occupied-pressure.sql)는 양 축, 반대 이동 방향, 음수 소수 좌표, 같은 위치의 인원, 수신 여유 한 명, 취소, 잘못된 세대와 조기 인계 금지를 검사한다. PGlite에서 001~035 및 게임 명령 회귀를 통과했다. 기존 [워커 교체·티켓 재시도 시험](../../../Infra/scripts/check-occupied-region-cut.sql)도 실행했다.

## 완료로 볼 수 없는 조건

| 범위 | 아직 확보하지 못한 근거 또는 기능 |
|---|---|
| 200캐릭터 | 장시간 전투에서 33.33ms를 지속적으로 지키는 결과, 전체 모션과 경고의 장비별 시각 품질, 원격 199명의 갱신 지연 상한 |
| 장비·GPU | 허용 오차를 만족하는 직접 GPU 공격 클립과 기존 표현보다 빠른 장비 인스턴싱. 이전 비교의 기본 해제를 유지했다. |
| 구역 권위 | 서버 프로세스가 바뀔 때 연결과 예측을 그대로 이어가는 경로, 양쪽 서버에서 한 타격을 공동으로 확정하는 프로토콜, 진행 중인 AI 경로·어그로·행동 상태 이전 |
| 분산 시험 | 실제 독립 접속 200개, 여러 물리 호스트와 장시간 장애, 실제 대형 월드의 GC·PSO·오디오·메모리·GPU 동시 측정 |
| 온라인 | 파티·길드·거래의 개별 회귀와 별개로 실제 여러 사용자가 동시에 던전에 합류하고 이탈·복구하는 전 과정 |

운영 서버에는 배포하거나 마이그레이션을 적용하지 않았다. 이번 부하 이전은 명시적으로 승인한 한 구간을 한 번 조정한다. 워커 생성, 전역 경계 재배치, 이동 도중 활성 전투의 인계는 수행하지 않는다.
