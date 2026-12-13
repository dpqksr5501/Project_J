# GPU P1 · 원거리 공격 포즈와 전투 효과

[후속 UAF 슬롯 재설계와 비교](ProjectJ_Crowd_Attack_Pose_2026-12-13.md)에서 본체의 공격 슬롯 계산과 GPU 장비용 대조 이력을 변경했다. 아래 캐시 크기와 성능 수치는 변경 전 실험에 해당한다.

2026-12-13 · Windows Editor Development · UE 5.9.0 · [조사와 실험 순서](../Planning/ProjectJ_GPU_Offload_Research_2026-12-13.md) · [기존 P1 측정](ProjectJ_Crowd_Balance_2026-12-13.md)

**기본값은 유지한다.** 이번 범위는 클라이언트의 원거리 공격 포즈와 장식 효과다. 공격 판정, 피해, GAS, 이동 예측, 서버 복제, 근거리 조작과 필수 경고는 기존 경로에 둔다. 전체 몸체 전환, 파츠 직접 재생, 효과 제출과 실제 화면 표시를 별도 결과로 판정한다.

## 1. 장비와 몸체

| 콘솔 변수 `ProjectJ.Player.GPUOutfit` | 수행하는 작업 |
|---|---|
| 0 · 기본 | 원래 스켈레탈 메시와 장비를 표시한다. |
| 1 | 호환 장비를 인스턴싱하고 실제 CPU 본 행렬을 전달한다. |
| 2 | 일치하는 구간은 직접 클립으로 재생하고 나머지 적격 파츠는 실제 행렬을 사용한다. |
| 3 · 이번 실험 | 원격 공격의 일치하는 파츠만 인스턴싱한다. 수정된 포즈나 준비되지 않은 트랙은 원래 메시로 표시한다. 라이브 행렬을 준비하지 않는다. |

- [장비 제출 단계](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L1055)에서 소유자, 거리, 보호 대상, 메시와 공격 클립을 선별한 후 실제로 쓸 행렬만 묶어 계산한다. 준비 뒤 리더, 메시 또는 본 갱신 번호가 달라졌으면 제출을 취소한다. 모드 2에서 프로바이더 생성에 실패하면 원래 월드 변환과 엔진 행렬을 사용한다.
- [포즈 비교](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L311)는 같은 메시·시퀀스·정확히 같은 재생 시각의 결과를 한 번의 월드 갱신 안에서 재사용한다. 최대 512개 영향 본까지 최근 시각 3개를 현재 표본 외에 보관한다. 시간 양자화가 없으며 각 캐릭터의 본 가시성과 오차는 다시 검사한다. 같은 시각의 트랙에는 재생 위치를 다시 쓰지 않는다. 월드 변환과 이전 프레임 변환은 독립적으로 갱신한다.
- [캐릭터 평가](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L216)는 기존 월드 예산이 허용한 원격 시각용 포즈에서만 표현 등급을 사용한다. 최근 보인 부착 메시가 있으면 늦은 카메라 확인을 생략할 수 있다. 파티, 현재 대상, 로컬, 긴급 요청, 루트 모션 및 판정 요구를 보호하는 기존 제한을 유지한다.
- [몸체와 장비 재생](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L646)은 CPU가 이미 한 프레임 재사용하도록 결정한 경우에만 시도한다. 숨은 리더와 모든 표시 부위가 호환되고, 후처리·연결 애니메이션·기타 부착물·루트 모션 등 추가 소비자가 없어야 한다. 모든 트랙이 한 시각으로 진행하거나 실패하면 직전 시각으로 복구한다. CPU 포즈 생략 주기를 늘리지 않는다. 게임플레이 몽타주와 노티파이는 계속 CPU가 관리한다.
- [관찰기](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L1068)와 [집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py#L504)는 `gpu_outfit_clips`(파츠), `gpu_direct_sources`(직접 표시를 가진 캐릭터), `gpu_full_sources`(전체 조건 통과), `gpu_driven_sources`(일괄 진행 성공)를 구분한다. 직접 표시가 한 부위라도 있으면 그 캐릭터는 첫 번째 캐릭터 지표에 포함된다. 각 열의 합계는 프레임별 누적이며 고유 인원이나 업로드 바이트 수가 아니다.

## 2. 전투 효과

| 선택 변수 · 기본 0 | 대상과 보호 조건 |
|---|---|
| `ProjectJ.Combat.Presentation.GPUWorldBursts 1` | [원거리 월드 메시 효과](../../../Source/Project_JCharacter/Private/Components/Project_JCombatPresentationComponent.cpp#L1000)에서 기존 예산 승인을 받은 원격 플레이어의 장식 효과를 묶는다. 근거리, 로컬, 경고와 별도 부착 효과는 원래 정책을 유지한다. |
| `ProjectJ.Combat.Presentation.GPUImpacts 1` | [타격 큐](../../../Source/Project_J/Audio/Project_JGameplayCue_BudgetedImpact.cpp#L43)에서 다른 플레이어의 허용된 타격을 Niagara 공간별 리스너에 보낼 수 있다. 본인·관전 대상·보스의 직접 피드백과 소리는 별도로 처리한다. |

[메시 효과 일괄 처리](../../../Source/Project_JCharacter/Private/System/Project_JPresentationBudgetSubsystem.cpp)는 같은 월드, 20m 셀, 프레임, 메시, 시작 시각, 수명과 불투명도에서만 컴포넌트를 공유한다. 기존 프레임당 4회 승인 한도를 유지하고 활성 그룹은 최대 128개로 제한했다. 컴포넌트의 이전 타이머와 슬롯이 수명을 관리하며, 각 효과에 고유 인스턴스 ID를 부여한다. 앞선 인스턴스 해제, 덮어쓰기와 월드 종료 때도 남은 인스턴스를 구분한다. 지원하지 않는 머티리얼, 미준비 프록시와 용량 초과는 기존 컴포넌트를 사용한다. 사용 중인 머티리얼의 플래그를 자동 변경하지 않는다.

**Niagara 제작 계약** · [타격 큐 속성](../../../Source/Project_J/Audio/Project_JGameplayCue_BudgetedImpact.h)의 `RemoteImpactChannel`에 Islands 채널을 지정하며 원래 `ImpactEffect`는 유지한다. 리스너는 GPU 이미터를 가진 단일 시스템으로 준비하고, `Position`은 Niagara Position, `Normal`은 Vector, `Scale`과 `Opacity`는 Float로 만든다. 네 필드를 이름으로 확인한다. 개별 접촉 위치로 채널을 선택하고 리스너가 영역 단위로 읽는다. 채널에 쓰기 전 조건을 충족하지 못하면 즉시 기존 풀을 사용한다. 제출 후 게임 스레드에서 GPU 결과를 기다리거나 같은 이벤트를 이중 재생하지 않는다.

이번에는 이 계약을 소비하는 전용 Niagara 리스너를 확인하지 못해 기존 아트 에셋은 변경하지 않았다. 채널 필드 검사와 기존 풀 수명, 임시 메시의 D3D12 인스턴싱은 자동화로 검증했다. 새 채널의 실제 파티클 수신·출력, 콘텐츠별 소재 호환성 및 화질·성능 이득은 미검증이다.

## 3. 동시 공격 결과

**기본 모드의 관측 결과가 더 좋았다.** 같은 최종 빌드로 두 실행을 순서대로 측정했다. 실행 전 파일 1,597개와 바이너리 항목 51개의 출처 기록이 일치했다. 효과 품질 1, 1280×720, 화면 기반 추가 포즈 정책 0, 같은 PC에서 전용 서버와 클라이언트 둘을 실행했다. 관찰자 1명과 원격 캐릭터 199명의 지상 공격 몽타주가 모두 보인 구간에서 스크린샷 요청과 뒤 두 프레임을 제외했다. 실제 독립 사용자 200명의 피해 정산 부하와는 다르다. 이 표는 장비 정책 시험이다. 신규 효과 스위치는 꺼 두었다.

| 최종 빌드 · ms | 기본 0 · GpuP1Control05 | 직접 재생 3 · GpuP1Direct04 |
|---|---:|---:|
| 동시 공격 표본 | 18 | 14 |
| 프레임 중앙값 / 평균 | 41.44 / 46.76 | 46.16 / 53.01 |
| 프레임 p95 | 81.27 | 81.55 |
| 33.33ms 초과 | 16/18 | 14/14 |
| 게임 스레드 중앙값 | 39.57 | 42.58 |
| GT 애니메이션 독점 시간 중앙값 | 16.10 | 16.19 |
| GT 프레임 끝 갱신 독점 시간 중앙값 | 7.17 | 8.04 |
| GPU 중앙값 | 6.20 | 6.01 |
| 렌더 스레드 / RHI 스레드 중앙값 | 8.76 / 4.50 | 8.99 / 4.54 |
| 원격 포즈 유지 / 이동 그래프 평가 수 중앙값 | 62 / 138 | 68 / 132 |
| 원격별 최대 수신 경과 p95 / 250ms 초과 인원 | 227.41 / 0 | 223.84 / 0 |
| 복귀 구간 프레임 중앙값 | 13.31 | 13.56 |

1. 직접 재생 모드에서 동시 공격 14프레임 중 11프레임에 직접 표시가 있었다. GPU 파츠 누적 589건은 모두 직접 클립이었다. 이 경로가 별도로 올리는 라이브 본 행렬은 없었다. 동일 시각 입력 278건을 생략했고 비교용 시퀀스 추출 474건, 추출 결과 재사용 386건을 기록했다. 원래 렌더링으로 남은 파츠와 CPU 몸체 갱신은 이 수치에 포함되지 않는다.
2. **전체 몸체의 GPU 진행은 0명이다.** 기록된 `pose_routes.csv`에서 200명 모두 `CharacterMesh0`에 `ABP_Spellblade_Body` 후처리와 10개의 모듈 부위를 사용한다. 후처리만으로도 전체 진행의 제외 조건에 해당한다. 관측된 직접 재생의 누적 파츠 수와 해당 리더 수가 각각 589건으로, 각 표본에서 직접 재생한 리더당 한 부위에 그쳤다. 장비의 시각 오차나 리타게팅을 무시해 전체 적용률을 올리지 않았다.
3. 캡처 요청 시각에 200명 모두 보이고 클립 파츠 64개가 등록되어 있었다. `Client1/Rendered/phase5.png`로 군중 배치를 확인했고 복귀 구간의 인스턴스 수는 0이었다. 단일 원경 사진으로 소켓·머리카락·천의 프레임별 오차를 보증할 수 없다.
4. 표본이 짧아 이 표에서 최근접 순위 p95는 각각 관측 최댓값이다. 모드 3은 원격 평가 시점도 바꾼다. 각 실행은 한 차례이며 군중 위치·동시성·서버 경합이 달라 GPU 처리 자체에 4.72ms 차이를 모두 귀속할 수 없다. 두 실행 모두 보간 지연 경고가 있었다. 30fps 충족이나 성능 향상을 주장할 근거는 없다.

**이전 실험과 구분** · 첫 빌드의 `GpuP1Body01`은 직접 표시 불가 시 CPU 행렬 인스턴싱을 유지하던 시제품이다. 13프레임에서 중앙값 52.30ms, GPU 12.15ms였다. 이때 65건의 행렬 준비, 동일 시각의 입력 303건을 생략하고 529건의 포즈 추출 결과를 공유했다. 같은 첫 빌드의 `GpuP1Base03` 기본 중앙값은 43.29ms였다. 첫 빌드의 3번 모드는 최종 3번과 구현이 달라 합산하지 않는다. `GpuP1Base02`는 실행 중 분석기와 테스트 두 파일의 해시가 변경되어 제외하고 다시 측정했다.

### 재현

[네트워크 시험](../../../Scripts/Validation/Measure-Network.ps1)의 공식 시나리오를 사용했다. 기존 이름을 덮어쓰지 않는다. 다른 UE 작업이 없을 때 저장소 루트에서 각 실행이 끝난 뒤 다음 실행을 시작한다. 비교 중 소스, 스크립트와 에셋을 고정한다.

```powershell
$common = @{
    Animation = $true
    NoTrace = $true
    RenderedCrowd = $true
    ClientCount = 2
    RenderedEndpoints = $true
    RenderedGroundCombat = $true
    RenderedFullRoster = $true
    ServerPerformanceThreads = $true
    IrisCSV = $true
    ConnectionBytesPerSecond = 500000
    IrisPacketsPerFullSend = 16
    RenderedLocalClothMax = 10
    RenderedEffectsQuality = 1
    RenderedClientCSV = $true
    NPBlobObservation = $true
    RenderedScreenBudget = 0
}
$run = Get-Date -Format 'yyyyMMdd_HHmmss'
foreach ($policy in 3,0) {
    & ./Scripts/Validation/Measure-Network.ps1 @common -RunName "GpuP1_${run}_$policy" -RenderedGPUOutfit $policy -Port (17970 + $policy)
}
```

[분석기](../../../Scripts/Validation/Summarize-MoverCrowd.py)는 아래처럼 실행한다. 파일 경로는 로컬 측정 결과의 기본 위치다.

```python
from pathlib import Path
from runpy import run_path
summarize = run_path("Scripts/Validation/Summarize-MoverCrowd.py")["summarize"]
for name in ("GpuP1Direct04", "GpuP1Control05"):
    report = summarize(Path("Saved/Validation/GroupD_20260910") / name)
    attack = report["phases"]["attack"]
    print(name, attack["frame_ms"], attack["gt_ms"], attack["gpu_ms"])
    print(attack.get("gpu_outfit"), attack["cpu_scopes_ms"]["Exclusive/GameThread/Animation"])
    print(report["remote_receipts"]["attack_max_age_ms"])
```

## 4. 검증과 적용 판단

- 설치 엔진의 direct UnrealBuildTool로 `Project_JEditor Win64 Development` 증분 빌드를 완료했다. 초기 구현과 직접 재생 전용 변경 후 모두 성공했다.
- 최종 D3D12 오프스크린 실행에서 `ProjectJ.Animation.HiddenLeaderMontageTiming`, `ProjectJ.Crowd.PlayerGPUOutfit`, `ProjectJ.Crowd.GPUBurstInstances`, `ProjectJ.Crowd.GPUBurstRender`, `ProjectJ.Crowd.ImpactChannel`, `ProjectJ.GroupE.EffectsPoolLifetime` 6개가 통과했다. 실제 클립 재사용·이전 프레임 무효화, 여러 트랙이 함께 진행하다 한 트랙이 해제되는 경우, 실제 월드에서 공유 인스턴스의 개별 제거와 종료를 확인했다. 실험 로그는 `Saved/Logs/ProjectJGPUP1_Render02.log`에 있다.
- [측정 증거 테스트](../../../Scripts/Tests/test_mover_crowd_evidence.py) 14개를 실행했다. 예전 로그에는 새 계측값을 0으로 채우지 않는다. 새 실험에서는 파츠·몸체의 소유 관계 오류와 계측 누락을 거부한다.
- 기존 외형의 후처리와 장비 정합성을 유지한다. 강제 전환이나 오차 한도 확대 없이 공격 도중의 전체 몸체 경로를 검증하려면 표준 포즈와 표시용 단일 클립 사이의 소켓·부착·의상 결과를 확인한 외형이 필요하다. 이번 시험은 실제 리스너가 만드는 입자 수, 모션 벡터·화면 오차, GPU 큐 프로파일, 다중 GPU 사양, 독립 200접속, Cook과 배포 검증을 포함하지 않는다.
