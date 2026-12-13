# Project J GPU 연산 이전 조사와 실험 순서

[후속 GPU P1 구현 및 실측 결과](../Reports/ProjectJ_GPU_P1_2026-12-13.md)에서 직접 재생 전용 모드와 기존 외형의 후처리 제약을 확인할 수 있다. 아래 표는 구현 전 기록이다. [후속 대조](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#L370)에서 비동기 스키닝과 인스턴스 가림 판정은 철회했다. 공격 슬롯 공유 실험은 제거했다. 장비는 기본값 0을 유지한다.

2026-12-13 · UE 5.9.0 CL 61469031 · Windows Editor / D3D12 · [기존 P1 결과](../Reports/ProjectJ_Crowd_Balance_2026-12-13.md) · [P1·P2 원안](ProjectJ_MMO_Architecture_Plan_2026-12-12.md)

**우선 시험할 대상은 멀리 있는 플레이어의 몸체와 장비가 한 공격 포즈를 함께 사용하는 경로다.** 현재는 장비가 GPU 클립을 재생해도 CPU가 몸체 포즈를 평가하고 장비와 대조한다. GPU로 옮긴 뒤 실제로 생략한 CPU 작업, 가장 느린 프레임과 표시 품질을 기준으로 채택한다. 두 번째 후보는 반복되는 장식용 타격 효과를 공간별로 묶어 Niagara 인스턴스 수를 줄이는 방식이다.

이 문서는 기존 측정값 재집계와 소스 분석, 외부 자료 조사를 바탕으로 다음 실험을 제안한다. 신규 성능 시험이나 기본 설정 변경은 없다. 기존 우선순위의 G2 원거리 군중 중 P1의 A1~A5·G1을 막는 좁은 범위만 앞당겨 검증한다. 나머지 P2와 서버의 미구현 과제는 그대로 구분한다.

## 1. CPU에서 실제로 사라져야 하는 작업

[기존 측정기](../../../Scripts/Validation/Measure-Network.ps1)와 [분석기](../../../Scripts/Validation/Summarize-MoverCrowd.py)에서 동일한 마지막 빌드의 두 실행을 다시 읽었다. 한 PC에서 에디터 실행 파일로 전용 서버와 클라이언트 둘을 띄웠다. 관찰자 한 명과 원격 199명이 모두 보이고 지상 공격 몽타주가 동시에 재생된 구간만 사용했다. 게임의 실제 입력 경로를 거쳤지만 200개 독립 연결의 상호 피해·정산 부하와는 차이가 있다.

| 관찰자 지표 | WaveBase10 기본 | WaveClip09 장비 모드 2 |
|---|---:|---:|
| 동시 표본 / 첫 표본~마지막 표본 경과 | 16 / 0.972초 | 16 / 0.986초 |
| 프레임 중앙값 / p95 | 49.90 / 84.90ms | 44.15 / 87.91ms |
| 프레임 평균 | 51.61ms | 52.58ms |
| 33.33ms 초과 | 15/16 | 16/16 |
| 게임 스레드 중앙값 / p95 | 44.25 / 69.93ms | 44.60 / 83.38ms |
| GPU 중앙값 / p95 | 6.22 / 12.50ms | 6.22 / 12.63ms |
| 렌더 스레드 중앙값 / p95 | 9.30 / 39.43ms | 8.62 / 67.79ms |
| RHI 스레드 중앙값 / p95 | 4.45 / 5.06ms | 4.91 / 13.56ms |
| GT 애니메이션 독점 시간 중앙값 | 18.02ms | 18.21ms |
| GT 프레임 끝 갱신 독점 시간 중앙값 | 8.35ms | 6.30ms |
| 이동 그래프 평가 / 원격 포즈 유지 중앙값 | 143 / 57 | 125.5 / 74.5 |
| 본인 판정용 / 원격 시각용 포즈 요청 중앙값 | 1 / 199 | 1 / 199 |
| 직접 클립 관측 프레임 / 최대 장비 파츠 수 | 0 / 0 | 11 / 77 |

- 기본 프레임 중앙값과 30fps 예산의 차이는 약 16.56ms다. GT만 봐도 약 10.92ms 차이가 있다. 클라이언트의 GT 애니메이션 18.02ms에 포즈 선택·완료 등 여러 작업이 포함된다. 이를 통째로 절감 가능한 시간으로 잡지 않는다. 작업이 겹치므로 둘을 더하거나 GPU 시간에서 여유분을 산정하면 안 된다. CPU 작업자 시간 합, GT 내부의 중첩 타이머도 마찬가지다.
- 장비 모드 2는 프레임 중앙값은 낮아지고 평균은 높아졌다. GT와 애니메이션 중앙값은 거의 그대로다. 포즈 유지 수도 다르다. 표본 16개의 최근접 순위 p95는 최대값 하나다. 렌더 스레드 꼬리 지연의 원인을 셰이더 컴파일이나 프로바이더 전환으로 확정할 수 없다. 해당 프레임의 작업 대기·리소스 생성·서버 경합을 추적한다.
- [관찰 코드](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L699)의 `source_gameplay_pose_demands`는 `IsCombatCritical()` 집계다. 여기서 200을 보고 모든 몸체가 게임플레이 판정용 본을 요구한다고 해석하면 안 된다. 별도 `gameplay_pose_requests`와 `remote_visual_pose_requests`를 사용한다.
- 두 실행 모두 중앙값 기준 몸체의 예상 LOD 0이 200개, 모듈 파츠 2,000개, Nanite 파츠 1,400개였다. 이 수치는 드로 콜 수나 매 프레임 평가한 본 수와 다르다. 로컬과 원격의 본 수·갱신 수·부착물·실제 평가를 따로 확인한다.
- 모드 2에서 프레임마다 센 직접 클립 수 합은 822, 인스턴싱 파츠 수 합은 8,604였다. **파츠를 프레임별로 누적한 비율은 9.55%**다. 한 캐릭터가 여러 장비를 착용한다. 이 비율은 사용자 수·GPU 점유율·절감률·실제 픽셀의 비율을 뜻하지 않는다.
- 로그에 기록된 관찰자 환경은 Ryzen 7 9800X3D, Radeon RX 9070 XT, D3D12, WindowsEditor, 출력 1280×720, 효과 품질 1이다. 같은 PC의 서버도 기본 공격 구간에서 프레임 중앙값 39.91ms였다. 고해상도·대형 월드나 다른 GPU에 같은 여유를 가정하지 않는다. GPU 수치와 게임 프레임의 시차도 고려한다.

### 직접 재현할 수 있는 집계

기존 기록이 있는 환경에서 저장소 루트 기준으로 다음 Python을 읽기 전용으로 실행할 수 있다. [분석기의 동시 공격 조건](../../../Scripts/Validation/Summarize-MoverCrowd.py)을 먼저 통과해야 한다. 캡처 요청과 뒤의 두 프레임을 제외한다.

```python
import csv, runpy
from pathlib import Path

summarize = runpy.run_path("Scripts/Validation/Summarize-MoverCrowd.py")["summarize"]
for name in ("WaveBase10", "WaveClip09"):
    root = Path("Saved/Validation/GroupD_20260910") / name
    attack = summarize(root)["phases"]["attack"]
    with (root / "Client1/Rendered/frames.csv").open(encoding="utf-8-sig", newline="") as f:
        rows = [r for r in csv.DictReader(f) if r["phase"] == "5"]
    omit = {i+j for i, r in enumerate(rows) if int(r["capture_requested"]) for j in range(3)}
    active = [r for i, r in enumerate(rows) if i not in omit
              and r["rendered_actors"] == r["montages"] == "200"]
    assert len(active) == attack["frame_ms"]["samples"]
    clips, parts = (sum(int(r[k]) for r in active) for k in ("gpu_outfit_clips", "gpu_outfit_parts"))
    print(name, attack["frame_ms"], clips, parts, clips / parts if parts else None)
```

## 2. 프로젝트에 이미 있는 경로와 UE 5.9의 선택지

| 현재 지점 | 소스에서 확인한 동작 | 다음 비교 |
|---|---|---|
| [플레이어 장비](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L38) | `ProjectJ.Player.GPUOutfit`의 0은 기존 장비, 1은 실제 포즈 행렬의 인스턴싱, 2는 일치하는 공격 구간의 직접 재생이다. 0이 기본이다. | 0·1·2를 같은 조건에서 측정해 배치 이득과 CPU 포즈 대조 비용을 분리한다. |
| [장비 후보 검사](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L390) | 단일 몽타주·슬롯, 완전한 혼합 가중치, 비가산 클립 등을 요구한다. [`Probe->Sample`과 `GetAnimationPose`](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L347)가 CPU에서 시퀀스를 추출하고 리더의 컴포넌트 공간 변환과 비교한다. | 매 프레임 대조가 필요한 개체는 현행 경로에 둔다. 전체 CPU 평가를 건너뛸 수 있는 제한된 조합을 제작 단계에서 식별한다. |
| [행렬 준비와 제출](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L913) | 현재 파츠의 팔레트를 먼저 준비한 후 `Publish`에서 직접 클립 여부를 판정한다. 요청이 끊긴 배치는 제거한다. | 표시 방식 전환 때 사용하지 않은 준비 바이트, 배치 생성·파괴, 트랙 재할당과 예외 복구 비용을 센다. 불필요한 준비가 실제로 많이 생기는지부터 확인한다. |
| [플레이어 갱신](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L212) · [거리 및 보호 정책](../../../Source/Project_JCharacter/Private/System/Project_JCharacterAnimationBudgetSubsystem.cpp#L295) | 이미 원격 시각용 포즈와 판정용 포즈를 구분하며 제한적으로 몽타주 시계만 진행할 수 있다. | 기존 보호 조건을 공유한다. 한 프레임 재사용의 가정을 여러 프레임 연속 생략으로 무조건 확장하지 않는다. |
| [NPC 표현](../../../Source/Project_JCharacter/Private/Mass/Project_JAmbientCrowdSubsystem.cpp#L70) | 선별한 주민과 일부 원거리 NPC의 이동 루프는 기존 트랙을 사용한다. `CombatCrowdMontage` 기본값은 0이며 활성화해도 원래 애니메이션과 알림을 유지한다. | 원거리 이동 루프에서 공격 레이어 하나를 추가하는 작은 실험으로 시작한다. 플레이어와 NPC의 접근 권한·복귀 조건은 따로 유지한다. |
| [빌드 규칙](../../../Source/Project_JCharacter/Project_JCharacter.Build.cs#L57) · [프로젝트 선언](../../../Project_J.uproject#L127) | UAF·UAFAnimGraph와 MassCharactersRuntime은 Editor·Game·Client 경로에 들어간다. 현재 `UAFMass`는 에디터 한정이다. | 에디터의 UAFMass 실험을 배포용 의존성으로 간주하지 않는다. 전용 서버에서 렌더러가 필요 없는 경로를 유지한다. |

### 엔진에서 확인한 실제 구현

[Epic UE 5.9 릴리스 노트](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-5-9-release-notes)의 **Mass Animation and Movement**는 실험 기능이다. 인스턴싱된 스킨드 메시에서 Blend Space와 수동 레이어를 쓸 수 있다. [Nanite 스켈레탈 메시](https://dev.epicgames.com/documentation/unreal-engine/working-with-naniteenabled-content)는 애니메이션 LOD와 애니메이션 뱅크 인스턴싱을 지원한다. 모든 UAF 그래프나 몽타주의 의미가 자동으로 GPU에 이전되는 것은 아니다.

다음은 이 PC의 `C:/Program Files/Epic Games/UE_5.9/Engine/Source/Runtime/`을 기준으로 읽은 경로다. 엔진 소스는 프로젝트에 복사하지 않는다.

| 설치 소스와 탐색 기호 | 구현에 주는 제약 |
|---|---|
| `Engine/Classes/Animation/AnimSequenceTransformProviderBuilder.h`의 `AddLayer`, `AddSequence`, `AddBlendSpace`, `Build` | 미리 등록한 클립과 이동 블렌드를 조합하는 첫 후보다. 현재 [장비 빌더](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L463)는 시퀀스 한 개, 기준 포즈 루트, 보수적 경계를 사용한다. |
| `Engine/Private/Animation/AnimSequenceTransformProviderBuilder.cpp`의 `ValidateContents`, `ValidateOwnerBoneLimits` | 기본 레이어 0 제약, 가산 레이어와 시퀀스별 경계 조합 제한, Nanite LOD 0, 본 수와 소켓 요구를 검사한다. 신규 모델·플랫폼마다 실패 원인을 남긴다. |
| `Engine/Classes/Animation/AnimSequenceTransformProviderData.h`의 `AllocateTrack`, `SetManualData`, `SetManualPosition`, `SetLayerWeight`, `DeallocateTrack` | 원격 공격 시각은 기존 몽타주 시계에서 가져온다. 매 프레임 전체 본을 보내는 경로와 실제 제출량을 비교한다. |
| `Renderer/Private/Skinning/AnimSequenceTransformProvider.cpp`의 `EvaluateConcatenateScatter` | 이 버전에서 실제 계산 셰이더를 등록하고 해당 패스를 `ERDGPassFlags::Compute`로 추가한다. GPU에서 실행한다는 사실만으로 비동기 큐와 겹친다고 가정하지 않는다. |

[스켈레탈 메시 렌더링 경로](https://dev.epicgames.com/documentation/en-us/unreal-engine/skeletal-mesh-rendering-paths-in-unreal-engine)에서 다루는 GPU 스키닝은 정점 변형 단계다. 포즈 선택·혼합, 애니메이션 완료, 소켓과 노티파이 비용은 따로 추적한다. Compute Skin Cache가 적용되는 메시에서는 메모리 한도와 초과 시 대체 경로도 확인한다. Nanite 메시 전체를 기존 Skin Cache 사용량으로 설명하지 않는다.

## 3. P1에서 먼저 시험할 구조

### 3.1 원거리 캐릭터의 공격 포즈를 한 번만 결정한다

```text
서버 GAS · 이동 · 판정과 확정 이벤트
                 ↓ 기존 복제
클라이언트 몽타주 시계 · 중요도 · 포즈와 소켓 소비자 확인
                 ├─ 판정·근접·상호작용 필요 → 기존 CPU 포즈 → 현재 몸체와 장비
                 └─ 검증된 원거리 시각 조합 → 클립·위상·가중치·월드 변환
                                             ↓
                                  GPU 몸체와 호환 장비의 표현
```

1. **선택을 앞당긴다.** 현재 장비의 월드 틱 후처리에서 CPU 평가를 이미 끝내면 해당 프레임의 몸체 비용은 회수할 수 없다. 기존 애니메이션 예산 결정 시점에서 다음 평가 후보를 정하고, 실제 갱신 직전에 긴급 수요를 한 번 더 본다. 판정·카메라·파티·최근 목표·피격·사망·루트 모션·탑승·관전·여러 뷰 중 하나라도 보호 대상이면 정밀 경로를 우선한다.
2. **호환 조합을 좁힌다.** 우선 한 골격, 한 외형, 지상 단일 슬롯의 완전 혼합 구간, 고정 재생 속도와 순수 시각용 동작만 지원한다. 원격 199명 중 이 조건을 통과하는 수는 아직 모른다. 실험 전에 후보 수와 제외 사유를 세고, 대상이 적다면 포즈 공유나 완료 작업 절감부터 검토한다. 기존 [UAF 제작 계약](../../Animation/Authoring/UAF_Presentation_Authoring.md)과 [공격 정의](../../../Source/Project_JCharacter/Private/Combat/Project_JAttackDefinition.cpp)를 사용한다. 골격, 메시·장비 구성, 리타게팅, 클립 압축·루트 정책, 레이어·머티리얼과 승인한 구간의 버전이 달라지면 원래 경로로 돌린다. 제작 시 표본 일치만으로 런타임 IK·후처리 차이를 허용하지 않는다.
3. **CPU 본을 읽는 소비자부터 확인한다.** 부착 소켓, 궤적, 발·손 IK, 천, 충돌, 카메라, 트레일, 노티파이가 실제 본에 의존하면 해당 개체는 제외한다. 순수 시각 소켓에는 별도로 검증한 소수 궤적이나 동일 트랙을 쓰는 부착 표현을 시험한다. 소켓 하나 때문에 몸체 전체를 계속 평가한다면 그 비용을 계측한다.
4. **시간 소유자는 하나로 유지한다.** 서버와 기존 몽타주가 재생·취소·점프·재생률·알림 순서를 소유한다. GPU는 표시할 위상을 입력받는다. 게임플레이 이벤트와 소리는 GPU 결과를 기다리지 않는다. 클립 전환 중 장비와 몸체가 달라지지 않도록 같은 시각 결정으로 제출하되 서로 다른 스킨드 에셋의 트랙이나 본 행렬을 임의로 공유하지 않는다.
5. **검증과 제품 경로를 구분한다.** 첫 실험에서는 CPU 원본을 유지하고 표본을 대조한다. 이중 평가 실행은 품질 검증용이다. 이후 호환성이 입증된 조합에서만 CPU 본 갱신을 실제로 생략해 성능을 잰다. 불일치가 발견되면 원본으로 복귀한다. 기존 [장비 오차 기준](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L361)은 장비 선별 기준이며 몸체·손끝·화면 오차는 별도로 검사한다.
6. **복귀까지 설계한다.** 준비 완료와 첫 유효 렌더 프레임을 확인한 뒤 표시를 바꾼다. 접근, 장비 변경, 피격, 텔레포트, 영역 전환, 취소 시 현재 시각으로 CPU 포즈를 복원하고 이전 변환·모션 벡터를 맞춘다. 이전 세대의 비동기 완료는 폐기한다. 사라짐, 이중 표시, 잘못된 잔상, 재생 이벤트 중복과 해제 누락을 시험한다.

**더 저렴한 대조군도 둔다.** [Epic Animation Sharing](https://dev.epicgames.com/documentation/unreal-engine/animation-sharing-plugin-in-unreal-engine)의 상태별 포즈 공유 방식을 참고해, 같은 골격·위상·상태의 순수 시각 포즈만 공유하거나 현재 원격 갱신을 재사용한다. [Epic 애니메이션 최적화](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-optimization-in-unreal-engine)에서 설명하는 병렬 평가 뒤 완료 작업과 물리 갱신도 측정한다. 개별 처리해야 하는 적중·취소 시각을 군중 편의상 맞추지 않는다.

### 3.2 이펙트는 인스턴스 수와 파티클 연산을 따로 줄인다

[Niagara 최적화 지침](https://dev.epicgames.com/documentation/unreal-engine/scalability-and-best-practices-for-niagara)에 따르면 GPU 시뮬레이션을 선택해도 시스템과 이미터 스크립트는 CPU에서 돈다. 적은 파티클을 내는 효과를 개별 GPU 시스템 수백 개로 바꾸면 생성·관리 비용이 남는다.

| 효과 | 제안과 근거 | 회귀 위험 |
|---|---|---|
| 동시 타격의 작은 불꽃·먼지 | [Niagara Data Channels](https://dev.epicgames.com/documentation/unreal-engine/niagara-data-channels-overview)의 공간별 리스너에 위치, 법선, 크기, 색, 난수 시드, 발생 시각만 모아 보낸다. [현재 타격 큐](../../../Source/Project_J/Audio/Project_JGameplayCue_BudgetedImpact.cpp#L43)의 허용 판단 뒤에서 분기한다. | 공간 분할 경계의 이중 생성, 오래된 이벤트 재생, 월드 원점·큰 좌표계, 리스너 유휴 해제, 화면 밖 경계 상자 |
| 많은 입자를 쓰는 폭발과 잔해 | 같은 입력 수로 기존 풀, 공간별 리스너, GPU 파티클 추가를 차례로 비교한다. 상태가 단순한 장식은 [Lightweight Emitters](https://dev.epicgames.com/documentation/unreal-engine/niagara-lightweight-emitters-overview?lang=en-US)도 비교한다. | 정렬·반투명 오버드로, 픽셀 비용, 작은 작업을 여러 번 제출하는 비용 |
| 지속 오라·부착 트레일 | [지속 오라](../../../Source/Project_JCharacter/Private/Combat/Project_JGameplayCue_PersistentAura.cpp)와 [장착 및 부착 처리](../../../Source/Project_JCharacter/Private/Components/Project_JCombatPresentationComponent.cpp)에서 소유권과 수명을 유지한다. 장식용 꼬리만 분리할 수 있다. | 해제·사망·재장착·이전 때 잔상, 풀 반환 후 색상·변수 오염, 잘못된 부착 위치 |
| 보스 장판·회피 경고·본인 접촉 | 기존 [표현 예산](../../../Source/Project_JCharacter/Private/System/Project_JPresentationBudgetSubsystem.cpp)과 게임플레이 타이밍을 보존한다. 경고의 형태·시작·종료를 단순화된 대체 표시에서도 유지한다. | GPU 정체, 공간 리스너 제거, 가시성·품질 강등으로 필수 피드백 누락 |

[기존 FX 관찰기](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.FX.cpp)에는 풀, 컴포넌트, 활성·제외 사유, 자산 대기열 측정이 있다. 공유 리스너에서는 시스템 개수와 실제 출력 이벤트 수가 달라진다. 입력→허용→리스너 수신→표시와 만료·거절 사유를 각기 세야 한다. 출력이 줄어 빨라진 실행은 같은 품질의 성능 개선으로 채택하지 않는다.

### 3.3 CPU와 GPU의 경계

- **CPU에 남기는 것**은 서버의 GAS·피해·자원·충돌·경로·보상·복구, 클라이언트의 Mover 예측, 로컬 입력, 필수 경고·소리의 시간, 게임플레이 노티파이다. 현재 [네트워크 시험](../../../Scripts/Validation/Measure-Network.ps1#L231)의 전용 서버는 `-NullRHI`를 사용한다. 클라이언트 GPU 가시성으로 서버 AOI나 적중 여부를 결정하지 않는다.
- **GPU에 맡기기 좋은 것**은 별도의 CPU 결과 회수가 필요 없는 포즈 재생, 정점 변형, 인스턴스 가시성, 장식 입자와 궤적이다. [투사체 관리자](../../../Source/Project_JCharacter/Private/Combat/Project_JProjectileManagerSubsystem.cpp#L182)의 병렬 이동·이전 구간 충돌과 권위 콜백은 유지한다. 화면에서 누락될 수 있는 깊이 버퍼 충돌은 장식 잔해에만 사용한다.
- **데이터 제출**은 안정적인 개체 식별자와 재사용 세대, 에셋·클립 인덱스, 기준 시각·위상·속도, 현재·이전 변환, 표시 등급의 변경분 중심으로 설계한다. 동일한 에셋과 본 매핑은 공유한다. 게임 스레드에서 필요한 값만 확정하고 작업자와 렌더 단계에는 수명이 보장된 스냅샷을 전달한다. 렌더 스레드가 UObject 수명이나 가변 장비 배열에 의존하지 않게 한다.
- **전송량 예시**로 200명 × 150본 × 48바이트라면 현재 3×4 단정도 행렬만 매회 1.44MB다. 반대로 1인당 64바이트의 클립 제어 데이터만 바뀌면 12.8KB다. 이는 전송 전략의 계산 예시다. 실제 구현은 압축 변환·리더 공유·미변경 생략을 쓰므로 이전 변환, 파츠별 트랙, 정렬, 중복 갱신과 뱅크 상주량을 포함해 실측한다. [NVIDIA 전송 최적화 원리](https://developer.nvidia.com/blog/how-optimize-data-transfers-cuda-cc/)에서 작은 전송을 묶는 원칙만 참고한다.
- **동기화**는 [UE Render Dependency Graph](https://dev.epicgames.com/documentation/unreal-engine/render-dependency-graph-in-unreal-engine)의 리소스 의존성을 사용한다. 기존 프로바이더로 부족할 때만 새로운 패스를 검토한다. CPU가 같은 프레임에 GPU 결과를 기다리는 설계를 피한다. 진단용 회수는 완료된 세대만 지연 소비한다. 비동기 컴퓨트는 대기와 장벽이 줄고 전체 프레임도 개선될 때만 채택한다. [AMD RDNA 성능 가이드](https://gpuopen.com/learn/rdna-performance-guide/)와 대조한다.

## 4. P2까지 포함한 우선순위

| 원안 | 우선 검토할 작업 | 판단 기준 |
|---|---|---|
| P1 A1~A5·G1, P2 G2 일부 | 원거리 몸체의 포즈·장비·소켓 공동 처리. 궤적 계산, Motion Matching, IK·리타게팅은 실제 소비가 사라진 개체에서만 생략 | GT 평가·완료 시간, 실제 생략 개체 수, 복귀 시 가림·손발 오차, 긴 프레임 |
| P1 V1~V4 | 장식 효과의 일괄 전달과 활성 시스템 수 절감. 개별 경고·오디오의 동시 재생 우선순위 보존 | 이벤트 누락, 첫 표시 지연, GT와 GPU 양쪽 비용, 오디오 장치 포함 재검증 |
| P1 A6·C1~C3, P2 C4 | 권위 이동과 전투는 기존 CPU 경로. 원거리 투사체·흔적에만 단순한 GPU 궤적 표시 | 충돌 전후 위치 오차, 잘못된 잔상·중복 적중, 보정·취소 입력 |
| P1 W1·W2, P2 W3·W5 | 월드 셀, 캐릭터 종류, 클립 집합의 준비·퇴출을 [자산 수명](../../../Source/Project_JCore/Private/System/Project_JVisualAssetSubsystem.cpp)·[월드 선로딩](../../../Source/Project_J/World/Project_JWorldStreamingComponent.cpp)에 연결 | 최초 사용 정지, VRAM 최고·회복, 반복 순간 이동, 셀 제거와 로드 취소 뒤 잔류 |
| P2 G2·G3 | 비전투 원경 주민의 군집 움직임, 가시성, 간소화된 애니메이션. 고정 외형·짧은 반복에 한해 VAT나 임포스터를 비교 | 시야 교차, 계단·경사·충돌, 조작 대상 전환, 장비 조합별 메모리. 상호작용 전 권위 개체를 준비 |
| P2 W4·S6 | 체력바·이름표·채팅은 변경 기반 갱신과 화면 내 수 제한부터 검토 | Slate 시간과 접근성·대상 식별을 확인한 뒤 실제 표시 비용이 클 때만 대량 마커를 GPU로 그림 |
| P1 S1~S5·S7·S8 | 서버 이동, 결정 순서, 영수증, 임대, 복제·장애 복구는 별도 CPU·DB·네트워크 과제로 유지 | 클라이언트 프레임 개선은 서버 기능이나 독립 200접속의 통과 근거가 될 수 없다. |

### 함께 추적할 비용

- **천**은 두 실행 모두 천이 연결된 구성 200개 중 `cloth_tick_parts` 중앙값이 1개였다. 이 값은 [컴포넌트 조건](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L907)이다. 실제 Chaos 작업 수나 GT의 대기 시간은 별도다. 이 조건에서 대규모 GPU 천 전환을 선행하지 않는다. 멀리 있는 망토는 단순 본 애니메이션·재질 변형의 실루엣을 비교한다.
- **그림자와 경계 상자**는 [Virtual Shadow Maps](https://dev.epicgames.com/documentation/unreal-engine/virtual-shadow-maps-in-unreal-engine?application_version=5.9)의 캐시 무효화와 함께 본다. 변형·WPO와 과대한 경계 상자는 비용을 늘릴 수 있다. 반대로 너무 작은 상자는 공격 끝부분이나 긴 트레일을 잘라낼 수 있다. 카메라 급전환, 낮은 태양 각도, 반사·그림자 뷰, TAA/TSR 잔상과 모션 벡터를 확인한다.
- **배치와 VRAM**은 직업·체형·염색·장비 조합, 여러 클립과 뱅크를 기준으로 잰다. 단일 복장 200명의 이득이 혼합 복장에서도 유지되는지 본다. 이전 트랙과 신규 배치가 공존하는 순간의 최고 상주량, 교체율, 장비별 폴백을 남긴다. 캐시는 상한과 해제 조건을 둔다.
- **PSO와 스트리밍**은 [Epic PSO 사전 캐싱](https://dev.epicgames.com/documentation/unreal-engine/pso-precaching-for-unreal-engine)에 따라 런타임 생성 조합의 첫 사용과 예열 후를 분리한다. 준비가 안 된 동안 원래 표시 경로를 유지한다. 에디터에서의 CVar 값으로 Cook한 Game 빌드의 누락·늦은 준비를 판정하지 않는다.

## 5. 논문·게임사 발표·공개 구현에서 가져올 부분

| 직접 볼 자료 | 프로젝트에 적용할 원리 | 한계 |
|---|---|---|
| Beacco, Pelechano, Andújar, [A Survey of Real-Time Crowd Rendering](https://onlinelibrary.wiley.com/doi/10.1111/cgf.12774), Computer Graphics Forum, 2016 | 거리·화면 면적·지각 품질에 맞춰 애니메이션, 기하, 가시성의 등급을 분리한다. | 거리 하나로 직업·장비·교전 중요도를 결정할 수 없다. |
| Lister, Laycock, Day, [A Dynamic Caching System for Rendering an Animated Crowd in Real-Time](https://research-portal.uea.ac.uk/en/publications/a-dynamic-caching-system-for-rendering-an-animated-crowd-in-real-/), Eurographics 2009 · [초록](https://diglib.eg.org/items/524521e2-82fd-416c-92ed-e315300da8ed) | 같은 애니메이션 프레임을 재사용하는 제한된 캐시를 검토한다. 실제로 동작·위상이 겹치는 원경에서만 적중률을 잰다. | 변형된 결과 저장은 VRAM을 사용한다. 포즈 공유와 완성 정점 캐시는 비용이 다르다. |
| Dong, Peng, [Real-Time Large Crowd Rendering with Efficient Character and Instance Management on GPU](https://onlinelibrary.wiley.com/doi/10.1155/2019/1792304), 2019, 특히 4·5절 | 캐릭터 원본 데이터와 인스턴스 데이터를 분리하고 가시성·표현 등급에 맞게 접근량을 줄인다. | 논문의 렌더링 인원 수를 UE의 복제·전투·AI 동시 처리량으로 환산하지 않는다. |
| Lombardo, Gadia, Maggiorini, [Massive Crowd Simulation with Parallel Computing on GPU](https://expertise.unimi.it/resource/item/1389325), IEEE Access 2024 | 대량 비전투 배경 주민의 흐름과 혼잡을 시각적으로 보완할 때 검토한다. | 연속체 모델이 개별 몬스터의 어그로, 행동 트리, 충돌과 서버 권위를 대신할 수 없다. |
| Bryan Dudash, [GPU Gems 3, 2장 Animated Crowd Rendering](https://developer.nvidia.com/gpugems/gpugems3/part-i-geometry/chapter-2-animated-crowd-rendering) | 공유 애니메이션 데이터, 인스턴스별 클립과 시간, 부위 조합별 묶음을 이해하기 좋다. | DX10 시대 샘플이다. UE 5.9의 네이티브 트랙을 먼저 사용하고 별도 텍스처 포맷은 필요할 때만 검토한다. |
| IO Interactive, Kasper Fauerby, [Crowds in Hitman: Absolution](https://media.gdcvault.com/gdceurope2012/Presentations/Programming/Kasper_Fauerby_Programming_CrowdsInHitman.pdf), GDC Europe 2012, 슬라이드 20~24 | 반복 동작의 동기화가 눈에 띄고 근거리 품질과 조향 반응이 충돌했던 사례다. 원경 주민의 초기 위상 다양화와 근거리 복원 시험에 적용한다. | 공격 시작·피격·회피 시각을 임의로 분산하면 안 된다. |
| [TurboSequence](https://github.com/LukasFratzl/TurboSequence), MIT | UE용 본 기반 GPU 인스턴싱, Niagara 연결과 레이어 마스크를 비교한다. 저장소가 밝히는 CPU 비용도 살핀다. | 현 프로젝트의 Nanite·UAF·리타게팅·Cook 호환성을 확인하기 전에는 설치하지 않는다. |
| [zeux/niagara](https://github.com/zeux/niagara), MIT · [drawcull.comp.glsl](https://github.com/zeux/niagara/blob/master/src/shaders/drawcull.comp.glsl) | 절두체와 깊이 피라미드를 이용한 가시성 판정, 상세 수준 선택과 간접 제출의 공개 구현이다. | Vulkan 실험 렌더러이며 Epic의 Niagara와 무관하다. UE의 기존 인스턴스 컬링 작업과 중복하지 않는다. |
| [AMD GPUParticles11](https://github.com/GPUOpen-LibrariesAndSDKs/GPUParticles11), MIT | 입자의 깊이 버퍼 충돌과 정렬 셰이더를 읽어 비용과 화면 공간 제약을 파악한다. | D3D11 예제다. 게임플레이 충돌에 적용하지 않는다. |

위 OSS는 구현 비교 자료다. 코드를 가져오거나 플러그인을 설치하지 않았다. 실제 도입 시에는 선택한 커밋, 하위 의존성·샘플 자산 라이선스, 엔진 업데이트 비용을 확인한다.

## 6. 구현 전에 고정할 실험과 채택 기준

| 순서 | 한 번에 바꿀 변수 | 확인할 결과 |
|---|---|---|
| 1. 현재 기준 | 같은 캐릭터 배치, 입력, 카메라, 설정에서 장비 모드 0·1·2만 교체 | 트랙 수, 준비했지만 버린 행렬, 장비별 실패 사유, 로딩 직후와 예열 이후의 GT·렌더·GPU 차이 |
| 2. CPU 대조군 | 전체 품질을 지켜야 할 대상을 고정한 뒤 원거리 포즈 재사용·평가 빈도만 변경 | GPU 도입 없이 절약 가능한 GT 시간, 포즈 경과와 노티파이 누락 |
| 3. 한 외형 검증 | 한 지상 공격에 대해 CPU 원본과 GPU 후보를 함께 비교한 뒤 통과한 조합에서만 CPU 평가 생략 | 실제로 사라진 `RefreshBoneTransforms`·평가·완료 횟수, 소켓·손발·부착물의 위치 차이, 준비 실패 시 복귀 |
| 4. 이펙트 단독 | 캐릭터 정책을 고정하고 기존 풀 → 공간 공유 → 공유와 GPU 파티클 조합 | 동일한 사건 수에서 시스템·이미터 수, GT, GPU, 반투명 픽셀, 발생부터 첫 표시까지의 지연 |
| 5. 혼합·확장 | 직업·장비 종류, 가시 인원, 근접 인원 비율, 해상도, 조명과 이동을 각각 변경 | 배치 분산, VRAM·PSO, 그림자, 카메라 급전환, 장비 해제와 대규모 취소 후 회복 |
| 6. 출시 판정 | 다른 사양과 실제 월드, Cook한 클라이언트, 서버 분리 환경 | 품질별 최소 사양, 장시간 반복, 클라이언트 지연과 서버 틱을 분리해 확인 |

**현재 도구로 가능한 측정**

- 네트워크 시험은 [기존 재현 명령](../Reports/ProjectJ_Crowd_Balance_2026-12-13.md)의 실행 이름을 매번 바꾸고 `-RenderedGPUOutfit 0`, `1`, `2`를 독립 비교한다. `-RenderedScreenBudget 0`과 나머지 조건을 고정한다. 단독 장면의 밀도·거리·NPC·효과 비교에는 [Measure-RenderedCrowd.ps1](../../../Scripts/Validation/Measure-RenderedCrowd.ps1)을 쓴다. 두 종류의 수치를 같은 모집단으로 합치지 않는다.
- [기존 클라이언트 추적](../../../Scripts/Validation/Measure-Network.ps1#L305)은 `cpu,frame,bookmark,task` 채널이다. [Unreal Insights Timing 패널](https://dev.epicgames.com/documentation/unreal-engine/using-the-timing-panel-in-unreal-insights-for-unreal-engine)에서 게임 스레드의 선행 조건, 완료 대기와 렌더 제출 순서를 연결한다. 캡처 오버헤드가 있는 실행을 프레임 기준선으로 섞지 않는다.
- GPU 큐와 장벽은 별도의 [Radeon GPU Profiler](https://gpuopen.com/rgp/) 캡처에서 확인한다. [AMD UE 성능 측정 지침](https://gpuopen.com/learn/unreal-engine-performance-guide/)을 따라 동일 카메라와 부하에서 그래픽·컴퓨트·복사 큐의 실제 중첩, 대기와 메모리 전송을 대조한다. 현재 자료에 GPU 큐 캡처는 없다.
- 첫 실험의 제안 조건은 50·100·150·200명, 낮음·중간 및 상위 품질, 720p와 목표 해상도, 동일 입장·공격·복귀다. 우선 같은 설정을 교차 순서로 5회 이상 반복하고, 후보를 좁힌 이후에는 공격 구간이 충분히 쌓이는 긴 반복 재생을 별도로 설계한다. 5회나 짧은 표본만으로 p99 안정성을 판정하지 않는다. 원본 표본·실행별 분포와 예열 여부를 보존한다.

**출시 설정에 반영하는 기준**

1. 같은 입력에서 피해, 순번, 자원, 취소, 경고, 소리와 노티파이가 달라지면 성능과 무관하게 보류한다. 모델 누락이나 장비 폴백을 성능 이득으로 계산하지 않는다.
2. 예산을 넘긴 프레임 비율과 GT의 실제 평가·완료 비용이 반복해서 줄고, 느린 프레임·조작 응답·포즈 경과·GPU 메모리 문제가 다른 구간으로 이동하지 않아야 한다. 30fps의 33.33ms 목표 충족과 부분 개선을 분리한다.
3. 특정 GPU나 품질에서만 이득이면 해당 프로필에만 적용한다. 일괄 활성화, 자체 엔진 스케줄러, 별도 GPU 백엔드, 전면 ECS 전환은 이 자료만으로 정당화되지 않는다.

**첫 구현의 종료 조건**은 한 외형의 원격 공격에서 게임플레이 이벤트의 일치를 보이면서 실제 CPU 몸체 평가 수가 감소하고, 반복 측정의 프레임 지연도 개선되는 것이다. 충족하지 못하면 CPU 포즈 재사용 대조군으로 돌아가 남은 비용을 추적한다.
