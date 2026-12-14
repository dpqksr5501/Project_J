# 200명 동시 이륙·착지, 방향 재선택과 접속 지연 원인 점검

2026-12-15 · 기준 `80800543` · 공식 Epic Games UE 5.9.0 CL 61469031 · Development Editor -game · D3D12 1920×1080 · Ryzen 7 9800X3D / Radeon RX 9070 XT

**동시 전환 때 첫 포즈를 새로 만드는 캐릭터가 집중되고, 그 직후에도 긴급 갱신이 겹친다.** 방향 전환은 추가 블렌드를 만들지만, 반전이 없어도 병목이 재현됐다. 게임 스레드의 준비·완료 비용과 워커 완료 대기가 모두 관측됐다. 일부 워커가 유난히 오래 걸리는 이유는 추가 확인이 필요하다. 접속 중 354.14ms 경고는 다른 사건이다.

같은 PC에서 전용 서버와 실제 클라이언트 2개를 실행했다. 플레이어 200명 중 198명은 서버가 조종한다. 전체 명단을 복제하는 부하 시험이며 200개의 독립 접속이나 외부망을 재현하지 않는다. 90~96차 모두 Niagara 132개를 예약했고, 점프와 혼합 전투 각 단계에서 활성 최대 128개를 확인했다. NPC 32기의 공격 몽타주는 점프 단계에서 0개, 혼합 전투 단계에서 최대 32개였다. 점프와 전투 최대 부하가 동시에 발생한 수치로 읽지 않는다. 화면 캡처 없이 측정했고 단위는 별도 표기가 없으면 ms다. 진단과 시험만 추가했다. 게임 정책, 리그, 저장된 프리셋, 엔진 바이너리는 바꾸지 않았다.

## 방향 전환 가설

[네트워크 입력](../../../Source/Project_J/Testing/Project_JNetworkLoadFixture.Rendered.inl)은 원래 이동 단계에서 1초 간격으로 +X / −X를 반복하고, 점프 단계가 시작되면 +X로 돌아가 1초 후 다시 −X를 지시한다. 서버가 조종하는 198명과 각 소유 클라이언트의 단계 시계는 독립적이다. 로컬 1명과 원격 199명이 같은 프레임에 물리 전환하는 조건은 아니다.

[실제 공중 선택 코드](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.Air.cpp)는 [모션 매칭의 궤적 검색](https://dev.epicgames.com/documentation/en-us/unreal-engine/motion-matching-in-unreal-engine)과 구별되는 [Chooser 선택](https://dev.epicgames.com/documentation/en-us/unreal-engine/dynamic-asset-selection-in-unreal-engine)을 사용한다. 평면 속도가 10cm/s를 넘으면 실제 진행 방향과 몸 또는 목표 시선 사이 각도를 사용한다. 느릴 때 입력각을 참조한다. 공중 진입 동작 도중 방향·보행·회전 모드가 바뀌고 진입 후 최소 시간, 재선택 간격, 진행률과 프로필 조건을 통과해야 다시 고른다. 같은 클립이면 쿼리만 갱신한다. 공중 루프와 착지에는 이 재선택 조건이 성립하지 않는다.

88차 전체 추출 구간의 공중 선택 타이머는 222개였다. 모두 77.469~77.744초에 시작했고 그 뒤 80.2초까지 없었다. 초기 선택과 재선택이 합쳐져 있어 개발 빌드 CSV에 세 카운터를 추가했다.

| 실행 | 입력 | 진입 선택 | 재선택 시도 / 다른 클립 전환 | 이륙 / 착지 최대 | 33.33 초과 프레임 수 / 초과분 합 |
|---|---|---:|---|---|---|
| 94 | 직전 −X를 2초 유지 | 200 | 미기록 / 미기록 | 50.92 / 41.44 | 10 / 63.68 |
| 95 | 처음 2초 동안 125ms마다 −X / +X 반전 | 200 | 203 / 203 | 41.87 / 45.85 | 10 / 59.10 |
| 96 | 기존 1초 간격 | 200 | 19 / 19 | 49.68 / 36.27 | 10 / 74.56 |

세 번 모두 원격 199명의 이륙과 착지 각각 199건에서 첫 포즈 나이 0과 물리 모드 일치를 확인했다. 96차 기존 입력에서는 0.208초에 19회가 몰렸고, 1초의 반전 이후에는 재선택이 없었다. 이륙 GT 최대 48.45는 0.297초였다.

94차는 진입만 기록됐고 재선택 카운터 열이 생성되지 않았다. 없는 열을 숫자 0으로 채우지 않았다. 95차는 초기 0.75초에 123회, 0.75~1초에 54회, 1~1.75초에 26회가 전환됐다. 이 횟수는 캐릭터 수와 다르다. 최대 17회가 겹친 0.596초 표본의 GT는 14.02였다. 마지막 5회가 일어난 1.286초에는 일부 원격 캐릭터가 이미 착지하기 시작했다. 1.51초 표본의 GT 47.14, PostPhysics 대기 17.16에는 재선택이 없었다. 이륙의 가장 긴 GT 표본에는 13회가 겹쳐 일부 추가 비용을 배제하지 않는다.

결과적으로 반전은 실제 추가 블렌드를 만든다. 그러나 방향을 유지해도 전환 비용이 남는다. 입력별 한 번씩이며 이동 거리·프레임 배치·착지 분포도 달라진다. 반전의 영향이 항상 0이라는 결론이나 세 조건의 성능 순위를 내리지 않는다. 좌우 스트레이프, 카메라 회전, 사람의 불규칙한 입력 및 다른 직업은 별도 조건이다.

## 점프가 몰리는 구조

1. [점프 확정](../../../Source/Project_JCharacter/Private/Components/Project_JReplicatedJumpStateComponent.cpp)과 [착지 이벤트](../../../Source/Project_JCharacter/Private/Components/Project_JReplicatedAnimEventComponent.cpp)가 [갱신 조정기](../../../Source/Project_JCharacter/Private/Components/Project_JAnimationUpdateCoordinatorComponent.cpp)에 긴급 갱신을 요청한다. 프로필의 C++ 기본값은 각각 0.10초다. 새 이벤트가 오면 이전 재사용 근거를 무효화하고, 요청이 겹치면 가장 늦은 만료 시점까지 유지한다.
2. [군중 예산](../../../Source/Project_JCharacter/Private/System/Project_JCharacterAnimationBudgetSubsystem.cpp)이 조밀한 화면에서 다음 프레임의 재사용을 허용해도 [메시](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp)의 첫 포즈, 물리 모드 전환, LOD 변경, 근접·선택·파티, 게임플레이 요구 등은 보호된다. 직전 프레임에 해당 모드의 유효한 뼈가 완료되어야 다음 평가를 건너뛸 수 있다. 애니메이션 시계도 계속 돈다. 복제 이벤트 수신과 물리 전환이 어긋나면 한 캐릭터도 여러 프레임에 걸쳐 평가될 수 있다.
3. 이 때문에 처음 전환한 사람과 앞서 전환했지만 아직 보호받는 사람이 겹친다. 94차에서 0.207초에 새로 이륙한 원격 58명에 대해 화면 전체 이동 평가가 131건, 1.378초에 착지한 32명에 대해 99건이다. 91차 일반 이동의 중앙값은 18건이다. 94차에서 전환이 끝난 0.75~1초 사이에는 최대 19건, 최대 프레임 17.78ms였다. 공중 상태를 유지하는 비용과 전환 비용이 다르다.

### 가장 느린 GT 표본

94차에서 관찰자와 엔진 CSV의 연속 프레임을 `aligned_csv`로 대조했다. 프레임 간격은 다음 관찰 시점에서 닫히므로 같은 행의 GT와 프레임 최대를 임의로 짝짓지 않았다.

| 구간 | GT | GPU | 다음 간격 | GT TickPose / Refresh / Completion | EndPhysics / PostPhysics / Cloth 대기 | 병렬 평가 누적 |
|---|---:|---:|---:|---|---|---:|
| 이륙 | 49.70 | 7.90 | 50.92 | 12.31 / 1.25 / 3.89 | 3.77 / 9.57 / 0.15 | 368.69 |
| 착지 | 40.44 | 9.31 | 41.44 | 6.44 / 1.81 / 2.51 | 1.51 / 12.24 / 0.00 | 279.59 |

병렬 평가 누적은 겹쳐 실행된 작업의 경과 시간을 더한 값이다. GT 시간과 더하지 않는다. 일부 프레임에서 천이 오래 걸리지만, 위 두 표본은 천 완료 대기가 거의 없어도 느렸다. 네트워크 수신 GT 단독 시간은 0.86 / 0.47이었다. 이 수치는 수신 이후의 보간과 이벤트 처리 전체를 포함하지 않는다. 다른 실행에서는 주된 비용도 달라진다. 90차 이륙의 가장 긴 GT 표본은 TickPose 29.71, 93차는 TickPose 7.06에 EndPhysics / PostPhysics 대기 10.12 / 6.51이었다.

### 88차의 워커와 GT

Insights에서 77.0~80.2초의 모든 스레드를 추출했다. GT의 `Frame` 내부에서 직계 자식 시간을 뺀 `WaitForTasks` 시간을 집계했다. 77.72564초 프레임 39.17 중 16.30, 78.98227초 프레임 32.71 중 10.48이었다. 작업을 직접 처리하는 `ProcessUntilTasksComplete` 전체를 대기로 세지 않았다.

- 이륙의 6.37ms 대기는 워커 14의 CharacterMesh0 종료와 약 0.001ms 차이로 끝났다. 해당 메시 18.48 중 ABP_Player_Master의 GetAnimNodeReference 범위가 15.35였다. 천 시뮬레이션은 대기 종료 후에도 계속됐다.
- 착지의 7.61ms 대기와 워커 18의 CharacterMesh0 16.96이 겹쳤다. 그 안의 UAF_DecodeBones 14.18과 실제 ExecuteControlRig 0.60은 별도 구간이었다. 다른 워커의 지상 궤적 루프도 13.03에 달했다. 바깥 ControlRig 평가 범위에는 입력 포즈 평가도 들어간다.
- 77.57~77.77초 워커 GetAnimNodeReference 18,018회 중 5ms 초과는 1회였다. 78.73~79.05초 UAF_DecodeBones 4,404회 중 5ms 초과는 2회였다. 서로 다른 짧은 연산에 긴 경과 시간이 흩어졌다. 특정 함수 자체가 매번 느리다고 볼 근거가 없다.

캡처에 Task 관계와 OS 실행 구간이 없어 어떤 작업이 마지막 선행 조건이었는지, 실행 중단·잠금·실제 연산의 비율은 미확정이다. 물리 그룹 이름만으로 충돌 계산이 주범이라고 볼 수 없다. [Epic 병렬 애니메이션 완료 단계](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-optimization-in-unreal-engine), [Task Graph Insights](https://dev.epicgames.com/documentation/unreal-engine/task-graph-insights-in-unreal-engine-5?lang=en-US), [CPU 코어별 실행 기록](https://dev.epicgames.com/documentation/en-us/unreal-engine/context-switches-in-unreal-engine-5)을 기준으로 해석했다.

## 설정에서 실제 실행까지

[효과 프리셋](../../../Config/DefaultScalability.ini)의 변경은 캐릭터 비용에도 영향을 준다. 로컬 WindowsEditor 저장값은 `sg.EffectsQuality=3`이다. 기존 편집기 로그는 3 이후 2도 적용했으므로 현재 PIE의 실시간 값을 단정하지 않는다. 이번 비교는 다른 품질 항목을 통째로 바꾸지 않고 효과 품질만 지정했다. 군중 마스크를 콘솔로 강제하지 않고 Client1에서 `LastSetBy: Scalability`를 확인했다.

| 실행 | 효과 | CrowdWork / 인원 문턱 / 보존 모드 | 일반 이동 중앙값 | 이륙 / 착지 최대 | 원격 GT 궤적 최대 이륙 / 착지 | 혼합 전투 중앙값 / p95 |
|---|---|---|---:|---|---|---|
| 90 | 최상 | 0 / 0 / 0 | 19.52 | 63.46 / 57.01 | 21.09 / 2.08 | 34.12 / 42.90 |
| 91 | 중간 | 1023 / 32 / 2 | 14.29 | 39.04 / 37.29 | 1.03 / 0.97 | 24.07 / 30.77 |
| 93 | 중간 | 1023 / 32 / 2 | 15.19 | 50.67 / 48.21 | 1.01 / 1.11 | 23.70 / 30.96 |

- 중간 91차의 전체 CSV에서 낙하 예측 워커 1,952회, 공중 경계 이후 갱신 전용 507회, 두 번째 전투 몽타주 시계 갱신 1,014회였다. 점프 이륙 / 착지 창의 갱신 전용 수는 232 / 275다. 93차는 50ms 이후 복구 경로도 28회 기록했다. 조건이 맞아야 실행되므로 1023만으로 모든 비트가 효과를 냈다고 판단하지 않는다.
- 최상 90차에는 위 세 워커·애니메이션 카운터 열이 없었다. 관찰자의 원격 포즈 보존과 몽타주 전용 틱은 0건이었다. 로컬 천 우선 처리 표시는 90차 0, 91차 1이었다. 이동·점프·전투에서 두 조건 모두 원격 망토 변형 199개와 보조 정책 활성 200건을 유지했다. 첫 공격 프레임 최대도 90차 88.60, 91차 33.85로 차이가 났다. 90차의 첫 공격 창에는 GT 비동기 로딩 44.79가 있었다. 여러 정책이 함께 바뀌므로 한 기능의 순수 효과로 환산하지 않는다.
- 낮음은 포즈 문턱 32와 보존 모드 2를 사용하나 CrowdWork는 0이다. 높음·최상·시네마틱은 세 값 모두 0이다. 낮음과 높음은 설정만 확인했다. 낮음의 천 제한과 타인 효과 생략 등은 별개다. 중간 결과를 다른 프리셋에 일반화하거나 낮음이 무조건 CPU도 가장 싸다고 가정하지 않는다.
- [전신 공격 전용 경로](ProjectJ_MMO_Remote_Animation_2026-12-14.md)와 [원격 지상 그래프·신체 접촉 경량화](ProjectJ_MMO_Remote_Motion_2026-12-14.md)는 앞선 비교에서 네트워크 이득이 일관되지 않아 각각 RemoteCompact / RemoteMotion 기본값이 0이다. 90·91차의 경량 슬롯·지상 그래프·몸체 기준점·손목 공유·발 투영은 전부 0이었다. 기존 원본 동작이 남아 있다. 전용 GPU 의상과 화면 크기 예산도 이번 시험에서 사용하지 않았다. 일반 GPU 렌더링은 사용했다.
- 캐릭터 공통 메시·프로필·조정기 계약에 적용되는 정책이다. 전용 Pawn이나 자체 AnimInstance, 리타겟 구성까지 자동으로 동일한 비용이 된다는 보장은 없다. 이번 실측의 복제 인원은 Spellblade이며 다른 직업별 수치는 없다.

## 접속 경고와 숨은 로딩

원문은 `LogStreaming: Warning: Took 354.14ms to ProcessLoadedPackages`다. UE 5.9의 `AsyncLoading2.cpp` 11177~11182행은 시간 예산이 있는 비에디터 실행 경로에서 스레드의 시작 시점부터 패키지 처리까지 100ms를 초과하면 경고를 낸다. `UnrealEditor -game`도 이 경로를 탄다. 354.14ms는 89차에서 측정한 경과 시간이다. 경고 횟수 제한이나 모든 로딩 단계의 합계를 뜻하지 않는다.

로컬에 남은 숫자형 PerfDec의 Client1.log에서 첫 사례는 77차 368.49ms다. [공통 플레이어 부모 선요청](../../../Source/Project_J/World/Project_JWorldArrivalSubsystem.cpp)이 도입된 시점과 일치한다. 77~91차에서 모두 보였다. 87차는 로그 존재만 확인하고 성능 비교에서 제외한다. [경고 분석](ProjectJ_UE59_Warnings_2026-12-15.md) 때 5.9 재저장으로도 해결되지 않아 원본을 복원했다.

| 효과 중간 | 공유 클래스 요청 / 준비 | 경고 | 접속 프레임 최대 | GT FlushAsyncLoading 단독 최대 | 33.33 초과분 합 |
|---|---|---:|---:|---:|---:|
| 91 기본 | 1 / 1 | 352.27 | 412.24 | 260.98 | 1882.60 |
| 92 선요청만 끔 | 0 / 0 | 없음 | 3048.50 | 2389.28 | 4245.43 |
| 93 기본 | 1 / 1 | 367.45 | 409.06 | 267.51 | 2000.22 |

같은 게임 바이너리의 전후 대조다. 92차의 관찰자만 `ProjectJ.World.StreamSharedPlayer 0`을 적용했다. 로그에서 콘솔 적용, CSV에서 요청·준비·실패 이벤트 부재를 함께 확인했다. NPC 공급자 요청은 세 번 모두 있었다. 시작 직후 첫 샘플을 제외하고 관찰 시작 전까지 측정했다. 각 열 최대값은 별개다. 선요청을 유지한다. 경고가 새로 보이는 이유와 실제 처리 비용의 원인을 구분해야 한다.

88차 Insights의 GT에서 18.243초의 `ProcessAsyncLoading` 359.382 중 `CR_ProjectJ_Manny_FootPlacement`가 359.352, 그 안의 `ControlRigBlueprint_PostLoad`가 359.314였다. 실제 발 접지 연산이나 점프 시점의 호출과 별개다. 비동기 요청 이후에도 이 단계는 GT에서 끝내야 한다. 다른 프레임의 긴 작업도 있었다.

| 시작 초 | 바깥 구간 | 중첩 작업 |
|---:|---|---|
| 17.175 | ProcessAsyncLoading 206.21 | 같은 리그 생성 클래스 Preload 182.13 |
| 19.889 | ProcessAsyncLoading 143.73 | ABP_Player_Master CompileClassLayout 55.93 |
| 20.405 | FlushAsyncLoading 432.88 | AsyncLoadingTime 141.08, 편집기 콜백 72.87 |
| 22.491 | ProcessAsyncLoading 106.83 | GC_Spellblade_BuffTrail_C Preload 105.41 |

이 네 구간을 각각 같은 경고로 세지 않는다. 리그 그래프와 핀 PostLoad 타이머만으로 359ms 대부분을 설명할 수 없었다. 버전 변환·컴파일·디스크 중 한 가지를 주원인으로 확정할 자료가 없다. 먼저 플레이어 부모에서 원격 표시와 무관한 고비용 참조를 구분하고, 공용 리그를 분리할 경우 첫 가시 프레임·첫 장착·첫 전투로 비용이 밀리는지도 검사한다. 비쿠킹 결과를 패키징 환경에 그대로 적용하지 않는다.

## 남은 이슈와 다음 검증

- 90·93차에 `Independent Interpolation fell behind` 347 / 352ms가 각각 한 번 있었다. 모두 관찰 종료 후 CSV 마감 직후였다. [보간 설정](../../../Config/DefaultNetworkPrediction.ini)과 엔진 `NetworkPredictionWorldManager.cpp`에 따르면 최신 수신과 표시 시계 간격이 250ms를 넘어 목표 100ms로 이동한 것이다. 347ms 프레임이나 네트워크 왕복 지연을 뜻하지 않는다. 측정 도중에도 별도 Display 수준의 보간 불일치가 있어 네트워크가 완전히 안정적이라고 판정하지 않는다.
- [기존 서버 경고](ProjectJ_UE59_Warnings_2026-12-15.md)의 재질 121건과 서버 부하 단계 상승은 유지됐다. 경고 필터나 임계값을 변경하지 않았다. 91차 서버가 p95 22.43 / 30.34에서 부하 단계를 올렸다. 클라이언트만 최적화하면 해결된다고 가정하지 않는다.
- 다음 실험은 첫 이륙·착지 포즈의 정확도를 유지하면서 이벤트와 실제 물리 모드가 같은 전환을 중복 갱신하는지 액터·에피소드별로 기록한다. 첫 평가 직후에도 전체 그래프를 사용하는 횟수와 원거리 후처리만 분산했을 때의 비용을 비교한다. 첫 포즈 누락, 알림·루트 모션·판정·파티·근접 캐릭터 회귀가 생기면 적용하지 않는다. 방향 재선택 전체 비활성화, 점프 강제 지연, 모든 프리셋에 1023 일괄 적용은 보류한다.
- 장시간 워커 표본은 서버와 클라이언트를 다른 기기에 둔 조건과 Task / ContextSwitch 캡처로 확인한다. GPU로 스키닝을 옮겨도 GT 애니메이션 준비와 완료 의존성이 그대로 남을 수 있다. 먼저 애니메이션을 끝내야 하는 메시 수와 분산 가능 작업을 확인한다.

## 재현

[네트워크 실행기](../../../Scripts/Validation/Measure-Network.ps1)에서 각 실행에 새 이름과 포트를 사용한다. 원본 91차와 93차는 아래 명령에서 `-RenderedAirInput`을 생략한다. 90차는 효과 3, 92차는 효과 1에 `-RenderedSkipSharedPlayerStream`만 추가한다. 입력 비교는 Original, Steady, Rapid 중 하나를 선택한다. 세 프로세스의 실제 입력 경로에서 동일 패턴을 확인하며, 관찰자의 pose_age.csv 및 공중 진입 카운터를 검사한다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName AirAuditExample -Port 18860 -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -RenderedEffectsQuality 1 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0 -RenderedDeliveryTiming -RenderedNoScreenshots -RenderedHeight 1080 -RenderedMixedCombat -RenderedAirInput Original
```

[분석기](../../../Scripts/Validation/Summarize-MoverCrowd.py)의 `--event-scopes`는 GT와 프레임 간격이 일치하는 유일한 연속 구간에서 카운터를 집계한다. 0~0.75초와 1~1.75초의 고정 창, 점프 단계 전체를 함께 본다. 입력 비교에서는 pose_age.csv의 원격 물리 모드 변경 행과 평가한 모드, 뼈 나이를 대조한다.

설치된 공식 UE 5.9의 직접 UnrealBuildTool로 Project_JEditor Win64 Development 빌드 성공. 90~96차 네트워크 시험 7회와 분석 도구를 포함한 Python 테스트 124개가 통과했다. 게임 동작을 바꾸는 수정이나 패키징, 시각 품질 검수는 수행하지 않았다.

[중앙 보관 규칙](../../Maintenance/Local_Archive_Policy.md)에 따라 2026-12-15 동시 전환과 선요청 대조 PerfDec88 AirAudit 및 PerfDec90~96 측정 CSV 61개, 논리 크기 910,816,399바이트를 02_Measurements에 등록했다. INDEX.csv의 oldPath·중앙 위치·크기·SHA-256과 Deduplicated.jsonl의 original·preserved·bytes·sha256을 대조한다. 원본 경로가 비어 있을 때만 해시가 일치하는 중앙 파일에서 같은 볼륨 하드링크를 복원하고 파일 동일성과 해시를 재검증한다.
