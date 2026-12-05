# 권위 월드 이벤트 실행

`AProject_JWorldEncounter`는 encounter의 phase·NPC·respawn·해결 알림을 소유한다. `UProject_JWorldEventRegistry`는 같은 월드의 고유 ID와 실행 자원을 관리한다. 새로운 spawn/phase 저장소나 이벤트별 timer를 추가하지 않는다. 현재 구현·검증 진행은 [MMORPG 작업](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)을 따른다.

## 제작·시간 계약

- 배치 인스턴스의 `EncounterId`는 안정적인 고유 ID다. 재사용 BP 템플릿은 비워 둘 수 있지만 실제 인스턴스에서는 필요하다.
- `NPCClass`가 없으면 Disabled를 유지한다. 보스 아레나나 manifest 항목의 존재는 전투 구현 완료가 아니다.
- `ActivationRadius`는 준비 시작의 거리이며 복제 거리·전투 추적/리셋 거리와 다르다. 현재 기본값은1,500m다.
- 일반 조우에서 `bUseSchedule=false`이면 주변 플레이어가 있을 때 상시 활성화한다. `bUseSchedule=true`이면 `StartUtc <= 현재 UTC < EndUtc`에서만 새 준비·spawn을 승인한다. `bDailyBoss=true`인 조우는 별도로 UTC 일간 출현 구간과 해당 회차 예약을 확인한다. 산악룡은 출현 구간 동안 거리 조건 없이 준비를 요청하고 아레나 스트리밍을 시작한다. [산악룡 출현과 회차 예약](MountainDragon_FieldBoss.md#출현과-보상)
- 일정이 닫혔을 때 이미 Active인 보스는 정상 해결할 수 있다. 아직 Preparing이면 spawn 승인 단계에서 다시 기간을 확인한다. 운영 서버의 UTC 동기화가 필요하다.
- 로컬 재생성 대기는 해당 월드의 서버 시간을 사용한다. 온라인 필드 보스는 `BossLootTable`이 연결된 경우 처치 정산 시 보상 명령과 재생성 대기 만료를 서버 SQLite Outbox에 함께 저장한다. 재시작 후 맵 패키지·채널·조우 ID로 남은 시간을 읽어 복구한다. 전투 중 기여도는 메모리에 있고, 처치 시점에 확정한 수령자와 지급 명령이 저장 대상이다. [조우의 복구·정산](../../Source/Project_J/World/Project_JWorldEncounter.cpp) · [온라인 Outbox](../../Source/Project_J/Backend/Project_JOnlineWorldSubsystem.cpp)

## 실행과 자원

Registry는 서버/standalone Game·PIE 월드에서만 실행한다. 클라이언트는 복제된 Phase/SpawnRevision/NextSpawnServerTime을 소비한다.

활성화는 공통 observer snapshot의 정확한3D 존재 판정(`HasAny`)을 사용한다. 첫 match에서 끝내고 전체 후보 배열·정렬은 만들지 않는다. 전체 후보가 필요한 NPC scoring은 기존 안정 ID 순서를 유지한다.

### NPC 전투 대상과 판단 주기

- 서버의 `AProject_JPlayerCharacter`는 실제 `APlayerController`가 빙의하면 기존 NPC 타깃 등록부에 들어간다. 기본 플레이어 팀은 2이며 기본 Encounter 전투 팀은 1이다. 기존 `RegisterTarget`의 명시 팀 설정은 해당 빙의 동안 우선한다. BP에서 일반 플레이어를 따로 등록할 필요는 없다. 스크립트가 관리하는 다른 종류의 타깃에는 기존 등록·해제 API를 사용한다.
- 사망한 플레이어는 권위 생존 검사에서 제외된다. 빙의 해제와 Pawn 종료는 해당 Pawn의 등록만 제거한다. 캡처와 결과 소비가 현재 Controller↔Pawn 페어를 다시 확인하므로, 분리된 이전 Pawn의 결과가 남은 상태에서도 새 Pawn과 별도로 처리된다. 탑승 중에는 등록 대상이 되는 플레이어 캐릭터를 직접 조종하는 동안에만 이 기본 경로가 적용된다. 별도 탑승 액터의 타깃 정책은 기존 명시 등록을 사용한다.
- 판단 주기는 Core가 배치를 수락한 시점부터 계산한다. 제출 전 스냅샷이 무효화되거나 접수가 거절되면 다음 유효한 스케줄 패스에서 기존 방문·시간 예산으로 다시 시도한다.

`ProjectJ.Continuation.NPCPlayerPossessionTarget`은 기존 `BP_NPC_Test`, `BP_Spellblade`, `DA_NPC_PrototypeCleaveActivation`으로 전투를 시작하고 플레이어의 자동 등록을 확인한다. 작업자가 이전 Pawn의 입력을 받은 후 빙의를 교체한다. 이전 결과 폐기, 새 Pawn 획득, 이전 Pawn 종료와 등록 격리, 빙의 해제와 현재 Pawn 종료 시 해제를 검사한다. `NPCRetryUnsubmittedBatch`와 `NPCRetryRejectedBatch`는 각각 제출 전 스냅샷 무효화와 캡처 도중 Core 대기열이 포화되는 경우를 검증한다. 대기열 포화 시험은 실제 슬롯 하나를 확보한 뒤 다음 스케줄 패스의 접수를 확인한다.

2026-11-18 집중 실행에서 세 테스트 모두 경고 없이 통과했다. 실행 결과는 `Saved/Validation/Continuation_20261014/NPCFoundationTable_20261118_Native2/index.json`에 있다.

| 경계 | 현재 제한과 포화 정책 |
| --- | --- |
| 등록 | 월드당2048 ID, 중복 owner 충돌/retirement/overflow 거절 |
| 순회 | tick당128개 방문·8개 update, round-robin. event별 정상 갱신1초, 초기 phase 분산 |
| GT 시간 | soft budget1ms. 한 actor의 spawn/BeginPlay나 observer snapshot은 원자적 작업이므로 초과 가능; 실제 시간을 계측 |
| 플레이어 검색 | 0.5초마다 필요할 때 공통 snapshot, 최대4096 controller 방문.1km 공간 cell과 정확한3D 거리, 불완전 coverage면 activation 보류·overflow 계측 |
| 클래스 준비 | 최대8개 native 예약. 같은 encounter의 중복 예약 거절, 초과 시 Dormant에서 다음 update로 보류 |
| 준비 완료 적용 | async callback은 ready만 표시. 오래된 예약부터 tick당2개 spawn 시도, ground collision 확인 뒤 deferred spawn |
| timeout | 준비30초가 지나면 consumer를 실패 cooldown으로 보냄. 실제 load는 끝날 때까지 예약을 유지 |
| 취소 | owner 퇴장/교체는 weak consumer와 token을 퇴역. 진행 중인 package 작업의 예약은 조기 재사용하지 않음 |
| 종료 | world teardown/EndPlay에서 승인 중지, weak owner·등록·load handle·NPC 정리. 늦은 callback은 새 이벤트에 적용되지 않음 |

`FinishSpawning`은 외부 BeginPlay/Blueprint/GC 호출 경계다. 반환 후 owner의 종료·현재 preparation token·phase를 확인하고, 퇴역 중 만들어진 NPC가 남지 않도록 한다. `OnResolved(EncounterId, SpawnRevision)`는 해결 알림이다. 온라인 필드 보스에서는 로컬 Outbox 저장이 확정된 뒤 알림을 보낸다. 백엔드 우편 지급과 퀘스트 진척은 Outbox 명령별로 확정된다.

## 메인월드 일반 사냥

현재 `L_MainWorld`에서 시작 마을 남서쪽 초원에 스틱맨 3마리와 바위 골렘 3마리의 스폰 지점이 있다. 월드 아웃라이너에서 `Hunt_Stickman_01`, `Hunt_StoneGolem_01`을 검색하면 첫 지점을 찾을 수 있다. 각 지점의 반경 55m 안에 플레이어가 들어오면 서버가 한 마리를 준비한다. 처치 후 스틱맨은 지점별로 18·20·22초, 골렘은 26·28·30초 뒤에 주변 플레이어가 있을 때 다시 나타난다.

몬스터의 BP·ABP·공격·경직·사망 몽타주·사운드와 종별 전투 설정은 `/Game/NPCs/Hunting`에 있다. 스틱맨의 기본 체력과 처치 경험치는 45와 25, 골렘은 85와 45다. 완전무장·경장·투구형 골렘이 같은 전투와 보상 코드를 공유한다. 메인월드를 교체할 때 레벨 디자이너는 새 지형에 도달 가능한 내비게이션과 `Project_JWorldEncounter`를 배치하고 각 지점에 고유 ID, NPC 클래스와 전투 설정을 지정할 수 있다. 런타임은 초원 제작 JSON의 좌표를 읽지 않는다.

스폰과 AI 판단은 기존 월드 이벤트 및 NPC 판단 예산을 사용한다. 전투 중 체력·공격 판정은 서버 GAS, 경험치는 플레이어 성장 컴포넌트 및 온라인 영속 경로가 소유한다. 프로젝트의 주민용 Mass 인스턴싱은 전투 AI나 활성 몽타주가 있는 액터를 제외한다. 사냥 지점의 유지 거리는 생성 거리의 1.4배인 77m다. 관측 결과가 확정됐고 주변에 플레이어가 없으면 몬스터를 회수한다. 보이는 골렘의 방어구는 본체의 포즈를 공유한다.

| 종 | 근거리 탐지 반경 / 판단 주기 | 추격 한계 | 기본 타격 피해 / 최소 공격 간격 | 경직 최소 피해 / 재경직 간격 |
| --- | --- | --- | --- | --- |
| 스틱맨 | 14m / 0.20초 | 34m | 3 / 1.70초 | 1 / 1.3초 |
| 바위 골렘 | 10.5m / 0.32초 | 28m | 7 / 2.35초 | 10 / 2.8초 |

시야에 들어온 대상만 새로 추적한다. 공격 판정은 실행 시점에도 거리와 시야를 검사한다. 대상을 놓친 후 4초가 지나거나 추격 한계를 넘으면 복귀하면서 전투 기여를 정리한다. 복귀가 끝나면 체력을 회복한다. 처치 경험치는 해당 전투에서 서버 GAS의 확정 체력 감소가 기록된 플레이어에게 캐릭터 ID별로 지급한다. 주변에서 전투를 지켜본 플레이어는 지급 대상에 들어가지 않는다. [사냥 NPC의 피해와 기여 기록](../../Source/Project_J/World/Project_JHuntMonster.cpp)

### 온라인 처치 정산

로컬 플레이에서는 캐릭터의 성장 컴포넌트가 경험치를 지급하고 설정된 처치 목표가 있으면 퀘스트에 기록한다. 온라인 서버는 처치 시점의 경험치·레벨 규칙·목표 변경과 세션 정보를 `World/Hunt` Outbox 명령으로 보낸다. 최초 SQLite 쓰기가 실패하면 Outbox가 같은 키와 내용을 보관해 다시 저장한다. 해당 사냥 지점은 SQLite 커밋을 확인하면 재생성 절차를 재개하며, 백엔드 응답은 별도로 처리한다. 캐릭터별 안정 키로 Nakama RPC `j_world_hunt`를 다시 보낼 수 있고, SQL `pj_online_hunt`가 캐릭터 행을 잠근 뒤 경험치와 목표 변경을 같은 트랜잭션에서 반영한다. 같은 요청의 재전송에는 저장된 영수증을 사용한다. 월드가 접수 전에 종료되면 오류 로그를 남긴다. 정상 서버 종료에서는 접수한 작업의 저장을 마저 시도하며, 비정상 종료 후 복구는 SQLite 커밋부터 보장한다. [서버 Outbox](../../Source/Project_J/Backend/Project_JOnlineWorldSubsystem.cpp) · [스키마 016](../../Infra/migrations/016_hunt_rewards.sql) · [SQL 회귀](../../Infra/scripts/check-mmo-commands.mjs)

에디터 사냥 회귀는 `Scripts/Validation/Verify-HuntMonstersPIE.py`를 사용한다. `PROJECT_J_HUNT_REPORT`에는 새 JSON 경로, `PROJECT_J_HUNT_SPECIES`에는 `Stickman` 또는 `StoneGolem`을 지정한다. `PROJECT_J_HUNT_WITNESS=1`은 별도 관찰 클라이언트를 열고, `PROJECT_J_HUNT_REMOTE_HUNTER=1`은 접속한 클라이언트가 직접 사냥한다. 호스트의 골렘 회귀는 레벨 경계까지 10 XP를 남긴 테스트 플레이어로 시작하며 초기값을 결과에 기록한다.

2026-12-01 메인월드 2인 PIE에서 접속 클라이언트가 스틱맨을 직접 처치해 25 XP를 받았다. 별도 골렘 전투에서는 1레벨 90 XP가 2레벨 35 XP가 됐고 관찰자는 0 XP를 유지했다. 양쪽 세션에서 원격 클라이언트의 공격·피격·사망 몽타주와 최대 체력 재스폰을 확인했다. 골렘 복귀 검사에서는 같은 액터가 시작점에서 3.01m까지 추격한 뒤 1.21m 이내로 돌아왔다. 이 측정은 한 PC의 두 PIE 월드에서 수행했다.

2026-12-03에는 저장된 스폰 지점에서 스틱맨과 바위 골렘을 각각 일반 공격으로 처치하는 장면을 녹화했다. 시작 레벨의 경험치가 0→25→70으로 올랐다. 스킬 시연을 위해 PIE에 배치한 추가 잡몹도 같은 BP와 GAS 피해 경로를 사용했다. [입력·판정·검증 범위](../Combat/Reports/Hunting_Combat_Baseline_2026-12-03.md)

### 몰이 사냥 회귀

`Scripts/Validation/Verify-HuntPackPIE.py`는 저장된 메인월드를 사용한다. `PROJECT_J_HUNT_PACK_REPORT`에 새 JSON 경로를 지정한다.

- 기본 실행은 6개 지점을 활성화하고 서버 GAS 피해로 같은 프레임에 6마리를 처치한다. 지점별 새 개체·체력·경험치를 검사한 뒤, 스틱맨 3마리를 모아 각각 체력 5로 준비하고 실제 Ground Pulse 한 번으로 동시 처치한다. 사냥터를 비우고 다시 진입해 살아 있는 개체 수와 스폰 회차도 검사한다.
- `PROJECT_J_HUNT_PACK_COOP=1`은 2인 PIE에서 체력 45인 스틱맨 3마리와 싸운다. 첫 전투는 플레이어의 이동·공격·퀵슬롯 입력을 사용한다. 재실행에서 사냥한 플레이어는 75 XP, 보는 플레이어는 0 XP였다. 두 번째 전투에서는 두 플레이어의 서버 GAS 피해 순서를 지정해 공동 기여와 중복 막타를 확인했고 접속 클라이언트도 25 XP를 받았다. 로컬 결과 파일은 `Saved/Validation/Hunting/FixCoopRetry-20261201_201039.json`이다.
- `PROJECT_J_HUNT_STAGGER_PROBE=1`은 골렘에 약한 피해 3과 강한 피해 10을 같은 프레임에 적용한다. 서버는 매 타격의 피해량과 경직 면역을 판정하고 소리·이펙트에는 0.18초 재생 간격을 적용한다. 2026-12-01 수정 후 약한 타격에는 경직이 없었고 바로 뒤의 강한 타격에는 피격 몽타주가 재생됐다. 면역 중 추가 타격은 체력만 줄였고 재생 위치를 유지했다. 면역이 끝난 뒤의 강한 타격은 다시 경직을 발생시켰다.
- `PROJECT_J_HUNT_LONG_LEASH=1`은 스틱맨을 멀리 유인한 뒤 같은 개체가 원래 지점까지 복귀하는지 검사한다. 기존에는 12초를 걸은 개체가 16.15m를 남기고 사라졌다. 수정 후에는 실제 이동을 기준으로 정체 시간을 재며 도착·경로 실패는 기존 내비게이션 콜백이 처리한다. 메인월드에서 35.44m 떨어진 곳부터 22.50초 동안 복귀해 같은 개체가 전투 대기 상태를 회복했다.
- `PROJECT_J_HUNT_BURST=1`은 전용 테스트 에디터의 메모리에만 스틱맨·골렘 지점을 각각 12개 추가하고 재생성 대기를 3초로 설정한다. 24마리씩 두 차례 같은 프레임에 처치해 회차당 840 XP, 합계 1,680 XP(6레벨 180 XP)를 확인했다. 세 번째 회차에도 24개 지점 모두 새 개체가 살아 있었다. 저장된 메인월드에는 양 종 합계 6개 지점이 있다.
- `PROJECT_J_HUNT_PLAYER_DEATH=1`은 스틱맨 한 마리에 먼저 피해를 주고 세 마리에게 플레이어가 쓰러질 때까지 기다린다. 처치 보상은 0 XP였고 8.78초 뒤 같은 세 개체가 모두 타깃을 잃고 체력 45로 회복했다.

## 관측·검증

`ProjectJ.WorldEvents.Stats`는 update/방문/적용 수·누적 spawn 시도, 준비 슬롯과 peak, observer 수/overflow, defer·timeout, GT ms·최대 update 지연을 출력한다. trace scope는 `ProjectJ_WorldEvents`, `ProjectJ_WorldEventObservers`다.

`ProjectJ.Foundation.WorldEvents.BoundedExecution`은 실제 Encounter burst가 Registry를 통해 실행되는지, update/spawn/예약 상한, observer snapshot 재사용, 중복 예약, UTC 경계, world retirement를 확인한다. `PreparationLifecycle`은 실제 async callback과 ground collision을 거쳐 NPC를 spawn하고 consumer 취소·NPC 정리를 확인한다. 실제 맵·보스 AI·다수 원격·운영 재시작/일정 변경 검증과 구분한다.

2026-10-26 최종 native 실행에서 `PreparationLifecycle`은 NPC4개·spawn 적용4회를 확인했고 준비 slot peak는1이었다.32개 burst의 상한 검증은 별도 `BoundedExecution` 결과다. 이 실행의 peak1을8개 동시 실제 로딩의 부하 증거로 사용하지 않는다. 자세한 결과는 위 작업 문서의 검증 절을 따른다.

이 scheduler는 한 권위 월드의 실행 기반이다. 현재 재시작 복구는 위 조건의 온라인 필드 보스 정산과 재생성 만료에 적용된다. 서버 여러 대가 한 전역 보상을 공유하는 구성에는 별도의 일정·소유권·분산 완료 계약이 필요하다.
