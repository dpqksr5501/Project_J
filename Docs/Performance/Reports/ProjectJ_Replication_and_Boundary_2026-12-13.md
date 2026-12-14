# 밀집 전투의 이동 복제와 구역 경계 조회 · 2026-12-13

> [후속 연결·복제 기준](ProjectJ_MMO_Delivery_2026-12-14.md)은 프로토콜 27이다. 이 문서의 프로토콜 22와 배포 조건은 당시 시험을 재현할 때만 사용한다.

[이전 압력 시험](ProjectJ_Pressure_and_Combat_2026-12-13.md) 이후의 변경과 재측정이다. [기존 계획의 영역별 근거](ProjectJ_Connected_World_2026-12-13.md)와 함께 읽는다. 이 문서의 실행 이름은 이 PC의 검증 폴더를 가리킨다. 원본 캡처와 DB 데이터는 Git에 복제하지 않았다.

## 적용 결정

- **A6·S4 이동 및 밀집 네트워크**. [엔진 설정](../../../Config/DefaultEngine.ini)에서 Mover와 NetworkPrediction을 연결하는 컴포넌트 `UMoverNetworkPredictionLiaisonComponent`에만 Iris의 기준 상태를 허용했다. 크기가 바뀐 이동 데이터도 손실 없이 복원하는 모드 2가 기본이다. 타임스텝, 이동 정밀도, 시야 판정, 사용자별 전송 상한을 이 변경으로 늘리거나 낮추지 않았다.
- **G1·A1~A5 캐릭터 표현**. [장비 포즈 계산](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp)을 부위별 작업에서 같은 원본 포즈를 참조하는 묶음으로 변경했다. 이번 측정에서는 기존 표현의 프레임 시간이 더 짧아 `ProjectJ.Player.GPUOutfit=0`을 유지했다. 효과 품질 낮음·중간의 조건부 포즈 갱신은 유지한다.
- **S1~S3·S5 경계와 AI**. 두 워커가 경계 변경을 발견하고 응답하는 대기 시간을 줄였다. 같은 관측을 여러 목록으로 복사하던 경로를 통합했다. 권위 판정과 기존 전투·추격 상태는 그 상태를 보유한 워커에 남는다. 기존 SQL 035까지의 구성과 같은 버전의 Nakama를 사용한다.

## 실시간 버전과 호환성

**실시간 프로토콜 22**를 사용하는 클라이언트와 서버를 함께 빌드한다. [버전 선언](../../../Source/Project_J/Project_J.h)과 [호환 검사](../../../Source/Project_J/Private/Tests/Project_JRealtimeProtocolAdmissionTests.cpp)를 참조한다. 기존 버전 21은 길이가 다른 차분을 읽을 수 없다. 새 접속에서 이전 프로토콜을 허용하지 않는다. 인코더 값 0은 전체 본문, 1은 같은 길이의 변경 워드, 2는 다른 길이까지 허용한다. `np.ProjectJ.ReplicationBlobDelta 0`으로 추가 인코딩을 끌 수 있다. 기준 상태 보관까지 해제하려면 해당 클래스의 `DeltaCompressionConfigs`도 제거하고 다시 시작한다. 이전 버전으로 복원하려면 클라이언트와 서버의 바이너리·플러그인·설정을 함께 되돌린다. [서버 구성](../../../Infra/deploy/agones/region-routing.md)도 갱신했다.

[기존 직렬화 경로](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Private/NetworkPredictionNetSerializers.cpp)에서는 한 필드가 길어지거나 짧아져도 전체 본문을 보냈다. 기존 모드 실험 `EdgeDelta01` 전체 CSV에 길이 변경에 따른 전체 쓰기 시도 124,291건이 있었다. [새 코덱](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Private/ProjectJNPBlobWordDelta.inl)은 앞에서부터 맞춘 기준과 끝에서부터 맞춘 기준을 사용한다. 경계를 한 워드 옮길 때 달라지는 비트 수만 더해 선형 시간에 가장 작은 조합을 찾는다. 분할 위치와 마스크를 포함해 이득이 있을 때만 쓴다. 이전 상태의 실제 비트 수와 저장 공간, 최대 16,384비트, 마지막 부분 워드, 범위를 벗어난 분할과 잘린 입력을 점검한다. 호출마다 독립된 작업 공간을 쓰고, 읽기가 성공한 뒤 복원한 값을 반영한다. 이전 상태 및 현재 참조 내보내기 계약을 보존한다.

[코덱 테스트](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Private/Tests/ProjectJNPBlobDeltaTests.inl)는 기존 길이와 새 길이 225개 조합의 시작·끝 정렬을 비트별 참조 구현과 비교하며 실제 인라인 직렬화 경로도 확인한다. `Saved/Validation/NPBlobLifecycle/EdgeLifecycle03`의 별도 시험은 50ms 지연과 10% 패킷 손실 설정에서 소유자와 관찰자 각각 13개 사례를 통과했다. 최대 12,368비트, 서버 차분 쓰기 566회, 클라이언트 차분 복원 173회와 271회, 관측된 코덱 오류 0건이었다. 서버 출력 공간 부족 시도가 32회 있었으며 특정 기준 패킷이 손실됐는지는 추적하지 않았다.

## 200캐릭터 공격 비교

UE 5.9 Windows Editor 실행 파일, 1280×720 D3D12, 실제 클라이언트 2개와 서버 구동 캐릭터 198개, 효과 품질 1, 연결별 초당 500,000바이트 및 전송 묶음당 16패킷의 **시험 설정**이다. 사용자 200명 각각의 독립 연결, 운영 전송률, 장시간 전투를 대표하지 않는다. 프레임은 200개 몽타주가 겹친 구간에서 캡처 영향을 제외했다. 수신은 각 원격 캐릭터의 공격 시작부터 별도 관측하므로 두 표본 수가 다르다.

| 실행 | 설정 | 동시 프레임 수 | 프레임 p50 / p95 ms | 게임 스레드 p50 ms | 33.33ms 초과 | 캐릭터별 최대 수신 경과 p95 ms | 250ms 초과 캐릭터 / 199 |
|---|---|---:|---:|---:|---:|---:|---:|
| EdgeDelta01 | 변경 전 모드 1 | 15 | 45.43 / 71.74 | 43.21 | 15 | 310.38 | 101 |
| EdgeDelta04 | 같은 빌드의 모드 0 | 14 | 52.32 / 64.27 | 42.45 | 14 | 288.07 | 175 |
| EdgeDelta03 | 같은 빌드의 모드 2 | 14 | 46.48 / 71.18 | 42.57 | 14 | 222.92 | 0 |
| EdgeDefault05 | 프로젝트 기본 모드 2 | 17 | 42.62 / 72.91 | 38.67 | 16 | 272.12 | 40 |
| EdgeGPU06 | 기본 모드 2 + 장비 모드 1 | 16 | 47.44 / 78.45 | 44.80 | 16 | 218.76 | 0 |

| 실행 | 서버 구간 표본 | 평균 대기 객체 | 평균 복제 루트 | 길이 변경 차분 시도 | 출력 공간 부족 시도 | 250ms 초과 관측 / 전체 | 초과가 있던 프레임 수 |
|---|---:|---:|---:|---:|---:|---:|---:|
| EdgeDelta04 | 27 | 380.22 | 44.11 | 꺼짐 | 1,389 | 251 / 4,054 | 6 |
| EdgeDelta03 | 28 | 154.09 | 103.55 | 5,615 | 1,221 | 0 / 4,271 | 0 |
| EdgeDefault05 | 28 | 211.95 | 95.57 | 5,376 | 1,298 | 40 / 4,666 | 1 |
| EdgeGPU06 | 27 | 157.85 | 100.56 | 5,404 | 1,176 | 0 / 4,143 | 0 |

`EdgeDelta03/04`는 모두 서버에 NetworkPrediction 기본 클래스의 기준 상태를 허용해 인코더를 비교했다. `EdgeDefault05`와 `EdgeGPU06`는 넓은 클래스 설정과 콘솔 강제를 제거하고 `SystemSettingsIni`에서 읽힌 값 2와 실제 길이 변경 시도를 확인했다. 모드 2 세 실행 모두 해당 공격 구간에서 길이 변경으로 전체 본문을 쓴 횟수는 0이었다. 전송 시도에는 재시도가 포함된다. 서버 출력 공간이 부족한 경우도 계속 있었다. 이 수치로 실제 소켓 바이트나 손실률을 추정하지 않는다.

[수집기](../../../Scripts/Validation/Measure-Network.ps1)는 실제 모드와 설정 출처를 기록하고 요청값이 다르면 실패한다. [집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py)는 CSV 해시, 시간 순서, 프레임별 표본·변경 횟수와 캐릭터별 합·최대 경과 시간을 대조한다. 로컬 단조 시계에서 공격 중 첫 관측과 마지막 관측 사이 서버 마커만 집계한다. `EdgeDefault05`의 초과 40건은 직전 관측과 72.9ms 떨어진 한 프레임에서 발생했다. 이 실행의 최대 관측 간격은 135.6ms, 서버 마커 최대 간격은 100.7ms다. 게임 스레드가 바쁜 동안 관측 자체가 늦어질 수 있다. 수신 경과는 왕복 지연 또는 개별 패킷의 전송 지연과 구별해야 한다.

## 장비 계산과 프레임 비용

같은 원본에서 읽는 부위들을 한 작업으로 묶어 실제 필요한 뼈의 행렬만 한 번씩 계산한다. 부위별 매핑, 숨김, 부모 뼈 상속, 역바인드 행렬과 예외 시 엔진 계산을 유지한다. 동시에 작업하는 묶음끼리 출력과 임시 메모리를 공유하지 않는다. 가장 큰 부위에 필요한 공간을 제외하고 남은 범위에서만 캐시를 사용한다. 기존 16MiB 행렬·압축 데이터 상한을 유지한다. 엔진 객체 접근과 게시 작업은 게임 스레드에 둔다. 회귀에서 다른 뼈 순서와 참조 행렬을 확인했고 압축된 동일 입력의 바이트가 일치했다.

장비 모드 1에서 공격 구간 448개 부위가 인스턴싱됐다. 16개 동시 프레임 모두 실제 포즈를 사용했다. 원본 클립 직접 재생 모드의 정확도 조건을 완화하지 않았다. 기본 실행의 GPU p50은 6.24ms, 게임 스레드 애니메이션 16.33ms, 프레임 종료 7.64ms였다. GPU 장비 모드 1에서는 각각 6.29ms, 17.50ms, 7.48ms였다. 워커 합계는 병렬로 실행되어 프레임 시간에 더할 수 없다. 두 실행은 장비 경로가 다르며 이 비교로 행렬 공유만의 효과를 분리할 수 없다. 단기 표본에서 30fps 목표 달성과 인스턴싱 우위를 확인할 수 없었다.

## 서버 경계와 재현

[경계 응답 처리](../../../Source/Project_J/Network/Project_JRegionBoundarySubsystem.cpp)에서 현재 임대와 세대에 대응하는 최신 `FROZEN` 응답이 도착하면 [게임 모드](../../../Source/Project_J/Game/Project_JGameModeRegions.cpp)가 다음 임대 확인을 앞당긴다. 발송 후 250ms 이내의 중복 알림을 제한하고, 처음 준비 또는 거절을 전할 때는 100ms, 상대 응답을 기다릴 때는 250ms 후 확인한다. 정상 5초 주기를 그대로 둔다. 알림만으로 권한을 확장할 수 없으며 데이터베이스가 확정한 임대가 필요하다.

[관측 자료](../../../Source/Project_JMMO/Public/MMO/RegionBoundary.h)는 위치별로 출처·NPC 여부·활성화 만료를 한 번 저장한다. 32개 미만은 선형 탐색하고 밀집한 경우 x와 y 중 넓게 분산된 축을 정렬해 필요한 구간만 검사한다. [시야 후보 판정](../../../Source/Project_J/Network/Project_JBoundarySight.h)도 같은 기준으로 축을 선택한다. 최종 2D·3D 거리, 시야 차단, 세션과 만료 조건을 유지한다. 불완전한 상대 표본은 접근을 제한할 수 있지만 AI를 깨우지 않는다. 도착 예약과 전체 임대가 만료되는 시점은 별개다. [검사](../../../Source/Project_J/Private/Tests/Project_JRegionBoundaryTests.cpp)에서는 축별 760개 좌표, 781개 질의에 대해 정렬 전후 일반 통행·전투·NPC의 판정을 대조했다. 정렬 뒤 추가된 관측과 경계값도 검사했다.

`Infra/scripts/test-local-native-backend.ps1 -VerifyOccupiedPressure`로 격리된 PostgreSQL·Nakama, UE 서버 둘과 클라이언트 하나를 실행했다. 명시적으로 승인한 구간 한 곳에서 부하를 만들었다. 같은 워커에서 44m 이동한 뒤 다른 워커로 이전하고 돌아오는 경우다. 시간은 로그의 `ROLLING_REGION_WALK_OK`부터 두 번째 워커의 `BOUNDARY_ARRIVAL`까지이며 부하 표본 수집과 경계 조정 대기도 들어 있다. 캐릭터 제어까지의 시간은 별도로 측정했다.

| 로컬 검증 폴더 접두사 | 44m 이동 후 상대 워커 도착까지 | 이동 / 복귀 시 제어까지 | 결과 |
|---|---:|---:|---|
| e104bb05 · 이전 | 44.526초 | 371 / 337ms | 비교 기준 |
| f515228f · 확인 주기 변경 | 25.182초 | 338 / 371ms | 왕복과 로컬 재시작 통과 |
| 3c5e108e · 최종 색인과 기본 압축 | 24.757초 | 338 / 338ms | 왕복과 로컬 재시작 통과 |

실행 간 부하와 관측 주기 차이가 있다. 경계가 원래 워커의 권한 안에서 움직이는 동안 연결이 유지된다. 프로세스가 바뀌는 구간에서는 티켓과 새 연결을 사용한다. 이 테스트는 진행 중인 타격이나 AI의 경로를 두 프로세스가 끊김 없이 인계할 수 있음을 입증하지 않는다.

### 확인 방법

아래는 앞선 실행과 같은 조건을 만들기 위한 인수다. 새 실행명과 비어 있는 포트로 하나씩 실행한다. `-NPBlobDelta 0`과 `-NPBlobDelta 2`를 각각 사용하면 동일 빌드 인코더 비교가 된다. 장비 경로를 확인할 때만 `-RenderedGPUOutfit 1`을 추가한다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName RepeatDefault -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -Port 17964 -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -ConnectionBytesPerSecond 500000 -IrisPacketsPerFullSend 16 -RenderedLocalClothMax 10 -RenderedEffectsQuality 1 -RenderedClientCSV -NPBlobObservation
python -B Scripts/Validation/Summarize-MoverCrowd.py Saved/Validation/GroupD_20260910/RepeatDefault --output Saved/Validation/GroupD_20260910/RepeatDefault/summary.json
pwsh -NoProfile -File Scripts/Validation/Measure-NPBlobLifecycle.ps1 -RunName RepeatLoss -Encoder 2 -PacketLoss 10 -PacketLag 50
```

구역 색인을 적용한 직접 UBT Win64 Development Editor 빌드와 `Saved/Validation/WholeProjectAudit_20261013/EdgeIntegration07`의 UE 자동화 82건이 통과했다. 장비·경계와 직렬화, GAS·투사체, 이동·애니메이션, 천, 효과·사운드·UI, 스트리밍·월드 준비, 소셜·서버 부하 회귀를 포함한다. 200캐릭터 캡처는 마지막 구역 색인 변경 전에 진행했다. 구역 변경 후에는 해당 변경에 직접 관련된 서버 왕복과 UE 자동화로 확인했다.

## 추가로 발견한 종료 충돌과 저장 회귀

`-VerifyServerDrain -VerifyMarketScale -VerifyPartyApi`를 함께 실행한 첫 네이티브 백엔드 시험 `2afe6922`는 실패했다. 서버의 정상 로그아웃과 저장 대기열 처리는 성공했다. 클라이언트가 연결 종료를 관측한 프레임에 즉시 에디터 종료를 요청했다. 종료 중 `FlushAsyncLoading`에 3개 비동기 패키지가 남아 있었고, 그 뒤 `UAnimSequence::BeginCacheDerivedData`에서 동일 키로 실행 중인 작업이 있다는 검사가 실패했다.

[접속 시험 클라이언트](../../../Source/Project_J/Testing/Project_JOnlineLoginFixture.cpp)의 성공 종료 경로를 공통화했다. 월드가 이미 해제되어도 작동하는 코어 티커에서 비동기 로딩과 에셋 컴파일이 모두 끝났는지 확인한다. 완료 콜백이 새 로딩을 등록할 수 있어 다음 프레임에도 확인한 뒤 종료한다. 45초가 지나면 실패로 종료한다. [백엔드 검증](../../../Infra/scripts/test-local-native-backend.ps1)에서도 `ONLINE_DRAIN_CLIENT_IDLE` 증거가 있어야 통과한다. 애니메이션 자산과 엔진 코드는 그대로 두었다. 이 조치는 시험 프로그램의 조기 종료 요청을 수정한다. 엔진 내부의 같은 키 요청이 발생하는 모든 경우를 해결했다고 볼 수 없다.

수정 후 서로 다른 격리 DB와 프로세스에서 같은 조합으로 두 번 통과했다. `0da6e115`와 `74705122`에서 연결 종료와 로딩 완료 표식 사이의 간격은 각각 94ms와 79ms였다. 두 번 모두 한 명의 접속자와 저장 대기열이 처리됐고, Nakama·PostgreSQL 재시작 후 파티 API와 변경 순서, [거래소 50,025건의 가격 동률·페이지 경계 조회](../../../Infra/scripts/check-market-scale.sql)를 확인했다. 계획한 정상 종료가 갑작스러운 프로세스 손실을 재현하지는 않는다.

최종 종료 변경 뒤 직접 UBT 증분 빌드는 4개 작업을 완료했다. 앞의 82건 통합 회귀는 경계 색인을 적용한 직후의 결과다. 성공 종료 함수를 공유하는 던전·채팅·공개 지역 이동·일반 인벤토리와 경계 왕복은 이 마지막 변경 뒤 각각 다시 실행하지 않았다. 실패한 실행의 기록과 수정 후의 기록을 분리했다.

## 검증 한계

- 30fps 지속과 250ms 이내 갱신 보장은 달성하지 못했다. 동시 공격은 약 1초간의 짧은 실행이다. 200명이 서로 피해 판정을 완료하는 부하와도 다르다.
- 장비 직접 클립 재생, 대형 월드의 장시간 GC·PSO·오디오와 실제 저사양 GPU 비용, 여러 사용자의 동시 던전 합류·복구는 이번 수치로 평가할 수 없다.
- 프로세스 간 연결 유지, 독립 서버 간 단일 타격 확정, 진행 중인 NPC 어그로·경로·행동의 소유권 이전과 다중 구역의 자동 재배치는 완성 범위 밖에 있다. 기존 연결 유지와 한 구간의 부하 이전을 이 기능들과 구분한다.
- 다중 물리 호스트, 독립 200접속, 실제 서비스 장애·장시간 운용, Linux Shipping·Cook·배포는 실행하지 않았다. 운영 DB나 배포 환경을 변경하지 않았다.
