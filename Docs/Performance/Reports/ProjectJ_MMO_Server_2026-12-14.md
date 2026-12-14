# 밀집 전투의 서버 틱과 원격 이동 수신 · 2026-12-14

> 아래는 프로토콜 25 당시의 측정과 배포 조건이다. 새 빌드에는 [프로토콜 27과 후속 검증](ProjectJ_MMO_Delivery_2026-12-14.md)을 적용한다.

UE 5.9 Win64 Development Editor, 기준 커밋 `ac64fe48`. [직전 CPU 검증](ProjectJ_MMO_CPU_2026-12-14.md)의 마지막 두 실행을 대조군으로 사용했다.

## 적용 경계

- 서버와 클라이언트를 **실시간 프로토콜 25**로 함께 빌드한다. 22와 중간 실험본은 혼용할 수 없다. [버전](../../../Source/Project_J/Project_J.h)과 호환 버전이 함께 바뀐다. 기존 녹화 재생 호환성은 보장하지 않는다. 인코더를 꺼도 구버전과 호환되지 않는다. 원복 시 양쪽 코드·설정과 플러그인을 같은 커밋으로 되돌리고 같이 빌드한다.
- 서버 30Hz, 연결당 100,000 B/s 한도, 일반 패킷 3개, 혼잡 제어와 소유자 우선순위를 유지한다. [Iris의 우선순위 누적](https://dev.epicgames.com/documentation/unreal-engine/iris-prioritization-in-unreal-engine?lang=en-US)은 전송 기회까지 대기한 객체의 우선순위를 높인다. 이 경로에 별도 전송 큐나 좌표 스트림을 만들지 않았다. 동시 전환이 패킷 용량을 초과하면 밀릴 수 있어 250ms 상한을 보장하지 않는다.

## 변경과 근거

1. **원격 이동**. [독립 틱의 SP 송신](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Public/NetworkPredictionSerialization.h)에서 [Mover 모델](../../../Plugins/Mover/Source/Mover/Private/Backends/MoverNetworkPredictionLiaison.cpp)만 입력을 비우고 보행 스프링을 뺀 상태 모음을 보낸다. 독립 틱 SP는 보간만 하며 `NetworkPredictionService_Interpolate.inl`은 입력 없이 뷰를 발행한다. [상태 모음](../../../Plugins/Mover/Source/Mover/Private/MoverTypes.cpp)은 원본과 순서를 보존한다. 서버와 소유자의 시뮬레이션 입력, 고정 틱의 분기, 모드·이동 기준·레이어·큐와 본인 보정은 유지한다. 독립 틱 리플레이도 SP 송신 경로를 쓴다. 향후 외삽·재시뮬레이션 도입 시 다시 검토한다.
2. **한정된 패킷에 들어가는 갱신 수**. [NP의 Iris 차분](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Private/NetworkPredictionNetSerializers.cpp)은 해당 연결의 수신 확인된 기준과 모든 객체·이름이 같고 전송할 토큰이 없을 때만 참조 표를 재사용한다. 수신 측은 독립 복사한다. 신규·변경된 참조와 미전송 토큰은 원래 경로를 쓴다. [전용 서버 설정](../../../Config/DedicatedServerEngine.ini)에서 새 기준을 허용하는 최소 간격을 8틱에서 2틱으로 줄였다. 이 설정은 서버 전체에 작용하며 ACK를 건너뛰지 않는다. [이동 상태](../../../Source/Project_JCore/Public/Movement/Project_JMoverLifecycle.h)는 현재와 같은 착지 번호, 만료된 제동 시간을 생략한다. 32비트를 넘는 번호는 64비트 그대로 보낸다. 좌표·속도 정밀도와 판정 시각을 변경하지 않았다.
3. **동시 부하**. [전용 서버](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Private/NetworkPredictionComponent.cpp)에서 소유 연결이나 자율 프록시가 없는 경우와 리플레이를 기록하지 않는 경우에 해당 프록시의 프레임을 매번 갱신하지 않는다. 연결·역할을 먼저 확인하며 전송 조건은 유지한다. [서버 포즈](../../../Source/Project_JCharacter/Private/Components/Project_JCombatHitValidationComponent.cpp)는 기존 검사를 통과한 단일 비가산 구간에서 블렌드 종료와 첫 판정 전 여유 사이에 계산 재개를 분산한다. 다음 틱과 최소 0.25초의 여유를 침범하지 않고, 첫 실제 표본 후에는 마지막 판정까지 계속 평가한다. 실제 판정이나 몽타주 시각에 분산을 적용하지 않는다.
4. **원격 공격 종료**. [본체 메시](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp)에서 UE의 활성 목록에서 빠졌어도 실제 가중치가 남은 단일 인스턴스를 식별한다. 기존 거리·관심 대상 검사를 통과한 경우에만 시각 포즈를 한 프레임 재사용한다. 종료 블렌드에서는 그래프를 매번 업데이트한다. 긴 프레임, 새 동작, 판정 요청, 일시 정지와 재개에 대한 보호를 유지한다.
5. **연결별 전송 병렬화**. [Epic의 드라이버 설정](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/Engine/FIrisNetDriverConfig), [병렬 처리 조건](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Engine/FNetDriverReplicationSystemConfi-?application_version=5.8)과 설치된 UE 5.9 `NetDriver.cpp`의 실제 분기를 확인했다. 전용 서버에서 대상 GameNetDriver에 연결이 둘 이상일 때 엔진이 연결별 작업을 나눠 실행한다. 시뮬레이션과 피해 판정은 기존 경로를 유지한다. 문제 발생 시 `net.iris.AllowParallelNetTick 0`으로 직렬 실행을 대조할 수 있다. [복제 조건](https://dev.epicgames.com/documentation/unreal-engine/replicate-actor-properties-in-unreal-engine)은 그대로 둔다.

### 검증 방법

[측정 실행기](../../../Scripts/Validation/Measure-Network.ps1)를 다음과 같이 쓴다. 실행 이름과 포트는 매번 다르게 지정한다. 결과는 로컬 `Saved/Validation/GroupD_20260910/<실행명>`에 있다. 10은 직렬 설정에서 `-ParallelNet`을 추가한 실험이다. 11과 13은 옵션 없이 서버 기본 설정으로 실행했다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName ServerRecheck -Port 18497 -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -RenderedLocalClothMax 10 -RenderedEffectsQuality 1 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0
```

[집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py)와 [손실 시험](../../../Scripts/Validation/Measure-NPBlobLifecycle.ps1)은 UE 최종 CSV 헤더에서 같은 이름의 송신 누적값이 두 개일 때 게임 스레드 및 전체 워커의 인코딩 시간 열이 각각 하나씩 있는 경우에만 합한다. 단일 열만 선택하면 송신 측 작업이 절반가량 사라진다. 최대치와 디코드 누적값은 이 합산 대상에서 제외한다. `SpParallel10`은 초기 집계에서 중복 열로 거부되어, 수정 후 같은 원본을 다시 읽고 양쪽의 성공 비트 합계 1,039,811비트를 대조했다.

## 실측

[기존 실행 조건과 집계 기준](ProjectJ_MMO_CPU_2026-12-14.md#측정-조건)을 적용했다. 같은 PC의 전용 서버와 실제 연결 둘, AI 198명이다. D3D12 1280×720, 효과 품질 1, 지상 공격과 전체 인원 표시를 사용했다. 전용 장비, 실접속 200명, 운영 지연, 패키지 성능으로 환산할 수 없다.

- 점프와 공격은 관찰자 한 명의 원격 199명 각각에서 마지막 이동 디코드 후 경과의 최댓값을 구한 뒤 그 p95를 낸 값이다. 왕복 지연이나 공격 판정 지연과는 별개다. 250ms 초과율은 점프의 경우 `remote-receipts.csv`의 `Σover250 / Σobserved`, 공격은 캡처 포함 5단계 `frames.csv`의 `Σreceipt_over250 / Σreceipt_count`다.
- 서버는 44단계 전체의 연속 `ProjectJAttackTick` 시각 차이로 p95와 최대를 낸다. 클라이언트는 캡처 요청과 직후 두 프레임을 제외하고 원격 공격 관찰이 있는 프레임의 중앙값과 p95를 낸다. 시간 단위는 ms다. 송신량은 단계 전체의 연결당 평균 kB/s다.
- 누적 변경 순서로 측정했다. 한 단계에서 한 번만 실행한 값은 방향을 판단하는 자료이며 원인별 절감량으로 합산하지 않는다.

| 실행 | 조건 | 점프 / 공격 p95 | 250ms 초과율 % | 서버 p95 / 최대 | 클라 p50 / p95 | 송신량 |
|---|---|---:|---:|---:|---:|---:|
| CpuAudit26 | 직전 | 707 / 525 | 52.41 / 37.43 | 36.46 / 56.71 | 34.53 / 55.30 | 85.73 |
| CpuAudit27 | 직전 반복 | 732 / 563 | 52.13 / 45.71 | 42.49 / 51.93 | 32.58 / 56.97 | 85.34 |
| SpSplit01 | 독립 보간용 상태 | 465 / 446 | 3.69 / 18.89 | 38.91 / 59.44 | 29.90 / 63.31 | 85.22 |
| SpReuse02 | 참조 표 재사용 | 428 / 453 | 1.75 / 16.43 | 39.70 / 54.03 | 31.34 / 62.60 | 85.47 |
| SpBound03 | 기준 최소 2틱 | 444 / 426 | 2.09 / 11.37 | 38.57 / 58.09 | 31.14 / 55.60 | 85.46 |
| SpLife04 | 착지 상태 압축 | 400 / 343 | 1.16 / 7.34 | 37.13 / 69.62 | 30.02 / 58.21 | 86.13 |
| SpWake05 | 서버 복제 준비와 포즈 재개 분산 | 407 / 332 | 1.17 / 6.85 | 38.48 / 54.70 | 30.54 / 63.25 | 86.38 |
| SpFade06 | 원격 블렌드 종료 | 390 / 310 | 1.22 / 4.66 | 37.46 / 51.29 | 30.47 / 50.24 | 86.62 |
| SpFinal07 | 종료 회귀 시험 추가 후 반복 | 417 / 333 | 1.26 / 5.34 | 40.39 / 58.09 | 31.93 / 62.15 | 86.29 |
| SpParallel10 | 연결 병렬 전송 옵션 | 404 / 286 | 1.20 / 2.32 | 36.97 / 46.21 | 31.59 / 57.50 | 87.06 |
| SpDefault11 | 최종 기본 설정 | 415 / 321 | 1.18 / 3.58 | 37.18 / 49.22 | 34.52 / 54.98 | 87.03 |
| SpConfirm13 | 기본 설정 반복 | 409 / 294 | 1.18 / 1.76 | 36.06 / 50.78 | 32.18 / 56.53 | 86.66 |

### 결과 해석

- 직전 26·27에서 공격 활성 구간의 NP 직렬화 성공 한 건은 평균 989·951비트, 서버 프레임당 두 연결 합계 34.1·34.7건이었다. 최종 11·13에서는 347·355비트, 80.6·79.2건이다. 실제 송신량은 약 1~2% 늘었다. 절감한 공간에 더 많은 갱신을 보낸 결과다. 직렬화 성공은 패킷 전달 확인과 다르다. `SerializerSuccessfulAttemptBits`를 `SerializerAttemptCount - SerializerErrorOrOverflowCount`로 나눴다.
- 공격 중 원격 캐릭터별 추가 디코드 횟수 중앙값은 2회에서 6회로 늘었다. 첫 원격 몽타주 관찰 시각 p95는 508·595ms에서 356·298ms로 줄었다. **목표는 여전히 미달이다.** 최종 11·13에서 공격 중 111·80명, 점프 중 199·199명이 한 번 이상 250ms를 넘었다. 전체 표본 비율이 작아도 모든 플레이어에게 매 순간 짧은 공백을 보장하지 않는다.
- 서버의 활성 틱당 복제 준비 건수 중앙값은 600에서 202로, 게임 스레드의 `Exclusive/GameThread/ServerReplicateActors` 평균은 10.21·9.18ms에서 4.45·4.66ms로 줄었다. 가장 무거운 틱의 병렬 애니메이션 작업 누적 시간은 108·116ms에서 52·49ms로 줄었다. 여러 코어의 작업 합계를 틱 지연으로 환산하면 안 된다. 새 설정에서 GPU 이관이나 접속 정원 변경은 없다.
- 활성 관찰 구간으로만 좁히면 서버 틱 p95가 44.59·48.89ms에서 45.30·49.89ms다. 33.33ms 초과는 26/39·26/38에서 20/38·24/37이다. **전체 단계의 최대 틱 단축과 활성 구간의 비용 절감을 구분한다.** 서버 30Hz 지속과 활성 p95 개선은 입증되지 않았다. 병렬 활성화 전 06·07의 활성 p95는 49.98·51.78ms였다.
- 클라이언트 활성 프레임은 26·27에서 34·37개, 11·13에서 31·34개뿐이다. 33.33ms를 넘긴 프레임은 19·15개에서 18·15개로 큰 변화가 없다. 전원 동시 재생 구간의 게임 스레드 중앙값은 33.64·31.41ms에서 31.91·30.05ms였다. 종료 블렌드 처리로 원격 포즈를 재사용하지만 클라이언트 프레임 개선을 일반화할 수 없다.
- 02의 공격 공백, 03의 점프 공백, 04의 최대 틱이 각각 직전 실험보다 늘었다. 이 중간 조합은 기본값으로 확정하지 않았다. 1차의 원격 상태 분리와 2차의 압축을 유지하고, 3차에서 판정 준비·종료 블렌드와 연결 처리 구조까지 바꾼 최종 조합을 채택했다. 개별 실험의 가장 좋은 값만 골라 합치지 않았다.

## 커밋 전 재점검

- [NP 직렬화](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Private/NetworkPredictionNetSerializers.cpp)에서 비트 수와 저장 단어 수로 크기를 결정한다. 별도 바이트 용량과 확장 경로를 없앴다. 본문이 비면 본문 저장소만 해제한다. 기존에는 이때 방금 수집한 참조도 함께 해제될 수 있었다. 코드 검토에서 확인한 수명 문제이며 전투 공백의 원인으로 확인된 사례는 없다. 패킷에 참조를 쓴 뒤 공간이 부족하면 추가 차분 계산을 생략한다. [회귀 검사](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Private/Tests/ProjectJNPBlobDeltaTests.inl)에 256→1→255→0비트 왕복과 저장소 재사용·해제를 포함했다.
- 원격 몽타주의 적격 여부를 판단한 호출에서 같은 인스턴스를 다시 찾는 중복을 없앴다. 콜백 이후에는 다시 확인한다. 종료 블렌드는 표시용 포즈 재사용 대상으로 남기되 시계만 진행하는 경로에는 활성 인스턴스가 필요하다. 서버의 판정용 포즈 요청과 클라이언트의 표현 생략은 소비자가 달라 각각 유지한다.
- 정리 후 직접 Editor 빌드 성공, `SpReview15` UE 자동화 43개와 Python 집계 시험 62개 통과. 손실 10%·지연 50ms의 `SpReviewLoss16`에서 두 클라이언트 각각 13건 일치, 코덱 오류 0건, 서버 공간 초과 시도 16건이다. 성능 측정 후 같은 빌드의 `SpReview20`에서 플레이어 이동 회귀 166개가 경고·실패·미실행 없이 모두 통과했다. 집중 검사와 겹치는 항목은 합산하지 않는다.

앞 표와 같은 단위와 기본 설정으로 정리 후 빌드를 세 번 실행했다. 세 실행 모두 시나리오 검증을 통과했다. 250ms 목표와 30Hz 지속 여부는 별도로 판정한다.

| 실행 | 점프 / 공격 p95 | 250ms 초과율 % | 서버 p95 / 최대 | 서버 활성 p95 | 클라 p50 / p95 (프레임 수) | 송신량 |
|---|---:|---:|---:|---:|---:|---:|
| SpReview17 | 403 / 322 | 1.21 / 5.03 | 38.38 / 57.22 | 50.91 | 35.91 / 69.22 (31) | 86.50 |
| SpReview18 | 402 / 336 | 1.10 / 4.75 | 36.67 / 47.22 | 46.30 | 29.82 / 55.21 (35) | 86.94 |
| SpReview19 | 416 / 426 | 1.10 / 8.86 | 37.53 / 49.31 | 42.73 | 32.62 / 55.52 (35) | 87.06 |

세 실행에서 공격 중 한 번이라도 250ms를 넘은 원격은 각각 185·164·199명이다. 공격 활성 구간의 성공 건당 평균은 357·351·360비트, 두 연결 합계 서버 프레임당 78.1·80.2·72.8건이었다. 직전 CPU 빌드(26·27)보다 수신 공백이 짧아진 방향은 유지됐다. **정리 전 11·13 대비 공격 공백과 초과율이 세 번 모두 커졌다.** 실행 순서를 교차하지 않아 정리의 영향과 장비 경합을 분리할 수 없다. 17의 최대 틱은 직전 CPU 빌드 두 실행보다 길다. 정리를 추가 성능 개선으로 계산하지 않으며, 최대 틱 단축과 클라이언트 프레임 향상은 반복 확인되지 않았다. [다음 검증 설계](../Planning/ProjectJ_Frame_Network_Server_Research_2026-12-14.md)에서 패킷 선택과 수신 처리, 장비 경합을 분리한다.

### 19번의 긴 공백과 화면 캡처

[관찰 코드](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.Receipts.cpp#L47)와 5단계 `frames.csv`를 대조했다. 19번에서 캡처 요청 프레임의 가장 오래된 디코드는 306ms였다. 다음 관찰까지 120ms가 지났고 199명 중 디코드 일련번호가 바뀐 대상은 0명, 최고 경과는 426ms였다. 그다음 관찰에서는 121명이 바뀌어 최고 경과가 238ms였다. 이 수치는 관찰 시점까지 디코드된 상태를 나타낸다. 그 사이 서버 송신이나 운영체제 패킷 도착이 멈췄는지는 알 수 없다.

요청 전에도 이미 한 프레임에서 95명이 250ms를 초과했다. 요청 프레임과 직후 두 프레임을 빼고 같은 방식으로 250ms 초과율만 다시 계산하면 11·13은 3.25·1.06%, 17·18·19는 3.61·3.60·7.99%다. 캡처만으로 차이를 설명할 수 없다. 이 계산으로 캐릭터별 최대의 p95를 대체하거나 기존 결과를 보정하지 않았다.

## 검증 범위와 남은 문제

- 커밋 전 재점검에 앞서 직접 `UnrealBuildTool.exe Project_JEditor Win64 Development` 빌드가 성공했다. 병렬 전송 기본 설정 적용 전 UE 자동화 `SpTests07` 43개, [플레이어 이동 회귀](../../../Scripts/Validation/Run-PlayerLocomotionRegression.ps1) `SpRegression09` 166개가 통과했다. 일부 시험은 서로 겹친다. 기본 설정 반복 측정 후 인코더 콘솔 도움말을 정리하고 재빌드한 `SpChecked14`에서 같은 43개를 다시 통과했다. Python 집계 시험 명령은 `python -B -m unittest Scripts.Tests.test_mover_audit_tools Scripts.Tests.test_mover_crowd_evidence`다.
- [복제 복구 실행기](../../../Scripts/Validation/Measure-NPBlobLifecycle.ps1)의 직렬 `SpLoss08`과 병렬 설정 `SpLoss12`에서 인코더 2, 손실 10%, 지연 50ms를 사용했다. 두 실행 모두 소유자와 원격 역할 각 13건이 일치했다. `SpLoss12`에서 송신 문맥 오류 0건, 패킷 공간 초과 시도 20건이었다. 후자는 손실 패킷 수가 아니다. 이 시험은 NP 시험 모델의 재진입·빈 상태·가변 크기 복원을 검사한다. 200명 전투의 손실 환경이나 특정 기준 패킷 유실을 재현한 결과로 해석하지 않는다.
- [서버 판정 대조](../../../Source/Project_JCharacter/Private/Tests/Project_JComponentOwnershipTests.cpp)에서 30Hz 대검 1타의 첫 포즈는 0.3667초, 첫 접촉은 0.6430초였다. 전체 평가와 비교한 10개 표본에서 손과 끝점 위치 차이의 최댓값은 출력 정밀도에서 0cm다. 오른손은 움직였지만 판정 끝점의 메시 기준 이동은 두 경로 모두 0cm였다. [기존 소켓 조사](ProjectJ_MMO_Audit_Verification_2026-12-13.md#11-동시-공격-시점의-서버-애니메이션과-클라이언트-렌더-갱신)와 같다. 접점 원본부터 검증해야 하므로 이 상태를 베이크하지 않았다. 유효한 공격 궤적은 서버의 본 평가를 줄일 수 있다. 이동 복제 크기와 패킷 경쟁은 별도 문제다.
- [클라이언트 회귀](../../../Source/Project_JCharacter/Private/Tests/Project_JUpdateOwnershipTests.cpp)는 실제 원격 몽타주 종료 블렌드 중 그래프 갱신, 연속 포즈 생략 금지, 판정 요청 우선과 종료를 확인한다. 변경 전후 모두 관찰자에서 이동 단계 `phase2` 화면 캡처 직후 보간 시계 지연 경고가 있었다. 점프·공격 지표에 이 경고를 패킷 손실로 더하지 않았다.
- 실제 200개 연결, 다른 장비·직업·연계기와 전원 피해 적용, 전용 장비, 장시간 재접속·소유권 전환, 리플레이 녹화 시작·종료, 패키지와 운영 배포는 검증하지 않았다. 실제 플레이어가 200명이면 소유자용 상태도 늘어난다. AI 대조군의 202건을 그대로 대입할 수 없다. 정원 127명과 GPU 정책은 유지했다.
