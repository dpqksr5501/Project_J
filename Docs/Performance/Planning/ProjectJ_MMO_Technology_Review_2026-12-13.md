# MMO 최적화 기술 검토와 실험 우선순위

2026-12-13 · Project J `b481d17b` + 로컬 변경 · Windows UE 5.9.0 CL 61469031 · [실측과 30개 과제](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md) · [감사 원문](ProjectJ_MMO_Redesign_Audit_2026-12-13.md)

**머신러닝은 클라이언트·서버·운영 계획에서 제외한다.** [단일 전장 200~256명 설계](ProjectJ_MMO_Dense_Combat_2026-12-13.md)에 127명 접속 제한의 원인과 서버·전송·화면 예산을 정리했다. 서버는 실제 연결 수와 권위 판정을, 클라이언트는 공격 초반 게임 스레드가 직접 처리한 일과 기다린 일을 분리한다. 종료 부근에는 화면 캡처가 겹치므로 이 영향을 먼저 확인한다. [롤백 후 실행 순서](ProjectJ_MMO_Dense_Combat_2026-12-13.md#L282)에 따라 서버 공격 틱과 수신 지연을 같은 사건에서 추적한다. 채택 여부는 [최종 대조와 회귀 결과](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#12-최적화-통합-점검)를 따른다.

| 이번 결정 | 근거 | 다음 행동 |
|---|---|---|
| 우선 조사 | 첫 동시 3행은 다섯 실행에서 각각 3/3이 33.33ms 초과다. 캡처 요청 전에도 발생한다. | 같은 설정의 반복군과 작업 추적군을 분리한다. 첫 대기자, 직렬 갱신, 후처리, 프레임 끝 작업 중 반복해서 지연을 결정하는 구간을 고른다. |
| 기본값 유지 | 슬롯 공유가 주로 작동한 곳은 공격 중간이다. 장비 실험에서 몸체 진행은 0회였다. | 공격 슬롯 공유 경로는 제거하고 GPU 장비만 기본값 0으로 둔다. 동일 시험의 무조건 반복과 두 기능의 조합 시험을 기본 일정에서 뺀다. |
| 조건부 비교 | 시각적 포즈를 유지해도 그래프 갱신이 필요할 수 있다. 부위별 렌더 제출 비용도 남는다. | 측정으로 확인된 비용에 맞춰 포즈 갱신, 장비 제출, 비전투 주민 표시 중 한 경로만 비교한다. |
| 제외 | 전 플레이어 Mass 전환과 자동 영역 재분할은 현재 근거로 이득을 판단하기 어렵다. | 한 전장에 독립 플레이어가 모여 실제로 싸우는 시험을 우선한다. |

여기서 제외는 **후속 실행 계획**에 적용한다. 기존 NPC 판단과 경로 탐색, 비교용 모드, 테스트, 원문과 과거 관측은 유지한다. 이번 조사는 기존 원자료 재집계, 설치 엔진 및 프로젝트 소스 대조, 공개 문헌 검토다. 검토 이후의 변경과 성능 관측은 [1차 구현과 실행 결과](ProjectJ_MMO_Dense_Combat_2026-12-13.md#L193)에 정리한다.

## 1. 한 전장에서 따로 검증할 네 가지 한도

[기존 시험의 인원과 송신량](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#L145)을 출발점으로 삼는다. 아래 수치는 비교를 시작하기 위한 가정이다.

| 구분 | 확인한 제약 | 다음 비교 |
|---|---|---|
| 접속 | 현재 Iris 128칸 중 ID 0이 예약되어 127명까지 받는다. | [소스 엔진의 생성 지점과 정원 분리](ProjectJ_MMO_Dense_Combat_2026-12-13.md#L13)를 검토한다. 전용 서버만 288칸을 시험하며 실제 정원은 별도 제한한다. |
| 서버 | 2연결에서도 공격 중 캐릭터 상태 복제와 애니메이션이 모두 게임 스레드 시간을 쓴다. | [유형별 쓰기와 서버 시간 재집계](ProjectJ_MMO_Dense_Combat_2026-12-13.md#L33)에 따라 상태 복사, 소켓 전송과 포즈를 분리한다. |
| 전송 | 같은 길드·파티는 일반 군중 상한에서 제외된다. 공격·취소가 겹치면 평균 송신량이 낮아도 경고가 밀릴 수 있다. | [연결별 전송 예산과 동시 시전 계산](ProjectJ_MMO_Dense_Combat_2026-12-13.md#L87)에서 실제 사용 가능한 패킷과 기술별 마감을 확인한다. |
| 화면 | 전원 표시, 실시간 표적 선택, 본 갱신은 각각 다른 비용을 쓴다. | [필수 수신과 표시 계약](ProjectJ_MMO_Dense_Combat_2026-12-13.md#L60)에 따라 위험·조작·충돌을 우선하고 일반 원격의 위치와 포즈 평가를 분산한다. |

전체 전투에서 실제 피해·중단·사망·보상 결과가 유지돼야 한다. 서버 판정과 기존 소유자 입력 예측은 보존한다.

## 2. 캡처 전후와 슬롯 공유를 다시 나눠 본 결과

[기준 보고서의 원본 지문과 조건](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#L31)을 그대로 썼다. 같은 PC의 연결 2개, 화면에 표시된 캐릭터 200명, 전원 표시·효과 품질 1·무음·에디터 Development다. 표의 값은 각 실행 안에서 계산한 `frame_delta_ms` 중앙값이다. 실행끼리 합쳐 성능 개선율을 계산하지 않는다.

| 실행 · 슬롯/장비 | 기존 동시 구간 ms | 캡처 전 동시 구간 ms | 캡처 전 33.33ms 초과 | 첫 3행 ms | 이후 캡처 직전까지 ms | 동시 구간 이탈 직후 3행 ms |
|---|---:|---:|---:|---:|---:|---:|
| SharedSlotBase08 · 0/0 | 40.63 | 37.65 | 13/16 | 56.44 | 35.03 | 72.85 |
| MMOAuditBase01 · 0/0 | 44.44 | 42.77 | 15/15 | 60.20 | 41.92 | 68.42 |
| SharedSlotShadow10 · 1/0 | 40.45 | 40.19 | 15/15 | 63.82 | 38.62 | 61.40 |
| SharedSlotOnly09 · 2/0 | 39.15 | 37.21 | 14/15 | 75.70 | 36.55 | 65.82 |
| SharedSlotHybrid07 · 2/3 | 47.54 | 47.21 | 14/14 | 63.83 | 44.00 | 61.20 |

**재집계 방법** · 각 `Saved/Validation/GroupD_20260910/<실행명>/Client1/Rendered/frames.csv`를 원래 순서로 읽는다. `phase=5`에서 `montages=rendered_actors=200`인 연속 구간을 찾는다. [기존 집계](../../../Scripts/Validation/Summarize-MoverCrowd.py#L397)는 캡처 요청 행 C와 C+1, C+2를 제외한다. C+n은 요청 이후 n번째 관찰 행이다. 새 비교는 C 이전까지만 남겨 첫 3행과 나머지를 나눈다. 마지막 열은 원래 연속 구간의 마지막 행 바로 뒤 3행이다. 첫 3행은 전원의 몽타주가 겹치기 시작한 시점이며 각자의 공격 시작이나 타격 시점과 다르다. 이탈 뒤에도 Only09는 몽타주가 198→180→55개 남았다.

- **캡처 전에도 목표 미달.** 두 기본군은 캡처 전 중앙값이 5.12ms 차이 난다. Base08과 Only09의 차이는 같은 절단 기준에서 0.44ms다. 기본값을 바꿀 근거가 약하다. 이 비교는 관측 창을 바꾼 민감도 분석이며 캡처를 끈 실험은 남아 있다.
- **캐시가 작동한 시점.** Only09의 기존 동시 표본에서 `pose_hits` 합계 619회 중 첫 3행 25회, 이후 C 직전 594회(96.0%), C+3부터 동시 구간 끝까지 0회다. [당시 슬롯 공유](https://github.com/dpqksr5501/Project_J/blob/db318426f59143c580914e5e5cd37ede7f7f4499/Source/Project_JCharacter/Private/Animation/Project_JCrowdAttackPose.cpp#L215)는 재생 가중치, 단일 슬롯, 동기화, 클립·본 배치와 정확한 시각을 검사한다. 전환 구간의 효과를 중간 구간 적중 수로 추산할 수 없다.
- **캡처에 맞춰 반복되는 지연.** 각 실행의 2~6단계에서 캡처 요청은 단계당 한 번이었다. C+2의 프레임 시간은 대기 441.01~467.39ms, 이동 102.89~125.04ms, 점프 104.29~134.30ms, 공격 130.88~148.68ms, 복귀 94.77~118.47ms였다. 공격 C+1에서 포즈 유지가 59~77개였으나 C+2와 C+3은 매번 유지 0개, 이동 평가 완료 200개였다. **C+3은 기존 통계에 들어간다.** 해당 행의 공격 구간 프레임 시간은 55.87~66.09ms였다. 추가 행을 임의로 버려 해결하지 않는다.
- **확인할 가설.** [단계 시각](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L662)의 C+2 증가량도 공격에서 약 131~149ms였다. [원격 포즈 예산](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L229)은 월드 델타가 1/12초를 넘으면 적용되지 않는다. [시계 전용 갱신](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L248)은 별도로 TickPose 델타 1/15초 상한을 둔다. [다음 프레임 허용](../../../Source/Project_JCharacter/Private/System/Project_JCharacterAnimationBudgetSubsystem.cpp#L403)과 직전 평가 조건까지 겹치면 지연의 여파가 남을 수 있다. [관찰기](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L993)의 행과 메시 틱은 경계가 다를 수 있다. 월드·컴포넌트 델타, 실제 거부 사유와 몽타주 종료를 연결하기 전에는 원인을 확정하거나 상한을 완화하지 않는다.

### 클라이언트 측 비교

1. **현재 설정에서 재현과 추적을 분리한다.** [기준 명령](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#L142)의 실행명과 포트를 새로 지정한다. 성능군과 별개로 `-NoTrace`를 유지한 채 [`-RenderedClientTrace`](../../../Scripts/Validation/Measure-Network.ps1#L322)를 추가하면 관찰자에 CPU·프레임·북마크·작업 추적이 켜진다. [Task Graph Insights](https://dev.epicgames.com/documentation/unreal-engine/task-graph-insights-in-unreal-engine-5)에서 첫 대기 구간과 끝을 결정한 선행 작업을 연결하고, 대기 없이 직렬 실행한 시간도 기록한다. 작업 이름·호출자가 안 보이면 미확정으로 둔다.
2. **캡처 비용을 분리한다.** [관찰기](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.cpp#L1128)는 C에 이동 모드 점검과 화면 요청을 함께 수행한다. 다섯 `Client1-effective-arguments.json`에 NPCCombatCount 지정이 없고 [기본값은 0](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.h#L295)이다. [일반 화면 요청](../../../Source/Project_J/Testing/Project_JRenderedCrowdFixture.Capture.cpp#L46)을 쓰므로 NPC용 비동기 PNG 저장 결과를 적용하지 않는다. 향후 시험에서 같은 시점의 이동 점검은 남기고 화면 요청만 끈 군을 기존 군과 짝짓는다. 필요하면 이동 점검만 별도로 분리한다. 화면 품질은 캡처군에서 계속 검증한다. 현행 실행기의 단순 옵션만으로 이 대조가 완성되지는 않는다.
3. **시계 전용 경로의 실제 차이를 잰다.** 동일 실행 조건에 `-RenderedRemotePosePopulation 32 -RenderedHoldPose`를 명시한 군과 여기에 `-RenderedMontageClock`만 추가한 군을 비교한다. [옵션 처리](../../../Scripts/Validation/Measure-Network.ps1#L164)와 [전달값](../../../Scripts/Validation/Measure-Network.ps1#L416)에 따라 유지 모드가 각각 1·2다. 먼저 명시적 2와 [기존 프로필](../../../Config/DefaultScalability.ini#L156)의 유효 값·대상 수를 대조한다. 현재 [검증기](../../../Scripts/Validation/Measure-Network.ps1#L1163)의 성공만으로 구간별 이득을 판단하지 않는다.
4. **원인별로 다음 실험을 하나만 고른다.** 설치 엔진 `Engine/Source/Runtime/Engine/Private/Components/SkeletalMeshComponent.cpp`의 천 대기 2773행, 병렬 평가 처리 4999~5035행, 후처리 3192행을 추적과 대조한다. `GameViewportClient.cpp` 2364~2554행에서는 화면 읽기·저장 경로를 확인한다. [UE 작업 대기](https://dev.epicgames.com/documentation/en-us/unreal-engine/tasks-system-references-in-unreal-engine) 중 대기 스레드가 작업도 실행할 수 있으므로, 워커 합산 시간이나 대기 범위 전체를 절감량으로 잡지 않는다. [AMD의 측정 지침](https://gpuopen.com/learn/unreal-engine-performance-guide/)에 따라 최종 확인은 동일 하드웨어의 지원 패키지에서 한다.

## 3. 클라이언트 기술 선택

### CPU·애니메이션·전투

| 대상 | 조사에서 가져올 원리 | 적용 기준과 중단 조건 |
|---|---|---|
| A1·A2·A4 · 갱신과 대기 | [Epic 애니메이션 최적화](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-optimization-in-unreal-engine)의 스레드 안전 갱신과 [예산 할당기](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-budget-allocator-in-unreal-engine)의 GT 시간 예산을 구분한다. [공통 입력](../../../Source/Project_JCharacter/Private/Animation/Project_JCharacterAnimInstance.cpp#L273)과 [플레이어 갱신](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp#L547)에서 같은 이동 입력을 공유한다. [2차 클라이언트 구현과 GPU 장비 비교](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#L175)에서 실제 대기와 직렬 비용을 구분했다. | 직렬 갱신이 크면 같은 갱신 안의 값 재사용부터 비교한다. 첫 대기가 크면 그 직전 의존성을 먼저 본다. [궤적 준비](../../../Source/Project_JCharacter/Private/Animation/Project_JPreparedAnimTrajectory.cpp#L87)의 워프·동기 소비, 빙의 교체, 첫 복귀 자세에 차이가 나면 중단한다. 두 번째 예산 관리자는 추가하지 않는다. |
| A2·A3 · 캐시와 SIMD | [ozz-animation 0.16.0, 6cbdc79, MIT](https://raw.githubusercontent.com/guillaumeblanc/ozz-animation/0.16.0/src/animation/runtime/sampling_job.cc)은 `Context::Step`에서 애니메이션이 바뀌면 캐시를 무효화하고 `UpdateCache`에서 큰 시간 이동 때 키 탐색 위치를 다시 잡는다. [ACL v2.1.0, MIT](https://raw.githubusercontent.com/nfrechette/acl/v2.1.0/includes/acl/decompression/decompress.h)은 `seek`와 트랙 복호화를 구분한다. | 당시 Project J의 [프레임별 슬롯 캐시](https://github.com/dpqksr5501/Project_J/blob/db318426f59143c580914e5e5cd37ede7f7f4499/Source/Project_JCharacter/Private/Animation/Project_JCrowdAttackPose.cpp#L238)는 정확한 몽타주 시각과 델타·LOD·본 배치를 검사하고 64개로 제한한다. 시계열 키 탐색과 캐릭터 간 포즈 공유의 적중 수를 따로 센다. 디코드가 지연을 결정할 때만 같은 필드를 연속 배치해 묶음 처리하고 SIMD의 효과를 비교한다. 캐시 확대·시간 양자화·외부 런타임 교체는 제외한다. |
| A3·C1~C3 · 판정과 전투 이벤트 | [Epic Animation Sharing](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-sharing-plugin-in-unreal-engine)은 상태에 따라 평가 결과를 공유한다. 전용 서버의 [궤적·소켓 검사](../../../Source/Project_JCharacter/Private/Components/Project_JCombatHitValidationComponent.cpp#L360), 소유자의 예측, 원격의 표시 요청은 각각 수명이 다르다. | 원격 표시에서만 동일 입력을 비교한다. 공격 비용·쿨다운·예측 키·타격 창·중단·사망의 결과 차이는 0건이어야 한다. [광역 상위 대상 선택](../../../Source/Project_JCharacter/Private/Components/Project_JCombatHitValidationComponent.cpp#L1720)은 이미 조건부 힙을 사용한다. 재구현과 접촉·휘두르기 단위 중복 제거의 통합을 뺀다. |
| C4·G3 · 투사체와 NPC | [MassEntity](https://dev.epicgames.com/documentation/unreal-engine/overview-of-mass-entity-in-unreal-engine)는 같은 구성의 데이터를 청크에 모으고 구성 변경을 일괄 처리한다. [투사체 적분](../../../Source/Project_JCharacter/Private/Combat/Project_JProjectileManagerSubsystem.cpp#L212)과 [NPC 판단](../../../Source/Project_JCharacter/Public/System/Project_JNPCDecisionSubsystem.h#L69)은 서로 다른 수명과 기한을 갖는다. | 연속 값 계산이 비쌀 때만 묶음 크기별 처리량·메모리·최대 지연을 잰다. 충돌·결과 반영이 지배하면 수치 적분 벡터화는 중단한다. 늦은 결과는 대상과 소유권을 재확인하고 취소·재빙의·종료 뒤 적용은 0건이어야 한다. NPC 기아는 평균보다 최장 대기와 기한 초과로 본다. |

### 렌더링·군중·천

- **G1·A5부터 확인한다.** [모듈형 캐릭터 문서](https://dev.epicgames.com/documentation/en-us/unreal-engine/working-with-modular-characters-in-unreal-engine)에 따르면 Leader Pose를 써도 부위별 렌더 비용이 남는다. [Skin Cache](https://dev.epicgames.com/documentation/en-us/unreal-engine/skeletal-mesh-rendering-paths-in-unreal-engine)는 변형된 정점 버퍼를 다룬다. CPU 애니메이션 평가·부위별 바운드 재계산·렌더 제출·GPU 스키닝을 따로 잰다. 2,000개 모듈 수를 드로 콜 수로 환산하지 않는다. [공유 바운드](../../../Source/Project_JCharacter/Private/Components/Project_JModularMeshComponent.cpp#L153)는 장비 교체·텔레포트·재가시화 때 잘림과 그림자까지 통과한 조합만 후보로 둔다.
- **슬롯 캐시와 GPU 캐시를 구별한다.** Lister·Laycock·Day의 [Eurographics 2009 논문](https://diglib.eg.org/server/api/core/bitstreams/c66ca1da-10ec-4743-99fa-0dd66f434919/content#page=3)은 Core 2 Duo 2.4GHz·GeForce 8800 GTX에서 1만 캐릭터의 변형 메시 캐시 크기를 비교했다. [NVIDIA GPU Gems 3, 2장](https://developer.nvidia.com/gpugems/gpugems3/part-i-geometry/chapter-2-animated-crowd-rendering)은 애니메이션 텍스처와 인스턴스별 선택을 쓴다. 두 사례에서 가져올 지표는 서로 다른 외형·위상 수, 캐시 적중, 메모리 상한, 제출 횟수다. 과거 FPS나 같은 클립을 쓴 장면을 현재 목표로 환산하지 않는다.
- **G2는 비전투 주민부터 조건부로 검토한다.** [UE 5.9 릴리스 노트](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-5-9-release-notes)의 Mass Animation and Movement는 실험 기능이다. 설치본 `Engine/Plugins/Runtime/MassGameplay/Source/MassRepresentation/Private/MassRepresentationAnimationProcessor.cpp` 32~33·69~74·93~100행에서 SkinnedMeshInstance와 선택적 BlendSpace·수동 레이어의 전달을 확인했다. [주민 표시](../../../Source/Project_JCharacter/Private/Mass/Project_JAmbientCrowdSubsystem.cpp#L71)에서 호환 주민 한 종류만 비교한다. [빌드 조건](../../../Source/Project_JCharacter/Project_JCharacter.Build.cs#L57)상 이 표시 경로의 결과는 전용 Server 타깃에 적용할 수 없다.
- **플레이어 몸체는 보류한다.** [현행 몸체 진행](../../../Source/Project_JCharacter/Private/Mass/Project_JPlayerGPUOutfitSubsystem.cpp#L646)은 후처리 인스턴스와 루트 모션 등을 검사한다. 200명 모두 후처리를 사용한 현재 외형에서는 GPU 몸체 시험을 반복하지 않는다. 다른 외형에서 허용되는 몸체가 실제 진행되고 CPU 평가가 줄 때만 품질·틱 그룹을 일치시켜 재개한다. [RDG](https://dev.epicgames.com/documentation/unreal-engine/render-dependency-graph-in-unreal-engine)의 버퍼 수명·동기화, 이전 프레임 속도, 손발·장비 접점과 원래 표현 복귀를 함께 검증한다.
- **외부 플러그인은 도입하지 않는다.** [TurboSequence UE_5.8, ba34c75](https://github.com/LukasFratzl/TurboSequence/releases/tag/UE_5.8)의 [플러그인 선언](https://raw.githubusercontent.com/LukasFratzl/TurboSequence/UE_5.8/TurboSequence_Lf.uplugin)에 Niagara·NiagaraNanite 의존성이 있고 [해당 태그 라이선스](https://raw.githubusercontent.com/LukasFratzl/TurboSequence/UE_5.8/LICENSE)는 MIT다. 이 태그의 5.9 패키지 호환성과 현재 UAF·후처리 출력 동등성은 미검증이다. [CD PROJEKT RED의 2025년 기술 시연](https://press.cdprojektred.com/en/news/1778/cd-projekt-red-and-epic-games-present-the-witcher-4-unreal-engine-5-tech-demo-at-the-state-of-unreal-2025)과 [Epic의 5.8 군중 샘플 소개](https://www.unrealengine.com/news/unreal-engine-5-8-is-now-available)는 시각적 군중의 참고 사례다. 서버 권위와 200명 동시 공격에 대한 증거로 쓰지 않는다.

### 표시·월드·첫 사용

| 대상 | 남길 시험 | 생략할 작업 |
|---|---|---|
| V1~V3 | [Epic의 Lyra·Niagara 사례](https://dev.epicgames.com/documentation/en-us/unreal-engine/niagara-systems-as-a-service)처럼 공간별로 반복 장식을 묶는다. [기존 채널](../../../Source/Project_J/Audio/Project_JGameplayCue_BudgetedImpact.cpp#L26)과 메시 배치를 한 번에 하나씩 시험한다. 실제 효과가 켜진 품질에서 요청→쓰기→리스너→입자→첫 표시를 구분하고 취소·늦은 로드·사망 뒤 잔류를 확인한다. | 품질 1에서 꺼진 선택 효과를 성능 개선으로 계산하지 않는다. 보스 경고와 로컬 반응을 장식과 함께 제한하지 않는다. |
| V4 | [프로젝트의 경고 그룹 상한 8](../../../Source/Project_J/Audio/Project_JAudioBudgetSubsystem.cpp#L80)에서 7·8·9번째 요청과 전체 상한을 각각 시험한다. [Sound Concurrency](https://dev.epicgames.com/documentation/en-us/unreal-engine/sound-concurrency-reference-guide)는 무음인 활성 컴포넌트도 셀 수 있다. 승인·가상화·실제 청취를 분리한다. | 무음 시험의 승인 수로 출력 품질이나 적정 상한을 결정하지 않는다. |
| W1·W2 | [World Partition](https://dev.epicgames.com/documentation/en-us/unreal-engine/world-partition-in-unreal-engine)의 목적지 셀 완료, [프로젝트 도착 준비](../../../Source/Project_J/World/Project_JWorldStreamingComponent.cpp#L686), 충돌, 첫 화면을 별도로 관찰한다. 왕복 후 에셋 임대·미결 로드·메모리가 회복되는지 본다. | 일시 미완료 5/626만으로 선로딩 범위를 키우지 않는다. [증분 GC](https://dev.epicgames.com/documentation/en-us/unreal-engine/incremental-garbage-collection-in-unreal-engine)는 참조 추적과 워커 접근 전제 및 실제 정지 원인이 확인되기 전에는 변경하지 않는다. |
| W3~W5 | [PSO 검증](https://dev.epicgames.com/documentation/unreal-engine/pso-precaching-for-unreal-engine)은 누락·완료 지연·미추적을 분리한다. 최초 스킬·의상·드롭 조합의 콜드/웜 프레임과 연결한다. [UMG 무효화](https://dev.epicgames.com/documentation/en-us/unreal-engine/optimization-guidelines-for-umg-in-unreal-engine)는 정적인 영역과 계속 변하는 상태 행을 나눠 재빙의·던전 왕복에서 확인한다. | [이미 켜진 PSO 사전 캐시](../../../Config/DefaultEngine.ini#L365)를 새 과제로 잡거나 모든 위젯에 캐시를 일괄 적용하지 않는다. |

## 4. 네트워크와 서버 설계

### A6·S4 · 연결별로 보내는 대상과 실제 수신

- [Iris 필터](https://dev.epicgames.com/documentation/en-us/unreal-engine/iris-filtering-in-unreal-engine)는 연결별 전송 대상, [우선순위](https://dev.epicgames.com/documentation/en-us/unreal-engine/iris-prioritization-in-unreal-engine)는 한정된 대역폭에서의 전송 순서를 다룬다. [Guild Wars 2 WvW](https://www.guildwars2.com/en/news/world-vs-worldthe-end-of-culling/)는 모델로 보여 줄 인원과 고품질 모델 수를 따로 조절했다. Project J도 **전송 허용 → 실제 수신 → 모델 표시 → 세부 품질**을 별도 집합으로 기록한다. 경고·교전·파티·관전 예외와 소유자 전용 필드는 먼저 검증한다.
- [전원 표시 실행](../../../Scripts/Validation/Measure-Network.ps1#L343)은 일반 상한을 0으로 덮어쓴다. 별도 일반 관심 영역(AOI) 시험에서는 [기본 60과 실제 적용값](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp#L336)을 구분한다. 유효 상한 직전·동일·직후의 비면제 후보에 표적 교체와 재진입을 넣고 Pawn·장비·PlayerState의 수신 집합과 최장 공백을 연결한다. 표시 200명 검사를 그대로 일반 AOI의 합격 조건으로 쓰지 않는다.
- [Mover 5.9 이행 문서](https://dev.epicgames.com/documentation/unreal-engine/upgrade-to-mover-plugin-5-9-in-unreal-engine)는 5.8과 네트워크 데이터 형식이 달라졌다고 명시한다. 설치본과 프로젝트의 `MoverDataModelTypes.cpp`는 줄 단위 비교에서 머리말 주석만 달랐다. [MoverComponent](../../../Plugins/Mover/Source/Mover/Private/MoverComponent.cpp#L2668)에는 프로젝트 궤적 처리, [NetworkPrediction 직렬화기](../../../Plugins/NetworkPrediction/Source/NetworkPrediction/Private/NetworkPredictionNetSerializers.cpp#L555)에는 별도 차분 모드가 있다. 엔진 버전과 [프로토콜 22](../../../Source/Project_J/Project_J.h#L18), [실제 모드 2](../../../Config/DefaultEngine.ini#L353), 기준 상태 복구를 양끝에서 확인한다.
- [현재 실행기](../../../Scripts/Validation/Measure-Network.ps1#L294)의 지연과 손실은 한 번에 하나씩 적용한다. [Epic의 네트워크 모의 기능](https://dev.epicgames.com/documentation/unreal-engine/using-network-emulation-in-unreal-engine)에서 `PktOrder`와 `PktLag`는 병용할 수 없다. 순서 역전은 별도 조건으로 두고 실제 적용을 확인한다. 로컬 마지막 디코드 이후 경과·서버 처리 지연·왕복 시간은 각각 기록한다.

### S5·S7 → S1·S2 → S3·S8 · 이전, 복구, 확장

| 순서 | 근거와 현재 범위 | 판단에 필요한 시험 |
|---|---|---|
| 1. 요청 복구 | [AWS의 멱등 요청 설계](https://aws.amazon.com/builders-library/making-retries-safe-with-idempotent-APIs/)와 [프로젝트의 요청 ID·멱등 키](../../../Source/Project_J/Backend/Project_JOnlineWorldSubsystem.cpp#L177)를 대조한다. [보상 영수증](../../../Infra/migrations/018_reward_epoch_fence.sql#L248)은 이전 세대의 재조회와 신규 확정을 구분한다. | 확정 전 단절, 확정 후 응답 유실, 재시작, 같은 키와 다른 본문을 분리한다. 동일 사건은 최초 결과를 복구하고 다른 의도는 거부한다. 최종 보상·재화·우편·거래 원장을 대조한다. |
| 2. DB 경합 | [저장소 구성](../../../Infra/docker-compose.yml#L49)은 PostgreSQL 16, PgBouncer 트랜잭션 풀, Nakama 3.25.0이다. [풀링 제약](https://www.pgbouncer.org/features.html)과 [SQL 036](../../../Infra/migrations/036_region_balance.sql#L34)의 트랜잭션 범위 잠금을 대조했다. | 네이티브 DB의 두 연결로 잠금 순서와 풀 대기를 확인한다. [PostgreSQL 16](https://www.postgresql.org/docs/16/mvcc-serialization-failure-handling.html)의 `40001`은 의사결정을 포함한 전체 트랜잭션을 다시 실행한다. `40P01`은 교착 원인을 확인하고 재시도 가능할 때만 횟수를 제한해 처리한다. 원래 사건 키를 보존하며 세션 잠금에 의존하지 않는다. |
| 3. 연결과 상태 | [Epic의 이동 구분](https://dev.epicgames.com/documentation/en-us/unreal-engine/travelling-in-multiplayer-in-unreal-engine)과 [현행 티켓·ClientTravel](../../../Source/Project_J/Game/Project_JGameModeRegions.cpp#L265)을 기준으로 한다. [New World의 2022년 공개 구조](https://aws.amazon.com/blogs/gametech/the-unique-architecture-behind-amazon-games-seamless-mmo-new-world/)는 접속 지점과 시뮬레이션 허브를 분리하고 허브 사이에 상태를 넘긴다. | 같은 워커 안의 경계 이동, 다른 워커로의 재접속, 연결을 유지한 다른 워커 인계를 세 시험으로 분리한다. 마지막 수락 입력과 첫 재개 입력, 예측 이력·세션·빙의·연결 ID를 비교한다. 접속 중계 계층 추가는 연결 유지가 필요하고 기존 경로의 공백이 확인된 뒤에 판단한다. |
| 4. 교전 권위 | [Colyseus, NSDI 2006, 객체 소유 원리](https://www.usenix.org/events/nsdi06/tech/full_papers/bharambe/bharambe.pdf#page=4)는 주 사본 한 곳에서 갱신 순서를 정하고 다른 노드가 관찰용 복제본을 보유한다. [현행 경계 조회](../../../Source/Project_J/Network/Project_JRegionBoundarySubsystem.cpp#L129)에 관찰 데이터가 있어도 두 워커의 결과 확정은 별도 문제다. | 설계 후보는 기준 틱과 소유 세대를 정하고 대상별 상태 변경을 한 소유자만 확정하는 방식이다. 예약→목적지 준비→권위 전환과 구세대 쓰기 차단→미결 대조 각 경계에 단절·중복을 넣는다. 동시 타격·상호 사망·광역·추격·취소의 순서와 결과를 단일 워커와 비교한다. |
| 5. 영역 재분할 | [Chertov·Fahmy, NOSSDAV 2006](https://www.cs.purdue.edu/homes/fahmy/papers/nossdav06.pdf)은 시뮬레이션에서 분산 부하와 영역 중첩을 함께 다룬다. [프로젝트의 합성 재생](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#L104)에서 한 셀에 1,000명이 몰리면 경계 이동만으로 나눌 수 없었다. | 분할 가능한 전선과 단일 셀 집중을 나눈다. 유지안과 이전안의 가장 느린 워커 틱, 경계 통신, 이전 중 최악 지연, 재이전 횟수를 같은 기록에서 비교한다. 이득이 없거나 수신지가 포화되면 현 경계를 유지한다. 다중 영역 자동 제어는 보류한다. |
| 6. 실제 부하 | [Riot의 VALORANT 부하 시험](https://www.riotgames.com/en/news/scalability-and-load-testing-valorant)은 플랫폼 요청을 흉내 내는 클라이언트와 게임 서버 검증을 분리했다. [Nakama 권위형 매치 설명](https://heroiclabs.com/docs/nakama/concepts/multiplayer/authoritative/)과 [v3.25.0 MatchHandler, Apache-2.0](https://raw.githubusercontent.com/heroiclabs/nakama/v3.25.0/server/match_handler.go)에서 단일 매치의 틱·요청 큐 처리를 확인했다. | 소셜 API 폭주, 실제 UE 접속과 전투, RHI 관찰자 화면을 따로 검증하고 마지막에 합친다. 독립 200접속은 호스트·연결·사용자별 입력과 상태 수렴을 증명한다. Nakama 매치 추가로 UE의 영역 권위 이전을 해결한다고 가정하지 않는다. |

**S6과 복구 시험의 접점** · [파티 세션과 명부 버전](../../../Source/Project_J/Network/Project_JMMOClientBridgeComponent.Party.cpp#L117)을 기준으로 초대·수락·대표 변경·던전 입장·복귀를 진행한다. 도중에 이전 워커의 늦은 응답과 재접속을 섞고 실제 UI와 서버 명부가 수렴하는지 확인한다. 소유권 경합이나 거절을 정상 성공으로 집계하지 않는다.

## 5. 채택 기준과 자료의 한계

- **의사결정 단위는 실행 한 쌍이다.** 같은 빌드·카메라·외형·품질·표시 인원·서버 조건에서 기준군끼리 먼저 반복한다. 후보 순서를 바꾼 짝별 차이와 원자료를 남긴다. 짧은 연속 프레임을 독립 표본으로 가정하지 않는다. 15~18개 행의 p95·p99는 최댓값과 겹칠 수 있어 첫 동시 구간·중간·이탈 뒤의 예산 초과와 최악 프레임도 함께 본다.
- **성능과 정합성을 모두 통과해야 한다.** 기준군 변동을 넘는 반복 개선, 필수 경고와 판정 누락 0건, 중복 확정과 타인 전용 정보 노출 0건, 취소·종료 뒤 자원 회복을 요구한다. 30fps 예산은 33.33ms다. 개선이 있어도 목표 미달 여부를 따로 적는다.
- **자료 범위** · Epic의 공개 5.9 문서와 설치본, 위에 명시한 공개 소스 버전 및 논문·개발사 자료를 대조했다. 외부 구현을 빌드하거나 논문 성능을 재현하지 않았다. 인용한 소스 태그는 조사 대상 버전이며 프로젝트에 포함된 버전을 뜻하지 않는다. 실제 대기 호출자, 캡처 없는 대조, 혼합 직업·출력 품질, 독립 200접속·네이티브 DB 경합과 다중 호스트 인계는 미검증이다.

## 6. MMORPG 서버와 클라이언트를 가볍게 유지하는 방법

서버는 결과를 확정하고 연결별로 허용된 상태를 보낸다. 클라이언트는 같은 상태를 기기 성능에 맞춰 표시한다. [다섯 실행의 서버 정원·부하 단계·송신량](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#L145)을 바탕으로 기존 경로를 먼저 검증한다. 전원 가시성과 전송 예산을 함께 충족하지 못할 때만 [같은 Iris 연결에서 공개 상태를 묶는 방식](ProjectJ_MMO_Dense_Combat_2026-12-13.md#L72)을 비교한다.

### 한 번의 공격에서 비용을 어디까지 허용할 것인가

| 위치 | 유지하는 일 | 부하가 높을 때 줄일 수 있는 일 |
|---|---|---|
| 전용 서버 | 이동·공격 검증, 대상과 피해 확정, 쿨다운·보상, 실제 판정에 필요한 궤적 또는 소켓. [기존 판정 조건](../../../Source/Project_JCharacter/Private/Components/Project_JCombatHitValidationComponent.cpp#L360)을 통과해야 시간만 진행한다. | 긴급하지 않은 원거리 NPC의 판단 빈도와 선택적 피격 장식 수신자. 이미 확정한 결과를 다시 계산하거나 클라이언트별 표시 품질을 서버가 평가하지 않는다. |
| 연결별 복제 | 본인·직접 위협·파티 등 각 정책의 필수 대상, 판정 결과, 기존 공개 상태와 전용 필드 구분. | [기존 공간 후보와 연결별 선택](../../../Source/Project_JCharacter/Private/Network/Project_JCrowdDensityNetObjectFilter.cpp#L462)을 재사용한다. 다른 관리자가 같은 후보를 전부 다시 검사하지 않도록 한다. 화면 품질을 올리려고 매 프레임 본 행렬을 추가 송신하지 않는다. |
| 소유 클라이언트 | 입력 반응과 예측, 서버 보정, 필수 경고, 로컬 접점. 서버가 거부·취소하면 예측 결과와 관련 표시를 함께 정리한다. | 반복 장식과 멀리 있는 부위의 표시 빈도. 실제 판정 소비자가 있는 시점에는 생략하지 않는다. |
| 원격 캐릭터 표시 | 공격 시작·중단·복귀와 식별 가능한 실루엣, 긴급 요청. 유지 중에도 필요한 시계·노티파이·루트 모션 규칙을 보존한다. | [현재 포즈 예산](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp#L315) 안에서만 표시 계산을 줄인다. 재진입·순간이동·장비 교체 때 오래된 결과와 중복 메시가 남지 않아야 한다. |

전용 서버와 화면 클라이언트는 [실행 역할](https://dev.epicgames.com/documentation/en-us/unreal-engine/setting-up-dedicated-servers-in-unreal-engine)이 다르다. 서버에 화면용 GPU을 요구하지 않는다. 월드 틱과 클라이언트 프레임은 서로 독립적으로 판정한다. 한쪽의 남는 시간을 다른 쪽의 예산으로 쓰지 않는다.

### 부하 제어는 기존 규칙부터 검증한다

[현재 부하 제어기](../../../Source/Project_JCore/Private/Optimization/Project_JServerLoadGovernorSubsystem.cpp#L157)는 최근 최대 128개 월드 틱 **처리 시간**의 p95를 쓴다. [기본 설정](../../../Source/Project_JCore/Public/Optimization/Project_JServerLoadGovernorSubsystem.h#L102)은 상승 기준 20·26ms, 해제 기준 15·22ms, 상승 유지 2초와 회복 유지 8초다. 한 프레임의 지연으로 곧바로 단계를 바꾸지 않는다. 아래 값은 기본 상한 60일 때의 [설정상 동작](../../../Source/Project_JCore/Private/Optimization/Project_JServerLoadGovernorSubsystem.cpp#L287)이며 실제 처리 건수는 별도로 확인한다.

| 서버 부하 | 일반 원격 대상 상한 | 적격 NPC 판단 간격 배수 | 선택적 근거리 피격 효과 수신 상한 |
|---|---:|---:|---:|
| Green | 60 | 1.0 | 32 |
| Yellow | 42 | 1.5 | 16 |
| Red | 27 | 2.5 | 8 |

- [NPC 간격 결정](../../../Source/Project_JCharacter/Private/System/Project_JNPCDecisionSubsystem.cpp#L413)은 멀거나 숨겨진 NPC 중 긴급·표적·위협·보스 등 보호 조건을 통과한 경우에만 간격을 늘린다. 상한은 2초다. 시험의 AI 소유 플레이어 198명을 이 경로로 처리된 NPC 198명으로 세지 않는다.
- [모든 대상 표시 시험](../../../Scripts/Validation/Measure-Network.ps1#L343)의 명시적 0은 세 단계 모두 군중 상한을 해제한다. 따라서 실제 단계별 절감량은 일반 설정에서 확인한다. 회복 시에는 과거 장식을 몰아서 재생하지 않는다. [공통 예산 원칙](ProjectJ_MMO_Architecture_Plan_2026-12-12.md#L36)에 따라 필수 상태, 최신 상태만 필요한 표시, 만료 가능한 장식을 구분한다.
- [기존 지표](../../../Source/Project_J/Backend/Project_JServerMetricsSubsystem.cpp#L195)로 방문·허용·예외·상한 탈락 쌍, 송신률, 미결 작업의 최대 나이와 거절 수를 함께 본다. [과부하 제어 원칙](https://sre.google/sre-book/handling-overload/)에 따라 선택 작업부터 제한한다. 필수 처리만으로 부하가 높으면 새 입장과 대기량을 제한하는 기존 경로를 검토하고 이미 승인한 정산은 보존한다.

### 다음 검증 순서

1. **서버와 화면의 공격 시작을 함께 추적한다.** [8개 서버 기록 대조](../Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#L245)에서 반복된 긴 틱을 먼저 추적한다. 일반 AOI와 전용 서버 설정에서 양끝의 실제 협상률·Iris 패킷 한도를 확인한다. 이후 같은 화면과 부하에서 군중 상한, 전송률, 묶음 한도 중 하나씩 바꾼다. [전원 표시 목표](ProjectJ_MMO_Architecture_Plan_2026-12-12.md#L111)는 별도 시험으로 유지한다. [Networking Insights](https://dev.epicgames.com/documentation/en-us/unreal-engine/networking-insights-in-unreal-engine)의 객체·속성·RPC 비용, 서버 송신량, 클라이언트별 수신 공백과 첫 표시를 대조한다. 평균 송신량이 줄어도 필수 반응이 늦어지면 기각한다.
2. **부하 단계와 실접속 경계를 시험한다.** [일반 실행기](../../../Scripts/Validation/Measure-Network.ps1#L5)는 최대 8연결이며 렌더 군중 조건은 2연결이다. [분리 호스트 시험](../../../Scripts/Validation/Run-SplitHostCohort.ps1#L216)에서 실제 연결과 퇴장을 검증하고 해당 피격 효과를 발생시켜 보호 대상·유효 수신자·실제 출력 증거를 별도로 확보한다. 보호 대상을 제외한 연결 수 8/9, 16/17, 32/33을 각 해당 단계에서 비교한다. 실제 제한은 보호 인원과 전달 적격성에 따라 달라진다.
3. **한 전장의 정원과 송신량을 함께 검증한다.** [실접속 검증 순서](ProjectJ_MMO_Dense_Combat_2026-12-13.md#L172)에 따라 현재 127명 경계, 별도 소스 빌드의 200·224·256명 순서로 진행한다. 같은 장소에서 전원 표시·실제 교전·세션 교체를 완료해야 통과한다. 다른 워커로의 이전과 여러 전장의 총인원은 별도 시험이다.
4. **클라이언트와 서버의 회복을 각각 본다.** 동일한 공격·취소·이탈·재진입을 반복한다. 서버는 월드 처리 p95, 틱 시작 간격, 연결별 송신량, 미결 건수와 최고 나이를 확인한다. 클라이언트는 목표 하한 사양과 기준 PC에서 30fps 기준 33.33ms 초과 연속 길이, 입력과 경고 지연, GT·GPU·VRAM을 비교한다. [Memory Insights](https://dev.epicgames.com/documentation/en-us/unreal-engine/memory-insights-in-unreal-engine)의 생존 할당과 에셋 임대를 같은 안정 구간에서 비교하고, 최고 사용량·회수 시간·주기별 잔류 증가를 구분한다. 하한 사양과 운영망 허용량은 아직 확정되지 않았다.

### 공성전 사전 준비

행사 일정에 맞춰 검증된 정원의 서버를 미리 준비한다. [로컬 Agones 예시](../../../Infra/deploy/agones/fleet-zone-server.yaml#L71)의 [Ready 서버 여유분 정책](https://agones.dev/site/docs/reference/fleetautoscaler/)은 기본 여유분 1, 최소 2, 최대 10이다. [운영 채널과 저장소 준비 조건](../../../Infra/deploy/agones/k3s-local-setup.md#L57)은 별도로 충족해야 한다. [EVE Online의 행사 사전 통보](https://www.eveonline.com/news/view/fleet-fight-notification-tool)는 예정된 전투에 사전 배정한 사례다. 여유 서버는 다른 전장이나 새 구역의 입장을 도울 수 있다. 이미 진행 중인 한 전장의 처리 능력은 해당 서버에서 증명한다.
