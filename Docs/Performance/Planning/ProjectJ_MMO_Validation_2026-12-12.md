# Project J 대규모 월드 검증 설계와 기술 조사

2026-12-12 · [통합 개선 계획과 작업 번호](ProjectJ_MMO_Architecture_Plan_2026-12-12.md) · [직전 구현과 실험 기록](../../Architecture/Runtime/MMO_Scale_2026-12-12.md) · [측정 자료 보관 규칙](../../Maintenance/Local_Archive_Policy.md)

**최초 조사 당시 판정은 50명 밀집 전투에서 클라이언트 프레임 목표 미달, 대규모 서버 수용량 미확정이다.** 아래 내용은 초기 재분석과 실험 설계다. 이후 50·100·200인 화면 측정, Iris 실접속, DB 023과 지역 이전은 [구현·실측 결과와 남은 조건](../Reports/ProjectJ_MMO_Implementation_2026-12-12.md)에서 확인한다. 기술의 도입 여부나 ‘AAA’라는 말로 성능을 판정하지 않는다. 현재의 판정 범위와 공격 표식 검사는 [통합 점검](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#12-최적화-통합-점검)에 정리했다.

## 환경별 검증 경계

| 시점 | 가능한 검증 | 이 결과만으로 판단할 수 없는 것 |
|---|---|---|
| 이번 문서 작성 | 저장된 CSV의 재집계, 호출 경로·측정기·스크립트 비교, 이전 결과의 적용 범위 확인 | 최신 소스의 실행 성능, 최적화 효과, 에셋별 실제 설정 |
| 다음 로컬 개발 단계 | 기존 50명 장면 재현, 엔진 추적, 역할 분리, 시전자·직업·연출 변수를 제어할 시험 기능 추가, 로컬 DB·두 워커·소규모 실제 연결 | 운영 장비 수용량, 인터넷 경로, 물리 호스트 상실, 패키지의 첫 방문 비용 |
| 추가 장비 확보 후 | 별도 부하 생성기·전용 서버·관측 클라이언트·백엔드를 분리하고 실제 왕복 지연과 처리량 측정 | 출시 전체 인구의 상한, 측정하지 않은 지역·사양·게임 콘텐츠 |
| 패키징·운영 검증 단계 | 소스 엔진 Linux Shipping, 실제 Cook 지도, 콜드 PSO, 컨테이너 종료·재기동, 백업 복원, 긴 공성전과 장애 훈련 | 이 단계에서 확보한 빌드·맵·부하·사양의 범위 밖에 대한 보장 |

## 50명 측정 재해석

### 같은 실행에서 확인한 차이

로컬 원본은 `Saved/Validation/WholeProjectAudit_20261013/MMOScale20261212_scale50/frames.csv`다. 상위 폴더 이름과 달리 12월 12일 실행이다. SHA-256은 `D015EE1C7E5DC5EA5444C95FBF8D2269682D04C75F51B6EEC0D79C1F77357CA3`이다. 원본을 복제하지 않고 같은 폴더의 manifest와 verification을 함께 확인한다.

UE 5.9 Development Editor, 9800X3D, RX 9070 XT, 32GB, D3D12 오프스크린 1280×720, Dense·Near·Strafe, 로컬 플레이어 포함 50체다. [시험 코드](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L1197)가 같은 단계에서 전원에게 R 입력을 한 번 보낸다. [실행 스크립트](../../../Scripts/Validation/Measure-RenderedCrowd.ps1#L64)는 오디오를 끈다. 이 실행은 단일 직업의 독립 실행 장면이며 별도 전투 NPC와 혼합 FX 부하, 외부 접속자가 없다.

[기존 요약기](../../../Scripts/Validation/Summarize-MoverCrowd.py#L52)와 같이 각 단계의 첫 1초 및 화면 캡처 요청 프레임과 뒤 2프레임을 제외했다. 기존 요약은 공격 단계에서 전원 재생 구간만 남긴다. 여기서는 같은 단계의 재생 수 0과 50을 각각 재집계했다. 중간 수의 프레임은 없었다. 아래 시간 단위는 ms이며 모든 표본에서 `rendered_actors=50`이다.

| 구간 | 표본 | 프레임 p95 / p99 | 게임 스레드 p95 | 렌더 스레드 p95 | GPU p95 | 60fps 예산 초과 | 30fps 예산 초과 |
|---|---:|---:|---:|---:|---:|---:|---:|
| 이동·전환, phase 3 | 410 | 19.227 / 22.966 | 12.354 | 9.119 | 2.905 | 172 | 0 |
| 공격 단계, 재생 0 | 243 | 15.911 / 17.625 | 9.571 | 7.902 | 2.918 | 4 | 0 |
| 공격 단계, 재생 50 | 144 | 29.660 / 34.794 | 19.173 | 8.447 | 4.245 | 144 | 2 |

**해석** · 전원 재생 구간에서 게임 스레드 p95의 차이는 9.602ms다. 시간대와 동작이 함께 달라진 단일 실행이다. 재생 0인 구간에도 스킬의 후속 처리나 잔여 효과가 있을 수 있다. 각 열의 백분위가 같은 프레임을 가리키지 않으며 CPU와 GPU는 겹쳐 실행된다. 열을 더하거나 차이를 전부 특정 기능의 비용으로 배정할 수 없다. 144표본의 p99는 극소수 프레임에 좌우된다. 첫 원인 분리는 게임 스레드에서 시작하고 이동만으로도 반복되는 초과를 별도 추적한다.

### 측정기에서 바로잡을 해석

| 기록 | 현재 알 수 있는 사실 | 후속 계측 |
|---|---|---|
| `source_gameplay_pose_demands` 0 → 50 | [수집 코드](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L738)는 [IsCombatCritical](../../../Source/Project_JCharacter/Public/Animation/Project_JBudgetedSkeletalMeshComponent.h#L30)을 센다. 몽타주 타이밍 전용도 포함한다. [실제 원격 프록시](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L283)는 분기가 다르다. | 타이밍 전용, 본 갱신 요구, 실제 그래프 평가, 본 확정, 게임 스레드 완료 대기를 분리하고 중복 사유를 보존한다. |
| 두 구간 모두 천 50, 틱 조건 50, 저비용 설정 49 | [천 카운터](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L824)는 천이 있는 인터랙터와 컴포넌트의 틱·정지 조건을 센다. 앞선 ‘49명도 매 프레임 시뮬레이션했다’는 해석은 철회한다. | 네이티브 작업 제출·완료 수, 물리 정점, 완료 대기, 경량 경로 선택·거부 이유와 재개 시각을 따로 센다. |
| `skinned_cape_motion_actors=0` | [계측 분기](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L635)는 별도 실험을 켰을 때만 집계한다. 기본 실행의 0으로 경량 경로 사용 여부를 판정할 수 없다. | 설정값, 실제 메시 호환성, 프레임별 실행 상태를 묶는다. 미계측과 실제 0을 구별한다. |
| 양쪽 모두 몸체 LOD0 50, 모듈 파츠 500, Nanite 파츠 350 | 구성 수가 같아도 가시 섹션·그림자·재질·스키닝과 픽셀 비용은 달라질 수 있다. | GPU 패스·드로 콜·메모리·해상도 변화와 실제 가시 인원을 기록한다. |
| 전 단계의 중거리 포즈 나이 p95 28, 최대 30프레임 | 중거리 173표본, 근거리 최대 12프레임이다. [이전 기록](../../Architecture/Runtime/MMO_Scale_2026-12-12.md#렌더링과-포즈)의 최대 717프레임 사례가 이번에 재현되지 않았다. | 포즈 대기에는 캡처·전환도 포함한다. 거리별 최악의 개체, 미평가 수, 체류 시간, 실제 경과 ms와 착지 상태를 남긴다. 30을 보장 상한으로 쓰지 않는다. |

### 원본이 있는 개발 PC에서의 재계산

저장소 루트에서 읽기 전용으로 재현할 수 있다. 각 백분위는 정렬 후 올림 순위를 사용하고 초과 횟수는 반올림 전 시간으로 구한다. 원본이 중앙 보관소로 이동했다면 보관 명세에서 동일 해시를 먼저 확인한다.

```python
import csv, hashlib, math
from pathlib import Path

path = Path("Saved/Validation/WholeProjectAudit_20261013/MMOScale20261212_scale50/frames.csv")
assert hashlib.sha256(path.read_bytes()).hexdigest().upper() == (
    "D015EE1C7E5DC5EA5444C95FBF8D2269682D04C75F51B6EEC0D79C1F77357CA3"
)
with path.open(encoding="utf-8-sig", newline="") as f:
    rows = [{k: float(v) for k, v in r.items()} for r in csv.DictReader(f)]
for phase, count in [(3, None), (5, 0), (5, 50)]:
    group = [r for r in rows if r["phase"] == phase]
    skip = {i + j for i, r in enumerate(group) if r["capture_requested"] for j in range(3)}
    sample = [r for i, r in enumerate(group) if i not in skip
              and r["elapsed_s"] >= group[0]["elapsed_s"] + 1
              and (count is None or r["montages"] == count)]
    assert sample and all(r["rendered_actors"] == 50 for r in sample)
    def percentile(key, q=95):
        return sorted(r[key] for r in sample)[math.ceil(q * len(sample) / 100) - 1]
    print(phase, count, len(sample), percentile("frame_delta_ms"), percentile("frame_delta_ms", 99),
          *(percentile(k) for k in ("gt_ms", "render_ms", "gpu_ms")),
          *(sum(r["frame_delta_ms"] > 1000 / hz for r in sample) for hz in (60, 30)))
```

## 무엇을 먼저 비교할 것인가

| 기존 결과 | 남은 질문 | 다음 대조군 |
|---|---|---|
| NPC 128개 × 관찰자 512개, 거리 계산 p95 스칼라 50.80µs와 묶음 22.80µs, 32회 | 관찰자 수집과 배열 작성까지 포함해도 이득인가 | 적은 수, 균등 분포, 단일 셀 집중, 근처 관찰자 없음에서 수집부터 적용까지 비교 |
| 32개 질의 × 256후보의 개별·일괄 결과 도착 p95 141.77ms와 8.41ms, 5회 | 작업 대기·워커·회수 중 무엇이 달라졌는가 | 작은 입력의 직렬 경로 포함, 연속 유입과 순간 폭주 비교. 2,048건 중 취소 1건 외 2,047건 처리도 재현 |
| Iris 500개 후보 동등성 및 별도 루프백 8연결·상한 4에서 72쌍 중 56쌍 허용 | 상한보다 많은 예외와 단일 셀에서 실제 전송·갱신은 유지되는가 | 후보 전수 기준, 거리·셀 경계, 실제 연결과 렌더 관측자를 단계적으로 추가 |
| 프로토콜 21의 8연결 두 실행에서 틱 간격 p95 34.095 / 34.137ms, 월드 틱 2.476 / 2.665ms, 평균 송신 59.54 / 59.62kB/s·연결 | 30Hz 간격 초과의 원인이 계산·깨우기·전송 중 어디인가 | 서버·생성기 분리, 연결별 p95와 최대치, 유휴·이동·전투·퇴장 단계 비교 |
| PostgreSQL 16 매물 50,025건, 고정 일반 계획 조회 p95 15.09 → 0.34 / 0.18ms, 기본 모드 0.59 → 1.01 / 0.73ms | 기본 모드에서는 증가했다. 단일 연결·따뜻한 캐시의 결과가 동시 거래에서도 유지되는가 | 희귀·흔한 가격, 첫·깊은 페이지, 사용자 분포와 쓰기 경쟁별로 실행 계획·읽은 블록·대기 측정 |
| 두 워커 사이 채널 1→2→1과 세션 1→2→3을 세 차례 확인 | 접속 연속성, 전투 중 양방향 통과와 장애 복구는 가능한가 | 현재 재접속 대조군을 유지하고 단계별 장애, 경계 양측 동시 부하와 한쪽 잠금 경합을 추가 |

수치의 출처와 과거 조건은 [프로토콜 21 및 앞선 비교 기록](../../Architecture/Runtime/MMO_Scale_2026-12-12.md#측정-결과와-한계)에 있다. 11월의 [UAF 패키지 비교](../../Animation/Architecture/Player_Locomotion_Architecture.md#마스터-abp의-uaf-평가)와 [보조 물리 시험](../Reports/ProjectJ_Spellblade_Secondary_Motion_2026-11-24.md)은 재현할 가설을 정하는 데 쓴다. 다른 빌드의 비율을 이번 50명 실행에 적용하지 않는다.

## 공통 판정 규칙

1. **먼저 동등성을 잠근다.** 같은 입력 목록, 난수 시드, 틱, 대상 배치와 카메라를 기록한다. 권위 결과는 명령 ID별 대상 순서·피해·자원·상태·영수증으로 대조한다. 위치와 자세는 같은 샘플 시각에 오차 분포와 영상을 비교한다. 경고 누락, 중복 피해·보상, 잘못된 대상, 접근 범위 이탈, 조작권 상실은 한 건이라도 조사한다.
2. **표본을 섞지 않는다.** 빌드·DLL 해시, 미커밋 변경, 엔진·드라이버·전원·온도, 해상도·품질·CVar, 맵·직업·장비, 로컬/관전/프록시 역할, 오디오, 계측 옵션과 캐시 상태를 남긴다. 처음에는 같은 바이너리에서 한 변수만 바꾸고 A–B와 B–A 순서를 교차한다. 냉시작과 예열 후 실행은 따로 비교한다.
3. **계측 비용을 잰다.** 최소 카운터 실행과 상세 추적 실행을 분리한다. 프레임·시뮬레이션 틱·예측 입력 번호·세션 세대를 연결한다. 작업 제출→실행→완료→게임 스레드 적용을 구분한다. 여러 머신의 시계를 그대로 빼지 않고 왕복 시간과 시계 오차도 수집한다. 개인 식별 정보·인증값·채팅 본문은 수집하지 않는다.
4. **채택 기준을 실행 전에 정한다.** 우선 A/A로 변동 폭을 구한다. 예비 비교는 조건별 3회, 후보 채택 전에는 5쌍 이상을 시작점으로 제안한다. 실행별 표본 수·지속 시간·p50·p95·p99·최대·예산 초과율과 최장 연속 초과를 남긴다. 같은 실행의 프레임을 독립 반복으로 취급하지 않는다. 쌍별 차이가 자연 변동과 겹치거나 꼬리 지연이 불안정하면 판정을 유보하고 표본을 늘린다.
5. **성능과 품질을 함께 본다.** 클라이언트 60fps의 16.67ms, 서버 30Hz의 33.33ms를 임시 비교선으로 둔다. 서버 틱 간격 p95 36ms는 기존 단기 회귀 기준이다. 30Hz의 모든 틱을 만족했다는 뜻은 아니다. 출시 사양별 프레임·대역폭·메모리·복구 시간·허용 위치 손실과 원격 포즈 오차는 실제 사용 환경에서 별도 확정한다.
6. **복구까지 확인한다.** 후보를 끈 뒤 같은 장면에서 원래 결과와 비용으로 복귀하는지 본다. 입장→전투→이탈→휴지→재입장 전체를 반복한다. 가용 물리 메모리·커밋 여유가 보호선에 도달하거나 예상 밖 파일·메모리 증가가 생기면 다음 부하를 추가하지 않는다. 생성 주체와 최초 오류를 확인하고 종료·안정화 결과를 보존한다.

## 클라이언트와 전투 검증

기존 [군중 시험](../../../Scripts/Validation/Measure-RenderedCrowd.ps1#L28)의 명시적 배치는 50·100·200체다. 혼합 FX 옵션은 현재 200체·전투 NPC 32체 등의 조건을 요구한다. 50체 중 일부만 시전, 직업 혼합, 음향 활성화 및 아래의 세부 분해는 **추가할 시험 기능**이다. 기존 옵션으로 가능한 범위와 구분한다.

| 순서·과제 | 고정 조건과 바꿀 변수 | 결정에 사용할 관측값 |
|---|---|---|
| 1 · A1–A3, C1 | 50체를 유지하고 같은 공격 창에서 0·10·25·50체를 시전시킨다. 같은 총량의 동시·시간차 시전을 비교한다. 이후에 직업만 섞는다. | 캐릭터당 게임 스레드 입력 수집, 그래프 갱신·평가, 완료 대기, 노티파이, 효과·Cue, 충돌 구간을 붙인다. 시전 수보다 실제 시작·취소·명중 수로 정규화한다. |
| 2 · A2–A5 | 독립 실행, 실제 소유 클라이언트, 관전자, 원격 프록시와 전용 서버를 나눈다. UAF 0/3, 근·중·원거리, 시야 이탈과 복귀, 공격 중 착지·탑승을 반복한다. | [Animation Insights](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-insights-in-unreal-engine)와 작업 타임라인으로 가장 늦은 완료 작업을 찾는다. 모션 검색·궤적·IK·리타게팅·천·머리카락을 하나씩 대조한다. |
| 3 · A6, S4 | 이동, 급회전, 비행, 충돌 직후 보정과 빙의 전환에 [UE 네트워크 에뮬레이션](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-network-emulation-in-unreal-engine)을 적용한다. 지연, 변동, 손실, 중복·순서 역전은 지원되는 조합별로 분리한다. | 같은 시뮬레이션 시각의 위치·속도 차이, 입력부터 화면까지의 지연, 완전 상태 복구 횟수, 재시뮬레이션 부하와 패킷량을 비교한다. |
| 4 · C1–C4 | 같은 판정 입력에서 기존 전체 탐색과 후보 축소를 나란히 실행하되 권위 반영은 한 번만 한다. 동시 광역·다단·관통·가림·동률·취소를 교차한다. | 오버랩→고유 후보→시야 검사→적중→효과·사망 순서를 기록한다. 목표 수보다 앞선 후보가 전부 무효인 경우, 비동기 결과 도착 전 대상 소멸과 월드 종료를 포함한다. |
| 5 · V1–V4 | 장비 생성 대기 중 일반 몬스터 피격·사망, 반복 오라, 원격 회피, 보스 경고를 겹친다. 소리 켠 실행을 추가하고 사용자 설정도 따로 바꾼다. | 요청·처리·거부·만료·활성·해제 건수와 지연을 분류한다. [Audio Insights](https://dev.epicgames.com/documentation/en-us/unreal-engine/audio-insights-in-unreal-engine)와 화면·실제 출력에서 경고, 접촉 시각, 연속 누락과 가상화를 확인한다. |
| 6 · G1–G2, V2 | 조건 1–5를 통과한 후보부터 50→100→200체로 올린다. 밀집·분산, 의상 다양성, 거리·해상도, 그림자·조명·반투명·수풀·후처리를 한 번에 하나씩 바꾼다. | 프레임, 렌더·RHI·GPU 패스, 스키닝·그림자·오버드로, VRAM 최고점과 표시 대상 ID를 비교한다. GPU 대체 경로는 전환 순간의 품질과 비용을 포함한다. |
| 7 · G3, W4–W5 | 빈 도시→주민과 플레이어 교차→집단 전투→레이드 HUD→거래창으로 전환한다. 주민 수, 관찰자 수, 카탈로그 크기, 상태 이벤트 수를 각각 늘린다. | 시선·회피·경로 질의 수, 미결 판단 나이, 초기 동기 로드·인덱스 생성, 정렬·텍스트·Slate 레이아웃 및 그리기 횟수를 확인한다. |
| 8 · W1–W3 | 도보·탈것·최고속 비행·급반전·순간이동·귀환으로 같은 경로를 반복한다. 첫 방문과 재방문, 장비·스킬 첫 사용을 표시한다. | 요청→로드→월드 등록→표시→충돌·내비 준비 시간을 나눈다. 선행 거리는 속도 × 측정한 준비 지연에 여유를 두고 상한을 실험한다. GC·스트리밍·PSO와 겹친 긴 프레임, 휴지 시점의 생존량을 기록한다. |

**병목별 다음 조치** · 수집 비용이 크면 A1의 중복 읽기를 먼저 줄인다. 완료 대기가 크면 A2·A3·A5의 마지막 선행 작업과 강제 갱신 사유를 조사한다. 시전당 효과·충돌 비용이 크면 C1–C3, 생성 폭주와 누락이 겹치면 V1–V4, 해상도·투명도에 따라 악화되면 G1·V2를 우선한다. 여러 비용이 함께 늘면 각 변경의 단독 실행과 조합 실행을 모두 남긴다.

## 서버·온라인 검증

### 먼저 분리할 네 가지 예산

[부하 제어기](../../../Source/Project_JCore/Private/Optimization/Project_JServerLoadGovernorSubsystem.cpp#L287)의 계산과 [군중 필터의 실제 사용](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp#L348)을 함께 본다. 표의 값은 소스상 계산 예시다. 실제 선택 수, 전송 수와 사용자에게 보인 수는 따로 수집한다.

| 대상 | Green | Yellow | Red | 놓치기 쉬운 조건 |
|---|---:|---:|---:|---|
| 군중 기본 상한 4 | 4 | 4 | 4 | 하한 계산으로 유지된다. 8연결 시험은 필터 회귀에 쓰고 단계별 감축의 증거로 쓰지 않는다. |
| 군중 기본 상한 60 | 60 | 42 | 27 | 예외가 아닌 후보를 60개 넘게 넣어야 세 단계의 차이를 모두 볼 수 있다. 0은 무제한이다. |
| 먼 비전투 NPC 판단 간격 | ×1 | ×1.5 | ×2.5 | 실제 갱신 간격과 가장 오래 기다린 NPC를 검사한다. 전투 전환 때 즉시 정상 우선순위로 돌아오는지 본다. |
| 일부 피격 연출 주변 수신자 | 32 | 16 | 8 | 공격자·피격자·양측 파티를 제외하고 주변 관전자가 32명을 넘어야 정상 단계의 한도도 시험할 수 있다. |
| 비필수 일회성 연출 멀티캐스트 | 틱당 최대 8건 | 0건 | 0건 | [연출 소비 지점](../../../Source/Project_JCharacter/Private/Components/Project_JCombatPresentationComponent.cpp#L494)의 경고·지속·지면 접점 예외와 [같은 부하의 비교](../Reports/ProjectJ_MMO_PreGPU_2026-12-14.md)를 확인한다. 피격 연출 수신자 수와 별도 예산이다. |

단계 강제 시험으로 정책 분기를 검증한 뒤 강제를 해제한다. 같은 부하를 천천히 올렸다 내리며 자동 전환, 유지 시간, 단계 왕복, 누적 대기와 회복을 측정한다. 실제 연결이 모자라면 먼저 합성 후보로 계산만 확인하고 실전송·수신 여부는 미검증으로 남긴다.

### 재현할 시나리오와 판정

| 과제 | 실행 순서 | 실패 판정 또는 다음 결정 |
|---|---|---|
| S4·G1·G2 복제와 전원 표시 | 8연결 회귀→500후보 기준 대조→군중 60 초과·주변 관전자 32 초과→199개 원격 ID 추적. 밀집·분산·파티·길드·보스·관전·늦은 입장·Pawn 교체를 조합한다. | [Networking Insights](https://dev.epicgames.com/documentation/en-us/unreal-engine/networking-insights-in-unreal-engine)로 객체·속성·RPC별 비트와 패킷을 확인한다. 후보 축소로 중요 대상이 사라지거나 동일 ID의 표현이 둘이면 실패다. 모든 대상이 같은 갱신 빈도를 필요로 하는지는 따로 측정한다. |
| S1·S2 영역 경계 | 현재 티켓 방식 왕복→인접 영역 가시성만 추가→입력 순번 대조→양방향 이동 중 광역 공격·추격·탑승·파티 이동. 이전 준비, 권한 확정 직전·직후와 응답 유실 시 각각 실패시킨다. | 연결·조종 공백과 상태 단절을 분리한다. 이전 ID별 단일 소유자, 마지막 입력, 처리한 피격·보상, 버프 만료와 AI 표적을 검증한다. 재접속에 성공해도 심리스 통과로 기록하지 않는다. |
| S3 동적 분할 | 고정 사각형을 기준으로 무인 지역·단일 보스 집중·두 집단 교차·이동하는 공성전 기록을 재생한다. 분할·병합·이동 횟수를 제한하며 동일 부하에서 비교한다. | 가장 느린 워커의 틱과 대기열이 개선되고 경계 트래픽·이전 비용·끊김이 허용 범위 안일 때만 다음 단계로 간다. 이득이 없으면 현행 배치를 유지한다. |
| S5·S8 입장과 복구 | 정원 1 경쟁→대량 예약과 만료→드레인 중 재접속→확인되지 않은 위치 저장→워커 상실과 재개를 격리 환경에서 시험한다. | 마지막 확인 위치까지의 손실 거리·시간, 복구 소요, 미결 작업 수와 가장 오래된 작업을 남긴다. 재접속한 세션을 늦은 저장이 덮거나 새 입장이 종료 중인 워커로 가면 실패다. |
| S6 소셜 | 두 워커의 월드·귓속말·근거리·길드·파티를 분리한다. 초대, 승격, 추방, 차단, 이동과 리더 이탈을 전달 직전에 겹친다. 폴링 지연과 만료를 유도한다. | 회원 버전, 발송·수신 대상, 큐 지연·만료, 차단 뒤 누출을 검사한다. 현재 서버 간 미지원 파티와 로컬 길드는 지원 여부 표시도 검사한다. |
| S7 경제·DB | 로그인→사냥·퀘스트→제작→등록→동시 구매→우편→길드 인출→재로그인을 두 사용자 이상으로 실행한다. 응답 유실·같은 키 재시도·DB 일시 중단·재처리도 포함한다. | 거래 전후 총량에 공급·소비·수수료를 반영해 대조한다. 영수증·Outbox·우편을 연결하고 중복 처리, 부분 커밋, 한도 우회와 잘못된 재처리를 확인한다. 잠금 대기·교착·저장량 증가를 함께 보고한다. |
| S8 운영 | 같은 프로세스를 유지해 계단식 입장→전투→이탈→휴지를 반복한다. 별도 실행으로 접속 폭주, 네트워크 지연, DB 지연, 워커 교체, 던전 입장·복귀를 시험한다. | 연결 수·입장 성공률·대기열·CPU·메모리·GC·틱·대역폭·DB와 복구 시간을 같은 구간으로 비교한다. 부하 생성기 포화, 메모리 보호 중단, 증거 누락은 서버 한계와 구별한다. |

### 장비 확보 전후의 연결 절차

- **로컬** · 기존 프로토콜·SQL·Nakama 버전과 동일한 임시 DB를 사용한다. 역할별 필수 설정 이름과 지원 기능을 대조한다. 이전용·던전용 키는 별개이며 값은 기록하지 않는다. 원격 환경 연결이나 운영 데이터를 요구하지 않는다.
- **분리 호스트** · [분리 시험 도구](../../../Scripts/Validation/Run-SplitHostCohort.ps1)의 Server와 Generator 역할을 각 장비에서 실행하고 Verify에서 `-RequireSeparateHosts`로 확인한다. 동일 실행명, 서버·생성기 주소, 빌드 해시, 설정과 양쪽 보고서를 대조한다. 관측 클라이언트는 별도 표시하고 경량 생성기의 FPS는 제외한다. 스크립트의 인원 인수 상한 200과 [이전 시험 환경의 127 수신 한도 기록](../../Architecture/Runtime/MMO_Scale_2026-12-12.md#앞선-단계의-비교-기준)을 구분한다. [게임 모드](../../../Source/Project_J/Game/Project_JGameMode.cpp#L105)는 요청 정원과 드라이버의 수신 한도 중 작은 값을 택한다. [시험 모드](../../../Source/Project_J/Testing/Project_JLoopbackCohort.cpp#L173)에서는 별도로 정원을 설정한다. 두 모드의 실효값과 실제 수락 건수를 확인한 뒤 128번째 접속 시험을 진행한다.
- **지속 부하** · 현행 짧은 전투 반복과 별도로 동일 프로세스를 유지하는 시험 기능이 필요하다. 예비 10분, 반복 주기 1시간, 안정화 후 8시간 이상을 제안한다. 한 번에 한 변수부터 고장 조건을 추가하고 회복 후 같은 부하를 재현한다. 장비별 CPU·메모리·송신 여유와 상태 일관성을 지킨 마지막 단계까지만 검증된 범위로 남긴다.
- **추후 배포 검증** · Linux Shipping 전용 서버와 Cook 클라이언트에서 의존 모듈·자산·충돌·경로 대소문자, 버전 조합, 컨테이너의 준비·종료 신호를 확인한다. 입장 차단→정산 및 저장→백업→별도 DB 복원→버전 대조→재접속 순서를 훈련한다. 스키마 호환성이 불명확하면 구버전 서버만 먼저 돌리지 않는다. 실제 서비스 배포는 별도 작업이다.

### 기존 도구 사용 예시

아래는 후속 검증용 PowerShell 예시다. 이번 조사에서는 실행하지 않았다. 기존 실행과 충돌하지 않는 이름과 빈 포트, 사용 가능한 메모리, 설치된 실행 파일 경로를 먼저 확인한다. 각 명령은 앞선 실행과 관련 프로세스가 정상 종료된 뒤 개별 실행한다. C++ 변경이 필요한 경우 프로젝트의 직접 UnrealBuildTool.exe 규칙을 적용한다.

```powershell
# 50명 기준 장면
$run = 'MMO_Dense_' + (Get-Date -Format yyyyMMdd_HHmmss)
pwsh -NoProfile -File Scripts/Validation/Measure-RenderedCrowd.ps1 -RunName $run -Count 50 -Movement -LocalPlayer -CrowdLayout Dense -LocomotionMetrics -MemoryReserveMiB 4096

# 루프백 필터 회귀
$run = 'MMO_Cap_' + (Get-Date -Format yyyyMMdd_HHmmss)
pwsh -NoProfile -File Scripts/Validation/Run-SplitHostCohort.ps1 -Role LocalSmoke -RunName $run -Clients 8 -VerifyCrowdCap 4 -MaxBurstTickIntervalP95Ms 36

# $pgBin, $nakama, $editor는 설치된 PostgreSQL bin 폴더, Nakama와 UnrealEditor-Cmd 실행 파일 경로
pwsh -NoProfile -File Infra/scripts/test-local-native-backend.ps1 -PostgresBin $pgBin -NakamaExe $nakama -UnrealEditor $editor -VerifyRegionBoundary -PostgresPort 16431 -NakamaPort 17562
```

[네이티브 백엔드 시험](../../../Infra/scripts/test-local-native-backend.ps1#L19)의 영역 경계 모드는 독립 실행한다. 채팅, 거래 규모, 던전, 드레인 시험은 각각 해당 모드로 분리한다. 이 명령들만으로 긴 전투, 새 영역 분할이나 연속 이전을 시험할 수는 없다.

## 기술 조사와 채택 판단

아래는 2026-12-12에 확인한 자료다. 원문의 구현 방식에서 프로젝트에 적용할 가설과 기각 조건을 골랐다. 논문·타사 발표의 인원수나 개선율을 이 프로젝트의 성능 예상치로 옮기지 않는다. OSS는 구현을 대조했으며 외부 코드나 새 의존성을 추가하지 않았다.

| 근거 | 연결 과제와 적용 방법 | 채택을 보류할 경우 |
|---|---|---|
| [Amazon Games의 New World 월드 구조](https://aws.amazon.com/blogs/gametech/the-unique-architecture-behind-amazon-games-seamless-mmo-new-world/) | S1–S2. 접속 지점과 상태를 담당하는 워커를 분리한 사례다. 접속을 유지하는 방식과 UE 복제 상태를 이전하는 비용을 따로 측정한다. | 소유권과 입력 연속성이 증명되지 않거나 추가 홉의 지연·비용이 커지면 기존 티켓을 유지한다. |
| [Van Den Bossche 외, MMOG 마이크로셀 재배치 연구](https://biblio.ugent.be/publication/1261333) | S3. 셀을 옮길 때의 비용을 포함해 고정·가변 분할을 같은 이동 기록으로 비교한다. | 단일 조우에서 교차 통신 비용이 분할 이득보다 크거나 배치가 계속 왕복하는 경우다. |
| [Boulanger 외, 관심 영역 알고리즘 비교](https://citeseerx.ist.psu.edu/document?doi=7ef980b6f6cec191b7e0fcd1f3b2ca0e2754b033&repid=rep1&type=pdf#page=1)와 [Epic Iris 필터링](https://dev.epicgames.com/documentation/en-us/unreal-engine/iris-filtering-in-unreal-engine) | S4. 분포에 따라 전수 검사와 셀 인덱스의 후보 수·검사 비용·갱신량을 모두 비교한다. | 근처 셀이 거의 전체 목록이 되거나 소유자·파티·보스 예외가 빠지면 해당 조건에 기준 경로를 남긴다. |
| [Riot의 서버 틱 비용 분석](https://www.riotgames.com/en/news/valorants-128-tick-servers)과 [부하 시험 공개 자료](https://www.riotgames.com/en/news/scalability-and-load-testing-valorant) | S4·S8. 시스템별 시간과 실제 사용자 행동을 분리하고 가상 사용자, 실제 클라이언트와 생성기 자체의 비용을 대조한다. | 다른 게임의 틱 주기나 가상 사용자 수를 이 프로젝트의 서비스 기준으로 차용하지 않는다. |
| [Blizzard의 Overwatch 구조 발표](https://www.gdcvault.com/play/1024001/)와 [UE Tasks](https://dev.epicgames.com/documentation/en-us/unreal-engine/tasks-systems-in-unreal-engine) | A1·C3·G3. 상태 소유권, 같은 데이터를 처리하는 집단, 작업 선행 관계와 예측 재생 범위를 명확하게 한다. | 계산보다 변환·대기·복사·두 상태의 동기화 비용이 크면 전면 ECS 전환을 보류한다. |
| [ozz-animation 샘플링 구현](https://raw.githubusercontent.com/guillaumeblanc/ozz-animation/master/src/animation/runtime/sampling_job.cc)과 [Ubisoft La Forge의 Learned Motion Matching](https://www.ubisoft.com/en-us/studio/laforge/news/3NWqwcMU9lMfumgfPAEfka/learned-motion-matching) | A2·A4. 연속 데이터 배치와 샘플링 문맥 재사용을 먼저 검증한다. 모션 데이터의 규모·다양성이 검색과 메모리 한계를 만드는지 측정한다. | 모션 검색이 병목이 아니거나 전환 품질·학습 자산·제작 비용을 검증할 수 없으면 기존 검색을 유지한다. |
| [NVIDIA GPU Gems의 애니메이션 군중 렌더링](https://developer.nvidia.com/gpugems/gpugems3/part-i-geometry/chapter-2-animated-crowd-rendering)과 [UE 5.9 릴리스 노트](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-5-9-release-notes) | G1–G2. 같은 메시·클립을 공유할 수 있는 원거리 주민에서 인스턴싱·애니메이션 데이터 공유를 시험한다. | 고전적 GPU 예제의 렌더러를 그대로 옮기지 않는다. 재질·개별 의상·그림자·근접 전환 비용이 큰 집단은 제외한다. |
| [RecastNavigation DetourCrowd](https://raw.githubusercontent.com/recastnavigation/recastnavigation/main/DetourCrowd/Source/DetourCrowd.cpp)와 [Box2D의 동적 트리](https://box2d.org/documentation/group__tree.html) | C2–C4·G3. 근접 후보를 좁힌 뒤 정확한 검사를 하는 두 종류의 공간 구조를 참고한다. | 2차원 후보 검사를 UE 3차원 최종 판정에 쓰지 않는다. 엔진의 기존 충돌 질의와 중복되는 인덱스는 유지비를 포함해 판단한다. |
| [PostgreSQL 16의 준비된 문장](https://www.postgresql.org/docs/16/sql-prepare.html), [실행 계획](https://www.postgresql.org/docs/16/sql-explain.html), [명시적 잠금](https://www.postgresql.org/docs/16/explicit-locking.html), [SELECT](https://www.postgresql.org/docs/16/sql-select.html) | S5–S7. 일반·맞춤 계획과 기본 선택을 나누고 잠금 순서, 대기 시간, 읽은 행과 블록 수를 수집한다. | 작업 큐에 적합한 잠긴 행 건너뛰기를 잔액이나 정원 판단에 쓰지 않는다. 한 쿼리의 개선만으로 전역 실행 계획을 바꾸지 않는다. |
| [Nakama 그룹](https://heroiclabs.com/docs/nakama/concepts/groups/)과 [Agones 상태 확인](https://agones.dev/site/docs/guides/health-checking/) | S6·S8. 명부와 세션의 수명을 분리하고 프로세스 생존, 신규 입장 준비, 진행 중인 정산을 별도 신호로 다룬다. | 기존 길드 DB와 새 그룹 시스템이 동시에 회원 권위를 갖지 않게 한다. 상태 확인 성공만으로 저장 완료를 판정하지 않는다. |

## 결과 기록과 종료 기준

실행별 기존 manifest, verification, CSV, 로그와 추적 자료의 위치·해시를 참조한다. 요약에는 작업 번호, 기준/후보 조건, 독립 실행 수, 최악 표본의 시각·역할, 정확성 차이, 비용 차이, 복귀 결과와 미검증 환경을 남긴다. 보관 시 [중앙 보관 규칙](../../Maintenance/Local_Archive_Policy.md)을 따른다.

- **채택** · 권위 결과와 필수 표현이 일치하고 비용 개선이 반복된다. 최고 사용량, 대기와 복구 비용을 포함해도 이점이 남는다.
- **조건부 채택** · 밀도·거리·장비별로 이점이 달라지는 경우다. 적용 범위와 기준 경로 복귀 조건을 함께 명시한다.
- **보류** · 표본 부족, 측정 누락, 원인 불분명, 실행 환경 부재 또는 허용 오차 미정이다. 필요한 다음 증거를 한 가지 이상 명시한다.
- **기각** · 일관성·가시성·권한·사용자 피드백을 잃거나 비용이 더 커진다. 기준 경로로 복귀하고 재현 입력과 최초 차이를 남긴다.
