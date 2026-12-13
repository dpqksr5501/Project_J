# Project J 대규모 오픈월드 통합 개선 계획

2026-12-13 · [P1 23건별 적용 결과, 목표 미달과 실행하지 못한 검증](../Reports/ProjectJ_Crowd_Balance_2026-12-13.md)에서 이후 변경을 확인한다. 아래 표는 최초 통과 조건을 유지한다.

2026-12-12 · UE 5.9 · 최초 조사와 설계 단계 · [구현·실측 결과와 남은 조건](../Reports/ProjectJ_MMO_Implementation_2026-12-12.md)

[판정 기준과 재현 절차](ProjectJ_MMO_Validation_2026-12-12.md) · [구현된 구조와 앞선 실측](../../Architecture/Runtime/MMO_Scale_2026-12-12.md) · [200명 표시 목표](ProjectJ_200_Player_Optimization_Plan_2026-10-15.md) · [현행 프로젝트 맥락](../../Overview/ProjectContext.md)

**첫 작업은 50명 전투에서 게임 스레드 시간이 늘어난 원인을 찾는 것이다.** [같은 공격 단계의 재분석](ProjectJ_MMO_Validation_2026-12-12.md#50명-측정-재해석)에서 몽타주가 없는 구간과 50명이 동시에 재생하는 구간의 게임 스레드 p95는 각각 9.57ms와 19.17ms였다. 후자의 전체 프레임 p95는 29.66ms다. 애니메이션, GAS, 판정, 물리, 연출과 측정 자체가 이 차이에 얼마나 기여했는지 분리해야 한다.

장기 목표는 하나의 연속된 대규모 월드다. 첫 검증 목표는 한 화면에서 본인 1명과 다른 캐릭터 199명의 품질을 유지하는 것이다. 화면 캐릭터 수, 실제 네트워크 연결 수, 활성 NPC 수, 복제 후보 수, 월드 전체 동시 접속 수를 따로 보고한다. **200명 전원 표시와 200개 실접속은 독립적인 검증 과제**다.

이 문서는 계획 수립 당시의 제안과 검증 기준을 보존한다. 조사 당시 기준은 프로토콜 21과 DB 022였다. 후속 구현에서 DB 023을 추가했다. 실제 구현 여부와 판정은 위 결과 문서를 기준으로 읽는다.

## 실행 순서

| 순서 | 지금 개발 PC에서 추진할 작업 | 다음 단계로 넘어갈 근거 |
|---|---|---|
| 1. 측정과 원인 분리 | 같은 배치에서 공격자 수, 역할, 시전 간격, 연출 부하를 한 번에 하나씩 바꾼다. | 같은 화면·공격 결과에서 차이가 나는 호출, 대기와 표본 수를 설명할 수 있다. |
| 2. 애니메이션과 병렬 처리 | A1–A6에서 실제 본 평가, 갱신 보호, 작업 대기, 물리, 캐시 비용을 분리한다. | 로컬 입력·동기화·노티파이·포즈 정확도가 유지되고 해당 비용이 반복해서 줄어든다. |
| 3. 전투와 연출 | C1–C4, V1–V4에서 명중 동등성 검사를 먼저 만들고 대량 처리와 연출 정책을 비교한다. | 동일 입력의 피해·상태·보상과 필수 경고가 일치한다. 선택 연출이 계속 밀리지 않는다. |
| 4. 화면과 콘텐츠 확장 | G1–G3, W1–W5에서 의상·NPC·혼합 직업·도시·월드 이동·UI를 추가한다. | 표시 수, 상주 메모리, 프레임 비용과 장시간 상태 회복을 함께 확인한다. |
| 5. 서버 연결과 장애 대응 | S1–S8의 로컬 다중 프로세스 시나리오를 별도 진행한다. 영역 이전과 경제 일관성은 앞 단계와 병행할 수 있다. | 권한 중복·영속 데이터 불일치가 없고 지원되는 배포 기능과 제한이 명확하다. |
| 6. 자원 확보 후 | 실제 다중 호스트, Cook·Linux Shipping, 장시간 부하·장애·복구와 운영 배포 | [환경별 검증 경계](ProjectJ_MMO_Validation_2026-12-12.md#환경별-검증-경계)를 충족한 결과만 운영 판단에 사용한다. |

P1은 상호작용 품질이나 서버 일관성에 직접 영향을 주거나 병목을 가리는 작업이다. P2는 콘텐츠와 인원이 늘 때 재검증할 작업이다. P3은 앞선 측정 결과로 채택 여부를 결정할 대안이다. 표의 구현 링크는 현재 조사 지점이고, 오른쪽 열은 후속 변경의 통과 조건이다.

## 1. 아키텍처와 병렬 처리

- **상태 소유권** · `Project_JCore`의 공통 값과 작업 계약, `Project_JGAS`의 능력·효과, `Project_JCharacter`의 캐릭터·표현, `Project_JMount`의 탑승, `Project_JMMO`의 공통 온라인 계약, `Project_J`의 월드·서버·화면 연결을 기준으로 한다. 기능을 옮기기 전 [모듈 의존성 검사](../../../Scripts/Validation/Validate-MMOArchitecture.py)와 실제 호출자를 함께 확인한다. 상위 모듈로 향하는 역참조와 동일 상태의 두 번째 작성자를 만들지 않는다.
- **실행 순서** · 게임 스레드가 프레임 또는 시뮬레이션 틱, 월드 세대, 대상 ID, 수정 번호를 붙인 읽기 전용 값을 만든다. 워커는 값만 계산한다. 적용 시 대상·세션·요청의 유효성을 다시 검사한다. 판정에 필요한 선행 작업만 해당 틱에 끝내고, 연출 후보는 만료 시 폐기한다. 취소, 재진입, 월드 종료, 객체 재사용 때에도 낡은 결과가 새 소유자에게 전달되지 않아야 한다.
- **데이터 배치** · [NPC 관찰자 배열](../../../Source/Project_JCharacter/Private/Optimization/Project_JNPCObserverSnapshot.cpp)과 [타깃 공간 스냅샷](../../../Source/Project_JCore/Private/Optimization/Project_JTargetSpatialSnapshot.cpp)을 기준으로 핫 루프에는 연속 좌표·반경·ID를 두고 에셋과 UObject는 분리한다. 빌드 비용까지 포함해 선형·셀 조회, 스칼라·SIMD, 개별·일괄 제출의 교차점을 찾는다. 관찰자 원점·시점·팀·반경 계약이 다른 시스템은 결과를 섞지 않는다.
- **동기화** · [UE Tasks의 선행 작업](https://dev.epicgames.com/documentation/en-us/unreal-engine/tasks-systems-in-unreal-engine)을 활용하되 실행 수, 작업 대기, 마지막 완료까지 걸린 시간, 적용 비용, 폐기율을 함께 본다. 과도한 소형 태스크, 중첩 병렬화, 프레임 끝 일괄 대기부터 찾는다. 렌더·오디오 작업이 밀리는지도 측정한다.
- **상태와 자원 수명** · 월드, 세션, 표현, 자산 임대의 소유자와 해제 시점을 분리한다. 공통 예산은 같은 정책을 강제하기보다 중요도와 마감 시각을 전달한다. 메모리, CPU 시간, GPU 시간, 오디오 보이스, 패킷 바이트의 실제 한도는 각 소비 경로가 결정한다. 급격한 품질 왕복을 막기 위해 복구 기준과 유지 시간을 둔다.

### 여러 시스템이 한 프레임을 함께 쓸 때

[현재 주민 전환](../../../Source/Project_JCharacter/Private/Mass/Project_JAmbientCrowdSubsystem.cpp#L563)은 직전 게임·렌더 스레드 시간으로 신규 전환 수를 조절한다. [장비·전투 표현](../../../Source/Project_JCharacter/Private/System/Project_JPresentationBudgetSubsystem.cpp)과 애니메이션, 스트리밍에는 각자의 실행 조건이 있다. 한 장면에서 각 관리자가 남은 시간을 따로 계산하면 같은 여유를 여러 차례 쓸 수 있다. 이 가설은 도시 진입과 전투 개시가 겹칠 때 먼저 확인한다.

| 우선순위 | 실행 규칙 | 경합 시 비교할 조치 |
|---|---|---|
| 이번 틱에 필요한 상태 | 입력, 이동 보정, 판정용 포즈·소켓, 권위 이벤트, 사용자에게 필요한 경고를 먼저 처리한다. | 필수 처리만으로 예산을 넘으면 세부 비용을 기록하고 원인 경로를 고친다. 누락으로 초과를 감추지 않는다. |
| 최신 상태가 필요한 표시 | 의상·장비·원거리 포즈·상태 UI는 대상과 버전별로 최신 요청을 남긴다. | 대기 나이와 실제 소요 시간으로 선택한다. 소수 대상만 계속 갱신되는지 확인한다. |
| 짧게 유효한 장식 | 반복 피격·원거리 잔상 등은 의미가 있는 시각까지만 허용한다. | 만료는 폐기하고 사유를 센다. 지속 효과의 시작·종료는 상태 복원 규칙을 적용한다. |

제안하는 비교 순서는 독립 정책 유지 → 프레임별 공통 비용 기록 → 병목이 확인된 소비자만 예산 조율이다. 같은 프레임의 요청·시작·완료·취소와 추정 대비 실제 비용을 수집한다. CPU 여유가 있어도 GPU가 포화되면 픽셀 비용이 큰 선택 연출부터 조절한다. GPU 측정을 위해 게임 스레드를 멈추지 않는다. 부하 해소 후에는 전환 수를 서서히 복구해 보류 작업이 한꺼번에 실행되지 않게 한다.

## 2. 애니메이션과 이동

[플레이어 UAF 작업 순서](../../Animation/Authoring/UAF_Presentation_Authoring.md)와 [로코모션 계약](../../Animation/Architecture/Player_Locomotion_Architecture.md)을 유지한다. 캐릭터 BP와 Master ABP는 상태·동기화·직업·탑승 레이어를 소유한다. UAF는 호환되는 평가를 담당한다. [UE 5.9 릴리스 노트](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-5-9-release-notes)는 UAF를 실험 기능으로 분류한다. 기존 ABP 경로와 전용 서버 동작을 보존한다.

| 작업 | 설계와 적용 위치 | 통과 조건 |
|---|---|---|
| A1 · P1 게임 스레드 수집 | [애니메이션 인스턴스](../../../Source/Project_JCharacter/Private/Animation/Project_JCharacterAnimInstance.Budget.cpp)와 [갱신 조정기](../../../Source/Project_JCharacter/Private/Components/Project_JAnimationUpdateCoordinatorComponent.cpp)에서 역할·거리·이동·전투 입력을 누가 몇 번 읽는지 센다. 동일 시점의 입력만 공유한다. | 화면당 수집 횟수와 시간이 감소하고 장비·탑승·빙의 전환 직후 낡은 입력이 없다. |
| A2 · P1 UAF·AnimGraph | [Epic의 애니메이션 최적화 지침](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-optimization-in-unreal-engine)에 따라 Event Graph, 스레드 안전 갱신, 평가, 완료 작업, 본 갱신, 물리 대기를 나눈다. 동일 빌드의 UAF 모드 0과 3을 비교한 뒤 필요한 노드만 조사한다. | 노드 호출당 시간과 전체 프레임을 모두 보고한다. 루트 모션, 발 고정, 조준, 몽타주 동기화와 비호환 자산 복귀가 유지된다. |
| A3 · P1 몽타주·노티파이 | [요구 수준 결정](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L271)에서 시간 진행, 실제 본 갱신, 전투 보호 사유를 각각 센다. [기존 예산 관리자](../../../Source/Project_JCharacter/Private/System/Project_JCharacterAnimationBudgetSubsystem.cpp)와 협력해 시각 전용 원격 작업을 분산한다. | 시작·중단·블렌드아웃·재생 속도 변경·시야 재진입에서 필수 노티파이 순서와 횟수가 같다. 라이브 소켓 판정에 필요한 포즈는 유지한다. |
| A4 · P1 Motion Matching·Trajectory | [준비된 궤적](../../../Source/Project_JCharacter/Private/Animation/Project_JPreparedAnimTrajectory.cpp), [지상 예측](../../../Source/Project_JCore/Public/Movement/Project_JGroundTrajectoryPrediction.h), [Mover](../../../Plugins/Mover/Source/Mover/Private/MoverComponent.cpp)의 중복 쿼리를 센다. 동일 프로필 상수와 불변 샘플만 공유하고 캐릭터별 자세·이전 선택·충돌 상태는 분리한다. | 캐시 적중·무효화와 메모리를 기록한다. 급반전, 착지, 비행, 재시뮬레이션에서 기준 궤적·선택·위상 오차를 비교한다. |
| A5 · P1 IK·리타게팅·천 | [망토 경량 경로](../../../Source/Project_JCharacter/Private/Components/Project_JAnimationUpdateCoordinatorComponent.Cloth.cpp), [품질 설정](../../../Config/DefaultScalability.ini#L145), [시각 정책](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimationQualityPolicy.h)을 대조한다. 실제로 선택된 경로와 보류 이유를 먼저 측정한다. 손·발 IK, 머리카락, 천을 독립적으로 비교한다. | 근접·관전·탑승·충돌·복귀 품질을 유지한다. 원거리 시뮬레이션을 멈출 때 완료 대기와 재활성화 첫 프레임의 튐이 함께 줄어든다. |
| A6 · P1 이동 예측 | [변경 워드 인코딩](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Private/ProjectJNPBlobWordDelta.inl)과 네이티브 예측을 독립 비교한다. 기준 상태 유실·재전송·순서 역전·소유자 변경을 포함한다. | 보정 거리, 입력 반응, 재시뮬레이션 틱 수, 패킷량과 인코딩 CPU를 함께 본다. 기준 상태가 없으면 완전한 상태로 복구한다. 프로토콜 호환 검증까지 기존 기본값을 유지한다. |

## 3. 동시 전투와 GAS

서버는 적중·피해·상태·비용·보상 순서를 소유하고 클라이언트는 입력 예측과 표현을 담당한다. 같은 틱의 여러 공격에서도 판정 결과가 먼저 확정된다. [Epic GAS의 효과와 Cue 구분](https://dev.epicgames.com/documentation/en-us/unreal-engine/understanding-the-unreal-engine-gameplay-ability-system)을 기준으로, 선택 연출을 줄여도 전투 상태가 달라지지 않게 한다.

| 작업 | 설계와 적용 위치 | 통과 조건 |
|---|---|---|
| C1 · P1 동시 스킬과 GAS | [ASC](../../../Source/Project_JGAS/Private/Project_JAbilitySystemComponent.cpp)에서 입력, 예측 키, 비용·쿨다운, 태그, GameplayEffect 적용과 제거, GameplayCue 전송, UI 통보를 분리 계측한다. 불변 정의 조회와 표현 통지만 묶는다. | 같은 입력에서 피해 순서, 중첩·면역·해제·사망, 자원 차감, 예측 실패 보정, 재진입 및 취소 결과가 같다. 권위 효과를 합산하거나 건너뛰지 않는다. |
| C2 · P1 광역 판정 | [지면 공격](../../../Source/Project_JCharacter/Private/Combat/Project_JGroundStrike.cpp#L218)은 오버랩 후 후보 전체를 정렬한다. [실제 판정](../../../Source/Project_JCharacter/Private/Components/Project_JCombatHitValidationComponent.cpp#L1550)은 적격 대상을 최대 수까지 채운다. 거리 키 사전 계산, 점진적 최소값 추출과 기존 정렬을 비교한다. | 앞 후보가 아군·가림·사망·기존 피해자인 경우에도 뒤의 적격 대상이 채워진다. 동률 순서, 접촉점, 부위 배율, 명중 집합이 기준과 일치한다. |
| C3 · P1 충돌과 병렬 계산 | [근접 궤적](../../../Source/Project_JCharacter/Private/Combat/Project_JMeleeTrajectory.cpp)과 [스윕](../../../Source/Project_JCharacter/Private/Combat/Project_JMeleeSweep.cpp)을 분리 계측한다. 같은 시뮬레이션 시점·충돌 채널·공간 수정 번호의 후보만 공유한다. 워커는 복사된 값의 기하 계산을 담당한다. | 후보 누락 없이 대형·다중 부위, 터널링, 고저차, 이동 플랫폼, 차폐, 지연 보정, 라이브 소켓과 베이크 경로를 재생한다. 과거 위치 질의에 현재 셀만 쓰지 않는다. |
| C4 · P2 투사체 | [기존 관리자](../../../Source/Project_JCharacter/Private/Combat/Project_JProjectileManagerSubsystem.cpp#L202)는 궤적 적분과 충돌 단계를 나눈다. [BP 진입점](../../../Source/Project_JCharacter/Public/Combat/Project_JProjectileManagerSubsystem.h#L65)을 포함해 실제 발사량부터 센다. 재사용 배열, 충돌 재검사 수와 선택형 비동기 스윕을 비교한다. | 즉시 명중·관통·동일 대상 재피격 간격·파괴·월드 종료에서 동등성을 확인한다. 한 틱 늦은 결과가 의미를 바꾸면 해당 스킬은 동기 경로에 남긴다. |

## 4. 이펙트와 오디오

**현재 두 가지 문제가 동시에 가능하다.** [일부 피격 Cue](../../../Source/Project_J/Audio/Project_JGameplayCue_BudgetedImpact.cpp#L39)는 [음향 그룹](../../../Source/Project_JCore/Private/Audio/Project_JCombatAudioBridge.cpp#L95)으로 즉시 표시 여부를 정한다. 일반 NPC도 조건에 따라 BossSFX로 분류된다. 반대로 [공유 대기열](../../../Source/Project_JCharacter/Private/System/Project_JPresentationBudgetSubsystem.cpp#L14)이 비어 있지 않으면 다른 플레이어의 순간 연출은 [프레임당 적용 한도 4건](../../../Source/Project_JCharacter/Public/System/Project_JPresentationBudgetSubsystem.h#L29)이 남아 있어도 거절될 수 있다. 이는 코드로 확인한 조건이며 실제 누락률은 아직 모른다.

| 작업 | 설계와 적용 위치 | 통과 조건 |
|---|---|---|
| V1 · P1 중요도 | 공격 경고·본인 피격, 주요 조우·파티, 주변 전투, 반복 장식으로 시각적 중요도를 구분한다. [캐릭터 연출](../../../Source/Project_JCharacter/Private/Components/Project_JCombatPresentationComponent.cpp#L512), [몬스터 접촉](../../../Source/Project_J/World/Project_JCombatContact.cpp), [회피](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNotify_DodgeWake.cpp)과 장비 생성에서 요청·수락·거절 사유와 대기 시간을 센다. | 경고는 별도 보호하고 대기 중인 장비와 장식 효과가 전투 피드백을 독점하지 않게 한다. 지난 순간 효과를 늦게 재생하지 않는다. 설정으로 숨긴 항목과 예산 거절을 구분한다. |
| V2 · P1 Niagara·GPU | [Effect Type과 인스턴스 제어](https://dev.epicgames.com/documentation/unreal-engine/scalability-and-best-practices-for-niagara?lang=en-US)를 먼저 조사한다. 근처의 같은 종류·재질·시간대인 장식성 피격만 [Niagara Data Channels](https://dev.epicgames.com/documentation/unreal-engine/niagara-data-channels-overview?lang=en-US)와 셀별 공유 시스템 후보로 삼는다. | 기존 생성, 풀 재사용, 공유 시스템의 생성 수·활성 수·GT·GPU·반투명 픽셀 비용을 따로 본다. 셀 이동, 대기 지연, 잘못된 경계 상자, 색·크기·방향 오염을 검사한다. |
| V3 · P1 지속 효과·타이밍 | [지속 오라](../../../Source/Project_JCharacter/Private/Combat/Project_JGameplayCue_PersistentAura.cpp#L85), 궤적, 바닥 접촉, 원격 보스 재생을 추적한다. 활성 수와 초당 생성 수를 별도로 관리한다. 늦게 도착한 자산은 공격 세대·서버 시각·배율·실제 접촉 여부로 판정한다. | 취소·사망·재장착·관전 전환·서버 이전에서 잔상·루프 음향·중복 타격 표시가 남지 않는다. 지속 효과는 현재 상태로 재구성하며 종료된 효과는 되살리지 않는다. |
| V4 · P1 오디오 | [일반 몬스터의 피격·사망음](../../../Source/Project_J/World/Project_JHuntMonster.cpp#L164)과 보스 일반 효과음은 [BossSFX 8개](../../../Source/Project_J/Audio/Project_JAudioBudgetSubsystem.cpp#L70)를 공유한다. UIAndBossWarning은 별도 8개다. [발소리와 표면 질의](../../../Source/Project_JCharacter/Private/System/Project_JFoleySubsystem.cpp)도 동시에 측정한다. | 그룹별 활성 컴포넌트·실제 재생·가상화·거절을 분리한다. [UE 동시 재생 정책](https://dev.epicgames.com/documentation/unreal-engine/sound-concurrency-reference-guide)과 이중 제한을 확인하고 필요한 그룹만 분리한다. 보스 경고·본인 접촉·접근성 표시를 보호한다. |

## 5. 화면·도시·자산·UI

| 작업 | 설계와 적용 위치 | 통과 조건 |
|---|---|---|
| G1 · P1 캐릭터 렌더링 | 같은 캐릭터 수에서 스켈레탈 메시, 모듈 의상, 장비, 머리카락, 스킨 캐시, 재질 슬롯, 그림자와 반사 비용을 나눈다. [기존 Nanite 비교](../Reports/ProjectJ_Character_Nanite_2026-10-24.md)와 호환 LOD를 재사용한다. | 카메라 회전·근접·투명 효과 겹침·야간·수풀 장면에서 CPU 제출, GPU 패스, 드로 콜, 메모리, 가시 수와 실루엣을 기록한다. 파츠 수와 드로 콜 수를 구분한다. |
| G2 · P2 원거리 군중 | [기존 주민 인스턴싱](../../../Source/Project_JCharacter/Private/Mass/Project_JAmbientCrowdSubsystem.cpp)에서 같은 메시·재질·클립의 비전투 주민부터 [UE 5.9 Mass 계층 애니메이션](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-5-9-release-notes)을 비교한다. 장비·개인화가 다른 플레이어는 별도 실험이다. | 거리 경계 왕복, 순간이동, 탑승과 피격에서 위상·그림자·소유권·애니메이션 복원이 정상이다. 대체 표현 실패 시 원래 캐릭터가 계속 보인다. |
| G3 · P2 NPC·AI·내비게이션 | [주민별 시선 탐색](../../../Source/Project_JCharacter/Private/Project_JResidentNPC.cpp#L62), [Mass 관찰자 순회](../../../Source/Project_JCharacter/Private/Mass/Project_JMassRepresentationSubsystem.cpp#L271), [NPC 판단](../../../Source/Project_JCharacter/Private/System/Project_JNPCDecisionSubsystem.cpp), [월드 이벤트 인덱스](../../../Source/Project_J/World/Project_JWorldEventRegistry.cpp#L125)의 원점과 갱신 간격을 구분한다. 군집 회피·경로 재요청·위협도·귀환도 추적한다. | 빈 도시, 입구 병목, 전투 전환, 경로 무효화에서 실제 등록 수, 탐색·시야 검사 수, 가장 오래 기다린 판단, 취소·재요청 수와 반응 지연을 비교한다. |
| W1 · P1 메모리·GC | [시각 자산 임대](../../../Source/Project_JCore/Private/System/Project_JVisualAssetSubsystem.cpp), 스크래치 배열, 타이머, 델리게이트, 풀, 스트리밍 핸들의 소유권을 추적한다. 반복 장착·해제, 사망·부활, UI 개폐, 서버 왕복을 묶는다. | [Memory Insights](https://dev.epicgames.com/documentation/unreal-engine/memory-insights-in-unreal-engine?lang=en-US)에서 동일 휴지 구간의 생존 할당, UObject 수, GC 정지 시간, CPU·GPU 상주량 추세를 본다. 의도한 풀·고수위 캐시와 계속 커지는 잔존 참조를 구분한다. |
| W2 · P1 오픈월드 | [비행 경로 셀 준비](../../../Source/Project_J/World/Project_JWorldStreamingComponent.cpp#L330)와 착지·텔레포트 준비를 재사용한다. 속도와 실제 셀 준비 지연으로 선행 거리를 조정하되 최대 거리·메모리·취소 조건을 둔다. [World Partition의 스트리밍 소스](https://dev.epicgames.com/documentation/en-us/unreal-engine/world-partition-in-unreal-engine), HLOD, 내비게이션·충돌 준비를 함께 본다. | 고속 직진·급반전·경계 왕복·순간이동에서 미준비 바닥 진입, 오래 남은 소스, 등록 폭주가 없다. 렌더 준비와 안전한 이동 가능 시점을 분리한다. |
| W3 · P2 PSO·비동기 로드 | [현재 설정](../../../Config/DefaultEngine.ini#L351)에 PSO 사전 준비가 있다. 첫 직업·장비·스킬·지역 진입을 따로 기록하고, 동기 로드·셰이더·파이프라인 준비·컴포넌트 등록을 분리한다. | [Epic PSO 검증](https://dev.epicgames.com/documentation/unreal-engine/pso-precaching-for-unreal-engine)에 따라 누락과 지연을 구분한다. 첫 사용 지연을 줄일 때 시작 시간·메모리 증가와 필수 연출 공백을 함께 검사한다. |
| W4 · P2 UI·HUD | [상태 효과 모델](../../../Source/Project_J/UI/Project_JStatusEffects.cpp#L115)의 0.25초 갱신 및 이벤트별 정렬을 분리한다. [HUD](../../../Source/Project_J/UI/Project_JPlayerHUDWidget.cpp#L610)의 보스·파티·타깃·미니맵·인벤토리·거래소 갱신을 계측한다. 변경된 행만 반영하고 같은 프레임의 시각 통보를 합친다. | [UMG 무효화](https://dev.epicgames.com/documentation/en-us/unreal-engine/optimization-guidelines-for-umg-in-unreal-engine)를 정적 영역에 한정한다. 중첩 효과의 갱신·취소·만료, 위젯 재생성, 대상 교체 때 누락과 중복 바인딩이 없다. |
| W5 · P2 대규모 콘텐츠 | [퀘스트 초기화와 정의 조회](../../../Source/Project_J/Game/Project_JQuestComponent.cpp#L162), [던전 초기 카탈로그](../../../Source/Project_J/World/Project_JDungeonInstanceSubsystem.cpp#L175), 직업·아이템·제작 정의의 초기 로드와 인덱스 재작성을 측정한다. 캐릭터마다 변하는 진행 상태와 읽기 전용 정의를 분리한다. | 기본 카탈로그, 확장 표본, 누락·중복 ID, 정의 버전 변경, 로컬 테스트 오버라이드, 최초 접속·채널 이동을 비교한다. BP·소프트 참조·AssetManager·Cook 경로를 확인해 제작 자산을 보존한다. |

## 6. 서버와 온라인 시스템

[현행 영역 이전](../../../Infra/deploy/agones/region-routing.md)은 고정 사각형, 예약 티켓, 기존 권한 회수, 새 연결, 도착 세션 확정 순서다. 같은 지도 왕복에 성공했지만 전투·탑승 중에는 이전을 제한한다. **서버 권한 이동과 클라이언트의 연결 연속성은 각각 구현하고 검증해야 한다.**

| 작업 | 로컬 설계·실험 | 통과 조건과 남은 한계 |
|---|---|---|
| S1 · P1 심리스 연결 | [현재 이전 코드](../../../Source/Project_J/Game/Project_JGameModeRegions.cpp#L133)를 대조군으로 둔다. 안정된 접속 지점과 내부 워커 전환, 또는 잠시 두 연결을 유지하고 전환하는 방식을 동일한 조건으로 비교한다. UE의 연결별 NetRefHandle·복제 기준·소유자 RPC·예측 재생을 함께 설계한다. | 연결 종료, 맵 재로드, 조종권 공백, 화면 끊김과 입력 누락을 각각 기록한다. 주소만 고정해도 Unreal 복제 상태는 자동 이전되지 않는다. 실패 시 기존 티켓 재접속 경로로 복구한다. |
| S2 · P1 경계 시야·전투 | [영역 소유권](../../../Infra/migrations/021_world_regions.sql)에 인접 영역의 읽기 전용 복제본을 추가하는 설계다. 대상 서버만 피해를 확정하고 공격 서버는 입력·기하·시점 증거를 보낸다. AI 추격, 투사체와 파티는 개별 소유자 및 이동 순서를 정한다. | 두 영역에서 동시에 보이더라도 권위 작성자는 한 곳이다. 세션·영역 세대가 지난 명령은 폐기한다. 경계 왕복, 동시 사망, 취소와 재전송 때 피해·보상·AI가 중복되지 않는다. |
| S3 · P1 동적 분할 | 신규 입장을 처리하는 대기열과 시뮬레이션 영역 크기를 분리한다. 활성 인구, 월드 틱, 복제 쌍·바이트, AI 비용, 경계 간 통신과 이전 비용으로 가상 셀 배치를 오프라인 재생한다. | 잠깐의 혼잡에는 분할하지 않는다. 최소 유지 시간, 복구 임계값, 동시 이전 상한과 되돌리기를 둔다. 단일 보스에 모두 몰려 경계 비용이 더 큰 경우에는 분할을 보류한다. 현재 활성 배치 수정 금지는 유지한다. |
| S4 · P1 AOI·부하 제어 | [Iris 군중](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp), [PlayerState](../../../Source/Project_J/Network/Project_JPlayerStateAudienceFilter.cpp), [피격 수신자](../../../Source/Project_J/Network/Project_JIpNetDriver.cpp#L56), [서버 부하 단계](../../../Source/Project_JCore/Private/Optimization/Project_JServerLoadGovernorSubsystem.cpp)를 연동 검증한다. 연결마다 필수 상태, 시각적 우선순위, 오래 대기한 변경분을 나눠 계측한다. | 단일 셀 밀집, 파티·길드·보스 예외, Pawn 교체, 늦은 입장, 지연·손실·재접속에서 필수 상태가 밀리거나 사적 상태가 노출되지 않는다. 선택 연출의 강등·복귀를 확인한다. 8개 연결만으로 주변 32명 초과 경로를 검증할 수 없다. |
| S5 · P1 세션·장애 복구 | [현재 체크포인트](../../../Source/Project_J/Game/Project_JGameModeRegions.cpp#L115)는 영역 내 표본을 메모리에 두고 이탈 시 비동기로 보낸다. 전송 결과를 추적하고 마지막 확인 위치의 시각·실패 수를 남기는 설계부터 한다. 위치 변화가 있는 세션만 나눠 저장하는 안을 비교한다. | 허용할 위치 손실 시간·거리는 미정이다. 접속·드레인·워커 상실 시 마지막 DB 확정점에서 복구하고 오래된 저장이 새 캐릭터 위치를 덮지 않는다. 경제 영수증과 위치 저장은 다른 복구 규칙을 쓴다. |
| S6 · P2 소셜·채팅 | [온라인 회원과 그룹](../../../Source/Project_J/Social/Project_JSocialSubsystem.cpp), [중계](../../../Source/Project_J/Social/Project_JChatRoutingSubsystem.cpp), [DB 전달](../../../Infra/migrations/022_market_and_chat.sql)을 연결한다. 영속 길드 회원·등급은 DB가 소유하고 파티는 별도 ID·버전·리더 이양·재접속 정책을 둔다. 현재 로컬 파티 이름은 서버 간 키로 쓰지 않는다. | 실제 두 워커에서 초대·가입·탈퇴·차단·강퇴·리더 종료·채널 이전 경합을 시험한다. 중계가 0.25초당 최대 32건을 읽고 전송 중 16건·유효시간 5초의 제약이 있다. 거절·지연·만료를 기록하고 누락 가능한 채팅 큐를 보상에 쓰지 않는다. |
| S7 · P1 경제·DB | [온라인 상태와 Outbox](../../../Source/Project_J/Backend/Project_JOnlineWorldSubsystem.cpp), [거래 UI](../../../Source/Project_J/UI/Project_JPlayerHUDWidget.Market.cpp), [조회 SQL](../../../Infra/migrations/022_market_and_chat.sql)을 프로필·보상·사냥·제작·길드 창고·우편까지 따라간다. 동시 구매·인출, 같은 키 재시도, 첫 요청 지연, 락 순서, DB 재시작과 캐시 편향을 비교한다. | 통화·수수료·물품 보존, 작업 ID별 영수증, 단일 보상, 재로그인 후 동일 잔액이 우선이다. 잠금 대기·보존 기간·쓰기량·인덱스 크기를 확인하고 감사 로그나 만료 이력부터 분할 후보로 검토한다. |
| S8 · P1 부하·운영 준비 | [분리 시험](../../../Scripts/Validation/Run-SplitHostCohort.ps1)과 [네이티브 백엔드 시험](../../../Infra/scripts/test-local-native-backend.ps1)에 장시간 유지·재접속 폭주·워커 중단·복구 시나리오를 설계한다. [서버 상태·지표](../../../Source/Project_J/Backend/Project_JServerMetricsSubsystem.cpp)로 임대, Outbox 최고 대기 시간, 메모리, DB, 트래픽을 대조한다. | 현재 역할별 로그·CSV·해시를 재사용한다. 같은 머신에서의 반복, 같은 프로세스를 유지한 장시간 시험, 실제 분리 호스트 시험을 구분한다. 준비 상태 악화 시 신규 입장만 닫고 기존 정산·저장 종료를 확인한다. |

### 200명 표시 목표와 복제 상한을 함께 검증하는 방법

[Iris 군중 필터](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp#L32)의 기본 상한은 예외를 제외한 원격 액터 60개다. [필터 설정과 부하 단계](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp#L307)에 따라 실효값이 바뀐다. 이 상한은 화면 인원 한도와 다른 값이다. 한 연결에 예외가 없는 199명이 모두 필요할 때, 이 경로만으로 모두의 표시 상태가 계속 갱신된다는 근거는 없다. **G1·G2와 S4의 공동 통과 조건**으로 둔다.

1. 한 화면의 기준 대상 199개에 안정적인 시험 ID를 붙인다. 서버 후보 → 필터 통과와 예외 → 실제 전송 → 클라이언트 수신 → 표시 → 마지막 갱신 나이를 같은 ID로 잇는다. 범위 밖, 가림, 상한 탈락, 대역폭 지연, 자산 미준비를 구분한다.
2. 격리 시험에서 현행 상한, 인원 전부를 허용한 기준 경로, 중요도에 따라 **갱신 빈도**를 낮춘 경로를 비교한다. 본인·근접 상호작용·공격 위협은 우선하고 장시간 미갱신 대상의 우선순위를 높인다. 최대 대역폭과 클라이언트 생성 폭주를 함께 측정한다.
3. 그래도 전원 표시가 어려우면 원거리 비상호작용 대상만 위치·방향·동작 위상·외형 버전 등 공개 정보로 표현하는 방식을 검토한다. 근접 시 정식 상태가 준비된 뒤 같은 ID의 표현을 넘긴다. 이 경로에 판정·충돌·사적 정보의 권한을 주지 않는다. 퇴장·재입장, 순간이동, 표적 변경 중 중복·공백·과거 위치 잔상이 없어야 한다.
4. 목표 인원을 숨기거나 실제 소유자·피격 정보가 빠지면 실패다. 전원 표시를 만족해도 입력 반응·네트워크 비용·프레임 목표를 별도로 통과해야 한다. 신규 전송 형식은 버전 협상과 구형 경로 복귀를 정한 뒤 검토한다.

### 영역 이전의 결정 순서

1. 출발 워커가 캐릭터·세션·영역 세대와 마지막 처리 입력 번호를 고정한다. 목적지는 정원과 장면 준비를 확인하고 읽기 전용 상태로 시작한다. 복제 범위는 이동 속도, 갱신 지연과 스킬의 유효 범위를 고려한다. 긴 투사체는 별도 전달 경로를 둔다.
2. HP·자원, 버프·쿨다운의 남은 시간, 장착·탑승 관계, 현재 스킬과 이미 처리한 타격, AI의 표적·위협도·귀환 기준을 구분한다. 에셋이나 프로세스 포인터는 넘기지 않는다. 입력 순서와 공통 시간 기준을 맞춘다.
3. 이전 ID와 예상 세대를 대조해 권위 전환을 한 번만 확정한다. 새 워커는 확정 전에 쓰지 않는다. 이전 워커는 확정 후 입력·피해·정산을 새로 쓰지 않는다. 늦게 도착한 유효 보상은 기존 영수증과 발생 시각 규칙에 따른다.
4. 확정 전 실패는 예약 취소와 출발 측 복귀, 확정 후 실패는 새 소유자 조회와 복구로 나눈다. 확정 여부가 불명확하면 먼저 기록을 조회한다. 어느 쪽도 임의로 두 번째 권한을 만들지 않는다. 정상·시간 초과·재전송·프로세스 상실·반대 방향 동시 통과를 모두 시험한다.

### 서버 자원 없이 준비할 배포 연결

- [영역 Compose](../../../Infra/deploy/compose.regions.yaml)와 [Agones 예시](../../../Infra/deploy/agones/fleet-zone-server.yaml)는 역할별로 확인한다. [던전 요청](../../../Source/Project_J/Network/Project_JMMOClientBridgeComponent.cpp#L292)과 [워커 폴링](../../../Source/Project_J/World/Project_JDungeonInstanceSubsystem.cpp#L405)은 별도 `PROJECT_J_DUNGEON_TICKET_KEY`를 확인한다. 현재 두 예시에는 그 이름이 없다. 던전을 제공할 때만 요청 서버와 던전 워커 양쪽에 같은 던전용 비밀값을 배포 시스템에서 주입하도록 계획한다. 인계용 키와 구분하고 저장소·로그·클라이언트에 값을 남기지 않는다.
- 영역 전용, 던전 지원, 채팅 중계, 거래 지원의 조합별로 필요한 환경 변수 이름, 공개 엔드포인트, DB 마이그레이션, 프로토콜, 영속 볼륨과 준비 상태를 검사한다. 지원하지 않는 조합은 로그인 전 또는 UI에서 명확하게 표시한다.
- 실제 장비에서만 확인되는 물리 네트워크 분리, 소스 엔진의 Linux Shipping, Cook·패키지 실행, 컨테이너 신호 전달과 운영 배포는 이번 실행 대상에서 제외한다.

## 7. 기존 아홉 경로의 회귀 기준

[기존 구현과 측정 기록](../../Architecture/Runtime/MMO_Scale_2026-12-12.md) 및 [SQL 회귀 검사](../../../Infra/scripts/check-mmo-commands.mjs)를 출발점으로 삼는다. 가운데 열은 현재 근거가 있는 범위다. 마지막 열은 후속 변경마다 다시 확인할 조건이다. 한 번 통과한 사례로 상시 보장 범위를 넓히지 않는다.

| 원래 순서·연결 과제 | 현재 근거 | 추가로 깨뜨려 볼 조건과 기대 결과 |
|---|---|---|
| 1. 세션 보상 · S2·S5·S7 | 018은 세션 종료 시각과 사건 시각을 구분한다. 기존 키는 영수증부터 조회한다. | 종료 직전·경계·직후, 초 단위 구형 기록과 시계 편차, 응답 유실 후 재시도를 조합한다. 확인된 정상 지연 건은 한 번 반영하고 종료 후 새 사건은 거부한다. |
| 2. 채널 정원 · S1·S3·S8 | 019에서 티켓 소진과 점유 전환을 묶고 보고 순번을 검사한다. 정원 1의 두 번째 요청이 대기한 사례가 있다. | 같은 슬롯 경합, 뒤늦은 하트비트, 티켓 만료, 이전 취소·재입장·드레인 후 정원 초과와 이중 예약이 없고 빈자리가 다시 열린다. |
| 3. Iris·PlayerState · S4 | 필터 패스 내 선택 재사용 및 소규모 실제 연결의 Pawn 교체 기록이 있다. | 셀 경계·거리 동률·관전·부활·파티 변경을 매 틱 재생한다. 기준 집합과 비교하고 Pawn 부재 시 예외, 소유자 전용 필드와 하위 객체의 접근 범위도 확인한다. |
| 4. 사냥·퀘스트 DB · S7·W5 | 공용 변경 함수로 XP와 진행을 함께 쓰고 최종 스냅샷과 영수증을 한 번 만든다. | 다중 퀘스트 진행, 가방 부족, 중간 실패와 중복 명령에서 커밋 수, 반환 스냅샷과 재로그인 결과가 일치한다. |
| 5. NPC 결과 · G3 | 일괄 제출·결과 소유권 이전, 미결 64건과 한 번에 최대 32건의 처리가 있다. 1ms는 다음 작업 시작 판단 기준이다. | 몰림·취소·재진입·재빙의에서 각 유효 요청은 한 번만 적용한다. 대기열의 최고 나이와 적용 시간까지 보고하며 먼 NPC가 계속 밀리는지 확인한다. |
| 6. 채팅 대상 · S6 | 회원·그룹 명부와 32명 이상 근거리 인덱스, 전송 직전 재검사가 있다. | 31·32·33명, 거리 35m 안팎, 같은 프레임 이동·탈퇴·차단, 재접속에서 순회 기준과 수신자가 같다. 만료와 전송 실패를 구분한다. |
| 7. 서버 부하 소비 · S4·G3·V1 | 군중 상한, 먼 비전투 NPC 주기, 일부 피격 연출의 주변 수신자가 부하 단계에 연결됐다. | 단계 상승과 복귀 시 각 소비 경로가 실제로 처리한 수를 확인한다. 시각 연출 축소로 판정·보상·신규 입장 처리까지 바뀌지 않게 한다. |
| 8. VFX·음향·보스 · A3·V1–V4 | 보스의 늦은 로드에 시각과 배율을 검사하고 일부 바닥 연출은 접촉 조건을 공유한다. | 접촉 전 취소, 비접촉, 속도 변경, 자산 지연, 보스 교체에서 이전 공격의 소리·표시가 재생되지 않는다. 실제 오디오 출력과 화면을 함께 확인한다. |
| 9. 온라인 기능 · S6–S8·W4 | 거래소·길드 창고·우편 연결, 소유자별 지원 표시와 일부 서버 간 중계가 있다. | 미지원·일시 중단·재연결·권한 변경을 구분한다. UI 표시와 서버 재검증이 일치하고 거래 수수료·일일 인출 한도·우편 수령이 재시도에도 보존된다. |

## 8. 구조를 크게 바꿀 때의 판단 기준

| 대안 | 적용을 검토할 증거 | 보존할 경로와 철회 조건 |
|---|---|---|
| 연속 배열·SIMD·배치 | 수집·변환·결과 회수까지 더해 저밀도부터 대규모까지 손익분기점을 측정한다. | 작은 입력용 직렬 경로와 동일 결과 검사를 둔다. 정렬·경계 오차가 실제 판정을 바꾸면 보류한다. |
| 락 없는 큐 | 잠금 대기가 주된 비용이고 단일 생산자·소비자 등 소유권과 종료 순서가 확정된 곳만 비교한다. | 먼저 배치와 소유권 이전으로 공유를 줄인다. 취소·메모리 회수·포화 시 정확성을 증명할 수 없으면 현행 동기화를 유지한다. |
| 전체 ECS 전환 | Mass 주민처럼 같은 연산을 반복하는 집단에서 먼저 비용과 표현 전환을 입증한다. | 플레이어·GAS·BP·복제의 상태 중복, 제작 도구 손실과 이관 비용을 포함한다. 전면 전환은 P3으로 보류한다. |
| 별도 스케줄러 | UE Tasks 의존성 정리와 일감 크기 조정 이후에도 스케줄링 자체가 주요 병목인 경우다. | 렌더·물리·오디오와의 자원 경합, 디버깅·종료 비용을 포함한다. 엔진 전역 교체는 보류한다. |
| 학습형 모션 선택·GPU 군중 | 검색 데이터 크기나 본 갱신·제출이 한계를 만든다는 반복 측정이 있어야 한다. | 학습 데이터 권리, 직업 전환 품질과 유지 비용을 확인한다. GPU 대체는 비전투군부터 적용하고 개별 판정 포즈와 원본 경로를 남긴다. |

작업별 대조군, 환경별 실행 순서, 실패 판정과 채택 근거는 [검증 설계와 기술 조사](ProjectJ_MMO_Validation_2026-12-12.md)에 정리했다. 각 작업은 기준 결과, 변경 후보, 동등성 검사, 반복 측정, 복귀 시험을 함께 검토한 뒤 개별 채택한다.
