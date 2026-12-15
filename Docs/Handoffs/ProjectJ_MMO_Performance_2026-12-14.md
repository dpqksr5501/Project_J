# Project J 밀집 전투 최적화 인수인계

> **이전 구조의 인계 기록** · 아래 실험·명령·작업 요청은 당시 기준이다. 현재 적용 상태는 [기본 몸체 검증 보고서](../Performance/Reports/ProjectJ_Direct_Body_Optimization_2026-12-15.md), 다음 조사 순서는 [종합 계획](../Performance/Planning/ProjectJ_MMO_System_Plan_2026-12-15.md)에서 확인한다.

2026-12-14 · UE 5.9 Win64 Development Editor · 로컬 `main`의 코드 기준 `7cbf85bc`

## 새 채팅에서 먼저 읽을 부분

**다음 결정은 200명이 한곳에서 싸울 때 클라이언트가 기다리는 작업 중 무엇을 줄일지다.** GPU로 옮길 가치가 있는 일과 CPU에서 없애거나 병렬화할 일을 비교한다. 전신 애니메이션 이관은 아직 보류 중이다. GPU 장비 실험 코드는 기본값 0이다. 머신러닝 기반 최적화와 127명 입장 상한 변경도 이번 후속 조사에서 제외했던 항목이다.

개인 프로젝트다. 별도 물리 서버를 확보하지 못해도 진행할 수 있어야 한다. 같은 PC에서 전용 서버와 클라이언트를 별도 프로세스로 실행한다. 나중에 서버를 분리할 수 있도록 권위 판정과 표시를 분리해 유지한다. **200캐릭터 전투와 실제 접속 200명은 다르다.** 최근 시험은 실제 연결 2개와 AI 198명이다.

**추천하는 첫 작업**은 동시 공격 첫 200ms와 점프·착지의 느린 프레임을 각각 한 번씩 추적해 게임 스레드가 기다리는 작업과 결과를 가져다 쓰는 코드를 짝짓는 것이다. 그 뒤 CPU 개선안 하나와 GPU 활용안 하나를 비교해 가장 효과가 클 한 가지를 정한다. 공격 약 1.3초 뒤의 서버 부하는 별도 후보다. 한꺼번에 섞으면 무엇이 효과를 냈는지 알기 어렵다.

기준 커밋은 로컬에 있고 작성 시점에 `origin/main`보다 6커밋 앞섰다. 푸시하지 않았다. 새 채팅은 **같은 로컬 프로젝트 폴더**에서 여는 게 가장 간단하다. 다른 체크아웃에서는 해당 커밋과 이 문서가 보이는지 확인한다. 이 문서는 과거 대화의 결정과 근거를 요약한다. 과거의 작업 시작·롤백·커밋·푸시 지시는 새 작업 권한으로 이어지지 않는다.

## 어떤 판단을 거쳤나

1. **목표를 정했다.** 50명 안팎 결과를 200명 밀집 전투에 대입하기 어렵다. 인원을 감추거나 전송 상한을 높여 얻은 수치는 같은 품질의 개선으로 세지 않았다. 서버 틱, 송신 간격, 클라이언트 디코드와 화면에서 보이는 시점을 나눠 보기로 했다.
2. **서버와 클라이언트를 함께 바꿨다.** 한 지역에 인원이 몰리는 비용, 공격 판정과 연출 전송, 이동 복제, 직접 골격과 리타겟, 무렌더 클라이언트 순으로 손봤다. 초기의 ‘1~3차’는 여러 차례 재정의됐다. 현재 코드와 아래 커밋을 기준으로 보면 된다.
3. **GPU를 먼저 쓰는 접근을 시험했다.** 장비 일부가 GPU에서 재생돼도 몸체의 CPU 평가와 동기화가 계속됐다. 후처리·소켓·노티파이 등 실제 소비자를 확인한 뒤 CPU와 전송 병목부터 줄였다.
4. **최근에는 두 가지 원인을 따로 해결했다.** 점프 시작·착지의 중복 송신을 줄였다. 동시 공격 약 0.65초 뒤에는 본 평가가 이미 진행 중이었다. 전진할 때 전용 서버가 장식 파츠의 경계를 반복 계산하는 비용이 급증했다. 이때의 최초 가설이었던 본 평가 재개 시점과 실제 병목을 구분했다.

### 코드가 도달한 상태

| 기준 | 유지한 변경과 확인 위치 |
|---|---|
| `db318426` 이후 | [서버 판정·클라이언트·지역 처리 검증](../Performance/Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md). [연결 월드](../Performance/Reports/ProjectJ_Connected_World_2026-12-13.md)와 [복제 경계](../Performance/Reports/ProjectJ_Replication_and_Boundary_2026-12-13.md)도 조사했다. 공격 슬롯 공유는 이후 제거했다. |
| `ac64fe48` · `6bef27d8` | [원격 포즈 재사용](../Performance/Reports/ProjectJ_MMO_CPU_2026-12-14.md)과 [서버 처리·보간용 전송](../Performance/Reports/ProjectJ_MMO_Server_2026-12-14.md)을 개선했다. 중간 문서의 프로토콜 25와 Iris 기준 간격 8은 과거 값이다. |
| `d0616251` | [이동 상태 전송](../Performance/Reports/ProjectJ_MMO_Delivery_2026-12-14.md), [보간 입력·확정 처리와 일회성 연출 제한](../Performance/Reports/ProjectJ_MMO_PreGPU_2026-12-14.md). 서버·소유자의 시뮬레이션과 원격 보간 입력이 맡는 역할을 유지했다. |
| `907bd54c` · `f0b1b029` | [BP·ABP·DA 및 실행 경로](../Performance/Reports/ProjectJ_MMO_Animation_GT_2026-12-14.md)를 대조했다. [무렌더 포즈 요구, 서버 부하 단계, 공격 종료 복구](../Performance/Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md)를 수정했다. |
| `7cbf85bc` | [점프](../../Source/Project_JCharacter/Private/Components/Project_JReplicatedJumpStateComponent.cpp)와 [착지](../../Source/Project_JCharacter/Private/Components/Project_JReplicatedAnimEventComponent.cpp)의 시작은 전용 서버에서 상태 복제와 강제 갱신을 사용한다. 리슨 서버 알림과 착지 취소는 유지한다. 만료된 점프와 순번 경계에서 착지를 보호한다. [모듈 메시](../../Source/Project_JCharacter/Private/Components/Project_JModularMeshComponent.cpp)는 조건에 맞는 전용 서버 외형 파츠만 현재 리더의 월드 경계를 사용한다. |

현재 [프로토콜](../../Source/Project_J/Project_J.h)은 27이다. [전용 서버 설정](../../Config/DedicatedServerEngine.ini)은 30Hz, 연결당 100,000 B/s, Iris 기준 상태 최소 간격 2틱, 입장 상한 127명이다. 일반 패킷은 틱당 3개다. 양쪽이 같은 Mover·NetworkPrediction 구현을 사용한다. 서버 판정용 본과 소켓, 이동 캡슐, 루트 모션, 소유자 예측, 노티파이의 실행 순서를 보호한다. 베이크가 없는 공격에는 실제 소켓 판정이 필요하다. 점프 공백과 공격 지연 전체를 베이크 유무로 설명할 근거는 없다.

## 숫자를 읽는 법

[측정 원문과 실행별 표](../Performance/Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md#점프-수신-공백과-서버-틱-재점검). 같은 PC의 전용 서버, D3D12 관찰자 1280×720, NullRHI 보조 클라이언트다. 전체 명단 시험에서 200명이 직접 골격으로 동시 재생했고 원격 199명을 관찰했다. 아래 값은 각 조건 3회에서 구한 실행별 수치의 중앙값이다. 단계마다 대조군이 다르다.

| 실험 | 대조 → 변경 | 결과 |
|---|---|---|
| 이륙·착지 중복 전송 제거 | Flow62~64 → 72~74 | 점프 공백 p95 316.63→287.71ms, 250ms 초과 167→68명, 8틱 이상 벌어진 쌍 172→34건. 공격 공백은 217.77→232.08ms로 늘었다. 점프 최장 프레임도 49~51ms에서 59~63ms로 늘었다. |
| 전용 서버 외형 경계 재사용 | Flow72~74 → 77~79 | 집중 구간 액터 틱 전 처리 14.86→9.27ms, 공격 단계 최장 송신 처리 간격 49.72→40.55ms, 공격 공백 p95 232.08→209.72ms. 엔진 프레임 p95는 약 34ms로 비슷했다. 클라이언트 전원 공격 프레임 p95는 31.96→31.61ms였다. |

**커밋 직전 단일 확인 Flow80**은 엔진 프레임 p95 / 최대 34.03 / 34.41ms, 최장 송신 처리 간격 43.46ms, 점프 / 공격 공백 p95 279.19 / 226.14ms, 전원 공격 프레임 p95 33.13ms였다. FlowFinal80 언리얼 179건과 도구 시험 67건 통과. Flow80은 마감 보완 후 한 번의 확인이므로 다음 실험은 현재 빌드에서 대조군을 다시 측정하는 편이 좋다.

- `FrameTime`은 엔진 프레임 시간이다. `ProjectJAttackTick`은 게임 모드 안의 표식으로, 표식 전후의 작업 배치가 바뀌어도 간격이 변한다. `delivery-flush.csv`의 `flush_s`는 연결별 송신 처리가 끝난 시각이다.
- 공백 p95는 각 원격 캐릭터에서 마지막 디코드 이후 관찰한 최대 경과 시간을 구하고 199명의 p95를 낸 값이다. RTT나 패킷 손실률로 읽으면 안 된다. 250ms 이내 수신과 지속 30Hz는 보장되지 않는다.
- 최종 수치에 원격 장비, 패키지, 실접속 200명, 리타겟 200명, 인위적 손실·지연 검증은 포함되지 않았다. 실제 회선이나 장비 간 전송 시간을 같은 PC 시계 차이로 추정하지 않는다.

## 다시 시도하기 전에 확인할 것

| 시도 | 결과와 재검토 조건 |
|---|---|
| 전체 몸체·장비 GPU 재생 | [GPU P1](../Performance/Reports/ProjectJ_GPU_P1_2026-12-13.md)의 당시 비교에서 기본 0과 직접 재생 3의 프레임 중앙값은 41.44 / 46.16ms, GPU는 6.20 / 6.01ms였다. 직접 재생 파츠 누적 589건에도 **전신 GPU 진행은 0명**이었다. 후처리와 다른 CPU 소비자가 남았다. 각 1회, 이전 빌드 결과다. CPU에서 생략되는 평가를 특정할 때 재검토한다. |
| UAF 공격 슬롯 공유 | [당시 결과](../Performance/Reports/ProjectJ_Crowd_Attack_Pose_2026-12-13.md)에서 중앙값은 조금 줄었으나 33.33ms 초과가 늘었다. [공유 코드와 전용 계측을 제거](../Performance/Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#13-공격-슬롯-공유-제거)했다. 옛 명령을 현행 옵션으로 쓰지 않는다. |
| 원격 이동 직렬화 | [Flow18·20·22](../Performance/Reports/ProjectJ_MMO_PreGPU_2026-12-14.md#코드-점검과-변경)의 고정 폭, 입력 선행, 원본·XOR 선택과 Flow67의 기본 이동 상태 후순위 배치를 철회했다. 일부 비트 절약만으로 전송 성공 수와 공백이 함께 좋아지지 않았다. |
| 패킷·Iris·스레드 | 패킷 확대는 전송량 부담이 있었다. Flow65의 기준 간격 1틱, 66의 성능 스레드 미사용, 69의 비동기 틱 분배·정리는 채택하지 않았다. 대기가 낮아져도 실제 틱과 수신이 느려질 수 있다. |
| 포즈·스케줄링 | [CpuAudit17](../Performance/Reports/ProjectJ_MMO_CPU_2026-12-14.md)의 본 평가 재개 분산, [Flow46·56·57](../Performance/Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md#철회한-실험과-재현-방법)의 코어 제한과 가시성 작업 배치는 다른 구간 또는 스레드의 부담 때문에 철회했다. 공격 순간만 좋아졌는지 이동·점프·복귀까지 확인한다. |
| 경계 계산 | Flow76에서 등록할 때 부모 경계 사용을 고정하는 방법은 폐기했다. 최종 구현은 매 조회 시 충돌·물리 자산·소켓·자식·변환·소유자·등록 상태를 확인한다. 향후 정확한 파츠 외곽이 필요한 소비자가 생기면 해당 파츠를 제외한다. |

## 다음 실험 제안

1. **CPU가 기다리는 구간부터 구분한다.** [실제 애니메이션 경로](../Performance/Reports/ProjectJ_MMO_Animation_GT_2026-12-14.md)에서 `BP_Spellblade` → `ABP_Player_Master` 직접 모션 매칭, `ABP_Greatsword_Basic` 연결 레이어, `ABP_Spellblade_Body` 후처리와 모듈 10개를 확인했다. 호환 골격은 직접 경로를 우선하고 다른 골격은 실시간 리타겟을 유지한다. 공격 때 입력 준비·평가 완료·Steering·전환 입력을, 점프 때 의상 대기·병렬 작업 완료를 본다. 워커 시간 합을 게임 스레드의 절약 가능 시간으로 더하지 않는다.
2. **GPU가 없앨 CPU 작업을 명시한다.** [현재 GPU 장비 코드](../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp)의 `ProjectJ.Player.GPUOutfit` 기본 0을 대조군으로 둔다. 원격 표시 전용 경로에 한해 CPU의 본·행렬 생성, 파츠 제출, 후처리 중 무엇이 실제로 사라지는지 확인한다. GPU 제출·업로드·동기화 비용과 `gpu_full_sources`, `gpu_driven_sources`를 함께 본다. 판정 때문에 CPU가 같은 포즈를 또 만들거나 GPU 결과를 같은 프레임에 기다려야 하면 이점이 작다.
3. **채택 여부를 결정한다.** 같은 빌드·명단·화질에서 한 번에 한 변수만 바꾸고 순서를 바꿔 반복한다. 추적은 원인 확인용, 추적을 끈 실행은 전후 비교용이다. 중앙값·p95·최댓값, 33.33ms 초과, 수신 공백, 동시 재생 인원, 소켓·발 접지·의상·화면 복귀를 함께 확인한다. 악화되면 원인을 좁혀 다른 구조를 비교하고, 반복 이득이 없으면 해당 실험만 되돌린다. 이전에 검증된 수정과 사용자 작업은 보존한다.

### 필요한 자료만 여는 순서

- 처음에는 [공격 진입과 최신 비교](../Performance/Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md#다음-최적화의-비교-기준)와 이 문서면 된다. 현재 코드와 [작업 규칙](../../AGENTS.md)을 우선한다.
- GPU·CPU 후보를 고를 때는 [GPU 이관 조사와 논문·공개 구현](../Performance/Planning/ProjectJ_GPU_Offload_Research_2026-12-13.md), [프레임·네트워크·물리 서버 분리 조사](../Performance/Planning/ProjectJ_Frame_Network_Server_Research_2026-12-14.md), [UAF 제작 기준](../Animation/Authoring/UAF_Presentation_Authoring.md)을 참조한다. 이전 조사 자료에서 채택한 것과 후보로만 검토한 것을 구별하고 새 기술은 설치 엔진 버전과 대조한다.
- 초기 설계 범위가 필요할 때만 [재설계 감사](../Performance/Planning/ProjectJ_MMO_Redesign_Audit_2026-12-13.md), [밀집 전투 설계](../Performance/Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md), [기술 검토](../Performance/Planning/ProjectJ_MMO_Technology_Review_2026-12-13.md)를 연다.

### 로컬 재현 메모

[측정 실행기](../../Scripts/Validation/Measure-Network.ps1)와 [집계기](../../Scripts/Validation/Summarize-MoverCrowd.py)를 사용했다. 아래는 Flow80의 조건이다. 실행 이력 확인용이며 재실행할 때는 새 이름과 빈 포트를 쓴다. 기록은 로컬 `Saved/Validation/GroupD_20260910/Flow80`과 `Saved/Validation/PlayerLocomotion/FlowFinal80`에 있다. 보관 위치가 바뀌었으면 [중앙 보관 규칙](../Maintenance/Local_Archive_Policy.md)을 확인한다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName Flow80 -Port 18580 -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -RenderedLocalClothMax 10 -RenderedEffectsQuality 1 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0 -RenderedDeliveryTiming -RenderedNoScreenshots
```

### 새 채팅 첫 메시지 예시

> `Docs/Handoffs/ProjectJ_MMO_Performance_2026-12-14.md`를 먼저 읽고 현재 HEAD와 차이를 확인해줘. 이번에는 200명 동시 공격과 점프에서 남은 병목을 기준으로 GPU 활용과 다른 CPU 최적화 후보를 비교하자. 기존에 실패한 방법과 달라지는 전제, 실제로 줄일 작업, 검증 방법을 짚고 가장 유망한 실험 하나를 추천해줘. 우선 분석과 설계까지만 진행해줘.
