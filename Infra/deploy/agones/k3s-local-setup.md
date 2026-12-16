# Project J · Linux 전용 서버와 로컬 K3s/Agones 실행 가이드

이 가이드는 대학생·1인 개발 환경에서 **상용 클라우드 고정비 없이** 대기업급 다중 서버 운영과 100~200인 호스트 분리 실측을 수행하는 절차를 정리합니다.

## 1. 로컬 백엔드 + Grafana 관측성 스택 실행 (0원)

```powershell
$env:PROJECT_J_NAKAMA_HTTP_KEY = "local-dev-runtime-key-change-me"
docker compose -f Infra/docker-compose.yml up -d --wait postgres
powershell -ExecutionPolicy Bypass -File Infra/scripts/apply-project-schema.ps1
docker compose -f Infra/docker-compose.yml --profile observability up -d
```

- **Nakama Admin**: `http://127.0.0.1:7351`
- **PgBouncer**: `127.0.0.1:6432` (Transaction Pooling, `MAX_CLIENT_CONN=1000`)
- **Valkey 8**: `127.0.0.1:6379`
- **Prometheus**: `http://127.0.0.1:9090`
- **Grafana**: `http://127.0.0.1:3000` (`admin` / `project_j_dev_grafana`, `Project J · AAA MMO Server & Backend Overview` 대시보드 자동 로드)
- **UE Dedicated Server 메트릭**은 기본 루프백입니다. 호스트의 Prometheus에는 `-useperfthreads -ProjectJMetricsPort=9100`을 사용합니다. Docker의 `host.docker.internal`에서 수집하려면 `-ProjectJMetricsBindAddress=0.0.0.0`을 명시하고 호스트 방화벽으로 스크래퍼 접근을 제한합니다.
- 기본 Nakama 컨테이너는 JS 모듈을 사용합니다. Go/Valkey 플러그인은 Nakama 3.25.0의 동일 Linux 빌드 환경으로 별도 빌드·로드해야 하는 선택 항목입니다. PostgreSQL이 로그인 티켓의 권위입니다.

## 2. 소스 엔진과 Linux 전용 서버 빌드

프로젝트 에디터와 Win64 Game의 엔진 기준은 UE 5.9.0 정식판 (CL 61469031)입니다. 프로젝트에 포함된 Mover와 NetworkPrediction의 소스 기반은 5.9 Preview 2 (CL 60738873)입니다. Launcher 설치본에는 `Project_JServer`의 Server 타깃 지원이 없습니다. Linux `Project_JServer`는 SQLiteCore 설정을 위해 독립 빌드 환경을 사용하므로, 정식판 소스 엔진에서 두 프로젝트 플러그인을 함께 빌드하고 서버를 패키징합니다. 공개 5.9의 Windows Editor 검증과 별도로 Linux 서버 패키지, 같은 엔진·커밋으로 빌드한 클라이언트의 연결, 테스트 DB의 `016_hunt_rewards.sql`·`017_online_advancements.sql`·[018~036과 실시간 프로토콜 27](region-routing.md) 적용과 복구를 확인한 뒤 운영에 배포합니다. [Epic 전용 서버 요구사항](https://dev.epicgames.com/documentation/unreal-engine/setting-up-dedicated-servers-in-unreal-engine) · [Installed Build의 WithServer 옵션](https://dev.epicgames.com/documentation/unreal-engine/create-an-installed-build-of-unreal-engine)

1. Epic Games GitHub에 접근 권한을 연결하고 프로젝트 기준과 호환되는 소스를 준비합니다. 엔진의 `Engine/Build/Build.version`과 프로젝트의 [Mover·NetworkPrediction 패치 기준](../../../README.md#59에서-사용할-수-있는-기능)을 확인합니다.
2. 기본 Iris의 Project J 입장 한도는 127입니다. 슬롯 확장에는 [UE 5.9 소스 패치와 별도 빌드](../../../Docs/Performance/Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md#L193)가 필요합니다. 설치본의 검증 기록에는 실제 128명 이상 접속이 포함되지 않습니다. NetDriver 정원, Iris 연결 ID와 할당 배열, 필터·우선순위 메모리, 프로토콜 비트 폭을 대조한 뒤 목표 인원을 단계적으로 실측합니다.
3. Windows 호스트에 해당 엔진이 요구하는 Linux 크로스 컴파일 도구를 설치합니다. 저장소 루트에서 `$engineRoot`를 준비한 소스 엔진의 루트로 지정합니다. 실행 중인 빌드와 에디터가 모두 종료된 상태에서 직접 UBT를 실행하고, 성공한 바이너리로 Cook·Stage를 진행합니다.
   ```powershell
   $projectFile = (Resolve-Path './Project_J.uproject').Path
   & "$engineRoot/Engine/Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.exe" `
     Project_JServer Linux Development "-Project=$projectFile" -WaitMutex
   if ($LASTEXITCODE) { throw 'Project_JServer build failed.' }
   & "$engineRoot/Engine/Build/BatchFiles/RunUAT.bat" BuildCookRun "-project=$projectFile" `
     -platform=Linux -target=Project_JServer -server -noclient -serverconfig=Development `
     -skipbuild -nocompile -nocompileuat `
     -cook -stage -pak -archive -archivedirectory="Saved/StagedBuilds"
   if ($LASTEXITCODE) { throw 'Linux server packaging failed.' }
   docker build -f Infra/deploy/Dockerfile.ue-server -t project-j-server:latest ./Saved/StagedBuilds/LinuxServer
   ```

## 3. 로컬 K3s + Agones 오케스트레이션 검증 (0원)

```bash
# WSL2 Ubuntu 또는 Linux VM
curl -sfL https://get.k3s.io | sh -
kubectl create namespace agones-system
kubectl apply --server-side -f https://raw.githubusercontent.com/googleforgames/agones/release-1.47.0/install/yaml/install.yaml
kubectl create secret generic project-j-secrets \
  --from-literal=nakama-http-key="local-dev-runtime-key" \
  --from-literal=handover-shared-key="local-dev-handover-hmac-secret-key"
kubectl apply -f Infra/deploy/agones/fleet-zone-server.yaml
```

스테이징 컨텍스트에 실행 권한이 있는 `Project_J/Binaries/Linux/Project_JServer`가 있어야 합니다. 이 바이너리가 컨테이너의 PID 1로 실행됩니다. Docker의 SIGTERM은 UE 게임 스레드의 드레인 상태 전이로 이어집니다. Agones 컨테이너는 SDK HTTP 포트를 환경변수로 받아 월드 준비 뒤 `/ready`를, 정상 동작 중 `/health`를 호출합니다. 메트릭 포트는 Pod 내부에 두고 게임 UDP 포트만 호스트에 할당합니다. [Agones REST SDK](https://agones.dev/site/docs/guides/client-sdks/rest/)

이 Fleet는 로컬 오케스트레이션용입니다. 실제 온라인 다중 채널 운영에는 인스턴스별 채널 ID·광고 주소, Nakama 연결, SQLite Outbox의 영속 볼륨과 교체 후 복구 정책이 필요합니다. Linux 전용 서버 타깃은 엔진의 `bCompileCustomSQLitePlatform=false` 옵션으로 SQLiteCore를 빌드합니다. 이 타깃에는 소스 엔진의 독립 빌드 환경이 필요합니다. 프로젝트는 연결마다 SQLite의 표준 `unix` VFS를 지정합니다. 해당 VFS가 빌드에서 빠졌거나 Outbox가 열리지 않으면 온라인 입장을 거부합니다. 채널의 첫 heartbeat는 저장소 복구 뒤에 전송하고, 채널 임대 응답 후에 입장을 허용합니다. Pod 교체 시 동일 채널의 저장소를 한 프로세스만 소유하도록 구성하고, 고유한 광고 주소와 채널 ID를 공급해야 합니다. [SQLite Unix VFS](https://www.sqlite.org/vfs.html)

Linux 이미지, Pod 준비 상태, SIGTERM 종료는 Kubernetes에서 별도로 실측합니다.

### 설치형 엔진과 서버 배포 구분

Windows 에디터와 Windows 게임에는 위 Linux 배포 절차가 필요 없습니다. Linux에서 `-ProjectJLocalProfile=`로 실행하는 독립 게임과 전용 서버의 영속 Outbox는 SQLite의 표준 `unix` 파일 잠금이 필요합니다. 일반 온라인 클라이언트는 서버의 프로필 DB를 열지 않습니다.

Game과 Server 모두 빌드 환경을 강제하지 않습니다. UE 5.9.0의 UBT는 설치형 엔진에서 공유 환경을, 소스 엔진의 기본 모놀리식 게임·서버에서 독립 환경을 선택합니다. 후자의 Linux 빌드에서만 [공식 UBT 옵션](https://dev.epicgames.com/documentation/en-us/unreal-engine/unreal-engine-build-tool-target-reference) `bCompileCustomSQLitePlatform=false`로 SQLiteCore의 네이티브 파일 잠금을 사용합니다. 설치형 엔진에 `unix` VFS가 없으면 DB 열기를 거부하고 원인을 기록합니다. 이 저장 기능이 필요하면 Epic 소스 엔진의 기본 Linux 게임·서버 빌드를 사용합니다. 시스템 SQLite를 따로 로드하거나 엔진 파일을 수정하지 않습니다. [Epic 전용 서버 빌드 안내](https://dev.epicgames.com/documentation/en-us/unreal-engine/setting-up-dedicated-servers-in-unreal-engine)

종료 시 퇴장과 저장을 확인합니다. 저장 대기 한도 10초가 지나면 미완료 항목을 경고로 남기고 진행합니다. Agones SDK 포트가 있으면 `Notifying` 상태에서 `POST /shutdown`을 보내 2xx 응답을 확인합니다. 실패 시 재시도하고 4초 안에 확인되지 않으면 경고 후 종료합니다. 포트가 없으면 이 단계를 건너뜁니다. 시간 초과한 저장이나 종료 통지는 성공으로 간주할 수 없습니다.

### 구형 던전 서버에서 서명 전환

현재 SHA256 서버끼리 배포할 때는 `PROJECT_J_DUNGEON_SHA256_CUTOVER_UTC`를 설정하지 않습니다. 기존 SHA256 전용 수신자는 SHA1 티켓을 받을 수 없습니다.

SHA1 전용 클러스터에서 순차 교체할 때만 공통 서명 키와 동기화된 시계를 확인하고, 새 서버 전체에 시작 시점에서 24시간 이내인 동일한 전환 시각 T(UTC Unix 초 정수)를 설정합니다. T 전에는 구형 티켓을 발급하므로 T 전에 구형 서버 교체를 끝냅니다. T부터 SHA256만 발급하고 기존 SHA1 티켓은 개별 만료 시각과 T+60초 중 이른 시점까지만 허용합니다. 서명 검증과 일회성 nonce 검사는 유지됩니다. 전환이 끝나면 설정을 제거합니다.

## 던전 지원 역할 선택

일반 영역만 구동하면 던전 키를 주입하지 않는다. 던전을 제공할 때는 진입을 발급하는 영역 서버와 도착지 던전 워커에만 같은 `PROJECT_J_DUNGEON_TICKET_KEY`를 주입한다. 32~256자이며 `PROJECT_J_HANDOVER_SHARED_KEY`와 다른 전용 비밀값을 배포 시스템에서 공급한다. 키를 이미지, 실행 인수, 클라이언트, 저장소 또는 검사 로그에 남기지 않는다.

- Compose 예시는 `compose.regions.yaml`에 [던전 오버레이](../compose.dungeons.json)를 두 번째 파일로 병합한다. 서쪽과 동쪽은 진입 발급 역할, 13번 채널은 별도 저장 볼륨을 가진 도착 역할이다. `PROJECT_J_DUNGEON_MAP`, `PROJECT_J_DUNGEON_ID`, `PROJECT_J_DUNGEON_HOST`를 배포 대상의 Cook된 지도, 카탈로그 ID, 클라이언트가 연결 가능한 호스트에 맞춘다. 두 지도에 같은 영역 구성을 적용하지 않는다. UE 런타임 설정 재정의를 지원하지 않는 패키징 구성은 워커별 GameMode 설정의 `OnlineDungeonId`를 별도로 지정한다.
- 비밀값을 출력하지 않는 로컬 구성 검사에는 `docker compose -f Infra/deploy/compose.regions.yaml -f Infra/deploy/compose.dungeons.json config --quiet`을 사용한다. 단독으로 사용할 파일은 첫 번째 영역 구성뿐이다. 런타임의 `-ProjectJRequireDungeonTickets`는 서명키가 없거나 인계용 키와 같으면 해당 워커의 입장을 닫는다. 던전 ID가 있는 워커는 이 옵션 없이도 검사한다.
- Agones에서는 온라인 역할을 별도 Fleet로 나눈 뒤 발급·도착 Fleet에만 [JSON Patch](dungeon-ticket.patch.json)를 적용한다. 패치는 `project-j-secrets`의 `dungeon-ticket-key`를 필수 참조로 추가한다. 두 역할 모두 실행 인수에 `-ProjectJRequireDungeonTickets`를 지정한다. 앞의 로컬 Fleet만으로는 채널 할당, 영속 볼륨, 역할별 실행 인수가 구성되지 않는다.
- 확인할 조합은 영역 단독, 양쪽 키가 정상인 던전 왕복, 한쪽 키 누락, 양쪽 키 불일치, 인계용 키 재사용이다. 서로 다른 서버의 키 일치 여부는 로컬 준비 검사만으로 확인할 수 없으므로 실제 왕복과 서명 오류를 함께 본다.

## 입장과 보상 복구 확인

일반 월드 접속은 Nakama 플레이어 세션에서 선호 채널을 요청합니다. 대기 중에는 서버가 반환한 순번과 재조회 주기를 사용합니다. 같은 캐릭터의 같은 대기표를 갱신하고, 취소·만료된 대기표로 재조회하면 `EXPIRED`를 반환합니다. 던전 입장·복귀는 지정된 목적지와 기존 서명 티켓을 사용합니다. 종료를 시작한 인스턴스에서는 늦게 도착한 기존 heartbeat로 입장을 재개할 수 없습니다.

온라인 필드 보스의 쿨다운과 수령자 명단은 같은 SQLite 커밋으로 확정됩니다. 프로세스 교체 시험에는 같은 Outbox 파일을 다시 열어 미전송 지급과 퀘스트 진척이 원래 키로 재처리되는지 확인하는 과정이 포함됩니다. 다른 저장 볼륨으로 교체하면 이전 파일의 미전송 행을 복구할 수 없습니다. 개별 백엔드 명령이 재시도 한도를 넘으면 기존 dead-letter 조회와 redrive 경로를 사용합니다.

## 4. 100~200인 호스트 분리 실측

- 서버 호스트는 UE 전용 서버와 로컬 백엔드를 실행합니다. 생성기 호스트는 설치형 Iris 한도 안에서 연결·반복 교전을 단계적으로 늘립니다.
- 같은 Windows PC에서는 `Run-LoopbackCohort.ps1`을 사용합니다. 사설망의 Windows PC 두 대에서는 `Scripts/Validation/Run-SplitHostCohort.ps1`로 동일한 Editor 개발 빌드, 실행 ID, 포트, 인원 수를 지정해 `Server`와 `Generator` 역할을 실행합니다. 각 역할은 자기 IP와 단일 상대 IP를 명시합니다. 생성기 결과를 서버 쪽에 복사한 뒤 `Verify` 역할로 확인합니다.
- 군중 제한의 실제 발동을 확인할 때는 서버에 `-VerifyCrowdCap`을 지정합니다. 이때 2인 파티들을 구성해 파티원 보호와 다른 파티의 제한을 함께 시험합니다. 분리 호스트의 피해 확정→클라이언트 수신 단방향 지연은 미측정으로 기록합니다.
- 검증에는 30Hz 서버 예산, 타격·복제·정상 종료, Outbox 상태와 3구간 전투 지연을 포함합니다.
