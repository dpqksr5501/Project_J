# 200인 전투와 영역·소셜 후속 검증 · 2026-12-13

뒤이어 [지상 공격 재검증과 P1 변경](ProjectJ_MMO_P1_2026-12-13.md)에서 테스트 바닥, 원격 시각 포즈, 실행 중 경계 이동과 얕은 체류를 변경했다. 아래는 변경 전 기록이다.

[전체 계획](../Planning/ProjectJ_MMO_Architecture_Plan_2026-12-12.md)과 [직전 결과](ProjectJ_MMO_Combat_Followup_2026-12-12.md)에 이어 사용자가 정리한 `123.md`의 12개 우선순위와 `34.md`의 미완료 조건을 대조했다. 이전 보고서의 수치는 당시 실행에 한정된다. 현재 실행은 Windows UE 5.9 Development Editor 기반이며 Cook·배포·운영 데이터 변경을 수행하지 않았다.

## 이번 판정

- 두 소켓으로 200개 캐릭터를 그리는 시험에서 한 클라이언트가 조종하는 캐릭터는 한 개다. 나머지 199개는 다른 클라이언트 하나와 서버 AI 198개다. 단독 실행의 200개 로컬 권위 캐릭터와 구분한다.
- 운영 설정에서는 Iris 인원 제한과 부하 제어가 먼저 작동했다. `MMO1213Ground01`의 준비 단계에서 캐릭터 43개와 PlayerState 200개를 관찰했다. 기본 60에 Yellow 배율 0.7을 적용한 42개와 자기 캐릭터 한 개에 부합한다. PlayerState의 더 넓은 노출은 생성·소유권 증명과 폴백 사유를 먼저 분석해야 한다. 이 결과로 인벤토리 유출이나 모든 연결의 정상 필터 동작을 추정할 수 없다.
- 200개 전원 렌더링 부하 시험에서만 `-RenderedFullRoster`로 시험 서버의 `ProjectJ.Net.MaxVisibleRemoteActors=0`을 지정한다. 다른 필터와 부하 제어, 운영 INI는 유지한다. 500,000 B/s와 일반 패킷 상한 16도 관찰용 조건이다. 실제 200접속에서 이 상한을 단순 곱하면 초당 약 100MB의 전송 예산이다. 실제 사용량이나 운영 권장값으로 해석하지 않는다.

## 실행 증거와 원인 구분

[네트워크 실행기](../../../Scripts/Validation/Measure-Network.ps1)는 전용 서버·두 클라이언트의 세 프로세스를 사용한다. 처음에는 상대를 확인해야 하는 시작 단계에서 두 캐릭터를 200m 떨어뜨려 한쪽 액터가 비어 있었다. 80m 관측용 NPC 군집과 150m 캐릭터 범위를 동시에 만족하도록 Entry에서 간격을 100m로 정리하자 다섯 단계가 모두 통과했다. [실제 필터](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp)의 기본값은 유지했다.

[입력](../../../Source/Project_J/Testing/Project_JNetworkLoadFixture.Rendered.inl)은 각 실제 소유자와 서버 AI가 실행한다. 원격 역할을 강제하지 않는다. 지상 공격은 두 소유자의 이동 열을 AI와 분리하고 세 번 왕복 후 착지할 시간을 둔다. [관찰 코드](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp)는 한 명이라도 공격 중 지면을 벗어나면 실패 처리한다. 지상 공격은 짧아서 첫 2초를 버리는 일반 안정 구간과 별도로 동시 재생 구간을 검증한다.

| 실행 | 관측 | 판정 |
|---|---|---|
| MMO1213RoleBaseline | 기존 시작 배치에서 상대 액터 참조 누락 | 1단계 시간 초과 |
| MMO1213Ground01 | 5단계 통과 후 43개 캐릭터 관찰 | 전원 표시 전제 불충족 |
| MMO1213GroundFull | 지상 동시 2프레임, 공중인 캐릭터가 있던 공격 27프레임 | 지상 전투 불합격 |
| MMO1213GroundLanes | 점프 종료 시 200개 Walking, 공격 중 최대 197개 동시 재생, 비접지 9프레임 | 착지 구간만 개선 |
| MMO1213GroundEnvelope | 500,000 B/s 요청, 100,000 B/s 협상, 최대 198개 재생 | 드라이버 상한 불일치 |
| MMO1213GroundDriver | 양측 500,000 B/s, 지상 동시 8프레임, 비접지 8프레임 | 지상 전투 불합격. 실행 중 도구 테스트 파일 추가로 출처 검사도 실패 |
| MMO1213GroundEvidence | 소스·에셋 불변, 지상 동시 6프레임, 비접지 9프레임, 첫 관찰은 소유자 | 지상 전투 불합격, 44단계 시간 초과 |

시간 표본은 [수신 검증기](../../../Scripts/Validation/Validate-MoverBufferCapture.py)로 점프 단계에 선택된 원격 3개의 같은 프로세스 시계를 비교했다. 마지막 디코딩 이후 경과 시간은 첫 수신 이후의 표본에만 정의한다. 미수신 시간, 패킷 손실률, 서버 명중 후 이용자까지의 지연은 이 지표에 포함되지 않는다. 반복 관측한 같은 일련번호는 경과 시간에 반영하고 수신 간격 통계에는 한 번만 반영한다. [Epic의 Iris 우선순위](https://dev.epicgames.com/documentation/en-us/unreal-engine/iris-prioritization-in-unreal-engine)에서 설명하는 우선순위 누적과 실제 수신 시점은 따로 검증해야 한다.

| 지상 시험 | 마지막 디코딩 이후 시간 p95 범위 | 가장 긴 관측 디코딩 간격 | 250ms 초과 표본 |
|---|---:|---:|---:|
| GroundLanes | 682~698ms | 829ms | 954 / 1,514 |
| GroundEnvelope | 696~698ms | 796ms | 967 / 1,567 |
| GroundDriver | 136~157ms | 185ms | 0 / 1,292 |
| GroundEvidence | 137~155ms | 241ms | 0 / 1,380 |

동일한 수집 절차에서 일부 액터 ID와 실행 시점이 바뀐다. 마지막 세 실행은 패킷 상한 16과 Iris CSV를 사용했다. GroundDriver 실행 중 추가된 파일은 `Scripts/Tests/test_mover_crowd_evidence.py` 한 개이며 바이너리 해시는 동일했다. 실패한 표본의 용도는 원인 진단으로 제한한다. 처음에는 엔진 상위 클래스에만 전송 상한을 요청해 [전용 서버의 구체 드라이버 설정](../../../Config/DedicatedServerEngine.ini)이 우선했다. 실행기가 해당 클래스의 설정도 같은 값으로 요청하고 각 서버 연결과 양쪽 클라이언트의 협상값 및 선택한 연결의 시작·종료 상태를 검사한다.

지상 시험은 점프 종료 시점에 관찰한 200명 전원이 Walking이었어도 GroundEvidence에서 공격 단계 0.727484초에 관찰자 소유 캐릭터가 처음 Falling으로 기록됐다. actor 0, role 2, 시뮬레이션 프레임 7422, 시각 63,452ms, 높이 198.15cm, 수직 속도 0cm/s였다. 마지막 원격 디코딩 이후 250ms를 넘긴 표본이 세 관찰 대상에서 없었는데도 재현됐다. 이 세 원격 스트림은 소유자 자신의 보정 이력을 나타내지 않는다. 첫 비접지 시점 이후 44단계 실패로 이어졌으며 원인은 아직 확정되지 않았다. 같은 공격의 양측 Mover 입력 번호·바닥 접촉·루트 모션 종료 및 보정 시점을 함께 기록해야 한다. 낙하를 무시하거나 강제로 Walking 상태를 덮는 변경은 적용하지 않았다.

GroundEvidence의 원본에서 전원 동시 재생이 처음 관측된 시각은 공격 단계 0.487868초다. 비접지는 그보다 0.239616초 뒤 시작됐고 해당 9개 프레임에 매번 한 캐릭터씩 비접지 상태였다. 첫 프레임의 대상만 식별했다. 마지막 점프 단계의 관찰자 이동 모드는 Walking이었다.

GroundLanes·GroundEnvelope·GroundDriver·GroundEvidence에서 로컬 공격 상태 진입 후 약 0.70~0.73초 뒤에 `NS_CombatTrail` 컴파일 로그가 반복됐다. 요청부터 완료까지 약 51~57ms였다. GroundEvidence에서 첫 비접지와 같은 로그 프레임 516에 기록됐다. 이 값은 게임 스레드 정지 시간이나 비접지 원인을 입증하지 않는다. 처음 사용한 효과와 같은 세션의 재사용을 구분하고, 동일 공격 입력의 서버·소유자 이동 및 효과 로딩 구간을 비교할 필요가 있다.

`--diagnose-observer`는 명부 크기, 역할, 실행 파일·소스·에셋 불변 조건이 맞는 지상 실행에서만 표준 출력으로 진단한다. 실패한 결과를 성능 통계에 넣을 수 없다. 이전 형식에서 계측하지 않은 비접지 프레임은 null로 남긴다. GroundDriver는 출처 검사 실패로 이 도구에서 제외했다.

## 200개 캐릭터를 모두 그릴 때

전용 서버와 로컬 클라이언트 두 개를 같은 개발 PC에서 실행했다. 관찰 화면은 1280×720 D3D12 오프스크린이며 네트워크 시험은 음향을 껐다. 캡처 요청 프레임과 그 뒤 두 프레임은 제외했다. 전투는 200개가 동시에 몽타주를 재생한 프레임으로 제한했다. 수치는 ms이고 두 값은 중앙값 / p95다. 렌더·GPU·게임 스레드는 서로 겹치며 계측 시점도 달라 합산하지 않는다.

| 실행과 동작 | 표본 | 프레임 | 게임 스레드 | GPU | 33.33ms 초과 |
|---|---:|---:|---:|---:|---:|
| MMO1213RDriver 대기 | 527 | 12.31 / 13.93 | 7.67 / 8.72 | 5.08 / 9.27 | 0 |
| 같은 실행 이동 | 398 | 17.10 / 20.54 | 11.23 / 13.20 | 5.15 / 5.31 | 0 |
| 같은 실행 공중 공격 | 92 | 41.97 / 53.95 | 39.13 / 49.30 | 11.86 / 12.96 | 92 |
| MMO1213REarly 공중 공격 | 80 | 47.76 / 62.92 | 36.18 / 46.83 | 12.25 / 13.54 | 80 |
| MMO1213Audio 단독 실행 지상 공격 | 19 | 51.02 / 72.55 | 43.67 / 67.61 | 9.86 / 12.92 | 18 |

- 두 네트워크 실행은 역할·명부·소스·에셋 검사를 통과했다. 공격 중 판정용 포즈 한 개, 원격 시각 포즈 199개가 보였다. RDriver에서 이동과 공격의 그래프 평가 개수 중앙값은 13개와 200개, 게임 스레드의 궤적 처리 중앙값은 0.18ms와 2.66ms였다. 먼저 원격 포즈 평가 개수와 완료 대기를 줄일 가치가 크다. 두 값의 차이 전부를 궤적이나 특정 함수 탓으로 돌릴 수는 없다.
- REarly는 같은 부하에서 최근 그려진 파츠를 보고 숨은 원본 메시의 포즈 처리를 앞당긴 실험이다. 렌더 스레드 중앙값이 9.10ms에서 8.43ms로, 궤적 처리 중앙값이 2.66ms에서 2.48ms로 줄었지만 프레임 시간은 늘었다. 각 조건 한 번의 결과로 효과를 단정하지 않고 `Project_J.Anim.EarlyRenderedLeaders=0`을 기본으로 뒀다. RDriver는 실험 코드 추가 전 측정이다. 두 실행에서 세 원격 대상의 수신 경과 시간 p95는 각각 155~165ms, 151~163ms였다.
- Audio는 WASAPI 48kHz 스테레오로 200개 로컬 권위 캐릭터를 동작시켰다. 비접지 공격은 0건이다. 역할과 스킬이 다른 실행이라 위 표에서 음향 자체의 추가 비용을 계산할 수 없다. 표본 19개의 p95는 최대값이다.
- MMO1213MassVerified에서 관찰자 한 명과 원거리 비전투 NPC 200개를 분리했다. 각 단계 시작 2초를 제외하면 2~6단계의 인스턴스 수는 0 → 200 → 0 → 200 → 0이었다. 각 단계의 표본은 162, 181, 157, 243, 200개다. 이 검사는 전환·복귀의 증거다. 전투 캐릭터의 GPU 비용이나 시각적 동등성은 비교하지 않았다.
- [Epic의 애니메이션 예산 할당기](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-budget-allocator-in-unreal-engine)에서 중요도와 갱신 빈도를 연동하는 접근을, [ozz-animation의 샘플링 구현](https://github.com/guillaumeblanc/ozz-animation/blob/master/src/animation/runtime/sampling_job.cc)에서 평가용 저장 공간의 수명을 참고했다. 캐릭터 간 상태를 섞지 않고 같은 프록시의 소비가 끝난 샘플 배열만 재사용한다.

## 12개 영역의 구현과 남은 조건

| 번호 | 이번 변경 또는 확인 | 아직 충족하지 못한 조건 |
|---|---|---|
| 1. 역할 분리 | 두 소켓의 실제 Iris 통신, 권위와 관찰자 명부 및 렌더 프레임별 역할을 [검증하고 집계](../../../Scripts/Validation/Summarize-MoverCrowd.py)한다. 누락·시간 역행·출처 변경·잘못된 역할을 거부한다. | 200개 독립 소켓, 별도 하드웨어와 실제 회선 |
| 2. 공격 포즈·병렬화 | [메시의 요구 소유권](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp)을 소켓 판정, 원격 시각 포즈, 몽타주 시계로 구분했다. 명시적 판정 요청이 최우선이며 로컬 IK와 노티파이, 블렌드 종료 조건은 유지한다. [이전 평가 버퍼](../../../Source/Project_JCharacter/Private/Animation/Project_JCharacterAnimInstanceProxy.cpp)의 샘플 용량만 재사용한다. | 포즈 요구 구분 자체가 평가 생략을 의미하지 않는다. 200인 공격 시 200개 그래프 평가가 여전히 관찰된다. 복귀 포즈·공격 예고·직접 교전 품질을 비교한 뒤 원거리만 추가 단계화할 수 있다. |
| 3. 모듈형 메시 | 기본 비활성인 실험에서 최근 그린 파츠가 있으면 숨은 원본 메시의 오프스크린 판정을 기다리지 않고 전신 포즈를 처리한다. 기존 고비용 공유 바운드 실험은 기본으로 켜지 않았다. | 장비 조합별 통합 메시·섹션과 머티리얼 감소, 그림자·모발, 모든 장비와 자세에서 안전한 바운드. [Epic의 모듈형 캐릭터 문서](https://dev.epicgames.com/documentation/unreal-engine/working-with-modular-characters-in-unreal-engine)상 Leader Pose도 파츠별 렌더 비용은 남는다. |
| 4. 천 | [천 품질 조절](../../../Source/Project_JCharacter/Private/Components/Project_JAnimationUpdateCoordinatorComponent.Cloth.cpp)은 마지막 의상이 사라진 경우 이전 약화 대기와 경량 망토 가중치를 비우고 후보 처리를 건너뛴다. 로컬 의상의 물리 계산과 완료 의존성은 유지한다. | 로컬 Chaos 완료 대기 자체의 감소는 미확인이다. 이전 우선순위 강제나 품질 저하를 운영에 적용하지 않았다. |
| 5. GAS·충돌 | [근접 판정](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNotifyState_MeleeHit.cpp)에서 콜백을 넘어 보관하는 상태를 실행 식별자로 제한했다. 접촉 8개까지 중복 확인용 집합을 인라인에 두고, 이미 처리한 대상은 집합 삽입 결과로 구분한다. 충돌 추적의 중첩 기록도 제거했다. | 공격 창·가림·다중 부위·중단 순서를 유지했다. 동일 범위 탐색을 공유하는 대규모 광역 스킬과 투사체, 버프 연쇄의 혼합 부하 검증이 남았다. |
| 6. 원거리 GPU | [기존 Mass 인스턴싱](../../../Source/Project_JCharacter/Private/Mass/Project_JAmbientCrowdSubsystem.cpp)은 동일 공급자 경로를 프레임당 한 번 해석한다. 메시 변경, 공급자 비활성, 속도 오류 및 트랙 갱신 실패 시 원래 액터로 복귀한다. | 현재 적용 범위는 자격을 갖춘 비전투 NPC다. 다양한 장비·몽타주·피격 상태를 가진 플레이어의 GPU 표현과 품질 전환은 별도 에셋과 실측이 필요하다. |
| 7. VFX·사운드 | [연출 예약](../../../Source/Project_JCharacter/Private/System/Project_JPresentationBudgetSubsystem.cpp) 취소 시 소유자별 연결 목록에서 직접 제거하고 풀 재사용 시 직접 피격 여부를 다시 기록한다. [오디오](../../../Source/Project_J/Audio/Project_JAudioBudgetSubsystem.cpp)는 그룹 한도에 걸리면 해당 그룹을 우선 재검사한다. | [Niagara 공유 시스템](https://dev.epicgames.com/documentation/en-us/unreal-engine/niagara-systems-as-a-service)에 맞춘 이벤트 수신 에셋과 공간별 효과 통합, 원거리 음향 군집화, 오버드로 및 동시 디코딩 부하 측정이 남았다. |
| 8. AOI·네트워크 | 연결별 전송 상한의 실제 적용과 원격 3개의 수신 경과 시간·간격·250ms 초과 횟수를 분리했다. | 실제 교전 상대의 위치 오차와 피격 도착 시간, 혼잡 해소 후 복구, 필터 밖 액터의 복귀, 다중 연결 대역폭은 미확정이다. |
| 9. 영역 이전 | [026](../../../Infra/migrations/026_region_repartition.sql)에서 원본 임대 만료 후 티켓 소비가 성공하던 문제를 재현하고 양측 임대와 이전 프로세스의 재진입 조건을 강화했다. | 현재 경계 이동은 티켓 기반 재연결이다. 무재접속, 양쪽 가시성, 경계 전투·AI·버프의 단일 판정 권한 이전은 미완료다. |
| 10. 재분할 | [부하 재생기](../../../Scripts/Validation/Replay-RegionBoundary.py)가 현재 영역과 격자·스폰 좌표를 대조한 뒤 관리자용 미리보기 인수를 만든다. 정지한 영역은 좌표를 보존하며 경계를 바꿀 수 있다. | 활성 플레이어가 있는 상태의 실시간 이동, 실제 장애 복구·장시간 부하 시험이 남았다. |
| 11. 콘텐츠·메모리 | [연속 비행](../../../Scripts/Validation/Measure-FlightPressure.ps1)과 GC 도달성 분석, [게임 실행 파일용 PSO 검증](../../../Scripts/Validation/Measure-RenderedCrowd.ps1)을 분리했다. | 실제 대형 콘텐츠에서 장시간 이동·도시 밀집·보스전·장비 교환을 반복하며 GPU 메모리, GC 전체 정지 시간과 PSO Missed/Too Late를 확인해야 한다. |
| 12. 소셜·DB | [UE 파티 연결](../../../Source/Project_J/Network/Project_JMMOClientBridgeComponent.Party.cpp)과 [027](../../../Infra/migrations/027_party_projection.sql)에 명부 버전·길드 소속·채팅·던전 예약을 연결했다. | 전용 UI, 다른 워커에 있는 인원의 던전 집결, 길드 생성·등급 변경, 장시간 DB 경합·대규모 폴링 검증은 남았다. |

## 월드·메모리와 서버 운영

`MMO1213Legs`는 MainWorld PIE에서 같은 탑승체로 32초짜리 조작을 세 차례 이어갔다. 같은 구간으로 강제 복귀하지 않았다. 376개 위치 표본 중 30.644초, 40.282초, 78.475초에 각각 한 번씩 스트리밍 미완료를 보았고 다음 관측에서는 모두 완료였다. 관측 간격은 약 0.25초다. 실제 대기 지속 시간은 그 값으로 확정할 수 없다. 비행 중 에디터 전체의 private bytes는 14.68GiB에서 13.72GiB로 바뀌었다. 메모리 관측은 362개이며 최대 간격은 270ms다. 비행 중 GC 도달성 분석 로그는 1회 8.91ms였다. 이 수치로 할당량·GPU 상주량이나 장시간 누수 여부를 판정할 수 없다.

첫 검증 명령은 상세 PSO 검증이 활성화되지 않아 실패했다. 설치 엔진 `Engine/Source/Runtime/Engine/Public/PSOPrecacheFwd.h`의 `PSO_PRECACHING_VALIDATE` 조건은 Editor를 제외한다. 이후 에디터 비행은 GC와 스트리밍만 관측하고 원본을 `-AnalyzeOnly`로 재집계했다. [Epic PSO 문서](https://dev.epicgames.com/documentation/unreal-engine/pso-precaching-for-unreal-engine)에 맞춰 별도 Development Game 실행 파일에서만 `-ValidatePSO`를 허용한다. 실제 Cooked 여부와 활성 CVar를 대조하고 로그 마커의 개수만 기록한다. 실행 파일, 콘텐츠와 데이터가 준비되기 전까지 미측정이다.

### 안전한 연결과 복구

- 001부터 027까지의 마이그레이션을 순서대로 적용한 격리 DB에서 먼저 검사한다. Nakama의 `PROJECT_J_PARTY_API=1`과 게임 서버의 `-ProjectJOnlineParty`로 영속 명부를 선택한다. 서버 간 채팅에는 `-ProjectJChatRelay`도 필요하다. 기본은 기존 파티 경로다. 두 경로가 한 세션의 명부를 동시에 쓰게 하지 않는다. 새 권위 사용을 중단하려면 신규 입장을 멈추고 기존 세션 종료 후 게임 서버와 백엔드의 플래그를 함께 해제한다. DB 자료는 보존한다.
- 초대나 강퇴·길드 변경은 3~5초 간격의 분산 조회로 따라간다. 갱신 전에 들어온 채팅은 전송·수신 시 명부 버전과 세션을 다시 검사한다. 던전 예약은 모든 참여자가 같은 출발 워커에 있고 실제 명부와 구성·리더가 일치하는지 검사한다.
- 부하 재생기의 `--layout`에 스폰 순서와 같은 두 개의 `pj_world_regions` JSON 행을 지정한다. 좌표는 cm 단위다. 마지막 관측에서 처음 발생한 이동 제안만 SQL 인수로 변환한다. 영역의 원점·칸 크기·축·초기 경계가 다르면 거부한다. [분산 가상 환경에서 이동 비용을 다룬 연구](https://www.cs.purdue.edu/homes/fahmy/papers/nossdav06.pdf)를 참고했다.
- 관리자 함수 `pj_repartition_region_pair`의 첫 여섯 인수에는 존, 두 채널, 축, 절대 경계 cm, 허용 이동 레코드 수를 넣는다. 처음에는 PREVIEW만 받는다. 결과의 두 영역·이동량·워커를 확인한 후 별도 트랜잭션의 일곱 번째 인수로 동일한 review JSON을 전달해야 반영된다. 해당 존의 활성 임대·대기·티켓·던전 복귀·오래된 검토는 차단한다. 재개는 새 워커 ID를 사용한다. 되돌리기도 이전 좌표로 새 미리보기와 재검토를 거친다. 이미 소비한 세대나 프로세스 ID를 되살리지 않는다.
- 실시간 분할과 경계 전투를 활성화하려면 입력 시퀀스와 권위 세대를 연결하고, 경계 양측 읽기 복제본의 최대 지연·단일 판정자·중복 명중 방지·이전 중 장애 복귀를 두 물리 호스트에서 입증해야 한다. 이번 SQL은 정지 상태에서만 경계를 바꾼다.

## 검증 범위와 재현

- 직접 UnrealBuildTool의 `Project_JEditor Win64 Development` 빌드 성공. 최종 `MMO1213Final`에서 지정한 UE 테스트 64개 전부 성공, 경고 동반 성공·실패·미실행 0개. 애니메이션 수명과 완료, 판정 중 재진입, 투사체, 군중, 연출 풀, 음향, HUD 바인딩, 스트리밍, Iris, 소셜 투영과 위치 저장 순서가 포함된다. 전체 테스트 스위트를 실행한 것은 아니다.
- PGlite에서 SQL 001~027과 [회귀 검사](../../../Infra/scripts/check-mmo-commands.mjs) 13개 결과군 통과. 별도의 격리한 PostgreSQL·Nakama에서 `-VerifyPartyApi`로 재시작 후 명부와 채팅 버전 검증을 통과했다. UE 소셜 투영 테스트와 백엔드 시험은 별도다. 실제 원거리 플레이어 두 명이 UI로 초대부터 던전 복귀까지 진행한 종합 검증은 남았다.
- [네이티브 백엔드 시험](../../../Infra/scripts/test-local-native-backend.ps1)의 `-VerifyRegionBoundary -VerifyMarketScale` 통과. 로컬 UE 전용 서버 둘과 클라이언트 하나가 채널 1 → 2 → 1, 세션 세대 1 → 2 → 3, 빙의 세 번과 DB 종착지를 대조했다. PostgreSQL 활성 매물 50,025건에서 두 페이지 조회 32쌍의 중앙값 / p95는 기본 계획 0.529 / 0.762ms, 고정 일반 계획 0.124 / 0.173ms다. 로컬 단일 연결이며 동시 접속 시의 잠금 경합은 측정하지 않았다.
- [물리 호스트 분리 검증기](../../../Scripts/Validation/Run-SplitHostCohort.ps1)는 인원수, 연결별 소유·종료, 수신 호스트, 시계 공백, 전송·피격, 메모리 중단을 확인한다. [합성 회귀](../../../Scripts/Validation/Test-SplitHostCohort.ps1) 23개 통과. 실제 다중 호스트 실험과 구분한다. 이동·군중 Python 테스트는 48개 통과했다. 전원 동시 재생 구간 밖에서도 비접지 공격 한 건이 있으면 지상 시험을 거부한다.

이전 검증의 로컬 위치는 프로젝트 아래 `Saved/Validation/GroupD_20260910/<실행명>`(네트워크), `Saved/Validation/WholeProjectAudit_20261013/<실행명>`(단독 렌더·UE 테스트), `Saved/Validation/Continuation_20261014/MMO1213Legs`(비행)이다. 새 실행은 이름을 바꾸고 한 번에 하나씩 수행한다. 지상 검증은 첫 명령에 `-RenderedGroundCombat`을 추가한다. 아래 대역폭·인원 제한은 전원 렌더링 부하를 분리하기 위한 시험값이다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName ObserverRepeat01 -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -Port 17964 -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -ConnectionBytesPerSecond 500000 -IrisPacketsPerFullSend 16
pwsh -NoProfile -File Scripts/Validation/Measure-RenderedCrowd.ps1 -RunName AmbientRepeat01 -Count 200 -Movement -LocalPlayer -CrowdLayout Dense -MemoryReserveMiB 4096 -CrowdDistance Far -AmbientNPCMode Independent -AmbientNPCCount 200 -AmbientNPCOnly
pwsh -NoProfile -File Scripts/Validation/Measure-FlightPressure.ps1 -RunName MMO1213Legs -Cycles 3 -ValidationLogs -AnalyzeOnly
python -B Scripts/Validation/Summarize-MoverCrowd.py --diagnose-observer Saved/Validation/GroupD_20260910/MMO1213GroundEvidence
python -B -m unittest Scripts.Tests.test_mover_audit_tools Scripts.Tests.test_mover_crowd_evidence
python -B Scripts/Validation/Replay-RegionBoundary.py --self-test
pwsh -NoProfile -File Scripts/Validation/Test-SplitHostCohort.ps1
```
