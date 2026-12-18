# 원격 지상 이동과 몸체 접촉의 계산량 비교

2026-12-14 · UE 5.9 Development Editor -game · D3D12 · 1920×1080 · Ryzen 7 9800X3D · Radeon RX 9070 XT · 기준 커밋 `bc22180b`

**기본 적용을 보류했다.** 1080p 효과 중간에서 두 번씩 순서를 바꿔 비교했다. 혼합 장면의 이동 중앙값은 한 쌍에서 0.22ms 늘고 다른 쌍에서 0.59ms 줄었다. 네트워크 이동은 두 쌍 모두 0.64~1.02ms 늘었다. 발 계산만 따로 보면 개선이 있었지만 전체 프레임 시간 단축으로 이어지지 않았다.

## 변경 범위

[전신 공격 경량 평가](ProjectJ_MMO_Remote_Animation_2026-12-14.md)에서는 긴 전신 동작이 이동 그래프를 완전히 가린 때만 계산을 줄였다. 이번에는 **이미 선택된 갱신 한 번에 드는 비용**을 줄였다. 두 기능의 효과를 구분하기 위해 모든 비교에서 `ProjectJ.AnimationBudget.RemoteCompact 0`을 사용했다.

- [대상 선정](../../../Source/Project_JCharacter/Private/System/Project_JCharacterAnimationBudgetSubsystem.cpp)은 기존 월드 순회를 공유한다. 효과 품질 낮음·중간에서 등록 메시가 32개 이상일 때 카메라 10m 이내, 플레이어 6m 이내, 파티, 주시·선택 대상, 불확실한 관측을 보호한다. 높음 이상은 기존 인원 문턱이 닫힌다. [메시 갱신](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp)에서 다음 한 프레임의 일반 틱, 클라이언트의 simulated proxy와 시각 예산 허용 여부를 다시 검사한다. 강제 루트 모션, 긴급 요청, 물리 시뮬레이션과 게임플레이 포즈 요구는 제외한다. 개발용 단독 실험은 `-ProjectJRenderedRemoteVariants`로 실행한 군중에만 별도 자격을 부여한다.
- [지상 예측](../../../Source/Project_JCore/Private/Movement/Project_JMoverComponent.Prediction.cpp)은 기존 애니메이션 작업 스레드에서 동일한 Mover 스텝을 진행한다. 기본 60Hz의 1.5초 예측에서 약 90개 시점의 속도·가속도·회전율을 배열에 저장하는 대신, 현재 시각과 미래 15개 표본 각각의 앞뒤 변환을 최대 31개까지 저장한다. 시각 루트 변환도 이 표본에만 적용한다. [엔진 플러그인의 원래 재표본화](../../../Plugins/Mover/Source/Mover/Private/MoverPoseSearchTrajectoryPredictor.cpp)와 기존 경과 시간, 이동 플랫폼, 회전 제한, 이력 15개를 유지한다.
- [이동 그래프](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.Logic.cpp)는 이번 갱신의 0.9~1.0초 예측 속도 판정과 루트 조회를 공유한다. 입력과 공격 복귀 조건은 매번 확인한다. 원래 네이티브 지상 예측에 들어간 경우에만 활성화하며 몽타주, 대시, 공중, 게임플레이 루트 모션은 제외한다. Neutral 대기·걷기·달리기·스프린트의 Chooser와 Blend Stack, 전환과 조향은 유지한다.
- [당시 몸체 프록시](https://github.com/dpqksr5501/Project_J/blob/c1a00093d9c1cd6501843562182140cc6d05c1b9/Source/Project_JCharacter/Private/Animation/Project_JRetargetAnimInstanceProxy.cpp)는 GT PreUpdate에서 손 보정값과 양손 소켓의 뼈·변환을 한 번 읽고, [목표 노드](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNode_HandContactGoals.cpp)와 [당시 손목 변환](https://github.com/dpqksr5501/Project_J/blob/c1a00093d9c1cd6501843562182140cc6d05c1b9/Source/Project_JCharacter/Private/Animation/Project_JRetargetAnimInstance.cpp)이 이를 공유한다. 재사용 범위는 한 번의 업데이트다. 장비나 체형을 바꾸면 다음 업데이트에서 다시 읽는다. 양손 잡기, 곡선, 회복과 놓기 보간, 입력 포즈 기준은 그대로다.
- [발 지지면](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNode_FootClearance.cpp)은 이동 종료 후 기존 지면 추적과 경사 판정을 유지한다. 각 지지 본의 회전·축척·이동을 지면 법선에 투영하고, 지지점마다 변환된 3차원 좌표 대신 높이만 가중 합산한다. 평면의 W는 합산 후 한 번 빼므로 가중치 합의 오차를 증폭하지 않는다. 발을 들어 올리는 상한과 Two Bone IK는 기존 경로를 따른다.

이 경로는 애니메이션 예산의 갱신 빈도, 천·의상 표현, NPC 수, 서버 이동과 판정을 바꾸지 않는다. [기존 GPU 검토](../Planning/ProjectJ_MMO_Client_CPU_GPU_2026-12-14.md)와 이번 프레임 구성상 본과 접촉 결과를 같은 갱신에서 CPU가 소비한다. GPU 제출과 되읽기, 별도 태스크나 캐릭터 간 포즈 공유를 추가하지 않았다.

## 동작 검증

`ProjectJ.AnimationBudget.RemoteMotion`의 값 0은 기존 경로, 1은 이동, 2는 몸체와 손발, 3은 둘 다 사용한다. 개발 빌드에서 4를 더하면 기준 계산을 함께 수행한다. 7로 실행한 `PerfDecMoveCheck`는 시간 비교에서 제외했다. 지상 경로가 설정된 평가 16,226건, 손 앵커를 준비한 평가 34,393건, 손목에 공유한 평가 17,732건, 유효한 발 지지면을 준비한 평가 16,265건을 기록했다. 로컬 적용은 0건이다.

대조 모드에서 미래 위치·회전 성분 허용 오차는 각각 1e-6cm와 1e-8, 표본 시각은 동일해야 한다. 손은 본 이름·상태와 손바닥 변환, 발은 실제 계산한 필요 상승량의 차이 0.0001cm를 검사한다. 오류나 불일치가 보고되지 않았다. 이 카운터는 캐릭터별 완료 시점의 경로 기록이다. 모든 최종 본이나 픽셀의 동일성, 준비한 모든 발이 실제로 바닥을 뚫고 보정됐다는 의미는 없다.

## 플레이어·NPC·이펙트 혼합 장면

[렌더링 군중 시험](../../../Scripts/Validation/Measure-RenderedCrowd.ps1)에서 효과 중간, 고정 1080p, 밀집 배치, 로컬 1명과 단독 실행 AI 199명, 전투 NPC 32기와 수신용 대상 32기를 사용했다. 원격 의상 변형은 199명이다. 로컬 천 반복 수 중앙값은 10이었다. 3단계는 200명 이동, 4단계는 점프·착지, 5단계는 긴 R 스킬이다. 이펙트 동시 부하는 5단계에서 검증했다.

캡처 요청 프레임과 이어지는 두 프레임을 제외했다. 동시 전투는 같은 프레임의 `mixed-view.csv`, `fx-resource.csv`, `frames.csv`에서 최근 렌더링 관측과 화면 투영 조건을 충족한 플레이어 200명·전투 NPC 32기, 양측 몽타주 전원 재생, Niagara 128개 이상 활성 조건을 모두 적용했다. 이 구간은 각 실행에서 구성 요소 132개, 활성 및 최근 렌더링 각각 최소 128개다. 오클루전 후 개별 픽셀 가시성은 확인하지 않았다.

아래 값은 ms다. 중앙값과 95백분위수(p95)를 함께 표기했다. 마지막 열은 동시 전투에서 33.33ms를 넘긴 프레임 수다.

| 실행 | 모드 | 이동 중앙값 / p95 | 이동 GT / GPU 중앙값 | 점프 중앙값 / p95 | 동시 전투 중앙값 / p95 | 전투 GT / GPU 중앙값 | 초과 / 표본 |
|---|---|---|---|---|---|---|---|
| Move01 | 0 | 23.06 / 26.55 | 16.83 / 8.61 | 23.24 / 26.34 | 32.98 / 41.83 | 27.58 / 9.22 | 15/32 |
| Move02 | 3 | 23.28 / 24.72 | 17.04 / 8.62 | 23.36 / 24.70 | 34.21 / 38.61 | 28.77 / 9.14 | 18/32 |
| Move03 | 3 | 23.82 / 25.26 | 17.40 / 8.60 | 24.05 / 25.93 | 37.20 / 43.26 | 31.49 / 9.16 | 24/29 |
| Move04 | 0 | 24.41 / 25.89 | 17.95 / 8.62 | 23.74 / 25.57 | 34.52 / 40.55 | 28.83 / 9.15 | 23/30 |

Move01→02와 Move04→03을 비교했다. 이동 중앙값은 +0.22ms와 −0.59ms, p95는 −1.83ms와 −0.63ms다. 기준 실행끼리의 이동 중앙값 차이는 1.35ms다. 동시 전투 중앙값은 +1.23ms와 +2.68ms, p95는 −3.22ms와 +2.71ms다. 한 번에 29~32프레임뿐인 동시 구간에서 느린 프레임 몇 개의 영향이 크다.

이동 중 200명이 관측돼도 실제 평가 중앙값은 13명이다. 이동·발 경량 경로는 Move02와 03에서 각각 8명과 9명이고 이때 손목 변환 공유는 0명이다. 네 실행의 이동 중 원격 포즈 경과 프레임 중앙값은 8, p95는 15, 최댓값은 16이다. 동시 전투는 200명 평가, 손목 공유 143명, 지상 예측과 발 준비는 각각 0명이다. 따라서 혼합 전투 결과로 이동 예측이나 발 계산의 효과를 추정할 수 없다.

## 전용 서버와 관찰 클라이언트

[전용 서버 시험](../../../Scripts/Validation/Measure-Network.ps1)은 같은 PC에서 서버 1개와 클라이언트 2개를 실제로 실행한다. 198명은 서버 AI다. 관찰 클라이언트에서 로컬 1명과 원격 199명, 1080p, 효과 중간, 수신·복호화와 서버 CSV, 실행 파일 불변과 종료 코드를 확인했다. 별도 NPC·Niagara 군중을 추가하지 않았고, 기본 공격을 쓴다. 200개 회선이나 WAN 시험으로 해석할 수 없다.

이동은 3단계 첫 1초 이후, 공격은 5단계에서 200명이 모두 렌더링 관측되고 몽타주가 200개인 구간이다. 캡처는 끄고 관찰 CSV의 GT 시간과 프레임 간격을 프로파일러 CSV에 맞춰 한 구간만 대응하는지 확인했다. 수신 나이는 원격별 공격 중 최대 수신 경과 시간의 p95다. 입력 지연이나 왕복시간과 구분한다.

| 실행 | 모드 | 이동 중앙값 / p95 | 이동 GT / GPU | GT 애니메이션 / 천 대기 | 전원 공격 중앙값 / p95 | 공격 GT / GPU | 공격 33.33ms 초과 | 수신 나이 p95 | 서버 프레임 p95 |
|---|---|---|---|---|---|---|---|---|---|
| 33 | 3 | 15.90 / 17.26 | 10.23 / 5.34 | 1.12 / 5.65 | 27.30 / 36.10 | 26.68 / 5.82 | 4/39 | 215.62 | 34.01 |
| 34 | 0 | 14.88 / 16.67 | 9.76 / 5.34 | 1.08 / 5.07 | 24.71 / 32.29 | 23.70 / 5.71 | 2/43 | 221.16 | 34.01 |
| 35 | 0 | 14.30 / 15.57 | 9.22 / 5.35 | 1.05 / 5.04 | 25.01 / 33.38 | 23.53 / 5.72 | 3/43 | 217.75 | 34.10 |
| 36 | 3 | 14.94 / 16.73 | 9.88 / 5.35 | 1.09 / 5.04 | 25.85 / 32.79 | 25.02 / 5.74 | 2/41 | 221.11 | 34.01 |

34→33, 35→36에서 이동은 +1.02ms와 +0.64ms, 전원 공격은 +2.59ms와 +0.84ms다. 이동 중 경량 지상 경로와 발 준비는 두 실행 모두 11명이다. 공격은 포즈 유지 65~72명, 평가 128~135명이고 33·36의 손목과 발 경로는 116·117명이다. 로컬 적용은 네 실행 모두 0건이다. 점프·착지 단계 최대 프레임은 순서대로 55.54, 50.64, 60.87, 53.85ms였다. 점프 정점의 끊김도 남는다.

이동 중 GT `Animation`은 약 1.1ms이고 `EventWait/Cloth`는 5.04~5.65ms다. 변화가 큰 천 대기는 동기화 지점에서 관측하는 값으로 다른 작업과의 겹침이 있다. 전원 공격 시 같은 항목의 중앙값은 각각 14.46~15.85ms와 0ms다. 양쪽 모드 모두 `MoverActor` 보간 지연 로그가 있고 수신 신선도 개선 방향도 일치하지 않는다. 서버나 전송 정책은 변경하지 않았다. 한 PC의 서버·클라이언트 자원 경쟁이 있는 결과로 경량 계산 자체가 전체 차이를 일으켰다고 단정할 수 없다.

## CPU 추적에서 확인한 원인

별도 `MoveCPU0`과 `MoveCPU3`에만 `-Trace`를 추가했다. Unreal Insights의 `Export.rsp`와 `Costs.csv`에 관찰자, 엔진 프레임과 애니메이션 타이머를 남겼다. 관찰자와 행 수가 각각 2,213개와 2,144개로 일치했고 각 관찰자를 포함하는 고유한 엔진 틱에 대응시켰다. 단계 첫 0.2초와 캡처 주변 3프레임을 뺐다. 이동은 336/331프레임, 전투는 각 123프레임이다. 여기서 전투는 플레이어 200명 몽타주가 겹치는 전체 구간이다.

| 구간과 타이머 | 호출 수 0 / 3 | 호출당 평균 µs 0 → 3 | 프레임당 합산 ms 0 → 3 |
|---|---|---|---|
| 이동 · Anim_PreparedGroundPrediction | 4,348 / 4,283 | 72.91 → 73.51 | 0.944 → 0.951 |
| 이동 · 그중 Trajectory_NativeGroundLoop | 4,348 / 4,283 | 69.11 → 70.31 | 0.894 → 0.910 |
| 이동 · LocomotionNativeUpdate | 4,348 / 4,283 | 6.74 → 7.11 | 0.087 → 0.092 |
| 이동 · FootClearance_Prepare | 4,348 / 4,283 | 11.14 → 11.49 | 0.144 → 0.149 |
| 이동 · FootClearance_Solve | 4,348 / 4,283 | 9.08 → 7.70 | 0.117 → 0.100 |
| 전투 · RetargetBody_Snapshot | 24,600 / 24,600 | 5.40 → 5.18 | 1.079 → 1.036 |
| 전투 · PreUpdateAnimation 전체 | 77,736 / 77,736 | 3.11 → 3.35 | 1.963 → 2.114 |

- 이동 중 활성군의 지상 예측 4,283회 중 2,844회가 경량 표본을 사용했다. 예측 시간의 약 95%를 기존 스텝 계산이 차지한다. 출력 배열을 줄여도 스프링, 가속·회전, 이동 기반 좌표 계산은 진행한다. 이 실험에서 전체 예측 비용 절감은 관찰되지 않았다.
- 발 지지점 계산의 호출당 평균은 약 15% 줄었으나 프레임당 작업 시간 합계 차이는 약 0.017ms다. GT 준비가 더 크다. 손목 공유도 준비 비용 일부가 PreUpdate로 이동하며 전체 PreUpdate는 오히려 늘었다. 이 범위에는 다른 애니메이션 인스턴스도 들어 있다. 단일 타이머 감소를 순이익으로 합산하지 않는다.
- 위 값은 보호된 캐릭터까지 포함한 한 쌍의 추적이다. 작업 스레드 시간은 겹치고 일부 타이머는 중첩된다. 벽시계 시간과 구분한다. 양쪽 모두 Insights가 MemAlloc TagTracker 오류 24,924건과 종료 시 미완료 RHI 목록 1건을 보고했다. CPU 구간만 사용했고 메모리나 GPU 명령의 원인을 추정하지 않았다.

## 적용 결정과 다음 검증

**기본값은 0을 유지한다.** 효과 프리셋과 기존 전신 공격 실험의 기본값도 유지한다. 이번 변경은 원격 표현의 중복 계산을 줄이는 선택적 구조 변경이다. 실사용 프레임 시간이 일관되게 개선되거나 네트워크 지연이 해결됐다는 근거가 없다. 1과 2의 독립적인 종단 성능은 별도로 측정하지 않았다.

다음 우선순위는 이동 중 로컬 천 작업 완료를 기다리는 위치와 전투 중 128~200개 인스턴스의 GT 준비·완료 구간이다. 의상을 그대로 둔 채 작업 시작·완료·대기 시간을 분리하고, 전투는 동일한 몽타주 수와 포즈 평가 수에서 GT 작업량을 비교한다. 포즈 갱신 간격을 더 벌리거나 전체 접촉을 끄면 기존 원격 포즈 나이와 장비·착지 품질에 영향을 준다. 기본 적용을 재검토하려면 반복 비교에서 이동과 전투의 중앙값·p95가 악화되지 않고, 로컬·파티 보호와 수신 신선도, 장비 교체·급선회·계단·착지의 시각 검사가 함께 만족돼야 한다.

설치 엔진의 direct UnrealBuildTool로 Project_JEditor Win64 Development 빌드가 성공했다. `PerfDecAuto6`에서 예측 구간의 양 끝점 비교를 포함한 181개가 통과했다. `PerfDecRHI6`의 손발·천·전환·GPU 시험 13개와 Python 집계·복원 등 87개도 통과했다. 기존 GPUBurstRender 종료 경고 1건이 있다. 새 패키지·Shipping·외부망, 200개 실제 클라이언트, 네트워크와 추가 NPC·이펙트의 동시 부하, 모든 직업·LOD의 육안 검수는 수행하지 않았다.

## 재현과 보관

프로젝트 루트 PowerShell에서 아래 두 시험은 순서대로 실행한다. 비교군은 둘 다 모드를 0으로 두고, 활성군은 3으로 둔다. 매 실행의 이름과 네트워크 포트는 새 값을 쓴다.

```powershell
$mode = 3
pwsh -NoProfile -File Scripts/Validation/Measure-RenderedCrowd.ps1 -RunName MotionMixedExample -Movement -LocalPlayer -ResolutionX 1920 -ResolutionY 1080 -ForceResolution -DisableEditorPython -ConsoleCommands "sg.EffectsQuality 1,sg.EffectsQuality,ProjectJ.AnimationBudget.RemoteMotion $mode,ProjectJ.AnimationBudget.RemoteMotion,ProjectJ.AnimationBudget.RemoteCompact 0,ProjectJ.AnimationBudget.RemoteCompact,ProjectJ.ClothBudget.LocalBaseIterationCap,ProjectJ.ClothBudget.LocalMaxIterations" -Count 200 -CrowdLayout Dense -CrowdDistance Near -LocomotionMetrics -NPCCombatCount 32 -NPCAuthoredPath -MixedFXResources -MixedWideView -RemoteVariants
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName MotionNetworkExample -Port 18680 -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -RenderedEffectsQuality 1 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0 -RenderedDeliveryTiming -RenderedNoScreenshots -RenderedHeight 1080 -RenderedCompact 0 -RenderedMotion $mode
```

단독 실행은 `Saved/Validation/WholeProjectAudit_20261013/PerfDecMove*`, 네트워크는 `Saved/Validation/GroupD_20260910/PerfDec33~36`에 있다. `frames.csv`의 마지막 다섯 열은 지상 경로, 손 앵커, 손목 공유, 유효한 발 준비, 로컬 적용이다. 네트워크 관찰자는 `Client1/Rendered`에 기록한다. [기존 집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py)로 공격 중 원격 수신과 서버 부하를 확인한다.

CPU 추적 두 개와 타이머 CSV, 각 실행의 프레임 표·혼합 관측·증거 이미지·네트워크 자료 등 70개를 [중앙 보관 기준](../../Maintenance/Local_Archive_Policy.md)에 따라 기존 저장소에 하드링크로 등록했다. 원래 경로와 SHA-256, 크기, 중앙 위치는 `ArchiveStore/INDEX.csv`와 `Deduplicated.jsonl`에서 조회한다.
