# 플레이어 애니메이션의 게임 스레드 비용과 두 골격 경로

동시 공격에서 대기가 집중된 구간과 변경 후 대조 결과는 [공격 진입과 CPU 대기](ProjectJ_MMO_Attack_Entry_2026-12-14.md)에 이어서 기록했다.

2026-12-14 · UE 5.9 Win64 Development Editor · [이전 다섯 실행](ProjectJ_MMO_PreGPU_2026-12-14.md) · [제작 기준](../../Animation/Authoring/UAF_Presentation_Authoring.md)

**새 캐릭터는 골격이 맞으면 마스터 ABP에서 바로 모션 매칭을 사용한다.** 측정 장면의 200명은 이미 이 경로였다. 별도 골격에 필요한 실시간 IK 리타겟을 없애도 이번 장면에서 줄일 리타겟 평가가 없다. 이동·점프에서는 옷감 작업을 기다리는 시간, 동시 공격에서는 게임 스레드가 애니메이션 입력을 준비하고 병렬 작업을 마무리하는 시간이 조사 우선순위다.

## 1. 어떤 에셋이 실제로 실행됐는가

에디터에서 관련 패키지 30개의 하드·소프트 참조 및 선택한 클래스 기본값을 조회하고 원본 해시를 대조했다. 아래 7개 BP·ABP는 별도로 에디터 구조 검사와 컴파일된 애니메이션 노드 목록까지 확인했다. 그래프의 노드 수와 연결된 이벤트 수는 실행 횟수나 시간과 다르다. 동적 로드와 조건 분기를 구분하려고 실제 컴포넌트와 CPU 기록도 대조했다.

| 에셋 | 그래프 / 편집 노드 / 컴파일된 애니메이션 속성 | 확인한 역할 |
|---|---:|---|
| BP_Player_Master | 2 / 1 / — | 부모가 Project_JPlayerCharacter인 기본 BP |
| BP_Spellblade | 2 / 1 / — | 위 BP의 자식. 메시·클래스·기본 장비·프로필을 선택 |
| ABP_Player_Master | 75 / 439 / 280 | 포즈 이력 1, 상태 머신 3, 전환 결과 49, 링크 레이어 6, 슬롯 4, Steering 10, UAF 시퀀스 샘플 18 |
| ABP_Greatsword_Basic | 3 / 9 / 6 | 이 전투 장비의 연결 레이어. 트레이스에서 실행 확인 |
| ABP_Spellblade_Body | 2 / 21 / 18 | 리더 후처리. RigidBody 2, 발 간격과 손 접점 각 1, RetargetPoseFromMesh 0 |
| ABP_Spellblade_Retarget | 2 / 24 / 9 | UE5 대상 리타겟 변형. RetargetPoseFromMesh 1, RigidBody 2 |
| ABP_Spellblade_Woman_RunTIme | 2 / 17 / 8 | Bip01 대상 리타겟 변형. RetargetPoseFromMesh 1, RigidBody 2 |

7개 모두 연결된 K2 이벤트 출력 0개, 구조 오류·경고 0건이다. ABP 5개는 다중 스레드 갱신을 허용한다. 네이티브 콜백, 애니메이션 노드에서 유도한 함수, 전환 규칙과 입력식은 여전히 실행된다. 이 검사는 BP 전체 재컴파일이나 모든 에셋의 Cook을 대신하지 않는다.

### 골격과 데이터 흐름

- **직접 평가** · `BP_Spellblade` → `CharacterMesh0`의 `SK_Spellblade_Leader` → `ABP_Player_Master` → 후처리 `ABP_Spellblade_Body`. 대상 `SK_Spellblade_Character`와 마스터의 `SK_Mannequin` 호환을 사용한다. `DA_Spellblade_UE5_AnimProfile`은 플레이어 프로필·전투와 `DA_HGP_Spellblade_UE5`를 참조한다. 후처리의 명시적 손 프로필은 있고 리타겟 몸체 프로필은 비어 있었다. 후처리 부모가 `Project_JRetargetAnimInstance`라는 사실만으로 IK 리타겟 실행을 추정하면 안 된다.
- **선택과 재생** · 마스터의 `CHT_ProjectJ_Ground`·`CHT_ProjectJ_Air`와 지상 Chooser가 참조하는 Mover의 이동·회전·정지·전환 Pose Search 스키마를 추적했다. [지상 선택 코드](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.Logic.cpp)는 Pose History를 Chooser 컨텍스트에 넣고 선택된 클립·시작점·블렌드를 넘긴다. [인덱스 준비](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.PoseSearch.cpp)는 에디터 초기화와 관련된다. 마스터에 단일 MotionMatching 노드가 없어도 검색이 실행된다.
- **장비의 영향** · 클래스 기본값은 `DA_Class_Spellblade_Player`와 `DA_Spellblade_Equip`을 참조한다. [부하 시험](../../../Source/Project_J/Testing/Project_JNetworkLoadFixture.Rendered.inl)은 `DA_Greatsword_Equip`을 지정한다. 전투 스타일·콤보에서 `DA_Attack_Greatsword_LMB1`과 `AM_Greatsword_LMB1`으로, 같은 전투 스타일의 `DA_Greatsword_WeaponProfile`에서 `ABP_Greatsword_Basic`으로 이어진다. DA가 가리키는 몽타주와 레이어가 갱신량을 바꾼다. DA 자체의 매 프레임 실행 비용으로 계상하지 않는다.
- **의상** · `Flow39/Client1/Rendered/pose_routes.csv`에서 리더 200개와 각 10개씩 총 2,000개의 모듈 부품을 확인했다. 부품마다 별도 ABP가 붙어 있지 않았다. [리더 포즈 연결](../../../Source/Project_JCharacter/Private/Components/Project_JModularMeshComponent.cpp)이 있어도 옷감, 바운드와 렌더 제출 비용은 남는다. [Epic의 모듈 캐릭터 방식 비교](https://dev.epicgames.com/documentation/en-us/unreal-engine/working-with-modular-characters-in-unreal-engine)
- **실시간 리타겟** · `ABP_Spellblade_Retarget`은 `DA_RTB_Spellblade_UE5`와 `RTG_Spellblade_UE5`를 참조한다. `ABP_Spellblade_Woman_RunTIme`은 `DA_RetargetBody_Spellblade` → `DA_RetargetFamily_Mannequin_Bip01`과 `DA_HGP_Spellblade`, `RTG_Spellblade_Manny`를 사용한다. 두 대상 골격의 계약을 유지했다. [원본 메시와 대상의 갱신 순서](https://dev.epicgames.com/documentation/unreal-engine/runtime-ik-retargeting-in-unreal-engine)가 중요하다. 군중 시험의 직접 경로 결과로 두 리타겟 변형의 속도를 추정하지 않는다.

## 2. 어디에서 게임 스레드가 기다리는가

변경 전 `Flow39`의 관찰 클라이언트를 Unreal Insights로 분석했다. 이동·점프는 각 단계 2~3초, 공격은 200명 모두 렌더되고 동시에 몽타주를 재생한 연속 구간이다. 각 열은 해당 구간의 프레임당 평균 ms다. GT는 게임 스레드, 괄호는 프레임당 평균 호출 수다. 상위 범위는 자식 시간을 포함하므로 행끼리 더하지 않는다.

| GT 범위 | 이동 48프레임 | 점프 64프레임 | 전원 공격 30프레임 |
|---|---:|---:|---:|
| 추적한 프레임 간격 | 20.61 | 15.74 | 36.03 |
| 옷감 종료 아래 WaitUntilTasksComplete | 7.895 | 5.395 | 2.006 |
| ProcessUntilTasksComplete 아래 WaitForTasks | 0.608 | 0.392 | 2.273 |
| 시험용 관찰자 자체 | 1.239 | 0.965 | 1.629 |
| BP_Spellblade_C | 0.920 | 0.771 | 0.821 |
| 그 안의 Project_J_PlayerCharacterTick | 0.904 | 0.754 | 0.806 |
| ABP_Player_Master_C | 0.317 | 0.268 | 6.058 |
| ABP_Greatsword_Basic_C | 0.113 | 0.096 | 1.319 |
| ABP_Spellblade_Body_C | 0.148 | 0.118 | 2.885 |
| PreUpdateAnimation | 0.186 (38.7) | 0.160 (38.7) | 2.010 (461.5) |
| ProjectJ_Anim_PlayerGTUpdate | 0.212 (12.9) | 0.174 (12.9) | 3.154 (153.8) |
| 그 안의 궤적 준비·동기 대체 | 0.107 | 0.085 | 1.381 |
| ProjectJ_FootClearance_Prepare | 0.165 | 0.144 | 1.781 |
| ProjectJ_RetargetBody_Snapshot | 0.029 | 0.019 | 1.412 |
| ProjectJ_RetargetProfile_PreUpdate | 0.004 | 0.004 | 0.090 |
| RigidBody_PreUpdate | 0.030 | 0.026 | 0.369 |
| BlueprintUpdateAnimation | 0.008 | 0.007 | 0.093 |
| EvaluateGraphExposedInputs 계열 | 0 | 0 | 0.056 |

**해석** · BP 틱 200회에서 대부분이 네이티브 틱 아래에 있었다. 나머지 시간을 전부 블루프린트 가상 머신으로 돌릴 근거는 없다. 공격 시 [몽타주 갱신 요구](../../../Source/Project_JCharacter/Private/Animation/Project_JBudgetedSkeletalMeshComponent.cpp)가 생기며 가시성, 역할과 실제 포즈 필요 여부에 따라 갱신한다. 동시에 활성인 마스터·연결 레이어·후처리의 준비 횟수가 함께 늘었다. 몽타주 종료 알림과 블렌드 아웃까지 수명이 이어져 공격 종료 시점에 일괄 중단할 수 없다. 전용 서버의 판정 포즈 요구는 클라이언트 시각 품질과 따로 관리한다.

**워커 비용** · 병렬 평가 작업의 스레드별 경과 시간 합은 프레임당 23.55 / 22.13 / 133.81ms였다. 여러 코어에서 겹치는 시간으로, GT 시간이나 줄일 수 있는 지연에 합산할 수 없다. 워커의 노출 입력 평가가 464.5 / 461.2 / 2,527.4회, 1.33 / 1.20 / 9.17ms였다. 공격에서는 Steering 입력 3.54ms, 전환 결과 입력 2.33ms가 컸다. 워커의 `PoseSearch Brute Force`는 0.391 / 0.315 / 0ms로 공격 표본에서는 관측되지 않았다. 전체 게임에서 검색이 공짜라는 뜻은 아니다.

**추적 오차** · CPU 기록과 상세 이벤트, 두 프로세스 이상의 동시 부하, 관찰자 자체가 시간을 바꾼다. 옷감 종료 구간은 의존 작업의 대기와 실행을 포함할 수 있다. 옷감 솔버 자체의 순수 연산량이나 별도 서버에서 회수할 시간으로 해석하지 않는다. 절대 성능 비교에는 아래 추적을 끈 실행만 쓴다.

## 3. 같은 조건에서의 변경 전후

한 PC에 전용 서버 프로세스(NullRHI, 목표 30Hz), D3D12 관찰자(1280×720), 두 번째 NullRHI 클라이언트를 두었다. 실제 연결 2개와 AI 198명이다. 원격 199명을 관찰하도록 명단을 열었고 일반 접속 상한, 프로토콜 27, 3패킷과 100,000 B/s는 유지했다. 같은 에디터 프로세스 안에서 실행한 PIE나 200명의 독립 접속 결과로 해석할 수 없다.

변경 전 `Flow33·34·35·37·38`과 변경 후 `Flow43·44·45`를 비교했다. 순차 실행이어서 CPU 경합과 캐시·발열의 영향이 남는다. `Flow42`는 측정 중 Mover 설명 문서가 바뀌어 출처 일치 검사를 통과하지 못했다. 변경된 파일을 확인하고 그 실행을 제외해 재측정했다.

이동·점프는 단계 시작 후 2~7초, 전원 공격은 렌더 인원과 동시 몽타주가 모두 200인 프레임만 사용했다. 매 실행에서 프레임·GT·GPU의 중앙값과 최근접 순위 p95, CSV의 배타적 Animation과 EventWait/Cloth의 평균을 각각 구한 뒤 실행 간 중앙값을 비교했다. CSV의 연속 GameThreadTime과 관찰자의 gt_ms를 대조했다. 단위는 ms다.

설치 엔진의 `Runtime/Engine/Private/UnrealClient.cpp`에서 `GGameThreadTime`은 정상 구간에서 기록된 대기를 제외한다. `GGameThreadTimeCriticalPath`는 프레임 진행에 필요한 대기를 포함한다. `LaunchEngineLoop.cpp`가 각각을 CSV로 내보낸다. 따라서 GT와 프레임 간격은 다를 수 있다. 지연된 GT 표본과 같은 줄의 다른 범위를 빼서 잔여 비용을 계산하지 않았다.

| 구간 | 프레임 중앙값 전 → 후 | 프레임 p95 전 → 후 | GT 중앙값 전 → 후 | GT p95 전 → 후 | GPU 중앙값 전 → 후 |
|---|---:|---:|---:|---:|---:|
| 이동 | 14.363 → 14.278 | 16.475 → 16.061 | 9.390 → 9.163 | 10.930 → 10.742 | 5.026 → 5.028 |
| 점프 | 14.500 → 14.405 | 16.066 → 16.306 | 9.407 → 9.392 | 11.113 → 11.037 | 5.023 → 5.022 |
| 전원 공격 | 31.241 → 30.386 | 55.298 → 57.842 | 29.119 → 28.680 | 49.787 → 49.521 | 6.063 → 5.901 |

| 구간 | GT Animation 평균 전 → 후 | GT EventWait/Cloth 평균 전 → 후 | GT CriticalPath 평균 전 → 후 |
|---|---:|---:|---:|
| 이동 | 1.069 → 1.063 | 5.065 → 5.052 | 14.510 → 14.406 |
| 점프 | 1.057 → 1.067 | 5.089 → 5.038 | 14.613 → 14.581 |
| 전원 공격 | 16.984 → 17.193 | 2.144 → 2.318 | 33.758 → 34.285 |

| 실행 | 전원 공격 표본 수 | 공격 GT 중앙값 | 공격 프레임 중앙값 / p95 | 점프 / 공격 수신 p95 | 공격 250ms 초과 인원 | 공격 단계 서버 간격 p95 / 최대 |
|---|---:|---:|---:|---:|---:|---:|
| 변경 전 5회 중앙값 | 32 | 29.119 | 31.241 / 55.298 | 341.45 / 252.94 | 31 | 36.00 / 49.37 |
| Flow43 | 32 | 28.680 | 30.386 / 64.612 | 328.31 / 246.04 | 0 | 36.50 / 50.40 |
| Flow44 | 32 | 30.037 | 31.593 / 54.129 | 357.15 / 225.89 | 0 | 35.44 / 49.15 |
| Flow45 | 34 | 27.660 | 28.739 / 57.842 | 327.79 / 223.75 | 6 | 35.49 / 57.15 |

**판정** · 전원 공격 프레임 중앙값은 0.855ms 짧아졌지만 p95는 2.544ms 길어졌다. 이전 p95의 실행 간 범위는 51.739~65.478ms이고 이후는 54.129~64.612ms다. 배타적 Animation과 CriticalPath 평균도 소폭 증가했다. 짧은 전원 공격 구간의 한두 프레임이 p95를 크게 바꾼다. 직접 경로의 리타겟 프로필 범위는 변경 전 추적에서도 약 0.09ms에 그쳤다. 프레임 개선을 확정하거나 해당 코드 하나에 차이를 귀속할 근거가 부족하다. 확인한 중복 조회 제거와 설정 복원 수정은 유지하고 품질 저하나 추가 감속 정책은 넣지 않았다.

수신 p95는 원격 캐릭터 199명 각각의 마지막 디코드 이후 최대 경과 시간에서 계산한다. 공격 단계 서버 간격은 전체 단계의 마커 간격이다. 클라이언트의 전원 공격 프레임 표본과 관찰 창이 다르다. 3회 모두 시험 통과, 실행 파일·소스·25개 대상 에셋의 전후 일치와 원격 199명 수집을 확인했다. 점프 공백이 여전히 크고 Flow45에서 공격 250ms 초과도 남았다. 전송 정책은 변경하지 않았다.

## 4. 코드와 검증 도구에서 정리한 것

1. [플레이어 애니메이션](../../../Source/Project_JCharacter/Private/Animation/Project_JPlayerAnimInstance.cpp)에서 보호된 속성을 이름으로 찾고 내부 메모리에 쓰던 코드를 제거했다. 기존 [Mover 예측기](../../../Plugins/Mover/Source/Mover/Public/MoverPoseSearchTrajectoryPredictor.h)의 읽기 함수와 양수만 받는 설정 함수를 사용한다. 직접 경로와 리타겟 원본이 공유한다. 기본 60Hz에서는 결과가 같은 원격 저빈도 자격 계산을 생략한다. 저빈도 설정을 실제로 쓸 때만 등급·이동·회전·전투·로컬 여부를 검사한다. 동기 대체 호출용 인터페이스도 사용할 때만 만든다. 서버 틱, 네트워크 주기와 포즈 표본 수는 바꾸지 않았다.
2. [당시 후처리 프록시](https://github.com/dpqksr5501/Project_J/blob/f0b1b029841c18030662145bf55f70b8735b778f/Source/Project_JCharacter/Private/Animation/Project_JRetargetAnimInstanceProxy.cpp)는 클래스가 바뀌면 노드를 다시 조사한다. 리타겟 노드가 없는 직접 경로는 이후 리타겟용 클래스 인터페이스와 몸체 프로필 조회를 건너뛴다. 기본 PreUpdate, 실제 손발 접점 준비와 물리는 그대로 실행한다. [손 접점 노드](../../../Source/Project_JCharacter/Private/Animation/Project_JAnimNode_HandContactGoals.cpp)는 양손 보정값을 한 번 가져와 공유한다. 각 손에서 다시 보정값을 찾던 단일 인자 오버로드는 호출부와 함께 제거했다.
3. 실시간 리타겟에서 적용할 Family와 이전에 적용한 값이 모두 없으면 노드 해석을 생략한다. 프로필을 적용한 뒤 대상 메시가 사라지는 경우에도 작성 당시의 리타게터·오버라이드 세트 복원 분기로 들어간다. 소스 체인과 대상 골격이 유효할 때만 적용한다. 원본과 대상이 있는 정상 경로의 IK 계산을 생략하지 않는다. [당시 실제 리타겟 회귀](https://github.com/dpqksr5501/Project_J/blob/f0b1b029841c18030662145bf55f70b8735b778f/Source/Project_J/Testing/Project_JRetargetBodyRuntime.cpp)에서 프로필 교체·제거·재활성·재초기화·원본 불일치를 검사했다. 메시 자체가 없는 순간의 프록시 실행은 별도 강제로 재현하지 않았다.
4. 기존 [구조 진단 명령](../../../Source/Project_JCharacterEditor/Private/Animation/Project_JBlueprintGraphDiagnostics.cpp)에 부모, 이벤트 연결, 다중 스레드 허용 여부와 노드 종류별 개수를 추가했다. 에디터 전용이며 저장하지 않는다. [네트워크 측정](../../../Scripts/Validation/Measure-Network.ps1)은 리더·후처리·레이어·Chooser·두 리타겟 변형과 관련 전투 데이터를 포함해 25개 파일을 실행 전후에 대조한다. 이 목록은 전체 의존성의 해시나 모든 에셋의 실행 증명이 아니다.

## 5. 자료를 적용한 판단과 다음 검증 순서

| 순서 | 근거 | 이 프로젝트의 판단과 폐기 조건 |
|---|---|---|
| 1. 이동·점프의 대기 | [Epic의 Unreal Insights 자동 분석](https://dev.epicgames.com/community/learning/knowledge-base/lwx6/unreal-engine-unreal-insights-automated-trace-analysis-and-csv-export)과 [모듈 캐릭터 비교](https://dev.epicgames.com/documentation/en-us/unreal-engine/working-with-modular-characters-in-unreal-engine) | 같은 카메라와 거리에서 옷감 작업 시작·완료, 완료를 요구하는 첫 소비자와 병렬 평가 겹침을 측정한다. 표시하는 부품 수, 옷감 정점 수와 품질을 고정한다. 옷감 종료 대기만 줄고 프레임 p95나 접점이 악화되면 채택하지 않는다. |
| 2. 공격 GT 준비 | [Epic 애니메이션 최적화](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-optimization-in-unreal-engine), [Property Access](https://dev.epicgames.com/documentation/en-us/unreal-engine/property-access-in-unreal-engine)와 [Lyra 구현](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-in-lyra-sample-game-in-unreal-engine) | 이미 Event Graph 연결이 없으므로 일괄 변환 효과가 작다. 월드 조회·충돌·UObject 수명은 GT에서 처리하고 값만 넘긴다. 궤적·접점 준비를 같은 포즈 평가 안에서 재사용할 때는 이동 확정 전후, 메시 교체 및 재진입을 구별한다. 밀린 포즈를 쓰거나 전용 서버 판정이 바뀌면 폐기한다. |
| 3. 공격 워커 | [Epic 노드 함수](https://dev.epicgames.com/documentation/unreal-engine/animation-blueprint-node-functions-in-unreal-engine?lang=en-US)와 [ozz-animation의 병렬 샘플](https://github.com/guillaumeblanc/ozz-animation/blob/master/samples/multithread/sample_multithread.cc) | Steering과 전환 입력부터 컴파일러의 Fast Path 경고와 실제 활성 분기를 함께 본다. 순수 변수 읽기 후보에만 적용한다. 샘플처럼 캐릭터마다 계산 컨텍스트를 분리하고 공유 가변 캐시를 피한다. 워커 합계와 GT가 결과를 기다리는 시간을 따로 대조한다. |
| 4. 검색과 갱신 예산 | [Pose Search 디버깅](https://dev.epicgames.com/documentation/unreal-engine/motion-matching-debugging-in-unreal-engine?lang=en-US), [애니메이션 예산 할당기](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-budget-allocator-in-unreal-engine) | 급회전·착지에서 Rewind Debugger로 실제 후보와 선택 비용을 확인한다. 검색이 큰 구간에 한해 후보 수와 선택 품질을 비교한다. 기존 애니메이션 예산 소유자 위에 두 번째 스케줄러를 올리거나 모든 몽타주에 같은 감속을 걸지 않는다. |
| 5. 거리별 표현 | [Beacco 외의 군중 렌더링 조사](https://onlinelibrary.wiley.com/doi/10.1111/cgf.12774), [대규모 군중의 골격 애니메이션 연구](https://www.mdpi.com/2073-431x/11/2/21) | 화면 기여도별 표현 전환과 애니메이션 스트림 공유는 별도 실험 후보다. 플레이어마다 다른 궤적·장비·위상·접점까지 같은 포즈로 묶을 근거가 없다. GPU 블렌딩 연구의 수치를 여기의 GT 절감량으로 환산하지 않는다. 이번 작업은 GPU 이관과 머신러닝을 포함하지 않는다. |

## 6. 재현과 범위

- 설치 엔진의 직접 UnrealBuildTool 빌드 후 `Run-PlayerLocomotionRegression.ps1 -RunName FlowFinal40`에서 173개 성공. 측정 요약과 검증 도구의 Python 테스트도 64개 통과했다. 기존 실험적 Pose Search API의 C4996 경고가 남는다. 같은 등급에서 궤적 30→60→30Hz 복귀와 가속 시 60Hz를 검사했다. `ProjectJ.Retarget.ProductionRuntime`은 실물 Bip01 메시에서 리타겟 1개·물리 2개, 손 앵커 두 곳과 수동 팔 6본을 확인했다. 무접촉 팔의 최대 위치 차이는 0.00078cm, 최대 각도 차이는 기록 정밀도에서 0도였다. UE5 리타겟 변형은 그래프와 참조를 확인했다. 실시간 리타겟 200명 부하, 신규 Blender 캐릭터 가져오기와 화면 품질 비교는 미검증이다.
- 에디터 콘솔 예시 `ProjectJ.Animation.ValidateBlueprintGraph /Game/Characters/Spellblade/Animation/ABP_Spellblade_Body.ABP_Spellblade_Body`. 무인 에디터의 연속 검사 마지막에는 `QUIT_EDITOR`를 쓴다. 첫 검사에서 `Quit`으로 종료되지 않은 무인 프로세스는 검사 완료를 확인하고 종료했다. 부모 BP까지 포함한 재실행은 정상 종료했다.
- 같은 실행 조건으로 새 이름과 빈 포트를 지정한다. [요약기](../../../Scripts/Validation/Summarize-MoverCrowd.py)는 통과한 전용 서버 관찰 실행만 받는다.

```powershell
pwsh -NoProfile -File Scripts/Validation/Measure-Network.ps1 -RunName AnimationGTCheck -Port 18561 -Animation -NoTrace -RenderedCrowd -ClientCount 2 -RenderedEndpoints -RenderedGroundCombat -RenderedFullRoster -ServerPerformanceThreads -IrisCSV -RenderedLocalClothMax 10 -RenderedEffectsQuality 1 -RenderedClientCSV -NPBlobObservation -RenderedScreenBudget 0 -RenderedGPUOutfit 0 -RenderedDeliveryTiming -RenderedNoScreenshots
python -B Scripts/Validation/Summarize-MoverCrowd.py Saved/Validation/GroupD_20260910/AnimationGTCheck --output Saved/Validation/GroupD_20260910/AnimationGTCheck/summary.json
```

- 원인 분석용 실행에만 `-RenderedClientTrace`를 더한다. 기존 로컬 결과는 `Saved/Validation/GroupD_20260910/Flow39` 아래 `AssetLinks.json`, `CheckGraphs.log`, `Client1.utrace`, `GTSync/Export.rsp`, `GTSamples/Export.rsp`다. 새 기록마다 `ProjectJ_RenderedCrowd_Observer` 순번과 `Client1/Rendered/frames.csv`를 대응시킨다. `frame_delta_ms`는 직전 간격이다. 3,406개 표본에서 관찰자 순번과 프레임 순서를 맞추고 해당 관찰자를 포함한 엔진 프레임 경계로 잘랐다. 이 기록의 시작~끝은 이동 76.1389104~77.1283279초, 점프 84.2193757~85.2266631초, 공격 90.5744262~91.6553418초다. 내보낸 GT 깊이 누락은 세 구간 모두 0이다. Insights의 MemAlloc 태그 오류 24,924건, 초기 TaskId 0 건너뜀과 Frame 메타데이터 중복 경고가 있어 해당 자료로 메모리나 작업 인과관계를 추정하지 않았다.
- 대표적인 기존 경고로 NullRHI 서버의 재질 표현식 로드와 클라이언트 초기화 중 Iris 모듈 갱신이 있다. 재질을 다시 저장하지 않았다. 패키지 Cook·별도 서버·외부 회선·200접속 조건은 이 결과에서 제외한다. 원본 추적과 로그는 로컬에만 보존한다.
