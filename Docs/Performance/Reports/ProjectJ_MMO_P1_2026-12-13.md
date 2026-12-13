# 200인 전투와 서버 경계 P1 검증 · 2026-12-13

[후속 전투·영역 변경](ProjectJ_Combat_Dispatch_and_Region_Pressure_2026-12-13.md)에 포즈 재사용 비교와 SQL 030·031의 적용 범위, 남은 한계를 기록했다.

[전체 계획](../Planning/ProjectJ_MMO_Architecture_Plan_2026-12-12.md)과 [직전 12개 항목별 결과](ProjectJ_MMO_Role_and_Regions_2026-12-13.md)에서 재현이 가능한 여섯 가지 P1을 추적한다. 이 기록은 실제 동시 사용자 200명 또는 서비스 성능을 보장하지 않는다. 이전 결과는 해당 바이너리와 환경에서만 유효하다.

## 1. 공격 시 원거리 포즈

- [예산 서브시스템](../../../Source/Project_JCharacter/Private/System/Project_JCharacterAnimationBudgetSubsystem.cpp)이 기존 월드 후처리에서 다음 프레임에 한정된 원격 시각 포즈 후보를 정한다. `ProjectJ.AnimationBudget.RemotePosePopulation`은 기본 0으로 비활성이다. 이번 보간 실험값은 32다. 원거리 조건, 자기 캐릭터와의 거리, 관전 대상, 타깃과 파티 등을 확인한다.
- [메시](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp)는 실제 디스패치 시점에 역할, 요청 소유자, 긴급 갱신, 외부 제어·URO·ABA, LOD 연속성을 다시 검사한다. 그래프 갱신과 노티파이, 몽타주 시간은 유지하고 두 프레임에 한 번씩 원격 시각 포즈를 보간한다. 위상은 객체별로 분산한다. 캐시가 유효하지 않으면 엔진이 다시 평가할 수 있다. `remote_interpolation_requests`는 요청 수, `locomotion_evaluated`는 실제 평가 관측 수다. [Epic의 예산 할당기 설명](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-budget-allocator-in-unreal-engine)과 설치 엔진 5.9의 SkeletalMeshComponent 구현을 대조했다.
- 최초 두 실행에서 50ms 초과 시 모든 대상이 한꺼번에 정상 평가로 돌아갔다. 후속 실행에서는 단일 50ms 프레임에도 분산을 유지하고 1/12초를 넘는 긴 프레임에서는 보간을 중지한다. 기본 임계치와 동시 인원, 보간 요청과 실제 평가를 별도로 본다.

## 2. 지상 공격에서 발생한 공중 판정

[NetworkLoadFixture](../../../Source/Project_J/Testing/Project_JNetworkLoadFixture.cpp)의 Entry 바닥은 프로세스마다 생성되는 복제하지 않는 테스트 객체다. 상단 Z가 0이고 원점 Z가 −100cm인데 기본 이동성은 Movable이었다. 기존 실패에서는 정지 중인 캐릭터가 예상 Z 98.15 대신 198.15에서 Falling으로 관측됐다. 설치본의 BasedMovementUtils와 MoverDataModelTypes 및 [Mover 동기화 상태](https://dev.epicgames.com/documentation/unreal-engine/API/Plugins/Mover/FMoverDefaultSyncState?application_version=5.8)에서 동적 베이스 상대 좌표와 베이스 미해결 시 좌표 해석 경로를 확인했다. 과거 패킷의 베이스 비트까지 복원한 것은 아니다.

등록 전에 정적 바닥으로 설정하고 상단과 이동성을 검증한다. 공격 중 한 명이라도 비접지이면 거부하는 규칙은 보존했다. 기존 MMO1213GroundEvidence의 9프레임 실패 후 동일 트리거로 재확인했다. 실제 이동 발판, 월드 원점 이동과 패킷 손실 조합은 별도 검증 대상이다.

## 3. 장비와 망토

- [천 조정기](../../../Source/Project_JCharacter/Private/Components/Project_JAnimationUpdateCoordinatorComponent.Cloth.cpp)는 로컬 최대 반복 수를 제작 최소·최대 범위 안에서만 제한한다. `ProjectJ.ClothBudget.LocalMaxIterations=0`은 제작값을 유지한다. 복귀·시뮬레이션 교체 시 원래 소유권에 맞춰 복원한다. [Chaos 공유 설정](https://dev.epicgames.com/documentation/unreal-engine/API/Plugins/ChaosCloth/UChaosClothSharedSimConfig) 중 최대 반복 수만 바꿨다. 반복 수로 종료 대기 시간이나 관통 품질을 추정하지 않는다.
- 선택형 공유 물리 바운드는 본 이름과 인덱스 일치를 확인한 뒤 직접 인덱스를 사용한다. 앞선 시험에서 이득이 입증되지 않아 기본 비활성을 유지했다.
- [에디터 렌더 병합 시험](../../../Source/Project_J/Testing/Project_JRenderedOutfitTrial.cpp)은 [Epic 모듈형 캐릭터의 방식별 제약](https://dev.epicgames.com/documentation/en-us/unreal-engine/working-with-modular-characters-in-unreal-engine)을 반영해 동일한 원격 장비가 확정된 시점에 한 번만 실행한다. 로컬, 물리, 모프, 천, 개별 애니메이션과 재질 재정의 등은 제외한다. 기존 리더, 무기와 게임플레이 장비를 유지한다.
- P1GroundMerge에서 파츠 9개의 LOD 개수가 3과 1로 달랐고, P1MergeLOD에서 본 318개 중 308번 기준 자세가 다른 파츠가 확인돼 두 실행을 중단 판정했다. 저비용 LOD를 잃거나 기준 자세가 달라지지 않도록 단일 LOD 중 본 이름·부모·기준 변환이 일치하는 최대 그룹만 선택한다.
- P1MergeGroup에서 199명에 파츠 7개를 하나의 임시 메시로 공유했다. 78,811개 삼각형 보존, 섹션 16→15, 사전 검사와 생성 9.921ms, 연결 21.221ms다. **이동 중앙값은 병합 시 20.56ms, 대조군에서 16.92ms**였다. 원본 파츠가 숨은 채 등록돼 있고 새 프록시 비용도 포함된다. 시험은 단일 장비 고정 조건에 한정한다. 공격 화면을 확인했지만 촬영 순간이 달라 동일 시점의 외관·재질 비교까지 통과한 것은 아니다. 기본 경로에는 적용하지 않는다.

## 4. 전투 가능한 NPC의 GPU 인스턴싱

[AmbientCrowdSubsystem](../../../Source/Project_JCharacter/Private/Mass/Project_JAmbientCrowdSubsystem.cpp)은 실체와 전투 상태를 유지하면서 원격 복제 NPC의 검증된 무장 해제 대기·직진 구간을 기존 GPU 인스턴스로 표시한다. 진입 35m, 복귀 28m로 나누고 카메라와 플레이어 둘 다 확인한다. 검증한 메시·재질·공급자·클립과 일치하지 않거나 장비, 타깃 강조, 방향 전환, 공격·피격·사망, 포즈 요구 등이 생기면 원본을 사용한다. `ProjectJ.NPC.CombatCrowd 0`으로 이 확장만 해제할 수 있다.

CombatProxyEligibility와 CombatProxyRestore 회귀는 적격 조건 및 복귀에 대한 검증이다. 이전 비전투 NPC 200개 사례를 플레이어의 공격·피격 GPU 재생 결과로 사용하지 않는다. 해당 연출에는 직업·장비별 클립, 무기 정렬, 피격·취소 시점과 노티파이 일치 자료가 더 필요하다.

## 5. 연결 유지와 경계 간 상태

- [SQL 029](../../../Infra/migrations/029_region_boundary.sql), [경계 서브시스템](../../../Source/Project_J/Network/Project_JRegionBoundarySubsystem.cpp), [체류 규칙](../../../Source/Project_JMMO/Public/MMO/RegionBoundary.h)을 함께 사용한다. 기본 비활성이다. UE 워커의 `-ProjectJRegionWorker -ProjectJRegionBoundary`와 Nakama의 `PROJECT_J_REGION_BOUNDARY=1`을 함께 설정한다.
- 0.25초마다 최대 96개 표본과 인접 영역 8개를 다룬다. 이웃 워커의 공개 캐릭터와 소유한 인카운터 NPC, 전투 상태를 시야와 거리로 거른 뒤 20m 이내 최대 12개 익명 표식만 전달한다. 1m 양자화한 좌표는 표시 전용이다. 피해 적용, 타깃 선택 또는 AI의 공격 허가로 쓰지 않는다.
- 0.8초 이내의 유효하고 완전한 표본, 같은 세션 세대, 공유 변, 경계 깊이 2.5m와 안전 위치 이격 6.5m 제한을 검사한다. 7.5m 이내 배제 표본이 있거나 권한 검증이 실패하면 연결 유지 특례를 적용하지 않는다. 깊은 이전은 기존 티켓과 재접속 경로를 유지한다. 경계 너머의 GAS 판정과 AI 위협 목록·경로·버프 이전은 제공하지 않는다.
- 깊은 이전 직후 이전 워커의 Iris가 이미 사라진 대상을 참조하는 RPC를 거부하는 문제가 발견됐다. [GameMode](../../../Source/Project_J/Game/Project_JGameModeRegions.cpp)는 빙의와 입력·GAS를 즉시 해제하고 기존 캐릭터를 보이지 않게 하고 충돌을 끈다. 이전 연결 종료 시 파기하고 응답이 없는 경우 이전 요청 시작 후 20초를 보존 한도로 둔다. 클라이언트·두 서버 모두 Iris RPC 오류를 실패로 처리한다.

## 6. 실행 중 경계 재배치와 장애 처리

[SQL 028](../../../Infra/migrations/028_live_region_cut.sql)에서 운영자 요청마다 양쪽 워커 인스턴스와 세대, 임대, 진입 중인 티켓·대기열, 던전 복귀점과 복구 위치를 검사한다. 활성 플레이어와 인카운터가 남는 영역 안에 있어야 한다. 제공 측을 먼저 축소하고 양쪽의 동일 요청 승인이 모이면 두 경계와 세대를 한 트랜잭션에서 갱신한다. 수신 측은 확정한 임대를 받은 후에 확장한다. 거부·취소, 오래된 승인, 임대 상실과 20초 제한을 검사한다. 플레이어나 AI가 있는 띠 자체를 넘기거나 부하만으로 자동 재분할하지 않는다.

[연결 및 취소 절차](../../../Infra/deploy/agones/region-routing.md)를 따른다. 실행 중 재배치는 정지 상태 도구와 분리했다. 단일 PC 두 워커의 동작과 물리 호스트 장애 시험은 범위가 다르다.

[영역 재생기](../../../Scripts/Validation/Replay-RegionBoundary.py)는 최대 워커 비용과 경계·재배치 비용을 함께 비교한다. [De Vleeschauwer 외의 동적 마이크로셀 배치 연구](https://backoffice.biblio.ugent.be/download/328208/562670)에서 다루는 최대 부하 기준을 참고했다. 실제 처리 단위는 이 프로젝트의 인접 직사각형 두 개다. 격자 모드에서 `--live-proposal --max-moves 0`은 세대가 있는 레이아웃을 대조하고 동일 축의 빈 띠만 후보로 둔다. 최신 표본에서 단 한 번의 이동이 발생해야 028에 맞는 제공자·수신자와 세대 인수를 출력한다. 실제 DB 변경 권한은 갖지 않는다.

[네이티브 시험](../../../Infra/scripts/test-local-native-backend.ps1)의 `-VerifyBoundaryContinuity`에서 최초 등록만 기다렸을 때는 양쪽이 제때 응답하지 못해 요청이 만료됐다. 양쪽의 두 번째 주기 임대와 유효한 경계 정보 수신을 확인한 뒤 요청하도록 바꿨다. 로컬 PostgreSQL·Nakama와 UE 워커 2개에서 입장 전에 Entry의 경계를 X=0에서 −100cm로 옮기고 양쪽의 세대 1을 확인했다. 이동 띠에 사용자가 없는 경우다. 클라이언트 입장 이후 시험용 위치 주입으로 아래 경로를 통과했다.

| 관측 | X 좌표 | 채널 | 세션 세대 | 결과 |
|---|---:|---:|---:|---|
| 입장 | −200 | 1 | 1 | 소유권 획득 |
| 동쪽 얕은 체류 | 125 | 1 | 1 | 연결·빙의 유지 1.159초 |
| 동쪽 깊은 이전 | 350 | 2 | 2 | 티켓 소비·재접속 |
| 서쪽 얕은 체류 | −125 | 2 | 2 | 연결·빙의 유지 1.191초 |
| 서쪽 깊은 이전 | −350 | 1 | 3 | 티켓 소비·재접속, DB 일치 |

최종 로컬 실행 NativeBackend-d2cc7cd113324d489b08cf41c3a85513에서 Iris RPC 오류 0건이다. 복귀를 포함한 양방향 관측이며 지연망·비정상 종료나 장시간 재시도를 모두 보장하지 않는다.

## 재현과 해석

UE 5.9 Windows Development Editor 기반 Entry, 오프스크린 1280×720, 별도 서버와 실제 클라이언트 2개를 같은 PC에서 실행했다. 관찰자 화면에는 자기 캐릭터 1개, 다른 접속자 1개, 서버 AI가 조종하는 플레이어 캐릭터 198개가 있다. 전원 표시를 위해 시험 서버의 가시 인원 상한만 풀고 연결당 500,000B/s와 전체 송신당 16패킷을 요청했다. 운영 AOI와 200개 실접속의 결과로 확대할 수 없다.

아래 표의 이동은 피벗 포함, 공격은 전원 동시 몽타주가 유효한 지상 공격이다. [집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py)는 캡처 요청 프레임과 그 뒤 두 프레임을 제외한다. 공격 첫 1초를 포함한다. 비접지 검사는 캡처 구간까지 전부 포함한다. 시간 단위는 ms이며 두 숫자는 중앙값 / p95다. 짧은 공격 표본에서 p95는 최댓값에 가까워 한 번의 실행 차이만으로 효과를 확정할 수 없다.

| 실행명 | 이동 프레임 | 동시 공격 표본 | 공격 프레임 | 공격 게임 스레드 | 공격 GPU | 공격 33.33ms 초과 |
|---|---|---:|---|---|---|---:|
| P1Ground01 | 17.30 / 20.64 | 12 | 54.53 / 82.54 | 47.21 / 73.57 | 9.75 / 13.35 | 12 |
| P1GroundCap | 16.98 / 20.36 | 15 | 46.79 / 78.03 | 42.32 / 72.04 | 6.74 / 12.11 | 15 |
| P1MergeGroup | 20.56 / 22.78 | 14 | 49.90 / 70.98 | 43.85 / 78.19 | 10.67 / 14.34 | 14 |
| P1Adaptive | 16.92 / 20.14 | 14 | 50.53 / 76.44 | 47.15 / 69.34 | 9.99 / 12.73 | 14 |
| P1FullPose | 16.92 / 18.68 | 14 | 47.57 / 79.48 | 47.70 / 68.33 | 7.53 / 13.11 | 14 |

- P1Ground01과 P1GroundCap은 변경 전 50ms 조건에서 각각 제작값과 10회 상한을 사용했다. 공격 중 원시 반복 수는 10~15회와 10회였다. 나머지 세 실행도 상한 10회다. 다섯 번의 유효한 지상 실행 모두 비접지 공격이 0건이다.
- P1Adaptive와 P1FullPose는 보간 임계치만 32와 0으로 다르다. 전원 동시 재생 원시 17프레임씩을 대조하면 평균 보간 요청 54.9 대 0, 실제 평가 관측 190.2 대 200이다. 보간 요청과 평가 감소량은 같지 않다. 엔진 강제 평가 사유별 수와 종료 대기 시간을 이 측정으로 분리할 수 없다. 중앙값이 악화되었고 꼬리 지연도 일관된 이득이 없어 **최종 보간 기본값은 0**으로 변경했다. 근접 공격과 직접 판정의 정확성을 희생하지 않는다.
- P1MergeGroup은 P1Adaptive에 장비 병합을 더한 조건이다. 세 실행 모두 동시 공격 14개 표본 전부가 30fps 예산을 넘었다. 이동보다 공격 시 게임 스레드 부담이 크다. 측정 기계와 같은 PC에 있는 서버·클라이언트의 CPU 경쟁, 에디터 오버헤드와 실제 그래프·천 완료 대기를 분리하려면 서로 다른 물리 호스트와 동일 타임라인의 CPU·GPU 트레이스가 필요하다.

### 밀집 연결의 상태 갱신과 장애 복구

[수신 검사기](../../../Scripts/Validation/Validate-MoverBufferCapture.py)는 250ms 초과 표본이 연속될 때 첫 초과 관측부터 다음 정상 관측까지의 시간과 종료 시 미회복 상태를 분리한다. 3개 원격 캐릭터를 관측한 점프 단계에서 스트림별 디코딩 경과 시간 p95 중 최댓값은 P1Adaptive 133.9ms, P1FullPose 133.8ms였다. 다섯 실행에서 250ms 초과 표본은 없었다. 이는 실제 공격의 서버 처리 지연, 패킷 손실, 199명 전체의 최악값을 나타내지 않는다. 더 넓은 PlayerState 노출과 교전 상대 우선순위는 운영 AOI로 검증해야 한다.

[경계 회귀](../../../Infra/scripts/check-region-boundary.mjs)에서 워커 교체 후 새 프로세스의 첫 프레임을 수용하고 이전 프로세스의 더 큰 순번을 거부한다. [명령 회귀](../../../Infra/scripts/check-mmo-commands.mjs)에는 임대 상실·취소·늦은 승인·세대 충돌·저장 경합과 유지 영역에 세션이 있는 경우를 포함한다. 물리 장비의 전원 손실이나 실제 WAN 단절은 재현하지 않았다.

로컬 결과는 프로젝트의 `Saved/Validation/GroupD_20260910/<실행명>` 아래에 있다. 원시 측정값은 Client1/Rendered의 frames.csv와 decoded-endpoint-observation.json, 설정은 manifest.json, 종합 판정은 verification.json에 남는다. 현재 코드에서 아래 명령은 병합과 보간을 끈 P1FullPose 비교 조건이다. 새 실행명을 사용하고 한 번에 하나씩 실행한다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName P1AdaptiveRepeat01 -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -Port 17964 -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -ConnectionBytesPerSecond 500000 -IrisPacketsPerFullSend 16 -RenderedLocalClothMax 10 -RenderedFullPose
python -B -m unittest Scripts.Tests.test_mover_audit_tools Scripts.Tests.test_mover_crowd_evidence
python -B Scripts/Validation/Replay-RegionBoundary.py --self-test
```

상한 옵션을 빼면 제작값을 사용한다. `-RenderedFullPose`를 `-RenderedRemotePosePopulation 32`로 교체하면 P1Adaptive와 같은 조건이 된다. 여기에 `-RenderedMergeOutfits`로 선택형 병합을 켤 수 있다. 이전 50ms 조건의 실행은 당시 바이너리에서 얻은 기록이다.

## 검증 범위와 미완료 조건

- direct UnrealBuildTool로 Project_JEditor Win64 Development 증분 빌드 성공. ProjectJ 회귀 68개와 이동·군중 Python 48개 통과. 영역 재생기 자체 검증, 독립 PGlite의 001~029 및 경계·명령 회귀, 로컬 네이티브 왕복을 통과했다.
- 현재 확인된 P1에는 두 원문에서 언급한 밀집 지역 갱신 지연과 워커 장애 복구도 포함한다. 전체 사용자 규모를 검증할 수 있는 운영 추적 자료는 없다. P1 종료 조건으로 **실전 다중 호스트에서 200개 소켓 및 공격 지연, 실제 장비별 품질과 프레임, 원거리 공격 GPU 클립, 깊은 영역 무재접속, 경계 전투·AI 단일 권위, 점유 영역의 라이브 이전과 장애 복구**가 남는다.
- [기존 12개 우선순위](ProjectJ_MMO_Role_and_Regions_2026-12-13.md)의 파티·던전 다중 사용자 흐름, 대형 월드 장기 GC·PSO·오디오, 밀집 VFX, 장시간 장애·복구 및 Linux Cook·서비스 배포는 이번 시험의 완료 범위 밖이다. 배포하거나 운영 데이터를 변경하지 않았다.
