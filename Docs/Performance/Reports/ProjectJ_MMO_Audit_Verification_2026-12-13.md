# MMO 재설계 감사 대조 결과와 실행 계획

**2026-12-14 후속 검증** · [원격 애니메이션과 이동 수신](ProjectJ_MMO_CPU_2026-12-14.md)에 클라이언트 작업 생략, 전용 서버의 차분 기준 최소 간격 변경, 3·4패킷 비교와 원복 결과를 기록했다. 아래 시험 기록은 당시 설정을 기준으로 읽는다.

2026-12-13 · Windows · UE 5.9 Editor Development · `main` / `b481d17b` + 당시 로컬 변경 포함

[감사 원문](../Planning/ProjectJ_MMO_Redesign_Audit_2026-12-13.md) · [최초 30개 과제](../Planning/ProjectJ_MMO_Architecture_Plan_2026-12-12.md) · [검증 설계](../Planning/ProjectJ_MMO_Validation_2026-12-12.md) · [이전 슬롯·장비 실측](ProjectJ_Crowd_Attack_Pose_2026-12-13.md)

**최초 감사의 우선순위는 원격 공격 진입과 복귀 때 게임 스레드가 기다리는 작업을 찾는 것이었다.** 새 기준 실행에서 동시 공격 프레임 중앙값은 44.44ms였고, 비교 대상 16프레임 모두 30fps 예산을 초과했다. 이동 중 평균 12.91개였던 이동 애니메이션 평가 완료가 공격 중 136.38개로 늘었다. 원격 199명에게 서버 판정용 최신 본이 필요하다는 해석은 현재 관찰 결과와 맞지 않는다.

**현행 판정은 [공격 슬롯 공유 제거](#13-공격-슬롯-공유-제거)와 [최적화 통합 점검](ProjectJ_MMO_Audit_Verification_2026-12-13.md#12-최적화-통합-점검)을 우선한다.** 최초 감사와 [초기 구현](../Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md#L193), [장비 비교](#L175), [롤백](#L212), [서버·클라이언트 대조](#L323)는 각각 당시 코드와 측정 조건을 기록했다. 감사 원문의 지시와 제안은 구현 완료 목록이 아니다.

**추가 조사** · [기술 선택 근거와 재집계](../Planning/ProjectJ_MMO_Technology_Review_2026-12-13.md)를 반영해 4절 실행 순서를 조정했다. 캡처 요청 전에도 두 기본군은 각각 16행 중 13행, 15행 중 15행이 33.33ms를 초과했다. 종료 부근의 지연에는 캡처 영향이 섞일 수 있다. [서버 재검토](#6-서버와-연결별-비용-재검토)에서는 2연결·200캐릭터와 채널 적용 정원 127명의 차이, 송신량과 부하 단계가 달라진 시점을 확인했다. [단일 전장 설계](../Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md)에서 접속 슬롯 확대안, 서버 공격 구간 재집계, 전송 예산과 실제 교전 합격선을 보완했다.

## 1. 재현 조건과 판정

**신규 실행 `MMOAuditBase01`** · 같은 PC의 NullRHI 전용 서버 1개와 클라이언트 2개. 서버에 사람 소유 아바타 2개와 AI 소유 아바타 198개가 있다. 화면 관찰자는 자율 프록시 1개와 시뮬레이션 프록시 199개를 봤다. Ryzen 7 9800X3D, RX 9070 XT, Adrenalin 26.11.2, D3D12 오프스크린 1280×720, 무음, 효과 품질 1, 관찰 클라이언트 FPS 제한·수직동기 꺼짐. [실행기](../../../Scripts/Validation/Measure-Network.ps1#L343)의 전원 표시 옵션으로 연결별 일반 군중 상한을 0으로 지정했다. 기본 AOI 정책과 독립 200접속의 성능은 별도 검증 대상이다.

| 클라이언트 구간 | 채택 표본 | 프레임 중앙값 / p95 (ms) | GT / GPU 중앙값 (ms) | 이동 평가 완료 / 궤적 호출 평균 | 33.33ms 초과 |
|---|---:|---:|---:|---:|---:|
| 대기 | 414 | 15.69 / 18.41 | 9.94 / 4.91 | 12.94 / 12.94 | 0 |
| 이동·방향 전환 | 312 | 21.96 / 23.60 | 14.79 / 5.06 | 12.91 / 12.91 | 0 |
| 점프·착지 | 313 | 21.85 / 24.35 | 14.78 / 5.06 | 14.30 / 14.30 | 5 |
| 전원 동시 공격 | 16 | **44.44 / 72.07** | **43.03 / 11.92** | **136.38 / 164.81** | **16** |
| 복귀 안정 구간 | 442 | 15.55 / 17.86 | 9.89 / 4.91 | 12.88 / 12.88 | 0 |

- [집계 기준](../../../Scripts/Validation/Summarize-MoverCrowd.py#L397)은 캡처 요청과 직후 두 프레임을 제외한다. 공격은 진입을 포함해 200개 몽타주와 200명 표시 조건이 겹치는 구간만 골랐다. 다른 구간은 첫 1초도 제외한다. 표시는 [몸체 또는 연결 부위의 최근 0.2초 렌더 기록](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L920)으로 판정한다. 화면 캡처에서 밀집 대형도 확인했다. 매 픽셀의 가시성이나 개별 공격 결과까지 보증하지 않는다.
- 동시 공격 표본의 첫 시각부터 마지막까지 0.943초다. p95·p99·최댓값은 모두 72.07ms다. 제외 프레임에서 연속 기록을 끊으면 최장 15프레임 초과다. 캡처 포함 시 19/19 초과, 중앙값 42.77ms, 최대 146.04ms였다. 최대치는 캡처 두 프레임 뒤다. 캡처가 원인인지는 미확정이다.
- 공격 단계 전체 428프레임의 중앙값은 16.64ms다. 이미 공격을 끝낸 시간이 섞인다. 전원 동시 구간 직후 3프레임은 몽타주 수 198→0→0, 프레임 시간 68.42→66.75→77.08ms였다. 복귀 안정 구간만 보면 이 지연을 놓친다.
- [클라이언트 CSV를 연속 구간으로 대조](../../../Scripts/Validation/Summarize-MoverCrowd.py#L272)한 중앙값은 GT 애니메이션 17.15ms, 프레임 끝 갱신 8.70ms, NativeUpdate 5.43ms, 관찰기 1.78ms, 렌더 스레드 9.18ms, RHI 4.28ms였다. 병렬 평가 작업 합 91.46ms, 최장 작업 4.81ms, 전체 워커 천 작업 합 19.99ms였다. 중첩된 시간은 합산하지 않는다. CSV만으로 GT 최초 대기 호출자는 확인할 수 없다.
- 서버 공격 관찰 구간 28표본은 프레임 중앙값 37.76ms, p95 86.83ms였다. 원격 199명의 [마지막 로컬 디코드 이후 경과](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.Receipts.cpp#L50)는 각자 공격 중 최댓값의 p95가 226.34ms였다. 4,274회 관찰에서 250ms 초과 인원은 0명이다. 최초 몽타주 관측 시각은 218.28ms에 걸쳐 분산됐다. 어느 값도 서버 명중 응답 시간이나 패킷 손실률을 뜻하지 않는다.

### 기존 수치의 재검증

[기존 비교](ProjectJ_Crowd_Attack_Pose_2026-12-13.md) 4건도 원자료로 다시 집계했다. 다섯 실행의 manifest에 기록된 소스·설정 등 1,599항목과 바이너리 51항목, 별도 검사 에셋 5개 지문이 일치했다. 기본군 두 건의 manifest 차이는 실행명·임시 경로·포트뿐이다. 전체 콘텐츠 지문과 열 상태까지 동일하다는 뜻은 아니다.

| 실행 | 슬롯 / 장비 | 표본 | 중앙값 / p95 (ms) | 예산 초과 | GT 애니메이션 / 프레임 끝 (ms) | 원격 250ms 초과 인원 | frames.csv SHA-256 앞 12자리 |
|---|---:|---:|---:|---:|---:|---:|---|
| SharedSlotBase08 | 0 / 0 | 18 | 40.63 / 64.91 | 15 | 16.35 / 7.25 | 3 | `fa383d7ef6b6` |
| MMOAuditBase01 | 0 / 0 | 16 | 44.44 / 72.07 | 16 | 17.15 / 8.70 | 0 | `53a17f124c33` |
| SharedSlotShadow10 | 1 / 0 | 17 | 40.45 / 73.83 | 17 | 17.00 / 6.44 | 0 | `6a14ca66503d` |
| SharedSlotOnly09 | 2 / 0 | 17 | 39.15 / 76.25 | 16 | 17.16 / 7.41 | 0 | `a2d7fd1cff77` |
| SharedSlotHybrid07 | 2 / 3 | 15 | 47.54 / 72.30 | 15 | 16.57 / 6.66 | 0 | `c12a74d8356d` |

기본군 간 중앙값 차이 3.81ms가 이전 슬롯 공유 비교의 차이 1.47ms보다 크다. 기본군 GPU 중앙값도 6.21→11.92ms로 달랐다. 실행 간 변동의 원인과 분포를 정하기엔 표본이 적다. 당시 두 실험은 모두 기본값 0을 유지했다. 이후 공격 슬롯 공유는 제거했다.

## 2. 한 공격에서 누가 최신 본을 읽는가

1. **입력과 권위** · [시험 입력](../../../Source/Project_J/Testing/Project_JNetworkLoadFixture.Rendered.inl#L275)이 지상 LMB를 누르고 놓는다. [근접 능력](../../../Source/Project_JCharacter/Private/Combat/Project_JGameplayAbility_Melee.cpp#L606)이 노드별 대상 집합을 초기화하고 예측 키와 공격 정의를 등록한다. 다섯 실행 각각 서버의 서로 다른 200개 아바타가 `State.Attacking` 1→0을 한 번씩 남겼다. 이 기록으로 타격·피해·사망·보상 각 200건을 입증할 수 없다.
2. **전용 서버** · [플레이어의 기본 정책](../../../Source/Project_JCharacter/Private/Project_JPlayerCharacter.cpp#L307)은 보이지 않을 때 몽타주를 진행한다. [전투 검증기](../../../Source/Project_JCharacter/Private/Components/Project_JCombatHitValidationComponent.cpp#L360)는 유효한 사전 계산 궤적과 대응 메시를 확인하고 해당 공격의 소켓 접촉 노티파이가 없을 때만 시간 전용 요청을 허용한다. [샘플 수집](../../../Source/Project_JCharacter/Private/Components/Project_JCombatHitValidationComponent.cpp#L1411)은 이 경우 TickPose 뒤에 시각·물리 루트 기준을 기록한다. 나머지는 본 확정 뒤 실제 소켓 위치와 본 버전을 읽는다. 이번 200명 서버의 분기별 인원은 미계측이다.
3. **소유 클라이언트** · [근접 노티파이](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNotifyState_MeleeHit.cpp#L21)는 권위 또는 자율 프록시에서만 접촉을 만든다. 사전 계산과 실시간 소켓의 경로가 다르다. 비전용 환경에서의 보호와 예측·과거 위치 검증은 유지해야 한다. 능력 종료 시 보호와 샘플 등록을 해제하고 메시 자체의 몽타주 요청은 블렌드 종료까지 독립적으로 남는다.
4. **원격 프록시** · [몽타주 시작](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L212)이 일반 애니메이션 예산에서 이탈시킨다. [메시 자체 요청](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L481)은 보이는 부위를 구동하는 숨은 리더에 표시용 포즈를 요구한다. [월드 예산](../../../Source/Project_JCharacter/Private/System/Project_JCharacterAnimationBudgetSubsystem.cpp#L301)은 뷰·표적·파티·근접 12m 등을 보호하고, 적격 수가 문턱을 넘으면 다음 프레임에 허용한다. [실제 갱신](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L248)은 현재 프레임의 긴급 요청·루트 모션·동기화·노티파이·LOD·직전 평가를 다시 검사한다.

### 해석이 달라지는 관측값

| 관측 | 현행 코드와 대조한 결과 | 계획에 미치는 영향 |
|---|---|---|
| 200명 전원이 GameplayPose를 요청한다는 과거 해석 | [관찰기](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L699)의 `source_gameplay_pose_demands`는 [IsCombatCritical](../../../Source/Project_JCharacter/Public/Animation/Project_JBudgetedSkeletalMeshComponent.h#L33)이다. 표시·시간 요청도 포함한다. 다섯 실행의 83개 비교 프레임 **모두** 이 열 200, `gameplay_pose_requests` 1, `remote_visual_pose_requests` 199, `timing_only_requests` 0이었다. | [실행기의 200 검사](../../../Scripts/Validation/Measure-Network.ps1#L1140)는 보호 상태 확인에만 사용한다. 역할별 요청과 실제 읽기를 별도로 검증한다. |
| 한 프레임 유지와 시계만 진행 | 새 실행 16프레임 × 200명에서 [평가 완료](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.Logic.cpp#L111) 2,182회, 포즈 유지 1,018회였다. 유지 중 시계만 진행 563회, 나머지 455회는 [그래프 갱신을 유지](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L342)했다. [궤적 호출](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp#L606)은 2,637회였다. | 83개 각 프레임에서 평가 완료 + 유지 = 200, 궤적 호출 + 시계만 진행 = 200이었다. 첫 동시 3프레임은 유지가 합계 149회여도 시계 전용 0, 궤적 600회였다. 궤적 GT 비용은 새 실행 평균 1.33ms다. 455회 전부를 제거 가능량으로 잡지 않는다. |
| 보간 요청과 실제 평가 차이 | [효과 품질 1](../../../Config/DefaultScalability.ini#L155)은 인구 32·유지 모드 2다. 이번 83프레임에서 보간 요청은 0이다. 설치 엔진 `SkeletalMeshComponent.cpp` 2904~2922행은 본·곡선 캐시 불일치 시 평가할 수 있다. | [과거 54.9 대 9.8](ProjectJ_Combat_Dispatch_and_Region_Pressure_2026-12-13.md)의 원인별 비율은 미확정이다. 모드 0에서 캐시 무효화와 강제 평가를 따로 재현해야 한다. |
| GPU 장비 모드 3의 비교 조건 | [모드 3](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L924)은 [품질 허용](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L221)과 [리더 틱 그룹 선택](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L510)에도 관여한다. Hybrid07의 이른 틱 그룹 표시 요청은 누적 2,117회, 다른 네 실행은 0이었다. | 장비 표시 비용만 비교하려면 같은 틱 그룹·품질 정책을 쓰는 CPU 대조군이 필요하다. 이 값은 설정된 그룹 기준이며 실제 워커 시작 시각은 추적이 필요하다. |
| GPU 몸체와 슬롯 공유 | 리더 200개 모두 318본·`ABP_Player_Master_C`·`ABP_Spellblade_Body_C` 후처리를 쓴다. [몸체 진행 조건](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L646)은 후처리 인스턴스가 있으면 거부한다. Hybrid07 장비 클립 누적 651회, 몸체 진행 0회였다. Shadow10의 별도 슬롯 비교 651회는 불일치 0, Only09는 디코드 생략 619회였다. | [슬롯 비교](https://github.com/dpqksr5501/Project_J/blob/db318426f59143c580914e5e5cd37ede7f7f4499/Source/Project_JCharacter/Private/Animation/Project_JCrowdAttackPose.cpp#L291)의 일치 범위는 후처리 전이다. 기존 원본 클립의 기준점 최대 오차 937mm는 이전 실험 기록이다. 몸체 교체 근거로 쓰지 않는다. |
| 천과 바운드 | [관찰기](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L898)에서 천 인스턴스 200, 컴포넌트 틱 활성·시뮬레이션 허용·비정지 조건을 모두 만족한 부위 1, 원격 대체 의상 199였다. 모듈 2,000개가 리더·부착 부모·고정 바운드 플래그를 쓰지 않았다. | 인스턴스 개수와 실제 Chaos 작업 횟수를 구분한다. [표시 조정기](../../../Source/Project_JCharacter/Private/Components/Project_JAnimationUpdateCoordinatorComponent.cpp#L182)는 리더 추종 메시와 독립 천을 제외한다. 해당 조정기 한 곳을 바꿔도 모든 부위에 적용되지 않는다. |

## 3. 30개 과제별 판정

원문 번호와 P1 23개·P2 7개를 유지했다. ‘확인’은 표에 적은 동작에만 해당한다. ‘부분’은 일부 경로가 동작해도 전체 통과 조건에는 증거가 부족하다는 뜻이다. ‘미채택’은 비교 결과가 기본 활성화를 뒷받침하지 못한 경우다.

| ID | 현행 구현과 근거 | 다음 판정에 필요한 증거 |
|---|---|---|
| A1 · P1 | **중복 조회 수정**. [공통 조준 계산](../../../Source/Project_JCharacter/Private/Animation/Project_JCharacterAnimInstance.cpp#L273)과 [플레이어 갱신](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp#L547)이 같은 입력을 쓰고, 공중 전환도 같은 생애 상태에서 구한다. | [2차 클라이언트 구현과 GPU 장비 비교](ProjectJ_MMO_Audit_Verification_2026-12-13.md#L175) 참조. 설정 변경·재빙의·재실행 직후 출력 동등성과 독립 절감 시간은 추가 측정한다. |
| A2 · P1 | **목표 미달**. GT 애니메이션 17.15ms. [프록시](../../../Source/Project_JCharacter/Private/Animation/Project_JCharacterAnimInstanceProxy.cpp#L80)는 게시·소비 버전을 분리한다. 슬롯 디코드 생략 후에도 개별 갱신·후처리가 남는다. | 실제 첫 대기자와 선행 작업을 연결한다. Update·Evaluate·Post·본 확정별 실행과 대기를 분리한다. |
| A3 · P1 | **역할 분리 확인**. 몽타주 자체와 전투 검증기 요청은 독립적이다. [요청 해제](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L615)와 전용 서버·숨은 리더 시험이 있다. | 대상별 요청자·소켓 읽기·공격 창·종료 순서를 연결한다. 중단·배속·구간 이동에서도 필수 노티파이 차이 0건이 기준이다. |
| A4 · P1 | **부분**. [궤적 준비](../../../Source/Project_JCharacter/Private/Animation/Project_JPreparedAnimTrajectory.cpp#L87)는 GT 블루프린트 갱신, 워프 몽타주 등에서 동기 경로를 보존한다. 유지 프레임에도 갱신이 남는다. | GT·워커·실제 그래프 소비를 나눈다. 이동 이력, 회전, 복귀 첫 포즈와 입력 반응을 대조한다. |
| A5 · P1 | **부분**. [천 조정기](../../../Source/Project_JCharacter/Private/Components/Project_JAnimationUpdateCoordinatorComponent.Cloth.cpp#L286)는 완료 시점·일시정지·복귀 조건을 검사한다. 과거 로컬 대기 9~10ms는 이번 측정값이 아니다. | 로컬과 원격의 실제 작업·대기·완료를 분리하고 망토 관통, 손발 접점과 가림 오류를 확인한다. |
| A6 · P1 | **설정 확인**. [프로토콜 22](../../../Source/Project_J/Project_J.h#L18)와 [차분 모드 2](../../../Config/DefaultEngine.ini#L353)가 맞다. [직렬화기](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Private/NetworkPredictionNetSerializers.cpp#L556)의 선언 기본값은 0이다. | 양끝의 유효 설정과 실제 인코딩 횟수, 유실·순서 역전·오너 교체 후 비트 복원 및 위치 오차를 검증한다. |
| C1 · P1 | **부분**. [능력 커밋](../../../Source/Project_JCharacter/Private/Combat/Project_JGameplayAbility_Melee.cpp#L535)과 서버 공격 태그의 시작·종료를 확인했다. | 예측 키와 노드 방문 순번으로 비용·쿨다운·효과·거절·사망·재시도 결과를 주체별로 대조한다. |
| C2 · P1 | **이미 구현**. [광역 후보](../../../Source/Project_JCharacter/Private/Combat/Project_JGroundStrike.cpp#L219)는 중복 제거 후 거리 제곱과 객체 ID를 저장한다. [최종 선택](../../../Source/Project_JCharacter/Private/Components/Project_JCombatHitValidationComponent.cpp#L1720)은 16개 초과이면서 대상 상한이 후보의 1/3 이하면 힙을 쓴다. | 같은 월드에서 동률·가림·이동 경계의 전수 결과와 순서를 비교한다. 프로세스 간 비교에는 로컬 객체 ID 대신 공통 식별자가 필요하다. |
| C3 · P1 | **부분**. [사전 계산 경로](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNotifyState_MeleeHit.cpp#L335)는 가림 통과 후 묶음 안의 첫 접촉을 고른다. [능력](../../../Source/Project_JCharacter/Private/Combat/Project_JGameplayAbility_Melee.cpp#L885)은 한 번의 휘두르기 전체를 구분한다. | 두 집합의 수명이 다르다. 구독자·다단·중간 취소·동시 사망·보정 결과가 일치하기 전에는 이벤트를 합치지 않는다. |
| C4 · P2 | **부분**. [투사체](../../../Source/Project_JCharacter/Private/Combat/Project_JProjectileManagerSubsystem.cpp#L212)는 값 적분과 충돌 처리를 분리한다. 비동기 스윕은 선택 사항이다. | 다량 생성·고속 충돌·취소·월드 종료 시 적중·소멸 순서와 잔상 수명을 대조한다. |
| V1 · P1 | **부분**. [경고와 장식 효과](../../../Source/Project_JCharacter/Private/Components/Project_JCombatPresentationComponent.cpp#L646)의 경로가 다르다. 효과 품질 1에서는 타인 선택 효과가 꺼진다. | 보스·로컬·관전·파티·직접 위협별 첫 표시를 비교한다. 품질별 필수 경고 누락 0건을 확인한다. |
| V2 · P1 | **선택 경로**. [공간별 메시 배치](../../../Source/Project_JCharacter/Private/System/Project_JPresentationBudgetSubsystem.cpp#L115)와 [Niagara 채널](../../../Source/Project_J/Audio/Project_JGameplayCue_BudgetedImpact.cpp#L29)이 있다. 후자는 Position·Normal·Scale·Opacity, GPU 이미터와 Writer를 검사한다. | 배치와 채널을 따로 켠다. 리스너 수신·입자·첫 화면·중복 0건을 검증한다. 채널 에셋의 실제 연결은 이번에 확인하지 않았다. |
| V3 · P1 | **부분**. [지속 오라](../../../Source/Project_JCharacter/Private/Combat/Project_JGameplayCue_PersistentAura.cpp#L251)는 제거·사망·종료에서 정리한다. | 늦은 에셋 도착, 취소·재소환·속도 변경에서 만료 효과와 중복 음향, 남은 참조를 검사한다. |
| V4 · P1 | **출력 미검증**. [오디오 승인](../../../Source/Project_J/Audio/Project_JAudioBudgetSubsystem.cpp#L100)은 경고 그룹에도 상한을 적용한다. [기존 시험](../../../Source/Project_J/Private/Tests/Project_JAudioGroupPressureTests.cpp#L26)은 활성 플래그를 사용한다. | 경고 그룹 8개 점유 시 추가 경고의 처리와 실제 믹서 출력·가상화·청취 지연을 검사한다. |
| G1 · P1 | **미채택**. 리더는 전원 직접 몸체 후처리, 모듈은 1인당 10개다. [공유 물리 바운드](../../../Source/Project_JCharacter/Private/Components/Project_JModularMeshComponent.cpp#L153)는 기본 비활성이다. | 동일 변환 재기록·무효화·실제 재계산·렌더 제출을 부위별로 나눈다. 교체·텔레포트·재가시화 오류와 VRAM을 함께 본다. |
| G2 · P2 | **미채택**. [주민용 Mass](../../../Source/Project_JCharacter/Private/Mass/Project_JAmbientCrowdSubsystem.cpp#L71)와 [플레이어 장비](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L831)는 서로 다른 표현 경로다. | 호환 외형 한 조합에서 손·발·장비·속도 버퍼와 CPU 작업 감소를 증명한 뒤 확대한다. |
| G3 · P2 | **부분**. [NPC 판단](../../../Source/Project_JCharacter/Public/System/Project_JNPCDecisionSubsystem.h#L69)은 미결 64, 결과 최대 32, 1ms 예산, 결과 나이 0.5초다. [경로 요청](../../../Source/Project_JCharacter/Private/System/Project_JNPCPathSubsystem.cpp#L104)에는 별도 기한이 있다. | 1ms는 다음 작업 개시 판단이다. 전체 실행 시간과 큐 최고 나이, 재빙의·취소 후 적용 횟수를 측정한다. |
| W1 · P1 | **부분**. [시각 에셋](../../../Source/Project_JCore/Private/System/Project_JVisualAssetSubsystem.cpp#L134)은 경로별 소비자·임대와 핸들 취소를 관리한다. | 전투·지역 왕복 후 임대·대기열·메모리 회복과 GC 전체 정지 분포를 본다. |
| W2 · P1 | **부분**. [비행 선로딩](../../../Source/Project_J/World/Project_JWorldStreamingComponent.cpp#L350)과 [도착 준비](../../../Source/Project_J/World/Project_JWorldStreamingComponent.cpp#L686)가 나뉜다. 기존 WaveMain11의 비행·메모리 원본 해시와 5주기 2,863.79m, 미완료 5/626을 확인했다. | 5건 모두 다음 관찰에서 완료됐다. 도시·급강하·순간이동 직후 전투에서 셀·충돌·표시 준비를 따로 검증한다. |
| W3 · P2 | **설정 확인**. [PSO 사전 캐시](../../../Config/DefaultEngine.ini#L365)는 켜져 있다. [상세 시험](../../../Scripts/Validation/Measure-RenderedCrowd.ps1#L14)은 지원되는 Development Game이 필요하다. | 콜드·웜 첫 이동·스킬·장비별 miss·late와 끊긴 프레임을 연결한다. |
| W4 · P2 | **부분**. [상태 모델](../../../Source/Project_J/UI/Project_JStatusEffects.cpp#L43)은 이전 ASC 바인딩을 해제하고 [HUD](../../../Source/Project_J/UI/Project_JPlayerHUDWidget.cpp#L1769)는 행별 갱신과 숨은 아이콘 해제를 처리한다. | 재빙의와 밀집 상태 변경에서 무효화 범위·잔여 참조·가독성을 확인한다. |
| W5 · P2 | **혼합 부하 미검증**. 이번 화면은 단일 직업·외형 계열이다. [단독 실행기](../../../Scripts/Validation/Measure-RenderedCrowd.ps1#L23)는 현재 공격 시험과 혼합 효과 자원 시험의 조합을 제한한다. | 직업·의상·오라·드롭·시체·던전 왕복을 하나씩 추가해 최초 사용 비용과 퇴장 후 회복을 본다. |
| S1 · P1 | **부분**. [영역 이전](../../../Source/Project_J/Game/Project_JGameModeRegions.cpp#L265)에 티켓과 ClientTravel이 남아 있다. [이전 두 워커 시험](ProjectJ_Crowd_Balance_2026-12-13.md#검증-환경과-결과)에서 같은 연결을 유지한 44m와 이후 다른 워커에 재접속한 구간은 별개다. | 연결·세션·빙의·예측 이력 및 입력 공백을 각각 기록해야 프로세스 간 심리스 여부를 판정할 수 있다. |
| S2 · P1 | **구현 필요**. [경계 허용과 합류](../../../Source/Project_J/Network/Project_JRegionBoundarySubsystem.cpp#L129), [생성 지점 이전 제한](../../../Source/Project_J/Game/Project_JGameModeRegions.cpp#L118)이 있다. | 서로 다른 권위의 동시 타격·추격 중 AI 인계는 미입증이다. 결정 주체 하나, 순서·세대·중복 거부와 어그로 연속성을 먼저 설계한다. |
| S3 · P1 | **범위 제한**. [SQL 036](../../../Infra/migrations/036_region_balance.sql#L8)은 지정한 두 채널·한 축·기한 30~900초·1~8회 시도를 지원한다. [오프라인 제안](../../../Scripts/Validation/Replay-RegionBoundary.py#L84)의 live 조건은 이동 인원 0이다. | 다중 영역·점유자 이전·이동 전선의 순이익, 목적지 여유와 진동을 검증한다. 아래 모의 결과 참조. |
| S4 · P1 | **부분**. [군중 필터](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp#L34)의 일반 상한 기본값은 60이다. [PlayerState 필터](../../../Source/Project_J/Network/Project_JPlayerStateAudienceFilter.cpp#L366)는 기존 원본 퇴역 시 더 넓은 허용 경로를 보존한다. | 일반 상한에서 연결별 Pawn·상태·장비 집합, 소유자 전용 필드 격리, 관전·교전·재진입 후 신선도를 검증한다. |
| S5 · P1 | **부분**. [체크포인트와 이전](../../../Source/Project_J/Game/Project_JGameModeRegions.cpp#L150), [영속 전송함](../../../Source/Project_J/Backend/Project_JOnlineWorldSubsystem.cpp#L212), [드레인](../../../Source/Project_J/Backend/Project_JServerDrainSubsystem.cpp#L132)이 준비 상태와 쓰기 수명을 관리한다. | 승인 전후 단절·임대 교체·재시작에서 미확정 요청을 원래 키로 조회한다. 중복·유실·이중 점유 0건을 확인한다. |
| S6 · P2 | **선택형 연동 확인**. [온라인 권위](../../../Source/Project_J/Social/Project_JSocialSubsystem.cpp#L13)가 로컬 쓰기를 제한한다. [파티 요청](../../../Source/Project_J/Network/Project_JMMOClientBridgeComponent.Party.cpp#L117)과 [던전 예약](../../../Source/Project_J/Network/Project_JMMOClientBridgeComponent.cpp#L309)이 세션과 명부 버전을 검사한다. | BP 호출 가능성과 실제 UI 동작은 구분한다. 초대→수락→이양→입장→복귀·재접속, 다른 출발 워커와 오래된 권한 거부를 확인한다. |
| S7 · P1 | **기능 일부 확인**. [보상·사냥](../../../Infra/migrations/018_reward_epoch_fence.sql#L248)은 기존 영수증을 먼저 조회한 뒤 신규 사건 시각을 검사한다. [거래](../../../Infra/migrations/020_online_commerce.sql#L62)와 우편 재처리 회귀를 통과했다. | 네이티브 PostgreSQL의 동시 잠금·교착·풀·원장·최종 스냅샷과 p95/p99를 별도로 측정한다. |
| S8 · P1 | **검증기 확인**. [서버 지표](../../../Source/Project_J/Backend/Project_JServerMetricsSubsystem.cpp#L164)와 [분리 호스트 검사](../../../Scripts/Validation/Test-SplitHostCohort.ps1)가 있다. 합성 사례 23건에서 정상·변조 자료를 기대대로 구분했다. | 독립 호스트·소켓 증빙, 장시간 전투·접속 폭주·부분 장애·복구 및 롤백 실험이 남는다. |

### 범위가 달라진 항목과 회귀 9개

- [플러그인 선언](../../../Project_J.uproject#L127)과 [캐릭터 모듈](../../../Source/Project_JCharacter/Project_JCharacter.Build.cs#L57)이 일치한다. MassCharactersRuntime·MassRepresentation·UAF·UAFAnimGraph는 Editor/Game/Client, MassCharacterTrajectory·UAFMass는 에디터 조건이다. Mover·NetworkPrediction과 서버용 Mass 의존성은 별도다. 에디터 기반 전용 서버 실행으로 별도 Server 타깃의 패키징을 검증할 수 없다.
- 부록의 지상 공격·원격 의상 시험이 모두 에디터 한정이라는 설명은 현재 [실행기](../../../Scripts/Validation/Measure-RenderedCrowd.ps1#L14)와 다르다. 일반 GroundCombat·RemoteVariants는 Development 실행 경로가 있고 별도 CloakTrial·PoseSearch 준비 시험은 제약이 남는다. 지상 동시 공격은 전원 입력과 50·100·200명 명시 레이아웃을 요구한다. 1명·150명·분산 입력까지 같은 시험으로 비교하려면 계측 범위를 먼저 맞춰야 한다.
- [영역 재생기](../../../Scripts/Validation/Replay-RegionBoundary.py#L78)에 합성 부하를 넣었다. 8셀, 최초 경계 4, 스폰 0·7, 60회 관찰, 1인당 작업 40µs·이전 10µs, 경계비 500µs, 예산 33,333µs로 가정했다. 셀 3에 1,000명 집중 또는 셀 2·3에 500명씩 분포할 때 이전 상한 16명에서는 모두 경계를 유지했고 p95는 40.5ms였다. 두 번째 경우에 한해 모의 상한을 500명으로 올리면 3번째 관찰에서 경계 3을 선택해 p95 20.5ms, 최악 40.5ms였다. **합성 비용에 따른 선택 결과**다. 실제 틱 시간이나 [점유자 이전 한도](../../../Source/Project_J/Game/Project_JGameModeRegions.cpp#L150) 변경을 정당화하지 않는다.

| 원문 회귀 | 이번 확인 | 남은 실패 조건 |
|---|---|---|
| 1 이전 세션 보상 · 4 사냥·퀘스트 | [SQL 018](../../../Infra/migrations/018_reward_epoch_fence.sql#L39)의 종료 이전 시각 검사와 사냥·퀘스트 재처리, 재시작 시험 통과 | 초 단위 구형 시각은 해당 초의 끝까지 종료 전이어야 한다. 워커와 DB 시계 차이, 동시 쓰기·대규모 경합 추가 검증 |
| 2 채널 정원 | [SQL 019](../../../Infra/migrations/019_channel_occupancy.sql#L55)의 예약→점유 잠금 순서, 지연 스냅샷·드레인·교체 시험 통과 | 네이티브 DB에서 마지막 한 자리 동시 요청과 늦은 하트비트 조합 |
| 3 Iris 군중·상태 · 7 부하 제어 | 군중·부하 전환 시험 통과. [부하 제어기](../../../Source/Project_JCore/Private/Optimization/Project_JServerLoadGovernorSubsystem.cpp#L287)는 명시적 상한 0을 유지한다. | 일반 상한 복구·대상 교체·정보 격리, 실제 소비자별 제한·회복 시간 |
| 5 NPC 결과 | 명부 무효화와 재검사 시험 통과 | 장시간 기아, 추격 중 재빙의·소유자 변경과 결과 폐기 |
| 6 채팅 인덱스 | [32명부터 공간 조회](../../../Source/Project_J/Social/Project_JChatRoutingSubsystem.cpp#L21), [전달 전 35m 재검사](../../../Source/Project_J/Network/Project_JMMOClientBridgeComponent.cpp#L1091) 확인. SQL 차단·릴레이 시험 통과 | 실제 31·32·33명 이동과 차단·탈퇴가 같은 프레임일 때 수신 집합 비교 |
| 8 VFX·음향·보스 | 채널 형식·그룹 포화·풀 수명 시험 통과 | 보스 교체·배속·접촉 전 취소, 첫 픽셀과 실제 소리 |
| 9 온라인 지원 | 파티 투영·영수증 재실행 시험 통과. [실패 응답](../../../Source/Project_J/Network/Project_JMMOClientBridgeComponent.Party.cpp#L189)은 명부·타이머 상태를 처리한다. | 미지원·일시 불능·권한 변경 후 UI 안내와 요청 재개를 실제 화면에서 검증 |

## 4. 단계별 실행 계획

**다음 작업은 [서버 공격 틱과 클라이언트 수신의 공동 추적](../Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md#L282)이다.** 아래 표는 과제 분류다. ④의 수신 검증을 ①부터 시작하고, ③ GPU 구현은 CPU 비용을 없앨 수 있는 경우에 진행한다. [외부 기술 조사와 구간별 재집계](../Planning/ProjectJ_MMO_Technology_Review_2026-12-13.md)를 반영한 후속 제안이다. 30개 과제의 우선도와 기존 시험 근거를 유지한다. 게임과 운영의 머신러닝 도입, 전 플레이어 Mass 전환, 기존 광역 선택 재구현과 슬롯·장비 조합의 일괄 재시험은 이번 일정에서 제외한다. [127명 한도 대조와 슬롯 시험 설계](../Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md#L13), ⑤의 복구 시험은 클라이언트 최적화와 독립적으로 시작할 수 있다.

| 순서와 대상 | 작업과 비교 방식 | 다음 단계로 넘어가는 조건 |
|---|---|---|
| **① 원인 분리** · A1~A4, A6, C1~C3, S4 | [공격 초반 표식과 선행 작업](#9-공격-시작-지연과-재생-중-수신을-분리한-재검토)을 서버와 클라이언트에서 대조한다. 공격 슬롯 공유 없이 장비 모드 0에서 공격 진입 전 서버 부하 단계·직전 이력을 맞춰 기준군을 반복한다. [캡처 전 첫 동시 3행·중간·종료 직후](../Planning/ProjectJ_MMO_Technology_Review_2026-12-13.md#L29)를 나눠 본다. 별도 [RenderedClientTrace](../../../Scripts/Validation/Measure-Network.ps1#L322)에서 GT 직렬 실행·첫 대기자·마지막 선행 작업을 확인한다. 화면 요청만 끈 대조군을 마련하고 실제 월드·메시 델타와 거부 사유를 연결한다. | 요청→갱신→평가→완료→소비를 역할별로 설명한다. 단일 CanonicalMelee의 공격 정의·예측 키·노드 방문·공격 창·대상·시각은 따로 확인한다. 캡처와 종료의 영향이 분리되지 않으면 복귀 비용의 원인 판정을 보류한다. |
| **② 병목별 비교** · A1~A4, C1~C3 | 이미 공유하는 Mover 입력은 유지한다. 같은 수신 건수에서 그래프 갱신이 크면 [유지 모드 1·2](../Planning/ProjectJ_MMO_Technology_Review_2026-12-13.md#L48)와 궤적 이력 소비를 비교한다. 대기가 크면 원인이 된 선행 작업부터 본다. 타격 구간의 병목을 확인할 때만 광역 선택·접촉 처리를 검토한다. | 판정·예측·노티파이·상태·쿨다운·취소 결과 차이 0건. 첫 복귀 프레임의 발·손·회전과 궤적 연속성 유지. 실패하면 해당 최적화를 제외한다. |
| **③ 몸체·장비·천** · A5, G1, G2 선행 | [로컬 천 대기, 부위별 바운드와 렌더 제출](../Planning/ProjectJ_MMO_Technology_Review_2026-12-13.md#L66)을 분리한다. 슬롯 복호화가 지연을 결정할 때만 1/0 출력 대조 후 2/0을 비교한다. GPU 몸체는 후처리 등 진행 조건을 만족하는 외형과 모드 3의 틱 그룹·품질이 같은 CPU 대조군이 있어야 재개한다. | 실제 몸체 진행과 CPU 평가 감소, 자원 회수, 실루엣·장비 접점·이전 변환, 후처리와 루트 모션 보존을 함께 검증한다. 기본값은 0/0으로 유지한다. |
| **④ 표시·복제·월드** · V1~V4, A6, S4, W1~W2 | [일반 AOI와 전원 표시](../Planning/ProjectJ_MMO_Technology_Review_2026-12-13.md#L85)를 분리한다. [실제 협상률·패킷 한도와 보호 대상 수](#6-서버와-연결별-비용-재검토)를 먼저 확인한다. [전원 공개 상태와 경고 예산](../Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md#L87)을 같은 길드·집중 공격·동시 취소로 시험한다. 효과·오디오·지연·손실·순서 역전을 한 변수씩 적용하고, 마지막에 MainWorld 왕복과 공격을 결합한다. | 필수 경고 누락과 타인 전용 정보 노출 0건. 실제 수신 공백, 청취, 교전 오차, 진입 지연, GC와 메모리 회복을 반복 확인한다. |
| **⑤ 서버 권위와 복구** · S5·S7→S1·S2→S3·S8 | [두 워커·격리 PostgreSQL](../Planning/ProjectJ_MMO_Technology_Review_2026-12-13.md#L92)에서 원래 키 재처리와 같은 키·다른 요청 거부를 검증한다. 예약→기준 틱 전달→목적지 준비→권위 확정과 이전 쓰기 차단→미결 대조 단계마다 단절·중복을 넣는다. [한 전장의 권위 처리](../Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md#L53)를 기준으로 삼는다. AI 추격과 경계 교전은 같은 워커 결과와 비교한다. | 동일 사건 확정 1회, 유실·이중 점유 0건. 재접속과 연결 유지 인계, 상태 연속성·판정 일관성을 분리한다. 분할 가능성과 이전 순이익이 확인되기 전에는 다중 영역 자동 제어를 보류한다. |
| **⑥ 확장 검증** · C4, G2~G3, W3~W5, S6 | 앞에서 채택한 방식만 혼합 직업·투사체·레이드·공성으로 확대한다. 비전투 주민 표시와 NPC 판단은 별도로 검증한다. 실제 UI에서 파티·길드·채팅·던전 왕복과 장시간 콘텐츠 교체를 확인한다. | 지원 타깃의 PSO·실제 출력, 사용자별 입력·권한·상태 수렴, 장시간 자원 추세를 확인한다. 현 구성의 채널 한도는 127명이다. [200·224·256명 실접속 시험](../Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md#L172)에서 한 전장의 피해·가시성·수신 마감과 양끝의 처리 예산을 함께 확인한다. 플랫폼 요청 부하와 화면 200명 표시는 따로 평가한다. |

**성능 채택 기준 제안** · 같은 빌드에서 A/A로 변동 폭을 먼저 구하고 후보별 3회 선별 후 A/B·B/A 교차 5쌍 이상을 비교한다. 진단용 추적 실행은 성능군에서 분리한다. 공격 진입·동시 재생·타격·취소·복귀별 p50/p95/p99·최악·예산 연속 초과와 서버 틱·수신 경과를 함께 기록한다. 반복 개선이 기본군 편차를 넘고 기능·표현 회귀가 없어야 채택한다. 장시간 30fps 지속은 별도 목표로 남겨 둔다. 짝별 결과를 남기고, 짧은 구간의 연속 프레임을 독립 표본으로 간주하지 않는다.

## 5. 실행 증거와 한계

- 신규 실행은 [네트워크 실행기](../../../Scripts/Validation/Measure-Network.ps1)와 [집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py)를 사용했다. 로컬 `Saved/Validation/GroupD_20260910/MMOAuditBase01`의 manifest·verification·프로세스 종료 기록과 `Client1/Rendered`의 frames·pose_routes·remote-receipts·phase5.png를 확인했다. 3개 프로세스 모두 정상 종료했고 총 2,609프레임을 기록했다. 기존 실행은 같은 상위 폴더에 있다.
- 이번 실행에서 리더·마스터·후처리는 pose_routes로 확인했다. `AM_Greatsword_LMB1`과 `Sword_Atk_2Times_A_Seq1`은 [당시 구성](https://github.com/dpqksr5501/Project_J/blob/db318426f59143c580914e5e5cd37ede7f7f4499/Config/DefaultGame.ini#L127)과 동일 지문의 SharedSlotOnly09 로그에서 확인했다. 신규 기본군은 슬롯 계측이 꺼져 개별 클립 이름을 다시 기록하지 않았다. 비교 에셋 5개는 캐릭터 BP·마스터 ABP·여성 런타임 ABP·장착 DA·표현 DA다.
- 신규 관찰 클라이언트에 보간 불일치 메시지 16회, 버퍼 지연 경고 1회, 활성 Iris 모듈 경고 1회가 있었다. NullRHI 서버에서 머티리얼 표현식 로드 경고도 확인했다. 프레임 지연이나 에셋 손상의 원인으로 확정하지 않았다.
- 기존 에디터 바이너리로 D3D12 오프스크린·무음 자동화 **29/29 성공**. `Saved/Validation/GroupD_20260910/MMOAuditRead01/Automation/index.json`에서 지정한 전체 이름과 결과를 대조했다. 경고 동반 성공·실패·미실행 0건이다. [구조 검사](../../../Scripts/Validation/Validate-MMOArchitecture.py) 20개 영역·205개 기능, [집계기 단위 시험](../../../Scripts/Tests/test_mover_crowd_evidence.py) 15건, 분리 호스트 합성 23건과 영역 재생기 자체 시험이 통과했다.
- 로컬 캐시의 PGlite 0.3.10으로 격리된 임시 DB에서 SQL 001~036을 적용해 [경계 검사](../../../Infra/scripts/check-region-boundary.mjs)와 [명령·재시작 검사](../../../Infra/scripts/check-mmo-commands.mjs)를 통과했다. 시험 종료 후 이번에 생성한 임시 DB와 패키지 사본만 정리했다. 실제 Nakama·네이티브 PostgreSQL 경합·다중 물리 호스트·Cook·배포는 이번 검증에서 실행하지 않았다.

신규 측정 명령은 아래와 같다. 재실행할 때는 새 실행명과 사용하지 않는 포트를 지정한다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName MMOAuditBase01 -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -Port 18131 -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -ConnectionBytesPerSecond 500000 -IrisPacketsPerFullSend 16 -RenderedLocalClothMax 10 -RenderedEffectsQuality 1 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0
```

## 6. 서버와 연결별 비용 재검토

**같은 캐릭터 200명을 표시한 다섯 실행에서 실제 연결은 2개, 채널 정원은 127개였다.** 기본군 사이에는 서버 부하 단계 차이도 있었다. 이 결과를 기준으로 독립 접속 시험의 순서와 비교 조건을 보완한다. [서버와 클라이언트의 역할](../Planning/ProjectJ_MMO_Technology_Review_2026-12-13.md#L111)에서 적용 방법을 정리했다.

### 인원과 정원을 구분한다

| 확인한 값 | 생성·소비 경로 | 해석 |
|---|---|---|
| 요청 256, 적용 127 | [세션 기본값](../../../Source/Project_J/Game/Project_JGameMode.h#L90)과 [게임 모드](../../../Source/Project_J/Game/Project_JGameMode.cpp#L106)가 [드라이버의 수신 한도](../../../Source/Project_J/Network/Project_JIpNetDriver.cpp#L160)를 반영한다. 설치 UE 5.9의 `Engine/Source/Runtime/Net/Iris/Private/Iris/ReplicationSystem/ReplicationConnections.h` 41·85행은 기본 128칸이고 ID 0은 예약된다. | 다섯 `Server.log`의 `Project J channel capacity`에서 재확인했다. [기존 기록](../../Architecture/Runtime/MMO_Scale_2026-12-12.md#L63)과 일치한다. 127은 이 구성의 입장 한도다. 127명이 안정적으로 전투한다는 보장은 없다. |
| `ccu=200`, `realConnections=2` | [관찰용 AI 198명](../../../Source/Project_J/Testing/Project_JNetworkLoadFixture.Rendered.inl#L633)에도 PlayerState가 있다. [부하 제어기](../../../Source/Project_JCore/Private/Optimization/Project_JServerLoadGovernorSubsystem.cpp#L97)는 PlayerArray 수를 [ActiveCCU](../../../Source/Project_JCore/Private/Optimization/Project_JServerLoadGovernorSubsystem.cpp#L282)로 보낸다. [서버 지표](../../../Source/Project_J/Backend/Project_JServerMetricsSubsystem.cpp#L170)와 [대시보드](../../../Infra/observability/grafana/dashboards/project_j_mmo_overview.json#L21)에서 이 값을 CCU로 표시한다. | 이 시험의 사람 소유 캐릭터는 2개다. 접속 수와 인증된 사람 세션 수를 별도로 확인한다. 제어 단계의 직접 기준은 월드 틱 처리 시간 p95다. CCU가 200이라서 단계가 올라간 것으로 해석하지 않는다. |
| 온라인 `population` | [채널 상태 보고](../../../Source/Project_J/Game/Project_JGameMode.cpp#L206)는 지역 체크포인트 적체 시 정원을 보고하고, 평소에는 GetNumPlayers를 사용한다. | 입장 제한용 값이다. 실제 전투 인원 대조에는 [세션 승인·해제](../../../Source/Project_J/Game/Project_JGameMode.cpp#L931)를 반영한 사람 세션 집계와 대기·거절 건수를 구분해 사용한다. |

### 이동과 공격의 송신량을 분리한다

아래는 각 실행의 구간 평균이다. 왼쪽 세 열은 서버가 **두 연결 전체**에 보낸 드라이버 계수이고, 다음 두 열은 점프·착지 중 관찰자 **한 연결**의 계수다. 1 kB는 1,000바이트다. 공격 열은 대기 시간도 섞인 약 8초의 44단계 전체다. 마지막 열은 서버가 44단계를 시작한 시각을 0으로 둔 상대 시간이다.

| 실행 | 이동 kB/s | 점프 kB/s | 공격 단계 kB/s | 관찰자 점프 kB/s | 관찰자 패킷/s | Red 진입 s |
|---|---:|---:|---:|---:|---:|---:|
| SharedSlotBase08 | 865.28 | 866.94 | 762.73 | 433.34 | 478.4 | +2.517 |
| MMOAuditBase01 | 866.93 | 864.62 | 765.96 | 432.76 | 478.6 | −4.557 |
| SharedSlotShadow10 | 866.94 | 866.18 | 760.41 | 433.26 | 479.4 | +2.538 |
| SharedSlotOnly09 | 866.11 | 867.24 | 756.39 | 433.53 | 479.2 | +2.526 |
| SharedSlotHybrid07 | 867.50 | 865.26 | 765.75 | 433.32 | 480.1 | +2.465 |

- **프로필 차이** · [전용 서버 설정](../../../Config/DedicatedServerEngine.ini#L11)의 드라이버 상한은 연결당 100,000 B/s다. 설치 엔진 `Engine/Source/Runtime/Engine/Private/Net/Experimental/Iris/DataStreamChannel.cpp` 48·309행의 일반 묶음 기본 한도는 3패킷이다. [시험의 전송률](../../../Scripts/Validation/Measure-Network.ps1#L250)과 [일반 묶음 상한](../../../Scripts/Validation/Measure-Network.ps1#L344)은 500,000 B/s와 16패킷으로 재정의했다. 관찰자의 점프 구간은 설정 파일 상한의 약 4.33배를 기록했다. 평상시 상한에서의 실제 수신 공백을 확인하기 전까지 설정을 유지한다.
- **서버 상태 차이** · MMOAuditBase01은 점프 단계에 Red가 됐고 나머지는 공격 단계 도중에 진입했다. 모두 45단계에서 Yellow로 한 단계 회복했다. [전원 표시](../../../Scripts/Validation/Measure-Network.ps1#L343)에서 군중 상한 0은 그대로 유지된다. 다른 소비자가 실제로 처리한 양과 단계 전환이 프레임 차이에 미친 영향은 미확정이다. 다음 A/A 비교는 공격 시작 단계와 직전 부하 이력도 맞춰야 한다.
- **수신자 제한의 공백** · [피격 효과 선택](../../../Source/Project_J/Network/Project_JIpNetDriver.cpp#L84)은 [연결 수에서 보호 대상을 뺀 값이 상한을 초과할 때](../../../Source/Project_J/Network/Project_JIpNetDriver.h#L27)만 적용할 수 있다. 부하가 가장 높을 때도 선택 상한은 8이다. 2연결로는 이 분기를 시험할 수 없다. [합성 경계 시험](../../../Source/Project_J/Private/Tests/Project_JAAAServerInfraTests.cpp#L352)과 실제 전달을 구분한다.

**재집계 근거** · `Saved/Validation/GroupD_20260910/<실행명>` 아래 [서버 단계와 구간 기록](../../../Source/Project_J/Testing/Project_JNetworkLoadFixture.Rendered.inl#L755)에 따라 `Server/network-phases.csv` 42·43·44의 `out_bytes / seconds`를 계산했다. [점프 시점 관찰](../../../Source/Project_J/Testing/Project_JNetworkLoadFixture.Rendered.inl#L247)은 `Server/iris-selected-phase4-start.json`과 `-end.json`의 연결·관찰자·실행 세대 일치, 단조 누적값, 완료 여부를 확인한 뒤 송신 바이트·패킷 증가량을 두 QPC 시각 차이로 나눴다. 다섯 실행 각각 관찰자의 포화 프레임 누적 증가분은 0이다. 송신 계수에는 시험 제어 등 모든 연결 트래픽이 포함된다. 도착률·이동 데이터만의 크기·공격 순간 최대치·200접속 대역폭은 산출할 수 없다. 부하 전환 시각은 같은 `Server.log`의 1→2 로그와 `RENDERED_PHASE stage=44`를 대조했다.

## 7. 2차 클라이언트 구현과 GPU 장비 비교

**유지한 변경** · 플레이어 애니메이션의 중복 조회와 GPU 장비 검사 캐시의 종료 처리를 수정했다. 아래 표에서 프레임 시간이 늘어난 원격 평가 분산과 장비 전용 GPU 모드 4는 전용 옵션·테스트까지 철회했다. 당시 빌드와 비교 결과는 원인 추적용으로 남긴다.

- **한 번의 갱신 안에서 입력 공유** · [플레이어 입력 읽기](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp#L547)에서 기본 명령, 이동 의도, 생애 상태를 각각 한 번 찾는다. 조준·이동 방향·점프 회차·낙하 전환에 같은 값을 쓴다. [그래프 입력 게시](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp#L726)는 기존 소유자와 이동 컴포넌트의 연결을 확인한다. 명령 포인터를 다음 갱신이나 워커에 넘기지 않는다. 아래 양쪽 실행에 모두 들어 있어 이 수정만의 절감 시간은 알 수 없다.
- **원격 평가 분산 실험** · 직전 프레임의 평가 완료가 확인된 플레이어 중 절반까지 다음 평가를 미뤘다. 평가 수 편차는 줄었으나 프레임 시간이 늘어 기존 [원격 포즈 처리](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L248)로 복귀했다.
- **GPU 장비 실험** · 리더 틱과 몸체는 유지하고 포즈 검사를 통과한 부위만 GPU 클립으로 표시했다. 이 분기를 제거하고 기존 모드 0~3을 유지했다. [비활성화 시 캐시 해제](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L1065)는 배치 생성 전에 검사가 끝난 경우에도 필요하다.

### 추적에서 확인한 병목

수정 전 `P2Trace01`은 [기준 실행](#1-재현-조건과-판정)에 `-RenderedClientTrace`를 추가한 진단군이다. Insights에서 내보낸 `P2Attack/GT.csv`와 `Tasks.csv`의 88.93~89.79초에 시작한 범위를 조사했다. 게임 스레드의 `WaitUntilTasksComplete` 20회는 포함 시간 합계 23.16ms였다. 첫 1.07ms와 최장 6.42ms 모두 천 시뮬레이션 완료를 기다렸다. 최장 대기는 89.213초에 시작했고, 겹치는 `Background Worker #2`의 `FParallelClothTask`는 89.219415초에 끝났다. 작업 ID 연결이 불완전해 해당 워커가 유일한 선행 작업인지, 어느 캐릭터의 천인지는 확정하지 않았다.

같은 범위에서 `Calc SkelMesh Bounds` 86,157회에 자체 시간 약 83.9ms가 들었다. 캐시 적중을 포함한 호출 수다. 플레이어 GT 갱신 3,043회의 포함 시간은 59.94ms, 발 간격 준비 39.64ms, 리타깃 스냅숏 28.51ms, 궤적 생성 24.26ms였다. 중첩될 수 있는 범위이므로 합산하지 않는다. 다음 GPU 작업에서는 천 완료와 부위별 바운드·렌더 제출을 각각 재고, 실제 CPU 계산이 사라지는지 확인한다. 잘림·그림자·망토 관통·손발 접점 검증 전에는 공유 바운드 강제 적용이나 후처리 해제를 하지 않는다.

### 같은 빌드 안의 비교

[기준 명령](ProjectJ_MMO_Audit_Verification_2026-12-13.md#L142)에 당시 제공하던 실험 옵션을 썼다. 실행명·포트를 변경하고 표의 `-RenderedBalancedPoses`와 `-RenderedGPUOutfit`을 지정했다. 포트는 실행 번호 순서대로 18162~18166이다. 마지막 실행에서만 `-ConnectionBytesPerSecond 500000 -IrisPacketsPerFullSend 16`을 뺐다. 전용 서버와 클라이언트 둘을 한 PC에서 실행했다. 실제 연결 2개, AI 198개, 관찰자 화면 200명이다. 각 쌍의 소스와 바이너리는 `manifest.json`의 `sourceProvenance`로 대조했다.

`Client1/Rendered/frames.csv`의 5단계 중 200명 표시와 몽타주 200개가 겹치는 행에서 화면 요청 C와 이후 두 행을 뺐다. [집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py#L512)의 공격 통계와 대조했다. 단위는 ms이며 시간은 별도 표기 외 중앙값이다. 초반은 캡처 이전 첫 3행, 중간과 유지 범위는 그 뒤 캡처 직전까지다. GT 애니메이션과 프레임 끝 갱신은 CSV의 배타 시간이다. 수신 경과는 점프와 공격 각각 관찰자에서 250ms를 넘긴 원격 캐릭터 수다. 마지막 열은 원본 프레임 CSV의 SHA-256 앞 12자리다.

| 실행 | 분산 / 장비 | 행 | 프레임 p50 / p95 | GT / GPU | GT 애니 / 끝 갱신 | 초반 / 중간 | 유지 수 | 33.33ms 초과 | 수신 경과 초과 | SHA-256 |
|---|---|---:|---|---|---|---|---|---|---|---|
| P2Hash02 | 0 / 0 | 18 | 38.71 / 76.72 | 37.49 / 6.27 | 16.28 / 7.80 | 62.99 / 36.79 | 66~79 | 17/18 | 0 / 0 | 8f20010b22cd |
| P2Balance03 | 1 / 0 | 16 | 41.69 / 78.16 | 38.89 / 6.40 | 16.77 / 6.72 | 73.95 / 40.39 | 72~73 | 16/16 | 0 / 0 | bd450f25a391 |
| P2GPU04 | 0 / 4 | 14 | 49.99 / 89.84 | 47.00 / 6.13 | 16.94 / 7.84 | 82.79 / 42.97 | 65~80 | 14/14 | 0 / 1 | c98e7fa46905 |
| P2Base05 | 0 / 0 | 15 | 40.41 / 77.53 | 39.10 / 6.21 | 16.24 / 6.46 | 57.02 / 38.31 | 60~84 | 15/15 | 0 / 0 | 2cfffcdb6102 |
| P2Normal06 | 0 / 0 | 5 | 46.06 / 58.67 | 42.85 / 6.14 | 20.22 / 7.85 | — / — | — | 5/5 | 199 / 199 | 871e9646de48 |

### 적용 판단과 남은 문제

- **평가 분산** · 중간 구간의 이동 애니메이션 평가 완료 수가 프레임당 121~134개에서 127~128개로 좁아졌다. 첫 3행과 전체 시간은 줄지 않았다. 병렬 애니메이션 작업 시간 합계의 중앙값은 82.12→88.26ms였다. 이 값은 워커들의 합이며 프레임 시간에 더하지 않는다. 고정 인원에서의 분산은 확인했지만 기본으로 적용할 근거는 부족하다.
- **GPU 장비** · `P2GPU04`의 14행 중 10행에서 직접 클립이 표시됐다. 최대 64개 부위, 누계 597부위·프레임이었다. 몸체 진행은 0건이었다. CPU 측 검사용 포즈 샘플 315회와 캐시 적중 564회가 있었고, GPU에 같은 시각을 다시 쓰지 않은 경우는 287회였다. `Client1.log`의 세 표본에서 원본 갱신 시점 불일치·검사 예산·포즈 오차에 따른 복귀가 확인됐다. 복귀 단계의 GPU 부위 수는 0이다. 장비를 GPU에서 처리해도 원본 포즈 검사와 전환 비용이 남았다.
- **메모리와 화면** · Windows `Win32_PerfFormattedData_GPUPerformanceCounters_GPUProcessMemory`에서 관찰자 PID의 `DedicatedUsage`를 어댑터별로 더했다. 서버 44단계 약 1초 간격의 표본은 모드 4에서 4,475.8MiB, 0에서 4,460.3MiB였다. 두 실행 모두 직전 단계부터 같은 수준이었다. 15.5MiB 차이를 장비 자체 비용으로 귀속하거나 순간 최고 사용량으로 볼 수 없다. 두 `phase5.png`에서 대형과 공격 표시를 대조했다. 시점이 다르고 원거리 화면이므로 부위별 접점과 프레임 간 흔들림은 미검증이다.
- **당시 회귀 시험** · Win64 Development Editor 직접 UBT 빌드 성공. `Saved/Validation/Continuation_20261014/P2Animation02/Automation.log`에서 UE 자동화 24개, Python 검증기 시험 17개를 통과했다. 철회한 분산·장비 전용 시험이 포함된 과거 집계다.
- **한계** · 각 조건 1회로 장시간 성능이나 인과관계를 확정할 수 없다. 수신 마감은 별도 검사다. `P2GPU04`에서 공격 시 1명이 기준을 초과했다(최대 266.36ms). 서버 전용 로그의 `M_SkillDetail` 표현식 로드 경고는 수정 전 추적과 수정 후 실행에 공통이다. 관찰자 클라이언트에서는 같은 경고를 보지 못했다. 에셋은 저장하거나 변경하지 않았다.
- **1차 문제 재확인** · `P2Normal06`은 100,000B/s·3패킷을 확인했다. 점프 중 관찰자 송신률은 84.92kB/s였다(`P2Base05`는 432.40kB/s). `Summarize-MoverCrowd.py <실행 폴더> --receipts-only --max-remote-age-ms 250`의 최대 수신 경과는 점프 784.51ms, 공격 842.64ms였다. 두 단계 모두 199명 전원이 한 번 이상 초과했다. 동시 재생이 늦게 모여 C 이전에 2행만 남았으므로 초반 3행과 중간을 산출하지 않았다. 서버도 이미 Red에 진입해 확장 한도 실행과 직접 비교하기 어렵다. 설치 엔진의 유효 정원은 127명이다. [1차에서 남은 경계 이벤트와 이동 전달 기한](../Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md#L193)은 여전히 미달이다.

## 8. 대안 재검증과 롤백

**네트워크 변경은 철회했다.** 프로토콜 22와 기존 차분 모드 2로 복귀했다. 별도 배포 설정 변경은 없다. 아래 실험의 프로토콜 23, 원격 평가 분산, GPU 장비 모드 4와 전용 검증 옵션은 현재 실행 경로에 없다. `Saved/Validation/GroupD_20260910`의 실행별 `manifest.json`과 `SourceSnapshot`은 당시 조건을 대조하기 위한 기록이다.

- **첫 비교** · 기준 상태에서 달라지지 않은 참조 목록과 32비트 단어의 바이트를 다시 보내지 않는 방식만 시험했다. `RetryControl02 → RetryCompact01`에서 공격 직렬화당 1,410.9→1,171.8비트였지만 공격 수신 공백 p95는 778.0→846.7ms로 늘었다.
- **재설계** · 위 차분과 함께 서버에서 비소유자 보간용 보행 이력만 1,024비트에서 표식 포함 257비트로 줄였다. 범위를 벗어난 값은 표식과 기존 1,024비트를 썼다. 실제 위치, 서버 시뮬레이션, 소유자 보정의 정밀도는 유지했다. `RetryLifecycle07`에서 지연 50ms·손실 10%를 걸고 두 클라이언트가 각각 13개 참조·상태 전환을 정확하게 복원했다. 이 시험으로 전투 중 전달 기한이나 화면 품질을 확인할 수는 없다.
- **조건** · [기준 명령](ProjectJ_MMO_Audit_Verification_2026-12-13.md#L142)에 당시 `-NPCompactDelta` 0(대조) 또는 1(변경)을 지정했다. 03~06의 포트는 18173~18176이다. 03·04는 두 한도 인자를 생략한 기본 100,000B/s·3패킷, 05·06은 진단용 500,000B/s·16패킷이다. 각 쌍은 같은 소스·바이너리다. 한 PC에서 전용 서버와 실제 연결 2개, AI 198명으로 화면 200명을 재현했다. 설치 엔진의 유효 정원은 127명이다.

동시 공격 중 서버 CSV의 `SerializerSuccessfulAttemptBits`를 오류·공간 초과를 제외한 직렬화 횟수로 나눴다. 이 값은 패킷 전체 크기와 다르다. 수신 공백은 원격 199명 각각의 마지막 디코드 이후 최대 경과를 모아 p95로 요약했다. 초과는 250ms를 한 번이라도 넘은 인원이다. 프레임은 7절의 동시 공격 필터를 썼다.

| 실행 | 비트/건 | 수신 공백 p95 점프 / 공격 ms | 초과 점프 / 공격 | 공격 프레임 p50 / p95 ms | GT / GPU p50 ms | 행 |
|---|---:|---:|---:|---:|---:|---:|
| RetryBase04 | 1339.7 | 676.6 / 879.2 | 199 / 199 | 46.52 / 63.46 | 46.03 / 6.20 | 7 |
| RetrySpring03 | 933.2 | 494.4 / 707.8 | 199 / 199 | 46.37 / 65.81 | 43.04 / 5.97 | 11 |
| RetryHiControl05 | 1054.8 | 211.8 / 176.9 | 0 / 0 | 40.66 / 71.80 | 40.01 / 6.27 | 17 |
| RetryHiSpring06 | 623.7 | 161.1 / 179.1 | 0 / 0 | 43.41 / 79.09 | 40.43 / 7.54 | 18 |

- **기본 한도** · 공격 구간 직렬화 1건당 30.3% 절감, 서버 프레임당 성공 25.19→32.81건, 게임 스레드의 차분 인코딩 시간 평균 0.088→0.114ms다. 점프 시 관찰자 송신률은 82.24→84.73kB/s로 늘었다. 최대 수신 공백은 점프 685→528ms, 공격 925→750ms였다. `--receipts-only --max-remote-age-ms 250` 검사는 양쪽 모두 실패했다. 이동·점프 프레임 중앙값은 14.53→15.96ms, 14.35→15.88ms다. 추가 갱신의 처리량 차이가 있어 프레임 차이 전체를 인코더 비용으로 해석할 수 없다.
- **진단 한도** · `Server/network-phases.csv` 44단계 전체의 두 연결 합산 송신률은 767.63→499.71kB/s, 점프 시 관찰자 송신률은 432.45→440.93kB/s였다. 수신 기준은 양쪽 모두 통과했지만 이동·점프 프레임 중앙값이 18.42→21.12ms, 18.53→20.49ms였다. 공격 구간 서버의 차분 인코딩 시간도 평균 0.399→0.628ms였다.
- **철회 근거** · 각 조건 1회여서 프레임 차이의 원인을 단정할 수 없다. 다만 두 한도에서 동시 공격 프레임 p95와 이동·점프 중앙값이 모두 길어졌고 기본 한도의 전달 기한도 깨졌다. 이번에는 패킷 안에 더 많은 갱신이 들어갔다. 다음 비교에서는 연결당 처리해야 하는 갱신 건수와 전투 경계 이벤트의 전달 기한을 함께 제어하고, 같은 갱신 수에서 건당 비용을 비교할 필요가 있다.

### 발 접지 캐시 수정

[발 접지 준비](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNode_FootClearance.cpp#L26)는 같은 에셋 내부의 뼈 목록이나 가중치가 바뀌어도 에셋 주소와 총 접점 수가 같을 수 있다. 이전에는 이 경우 이전 인덱스와 유효성 검사 결과를 재사용할 수 있었다. 기존 접점별 배열을 유지하면서 뼈·가중치·위치를 직접 대조해 변경 시 캐시를 무효화한다. [회귀 시험](../../../Source/Project_JCharacter/Private/Tests/Project_JFootClearanceTests.cpp#L25)은 같은 접점 수에서 영향 개수 변경, 같은 개수에서 뼈 교체, 짧아진 목록, 가중치 변경을 다룬다.

별도의 배열 통합 실험은 철회했다. `P2Trace01`과 `RetryFootTrace08`(진단 한도·새 압축 끔·포트 18178)의 게임 스레드에서 첫~마지막 `ProjectJ_RemoteCombatPose`가 속하는 틱을 모두 포함했다. `ProjectJ_FootClearance_Prepare`는 3,063→2,903회, 한 번당 중앙값 12.0→11.2μs, 평균 13.02→14.09μs, p95 17.99→20.20μs였다. 이 값은 철회한 실험의 진단 결과다. 최종 캐시 수정의 독립 성능 효과는 미확정이다.

### 복귀 확인

직접 UBT로 Win64 Development Editor를 다시 빌드했다. `DenseRollbackTests04` UE 자동화 33개와 Python 검증기 16개를 통과했다. `DenseRollback09`의 소스 명세를 `P2Trace01`과 대조하면 애니메이션 입력 중복 제거, GPU 검사 캐시 종료, 발 접지 수정과 그 시험을 포함한 9개 소스만 다르다. 네트워크 코드와 설정은 일치한다.

`DenseRollback09`(포트 18179, 기본 한도, 프레임 CSV SHA-256 앞 12자리 `957aba8b6c41`)에서 점프·공격·복귀 시나리오를 완료했다. 이동·점프·공격·복귀 프레임 중앙값은 14.17·14.26·46.51·12.27ms다. 공격은 5행에 불과하다. 점프 관찰자 송신률은 83.60kB/s였다. 별도 250ms 검사에서 점프·공격 모두 199명 전원이 한 번 이상 초과했다. 최대 수신 공백은 742.62·899.04ms였다. 127명 정원 확대와 200명 실접속 부하 시험은 소스 엔진에서 검증할 과제로 남는다.

## 9. 공격 시작 지연과 재생 중 수신을 분리한 재검토

[수정한 실행 순서](../Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md#L282)의 근거다. 기존 로컬 CSV를 다시 집계했다. 새 빌드나 추가 접속 시험은 수행하지 않았다.

| 실행 | 서버 표식 간격 ms | 해당 행 GT 대기 항목 ms | 원격 첫 재생 시점 차이 ms | 추가 디코드 변화 0회인 인원 | 한 프레임 최대 250ms 초과 인원 |
|---|---:|---:|---:|---:|---:|
| P2Normal06 | 136.42 | 104.70 | 732.92 | 50 | 162 |
| RetryBase04 | 133.79 | 105.05 | 668.81 | 52 | 168 |
| RetrySpring03 | 138.69 | 110.58 | 469.81 | 0 | 152 |
| RetryHiControl05 | 139.25 | 108.78 | 160.46 | 0 | 0 |
| RetryHiSpring06 | 139.05 | 106.55 | 238.66 | 0 | 0 |
| DenseRollback09 | 134.35 | 104.29 | 727.42 | 62 | 164 |

**서버에서 먼저 추적할 구간** · `iris-csv-validation.json`의 검증된 서버 CSV에서 [`ProjectJAttackTick`](../../../Source/Project_J/Testing/Project_JNetworkLoadFixture.Rendered.inl#L763) 두 번째와 세 번째 표식의 단조 시각 차이를 구했다. 대기 열은 두 번째 표식 행의 `Exclusive/GameThread/EventWait/PrePhysics`와 `EndPhysics` 중 큰 값이다. `DenseIrisRows05`와 `DenseIrisRows06`의 간격도 134.60·131.03ms, 대기 항목은 105.51·102.70ms였다. 여덟 실행 모두 같은 지점에서 간격이 가장 길었다. 복귀 실행에서 같은 행의 `ServerReplicateActors`는 9.36ms였다. 표식 간격과 CSV `FrameTime`의 경계가 다르므로 같은 행 수치를 더해 원인을 추정하지 않는다. UE 5.9 `TickTaskManager.cpp` 1041~1046행에서 완료 대기 중에도 작업을 처리할 수 있다. 순수 유휴 시간, 물리 연산 자체, 특정 작업의 책임은 아직 확정할 수 없다.

**클라이언트 측 해석** · [관찰기](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L926)는 5단계에서 임의 몽타주가 재생 중인 원격 대상만 관찰한다. 첫 재생 시점 차이는 `Client1/Rendered/remote-receipts.csv`의 `first_montage_s` 최댓값과 최솟값의 차이다. [월드 시간](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L662) 기준이며 서버 승인부터의 지연이나 화면 첫 픽셀을 뜻하지 않는다. `attack_changes=0`은 [첫 표본 이후](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.Receipts.cpp#L51) 관측한 이동 디코드 일련번호가 그대로였다는 뜻이다. 패킷 유실 수로 읽지 않는다. 마지막 열은 [동일 구간 양방향 대조](../../../Scripts/Validation/Summarize-MoverCrowd.py#L597) 후 `frames.csv`의 `receipt_over250` 최댓값이다.

복귀 실행에서 첫 관찰 때 이동 디코드 경과가 250ms를 넘은 대상은 0명이었다. 이후 199명 모두 적어도 한 번 넘었으며 62명은 추가 변화가 없고 137명은 한 번이었다. 관측 길이도 9~35표본으로 다르다. 따라서 재생을 시작한 사람만 보거나 전원 동시 재생 5행만 비교하면 늦은 시작과 유지 중 정체를 놓친다. `RetrySpring03`에서도 추가 변화가 없던 인원은 0명이지만 199명 모두 한 번 이상 250ms를 초과했다.

**틱당 예산의 한계** · [모의 전송](../Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md#L253)의 `Server/public-motion.csv`에서 199명 공격이 처음 기록된 틱을 t로 잡았다. 05의 978번 이후 세 표본은 +134.5·197.5·262.6ms, 06의 980번 이후는 +131.0·194.1·256.7ms다. [관찰 시점](../../../Source/Project_J/Testing/Project_JNetworkLoadFixture.Rendered.inl#L757)은 해당 틱의 입력 구동 전이다. 이는 서버 게임 틱의 관측 간격이며 실제 패킷 발송 횟수는 별도 측정해야 한다.

설계의 틱당 2,500B에서 공통 900B를 전부 예약하고 이월 없이 틱당 한 번 쓰면 `(t, t+250ms]`에 두 차례, 총 3,200B를 쓸 수 있다. 원격 199명에게 각각 새로운 16B 이동 행을 한 번씩 배정하면 3,184B로 여유는 16B다. 같은 창에 199개의 별도 8B 경고까지 필요하면 1,576B가 모자란다. 시작 틱에 이미 처리한 항목은 이 계산에서 제외해야 한다. 이 가정은 압박 조건을 찾기 위한 것이며 실제 경고 누락을 입증하지 않는다. 고정 30Hz 산술만으로 합격시키지 않는다.

## 10. 전용 서버 동시 공격 추적과 초기화 분산

### 어떤 작업이 늦게 끝났나

앞 절의 같은 PC 조건에서 전용 서버 프로세스만 [CPU·프레임·작업 추적](../../../Scripts/Validation/Measure-Network.ps1#L322)을 켰다. `-RenderedServerTrace`는 `-RenderedCrowd -NoTrace`에 추가한다. 클라이언트 추적과 동시에 켤 수 없다. 진단 실행은 아래 속도 비교에서 뺐다.

- `TickTrace01`의 `AtGT.csv`에서 96.31038~96.45494초 프레임 중 `TG_EndPhysics`가 111.39ms였다. 같은 시간에 워커 4개에서 본체 애니메이션 평가 200개가 실행됐다. 물리 계산에 111ms가 들었다고 해석하면 최적화 대상을 잘못 고르게 된다.
- `Anim.csv`의 동일 구간과 `TickReadyTrace04`의 94.695~94.81625초를 대조했다. 병렬 애니메이션 평가 200건의 워커 누적 시간은 466.56→384.86ms였다. 변수 연결 초기화는 200건·56.04ms에서 0건으로 줄었다. 반면 Control Rig 구성은 200건·147.60ms와 200건·143.85ms였다. 서로 포함되는 범위와 여러 스레드의 시간을 더해 벽시계 절감량으로 쓰지 않는다.
- `TickReadyTrace04/Constructions.csv`에서 실제 공격 전 준비가 200건 기록됐다. 공격 중 95.9901~96.1134초에 다시 평가 200건이 몰렸고 이때 구성은 0건이었다. 첫 사용 초기화만 분리해도 재생 후반의 동시 평가 비용은 남는다.

### 비교 방법

기본 전송 한도, 지상 기본 공격, 전원 표시, 동일한 서버 스레드 설정을 유지했다. 한 PC에 전용 서버와 클라이언트 2개를 실행했다. AI 198명을 포함하며 실접속 200명 시험은 아니다. 현재 제거된 당시 서버 전용 `-PrepareServerPose 0`과 `1`을 05→06, 07→08, 09→10, 11→12, 13→14 순서로 교차했다. 10회 모두 기록된 바이너리 51개의 해시가 일치했다. 관찰 연결은 100,000B/s, 일반 패킷 상한은 3이었다. 03은 선행 실행으로 구분한다.

[전체 단계 집계](../../../Scripts/Validation/Summarize-MoverCrowd.py#L674)는 클라이언트 첫 재생 전부터 서버의 44단계 종료까지 모든 표식을 사용한다. 진입은 두 번째 표식부터 세 번째까지다. 최장 간격 시작 번호는 첫 표식이 0이다. p95는 올림 순위다. [클라이언트 집계](../../../Scripts/Validation/Summarize-MoverCrowd.py#L561)는 5단계에서 캡처 요청 프레임과 뒤 두 프레임을 제외했다. 활성 구간은 원격 몽타주가 하나라도 관측된 행이다. 디코드 변화는 재생 중 첫 관측 이후의 이동 일련번호 변화만 세며 패킷 수가 아니다.

| 실행 | 준비 | 서버 진입 ms | 서버 p50 / p95 ms | 최장 ms (번호) | 클라 전체 p95 ms | 활성 표본 | 활성 GT / GPU p95 ms | 이동 변화 합계 / 0회 인원 | 원격 최대 경과 p95 ms |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| TickReady03 | 켬 | 111.07 | 33.44 / 41.37 | 117.22 (30) | 19.31 | 33 | 53.43 / 12.46 | 136 / 63 | 833.63 |
| TickBase05 | 끔 | 130.47 | 33.54 / 46.43 | 130.47 (1) | 22.31 | 32 | 67.15 / 12.50 | 166 / 37 | 819.74 |
| TickReady06 | 켬 | 123.25 | 33.52 / 40.13 | 123.25 (1) | 20.19 | 31 | 66.65 / 12.52 | 108 / 91 | 862.96 |
| TickReady07 | 켬 | 110.96 | 33.57 / 39.43 | 110.96 (1) | 20.15 | 33 | 60.25 / 12.60 | 153 / 48 | 816.70 |
| TickBase08 | 끔 | 126.04 | 33.52 / 46.71 | 126.04 (1) | 17.72 | 31 | 74.29 / 6.33 | 155 / 44 | 837.60 |
| TickBase09 | 끔 | 134.28 | 33.53 / 40.22 | 134.28 (1) | 18.37 | 32 | 57.89 / 12.39 | 127 / 72 | 879.45 |
| TickReady10 | 켬 | 116.21 | 33.41 / 42.38 | 116.21 (1) | 18.69 | 33 | 60.46 / 12.73 | 141 / 58 | 844.31 |
| TickReady11 | 켬 | 112.48 | 33.40 / 41.30 | 112.48 (1) | 20.58 | 33 | 62.94 / 12.34 | 142 / 58 | 805.12 |
| TickBase12 | 끔 | 138.42 | 33.39 / 43.05 | 138.42 (1) | 19.83 | 32 | 61.94 / 12.35 | 166 / 38 | 754.13 |
| TickBase13 | 끔 | 148.69 | 33.43 / 41.58 | 148.69 (1) | 22.46 | 29 | 61.44 / 12.60 | 144 / 55 | 902.00 |
| TickReady14 | 켬 | 126.38 | 33.36 / 44.05 | 126.38 (1) | 22.95 | 31 | 65.28 / 12.49 | 115 / 84 | 901.42 |

두 조건의 중앙값과 각 쌍의 차이 중앙값을 구분했다. 차이는 켬에서 끔을 뺀 값이다. 시간 단위는 ms이며 마지막 열은 켰을 때 값이 작아진 쌍의 수다.

| 지표 | 끔 중앙값 | 켬 중앙값 | 짝별 차이 중앙값 | 감소한 쌍 |
|---|---:|---:|---:|---:|
| 서버 진입 간격 | 134.28 | 116.21 | -18.07 | 5/5 |
| 서버 단계 전체 p95 | 43.05 | 41.30 | -1.75 | 3/5 |
| 클라이언트 단계 전체 p95 | 19.83 | 20.19 | +0.49 | 1/5 |
| 추가 이동 변화 0회 인원 | 44 | 58 | +20 | 1/5 |
| 원격 개인별 최대 이동 경과 p95 | 837.60 | 844.31 | -0.58 | 3/5 |
| 클라이언트 첫 1초 p95 | 53.37 | 53.20 | +0.84 | 2/5 |
| 클라이언트 활성 구간 p95 | 64.86 | 65.55 | -1.89 | 3/5 |
| 서버 첫 30구간 합 | 1384.50 | 1260.26 | -45.96 | 3/5 |

**서버 진입 지연은 다섯 쌍 모두 줄었다.** 공격 초반에 몰리는 변수 연결 비용을 분산한 효과다. 별도 선행 실행을 제외한 열 번 모두 진입 간격이 최장 간격이었다. 첫 30구간 합과 서버 단계 p95는 각각 세 쌍에서 줄었다. 생성 시간은 14.27~14.32초였고 매번 공격 상태 진입·해제는 각각 200건이었다. 준비를 켠 실행은 각각 200건을 199개 프레임에 걸쳐 처리했다.

**기본 적용은 철회했다.** 클라이언트 단계 전체 p95와 재생 중 추가 이동 변화가 없던 인원은 다섯 쌍 중 네 쌍에서 늘었다. 활성 구간 p95는 세 쌍에서 줄어 방향이 일관되지 않았다. 모든 실행에서 원격 199명 전원이 재생 중 한 번 이상 250ms를 넘었다. 서버 틱이 달라지면 전송 시점과 한 프레임에 도착한 건수도 바뀔 수 있다. 한 PC의 비교만으로 수신 저하의 원인이나 분리 호스트 성능을 단정할 수 없다. 연결별 쓰기·수신과 동일한 도착 기록 재생을 먼저 확인한다. 이 결과로 GPU 경로나 전송 한도를 바꾸지 않는다.

### 적용 범위와 남은 병목

당시 실험은 전용 서버에서 유휴 플레이어의 그래프를 시간 진행 없이 한 번씩 준비했다. 한 월드에서 프레임당 두 명까지 처리하고 실제 판정 요청이나 병렬 평가가 먼저 오면 중단했다. 업데이트 이력만으로 준비 여부를 판단한 초기 시도는 진입 간격이 140.08ms였다. 위 교차 검증 후 사전 준비 코드와 실행 인자를 제거했다.

당시의 소켓 비교 시험은 대검 기본 공격의 알림에서 소켓을 읽었다. 준비한 캐릭터와 준비 없이 바로 공격한 캐릭터의 19틱 동안 컴포넌트 기준 차이는 출력 정밀도에서 0.000000cm, 0.000000rad였다. 몽타주 시각과 중단 후 정책 복귀도 확인했다. 전 직업, 경사·공중·연속 공격, 서버와 클라이언트의 실제 피해 정합성은 이 시험이 보장하지 않는다.

**기본 동작 복귀 확인** · 최종 기본값으로 Editor를 다시 빌드했다. `DedicatedPose03` 자동화 39개와 집계기 시험 17개가 통과했다. 준비 옵션을 지정하지 않은 `TickDefault15`에서 서버 실행 인자에 전환 명령이 없었고 CSV에 준비·철회 카운터가 기록되지 않았다. 공격 진입·해제 각 200건, 서버 진입 간격 146.80ms, 250ms 초과 199명이었다. 이 실행은 기본 동작을 확인하는 용도라 위 교차 비교에는 포함하지 않았다. 운영 기본 경로의 성능 향상을 주장하지 않는다.

## 11. 동시 공격 시점의 서버 애니메이션과 클라이언트 렌더 갱신

### 적용 원리와 검증 범위

- **서버** · [전투 판정 컴포넌트](../../../Source/Project_JCharacter/Private/Components/Project_JCombatHitValidationComponent.cpp#L298)가 보유한 실제 노티파이의 첫 시작과 마지막 종료를 읽는다. [플레이어 본체 메시](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L454)는 전용 서버의 타격 전 블렌드 일부와 마지막 타격 후에만 몽타주 시간을 진행하고 본 계산을 생략한다. 블렌드 종료 전 또는 접촉까지 다음 틱과 최소 0.25초의 여유가 없어지면 전체 평가로 돌아간다. 별도 포즈 요청, 타격 중, 여러 몽타주·섹션, 시간 변형, 소켓을 읽는 효과, 알 수 없는 몽타주 노티파이는 제외한다. 베이크 공격의 기존 경로, 피해 처리, 로컬 입력, 전원 공격 시점은 유지한다.
- **실제 접점** · [회귀 시험](../../../Source/Project_JCharacter/Private/Tests/Project_JComponentOwnershipTests.cpp#L374)은 대검 장비 시험에 쓰인 스펠블레이드와 대검 1타를 이용한다. 대조 캐릭터에는 독립적인 전체 포즈 요청을 추가한다. 30Hz에서 타격 직전과 직후를 포함한 10개 표본의 오른손과 판정 끝점 위치 차이는 기록 정밀도에서 0cm였다. 대조군 오른손 이동은 293.92cm, 본 계산 생략은 18틱이었다. **기존 소켓 자체의 문제는 별도다.** `WeaponSocket_Greatsword_Combat`의 부모는 `ik_hand_gun`이다. 두 경로 모두 메시 공간에서 판정 끝점 이동이 0cm였다. 사전 계산도 같은 메시에서 34개 키의 이동이 0cm였다. 월드 이동과 별개이며 실제 피해 범위가 화면과 맞는다는 근거가 아니다. 공격 에셋·궤적·소켓은 변경하지 않았다.
- **클라이언트 CPU** · UE 5.9 `LevelTick.cpp`의 에디터 게임 월드는 프레임 끝 컴포넌트 갱신 기본값 0으로 게임 스레드에서 직렬 처리한다. 값 1은 게임 스레드도 참여하는 병렬 처리다. 패키지 기본값은 이미 1이다. 에디터에서 얻은 이득을 패키지 추가 절감으로 환산하지 않는다.
- **GPU** · `GPUSkinCache.cpp`에서 스키닝 캐시의 계산 큐만 비교한다. `r.SkinCache.Mode=1`을 유지한다. `r.SkinCache.AsyncCompute=1`일 때도 RDG의 비동기 계산 지원 여부에 따라 그래픽 큐를 쓸 수 있다. 콘솔값으로 실제 큐 실행이나 GPU 이관량을 단정하지 않는다.

### 판정 기준과 결과

단계 목표는 서버 진입 간격 30% 이상 단축, 활성 구간 프레임 p95 단축, 동일 화질에서 GPU 비용 감소였다. 30Hz·기본 전송 한도·지상 공격·전원 표시·1280×720·D3D12와 RX 9070 XT를 고정했다. 2개 연결 중 클라이언트 하나에서 렌더링했다. 같은 PC에서 실행한 AI 198명 포함 결과다. 정원은 127이며 별도 호스트와 실제 200개 연결의 결과로 확대하지 않는다.

[비교 명령](../../../Scripts/Validation/Measure-Network.ps1#L44)은 아래와 같다. 실행 이름과 포트를 겹치지 않게 지정한다. `-ServerMeleeWindow 0`은 전투 전체 포즈 평가, `-RenderedParallelUpdates 0`은 관찰 클라이언트의 직렬 처리다. 두 인자를 생략하면 프로젝트 기본값을 쓴다. [기본 병렬화](../../../Config/DefaultEngine.ini#L343)를 끌 때는 `AllowAsyncRenderThreadUpdatesEditorGameWorld=0`을, 서버 설정을 되돌릴 때는 `ProjectJ.Animation.ServerMeleeWindow=0`을 사용한다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName ArchRun10 -Port 18210 -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -RenderedLocalClothMax 10 -RenderedEffectsQuality 1 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0
```

저장 경로는 `Saved/Validation/GroupD_20260910/<실행명>`이다. 3~8번은 동일 바이너리에서 비교했고, 9~10번은 병렬화를 설정 파일에 적용했다. 5→4번은 서버만 변경, 4→3·8번은 클라이언트만 추가 변경한 조건이다. 6·7번은 비동기 스키닝, 9번은 `r.InstanceCulling.OcclusionCull=1`로 이전 프레임 깊이 정보를 활용하는 가림 판정을 요청했다. 2번은 UE 불리언 출력이 `true`인데 검사기가 숫자를 기대해 실패했다. 검사 수정 후 재실행했고 해당 실행은 제외했다.

서버 진입·최장·p95는 10절과 같은 표식으로 집계했다. 생략은 `ProjectJServerMeleeTiming` 합계로 본 평가 대신 몽타주 시간만 요청한 횟수다. 이동은 공격 중 원격 개인별 최대 수신 경과 p95다. 0회는 첫 관찰 이후 이동 디코드 일련번호가 한 번도 바뀌지 않은 인원이다.

| 실행 | 조건 | 생략 | 진입 ms | 최장 ms | p95 ms | 이동 ms | 0회 인원 |
|---|---|---:|---:|---:|---:|---:|---:|
| ArchRun5 | 기존 | 0 | 131.86 | 131.86 | 43.51 | 798.64 | 41 |
| ArchRun4 | 서버 | 3600 | 34.12 | 47.15 | 36.35 | 682.77 | 0 |
| ArchRun3 | 서버+병렬 | 3600 | 34.32 | 49.3 | 37.23 | 733.57 | 2 |
| ArchRun8 | 서버+병렬 | 3600 | 34.79 | 60.61 | 37.63 | 754.96 | 0 |
| ArchRun6 | 비동기 스키닝 | 3600 | 33.92 | 54.92 | 40.85 | 756.05 | 0 |
| ArchRun7 | 비동기 스키닝 | 3400 | 32.84 | 63.42 | 40.67 | 763.49 | 0 |
| ArchRun9 | 가림 판정 | 3600 | 33.08 | 73.41 | 40.04 | 785.21 | 2 |
| ArchRun10 | 최종 기본값 | 3400 | 32.53 | 60.12 | 38.24 | 728.43 | 0 |

클라이언트 전체와 활성은 10절 기준이다. 활성 행의 게임 스레드·프레임 시간 순서로 UE 클라이언트 CSV를 맞춰 `Exclusive/GameThread/EndOfFrameUpdates`의 중앙값을 구했다. 메모리는 전체 캡처의 `GPUMem/LocalUsedMB` 최대치로 특정 기능의 할당량은 따로 분리하지 않았다.

| 실행 | 조건 | 전체 p95 ms | 활성 p50 ms | 활성 p95 ms | 프레임 끝 ms | 활성 GT p95 ms | GPU p50 ms | GPU p95 ms | 로컬 GPU 메모리 MB |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| ArchRun5 | 기존 | 18.93 | 36.56 | 69.29 | 4.8 | 61.39 | 5.71 | 12.58 | 4446 |
| ArchRun4 | 서버 | 22.86 | 36.72 | 65.38 | 5.71 | 62.48 | 6.08 | 12.49 | 4509 |
| ArchRun3 | 서버+병렬 | 19.18 | 32.21 | 51.22 | 0.87 | 46.47 | 5.77 | 12.34 | 4437 |
| ArchRun8 | 서버+병렬 | 20.02 | 33.39 | 54.23 | 0.96 | 50.11 | 5.96 | 12.41 | 4408 |
| ArchRun6 | 비동기 스키닝 | 20.81 | 32.11 | 48.89 | 0.9 | 45.98 | 6.37 | 8.47 | 4628 |
| ArchRun7 | 비동기 스키닝 | 21.89 | 32.43 | 61.31 | 1.03 | 54.16 | 6.21 | 14.76 | 4838 |
| ArchRun9 | 가림 판정 | 16.65 | 33.96 | 55.22 | 1.07 | 48.55 | 5.59 | 12.7 | 4434 |
| ArchRun10 | 최종 기본값 | 18.73 | 32.35 | 53.09 | 0.83 | 52.46 | 6.02 | 12.47 | 4506 |

### 유지와 원복

- **1차 유지** · 5번과 10번에서 공격 진입 131.86→32.53ms, 최장 131.86→60.12ms, 단계 p95 43.51→38.24ms다. 서버만 바꾼 4번에서도 최장은 47.15ms였다. 가장 긴 지연이 뒤로 옮겨 갔으므로 진입만 보고 30Hz를 달성했다고 판단할 수 없다.
- **2차 유지** · 4번과 3·8번에서 활성 구간의 프레임 끝 갱신 중앙값이 5.71→0.87·0.96ms였다. 5번 대비 최종 활성 프레임 p95는 69.29→53.09ms였다. 서버에서 도착하는 갱신의 수와 시점도 달라진다. 모든 프레임이 33.33ms 안에 들어오지 못했다. GPU 메모리 최대치도 최종 실행에서 60MB 높았다.
- **3차 원복** · 비동기 스키닝은 3·8번에 비해 6·7번 모두 활성 GPU 중앙값과 메모리 최대치가 높았다. GPU p95도 8.47·14.76ms로 엇갈렸다. 가림 판정은 활성 GPU 중앙값이 5.59ms였지만 p95는 12.70ms였다. 공격 단계 전체 GPU p95는 5.19ms로 8번과 같았다. 두 설정과 전용 시험 옵션은 제거했다. UE 기본 GPU 스키닝과 장비 모드 0을 유지한다.
- **네트워크 미달** · 모든 실행에서 공격 시작과 해제는 각각 200건이었다. 기본 한도 100,000B/s와 패킷 상한 3을 유지했다. 5번의 추가 디코드 변화 0회 인원은 41명, 10번은 0명이었다. 모든 실행에서 원격 199명 전원이 한 번 이상 250ms를 초과했다. 수신 경과와 실제 패킷 지연을 구분한다. 대검 외 모든 직업과 스킬, 경사·이동 기반, 패킷 손실·강제 탐색, 실제 피해 대조와 장시간 분리 호스트 시험은 별도 검증이 필요하다.
- **검증** · 직접 UBT로 UE 5.9 Editor Development를 빌드했다. `ArchitectureA/PoseC.log`의 UE 자동화 40개와 분리 호스트 검증기의 합성 사례 33개가 통과했다. 설치본 소스에 기존 [엔진 패치](../../../Scripts/Maintenance/UE5.9-IrisServerConnections.patch)를 `git apply --check`로 대조했다. 설치 엔진을 수정하지 않았다. 128번째 실제 연결에는 확장된 소스 엔진 빌드가 필요하다.

## 12. 최적화 통합 점검

**유지한 변경** · 서버가 플레이어의 공격을 처리할 때 판정에 필요한 구간에서 본을 계산한다. 에디터 게임 월드는 프레임 끝 갱신을 병렬로 처리한다. 설치본의 한 전장 정원은 127명이다. 원격 이동 공백과 대검 1타의 실제 접점은 계속 확인해야 한다. 이번 변경에는 GPU 추가 이관이 없다.

### 중복과 수명 점검

| 점검 대상 | 처리와 근거 |
|---|---|
| 서버의 유휴 포즈 준비 | 10절의 다섯 쌍에서 공격 진입은 개선됐으나 화면·수신 결과가 일정하지 않았다. 메시별 대기 플래그, 월드별 준비 예산, 강제 갱신, 전용 콘솔 변수·실행 인자·시험을 제거했다. 과거 수치는 비교 이력으로 남긴다. |
| 서버의 실제 공격 | [판정 컴포넌트](../../../Source/Project_JCharacter/Private/Components/Project_JCombatHitValidationComponent.cpp#L298)가 생략 가능 여부를 결정한다. 플레이어 본체가 아니거나 시간·구간이 유효하지 않으면 허용하지 않는다. [메시](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L454)는 요청자 전원의 조건을 확인한다. 별도 포즈 요청이 있으면 본 계산을 유지하고 알림 중 공격 종료·교체가 가능해 틱 뒤 요청을 다시 확인한다. |
| 관찰과 판정 | [자동화](../../../Source/Project_JCharacter/Private/Tests/Project_JComponentOwnershipTests.cpp#L374)는 전체 평가 대조군과 몽타주 시각, 타격 직전부터 직후까지의 소켓 방향·끝점과 오른손을 비교한다. 긴 틱, 다른 메시, 공격 종료 후 권한과 정책 복귀도 검사한다. 대검 본체 시험은 최초 재생 이후 한 번이라도 본이 갱신됐는지 보던 조건을 타격 진입 틱의 갱신 검사로 좁혔다. |
| 복제·관심 영역 | [접속 제한](../../../Source/Project_J/Network/Project_JIpNetDriver.h)에서 기존 Iris 저장 공간과 게임 정원을 구분한다. 밀집 시 선형 순회와 분산 시 공간 인덱스는 동일한 후보 판정으로 연결된다. 타격 효과의 선택 수신과 필수 전투 판정을 분리한다. 폐기한 전송 실험의 공개 헤더는 함수 선언만 남고 구현·호출·반영 등록이 없어 제거했다. |
| 시각 자산·군중 | 공유 로드는 경로별로 묶고 해제는 소비자별로 유지한다. 마지막 소비자가 사라져도 이미 시작된 비동기 로드는 완료·만료까지 예산에 포함한다. 장비 시험은 기본값 0을 유지한다. 공격 포즈 공유는 제거했다. [기존 시험](ProjectJ_Crowd_Attack_Pose_2026-12-13.md)은 당시 커밋에서 재현한다. |
| 지역·온라인 | 현재 배포 단위는 SQL 036까지의 순차 적용, 같은 버전의 Nakama 모듈·서버·클라이언트·플러그인이다. [경계 이전과 복구](../../../Infra/deploy/agones/region-routing.md)에서는 예약·소유권 전환·실패 복구의 역할을 유지한다. 이전 마이그레이션은 신규 설치와 순차 갱신에서 필요하다. |
| 측정 결함 | [서버 공격 표식](../../../Scripts/Validation/Summarize-MoverCrowd.py#L621)이 중간 프레임에서 빠지면 두 틱이 긴 간격 하나로 합쳐졌다. 표식이 연속되지 않거나 중복·손상·역순이면 집계를 중단한다. 원격 포즈를 검증할 때 캡처 제외 후 동시 재생·생략·몽타주 진행 표본 수도 결과에 남긴다. CSV 행 자체가 통째로 소실됐거나 양 끝 표식이 사라졌는지는 이 검사만으로 판별할 수 없다. |

### 재검증

UE 5.9 Win64 Development Editor 직접 빌드 후 `ArchitectureA/ReviewA.log` 39개와 `ReviewB.log` 116개가 통과했다. 같은 경로를 한 번만 세면 **134개**다. 비동기 표적 벤치마크의 입력 크기 세 가지는 독립 사례다. 두 실행에서 타격 비교 10회, 생략 18틱, 최대 위치 차이 0.000000cm와 오른손 이동 293.9174cm를 확인했다. 끝점 이동은 두 경로 모두 0cm다. 소켓과 전투 데이터는 유지했다.

측정 도구 시험 60개와 분리 호스트 검증기 모의 사례 33개가 통과했다. PGlite의 빈 DB에서 마이그레이션과 Nakama 모듈을 이용해 경계·지역 이전, 취소·만료, 파티, 거래·보상 중복 방지와 재시작 후 재전송을 검사했다. 실제 PostgreSQL 서비스와 Nakama, Linux 패키지, K3s를 함께 배포한 결과는 아니다.

```powershell
python -B -m unittest Scripts.Tests.test_mover_audit_tools Scripts.Tests.test_mover_crowd_evidence
pwsh -NoProfile -File Scripts/Validation/Test-SplitHostCohort.ps1
node Infra/scripts/check-region-boundary.mjs $pgliteModuleEntry
node Infra/scripts/check-mmo-commands.mjs $pgliteModuleEntry $freshDatabase
node Scripts/Validation/Validate-DocLinks.mjs
```

`$pgliteModuleEntry`는 설치된 PGlite 진입 파일이고 `$freshDatabase`는 사용하지 않은 시험 DB 경로다. 전투는 11절 명령에서 실행명과 포트만 바꿨다. 서버 진입·최장은 단계 전체의 표식 간격이다. 화면은 캡처를 제외하고 원격 공격이 한 명 이상 보인 프레임이다. 이동은 개인별 최대 수신 경과의 p95다. 모든 시간 단위는 ms다.

| 실행 | 서버 진입 | 최장 | 서버 p95 | 활성 화면 p95 | 프레임 끝 갱신 중앙값 | 이동 p95 | 재생 중 추가 디코드 0회 |
|---|---:|---:|---:|---:|---:|---:|---:|
| ArchRun5 · 기존 대조 | 131.86 | 131.86 | 43.51 | 69.29 | 4.80 | 798.64 | 41 |
| ArchRun10 · 정리 전 | 32.53 | 60.12 | 38.24 | 53.09 | 0.83 | 728.43 | 0 |
| ArchReview11 · 경로 검색 동시 실행 | 34.18 | 71.33 | 44.08 | 68.23 | 1.11 | 871.41 | 25 |
| ArchReview12 · 경로 검색 종료 후 | 30.56 | 83.24 | 44.70 | 67.18 | 1.26 | 825.40 | 18 |
| ArchReview14 · 두 최적화 해제 | 156.54 | 156.54 | 41.57 | 74.48 | 4.66 | 826.03 | 57 |

**12와 14의 적용 차이** · 14에만 `-ServerMeleeWindow 0 -RenderedParallelUpdates 0`을 추가했다. 기록된 51개 바이너리의 SHA-256이 일치했다. 두 실행 사이에 변경된 추적 파일은 플러그인 설명 두 개, 구현 없이 남은 헤더 삭제, 실행기 진단 추가다. 각 실행에서 공격 시작·해제는 각각 200건이었다. 기본 경로에서 본 평가를 대신해 몽타주 시간만 요청한 횟수는 3,400회, 해제 시 0회였다.

**판정** · 14와 비교해 12의 진입 간격은 80.5%, 활성 화면 p95는 9.8% 줄었다. 서버 단계 p95는 3.13ms 증가했다. 활성 프레임은 각각 29개와 28개다. 캡처 제외 후 대기까지 포함한 공격 단계 전체 화면 p95는 22.44→31.94ms로 늘었다. 12는 10의 활성 화면 p95를 재현하지 못했다. 11에서 도구 위치 검색이 동시에 실행됐고, 검색 종료 후에도 편차가 남았다. 실행 간 차이를 단일 원인에 귀속하지 않는다. 기존 교차 시험과 이번 대조에서 확인한 공격 진입과 프레임 끝 갱신 개선에 한해 두 설정을 유지한다. 전체 서버 틱이나 화면, 원격 이동 안정성이 개선됐다는 결론은 보류한다.

**제외와 남은 확인** · `ArchReview13`은 전원 동시 재생 4프레임 중 캡처와 직후 두 프레임을 제외하면 포즈 생략 증거가 없어 기각했다. 기준은 동일하게 유지했고 14의 유효 동시 재생 5프레임 중 4개에서 생략과 몽타주 진행을 확인했다. 11·12·14 모두 원격 199명이 각자 한 번 이상 250ms를 초과했다. 다음 확인 대상은 연결별 쓰기와 디코드 간격, 대검 1타의 화면과 실제 판정 범위다. 정원 확대와 GPU 이관은 이번 점검 범위에서 제외했다. 서버 NullRHI 로그의 머티리얼 표현식 누락 경고는 10과 12 모두 121건이었다. 12의 렌더링 관찰 클라이언트에서는 같은 경고가 없었다. 머티리얼 에셋 저장과 패키지 검증은 수행하지 않았다.

[검증 절차](../Planning/ProjectJ_MMO_Validation_2026-12-12.md) · [후속 계획](../Planning/ProjectJ_MMO_Dense_Combat_2026-12-13.md#L282) · [플러그인 호환 조건](../../../Plugins/NetworkPrediction/PROJECT_J_PATCH.md)

## 13. 공격 슬롯 공유 제거

**결정** · [기존 비교](ProjectJ_Crowd_Attack_Pose_2026-12-13.md)에서 슬롯 공유를 켜면 중앙값은 40.63→39.15ms로 줄었지만 33.33ms 초과 비율은 15/18→16/17로 높아졌다. 공유가 꺼진 기본 설정에서도 메시 갱신과 애니메이션 프록시가 실험 설정을 조회했다. 기존 커밋으로 조건을 재현할 수 있어 현재 실행 경로에서는 실험을 제거했다.

- **제거** · 월드별 포즈 캐시와 허용 목록, 메시별 평가 참조, 프록시의 캡처와 워커의 슬롯 재사용 분기, 실험 전용 비교 시험, 실행 인자와 CSV 열 10개를 제거했다. 장비 서브시스템은 공격 슬롯을 소유하지 않는다.
- **유지** · [UAF 슬롯 계산](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNode_UAFSequenceSample.cpp)은 공유 실험 직전 구현과 일치한다. 캐릭터별 몽타주·시퀀서·후처리, 원격 한 프레임 유지와 시간 진행, GPU 장비 표시와 CPU 복귀는 별도 경로다. 서버의 [라이브 판정 구간](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L454)과 [에디터 게임 월드 병렬 갱신](../../../Config/DefaultEngine.ini#L343)은 계속 기본 적용한다. 장비 모드 기본값은 0이다.
- **재현** · [현행 측정 도구](../../../Scripts/Validation/Measure-Network.ps1)에는 `-RenderedCrowdAttackPose`를 전달하지 않는다. [이전 커밋](https://github.com/dpqksr5501/Project_J/tree/db318426f59143c580914e5e5cd37ede7f7f4499)에서 만든 자료는 [집계기](../../../Scripts/Validation/Summarize-MoverCrowd.py#L490)에서 계속 검증한다. 기존 `SharedSlotOnly09`의 재사용 619회와 `SharedSlotShadow10`의 비교 651회를 재확인했다.
- **검증** · UE 5.9 Win64 Development Editor 직접 빌드와 `ArchitectureA/RetirePoseA.log`의 자동화 39개가 통과했다. 타격 구간 대조 10개 표본에서 최대 위치 차이는 0.000000cm이고 18틱의 본 평가를 생략했다. 메시 공간에서 끝점이 정지하는 문제는 그대로다. 현행 CSV와 이전 실험 기록을 구분하는 시험을 포함해 관찰 자료 시험 19개가 통과했다.

**정리 후 실전 장면 재실행** · 11절 명령에 실행명 `RetirePose15`, 포트 18215를 사용했다. 전용 서버와 클라이언트 2개, AI 198명으로 공격 진입·종료 각각 200건을 확인했다. 3,183행이 모두 107열이고 이전 형식과 비교해 실험 열 10개만 빠졌다. 캡처 제외 후 전원 동시 재생 11프레임 중 9개에서 원격 포즈 생략과 시간 진행을 관찰했다. 서버 본 평가 생략은 3,400회였다.

서버 진입 33.19ms, 최장 68.23ms, 단계 p95 40.56ms, 활성 화면 p95 59.33ms, 프레임 끝 갱신 중앙값 1.15ms였다. 원격 199명 모두 추가 디코드가 있었으나 각자 한 번 이상 250ms가 넘었다. 개인별 최대 수신 경과 p95는 741.85ms였다. 단일 실행으로 삭제 자체의 성능 효과를 판단하지 않는다. 새 패키지·분리 호스트·200명 실접속은 이 결과에 포함하지 않는다.
