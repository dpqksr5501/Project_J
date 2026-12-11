# BP01: 백엔드 · 영속성 · Dedicated Server 스트리핑 · 던전/필드 보스 · 경제/소셜

> 연계 모듈: `Project_JMMO`([Repository.h](../../../Source/Project_JMMO/Public/MMO/Repository.h), [ServicePort.h](../../../Source/Project_JMMO/Public/MMO/ServicePort.h)), `Project_J`([Project_JGatewaySubsystem.h](../../../Source/Project_J/Backend/Project_JGatewaySubsystem.h), [Project_JHandoverManager.h](../../../Source/Project_J/Backend/Project_JHandoverManager.h), [Project_JWorldEncounter.h](../../../Source/Project_J/World/Project_JWorldEncounter.h), [Project_JWorldPortal.h](../../../Source/Project_J/World/Project_JWorldPortal.h), [Project_JSocialSubsystem.h](../../../Source/Project_J/Social/Project_JSocialSubsystem.h)).

## 현재 사냥과 필드 보스 영속 경로

일반 사냥의 온라인 경험치와 처치 퀘스트는 `World/Hunt` Outbox에서 Nakama `j_world_hunt`로 이어진다. 운영 DB의 스키마 적용에는 016 마이그레이션을 포함한다. SQL 회귀는 XP 이월·상한, 같은 명령 재실행, 다른 본문의 동일 키 거절, 퀘스트 입력 오류, 혼합 6마리 보상의 두 수령자 및 로컬 DB 재개방 후 역순 재전송을 대상으로 한다. [사냥 정산](../../World/World_Event_Runtime.md#온라인-처치-정산) · [016 마이그레이션](../../../Infra/migrations/016_hunt_rewards.sql) · [SQL 회귀](../../../Infra/scripts/check-mmo-commands.mjs)

B01 산악룡의 출현 예약은 같은 월드와 채널이 공유하는 `Saved/WorldEvents` 영속 볼륨을 사용한다. 처치 후 보상은 기존 우편·Outbox 계약에서 정산한다. 채널 여러 대가 전역 보스를 공유하는 운영 구성은 별도 목표로 둔다. [산악룡의 출현 및 보상](../../World/MountainDragon_FieldBoss.md#출현과-보상)

## 검은맥 광산의 보스 전투

독립 맵 `L_BlackveinMine`의 진행 액터는 작업장 완료, 보스 시작, 전멸과 재도전을 관리한다. `WorldEncounter`는 개체의 출현과 처치를 확정하고, 미노타우르스의 일반 공격은 기존 NPC 어빌리티와 애니메이션 노티파이를 사용한다. 선로와 방 구조에 의존하는 패턴은 맵에 기록된 순서·예고 시간·몽타주·Gameplay Effect를 사용한다. 서버는 경고 구역과 시각을 복제하고, 돌진에는 취소 가능한 Mover 이동을 발행한다. 돌진 피해는 서버가 실제 지나간 구간에서 대상마다 한 번 계산한다. [던전 진행과 보스 패턴](../../../Source/Project_J/World/Project_JBlackveinMine.cpp)

충격파와 내려찍기는 위험 구역이 만료된 후에도 공격 몽타주의 후속 동작을 재생한다. 보스의 일반 행동은 그 동작과 패턴의 회복 시간을 기준으로 재개된다. 전멸 후 체크포인트는 24개 위치를 사용하고, 보스 체력은 시도 시작 때 최대 18인까지 보정한다. 서비스 입장 인원은 던전 정의의 정원과 채널 수용량을 따른다. 환경과 보스 연결을 다시 제작할 때는 [Old Mine 배치 스크립트](../../../Scripts/Authoring/Dress-BlackveinMine.py)와 [미노타우르스 연결 스크립트](../../../Scripts/Authoring/Bind-BlackveinMinotaur.py)를 사용한다.

제작 프로젝트에는 Fab의 Old Mine을 `Content/Scene_OldMine`에, Minotaur를 `Content/minotaur1`에 설치한다. 이 경로는 저장된 맵과 몽타주가 참조한다. 편집 가능한 원본과 연결된 제작 맵을 공유할 때는 해당 에셋의 협업 조건을 따른다. [Old Mine](https://www.fab.com/listings/dc4dc139-f3a3-4375-875f-d1831506953e) · [Minotaur](https://www.fab.com/listings/c3477017-eb74-49f9-953c-552d7639384c) · [Fab 라이선스](https://www.fab.com/eula)

미노타우르스는 발차기 동작으로 광차를 내보낸다. 평상시에는 한 선로에 광차 두 대가 달리고, 체력 절반 이하부터는 양쪽 바깥 선로에 반대 방향으로 달리는 패턴을 사용한다. 서버가 예고된 선로 안에서 광차가 지나간 구간을 판정하고, 클라이언트는 같은 서버 시각으로 광차 위치를 표시한다. 보스방 전투 중 상단 체력바는 미노타우르스의 복제된 체력을 표시한다.

### 검은맥 광산 입장과 복귀

던전 카탈로그는 `/Game/DataAssetSets/Dungeons`의 `UProject_JDungeonDefinition`으로 구성한다. 맵은 소프트 참조로 등록하고, 서버와 HUD가 월드 포털의 스트리밍 상태와 관계없이 정의를 조회한다. HUD의 `던전` 버튼은 목록을 열고, H08 갱구 상호작용은 같은 창에서 광산 상세를 연다. 현장 입장 확인은 서버가 포털 ID와 플레이어의 거리·접근 가능 상태를 검사한다. 각 정의에서 HUD 입장을 허용할 수 있다. 새 던전의 진행 액터는 맵 내부 상태를 소유하고, 공용 코드가 입장·이동·복귀를 관리한다. [입구와 카탈로그 제작](../../../Scripts/Authoring/Bind-BlackveinEntrance.py)

온라인 광산 워커는 `/Game/Maps/BlackveinMine/L_BlackveinMine`을 열고 `Project_JGameMode`의 `OnlineDungeonId=BlackveinMine`과 고유한 서비스 주소를 등록한다. 현재 파티의 장이 입장을 요청하며, 현재 채널에 접속한 파티원 각각의 위치와 세션을 저장한다. 미노타우르스 처치 시 기존 던전 완료 트랜잭션이 실행별·참가 캐릭터별 보상을 확정한다. 완료 기록이 처리되는 동안 복귀 요청은 대기 안내를 받는다. 기존 복귀는 원래 채널과 같은 구역의 대체 채널을 순서대로 시도한다. 스탠드얼론은 같은 정의로 맵을 이동하고 해당 게임 세션 동안 출발 지점을 보관한다.

## 온라인 전직 배포와 복구

스키마 017은 `pj_characters.advancement_history`를 추가하고 기존 캐릭터의 이력을 빈 배열로 초기화한다. `j_world_advancement`는 전용 서버의 취득 요청을 받아 현재 epoch와 프로필 revision에서만 이력을 추가한다. 로그인과 채널·던전 이동이 읽는 스냅샷도 같은 이력을 반환한다. 전직의 게임플레이 자격과 가산·교체 해석은 UE 전용 서버의 전직 정의가 담당한다. [스키마 017](../../../Infra/migrations/017_online_advancements.sql) · [전직 저장 계약](../Extensions/Extension_Foundation_2026-09-19.md#온라인-전직)

1. 대상 DB에 017을 적용한 뒤 Nakama의 서버 전용 RPC 모듈을 갱신한다. 기존 Compose 볼륨의 적용 스크립트는 모든 SQL을 번호순으로 다시 실행한다. 구버전 SQL이 공통 스냅샷 함수를 재정의하므로 전체 적용이 끝난 뒤 접속을 받는다. [스키마 적용 스크립트](../../../Infra/scripts/apply-project-schema.ps1)
2. 로그인 목적지가 되는 채널과 던전 서버를 같은 코드 및 전직 레지스트리로 맞춘 뒤 전직 지급을 연다. 전직 취득을 시작한 뒤 이전 서버가 섞이면 해당 서버에서 동일 이력에 따른 GAS 부여를 보장할 수 없다. 실시간 프로토콜 19는 클라이언트 복제 호환성을 검사한다. 백엔드 스키마와 서버 콘텐츠 호환성은 배포에서 확인한다.
3. 전직 응답이 유실되거나 목적지 투영이 실패하면 새 세션이 읽는 `profile_revision` 및 전직 ID 순서로 확정 여부를 확인한다. 롤백이 필요하면 이미 커밋된 이력과 영수증을 보존하고, 해당 이력을 같은 정책으로 해석하는 서버·정의 버전을 사용한다.

격리된 PostgreSQL·Nakama에서 스키마 업그레이드, 재시작, 동시 요청, 세션·채널 교체를 확인했다. 두 UE 전용 서버의 던전 왕복에서는 가산 2건과 교체 1건이 실제 DB에 기록되었고 복귀 시 교체 전직만 활성화됐다. 백엔드 통합 로그 `Saved/Validation/OnlineAdvancement_20261206/NativeBackend-final.log` · UE 던전 투영 로그 `Saved/Validation/OnlineAdvancement_20261206/DungeonProjection.log`

---

## 1. 핵심 설계 목표와 스택 확정

1. **초기 비용 0원 · 오픈소스 · 낮은 운영 난이도**:
   - 실시간 게임 시뮬레이션: **UE 5.8 Dedicated Server** (`Project_JServer` 타깃 신설)
   - 제어면(Control Plane) & 비실시간 MMO 서비스: **`Nakama` (Apache-2.0)** + **`PostgreSQL 16+`** + **`Redis / Valkey 8`**
   - 로컬 개발: 저장소 루트 `Infra/docker-compose.yml` 단일 명령으로 Nakama + PostgreSQL + Valkey 기동.
   - 운영 배포: 동일 Docker 이미지를 저비용 클라우드(Hetzner/Oracle/AWS EC2/GKE+Agones 등)로 이관 가능(벤더 종속성 0).
2. **역할의 명확한 분리 (UE 서버 부하 보호)**:
   - **UE Dedicated Server가 소유**: 30Hz 물리·Mover·GAS 전투·SSR·Iris 복제·AI(StateTree)·월드 이벤트/필드 보스·던전 인스턴스 전투.
   - **Nakama + PostgreSQL + Valkey가 소유**: 계정 인증/토큰, 캐릭터 슬롯/영속 저장, **친구/차단/길드/길드창고/채팅/온라인 Presence**, **거래소/우편/복식부기 재화 원장**, **채널 레지스트리 및 던전 인스턴스 매칭·할당**.
   - 장점: 채팅/친구/길드/거래소 트래픽이 UE 30Hz 게임 스레드와 네트워크 대역폭을 전혀 잠식하지 않는다.

---

## 2. Dedicated Server 독립 타깃 및 에셋 스트리핑 (`A08`)

저장소에는 게임·에디터와 함께 `Project_JServer.Target.cs`가 있다. 아래의 세부 스트리핑 규칙과 서버 메모리 목표는 별도 목표로 관리하고, 적용 여부는 실제 대상에서 Cook과 실행을 확인한다. [서버 타깃](../../../Source/Project_JServer.Target.cs)

### 2.1 `Source/Project_JServer.Target.cs` 구성
- `Type = TargetType.Server;`
- `bUsesSteam = false;`, `bUseLoggingInShipping = true;`
- **제외 모듈**: `Project_JCharacterEditor`, Slate UI 렌더링 전용 의존성, 클라이언트 코스메틱 전용 플러그인.
- **포함 모듈**: `Project_JCore`, `Project_JMMO`, `Project_JGAS`, `Project_JMount`, `Project_JCharacter`, `Project_JAnimationNodes`, `Project_J`.

### 2.2 서버 런타임 스트리핑 전략 (목표 RSS ≤ 2.5GB / 200 CCU)
| 대상 | 서버 필요 여부 | 스트리핑·최적화 방식 |
|---|---|---|
| 텍스처 / 머티리얼 / 라이트맵 / RVT / Niagara FX / 오디오 | **불필요** | Server Cook 시 `DefaultServerEngine.ini` + AssetManager `CookRule = NeverCook`(ClientOnly 라벨), `UProject_JVisualAssetSubsystem`에서 `IsRunningDedicatedServer()` 시 로드 요청 즉시 No-Op 반환(단 `-NullRHI` 에디터 자동화 테스트는 예외 유지). |
| 플레이어 Chooser / PoseSearch DB | **불필요** | 서버는 `UProject_JMoverComponent` 물리 캡슐 + 몽타주 타임라인(히트 노티파이/루트모션)만 실행. `UProject_JPlayerAnimInstance`는 `IsRunningDedicatedServer()` 시 `VisibilityBasedAnimTickOption = OnlyTickMontagesWhenNotRendered` + PoseSearch 쿼리 스킵. |
| 스켈레탈 메시 | **최소(본/소켓만)** | 공격 궤적은 이미 오프라인 베이킹(`AttackDefinition` 64키)을 사용하므로 대부분의 전투는 스켈레탈 본 평가가 불필요. 필수 본/소켓이 필요한 경우에만 `OnlyTickMontagesWhenNotRendered` 유지, LOD 0 버텍스/스킨 버퍼는 서버 Cook에서 스트리핑(`bStripSkeletalMeshRenderData`). |
| World Partition 셀 | **물리/스폰/내비만** | 서버는 HLOD/Impostor/Foliage 시각 인스턴스를 로드하지 않고 `Grid_Main`/`Grid_Macro` 충돌·네비메시·`AProject_JWorldEncounter`·`AProject_JWorldPortal`만 활성화. |
| Iris Replication | **필수** | `Config/DefaultServerEngine.ini`에서 `NetServerMaxTickRate=30`, `MaxInternetClientRate=100000`, Iris Dynamic Prioritizer 및 Spatial Grid 활성화. |

---

## 3. 영속성 아키텍처: SQLite 64KiB → 정규화 PostgreSQL + 멱등 원장

### 3.1 기존 `Project_JMMO` 계약 100% 재사용
현재 `Project_JMMO`의 [Repository.h](../../../Source/Project_JMMO/Public/MMO/Repository.h)와 [ServicePort.h](../../../Source/Project_JMMO/Public/MMO/ServicePort.h)는 이미 **낙관적 잠금(`ExpectedRevision`), 멱등키(`IdempotencyKey`), 도메인 이벤트(`FDomainEvent`), `UnknownOutcome` 처리 계약**을 완벽히 정의하고 있다.
- **Standalone / 단위 테스트**: 기존 `FProject_JSQLiteRepository` (`Profiles.sqlite`) 유지.
- **Dedicated Server 운영/로컬 Docker**: `UProject_JGatewaySubsystem` → `FProject_JNakamaServicePort : ProjectJ::MMO::IServicePort` 어댑터 구현.
  - 게임 스레드를 절대 블로킹하지 않으며, 모든 요청은 Nakama 내부 RPC(`/v2/rpc/j_*`)를 통해 PostgreSQL 단일 ACID 트랜잭션으로 커밋된다.
  - 타임아웃 시 `EServiceStatus::UnknownOutcome` 반환 → 동일 `IdempotencyKey`로 안전 재시도(이중 지급/이중 차감 불가능).

### 3.2 정규화 PostgreSQL 스키마 (핵심 테이블)

```mermaid
erDiagram
    ACCOUNTS ||--o{ CHARACTERS : owns
    CHARACTERS ||--o{ INVENTORY_ITEMS : holds
    CHARACTERS ||--o{ EQUIPMENT_SLOTS : equips
    CHARACTERS ||--o{ CURRENCY_BALANCES : owns
    CHARACTERS ||--o{ QUEST_STATES : tracks
    CHARACTERS ||--o{ QUEST_HISTORY_PAGES : archives
    CHARACTERS ||--o{ MAIL_MESSAGES : receives
    CHARACTERS ||--o{ AUCTION_LISTINGS : lists
    GUILDS ||--o{ GUILD_MEMBERS : contains
    GUILDS ||--o{ GUILD_BANK_ITEMS : stores
    LEDGER_TRANSACTIONS ||--o{ LEDGER_ENTRIES : records
    IDEMPOTENCY_RECEIPTS }o--|| LEDGER_TRANSACTIONS : guarantees

    CHARACTERS {
        uuid character_id PK
        uuid account_id FK
        varchar name UK
        varchar class_id
        int level
        bigint xp
        varchar last_zone_id
        double pos_x
        double pos_y
        double pos_z
        float yaw
        bigint revision
        bigint session_epoch
        timestamptz updated_at
    }
    INVENTORY_ITEMS {
        uuid item_instance_id PK
        uuid owner_character_id FK
        varchar owner_scope
        varchar definition_id
        int quantity
        int slot_index
        int enhance_level
        jsonb rolls_json
        bigint revision
    }
    LEDGER_ENTRIES {
        bigserial entry_id PK
        uuid tx_id FK
        uuid account_or_char_id
        varchar currency_code
        bigint delta_amount
        bigint balance_after
        timestamptz created_at
    }
    IDEMPOTENCY_RECEIPTS {
        uuid idempotency_key PK
        varchar operation
        int status_code
        jsonb response_payload
        timestamptz expires_at
    }
```

### 3.3 스플릿 브레인(Split-Brain) 및 데이터 유실 방지 규칙
1. **Session Epoch (Fencing Token)**:
   - 캐릭터 로그인/존 이동 시 PostgreSQL이 `pj_characters.session_epoch`를 원자적으로 `+1` 증가시키고, 해당 서버 인스턴스에 Lease를 발급한다.
   - 구(舊) 서버가 네트워크 지연 후 늦은 저장 요청을 보내면 `WHERE character_id = $1 AND session_epoch = $2` 조건에서 0행 갱신 → 즉시 거부(`Conflict`), 데이터 덮어쓰기 원천 차단.
2. **이원 저장 전략 (Write-Behind + Immediate Commit)**:
   - **주기적 체크포인트(Write-Behind, 60초 간격 + 로그아웃/존 이동)**: 위치, 현재 HP/MP, 일반 XP, 퀘스트 진행 카운트.
   - **즉시 ACID 커밋(Immediate Commit)**: 거래소 체결, 개인 거래, 우편 첨부 수령, 장비 강화/파괴, 희귀 이상 드롭, 던전 클리어 보상, 길드 창고 입출금.
   - 현재 구현에서는 온라인 일반 사냥 XP와 목표 변경이 `World/Hunt` 정산에서 확정되고, 전직은 즉시 커밋되는 스냅샷 수정에 속한다. [사냥 정산](../../World/World_Event_Runtime.md#온라인-처치-정산) · [온라인 전직 배포](#온라인-전직-배포와-복구)
3. **아이템 복제(Dupe) 원천 차단**:
   - 모든 비스택/고유 아이템은 글로벌 유니크 `item_instance_id (UUID PK)`를 가지며 `owner_scope` (`CHAR_INV`, `CHAR_EQUIP`, `AUCTION_ESCROW`, `MAIL_ESCROW`, `GUILD_BANK`, `DESTROYED`)가 정확히 하나뿐이다. 소유권 이전은 복사+삭제가 아닌 **단일 트랜잭션 내 `UPDATE owner_character_id, owner_scope`**로만 수행된다.
4. **Transactional Outbox**:
   - 우편 발송 알림, 거래소 판매 완료 알림, 길드 이벤트는 같은 DB 트랜잭션의 `outbox_events` 테이블에 기록 후 Nakama 워커가 실시간 Push(유실 0).

---

## 4. 오픈월드 분산: 채널 오픈월드(UTC 거대 필드 보스) + 온디맨드 던전 인스턴스

사용자 합의에 따라 **채널 기반 오픈월드 존 서버**와 **온디맨드 던전 인스턴스 서버(월드 입구 포탈 OR 메뉴 UI 클릭)**를 단일 티켓·복귀 아키텍처로 통합한다.

### 4.1 채널 오픈월드 & UTC 거대 필드 보스
- **채널 운영**:
  - 8×8km 오픈월드 1개 채널 = UE 5.8 Dedicated Server 1프로세스 (목표 150~300 CCU/채널).
  - 각 채널 서버는 5초마다 Valkey(Redis)에 `channel:{zone_id}:{channel_id}` 하트비트(`ccu`, `tick_ms`, `boss_phase`, `host:port`, `draining`)를 갱신.
  - 플레이어가 채널 이동 요청 시(전투 중/쿨다운 60초 불가) Valkey에서 여유 채널 조회 → 프로필 Flush → 새 채널 Join Ticket 발급 → `ClientTravel`.
- **거대 필드 보스 (`AProject_JWorldEncounter` 확장)**:
  - 기존 [AProject_JWorldEncounter](../../../Source/Project_J/World/Project_JWorldEncounter.h)의 `bUseSchedule`, `StartUtc`, `EndUtc`, `EProject_JEncounterPhase`를 그대로 확장한다.
  - **글로벌 스케줄 연동**: Nakama/Valkey가 UTC 스케줄(예: 매일 12:00 / 20:00 / 23:00 UTC) 및 10분·3분·1분 전 예고 브로드캐스트를 전 채널에 전파.
  - **대규모 참여자(50~150명) 부하 방어**:
    - 보스 액터는 `bAlwaysRelevant = false` 대신 **보스 전용 확장 Iris Relevancy 반경(200m)** + 최고 우선순위(`3.0x`) 부여.
    - 보스 주변 100m 내 플레이어가 40명 초과 시 **동적 타인 복제/이펙트 스로틀링** 자동 발동(파티원 우선, 비파티 타인은 10Hz 저주파 + 비핵심 스킬 VFX 컬링, 보스 텔레그래프 경고는 100% 유지).
  - **기여도 기반 개인 보상**:
    - 보스 처치 시 피해·힐·어그로 기여도가 최소 임계치(예: 총 HP의 0.1% 또는 15초 이상 유효 참여)를 넘긴 모든 생존/근접 참여자에게 **개인 루팅 테이블**을 서버가 롤링 → 인벤토리 공간 부족 시 PostgreSQL **우편(`MAIL_ESCROW`) 자동 발송**(보상 유실 0).

### 4.2 온디맨드 던전 인스턴스 (월드 입구 진입 + 메뉴 UI 클릭 통합 흐름)

두 진입 경로(**월드 내 던전 입구 `AProject_JWorldPortal` 상호작용**과 **어디서든 던전 메뉴 UI 클릭**)는 클라이언트 진입 트리거만 다르고, 백엔드 할당·보안·복귀 파이프라인은 **100% 동일**하다.

```mermaid
sequenceDiagram
    participant C as Game Client
    participant OW as Open-World Server (Channel K)
    participant NK as Nakama (Matchmaker / Allocator)
    participant PG as PostgreSQL / Valkey
    participant DG as Dungeon Instance Server

    alt 경로 A: 월드 던전 입구 진입
        C->>OW: AProject_JWorldPortal::Interact (PortalType=Dungeon)
        OW->>OW: 거리/생존/전투상태/입장조건 1차 검증
        OW->>NK: RequestDungeonEntry(DungeonId, PartyOrSolo, ReturnAnchor)
    else 경로 B: 메뉴 UI에서 던전 클릭
        C->>NK: RPC RequestDungeonQueue / DirectEntry(DungeonId, Mode)
        NK->>OW: ValidateAndSnapshotReturnAnchor(CharacterId)
        OW-->>NK: OK + ReturnAnchor(ChannelK, Pos, Yaw)
    end

    NK->>C: ReadyCheck (20초 제한, 파티원 전원 수락)
    C-->>NK: ReadyAccept
    NK->>PG: Allocate Instance (Warm Pool 재사용 또는 On-Demand 스폰)
    NK->>DG: ReserveInstance(InstanceId, DungeonId, AllowedCharIds, ScalingSeed)
    DG-->>NK: Ready(Host:Port)
    NK->>PG: Mint Signed JoinTicket (HMAC/JWT, Nonce, TTL 60s)
    NK->>OW: PrepareTravelFlush(CharacterId, InstanceId)
    OW->>PG: FlushProfile + LockSessionTransfer + Save ReturnAnchor
    OW-->>C: ClientTravel("DG_Host:Port?Ticket=...")
    C->>DG: PreLogin(Ticket) -> Verify Signature/Nonce/CharId
    DG->>PG: Acquire SessionEpoch(+1) & Load Character Profile
    DG-->>C: Dungeon Gameplay Start

    Note over C,DG: 던전 클리어 / 전멸 포기 / 강제 종료(3분 재접속 유예)
    DG->>PG: Atomic Commit ClearRewards (IdempotencyKey = InstanceId:CharId)
    DG->>NK: RequestReturnToOpenWorld(CharacterId, ReturnAnchor)
    NK->>PG: Verify Channel K (만석/다운 시 동존 여유 채널 대체) + Mint ReturnTicket
    DG->>PG: FlushProfile
    DG-->>C: ClientTravel("OW_Host:Port?Ticket=...")
```

### 4.3 던전 인스턴스 핵심 예외·엣지 케이스 설계
1. **Warm Pool (콜드 스타트 제거)**:
   - 던전 입장 시마다 프로세스를 새로 띄우면 5~15초 대기가 발생한다. 로컬/운영 모두 **빈 대기(Warm) Dedicated Server 프로세스 2~N개**를 유지하고, Nakama가 `ReserveInstance` RPC로 맵(`ServerTravel` 또는 미리 열린 맵)을 즉시 배정한다.
2. **튕김/재접속 복구 (3분 유예)**:
   - 던전 진행 중 클라이언트 연결이 끊기면 `ReturnAnchor`로 바로 쫓아내지 않고 Valkey에 `active_instance:{char_id}`를 **180초간 유지**. 재로그인 시 Nakama가 즉시 던전 재진입 티켓을 발급한다.
3. **비정상 종료(인스턴스 크래시) 복구**:
   - 던전 서버 하트비트가 15초 이상 끊기면 Nakama가 해당 인스턴스를 `Dead` 처리하고, 플레이어 재접속 시 자동으로 `ReturnAnchor` 오픈월드 채널로 안전 복귀시킨다.
4. **입장권/일일 횟수 차감 시점**:
   - 입장 시 즉시 차감하면 크래시 시 억울한 손실이 발생한다. **첫 보스 교전 시작 또는 최종 클리어 시점** 중 던전 타입별 정책(`ConsumeOnClear` 권장)으로 PostgreSQL 멱등키(`dungeon_entry:{instance_id}:{char_id}`) 기반 차감.
5. **기존 `UProject_JHandoverManager`와의 관계**:
   - `UProject_JHandoverManager`의 `FProject_JHandoverEnvelope`은 향후 **심리스 존 경계 이동**이 필요해질 때 재사용할 수 있도록 보존하고, Phase 1~2의 채널↔던전 이동은 **PostgreSQL 권위 Flush + Signed JoinTicket** 방식으로 단순·무결하게 구현한다(이중 상태 동기화 복잡도 제거).

---

## 5. 경제(거래소 · 개인 거래 · 우편) & 소셜(길드 · 친구 · 차단 · 채팅)

### 5.1 복식부기 원장 기반 경제 시스템
모든 재화 이동은 **복식부기(`ledger_entries`)**로 기록되며, 모든 트랜잭션에서 `SUM(delta_amount) == 0` 불변식을 강제한다(시스템 발행/소각은 `SYSTEM_MINT` / `SYSTEM_SINK` 계정을 상대 계좌로 사용).

| 시스템 | 핵심 흐름 및 무결성 규칙 |
|---|---|
| **거래소 (Auction House)** | 1) 등록: UE 서버 검증 → Nakama RPC → 단일 PG 트랜잭션에서 `INVENTORY_ITEMS.owner_scope = 'AUCTION_ESCROW'` 전환 + 등록 수수료 `SYSTEM_SINK` 차감 + `AUCTION_LISTINGS` 생성.<br>2) 검색: PostgreSQL 복합 인덱스(`definition_id, enhance_level, buyout_price, expires_at`) + Valkey 인기 품목 3~5초 캐시.<br>3) 구매: `SELECT ... FOR UPDATE SKIP LOCKED`로 동시 구매 경합 직렬화 → 구매자 재화 차감 → 판매자 우편 정산(수수료 차감) → 구매자 우편 아이템 지급(모두 단일 트랜잭션 + `IdempotencyKey`).<br>4) 만료/취소: 백그라운드 워커가 만료 매물을 원 판매자 우편(`MAIL_ESCROW`)으로 반환. |
| **1:1 개인 거래** | 같은 채널/근접 거리(10m) 내 두 플레이어 간 **2단계 확정(Lock → Final Confirm)**:<br>1) 양측 아이템/재화 등록 시 수정하면 상대 Lock 자동 해제.<br>2) 양측 Confirm 완료 시 UE 서버가 `IdempotencyKey`로 Nakama `ExecuteDirectTrade` 호출 → 단일 PG 트랜잭션에서 양측 Revision 검증 + 소유권 교환 + 원장 기록 → 양측 UE 서버 인벤토리 즉시 반영.<br>3) 거래 중 이동/전투/접속종료 시 즉시 취소. |
| **우편 (Mail)** | 시스템 보상(필드 보스 기여도·거래소 정산·운영 보상) 및 유저 간 우편 지원. 첨부 아이템/재화는 `MAIL_ESCROW` 상태로 보관되며, **수령 시점에만** 인벤토리 공간/무게 검사 후 단일 트랜잭션으로 `CHAR_INV` 이전(만석 시 부분 실패 없이 원자 롤백). |

### 5.2 영속 소셜 시스템 (Nakama 네이티브 기능 최대 활용)
현재 [Project_JSocialSubsystem.h](../../../Source/Project_J/Social/Project_JSocialSubsystem.h)는 단일 UE 서버 메모리 내 파티/길드 상태만 관리한다.
- **역할 재분배**:
  - **Nakama가 글로벌 영속 소스**: 친구 요청/수락/삭제, 차단 목록(채팅·파티·거래·귓속말 전역 차단), 길드 생성/해산/직급(RBAC: 마스터/부마스터/정회원/수습)/공지/가입신청, 글로벌 채팅(월드/채널/파티/길드/귓속말), 온라인 Presence(현재 채널/지역/던전 표시).
  - **UE `UProject_JSocialSubsystem`이 실시간 프로젝션 캐시**: Nakama에서 받은 파티/길드 멤버십을 현재 채널의 `AProject_JPlayerState`(PartyId, GuildId, `FProject_JPartyRosterArray` HP/위치 실시간 요약)에 투영.
  - **길드 창고 (Guild Bank)**: PostgreSQL `guild_bank_items` + `guild_bank_logs` 테이블. 직급별 일일 출금 횟수·등급 제한 + 슬롯별 `revision` 낙관적 잠금으로 동시 출금 경합 방지.
- **채팅 보안 & 부하 방어**:
  - 모든 채팅은 Nakama WebSocket으로 송수신(UE Dedicated Server 무부하).
  - 채널/월드 채팅 레이트 리밋(예: 월드 10초 1회, 일반 1초 1회), 욕설/금칙어 필터, 차단 목록 서버 측 필터링, 링크/스팸 차단.

---

## 6. 검증 게이트 (BP01 완료 기준)
1. **Dedicated Server 빌드 & 메모리**: `Project_JServer Win64/Linux Development` 빌드 오류 0, 빈 오픈월드 부팅 RSS ≤ 2.5GB, 서버 Cook 출력에 클라이언트 전용 텍스처/오디오/VFX 미포함 확인.
2. **영속성 & 동시성**: 로컬 Docker(Nakama+PG+Valkey) 환경에서 (a) 동일 `IdempotencyKey` 10회 중복 전송 시 정확히 1회 커밋, (b) 동시 거래소 구매 20요청 중 정확히 1건 체결·19건 충돌 거절, (c) 구 `session_epoch` 쓰기 100% 거절 자동화 테스트 통과.
3. **던전 & 필드 보스 E2E**: 입구 포탈 진입 및 메뉴 UI 클릭 양쪽 경로로 던전 서버 `ClientTravel` → 보스 처치 → 개인 루팅/우편 폴백 → 원래 채널 `ReturnAnchor` 복귀까지 100% 자동 검증.
