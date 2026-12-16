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
