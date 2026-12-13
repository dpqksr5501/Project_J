# 200캐릭터 공격의 UAF 슬롯 공유와 GPU 장비 경로

2026-12-13 · UE 5.9.0 · Windows Editor Development · [이전 GPU P1](ProjectJ_GPU_P1_2026-12-13.md) · [조사 및 적용 기준](../Planning/ProjectJ_GPU_Offload_Research_2026-12-13.md)

**현행 상태** · [공격 슬롯 공유를 제거했다](ProjectJ_MMO_Audit_Verification_2026-12-13.md#13-공격-슬롯-공유-제거). GPU 장비는 기본값 0을 유지한다. 아래 구현·옵션·명령은 [실험 당시 커밋](https://github.com/dpqksr5501/Project_J/tree/db318426f59143c580914e5e5cd37ede7f7f4499)에서만 재현한다. 최종 실행의 공유 단독 프레임 중앙값은 40.63 ms에서 39.15 ms로 낮아졌지만, 33.33 ms 초과가 15/18에서 16/17로 늘었다. GPU 장비 병행은 47.54 ms였다. 슬롯 중복 제거는 확인했지만 200캐릭터 30fps와 안정적인 성능 개선은 확인하지 못했다.

## 왜 공유 위치를 바꿨나

1. 기존 실험에서 GPU가 장비를 직접 그려도 본체의 애니메이션 그래프와 후처리는 계속 실행됐다. 전체 몸체가 GPU에서 진행한 사례는 없었다. CPU의 공통 작업과 캐릭터별 보정을 분리할 수 있는지 먼저 확인했다.
2. `SharedPoseShadow01`은 예상한 Spellblade 공격과 런타임 공격이 달라 비교 0건으로 실패했다. 이 실행은 성능 집계에서 제외했다. 실제 리더는 `SK_Spellblade_Leader`, 메인 클래스는 `ABP_Player_Master_C`, 후처리는 `ABP_Spellblade_Body_C`였다. 지상 입력이 선택한 몽타주는 `AM_Greatsword_LMB1`, 시퀀스는 `Sword_Atk_2Times_A_Seq1`이었다.
3. `SharedPoseShadow02`에서 GPU 애니메이션 뱅크와 같은 기준 루트를 쓴 단일 클립과 기존 최종 포즈를 비교했다. 동시 공격 표본에서 708건을 대조했고 머리·손·발·골반 계열 기준점 중 최대 위치 차이는 937 mm, 전체 본은 3,535 mm였다. 컴포넌트 공간에서 계산한 수치이며 실제 화면 픽셀 차이나 특정 IK 노드만의 영향으로 해석할 수 없다. 원본 클립으로 몸체를 교체하는 코드는 제거했다.
4. `SharedGraphShadow03`은 같은 시각의 캐릭터들끼리 공격 복귀 노드 직전의 입력을 비교했다. 484건 중 차이 검출 0건, 최대 위치 차이 0 mm, 최대 회전차 올림 0.01°였다. 이 비교가 다른 캐릭터의 그래프 전체를 건너뛰어도 된다는 근거는 되지 않는다. 최종 코드는 범위를 단일 UAF 슬롯의 디코드와 합성으로 좁혔다.

위 세 실행은 설계를 결정한 중간 관측이다. 중간 CSV 열과 현행 검증 열은 다르다. 아래 최종 수치에 합산하지 않는다.

## 구현과 소유권

- [월드별 허용 목록](https://github.com/dpqksr5501/Project_J/blob/db318426f59143c580914e5e5cd37ede7f7f4499/Config/DefaultGame.ini)에서 리더 메시, 두 애니메이션 클래스, 몽타주와 시퀀스가 모두 일치해야 한다. 로드된 객체만 대조한다. [캐릭터 평가](https://github.com/dpqksr5501/Project_J/blob/db318426f59143c580914e5e5cd37ede7f7f4499/Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp)는 원격 표현 예산 승인을 받고 이전 프레임과 몽타주·LOD가 이어지며 실제 평가가 필요한 클라이언트 시뮬레이션 프록시에만 공유 기회를 준다. 원래 한 프레임 유지 또는 시계만 갱신하는 처리를 늘리지 않는다.
- [월드 캐시와 워커 처리](https://github.com/dpqksr5501/Project_J/blob/db318426f59143c580914e5e5cd37ede7f7f4499/Source/Project_JCharacter/Private/Animation/Project_JCrowdAttackPose.cpp)에서 경로를 월드 프레임당 한 번만 해석한다. 프레임마다 허용 목록 항목, 메시, 몽타주, 정확한 시각과 시간 변화량, 루트 추출 여부, LOD를 묶는다. compact 본 배열과 그래프 링크를 확인한다. 서로 다른 위상을 반올림하지 않는다. 최대 64슬롯, 슬롯당 최대 512개 본으로 제한하며 초과분은 원래 그래프로 처리한다. 이 제한은 곡선·속성까지 포함한 고정 바이트 상한은 아니다.
- [UAF 평가 지점](https://github.com/dpqksr5501/Project_J/blob/db318426f59143c580914e5e5cd37ede7f7f4499/Source/Project_JCharacter/Private/Animation/Project_JAnimNode_UAFSequenceSample.cpp)에서 비가산 단일 슬롯이 완전한 가중치를 갖고 원래 이동 자세의 가중치가 0이어야 한다. 기존 UAF 매핑과 디코드 검사를 통과해야 한다. 첫 작업이 소유한 본·곡선·속성 복사본을 게시한다. 다음 독립 평가가 동일해야 이후 작업에서 재사용한다. 쓰기 중이면 기다리지 않는다. 불일치가 확인되면 해당 항목의 이후 재사용을 금지한다. 이미 끝난 작업을 되돌리거나 모든 후속 캐릭터의 출력을 재계산하는 방식은 아니다.
- 시퀀서 믹서, 캐릭터별 복귀 상태, 손·발 보정과 후처리는 계속 실행한다. 몽타주 시간, 노티파이, Mover와 루트 모션, 서버 판정과 GAS는 기존 소유자에게 남긴다. 실제 루트 모션 갱신을 요구한 프레임과 전체 그래프에서 루트 모션을 뽑는 경우는 제외한다. 스위치 전환과 월드 종료 시 캐시를 무효화한다. 애니메이션 프록시는 약한 참조를 보유하고 실제 처리 중인 워커만 임시로 항목을 유지한다.
- [GPU 장비](https://github.com/dpqksr5501/Project_J/blob/db318426f59143c580914e5e5cd37ede7f7f4499/Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp)는 기존대로 최종 본과 각 부위의 영향 본을 대조한다. 비호환 의상, 별도 시뮬레이션과 후처리는 기존 표시를 유지한다. 새로 공유한 계산은 CPU 워커에서 수행한다. 전체 몸체 GPU 전환 수와 장비 클립 수는 분리한다.

## 최종 빌드 측정

한 PC의 NullRHI 전용 서버와 소켓 클라이언트 2개를 사용했다. D3D12 관찰자에서 로컬 1명과 원격 199명의 지상 공격이 모두 재생되고 200명이 모두 보인 프레임을 집계했다. 출력 1280×720, 효과 품질 1, 화면 추가 예산 0, 로컬 천 설정 `RenderedLocalClothMax 10`, 동일한 관찰·프로파일링 조건이다. 스크린샷 요청 프레임과 뒤 두 프레임을 제외했다. 200개 독립 접속이나 200명의 피해 정산 시험은 아니다.

시간 단위는 ms이며 p95를 따로 적지 않은 시간은 중앙값이다. 표본 수가 적어 프레임 p95는 아래 실행 각각의 최댓값이다. 작업 합은 여러 코어에서 겹쳐 실행된 시간을 더한 값으로, 프레임 시간과 직접 더하거나 빼지 않는다. 수신 경과는 원격 캐릭터별 관측 최댓값의 p95다. 왕복 지연이나 패킷 유실률을 의미하지 않는다.

| 지표 | `SharedSlotBase08` | `SharedSlotOnly09` | `SharedSlotHybrid07` |
|---|---:|---:|---:|
| 공유 / GPU 장비 모드 | 0 / 0 | 2 / 0 | 2 / 3 |
| 동시 공격 표본 / 33.33 ms 초과 | 18 / 15 | 17 / 16 | 15 / 15 |
| 프레임 중앙값 / p95 | 40.63 / 64.91 | 39.15 / 76.25 | 47.54 / 72.30 |
| 게임 / 렌더 스레드 / GPU | 38.90 / 9.14 / 6.21 | 37.53 / 7.84 / 6.06 | 41.22 / 9.05 / 6.38 |
| GT 애니메이션 / 프레임 끝 갱신 | 16.35 / 7.25 | 17.16 / 7.41 | 16.57 / 6.66 |
| GT NativeUpdate / 관찰기 | 5.16 / 1.72 | 5.15 / 1.74 | 5.13 / 1.81 |
| 병렬 평가 작업 합 / 최장 작업 | 84.45 / 1.83 | 84.68 / 3.25 | 78.59 / 1.76 |
| 서버 프레임 / 클라이언트 복귀 | 37.28 / 12.67 | 37.01 / 12.94 | 35.81 / 13.21 |
| 원격 수신 최대 경과 p95 / 250 ms 초과 인원 | 210.12 / 3 | 190.43 / 0 | 163.78 / 0 |
| 시각 키 / 같은 키로 추가 진입 | 꺼짐 | 141 / 725 | 183 / 594 |
| 독립 비교 / 불일치 / 실제 생략 | 꺼짐 | 96 / 0 / 619 | 129 / 0 / 454 |
| GPU 장비 클립 / 전체 몸체 진행 | 꺼짐 | 꺼짐 | 651 / 0 |
| 비교용 장비 포즈 추출 / 재사용 | 꺼짐 | 꺼짐 | 450 / 523 |
| frames.csv SHA-256 앞 12자리 | `fa383d7ef6b6` | `a2d7fd1cff77` | `c12a74d8356d` |

07~09는 소스·바이너리 명세가 서로 같았고 각 실행의 소스와 에셋 불변 검사도 통과했다. 세 실행 모두 복귀 구간 공유와 GPU 장비 인스턴스의 최대 수가 0이었다. 모드 2의 오차 열은 측정하지 않는다. 표의 불일치 0은 실행 중 재사용을 허용하기 위한 독립 비교에 한정된다. 재사용된 619건을 원래 그래프와 하나씩 재비교했다는 뜻은 아니다.

`SharedSlotShadow10`은 07~09와 같은 소스·바이너리로 교체 없이 최종 슬롯을 비교했다. 17개 동시 공격 프레임에서 같은 키로 추가 진입한 660건 중 독립 대조 651건, 불일치 0건, 실제 생략 0건이었다. 위치 차이는 기준점과 전체 본 모두 최대 0 mm, 최대 회전 차이는 올림 기준 0.01°였다. `frames.csv` SHA-256은 `6a14ca66503d`로 시작한다. 프로파일 비용이 포함되어 위 성능 표에서 제외했다.

### 캐시 조정 전 동일 빌드의 비교

| 지표 | `SharedSlotBase05` | `SharedSlot04` | `SharedSlotHybrid06` |
|---|---:|---:|---:|
| 공유 / GPU 장비 모드 | 0 / 0 | 2 / 0 | 2 / 3 |
| 동시 공격 표본 / 33.33 ms 초과 | 16 / 14 | 17 / 15 | 15 / 15 |
| 프레임 중앙값 / p95 | 42.46 / 77.66 | 39.43 / 77.54 | 44.34 / 73.08 |
| 게임 / 렌더 스레드 / GPU | 40.69 / 9.37 / 6.21 | 39.95 / 9.18 / 5.95 | 39.87 / 9.82 / 6.16 |
| GT 애니메이션 / 프레임 끝 갱신 | 16.59 / 7.14 | 17.43 / 7.32 | 17.10 / 7.42 |
| GT NativeUpdate / 관찰기 | 5.42 / 2.05 | 4.97 / 1.90 | 5.54 / 1.99 |
| 병렬 평가 작업 합 / 최장 작업 | 86.20 / 2.66 | 76.20 / 1.95 | 84.63 / 3.89 |
| 서버 프레임 / 클라이언트 복귀 | 38.38 / 12.88 | 36.90 / 12.97 | 35.41 / 13.20 |
| 원격 수신 최대 경과 p95 / 250 ms 초과 인원 | 213.96 / 0 | 214.13 / 2 | 226.63 / 3 |
| 시각 키 / 같은 키로 추가 진입 | 꺼짐 | 227 / 670 | 173 / 534 |
| 독립 비교 / 불일치 / 실제 생략 | 꺼짐 | 165 / 0 / 490 | 122 / 0 / 403 |
| GPU 장비 클립 / 전체 몸체 진행 | 꺼짐 | 꺼짐 | 605 / 0 |
| 비교용 장비 포즈 추출 / 재사용 | 꺼짐 | 꺼짐 | 495 / 404 |
| frames.csv SHA-256 앞 12자리 | `33ae9eb6cba6` | `1576753491af` | `aeb3eaccd13e` |


04~06은 서로 같은 소스와 바이너리였다. 조정 전에는 공유 단독 실행이 기본보다 프레임 중앙값이 낮았지만 GT 애니메이션 비용은 높았다. 두 구현의 실행을 합쳐 평균 개선율을 만들지 않았다.

### GPU 장비 대조

이전에는 현재 시각 외에 세 시각을 보관했다. 최종 코드는 각 메시의 실제 영향 본 수에 따라 이력 개수를 정한다. 512개 이하일 때 `min(31, floor(1536 / 영향 본 수))`이고 512개를 넘으면 추가 이력은 없다. 현재 표본과 배열 할당 여유를 제외한 이력의 유효 변환 수는 메시당 최대 1,536개다. 프레임을 넘겨 재사용하지 않으며 지금의 포즈와 다시 일치해야 GPU에 제출한다.

- 06과 07에서 비교용 추출은 495회에서 450회, 재사용은 404회에서 523회였다. 재사용 비율은 각각 404/899(44.9%), 523/973(53.8%)다. 입력 수와 재생 시각 분포가 다르고 UAF 경로 탐색 비용도 바뀌었다. 동일 입력 재생으로 분리해 측정한 순수 캐시 효과는 아니다.
- 07의 15프레임 중 12프레임에서 GPU 클립을 사용했다. 누적 파츠 651건, 그 부위를 가진 리더도 누적 651건이다. 200개 리더 모두 후처리 및 10개 모듈 부위를 사용했다. 장비 한 부위를 전환해도 몸체 평가와 부착물 갱신은 남는다. 전체 몸체가 진행한 사례는 0건이다. 복귀 구간에서는 GPU 장비와 슬롯 재사용 모두 0이었다.

### 해석과 제한

- 게임 스레드의 애니메이션 시간은 08의 16.35 ms에서 09의 17.16 ms로 늘었다. 병렬 평가 작업 시간 합도 84.45 ms와 84.68 ms다. 큰 수의 중복 디코드를 생략해도 이 작업이 프레임의 지연을 결정한다고 볼 수 없다. 공통 디코드 바깥의 개별 애니메이션 갱신, 완료 대기, 부착물·의상과 프레임 끝 갱신을 분리해야 한다. 실측상 GPU 시간이 약 6 ms였다는 사실만으로 CPU 작업을 옮겼을 때의 순이익은 계산할 수 없다.
- 다음 성능 판단에서는 같은 전투를 교차 순서로 길게 재생하고 GT의 `NativeUpdate`와 `EndOfFrameUpdates`, 병렬 완료 대기, 후처리와 천 작업을 시간축에서 대조한다. 원래 경로보다 33.33 ms 초과 비율과 긴 프레임이 함께 줄고 소켓·이벤트가 일치하기 전에는 자동 적용하지 않는다. 캐시 조정 전후의 성능 비교은 각 구성당 짧은 한 번씩이므로 p99, 프레임 안정성이나 원인별 개선율을 판정할 수 없다.
- 기본 실행에도 네트워크 보간 시간 경고와 Iris 활성 중 모듈 로딩 경고가 있었다. 07~09의 관찰 클라이언트에서 전자는 각각 17·17·15회, 후자는 각 2회였다. 두 메시지 모두 앞선 대조군에서도 관찰했다. 데이터 손상이나 이번 변경의 인과관계를 확인한 것은 아니다. 별도 PC 서버, 실제 독립 200접속, 장시간 실전, 다른 직업·클립, 사용자별 피해 및 노티파이 순서 전체, 화면 픽셀·모션 벡터, GPU 큐 추적과 Cook·배포는 검증하지 않았다.

## 재현과 판정

- 설치 엔진의 direct UnrealBuildTool로 `Project_JEditor Win64 Development` 빌드가 성공했다. 최종 `Saved/Logs/ProjectJGPUP1_Shared07.log`에서 D3D12 오프스크린 14개 통과를 확인했다. `ProjectJ.Crowd.SharedAttackPose`는 실제 첫 시퀀스를 이용해 레이아웃, 본·곡선 차이, 속성을 포함한 복사, 독립 검증, 다른 시각·LOD·루트 구간, 거부 상태 유지와 프레임 교체를 검사한다. 복귀 동작, 숨은 리더의 몽타주 시간, 관찰 수명, 장비, 효과와 풀 수명도 검사했다. [집계기 단위 테스트](../../../Scripts/Tests/test_mover_crowd_evidence.py) 15개 통과.
- [측정 스크립트](https://github.com/dpqksr5501/Project_J/blob/db318426f59143c580914e5e5cd37ede7f7f4499/Scripts/Validation/Measure-Network.ps1)의 `-RenderedCrowdAttackPose`는 `ProjectJ.AnimationBudget.CrowdAttackPose`에 대응한다. 0은 기본, 1은 전부 원래 계산을 하며 비교, 2는 독립 검증 후 재사용이다. `-RenderedGPUOutfit`은 별도 설정이다. 두 값을 따로 지정하고 실행마다 이름과 포트를 변경한다. 아래 명령은 유휴 상태에서 직접 실행할 때의 예다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName SharedSlotReplay01 -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -Port 17985 -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -ConnectionBytesPerSecond 500000 -IrisPacketsPerFullSend 16 -RenderedLocalClothMax 10 -RenderedEffectsQuality 1 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0 -RenderedCrowdAttackPose 2
```

- 로컬 결과는 `Saved/Validation/GroupD_20260910/<RunName>`에 있다. [집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py)의 `summarize(Path(...))` 결과에서 `phases.attack`과 `remote_receipts`를 본다. `pose_candidates`는 검사 진입, `pose_samples`는 만든 키, `pose_reuses`는 같은 키를 찾은 횟수다. 실제 비교는 `pose_compared`, 불일치는 `pose_diverged`, 실제 디코드 생략은 `pose_hits`다. 누적 횟수는 고유 캐릭터 수가 아니다. 모드 1과 2의 증거가 각각 없으면 유효한 비교로 채택하지 않는다.

## 자료와 결정 근거

- [Epic Animation Sharing](https://dev.epicgames.com/documentation/unreal-engine/animation-sharing-plugin-in-unreal-engine)의 상태별 평가 공유와 [모듈형 캐릭터](https://dev.epicgames.com/documentation/unreal-engine/working-with-modular-characters-in-unreal-engine)의 리더 포즈 제약을 함께 검토했다. 이 프로젝트에서는 외형과 후처리가 달라질 수 있어 동일한 공격 슬롯 안에서만 공유했다.
- [Lister, Laycock, Day의 포즈 캐싱 연구](https://research-portal.uea.ac.uk/en/publications/a-key-pose-caching-system-for-rendering-an-animated-crowd-in-real/)에서 군중 내부의 중복 활용을 참고했다. 공격 구간의 시각 양자화와 프레임 간 재사용은 도입하지 않았다.
- [TurboSequence 공개 구현](https://github.com/LukasFratzl/TurboSequence)은 GPU 군중 렌더링의 비교 대상으로 검토했다. 외부 플러그인이나 별도 스케줄러를 추가하지 않았다. [Epic 애니메이션 최적화](https://dev.epicgames.com/documentation/unreal-engine/animation-optimization-in-unreal-engine)와 설치 엔진의 `AnimInstanceProxy.cpp`, `SkeletalMeshComponent.cpp`에서 갱신과 평가, 후처리의 호출 순서를 확인했다.
