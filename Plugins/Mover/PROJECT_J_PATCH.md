# Project J Mover lifecycle patch

## 2026-12-14 · 포즈 검색용 궤적 예측

`UMoverTrajectoryPredictor`의 기존 읽기 함수와 양수만 받는 `SetPredictionSamplingFrameRate`를 함께 사용한다. 플레이어가 리플렉션으로 보호된 필드를 찾아 수정하던 경로를 제거했다. 명시적인 저빈도 정책에서 기본값으로 복귀하면 같은 예측기도 60Hz로 복원한다. 시뮬레이션 틱과 전송 형식은 그대로다. [검사와 측정](../../Docs/Performance/Reports/ProjectJ_MMO_Animation_GT_2026-12-14.md)

## 2026-12-14 · 이동 상태 확정과 입력 소유권

확정 프레임과 변경이 없는 프레임 모두에서 C++ 소비자는 `OnPostFinalizeNative`로 현재 상태를 읽는다. 참조는 콜백 동안만 유효하다. 기본 캐릭터의 몽타주, 외부 이동 복구, 점프·착지, NPC 공격의 지상 상태 확인을 이 경로에 등록한다. 컴포넌트·폰 종료와 능력 종료 시 각각 해제한다. 블루프린트의 `OnPostFinalize`는 기존 서명으로 유지하고 구독자가 있을 때만 동적 인자를 만든다.

입력 컨테이너 복제와 시뮬레이션 출력은 깊은 대입을 사용한다. 보간에서 양 끝점이 모두 버린 블록은 제거하고, 세 배열의 길이·형식·순서가 같을 때만 인덱스로 보간한다. 명시 태그의 열거 순서까지 같을 때만 내부 태그 재구성을 생략한다. [검사와 성능 대조](../../Docs/Performance/Reports/ProjectJ_MMO_PreGPU_2026-12-14.md)

## 2026-12-14 · 실시간 프로토콜 27

기본 모드와 None은 3비트로 전송하고 사용자 정의·번호 이름은 기존 FName 직렬화를 사용한다. 동기화 상태를 가변 길이 동작과 수정자보다 먼저 기록한다. 서버와 클라이언트의 Mover와 NetworkPrediction을 모두 동일 버전으로 맞춘다. 원격 보간에서는 직접 명령이 비어 있을 때 동기화 입력을 소유 버퍼로 깊은 복사한다. 두 입력이 함께 있으면 타입별 병합을 유지한다. [전송·수신 검증과 배포 조건](../../Docs/Performance/Reports/ProjectJ_MMO_Delivery_2026-12-14.md)

## 2026-12-13 · 비행 궤적과 호환 조건

한 번의 비행 예측 안에서 속도와 방향의 반복 계산을 분리한다. 입력이 고정되고 직전과 다음 값이 비트 단위로 같을 때 해당 계산만 멈춘다. 시간·위치 표본은 기존 순서로 계속 누적한다. `ProjectJ.Mover.NativeFlyingTrajectoryParams`와 `ProjectJ.Mover.FlightSolverReplicationOrder`에서 확인한다. [NetworkPrediction의 현행 호환 조건](../NetworkPrediction/PROJECT_J_PATCH.md)과 두 모듈의 빌드를 함께 맞춘다.

## 기존 수명·예측 패치

The project plugin overrides Epic's Mover because it consumes the project NetworkPrediction override. The current upstream base is Epic UE 5.9 Preview 2 (60738873). The project trajectory implementation enters the new rollback-blackboard prediction session before sampling. The project builds and runs with this override on UE 5.9.0 final (61469031). The installed final source has movement API changes. Rebase this override together with NetworkPrediction and rerun the rollback and connection lifetime tests before adopting the final upstream plugin.

`UKinematicActorSimulation::BeginDestroy` releases its UObject references without invoking runtime `Uninit`. Both liaison implementations already call `Uninit` from EndPlay/UninitializeComponent (and simulation replacement). Garbage collection has no ordering guarantee between the simulation and its FSM: the FSM can have cleared its queued transition before the simulation starts destruction. Runtime clear also constructs replacement default modes, which must not run while collecting the object graph.

An explicit `Uninit` ignores an FSM whose destruction has already begun. Normal runtime mode deactivation/unregistration remains in `Uninit`; movement reset APIs retain their behavior. No installed engine files are modified.

Regression: `ProjectJ.Foundation.Mover.DestructionOrder`, original `ProjectJ.Continuation.NPCRegistrationCallbackGC` / `NPCResultBroadcastGC`, and their original mixed audit roster. A focused test explicitly exercises both destruction orders and checks that teardown does not create replacement modes.

The NetworkPrediction backend receives the first replay step from the rollback service. It discards pending events from the invalidated range before rebuilding them. A client retains one-shot events already sent to presentation over the prediction buffer's 64-frame window. Events with an equal simulation identity are suppressed when replayed. Movement-mode notifications track the last delivered mode so restoration and replay can still publish real transitions. `ProjectJ.Foundation.Mover.RollbackPresentationEvents` checks pending-event invalidation, one-shot replay, and mode restoration.

The protected `RegisterDefaultSharedSettings` hook lets the project component constructor register an owned native default subobject with the existing settings collection. It requires the default-subobject flag and movement-settings interface. `RefreshSharedSettings` keeps its runtime ownership and matching/removal behavior; no parallel settings collection is added. The project registers `CommonLegacyMovementSettings_0`, preserving the native template identity already referenced by serialized Blueprint/level settings. The former project `PostInitProperties` dynamic creation is removed. A fresh packaged UI run found that dynamic object absent from native script imports even though Editor tests and Cook succeeded. Native identity/per-instance tests and another fresh Cook/package validate this boundary; no installed engine files are modified.

`USmoothWalkingMode` uses `MinimalAPI` so the project Core module can derive a native walking implementation. This exports the generated constructor/destructor/vtable helpers; existing virtual solver methods already carry the Mover API. No movement settings, state layout, spring implementation or simulation code changes. `UProject_JGroundWalkingMode` calls the existing project ground solver directly. The generated `GenerateWalkMove` event still respects Blueprint overrides; only an explicitly migrated thin adapter can inherit the native branch. Blueprint settings/graph preservation and runtime performance require separate validation before adoption.

Exact native Flying prediction may opt in to query-local parameter preparation with `mover.Prediction.ReuseFlyingParams` (default0). The original GenerateMove and prediction share one private native builder using the existing cached settings. Only synchronous GT queries with default state/time, no optional inputs, unbased input/sync and explicit nonzero facing reuse its value result. Prior velocity/orientation/time and the original free-move solver run for every unchanged sample. Other queries retain ordinary dispatch. No reflected layout, retained cache, worker UObject access or simulation-quality change is introduced. Numerical and same-binary workload validation are required before project enablement.

The project enables this guarded path in DefaultEngine.ini after 92-sample value/fallback tests and one same-binary rendered200 OFF/ON pair: attack scope interval median9.6011->6.6162ms, equal6600 calls per measured attack group. This is a local workload result with full-quality local/avatar, weapon and cloth checks; no general FPS/capacity guarantee. Shared deployment validation is tracked with the next gameplay checkpoint.
