# 플레이어 로코모션 아키텍처

## 2026-12-18 이동 반응과 착지 기준

`BP_Player_Master`의 `CharacterMover → MovementModes → Walking`에서 `AccelerationSmoothingCompensation`을 0.35에서 **0.40**으로 조정했다. `DecelerationSmoothingCompensation`은 **0.20**을 유지한다. 입력 직후의 가속 반응만 조정하기 위해 보행·달리기 가속도, 모션 매칭 검색 가중치, 피벗과 재생 속도는 그대로 뒀다. 이 수치는 스무딩 보정 계수이며 시간 단위가 없다.

새 에디터 프로세스에서 마스터와 `BP_Spellblade`, `BP_Greatsword`의 Walking 기본값이 모두 0.40과 0.20임을 확인했다. 두 자식 BP에 별도 값을 저장하지 않았다. 가속 보정 변경 후 착지·회복·손 접촉·원격 포즈·군중 기본값 관련 UE 자동화 16건과 군중 설정 단위 검사 2건이 통과했다. 입력 반응의 체감 비교는 별도다. [공격 후 회복 실측](Post_Attack_Biomechanical_Recovery.md)은 변경 전 가속 보정 0.35에서 기록했다.

Project J의 이동 애니메이션은 **Mover 이동 시뮬레이션, C++ 상태·선택 계산, 데이터 기반 포즈 재생, 몸체별 표현**으로 구성한다. 스펠블레이드와 대검 등 플레이어는 공통 `ABP_Player_Master`를 사용한다. 직업마다 이동 그래프를 복사하지 않고 전투 레이어와 제작 프로필을 확장한다. 시작 맵 비전투 주민은 [별도 NPC ABP와 원거리 MassCharacters](Ambient_NPC_Crowd_UE59.md)를 사용한다.

캐릭터 제작 부모는 `BP_Player_Master`이며 기존 `BP_GreatSword`가 이를 상속한다. 기존 테스트 BP의 로컬 상태·능력 기본값과 중복 프로필 지정을 제거하고, 대검 의상 8개의 연결은 native modular component 등록 수명으로 옮겼다. 직업/몸체 프로필·입력·공통 ABP의 포즈 순서는 유지한다. [캐릭터/ABP 마스터 계약](../../Architecture/Runtime/Player_Character_Master.md)의 상속·제작·저장 기준을 따른다.

현재 플레이어 그래프의 UAF 평가와 검증은 [마스터 ABP의 UAF 평가](#마스터-abp의-uaf-평가)부터 읽는다. 이전 전환은 [검증 기록](Player_Locomotion_Migration_2026-10-19.md)과 [Mover 수정·200명 재검증](../../Performance/Reports/ProjectJ_Mover_200_2026-10-22.md)에 있다. 새 콘텐츠는 [이동 콘텐츠 확장](../Authoring/DataDrivenLocomotionExtensionGuide.md)과 [스켈레톤 제작 기준](../Authoring/HumanoidSkeletonRetargetingStandards.md)을 따른다.

2026-11-29 UE 5.9에서는 `CHT_ProjectJ_Ground`의 지상 전환 표 23개에서 Pose Match 반환을 전체 후보에서 한 개로 제한해 비교했다. 다시 로드한 저장본의 D3D12 PIE 2,399프레임에서 OTM·Strafe 상태, 재생 입력·클립 및 위치가 동일했다. 대상 표 호출 36회의 중앙값은 206µs에서 198µs로 줄었고, 합계는 8.78ms에서 9.14ms로 늘었다. 성능 개선이 확인되지 않아 원본 설정으로 복원했다. 편집 세션의 첫 시도에서는 인덱스가 재생성될 때 첫 지상 선택이 비어 있어 저장본을 새로 로드한 실행을 성능 비교에 사용했다.

에디터에서 게임 월드를 시작할 때, 플레이어 AnimInstance는 지상 Chooser의 Pose Match 열이 참조하는 데이터베이스를 확인한다. 기존 비동기 인덱스 요청이 끝날 때까지 지상 포즈 선택만 보류한다. 이동 상태와 포즈 히스토리는 계속 갱신하고, 인덱스 요청이 완료되면 현재 상태를 같은 Chooser로 선택한다. 인덱싱 실패는 해당 데이터베이스 경로를 기록하고 Chooser가 남은 후보를 사용하도록 한다. 점프가 재생을 넘겨받으면 보류된 지상 선택을 폐기한다. 초기 요청이 완료되면 준비 상태 조회를 종료한다. 패키징한 게임은 Cook에서 생성한 인덱스를 사용한다.

## 입력에서 표시 포즈까지

PC 기본 걷기는 왼쪽 Ctrl 단독 탭의 해제로 토글한다. 기존 `IA_Walk`를 `IMC_Default`에 연결하고 native modifier-tap trigger와 입력 컴포넌트가 한 번만 소비한다. Shift 질주·OTM/Strafe·공중 재선택은 유지한다. 왼쪽 Alt 커서 전환과 OS/스킬 조합키 취소는 [현재 입력 기준](../../UI/README.md)을 따른다.

```mermaid
flowchart TD
    I["Enhanced Input · GAS/장비 상태"] --> A["C++ 입력 승인 · Mover 명령"]
    A --> M["Mover: 지상 이동 · Falling · 예측/복원"]
    M --> S["GT snapshot → AnimInstanceProxy"]
    S --> N["C++ 상태/전환 · Chooser 입력 · 노드별 핀 계산"]
    N --> P["ABP_Player_Master: State Controller · Pose Match · BlendStack"]
    P --> L["이동 보정 · 발 접지 · 직업 레이어"]
    L --> F["전신 몽타주 · 공통 최종 포즈"]
    F --> U["UE5 호환 몸체: 직접 재생"]
    U --> H["몸체 후처리 · 손 접촉 · 보조 뼈"]
    H --> G["장비의 Leader Pose 또는 독립 보조 평가"]
```

도식은 주된 책임 흐름이다. 실제 슬롯·레이어·보정 순서는 생산 그래프의 연결을 기준으로 한다. 전신 스킬 뒤에서 로코모션 발 보정이 하체를 다시 덮지 않아야 한다. Pose History, mounted 선택과 각 노드의 콜백 시점은 그래프에 남는다.

## 책임과 실행 시점

| 담당 | 소유하는 값과 동작 |
| --- | --- |
| PlayerState·GAS·장비 | 지속 상태, 능력·장비 권위, 공격·입력 차단과 공개 상태 복제 |
| Mover 및 native 이동 코드 | 승인된 이동 의도·속도 제한, 지상/공중 시뮬레이션, 충돌·착지와 예측 상태 |
| `UProject_JPlayerAnimInstance`·proxy | GT에서 수집한 값의 worker 전달, 상태·전환·선택 조건, 재생 요청과 노드별 계산 |
| `ABP_Player_Master` | 포즈 노드 연결, StateEntry/OnUpdate/BecomeRelevant 호출 시점, 슬롯·레이어·Pose History |
| Chooser·PSD·BlendSpace·프로필 | 후보·검색 기준·전환 출력·튜닝과 제작 데이터 |
| 표시 몸체 프로필·ABP | 직접 재생, 손 접촉 역할·소켓, 해당 몸체의 물리·추가 뼈 |
| source 정책·ABA·visual coordinator | primary source의 GT 품질 게시, 단일 메시 tick 소유권, 로컬/탑승자·게임플레이 포즈·몽타주 수명 보호 |

프레임 계산과 핀 입력은 native 상속 프로퍼티·함수를 사용한다. 마스터 BP 소유 상태 변수는 0개다. BP 중계 함수를 제거하면서 Property Access·노드 바인딩·Chooser 함수 경로도 함께 이주했다. 같은 계산 함수라도 player별 재생 시각·커브·NodeRef가 다르면 결과를 전역 캐시로 합치지 않는다. 계산을 C++로 옮겼다는 이유로 노드 평가 시점을 변경하지 않는다.

Strafe 회전 오프셋 Chooser도 `FProject_JPlayerRotationOffsetQuery`와 native enum을 소비한다. 매 입력의 BP 구조체 생성·문자열 필드 탐색을 제거했으며 실제 table context/열 binding까지 이주했다. AnimInstance 초기화·해제 시 source 유효성을 무효화하고 새 owner의 정상 GT 게시 이후에만 worker 계산을 허용한다. 원본 함수군·writer/consumer·유지한 실행 시점은 [실행 흐름 비교와 보강](Player_Animation_Flow_Review_2026-10-21.md)을 따른다.

Strafe 방향 계열은 유효한 `LocomotionProfile.StrafeDirectionPolicy`가 소유한다. 카메라 기준 이동 벡터의 각도를 앞·옆·뒤 구간으로 분류하며 기본 경계는 67.5/112.5도, 이력 유지 폭은 10도다. 일반적인 앞대각선 45도·측면 90도·뒤대각선 135도는 경계 밴드 밖에 있어 앞선 키 순서에 따라 다른 계열로 남지 않는다. 뒤대각선은 Backward 후보와 기존 회전 오프셋 커브·Steering·Warping을 사용한다. 원본의 전역 `DDCvar.StrafeStyle=1`에서 135도를 전방/후방 모두로 유지하던 선택은 프로젝트 프로필로 교체했다. 샘플 기본값과 동일하다고 설명하지 않는다. 프로필 편집 시 비유한 값·뒤집힌 구간·겹치는 보정 밴드는 데이터 검증에서 거부한다.

이 정책은 키 이름·클립 이름·입력 대기 시간에 의존하지 않으며 기존 Mover 명령에 분류 결과와 커브 오프셋을 함께 게시한다. 승인된 전방 Strafe Sprint, OTM과 공중에서 실제 진행 방향을 사용하는 계약은 유지한다. 후진에서 몸을 카메라 yaw로 강제 고정하지 않으며 기존 커브의 자연스러운 비스듬한 후진을 허용한다. 원인·사용자 재현·검증 범위는 [소스 점검과 Strafe 출발 기록](../Diagnostics/Animation_Source_Review_2026-10-23.md)을 따른다.

최종 GT snapshot은 공통 `NativeThreadSafeUpdateAnimation` 시작에서 소비한다. 엔진의 proxy `PreUpdate` 뒤에 `NativeUpdateAnimation`이 새 궤적을 게시할 수 있고, 파생 Player AnimInstance의 상태 계산은 graph traversal보다 먼저 실행되기 때문이다. 소비를 graph 노드 갱신까지 미루면 현재 Strafe 방향과 이전 프레임 궤적이 섞여, 키보드 앞뒤 반전에서 Pivot 판정 전에 Box 전환이 선택될 수 있다. native 상태 계산·공통 immutable 핀·linked layer·Chooser는 같은 최종 게시본을 유지한다. 노드별 평가 시점·방향 분류·최근 상태 유지·전환 시간·포즈 검색 후보와 재생 계약은 유지한다.

이동 방향과 최근 방향은 `UpdateNativeStates`가 입력 분류와 기존 상태 이력으로 갱신한다. 궤적의 누적 facing이 각도 경계를 넘었다는 이유로 두 값을 Backward로 덮어쓰지 않는다. 이 이중 writer는 대각선 키의 해제가 어긋날 때 최근 방향에 없던 후진을 만들어 다른 전환 행을 열었다. 누적 facing 자체와 기존 불연속 전환 판정은 유지하므로 180도를 넘는 실제 회전 정보를 정규화로 지우지 않는다.

AnimGraph 노드는 엔진의 포즈 평가·스레드·디버깅·제작 경계를 사용한다. 이 연결을 유지하는 것은 BP에 동일 상태 계산을 중복 보관하는 것과 다르다. 서버 권위와 클라이언트 표현, GT 수집과 worker 계산도 별도 책임으로 유지한다.

## 이동과 점프 계약

기본 지상 튜닝은 **Walk 165 / Run 500 / Sprint 750cm/s**다. Mover `GroundMovementSettings`는 시뮬레이션·예측의 gait 목표, `DA_Player_Profile`의 속도는 gameplay 승인 상한이다. 직렬화 호환을 위해 프로필의 `WalkSpeed` 필드 이름을 유지하지만 이는 일반 Run 상한이며 Ctrl Walk 속도가 아니다. 두 역할이 서로 제한하지 않도록 함께 튜닝한다. 가속·감속·회전 보간·공중 관성 정책은 유지한다.

프로필의 `bScaleGroundPlayRateWithSpeed=false`는 지상 BlendStack의 동적 재생률을 1.0으로 유지한다. 명시적인 에셋 `RateScale`이나 몽타주·공중 타이밍을 일괄 변경하는 기능이 아니다. 지상은 실제 `PlayerSpeed2D`를 입력받는 Stride Warping으로 보폭을 맞춘다. 원래 1.0이던 보폭 상한을 1.5로 확장하고 보간·FK 다리 길이 제한·허벅지 보정은 유지한다. 원본 재생률의 Neutral 전방 루프 평균 root 속도는 Manny 변환본 기준 Run 약 516.53 / Sprint 약 723.14cm/s이며 500/750의 평균 보폭 비율은 약 0.968/1.037이다. 전이·순간 속도·체형별 접지는 별도 검수 대상이다.

시퀀스의 `MoveData_Speed`는 게임의 목표 속도 설정이 아니다. 원본 기준 커브를 보존하므로 Neutral 전방 루프는 Run 약 500/Sprint 약 700이며 Manny 변환 후 실제 root 속도와도 구분한다. 지상 동적 배속을 끈 현재 경로는 이 커브로 재생률을 계산하지 않는다. graph-driven Stride Warping은 `PlayerSpeed2D`와 해당 평가의 실제 root-motion delta 속도 비율을 사용한다. 따라서 게임 목표를 500/750으로 조정했다고 모든 속도 커브를 그 값으로 덮어쓰지 않는다. `Enable_Warping`, 재생률 제한 커브와 기존 비지상 계산 경로는 유지하고, 향후 동적 배속 정책을 켤 때는 이 소비 계약도 함께 검토한다. 라이브러리 전체 커브·재생률과 실제 속도의 재확인은 [속도 메타데이터 점검](../Authoring/Player_Animation_Library.md#속도-커브메타데이터-재확인--2026-10-22)을 따른다.

현재는 검증된 속도·재생 템포·보폭 보정과 원본 커브를 유지한다. 미래 확장만을 이유로 커브 재생성이나 구조 변경을 선행하지 않는다. 실제로 이동 속도·새 모션·동적 배속 요구가 생기면 기존 설정과 데이터 경계를 사용하고, 변경 범위에 맞춰 보폭·전환·착지와 접지를 다시 검증한다.

Pivot의 속도 상한은 GT에서 게시한 실제 Mover gait 튜닝에 기존 overspeed 여유를 보존해 계산한다(Sprint +115cm/s, Run은 Run +225와 Sprint +15 중 큰 값). Run 전환/착지에 남은 Sprint 관성도 수용한다. 고정 700 때문에 750 Sprint에서 Pivot이 배제되지 않는다. 속도와 재생률 정책은 기존 immutable proxy snapshot으로 전달하며 worker에서 pawn/프로필을 조회하지 않는다. 각 노드의 실행 시점과 Chooser/PSD·애니메이션 원본은 유지한다.

- **OTM / Strafe:** 두 모드를 유지한다. Strafe Sprint는 전방·좌전방·우전방만 승인하며 측후방 요청은 Run 정책과 일치시킨다.
- **지상:** 기존 BP 경로와 이동 설정을 유지하고 `UProject_JGroundWalkingMode`가 공유 native 계산을 직접 호출한다. 프로젝트 Mover의 최소 API 공개로 SmoothWalking을 상속하며 엔진 solver·rollback spring은 유지한다. 현재 BP의 얇은 함수 override만 제거했고, 새 콘텐츠가 실제 BP override를 작성하면 표준 이벤트 dispatch가 이를 존중한다. 퇴역한 CMC 전용 입력·TIP·독립 MM 경로를 복원하지 않는다.2026-10-27의 설정/성능·진행 중 배포 검증은 [현재 작업](../../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)을 따른다.
- **공중:** 현재 입력·facing·승인 gait에 따라 점프 모션을 재선택한다. 같은 물리 점프의 foot과 실제 playhead 연속성을 보존하고, 새 후보가 재생 시각을 되감지 않도록 한다.
- **관성:** 공중 제어율은 가속도에 적용한다. 입력 해제나 gait 변경만으로 수평 속도를 없애지 않으며, 역방향 입력은 물리적으로 궤도를 바꾼다.
- **착지·큰 방향 전환:** Falling 회전과 착지 전환은 이동 상태·실제 재생 문맥을 사용한다. 카메라 각도 하나로 특정 클립을 강제하지 않는다.
- **네트워크:** 이동의 Independent/Interpolated 정책과 표현용 점프·착지 이벤트를 구분한다. ABP의 클립 선택은 이동·전투 결과의 권위가 아니다.

## 정지 모션과 발 접지

전신 액션은 뒤에서 갱신 중인 지상 전환 동작의 수명도 끊는다. GT snapshot은 `DefaultSlot` 몽타주의 실제 instance 수명(첫 blend-in·blend-out 포함), Mover의 gameplay root motion과 실제 Falling을 별도로 게시한다. 이동 입력 없는 액션의 예측 변위로 Start를 열지 않으며, 액션 전부터 진행 중이거나 액션 중 새로 요청된 지상 전환은 현재 이동 상태의 기존 Locomotion Loop 또는 Idle Loop로 이어 간다. 액션이 가린 Stop·강제 Flying 종료의 착지를 뒤늦게 재생하지 않는다. 액션 전부터 Stop이 재생 중이던 경우도 기존 Idle Loop 선택으로 복귀한다. 새 독립 이동이나 액션 종료 후 실제 Falling이 관측되면 기존 Stop·착지 선택을 다시 허용한다. 정지 중 새 facing의 TIP는 최근 이동 모드 OnGround·최근 이동 상태 Idle이 함께 확인될 때 복귀 예외로 허용한다. 강제 Flying 이력이 남은 프레임에서 TIP가 Land 후보를 다시 열지 않게 하며, UpperBody 장착은 전신 액션 소유권과 구분한다.

이 복귀 이력은 AnimInstance의 해당 이동 source에 속하며 owner 교체·재초기화에서 해제한다. 입력·물리 속도·기존 상태 이력 시간·몽타주 clock을 초기화하거나 스킬별 대기 시간을 추가하지 않는다. 실제 에셋과 포즈 연결은 유지하고, [액션 복귀 PIE 검사](../../../Scripts/Validation/Validate-PlayerLocomotionActionRecovery.py)로 정상 Start/Stop·출발 중 공격·공격 중 새 이동·입력 유지·기존 Stop 중 공격·취소·UpperBody·물리 점프와 강제 Flying/TIP를 구분한다.

2026-10-26에는 같은 소유권을 Idle Break와 전환 노티파이까지 보강했다. `IdleTransition`(Stop/Land/TIP), `LocomotionTransition`(Start/Pivot 등), `IdleBreak`는 공통 지상 단발 분류를 사용한다. 액션이 덮는 동안 기존 단발 선택과 대기 중인 지상 전환 요청을 회수하고 새 요청도 받지 않는다. 이전 복귀 권한의 변경 여부에 의존하지 않으므로, 이동 없이 대기하다 다시 공격해도 동일하게 처리한다. 실제 montage instance·잔여 slot weight·Mover root motion 중 하나라도 소유하면 이 계약을 유지한다.

액션 종료 후에도 승인 입력이 없는 잔여 예측 변위는 새 이동 episode를 만들지 않는다. 새 승인 이동 또는 실제 Falling은 기존 복귀 권한을 회복한다. 복귀 억제 중 TIP 예외는 최근 모드 OnGround와 최근 이동 Idle을 함께 요구해, 남아 있는 Moving 이력의 Stop 행을 다시 열지 않는다. 실제 공중 episode와 공중 플레이어의 시계는 별도로 유지한다.

Idle Break의 기존 `StateElapsedTime > 3초` 조건에는 source가 액션에 가려지지 않고 이어진 시간도 함께 적용한다. `GroundPresentationSeconds`는 액션 소유 중 0이고 해제 후 snapshot delta로 누적되며, 두 시계 중 짧은 값이 기존 3초 경계를 넘어야 한다. 따라서 공격 중 진행한 대기 시간이 즉시 새 Idle Break로 드러나지 않고, 정상 대기 후에는 다시 재생된다. 원래 상태·입력·물리·몽타주 시계를 되감거나 별도 timer/스킬별 지연을 추가하지 않는다. 초기·source 재바인딩 시에는 기존 상태 시계만 제한하도록 이력을 해제한다. 새 지상 단발 상태를 추가할 때에도 이 소유권 분류와 실제 재생 검사를 함께 확장한다. [원인·검증 범위](../Authoring/Player_Animation_Library.md#액션-복귀의-idle-break와-잔여-예측-보강--2026-10-26)를 따른다.

2026-10-22부터 `Stand Stops`는 포즈 검색 전에 native `PlayerGaitRecent`로 Run/Sprint 후보를 분리한다. 기존 속도 200 이상 조건만으로는 Run 500에서도 Sprint Stop이 검색됐다. Sprint 입력 해제와 정지가 같은 프레임에 일어나면 현재 gait가 먼저 Run으로 바뀌므로, 기존 최근 gait의 유지 계약을 사용한다. 낮은 속도의 Walk Stop, 좌우 발·방향 후보, Pose Match, 재생 시작 시각과 blend 출력은 유지한다. 이 필터는 정지 직전 안정된 gait에 대한 기준이며, Run으로 낮춘 직후 남은 모든 overspeed 조건의 외형을 보증하지 않는다.

발 IK·발 잠금·경사 보정은 Stop/Idle 전환에서 계속 평가한다. 특정 클립 이름이나 상태 진입으로 IK를 끄거나 강제로 초기화하지 않는다. 접촉 커브가 낮은 발은 기존 Control Rig의 잠금 해제와 blend-out을 따르며, 접촉한 발은 경사면 접지를 유지한다. 현재 제작 경로는 `ConfigureStandingStopGaitFilter`이며, 후보/타이밍을 바꾸지 않고 Enum 필터만 추가한다. 에디터 변경 완료 알림까지 전달해 `Modify`로 중단된 종속 검색 인덱스의 재구성을 허용한다.

정지 후보 경계는 `StandingStopFamily`, 실제 평지/12도 경사의 OTM·Strafe Run/Sprint 정지와 Idle 복귀·접촉 기반 발 잠금 해제는 [정지 PIE 검사](../../../Scripts/Validation/Validate-PlayerLocomotionStopping.py)로 확인한다. source solver의 정상 잠금 해제는 최종 대검 신발의 접지 외형까지 승인했다는 뜻이 아니다. 발바닥 형상·몸체 비율·각 클립의 시각 품질은 별도 검수한다.

## 지상 루프의 회전과 동기화

Walk/Run slopes BlendSpace는 정규화 재생 시각으로 샘플을 맞춘다. `bShouldMatchSyncPhases=true`는 Pose Search의 샘플링 계약을 유지하고, `bAllowMarkerBasedSync=false`로 런타임과 검색 모두 같은 정규화 시간 경로를 사용한다. 원본 시퀀스의 발 접촉 마커·커브·Foley는 유지한다. 새 지상 루프에 같은 정책을 적용할 때는 editor native `ConfigureNormalizedLocomotionSync`로 내부 마커 캐시까지 재계산한 뒤 저장한다. AimOffset·Lean·비활성 샘플 BlendSpace에 일괄 적용하지 않는다.

원본 5.8.3의 Run은 marker=true/phase=false, Walk는 marker=false/phase=true다. 현재 수정은 원본 Walk의 정규화 시간 정책을 Run에도 적용한 것이다. 원본 Run 설정과 완전히 동일하다고 설명하지 않는다.

UE 5.8에서 Run의 마커 기반 위상 맞춤을 켜면 leader sample의 이전 시각이 재설정되어 루트 모션 델타가 0이 되는 경로를 확인했다. 이때 물리 이동과 카메라는 회전해도 Steering/OffsetRootBone에 회전 보정이 공급되지 않아 표시 몸이 이전 방향에 남았다. Sprint→Run 조기 종료 노티파이와 별개의 원인이며, 회전 강제 reset이나 Root Offset 해제로 가리지 않는다. `GroundLoopRootMotion`은 Walk/Run의 여섯 경사 샘플을 실제 엔진 틱으로 재생해 루프 경계까지 루트 델타를 검사한다. [완만 회전 PIE 검사](../../../Scripts/Validation/Validate-PlayerLocomotionLoopTurning.py)는 물리 yaw와 표시 root를 함께 비교한다.

## 후진 중 시선 급회전

Strafe에서 카메라와 이동 방향이 함께 바뀌어도 최근 이동 방향은 Backward로 유지될 수 있다. `Run B Loco Transitions`의 기존 고속 Pivot/Box 행은 다른 방향에서 Backward로 들어오는 조건이고, 기존 Reface 출발 행은 저속·비 Pivot 조건이다. 이 둘만 있으면 후진 중 큰 회전이 감지돼도 전환 후보가 없어 Loop로 돌아간다.

`ConfigureBackwardFacingTransitions`는 기존 후진 Reface 좌우 90/180도 행에서 별도의 회전 후보 4개를 제작한다. 최근 방향 Backward와 native `EvaluateIsPivoting` 조건을 함께 요구하고, 기존 미래 시선각 필터·Pose Match·embedded PSD·시퀀스 검색 제외 구간을 재사용한다. 블렌드 시간·프로필·태그는 기존 이동 중 Pivot 행의 출력 설정을 제작 시 복사하며 저속 출발 행의 짧은 블렌드를 그대로 가져오지 않는다. 진입 시각은 Pose Match가 출력하며, `Pivot` 태그가 기존 전환 중단 규칙을 사용한다. 저속 출발·다른 방향 진입·W/OTM 선택 경로는 유지한다. 키 입력이나 클립 이름에 따른 런타임 예외, 강제 회전·IK 해제는 추가하지 않는다. 제작 함수는 PIE 중 실행을 거부하고 재실행으로 행을 중복 생성하지 않는다. 행 개수가 바뀌면 Pose Match 열의 엔진 `Initialize` 경로로 전체 column→database 매핑을 갱신하고, 변경한 embedded PSD에도 Modify/PostEditChange를 전달해 인덱스를 재구성한다. 필터 통과만으로 인덱스 연결이나 실제 재생 성공을 판단하지 않는다.

## 접지 이후의 착지 검색 구간

2026-12-17에 강한 착지의 기본 경계를 650에서 700 cm/s로 올렸다. 캐릭터 착지 이벤트와 애니메이션 선택은 동일한 하강 속도 계산과 경계 비교를 사용한다. `Scripts/Validation/Validate-PlayerLocomotionAirLanding.py`는 평지 점프 후 착지 클립이 관측되면 Heavy 선택 여부와 접지 전 구간 재생 여부를 검사한다. 방향 전환으로 피벗만 선택된 경우는 별도로 취급한다.

착지 강도는 Mover가 접지 처리 직전에 저장한 `LandingVelocity`의 하강 성분으로 정한다. 현재 `AirSequence`와 `LandingSequence`가 일치하는 접지에서만 해당 충돌 속도를 사용한다. Ground Chooser의 `EvaluateHeavyLanding`은 공중에서 지상으로 바뀌는 평가에서 이동 상태 컴포넌트의 `HeavyLandSpeedThreshold` 이상이면 Heavy를 선택한다. 기본값은 700 cm/s이며 일반 평지 점프의 발사 속도는 약 612 cm/s다. 애니메이션은 게임 스레드에서 받은 값을 사용한다. 체공 시간, 수평 속도, 직전 애니메이션 프레임의 속도는 강도 판정에 쓰지 않는다.

물리적으로 접지한 뒤 진입하는 landing 행은 전체 클립의 낙하 준비 구간을 다시 선택하면 안 된다. 2026-10-22 Shift 유지 Sprint 점프에서 실제 접지 직후 Neutral Sprint 착지가 0초부터 재생되는 것을 확인했다. 별도 Fall Loop가 선택된 기록과는 구분한다. 원본 착지 시퀀스에는 약 0.5초/1초의 공중 접근 구간도 있으며, 일부 Run Light에만 검색 제외 노티파이가 있어 전체 클립 검색의 비용만으로 안전한 시작점을 보장하지 못했다.

`ConfigureGroundedLandingSearch`는 Ground Chooser에서 `PlayerMovementModeRecent`가 InAir인 착지 전용 행을 확인하고, native Land 이벤트와 `PoseSearchBlockTransition` 시작 중 이른 시각보다 원본 한 프레임 앞부터 검색하도록 `SamplingRange`를 제한한다. 32행의 후보·출력·커브·노티파이·재생률·블렌드 설정은 유지한다. 동일 시퀀스를 공중에서 재생하는 다른 경로에는 영향을 주지 않으며, 이름별 런타임 예외나 강제 IK 해제는 추가하지 않는다. 제작 데이터가 불완전하면 변경 전에 실패하고, 재실행은 동일 결과를 유지한다. 새 착지 은행을 연결할 때도 이 제작 검사를 수행한다.

착지의 `StartTime`은 시퀀스에 새 Notify State를 넣어 고정한 값이 아니다. Ground Chooser의 착지 행 `SamplingRange`가 진입 후보 구간을 제한하고, 마지막 Pose Match 열이 현재 포즈에 맞는 검색 결과 시각을 출력 구조의 `StartTime`에 쓴다. native `SelectNativeStateAnimation`이 이를 `PlayerBlendStackInputs.StartTime`으로 전달한다. Output Struct 열의 기본 StartTime 0만 보고 항상 0초부터 재생한다고 해석하지 않는다. 기존 `PoseSearchBlockTransition`은 진입을 막는 구간이고, 사용자 `Transition To Loop` 노티파이는 재생 중 Loop 복귀 요청이며 시작 시각과 역할이 다르다.

`GroundedLandingPhase`는 실제 재구성된 embedded PSD에서 각 landing 행의 선택 가능한 포즈가 접지 부근에 있고 후보가 사라지지 않았는지 검사한다. [공중·착지 PIE 검사](../../../Scripts/Validation/Validate-PlayerLocomotionAirLanding.py)의 `PLAYER_AIR_SPRINT_THROUGH_LANDING=True`는 Shift 유지 직선/90·180도 전환을 양 회전 모드에서 검사한다. 실제 접지 이후 공중 상태 재진입·Mover의 재낙하, 착지 클립의 낙하 준비 구간 재생, 직선 Sprint 750의 속도 손실도 검사한다. 전체 클립의 시각 품질이나 모든 높이/지형의 물리 검증과는 구분한다.

## 공용 모션과 몸체 확장

공용 이동 클립은 Manny 기준으로 제작한다. 현재 서 있는 플레이어의 걷기·달리기·Sprint와 점프·착지는 [Neutral 연결 명세](../../../Scripts/Authoring/Data/PlayerNeutralLocomotion.json)와 실제 Chooser·PSD를 함께 검토한다. Relaxed 원본은 이력·비교용이다. `SKM_Manny_Simple`은 제작과 평가의 기준이다. 플레이 중에는 캐릭터의 보이는 기본 몸체가 포즈를 생성한다. 추가 수입과 중복 판별은 [라이브러리 제작 기준](../Authoring/Player_Animation_Library.md)을 따른다.

같은 Skeleton을 사용하는 `SKM_Quinn_Simple`도 모션을 직접 공유한다. 실제 6클립·두 시점·두 메시의 포즈 평가 24표본을 확인했다. 체형이 다르면 관절 위치와 발·손 접촉은 달라질 수 있다. 현재 Manny 발 Rig의 초기 길이·접지·무기 접촉을 Quinn 플레이에서도 검수하기 전까지 외형 품질까지 검증 완료로 표시하지 않는다.

새 플레이어는 [UE5 공통 골격 기준](../Authoring/HumanoidSkeletonRetargetingStandards.md)을 맞춰 기본 Mesh에서 마스터 ABP를 실행한다. 대검의 과거 Bip01 리그와 Family RTG 경로는 현행 제작에서 제외했다. 골격 불일치는 임포트 전에 해결한다. 손 접촉은 몸체·무기 프로필의 소켓과 그립 기준으로 검증한다.

UE5 호환 몸체에 추가 망토 뼈만 있다는 이유로 실시간 리타깃을 추가하지 않는다. 공유 포즈를 쓰는 일반 파츠는 LeaderPose, 독립 추가 뼈 평가가 필요한 파츠는 native CopyPose와 authored Post Process를 사용한다. 호환 Skeleton 등록만으로 기준 포즈·축·관절 길이 차이가 해결되지는 않는다.

## 현재 제작 진입점

| 항목 | 생산 경로 |
| --- | --- |
| 공통 마스터 | `/Game/Animation_Logic/ABPs/ABP_Player_Master` |
| 지상 / 공중 Chooser | `/Game/Animation_Logic/Chooser/CHT_ProjectJ_Ground`, `CHT_ProjectJ_Air` |
| 검색 Schema / Idle Branch | `/Game/Animation_Logic/PoseSearch/PSS_ProjectJ_Manny_*`, `PSD_Player_IdleBranches` |
| 공용 모션 | `/Game/Characters/Mannequins/Animations/Locomotion`, `ProjectJump` |
| 발 보정 | `/Game/Animation_Logic/Rigs/CR_ProjectJ_Manny_FootPlacement` |
| 원본→공용 모션 재제작 | `/Game/Animation_Logic/RTG_Player_UEFN_to_Manny` |
| 현재 몸체와 장비 | [직접 재생과 장비 연결](../Authoring/UAF_Presentation_Authoring.md) |
| Spellblade 기본 Mesh / 몸체 후처리 | `SK_Spellblade_Leader` / `ABP_Spellblade_Body` |

현재 생산 mirror metadata는 `MDT_Player_Manny`지만 검색·재생에 mirrored 후보를 활성화한 것은 아니다. 원본 비교 자산과 제작용 비활성 자산은 생산 후보와 구분하며, 직접 참조가 없다는 이유만으로 제거하지 않는다.

## 완료된 이관 코드와 런타임 관측 정리

2026-10-22 현재 캐릭터/애니메이션 BP·ABP 39개의 실제 그래프·함수 참조·프로퍼티 경로·연결 핀과 에디터 모듈 참조를 확인했다. 완료된 초기 이관 API `PrepareFoundation`, `RestoreFoundationTrajectory`, `RebindFoundationChoosers`, `ConfigureStandingLocomotion`, `InstallNativeLocomotionLogic`, `PreparePlayerMaster`와 그 전용 내부 helper를 퇴역했다. 옛 원본 그래프/폴더에 의존하던 초기 설치 경로이며 현재 제작 스크립트·테스트·에셋 호출은 없었다. native 설치 파일 1개도 제거했다. 새 모션 수입·소스 복원·중복 판별·Foley 변환·Manny 재제작·현재 그래프/핀/발 Rig 점검 도구와 회귀 검사는 유지한다. 에디터 이관 함수 삭제를 런타임 FPS 개선으로 해석하지 않는다.

런타임에서는 최초 로컬 제어 여부 중복 대입과 전달만 하던 `SourceActorTransform` 멤버를 제거했다. transient `PlayerCharacterProperties`에서 소비처가 없던 `CurrentMaxDeceleration`, `JustLanded`, `SteeringTime`, `GroundLocation` 4필드와 writer를 제거했다. 실제 착지 판단은 기존 이동 모드 경계·속도·Mover 착지 이벤트가 소유하며 변경하지 않았다. `CurrentMaxAcceleration`은 native 계산에서 소비되고, 가속 관측은 기존 검사에서 사용하므로 이번 정리에서 유지한다. Ragdoll 필드도 현재 마스터 그래프의 바인딩이 있어 보존하며, 기능 완성을 의미하지 않는다.

진단용 BlendStack 노드 순회는 매 outer graph 업데이트에서 수행하지 않는다. 프록시는 완료된 traversal의 revision/frame만 기록하고, 컨트롤러·무기 진단·네트워크 검증이 `GetPlaybackSnapshot`을 요청할 때 `GetProxyOnGameThread`의 병렬 작업 완료 경계에서 읽는다. 같은 revision의 추가 조회는 캐시를 재사용하고, 한 프레임의 여러 traversal도 revision으로 구분한다. `CaptureFrame`은 요청 시각이 아니라 실제 마지막 traversal 시각이다. 예산에 의해 갱신을 건너뛰거나 메시가 정지돼도 새 프레임으로 꾸미지 않는다. `ResultLastChangedFrame`과 변경 여부는 마지막 관측 대비 결과이며 관측하지 않은 이력을 재구성하지 않는다. owner 재초기화 시 관측 캐시·revision·frame을 비운다. 이동·검색·BlendStack·발 보정 계산의 실행 시점은 유지한다.

[진단 관측 PIE 검사](../../../Scripts/Validation/Validate-PlayerPlaybackObservation.py)는 기존 컨트롤러 진단 명령을 사용해 같은 traversal의 반복 조회, 테스트용 메시 일시 정지 중의 실제 관측 나이, 재개 후 갱신을 확인한다. 일시 정지는 테스트 인스턴스에만 적용하고 원래 상태를 복원한다. production의 상태/클립별 IK 해제나 강제 reset은 추가하지 않는다. native 회귀에는 stale 관측과 owner 재초기화 검사도 포함한다.

### 5.9 로코모션과 군중 검증

궤적의 누적 회전각과 마지막 예상 방향은 같은 샘플을 사용한다. 스티어링 커브는 한 번의 AnimInstance 갱신 중 같은 시퀀스와 재생 시각에 한해 재사용하며, 소스 교체와 다음 갱신에 초기화한다. OTM 조준 스프링은 유효한 목표 회전과 현재 회전이 정확히 같고 각속도가 0일 때만 계산을 생략하고 오일러각을 정규화한다.

Strafe는 게임 스레드에서 이동 모드와 방향만으로 고정 커브를 선택할 수 있을 때 선택 결과를 재사용한다. 각도별 값은 입력마다 평가한다. Chooser 변경, 편집기 디버그, 동적 입력은 일반 평가 경로를 유지한다.

`ProjectJ.Locomotion.ReuseSamples`, `ProjectJ.Locomotion.SkipSettledOTMAimSpring`, `ProjectJ.Mover.CacheStrafeRotationCurve`는 기본 1이다. 0은 원래 계산과 비교할 때만 사용한다. [2026-12-17 회귀 검증](../../Performance/Reports/ProjectJ_Optimization_2026-12-17.md)에서 세 분기를 제거한 후보를 시험했으나 긴 프레임이 늘어 기존 구현을 유지했다.

[2026-12-12의 포즈 갱신 비교](../../Performance/Reports/ProjectJ_MMO_Implementation_2026-12-12.md)는 이전 숨김 리더 구조에서 수집했다. 당시 실험의 전용 설정은 퇴역했다. 현재는 [캐릭터 애니메이션 예산](../../../Source/Project_JCharacter/Private/System/Project_JCharacterAnimationBudgetSubsystem.cpp)의 `ProjectJ.AnimationBudget.VisibleLeaderMaxAdmissions`이 보이는 일반 플레이어 갱신 수를 제한한다. 첫 포즈와 게임플레이 요구는 별도 기준으로 처리한다.

이전 ABA 수치와 현재 직접 재생 결과를 비교할 때는 포즈 소유자와 가시성, 의상 파츠 수, 실제 평가 주기를 함께 확인한다. [현재 검증 기준](../../Performance/CaptureGuides/ProjectJ_MMO_System_Validation_2026-12-15.md)을 따른다.

`ProjectJ.AnimationBudget.NearPosePriority=1`은 기존 ABA 월드 패스에서 Near 범위의 카메라 관측 대상, 로컬 플레이어를 향한 NPC 위협, 같은 파티에 중요도를 부여하는 실험 설정이다. 로컬과 판정에 필요한 포즈는 기존 보호 경로를 사용한다. `Measure-RenderedCrowd.ps1`의 `-LocomotionMetrics`는 캐릭터별 마지막 소스 포즈 평가 이후 경과 프레임, 관측자 거리 등급, 물리 공중 상태 및 평가 결과를 기록한다. 평가 상태 지연은 기록에 처음 일치한 표본에서 읽는다.

`-CrowdLayout Dense|Dispersed`, `-CrowdDistance Near|Far`, `-CrowdLocomotion OTM|Strafe`로 50·100·200명 렌더 시나리오를 실행한다. 원거리 NPC 공유 실험은 `-AmbientNPCMode Independent|Shared`와 `-AmbientNPCCount`를 함께 사용한다. 실제 비전투 NPC를 같은 스켈레탈 메시끼리 최대 여덟 개씩 묶고, 동일한 이동 입력을 주면서 Leader Pose와 독립 재생을 비교한다. 실험 후반에 각 NPC의 독립 포즈로 돌려보낸다. 이 실험의 수명은 렌더 검증 월드에 한정된다.

2026-11-29 UE 5.9 Preview 2의 동일 빌드 대조에서 원격 소스 포즈 경과의 p95는 50명 근거리 밀집에서 497→11프레임, 50명 원거리 분산에서 1,529→11프레임이었다. 두 조건 모두 물리적 점프·착지 100건 중 포즈가 반영한 건수가 10→100으로 늘었다. 프레임 시간 중앙값은 각각 41.85→42.04ms, 14.31→14.11ms였다. 200명 근거리 밀집·분산에서는 4개 오프스크린 슬롯 기준 p95가 46~47프레임이고 프레임 시간 중앙값은 약 73ms였다. 합성 캐릭터의 렌더 부하와 2인 리슨 서버 PIE의 움직임 검증은 별도 실행이다.

같은 50명 추적을 Pose Search 타이머로 다시 읽었다. 원거리 분산 Strafe에서 포즈 우선순위가 켜지면 실제 전체 탐색이 147→869회, 누적 CPU가 12.78→91.87ms였다. 활성 측정에서 플레이어 AnimInstance 게임 스레드 갱신은 28,395회였다. 기존 안정 루프는 재생을 이어가며, 앞·뒤 Run 전환 표가 원거리 선택 비용 대부분을 차지했다. 더 많은 점프·착지를 실제로 표시한 결과와 함께 해석하며, 원거리 전환을 임의의 타이머로 다시 제한하지 않는다.

비용이 큰 여러 지상 전환 표가 공유하는 내장 `PSD Locomotion Transitions` 하나를 대상으로 UE 5.9의 PCA KD-tree(16성분, 후보 64개)를 PIE 메모리에서 시험했다. 첫 시험에서는 인덱스 재생성 때문에 초반 전환이 비었고, 예열 후 다시 연 PIE의 2,399프레임에서 선택 클립·시작 시각·상태·위치·양발 위치가 기준과 일치했다. 지상 선택 CPU 중앙값은 213→220µs, 누적은 6.80→6.82ms였다. 충분한 절감이 확인되지 않아 저장된 Brute Force 설정을 유지했고 Chooser 패키지의 SHA-256도 대조했다. [Epic Animation Budget Allocator](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-budget-allocator-in-unreal-engine), [Epic Rewind Debugger](https://dev.epicgames.com/documentation/unreal-engine/motion-matching-debugging-in-unreal-engine), [O3DE Motion Matching 구현](https://github.com/o3de/o3de/blob/development/Gems/MotionMatching/README.md), [Ubisoft La Forge 연구](https://www.ubisoft.com/en-us/studio/laforge/news/6xXL85Q3bF2vEj76xmnmIu/introducing-learned-motion-matching)

200명 근거리 밀집에서 `-ConsoleCommands 'a.Budget.MaxTickedOffsreen 8'`을 사용한 시험은 p95 23프레임, 전환 반영 313/400건, 프레임 시간 중앙값 73.53ms였다. 4개 슬롯의 전환 반영은 245/400건이었다. 슬롯 수 확대는 하드웨어별 추가 비교를 위한 시험 설정이다.

원거리 NPC 공유는 밀집·분산 모두 NPC 100명 중 87명의 공유 포즈와 이후 100명의 독립 재생 복귀를 확인했다. 프레임 시간 중앙값은 밀집 17.02→17.09ms, 분산 17.74→17.08ms였다. 기본 런타임은 독립 재생을 사용한다.

#### 마스터 ABP의 UAF 평가

새 캐릭터·직업·라이더 제작 및 선택 검증은 [UAF 제작·에이전트 작업 순서](../Authoring/UAF_Presentation_Authoring.md)를 따른다.

마스터 ABP의 Blend Stack은 클립 선택 이후의 갱신, 재생 시간, 동기화, 노티파이를 계속 소유한다. Windows 게임과 에디터의 UAF 평가 노드는 현재 샘플을 로컬 포즈로 디코딩하고 워핑과 가중치 블렌딩을 거쳐 결과를 한 번 게시한다. 지원 여부는 모든 샘플에서 먼저 확인한다. 호환되지 않는 그래프, 미러, Blend Space, Additive, 저장 포즈, LOD 매핑은 기존 Blend Stack으로 평가한다. 전용 서버의 판정과 몽타주 정책은 기존 경로를 사용한다.

`ProjectJ.Animation.UAFBlendStack 0`은 기존 ABP 평가다. `1`은 이전 UAF 이동 평가, `2`는 두 샘플 이상일 때만 이전 UAF 이동 평가, `3`은 최적화 이동과 호환 몽타주·직업 샘플을 평가하는 기본값이다. 인접한 워프는 기존 솔버와 템포럴 상태를 같은 작업 포즈에서 사용한다. 쿠킹된 시퀀스는 압축 트랙을 본과 연결하는 계획만 재사용한다. 본 컨테이너, 메시 또는 LOD 변경 시 계획을 폐기하며 재생 시각별 포즈는 매 평가에서 다시 계산한다.

같은 Development 패키지에서 `Measure-RenderedCrowd.ps1`에 `-Executable`, `-LocalPlayer`, `-Movement`, `-CrowdLayout Dense|Dispersed`, `-Trace`를 주고 `-ConsoleCommands 'ProjectJ.Animation.UAFBlendStack 0'`과 `3`을 교대한다. `ProjectJ_UAF_Actor` 로그로 실제 UAF 평가에 들어간 소스 메시를 확인한다. 프레임 시간과 게임 스레드 시간은 `frames.csv`, 워커의 Blend Stack·디코딩·워핑은 Unreal Insights에서 읽는다. `ProjectJ.Animation.UAFDecodeAudit 1`은 같은 쿠킹 클립의 본 변환을 기존 UAF 디코더와 대조하는 검증 옵션이다. 성능 추적에서는 이 옵션을 끈다.

2026-11-30 이동 평가 비교에서 50·200명 모두 실제 UAF 평가에 들어갔다. 50명 밀집·분산의 Blend Stack 호출당 평균 CPU는 각각 11.7%, 9.6% 줄었고, 200명은 15.0%, 15.3% 줄었다. 전체 프레임 중앙값의 변화는 −0.14~+0.78ms였고, 50명 실행의 게임 스레드 p95는 증가했다. 당시 기본 평가 값은 `0`이었다. 쿠킹된 로코모션 15개 클립, 20개 디코딩 계획의 LOD 0 본 변환을 대조했고 허용 오차를 넘는 차이는 없었다. 검증 원자료의 `WarpUAF59C_*` 추적과 요약은 로컬 중앙 보관 목록에서 찾을 수 있다.

#### 전투 몽타주와 직업 레이어

마스터에 기존 슬롯을 유지하고 슬롯 출력에 UAF 평가 노드를 연결한다. 엔진이 게시한 몽타주 샘플의 시각·가중치와 기존 재생 소스의 포즈를 사용한다. UAF는 시퀀스 포즈를 디코딩하고 슬롯 가중치를 적용한다. 시퀀스 및 몽타주 커브와 루트 모션 속성은 같은 입력에서 평가한다. 엔진의 슬롯 갱신, GAS 재생·완료·취소, Mover 루트 모션, AnimNotify 및 Sequencer 적용은 기존 소유자가 수행한다. 활성 블렌드 프로필, 애디티브, 컴포지트, 미지원 LOD는 슬롯 전체를 기존 ABP에서 평가한다. `ProjectJ.Animation.UAFSlotAudit 1`은 한 번만 평가한 소스 포즈를 양쪽 슬롯 평가에 공급하고 본·커브·속성을 검사한다.

스펠블레이드와 대검은 기존 `CombatUpperBody` 링크드 레이어를 사용한다. 장비 DA, 전투 스타일, 콤보, 공격 정의, 직업별 레이어 선택은 기존 경로에서 이루어진다. 호환 블렌드 스페이스는 플레이어의 Sync 기록에서 현재 클립과 가중치를 받아 평가하며, 본별 스무딩·미러·애디티브는 기존 샘플러를 사용한다. 가중치가 정확히 1인 단일 시퀀스는 다중 포즈 블렌드 버퍼 없이 평가하며 커브 필터와 기존 속성 블렌딩 규칙을 사용한다. 직업 본 마스크와 손 보정은 기존 그래프가 평가한다. 대검의 연결이 없는 시퀀스 노드는 제작 에셋에 보존했다.

전용 서버는 기존 슬롯 경로를 사용한다. 베이크가 있는 공격은 몽타주 시각과 Mover 앵커로 서버 스윕을 평가한다. 라이브 소켓 공격은 기존 게임플레이 포즈 갱신을 사용한다. 공격별 판정 경로는 각 공격 정의의 베이크 설정과 해시 검증을 따른다. [서버 판정과 베이크](../../Combat/README.md) · [Epic의 링크드 애니메이션 레이어](https://dev.epicgames.com/documentation/unreal-engine/animation-blueprint-linking-in-unreal-engine) · [ozz-animation 로컬 포즈 블렌딩](https://github.com/guillaumeblanc/ozz-animation/tree/master/samples/blend) · [Ubisoft의 모션 매칭 연구](https://www.ubisoft.com/en-us/studio/laforge/news/6xXL85Q3bF2vEj76xmnmIu/introducing-learned-motion-matching)

전투 표현 적용 뒤 같은 Win64 Development 패키지에서 별도 옵션을 주지 않은 기본 `3`과 명시한 `0`을 비교했다. 50·200명 밀집과 분산 네 조건에서 이동 Blend Stack 호출당 평균은 12.8~20.6% 줄었다. 병렬 애니메이션 작업당 평균은 −0.06~+2.35%, 전체 프레임 중앙값은 −0.07~−0.31ms 변했다. 원자료는 중앙 보관 목록의 `MasterPose59_*`에 있다. 스펠블레이드의 실제 Light01 및 대검 몽타주 6종은 슬롯 감사와 포즈 회귀를 통과했다. 전용 서버 판정 회귀와 2클라이언트 루프백 스펠블레이드 타격 2건을 확인했다.

대검 전투 이동은 실제 `ABP_Greatsword_Basic` 링크 활성화와 UAF 블렌드 스페이스 408회 실행을 확인했다. 긴 대기 구간에서는 ABP 대 ABP도 서로 다른 Idle Break를 골랐다. Idle Break 전에 입력을 시작한 대조에서는 599프레임의 이동 재생 기록과 캡슐 위치가 일치했고, 비교한 전투 이동 구간에서 오른손 위치 차이는 최대 0.000008cm였다. `MasterJobWalkD` 검증 기록에 두 조건을 보존했다.

#### 조준, 라이더 및 래그돌의 포즈 평가

마스터의 `AimOffset`과 `AdditiveLeans`는 기본값 `ProjectJ.Animation.UAFMeshSpaceAdditive 0`에서 엔진의 메시 공간 애디티브 노드로 합성한다. 이동·직업·몽타주 평가의 기본값은 `ProjectJ.Animation.UAFBlendStack 3`이다. 이 모드에서 `ProjectJ.Animation.UAFMeshSpaceAdditive 1`을 선택하면 호환 입력의 합성에 이전 UAF 커널을 사용할 수 있다. 두 경로를 동일한 `ProjectJ_MeshSpaceAdditiveEvaluate` 타이머로 비교한다. `ProjectJ.Animation.UAFAdditiveAudit 1`은 UAF 커널이 활성일 때 같은 입력의 본 포즈를 엔진 결과와 대조한다. 성능 측정에서는 감사를 끈다. 가중치와 두 입력 포즈의 갱신, Dead Blending과 루트 공간 애디티브는 기존 노드가 담당한다.

조준 합성만 바꾼 60Hz PIE 재현 13개가 통과했다. 이동·경사 정지·착지와 카메라 조준을 바꾸며 실제 Light01을 재생한 구간에서 측정 본 위치의 최대 차이는 0.00023cm 미만이었다. Light01의 슬롯과 몽타주 재생 시각이 일치했고 대검 몽타주 6개와 모의 50ms 지연·2% 손실 환경의 Light01도 통과했다. 두 실행의 임의 Idle Break 선택에는 차이가 있어서 착지와 경사 정지 동작이 진행되는 구간을 따로 비교했다. 전용 서버 베이크 판정과 대검 라이브 소켓 포즈 수명 검사가 통과했고, Iris 클라이언트 2개를 사용한 스펠블레이드 타격에서 보스 체력이 25,000에서 24,980으로 줄었다.

같은 Win64 Development 패키지에서 1280×720 오프스크린 렌더 군중을 10회 실행했다. 양쪽에 UAF 모드 `3`을 두고 메시 공간 애디티브 선택만 바꿨다. 엔진 노드로 돌아갔을 때 조준과 기울기 합성 구간의 호출당 평균 변화는 −2.37~+0.05%였다. 아래 음수는 엔진 경로에서 시간이 줄어든 경우다. 워커 합계에는 평가 횟수 변화도 반영된다.

| 군중 | 병렬 평가 1회 평균 | 초당 워커 타이머 합계 | 프레임 p95 변화 |
| --- | ---: | ---: | ---: |
| 50명 밀집 | −2.18% | −2.41% | +0.07ms |
| 50명 분산 | −1.14% | −0.07% | −2.04ms |
| 200명 밀집 A | −0.03% | −0.23% | −0.94ms |
| 200명 밀집 B | −1.97% | +2.89% | −2.47ms |
| 200명 분산 | +1.04% | −0.78% | +3.07ms |

200명 밀집 A와 B는 실행 순서를 바꾼 반복이다. 전체 병렬 CPU와 프레임 지연의 일관된 감소는 확인되지 않았다. 기존 엔진 구현을 재사용하고 측정한 포즈와 재생 시각이 일치해 메시 공간 합성의 기본값은 `0`으로 정했다. 이 군중은 실제 메시를 생성하며 접속 클라이언트와 탑승·래그돌 혼합 부하는 포함하지 않는다. 중앙 보관 목록의 `AddKernel59_*` 트레이스와 `AdditiveKernelCrowdPairs.json`에 비교 근거가 있다. 200명 밀집 A는 두 모드의 대표 원본 트레이스를 보관하며, 반복 B는 `Saved/Validation/WholeProjectAudit_20261013/AddKernel59_200_Dense_B_Mode{0,1}`의 타이머·프레임 CSV와 실행 결과를 보존했다.

같은 패키지의 200명 근거리 분산은 근접하지 않게 배치하는 테스트로, 측정 중앙값에서 몸체 200개 모두 LOD0이었다. 엔진 합성의 p95는 첫 비교에서 85.43ms, UAF 합성에서 82.35ms였다. 실행 순서를 바꾼 반복에서는 82.41ms와 83.31ms로 결과 방향이 바뀌었다. 양쪽 실행에서 느린 구간은 200명에게 동시에 공격을 입력한 5단계였고, 그 단계 밖의 p95는 네 실행 모두 72.0~73.0ms였다. 현재 증거는 동시 공격 부하에 민감한 프레임 구간을 재현하며, 특정 합성 방식의 성능 회귀를 재현하지 못했다. 중앙 보관 목록의 `FootSupport59_200_Dispersed_B_*`와 `FootSupport59-Summary.json`을 참조한다.

`DA_RiderProfile_Dragon`이 연결하는 `ABP_Rider_Dragon`의 `MountedLocomotion`은 UAF 시퀀스 평가를 사용한다. 탑승 승인, 비동기 레이어 로딩과 해제, 안장 위치와 하차 시 소유권은 기존 마운트 경로에서 처리한다. 래그돌 그래프는 클립과 호환 블렌드 스페이스 평가에 UAF를 연결했다. 시퀀스 Evaluator는 노출 시각 대신 엔진에서 실제 평가에 사용한 시각을 읽는다. 래그돌 진입을 구동하는 플레이어 런타임과 물리 스냅샷 기반 복구는 별도 범위이며 클립 연결로 검증되지는 않는다.

발 접지 후처리는 신발·의상별 접촉점의 평면 간격을 계산하면서 최대 보정량을 구한다. 작업 포즈에서 별도의 점 배열 작성과 디버그용 재순회를 생략한다. 마스터의 Control Rig·LegIK는 기존 풋플랜트 상태와 충돌 입력을 공유한다. 공용 소스 모션 변환은 제작 단계에서 수행한다. [Epic의 Control Rig 애니메이션 노드](https://dev.epicgames.com/documentation/en-us/unreal-engine/control-rig-in-animation-blueprints-in-unreal-engine) · [Epic의 IK 리타깃](https://dev.epicgames.com/documentation/en-us/unreal-engine/ik-rig-animation-retargeting-in-unreal-engine)

2026-11-30 조준·라이더 평가 적용 후 같은 Win64 Development 패키지에서 50·200명 밀집·분산을 각 한 번씩 `0`과 기본 `3`으로 비교했다. 이동 Blend Stack의 호출당 CPU가 9.7~17.1% 감소했다. 전체 병렬 애니메이션의 작업당 평균은 50명 밀집 −1.6%, 분산 +2.4%, 200명 밀집 +3.6%, 분산 +2.5%였다. 실제 초당 누적 워커 CPU의 변화는 각각 −0.6%, +2.6%, +3.6%, +2.4%였다. 이 실행은 오프스크린 렌더 군중이며 탑승 군중과 래그돌 물리 부하는 포함하지 않는다. 원자료는 중앙 보관 목록의 `ProcPose59_*`에 있다.

같은 입력으로 스펠블레이드 이동·경사 정지·착지·실제 Light01의 비교 본 변위는 최대 0.00009cm 미만이었다. 대검 몽타주 6종, 지연을 적용한 리슨 서버의 스펠블레이드 재생, 발 접지와 리타깃을 포함한 네이티브 테스트 10개를 통과했다. 스펠블레이드 전용 서버 루프백에서 2건의 실제 판정과 보스 체력 25,000에서 24,980으로의 변화를 관측했다.

대검 1타는 전용 서버에서 라이브 포즈 요청을 유지한다. [판정 시점 전후](../../Performance/Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#L323)에는 본을 갱신하고 다른 소비자가 있으면 전체 평가를 유지한다. 전체 평가와 비교해 소켓 위치와 방향이 일치했다. 두 경로 모두 메시 공간에서 끝점이 움직이지 않아 실제 타격 범위 검증이 필요하다. 이전 2클라이언트 피해 시험은 관측 단계에서 시간 초과됐다.

와이번의 실제 탑승·하차를 스펠블레이드와 대검에서 각각 ABP 두 번과 UAF 한 번으로 비교했다. 레이어 연결·해제는 같은 시뮬레이션 프레임에 이루어졌다. `ANIM_Rider_Idle`을 같은 재생 시각에서 156회 대조해 본·커브·속성 허용 오차 초과가 0건이었다. 전환 구간 비교에서 가장 큰 본 위치 차이는 스펠블레이드 ABP 반복 0.220cm, ABP/UAF 0.220cm와 대검 6.621cm, 6.455cm였다. 이 대조는 동일 블루프린트에서 `0`과 `3`을 각 시나리오 시작 직전에 명시했다.

#### 마스터 그래프 옵션 점검

마스터·스펠블레이드·대검·드래곤 라이더 ABP의 멀티스레드 업데이트가 켜져 있고 루트 모션 모드는 `RootMotionFromMontagesOnly`다. 전신 슬롯의 `Always Update Source Pose`는 스킬이 하체 포즈를 덮는 동안에도 이동 상태와 재생 시간을 진행시킨다. 기존 슬롯 정리 명령과 구조 회귀는 올바른 UAF 슬롯 노드가 연결됐을 때 그 노드의 출력에서 레이어 순서를 검사한다. 기존 회귀의 슬롯 직접 연결 가정 때문에 실패했던 전신 합성과 상체 마스크 검사를 복구했다. [Epic 슬롯 옵션](https://dev.epicgames.com/documentation/unreal-engine/animation-slots-in-unreal-engine) · [Epic 루트 모션](https://dev.epicgames.com/documentation/unreal-engine/root-motion-in-unreal-engine)

마스터의 전신·발·기울기 그래프에는 이미 저장 포즈가 있다. 조준과 전신 전환의 기존 Inertialization 및 Dead Blending, 본별 마스크와 루트 가중치, 레이어 공유 및 LOD는 두 측정군에서 동일하게 사용했다. 별도 전환을 추가하면 진입 가중치나 노티파이 수명이 달라질 수 있다. 발 접지 Control Rig는 현재 로컬 공간으로 입력 포즈를 전달한다. 추가로 비용을 줄이려면 기존 거리·중요도 정책을 기준으로 평가 횟수와 평가당 비용을 따로 보는 편이 적합하다. LOD 경계를 왕복할 때는 첫 접지와 재활성화 시의 발 잠금 상태를 함께 검증해야 한다. [Epic 전환·레이어 합성 옵션](https://dev.epicgames.com/documentation/unreal-engine/animation-blueprint-blend-nodes-in-unreal-engine) · [Epic 스켈레탈 컨트롤 LOD](https://dev.epicgames.com/documentation/unreal-engine/animation-blueprint-skeletal-controls-in-unreal-engine)

패키지 트레이스에서 `Blend by Enum` 노출 핀의 Blueprint VM 호출을 확인했다. 해당 핀의 함수·갱신 단계를 확인한 뒤 Fast Path를 비교할 수 있다. 탑승 선택을 바꿀 경우에는 현재 프록시 스냅샷을 같은 갱신 단계에서 읽고 진입·하차 시 선택 프레임이 일치하는지 함께 확인한다. [Epic 애니메이션 최적화](https://dev.epicgames.com/documentation/unreal-engine/animation-optimization-in-unreal-engine)

#### 발바닥 보정과 본별 블렌딩

`Procedural_Feet`의 Manny Control Rig는 `contact_l`과 `contact_r` 커브로 접지 상태를 읽고, 경사·높이·발 잠금을 계산한다. 입력 포즈는 로컬 공간으로 전달되고 UE 5.9의 기본 Pose Adapter를 사용한다. 이 엔진 버전의 Pose Adapter 경로는 노드의 본 전달 목록을 소비하지 않는다. 커브 전달을 끄거나 본 목록을 지정하는 설정은 이 경로의 최적화로 사용하지 않는다. [Epic의 Control Rig 옵션](https://dev.epicgames.com/documentation/unreal-engine/control-rig-in-animation-blueprints-in-unreal-engine)

외형별 최종 발바닥 보정은 각 발의 접촉 표본에 필요한 고유 본과 영향 슬롯을 Required Bones에 맞춰 준비한다. 평가마다 해당 본의 컴포넌트 공간 변환을 한 번씩 조회해 여러 접촉점이 공유한다. 소켓과 유효 표본이 있는 발에서만 충돌 쿼리를 준비한다. 발 고정 좌표, 발바닥 높이 계산, 경사 법선과 Two Bone IK 규칙은 기존 입력과 순서를 따른다. 새 외형은 기존 발바닥 데이터로 같은 경로를 사용한다. 접지 연구에서도 잠금과 해제의 연속성은 지지 위치와 함께 품질 기준으로 삼는다. [Ubisoft의 예측형 발 IK 발표](https://www.gdcvault.com/play/1023009/AI-Pathfinding-Techniques) · [SIGGRAPH의 Footskate Cleanup](https://graphics.cs.wisc.edu/Papers/2002/KSG02/)

Win64 Development 200명 패키지에서 발바닥 보정의 호출당 평균은 근거리 밀집 11.59~12.02µs에서 7.70µs, 근거리 분산 10.99~11.58µs에서 8.20µs, 원거리 배치 14.08µs에서 10.40µs였다. 같은 UAF 모드와 메시 공간 애디티브 옵션을 사용했다. 전체 프레임 p95는 새 패키지의 두 근거리 실행에서 감소했고, 원거리 배치에서는 60.69ms에서 61.08ms였다. 원거리 실행의 몸체 LOD 중앙값도 LOD0 200개여서 별도 LOD1 이상 품질 검수가 필요하다. `FootSupport59-Summary.json`과 중앙 보관 목록의 `FootSupport59_*`에 원자료가 있다.

스펠블레이드의 고정 60Hz 이동·착지·걷는 도중 실제 Light01 비교에서 관측한 손발 좌표가 일치했다. 12도 경사 정지의 최대 위치 차이는 약 0.000008cm였다. Light01의 몽타주와 재생 시각·슬롯 가중치도 일치했고 직접 샘플링한 136개 발에서 84개가 양의 보정량을 적용했다. 대검 기본 몽타주 6개는 통과했다. 대검 신발 지지면 검사에 사용한 PIE 아바타는 Manny만 로드했으므로 해당 검사는 보류로 기록했다.

상체 장비 레이어와 이동 복귀에 쓰는 하체 레이어는 본별 마스크의 경계, 커브 정책과 루트 모션 가중치가 서로 다르다. 기존 노드는 스켈레톤·Required Bones별 가중치를 캐시하고 호환 빌드에서 기본 ISPC 커널을 사용한다. 현재 분리와 블렌드 순서는 각 레이어의 입출력 계약이다. 비용을 다시 비교할 때는 본별 필터 타이머와 하위 포즈를 포함하는 그래프 타이머를 함께 확인한다. [Epic의 본별 블렌딩](https://dev.epicgames.com/documentation/unreal-engine/animation-blueprint-blend-nodes-in-unreal-engine) · [ozz-animation의 관절별 블렌딩 예제](https://github.com/guillaumeblanc/ozz-animation/tree/master/samples/partial_blend)

#### 밀집 전투에서 원격 포즈를 다시 쓰는 조건

월드가 각 관찰자와 캐릭터 사이의 거리를 프로필 기준으로 등급화한다. 원격 공격의 시각 품질은 이 등급과 현재 포즈 요청을 함께 사용한다. 클라이언트의 효과 품질 0·1에서 적격 메시가 32개 이상일 때 적용한다. 판정용 포즈가 필요하면 거리 등급보다 판정 요청을 우선한다. 현재 원격 후처리는 거리와 판정 요구, 해당 메시의 생략 허용 조건에 따라 달라진다. 로컬·필수 접촉과 생략 해제 직후 복원은 [기본 몸체 검증](../../Performance/Reports/ProjectJ_Direct_Body_Optimization_2026-12-15.md)을 따른다.

언리얼은 애니메이션을 일시 정지한 동안에도 본 갱신을 호출할 수 있다. 포즈를 재사용하려면 직전 프레임에 실제 애니메이션 틱이 있었고 현재 몽타주와 LOD가 같아야 한다. 일시 정지 또는 본 갱신 중단으로 틱이 끊기면 재개 첫 프레임에 포즈를 다시 계산한다. 긴 틱에서 실제로 계산한 포즈는 다음 짧은 프레임에 재사용할 수 있다. 평가를 생략한 갱신에서는 발 접지 입력을 준비하지 않는다. 같은 프레임에 실제 평가가 다시 요청되면 접지 입력을 준비한다.

[실행 조건과 대조 결과](../../Performance/Reports/ProjectJ_MMO_CPU_2026-12-14.md)에는 렌더링 측정과 자동화 검증을 구분해 기록했다.

#### 공중·액션·중단 회귀

공중 PIE 검사는 각 모드의 첫 점프 전에 지상 전환과 발도 완료를 확인한다. OTM으로 이미 낙하 중일 때 들어온 전투 전환 입력도 따로 검증한다. 공중 Strafe는 지상에서 설정한 모드를 점프 중에 이어가는 경로다. 공중·중단·액션 검사는 PIE의 개방된 바닥에서 실행하고 종료할 때 시작 위치와 바닥 크기를 복원한다. 기존 중단 시험 경로의 맵 콜라이더는 이동 입력 중 전진을 막고 있었다. 개방된 바닥에서 기존 달리기 500cm/s와 질주 750cm/s 기준을 확인한다.

액션 복귀 검사는 장비로 확정된 전투 스타일의 T를 사용한다. Spellblade는 지상 Finisher에서 이동을 복구하고, Greatsword는 T로 강제 Flying에 들어갔다가 기존 종료 정책에 따라 Walking으로 복귀한다. 두 직업 모두 이동을 유지한 상태의 복귀와 입력을 뗀 뒤 Stop·Idle까지 검증한다.

## 검증과 남은 범위

2026-11-30 UAF·발바닥 보정 판본은 Editor와 Win64 Development Game의 직접 UBT 빌드, 선택 에셋 검사 8개와 입력 확인 13개, 새 Cook·Stage를 통과했다. 발바닥·본 갱신·전용 서버·공용 그래프의 집중 자동화 5개가 성공했다. `FootSupportFocused/index.json`, `UAFMaster_StageFootSupport/process.json`, 위 군중 실측 요약을 함께 사용한다. 스펠블레이드 실타격과 대검의 라이브 소켓 수명은 확인했고, 대검 2클라이언트 피해 확정은 관측 단계에서 시간 초과됐다. 물리 래그돌 진입·복구, 대검 전용 신발 지지면, LOD1 이상 몸체, 대형 실접속·Shipping·다른 렌더러는 별도 검증이다.

2026-10-22 완료 후 정리 기준 direct Editor UBT, native **87개**(실패·경고·미실행 0)와 import/복원 Python **19개**가 통과했다. BP/ABP 39개를 다시 컴파일하고 파일 해시 동일을 확인했다. 실제 지상·후진/전방 회전·공중/착지·루프 회전·전신 몽타주와 진단 관측 수명을 재검증했다. 당시 Linker 경고가 있던 옛 독립 샘플 BP는 이후 사용자의 용도 폐기 확인과 참조 재검사를 거쳐 퇴역했다. 남은 BP/ABP 38개와 현재 마스터 구조를 유지한다. 구체적 수치·후속 검증·남은 범위는 [라이브러리 정리 기록](../Authoring/Player_Animation_Library.md)을 따른다. 아래 수치는 각 이전 수정 시점의 결과다.

후속 최종 점검은 native 회귀 67개와 엔진 문자열 검사 3개, **70개 모두 성공, 경고·실패·미실행 0개**다. 원본의 실제 질의 반환값 910개와 native 계산, 회전 Chooser 36조합도 확인했다. 한국어 초기화 검사 조건과 첫 연결의 Iris 모듈 로드 경계를 보강했고, 새 네트워크 PIE의 해당 경고 0개와 한국어 설정 복원을 확인했다. 아래 수치는 각 이전 수정 시점의 결과이며 최신 상세와 PIE 조건은 [흐름 검토](Player_Animation_Flow_Review_2026-10-21.md)를 따른다.

2026-10-21 IK 수정 기준 direct UBT 빌드와 집중 native 회귀 **61개**가 통과했다. 변환본 448개의 **2,240 authored-frame 표본**, 대표 주기의 원본 대비 무릎 굽힘, 실제 OTM/Strafe 지상·Sprint 급회전·공중/착지·전신 몽타주도 확인했다. 자동화는 연결·소유권·수치 계약의 근거이며 전체 클립의 주관적 외형 승인이나 현재 구조의 200명 성능 측정을 대신하지 않는다.

원본 보관·퇴역 이후 별도 native 회귀 62개가 경고·실패 없이 통과했다. 생산 모션/그래프/리그 해시와 원본 없는 로드를 확인했고, 실제 입력 재실행 여부는 [보관·검증 결과](../../Maintenance/Animation_Source_Archive_2026-10-21.md)에서 구분한다.

Run 루프 회전 수정 후에는 `GroundLoopRootMotion`을 포함한 native 회귀 **63개**가 통과했다. 새 PIE에서 전방 입력을 유지하며 120도를 5초 동안 돌리는 Walk·Run·Sprint·Sprint→Run·Strafe Run 5종, 1,378표본을 기록했다. 실제 루프가 평가되는 구간의 표시 root/물리 yaw 최대 차이는 각각 1.732/1.871/1.667/2.944/1.660도였다. 급회전 전환 클립으로 루프 결함을 놓치지 않도록 실제 재생 에셋·가중치도 검사한다. 이 검사는 입력 액션과 카메라 방향을 구동한 PIE 검사이며, 수정 후 사용자가 실제 W·마우스로 재확인한 결과와 구분한다.

```powershell
./Scripts/Validation/Run-PlayerLocomotionRegression.ps1 -RunName <새로운_실행명>
```

에디터·UBT·dotnet 등 관련 프로세스가 실행 중이면 빌드를 겹치지 않는다. 압축 포즈의 helper 추종은 `Scripts/Validation/Validate-MannyRetargetedKinematics.py`, 실제 입력·몽타주는 같은 폴더의 `Validate-PlayerLocomotion*.py`를 사용한다. 상세 조건과 마지막 결과는 전환·검증 기록을 확인한다. 이전 CMC/MM 성능 보고의 수치를 새 구조의 FPS 개선율로 전용하지 않는다.

## 이전 구조와의 대응

| 이전 기록의 표현 | 현재 의미 |
| --- | --- |
| `ABP_Humanoid_Master`, 구형 `ABP_Player`, 초기 `ABP_ProjectJ_GASP58` | 생산 `ABP_Player_Master`로 정착. 옛 제작 절차를 현재 마스터에 다시 적용하지 않음 |
| `Project Unified Locomotion`, CMC 전용 TIP·곡선/MM 후보군 | 이전 구현·비교 자료. 현재 Mover/상태 선택/재생 경로로 대체 |
| `MotionMatchingAssetSet`, 별도 구형 상태 컨트롤러 | 퇴역한 코드·데이터 계약. 현재 native 상태/Chooser와 포즈 그래프 기준으로 제작 |
| UEFN 호환 직접 재생 | 실험 후 해제. 현재 생산 재생은 Manny 변환본 |

날짜별 보고서는 당시 실패·측정·소스 경로를 보존한다. 현재 파일이 없으면 과거 경로를 현행 API로 해석하지 않는다.

## 외부 기반과 프로젝트 구현

Epic Games의 **Game Animation Sample 5.8**에서 포즈 그래프·상태 선택·이동 보정 구조와 모션 라이브러리를 검토·도입했다. Project J는 이를 프로젝트의 Mover 입력 승인, GAS·장비/전투, 점프 재선택·재생 연속성, native 상태·핀 계산, 골격/몸체 프로필과 회귀·제작 경로에 맞게 통합했다. 샘플 모션이나 엔진 노드를 자체 제작한 것으로 표현하지 않는다. 기술 출처·원본 비교와 과거 명칭은 [전환 기록](Player_Locomotion_Migration_2026-10-19.md)에 남긴다.
