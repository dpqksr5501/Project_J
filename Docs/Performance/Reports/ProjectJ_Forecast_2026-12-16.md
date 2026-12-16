# 200인 전투의 애니메이션 예측 입력과 보간 · 2026-12-16

## 병목과 조사 범위

기준은 `ab2d3437`이다. [직전 실험](ProjectJ_Animation_Snapshot_2026-12-16.md)은 GT 표시 상태의 전체 사본을 줄였으나 착지 P95가 5쌍 모두 증가해 제외했다. 이번에는 그 상태와 완료 후 이력 갱신은 그대로 두고 **한 번의 예측에서 어떤 입력과 결과를 실제로 소비하는지**에 집중했다.

- [기존 Unreal Insights 분석](ProjectJ_MMO_Task_Insights_2026-12-15.md)과 240·283차의 19,488건 대조를 재사용했다. 283차의 GT 완료 3.196ms 중 원격 199명은 2.921ms였다. [완료 함수](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp)는 엔진의 결과 반영과 후처리를 포함한다. 이 시간을 전부 워커 대기로 잡을 수 없다. 기존 원격 물리·겹침 정책 및 복원 조건을 유지했다. 게임플레이가 소비하는 본, 노티파이, 곡선과 장비 부착을 건너뛰지 않았다.
- [렌더 동기화 조사](ProjectJ_MMO_Render_Sync_2026-12-15.md)의 240차에서 워커 가림 대기와 RT·RHI 대기는 약 37.851ms 겹쳤고 GT 동기화까지 겹친 시간은 8.192ms였다. 이 기록은 전투 구간이다. 착지에 같은 의존 관계가 있었다고 가정할 수 없다.
- 306~316차는 중앙 보관본의 해시를 확인하고 CSV를 압축 상태에서 읽었다. 착지 구간(phase 4, 게임 시간 1.00초 이상 1.75초 미만)의 프레임 수와 분포를 원래 통계와 대조했다. GT 시간과 프레임 간격으로 클라이언트 CSV에서 일치하는 연속 구간이 하나인지 확인했다. 실행별로 가장 긴 세 프레임을 골라 앞뒤 두 프레임을 함께 봤다. 한 프레임이 여러 구간에 들어갈 수 있다.
- 이전 5쌍에서 긴 간격 **직전** 행의 GT 평균은 18.293→20.393ms, GT 애니메이션 3.774→4.241ms, RT 17.426→20.457ms, RHI 8.771→8.175ms였다. 두 행 전 RT 가시성 대기는 3.503→5.829ms였다. 착지 전체의 GT 애니메이션 P95 감소만으로 가장 느린 프레임을 설명할 수 없다. 이 분석으로 대기 해제 주체는 특정할 수 없다. 기존 가림 판정과 명령 제출 순서를 보존했다.

## 후보의 데이터 흐름

1. [GT 입력 생성](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp)에서 지상·비행·낙하 중 한 종류를 사용한다. 기존 자료형에는 각 입력의 저장 공간과 별도 종류 값이 있었다. 후보는 [예측 입력](../../../Source/Project_JCharacter/Private/Animation/Project_JPreparedAnimTrajectory.h) 하나에 활성 자료형을 기록하고, 해당 입력만 호출자 소유 공간에 구성한다. 별도 지역 패킷에서 전달용 패킷으로 한 번 더 옮기는 단계를 없앴다. 개발 빌드에서 지상 912, 비행 416, 낙하 480바이트다. 세 입력 크기의 합 1,808바이트에 비해 후보는 세대와 부가 필드까지 합쳐 960바이트다. 이는 자료형 크기이며 프로세스 메모리 측정값과 구분한다.
2. 준비가 거절되면 기존 동기 경로로 간다. 소스 세대와 소유자 재확인을 통과해야 이력과 입력을 발행한다. [프록시](../../../Source/Project_JCharacter/Private/Animation/Project_JCharacterAnimInstanceProxy.cpp)는 대기 중인 입력과 이미 소비한 입력을 계속 구분한다. 재진입 중 다음 발행이 현재 독자를 덮어쓸 수 없고, 해제된 세대의 완료는 GT에 반영되지 않는다.
3. [Mover 보간 함수](../../../Plugins/Mover/Source/Mover/Private/MoverPoseSearchTrajectoryPredictor.cpp)는 시각과 두 끝점의 위치·회전만 읽는다. [지상 예측](../../../Source/Project_JCore/Private/Movement/Project_JMoverComponent.Prediction.cpp)의 기존 `ComputeGroundPoseBrackets`를 [지상 애니메이션용 워커 계산](../../../Source/Project_JCharacter/Private/Animation/Project_JPreparedAnimTrajectory.cpp)에 적용했다. 기존 적분 순서와 시간 누적을 유지하며 시작점과 미래 15개 시점의 양 끝점만 보관한다. 최종 출력은 과거 15개, 현재 1개, 미래 15개다. 일반 Mover 호출자에게는 기존 전체 결과를 제공한다. 원격 그래프 전환과 이 보간 최적화를 분리했다.
4. 비행과 낙하는 원래 계산기를 사용한다. 모션 매칭 데이터베이스와 검색 간격, 활성 몽타주, 루트 이동, IK, 평가 우선순위, LOD, 천과 네트워크 설정에 변화가 없다. 신규 런타임 스위치는 없다.

[수명 검사](../../../Source/Project_JCharacter/Private/Tests/Project_JAnimationProxyLifetimeTests.cpp)는 실제 지상 입력 종류와 중간 결과 2~31개를 확인하고 동기·지연 방식의 최종 31개 표본을 두 프레임에 걸쳐 대조한다. [이동 회귀](../../../Source/Project_J/Private/Tests/Project_JRuntimeOwnershipTests.cpp)에는 0.008초와 0.1초 간격에서 전체 적분과 양쪽 끝점을 대조하는 검사가 있다. 설치 엔진 UnrealBuildTool의 Win64 Development Editor 빌드와 `AnimForecast18Suite` 통합 회귀 284건이 통과했다.

## 비교 방법

기존 A, 후보 B로 317A–318B, 319B–320A, 321A–322B 순서를 먼저 정했다. 각 실행은 D3D12 1080p 오프스크린, 클라이언트 2개와 AI 198명, NPC 32기, 효과 128개 이상, 기존 입력, 화면 예산 0, 효과 품질 3이다. 추적 오버헤드를 피하려고 무추적 CSV를 사용한다. 실행별 통계를 같은 비중으로 비교하고 전투·이동·이륙·착지·회복 및 원격 수신을 함께 본다. 워커 누적 시간과 각 스레드 시간은 중첩된다. 구조상 낭비가 제거돼도 느린 프레임이 반복 악화하면 채택하지 않는다.
