# 200캐릭터 밀집 전투에서 CPU와 GPU에 맡길 작업

2026-12-14 · 설계 제안 · 로컬 `7cbf85bc` · 설치 UE 5.9.0 CL 61469031 · 기존 기록 재분석

> 이 문서는 실험 전 판단을 보존한다. [구현과 6쌍 교차 시험 결과](../Reports/ProjectJ_MMO_Client_Optimization_2026-12-14.md)에서 실제 채택한 품질 설정과 기본값을 끈 후보를 확인할 수 있다.

**200명 동시 공격은 현재 시험에서 60fps에 못 미치고, 점프·착지 때는 30fps도 연속으로 놓친다.** 같은 인원으로 대기할 때와 비교하면 공격 중 게임 스레드의 애니메이션 시간이 가장 눈에 띄게 늘었다. 우선 CPU에서 원격 표시 작업이 동시에 몰리는 원인을 줄인다. GPU 전신 이관은 보류한다.

**첫 실험은 점프 초반의 지연을 줄이는 데 집중한다.** 같은 시점에 같은 궤적을 만들면서 반복문 안에서 입력을 다시 해석하고 이동 상태를 쓰는 비용을 줄일 수 있는지 검증한다. 공격 때의 지속적인 비용은 별도 문제다. 전원 공격 60fps까지 요구한다면 [원격 표시 구조 변경](#60fps가-필요할-때-바꿀-구조)을 함께 평가한다.

| 우선순위 | 지금 내릴 결정 | 판단을 바꿀 근거 |
|---|---|---|
| 1. 점프 초반 | 클라이언트의 원격 `Falling` 궤적 예측을 추적하고, 조건이 맞으면 동기 계산 자체를 단순화한다. | 일반 예측 루프가 느린 프레임에 거의 없거나, 동일 결과를 내는 대상이 적으면 착지 분석으로 옮긴다. |
| 2. 착지 부근 | 포즈 완료, 천 시뮬레이션, 렌더 가시성 작업을 시간순으로 연결한다. | 완료를 막은 작업이 확인된 경로 하나만 고친다. |
| 3. 동시 공격 | 전환 중인 원본 그래프와 실제로 읽히는 입력을 구별한다. | 전원 공격 60fps가 필수이거나 실제 전투의 지연이 이 구간에 몰리면 별도 최우선 과제로 올린다. |
| 조건부 GPU | 기존 GPU 스키닝은 유지한다. 추가 이관은 효과 인스턴스나 원거리 표시 전체를 CPU에서 제거할 수 있을 때만 검토한다. | 실제 절약할 CPU 작업, 지원 인원, 전환 횟수와 GPU 큐 여유를 확인한다. |
| 서버 및 전송 | 점프 수신 공백과 공격 후 약 1.3초 부하를 별도 조사한다. | 수신 지연이 주된 플레이 문제로 확인되면 해당 경로를 먼저 고친다. 클라이언트 FPS로 판정하지 않는다. |

[인계 당시 근거](../Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md)와 [기존 GPU 조사](ProjectJ_GPU_Offload_Research_2026-12-13.md), [서버·전송 조사](ProjectJ_Frame_Network_Server_Research_2026-12-14.md)를 이어서 검토했다. 저장된 CSV와 이전 빌드의 Unreal Insights 추적을 다시 분석했다. 코드·설정·에셋 변경, 신규 플레이 측정, 최적화 효과 검증은 아직 하지 않았다.

## 200명 기준으로 어느 수준인가

대기는 60fps를 넘긴다. 이동은 60fps 경계에 있고, 동시에 공격하면 프레임 시간 중앙값은 약 39~42fps에 해당한다. 30fps는 33.33ms, 60fps는 16.67ms다. 기준 기기와 제품 목표가 정해지기 전 두 예산을 모두 적용했다. 평균 FPS나 출시 성능을 추정한 값은 아니다.

같은 PC에서 전용 서버, 1280×720 D3D12 관찰자, NullRHI 보조 클라이언트를 실행한 기록이다. Ryzen 7 9800X3D와 Radeon RX 9070 XT, Windows Development Editor, 효과 품질 1이다. 실제 연결 2개와 AI 198명이며 관찰자는 자신과 원격 199명을 집계한다. 기준은 Flow77~79 세 실행이다. 마감 보완 후 단일 확인인 Flow80은 표에서 분리했다.

| 같은 200명에서 바꾼 동작 | 실행별 표본 수 | 프레임 중앙값 ms | 프레임 p95 ms | GT 애니메이션 중앙값 ms | GPU 중앙값 ms | 해당 프레임 이동 그래프 평가 인원 중앙값 |
|---|---|---:|---:|---:|---:|---:|
| 대기 | 666 / 661 / 667 | 10.42~10.51 | 11.41~11.56 | 0.95~0.97 | 4.94~4.95 | 13 |
| 이동·방향 전환 | 435 / 476 / 478 | 14.56~15.40 | 16.12~20.55 | 1.06~1.11 | 5.01~5.03 | 13 |
| 점프·착지 전체 | 478 / 515 / 524 | 14.72~15.10 | 17.48~22.85 | 1.06~1.10 | 5.03~5.04 | 13 |
| 전원 공격 재생 | 42 / 44 / 45 | 23.96~25.53 | 31.37~34.57 | 12.81~14.63 | 5.28~5.41 | 132~138 |

대기·이동은 단계 첫 1초를 제외했다. 범위는 세 실행에서 구한 통계량의 최솟값과 최댓값이다. GT 애니메이션은 엔진 CSV의 `Exclusive/GameThread/Animation`이다. [이동 그래프 계수](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L965)는 마지막 이동 평가 프레임과 현재 프레임이 같은 인원이다. 표시된 인원, 본을 갱신한 인원, 애니메이션 시계가 진행한 인원은 서로 다를 수 있다.

- **지속 비용** · 전원 동시 구간에서 16.67ms 초과는 42 / 44 / 45행 전부, 33.33ms 초과는 3 / 0 / 2행이다. 60fps에 도달하려면 중앙 프레임에서 7.3~8.9ms, p95에서 14.7~17.9ms를 줄여야 한다. 세 번 모두 약 1초씩 관찰했다. 장시간 전투의 안정성을 보장하지 않는다. Flow80 단독 확인도 43행 중앙값 23.78ms, p95 33.13ms, 최대 40.02ms였다.
- **연속 지연** · 점프 초반에 30fps 예산을 넘긴 연속 6 / 6 / 5프레임이 각각 313 / 264 / 242ms, 착지 부근 6 / 5 / 4프레임이 263 / 223 / 170ms를 차지했다. 그 시간 동안 화면은 여러 번 갱신됐다. Flow80은 각각 7프레임씩 304 / 317ms였다. p95와 함께 연속 초과 길이와 해당 구간의 실제 경과 시간을 남겨야 한다.
- **실제 비교 사례** · [12월 12일 로컬 실험](../Reports/ProjectJ_MMO_Implementation_2026-12-12.md#L28)에서 50명을 유지하고 공격자만 0 / 10 / 25 / 50명으로 바꾸자 p95가 14.60 / 15.78 / 17.65 / 23.97ms였다. 같은 보고의 별도 최종 빌드에서 50 / 100 / 200명 전원 공격은 13.66 / 28.06 / 49.79~50.11ms였다. 인원과 동시 동작 모두 비용에 영향을 준다. 이전 로컬 AI 실험은 네트워크 프록시·의상·샘플 구성이 달라 최근 결과와의 개선율을 계산하지 않는다. 조사한 공개 사례 중 기기·표현·동시 동작·측정 구간까지 같은 외부 비교값은 찾지 못했다.

### 이 시험이 실제 게임보다 무겁거나 가벼울 수 있는 이유

1. **무거운 조건** · 한 PC에서 서버와 두 클라이언트가 CPU를 함께 쓰고 200명의 동작 시작이 한때에 몰린다. [전체 명단 시험](../../../Scripts/Validation/Measure-Network.ps1#L392)은 [일반 원격 복제 후보의 연결당 기본 상한 60](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp#L34)을 0으로 해제한다. 면제 대상과 부하 조절이 있는 복제 필터 값이다. 화면 인원이나 입장 정원 127과 구분한다. 계측용 관찰기 자체의 GT 배타 시간도 전원 공격 중앙값 0.94~1.04ms였다. 이 시간을 프레임에서 그대로 빼지 않는다.
2. **가벼운 조건** · [시험용 바닥·조명과 고정 카메라](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L1698)는 Entry 맵에서 중심까지 약 50m, 시야각 65°다. 단일 직업·직접 골격, 720p 오프스크린, 오디오·VSync·FPS 제한·스크린샷 끔이다. 실제 월드, 다양한 파티클과 장비, 다수의 독립 입력 및 연결을 포함하지 않는다.
3. **200의 의미** · [관찰기](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L922)는 검사한 메시 중 하나라도 표시 플래그가 켜지고 게임에서 숨겨지지 않았으며 `WasRecentlyRendered(0.2f)`가 참이면 센다. UE 5.9 설치본 `PrimitiveComponent.cpp`의 이 검사는 최근 렌더 시각을 쓴다. 200명 모두 매 프레임 주 카메라에 픽셀을 남겼는지는 미확인이다. 몽타주 수도 `IsAnyMontagePlaying()` 기준이다. [예측 LOD](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L864)는 위 네 구간 모두 몸체 LOD0 200개, 다단계 LOD가 있는 표시 파츠는 LOD0 1개와 LOD2 199개였다. 이 값으로 실제 드로 수나 활성 본 수를 대신할 수 없다.
4. **효과 품질이 CPU 동작도 바꾼다.** [기본 설정](../../../Config/DefaultScalability.ini#L157)에서 효과 1은 `RemotePosePopulation=32`, `RemotePoseHold=2`와 타인 선택 효과 끔이다. 전원 재생에서 [해당 프레임에 원격 포즈를 유지한 수](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L703)의 중앙값은 65 / 68 / 62명이다. 효과 2 이상은 두 포즈 설정이 0이고 선택 효과도 켜진다. 상위 품질에서는 CPU와 GPU가 모두 달라질 수 있다.
5. **패키지와의 차이** · 로그의 실행은 `UnrealEditor-Cmd.exe -game`이다. [Epic 빌드 구성](https://dev.epicgames.com/documentation/en-us/unreal-engine/build-configurations-reference-for-unreal-engine)상 Development에도 대부분의 컴파일 최적화가 적용된다. [AMD의 UE 측정 가이드](https://gpuopen.com/learn/unreal-engine-performance-guide/)는 이 실행 방법과 Test·Shipping의 더 낮은 CPU 부하를 구분한다. [프레임 끝 갱신 병렬화](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#L331)처럼 패키지 기본 동작에 이미 맞춘 항목도 있다. 같은 장면의 패키지 대조값이 없어 고정 개선율을 가정하지 않았다.

## 1. 점프에서 길어진 프레임을 두 구간으로 나눴다

점프 초반과 착지 부근에서 같은 원격 궤적 요청이 얼마나 다른 비용을 내는지 비교했다.

**점프 단계 전체를 봐야 이륙 때의 끊김을 볼 수 있다.** [기존 집계](../../../Scripts/Validation/Summarize-MoverCrowd.py#L446)는 일반 구간의 시작 1초를 제외한다. 정상 상태를 비교하기에 유용하지만, 이번 첫 지연은 약 0.1~0.4초에 몰렸다. 그래서 기존 지표를 보존하고 4단계 전체와 두 구간을 추가했다. 앞 구간은 단계 시각 0 이상 0.75초 미만, 뒤 구간은 1 이상 1.75초 미만이다. 각 캐릭터의 정확한 이륙·착지 시각은 이 구분만으로 알 수 없다.

| Flow | 앞 / 뒤 최장 프레임 ms | 앞 / 뒤 30fps 예산 초과 횟수 | 앞 / 뒤 원격 궤적 호출 수 | 앞 / 뒤 호출당 GT µs | 앞 / 뒤 한 관찰 구간의 원격 궤적 GT 최대 ms |
|---|---:|---:|---:|---:|---:|
| 77 | 68.68 / 53.34 | 6 / 6 | 779 / 1,006 | 118.13 / 29.73 | 20.03 / 2.19 |
| 78 | 49.86 / 58.07 | 6 / 5 | 1,039 / 1,044 | 109.34 / 25.91 | 17.68 / 1.75 |
| 79 | 62.55 / 50.50 | 5 / 4 | 988 / 1,132 | 109.66 / 27.59 | 22.41 / 1.76 |
| 80 단일 확인 | 51.17 / 58.02 | 7 / 7 | 994 / 942 | 110.82 / 29.21 | 16.36 / 1.68 |

호출 수가 비슷하거나 뒤에서 더 많은데도 앞 구간의 **원격 호출당 게임 스레드(GT) 시간이 약 4배**였다. 앞 구간에는 GT가 예측 전체를 동기로 처리하는 호출과 워커용 입력만 준비하는 호출이 섞일 수 있다. 17.68~22.41ms는 계측 구간 최댓값이다. 그만큼 프레임이 단축된다고 가정할 수 없다.

- **관측 창을 바꿔 확인했다.** 0~0.5초와 1.2~1.7초로 좁혀도 Flow77~79의 원격 호출당 시간은 각각 110.2~119.0µs, 15.9~17.5µs였다. 점프 중복 전송을 제거하기 전 Flow62~64에서도 원래 두 구간은 108.0~114.1µs와 25.2~28.3µs였다. 이번 현상은 전송 수정 전에도 있었다. 수정으로 이벤트가 모이는 정도가 달라졌는지는 별도 문제다.
- **느린 프레임 수를 확인했다.** Flow77~79의 점프 전체 478 / 515 / 524행 중 각각 12 / 11 / 9행이 30fps 예산을 넘었고 전부 위 두 구간에 있었다. 초과 행에서 관찰한 이동 그래프 평가 수의 중앙값은 105 / 132 / 109명, 나머지 행에서는 모두 13명이었다. 4단계 전체 p95는 22.85 / 17.48 / 17.66ms여서 p95만 보면 끊김이 가려진다.
- **의상 수를 확인했다.** 세 실행의 점프 및 전원 공격에서 의상 인터랙터는 200개, 원격 대체 의상은 199개였다. [관찰기 조건](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L899)을 통과한 `cloth_tick_parts`와 엔진 CSV의 `Ticks/SkeletalMeshComponentClothTick`은 각각 1이었다. 이 값만으로 실제 솔버 호출 횟수와 대기 대상의 소유자를 확정할 수 없다. 원격 199벌의 물리 계산을 모두 절약한다고 계산할 근거도 없다.

### 이전 빌드의 실제 호출 경로

Flow51 원본 추적에서 세 구간의 **완전한 엔진 틱**을 다시 내보냈다. 표는 구간 합계이며, 일반 루프는 GT 궤적 생성에 포함된다. 각 열을 합산하지 않는다. 마지막 열은 `WaitUntilTasksComplete`와 별도인 `WaitForTasks`다.

| Flow51 표식 | 프레임 수 / 틱 합계 ms | GT 궤적 생성 ms / 호출 | 그 안의 일반 루프 ms / 호출 | GT 천 완료 대기 ms | GT 기타 작업 대기 ms |
|---|---:|---:|---:|---:|---:|
| 점프 초반 9628~9635 | 8 / 342.24 | 90.87 / 726 | 84.11 / 689 | 75.08 | 8.76 |
| 착지 부근 9677~9685 | 9 / 363.07 | 12.38 / 815 | 5.49 / 49 | 88.59 | 55.80 |
| 공격 진입 10107~10113 | 7 / 206.53 | 9.74 / 1,391 | 0 / 0 | 16.57 | 10.50 |

- **점프 초반** · 플레이어 GT 갱신 아래 일반 예측 루프가 GT 궤적 시간의 92.56%, 이 8틱 전체 시간의 24.6%였다. 689건 모두 같은 틱의 천 시뮬레이션 틱 시작 전에 끝났다. 9632의 56.78ms 중 일반 루프 128건이 16.90ms를 썼다. 나머지 시간이 그대로라면 해당 루프를 전부 없애도 약 39.88ms다. 실제로는 후속 작업 시작 시각과 경합도 바뀔 수 있다. 단일 최적화로 30fps 달성을 약속할 수 없다.
- **착지 부근** · 다른 작업을 기다린 55.80ms 중 `TG_EndPhysics`가 24.62ms, `TG_PostPhysics`가 27.13ms였다. GT 천 완료 대기는 이와 별도로 컸다. 낙하 계산 단축으로 다 해결될 가능성이 낮다.
- **같은 종류의 작업도 프레임에 드러나는 비용이 다르다.** 9632에서 천 워커는 틱 시작 후 38.43~50.61ms에 실행되고 GT 천 완료 대기는 39.24~50.62ms였다. 10107에서는 워커가 3.00~28.29ms까지 더 오래 실행됐지만 GT 대기는 26.25~28.30ms였다. 세 구간의 24틱 모두 틱당 `FParallelClothTask`와 내부 시뮬레이션 관측이 각각 1회였다. 시간상 겹침과 실제 선행 관계를 구분하고, 솔버 실행 시간과 대기 시간을 더하지 않는다.
- **공격 진입** · GT 일반 루프는 0건이었고 워커에서 `ProjectJ_Trajectory_NativeGroundLoop`가 1,391건 실행됐다. GT 배타 시간으로 `PreUpdateAnimation` 4,173회 13.41ms, [당시 몸체 후처리 입력 수집](https://github.com/dpqksr5501/Project_J/blob/80f50078dd4f4fc0e60148d92edb25c100841edf/Source/Project_JCharacter/Private/Animation/Project_JRetargetAnimInstance.cpp#L197) 1,391회 11.27ms, 발 접지 준비 912회 7.85ms가 여러 인스턴스에 분산됐다. 직접 골격도 이 후처리 코드를 탄다. 전체 리타겟을 수행했다거나 세 번의 사전 갱신이 중복이라는 결론은 내릴 수 없다. 어떤 소비자가 어떤 입력을 읽는지 확인하는 게 먼저다.

**현재에 적용할 수 있는 범위** · Flow51·80의 `manifest.json`과 로컬 파일 SHA-256을 대조했다. Mover 일반 예측·낙하 모드·프로젝트 예측·플레이어 애니메이션·준비 경로·관찰기 코드는 일치한다. 반면 메시 예산, 점프·애니메이션 이벤트 복제, 모듈 메시 코드가 달라 동시 호출 수와 대기 시간은 달라질 수 있다. Flow77~79의 CSV는 비슷한 비용 분포를 보이지만 질의별 모드와 소유자가 없다. 위 비율은 Flow51에만 적용한다.

### 공격과 비교한 이유

| Flow | 전원 진입 200ms 표본 수 | 진입 프레임 중앙값 / 최대 ms | 진입 GT Animation / GPU 중앙값 ms | 공격 전원 재생 p95 ms | 점프 전체 / 전원 공격 예산 초과분 합계 ms |
|---|---:|---:|---:|---:|---:|
| 77 | 7 | 32.72 / 35.39 | 16.54 / 6.02 | 34.57 | 175.58 / 10.88 |
| 78 | 8 | 28.67 / 31.37 | 16.67 / 5.90 | 31.37 | 120.30 / 0.00 |
| 79 | 8 | 29.38 / 33.86 | 16.35 / 6.01 | 31.62 | 111.76 / 1.00 |
| 80 단일 확인 | 8 | 29.75 / 33.13 | 15.61 / 5.88 | 33.13 | 153.87 / 7.60 |

예산 초과분은 각 프레임에서 `max(0, 간격ms − 1000/30)`을 더한 값이다. 같은 8초짜리 공격 단계 전체로 넓혀도 해당 실행들의 초과분 합계는 표와 같았다. 이 시험에서 점프 한 번과 공격 한 번을 비교한 값이다. 실제 사냥에서 공격이 얼마나 더 자주 일어나는지에 따라 우선순위가 달라질 수 있다. 공격 진입은 7~8행뿐이라 실행별 p95가 최댓값과 같다.

프레임 수치는 관찰자의 `frame_delta_ms` 원본에서 직접 반올림했다. Flow77·79의 전원 공격 p95 원값은 34.574596 / 31.615499ms로 이전 보고의 표기와 각각 0.01ms 차이가 있다. 우선순위에는 영향이 없다.

점프 초반의 반복 비용을 먼저 줄이고, 착지 부근과 공격에 남는 대기를 따로 다룬다. GPU 시간은 이 해상도에서 비교적 짧았다. CPU·렌더·GPU가 겹쳐 일하므로 프레임 시간에서 GPU 시간을 뺀 값을 추가 GPU 작업의 예산으로 사용할 수 없다.

## 2. 첫 설계안 — 원격 점프의 궤적 예측

### 어떤 일이 반복되는가

1. [점프 확정](../../../Source/Project_JCharacter/Private/Components/Project_JReplicatedJumpStateComponent.cpp#L92)과 [착지 이벤트](../../../Source/Project_JCharacter/Private/Components/Project_JReplicatedAnimEventComponent.cpp#L320)는 순서를 검사하고 원격 표시를 긴급 갱신할 수 있다. [조정기](../../../Source/Project_JCharacter/Private/Components/Project_JAnimationUpdateCoordinatorComponent.cpp#L75)는 겹친 요청 중 가장 늦은 만료까지 유지한다. [메시](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L640)는 요청 동안 URO를 해제한다. `Presentation`만으로 항상 모든 본을 강제 갱신하지는 않는다. 여러 캐릭터의 입력 준비가 한꺼번에 늘 수 있는 경로다.
2. [플레이어 애니메이션](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp#L609)은 공중에서 60Hz 간격으로 미래를 예측한다. 이는 한 번의 질의에서 샘플을 나누는 밀도다. [준비 단계](../../../Source/Project_JCharacter/Private/Animation/Project_JPreparedAnimTrajectory.cpp#L87)는 기본값 1에서 적격 지상 예측을 워커에 보낸다. 별도 옵션 2가 지원하는 `UFlyingMode`와 점프 중 쓰는 `UProject_JFallingMode`는 다른 모드다.
3. [지상 캡처](../../../Source/Project_JCore/Private/Movement/Project_JMoverComponent.Prediction.cpp#L328)는 지상 모드만 허용한다. `Falling`은 여기서 거절될 수 있다. 동기 경로에서 몽타주 워핑이 예측을 대신하지 않으면 [Mover 예측기](../../../Plugins/Mover/Source/Mover/Private/MoverPoseSearchTrajectoryPredictor.cpp#L24)가 미래 15개 × 0.1초를 위해 `floor(1.5 / 샘플 간격) + 2`개의 내부 표본을 요청한다. 60Hz이면 약 90여 단계다. 실제 요청 수를 기록한다.
4. [일반 반복문](../../../Plugins/Mover/Source/Mover/Private/MoverComponent.cpp#L2676)은 단계별로 블랙보드 예측 프레임을 열고 표본을 쓴 뒤 `GenerateMove`를 호출하고 동기 상태를 갱신한다. [프로젝트의 낙하 모드](../../../Source/Project_JCore/Private/Movement/Project_JMoverComponent.cpp#L27)는 [기본 낙하 처리](../../../Plugins/Mover/Source/Mover/Private/DefaultMovementSet/Modes/FallingMode.cpp) 뒤 방향 입력에 맞춰 수평 속도와 회전을 다시 계산한다. 위에서 계산한 벽 제약과 수직 속도를 쓰므로 상위 계산을 통째로 제거할 수 없다.

**미확정인 부분**은 현행 빌드에서 원격 `Falling` 모드가 일반 루프 시간의 대부분을 차지하는지다. 기존 `trajectory_gt_ms_interval`은 준비 시도와 동기 대체를 함께 잰다. 원격 단계 시작·종료 모드나 점프 알림만으로 질의 당시의 모드를 복원할 수 없다. 유효한 지상 캡처 실패, 워핑, 스레드 선점도 구분해야 한다. [Epic의 Mover 설명](https://dev.epicgames.com/documentation/unreal-engine/mover-features-and-concepts-in-unreal-engine?lang=en-US)과 [5.9 이전 가이드](https://dev.epicgames.com/documentation/unreal-engine/upgrade-to-mover-plugin-5-9-in-unreal-engine)는 모드와 이동 실행, 블랙보드의 계약을 확인하는 자료다. 실제 분기와 샘플 순서는 저장소의 Mover 포크를 기준으로 삼는다.

### 실험을 열기 위한 확인

- 현행 빌드에서 점프 시작부터 1.8초까지와 전원 공격 진입을 짧게 추적한다. [실행기](../../../Scripts/Validation/Measure-Network.ps1)의 `-RenderedClientTrace`와 기존 `ProjectJ_Anim_PlayerGTUpdate → ProjectJ_Anim_MoverTrajectoryGenerate → ProjectJ_Trajectory_GetPredictedTrajectory → ProjectJ_Trajectory_GenericLoop`를 먼저 쓴다. 겹치는 범위의 시간은 더하지 않는다.
- 필요한 경우에만 질의당 한 번씩 역할·실제 모드 클래스·예측 경로·거절 이유·샘플 수를 집계한다. 내부 단계별 로그는 피한다. 같은 관찰 프레임에 연결된 원격 `Falling` 일반 루프가 느린 앞 구간의 GT 궤적 시간을 얼마나 차지하는지 본다. GT가 실행 가능한데 다른 프로세스가 코어를 차지한 시간도 구분한다.
- **진행 기준 제안**은 현행 3회 중 2회 이상에서 앞 구간의 느린 프레임에 대응하는 원격 궤적 GT 시간 중 절반 이상이 적격 일반 루프이고, 그중 한 프레임 이상에서 해당 루프 합이 5ms 이상인 경우다. 5ms는 30fps 예산의 약 15%다. 개발비를 쓸 가치가 있는지 가르는 기준이며 예상 절감량은 아니다. 적격률이 낮으면 먼저 실제 상위 경로를 다시 고른다.

### 계산을 어떻게 바꿀 것인가

**동일한 동기 호출 안에서 입력을 한 번 읽고, 변하는 값만 다음 단계로 넘긴다.** 먼저 계산량 변화만 비교한다. 워커 이동, 샘플 감소, 이벤트 지연, 캐릭터 간 결과 공유를 섞지 않는다.

| 경계 | 구현 시 계약 |
|---|---|
| 진입점 | 기존 `UMoverTrajectoryPredictor::Predict`에서 [예측 파라미터](../../../Plugins/Mover/Source/Mover/Public/MoverSimulationTypes.h#L529)로 해당 호출이 원격 플레이어 표시용임을 명시적으로 전달한다. 이 용도를 구분할 기존 표식이 없으면 기본 꺼짐인 네이티브 질의 옵션 하나만 둔다. 네트워크 상태에 넣지 않는다. 호출 출처를 샘플 수로 추정하지 않는다. |
| 계산 위치 | [기존 TryGetPreparedPrediction](../../../Source/Project_JCore/Private/Movement/Project_JMoverComponent.Prediction.cpp#L364)에 적격 낙하 분기를 둔다. [WithPredictionContext](../../../Plugins/Mover/Source/Mover/Private/MoverComponent.cpp#L2395)가 이미 연 예측 범위 안에서 일한다. 지상 옵션과 낙하 실험의 활성 조건을 독립시킨다. 설치 엔진 수정이나 전역 캐시가 필요 없다. |
| 허용 범위 | 클라이언트의 비소유 simulated proxy, 현재 세대의 직접 골격 플레이어, 동기 백엔드, 정확한 네이티브 낙하 모드와 지원 입력부터 시작한다. 임의 시작 상태·시간·입력열, 움직이는 기반, BP 재정의, 특수 중력·제약, 벽 접촉, 레이어 이동·수정자, 루트 모션·워핑, 재진입이나 불명확한 상태는 일반 경로에 둔다. 지원을 넓힐 때마다 따로 동등성을 확인한다. |
| 한 번만 읽을 값 | 예측 범위 안의 유효 중력·상향축과 평면 제약, 방향·조향 입력, 자세 오프셋, 공중 제어 설정, 속력·가감속 한계, 첫 시각과 간격을 값으로 복사한다. 바닥·블랙보드 관측이나 훅이 단계마다 달라질 수 있으면 거절한다. UObject, 가변 입력 버퍼와 블랙보드 참조를 계산 밖에 보관하지 않는다. |
| 매 단계 유지할 값 | 위치·회전·속도, 이전 방향·속도, 시각과 스텝을 갱신한다. 첫 표본은 현재 상태다. 수평 속력 임계 통과, 수직 종단 속도, 무입력 회전, 각도 래핑과 기본 변환의 수치 순서를 보존한다. 가능한 한 기존 수학 함수를 함께 쓴다. 단순 포물선으로 바꾸거나 서로 의존하는 시간 단계를 병렬 실행하지 않는다. |
| 출력과 실패 | 임시 결과 전부가 유효할 때만 기존 출력에 반영한다. 거절·비정상 값은 원래 시작 상태에서 동일 질의의 일반 루프로 돌아간다. 예측 시작·종료, 중력 복원, 시각 루트 변환 및 재표본화는 기존 소유자가 각각 한 번 처리한다. 동기 결과는 해당 프레임의 [파생 속도와 회전](../../../Source/Project_JCharacter/Private/Animation/Project_JPreparedAnimTrajectory.cpp#L30)에 반영한다. |
| 수명 | 질의가 끝나면 임시 상태도 끝난다. 메시 교체, 소유권 변경, 텔레포트, 보정, 새 점프·착지, 종료 뒤에 결과가 남지 않는다. 영속 시계와 완료 콜백을 추가하지 않는다. |

`Falling`이 지상 준비에 실패한 뒤 동기 예측 범위를 다시 열 수 있다. 첫 비교에서는 이를 그대로 둔다. 이후 비용이 보이면 지상 캡처 전의 명백한 모드 불일치만 별도 대조한다. 거절된 캡처도 블랙보드와 중력 범위를 열고 닫으므로 부작용 동등성이 선행한다.

**정확성 검증**은 [기존 지상 예측 시험](../../../Source/Project_J/Private/Tests/Project_JRuntimeOwnershipTests.cpp#L1608)처럼 동일 시작 상태의 독립 복제본에서 일반 경로와 후보를 비교한다. 모든 내부 표본의 변환·속도·가속도·각속도는 유한하고 기존 허용오차 `1e-6`을 만족하며 시각과 개수는 같아야 한다. 최종 15개 미래 표본과 이력, 턴 각도, 선택 클립·전환·첫 착지 표시도 확인한다. 경사·벽·공중 회전·급반전·입력 해제·정점·종단 속도·이동 기반·낙하 취소·오래된 점프·롤백·재접속을 포함하고, 거절 사례는 실제 일반 경로 호출까지 검증한다. 예측용 질의의 비용을 줄여도 물리 이동, 충돌 검사, 착지 판정, 소유자 예측은 그대로 유지한다.

**추가 병렬화 조건**은 이 변경 뒤에도 계산이 지배적일 때다. 독립 캐릭터끼리 같은 분기 입력을 연속 배치하는 CPU SIMD를 먼저 검토한다. [ISPC 성능 가이드](https://ispc.github.io/perfguide.html)의 비연속 접근 비용과 [ozz-animation 작업 분할 샘플](https://github.com/guillaumeblanc/ozz-animation/blob/master/samples/multithread/sample_multithread.cc)을 참고한다. 수집과 분배를 위한 새 전역 대기가 생기거나 GT 소비 시각이 늦어지면 채택하지 않는다. 과거 비행 워커 전환에서 궤적 GT만 줄고 전체 프레임 개선이 뒤집힌 점이 이유다.

## 3. 착지와 공격은 무엇을 기다리는가

### 착지와 의상

Flow77~79의 뒤 구간에서 GT `EventWait/Cloth` 최댓값은 각각 16.84 / 18.96 / 16.51ms였다. 렌더 스레드 `EventWait/Visibility`도 최대 25.3 / 22.0 / 16.6ms였다. Flow80의 뒤 구간은 가시성 대기가 반올림해 0.0ms인데도 최장 프레임이 58.02ms였다. 각 열의 최댓값은 서로 다른 프레임일 수 있다. 대기 이름만으로 원인이나 절감량을 정하지 않는다.

- 설치본 `Runtime/Engine/Private/Components/SkeletalMeshComponent.cpp`의 `RegisterClothTick`은 기본 틱·물리 종료를 선행 조건으로 둔다. `UpdateClothTickRegisteredState`와 `HandleExistingParallelClothSimulation`을 보면 완료 대기가 틱 안, 종료 틱 또는 프레임 끝 동기화로 이동할 수 있다. [프로젝트의 관찰 조건](../../../Source/Project_JCharacter/Private/Components/Project_JModularMeshComponent.cpp#L246)과 실제 작업의 소유자·등록 세대부터 맞춘다.
- 한 작업의 **선행 포즈 완료 → 예약 → 실행 시작 → 솔버 종료**에 최초 결과 요청 시각과 쓰기 완료 시각을 표시한다. 요청이 종료보다 먼저 올 수 있다. [Task Graph Insights](https://dev.epicgames.com/documentation/en-us/unreal-engine/task-graph-insights-in-unreal-engine-5)의 실행 경로에 큐 체류, GT의 실제 대기 구간, 쓰기 및 렌더 제출을 겹쳐 본다. 실행 중 다른 작업을 처리한 시간은 순수 유휴와 구별한다.
- **선행 포즈가 늦으면** 로컬 의상에 필요한 포즈에 원격 캐릭터의 완료가 실제 선행 조건으로 묶이는지 확인한다. 불필요한 집단 대기가 발견된 경우에만 해당 소유자 단위로 분리한다. 게임 시뮬레이션에 필요한 순서와 천의 실제 부모 포즈를 보존한다. [CD Projekt RED의 GDC 2023 발표](https://media.gdcvault.com/gdc2023/Slides/Buildingnightcity_Tremblay_Charles.pdf#page=64)는 각 캐릭터의 포즈가 끝나면 다음 스키닝 작업을 예약한 사례다.
- **솔버 실행이 길면** 로컬 한 벌의 충돌 후보·제약 종류·입자 수·반복 횟수·서브스텝과 시간 변화를 구분한다. 먼저 같은 충돌 결과를 내는 중복 질의를 찾는다. 자기 충돌이 켜져 있고 실제 상위 비용일 때만 [2026년 곡률 기반 자기 충돌 연구](https://www.mdpi.com/2227-7390/14/9/1504)를 참고한다. 논문의 대형 XPBD 격자와 이 프로젝트의 의상은 규모와 솔버가 다르다. 렌더 메시를 유지한 단순 물리 메시 실험도 별도 품질 변경으로 기록한다.
- **렌더 제출이 늦으면** [모듈 캐릭터 방식 비교](https://dev.epicgames.com/documentation/en-us/unreal-engine/working-with-modular-characters-in-unreal-engine)대로 리더 포즈 공유 이후에도 남는 프록시·섹션·그림자 제출을 센다. 원격 고정 조합의 비물리 부품만 제작 시 묶는 방법을 검토한다. 장비 변경, 소재·염색, Nanite·LOD, 소켓·경계, 그림자와 스트리밍 비용을 확인한다. 런타임에서 전투 진입 때 메시를 합치지 않는다.

### 동시 공격

[마스터 ABP와 연결 레이어 분석](../Reports/ProjectJ_MMO_Animation_GT_2026-12-14.md)에서 과거 Flow39 공격의 전체 검색 비용은 작았고 워커의 Steering·전환 입력이 두드러졌다. 그 뒤 코드가 바뀌었다. Flow77~79에서 전원 진입 시 궤적 요청 중앙값은 200 / 199.5 / 200건, 이동 그래프 평가 중앙값은 142 / 132 / 140명이었다. 두 계측점은 시점과 의미가 다르다. 차이를 그대로 낭비 건수로 쓰지 않는다.

1. [UAF 슬롯](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNode_UAFSequenceSample.cpp#L1395)은 이미 원본 가중치가 충분할 때만 원본 포즈를 평가한다. [Update](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNode_UAFSequenceSample.cpp#L1638)는 상태와 시간 진행을 맡고, [원격 시계 전용 갱신](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L258)은 완전히 덮인 단일 몽타주 등 제한된 조건만 허용한다. 블렌드 인 중 원본 포즈를 끄거나 시간 진행을 멈추지 않는다.
2. [Guerrilla의 Decima 그래프 사례, GDC 2025](https://d3d3g8mu99pzk9.cloudfront.net/BryanKeiren/Bryan_Keiren_Nodes-and-Native.pdf#page=80)처럼 활성 입력 판정과 실제 계산을 구분한다. 스티어링·전환·후처리별로 준비한 값과 실제로 읽은 값을 같은 인스턴스·입력 세대·평가 순번으로 묶는다. **첫 후보는 같은 평가 안에서 여러 노드가 같은 순수 값을 다시 계산하는 경우**다. 확인된 값만 기존 프록시에 한 번 계산하고 [Fast Path](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-optimization-in-unreal-engine)로 읽는다. 전환 이력·동기 마커·노티파이를 쓰는 호출은 유지한다.
3. 발 접지는 [당시 코드에서 이미 평가 전용으로 분리](https://github.com/dpqksr5501/Project_J/blob/80f50078dd4f4fc0e60148d92edb25c100841edf/Source/Project_JCharacter/Private/Animation/Project_JRetargetAnimInstanceProxy.cpp#L96)돼 있다. 이동 확정 전에 만든 접촉 평면을 확정 후 재사용하지 않는다. 수요가 달라지는 조기 루트 모션 갱신, 같은 프레임 재진입, 후처리와 실제 리타겟을 따로 검증한다. [Environment-aware Motion Matching, SIGGRAPH Asia 2025](https://joseluisponton.com/assets/pdf/emm_siggraphasia2025.pdf)는 궤적·포즈·환경 의존성을 함께 다루는 예다. 여기서는 바닥과 접점 검증에 적용한다. 원격 표시가 서버 이동을 재계획하지 않는다.

### 60fps가 필요할 때 바꿀 구조

**가장 큰 설계 위험은 많은 원격 캐릭터가 동시에 이벤트를 받을 때, 평소 줄였던 작업이 같은 프레임에 다시 몰리는 것이다.** [긴급 갱신이 URO를 끄는 경로](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L703)와 평가 인원 증가는 확인했다. 각 요청이 실제로 어떤 갱신을 늘렸는지는 현행 추적이 더 필요하다. 점프 첫 지연과 전원 공격의 지속 비용은 별개의 목표로 관리한다. 공격 60fps가 목표라면 낙하 개선 결과를 기다릴 이유가 없다.

**구조 변경의 경계는 원격 캐릭터의 표시다.** 서버 권위, Iris, 소유자 Mover와 실제 판정은 유지한다. [Epic Mass의 표현·시뮬레이션·복제 LOD 구분](https://dev.epicgames.com/documentation/en-us/unreal-engine/overview-of-mass-gameplay-in-unreal-engine)과 [넷마블 제2의 나라의 중요도·URO 적용](https://www.unrealengine.com/developer-interviews/ni-no-kuni-cross-worlds-pushes-the-boundaries-of-what-a-mobile-mmorpg-can-be?lang=ko-kr)을 참고했다. 이미 프로젝트에 있는 조정기와 예산 정책을 이용한다. 두 사례는 구조의 근거이며 이 시험의 성능 기준으로 사용하지 않는다.

| 단계 | 해야 할 일 | 선택·중단 조건 |
|---|---|---|
| 1. 현재 구조에서 먼저 검산 | 기존 조정기에 요청자·세대·시각·시계·현재 포즈·소켓·후처리 요구를 연결한다. 같은 평가에서 값이 같은 읽기 전용 입력의 반복 준비만 줄인다. | 동시 공격에서 실제로 없앨 GT 배타 시간과 워커 완료를 앞당길 수 있는 구간을 분리한다. 겹치는 시간을 제외한 최대 이득도 목표 차이보다 작으면 작은 최적화만으로 목표를 달성한다고 계획하지 않는다. |
| 2. 원격 표시 소비자를 분리 | 현행 이벤트 순번과 재생 시계가 캐릭터별 시작·취소·재생 위치를 소유한다. 표시 경로는 확정 이동·동작·블렌드·위상·외형 세대를 읽는다. 움직임의 첫 표시와 필수 피드백은 즉시 처리한다. 같은 입력 세대에서 파생값만 재사용한다. | 로컬·근접 위협·대상·파티, 판정·루트 모션·물리·실제 소켓·동기 마커·그래프 노티파이 요구는 전체 경로를 보호한다. 카메라만으로 판정하지 않는다. |
| 3. 지원하는 일반 원격의 CPU 표시 | 가능 여부만 먼저 센다. 승인된 동작과 외형에서만 개별 클립·위상과 필요한 본·곡선을 배치 계산한다. 원본 그래프·연결 레이어·후처리 중 출력이 완전히 대체되는 부분의 실행을 실제로 끝낸다. | 소비자가 있거나 전환 이력·보정·접지·장비를 복원할 수 없으면 기존 경로를 유지한다. CPU 쪽만으로 목표를 달성하면 여기서 멈춘다. |
| 4. 원거리 GPU 표시 | 3단계와 같은 입력을 쓰고, CPU 포즈가 불필요한 장기 체류 집단만 다음 절의 GPU 후보로 비교한다. | 평상시와 동시 진입을 따로 센다. 진입 순간 전부 탈락하면 전원 공격 해법에서 제외한다. |

2~4단계는 동일 캐릭터를 한 번만 갱신하고 표시 소유자는 항상 하나로 둔다. 가벼운 경로를 위한 별도 서버 프로토콜이나 두 번째 몽타주 시계를 추가하지 않는다. 첫 표시는 현행과 같은 시점이어야 한다. 상태 복구가 불가능한 클립은 처음부터 제외한다. 품질을 바꾸는 본 축소·저주기 표시는 별도 비교로 표시한다. 원격 공격 슬롯 공유, 기존 블렌드 허용치 완화, 본 재개 시각 분산을 다시 시도하지 않는다.

## 4. GPU를 활용할 조건과 장기 구조

**GPU 이관은 CPU가 결과를 언제 필요로 하는지로 판정한다.** [UE 5.9의 스키닝 경로](https://dev.epicgames.com/documentation/en-us/unreal-engine/skeletal-mesh-rendering-paths-in-unreal-engine)는 이미 GPU에서 정점 변형을 수행할 수 있고 [프로젝트도 Skin Cache 셰이더를 컴파일한다](../../../Config/DefaultEngine.ini#L252). 사용한 패스와 모든 메시의 실제 캐시 적중은 별도 확인 대상이다.

- **지금 보류** · 점프 궤적은 한 캐릭터 안에서 다음 단계가 직전 상태에 의존한다. 캐릭터끼리 병렬화해도 현재 CPU 그래프에서 소비하려면 GPU 제출 후 결과가 돌아오기를 기다리거나 한 프레임 전 입력을 써야 한다. 첫 방식은 추가 동기화, 둘째 방식은 반응 시점 변화가 생긴다. 착지의 천과 원격 공격의 후처리도 CPU 소비자가 그대로 남아 있는지부터 확인한다.
- **조건부 진행** · 최종 소비자가 GPU이고 CPU 원본 갱신을 끌 수 있는 경우다. GPU가 한가해 보이는 720p 한 장면으로 판단하지 않는다. 한 번에 하나씩 CPU에서 없어진 작업, CPU 제출·전환 비용, GPU와 렌더 스레드의 증가, 최종 프레임과 입력부터 첫 표시까지의 시간을 비교한다.

### 현재 장비 경로로 해결되지 않는 이유

[GPU P1](../Reports/ProjectJ_GPU_P1_2026-12-13.md)에서 모드 0과 3의 프레임 중앙값은 41.44 / 46.16ms, GPU는 6.20 / 6.01ms였다. 이전 빌드 각 1회다. 직접 재생 파츠 누적 589건, 비교 시퀀스 추출 474건, 전신 진행 0명이었다. 성능 차이 전부를 GPU 탓으로 돌릴 수 없지만 **전신 CPU 평가를 대체하지 못한 이유**는 확인된다.

- [장비 코드](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L480)는 CPU 포즈를 샘플링해 비교한다. [전신 진행](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L646)은 CPU가 이미 포즈를 유지한 프레임에만 가능하다. 후처리, 연결 인스턴스, 추가 부착물 등은 제외 조건이다. Flow77~80의 `pose_routes.csv`에서도 각 실행의 리더 200개 모두 318본, `ABP_Player_Master`와 `ABP_Spellblade_Body` 후처리였다. 현재 경로는 후처리 조건만으로도 막힌다.
- 이 방식은 전원 공격의 블렌드 인, 원격 점프의 궤적 예측, 착지 중 천 완료를 해결하지 않는다. 기존 검사를 느슨하게 만들면 머리·손·발·장비가 서로 어긋날 수 있다. `ProjectJ.Player.GPUOutfit=0`을 유지한다.
- [UE 5.9 릴리스 노트](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-5-9-release-notes?application_version=5.9)의 Mass Animation and Movement는 실험 기능이다. 설치본 `MassRepresentationAnimationProcessor.cpp`의 소비자는 Client와 Standalone에서 GT를 요구한다. `AnimSequenceTransformProviderBuilder.h`와 `AnimSequenceTransformProviderData.h`에는 레이어, Blend Space, 수동 위치·가중치와 트랙 수명 API가 있다. `Renderer/Private/Skinning/AnimSequenceTransformProvider.cpp`의 `EvaluateConcatenateScatter`는 `ERDGPassFlags::Compute`다. 실제 큐 중첩은 캡처해야 한다.

### 장기 후보 — 원격 표시가 사용할 자료를 제작 단계에서 결정한다

적용 대상은 **원거리에서 반복 동작을 오래 유지하고 CPU 포즈 소비자가 없는 외형 조합**이다. 지금 측정한 200명 전투에 이 조건을 만족하는 인원은 확인되지 않았다. 기존 Actor, Iris, Mover와 전투 상태의 소유권은 유지한다. 별도 Mass 시뮬레이션으로 동일 캐릭터를 다시 움직이지 않는다.

| 소유자 | 책임과 인계 |
|---|---|
| 제작·Cook | 동일한 골격과 메시 조합마다 지원 클립, 블렌드, 필수 곡선·속성, 부착물, 물리·후처리 요구, 보수적 경계, 이전 포즈 복원 가능 여부를 검증한다. 원본·버전이 달라지면 승인을 무효화한다. 변경이 잦은 장비 조합을 무제한으로 굽지 않는다. |
| 서버·소유자 CPU | 이동·충돌·판정·루트 모션·예측·취소의 권위를 유지한다. 베이크가 없는 공격은 실제 소켓을 쓴다. GPU 결과를 판정이나 같은 프레임의 CPU 소켓 요청에 회수하지 않는다. |
| 원격 클라이언트 CPU | 기존 조정기가 로컬·파티·대상·위협·긴급 갱신·물리·소켓·리타겟·동기 상태를 보호한다. 한 명당 표시 소유자는 하나다. 시간·순번·취소는 기존 상태에서 읽는다. 정확한 이벤트를 유지하려면 전체 그래프가 필요한 조합은 제외한다. |
| GPU 표시 | 지원 조합에 한해 클립 ID, 개별 시각·위상, 레이어 가중치, 월드 변환과 이전 변환을 일괄 제출한다. 본·행렬과 스키닝 결과를 GPU에 남긴다. 정상 상태에서는 해당 캐릭터의 CPU 원본 그래프 평가, 후처리, 파츠별 포즈 대조·행렬 포장과 기존 렌더 제출이 실제로 사라져야 한다. |

**전환은 세 단계로 검증한다.** 먼저 CPU 표현을 유지한 채 실측한 적격 인원·지속 시간·탈락 사유만 센다. 그다음 소수 표본에 한해 기준 포즈와 GPU 결과를 비동기로 비교한다. 마지막으로 준비된 트랙·프록시·소재를 모두 확보한 대상만 프레임 경계에서 표시 소유권을 넘긴다. 화면 복귀, 근접, 새 소켓 요구, 장비 교체와 취소에는 같은 시각의 CPU 포즈를 복원한 뒤 넘겨받는다. 그 프레임에 복원할 수 없는 임박한 요구가 있으면 진입을 막는다. 전환 중 이중 표시·노티파이 중복을 금지한다. 준비 실패·월드 해제·재접속 시 세대로 늦은 제출을 무효화하고 트랙과 자원을 반환한다.

**손익 계산**에는 CPU에서 사라진 작업이 프레임 완료를 얼마나 앞당겼는지, 남는 GT 분류·렌더 제출, 복귀 비용, GPU 패스·장벽, 업로드 바이트와 상주 VRAM을 넣는다. 예를 들어 199명 × 318본 × 48바이트의 전체 현재 행렬은 약 3.04MB, 1명당 64바이트의 제어값만 갱신하면 약 12.7KB다. 둘 다 계산 예시다. 실제 팔레트 크기, 이전 변환, 별도 월드 변환과 분할 업로드는 캡처로 센다. 새 표시의 안정 구간에서 프레임당 순이득이 `s` ms이고 진입·복귀의 추가 비용이 `c` ms라면 지속 프레임이 `c/s` 이하여서 비용을 회수하지 못하는 집단은 제외한다. `s ≤ 0`이거나 복귀 한 프레임이 악화돼도 중단한다.

- [Ubisoft의 Trials Rising 발표](https://media.gdcvault.com/gdc2019/presentations/Drazhevskyi_Oleksandr_GPU_Driven_Rendering.pdf#page=54)는 애니메이션과 스켈레톤 데이터를 소비 지점에 둬 전송과 동기화를 줄인 사례다. 55쪽 Xbox One 혼합 장면에는 스킨 인스턴스 877개가 포함됐다. 해당 표의 런타임 CPU는 5.89→5.53ms, GPU는 17.95→18.06ms였다. 이관에 성공해도 게임 전체가 그만큼 빨라진다는 보장은 없다. [marrow 공개 구현](https://github.com/jesta88/marrow)은 CPU와 GPU가 같은 원본을 쓰고, 베이크한 행렬 사이에서 발생하는 근사와 승격 조건을 명시한다. [ozz 부분 블렌드](https://github.com/guillaumeblanc/ozz-animation/blob/master/samples/partial_blend/sample_partial_blend.cc)는 로컬 공간 본별 혼합 후 모델 공간으로 변환한다. 서로 다른 계산 순서의 결과가 일치한다고 간주하지 않는다.
- [Sun·O’Sullivan, CVM 2026](https://iccvm.org/2026/files/papers/400.pdf)은 한 캐릭터와 단순 동작에서 거리와 표현 방식의 영향을 분석했다. [Smooth Movers](https://diglib.eg.org/bitstreams/83e79b29-6e59-451c-8a3a-a1a377d0d793/download)는 동작 복잡도와 속도에 따라 부드럽게 느끼는 갱신률이 달라짐을 보였다. 거리와 화면 면적 외에 돌진·회전·피격, 실루엣과 접촉 시점을 따로 평가한다. 원경용 임포스터와 VAT는 가까운 교전의 대체재에서 제외한다.
- [Epic RDG](https://dev.epicgames.com/documentation/en-us/unreal-engine/render-dependency-graph-in-unreal-engine), [AMD UE 성능 가이드](https://gpuopen.com/learn/unreal-engine-performance-guide/)와 [GPU 동기화 지침](https://developer.nvidia.com/blog/advanced-api-performance-synchronization/)에 따라 현 장비는 RGP로 그래픽·컴퓨트·복사 큐, 장벽과 대기를 분리한다. 720p 외에 목표 해상도와 약한 GPU에서도 비교한다. 이번에는 GPU 큐 캡처가 없다.

### GPU로 먼저 실험할 수 있는 별도 장면

혼합 직업의 대규모 타격에서 효과 시스템 생성·관리가 실제 상위 비용으로 드러나면 [기존 타격 큐](../../../Source/Project_J/Audio/Project_JGameplayCue_BudgetedImpact.cpp#L43)를 쓴다. 동일한 예산 승인과 동일한 효과 수에서 기존 풀 → [Niagara Data Channels](https://dev.epicgames.com/documentation/en-us/unreal-engine/niagara-data-channels-overview)의 공간별 리스너와 CPU 입자 → 동일 리스너와 GPU 입자 순으로 비교한다. 묶음 처리와 입자 이관의 효과를 분리한다. [Niagara 지침](https://dev.epicgames.com/documentation/en-us/unreal-engine/scalability-and-best-practices-for-niagara)처럼 GPU 입자에도 CPU 시스템 작업이 남는다. 전용 리스너와 실제 출력은 기존 P1에서 미확인이다. 필수 경고·본인 피드백·소리, 공간 경계 중복, 유휴 해제, 반투명 픽셀 비용을 검증한다.

[ML Cloth](https://dev.epicgames.com/documentation/en-us/unreal-engine/machine-learning-cloth-simulation-overview)는 학습 데이터와 입력 골격 포즈를 요구한다. 현재는 어떤 의상의 어떤 계산이 완료를 막는지 확인되지 않았고, 다양한 장비·급회전·착지·텔레포트 검증 비용도 든다. 이 단계에서 전용 GPU 천 솔버, ML 모델과 GPU 모션 검색을 새로 만들 이유는 약하다.

## 5. 재시도하지 않을 실험과 별도의 서버 문제

| 과거 결과 | 이번 결정 |
|---|---|
| [공격 슬롯 공유](../Reports/ProjectJ_Crowd_Attack_Pose_2026-12-13.md)로 실제 샘플 619건을 생략했으나 33.33ms 초과가 15/18 → 16/17, p95가 64.91 → 76.25ms였다. | 제거한 공유 경로를 되살리지 않는다. 이번에는 한 질의 안의 반복 처리만 줄이고 캐릭터별 궤적과 시간을 보존한다. |
| [비행 예측 워커 전환·망토 틱 우선순위](../Reports/ProjectJ_MMO_Combat_Followup_2026-12-12.md)에서 전체 이득이 재현되지 않거나 실행 시작이 더 늦어졌다. [본 재개 분산](../Reports/ProjectJ_MMO_CPU_2026-12-14.md)과 코어 제한도 다른 구간을 악화시켰다. | 스레드 위치, 긴급 요청의 길이, 동시 이벤트 시각과 코어 수를 바꾸지 않는다. 스케줄링은 실제 선행 관계가 잘못 붙은 경우에만 변경한다. |
| [비동기 스키닝·가림 판정](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#L376), [가시성 작업 배치](../Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md#L61)는 GPU 꼬리 지연, 메모리, 렌더 스레드 비용까지 함께 개선하지 못했다. | 엔진 기본값을 유지한다. 캐릭터 수를 숨기거나 대기 위치만 옮겨 얻은 수치를 채택하지 않는다. |
| [이동 직렬화 변경](../Reports/ProjectJ_MMO_PreGPU_2026-12-14.md), [패킷 확대](../Reports/ProjectJ_MMO_CPU_2026-12-14.md), [Flow65~69](../Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md#L144)는 전송 성공·공백·사용량을 안정적으로 함께 개선하지 못했다. | [프로토콜 27](../../../Source/Project_J/Project_J.h#L23), [30Hz·100,000 B/s·Iris 기준 최소 2틱·정원 127](../../../Config/DedicatedServerEngine.ini)과 일반 3패킷을 유지한다. |
| 0.65초 부근의 서버 병목은 본 평가 재개 추정과 달리 동시 전진 시 외형 파츠 경계 계산이었다. [조건부 리더 경계 재사용](../Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md#L159)으로 해당 시점 비용이 줄었다. | 현재 조건 검사를 보존한다. 서버의 안전한 경계 단축을 화면·그림자가 필요한 클라이언트에 일괄 적용하지 않는다. |

**수신 공백은 독립 목표다.** Flow77 / 78 / 79의 원격별 최대 디코드 경과 p95는 점프 287.51 / 243.83 / 289.69ms, 공격 209.72 / 204.00 / 215.36ms였다. 점프에서 250ms를 한 번이라도 넘긴 원격 인원은 25 / 6 / 100명이었다. p95가 통과해도 개별 정지는 남는다. 프레임이 짧아지면 관찰 횟수도 늘 수 있으므로 [관찰값](../../../Scripts/Validation/Summarize-MoverCrowd.py#L265)과 연속 디코드 간격, 서버 시뮬레이션 프레임 차이를 함께 본다. RTT·손실률로 환산하지 않는다.

다음 서버 분석은 44단계 첫 표식 기준 약 1.3초의 198~199개 강제 갱신과 애니메이션 증가를 분리한다. 발신 요청자·상태 변경 → Iris 후보·선택 → 쓰기 성공과 공간 부족 → 연결별 flush → 클라이언트 디코드·보간 → 첫 표시를 연결한다. 동일 객체·세대·틱의 중복 요청인지 독립 객체 199건인지 먼저 가린다. 후자는 요청 병합으로 줄지 않는다. [Iris 우선순위](https://dev.epicgames.com/documentation/unreal-engine/iris-prioritization-in-unreal-engine?lang=en-US)는 이미 누적되므로 동일한 나이 점수를 덧붙이지 않는다. [Networking Insights](https://dev.epicgames.com/documentation/en-us/unreal-engine/networking-insights-in-unreal-engine)에서 패킷과 필드 점유량을 확인한다. 서버 표식 간격, 엔진 프레임, 연결별 송신 처리 종료와 실제 패킷 도착은 구별한다. 같은 PC에서 진행할 수 있고 별도 물리 서버를 전제하지 않는다.

## 6. 검증과 채택 기준

### 비교 실험에서 먼저 분리할 변수

우선 같은 빌드로 아래 앞 두 행을 측정하면 **보이는 인원 때문에 느린지, 동시에 행동하는 인원 때문에 느린지**를 구분할 수 있다. 현행 네트워크 시험은 명단과 시점 등이 고정돼 있다. 아래는 후속 설계이며 현재 실행기에서 이 모든 조합이 지원된다는 뜻은 아니다.

| 답할 질문 | 바꾸는 항목 | 고정하거나 기록할 항목 |
|---|---|---|
| 한꺼번에 행동해서 느린가 | 같은 200명 중 공격자 또는 점프 인원을 0 / 25 / 50 / 100 / 200명으로 바꾼다. 전원 동시와 실제 입력 시각 분포를 따로 본다. | 카메라·직업·화면 크기·명단·네트워크·품질을 고정한다. 같은 길이의 이벤트 기준 창과 실제 동시 재생 창을 모두 집계한다. |
| 화면에 들어온 인원이 원인인가 | 명단·시뮬레이션·동작 시각을 고정하고 카메라만 바꿔 전경 일부·전원·시야 밖·급회전을 비교한다. 이후 기본 복제 정책을 별도 비교한다. | 카메라 변경으로 복제 집합이 달라지지 않았는지 검사한다. 최근 렌더·화면 투영 크기·주 뷰 가시성·실제 픽셀 기여 표본·LOD·포즈 나이·복귀 첫 프레임을 구분한다. 픽셀 검증은 별도 캡처에서 수행한다. |
| 목표 기기에서도 GPU 여유가 있는가 | 화질 정책과 LOD를 고정한 720p와 목표 해상도를 먼저 비교한다. 그 다음 효과 1과 2의 포즈 설정 및 선택 효과만 각각 분리한다. | 같은 뷰, 내부 해상도 비율, 그림자·후처리, GPU 패스·큐·VRAM, GT와 렌더 제출을 기록한다. 기기 등급·목표 해상도는 아직 미정이다. |
| 실제 플레이를 대표하는가 | 고정 시험과 별도로 게임 카메라·실제 월드·혼합 직업·지속 연계·표적 전환·회피·피격을 본다. 프로세스 동시 부하와 계측 비용은 각각 대조한다. | 입력부터 최초 표시, 취소 반영, 원격 포즈 나이, 서버 송신·디코드 공백, 연속 지연을 본다. 로컬 동시 실행을 유지하되 스레드 선점과 대기 시간을 구분한다. |

**제품 판단 제안** · 일상 전투 60fps와 극단적 동시 전투 30fps를 우선 별도 기준으로 보고, 전원 60fps의 부족분도 계속 표시한다. 평균적인 p95가 통과해도 연속 초과 수와 최장 시간을 함께 공개한다. 기준을 만족하려고 공격 입력을 지연시키거나 캐릭터를 숨기지 않는다. 실제 동시 전투 빈도와 최소 사양이 정해지면 기준을 갱신한다.

### 변경 전후 채택 절차

1. **조건을 다시 맞춘다.** [기존 비교 기준](../Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md#다음-최적화의-비교-기준)과 Flow80의 `manifest.json`을 참고해 현행 빌드에서 새 대조군을 만든다. 직접 골격 200명·동일 카메라·같은 품질과 의상·실제 2연결, `RemotePoseHold=2`, 화면 추가 예산 0, GPU 장비 0, 캡처 없음으로 맞춘다. 새 실행 이름과 빈 포트를 사용한다. UBT나 관련 프로세스가 실행 중일 때 추가 빌드를 시작하지 않는다.
2. **원인을 먼저 좁힌다.** 진단 추적에서 2절 기준을 확인한다. 조건을 충족하면 일반 경로와 계산 단축 경로를 같은 바이너리 안에서 선택하도록 설계한다. 동등성 비교용 이중 실행, 전체 추적과 화면 녹화는 성능 실행에서 뺀다.
3. **교차 반복한다.** 제안은 A=기존, B=변경으로 A–B–B–A와 B–A–A–B를 교차해 총 3블록, 조건당 6회다. 각 블록에서 가까운 A/B를 짝짓고 순서별 차이, 같은 조건의 실행 간 편차와 이상치를 함께 기록한다. 실행별로 표본 수·중앙값·최근접 순위 p95·최대·예산 초과 수와 합을 남긴다. 프레임을 한데 섞어 독립 반복 횟수를 늘리지 않는다.
4. **첫 실험의 주 지표**는 점프 초반 0~0.75초의 30fps 예산 초과분 합계다. 현재 기준에서 드문 지연을 놓치지 않기 위해 택했다. 제안하는 문턱은 짝 차이 중앙값이 대조군 중앙값의 20%와 대조군 중앙절대편차의 2배 중 큰 값을 넘고, 6쌍 중 5쌍 이상에서 감소하는 것이다. 대조군에서 지연이 재현되지 않으면 결론을 보류한다. 이는 채택용 운영 기준이며 통계적 유의성이나 성능 보장이 아니다.
5. **다른 비용으로 옮겨갔는지 확인한다.** 점프 전체와 뒤 구간, 이동·공격 진입·전원 재생·복귀의 최장 프레임, p95와 초과분을 함께 본다. 워커 큐, GT 완료 대기, 렌더·GPU·메모리, 서버 틱·송신 간격·전송량과 양쪽 수신 공백이 반복해서 악화되면 보류한다. 상이한 호출당 시간만으로 채택하지 않는다.
6. **정확성은 필수다.** 200명 최근 렌더 기록·주 화면 기여 표본과 동시 몽타주, 원격 199명 관측, 소유자 보정·취소·노티파이 순서, 실제 소켓, 접지와 의상, 카메라 급회전, 복구 첫 프레임을 확인한다. 수치 불일치·중복 표시·이벤트 유실이 한 번이라도 있으면 후보를 끈다. 별도 장비, 손실·지터, 혼합 직업과 리타겟, 패키지, 실접속 200명은 이번 근거로 검증되지 않았다.

### 수치 재현 메모

- 로컬 `Saved/Validation/GroupD_20260910/Flow{번호}`의 `verification.json`, `Client1/Rendered/{frames,pose_routes,remote-receipts}.csv`와 `Client1User/Saved/Profiling/CSV/Profile*.csv`를 읽었다. Flow62~64, 72~74는 앞뒤 경향 확인에만 사용했다. 새 플레이 기록은 생성하지 않았다.
- [관찰기](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L950)의 누적 카운터 차이를 사용했다. 4단계에서 `phase_game_s`로 구간을 나눈 뒤 궤적 집계에만 `trajectory_interval_end_frame − trajectory_interval_start_frame = 1`을 요구했다. 여러 프레임에 걸친 단계 첫 행을 제외했다. 원격 시간과 횟수는 각각 전체에서 로컬을 뺀다. 호출당 µs는 `1000 × 원격 ms 합 / 원격 호출 수 합`이다. 최대는 개별 호출이 아니라 한 관찰 간격 내 원격 호출의 합에서 구했다.
- 전원 공격은 5단계에서 `rendered_actors = montages = 200`인 행, 진입은 첫 동시 관찰의 `elapsed_s`부터 0.2초 미만이다. [집계기 방식](../../../Scripts/Validation/Summarize-MoverCrowd.py#L326)대로 UE CSV 끝의 최종 헤더와 연속 GT·프레임 값 쌍을 사용했다. GT 차이 0.0002ms, 프레임 차이 0.25ms 이내에 맞는 연속열이 각 단계에서 하나임을 확인했다. `frame_delta_ms`는 직전 간격이다. 같은 행의 GT 배타 시간과 GPU 시간을 더하거나 최대끼리 빼지 않았다.
- Flow51의 `GTSync/Clock.csv`에서 관찰자 3,841개를 행 순서대로 연결했다. 점프 466행의 연속 465쌍에서 엔진 시작점 차이와 다음 행 간격의 절대 오차 중앙값은 0.0033ms였다. 이 추적의 제한은 [당시 기록](../Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md#원인-확인용-추적)에 있다. 추적만으로 개별 작업의 인과관계를 확정하지 않았다.
- 원본 `Flow51/Client1.utrace`의 분석 전후 SHA-256은 `8B70238C1C212EF237E182BF0D24F614EE1073EC57D9AA99D112B32DF2A7CE4E`로 같다. UE 5.9 Unreal Insights의 `TimingInsights.ExportTimingEvents`로 79.1311153~79.4733634초, 80.3311701~80.6942418초, 87.3197851~87.5263162초를 읽었다. 공격은 첫 전원 관찰부터 7개 틱 전체를 포함해 [이전 시작점 간격 비교](../Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md#L56)와 끝점이 다르다.
- `ThreadName,TimerName,StartTime,EndTime,Depth`로 GT 전체와 별도 전체 스레드의 천·궤적 타이머를 확인했다. 구간 경계에서 자른 GT 이벤트 515,808개의 깊이와 부모 시간 포함을 검사했다. 틱 합은 `FEngineLoop::Tick` 범위 합, 배타 시간은 직계 하위 범위를 뺀 값이다. `WaitUntilTasksComplete`는 모두 `STAT_EndParallelClothTask` 안이었다. 로컬 파일 분석과 내보내기는 완료됐다. Trace Server 시작 경고, MemAlloc 태그 오류, 초기 TaskId 0 건너뜀과 프레임 메타데이터 중복 경고가 있어 메모리·작업 ID 기반 해석은 제외했다.
