# 같은 지도에서 영역별로 전용 서버 나누기

## 036 한 방향으로 여러 차례 부하 재분배

035가 적용된 DB에 [036](../../migrations/036_region_balance.sql)을 한 번 적용한다. 기존 035 호출은 한 번만 실행된다. 다단계 재배치에는 운영자가 다음과 같이 별도 허용 범위를 지정한다. 두 명령의 세대와 좌표는 아래의 035와 같은 예시다. 두 정책을 동시에 실행하지 않는다.

```sql
SELECT pj_start_region_balance('Entry',1,2,'x',-100,1,1,1,1,3000,1500,180,3);
SELECT cut_id,state,reason,balance,active_moved,receiver_synced,expires_at
FROM pj_region_live_cuts WHERE zone_id='Entry';
```

마지막 두 값은 최초 허용 시간(30~900초)과 첫 회를 포함한 상한(1~8회)이다. `balance.remaining`은 추가 시도 수다. 좌표 끝에 도달하면 남은 허용 횟수가 있어도 중단한다. `balance.until`은 새 관찰을 시작할 수 있는 시한이다. 이미 개시한 인계에는 기존 임대·완료 시간을 적용한다.

1. 양쪽 승인과 실제 인계, 수신 측 동기화, 티켓 소비, 이전 임대 보호 시간이 모두 끝나야 한다. 다음 관찰에 30초 미만이 남거나 워커가 교체되면 반복하지 않는다.
2. 내주는 서버의 다음 유효한 임대 갱신에서 점유 위치를 다시 읽는다. 같은 방향·끝점과 허용 인원을 지키며 새 식별자로 부하 표본을 처음부터 다시 모은다. 승인된 두 채널 밖으로 전파되지 않는다.
3. 추가 시도 중단은 직전에 읽고 확인한 UUID를 바인딩해 `SELECT pj_stop_region_balance('Entry', $1::uuid)`로 요청한다. `false`면 현재 상태를 다시 확인한다. 이 함수는 진행 중인 인계를 취소하거나 완료된 소유권을 되돌리지 않는다. 진행 중인 변경 취소에는 아래 035 절차를 따른다.

UE에서는 필드 NPC가 자기 생성 지점을 계속 보유한 워커의 확장 구간 안으로 이동한 경우에 한해 해당 NPC의 원래 제어를 유지한다. 출처가 불분명한 폰이나 다른 서버로 넘겨야 할 활성 NPC는 차단한다. 이웃의 접근 신호로 준비했다가 참여 기록 없이 취소된 일반 필드는 대기 상태로 돌아오면 검사 대상이 될 수 있다. 실제 참여나 보상 이력이 있는 필드에는 이 예외를 적용하지 않는다.

[격리된 회귀 시험](../../scripts/check-occupied-pressure.sql)은 두 번의 커밋과 각 티켓의 소비를 검증한다. [실행 결과와 한계](../../../Docs/Performance/Reports/ProjectJ_Crowd_Balance_2026-12-13.md)에서 실제 UE 워커 실행과 구분한다.

## 035 점유 구간의 부하 기반 이전

034까지 순서대로 적용한 DB에 [035](../../migrations/035_occupied_pressure.sql)를 한 번 적용한다. 기존 임대 함수를 보존해 호출한다. 이전 마이그레이션을 다시 덮어쓰지 않는다. 적용만으로 경계가 바뀌지는 않는다. 양쪽 워커가 같은 버전의 점유자 이전과 부하 표본을 지원해야 한다. 아래 명령은 운영 권한으로 한 번 요청하며 클라이언트 RPC에서는 호출하지 않는다.

```sql
-- 격리된 시험 예시. 첫 확장 이후 채널 1과 2의 경계는 X=1800, 세대는 각각 1이다.
SELECT pj_arm_population_cut('Entry',1,2,'x',-100,1,1,1,1,3000,1500,90);
SELECT cut_id,state,reason,pressure,active_moved,receiver_synced
FROM pj_region_live_cuts WHERE zone_id='Entry';
```

인수는 맵, 내주는 채널과 받는 채널, 축, 이동 허용 끝점(cm), 양쪽 현재 세대, 복구점 한도(1~64), 활성 사용자 한도(1~16, 복구점 한도 이내), 틱 비용 기준과 최소 차이(µs), 관찰 시간(30~900초) 순이다. 실제 유효 부하 기준은 목표 하드웨어에서 정한다. 시작 위치를 침범하거나 이웃 변이 일치하지 않으면 거절한다.

- 선택한 `edge_cm`은 허용 끝점보다 가까울 수 있다. 같은 정수 cm에 모인 사용자는 같이 처리한다. `candidate_count`는 이전 후보의 상한 추정치다. 최신 체크포인트와 현재 워커의 식별자를 사용하며 접속 중인 인원은 UE가 다시 검사한다. 수신 용량과 실제 예약은 인계 직전까지 재검사한다. 좌표를 고정하려면 같은 인수 순서의 `pj_arm_occupied_region_cut`을 쓴다.
- `PROBING` 동안 이동과 체크포인트는 계속된다. 양쪽에서 서로 겹치지 않는 128틱 이상의 표본을 세 쌍 연속 확인해야 한다. 내주는 쪽의 p95가 기준 이상이고 받는 쪽은 기준 미만이며 차이가 설정 이상이어야 한다. 한쪽이 교전·저장·준비 중이면 진행을 보류한다. 이동 허가와 임대 확인이 끝나기 전에 접속자를 해제하지 않는다.
- `PENDING` 단계는 35초 이내에 수신 측 준비, 기존 소유자의 확인과 단일 트랜잭션 커밋을 거친다. 완료 전 취소는 `pj_cancel_live_region_cut`을 사용한다. 완료 후 원상 복귀는 임대 대기 시간이 지난 뒤 현재 세대를 기준으로 반대 방향을 새로 승인한다. 반복 실행하는 자동 정책은 설치하지 않는다.
- 로컬에서는 아래 `-VerifyRollingRegion` 자리에 `-VerifyOccupiedPressure`를 넣는다. 격리된 시험 컨트롤러만 첫 워커에서 제한된 시간 동안 물리 질의를 실행한다. 요청 결과, 측정치, 새 권위와 클라이언트의 조작권 복구 시각은 [실측 보고서](../../../Docs/Performance/Reports/ProjectJ_Pressure_and_Combat_2026-12-13.md)에서 확인할 수 있다.

## 032~034 접속 중 영역 변경

[실행 결과와 적용 한계](../../../Docs/Performance/Reports/ProjectJ_Connected_World_2026-12-13.md)를 확인한다. 031까지 적용한 DB에는 [032](../../migrations/032_occupied_region_cut.sql), [033](../../migrations/033_region_engagement.sql), [034](../../migrations/034_region_approach.sql)를 차례대로 적용한다. 032가 기존 임대·로그인 함수를 내부 호출로 보존한다. 업데이트 뒤 이전 버전의 함수를 덮어쓰지 않는다. 동일 버전의 Nakama 모듈과 두 UE 워커를 사용한다.

| 선택 기능 | UE 전용 서버 양쪽 | Nakama runtime.env |
|---|---|---|
| 이웃 프레임 | `-ProjectJRegionWorker -ProjectJRegionBoundary` | `PROJECT_J_REGION_BOUNDARY=1` |
| 접근 방향으로 경계 이동 | 위 플래그와 `-ProjectJRegionApproach` | 위 설정과 `PROJECT_J_REGION_APPROACH=1` |
| 전투 중 추격 유지와 합류 | 이웃 프레임과 `-ProjectJRegionEngagement` | 이웃 프레임과 `PROJECT_J_REGION_ENGAGEMENT=1` |

합류는 양쪽 모두 `ProjectJ.Combat.OpenWorldPvP=1`일 때만 시도한다. 피격·보상은 권위를 가진 워커의 기존 검증을 통과해야 한다. 일반 이동 허용이나 표식만으로 이 조건을 대체하지 않는다.

다음은 경계가 X=0이고 양쪽 스폰이 각각 −3000, 5000cm인 격리된 Entry 시험의 예다. 운영에서는 지도와 스폰, 세대, 구역 점유자, 목적지 여유를 확인한다. 이동할 수 있는 방향과 한계를 명시하지 않은 곳에는 자동 확장이 없다.

```sql
INSERT INTO pj_region_corridors(zone_id,receiver,donor,axis,direction,limit_cm,step_cm)
VALUES ('Entry',1,2,'x',1,1800,2000);
```

워커가 관측한 이동으로 세대 1로 확정되고 이전 요청 유효 시간이 지난 뒤 플레이어 1명을 포함한 이동을 허용하는 시험은 다음과 같다.

```sql
SELECT pj_begin_occupied_region_cut('Entry',1,2,'x',-100,1,1,1,1);
SELECT state, reason, active_moved, receiver_synced, recoveries_moved, expires_at
FROM pj_region_live_cuts WHERE zone_id='Entry';
```

마지막 두 인수는 전체 복구점 수의 상한과 그중 접속 중인 인원 상한이다. 활성 인원은 1~16명이며 전체 상한을 넘을 수 없다. 수신 승인이 먼저다. 35초 안에 두 워커가 준비되지 않으면 새 요청으로 재평가한다. `APPLIED` 이후 수신 워커가 해당 세대를 확인해야 티켓을 보낸다. 티켓이 유실되거나 수신자가 교체되면 새 로그인으로 확정 좌표를 조회한다. 미확정 취소는 아래 절을 따른다. 접근 정책은 해당 방향의 규칙을 제거하고 진행 중인 요청을 확인한 뒤 끈다. 확정 세대를 수동으로 낮추지 않는다.

로컬 검증은 기존 `-VerifyBoundaryContinuity`와 같은 경로에서 단독으로 실행한다. 별도 임시 PostgreSQL과 Nakama를 사용한다.

```powershell
pwsh -NoProfile -File Infra/scripts/test-local-native-backend.ps1 -PostgresBin $pgBin -NakamaExe $nakama -UnrealEditor $editor -VerifyRollingRegion -PostgresPort 16431 -NakamaPort 17562
```

실행별 `verification.json`의 `regionClientTiming`은 첫 입장, 점유 구간 인계, 역방향 복귀 순이다. `welcomeMs`, `mapReadyMs`, `possessionMs`는 모두 해당 접속 시작을 기준으로 하며 `afterLoadMs`는 맵 로드 완료부터 빙의까지다. [집계 스크립트](../../scripts/Measure-RegionTravel.ps1)에 `-ClientLog <실행 폴더>/BoundaryClient.log`를 주면 기존 로그를 재검사한다. `-RequireClassReuse`는 동일 캐릭터의 두 번의 이동에서 클래스 재사용과 해제 기록을 필수로 확인한다. 시작 맵에 최초 진입할 때는 재사용을 요구하지 않는다. 이 값은 입력 공백이나 배포된 클라이언트의 로딩 시간을 보장하지 않는다.

기본값은 비활성이다. 한 지도의 각 직사각형에 전용 서버 한 대와 고유한 채널 번호를 지정한다. 얕은 체류 조건을 벗어나 이전이 필요하면 같은 지도에서 다른 서버로 다시 연결한다. 최초 입장과 재접속은 각각 시작 영역과 마지막으로 확정한 영역의 대기열을 사용한다. 포화 상태인 영역에서 다른 영역으로 임의 분산하지 않는다.

## 실행 중 재분할과 경계 접촉 확장

[후속 구현·검증 범위](../../../Docs/Performance/Reports/ProjectJ_Combat_Dispatch_and_Region_Pressure_2026-12-13.md)를 함께 확인한다. 새 워커와 Nakama 모듈은 029까지 적용된 스키마에 030, 031을 순서대로 적용한 뒤 사용한다. 구형 워커와 같은 영역을 혼용하지 않는다. 029 경계 기능의 활성화 조건은 같다. 시간 제한이 있는 도착 정보는 일반 NPC 활성화에만 쓴다. 반대 방향으로 근접한 두 예약이 동시에 오면 뒤쪽에 `BUSY`가 반환될 수 있다.

- 030에서 즉시 시작 함수의 8번째 인수는 옮길 수 있는 오프라인 복구점 수다. 7인수 호출은 이동을 허용하지 않는다. 기존에 쌓인 복구점이 있어도 무조건 폐기하지 않는다.
- 한 쌍에 부하 조건을 걸려면 관리 권한으로 `pj_arm_live_region_cut(zone, donor, receiver, axis, cut, donor_generation, receiver_generation, recovery_limit, threshold_us, gap_us, seconds)`를 호출한다. 시간은 30~900초다. 같은 구역에 진행 중인 요청이 있으면 기다린다. `pj_region_live_cuts`의 state, pressure, reason, recoveries_moved를 확인한다. `PROBING`은 관찰 단계다. 3회 연속 기준을 충족하면 20초간 `PENDING` 승인을 기다린다.
- 기능을 내릴 때는 먼저 `PROBING` 또는 `PENDING` 요청을 `pj_cancel_live_region_cut(zone, cut_id)`로 취소하고 양쪽 워커의 현재 세대를 확인한다. 이미 확정된 경계는 새 요청으로 되돌린다. 기존 티켓과 드레인을 마친 다음 양쪽 경계 옵션을 함께 해제한다. 복구점과 세대 기록을 직접 덮어쓰거나 스키마를 삭제하지 않는다.

재분할 요청이 `BUSY`와 `LAYOUT_IN_USE`를 함께 반환하면 아직 계획을 만들지 않은 상태다. 잠시 간격을 두고 다시 시도할 수 있다. 응답 유실이나 다른 거부 사유라면 먼저 해당 존의 요청 ID, 상태와 세대를 조회한다.

## 별도 서버 없이 확인

추가 시험은 아래 028·029 절을 참고한다. 기존 로컬 DB 없이도 재배치 후보를 계산할 수 있다.

Node와 PGlite를 사용할 수 있는 개발 PC에서 다음 검사를 실행한다. 두 번째 인수는 사용 중인 DB와 무관한 새 테스트 경로다.

```powershell
$database = Join-Path $env:TEMP ([guid]::NewGuid().ToString())
node Infra/scripts/check-mmo-commands.mjs $pgliteModuleEntry $database
```

`$pgliteModuleEntry`에는 설치된 `@electric-sql/pglite/dist/index.js`의 절대 경로를 넣는다. 검사에는 겹치는 영역 거부, 경계의 포함 방향, 원래 서버의 권한, 정원, 준비 취소와 만료, 재전송, 이전 중 세션 교체, 재접속 위치가 포함된다. SQL과 Nakama JS 계약을 검사하며 UE와 실제 네트워크 이동 검증은 아래 절차로 구분한다.

## 028·029를 함께 사용하는 경우

같은 빌드의 UE 서버·클라이언트와 Nakama 모듈을 사용하고 027 다음에 [028](../../migrations/028_live_region_cut.sql), [029](../../migrations/029_region_boundary.sql)를 순서대로 적용한다. 운영 배포는 수행하지 않았다. 아래 선택 기능을 사용하지 않으면 경계 횡단은 기존 티켓을 사용한다.

- 실행 중 경계 이동은 관리자 전용이다. 026의 정지 상태 재분할과 다른 함수다. `pj_begin_live_region_cut(zone, donor, receiver, axis, cut_cm, donor_generation, receiver_generation)`은 맞닿은 직사각형 두 개와 현재 세대를 요구한다. 예를 들어 격리한 Entry의 세대 0에서 `SELECT pj_begin_live_region_cut('Entry',1,2,'x',-100,0,0)`은 1번 영역의 X 상한을 0에서 −100cm로 당겨 빈 공간을 2번에 넘긴다. 전체 존에서 한 번에 하나만 수행하며 제안은 20초 뒤 만료된다. 임대·복구점·승인 조건이 맞지 않으면 이동하지 않는다. 반환된 요청 ID와 `pj_region_live_cuts.state`, 두 `pj_world_regions.layout_generation`을 함께 확인한다.
- 완료 전에는 `pj_cancel_live_region_cut(zone, cut_id)`로 취소한다. 확정 후에는 이전 임대가 만료할 때까지 기다리고 현재 경계와 세대를 다시 읽는다. 역방향 요청은 제공·수신을 바꾸고 이전 좌표로 새 승인을 받아야 한다. 내역이나 임대 레코드를 직접 되돌리지 않는다. 비호환 워커를 섞거나 실시간 이동 과정에서 입장·복구 제한을 해제하지 않는다.
- 경계 정보 교환과 얕은 체류는 전용 서버 양쪽의 `-ProjectJRegionWorker -ProjectJRegionBoundary`와 Nakama의 `PROJECT_J_REGION_BOUNDARY=1`을 함께 사용한다. 재시작 시 선택 플래그와 환경 변수를 제거하면 기존 이동 경로로 복귀한다. 상태가 누락되거나 오래되면 체류 허가가 사라진다. 표식은 공격 권한을 부여하지 않는다.
- 아래 로컬 시험의 `-VerifyRegionBoundary`를 `-VerifyBoundaryContinuity`로 바꾸면 주기 임대와 경계 교환을 확인한 다음 실행 중 1m 이동, 양방향 얕은 체류 및 깊은 이전을 차례로 검증한다. [실측과 한계](../../../Docs/Performance/Reports/ProjectJ_MMO_P1_2026-12-13.md)에 기록했다.

[부하 재생기](../../../Scripts/Validation/Replay-RegionBoundary.py)는 기존 격자 모드에서 `--live-proposal --max-moves 0`과 `layout_generation`을 포함한 두 영역의 `--layout`을 받는다. 최근 관찰 구간에서 한 번만 발생한 동일 축의 빈 띠 이동에 한해 `live_parameters`를 출력한다. DB에 직접 연결하지 않는다. 실행 전 두 워커의 실제 임대와 위치 검증은 여전히 필요하다.

### 로컬 UE 서버 두 대와 클라이언트 한 대

저장소 루트에서 다른 UE·빌드 프로세스가 없을 때 실행한다. 아래 변수 세 개에 설치한 PostgreSQL의 bin 폴더, Nakama 실행 파일, UnrealEditor-Cmd.exe 경로를 각각 넣는다. 별도 DB를 만들며 기존 운영 DB를 사용하지 않는다. 이 옵션은 Entry 전체의 영역 배치를 소유하므로 다른 UE 검증 옵션과 분리한다.

```powershell
pwsh -NoProfile -File Infra/scripts/test-local-native-backend.ps1 -PostgresBin $pgBin -NakamaExe $nakama -UnrealEditor $editor -VerifyRegionBoundary -PostgresPort 16431 -NakamaPort 17562
```

두 워커가 각각 UDP 17996과 17997에서 임대를 받은 뒤, 서쪽의 실제 입장 트랜잭션을 열어 둔 상태에서 동쪽의 다른 캐릭터를 라우팅한다. 동쪽이 처리된 시점에도 서쪽 대기열 잠금이 유지돼야 한다. 두 트랜잭션을 롤백한 후 클라이언트를 시작한다.

개발용 서버가 이동 상태에 X 좌표를 주입한 후 실제 위치 감시, 권한 회수, 접속, 티켓 소비와 소유권 획득을 거쳐야 한다. 세 번의 소유권 획득, 서버 위치와 세션 1→2→3, 최종 DB 채널 1, 로딩 종료와 프로세스 정상 종료를 모두 요구한다. 실제 지형을 걸어서 넘는 검증은 아래를 따른다.

## 테스트 지도에 적용

1. 동일한 빌드의 클라이언트와 전용 서버를 준비하고 순서대로 전체 SQL 마이그레이션과 Nakama 모듈을 배포한다. 기존 월드의 모든 워커를 드레인한 뒤 중지하고 임대가 만료될 때까지 기다린다. 활성 임대가 있는 지도는 영역 설정 변경을 거부한다.
2. 테스트 DB에서 아래 예시를 실제 지도에 맞춰 수정한다. `zone_id`는 서버가 보내는 `GetMapName()` 값이다. 좌표 단위는 cm다. 두 워커는 같은 원점과 충돌 지형을 사용한다. 시작점과 경계 양쪽의 바닥, 캡슐 높이, 스트리밍 준비 상태를 확인한다. 예시 좌표는 특정 에셋에서 측정한 값이 아니다.

```sql
BEGIN;
INSERT INTO pj_world_regions
    (zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
VALUES
    ('Continent',11,-10000,-5000,    0,5000,-200,0,182,true),
    ('Continent',12,     0,-5000,10000,5000, 200,0,182,false);
COMMIT;
```

3. 온라인 모드의 일반 월드 워커 양쪽에 `-ProjectJRegionWorker`를 추가하거나 각 워커의 GameMode 설정에 `bOnlineRegionWorker=True`를 준다. 던전 워커에는 적용하지 않는다. 각 프로세스의 `OnlineChannelId`, `OnlineAdvertisedEndpoint`, 게임 포트와 영속 Outbox 파일은 따로 지정한다. 예를 들어 같은 PC의 첫 워커에는 아래 인수를 사용하고 다른 워커는 12, 8112, 별도 SQLite 경로로 바꾼다. Nakama 접속 설정과 런타임 키는 [로컬 서버 절차](k3s-local-setup.md)를 따른다.

```text
-ProjectJRegionWorker -port=8111
-ini:Game:[/Script/Project_J.Project_JGameMode]:OnlineChannelId=11
-ini:Game:[/Script/Project_J.Project_JGameMode]:OnlineAdvertisedEndpoint=127.0.0.1:8111
-ProjectJOnlineOutboxPath=Saved/Region11.sqlite
```

4. 최초 접속 후 서쪽에서 동쪽으로 걸어 본다. X가 0이면 동쪽이다. 양쪽 서버의 인원과 `pj_region_sessions`에서 채널·세션 세대·위치를 확인한다. 반대 이동, 도착지 정원 소진, 클라이언트 종료, 도착 서버 중단도 각각 확인한다. 예시의 11번 서버만 시작 영역이다.
5. 원복할 때는 동일하게 드레인·중지 후 임대 만료를 확인하고 해당 지도에 한해 `pj_world_regions` 설정 행을 빼고 양쪽 워커의 영역 옵션을 제거한다. 캐릭터와 기존 복구 기록을 보존한다.

## Linux 서버 자원을 확보한 뒤 연결

[패키징 조건](k3s-local-setup.md)을 충족한 후 [컨테이너 이미지](../Dockerfile.ue-server)와 [워커 두 개 구성](../compose.regions.yaml)을 사용한다. SQL 036까지 순서대로 적용한 별도 스테이징 DB 하나와 해당 DB에 연결된 인증·Nakama 서비스가 필요하다. 위 예시의 11·12 채널과 일치한다. 모든 워커와 클라이언트는 같은 지도와 실시간 프로토콜 27을 사용한다. Mover와 NetworkPrediction 플러그인을 함께 갱신한다. `np.ProjectJ.ReplicationBlobDelta=0`은 전체 본문 전송으로 되돌리며 이전 바이너리와의 호환성은 복구하지 않는다.

클라이언트에서 [온라인 월드 Game 설정](../../../Source/Project_J/Backend/Project_JOnlineWorldSubsystem.h#L194)의 `NakamaClientUrl`에 공개 HTTPS 주소를 넣는다. 서버 전용 `PROJECT_J_GATEWAY_URL`과 별도로 설정한다. [접속과 호스트 분리 검증 순서](../../../Docs/Performance/Planning/ProjectJ_Frame_Network_Server_Research_2026-12-14.md#6-물리-서버가-생기면-무엇을-바꾸는가)에서 실제 티켓 제출과 주소 대조 조건을 확인한다.

1. 스테이징 출력에서 실제 파일명과 실행 권한을 확인한다. 서버 이미지에 접속 키, 개발 DB, 기존 Saved 내용이 들어가지 않게 한다. Shipping의 예시는 다음과 같다.

```sh
docker build --build-arg SERVER_BINARY=Project_JServer-Linux-Shipping -f Infra/deploy/Dockerfile.ue-server -t "$PROJECT_J_SERVER_IMAGE" Saved/StagedBuilds/LinuxServer
```

2. 두 호스트에서 같은 이미지 버전과 `PROJECT_J_REGION_MAP`(Cook한 경로), `PROJECT_J_GATEWAY_URL`(Nakama HTTPS 주소), `PROJECT_J_WEST_HOST`·`PROJECT_J_EAST_HOST`(클라이언트가 도달할 호스트명, 포트 제외)를 설정한다. `PROJECT_J_NAKAMA_HTTP_KEY`와 `PROJECT_J_HANDOVER_SHARED_KEY`는 배포 시스템에서 서버 프로세스에만 주입한다. 환경 변수와 Compose 렌더링 결과에 접근할 수 있는 사용자도 제한한다. 클라이언트에는 공개 Nakama 주소를 설정한다.
3. 두 호스트에서 각각 아래 구성을 검증한다. 첫 번째 호스트는 west, 두 번째는 east만 시작한다. 한 호스트에서 연습할 때는 두 서비스 모두 시작한다. UDP 8111·8112는 해당 호스트로 라우팅하고 9111·9112의 상태와 지표는 로컬에서만 수집한다.

```sh
docker compose -f Infra/deploy/compose.regions.yaml config --quiet
docker compose -f Infra/deploy/compose.regions.yaml up -d --wait west
docker compose -f Infra/deploy/compose.regions.yaml up -d --wait east
curl -fsS http://127.0.0.1:9111/healthz
curl -fsS http://127.0.0.1:9112/healthz
```

4. 채널별 Saved 볼륨은 해당 워커만 사용한다. 동일한 채널을 복제 실행하지 않는다. 이전 시 신규 입장을 막고 드레인과 Outbox 소진을 확인한다. 종료 유예 120초 내에 끝나지 않은 경우 볼륨을 보존하고 미처리 키를 대조한 후 재시작한다. 상태 확인이 실패하면 임대·영역·Nakama 주소·SQLite 쓰기 권한을 확인한다. Linux 이미지 실행과 SIGTERM 복구는 실제 호스트에서 별도 검증해야 한다.

## 권한과 실패 처리

- 입장·갱신·취소는 배치 읽기 잠금, 캐릭터 잠금, 소유 영역의 대기열 잠금 순으로 처리한다. 영역 이동은 목적지 대기열만 잠가 반대 방향 이동이 서로의 출발지를 기다리지 않게 한다. 기존 대기 번호가 없는 신규 대기자만 지도 전체의 4,096명 상한을 함께 검사한다. 영역을 설정하지 않은 지도는 기존 단일 대기열을 쓴다.

- 영역은 X와 Y 각각 하한을 포함하고 상한을 제외한다. 모서리만 닿은 영역, 경계에서 2,000cm를 초과한 이동, 미설정 공간으로는 이전하지 않는다. 일반 월드 인카운터의 활성화는 스폰 지점이 속한 워커가 담당한다.
- 서버가 0.1초 간격으로 관측한 위치를 사용한다. 도보 캐릭터를 마지막 영역 안의 위치로 보정하고, 전투·탑승·던전·동기화 중인 상태 등 이전할 수 없는 경우에는 기존 서버에 남긴다. 움직이는 객체의 연속 물리 상태, 진행 중인 스킬과 버프, AI 추격이나 파티 전원의 동시 이동은 넘기지 않는다. 지도 경계에 보스 전투와 파티 콘텐츠가 걸리지 않게 배치한다.
- 새 티켓은 20초간 유효하다. 예약 중에는 출발 서버가 소유권을 유지한다. 예약 성공 후 출발 서버가 기존 세션과 조종 권한을 회수하고 소유자에게만 티켓을 보낸다. 도착 서버가 티켓을 소비하면 DB의 새 채널과 세션 세대가 확정된다. 예약 취소와 낡은 응답은 요청 ID로 구분한다.
- 이동 도중 연결이 끊기면 같은 캐릭터로 다시 접속한다. 도착지의 DB 확정 전에는 원래 영역, 확정 후에는 새 영역으로 복귀한다. 경계 통과마다 잠시 재접속하는 방식이며, 연속 이동 품질과 다중 호스트 처리량은 실제 서버로 측정해야 한다.

## 영역 위치의 확인과 복구

SQL 024부터 [025](../../migrations/025_party_membership.sql), [026](../../migrations/026_region_repartition.sql), [027](../../migrations/027_party_projection.sql)까지 순서대로 적용하고 같은 버전의 Nakama 모듈, UE 워커와 클라이언트를 사용한다. 전체 SQL을 적용해도 기본값에서 파티 RPC는 `DISABLED`를 반환한다. `test-local-native-backend.ps1 -VerifyPartyApi`는 격리한 Nakama의 `runtime.env`에서만 `PROJECT_J_PARTY_API=1`을 설정한다. 영속 명부를 선택하려면 Nakama의 환경 변수와 UE 워커의 `-ProjectJOnlineParty`를 함께 켠다. 서버 간 파티 채팅에는 `-ProjectJChatRelay`도 사용한다. 로컬 명부와 병행하지 않는다. [영속 명부 전환과 정지 상태 재분할](../../../Docs/Performance/Reports/ProjectJ_MMO_Role_and_Regions_2026-12-13.md)의 검증·복구 조건을 따른다. 024는 기존 길드 회원에게도 서로 다른 가입 식별자를 채운다. 대형 명부에서는 스테이징에서 테이블 재작성 시간과 잠금 대기를 먼저 확인한다. 릴레이를 사용할 때는 워커를 같은 버전으로 전환하고 새로 로그인한다. 이전 워커가 보내는 순번 없는 위치 저장 요청은 새 스키마에서 거절한다. 예약과 취소에는 순번을 요구하지 않는다.

- 워커는 이동한 캐릭터의 위치와 방향을 분산 저장한다. GameMode의 `RegionCheckpointIntervalSeconds` 기본값은 10초이며 1~300초 사이에서 조정한다. 최초 저장 시점은 캐릭터별로 분산한다. 이 간격은 허용 손실 보장이 아니다. 요청 대기, 지연, 재시도, 서버 종료 시점에 따라 실제 손실 구간은 길어질 수 있다.
- DB는 워커 임대와 캐릭터 세션을 확인한 뒤 더 큰 순번만 반영한다. 같은 요청 키·순번·위치의 재전송은 원래 DB 시각을 돌려준다. 새 로그인은 순번을 초기화한다. 요청당 처음 한 번과 최대 세 번의 재시도가 가능하다. 위치는 경제 보상의 영속 Outbox에 넣지 않는다.
- 드레인 시작과 로그아웃 때 최신 위치를 요청한다. 드레인 중에도 기존 워커의 유효한 임대 아래 저장을 허용한다. 마지막 연결 종료 후 정산과 위치 확인이 끝나거나 기존 10초 종료 한도에 이르면 프로세스가 종료 단계에 들어간다. 강제 종료나 통신 장애 후에는 DB가 마지막으로 확정한 지점부터 복구한다.
- `/metrics`에서 `projectj_server_channel_lease_valid`와 `projectj_region_checkpoint_` 접두사의 `pending`, `oldest_pending_seconds`, `last_confirmed_timestamp_seconds`, `confirmed_total`, `failed_attempts_total`, `abandoned_total`을 함께 본다. 마지막 확인 시각은 해당 워커가 응답으로 확인한 최대 DB 시각이고 0은 확인 전이다. 개별 캐릭터의 시각은 `pj_region_sessions.checkpoint_at`에 남는다. 저장 대기 수가 채널 정원 이상이고 가장 오래된 요청이 1초 이상 대기하면 신규 입장 준비를 닫고 기존 작업을 계속한다.
