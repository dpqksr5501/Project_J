# 기본 몸체의 GT 애니메이션 상태 소유권 · 2026-12-16

## 근거와 범위

코드 기준은 `00cdcd53`이다. [200인 종합 검증](ProjectJ_MMO_Integrated_2026-12-16.md)의 303·304차에서 GT는 20.895ms, 배타 애니메이션은 9.767ms(46.74%)였다. `ProjectJLeaderTickPose` 5.214ms는 기본 메시의 TickPose 함수 전체다. 캐릭터마다 숨은 리더를 추가하거나 리타깃하는 비용은 없다. [기본 몸체 전환](ProjectJ_Direct_Body_And_Crowd_2026-12-15.md)을 유지한다.

[기존 Insights 조사](ProjectJ_MMO_Task_Insights_2026-12-15.md)의 240차(9176~9215)와 283차(9414~9457)를 원본 SHA-256 확인 후 다시 열었다. 보관된 Lanes.csv와 CombatTasks.tsv에서 GT의 완료 표식과 바로 이어지는 엔진 완료 범위를 해당 태스크의 실행 구간 안에서 일대일로 확인했다. 프레임마다 같은 232개 메시, 역할별 1·199·32건을 대조했다. 단위는 프레임당 ms다.

| 범위 | 240차 40프레임 | 283차 44프레임 |
|---|---:|---:|
| GT TickAnimation | 5.477 | 5.326 |
| 그중 GT Mover 궤적 준비 | 1.216 | 1.201 |
| GT CompleteParallelAnimationEvaluation | 3.378 | 3.196 |
| 로컬 1명 / 원격 199명 / NPC 32기 | 0.064 / 3.096 / 0.218 | 0.071 / 2.921 / 0.204 |
| 완료 범위에서 하위 타이머를 뺀 시간 | 2.847 | 2.654 |
| 워커 지상 예측 합계 | 10.567 | 10.419 |

두 실행은 코드와 캡처 시점이 달라 전후 성능 비교에 사용하지 않았다. 19,488건의 완료 가운데 원격이 시간의 91.7% / 91.4%를 차지했다. 283차의 원격 한 건은 약 14.7µs다. 하위 타이머를 뺀 전체 잔여 시간을 특정 복사나 물리 호출에 귀속할 수 없다. 궤적 준비는 매 프레임 200회였다. 워커 시간은 코어별 누적이라 GT와 합산하지 않는다.

UE 5.9 Unreal Insights에서 임시 분석 캐시 모드로 두 실행의 GT와 워커를 필터링했다. 전체 녹화에서 EvaluateChooser는 각각 800회였다. 위 혼합 구간에서는 EvaluateChooser 및 PoseSearch, Brute Force, MotionMatching 이름의 타이머가 관측되지 않았다. 이동·전환 시점의 검색이나 명시적 범위가 없는 비용까지 0으로 판단하지 않는다. 원래 [선택 경로](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.Logic.cpp), 검색 빈도, 31개 궤적 표본과 연산 순서를 유지한다. 실행별 평균·최소·P50·P95·최대는 중앙 색인에서 `Saved/Validation/GroupD_20260910/CombatAnim_240_283_20261216.csv`를 찾는다.

## 결정 및 비교 방법

GT에는 이동 이력과 갱신 정책·디버그에 쓰는 값만 남기고, 전체 평가 입력은 프록시가 소유하는 방안을 시험한다. 기존 지상 예측 2의 Mover 입력·동기화 상태 참조 실험과 독립적이다. 원격의 본·곡선·겹침·부착·노티파이 처리는 임의로 건너뛰지 않는다. [Epic 애니메이션 최적화](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-optimization-in-unreal-engine)와 설치 엔진의 PostAnimEvaluation 및 [프록시 수명](../../../Source/Project_JCharacter/Private/Animation/Project_JCharacterAnimInstanceProxy.cpp)을 기준으로 했다.

A는 기존 소스, B는 GT 전체 사본을 제거한 소스다. 빌드별로 교체해 런타임 분기 없이 A–B–B–A 순서로 측정하고 추가 쌍으로 확인한다. 동일한 Windows Development Editor, D3D12 1080p, 루프백 클라이언트 2명과 AI 198명, NPC 시전자 32기, FX 128개 이상을 사용한다. 추적을 끄고 무음·화면 예산 0·효과 3·기존 입력과 애니메이션 평가 우선순위를 유지한다. 동일 부하를 확인하고 GT 준비와 완료, 전체 프레임·P95, 네트워크와 이동·회복을 같이 비교한다. 평균이 비슷하면 중복 상태 제거와 기능 동등성, 반복 악화 여부를 기준으로 판단한다. 장면 하나의 개선을 다른 단계에 일반화하지 않는다.

## GT 갱신 상태와 궤적 이력

기존 [기본 애니메이션 인스턴스](../../../Source/Project_JCharacter/Private/Animation/Project_JCharacterAnimInstance.cpp)와 [플레이어](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp)는 GT에서 만든 `FProject_JAnimThreadSafeData`를 멤버에 통째로 복사한 뒤 원본을 프록시로 넘겼다. 지상 예측이 끝나면 `PostUpdate`에서 완료된 배열을 다음 프레임 이력과 해당 멤버에 각각 복사했다. 이 멤버는 BP에 노출되지 않으며 GT 표시 정책, 진단과 직전 예측값만 사용했다. 프록시에서 읽는 전투·공중·Linked Anim Layer의 전체 입력은 별도 수명을 가진다.

- [갱신 상태](../../../Source/Project_JCharacter/Public/Animation/Project_JCharacterAnimInstance.h)는 속도와 가속도, 입력·공중·전투·몽타주 조건, 최근 예측의 속도·회전량·유효성만 보유한다. 주 애니메이션과 공통 애니메이션이 같은 갱신 함수를 쓴다. 피벗의 속도와 내적 기준, 급회전 60도 경계, 활성 몽타주 임계값은 그대로다.
- `MoverTrajectory`는 다음 프레임을 위한 GT 이력 하나다. 프록시에는 발행 전 입력, 현재 독자가 사용하는 값, 예측 작업과 세대 검사를 유지한다. 완료 후에도 그래프와 연결 레이어가 결과를 읽으므로 프록시 배열을 이동하거나 GT의 변경 가능한 배열을 공유하지 않는다. 동기 대체 경로와 Mover 시뮬레이션은 그대로다.
- 소스 해제 시 이력을 비우고 해당 세대의 대기·완료 패킷을 폐기한다. 늦은 완료가 이력과 마지막 예측값을 덮어쓰지 못하도록 기존 세대·버전 검사를 유지했다. [수명 회귀](../../../Source/Project_JCharacter/Private/Tests/Project_JAnimationProxyLifetimeTests.cpp)는 GT 이력과 프록시 소유 버퍼의 분리, 31개 지상·비행 샘플, 지상 연속 이력, 입력 해제, 대기 중 소스 폐기와 전투 조건 전환을 확인한다.

Win64 Development Editor에서 전체 입력 구조체 352바이트 대신 GT 상태 88바이트를 저장한다. 궤적 한 샘플은 64바이트다. 기존 전체 사본이 31개 유효 샘플을 가진 경우 한 인스턴스에서 구조체 차이 264바이트와 별도 배열의 유효 데이터 1,984바이트가 줄어든다. 200명이 모두 준비·완료하는 프레임에서 없어진 두 번의 샘플 복사량은 계산상 793,600바이트다. 할당 여유분, 하드웨어 메모리 전송량, 프로세스 상주 메모리의 실측 차이와 구분한다.

## 200명분 GT 상태 저장만 분리해 측정

`AnimState17Micro`에서 실제 지상 예측 입력과 워커 완료값을 200개 저장소에 복제해 비교했다. 초기 할당·워커 연산·공통 이력 갱신은 구간 밖에 두고, 교체한 두 구간(입력 보관과 완료 결과 보관)만 시간에 포함했다. 객체가 연속 배치된 예열 상태라 실제 월드의 캐시 동작과 다르다. 16회 예열 후 128회씩 순서를 뒤집은 8쌍이다. 200개 정책 값과 기존 사본의 31개 샘플 일치를 확인했다. [묶음별 재생 측정](Data/ProjectJ_Visual_Update_Policy_2026-12-16.csv)의 compact=0이 기존, 1이 변경이다.

| 200명분, µs | 묶음 평균의 평균 | 묶음 P50의 평균 | 묶음 P95의 평균 |
|---|---:|---:|---:|
| 전체 상태와 완료 궤적 보관 | 12.758 | 12.706 | 12.950 |
| 갱신 정책 값과 예측 요약 보관 | 0.887 | 0.900 | 0.900 |

8쌍 모두 감소했다. 차이는 약 0.012ms로 전체 프레임에서 직접 구별하기 어려운 크기다. 기존 경로와 측정 루프는 검사 전용 빌드에서만 실행했다. 이를 제거하고 307·308차와 같은 다섯 소스의 내용을 대조한 뒤 설치 엔진의 UnrealBuildTool로 다시 빌드했다. 별도 정책 스위치나 런타임 분기를 남기지 않았다.

`AnimState17A`와 `AnimState17Micro`는 각각 궤적·프록시·재초기화·공유 가시성 검사 6건을 통과했다. 최종 빌드는 `AnimState17Rendering`의 D3D12 표현 회귀 4건과 `AnimState17Suite`의 통합 검사 284건을 경고·실패 없이 통과했다. 첫 빌드에서 테스트의 private 접근 오류(C2248)가 발생해 실제 소유권 검사 클래스에만 접근을 허용했다. 에셋과 설정 변경은 없다.
