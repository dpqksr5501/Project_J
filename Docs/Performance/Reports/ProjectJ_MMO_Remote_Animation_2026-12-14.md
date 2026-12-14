# 원격 전신 공격 경량 평가와 Neutral 지상 동작

2026-12-14 · UE 5.9 Development Editor -game · Ryzen 7 9800X3D · Radeon RX 9070 XT · D3D12 · 1920×1080 · 이전 상태 `80f50078`

**기본값은 기존 경로(0)로 유지한다.** 1080p 효과 중간에서 플레이어 200명·NPC 32기·Niagara 동시 전투 구간의 중앙값은 두 비교에서 5.5~12.0% 감소했다. 전용 서버의 짧은 지상 공격에서는 중앙값 개선이 없었다. 지속 30fps 보장과 60fps 목표 모두 추가 작업이 필요하다.

`ProjectJ.AnimationBudget.RemoteCompact 1`로 검증된 연속 전신 구간을 켜고, `2`로 후보마다 원본과 대조하고, `0`으로 복귀한다. 낮음·중간에서만 기존 원격 인원 문턱이 열린다. 이 실험은 **표시 계산량을 줄이는 구조 변경**이다. 서버 지연이나 모든 애니메이션 병목을 해결하지 않는다.

## 어떤 비용을 줄였나

[이전 분석](ProjectJ_MMO_Client_Optimization_2026-12-14.md)에서 동시 공격 시 게임 스레드의 준비와 병렬 평가 완료가 문제였다. 본 시험은 UE의 몽타주 재생 시계·이벤트·루트 모션·후처리를 유지하고, 전신 공격이 이동 동작을 완전히 덮는 동안 캐릭터별로 실행할 그래프와 미래 궤적 계산을 줄였다. 물리 이동과 서버 판정 주기는 바꾸지 않았다.

1. [월드의 기존 예산 계산](../../../Source/Project_JCharacter/Private/System/Project_JCharacterAnimationBudgetSubsystem.cpp)에서 다음 프레임에 사용할 권한만 게시한다. 기존 효과 품질의 `RemotePosePopulation`을 사용한다. 낮음·중간은 등록 메시 32개 이상에서 후보를 찾고 높음 이상은 0으로 후보를 막는다. 기존 원격 포즈 유지 정책의 거리와 인원 조건은 독립적이다. 모든 로컬 뷰의 카메라 10m 이내, 플레이어 6m 이내, 뷰 대상·선택 대상·파티와 관측 불명은 제외한다.
2. [메시](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp)는 실제 갱신 시 클라이언트의 simulated proxy, 자기 몽타주만 요구하는 표시용 리더, 일반 주 틱과 시각 예산 허용 여부를 재확인한다. 외부 판정 수요·루트 모션 강제 갱신·물리·긴급 갱신은 보호한다. 실제 클라이언트를 흉내 내는 단독 성능 시험에만 개발용 예외가 있다.
3. [원격 평가](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.Remote.cpp)는 단일 비가산 DefaultSlot에 가중치 1, 원본 0, 합계 1이 필요하다. 동기화·관성 블렌드·그래프 소유 노티파이 상태·피격·회피·탈것·공격 해제·복귀 준비 등의 예외에서는 원본을 실행한다. 첫 후보는 원본을 출력하고 같은 시점의 UE 슬롯 샘플과 비교한다. 허용 차이는 로컬 본 이동 0.001cm, 회전 0.01°, 스케일과 커브 0.0001이다. 커브 이름 집합과 속성도 일치해야 한다.
4. 일치한 연속 구간에서는 기존 UE 애니메이션 프록시가 현재 슬롯을 직접 평가한다. 게임 스레드는 실제 위치·방향·속도 이력을 계속 갱신하고 15개의 미래 샘플만 등속 투영한다. 원본 복귀 시 실제 예측이 재개된다. 새 태스크, 공용 포즈 캐시, 틱 생략을 추가하지 않았다. 몽타주 인스턴스·소스 세대·LOD 변경, 프레임 공백과 같은 프레임 재갱신은 자격을 폐기한다. [연속성 검사](../../../Source/Project_JCharacter/Private/Animation/Project_JRemoteAnimation.h)
5. 평상시 대기·걷기·달리기·스프린트는 [기존 선택기와 Neutral 자료](../../Animation/Authoring/Player_Animation_Library.md)를 쓴다. 로컬 GASP 5.8의 Sparse·Extreme_Sparse는 방향별 후보 구성의 참고 자료다. 프로젝트의 지상 선택은 Chooser와 내장 데이터베이스에 연결돼 있어 원본 PSD를 교체하지 않았다.

UE의 [슬롯 동작](https://dev.epicgames.com/documentation/unreal-engine/animation-slots-in-unreal-engine?lang=en-US)과 [병렬 애니메이션 최적화](https://dev.epicgames.com/documentation/unreal-engine/animation-optimization-in-unreal-engine)를 확인하고 설치된 5.9의 AnimInstance.cpp, AnimInstanceProxy.cpp, AnimNode_Slot.cpp에서 순서를 대조했다. 슬롯의 입력이 차단돼도 상위 그래프와 후처리는 남을 수 있다. 프로젝트의 별도 UAF 노드가 있기 때문에 원본 루트 출력으로 비교했다. CPU가 읽어야 하는 뼈·접점, 모듈 의상과 전투 처리를 GPU로 넘긴 뒤 되읽는 방식은 [기존 GPU 실험](../Planning/ProjectJ_MMO_Client_CPU_GPU_2026-12-14.md)과 현재 측정 근거상 선택하지 않았다.

## 단독 실행의 근접 부하

[측정 스크립트](../../../Scripts/Validation/Measure-RenderedCrowd.ps1)에서 `-Count 200 -Movement -LocalPlayer -CrowdLayout Dense -CrowdDistance Near -LocomotionMetrics -NPCCombatCount 32 -NPCAuthoredPath -MixedFXResources -RemoteVariants -ResolutionX 1920 -ResolutionY 1080 -ForceResolution -DisableEditorPython`을 썼다. `-ConsoleCommands`에 `sg.EffectsQuality 1,sg.EffectsQuality,ProjectJ.AnimationBudget.RemoteCompact 0,ProjectJ.AnimationBudget.RemoteCompact`을 주고 0과 1을 바꿔 비교한다. 효과 등급만 중간으로 맞췄다.

플레이어 200명은 실제 로컬 1명과 PlayerState를 가진 AI 199명이다. 199개의 원격 의상과 로컬 망토 10회 반복 조건을 고정했다. 단독 실행에서는 AI에 권한이 있어 시험 플래그에 한해 자체 판정 컴포넌트를 허용했다. 전투 NPC 32기와 수동 피격 대상 32개는 별도다. 근접 카메라는 플레이어 중심이어서 전투 NPC의 화면 노출을 보장하지 않는다. Niagara 132개는 별도 소유자에 부착한 부하로 실제 스킬 132종을 의미하지 않는다.

아래는 각 실행의 프레임 시간 중앙값 / p95, 단위 ms다. 5단계 첫 게임 시간 2초와 몽타주 200개 동시 재생 구간을 구분했다. 캡처 요청 프레임과 그 뒤 두 프레임을 제외했다. 첫 쌍 뒤에 연속성·옵트아웃 검사를 강화하고 두 번째 쌍을 역순으로 실행했다. 쌍별로 동일 바이너리를 썼다.

| 실행 | 경량 | 이동 | 점프 | 공격 첫 2초 | 전원 공격 | 전원 공격 GT / GPU 중앙값 | 33.33ms 초과 |
|---|---|---|---|---|---|---|---|
| Compact01 | 켬 | 25.32 / 31.82 | 23.01 / 25.66 | 34.24 / 45.58 | 35.07 / 43.37 | 29.21 / 8.53 | 86/123 |
| Compact02 | 끔 | 23.07 / 26.22 | 23.02 / 26.87 | 36.36 / 45.66 | 34.46 / 43.07 | 29.00 / 8.78 | 77/124 |
| Compact03 | 끔 | 23.17 / 26.65 | 23.17 / 25.71 | 36.07 / 42.57 | 35.05 / 42.09 | 29.41 / 8.72 | 95/122 |
| Compact04 | 켬 | 22.83 / 25.01 | 23.14 / 26.91 | 33.40 / 42.17 | 32.54 / 39.51 | 26.84 / 8.70 | 51/133 |

첫 2초는 각각 2.12ms와 2.67ms 단축됐다. 전체 공격은 첫 쌍에서 0.61ms 늘고 둘째 쌍에서 2.51ms 줄었다. 200명과 포즈 평가 횟수를 유지한 활성 실행에서 후보 143명씩 첫 비교에 통과했고 직접 평가는 각각 14,806회와 16,086회였다. 초기 진단 CompactAudit2에서는 Neutral 교체 전 후보 15,158건을 전수 대조했고 불일치는 없었다. 이 진단은 시간 비교에서 제외했다. 실제 활성 모드의 전환 시점과 이후 모든 프레임이 동일하다는 보장은 없다.

## 전용 서버와 실제 원격 관찰

[네트워크 측정](../../../Scripts/Validation/Measure-Network.ps1)의 `-RenderedCrowd -ClientCount 2 -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -RenderedEffectsQuality 1 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0 -RenderedDeliveryTiming -RenderedNoScreenshots -RenderedHeight 1080 -RenderedCompact 1 -Animation -NoTrace`로 실행했다. 대조군의 `-RenderedCompact`는 0이다. 전용 서버, 클라이언트 2개, 서버 AI 198명이며 관찰 클라이언트에서 로컬 1명과 원격 199명의 역할을 확인했다. 이 장면은 지상 기본 공격을 쓴다. 단독 실행의 긴 R 스킬, NPC·Niagara 추가 부하는 포함하지 않는다.

| 실행 | 경량 | 이동 중앙값 / p95 | 공격 진입 200ms 중앙값 | 200명 공격 중앙값 / p95 | GT / GPU 중앙값 | 33.33ms 초과 | 원격별 공격 중 최대 수신 나이 p95 |
|---|---|---|---|---|---|---|---|
| PerfDec32 | 끔 | 14.73 / 17.24 | 31.30 | 25.83 / 33.22 | 25.25 / 5.73 | 2/42 | 211.21 |
| PerfDec31 | 켬 | 14.59 / 15.87 | 31.80 | 26.06 / 32.76 | 24.99 / 5.73 | 2/42 | 219.02 |

기존 포즈 유지와 회복 보호가 동작하는 짧은 공격이다. 경량 실행 5단계에서 원격 표시 수요는 누적 9,366건, 첫 대조 259건, 불일치 0건, 직접 평가 191건, 로컬 후보 0건이었다. 전원 공격 중 기존 포즈 유지 인원 중앙값은 끔 67명, 켬 70명이다. 활성 실행의 공격 시작·종료 밖 직접 평가는 0건이었다. 이 한 쌍에서 프레임 중앙값과 네트워크 신선도 개선을 확인하지 못했다. 공격 중 서버 프레임 p95는 양쪽 모두 약 34ms였다. 수신 나이는 입력 지연이나 왕복 지연 측정값과 구분한다.

## 광각 동시 전투

근접 명령에 `-MixedWideView`를 추가한다. 위치와 수량을 유지한 채 78° 카메라를 전투 NPC와 플레이어가 다 들어오는 위치로 옮긴다. 단순화한 조명과 바닥, 한 직업의 위쪽 시점이다. NPC와 플레이어는 별도 대형으로 배치된다. `mixed-view.csv`의 플레이어·NPC는 최근 0.2초 안에 화면에 렌더된 메시를 세므로 개별 픽셀의 지속적인 가시성까지 보장하지 않는다.

각 실행의 `frames.csv` 5단계와 `mixed-view.csv`, `fx-resource.csv`의 5단계 표본 수·순서를 맞춘다. 경과 시간과 프레임 번호, FX 관측 프레임 일치를 검사한다. 최근 화면 렌더 플레이어 200명·NPC 32기, 양쪽 몽타주 200개·32개, 활성 FX > 0이 같은 표본에 있는 구간을 **동시 전투**로 집계한다. 캡처 요청과 직후 2프레임은 제외한다. p95는 정렬 후 올림 순위로 계산했다. `-MixedWideView`는 이 조건에서 캡처 제외 전 중첩이 한 번도 없으면 실패한다.

| 실행 | 효과 | 경량 | 동시 전투 중앙값 / p95 | 동시 전투 GT / GPU 중앙값 | 33.33ms 초과 | 플레이어 전원 공격 중앙값 / p95 | 직접 평가 누적 |
|---|---|---|---|---|---|---|---|
| Wide01 | 중간 | 끔 | 36.31 / 43.07 | 30.86 / 9.21 | 26/29 | 36.32 / 44.55 | 0 |
| Wide02 | 중간 | 켬 | 31.95 / 40.83 | 26.95 / 9.24 | 14/33 | 33.46 / 40.85 | 15,517 |
| Wide03 | 중간 | 켬 | 31.17 / 36.43 | 25.66 / 9.09 | 9/34 | 32.57 / 40.45 | 16,159 |
| Wide04 | 중간 | 끔 | 32.99 / 39.24 | 27.34 / 9.19 | 15/33 | 33.38 / 40.92 | 0 |
| Wide05 | 낮음 | 끔 | 32.11 / 37.80 | 29.21 / 9.00 | 11/34 | 31.94 / 40.46 | 0 |
| Wide06 | 낮음 | 켬 | 28.90 / 34.83 | 25.22 / 8.87 | 3/39 | 29.84 / 36.91 | 17,732 |

동시 전투의 모든 유효 표본에서 132개 Niagara 컴포넌트 중 128개가 활성 상태였다. 이 수치는 이펙트 컴포넌트의 실행 상태로, 큰 파티클이 128종 그려졌다는 뜻은 아니다. 활성 실행 모두 진입 대조 143건, 불일치와 로컬 후보 0건이었다. 각 실행에서 전체 플레이어 공격 중 평가 수의 중앙값은 200이었다.

낮음은 `sg.EffectsQuality 0`을 사용했다. 플레이어 전원 공격 중 로컬 망토 반복 중앙값은 중간 10회, 낮음 6회였다. 낮음만 비교한 Wide05→06에서 동시 전투 중앙값은 3.21ms(10.0%) 감소했다. 경량 활성화 후에도 p95는 34.83ms로 30fps 예산을 넘었다. 낮음 한 쌍의 관측치다. 효과 등급 변경과 경량화로 얻은 차이를 더해 독립적인 개선율로 계산하지 않는다.

중간에서 Wide01→02, Wide04→03의 동시 전투 중앙값이 4.36ms, 1.82ms 단축됐다. 같은 쌍의 전원 공격 전체 중앙값은 2.86ms, 0.81ms 줄었다. 표의 직접 평가 누적은 캡처를 포함한 5단계 전체 횟수다. 게임 스레드 측 감소가 관찰됐고 GPU 중앙값 변화는 미미했다. 대조군끼리도 차이가 있어 이 범위를 다른 기기나 전투 구성의 예상치로 쓰기 어렵다. 짧은 구간의 p95는 소수의 긴 프레임에 민감하다.

## 재현 근거와 남은 검증

- 로컬 `Saved/Validation/WholeProjectAudit_20261013/PerfDec{Compact01..04,Wide01..06}`에서 `verification.json`, `frames.csv`, `npc-combat.json`, `fx-resource.json`과 광각의 `mixed-view.csv`를 확인한다. `compact_forecasts`는 직접 슬롯과 간단한 예측이 함께 수행된 평가 수, `compact_audits`는 원본을 출력한 대조 수다. 발동 자격이 없던 CompactAudit·CompactCheck는 시간 비교에 사용하지 않았다.
- 전용 서버 결과는 `Saved/Validation/GroupD_20260910/PerfDec31`과 `PerfDec32`에 있다. [집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py)와 관찰 클라이언트의 `Client1/Rendered/frames.csv`, 프로파일러 CSV를 대조했다. 패키징, 200개의 독립 접속, 실제 상용 맵, 다직업 PvP, 광역 피해 동시 처리 비용은 측정하지 않았다.
- 이 비교에서 보존한 로컬 자료 37개와 네트워크 자료 12개는 `Saved/StorageCleanup_20261104/ArchiveStore/INDEX.csv` 및 `Deduplicated.jsonl`의 기존 복원 절차에 따라 SHA-256과 동일 파일 여부를 확인했다. 총 논리 크기는 98,890,021바이트다.
- direct UBT로 Project_JEditor Win64 Development 빌드 성공. `Saved/Validation/PlayerLocomotion/PerfDecAuto4`와 최종 `PerfDecAuto5`에서 이동·네트워크 등 181개씩 성공. `PerfDecRHI4`에서 실제 RHI 8개 성공. 기존 GPUBurstRender의 월드 종료 시 EndPlay 누락 경고 1개가 있다. 광각 계측 추가 후 다시 빌드하고 실제 광각 장면과 네트워크 장면을 실행했다. 수입·복원·성능 집계 Python 테스트 87개 및 [Manny 키 프레임 검사](../../Animation/Authoring/Player_Animation_Library.md)도 통과했다.
- 반복 비교는 한 종류의 장비와 특정 공격에 국한된다. 타깃 전환, 급격한 중단·재진입, 장비 교체, 인접 전투에서의 체감과 다른 골격의 발·손 접촉은 별도 품질 검수가 필요하다. 실제 네트워크의 긴 공격, 직업 혼합과 다양한 공격 진입 시점에서 프레임 꼬리와 수신 공백까지 재현되기 전에는 자동 활성화하지 않는다.
