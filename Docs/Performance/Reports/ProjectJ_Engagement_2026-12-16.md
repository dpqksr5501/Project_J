# 200명 혼합 전투의 연결별 Iris 우선순위 · 2026-12-16

## 적용 결과

기존 전송 예산으로 200명을 모두 표시하면서, 가까운 상대의 공격 입력에서 관찰 클라이언트의 첫 모션까지 걸린 시간이 두 비교에서 각각 177→59ms, 150→55ms로 줄었다. 반면 원거리 수신 간격이 200ms를 넘긴 비율은 16.2%에서 22.6%로 올랐다. 전송 순서가 달라진 효과이며 전체 혼잡은 남아 있다.

기본 설정에서는 별도 명령 없이 적용된다. 서버에서 `ProjectJ.Net.EngagementPriority 0`을 실행하면 연결별 추가 점수만 빠진다. `1`로 되돌리면 다시 적용된다. 상위 설정인 `ProjectJ.Net.CombatIrisPrioritizer`를 끄면 전투 등급 전환 자체가 중단돼 같은 비교가 되지 않는다.

## 서버가 전송 순서를 정하는 과정

[기존 200명 측정](ProjectJ_Scale_2026-12-16.md)의 공격 중 최대 갱신 경과 시간은 캐릭터마다 몽타주 재생 중 관찰한 마지막 Mover 갱신의 최대 나이다. 여기서는 입력 후 첫 몽타주를 확인한 시간과 연속 수신 간격도 따로 측정했다.

1. `Project_JBaseCharacter.cpp`에서 복제를 시작하거나 GAS 상태 태그가 바뀌면 `Project_JNetObjectPrioritizer_Combat.cpp`가 사망, 보스, 공격·회피·피격, 전투 자세, 이동 순서로 한 등급을 고른다. 등급은 액터 단위다.
2. 군중 필터가 먼저 각 연결의 복제 대상을 고른다. 기존 NPC 공격 대상 가산점은 표시 수 제한이 있는 경우의 선택에 쓰였다. 전체 표시에서는 같은 25m 안의 전투 캐릭터가 소유자 보정을 제외하면 모두 3점이라 실제 교전 거리 차이가 반영되지 않았다.
3. UE 5.9 Iris는 변경되고 복제 대상인 객체의 우선순위를 연결마다 누적하고 송신 후 초기화한다. 전송량이 제한되면 높은 점수가 전송 순서를 앞당길 수 있다. 점수로 폴링 주기나 특정 도착 시간을 보장할 수는 없다.
4. `DefaultEngine.ini`에서 `ProjectJCombatActive`만 `UProject_JEngagementPrioritizer`로 연결했다. 기존 구면 점수와 소유자 보정을 먼저 적용한다. 현재 연결의 Pawn에서 3.5m 이내면 최소 6점, 5.5m 이내면 최소 4.5점이다. 이 Pawn을 노리는 유효 NPC 공격 의도나 현재 공격 창에서 서버가 확인한 양방향 접촉은 최소 9점이다. 가장 큰 값 하나만 쓴다. 접촉 기록만으로 피해 적용을 단정하지 않는다.
5. 유효한 연결, Pawn, 같은 프레임의 군중 필터 기록이 없으면 기존 점수를 쓴다. 자기 Pawn, 일반 이동, 전투 자세, 사망, 보스의 기존 경로를 유지한다. 서버에서 `ProjectJ.Net.EngagementPriority 0`으로 추가 점수만 끌 수 있다. 기본값은 1이다.

## 시험 조건과 해석

- UE 5.9 Development, 전용 서버와 별도 소켓 2개, 플레이어 캐릭터 200명 중 실제 연결 2명과 서버 입력 198명. 별도 NPC 32쌍이 동시에 공격한다. Client1은 1080p D3D12, Client2는 NullRHI다. 동일 PC에서 인위적인 지연과 손실 없이 측정했다.
- `-RenderedFullRoster`로 해당 실행의 표시 상한만 해제했다. 일반 서버의 기본 군중 제한 60명과 부하 제어, `DedicatedServerEngine.ini`의 `MaxBattlePlayers=127`은 유지했다. 200명 동시 표시 시험이며 200개 독립 연결의 수용량은 미검증이다.
- 전송 예산은 연결당 100,000 B/s, 일반 송신당 3패킷이다. 모든 캐릭터의 활성 전투 등급 진입과 서버의 실제 가산 횟수를 확인한다. 가산 횟수는 연결과 프레임에 걸친 누계다.
- 양쪽 소유자의 실제 입력 직전과 관찰 클라이언트가 원격 몽타주를 처음 확인한 시점에 같은 PC의 단조 시계를 읽는다. 게임 스레드 관측까지의 시간이며 화면 출력 완료, 피해 확정, 왕복 지연과는 구분한다. 198명은 서버 입력부터 측정한다. 평가 구간은 공격 시작 시의 서버 거리로 나누고 실제 우선순위는 매번 현재 위치로 계산한다.
- 수신 간격은 몽타주 도중 같은 캐릭터의 연속 Mover 디코드 사이 시간이다. 누락된 일련번호를 건너뛴 쌍은 제외한다. P95는 각 실행에서 올림 순위로 구한다. 실제 상대 공격은 실행당 한 번이므로 개별 값으로 제시한다.

## 전송 우선순위 비교

초기 JEng16 네 번은 3.5m와 5.5m 기준으로 7.5점과 5점을 시험했다. 근거리 평균 수신 간격은 기존 150~154ms에서 82ms로 줄었고, 원거리는 150~153ms에서 159~163ms로 늘었다. 이때 두 번째 클라이언트의 입력 시각 기록이 빠져 두 클라이언트 사이의 공격 지연 계산에서 제외했다. 원거리 비용을 줄이려고 점수를 낮추고 두 연결 모두 입력 시각을 기록하도록 수정했다. 아래 네 번은 소유자 배치도 달라져 초기 실험과 직접 합산하지 않는다.

[최종 실행별 수치](Data/ProjectJ_Engagement_2026-12-16.csv)에서 `peer`는 실제 상대 한 명, `near`는 5.5m 이내 서버 구동 플레이어 10명, `far`는 그 밖의 188명이다. 거리 외 시간 단위는 ms다. 송신량은 44단계 서버의 전체 연결 합계이며 시험 제어 트래픽도 포함한다.

| 실행 | 적용 | 실제 상대 거리 | 입력→첫 모션 | 상대 수신 평균 | 근거리 수신 평균 / P95 | 근거리 첫 모션 P95 | 원거리 수신 평균 | 원거리 200ms 초과 | 전체 최대 경과 시간 P95 |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| JClose16_1_0 | 끔 | 2.19m | 177.1 | 162.5 | 151.2 / 221.8 | 203.0 | 154.7 | 223/1460 | 243.5 |
| JClose16_2_1 | 켬 | 1.89m | 58.7 | 82.8 | 89.5 / 134.7 | 136.3 | 156.9 | 325/1381 | 248.0 |
| JClose16_3_1 | 켬 | 2.70m | 55.3 | 92.3 | 90.1 / 132.4 | 128.2 | 157.7 | 313/1436 | 242.1 |
| JClose16_4_0 | 끔 | 2.45m | 150.3 | 166.8 | 154.0 / 226.7 | 196.2 | 156.0 | 248/1443 | 247.4 |

- 두 쌍 모두 실제 상대의 첫 모션을 95~118ms 일찍 관측했다. 실행당 한 번이라 장기 분포를 대표하지 않는다. 서버의 첫 전투 등급 확인까지 걸린 시간에는 입력 전송, 처리, 서버 틱이 함께 들어간다.
- 근거리 200ms 초과 간격은 21/160에서 0/272로 줄었다. 근거리 첫 모션 평균은 첫 쌍에서 119→135ms, 다음 쌍에서 179→128ms로 방향이 달랐다. 첫 모션 P95는 두 쌍 모두 개선됐다. 10명 기준 P95는 최대값이다.
- 원거리 200ms 초과 간격은 471/2903(16.2%)에서 638/2817(22.6%)로 늘었다. 전체 최대 갱신 경과 시간 P95는 242~248ms 범위에 남았다. 원거리 전송을 보장하는 하한이나 전체 혼잡 해소 효과는 확인되지 않았다. 서버 송신량은 175,083~175,314 B/s, 서버 프레임 P95는 34.09~34.21ms였다.
- 모든 실행에서 캐릭터 본체·무기·의상 시뮬레이션 각 200개, Nanite 파츠 1,600개, 원격 이륙·착지 각각 199개, 공중 상태 불일치 0건을 확인했다. 활성화 시 점수가 실제로 오른 횟수는 756회와 813회다. 이 시나리오의 직접 표적·접촉 가산은 0회여서 근접 거리 효과만 입증한다.
- 별도 JEngMelee1에서 실제 클라이언트의 대검 공격으로 이동 중인 NPC의 서버 체력이 1000에서 990으로 감소했다. 접촉 5건, 효과 1건, 추가 요청은 DuplicateTarget으로 거부됐다. 지연된 요청을 되감기로 승인하는 사례는 없었다.
- JEngThreat1·2는 플레이어 소유 시 자동 등록된 두 대상을 기존 시험이 허용하지 않아 준비 단계에서 실패했다. 시험 전용 NPC만 직접 등록·해제하도록 고친 JEngThreat3에서는 거리상 가장 가까운 상대와 다른 위협 대상이 선택됐다. 양쪽 클라이언트에서 공격과 체력 상태가 확인됐고 다음 공격을 적중 전 취소하자 추가 피해가 없었다. 이 검사는 기능 검증이며 9점 가산의 지연 개선 수치는 측정하지 않았다.
- UE 5.9 Editor 빌드, 최종 자동화 검사 37개, Python 검사 151개가 통과했다. 인터넷 환경, 200개 소켓, 연속 공성전과 패키지 빌드는 미검증이다.

## 재현

프로젝트 루트에서 PowerShell로 실행한다. 아래 예시는 사용 가능한 첫 포트를 19671로 가정한다. 같은 빌드에서 실행 순서를 뒤집어 두 쌍을 측정한 뒤, 로그와 CSV를 보관하기 전에 결과를 비교한다.

```powershell
$prefix = Get-Date -Format 'yyyyMMdd_HHmmss'
$runs = @()
$firstPort = 19671
foreach ($mode in 0, 1, 1, 0) {
    $index = $runs.Count
    $name = "Engagement_${prefix}_${index}_$mode"
    ./Scripts/Validation/Measure-Network.ps1 -RunName $name -Port ($firstPort + $index) -Animation -NoTrace `
        -RenderedCrowd -ClientCount 2 -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster `
        -RenderedCloseOwners -ServerPerformanceThreads -IrisCSV -RenderedEffectsQuality 3 `
        -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedMixedCombat `
        -RenderedNoScreenshots -RenderedDeliveryTiming -RenderedHeight 1080 -RenderedTranslateLimit Baseline `
        -RenderedAirInput Original -RenderedEvaluationPriority Dense -RenderedSyncTrial Observe `
        -RenderedSkeletalRayTracingSupport 1 -ConnectionBytesPerSecond 100000 -IrisPacketsPerFullSend 3 `
        -ServerEngagementPriority $mode
    $runs += "Saved/Validation/GroupD_20260910/$name"
}
python -B Scripts/Validation/Compare-MixedClient.py --axis serverEngagementPriority @runs
```

원본은 `Saved/Validation/GroupD_20260910`의 실행별 폴더와 `Saved/Validation/PlayerLocomotion/JNetPriorityTests*`에 대응한다. [중앙 보관 절차](../../Maintenance/Local_Archive_Policy.md)에 따라 `Saved/StorageCleanup_20261104/LocalSpace_20261216_Engagement16.jsonl`에 원본 경로, 크기, SHA-256, 중앙 위치와 검증 결과를 기록했다. 필요한 파일은 `Scripts/Maintenance/Restore-LocalArchive.ps1 -OriginalPath`에 원래 절대 경로를 넘겨 복원한다.
