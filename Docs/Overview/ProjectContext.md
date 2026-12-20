# Project J 프로젝트 맥락

## 전투 방향과 별도 자료실

모든 직업이 평소와 전투 중에 잘 움직인다. 기술별 거리와 궤적을 익히고 공격·이동·회피를 전황에 맞게 엮는다. 직업 전체의 기동력은 진입부터 이탈과 재진입까지의 선택으로 평가한다. 한 기술이 제자리에서 끝나거나 공격 없이 이동할 수도 있다. 작은 동작으로도 크게 연출할 수 있고 효과의 중심과 실제 위험 영역은 각각 설명할 수 있어야 한다.

[전투 문서의 자료실 안내](../Combat/README.md)에서 제작 방향과 기존 구현을 대조한다. 비공개 자료실은 Project_J와 나란히 둔다. 최신 요청, 참고 장면에서 관찰한 사실, 구현 제안을 구분하며 게임의 실제 입력·판정·비용과 검증 상태는 이 저장소의 현재 데이터와 실행 기록을 따른다.

## 2026-12-20 · 칼리스타 스펠블레이드

[제작과 검증](../Animation/Authoring/Spellblade_Calista.md), [전투 세트](../Animation/Authoring/Spellblade_CombatKit.md)와 [현재 스킬 인계](../Animation/Authoring/Spellblade_Skill_Handoff.md)가 현행 기준이다. `BP_Spellblade`는 새 외형의 일체형 메시 하나에서 공통 Motion Matching과 전용 전투 레이어, 머리·망토 후처리를 실행한다. 장검과 검집은 프로젝트 제작 자원이다. 장비 교차 비교용 대검도 부착할 수 있다. 이전 의상 아홉 부품, 이전 손 리그, 과거 제작용 복제본과 성능 수치는 교체 전 기록이다.

197개 시퀀스의 자세를 교체했고 150개 몽타주의 시간 계약은 보존했다. 활성 그래프는 시작 가능한 62개를 포함한 137개 노드와 877개 전이다. 출시·출품 전에 [콘텐츠 이용 조건](../../THIRD_PARTY_ASSETS.md)을 확인한다. 유료 원본·편집 파생본을 공개 저장소에 올리지 않는다.

## 2026-12-17 · 대규모 전투 최적화 기준

[최적화 옵션과 200인 회귀 검증](../Performance/Reports/ProjectJ_Optimization_2026-12-17.md)에 유지한 비교 명령, 품질 비트, 실효값 확인 방법을 정리했다. 이동 샘플 재사용·정확한 평형 판정·결정적 회전 커브 선택은 기존 1, 조기 평가 실험은 0을 유지한다. 평균과 P95가 좋아져도 긴 프레임이 늘거나 정확도가 달라진 변경은 원인과 영향이 확인될 때까지 채택하지 않는다.

[클라이언트 비용과 표시 품질](../Performance/Reports/ProjectJ_Scale_2026-12-16.md)과 [교전 반응성 및 원거리 수신 비용](../Performance/Reports/ProjectJ_Engagement_2026-12-16.md)은 별도로 비교한다. 현행 최적화는 평소 실행에 적용된다. 전체 명단과 근접 배치는 시험용 옵션이다.

| 구분 | 적용 기준 | 변경 시 확인할 내용 |
|---|---|---|
| 교전 우선순위 | 서버의 `ProjectJ.Net.EngagementPriority=1` | `0`은 연결별 추가 점수만 끈다. 근거리 첫 공격 모션과 원거리 200ms 초과 비율을 함께 본다. |
| 애니메이션·의상 | [품질별 설정](../../Config/DefaultScalability.ini)의 EffectsQuality | `CrowdWork`는 여러 기능을 조합한 값이다. 낮음부터 시네마틱까지 208, 1023, 471, 471, 0이다. 공통 설정으로 덮어쓰지 않는다. |
| 공유 바운드·비행 예측 | [엔진 기본 설정](../../Config/DefaultEngine.ini)의 `ProjectJ.Bounds.SharedPhysicsCache=1`, `mover.Prediction.ReuseFlyingParams=1` | 캐시를 쓸 수 없는 메시, 의상 교체, 특수 이동에서도 기존 계산 결과를 유지하는지 본다. |
| 서버 전송량 | [전용 서버 설정](../../Config/DedicatedServerEngine.ini)의 30Hz, 연결당 100,000 B/s | 표시 인원, 실제 접속 수, 전송량은 서로 다른 조건이다. |

기본값을 바꿀 때는 [설정 회귀 검사](../../Scripts/Tests/test_crowd_optimization_defaults.py)와 UE의 `ProjectJ.Crowd.OptimizationDefaults`를 확인하고 동일 조건의 측정 결과를 남긴다. 임시 전환은 검사가 끝나면 원래 값과 설정 우선순위를 함께 복구한다.

기존 경로를 정리할 때는 정상 동작에 필요한 예외 처리와 비교 실험용 분기를 구분한다. 실험용 분기를 제거할 때는 설정 파일·실행 스크립트·테스트의 사용처를 함께 갱신한다. 기존 명령의 0과 1을 뒤집으면 저장해 둔 실행 명령이 반대 동작을 선택할 수 있다.

### 검증 범위

- 200명은 클라이언트 2개와 AI 198명의 전투 재현 조건이다. 실제 채널은 Iris 슬롯과 서버 정원에 따라 제한되며 현 구성은 최대 127명이다. 500명 경계 시험과 실접속 성능을 구분한다.
- GPU·애니메이션·의상 비교에서 품질과 반복 성능을 함께 충족한 신규 기본값은 없었다. 기존 Iris 전투 우선순위와 서버 타격 판정 창 최적화의 효과는 재확인했다. AMD 도구는 외부 측정에만 사용했다.

**2026-12-16 · 푸시 후 회귀 검토 및 공식 엔진 호환 범위**

- Windows 클라이언트와 에디터는 Linux SDK나 외부 SQLite 설치가 필요 없다. Game과 Server는 빌드 환경 선택을 UBT에 맡긴다. Linux에서 UBT가 독립 빌드를 선택한 경우에만 SQLiteCore의 기본 파일 잠금을 POSIX 방식으로 설정한다. 로컬 저장과 배포 조건은 [운영 가이드](../../Infra/deploy/agones/k3s-local-setup.md)를 따른다.
- 탈것 프록시는 실제로 부착한 탑승자의 상태를 소유한다. 새 탈것이 먼저 부착되면 원래 이동 모드와 충돌 상태를 인계하고, 이전 탈것의 늦은 해제 통지나 종료가 새 부착을 되돌리지 않도록 한다.
- 종료 시 플레이어와 로컬 저장·온라인 Outbox·지역 체크포인트를 먼저 확인하고 Agones 응답을 기다린다. 던전 티켓은 기본 HMAC-SHA256을 유지하며 구형 서버 전환 기간만 명시적으로 지정할 수 있다.
- Epic 설치형 UE 5.9.0(CL 61469031)에서 Win64 Development Editor 빌드 성공. UBT QueryTargets가 Game·Editor·Server를 인식했다. 최종 코드의 D3D12 오프스크린과 NullRHI에서 각 27건 통과, 경고·실패·미실행 0건. 탑승 인계와 종료, 서명 변조·만료·재사용, 로컬 저장, 루프백 HTTP 503 후 200 및 응답 기한 만료를 포함한다.
- 이 환경은 Linux 타깃 구성 요소가 없어 Linux 빌드 계획 단계에서 중단됐다. Linux 패키징·실제 Pod 교체·다중 프로세스 복제와 UE 5.9.1은 미검증이다. 엔진 패치 교체 시 타깃 조회와 빌드, 위 회귀 및 대상 플랫폼 패키징을 다시 확인한다.

**2026-12-16 · 전체 아키텍처·코드 종합 점검 및 마감 수정** · 8개 소스 모듈과 커스텀 플러그인(`Mover`, `NetworkPrediction`), 설정·빌드 타깃을 전수 점검해 실제 결함·경쟁 조건·메모리/수명 누수·보안/권위 구멍을 수정했다.
- **애니메이션·이동·탑승:** `UProject_JBudgetedSkeletalMeshComponent`의 병렬 애니메이션 평가 중 `ApplyRemotePostProcessPolicy`/`ApplyRemoteCompletionPolicy` GT-워커 데이터 경쟁을 지연 적용(`FlushPendingRemotePolicies`)으로 차단하고 `SetCombatCritical`/`GameplayPose`/`DetachService` 시 즉시(또는 완료 직후) 복원한다. `UProject_JAnimNotifyState_ComboWindow`를 `TObjectKey` + `PostGarbageCollect` 정리로 전환했다. `AProject_JPlayerCharacter::HandleSimulatedPhysicalJump/Landing`이 `GetLocomotionProfile()`을 읽도록 수정하고, `Project_JMoverComponent.Prediction.cpp`의 핫패스 CVar `Set()`을 `RegisterDelegatedConsoleVariable` + relaxed atomic 카운터로 교체했다. `AProject_JMountMoverPawn`에 `OnRep_Rider`/`OnRep_PlayerState`/분리 후 텔레포트/EnhancedInput 핸들 정리/`PossessedBy` ASC 초기화와 `FProject_JMountMoverInputs`·`SyncState` `NetSerialize` NaN·범위 검증을 적용했다.
- **전투·GAS·표현·장비:** `AProject_JGameplayCue_PersistentAura::ResolveAttachComponent`의 `ACharacter` 캐스트 실패를 `FindPoseSource()`로 수정하고, `UProject_JGameplayAbility_Melee`의 비-`UPROPERTY` `TObjectPtr` 3개에 `UPROPERTY(Transient)`를 추가했다. `UProject_JCombatPresentationComponent::ApplyReplicatedState`의 루프 오디오 누락 정리와 `WatchTrailMotion` 널 가드를 추가했다. `UProject_JMultiPartHitComponent` 약점 `DamageMultiplier`를 근접/SSR/투사체 피해 계산에 실제로 연결하고 사망·무적 대상의 `TargetLimit`·투사체 관통 소모를 차단했다. `UProject_JAvatarAppearanceComponent::Requested`를 PushModel로 전환하고 `RefreshEquipment()`의 `bRefreshPending` 누락을 보완했다.
- **네트워크·보안·월드·백엔드·UI·빌드:** 서버 이동 무결성 화이트리스트의 시계 불일치(`GetWorld()->GetTimeSeconds()` → `FPlatformTime::Seconds()`)와 포털·검은맥 광산·부활·탑승 누락을 통합 수정했다. `UProject_JMMOClientBridgeComponent::AdmitAuthoritativePlayer(bRequireAlive)`의 탑승·널 폰 우회를 차단하고, `UProject_JAmbientCrowdSubsystem` 널 `Handle` 역참조, `UProject_JOnlineWorldSubsystem` `QueuedBossSettlements` 티커 조기 정지, `UProject_JServerDrainSubsystem` `Draining` 고착 가능성·Agones `/shutdown`, `AProject_JGameMode::PrepareCutDepartures` 부분 실패 방치·`EndPlay` 안티치트 브리지 정리를 수정했다. 던전 티켓 서명을 HMAC-SHA256 + 상수 시간 비교로 승격하고, `UProject_JHandoverManager` 0초 상시 티커를 지연 활성화로 전환했다. `VisualAssetSubsystem`·`InputLeaseSubsystem`의 `TWeakObjectPtr` 맵 키 충돌을 `TObjectKey`로 해소하고, `UProject_JPlayerHUDWidget`의 마켓/우편 델리게이트 누수, `UProject_JMinimapWidget`의 비-GC `static FSlateFontInfo` 및 매 프레임 컴포넌트 조회, 테스트 픽스처 4종 Shipping `ShouldCreateSubsystem()` 차단 및 Linux 클라이언트 `Project_J.Target.cs` SQLite VFS 정합성을 반영했다.
- **검증·보존 경계:** UE 5.9 Direct UBT `Project_JEditor Win64 Development` 0오류/0경고, 중복 제거 기준 UE 자동화 **490건**(NullRHI Locomotion 184 + Systems 313 + Wiring/Phase1~3 19 + CombatContinuity 5 + D3D12 RHI 15, 오류·경고 0건), Python 검증 테스트 **145건** 통과, 200인 혼합 전투 라이브 검증(`FinalAudit20261216_Mixed`: 46프레임 평균 21.520ms, P95 25.032ms, 최대 32.248ms, 33.33ms 초과 0프레임, 평가 태스크 232, 로그 오류 0건)을 확인했다. 테스트/향후 확장용 스캐폴딩(`UProject_JNPCPoolSubsystem`, `UProject_JMassRepresentationSubsystem`, `UProject_JGameDataSubsystem`, `UProject_JObjectPoolRegistrySubsystem`, `UProject_JMessageSubsystem`, `UProject_JNetObjectFilter_Distance`, `ServerRequestGatherNode` 호환 스텁)은 정책에 따라 임의 삭제하지 않고 미연결 상태를 유지한다. 상세 현재 기준선과 기본 CVar·남은 병목은 [성능 기준선](../Performance/README.md#2026-12-16--현재-최적화-기준선기본-설정남은-병목)에 정리했다.

**2026-12-16 · [애니메이션 예측 입력·보간 최적화](../Performance/Reports/ProjectJ_Forecast_2026-12-16.md)** · 이동 모드별 입력을 하나만 소유하고 각 포즈의 보간 끝점만 기록한다. 200인 3쌍에서 혼합 전투 P95 평균 28.835→24.818ms, 앞뒤 두 프레임 포함 28.835→24.929ms다. 공격 전체 P95는 비슷했고 착지 P95와 수신 경과 평균은 늘었다. GT 표시 상태는 기존 방식이다.

**2026-12-16 · [GT 애니메이션 저장 구조 검증](../Performance/Reports/ProjectJ_Animation_Snapshot_2026-12-16.md)** · 200명분 중복 저장 비용은 12.758→0.887µs로 줄었다. 200인 교차 비교에서 착지 프레임 P95가 5쌍 모두 증가해(실행별 P95 평균 22.077→23.890ms) 후보를 제외했다. 기존 소스와 빌드로 복원 후 통합 회귀 284건 통과.

**2026-12-16 · [200인 혼합 전투 종합 검증](../Performance/Reports/ProjectJ_MMO_Integrated_2026-12-16.md)** · NPC·월드 이벤트의 공간 스냅샷 생성은 200개 기준 7.737→4.910µs로 단축했다. 같은 골격의 몸체 교체 시 장비와 접촉 보정을 유지한다. 포즈 조회 후보 두 가지는 프레임이 악화돼 제거했다. 최종 2회 평균 20.970ms, 실행별 P95 평균 24.630ms다. 클라이언트 프레임 개선의 인과 관계는 확인되지 않았다. 60fps와 전원 수신 250ms 이내는 미달이다.

**2026-12-15 · [밀집 화면의 애니메이션 평가 우선순위 적용](../Performance/Reports/ProjectJ_MMO_Task_Insights_2026-12-15.md#279282차--자동-전환-최종-채택)** · 렌더링하는 Windows 네트워크 게임 클라이언트가 기존 밀집 판정에 맞춰 평가 작업만 일반 우선순위로 전환한다. 279~282차 혼합 P95 평균 28.10→25.68ms, 232개 평가 유지. 60fps와 원격 수신 250ms 이내 유지는 미달이다. Mover의 읽기 전용 캡처는 선택 사항이고 기본값은 1이다.

**2026-12-15 · [200인 혼합 전투 Unreal Insights](../Performance/Reports/ProjectJ_MMO_Task_Insights_2026-12-15.md)** · 40프레임의 워커 평가와 GT 완료 9,280쌍을 검증했다. 가장 긴 RT 가시성 대기와 겹친 가림 쿼리 결과 대기는 애니메이션 평가 바깥에 있었다. 두 바운드 실험을 기각하고 기존 공유 정책을 유지했다.

**2026-12-15 · [혼합 전투와 서비스 실측](../Performance/Reports/ProjectJ_MMO_Runtime_Trials_2026-12-15.md)** · 표시 인원 200명과 독립 루프백 연결 127개는 서로 다른 시험이다. 설치 엔진은 Iris 유효 연결 127개를 보고했다. 장면별 회귀 상한과 근접 베이크 검사를 추가했다. SQLite 발신함의 중복 조회 재사용은 적용하고, 일반 송신 묶음 상한은 3개를 유지했다.

**2026-12-15 · [기본 몸체와 장비 제작](../Animation/Authoring/UAF_Presentation_Authoring.md) · [200인 성능 검증](../Performance/CaptureGuides/ProjectJ_MMO_System_Validation_2026-12-15.md)** · 보이는 기본 Mesh가 이동과 전투 포즈를 생성한다. Spellblade의 `SK_Spellblade_Leader`는 이 몸체의 에셋 이름이다. 의상은 포즈를 공유하고, 독립 보조 평가가 필요한 부위만 별도로 처리한다.

**2026-12-15 · [게임 시스템 적용과 온라인 회귀](../Performance/Reports/ProjectJ_Runtime_Application_2026-12-15.md)** · 클라이언트의 마지막 독립 보간 대상이 사라지면 다음 입장에 이전 시각을 사용하지 않는다. 지상 포즈 검색은 첫 궤적 게시를 기다린다. 응답 크기 제한과 거래 결과 처리, 파티별 복제, 전직·던전 복귀, 공격 에셋과 200명 시험의 적용 범위를 확인했다.

**2026-12-14 · [밀집 전투 최적화 기준과 다음 검증](../Performance/Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md#다음-최적화의-비교-기준)** · 전용 서버는 점프·착지 시작을 상태 복제로 전달하고, 조건을 만족하는 비충돌 외형 파츠는 리더의 경계를 재사용한다. 공격 판정용 본과 이동 캡슐은 독립적으로 유지한다. GPU 활용과 다른 최적화 후보는 같은 조건에서 비교할 예정이다.

**2026-12-14 · [GPU 이관 전 서버·애니메이션 점검](../Performance/Reports/ProjectJ_MMO_Attack_Entry_2026-12-14.md#gpu-이관-전-통합-점검)** · 전용 서버는 [DedicatedServerEngine.ini](../../Config/DedicatedServerEngine.ini)와 프로토콜 27을 사용한다. 서버는 부하가 유지된 단계까지만 전환한다. 무렌더 클라이언트의 불필요한 원격 포즈 평가를 줄이고, 공격 종료 시 남아 있는 요청에 맞춰 원래 포즈 정책을 복원한다. 서버 판정과 실제 화면, PIE의 카메라 검사는 유지한다.

**2026-12-14 · [플레이어 애니메이션 경로와 CPU 병목](../Performance/Reports/ProjectJ_MMO_Animation_GT_2026-12-14.md)** · 당시의 실시간 리타겟 비교는 이력으로 남긴다. 현재 신규 플레이어는 UE5 호환 골격의 마스터 ABP 직접 재생을 사용한다. 몸체 후처리 클래스 이름만으로 리타겟 실행을 판정하지 않는다.

**2026-12-14 · [이동 입력 수명과 GPU 이관 전 검증](../Performance/Reports/ProjectJ_MMO_PreGPU_2026-12-14.md)** · 이동 입력은 각 프레임이 소유한다. 원격 애니메이션이 사용하는 상태와 실제 서버 판정의 경계, 같은 PC에서 확인한 전송 한계를 기록했다.

**2026-12-14 · [밀집 전투의 전송·수신과 프레임](../Performance/Reports/ProjectJ_MMO_Delivery_2026-12-14.md)** · 서버와 클라이언트는 실시간 프로토콜 27, 같은 Mover·NetworkPrediction 플러그인을 사용한다. 전용 서버의 Iris 차분 기준 최소 간격은 2틱이다. 기존 3패킷과 100,000 B/s 한도를 유지한다. 실제 연결 둘과 AI 198명에서 점프·공격 수신 공백이 줄었으나 250ms 상한과 지속 30Hz는 확보하지 못했다. GPU 추가 이관과 정원 확대는 보류했다.

**2026-12-14 · [밀집 전투 CPU와 이동 수신 검증](../Performance/Reports/ProjectJ_MMO_CPU_2026-12-14.md)** · 효과 품질 0·1에서 원격 공격의 거리 등급을 사용하고 평가를 생략할 때 발 접지 준비도 건너뛴다. 전용 서버 Iris 차분 기준의 최소 간격은 당시 8프레임이었다. 기존 3패킷과 100,000 B/s 한도를 유지한다. 로컬 200명 장면에서 공격 수신 공백이 줄었으나 250ms 목표와 서버 최장 틱 개선은 확인되지 않았다. GPU 추가 이관과 정원 확대는 보류했다.

**2026-12-13 · [밀집 전투 통합 점검](../Performance/Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#12-최적화-통합-점검)** · 서버는 플레이어 본체의 타격 전후 일부에 한해 본 평가를 생략한다. 에디터 게임 월드는 프레임 끝 갱신을 병렬 처리한다. GPU 추가 이관은 보류했다. 실시간 프로토콜 22와 SQL 036을 함께 확인한다.

**2026-12-13 · [P1 로컬 검증과 한계](../Performance/Reports/ProjectJ_Crowd_Balance_2026-12-13.md)** · DB는 SQL 036까지 순서대로 적용한다. [구역 재분배](../../Infra/deploy/agones/region-routing.md)는 운영자가 지정한 두 채널에 한해 선택할 수 있다. 실시간 프로토콜 22는 유지한다. 화면 크기 기반 추가 포즈 예산과 장비 인스턴싱은 기본 해제다.

**2026-12-13 · [밀집 전투 복제와 경계 조회](../Performance/Reports/ProjectJ_Replication_and_Boundary_2026-12-13.md)** · 당시 서버와 클라이언트는 프로토콜 22를 사용했다. 이 시험은 SQL 035와 Nakama에서 실행했다. Mover의 무손실 차분은 모드 2가 기본이며 장비 인스턴싱은 기본 해제 상태다.

**2026-12-13 · [밀집 전투와 부하 이전](../Performance/Reports/ProjectJ_Pressure_and_Combat_2026-12-13.md)** · 이 시점의 기준은 SQL 035와 당시의 Nakama·UE였다. 점유자 부하 이전은 승인한 구간에만 작동한다. 효과 품질 낮음·중간에서는 적격 원격 포즈 수요가 32명 이상일 때 조건부 갱신이 켜진다.

**2026-12-13 · [구역과 장비·수신 후속 결과](../Performance/Reports/ProjectJ_Connected_World_2026-12-13.md)** · 접속을 유지하는 방향별 확장, 활성 플레이어의 티켓 이전, 경계 교전, 장비 인스턴싱을 구분한다. [구역 구성과 복원](../../Infra/deploy/agones/region-routing.md)을 확인한다.

**2026-12-13 · [원격 공격 표시와 영역 부하 검증](../Performance/Reports/ProjectJ_Combat_Dispatch_and_Region_Pressure_2026-12-13.md)** · 최초 임대 요청은 엔진 초기화 이후 시작한다. 경계 체류와 부하 감시는 선택 기능이다. NPC 공격 인스턴싱은 기본 해제 상태다.

**2026-12-13 · [P1 후속 변경](../Performance/Reports/ProjectJ_MMO_P1_2026-12-13.md)** 이후에는 SQL 027 다음에 028·029를 적용하고 같은 버전의 UE와 Nakama 모듈을 사용한다. 026의 정지 상태 재분할과 달리 028은 양쪽 워커의 승인 후 비어 있는 띠만 옮긴다. 029의 얕은 경계 체류는 별도 선택 기능이다.

**2026-12-13 · [200인 관찰과 두 서버 검증](../Performance/Reports/ProjectJ_MMO_Role_and_Regions_2026-12-13.md).** 이 시점의 변경을 함께 사용하려면 025~027을 순서대로 적용하고 같은 버전의 서버·클라이언트와 Nakama를 사용한다. 영역 재분할은 해당 존이 멈춘 상태로 한정한다. 영속 파티는 양쪽에서 선택한 경우에만 사용한다.

**2026-12-12 · 대규모 월드 실행 구조 변경.** [서버·클라이언트 변경과 검증](../Architecture/Runtime/MMO_Scale_2026-12-12.md)을 참고한다. 당시 기준은 실시간 프로토콜 21과 DB 018~024였다. 현재 버전은 상단을 따른다. [파티 API 시험](../Performance/Reports/ProjectJ_MMO_Combat_Followup_2026-12-12.md)에는 025가 추가로 필요하다. 기존 세션 보상 Outbox를 먼저 비우고 잔여 건을 대조한다. [같은 지도 내 영역 이전](../../Infra/deploy/agones/region-routing.md)과 서버 간 채팅은 별도 활성화한다.

**2026-12-11 · UE 5.9 정식판 공개 통합.** 공개 브랜치의 개발 엔진은 5.9.0 정식판 (CL 61469031)이다. 프로젝트가 로드하는 Mover·NetworkPrediction의 소스 기반은 5.9 Preview 2 (CL 60738873)다. Spellblade 일반 전투 이동은 공용 전방 가드를 사용하고, 시작 마을에 시선 대상이 복제되는 주민을 배치했다. 후속 통합분에는 검은맥 광산의 입장·복귀와 미노타우르스 보스, 회피·Zap 연출이 포함된다. Editor 빌드와 집중 자동화의 대상 커밋과 운영 배포 검증 범위는 전환 기록에 있다. [정식판 전환과 검증](../Review/Audits/Project_J_UE59_Integration_Audit_2026-11-30.md#2026-12-11-정식판-전환) · [공개 에셋 범위](../../THIRD_PARTY_ASSETS.md#2026-12-11-공개-브랜치와-제작-에셋)

**2026-12-07 · 온라인 전직·교차 감사 후속 보강.** Codex 교차 감사 변경분 점검에서 발견한 3건(상한 도달 시 `ActiveLoopingAudio` 에셋 리스 퇴출 보호 누락 및 회귀 테스트 추가, `UProject_JGameplayCue_BudgetedImpact`·`AProject_JGameplayCue_PersistentAura` Niagara 풀 재사용 시 `User.OpacityScale` 양방향 초기화)과 `Infra/scripts/test-local-native-backend.ps1`의 기본 Windows PowerShell 5.1/7 겸용 호환성(`Start-Process` ExitCode·HTTP·환경변수 헬퍼)을 수정했다. 수정 후 Direct UBT `Project_JEditor Win64 Development`(0오류/0경고), 로컬 PostgreSQL 16.16 + Nakama + UE 전용 서버 2대 `-VerifyDungeonAdvancement` 통합 검증(`ExitCode=0`), RHI 자동화 23/23 통과(`ExitCode=0`)를 확인했다. 운영 호스팅 연결·Cook/Shipping·대규모 부하는 별도 검증 범위다. [전투 연출·서버 판정](../Combat/Architecture/CombatVFXArchitecture.md)

**2026-12-06 · 온라인 다차 전직.** PostgreSQL 스키마 017부터 캐릭터의 취득 이력을 공통 온라인 스냅샷에 포함한다. 전용 서버가 전직 조건을 확인하고, PostgreSQL이 행 잠금 아래 세션 epoch·프로필 revision과 요청 영수증을 검사해 한 번만 커밋한다. Unreal은 SQLite와 같은 정의 해석·가산·교체 규칙으로 접속 후 GAS 상태를 복원한다. PostgreSQL 16.16·Nakama 3.25.0에서 기존 행 마이그레이션, 이전 세션 차단, 동시 커밋, 채널 이동 및 서비스 재시작 후 재접속을 검증했다. 실제 UE 전용 서버 두 대의 던전 왕복에서 출발지 가산 전직 두 건, 던전 교체 전직 한 건, 복귀 시 전체 이력과 교체 전직만 활성화되는 것을 확인했다. 직접 UBT 빌드와 D3D12 자동화 49/49가 종료 코드 0이었다. 자동화 실패·경고는 0건이며 UBT에는 설치 엔진 Fab 의존성 경고 1건이 있었다. 운영 배포와 패키징·대규모 부하는 별도 검증 범위다. [전직 복원](../Architecture/Extensions/Extension_Foundation_2026-09-19.md#온라인-전직) · [배포·복구](../Architecture/Blueprints/BP01_Backend_Persistence_Dungeon_FieldBoss.md#온라인-전직-배포와-복구) · 로컬 통합 로그 `Saved/Validation/OnlineAdvancement_20261206/NativeDungeon.log` · D3D12 자동화 `Saved/Validation/OnlineAdvancement_20261206/RHI-final/index.json`

**2026-12-06 · `cd50e803` 교차 감사.** 전직의 활성 스택을 GAS 부여, 전투 구성, HUD가 공유한다. 이전 가산 전직의 프로필을 후보로 유지하고 교체된 전직은 제외한다. 활성 스택 복제에 맞춘 실시간 프로토콜 19는 18 피어를 거절한다. SQLite는 기존 취득 ID 이력으로 스택을 복원한다. 오라 시작음의 콜드 로드, 루프 오디오의 실패·리스 정리, 실제 노드 비용 거절과 콤보 전이의 일치를 수정했다. [전직·저장 경계](../Architecture/Extensions/Extension_Foundation_2026-09-19.md#저장-경계) · [전투 연출·서버 판정](../Combat/Architecture/CombatVFXArchitecture.md)

직접 UBT `Project_JEditor Win64 Development -NoUBA` 빌드는 종료 코드 0이었다. 프로젝트 컴파일 오류·경고는 0건이며, 설치 엔진의 Fab → ToolsetRegistry 의존성 경고 1건이 있었다. D3D12 `UnrealEditor-Cmd`에서 콜드 오라, 전직 복원과 프로토콜, SQLite, HUD, 제작된 대검 콤보, 탑승·핸드오버·입력 수명, 생체역학 복귀를 포함한 48건이 통과했다. 실패와 테스트 경고는 0건이었다. 콜드 오라 회귀는 실제 로더와 테스트 오디오 서비스를 사용했다. 다중 PIE 청감, Cook 및 대규모 부하는 별도 검증 범위다. 직접 빌드 로그 `Saved/Validation/SkillCrossAudit_20261206/DirectUBT-fixed.log` · D3D12 테스트 결과 `Saved/Validation/SkillCrossAudit_20261206/RHI/index.json`

**2026-12-06 · 스킬·VFX·사운드 아키텍처 정비 및 전체 코드 점검.** `Project_JCore`에 `UGameInstance` 단위 오디오 예산 브리지(`IProject_JCombatAudioBudgetService`·`Project_J::Audio`)를 도입해 스킬 큐 사운드(`FProject_JCombatVFXCueDefinition::Sound`, 클라이언트 전용 비동기 스트리밍), `AProject_JGameplayCue_PersistentAura`(소켓·캡슐 하단 앵커, `ManualRelease` 풀링, 원격 투명도, 예산 사운드, `SoftBuffEffect` 스트리밍 및 `AProject_JSpellbladeBuffCue` 호환 상속), `UProject_JGameplayCue_BudgetedImpact`, `AProject_JHuntMonster`가 48보이스·25m 원격 컬링 예산을 공유하도록 통합했다. 하드코딩된 스펠블레이드 공중 조준 태그를 제거해 모든 직업·스킬의 `LockedCameraCenter` 지면 조준을 일반화했고, 다차 가산 전직 누적(`ActiveAdvancements`), 비무기 전투 스타일, 콤보 노드별 비용·쿨다운(`EvaluateSkillInputState` HUD 퀵슬롯 연동 및 콤보 중 전이 거절 시 현재 공격 유지), `SetByCaller` 피해·확정 타격 `ImpactCueTag`(근접·EffectContact·GroundStrike·StrikePulse·GroundAttack·풀링 투사체), 대형 카탈로그 O(1) 조회 인덱스(>8개), `CancelActiveGroundStrikes()` 종료 정리를 연결했다. 전체 코드 점검에서 루프 비주얼+사운드 큐의 사운드 누락, `PersistentAura` 콜드 로드 루프 사운드 미재생, `BudgetedImpact` 보스/NPC 오분류 및 VFX 누락, `CombatContact`/`MountainDragon`의 `-NullRHI`·0-extent·월드 널 가드, `MultiPartHitComponent` 유효성 가드를 수정했다. UE 5.9 Direct UBT `Project_JEditor Win64 Development` 0오류/0경고와 신규 `ProjectJ.SkillArchitecture` 6건을 포함한 RHI 자동화 22/22 통과를 확인했다. 실제 신규 사운드/전직 에셋 제작, PIE 다중 클라이언트 시각·청각 확인, Cook/패키징은 별도 검증 대상이다. [전투 연출·서버 판정](../Combat/Architecture/CombatVFXArchitecture.md)

**2026-12-04 · 사냥과 전투 작업 마감 점검.** 초원 잡몹과 산악룡의 조우·보상, 무제한 체력 훈련 허수아비, 스펠블레이드 기술 효과와 서버 판정을 저장 에셋 및 소스와 대조했다. 기본 1·3타와 T의 별도 복귀 연장 실험을 작업 전으로 복원했다. 이전에 채택한 포즈와 현재 복귀 검증 범위는 스펠블레이드 인계 문서에 있다. 롤백 후 UE 5.9 에디터 빌드와 월드 이벤트·콤보·검기·지면 피해·연습 피해 계측 자동화 11건이 통과했다. [사냥과 전투 적용 현황](../Combat/Reports/Hunting_Combat_Baseline_2026-12-03.md) · [Spellblade 스킬 인계](../Animation/Authoring/Spellblade_Skill_Handoff.md) · [전투 연출·서버 판정](../Combat/Architecture/CombatVFXArchitecture.md)

**2026-12-03 · 사냥과 전투 스킬.** 교체 가능한 MainWorld에 초원 잡몹 스폰·추적·재생성과 일반 사냥 경험치, 산악룡의 일정·체력별 패턴·부위 판정이 연결돼 있다. 스펠블레이드와 대검의 검기·지형 효과와 서버 접촉 판정, 삼인칭 맵의 무제한 체력 연습 대상, 복귀 재작업 시 기준이 되는 현재 포즈를 [적용 현황](../Combat/Reports/Hunting_Combat_Baseline_2026-12-03.md)에 연결했다.

**2026-12-01 · 5.9 통합 감사 후속.** `5.9`의 Windows Editor·Game 빌드와 로컬 실행에서 대검 2연결의 권위 피해, 던전 120초 지연 재접속과 180초 만료 회귀, 스펠블레이드 몸체 LOD0~2, 파티 HUD를 확인했다. 근거리 50체에서 몸체 LOD0과 소유 망토의 천 물리를 유지하고, 호환 원격 망토를 본 모션으로 표현한다. 전신 래그돌 기상과 운영 환경 검증은 후속 항목이다. [UE 5.9 Preview 2 통합 감사](../Review/Audits/Project_J_UE59_Integration_Audit_2026-11-30.md#2026-12-01-로컬-후속) · [원격 망토 성능](../Performance/README.md#스펠블레이드-원격-망토의-본-기반-경량-모션--2026-12-01)

**2026-11-30 · 플레이어 UAF.** `5.9`의 클라이언트 기본 포즈 평가값은 `ProjectJ.Animation.UAFBlendStack 3`이다. 마스터와 링크드 ABP는 상태·재생·레이어를 소유하며 호환 포즈는 UAF로, 비호환 포즈와 전용 서버의 판정은 기존 경로로 평가한다. 메시 공간 조준 합성의 기본값은 엔진 노드다. 새 외형은 공용 마스터를 재사용하고 새 직업·라이더는 선택한 레이어와 프로필을 검증한다. Win64 Development의 50·200명 패키지 비교와 실제 스펠블레이드 2클라이언트 타격, 대검 라이브 소켓 수명을 검증했다. [제작·에이전트 작업 순서](../Animation/Authoring/UAF_Presentation_Authoring.md) · [실행·성능 근거](../Animation/Architecture/Player_Locomotion_Architecture.md#마스터-abp의-uaf-평가)

**2026-11-29 · 5.9 브랜치.** UE 5.9 Preview 2(CL 60738873)에서 Editor와 Win64 Development 게임을 빌드했다. 프로젝트 블루프린트 80개를 컴파일했고, 한국어 플레이어 회귀 155개, 이동·복제·스트리밍 집중 검사 25개, D3D12 의상·PSO·Iris 검사 3개가 각각 통과했다. 검사 모음 사이에 중복 항목이 있다. MMO 샌드박스에서 탑승·비행 47.35m·UI 복원을 확인했다. 시작 맵·메인 월드·샌드박스를 포함해 3,373개 패키지를 오류·경고 없이 Windows용으로 쿠킹한 뒤 패키징했고, 패키지에서 D3D12 메인 월드 진입과 정상 종료를 확인했다.

MCP 클라이언트의 프로젝트 지침 수신과 도구 검색, Graph DSL의 GameMode 읽기, Chooser 행 조회, Knowledge Base 문서 검색을 확인했다. 선택형 캐릭터 제작 도구는 에디터에서 Mass 보간 trait, 오프라인 애니메이션 가져오기 설정, UAF AnimGen 컨트롤러·노드, Kimodo 생성기를 로드했다. 실제 프로젝트 클립 제작과 5.9 전용 서버·대규모 멀티플레이 부하는 별도 검증 대상이다. [사용법과 엔진 전환 절차](../../README.md#59에서-사용할-수-있는-기능)

5.9 전환 이후 Spellblade의 보조 본·전투 판정·납도 무기를 이관하고, 플레이어의 Strafe Chooser와 원격 ABP 포즈 갱신을 조정했다. 시작 맵의 비전투 주민 한 명은 근거리 ABP와 원거리 MassCharacters를 전환한다. 기존 캐릭터가 Mover와 복제를 소유하고 동료는 기존 NPC ABP를 사용한다. 주민 UAFMass는 에디터 실험이다. [Spellblade 이관](../Animation/Authoring/Spellblade_Migration_2026-11-01.md#59-공중-공격과-본-이름-점검) · [플레이어 로코모션](../Animation/Architecture/Player_Locomotion_Architecture.md#59-로코모션과-군중-검증) · [주민 군중 구조와 수치](../Animation/Architecture/Ambient_NPC_Crowd_UE59.md)

**2026-11-25 제작 맵·군중·소셜 적용 점검.** MainWorld B01의 기존 조우에 보스와 개인 보상을 연결했다. 저장 후 새 에디터로 재검사했고 D3D12 단독 PIE에서 안전 집결지 대기, 접근 시 생성, 클리브 경고, 일반 공격 10회 처치와 2,645골드 우편을 확인했다. 필드 보스의 파티 공유는 처치 위치와 서버가 확인한 파티원 위치를 사용한다. 온라인 차단 목록은 PostgreSQL의 캐릭터 세션에 연결했다. 제작된 기능, 엔진 기능이 실제로 작동하는 경로, 추후 규모 검증 항목은 [제작·런타임 후속 점검](../Architecture/Planning/Project_J_PhaseAD_Codex_Audit_2026-11-25.md#제작런타임-적용-후속-점검)에 기록했다.

**2026-11-25 온라인 게임플레이 후속 변경.** 온라인 퀘스트 수령은 아이템·XP·완료 이력을 PostgreSQL에서 함께 확정한다. 필드 보스는 처치별 지급 명단과 재생성 대기 시간을 SQLite에 함께 저장한다. 온라인 입장 준비 조건에 저장소 복구와 채널 등록 응답을 연결했고, 플레이어가 FIFO 순번을 보고 대기를 취소할 수 있다. 아래 Phase A~D 감사는 이 변경 전의 기록이다. [후속 변경과 검증 범위](../Architecture/Planning/Project_J_PhaseAD_Codex_Audit_2026-11-25.md#온라인-게임플레이-후속-변경)

**2026-11-25 Phase A~D AAA 서버·백엔드 인프라 구축, 2차 독립 감사 및 전체 회귀 589/589 마감.** 서버 생존 코어(`UProject_JServerLoadGovernorSubsystem` 3단계 히스테리시스 실측 틱 제어, `UProject_JCrowdDensityNetObjectFilter` Iris 네이티브 Top-K 군중 밀도 필터, 연출 부하 감축)(Phase A), 서버 권위 무결성 라이브 배선·보안 감사 RPC, 논블로킹 Prometheus `/metrics`·`/healthz` HTTP 서버, PgBouncer·Prometheus/Grafana 관측성 스택·SQL `012_audit_partitioning_and_queue.sql`(경제/보안 감사, 85% 포화 오버플로우·FIFO 로그인 대기열, 영수증 만료 정리)·선택적 Go/Valkey 플러그인(Phase B), 강제 연결 종료·Outbox 정착을 포함한 Graceful Server Drain 및 프로덕션 HTTP+HMAC-SHA256 핸드오버 트랜스포트(Phase C), Linux DS/Agones 배포 팩(Phase D)을 구현하고 2차 독립 감사(P0 0건, P1 9건·P2 1건 수정)까지 완료했다. 기존 에셋/테스트 실패 4건(`VisualPressure`, `MannyFoundation`, `MontageAuthoringIdempotence`, `PlayerMasterHierarchy`)도 함께 해소해 Direct UBT 0오류/0경고, 8모듈 DAG(`20도메인, 205기능`), 전체 RHI 회귀 **589/589**(실패·미실행 0건), 실 PostgreSQL 16.15 동시 경합(40건→4티켓 정확 격리), 실 Windows Nakama 3.25.0+PostgreSQL+UE DS 로그인·우편·던전·드레인·공식 Prometheus 3.2.1 수집, Agones 1.47.0 CRD 검증 및 24인 Iris 필드 보스 **24/24/24/24**(Idle p95 4.688ms, Burst p95 5.165ms / max 7.071ms, 33.3ms 초과 0틱)를 통과했다. 운영 배포 잔여는 실제 호스팅 연결(Nakama/PostgreSQL/영속 볼륨), Linux DS 배포 전 POSIX SQLite VFS 구현(`Project_JProfileDatabase.cpp`는 현재 Win32 롤백 VFS 전용), 컨테이너/Agones 실기동, 분리 호스트 100~200인 실측이다. [Phase A~D 독립 감사·마감 기록](../Architecture/Planning/Project_J_PhaseAD_Codex_Audit_2026-11-25.md) · [로컬 K3s/Agones 및 Linux DS 가이드](../../Infra/deploy/agones/k3s-local-setup.md)

**2026-11-25 Wave 1~4 및 A-1~A-3 로컬 대규모 최적화 마감.** 서버 멀티스레드·중앙 공간 이력(`TG_PostPhysics`)·Mass 무할당·비동기 투사체(Wave 1), Iris 5티어 전투 우선순위·전용 서버 INI(`DDoSDetection`)·세션/보스/클라이언트 병목(Wave 2), 비재진입 Outbox·그래픽 프리셋 `ECVF_Scalability`·원격 몽타주 정책(Wave 3), `FProject_JProfileDatabase` Win32 VFS 기반 SQLite 영속 Outbox·핫 저널 크래시 복구·데드레터 리드라이브(Wave 4), 그리고 온라인 퀘스트 진척(`011_durable_quest_progress.sql`)·던전 클리어 영속 통합(A-1), 저장 `BP_Spellblade` Hidden Leader 원격 오프스크린 최적화(A-2), QPC 3구간 전투 지연 계측(A-3)을 완료하고 교차 감사를 마쳤다. 설치형 UE 5.8 Direct UBT 0오류/0경고, 8모듈 DAG, 확장 회귀 **235/235**, 24인 Iris 필드 보스 **24/24/24/24**(Burst p95 5.489ms, 33.3ms 초과 0틱)를 확인해 로컬 코드 최적화 사이클을 종결했다. 라이브 Nakama/PostgreSQL 011 배포·동시 부하, 소스 엔진 256+ 슬롯 Iris, 호스트 분리 100~200인 교전 및 장시간 상주는 운영 인프라 게이트로 유지한다. [Wave 3·4 및 A-1~A-3 감사 인계](../Architecture/Planning/Project_J_Wave3_Wave4_Audit_Handoff_2026-11-25.md) · [MMO 감사 후속 기록](../Architecture/Planning/Project_J_MMO_Audit_Followup_2026-11-24.md)

**2026-11-24 구현·검증 기준.** `점검.md`의 독립 감사에서 로컬 PostgreSQL 저장과 두 서버 던전 이동, 전투 수명·병렬 평가, 원격 경량 망토·그래픽 설정과 저장 맵의 보스 경고를 연결했다. 야간 재검증에 앞선 로컬 Iris는 필드 40/40·던전 24/24 확정 타격과 완주를 기록했다. 전용 서버의 베이크 공격 계약은 본 갱신 없이 스윕을 만든 회귀를 통과했고, 40인 기본 공격은 라이브 소켓 경로를 사용했다. 최신 장비·조준으로 실제 200인 재실행과 부하 환경 분리는 남아 있다. [감사 후속 현황과 검증 시작점](../Architecture/Planning/Project_J_MMO_Audit_Followup_2026-11-24.md#다시-검증하기-전에)

**2026-11-23 기반 구축 이력.** Phase 1~3 시스템 기반, 공통 부모 연결, 스타터 에셋 7종과 버그 8건을 다룬 단계다. 당시 Editor 빌드, `WiringFinal_Run1` 101/101, `BugHuntFinal_Run2` 62/62, 8모듈 DAG 검증을 기록했다. [안정화·청사진·시스템 구축 기록](../Architecture/Planning/Project_J_MMO_Hardening_And_Blueprint_2026-11-22.md) · [콘텐츠 제작·시스템 연결 가이드](../Architecture/Blueprints/Content_Authoring_Integration_Guide.md)

**2026-11-24 야간 재검증.** 동일 호스트의 Iris 필드는 16·24·32인에서 타격·체력 수신·정상 로그아웃을 통과했다. 40인은 서버에서 전원 타격을 확정한 뒤 물리 메모리 보호선에 걸렸다. 별도 D3D12 관측 던전 16인, 집중 회귀 7건과 PGlite도 통과했다. Burst 처리 시간 외삽은 RAM 병목·Iris 입장 한도와 분리해 다음 검증 인원 선택에 사용한다. [실행별 결과](../Architecture/Planning/Project_J_MMO_Audit_Followup_2026-11-24.md#문서-기준-로컬-재검증--2026-11-24-야간) · [수용량 추정과 호스트 분리](../Architecture/Planning/Project_J_MMO_Audit_Followup_2026-11-24.md#수용량-추정과-분리-호스트-검증)

**이전 167차 마감 기록:** 사용자가 약5일의 작업 시간을 지적하며 현재 기반의 정말 필수적인 작업만 요청했고, 현재 수정·최종 검증·인계를 끝으로 종료하기로 합의했다.167에서 해당 필수 마감을 완료했다. 미래 콘텐츠 실행 기능 추가·선택 고도화·별도 성능/엔진 실험은 보류한다. 아래 장기 지도·과거 active/다음 작업 표기·시간 추정을 자동 확장 지시로 실행하지 않는다. 운영 provider/소스 엔진 미정·전체 규모 성능의 미입증은 보존하며 전체 MMORPG 완성으로 표현하지 않는다. [최종 마감 기록](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)의167차와 보류 경계를 따른다.

167은 canonical 예측 hit에 기존 node 시작 시각·visit을 함께 전달해 source 실행 시계만 고정 보정하고 target query는 유지했다. 서버는 실제 owner 연결 기반의 제한된 lead·현재 key/visit/공간/packet과 immutable clock을 검증한다. 기존 RPC와 typed RPC는 한 예산·검증·효과 본문을 공유하며 protocol13이다. 권위 명중·geometry/head 범위·NPC non-MM은 유지했다.

실제 전용 서버+두 NullRHI client·고정75ms/loss0·native 이동 대상에서 수락 Seq1/key4, authority 접촉0·GE1·HP1000→990·정리를 확인했고 원 trace의 SSRRequest⊇ApplyEffect⊇ApplySpec 중첩으로 인과를 검증했다. 기존 strict 로그 parser의 false는 보존하고 현재 같은 functional gate로 offline 재판독했다. 관련 고유7 native(기존 유효6+최종1)·파서27개와 Editor367/Game126 full0이다. 두 fixture 실패는 보존했으며 최종 자연9frame history와 초기화 뒤 정지를 확인했다. wire 이후 생산 코드는 불변이고 후속 변경은 테스트/reader뿐이다.

최종 Source1274/runtime39·Source6/Script1·신규/Config0·보호28asset 변경0이며 native 전후/최종 Editor runtime을 대조했다. 근거 `Saved/ArchitectureBatch167ExecutionClock/Verification167.json` SHA29186b2e0778d8ead2010d61ab79eb3cf0b483abf2fee9958188e99f0b94d48f, `FinalWorkspace167.json` SHA01a175a5d479440d3037bfc536da35c62c7610e8e39f3275728ab233992a7f1f. 필수 기반의 마감이며 운영 서버/DB/인증·모든 콘텐츠/지연·규모 성능·새 release 검증은 별도다.

166차는 기존151의 actual autonomous LMB/GAS/몽타주·고정 native 이동 대상을75ms/loss0에서 관측했다. 첫 실행은 owner 접촉6/authority 접촉0·GE0·HP1000 유지와 `PacketUnavailable`였다. 기존 거절 로그에 query/active start/보유 packet 범위만 추가한 동일 조건 재현도 owner 접촉5/authority0·GE0이다. 두 실행은 각각 native0×3으로 정상 종료·정리했지만 strict 판정은 실패다. 수락이나 전체 A09 완료로 계산하지 않는다.

실제 Seq1/key4는 Query42.582311500280966, ActiveStart42.012281108647585, oldest42.678044106811285/newest42.811192706227303, 보유5였다. 요청은 공격 시작 이후지만 최초 authority packet보다95.7326ms 이전이어서 기존50ms head 범위에서 기하 검증 전에 거절됐다. 허용 범위·반경·권위 명중·이동 경로·시계는 바꾸지 않았다. 이 결과는 관측 경계의 특정이며 root-cause fix나 타깃 기하 교차 증거가 아니다. 다음167은 target query 시각과 source 실행/단계의 서버 검증 가능한 결합을 설계·구현하며, 임의 두 시각 조합이나 추측 ping 차감을 채택하지 않는다.

Editor364/Game125 full direct UBT0, 변경은 생산 cpp의 읽기 전용 진단1파일뿐이며 새파일/Script/Config0·NPC non-MM·보호28asset 변경0이다. Source1274/runtime38+host1, 각 wire 전후와 Game 이후 최종 Source·Editor 바이너리를 대조했다. 근거 `Saved/ArchitectureBatch166AutonomousSSR/Verification166.json` SHA3e707a21d0b402ba351dc8317df82dcb74ed5602f75a077a6af261ab7b531f05, `FinalWorkspace166.json` SHA92bc925448b9658cc33b705ffc4676a07b9789efa34aa74280a40d1994adc752. 전체 목표는 active이며 기존165 완료·운영/엔진/규모 잔여는 유지한다.

165차는 퀘스트의 선택 아이템 묶음과 XP·완료 이력을 실제 native 권위/Standalone 영속 Claim에 연결했다. 제작의 기존 출력 포장기를 `PlanGrant`로 재사용하고 GT에서 canonical ID/version/MaxStack을 값으로 캡처한다. receipt miss에서만 worker가 포장·ID 생성을 수행하며 core+완료 page+lease+receipt를 기존 한 트랜잭션으로 확정한다. 가방/byte/XP 실패는 부분 지급하지 않는다. 빈 보상의 기존 해시·형식과 native 비장착 잠금은 유지한다.

실제 설치 전에 마지막 ASC getter 뒤 binding/참가자/규칙을 다시 확인하고 모든 값을 설치한 뒤 알린다. 지급 전 신원 교체는 적용하지 않고, 지급 후 교체는 뒤따르는 이전 알림을 중단하며 이미 확정한 보상을 되돌리지 않는다. 원래 프로필 재열기로 정확한 아이템 ID를 복구했다. 공통 설치/알림 본문을 재사용하며 새 manager·runtime timer·profile format·NPC 모션매칭은 없다.

최종 Editor363/Game124 full direct UBT0이다. 고유12개 관련 사례는 Native165_1의 유효6개와165_2의 유효5개, fixture 수정 후165_3의1개를 연결해 테스트 경고0이다. 첫 실행은 진단 hook을 초기 checkpoint 전에 설치해 native3으로 종료했고, 두 번째의1실패는 기본 퀘스트를 빈 목록으로 가정한 fixture였다. 실제 baseline current1/history0/revision0/items0 보존으로 수정했으며 실패 원자료는 유지했다. 생산16파일은 세 실행 사이 불변이고 변경은 해당 test CPP뿐이다.

최종 Source/설정/스크립트1274항목·runtime38+host1, 변경 Source22(신규6)·Config/Script0·보호28asset 변경0이다. 각 native 전후와 Game 이후 최종 Source·Editor 바이너리를 대조했다. 근거 `Saved/ArchitectureBatch165QuestRewards/Verification165.json` SHA0be975ff4fc1037426d6c4a21d9b6325e4d49b7ff9222d7bc882a9628b14c4d9, `FinalWorkspace165.json` SHA0233a0a52ab7d7e1619743675374c7e6a54618e740a280447576cfa8f410d429. 실제 네트워크 영속 보상/운영 provider·전체 규모 성능·새 Cook/Shipping은 별도다. 전체 목표는 active이며 다음은 기존151·162의 actual autonomous accepted SSR 경계를 이어받는다.

164차는163의 owner32ID page query·summary 변경/복구를 실제 전용 Editor 서버+2RHI socket에 연결해 정상/75±25ms·손실10%·중복5% 모두 통과했다. native PC/PS/defaultQuest를 사용하고 authority만65완료/활성1을 준비했다. public query32/32/1, foreign PS/컴포넌트가 실제 존재하지만 개인 summary GUID/상태/page는 비공개, valid own-empty 응답, 실제 Append66 뒤 Stale→newnonce query32와 정상 정리를 확인했다. 보상 실행이나 client 상태 주입은 없다. ACK뒤0.55초 native tick으로 기존0.5초 승인 정책·고정 기한을 유지한다.

생산 수신기 page view에 실제 accepted Request/RequestedOrdinal도 보존한다. 기존 UI/쿼리 집중2 native가 Success·경고/실패0이고 Editor358/Game123 full direct UBT0이다. 기존163의17개는 재실행하지 않았다. 실제 두 조건은 각각native0×3/timeout0·server6/client각6행, native/두wire Source/runtime 동일성과 Game 이후 최종 Source·Editor 바이너리를 대조했다. Source/Script6파일(신규 inl1)·1268항목/runtime38+host1·Config/보호28asset 변경0이다.

근거 `Saved/ArchitectureBatch164QuestHistoryWire/Verification164.json` SHA39d97a6263434f89575ddd1b7ec181100bad7cfafab3644f14aac0b588bbaac0, `FinalWorkspace164.json` SHAa4ca1623b2567762ac9be21f23679d29d5e36748767465f7a6111962034c7063. 새 네트워크 영속 보상/인증·전역 권위·모든 queued epoch/순서·규모 성능·Cook/Shipping은 별도다. 다음165의 XP+아이템 보상 공통 packing/원자 publication은 Saved 설계만 준비 중이며 구현 완료가 아니다. 전체 목표는 active이고 [현재 작업 계획](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)의164차를 따른다.

163차는 활성 상세128개와 누적 완료 이력(64ID/page·최대1024pages·65536ID 예산)을 분리했다. Claim은 완료 사실을 보존하면서 상세를 제거하고 재수락/재보상을 막는다. immutable page를 공유해 hot snapshot/아이템·XP/진행에 전체 이력 복사·직렬화를 추가하지 않는다. 기존64KiB core/record와256KiB transaction 한도를 유지한 Format4 core+page+lease/receipt 원자 커밋, revision/동일 read transaction hydrate, 레거시 검증 뒤 이관과 raw claimed progress·mixed DB offline migration을 연결했다. 개발 LocalProfile record budget4096만 명시하고 generic1024/Standalone guard는 유지한다.

실제 journal은 현재128행/완료32label과 수동 페이지 조회를 재사용한다. owner-only 요약·nonce/character/session/source fence·Unknown 의미와 이전 source의 정확한 정리를 적용했다. 새 manager/VM/timer는 없고 NPC non-MM은 유지한다. wire 변경은 protocol12이며 native 호환 검사는 기존8/직전11을 거절했다. Editor357/Game122 full direct UBT0, 같은 source의 관련17 native 전부 Success·경고/실패0/native0이다.65536 bulk 값·legacy128→새 수락/129번째 완료·실제 저장/재접속/XP·제작·UI/GC/페이지를 확인했다. Source28파일(신규5)·1267항목/runtime38+host1·Config/보호28asset 변경0, native 전후와 최종 Source·Editor 바이너리를 대조했다.

근거 `Saved/ArchitectureBatch163QuestHistory/Verification163.json` SHA a32a3a2b8fd25756865a53e1be9cc6baff6e9fbae9ce3f22974298e6bf336483, `FinalWorkspace163.json` SHA57ed35b001e057907fb9c6a56d2c1ead8d8040e59a49ebc3950ea9e2e594c974. 다음164는 실제2socket의 새 page RPC·owner privacy·summary 변경/재조회 검증이며 Saved 후보만 준비 중이다.163 마감 시 실제 원격 page 전달은 아직 미입증이고 새 Cook/Shipping·운영 provider·반복/계정/시즌 퀘스트 규칙·전체 규모 성능도 별도다. 전체 목표는 active이며 이전161–162의128 lifetime 제한은 아래의 당시 발견이다. 최신 계약은 [현재 작업 계획](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)의163차를 따른다.

161–162차는 실제 퀘스트 UI의 위젯 재사용과 서버 접촉·LOS 경계를 보강했다. 저널은 현재 source의 QuestId별 행/label/button/content를 최대128개 재사용하고, 사라진 ID는 제거하며 데이터 순서·scroll을 보존한다. 캐릭터/source/화면 소유자 교체·NativeDestruct에서 이전 command의 HUD 참조를 먼저 제거한다. 이전 UI의 늦은 정리가 다른 live owner의 새 행을 지우지 않으며 새 VM·queue·timer·UCLASS는 없다. 기존 quest XP/영수증·CAS·craft escrow·session detach 기반은 재사용했다.

rewind 없는 대상은 segment AABB 겹침 대신 기존 근접 producer와 동일한 native Pawn sphere query의 실제 requested actor 접촉으로 검증한다. 양쪽 notify와 SSR이 작은 private query를 공유하고 설정은 dispatch/request당 한 번 생성한다. 모든 선택된 packet의 LOS는 해당 server segment origin을 사용한다. 이전 legacy 경로는 client hint가 아니라 최신 server trace origin을 사용했으므로, 선택된 과거 origin과의 불일치를 수정한 것이다. 현재 물리/시야 질의이며 동적 월드의 역사 재현이나 A09 실제 autonomous gameplay SSR 완료가 아니다.

최종 Editor356/Game121 full direct UBT0, 관련 고유8개 native 사례는 최초 유효7개와 Slate 미구현 getter 전제를 수정한 UI1개를 연결해 경고/실패0이다. 최초 스크롤 실패를 보존했고 실제 TakeWidget·offset9 양성 대조를 넣었으며 생산9파일은 불변이다. 기존 실제 SSR6사례·float64 왕복도 전용 Editor 서버+2socket native0×3/timeout0으로 통과했다. source/runtime 전후와 최종 Source·Editor 바이너리를 대조했다. Source11파일(신규 private query2)·1262항목/프로젝트 runtime38+host1, Config/보호28asset 변경0이다. 근거는 `Saved/ArchitectureBatch161QuestProjection/Verification161.json` SHA19fe2afb16809b69a2ba6a95d771bc77abcd92dee32a1f1ae939b8aaff02d630, `Saved/ArchitectureBatch162SSRGeometry/Verification162.json` SHAa6703c2ba400750f51a41334fa4ebbf1697a6fddd21d26d76fcff6618b489dd8, 공통 `FinalWorkspace161162.json` SHAcf6287e6a8236bf3191a087f9408993f4ecd585c582b0e803c31d793bbf4d7c9다. 실제 UI 픽셀·ms/FPS·장기 heap·규모·Cook/Shipping·운영/엔진 의존 잔여는 별도다.

**다음 구체적 확장성 경계:** Quest `Accept`와 `PlanAcceptance`의128 한도는 claimed를 포함한 전체 `States`에 적용되고 Claim은 그 행을 남긴다. 활성 상태 예산과 누적 완료 이력의 분리가 필요하다. 단순 cap 증대나 완료 행 삭제로 재보상 방지를 약화하지 않고, 기존 snapshot/receipt·저장 이관·복제/저널 소비를 함께 이어간다. 현재161의128 cache는 현행 상태 계약에 맞춘 것이며 이 장기 진행 경계의 완료로 세지 않는다. 상세는 [현재 작업 계획](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)의161–162차와 후속 범위를 따른다. 전체 목표는 active다.

159–160차는 아이템 요청 응답의 공유 승인 경계와 NPC 동적 복제의 실제 소비를 마감했다. Inventory use/bag와 correlated equipment는 공유 예산에서 거절된 새 요청에 Reliable 실패 응답을 만들지 않는다. 장비의 기존 직접/legacy 실행 결과와 단일 과금, 승인된 도메인20/s 오류 응답·persistent Pending/최종 완료는 유지한다. 새 queue·manager·timer·RPC나 UI 재시도 정책은 없다. 기존 UI의 source/request timeout과 durable unknown 처리도 유지했다. 이는 거절 후 응답 생성 경로의 원인 수정이며 실제 네트워크 바이트·메모리/FPS 개선 측정은 아니다.

기존 AuditNetwork에 opt-in NPCAssemblyOnly를 추가해 실제 native NPC의 absent→동적 Hit/Presentation 생성, 첫 클라이언트 active ACK 후 늦은 두 번째 접속의 persistent warning 복구, 동일 컴포넌트 Stop/Start 재사용과 정상 Actor 파괴를 검증했다. 실제 기본 routing·서버 helper·공개 warning API를 사용하고 client 컴포넌트 생성·복제 property 주입·관련성 override·Iris Stop/Start는 없다. 늦은 클라이언트의 최초 시작 RPC는0이고 재시작 RPC는 두 클라이언트 모두1이었다. 정상/75±25ms·10%손실·5%중복 조건이 각각 native0×3·timeout0·server6/client6+5행과 Source/runtime 동일성으로 통과했다. 초기 단발 control RPC의 null 참조는 기한을 연장하지 않는 제한적 재전달로 수정했고 실제 null/replica0→동일 객체 유효/replica1을 관측했다.

최종 Editor354/Game120 full direct UBT0, 명령 경계의 고유4개 native 사례는160_1의 유효3개와 fixture 입력 두 곳만 수정한160_2의1개를 연결해 경고/실패0이다. 생산4파일은 두 native와 최종 사이 불변이다. 합계 Source/Script10파일(신규 inl1),1260항목·프로젝트 runtime38+엔진 host1, Config/보호28asset 변경0이다. Game 이후 최종 Source와 실제 wire의 Editor 바이너리도 대조했다. 초기 컴파일 오류·잘못된 제어군·실패 socket은 보존했다. 근거는 `Saved/ArchitectureBatch159NPCRemote/Verification159.json`(SHA f441d56f911fb57dea6ac76df70931ba6ce972c7f8b468300665f8920cbf3424), `Saved/ArchitectureBatch160CommandReplyAdmission/Verification160.json`(SHA1bb154ad1ce777ef243335e0378beb7b30cfed540906cee18b1f480b03c301ce), 공통 `FinalWorkspace159160.json`(SHA47f94d99796cb2ddb2720af770f53caf7f8ca24e2daadc8ba0c44fcd0ec827de)이다. 상세 계약은 [현재 작업 계획](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)의159–160차를 따른다. 실제 애니메이션/피해를 동반한 원격 NPC·경고 품질/피해 이전 표시·A03/A07/accepted SSR·운영 저장/분산 권위·규모 성능·새 Cook/Shipping은 여전히 별도이며 전체 목표는 active다.

158차는 아래 전체 준비도 점검에서 드러난 NPC 전투 조립 경계를 보강했다. `StartCombatActions`가 GAS grant 전에 HitValidation·Presentation을 필요할 때 생성하고, 기존의 정확히 하나인 등록·복제 컴포넌트와 제작 설정을 재사용한다. 중복/미등록 구성은 거절하고, 콜백 뒤 owner/world/ASC revision·외부 claim을 다시 확인한다. 성공한 컴포넌트는 Stop 이후 actor 수명 동안 보유해 재사용하며 새 Tick·manager·모션매칭은 없다. 실제 RenderedCrowd와 Nav 검증의 수동 Hit 보충도 제거했다.

Editor350/Game119 full direct UBT0, 집중 검증은 Native158_1의 유효5사례와 Native158_2의 수정 후1사례가 경고/실패0이다. 최초 실패는 기존 saved canonical 궤적의 지문 불일치였다. NPC·플레이어 공격 두 개의 공개 RAW 미리보기에서 각각34개 키·시간·mesh/montage/window가 정확히 같고 좌표 차이0임을 확인했다. reflected 제작 스키마 변경에 맞춰 원본을 백업하고 기존 공개 Bake로 두 파생 데이터를 갱신했다. 기존 엄격한 전체 struct 비교는 유지했으며, 새 프로세스의 선택 Data Validation도2/2·경고0이다. 보호28입력 중 변경은 이 두 파생 공격뿐이다. non-MM NPC1+별도 recipient1의 실제 RHI 실행에서도 생산 helper 조립·montage·GE1/HP10 감소·자연 종료·예산 복귀·정리를 확인했다. 이 실행은 지문 갱신 전 입력이고 수치 궤적은 갱신 후에도 동일하다.

담당 생산2+검증 소비자3파일·Source/Scripts1259, 프로젝트 runtime38개와 별도 엔진 host1개이며 Config0이다. 각 실행 전후 Source/runtime과 최종 Source가 일치하고, Game 빌드 사이 재사용한 Editor DLL도 동일하다. 근거는 `Saved/ArchitectureBatch158NPCCombatAssembly/Verification158.json`(SHA c026e33b9f84c25e108e2554134314ed19b1a206dd1edc643d6abc417547f653), `FinalWorkspace158.json`(SHA131414f8c929418605c169726573d37dd524ff8d76c1fcb3be972d447423127b)이다. 실제 원격 NPC 동적 컴포넌트/경고 복구·새 Cook/Shipping·규모/FPS·공급자/엔진 의존 잔여는 완료로 세지 않는다. 아래 전체 감사는157 당시의 읽기 전용 대조이며158 후속을 함께 반영했다. 전체 목표는 active다.

2026-11-04 사용자 요청으로 전체 기능군의 완료도와 새 에셋 적용 범위를 다시 점검했다. [전체 준비도·재사용 범위 점검](../Review/Audits/Project_J_MMO_Architecture_Readiness_2026-11-04.md)이 최신 종합 판정이다. 여러 도메인의 실제 공통 기반은 존재하지만 모든 MMORPG 실행·운영·규모/품질 완료는 아니다.205개 카탈로그는 계약이고, 신규 에셋은 기반/컴포넌트·정의·rig·bake·등록 경로에 연결해야 한다. 특히 NPC helper의 필수 HitValidation 조립과 검증 fixture의 보충을 구분했고, 현재 BP 자체의 고장을 단정하지 않았다. 실제 네트워크 저장/인증·분산 권위·엔진 경계·대표 혼합 성능은 미완료다. 콘텐츠 전체 제작의 부재를 현재 결함으로 세거나 새 전수 테스트를 요구하지 않았다. Source/Config/에셋·엔진 실행 변경0,157 지문1259/39 일치이며 지속 목표는 active다.

157차의 GAS 데이터 실행 승인·수명 보강을 마감했다. client TargetData/Cancelled/GenericEvent/VectorEvent는 현재 세션·recipient와 실제 활성 실행의 handle/key를 확인한 뒤 native cache에 전달한다. 새 client 활성화는 예약/활성/종료 중 실행을 포함한 headroom을 먼저 확보하고, 기본128은 실제 수용량 보장이 아니다. 서버가 실제 시작한 작업은 계속 추적·수신하므로 전체 실행의 전역128 상한도 아니다. 종료 전 payload 소비와 종료 후 exact serial 반납, ActorInfo 변경의 revision 선점·재진입 보호를 추가했다. header-only `UProject_JGameplayAbility`는 자신의 native 활성·종료 상태만 읽으며 별도 상태·Tick·RPC를 만들지 않는다. 실제 전투4개 C++ 부모와 검증용 Ability를 연결했다. 일반 AbilitySet의 `UGameplayAbility` 형식은 유지하지만 client cache-payload 참여에는 이 instanced 기반 클래스와 LocalPredicted/ServerInitiated 정책이 필요하다. 외부/NonInstanced 클래스의 일반 활성화와 payload 지원을 혼동하지 않는다.

최종 Editor349/Game118 full direct UBT0, 집중 검증은 Native157_1의 유효9사례와 fixture 수정 후 Native157_3의1사례 native0/경고·실패0을 연결했다. 생산7파일은 두 실행 사이 불변이고 재사용한 새3사례 본문도 동일하다. 실제 Ability BP4개의 상속·메모리 내 컴파일/native0·원본 SHA 불변, `TrustedSession157` 전용 Editor 서버+2socket의 native0×3/timeout0·세션 전이·이전 호출 거절·정리를 확인했다. native3/BP/socket의 Source/runtime과 Game 이후 최종 Source가 일치한다. Source/Scripts1259/runtime39, 담당 생산7+테스트2, Config/에셋 변경0이다. 근거는 `Saved/ArchitectureBatch157GASPayloadAdmission/Verification157.json`(SHA c5aa78f72ebff37c202f85689c37de297ea5997e5f109441905d55309b92e468)과 FinalWorkspace157.json이다. 최초 protected 접근 컴파일 오류, fixture 정책 거절과 Standalone ServerInitiated 루프백의 중복 활성화 ensure를 보존했으며 생산 reset·역할/키 강제 변경으로 숨기지 않았다. 미지원 payload 크기/역직렬화·모든 wire epoch·규모/FPS·새 Cook/Stage/Shipping·운영 연동은 완료로 세지 않는다. 전체 목표는 active이며 같은156/157 검사를 다시 시작하지 않는다.

현재 지속 목표는 사용자의 재활성화와 기본안 설계·구현 위임으로 **active**다. 153차는 서버 세션·캐릭터 소유권, 검증 전 생성·명령 보류, 재접속 세대와 이전 입력/GAS 권한 회수, 필수 경고의 기본 표시·복제 복구·수명을 구현하고 로컬 검증을 마쳤다. GameMode의 `bRequireTrustedSessions`는 명시적 opt-in이며 기본 false는 기존 프로토타입 호환이다. `MaxTrustedSessions`는 시작 용량 설정이고 기본128은 수용 성능 보장이 아니다. 소스 엔진·인증/DB/호스팅 공급자는 미정으로 유지하며 Standalone 저장을 네트워크 저장으로 완화하지 않았다. 이전 blocked와 아래 재개 기록은 당시 이력으로 보존한다.

156은 기존PS shared80/s 예산을 client GAS activation/intent에 각각1회, nativebatch에 exact 단일 사용 승인으로1회 적용했다. 재진입·recipient 교체를 fence하고 소진 시 새 활성화/target data를 거절하면서 native End·일반 종료/취소/release·신뢰 서버 직접 활성화를 보존한다. 기존 intent30/s·순번·시각 규칙과 전역 설정은 유지했다. Editor345/Game117 full0, 집중6사례 native0/경고·실패0 및 실제 `TrustedSession156_Baseline1` 전용 서버+2socket native0×3·timeout0·권한 전이/거절/정리가 통과했다. 실행 간 Source/runtime과 최종 Source가 일치한다. 생산GAS Source2/새 테스트1개, Source/Scripts1256/runtime39, Config/에셋0이다. Saved 후보 LF와 실제 Git working-tree CRLF의 정규화 동일성·실제 빌드 SHA는 `Saved/ArchitectureBatch156GASCommandBudget/Verification156.json`을 따른다. standalone payload/event/cancel의 native cache tuple 상한 누락은 소스에서 추가 확인했으며 합법적인 early-data/취소와 activation 거절을 함께 보존하는 후속 보강이 남는다. 전체 성능·운영 완료 주장은 하지 않는다.

155는 실제 전용 Editor 서버+2socket에서 trusted 진입 보류·두 소유자의 native Sprint RPC 양성 대조·권한 이전·이전 PS/ASC 실제 RPC 거절·stale 완료/revoke/captured 작업 차단·정리를 통과했다. Editor344/Game116과 `TrustedSession155_Baseline3`의 근거는 유지한다. PC.Pawn과 nonrep PS.PawnPrivate를 혼동한 초기 검사 오류는 분해 진단 후 실제 연결/ASC 퇴역 기준으로 수정했고 생산 reset은 추가하지 않았다. fixture Source2/runner1 변경이며 외부 인증/DB 복원·모든 queued RPC epoch·대규모 성능 증거는 아니다. 기존153/154 검사를 반복하지 않는다.

154차에서 경고의 실제 네트워크 경로를 이어서 확인했다. 기존 AuditNetwork에 격리 WarningOnly 경로를 추가해 전용 Editor 서버+2실제RHI클라이언트의 정상/75±25ms·10%손실·5%중복 설정을 통과했다. 각 NetDriver 실제값·4RPC·4단계 marker20/RHI·종료·native0×3·timeout0과 동일 Source/runtime을 대조했다. 최종 Editor339/Game115 full0이다. Source3개/기존 runner1개 변경, Config/에셋0이며 원래13사례·SSR/탈것·부하/Cook은 재실행하지 않았다. 기본 비활성 Verbose 진단은 도착/eligibility만 기록하고 생산 상태 적용 순서를 바꾸지 않는다. ineligible0이므로 wire상 역전 거절을 관측했다고 세지 않고, 짧은 경고의 픽셀 표시·피해 이전 도착·late join/AOI·audience/HUD·대규모/Shipping 품질도 남긴다. `Saved/ArchitectureBatch154WarningWire/Verification154.json`을 따른다.

153 최종 Editor337/Game114 full direct UBT0이다. Native153_2의 세션/GAS·예산·저장·기존 표현12사례와 fixture 수정 후 Native153_3의 RHI 경고1사례가 통과했다. 이후 Source 변경은 경고 테스트 한 파일뿐이며 실행별 지문과 최종 Source 동일성을 확인했다. 담당 Source25개 변경, Config/에셋 변경0이다. 한 owner의 경고는 native component1개·고정20선·Tick/로드0의 주의 신호이며, optional Niagara 예산·컬링과 분리된다. 피해 형상·화면 밖 HUD·새 경고의 socket/손실/대규모 성능·실제 인증/저장/분산 소유권은 미검증/미연결로 남긴다. 최초 테스트 설정 오류와 실패 실행을 보존했다. 상세 계약·사용 순서와 잔여는 [현재 작업 계획](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md), 로컬 근거는 `Saved/ArchitectureBatch153ServerSessions/Verification153.json`을 따른다. NPC 비모션매칭과151 월드·전투 근거는 유지했으며 기존 부하/Cook/Stage를 반복하지 않았다.

사용자 재개 요청(2026-11-03T16:00:03.682810+09:00·Asia/Seoul)으로 지속 목표가 active다. 재개 시147 최종 Source/Scripts1245항목·보호26asset hash와150 부분 exporter SHA84e2d437…c87e034가 모두 중단 시점과 같고, 실제 CIM 조회에서 Unreal/빌드/Insights 프로세스0을 확인했다. 저장된150 exporter 정적 마감·typed GPU 분석기부터 이어가며 기존143/148의 봉인 자료를 재사용한다.147/148의 같은 Native/군중/패키지 검증을 반복하지 않는다.149/151은 기존 메모를 재사용하며 새로운 Source 변경이나 재현을 근거 없이 만들지 않는다. 직전 안전 중단은2026-11-03 14:29 KST이며 그때의 코드·에셋·부분 작업을 그대로 보존했다.

150의 저장 부분부터 완료했다. 기존143/148의 정확19frame GPU 세 큐를 새 게임플레이 캡처 없이 export/분석했고, full display timer/thread 동일성과 native raw Id/Type/Name을 엄격히 대조했다. Niagara GPU Ribbons의 실제 양수19회·family union64.5627ms와 nested aggregation/sort/index 작업을 확인했다. 큐별 union/exclusive는 독립 endpoint sweep과 일치한다. Compute의2.0064415s는Frame/RenderGraph wall envelope이므로GPU utilization/순수busy로 해석하지 않고 큐도 합산하지 않는다. per-owner draw·VRAM·인과 FX 비용·FPS 개선·mandatory warning은 미검증이다. Source/Config/asset·품질 변경0이며 Saved/ArchitectureBatch150PresentationClosure/Verification150.json·Closure150.md를 따른다. 최초display/raw 이름 거절과metadata명령 결합 실패는 보존했고, supported raw/display metadata와 독립 명령 문자열로 고쳐 GPU 원자료는 재사용했다.

151 로컬 통합을 마감했다. 실제 fixed native Nav→Mover 이동과 autonomous LMB→GAS/몽타주/서버판정·정확한 종료를 기존 fixture에 연결했고 static147·시간/형상/피해 정책·NPC 비MM은 유지했다. 기존 ThirdPerson 원점은 SM_Cube13 내부여서 올바른 초기 장면이 아니었다. 실패를 숨기지 않고 실제capsule/지면 admission 뒤에만 PlayerState를 게시하며, 실제CDO 치수와Nav foot의 초기2슬롯을 각1회 계산한다. 기존WorldAuthoringLibrary에 작은nativeBuild API를 추가하고 정상Editor post-tick의AsyncLoadLock 해제 후 실제투영→대상만save로 새non-WP 검증맵을 만들었다. 새mapNav범위는 기존R/RMB의 실제이동동선을 수용한다. 초기실패·partial metadata enum오류·nativeAsyncLoadLock 거절과새빈map backup은 Saved/ArchitectureBatch151TemporalCombat에 보존한다.

실제 Editor151_7과 Development 패키지 listen+별도remote2가 모두 native0×3/timeout0·functional/typedcase완료다. nativeNav2point/request1·최대800cm/s·11.47m/자연도착·controller/action cleanup, 서버raw5/owner5(패키지6)·GE1/Health1000→990·34키/동일stamp·atomic최대5segment·자연종료1을 확인했다. localhost observer는패키지에서제외됐다. SSR은 authority hit 뒤의정확DuplicateTarget으로호출/거절만관측했고 rpcAcceptanceClaimed=false다. 수락이될때까지같은장면을반복하지않으며 acceptedSSR·전체A09/품질/규모완료로세지않는다.

최종 Editor334 full directUBT0(17.748초)/Game113 full0(20.614초)이다. strict선택6/valid6·입력28·warn/skip/unable0이며 FinalWorkspace151은선택후Source/runtime와정확히같다. Cook는새Navmap+Entry/ThirdPerson bootstrap만명시했고실제1713+platformskip7=1720·오류/경고0, Stage native0·동일admission을통과했다. 패키지innerexe는Game113 SHA906aa37b…172c19ca와같다. Source/Scripts7변경·Source1245/runtime39, FinalWorkspace151 SHA6a13ea12f38fcd1d0214ce3c80b5af5ebc3f99cfe2d6041968a9e83b3600b21f다. 원보호26asset+ThirdPerson불변·새Navmap1로최종guard28개이고mapSHA872e4e01…72d6d다. 다음Editor335/Game114이며새Shipping/200군중/GPU/MainWorld실행은반복하지않았다.

현재자료로증명된다음로컬생산패치는없으며[현재마감과입력gate](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를따른다. 엔진지원A07/A03·운영provider·실제콘텐츠/품질/자원수용·메모리귀속/acceptedSSR추가증거는미완료다. 사용자는1~2인개발이고서버공급자를아직모른다고밝혔다. 로컬단일서버와기존worker-only 단일호스트SQLite/IRepository를재사용하는개발방향을권장하며, 공급자확정·새DB설치·엔진다운로드는하지않았다. SQLite의분산/전원장애안전성·독립Server Target의실제빌드로확대하지않는다. 전체MMORPG목표는미완료·active이며작업범위나필수gate를삭제하지않는다.

152차 좁은 재확인: 현재 LocalProfileSubsystem::OpenProfile은 NM_Standalone만 허용하므로 로컬멀티서버와SQLite프로필은아직별도경로다. 기존SQLite/IRepository를재사용한다는권장은향후서버권위저장연결을뜻하며네트워크저장완료가아니다. 검증된캐릭터소유·세션진입없이Standalone가드를풀지않는다. A12의false remote-spawn-budget flag도Niagara자체preCull/ET count·distance컬링을보호하지않는다. 실제필수warning cue/audience/가시성계약입력이없어새전역예외/manager를추가하지않았고,150의추가메모와현재계획에근거를남겼다. Source/asset/native변경0·실제엔진프로세스0을확인했으며전체목표는미완료·active다.

사용자 명확화: NPC는 모션매칭을 사용하지 않는다. 플레이어 Avatar의 Chooser/PoseSearch 준비 검증을 NPC에 확대하지 않으며, NPC의 기존 애니메이션·AI·이동·전투 실행 구조는 별도로 최적화한다.

146은 현재 A10 준비/예산/퇴역3파일과 기존 근거만 좁게 재검토했고 새 생산 결함은 확인되지 않아 패치를 만들지 않았다.256 entry/64 visits/4 advances·정확 permit/Stop detach 계약을 유지한다. UE 내부 source/TSet 작업은 프로젝트 callback 상한의 hard CPU/allocation cap과 다르며106 메모리 귀속은 미확정이다. heavy 재현/강제GC/새physical ticket manager는 추가하지 않았다. Saved/ArchitectureBatch146WorldReadiness/Review146.md를 따른다.

147 로컬 통합을 마감했다. 실제 Player의 SK_Spellblade_Complete/별도 target skeleton과 SK_Mannequin source에 대해 offline RAW name remap·native retarget/root lock을 지원하고, 같은 socket UObject의 반복 참조만 허용하면서 별도 same-name 객체 충돌은 차단했다. same-skeleton 기존 NPC keys/stamp는 그대로다. Native147_4 focused1은 Player RAW34키·원본 identity/dirty 보존·alias/충돌·mode stale 판정을 통과했고, 독립 native compressed34샘플의 최대 차이0.000475cm는 진단값으로만 남겼다. 원본22asset을 유지하고 public baker/기존 정의 복제로 attack/combo/style/equip reference4개를 추가했다.

fixture는 기존 직업/장비 grant 공존을 존중해 matching 집합의 실제 active/animating spec을 관측하고, 기존 제어 RPC로 recipient Actor 참조를 전달한다. 새로운 Source lease만 회수하고 class spec의 정상 잔류를 허용한다. 생산 grant/InputRouter 정책은 유지했다. 실제 Editor 원격147_3/4/5가 functional pass·native0×3·timeout0이며,147_3 trace는 SSRRequest1과 그 밖의 AuthorityHit→ApplyEffect/ApplySpec를 구분했다.147_5의 Query40.624511은 retained39.770919–40.635089 안에 있었다. 따라서 future-history 가설을 철회하고 관측된 GeometryUnconfirmed를 기록했다. O(1) 읽기 전용 bounds와 기존 Verbose 사유만 보강했고 시각·예산·판정·쿼리·Apply 순서는 유지했다. 수락/전체A09 성공으로 확대하지 않는다.

최종 Editor326 full direct UBT0(30.443초)/Game111 full0(28.780초)이다. AssetSelection147_2는 strict선택6/valid6·입력27·경고/skip/unable0, Source/runtime 전후 동일성을 통과했다. 기존 공통5map Cook3187+platform skip7=3194·오류/경고0, Stage native0·완료 admission도 통과했다. Cook는 Zen store이며 loose uasset를 가정하지 않고 native ReferencedSet의 정확한 normalized4 package를 확인했다. 초기에 Stage 입력을 실행 이름으로 전달한 preflight 거절은 출력 생성 전이었고, 실제 절대 Cook 경로로 재개했으며 Cook를 반복하지 않았다.

새 Development 패키지 inner exe는 Game111 SHA c3cc2554…6907a8ae와 같다. PackagedCanonicalRemote147_1은 실제 listen+remote2client·host observer 제외, native0×3·timeout0·functional/captured-case 완료다. 양쪽 actual handle2/key4/34키/stamp519875d7…f5f79c2·새combo 일치, server 다중구간 최대5/GE1/Health1000→990/자연종료1·원gear 복원/새source퇴역·정확 delegate 정리를 확인했다. 서버의 정확한 covered-history GeometryUnconfirmed 거절을 RPC 호출/결과로 분류했고 rpcAcceptanceClaimed=false다. SpecSubmitted 수락은 계속 trace nesting 확인이 필요하다.100 probes는 meshless AOI이며100 animated NPC 성능 근거가 아니다.

Source/Scripts10파일·runtime4개 변경, Source1245/runtime39, 보호22asset 불변+새4개로26개다. 최종 지문은 strict validation 뒤와 같고 FinalWorkspace147 SHA3a9f0493…ca21dff2, Saved/ArchitectureBatch147CanonicalRemote/Verification147.json을 따른다. package48파일/3,354,130,037bytes inventory는 모든 native 실행 뒤 기록했으며 첫 실행 전후 불변을 주장하지 않는다. 원본·이전 실패/패키지는 보존했다. 기존145 퀘스트/제작과143 군중을 동일 입력으로 반복하지 않았다.

148은 기존143의 봉인 trace에서 정확한19frame만 새 부하 없이 분석했다. 측정 notify 소비자89호출/양수6frame은 union4.3742ms·exclusive1.1895ms, 최대frame1.4842ms, GT root scope-covered wall 대비0.218%로 추가 최적화/병렬화 패치를 정당화하지 않았다. BoneFinalized root-anchor/Begin/admission은 분리 계측되지 않아 전체canonical/A09·현재147 player·FPS/CCU/누수/GPU 완료로 세지 않는다. Source/예산/품질 변경·새 게임플레이 캡처0이며 Saved/ArchitectureBatch148ClosurePlan/Verification148.json·Closure148.md를 따른다.

현 환경 필수 잔여는 완료 묶음의 예상량을 반영해7–12시간(중심10시간)으로 갱신했다. 이는 공급자/소스 엔진·전체 콘텐츠 제작을 제외한 추정이며 확정 납기가 아니다. A10 자원 귀속/준비, 남은 복제·선택 실행·성능/로드·최종 마감을 이어간다. accepted SSR, A03/A07 source-engine 계약, 실제 GPU/VRAM/ribbon·HLOD/Nav/고속 이동, Shipping/운영 provider 등 미검증은 그대로 구분하며 전체 목표는 active다.

145차는 Source/Config/에셋을 바꾸지 않고 기존 공통5map의 최신 패키지를 통합했다.144 Entry 전용 Cook와 공통5map을 구분했고, 이미 포함된 NPC BP/비모션매칭 graph/canonical2 정의에 추가 prototype root를 만들지 않았다. 같은 strict AssetSelection144_2 기록을 소비한 Cook3183+platform skip7·오류/경고0, Stage native0·post admission 통과다. Game107과 inner main exe SHA88666835…052d77d5가 같고 package48파일/3,353,873,272bytes다. 파일 inventory는 모든 실행 종료 후 기록했으며 첫 실행 전후 비교로 확대하지 않는다.

새 cooked package의 Count1/NPC1 기존 장면은 실제 non-MM class·34키/stamp·typed grant·raw23/GE1/Health10·자연종료1·GameplayPose 보호/budget복귀·2actor 정리/native0를 확인했다. 동일 package의 퀘스트·제작 listen+2client 각각 native0×3·timeout0도 통과했다. 제작 소켓은 synthetic summary/실제 no-provider 거절·source 퇴역이며 운영 자산 저장/DB 근거가 아니다.129의 재접속/생활 전체와143의200 Player/NPC32/FX132를 같은 입력으로 반복하지 않았다.

Source1245/runtime39·보호22asset 모두144와 동일, FinalWorkspace145 SHA01edc9dc…740acad, Saved/ArchitectureBatch145CommonPackage/Verification145.json을 따른다. 새 C++ 빌드·Source 추가·품질/예산 retune는 필요하지 않았다. 새 전투 canonical remote socket·전용 운영 서버·MainWorld RHI/HLOD/스트리밍 GPU/Nav/고속 이동·Shipping·FPS/CCU/운영 provider는 별도 잔여다.145 시작12–20시간에서 공통패키지2–4시간 묶음을 제거한 **현 환경 필수 잔여10–16시간(중심13시간)**으로 갱신했다. 미정 서비스/소스 엔진·전체 콘텐츠 제작은 제외하며 확정 납기가 아니다. 전체 목표는 active이며 A10 준비/복제 수명/남은 성능 경계를 이어간다. 다음 Editor318/Game108이다.

144차는 기존 DataValidation commandlet·검증/Cook/Stage 및 frozen Deployment 도구에 선택 manifest와 실제 완료 admission을 연결했다. unique `/Game/Package.Asset`1..128·선언/자동 Content 입력1..512만 취급하고 native 전체 metadata startup은 유지한다. 기본 AssetType/partial/warning 표시는 그대로지만 strict Cook는 모든 selected native pass·skip/unable/warning/limit0·실제 종료·manifest/input/Source/runtime의 전후/현재 일치를 요구한다. Stage/Package는 원 Cook의 정상 완료와 같은7필드 admission도 요구한다. native 종료 기록을 먼저 남기고 완료 재검사에 실패하면 성공 admission을 게시하지 않는다.

Editor317 full direct UBT0(7.643초), 모의 검사는 최종selected49+consumer14=63개다(native 실행0). 실제 V1에서 missing/stale receipt는 Cook output/scratch 생성 전 거절했다. 초기 `.umap` target이 `.uasset`로 고정되는 파일 선택 결함은 같은 합성 package 재현으로 확인해, 실제 존재하는 `.uasset`/`.umap` 정확히 하나를 자동 포함하도록 수정했다. 실제 world loading을 검증한 것은 아니다. 최종 AssetSelection144_2 native0·선택2/입력6·valid2/경고·skip·unable0, Batch144ValidatedCook2는 Cook1708+platform skip7·오류/경고0·완료 후 동일성 재검사까지 통과했다. 기존 V1 근거도 보존했다.

Source/Scripts8파일(신규 helper/test2)·Source1245/runtime39·보호22asset 불변, final Source/runtime가 최종 native 전후와 같다. runtime C++는 바뀌지 않아 Game107을 재사용했고 Editor module1개만 변경했다. FinalWorkspace144 SHA01edc9dc…740acad, Saved/ArchitectureBatch144CookValidation/Verification144.json 및 [선택 검증·Cook 계약](../Maintenance/Change_Completion_Policy.md#선택-에셋-검증과-cook)을 따른다. 선언 입력 근거이며 전체 transitive closure, 실제 map/WP·Stage/Package·frozen Deployment·새 packaged 실행·FPS/CCU·provider/source-engine 완료가 아니다. 선택 자체가 Cook root를 추가하지 않으므로 다음은 최신 공통 패키지의 실제 root/Stage/로드 소비를 확인한다. 전체 목표는 active이며 다음 Editor318/Game108이다.

143차는 기존 AttackDefinition에 선택 gameplay 궤적을 연결했다. 편집기에서 RAW sequence를 최대64개 mesh 공간 키로 제작하고, 런타임의 실제 GAS montage 시간·두 물리 root 관측값으로 여러 구간을 만든다. 기본 live-pose chord와 별개인 명시 geometry 계약이며 화면의 blended/IK·미관측 물리 곡선을 복원하지 않는다. 첫 LOS 적격 contact를 actor별로 모아 기존 GAS 피해·취소를 소비하고 SSR은 소유한 packet의 해당 구간을 검사한다. history128/총 geometry192, packet63구간으로 상한을 유지한다. 고정된 게시 기반 좌표계만 지원하고 moving base·warp·resimulation·async 물리 backend는 미지원이다.

NPCActivationDefinition의 선택 AttackDefinitionOverride→기존 grant SourceObject 경로를 추가하고 약한 GAS 참조를 grant 수명의 강한 값으로 보완했다. null은 원래 CDO 동작이며 원본20asset·NPC non-MM/플레이어 MM 그래프·기본 예산은 유지했다. 새 canonical 공격/activation 참조2개만 생성했다. 공개 제작 도구는 선택 mesh/sequence의 정상 컴파일 완료를 사용하며, 콜백 전 target/path/outer/입력을 고정하고 저장 전후 다시 검사한다. rollback은 다른 편집의 dirty 상태를 지우지 않는다.

최종 Editor316/Game107 full direct UBT0이다. 최초21 native 중 잘못된 같은-dispatch End 가정1개 실패는 실제 queued lifecycle에 맞춰 수정했고, 관련 고유24개는 마지막 대체 결과 기준 실패0이다. 최종 focused4는2 Success/2 optional-VFX SuccessWithWarnings다.318.752ms 실제 틱·33구간·GE1와 다음 native dispatch close/재피해0, 실제 바닥 기반·GC/교체/취소를 확인했다. 공개 bake/save→새 프로세스 reload/등록 Validator2 valid·경고0, 최종 public 메모리 실행·dirty 재진입 거절도 통과했다.

Canonical143_1 strict 혼합은200 Player+non-MM NPC32+별도 passive32+cosmetic resource132에서 통과했다. NPC raw48/GE32/Health320·자연종료/보호/예산복귀32, FX active128/count-cull4·montage 동시17행·shared attempts 최대4·정상 정리를 관측했다. Cook1708+platform skip7·오류/경고0이다. Source/Scripts24파일(신규6)·Source1243/runtime39·기존20/새2asset 불변, FinalWorkspace143 SHA795f8feb…258c1a1이다. mixed/Cook는 Editor315 입력이며 이후 editor 공개 baker1파일만 보강했고 Game exe/Editor module 변경을 구분한다. 전체 FPS/CCU·GPU/VRAM·복잡 source·remote multi-piece/socket·Stage/Shipping·콜백 rename/foreign-edit/저장 실패 주입 완료로 세지 않는다. [143차 근거·한계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#143차-선택-gameplay-궤적과-npc-데이터-실행)와 Saved/ArchitectureBatch143CanonicalMelee/Verification143.json을 따른다. 전체 목표는 active이고 다음 Editor317/Game108, 기존 제작검증→Cook 진입 연결을 이어간다.

142차는 기존200 Player+실제 non-MM NPC32+별도 passive recipient32에 합성 cosmetic resource owner132를 명시 opt-in으로 연결했다. 생산 변경은 GT에서 정확한 현재 cue lease의 weak Niagara component를 조회하는 부작용 없는 C++ getter이며, NPC 애니메이션·에셋·기존 자원 정책은 유지했다. 기본 실행은 resource count0이다. 실제 활성화 전 readiness를 기다려 on-demand compile 소비를 막던 순서와, Actor 원점만 검사해 native mesh offset 때문에 실제 효과가 시야 밖이던 검증 배치 오류를 수정했다.

최종 Editor309/Game106 full direct UBT0, getter 수명 RHI1 Success·경고/실패0이다. MixedFX142_3은 실제132개·phase5 player/NPC montage 동시 관측19행·native active128/count-cull4·shared 생성 시도 최대4를 기록했다. exact stop 다음 native 관측에서 old component132개가 invalid로 퇴역했고 소유 actor132 정리·dirty 불변을 확인했다. 이는 이 실행의 부분 근거이며 **전체 혼합 gate는 실패 상태다**. NPC32 모두 자연 종료/GameplayPose 보호/budget 복귀했지만7명은 raw contact/GE0(전체 GE25/raw41)이었다. 해당 진단 chord clearance는 +1.088cm이며, 전체 미관측 곡선의 충돌이나 새 생산 결함을 이 값만으로 단정하지 않는다. gate/반경/배치/품질을 낮추거나 성공할 때까지 재실행하지 않았다.

Source/Scripts7파일·Source1237/runtime39·보호20asset 불변, FinalWorkspace142.json SHA348c051a…4e57b57이다. 혼합 입력과 최종 Source는 같으며 이후 Game106으로 Project_J.exe만 재빌드됐다. 원자료/실패/후보/부분 판정은 Saved/ArchitectureBatch142MixedFX/Verification142.json을 따른다. 새 Cook/Stage/Shipping·particle/ribbon GPU work·FX 증분 VRAM·mandatory warning·FPS/CCU 증명은 아니다. 다음은 기존 A09의 실제 공격 궤적/시간·root/world mapping 경계를 이어가며 A06/A12 전체 혼합 qualification과 전체 목표는 active다. 다음 Editor310/Game107이다.

141차는 queued Portal 이동의 실행 자격과 이미 발생한 native 결과 수신을 분리했다. 정확한 기존 요청/PC/Pawn/PS/ASC epoch를 유지한 채 native effect 적용 직전에 현재 Health/State_Dead를 확인한다. 부적격이면 이동 없이 기존 FAILED event를 전달하고, 정상 적용 후 생존 상태가 바뀌어도 실제 SUCCESS receipt와 적법한 도착 결과는 보존한다. 공유 identity/source/receipt/중앙 writer·client 분기·old portal 퇴역·queued soft policy는 그대로이며 새 상태/API/manager/timer는 없다.

최종 Editor305/Game105 full direct UBT0, World/WorldEvents11 Success·경고/실패0이다. 공개 Health0/Dead tag 각각의 실행 전·실행 후 네 경계에서 동일 객체/epoch·적법한 geometry·실 native event 처리·정확한 Entry/permit 반환을 확인했다. 최초 공통 life guard 후보는 실제 결과를 버리는 문제를 root 검토에서 발견해 Source 적용 전에 폐기했다. 생산cpp1/기존시험cpp1만 변경·Source1236/runtime39·보호20asset 불변, FinalWorkspace141.json SHA216fedd7…478bd66a이다. 이는 값/실제 native 물리 경계 회귀이며 전체 사망 능력/애니메이션·원격/WP·새 Cook/Stage/Shipping 증명은 아니다. 다음 Editor306/Game106, 전체 목표는 active이며 기존 A06/A12의 실제 혼합 표현/자원 경계를 이어간다.

140차는 기존 A08의 선택된 NPC activation→GAS→attack→montage와 NPC→전용 graph, 정확히6개 자산의 serialized direct dependency만 읽었다. native0·hard edge36/soft0·비절단, Source/runtime와 보호20asset 불변이다. 필요한 montage/GE/pose 연결을 확인했고 이 선택 경로에서 새 순수 VFX hard payload 결함은 발견하지 못해 코드·에셋을 바꾸지 않았다. raw Editor registry의 /Script editor package 참조를 runtime 상주 증거로 해석하거나, MM_ 같은 클립 이름으로 모션매칭 사용을 판정하지 않는다.138의 실제 graph 검증과 Cook 근거를 구분해 재사용한다. 전체 closure/서버 메모리 증명은 아니며 다음은 기존 A10의 목적지 충돌·navigation 준비 연결이다. Saved/ArchitectureBatch140NPCDependencies/Verification140.json을 따르고 현재 Source/runtime 기준점은 Final139 그대로다.

139차는 실제 비모션매칭 NPC32명+별도 passive native 대상32개를 기존 RenderedCrowd의 플레이어200 혼합 실행에 연결했다. 새 manager·예산 정책·MM·강제 pose/명중/LOD 없이 기존 GAS/판단/action·실제 montage/notify·피해와 animation budget을 소비한다. 늦은 advisory 결과의 단순 만료가 정상 공격을 취소하던 원인은 기존 pending 퇴역과 semantic 취소를 분리해 수정했고 hard revocation·기본 intent lifetime은 유지했다.

공유 HitValidation은 활성 공격 동안 기존 BoneFinalized callback에서 이전 실제 world socket/tip과 native montage time을 bounded 값으로 보존한다. Notify는 같은 mesh/asset/anim/instance·직전 frame/bone revision·attack/spatial/offset과 연속 queued 시간임을 검증하고 두 실제 pose 사이 직선 segment를 authored window에 맞춰 자른다. 플레이어·NPC가 기존 단일 sweep/GAS dispatcher를 공유하며 취소/교체/순간이동 뒤 낡은 점을 연결하거나 NotifyEnd에서 피해를 만들지 않는다. 이것은 누락된 곡선 전체를 복원하는 기능이 아니다.

최신 Editor304/Game104 full direct UBT0, 관련36개 고유 native 사례는 마지막 focused 대체를 포함해 실패0이다. optional NPC VFX 부재 경고는 유지했다.318.752ms 실제 world tick의 clipped history가 독립 관측 두 pose와 일치하고 실제 capsule clearance+40.420cm에서 피해0, 같은 Actor/target의 정상 재공격 피해1·preimpact 취소/EndPlay를 확인했다. 엄격한139_12 혼합 gate도 통과했다: NPC32 전부 실제 GE1·자연 종료·GameplayPose 보호·budget 복귀, raw55/GE32/Health320 감소,64actor/mesh 정상정리·dirty 불변이다. 기존 촬영 시점의 PNG5장도 단일 엔진 비동기 queue/future로 모두 완료했다. 이전 PNG 압축266ms의 GT 교란과 초기 GE1 검증 가정 실패는 원자료에 보존했다.

Source/Scripts14파일·Source1236/runtime39·보호20asset 불변, FinalWorkspace139.json SHA8bd720b4…4938588이다. [139차 변경·근거·남은 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#139차-실제-비모션매칭-npc-혼합-실행과-미완료-판정-경계)를 따른다. 새 Cook/Stage/Shipping·NPC VFX/원격 품질·FPS/CCU·전체 MMORPG 완료로 세지 않는다. 일반 unsampled arc/root-motion 시간 매핑과 A08 serialized load chain/A10 실제 준비·자원 및 A07/운영 환경 의존성은 남는다. 다음 Editor305/Game105, 전체 목표는 active다.

138차는 NPC 비모션매칭의 실제 Mover 연결을 마쳤다. BP_NPC_Test의 Player_Master 기본 연결과 기존 Unarmed의 ACharacter/CMC owner 불일치를 확인하고, 원본을 보존한 ABP_NPC_Mover_Unarmed를 공통 UProject_JCharacterAnimInstance에 연결했다. GT가 동일 owner/world Mover의 상태를 기존 proxy에 게시하고 graph는 현재 값만 읽는다. 원래0.010000 strict 속도 비교·Velocity_Z split·동작/슬롯/Control Rig를 유지하며 로컬 입력을 pose 필수 조건으로 삼지 않는다. 플레이어 전용 생산 경로·MM 정책은 변경하지 않았다. [138차 연결과 검증 범위](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#138차-npc-비모션매칭과-mover-실행-연결)를 따른다.

실제 동일 NPC의 Recast5point/17.74m 이동·BlendSpace/pose 변화·자연 Cleave 종료·raw contact3/피해1·재공격 취소·몽타주 drain/정책 복원·EndPlay 정리가 통과했다. 기존 snapshot/수명 RHI5개와 NPC/Nav/동료26개는 실패0이며 후자1개는 optional VFX 컴포넌트 부재 경고를 보존했다. 최종 Editor290/Game101 direct UBT0, NPC 두 에셋+정상 의존성 Windows Cook0/오류·경고0이다. Source8파일·Source1234/runtime39, 보호17asset 중16개 불변·NPC BP만 명시 변경했다. BP현재e04de4b8…c34b78c7/새graph a447b539…07be34a, NPC원본17304b47…9d2877 backup과 이전 실패는 Saved/ArchitectureBatch138NPCExecution에 보존했다. FinalWorkspace138.json SHA0112eb31…67257e3e, 다음 Editor291/Game102다. 새 Stage/Shipping/실제 원격 NPC·64 full-NPC 부하·시각 품질/FPS/CCU 증명은 없으며 전체 목표는 active다. 다음은 기존 A06/A12의 실제 NPC 표현·처리 예산과 혼합 경계다.

137차는 기존 Modular CalcBounds에 원본 native local physics bounds 재사용을 구현했다. Budgeted source가 프레임당 단일 값 엔트리를 소유하고, 서로 다른 child mesh도 현재 selected-body 변환·물리 정의 입력이 정확히 같을 때만 공유한다. 이미 유효한 native child cache는 먼저 반환하고, 의상·자체 PhysicsAsset·미지원 상태는 기존 Super를 유지한다. NPC 모션매칭·새 solver·전역 manager·품질 변경은 없다. [137차 구현과 채택 조건](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#137차-원본-물리-bounds-재사용과-채택-조건)을 따른다.

최종 Editor280/Game100 full direct UBT0, RHI53 Success·테스트 경고/실패0, 실제 Proof2는2250/2250쌍 box·반경 차0·hit2000/miss250·설정 복원 성공이다. 초기 컴파일 오류, Constructor 우선순위 교체 오류와 typed delegated counter의 startup ensure를 각각 원인 수정하고 실패 근거를 보존했다. 수정 뒤 두 새 프로세스는 해당 ensure 없이 정상 종료했다. Source/script10파일·Source1233/runtime39·보호17asset 불변, FinalWorkspace137.json SHAd69e422f…571d903, 다음 Editor281/Game101이다. 진단 등록 수정 전200명 한 쌍의 실제 공격9파트 외부 비용은7.343→7.861ms/frame이며 입력 Key 비용4.586ms/frame이 native 계산 절감을 상쇄했다. 기본값0을 유지하고 명시 검증 경로로만 남긴다. 일부 frame P95 감소를 성능 이득으로 채택하지 않고 이 비교를 마감했다. 새 Cook/Stage는 없고 기존 필수 잔여와 전체 목표는 active다.

136차는 기존 추적에서 클로스 시뮬레이션이 없는 아홉 파츠의 native bounds 비용을 분리하고, 실제 캐릭터의 현재 경로를 기록하는 관측과 같은 프레임의 원본/leader-bounds 비교를 기존 RenderedCrowd에 연결했다. 숨겨진 원본 메시의 정적 bounds를 사용하는 native leader flag는 실제 2250쌍 모두 원본 범위를 포함하지 못해 채택하지 않았다. 원래 flag와 에셋은 유지한다. [136차 바운드 비용과 안전성 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#136차-native-bounds-비용과-공유-안전성-경계)를 따른다.

최종 Editor276/Game98 full direct UBT0, 실제 Count1 관측은 native0/result1, 후속 paired proof는 native0로 완료했지만 2250/2250 geometry 위반으로 qualification false다. 첫 실행의 초기 Untitled 월드 정리가 아직 소유하지 않은 검증을 종료하던 원인을 실제 플레이어 월드 소유권으로 수정했다. C++/script4파일, Source1232/runtime39·보호17asset 불변, FinalWorkspace136.json SHA951f7585…8a15d4, 다음 Editor277/Game99다. 새 Cook/Stage나 200명 성능 재측정은 없었다. 다음137차는 원본 child의 native 물리 bounds 결과를 정확한 현재 입력이 같은 파츠끼리 재사용하는 최소 구현이며, 별도 solver·NPC 모션매칭·품질 변경은 도입하지 않는다. 전체 목표는 active다.

135차는 exact native Flying 예측의 GT 입력 캡처와 owning 값 계산을 기존 애니메이션 task에 연결했다. Ground와 같은 revision/source-generation·이력·PostUpdate 계약을 재사용하며 물리 simulation과 NPC 애니메이션은 바꾸지 않는다. 다만 실제 혼합 실행에서 전체 성능 이득을 입증하지 못해 기존 `ProjectJ.PlayerTrajectory.DeferGroundPrediction=1`은 Ground-only 기본값을 유지하고 `2`에서만 Flying을 명시적으로 검증한다. [135차 계산과 채택 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#135차-native-flying-값-계산과-성능-채택-경계)를 따른다.

최종 Editor273/Game97 full direct UBT0, 최종 RHI58 Success·테스트 경고/실패0이다. 측정 버전의 실제 worker6000회와 GT Flying loop 미관측을 확인했지만 공격 frame P95는134의86.561ms→135의102.115ms였다. 같은135 코드의 기존 동기 제어 대조는95.596ms로 변동이 남아 원인을 단정하지 않는다. 기본값 보호는 채택 제한이며 physics/cloth 원인 수정이나 성능 개선 완료가 아니다. C++8파일 변경·보호17asset 불변, 최종 FinalWorkspace135.json SHA7a3e1c8e…b59a1e4(Source1231/runtime39), 다음 Editor274/Game98이다. 측정 버전·최종 guard 버전과 원자료를 구분해 보존하고 새 Cook/Stage는 하지 않았다. 다음은 기존 추적의 실제 bounds/물리 비용 소유자를 좁게 확인하는136차이며 전체 목표는 active다.

134차는 기존 RenderedCrowd의 명시 opt-in에 플레이어 Chooser 입력 준비 검사를 연결했다. 실제 플레이어별 source consumer·mesh/leader/class·Ground/Air root와 정적 row/fallback의 DB 후보를 고정하고, unique DB의 NewRequest1회→자연 프레임 Continue/Success 뒤에만 측정한다. 보조 레이어 관측과 source 입력의 동일성을 분리하며 새 검색 소비자·입력 변경은 거절한다. [134차 혼합 입력과 실제 비용](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#134차-플레이어-검색-입력-준비와-혼합-실행의-실제-비용)을 따른다.

최종 Editor271/Game96 full direct UBT0, Mixed134_2 native0/result1/검증true다. 플레이어 Avatar200+별도 NPC 판단64/대상128, DB6개 New1/Continue1 Success·준비0.11341초·frame103 admission, Source/runtime·보호17asset 불변을 확인했다.75개 phase5 프레임 중 실제200 montage 공격32프레임을 분리했으며 GT의 EndPhysics·ClothEnd 대기와 native Flying 예측의5.20ms/frame을 확인했다. 현재 실행은 추적이 켜진 단순 장면의 WQHD 출력이며 전체 시각 품질·native 내부 해상도/FSR·FG·CCU 인증이 아니다. Source/Scripts4개 변경, FinalWorkspace134.json SHA113658f1…ec52708(Source1230/runtime39), 다음 Editor272/Game97이다. 초기 컴파일/링크 오류와 정상 보조 레이어를 과도하게 freeze한 첫 실패를 보존했다. 다음은 기존 owning packet/worker 계약에 기본 native Flying 예측을 연결하는135차이며 전체 목표는 active다.

133차는 기존 EffectsPoolLifetime에 실제 saved Niagara128 정책의 압력 검증을 연결했다. transient count2와 분리한 명시 opt-in이 실제 Project NS/NET·High·2500cm 정책을 변경 없이 소비하고, 실제 local viewport/native FX tick에서132개 고유 remote component의128 active/4 count-cull·동일 component 복귀·정확한 culled stop/attack 교체를 확인했다. [133차 실제 효과 압력과 풀 퇴역](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#133차-실제-saved128-효과-압력과-풀-퇴역)을 따른다.

최종 Editor266 full direct UBT0, Pressure133_3 D3D12 native0/1 Success·테스트 경고/실패0이며9point/1188행을 별도 대조했다. 종료 시 lease/active/scalability0, asset MaxPoolSize32에 따라32 FreeInPool+100 정상 파괴=132 퇴역이다. 앞선 두 실패는132개 모두 풀에 남아야 한다는 잘못된 검증 가정으로 보존했고, 뷰 캐시 가설은 추가 진단으로 배제해 불필요한 예외를 되돌렸다. Source1개(기존 영구 테스트cpp), 생산 정책/Config/에셋·보호17asset 불변, FinalWorkspace133.json SHAf4a9b532…151d25a(Source1230/runtime39), 다음 Editor267/Game96이다. 새 Game/Cook/Stage는 하지 않았다. 이 gate는 전체 GPU/VRAM·mandatory warning·혼합 부하/FPS·CCU 증명이 아니며, 다음은 기존 A06/A12 대표 혼합 실행과 실제 critical path를 연결하는 작업이다. 외부 의존성과 전체 목표는 active다.

132차는 준비 제한시간이 지난 client 목적지 수요가 공통 스케줄러의 다음 방문 전까지 WP 조회에 남는 비대칭을 수정했다. 기존 Preparing deadline을 양쪽에 적용하고 Queued native 결과·AwaitingLocalArrival의 늦은 도착 수명은 유지한다. 새 상태·큐·manager는 추가하지 않았다. [132차 스트리밍 수요 수명](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#132차-만료된-client-스트리밍-준비-수요-철회)을 따른다.

Editor263/Game95 full direct UBT0, 관련6 Success·테스트 경고/실패0/native0이다. Source2개(생산1/기존 테스트1)만 변경, 검증 전후 source/runtime·보호17asset 불변, FinalWorkspace132.json SHA5d28c376…169e11c(Source1230/runtime39), 다음 Editor264/Game96이다. client 역할/기한을 구성한 standalone 분기 회귀이며 새 소켓·물리 I/O/메모리 원인·GPU/Nav·수용량 증명은 아니다.106 native tail/122 실제 commit 근거는 재사용하고 원인 미확정 메모리 증가를 재현하거나 강제 정리하지 않았다. A07 엔진 의존성과 A10 물리/표현 준비 잔여는 유지한다. 다음은 기존 A06/A12 근거와 fixture를 재사용한 실제 saved128 Niagara 압력 경계이며 전체 목표는 active다.

131차는 기존 NPCActivation/GAS grant·batch scoring/action을 실제 NPC helper와 선택 WorldEncounter 생성 경로에 연결했다. 클래스와 전투 정의를 기존 준비 handle 하나로 함께 비동기 로드하고, 정의/팀/owner 변경·생성 후 수요를 재검증한다. controller 준비는130 중립 이동과 공유하며 두 명령은 명시적으로 전환한다. Activation 자체의 단조 serial을 Action별 token과 분리해, 서로 다른 Action이 같은 번호를 사용해도 이전 helper가 새 외부 활성화를 해제하지 못하게 했다. [131차 통합·수명 검증](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#131차-실제-npc-전투-활성화와-정의-그룹-준비)을 따른다.

Editor262/Game94 full direct UBT0, 관련24 Success·테스트 경고/실패0/native0이다. 실제 producer의 준비/GC pin·생성·grant·등록·취소/퇴역, raw Action token 충돌과 외부 활성화 보존, 기존 중립 이동/동료/어그로를 확인했다. Source10개(생산8/기존 테스트2), 보호17asset 불변, FinalWorkspace131.json SHA255754ea…bf12b802(Source1230/runtime39), 다음 Editor263/Game95다. Config/에셋·protocol11/Snapshot3는 유지하며 새 Cook/Stage·공격 콘텐츠/규모/FPS 인증은 하지 않았다. 다음은 기존 필수 A10 수명/준비·자원 경계이며 A07 strict93은 선택 엔진의 참조 invalidation/remap 계약이 필요한 미완료 gate로 구분한다. 이전40–80시간 추정은 철회했고, 재산정한 로컬 마감 목록의131 통합이 끝나 잠정 잔여17–28시간으로 갱신했다. 운영 provider/소스 엔진·게임 규칙 의존성 및 전체 목표는 active다.


130차는 실제 일반 NPC의 단일 목적지 명령을 기존 NPCAction→공유 비동기 path→표준 PathFollowing→NavMover→Mover에 연결했다. 새 target Actor/scoring/공격권한 없이 nav-feet 좌표와 반경을 소유하며, 실제 도착 또는 취소/실패 뒤 정확한 token·경로·등록을 먼저 퇴역시킨다. NPC helper는 필요한 controller/action만 준비하고, 직접 만든 controller는 같은 Actor의 명시적 전투 승격에 재사용한 뒤 최종 EndPlay에서만 정리한다. Encounter의 기본값은 유지하고 선택 initial-navigation admission을 연결했으며 이동 취소와 NPC/defeat 수명을 분리했다. [130차 구현·실제 Nav/Mover·수명 검증](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#130차-일반-npc의-목적지-실행과-동일-actor-전환)을 따른다.

최종 Editor261/Game93 full direct UBT0, 관련 NullRHI19 Success·테스트 경고/실패0/native0이다. 실제 Recast 우회 경로·Mover 변위/도착·이전 dispatched path 취소·foreign move/실제 BT 보존·ASC epoch·동일 NPC 전투 승격·Encounter 취소/종료를 확인했다. 첫 C4458과 테스트 AI-system 전제 누락의18성공/1실패도 보존했다. Source9개(생산6/기존 테스트3), 보호17asset 불변, FinalWorkspace130.json SHAd79968e2…bf12e2f2(Source1230/runtime39), 다음 Editor262/Game94이다. 기본/follow·기존 world demand·Mover 단일 writer와 protocol11/Snapshot3는 유지한다. 이는 실행 adapter이며 Mass/NetworkPrediction 저빈도·복잡 NPC 콘텐츠·실제 맵 Nav/원격 이동·FPS/CCU 완료가 아니다.129 Cook1/Stage3는129 입력의 패키지 근거로 보존하며130 변경의 새 Cook/Stage는 하지 않았다. A03–A12/미정 운영 provider 및 전체 목표는 active다.


129차는 최신5개 명시 맵의 Cook와 Development 패키지에 누적 실행 경로를 통합했다. 실제 패키지에서 발견한 trajectory producer의 매 프레임 CVar 이름 검색2곳은 GT nullable pointer cache로 줄이고 live GetInt·기존 writer/품질/worker 경계는 유지했다. 정상 시작 장비를 포함한 소유 값을 읽는 기존 crafting fixture의 선택 모드로, 새 실제 프로세스가 원 job/UTC/revision·가방/슬롯/진행을 복원한 뒤 공개 collect를 한 번만 커밋하는 것도 확인했다. [129차 패키지·재접속·실제 소켓 근거](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#129차-최신-공통-패키지와-실제-프로세스-재접속)를 따른다.

최종 Editor258/Game92 full direct UBT0, Cook 오류/경고0·Stage3 native0이다. 같은 최종 패키지의 GatherCraft phase15/native0·오류/경고0, 서로 다른 PID23336/18732의 seed201→restore/collect213 native0×2, 퀘스트와 crafting 별도 listen+2client 각 native0×3/timeout0을 확인했다. 복원 revision4→수령5→반복5, Health4/Mana0/job1→4/1/0이고 원2초 UTC·장비/가방 UUID를 유지했다. Source3개(생산cpp1/기존fixture h·cpp2), 보호16asset·패키지48파일 불변, FinalWorkspace129.json SHA0990e477…a04a3dac4(Source1230/runtime39), 다음 Editor259/Game93이다. 원 경고·잘못된 빈 장비 비교 가정·runner 계약 버전의 실행 전 실패를 보존했다. 이는 local provider의 정상 재접속과 합성 crafting 요약/실제 no-provider 거절이며 운영 DB/인증·온라인 영속 저장·crash 복구·FPS/CCU·Shipping 완료는 아니다. A03–A12의 잔여와 전체 active 목표는 유지하고 다음은 실제 NPC/BP 소유권을 확인한 일반 이동 실행 연결이다.


128차는 실제 프로필 Open과 migration이 서로 다른 저장 shape 검사를 하던 경로를 기존 Snapshot.Decode 하나로 통합했다. 알려지지 않은 root/progression/quest/objective 필드를 읽고 다음 checkpoint에서 조용히 버리는 것을 거절하며, 실패한 Open은 원 payload/revision을 보존하고 편집을 받지 않는다. 기존 Format1/2/3 writer·typed/business bounds·64KiB 제한은 유지한다. [128차 실제 저장 보존 검증](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#128차-저장-형식의-단일-검사와-미지원-필드-보존)을 따른다.

원 runtime reader를 유지한 Editor254 기준은 codec14/실제 Open5단언 실패(native255)였다. 최종 Editor255/Game89 full direct UBT0, 관련 NullRHI18 Success·경고/실패0/native0이며 실제 checkpoint/이동 알림/반복 저장의 기존 장기 회귀도 통과했다. Source4개만 변경, 보호7asset 불변, FinalWorkspace128.json SHAedbbe739…bb7a7810(Source1230/runtime39), 다음 Editor256/Game90이다. raw JSON 중복 key 탐지·새 형식 이관·온라인 DB/인증·공유 목표·offline 정책을 추가한 것은 아니다. 이전 Cook79/Stage82를 최신 배포 근거로 쓰지 않으며 다음 단계에서 새 공통 패키지와 정상 새 프로세스의 미완료 제작 복원/수령을 확인한다. A03–A12와 전체 active 목표의 미완료 범위는 유지한다.


127차는 기존 shared NPC target 수집을 actual1ms soft 예산 안에서 재개할 수 있게 했다. 한 개의 bounded 미완료 수집에 값/weak actor·원래 target 순서/revision·최초 pre-observer timestamp만 보관하며 완성 전에는 query/worker 예약을 만들지 않는다. 완성한 index가 예산을 소진해도 같은 자료를 보관해 재구축하지 않고, 소비 시 Tick-local로 이관한 뒤 기존 per-agent/provider 경로를 실행한다. 등록 변경·마지막 producer 퇴역·Stop·0.5초 만료에서 data-only 상태를 버리고 정상 경로로 회복한다. [127차 구현·원 재현·실제 worker 검증](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#127차-공유-npc-대상-수집의-예산별-재개)을 따른다.

원 실행 cpp를 유지한 Editor251 기준은 실제2ms callback 뒤 suffix2개/position3개/index1/Core1까지 진행해2개 test/13단언 실패·native255였다. 최종 Editor252/Game88 full direct UBT0, 관련 NullRHI29 Success·경고/실패0/native0이다. prefix1/suffix0→prefix 재조회 없는 완료·실제 worker, registry/GC/Stop/EndPlay/만료와102 원age 경계를 확인했다. 기존2048 producer fixture는 의도된 퇴역1개를 제외한2047개를 처리했다. Source4개만 변경, FinalWorkspace127.json SHA7313e6b2…bfc6a4af04(Source1230/runtime39), 다음 Editor253/Game89이다. 개별 callback/Build의 hard1ms·동시순간 좌표·지속 churn liveness·FPS/CCU·Mover/Mass와 A03–A12/운영 provider 잔여는 보장하지 않으며 전체 목표는 active다.


126차는 공통 combat cue notify의 매 Begin 전체 mesh 검색을 기존 native PostGC 정리로 옮겼다. 해당 mesh의 실행만 검사하고, Niagara acquire 전에 Token0+단조 claim을 예약한 뒤 정확한 source/claim/token만 게시한다. 취소·같은 ID 재시작·attack 교체 중 반환된 이전 token은 새 소유권을 건드리지 않고 끝낸다. 살아 있는 shared notify의 dead mesh는 GC 뒤 먼저 분리한 뒤 실제 presentation lease를 반환한다. 새 manager/tick·품질 축소 없이 기존 component/pool을 재사용한다. 일회성 Niagara의 미소유 resume 정책도 기존 Editor 제작 검사에서 거절한다. [126차 구현·재현·실제 콜백 검증](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#126차-공유-vfx-notify의-참가자별-수명과-제작-검증)을 따른다.

Editor249 tests-only 원 검사에서3 resume 조합6단언 실패/native255를 보존했다. 최종 Editor250/Game87 full direct UBT0, 실제 D3D12 집중4개 Success·경고/실패0/native0이다. 실제 pool Activate 콜백3회와 shared mesh32→16→0 full-GC, 기존 pool/recovery·저장 AP/NS/NET clean 및 보호7asset 불변을 확인했다. Source6개(생산3/기존 테스트3)만 바뀌며 Config/에셋·protocol11/Snapshot3는 유지한다. FinalWorkspace126.json SHA985e5335…ff73939(Source1230/runtime39), 다음 Editor251/Game88이다. 이는 실제 수명/중복 작업 개선이며 GPU/FPS/CCU·128 active pressure·warning 품질·이전 Cook79/Stage82·A03–A12/운영 provider 잔여와 전체 active 목표는 유지한다.


125차는 native 지상 예측의 소유 값 계산을 기존 애니메이션 update task에 연결했다. GT에서 실제 상태·기반 좌표·history를 캡처하고 prediction blackboard/중력 범위를 닫은 뒤, 같은 publication의 NativeThreadSafe 단계에서 계산·resample·상태/graph 소비를 끝낸다. GT PostUpdate는 일치하는 source generation/revision만 history·품질 mirror에 복원한다. source 교체/초기화/종료는 pending/active/completion을 폐기한다. 새 per-actor task/manager·한 프레임 지연·시각 품질 축소 없이 기존 커널을 재사용하며, GT Blueprint update·custom mode/predictor·미지원 query·warped montage는 기존 동기 경로다. [125차 구현과 실제 worker 검증](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#125차-같은-프레임의-애니메이션-worker-지상-예측)을 따른다.

Editor247/248·Game86 full direct UBT0, 관련 RHI58개 Success·경고/실패0/native0이다. 실제 서버/두 클라이언트 native0×3·32caster의 접촉96/GE·Health64·취소32의 접촉/피해0·cleanup1을 유지했다. 불변 trace는 새 forecast의 실제 worker1416회/GT87회를 검증했다. 최종 Source17개 변경(신규3), Config/에셋 불변, FinalWorkspace125.json SHA946dee1e…17b0237e5(Source1230/runtime39), 다음 Editor249/Game87이다. 이는 presentation forecast 이전이며 authoritative Mover/Mass/AI LOD·혼합 부하 critical path·전체 품질/FPS/CCU·A03–A12·이전 Cook79/Stage82·미정 운영 provider의 잔여는 유지한다. 전체 목표는 active다.


124차는 canonical native 지상 예측의 마지막5개 튜닝 writeback을 제거해 같은 물리 상태의 연속 조회끼리 간섭하지 않게 했다. 계산 값/좌표/샘플·BB 수명·실제 OnPreSimulate→GenerateGroundMove writer·generic/BP fallback은 유지한다. worker 이전은 아직 하지 않았고 새 manager/task도 없다. [124차 실제 조회 누출과 물리 경계 검증](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#124차-native-예측-조회와-실제-이동-튜닝의-격리)을 따른다.

원 구현은5값 변경/반복 미래 차이12단언 실패/native255를 재현했지만 정상 물리 admission의 결과는 처음부터 같았다. 수정 후 관련 RHI58개 Success·경고/실패0/native0, Editor245/Game85 full direct UBT0이다. Source3개(생산cpp/기존test/주석header)만 바뀌었다. FinalWorkspace124.json SHA5859c142…51d89d5c(Source1227/runtime39), 다음 Editor246/Game86다. worker same-frame 소비·GT 완료 mirror/수명·기존 A03–A12 및 Cook79/Stage82/운영 provider의 잔여는 유지하며 목표는 active다.


123차는 정상 native Grid AOI에서 실제 foreign rider/mount의 Destroyed EndPlay·weak/bridge 매핑 퇴역 후 같은 server handle의 새 client incarnation과 공개 참조/PS-owned GAS·owner-only 상태 복원을 확인했다. 기존 fixture/runner의 선택 모드만 추가하고 기본18행을 유지했다. 테스트 카메라의 native CDO 라우팅과 실제 production의 RequestMoverCameraUpdate→Super camera 단계를 재사용해 검증 호출자를 보완했으며 생산 mount/필터 정책은 바꾸지 않았다. [123차 실제 경계·실패·검증](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#123차-실제-거리-aoi의-원격-퇴역과-재진입)을 따른다.

최종 정상/lag-loss·역순/기본3 socket 실행 모두 각 native0×3·Source/runtime 불변이며, 추가 정상 AOI12행과 기존18행을 통과했다. 첫3개 실패와 reader 변수 충돌/재분석도 보존했다. Editor242/Game84 full direct UBT0,122 대비 fixture2/runner1만 변경했다. FinalWorkspace123.json SHA27abcbba…72b1aaed(Source1227/runtime39), 다음 Editor243/Game85다.93 strict live 재등록·실제 travel/ACK 전체·Cook79/Stage82·성능/외부 provider와 전체 목표의 잔여는 유지한다. 목표는 active다.


122차는 준비된 Portal 이동의 실제 native Mover 적용 직전에 고정 목적지의 지면·walkability·캡슐 충돌을 재확인한다. 기록된 목표를 바꾸지 않으며, 기하가 무효하면 이동 없이 native 실패 event→기존 exact receipt/중앙 Failed→source·논리 permit 반환으로 끝낸다. 기존 도착 후 실제 위치/거리 조건과 정상 native teleport는 유지한다. 새 manager/task/Nav gate·Config/에셋 변경은 없다. [122차 실제 재현·적용·검증](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#122차-준비된-이동의-실제-적용-직전-검증)을 따른다.

원 구현은 실제 다섯 기하/target 변경에서 먼저 이동하는25개 단언 실패/native255를 보존했다. 수정 뒤 월드9 native는 Success·경고/실패0/native0, 실제 MainWorld Portal 정상 이동/permit1→0/source 복원도 native0/보호9asset 불변이다. Editor237/Game83 full direct UBT0이며 Source3개만 변경했다. FinalWorkspace122.json SHA68aa65f4…6a3fc03e(Source1227/runtime39), 다음 Editor238/Game84다. 이전 Cook79/Stage82·GPU/Nav/물리 I/O/메모리·원격 규모·운영 provider와 전체 목표의 잔여 범위를 유지한다. 목표는 active다.


121차는 장비 메시 등록의 실제 애니메이션 초기화 콜백이 슬롯을 해제/교체/종료할 때 발생하던 stale 게시·미소유 메시 잔류를 고쳤다. 로컬 candidate를 강하게 보유하고 binding/visual revision·token·item/path·owner/world·pose source/asset/attachment를 등록 후 재조회한다. 성공 시 컴포넌트의 SkinnedAsset와 RuntimeItems가 소유권을 인수한 뒤 exact load token을 반환해, 장착 중인 장비가 loader resident admission을 계속 점유하지 않게 했다. 새 pool/manager나 에셋 변경은 없다. [121차 실제 재현·인계·검증](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#121차-장비-등록-재진입과-자산-소유권-인계)을 따른다.

기존 생산 코드의 RHI 재현은 실제 PP callback4조건에서7개 수명 단언 실패/native255를 기록했다. 수정 뒤 관련 RHI14개와 NullRHI2개 모두 Success·경고/실패0/native0이다. 정상 lease/group/token은1/1/1→0/0/0, 새 generation과 등록 메시·GC 뒤 자산 생존을 확인했다. Editor235/Game82 전체 direct UBT0이다. FinalWorkspace121.json SHA256 c2b886d5…6937e1(Source1227/runtime39), 이전120 대비 생산 cpp1·테스트2개만 변경했다. 다음 Editor236/Game83이며 Config/에셋·protocol11/Snapshot3·이전 Cook79/Stage82 구분은 유지한다. hard retargeter/graph-default 참조는 실제 소비·복원에 필요해 보존했으며 A08 전체 메모리/FPS나 GPU/서버 수용량 완료로 세지 않는다. 전체 목표는 active다.

120차는 실제 지상 예측을 요청당 한 번의 GT 준비→소유 값 계산→최종 mode 설정 반영으로 연결했다. 실제 이동과 예측이 같은 입력 투영·gait/회전·119 spring 수학을 쓰며, native BP 자손과 일반 primitive 기반 좌표 입력/상태를 지원한다. 첫 cached base 자세와 현재 자세, 매 단계 좌표 왕복·Euler 변환, 실제 blackboard receipt 가시성, 마지막5개 설정 writer를 보존했다. 사용자 BP override·별도 native subclass·socket/미지원 base·optional query 등은 기존 경로다. 새 pool/manager·품질 저하·한 프레임 지연은 없고, 이 계산의 production worker 이전은 아직 하지 않았다. [120차 구현·검증·실제 비용](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#120차-실제-지상-예측의-요청별-준비와-값-계산)을 따른다.

Editor232/Game81 전체 direct UBT0이다. 생산 계산의 전체 RHI58개 통과 뒤 테스트의 물리 재개 경고를 기존 authority handover로 고쳤고, 최종 집중2개는 경고/실패0/native0이며 나머지57개 근거를 재사용한다. 최종 실제32 전투는 host/client2 native0·peak32·접촉96·GE/Health64·취소32의 접촉/피해0·정리1/GAS 오류0이다. 실제 native ground loop1506회44.100ms/전체 예측49.142ms를 관측했다. 첫 실행은 기반 좌표가 제외돼1491회 모두 generic이었고 원 실패 분석을 보존했다. 두 실행의 시간 차이는 화면 FPS·통제된 동일 binary A/B 개선 보장이 아니다. 최종 Saved/ArchitectureBatch120GroundPrediction/FinalWorkspace120.json SHA256 83317d56…908cd0(Source1227/runtime39), 다음 Editor233/Game82다. Source/Plugin13개만 바뀌었고 Config/에셋·protocol11/Snapshot3는 유지한다. Cook79/Stage82는 이전 입력, 전체 목표는 active다.

119차는 실제 SmoothWalking mode의 spring 계산을 공통 값 함수 하나로 옮겼다. live mode/blackboard의 소유권·초기화·기존 private state와 직렬화는 유지하고, 계산에는 scalar/vector/quaternion과 동기 호출용 다섯 참조만 전달한다. 이전 구현에서 먼저 채취한12개 reference에 현재 mode·직접 계산·실제 ThreadPool 계산을 비교해 같은 결과와 동일한 spring 직렬화 바이트를 확인했다. production trajectory의 worker 이전 완료를 뜻하지 않는다. [119차 구현·검증·남은 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#119차-공통-지상-spring-계산과-값-소유권-경계)를 따른다.

Editor224/225와 Game80 전체 direct UBT0, 최종 RHI57 Success·경고/실패0/native0이다. Editor223의 테스트 cleanup 접근 오류는 public base virtual 호출로 고쳤고 원 실패를 보존했다. 같은32-caster 지원 서버 실행은 세 native0·peak32/접촉96/GE·Health64·취소32의 접촉·피해0·정리1/GAS 오류0을 유지했다. 새 trace에서 기존 thread-safe phase의 실제 worker1441/GT89를 확인했고 원 trajectory는 여전히 GT다.118의 frame 분류 보완도 이 실제 export에서 통과했다. Config/에셋·protocol11/Snapshot3 변경은 없다. 최종 Saved/ArchitectureBatch119GroundSolver/FinalWorkspace119.json SHA256 27d5642a…ba114(Source1226/runtime39), 다음 Editor226/Game81이다. Cook79/Stage82는 이전 입력이고 전체 목표는 active다. 100FPS는 충분한 품질의 네이티브 최적화 지향점이며 특정 인원수의 하드 보장/완료 조건으로 사용하지 않는다.

118차는117의 동일 소스·Editor 실행 입력에서 기존 전용 서버 프로필 `-ServerPerformanceThreads`만 켜 실제32-caster를 확인했다. 세 native exit0/원 검증 성공, peak32·접촉96·GE/Health64·취소32의 접촉/피해0·정리1/GAS 오류0을 유지했다. 실제 thread-safe update는 Foreground/Background worker4개에서1436회, GT에서91회였다. 별도 evaluation flag도 thread ID와 구분해 확인했으며 원 NativeUpdate의 trajectory 생성은 여전히 GT다. [118차 관측·입력 동등성·분석 보완](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#118차-지원-서버-프로필에서의-실제-worker-실행)을 따른다.

새 Source/Config/에셋·빌드·일반 회귀 반복은 없고 Final117 SHA89d4352f…492877(Source1224/runtime39)와 현재 입력이 정확히 같다. OFF117과 비교할 때 source1224/선택 에셋/실제 Editor exe·관련38 runtime/client 인수는 같고, 미사용 Game.exe만 중간 Game79 빌드로 달라 전체39 동등성이라고 하지 않는다. 첫 분석의 합성 frame60행 오분류는 원 실패·CSV를 보존하고 같은 원자료에서 정확한 frame key로 분리해 CPU identity3054행을 검증했다. 게임/Insights 재실행은 없었다. 엔진·빌드·분석 프로세스는 정상 종료됐다. 다음은 기존 지상 spring 수학을 실제 mode가 공통으로 소비하는 값 계산 경계로 분리하는 검토이며 새 worker packet/전체 A03 완료와 구분한다. Editor223/Game80은 아직 사용하지 않았고 전체 목표는 active다.

117차는 공통 지상 이동의 매 호출 태그 dictionary 조회를 기존 native `Mover_AnimRootMotion`으로 바꾸고, 프로젝트 walking 계열의 네 tuning field를 직접 쓴다. 일반 SmoothWalking의 기존 reflection fallback과 BP event dispatch·동적 gait/감속·spring 상태·속도 명령 우회는 유지한다. 새 setter/cache/상태나 품질·예산 변경은 없다. [117차 구현·검증·실제 예측 경로](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#117차-native-지상-설정-쓰기와-실제-예측-반복-경로)를 따른다.

Editor222/Game79 전체 direct UBT0, 집중 RHI6 Success·자동화 경고0/native0이다. 실제 native/generic spring·네 값·양수 delta 감속과 velocity 우회의 동등성을 확인했다. 같은32-caster 실행은 세 native0/peak32·고유 접촉96·GE/Health64·취소32의 접촉/피해0·정리1/GAS 오류0을 유지했다. trace에서 전체 예측1504회115.215ms 중 generic loop1504회110.146ms를 확인했다. generic은 exact Flying 최적화 밖의 경로이며 BP VM이라는 뜻은 아니다. 코드 작업량 감소와 별도의 FPS/정량 개선 보장은 구분한다.

기존 계측의 실제 thread-safe update도 이 dedicated 기본 실행에서는 GT/foreground1504회였다.35차에서 검증한 `-ServerPerformanceThreads`/`-useperfthreads` 지원 정책을 재사용해 다음에는 같은32 조건의 실제 worker 여부를 확인한다. 원 Mover 예측 전체를 worker에 그대로 옮기거나 별도 pool을 만들지 않는다. 최종 Saved/ArchitectureBatch117TrajectoryExecution/FinalWorkspace117.json SHA256 89d4352f…492877(Source1224/runtime39), Source/Plugins4개만 변경했고 엔진·빌드·분석 프로세스는 정상 종료됐다. 다음 Editor223/Game80이며 Protocol11/Snapshot3·Config/에셋과 이전 Cook79/Stage82 구분을 유지한다. 전체 목표는 active다.

116차는 공통 animation proxy의 완성된 스냅샷 전달에서 두 deep value copy를 소유권 이동으로 바꿨다. Player/일반 Character의 마지막 사용에서만 move하고, GT cache·lvalue 게시·BP/public trajectory의 독립 값은 유지한다. 소비 직후 Pending의 scalar UObject 참조도 비워 이전 Chooser가 남지 않게 했다. 기존 revision fence·ARO·재초기화와 판정용 pose/socket/root motion·모든 품질/예산은 유지한다. [116차 실제 변경·측정·경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#116차-애니메이션-스냅샷의-소유권-전달과-gt-비용-분리)를 따른다.

Editor221/Game78 전체 direct UBT0, 관련 RHI native51 Success·자동화 경고0/native0이다.31-sample 실제 버퍼 전달·반복 consume·lvalue 격리·Pending/Consumed Chooser GC를 확인했다. 같은 실제32-caster 실행은 세 native0/검증 성공, peak32·고유 접촉96·matching GE/Health64·취소32의 접촉/피해0·정리1/GAS 오류0을 유지했다. 새 두 CPU scope에서1502회 NativeUpdate133.342ms 중 trajectory 전체 library 호출124.300ms를 관측했다. 이전 ABP exclusive224.847→현재74.754ms의 차이는 비용이 child scope로 분리된 것이므로 성능 개선량으로 계산하지 않는다. 네이티브 복사 두 번을 줄인 사실과 heap 할당/FPS 개선량은 구분한다.

최종 Saved/ArchitectureBatch116ServerAnimation/FinalWorkspace116.json SHA256 3f2b491e…3876ff(Source1224/runtime39), 이전 대비 Source5개만 변경했다. 엔진·빌드·분석 프로세스는 정상 종료됐고 다음 Editor222/Game79이다. Protocol11/Snapshot3·Config/에셋과 Cook79/Stage82의 이전 입력 구분을 유지한다. 다음 검토는 기존 native trajectory solver의 실제 UObject/blackboard 의존성을 분리할 수 있는지이며, 원 Mover/BP predictor를 worker로 그대로 옮기거나 ground/air·pose를 생략하지 않는다. 전체 목표와 A03–A12·운영 provider의 잔여 작업은 active다.

115차에서 NPC 공격 준비 직전의 연속된 중복 검증 한 번을 제거하고, 실제 다중 NPC 공격의 공통 실행 경로를 확인했다. 준비·이동 취소·비용 지불·실제 타격 사이의 재검증은 유지한다. 실제 실행에서 발견한 GAS 종료 통지 중 grant 회수 오류는 프로젝트 ASC의 `NotifyAbilityEnded`를 UE의 기존 `FScopedAbilityListLock`으로 보호해 수정했다. 별도 timer/queue/manager나 예산 변경은 없다. [115차 구현·검증·남은 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#115차-다중-npc-공격과-gas-종료-통지의-수명)를 따른다.

Editor219/220과 Game77 전체 direct UBT0, 최종 집중 native8 Success·자동화 경고0/native0이다. 기존 단일 NPC의 실제 두 클라이언트 피해·privacy 회귀와 새 authority32 코호트는 각각 세 프로세스 정상 종료0/검증 성공이다. 실제 동시 montage+attack peak32, 자연 공격96개 고유 접촉·64회 matching GE/Health 감소, 취소32건의 접촉/피해0·정확한 정리를 확인했다. 첫 단일 회귀의 GAS 오류와 Editor218의 local 변수 shadowing 실패는 보존했다. 최종 두 실행의 GAS 오류는0이다. 새 코호트의 클라이언트는 초기 AOI를 확인하며32공격 피해 전송을 검증한 것은 아니다.

늦게 시작한 서버 CPU trace는1,347,693bytes이며 실제 NPC/근접/피해 계측을 확인했다. 고유 접촉96과 반복 dispatch736을 구분하고 기존 접촉 이벤트를 임의로 줄이지 않았다. 이 NullRHI·기존30Hz 제한 실행은 화면 FPS 근거가 아니다. 다음은 기존 A03/A08 근거와 실제 애니메이션·메시 GT 갱신의 큰 비용을 좁게 연결하는 작업이며, 판정용 pose/socket/root motion 보호를 유지한다. 최종 Saved/ArchitectureBatch115CombatFanout/FinalWorkspace115.json SHA256 f00320ee…d6c5ba(Source1224/runtime39), 다음 Editor221/Game78이다. 엔진·빌드·분석 프로세스는 정상 종료됐고 전체 목표는 active다. Protocol11/Snapshot3를 유지하며 Cook79/Stage82·운영 provider/인증·전체 MMORPG와 목표 규모는 미완료다.

114차에서 공유 melee notify의 Begin마다 반복되던 전체 weak map 검색을 기존 native GC 완료 알림으로 옮겼다. 로컬 장비 style/skin pair의 중복 표현 퇴역·prefetch도 제거했다. 같은 mesh의 window와 접촉 이벤트, 무기 교체 전 정리, 원격 RepNotify·GC·취소 경로는 유지한다. 새 manager나 timer를 추가하지 않았고 Source7개만 변경했다. [114차 구현·검증·관측 한계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#114차-공유-전투-노티파이와-장비-표현의-반복-작업-제거)를 따른다.

Editor216/217과 Game76의 전체 direct UBT 빌드, 집중 RHI native8개가 통과했다. 첫 GC 시험의 world context 경고는 시험 환경에서 고쳤고 최종 경고0이다. WQHD200의 실제 이동·공격 몽타주 실행도 통과했지만 새 근접 스윕·피해 scope는 미관측이었다. 실제 cosmetic 비용과 editor Niagara compile 준비를 구분했으며 근접 처리량·cooked 성능·FPS 개선 인증으로 세지 않는다. 다음은 적격 authored 근접 producer와 다수 caster/피해 경로를 기존 fixture에서 확인하는 작업이다.

최종 입력은 Saved/ArchitectureBatch114CombatExecution/FinalWorkspace114.json, SHA256 b954b0d4…1cee40(Source1223/runtime39)다. 다음 빌드는 Editor218/Game77이며 엔진·빌드·분석 프로세스는 정상 종료됐다. 전체 목표는 active다. Cook79/Stage82는 이전 입력이고 protocol11/Snapshot3는 유지한다. 100FPS는 충분한 품질의 네이티브 최적화 지향점으로 관리한다.

113차에서 112차의 영속 제작을 실제 native UI와 클라이언트 요청 처리에 연결했다. 최대 8개 행은 변경 이벤트로 갱신하고, 보이는 창의 시간 표시만 초당 1회 이하로 갱신한다. 요청은 컴포넌트당 하나만 관측하며, 실제 10초 뒤 미확인 상태와 늦은 응답을 구분한다. 소유 캐릭터·generation을 함께 검증하여 교체된 PlayerState와 이전 행의 요청이 새 상태를 변경하지 않게 했다. standalone profile 제한, escrow·receipt·단일 CAS와 원본 에셋은 유지한다. 실시간 protocol은 11, Snapshot은 3이다. [113차 실제 변경·검증·경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#113차-장시간-제작의-클라이언트-소비와-요청-수명)를 따른다.

Editor214의 타입 추론 오류 한 곳을 수정한 뒤 Editor215와 Game75의 전체 direct UBT 빌드가 통과했다. 집중 native 3개, 두 실제 클라이언트의 baseline 및 50ms 지연·2% 손실, 실제 제작 UI의 시작·환급·수령 검증이 모두 통과했다. 소켓 시험은 synthetic 요약과 provider 부재의 거절 응답이며, 자산 확정은 별도 standalone 시험이다. 운영 연결 완료로 해석하지 않는다. 마지막 타입별 Iris 호환성 선언은 기존 serializer와 값을 유지하며 최종 loss 시험에서 확인했다.

최종 입력은 Saved/ArchitectureBatch113CraftingClient/FinalWorkspace113.json, SHA256 7aac981b…f24382(Source 1223/runtime 39)다. 다음 빌드는 Editor216/Game76이고 엔진·빌드 프로세스는 모두 종료됐다. Cook79/Stage82는 이전 입력이다. 전체 목표는 active로 유지하며 다음은 기존 A09 전투 집계 비용으로 이어간다. 100FPS는 충분한 품질의 네이티브 최적화 지향점이며 200개체와 결합한 고정 완료 조건이 아니다.

112차는 기존 제작/profile에 실제 장시간 job의 escrow·취소 환급·UTC 재접속·수령을 연결했다. PS-owned/no-Tick·최대8job/64escrow행/combined4096·기존65536byte, frozen 출력+수령 진척의 단일CAS·receipt-first를 사용하며 기본 duration0은 기존즉시/digest그대로다. owner-only 요약/RPC는 서버UTC권위와client monotonic advisory를 구분하고 동일값 재게시를 생략한다. 전writer 설치후 revision선확정/알림별exactfence를 보강했다. Snapshot기본Format3/명시Format2호환·실시간protocol10이며 [112차 실제 계약·검증·남은 범위](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#112차-장시간-제작의-영속-예약과-수령)를 따른다. 첫Editor212 exit6는매크로parameter spelling만수정했고 최종Editor213/Game74 full directUBT0, 집중8 native Success·자동화경고0/native0이다. 진짜제작대/환급/replay·PS파괴/reopen/원deadline·자연UTC/recipe제거·진척을확인했으나 새실제socket/jobUI/Shipping·운영경제는미완료다. 최종 Saved/ArchitectureBatch112TimedCrafting/FinalWorkspace112.json SHA c0db1f09…c006f8(Source1220/runtime39), 다음Editor214/Game75다. Cook79/Stage82는이전입력이며목표active.111의World/idleMover검토는새수명결함이없어중복계층과한줄별도빌드를추가하지않았다.

110차는 client SSR의 기존 data/actor·중복/순서·횟수 승인을 world LOS 앞으로 옮겼다. blocked 적격 요청도 기존 domain quota/sequence를 차지하며 기본 오류는 outer quota만 소비한다. 정상 LOS/history/피해·NPC authority 경로와 wire/예산 값은 유지한다. [110차 실행 순서·의도적 의미 변경·검증](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#110차-ssr-요청의-충돌-조회-전-승인)을 따른다. 첫 native는 새 World.Tick의 context 누락/native3로 실패해 원자료를 보존했고 test-only 등록/해제 보완 후 Editor211 full directUBT0·집중11 native Success/자동화 경고0/native0이다. 최종 Saved/ArchitectureBatch110CombatCost/BuiltWorkspace110_2.json SHA c2477215…3e81a(Source1215/runtime39), 실행 전후 동일하다. 구조적 조회 절감이며 FPS/전체전투·새socket 인증은 아니다. Game73/Cook79/Stage82는 이전 입력이고 다음 Editor212/Game74, 목표active다.

109차는 기존 메모리 소셜의 kind별 live+deleted ID 등록 상한을 추가했다. 기본65,536(0–1,048,576)이고 새 Create는 발급/게시 전에 HistoryCapacity, 새 ID Restore는false로 거절한다. 기존 ID의 가입·탈퇴·exact/equal/stale/higher revision 복원과 shrink/zero에서의 수명은 유지한다. 삭제 이력을 지우지 않는 **건수 containment**이며 운영 퇴역·영속성·장기 생성 가용성/bytes hard cap은 미완료다. [109차 변경·보존·검증·제약](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#109차-소셜-이력의-신규-id-입장-제한)을 따른다. Editor209/Game73 full direct UBT0, 관련5 native Success·자동화 경고0/native0, 실행 전후 source/runtime 불변이다. 최종 Saved/ArchitectureBatch109SocialLifetime/FinalWorkspace109.json SHA f7d238d4…f491f5(Source1215/runtime39), 다음 Editor210/Game74다. Cook79/Stage82는 이전 입력이며 목표active. 다음110은 기존 A09 실제 전투 판정의 반복 비용을 좁게 검토한다.

108차는 C++·품질 설정을 바꾸지 않고 기존 군중 관측 도구의 요청/실제 출력 해상도를 분리했다. 첫 요청은 실제888×500여서 WQHD 근거에서 제외했고, 엔진의 공식 ForceRes 경로로 다시 실행한200개체는 실제2560×1440 PNG·원 workload 성공/native0이었다. 이는 **출력 WQHD**이며 내부 렌더 해상도·실제 업스케일러/FSR/FG 부재나200원격 client 성능을 입증하지 않는다.100FPS는 사용자 설명대로 품질을 유지하며 최대한 최적화하자는 지향점이고 고정 합격선/반복 튜닝 조건이 아니다. [108차 관측·조건·한계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#108차-대표-군중-관측과-출력-해상도-검증)를 따른다. Editor208/runtime39와 보호48artifact는 그대로이고 최종 Saved/ArchitectureBatch108WQHD/FinalWorkspace108.json SHA319e4217…62c09(Source1215)이다. Game72/Cook79/Stage82는 이전 입력이며 다음 Editor209/Game73이다. 목표active.109차는 기존 소셜의 삭제 이력을 보존하면서 새 그룹 ID의 무제한 누적을 제한하는 최소 후보를 검토 중이며 아직 적용하지 않았다.

107차는 실제 WorldEncounter 준비 중 수요 철회와 원 NPCClass의 수명을 보강했다. 기존 최대8개 준비에서1초 wake/완전한 관측의 부재를 확인하고, 취소 후 nonready native handle/예약을 유지한다. 미확정은 원30초 안에서 보류하며 일반 component·2048ring·기존예산은 유지한다. 생성 전후 old token/소유권/클래스를 재검증하고 Active 종료 규칙은 유지했다. Editor207/208 full UBT0, 최종 NativeBatch107_2 WorldEvents4 Success·자동화경고0/native0이며 `ready_before0/reservation_after1`, observer 이탈·클래스 교체 거절·정상 재접근을 확인했다. 첫107_1 두 초기 tick 가정 실패/native255도 보존했다. [107차 실제 변경·검증·미완료](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#107차-npc-준비-수요와-클래스의-수명)를 따른다. Mover별 live pause/저빈도 API 부재로 **A03 본체는 미완료**이고 기존 Mass guard/단일writer를 유지한다. 최종 Saved/ArchitectureBatch107NPCSimulation/BuiltWorkspace107_2.json SHA b8b78c04…4e2bc5(Source1215/runtime39), 다음 Editor209/Game73이며 Game72/Cook79/Stage82는 이전 입력이다. 목표active. 다음108은 기존 renderer 도구로 current Spellblade/WQHD/200의 대표 baseline을 준비하며 기존720p/다른asset 근거와 구분한다.

106차는 기존 Portal의 준비→공개 owner 취소→원점 새 Pawn/ASC 복원→선택 native level tail 종료를 같은PID에서2회 확인했다. Editor206 full direct UBT0·NullRHI native0이며, 기본96/HLOD/remote 및 production 정책은 유지한 opt-in 관측이다. 후보21개 중 실제4개가 첫 회 Loading/13async IDs, 둘째는 loaded 상태였고 permit 반환과 실제 작업 종료를 분리했다. 프로세스 메모리는 관측 창에서 Physical 약69.91MiB/Virtual 약84.35MiB 높아져 **안정화·원인 규명은 미완료**다. 반복/강제GC로 성공을 만들지 않았다. [106차 변경·근거·남은 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#106차-목적지-철회와-선택-native-level-작업의-종료)를 따른다. 최종 Saved/ArchitectureBatch106WorldResidency/BuiltWorkspace106.json(Source1215/runtime39) SHA575b8cbb…ab2166, 다음 Editor207/Game73이다.105 기본16은 유지하며 Game72/Cook79/Stage82는 이전 입력이다. 목표active·기존 범위를 유지한다. 새 WQHD/에디터100FPS급·약200개체·달리기5배 이상 탈것은 기존 계획의 잠정 목표로 반영했고 이번 NullRHI로 달성을 주장하지 않는다.

105차 CPU 관측과 동일16 대조를 마감해 **104의32개 후보는 전역 기본값으로 미채택, 현재 Source는 기존16**이다.102수집나이/100할당·복사 감소/103관측은 유지한다.105는관측기 cpp의독립CPU scope와실제인원bookmark만추가했고최종Editor205/Game72 full0·Control16 RHI native0/원workload성공이다.32trace/16control의2645/2997 CSV행이각observer와정확히연결돼actualphase5 260/289frame을검증했다.동일계측frameP95는32 23.499ms/16 21.198ms,clothwait P95 10.525/9.302ms,결과age P95 45.895/84.450ms였다.응답age만으로기본값을바꾸지않으며MatchedTraceComparison.json이결정근거다.현재큰GT대기는명시ClothEnd→WaitUntilTasksComplete이고32trace평균8.716ms·실제clothworker와99.9%겹친다.NPCcollect평균.372ms/observer.195ms와구분하고32가모든회귀의원인이라고단정하지않는다. Solver adaptive iterations/instance max/복원은기존계약대로여서추측수정하지않았다.[105차 실제검증·결정·남은범위](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#105차-실제-cpu-대기와-결과-상한-채택-판정)를따른다.최종입력은Saved/ArchitectureBatch105FrameTail/BuiltControl16.json(Source1215/runtime39,HEADed3478)이고다음빌드Editor206/Game73이다.목표active이며전체작업량추정약60%(55–65)/잔여40%를유지한다.현재환경의필수잔여40–80시간은거친작업량추정이며미정서비스/운영연동완료시간이아니다.

104차 결과 count16→dispatch32 후보는 기능 검증을 통과했지만 **통합 성능 판정은 OPEN**이다. header 한 줄 외 Source는103과 동일하며1ms soft/Outstanding64/worker2/FIFO/cadence/capture0.5/Core0.25/threshold4096은 유지한다. Editor203/Game70 full0·기존수명/GC/age9 native Success/경고0/native0, 같은Count32 High1/High2 RHI는 native0/원workload성공이다.16초과처리837/1558·767/1636 steady행과 각phase captureAge P95 감소(기존약60–78→약30–50ms)를 확인했다. 하지만공격phase5 frameP95가19.993→25.319/23.462ms로반복증가해FPS최적화로완료처리하지않는다. 현재후보를WIP로유지하고105는기존도구로GT/worker/Cloth/Mover critical path를좁게관측할준비다. [104차 근거·비용·열린판정](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#104차-결과-적용-상한-후보와-열린-프레임-비용)을따른다. BuiltWorkspace104.json SHA f1bcf14fb43b798ed4ea838c0f6965741c64a9bb689188b9999d0aa4c8d70e62이고외부docs-only commit HEAD7800→ed3478 뒤전체Source1215/runtime39·보호48artifact/FX7비트동일을HeadTransition104.json/PostCommitWorkspace104.json(SHA8df23d18f9b5fbbd1134e2587a83ab615d6d5b17c41c770d0f165943b9cfbe13)로별도확인했다. 공용검증기/옛지문은유지한다. 목표active·다음빌드Editor204/Game71이며새Cook/Shipping/운영규모·미정서비스/전체MMO는미완료다.

103차 A06 혼합 실행 관측을 마감했다. 실제 QueueResults 누적 완료/compute elapsed/Core delivery3값과 기존 Rendered sampler의 opt-in 별도 NPC CSV만 추가하며 기존 frames.csv/default-off·Core/큐/권위는 유지한다. Editor202/Game69 full0, 같은 native NPC64/targets128·observer/nodraw의 authored Mover/animation/cloth Count1→32 두 RHI는 실제0·각 원래 workload 검증 성공이다.6556/2981행의 동일 frame 조인·누적 차분·Source/runtime/보호asset·실행 설정 동등성 검증을 통과했다. batch 계산 평균은 각phase 약27–34/28–31us지만 전달 평균은6.5–7.2/14.4–16.4ms이며 worker 계산 병목으로 단정하지 않는다. High steady1648행 전부 result_visits16·연속 applied증분16과 양의 ready 잔여 하한을 보여 기존16/frame 상한이 처리율을 묶는다. [103차 실제 지문·관측·다음 판단](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#103차-실제-렌더-군중과-npc의-혼합-관측)을 따른다. 최종 Saved/ArchitectureBatch103NPCExecution/BuiltWorkspace103.json SHA256은805c71c1aec609d76bc6e9a701412c14cdd1f55b47c1a404533bce4376586ff6이다. 다음104는1ms/64/worker2를 유지해 결과 count를 dispatch32에 맞추는 최소 후보를 비교한다. 전체 A06/실제NPC전투·Nav/네트워크/CCU 인증은 아니다.

102차 NPC 결과의 수집 시작부터 게시 직전까지 만료 검사를 연결했다. 처음 값 수집 전 CapturedAt를 ready까지 전달하고, 이미 만료된 준비는 정확한 context/registration만 퇴역해 submit을 생략한다. eligibility와 component threat ASC getter 뒤에도 기존0.5초를 재검사한다. Core0.25초·DeliveryMilliseconds·worker/수량/주기와 manual 경로는 유지한다. Editor201/Game68 full direct UBT 실제0, 새 실제 지연 회귀2개와 기존 수명/재등록/GC 등10개를 묶은12 native는 모두 Success·경고/실패0·프로세스 실제0이다. 준비0.55초·수집0.30+Ready0.25초·eligibility0.55초·최종 ASC getter0.55초와 이후 fresh 회복을 확인했고 clock/timeout을 바꾸지 않았다. Source1215/runtime39·보호7asset은 전후 불변이다. 최종 Saved/ArchitectureBatch102NPCCaptureAge/BuiltWorkspace102.json SHA256은 b238a3c65c148b452d7a10ccb6b2f459a201e84db0f37c6f2196f8b64979adfb이다. [102차 실제 계약·검증·남은 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#102차-npc-결과의-수집부터-게시까지-만료)를 따른다. FPS/CCU·전체 A06/전체 MMORPG 완료로 계산하지 않으며 목표는 active다. 다음 빌드는 Editor202/Game69이다.

100–101차 NPC 수집/전달과 유휴 경로의 불필요한 작업 제거를 마감했다.100차의 Tick-local query index 용량 재사용·완료 record move는 Editor199/Game66 full0과 기존 집중13 native Success/경고0/native0이다.101차는 실제 in-range/동료 도착 유지에서 반복되던 Cancel(0) 큐 검색을 기존 GT 검사 뒤 즉시 반환하며 유효 취소·물리 예약·Mover/ASC heartbeat를 유지했다. Editor200/Game67 full0과 기존 경로/행동 집중5 native Success/경고0/native0이다. Source1215/runtime39와 보호7asset은 각 실행 전후 불변이며101은100 대비 NPCPath cpp 한 줄만 다르다. 최종 입력은 Saved/ArchitectureBatch101NPCMovement/BuiltWorkspace101.json(SHA256 aff040bab9b4aef7c2b684200574e4ba10124bb04d99bf0e500860344b134545)이다. A08의 기존 soft/headless 경계는 유지하고 실제 pose를 소비하는 hard Retargeter를 근거 없이 제외하지 않았다. 구조적 작업 감소이며 FPS/CCU·혼합 부하 개선량이나 A03/A06/A08 전체 완료는 아니다. [100차](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#100차-npc-수집의-tick-local-저장-재사용)와 [101차](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#101차-도착-유지의-무효-경로-취소)를 따른다. 목표는 active이고 다음 빌드 번호는 Editor201/Game68이다.

2026-11-01 목표 active이며99차 지속형 전투 FX 정책의 저장·소비·수명 묶음을 마감했다. 실제 AP Trail은 프로젝트 소유 NS_CombatTrail/NET_CombatTrail에 연결되며 native distance significance·High(실측0.25초)·ImmediateResume·local 보호·초기 authored128을 사용한다. vendor 원본·기존2500cm/bounds/다른 cue와 AP 원본 backup은 보존했다.128은 지원 인원/FPS·GPU/메모리 hard cap이 아니다. Editor197/Game64 실제0 입력의 SavedConsumerRHI1과 ProjectHigh1은 fresh saved getter/실제 queue 소비와 기존 pool/cold/warm·project payload의 transient2 cull/resume/정확한 종료를 각각 native0·자동화 경고0으로 통과했다. 실제128 압력/픽셀/GPU 검증과 구분한다. 이후 Editor 도구의 batch 전용 receipt 경로만 Saved/Authoring/NiagaraScalability로 일반화해 Editor198/Game65 full0·GenericDry2 native0/무변경으로 마감했고 VFX/game/test 코드·바이너리는 그대로였다(변한 runtime은 CharacterEditor DLL 하나). 최종 Source1215/runtime39 FinalWorkspace99.json SHA256은c6e83baa3f12a2f7ed5e96f4780f618b8b6f6d15365b7ac62ae8fa4a8a9f868e, 보호7asset은 불변이다. [99차 변경·실제 입력별 검증·미검증](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#99차-프로젝트-소유-지속형-fx의-native-활성-정책)을 따른다. 최초 Editor194 실제6·Continuous1 native255 실패도 보존하며 관측 cache/clock·대기30초·테스트2를 조작하지 않았다. 새 Cook/Stage/Shipping·128 수용량·시각 품질·93 strict 원격 참조·전체 MMORPG/미정 서비스는 미완료다. 다음 빌드 번호는 Editor199/Game66이며 기존 A03/A06/A07/A08/A09/A10/A11/A12 잔여 근거를 재사용해 이어간다.

2026-11-01 현재 목표 active이며98차 원격 cosmetic 생성 예산을 마감했다. 기존 world FIFO와4회 상한을 warm loop/one-shot에도 연결하고 실제 GFrameCounter로 count/visit/queued soft-time를 공유한다. local/viewed·제작자 exact-timing 예외와 기존 취소/GC/attack generation을 유지한다. Editor193/Game61 full direct UBT 실제0, Null5·D3D12 RHI5의 집중10 native가 자동화 경고/실패0·네 process 실제0이다. 기존 saved Spellblade CPS/profile의 default true·실제 queue·dirty 불변, natural-frame300 장비·4096 포화/취소·mixed3 one-shot+1 loop·생략된 instant의 지연 재생 방지를 확인했다. Source/runtime와 실행별 보호6asset은 불변이다. FinalWorkspace98.json의 Source1213/runtime39 SHA256은 a7f41b98dd1953fd9321b2513f5a1b471fffcb560a5ec6877e974c64883ed9b0이며97 대비 의도한7개 Source만 다르다. [98차 실제 변경·검증·한계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#98차-원격-warm-이펙트의-프레임-생성-예산)를 따른다. 적용 전 current97 selected native read도 실제 D3D12/spawn0·native0·선택3asset 불변이었다. global FX budget은 off이며 활성 GPU/instance 정책·경고/시각 품질·새 socket/Cook/Stage/Shipping을 생성 상한으로 완료 처리하지 않는다. 다음은 기존98 ActiveFXFollowup.md와 UE consumer를 재사용해 프로젝트 소유의 실제 active FX 정책을 검토한다.97 근거·93 strict 원격 실패·이주 전용 에셋/문서·미완료 시각 검수와 전체 MMORPG 잔여 범위는 보존한다.

2026-11-01 목표는 active이며96–97차 검증을 마감했다.95차 production world Entry permit를96차 실제 standalone Portal/native Mover에서1→0으로 관측했고,97차 같은 소스의 strictdefault와 별도 cap1 원격(two RHI clients/dedicated NullRHI)에서 포화·허가 slot1 퇴역·대기 slot2 도착·최종0까지 검증했다. 두 원격 cohort 모두 native0×3·전체 성공이며 Source/runtime와 보호9개 asset은 불변이다. cap1은 trusted server entry이며 default의 입력 RPC 검증과 구분한다. cap1의 retired client Preparing은 미관측 false로 보존했다. reader의 최종 readiness/receipt/provider·필수 policy 연결 누락은 원자료와 초기 report를 보존한 뒤 같은 raw를 강화 재검증해 수정했다. engine 재실행 없이 손상 JSON 복사본7개 거부도 확인했다. Editor192/Game60 full direct UBT는 실제0이며 최종 Source1213/runtime39는 Saved/ArchitectureBatch97ArrivalBackpressure/FinalWorkspace97.json이다(SHA256 5ea312383d8ba19aad48fefc71ec1fbb065f8194f64e6c96f9d8826e9d34df2c). [96–97차 실제 근거와 한계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#97차-실제-두-owner의-포화와-permit-인계)를 따른다. 다음 A12는 기존25차 SelectedNiagaraScalability 실제 receipt와 현재 CPS/profile/NS·UE scalability consumer를 재사용해 warm/active FX 비용 정책을 검토한다. 아직 새 VFX Source/에셋은 변경하지 않았다.93차 strict 등록 재시작의 원격 이전 Mount 참조는 실패/미완료를 유지한다. 새 Cook/Stage/Shipping·물리 I/O/총 client 수요/FIFO·대규모 frame/CCU 보장은 없고 배포물은 Cook79/Stage82다. 서버/DB/인증 공급자와 소스 엔진 환경은 미정이다. 이주 전용 Content/SourceArt·문서/CSV·Backup과 미완료 PIE 파지/방향/공격·복귀 검수는 보존한다. A03/A06/A07/A08/A09/A10/A11/A12·서비스/운영·혼합 부하와 전체 MMORPG 목표는 미완료다. 아래 기록은 당시 체크포인트다.

2026-11-01 현재 목표는 필수 빌드 검증의 사용자 확인 대기(blocked)이며89/92차 전투·AI의 기존4 cpp를 적용했지만 **현재 Source는 아직 빌드·native 미검증**이다. 실제 melee sweep의 Kismet 임시 배열과 NPC GT capture의 등록부 전체 복사를 제거하며 판정·현재 row pin·revision fence·worker 값 소유권은 유지했다. 91차 만료된 authority Preparing 수요의 즉시 철회와 목적지 geometry 검증은 이주 채팅의 EditorBuild4 성공 및 관련2 native Success/경고0·실제exit0으로 확인했다. 90차 실제 protocol9 Editor listen→보존8 packaged peer의 Hello/Upgrade 거절13 checks·native0×2·runner0과 source1213/runtime39 전후불변을 확인했고, 새 current9 패키지는 아니다. Spellblade 이주 채팅의 EditorBuild6/NativeFresh4는89/92 적용 전 입력이며 현 Source의 검증으로 재사용하지 않는다. 그 채팅은89/92 네 cpp·기존 아키텍처 문서 및 조건부 엔진 실행 소유권을 오프라인 반환했지만, Esc로 중단된 검수 Editor PID18028에는 PIE를 시작하면 임시 profile/공격을 실행하는 observer가 남아 있다. 사용자 사용 여부/정상종료 확인 전 UI·프로세스를 조작하거나 새 빌드·엔진을 시작하지 않는다. 이주 Content/SourceArt·전용 문서/CSV·Backup과 실제 파지/방향/공격·복귀 외형 미검증은 보존한다. [89–92차 현재 근거와 미완료](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#8992차-실행-비용과-호환성-검증)를 따르며 전체 MMORPG·미정 서비스/혼합 부하는 미완료다. 아래 기록은 각 당시의 체크포인트다.

2026-11-01 목표 active로87–88차를 마감했다. 제작의 순수 값 계획을 기존 profile worker로 옮기고 receipt를 먼저 조회해 정확한 재요청의 재계획/출력 GUID 생성을 피한다. 정의·권위·quest/progression 검증은 GT에, 아이템과 퀘스트 진행은 같은 CAS에, 확정 투영의 현재 정의 검증은 GT에 유지했다. 이관 callback은 자기 transfer ID/attempt만 수락하며 attempt별 atomic fence로 중복 GT 전달과 Send(false) 경합을 제한한다. Editor178/Game51 full direct UBT와 관련28 native가 경고/실패0·native0이다. 현재 selected73개 지문은 Saved/ArchitectureBatch88CraftWorker/FinalSourceInputs.json이며 현재4개 변경과 검증 입력이 일치한다. 새 Config/에셋/wire 변경·새 Cook/패키지·Shipping 검증은 없고 배포물은 여전히 Cook79/Development Stage82다. 전체 MMORPG·미정 서비스/실제 분산 권위와 혼합 부하 목표는 미완료다. 사용자가 다른 채팅에서 요청한 Spellblade 이름·mesh/skeleton/장비 이주와 소스/엔진 비중첩을 조율했고, 이 마감 뒤 그 채팅에 공통 소스·엔진 실행 소유권을 넘긴다. 이주 완료 메시지와 현재 상태를 확인하기 전 이 채팅은 새 Source/Config/Scripts/Plugins/에셋 변경이나 엔진/빌드/Cook을 시작하지 않는다. 지속 목표는 paused가 아니라 active를 유지한다. 아래 일시정지는 과거 기록이다.

2026-10-31 21:42 KST 사용자 요청으로 지속 목표를 paused로 안전하게 일시정지했다. 도구에서도 paused를 확인했다. 진행 중인 Unreal/UBT/dotnet/LiveCoding/MSBuild/ShaderCompileWorker/Uba/검증 프로세스가 없고 서브에이전트도 모두 완료 상태다. 사용량 기준 중단과 PC 종료는 취소 상태를 유지하며 컴퓨터를 종료하지 않는다. 현재 Editor172/Game48·Cook79/Development Stage82이며83은 같은 배포물로만 실행했다. 새 Source/Cook/Stage 없이 packaged standalone D3D12/native0에서 정상 Portal/native Mover phase1→2→4와 도착 후 source 복원을 확인했다. 같은 cell GUID·proxy27part/502instance의6 CPU 표본에서 source unload와 같은 proxy visible을 한 표본에 관측했고 실제1280×720 PNG2개를 확보했다. root는 원점 마을/산림과 도착 교량/하천/원경을 확인했지만 선택 proxy 픽셀·연속 무공백·GPU residency/texture/PSO-ready를 증명하지 않는다. 원 renderedVisualVerified=false와 coarse/actual-Level 관측을 보존한다.83 오프라인11 checks, source/runtime·보호8asset 및82 selected66 지문이 불변이다.82의 Dedicated/listen strict 결과와79 RHI/placement 재사용 경계, 원79/81 실패를 유지하며 Shipping82는 compile-only다. 활성 source/physical I/O·메모리/GPU/Nav 합산 자원, travel/remote history·미정 source engine/서비스와 전체 AAA/MMORPG 목표는 미완료다. [83차 실제 근거와 한계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#83차-같은-stage82의-실제-rhi와-선택-hlod-handover-관측)를 따른다. 아래 중단 기록은 당시의 체크포인트다. 84차 NPC/Pet 경로 수명 검토는 읽기 전용으로 마감됐고 현재 호출 경로의 조기 예약 반환·영구 잔류 결함은 확인되지 않아 Source 패치를 추가하지 않았다. 이 재개 턴에는 새 구현·빌드·테스트·에셋 변경을 시작하지 않았다.82 최종 selected66 지문이 현재와 모두 일치한다. 다음 재개에서는 기존 84 노트와 남은 Nav/합산 자원 경계를 재사용하며, 사용자 재개 요청 전 새 작업·빌드·검증을 시작하지 않는다.

2026-10-31 최신 사용자 요청으로 **안전하게 일시정지한다.** 현재 Editor161/집중13개 Success·경고0·actual0까지72차 Source를 검증했고 원격 검증은 아직이다. source/runtime 중단 지문은 native 결과와 일치하며 실행 중인 Unreal/UBT/dotnet/LiveCoding/ShaderCompileWorker 조회 결과가 없고 subagent도 모두 대기/완료다. 다른 프로젝트와 열린 문서는 건드리지 않았다. [72차 중단·정확한 재개 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#72차-avatar-게시-수명과-사용자-요청-일시정지)를 따른다. 실제 mount/lifetime 정상·손실 및 새 client callback probe를 먼저 실행해야 하며 Game43은71/72차 전, 패키지는61차 Stage28이다.73차는 Saved-only 미적용 후보이고 포화 fixture callback 순서 반례가 미해결이다. 재개 요청 전 새 작업·빌드·검증을 시작하지 않는다. 사용량30% 조건과 PC 종료는 취소 상태이며 전체 목표 완료가 아니다.

현재70차 Editor158/Game43이다. 장비 효과 source는 제공자 경로 문자열 대신 엔진의 공개 객체 incarnation과 기존 ASC lease를 사용한다. 실제 효과·retained Avatar 공유·rename·서로 다른 제공자·stale generation·null·숫자 definition·정상 GC를 포함한 집중5개가 Success/경고0/actual0이고 source/runtime 불변이다. [70차 근거와 남은 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#70차-장비-효과-제공자의-객체-수명-식별)를 따른다. 패키지는61차 Stage28이며 전체 아키텍처 완료가 아니다. 목표 active로 A07 관심 영역과 합산 world preparation 자원 경계를 계속 검토한다. 최신 사용자 지시로30% 중단 조건은 취소됐고 PC를 종료하지 않는다.

현재69차 Editor157/Game42까지 headless 순수 표현 요청/생성/retry를 차단하고 gameplay/pose/notify를 보존했다. headless 성공6개는5개 재사용+ASC 소유권1개 집중 재검증이며 첫 fixture 단언/옛 ledger 검사 실패도 보존했다. 실제 RHI10개와50/100/200 notify, 실제 headless authority+RHI client2의 장비/owner bag·equip·quest/privacy가 통과했다. [69차 근거와 범위](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#69차-headless-표현-소비와-실제-rhi-검증-연결)를 따른다. 현재 패키지는61차 Stage28이고 A08 hard closure·임의 BP/collision·CCU/미정 서비스·old Avatar ACK 등은 미완료다.70차 grant source identity는 Saved 후보 검토 단계다. 최신 사용자 지시로30% 중단은 취소됐으며 목표 active로 계속하고 PC를 종료하지 않는다.

2026-10-31 최신 사용자 지시로 **남은 사용량30% 기준 중단 조건을 취소했다.** 전체 MMORPG 아키텍처 목표를 active로 계속 수행한다. 아래30% 조건은 과거 요청/검증 시점의 기록이며 자동 일시정지 근거로 사용하지 않는다. PC 종료도 계속 수행하지 않는다. 현재69차 headless/RHI 소비 경계 검증과 Game42 마감 중이며70차 grant source identity 후보는 Saved 검토 단계다.

현재68차 Editor154/Game41이다. Game/PIE WP 준비/도착 source의 반복 full-path FName 생성을 기존 subsystem의 등록 수명 ID로 바꿨고, 실제 소비·재등록·취소·소진 경계를 연결했다. native6개와 실제 MainWorld dedicated host1/client2의 overlap/퇴역/RestartPlayer/도착/source 복원 및 opaque ID4개가 strict pass·actual0×3, source/보호5에셋 불변이었다. per-world namespace/부모 Actor 이름/다른 world type 비용과 합산 I/O/GPU/Nav/HLOD는 해결 완료가 아니다. 패키지는61차 Stage28이다. [68차 근거와 남은 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#68차-월드-streaming-source-식별자의-등록-수명)를 따른다. 다음69차는 headless cosmetic consumer의 실제 요청/수명 비용 후보 검토이며 아직 적용하지 않았다. 목표 active, 남은 사용량30% 근처 묶음 안전 마감 후 일시정지/PC 종료 취소 조건을 유지한다.

67차 Editor153의 실제 Avatar 교체·old Pawn 유지/파괴·prototype 장비 GUID 보존이 정상 및50ms/2% 손실 주입에서 strict pass·actual0×3·timeout0이었다. 교체한 PS의 정확한 RetiredSource fallback은 old Destroy 후에도 유지하므로 최적화/원격 ACK 완료로 세지 않는다. 생산 filter/PS/character/GAS는65–66 기준을 유지했고 관련 native5개는 재사용한다. Game40은65–66 기준이며 다음 공동 Game 검증은68차와 묶는다. 패키지는61차 Stage28이다. [67차 범위와 근거](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#67차-실제-avatar-교체옛-pawn-종료와-장비-수명)를 따른다. 다음은 기존 world issuer의 Game/PIE streaming source identity 수명 개선이다. 목표는 active이며 사용량30% 근처 안전 중단/PC 종료 취소를 유지한다.

현재65–66차 Editor151/Game40까지 실제 opt-in PS 관심 영역과 일반 Pawn 생성 관측을 통합했다. native5개와 실제 dedicated host1/client2의 far→near→far 및 기본 OFF 파티 strict 검증이 통과했고 원 실패/컴파일 오류도 보존했다. far foreign PS/Pawn0, near PS/Pawn/ASC와 최신 public health 복원, private0, 생성 관측4/소비2·fallback0을 확인했다. 동일 바이너리의50ms/2% 손실 주입 far→near→far도 strict pass다. 실제 패키지는61차 Stage28이며 기본 활성화·탑승/교체와 그 loss·old remote 참조·대규모 수용량은 미완료다. [65–66차 근거와 남은 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#6566차-실제-ps-관심-영역과-일반-생성-경계)를 따른다. 현재 목표는 active이며 남은 사용량30%에 가까워지면 현재 묶음을 안전 마감한 뒤 일시정지한다. PC 종료는 수행하지 않는다.

2026-10-31 사용자가 작업 재개와 목표 active를 명시했다. 검증된64차와 중단 지점의 source/config/scripts/plugins 1202개 및 runtime 지문이 일치하며65차 A07을 이어간다. 현재 요청은 **남은 사용량30%에 가까워지면 진행 중인 묶음을 안전하게 마감한 뒤 목표를 일시정지하는 것**이다.40% 조건과 PC 종료는 취소 상태를 유지한다. 아래2026-10-30의 중단 지시는 과거 체크포인트이며 현재 재개를 막지 않는다.65차는 default-off 실제 Iris audience 후보와 기존 두-client cohort를 통합·검증하며, 성공을 전체 A07/운영 서버/AAA 완성으로 세지 않는다.

2026-10-30 최신 사용자 요청은 **다른 Unreal 작업을 위해 현재 작업을 안전하게 정리한 뒤 잠시 멈추는 것**이다. 검증된64차 Editor147/Game39를 재개 기준으로 보존했다.65차 A07은 설계/API 검토만 기록했고 prototype 코드·PS hook·Config·test를 아직 작성/적용하지 않았다. 전체 수집 범위의 소스/설정/스크립트/플러그인·런타임 바이너리가64차 검증 지문과 일치했고, 실행 중인 Unreal/UBT/검증 프로세스는 없었다. [65차 안전 중단·재개 지점](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#65차-설계-검토의-안전-일시정지)을 따른다. 문서 정리 뒤 goal 도구의 paused 반환을 확인하고 작업을 멈춘다. 전체 목표 완료가 아니며 컴퓨터 종료/사용량 기준 중단은 수행하지 않는다.

현재64차 Editor147/Game39까지 통합했다. 실제 profile 입장은 GI가 검증해 게시한 정의 registry를 재사용하며 표준 Config reload는 다음 Ensure에서 한 번 갱신한다. 소셜 ID는 기존FName/BP/복제 타입을 유지하며 GI/kind별 GUID namespace+단조 번호로 발급하고, trusted restore high-water와 번호 소진을 보호한다. source상 tombstone map 증가는 해결 완료가 아니며 보존했다. 집중11개 Success/경고0/exit0과 실제 dedicated Editor host1/client2 파티 strict pass·exit0×3·timeout0, 전후source/runtime 불변을 확인했다. 현재 패키지는61차 Stage28이다. 최종18소스 지문은 `Saved/ArchitectureBatch64DefinitionLoad/FinalSourceInputs.json`에 있고 목표는 active다. 다음 A07은 PS→Pawn relevance 부모·탑승/잔존Avatar·hysteresis를 보호할 실제 audience 설계/원격 검증이며 아직 필터를 켜지 않았다. [64차 근거·남은 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#64차-정의-게시-재사용과-소셜-식별자-수명)를 따른다.

현재63차까지 통합했다. 공유 VFX/무기 에셋 로더의 매 요청 실패 cache 전수 순회를 제거하고, 가득 찬 만료 cache에서 새 실패 backoff가 누락되던 callback 재진입 경로를 고쳤다. 기존 한도/품질/예약/취소/종료는 유지한다. Editor146/Game38 direct UBT와 D3D12 실제 소비8개 Success·경고0·exit0이다.62차 저장·NPC 집중21개 근거와 함께 재사용하며 패키지는61차 Game36/Cook16/Stage28이다. 최종12소스 지문은 `Saved/ArchitectureBatch63VisualAdmission/FinalSourceInputs.json`에 있고 목표는 active다. [63차 근거·한계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#63차-시각-에셋-입장-비용과-실패-알림-재진입)를 따른다.

2026-10-30 작업을 재개해62차 공유 타깃 값 배열의 추가 복사·할당 제거, 무효화된 NPC 수집 조기 중단, 진척 미수락의 기존 상태 표시와 일반 Windows 긴 DB/저널 경로 처리를 통합했다. 실제 canonical65,536바이트 DB의 primary 성공/tail 보류→가방 병합 후 회복·재접속,32 gate 포화/closed tail/예약 반환,4096 값 소유권·2048 decision을 포함한 집중21개가 Success·경고0·exit0이다. 초기 fixture 실패/단언과 보정 근거를 보존했다. 현재 Editor145/Game37 direct UBT 성공, 패키지는61차 Game36/Cook16/Stage28이다. 에셋·직렬화 변경 없이 새 Cook/패키지를 반복하지 않았다. 실제 UNC/특수 namespace·엔진 중간 directory 제한·provider/Server/혼합 부하·GPU/Nav/HLOD 등은 남으며 목표는 active다.40% 중단과 PC 종료는 계속 취소 상태다. [62차 구현·근거·남은 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#62차-재개--공유-값-소유권진척-포화와-실제-용량-복구)를 따른다.

2026-10-29 전체 MMORPG 아키텍처의61차 묶음을 마감했다. 사용자 요청에 따라 이 체크포인트 뒤 목표를 일시정지하며 전체 목표 완료로 표시하지 않는다. 40% 기준과 PC 종료 요청은 취소됐고 컴퓨터를 종료하지 않는다. 자동 Event/Travel 진척은 수락된 canonical counter 목표를 기존 native writer에 합치고 primary 뒤 한 번 동결한 tail에서 확정한다. 원 명령 결과와 최신 projection/revision을 분리하며, 정상 shutdown은 수락값을 GT callback 없이 drain한다. 기존 void RecordObjective 서명은 보존하고 새 bool Try가 명시 admission을 제공한다. Editor140/141/142/143·Game36 직접 UBT, 최종 집중7개 Success/경고0/exit0 및 이전 회귀의 정당한 재사용을 기록했다. 초기Native1의14성공/3실패·Native2의8/1·Native3의이관실패는 보존했고, 제작 retired 완료 경로·실제 이동 시험 관측·이관 임시 경로를 보정했다. 현재 배포는 Game36/Cook16 재사용/Stage28이며 실제 RHI 채집2→제작1→퀘스트 HUD claim도 exit0·경고0·오류0이다. source/runtime/보호7에셋이 전후 같다. 실제 canonical near-cap DB/blocked 감소복구·idle 포화·legacy void 미수락 관측·full extended/UNC 경로는 재개 항목이며 구현/검증 완료로 세지 않는다. 전체 약60%/잔여40%(55–65%) 추정과 미정 서비스/Server·손실/혼합 부하·Nav/GPU/HLOD/고속/합산 I/O 경계는 유지한다. [마감·재개 체크포인트](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#61차-자동-진척의-native-소유와-일시정지-체크포인트)를 따른다.

## 과거 요청 — 2026-10-30 다른 Unreal 작업을 위한 일시정지

사용자는 재개한 작업을 다시 잠시 멈추고 다른 Unreal 작업을 하겠다고 지시했다. 즉시 강제 중단 대신 현재 저장 중인 것을 정리할 수 있다는 요청에 따라65차 읽기/설계만 체크포인트로 마감한다. 새 prototype 구현·Source/Config 변경·빌드·UE/소켓 실행을 시작하지 않는다. 저장된 재개 메모와 검증된64차 상태를 보존하고 목표를 일시정지한다. 사용자가 다시 재개를 지시하기 전에는 실행하지 않으며 다른 작업의 Unreal 프로세스를 종료하지 않는다. 40% 중단과 PC 종료는 계속 취소 상태이며 전체 목표를 완료로 표시하지 않는다.

## 이전 중단 요청 — 진행 중인 묶음 완료 후 일시정지

2026-10-29 최신 사용자 지시: **지금 진행 중인61차 묶음의 구현·검증·정리를 끝낸 뒤 작업을 멈추고, 나중에 이어갈 수 있게 기록한다.** 즉시 중단 요청이 아니다. **이전 남은 사용량40% 기준 중단과 컴퓨터 종료 요청은 취소됐다. 컴퓨터를 종료하지 않는다.** 이 기록을 근거로 shutdown이나 종료 예약을 실행하지 않는다.

현재61차 후보와 직접 연결된 검증·필요한 통합만 마감한다. 새로운62차 개선·추가 콘텐츠·전체 재감사는 시작하지 않는다. 실행 중 빌드/검증은 정상 종료를 기다리며, Source/Config/에셋과 기존 실패 원문·현재 배포 기준을 보존한다. 변경·검증·미완료·정확한 재개 명령을 기존 계획과 프로젝트 맥락에 기록한 뒤 `update_goal(status="paused")` 반환을 확인하고 더 작업하지 않는다. 목표 완료로 표시하지 않는다.

이 요청은 현재 스레드 `01a175d6-fc11-7553-a9af-e6e466d01e4d`에 적용한다. 이후 사용자가 다시 작업 재개를 지시하면 체크포인트와 실제 소스/프로세스 상태를 확인하고 이어간다. 과거 검증 기록에 남은40% 조건은 당시 기록일 뿐 현재 실행 조건이 아니다.

2026-10-27 지속 작업31차는 정식 PS/Pawn creation pair 수명과 네 개인 컴포넌트 OwnerOnly·시각 바닥을 통합했다. Editor95/96 직접 UBT·기존 소유권4개와 실제2client 장비 재진입/Pawn 교체·동료 및 가방/장비/퀘스트 owner 명령·응답을 통과했다. DS200의 cloth simulation instance0과 RHI cloth200/로컬 품질 유지를 확인했고, 원격 이동 반전 실패는 실제 decode/소비·표현을 분리 중이다. level1/2 동일 binary 비교는 품질 통과/추가 이득 미확정으로config1을 유지한다. 원격 품질/다음 배포와 전체 목표·미정 운영 서비스/수용량은 미완료다. [현재 근거와 다음 작업](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)을 따른다.

2026-10-27 지속 작업28–30차는 실제 NPC 광역 공격/의도·GC 수명과 모델 생성/수신 관측의 로컬 통합 범위를 검증했다. Editor84·Game20·기존 Cook13 재사용 Stage15, 실제 dedicated 정상/손실과 packaged listen+remote2를 구분했다. 정상·패키지 strict 통과/손실 strict 실패를 보존하며, 심한 지연100표본은 서버 model encode 이후 공급 경계로 좁혔다. 전체 목표는 활성 상태이고 실제 원격 렌더링200·정확한 계산 재사용을 다음 묶음으로 진행한다. 운영 서비스·Shipping/Server target·대규모 수용량·손실 resilience는 미완료다. [현재 작업과 검증 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.


2026-10-27 공통 Game19/Cook13/Stage14의 패키지 전투3cycle·실제200명 이동/점프/공격과 개선 Flying 경로 사용을 확인했다.27차 로컬 범위는 검증 완료다. 첫 packaged network는 설치 Game target이 dedicated를 지원하지 않아 명시 실패했고, 정확히 구분한 listen+remote 경로를 연결 중이다. 전체 목표·운영 서비스·대규모 수용량·손실 인과와 실제 원격 렌더링은 계속 진행한다. [현재 근거와 잔여 범위](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.


2026-10-27 지속 작업27–28차는 기존 Flying 예측의 요청 내 불변값 준비를 같은 binary200명 비교에서9.6011→6.6162ms(동일6600호출)로 확인해 프로젝트 설정에 활성화했다.92개 샘플·fallback·원본 보존을 검증했으며 전체 FPS 보장은 아니다. 서버 NPC 근접에1–32 unique attempt·callback 이후 접촉/ASC identity를 연결했고, 실제 취소/강제GC에서 드러난 이벤트 task 수명을 기존 ASC 구독으로 수정해 집중10개를 통과했다. 실제3자산/socket소비·공통 배포와 손실 보간은 진행 중이다. [현재 구현·근거·미완료 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.

2026-10-27 지속 작업26차는 실제 Walking BP의 단순 solver override를 기존 C++ solver를 호출하는 native 부모로 이관했다. 같은 Editor binary의 이동 predictor interval 중앙값0.9849→0.6099ms와 native200 dispatch를 확인했고, Editor74/Game18·새 Cook12/Stage13·실제 패키지200명 이동/점프/공격 및 전투3cycle이 정상 종료했다. 공격 중 큰 비용은 별도 native Flying 경로로 확인되어 후속 개선을 계속한다. [현재 근거와 미완료 범위](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따르며 전체 목표·미정 서비스·수용량은 완료로 세지 않는다.

2026-10-27 지속 작업24–25차의 공통 배포 기준점은 Game17/Cook11 재사용/Stage12다. 복합 채집·제작·퀘스트·HUD·보상과 기존 전투3cycle이 실제 패키지 exit0으로 끝났으며, 최초 패키지 screenshot callback 충돌은 관련 두 fixture의 수명 원인 수정으로 해결했다. Niagara local/pool은 에셋 품질 값을 바꾸지 않고 기존 owner·generation·동적 camera linkage를 보강했고 집중5개/실제RHI 회귀를 통과했다. 전체 목표는 활성 상태다. 추가20시간 목표는 범위/품질 축소나 임의 완료를 허용하지 않으며, 다음은 측정된200명 공격 trajectory CPU와 기존 잔여 구조다. [현재 작업과 근거](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.

2026-10-27 지속 작업24차는 기존 C++ 채집·제작·profile 커밋에 AND2–8 복합 퀘스트와 실제 journal/보상·owner-only 복제를 연결했다. 직접 Editor65–67/Game15 빌드, 생산 입력이 같은191개 회귀, 실제 D3D12 채집2/제작1/XP7·화면, protocol7 서버/두 client의5단계와 구6 Hello 거절이 통과했다. 초기 컴파일/시험 코드 오류는 보존하고 필요한 나머지만 재실행했다. 공통 Cook/패키지는 다음 호환 변경과 묶는다.25차는 기존 Niagara local-player/pool 수명을 보강하며, 확인한 EffectType의 active 정렬 예산과 생성 입장 상한은 구분한다. 전체 목표는 활성 상태이고 전원 공격200명의 trajectory CPU 비용·손실 보간·미정 운영 서비스는 미완료다. [현재 작업과 근거](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.

2026-10-27 지속 작업23차는 실제 MainWorld의 동일 source cell/GUID와 기존 HLOD 프록시27개/502인스턴스를 추적했다. Editor61–63 직접 UBT·원점 조회·실제 Portal 이동의 논리 전환과 D3D12 원점/도착2PNG가 Source/보호에셋 불변·actual exit0이었다. MakingInvisible의 coarse false는 실제 Level visible과 구분했고, 관측 viewport 시점에서 Level과 프록시가 모두 꺼진 상태는 없었다. 정지 화면·제한된 제출 근거이며 전체 forest 최신성/연속픽셀/GPU 준비 보장은 아니다. 배포 기준점은22차 Game14/Stage10이며23차는 기본OFF 진단 확장이다. 다음은 기존 저장·UI에 원자적으로 연결하는 복합 퀘스트/채집·제작 기반이며 전체 목표는 계속 활성 상태다. [현재 작업과 근거](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.

2026-10-27 지속 작업22차는 공개 장비 definition/slot 전송을 기존 Pawn Runtime의 관심 범위로 옮기고 PS의 중복 공개 배열/writer를 제거했다. private 소유·저장·grant와 원격 Pawn style/profile writer는 유지했다. late Owner·cleanup 중 새 target 종료를 보강하고 native trajectory의 임시 배열 복사1개를 제거했다. Editor60/Game14 직접 UBT·공유191개·실제 장비6단계/파티/속성 server1/client2·protocol6 정상/구5 거절·Cook10/Stage10·패키지 도착/채집/동료/제작/전투가 정상 종료했다. 교체 시점의 미확정 missing-object RPC 거절 원문과 검증 한계는 보존한다. 전체 목표는 활성 상태이고 다음은 실제 source cell/HLOD 프록시 연결과 언로드 표시 전환이다. [현재 범위와 남은 작업](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)을 따른다.

2026-10-27 지속 작업21차는 월드 이벤트 일괄 등록/해제의 파생 slot·swap 제거와 실제 전용 서버의 headless touch UI 조회 원인 수정을 통합했다. Editor57/58·관련8개 경고0 회귀와 정상 BP MainWorld 서버/소유 client의 실제 상호작용→S01 준비 이동·양 역할 exit0을 확인했다. 첫 서버 Slate 단언/실패는 보존한다.200명 패키지 기준선과 별도 Editor58 선택 계측은 이동 예측 약1ms·전원 공격200호출 약12.5ms를 확인했으며 이전 패키지와 causal 비교하지 않는다. 공개 장비 전송을 기존 Pawn의 관심 범위로 옮기는 작업을 검토 중이고, 전체 AAA 완성이나 대규모 수용량을 보장하지 않는다. [계속할 작업·검증 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.

2026-10-27 지속 작업20차는 NPC 파괴/폴링의 완료 신호 보존, 실제 Portal→목적지 WP 준비→요청별 정상 Mover 결과→지면/캡슐 도착, owner-only8행 파티 요약→기존 HUD를 연결했다. 초기 UBT/시험 월드 초기화·종료 실패는 보존하고 직접 Editor53·관련5개 경고0/exit0, 기존190개 공유 통과 근거를 확인했다. 실제 MainWorld S00→S01 standalone/NullRHI 준비 이동은 정상 종료했고, Editor54·protocol5 실제 server1/client2는 원격 Pawn 부재·소유자 private42행·이탈/재가입·접속 종료·실제8행 HUD를 확인했다. PNG도 직접 검수했지만 최종 아트·world GPU/Nav/HLOD·대규모 수용량의 근거는 아니다. Game13·Cook9/Stage9·패키지 도착/채집/동료/제작/전투와 protocol5 정상/구4 거절이 정상 종료했다. 운영 서비스·전체 MMORPG 기능·손실 보간·집계 예산과 실제 원격 MainWorld 소유자 이동 등은 [현재 계획과 근거](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)의 잔여 범위다.

2026-10-27 지속 작업19차는 저장된 active/claimed 퀘스트 규칙 범위·정확한 legacy 전환, 기존 heartbeat를 보존한 NPC action 파생 index, PlayerState 수명의 소셜 revocation을 연결했다. 실제189개 회귀·Editor48/Game12 직접 UBT·선택6개 MI 인스턴싱 usage의 저장/새 재개방·MainWorld 포함 Cook8/Stage8·실제 패키지 채집/동료/제작이 정상 종료했다. 동일 Game12/Stage8의 sky capture 보완 OFF/ON은 상세 PSO 누락1→0, raw 신규73→72를 확인했고 기존 MI6개의 GT 전환 메시지는0건이었다. FPS·hitch·전체 GPU 준비 보장은 아니다.20차는 NPC 파괴 시 이벤트 완료 신호와 실제 목적지 준비를 소비하는 이동 경계를 진행한다. 전체 MMORPG·서비스·A07 실제 파티 요약·이동/HLOD·손실 보간·혼합 부하는 계속 미완료이며 [현재 계획·근거](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.

2026-10-27 지속 작업18차는 저장 확정 결과와 현재 Avatar 투영을 분리하고, no-Tick 채집의 단일 보상·언로드 예약·bounded 회수·기존 UI 소비를 연결했다. 새 owned 채집 맵과 실제 동료 소환/해제/재소환을 Editor 및 최신 패키지에서 확인했다. Editor47·공유181개와 실제 server1/client2의 소유자/원격 동료·속성 audience, Game11·MainWorld 포함 Cook7/Stage7·패키지 UI4조건/제작/전투3cycle가 정상 종료했다. 실제 MainWorld 초기 WP 소스·제한 내 셀·캡슐/지면 준비는 uncooked NullRHI35셀과 cooked D3D12 36셀로 확인했으며 이동 도착·Nav/GPU 준비·HLOD 시각 품질·대규모 성능 보장은 아니다. realtime protocol4를 사용하며 구3 접속 거절을 후속 검증한다. 새 콘텐츠 추가 시 저장 규칙 호환과 idle NPC 실행량 축소도 다음 구조 작업이다. 전체 MMORPG·운영 서비스·손실 보간·혼합 부하의 남은 범위는 [진행 계획과 근거](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.

이전15–17차는 인벤토리 no-op·선형 소셜 delta·시즌 이벤트 sleep/wake, 즉시 제작의 단일 재료/결과 커밋·receipt/UI, canonical 소유 아이템 기반 비전투 동료 추적을 기존 공용 준비·AI·path 예산과 Mover에 연결했다. 기존 MainWorld/NPC BP를 보존했고, 설치 UE5.8의 NU/Default cache 불일치는 TargetRules의 non-unity 유지로 해소해 한 cpp 증분 빌드를4actions/5.85초로 확인했다. 이는 게임 frame 개선 수치가 아니다.

2026-10-27 지속 작업14차는 비활성 월드 이벤트의 ID 소유권과 실행 등록 분리·Pawn 지면 오인 방지, 성장 변화가 없는 커밋의 불필요 게시 생략·실제 정의 객체 교체 grant 보존, 퀘스트 보상 callback 수명을 보강했다. Editor31 직접 UBT·기존177개 공유 회귀를 통과했다. 장식 물리 후보는 같은 바이너리200명 OFF/ON에서 의미 있는 frame 개선을 입증하지 못해 실제 에셋 opt-in0을 유지한다. 정적 자료는 비침범/해시 불변이나 Python 종료 AV2회는 strict 실패로 보존한다. 이전13차 Game9·Cook5/Stage5·패키지UI4/전투3회와 정상socket은 통과했고 손실 조건 보간은 미완료다. 전체 목표와 미정 서비스·실제 월드·혼합 부하의 잔여 범위는 [현재 작업](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)을 따른다.

2026-10-27 지속 작업13차는 NPC snapshot/worker 중간 배열·후속 전수 reduction 제거, 실제 소비자에 맞춘 공격력·방어력 owner-only 복제, 기존 공유 로더를 사용하는 무기 soft class 로딩을 묶어 개선했다. Editor30·native176·실제BP4/제작 검증7과 별도 cold class 경로를 통과했고, 선택 무기 profile은 metadata를 보존하여 저장했다. 실제 owner/remote/GAS NPC 속성90행은 각 client에서 통과했으나 함께 수집한 NPC Mover 보간 진단으로 통합 strict 실패를 보존한다. Game9·Cook/패키지와 다음 공통 구조 개선을 진행한다. 이전12차 Game8·Cook4/Stage4·UI4실행·cooked 전투3회 및 직접효과 경로는 정상 종료했다. [현재 근거·남은 범위](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.

2026-10-26 지속 작업12차는 원격 무기 외형 교체의 cue 퇴역 순서·파괴/생성 callback 재선택·GC 수명, 기존 상호작용 RPC의 PlayerState 공통 예산과 domain 간격, WorldPartition 추가 source의 고유 이름을 보강했다. 기존 표현 큐의 거절 retry도 재admission하도록 맞췄다. 중간 compile/abstract fixture/remote 제거 fixture 실패를 보존하고 수정한 Editor27·native175·실제BP4/제작 검증7을 통과했다. 선택 파일 저장/dirty0·해시 동일이며 실제 GameMode의 Project_JGameState도 확인했다. Game8·새 Cook/패키지와 전체 MMORPG 검증은 진행 중이다. [현재 근거·남은 범위](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.

2026-10-26 지속 작업9–11차는 실제 SSR/입력 socket·장기 시각169개 회귀와 protocol1/구 protocol0의 실제 Hello 거절을 확인했다. provenance의 live/JSON 표현 정렬도 실제 pwsh 회귀로 바로잡았다. Niagara cue의 cosmetic payload는 기존 공유 loader로 연결했고, Editor23/native171·실D3D12 수명 검사를 통과했다. 선택 Greatsword profile1개는 cue 의미를 보존하며 hard Niagara 참조를 soft로 저장했다. RHI 전체 로그의 MCP 이용 안내 경고와 원본 strict false는 보존한다. 같은 소스의 Game 빌드와 BP·Cook/패키지 검증을 계속하며, 전체 MMORPG 목표·미정 서비스·CPU trace 종료 문제는 여전히 미완료다. [현재 작업·검증 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.

2026-10-26 지속 작업8–9차는 실제 순간이동의 판정 공간 세대와 bounded 네트워크 캡처를 보강하고, 장기 서버·늦은 접속의 전투/입력 절대 시각을 double로 보존한다. Editor18·전투 새 회귀와 실제 캡처 socket을 확인했지만 새 캡처 fixture의 abstract 생성 실패를 보존해 수정했다. 후속19의 audit override 컴파일 실패도 보존했고 실제 소비자·시각 보정 평활 계약까지 맞춘20 빌드/169개 회귀를 진행한다. packaged CPU trace 종료 실패는 엔진 MemStack 소멸 검사까지 좁혔으나 페이지 소유자 미확정이다. [현재 작업·검증 경계](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따르며 전체 목표는 계속 활성 상태다.

2026-10-26 지속 작업의4–7차에서 UI의 현재 source/ASC 세대·중복 조회·GAS 회수 경계와 worker 값 파싱을 보강했다. 최신 Editor/Game 직접 UBT·native165개·새 Cook/Development 패키지 UI4실행·단일 실제 이동을 확인했다. 실제 패키지에서 드러난 Mover private archetype export와 native 공통 설정 identity를 객체/튜닝 교체 없이 수정했다. trace를 켠 packaged 이동의 shutdown777003은 미확정 후속이며 정상 비계측 결과와 구분한다. [누적 변경·실패/성공·남은 전체 범위](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다. 전체 목표와 완료 후 안전 정리 조건은 계속 유지한다.

2026-10-26 지속 MMORPG 작업의3차에서 정의 registry의 현재 입력 원자적 갱신·상한/계측, 늦은 월드 정의와 연속 준비 범위, WorldDefinition 제작 검증과 서버 clock 값 복제를 보강했다. 직접 Editor/Game UBT·native155개·정상/지연·손실 quest/clock socket·실제 MainWorld 시작 계약을 확인했다. 맵 시작의 HLOD 제작 설정/PoseSearch 경고와 실제 도착 readiness·원경/Cook 경계는 남아 있다. 전체 목표를 유지하며 UI 조회의 콜백 수명과 중복 평가 보강을 이어간다. [작업·근거·잔여 범위](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)를 따른다.

2026-10-26 MMORPG 후속 기반은 target membership revision cache, 퀘스트 연산별 정의 index·이동 표본 일괄 적용·불변 커밋 알림 생략, 공간 존재 판정과 시각 에셋의 resident 유지 관리를 보강했다. Editor/Game 직접 UBT, 관련 native150개와 정상·지연/손실 quest socket을 확인했다. 관측자 index 후보는 실측에서 느려 생산 경로에 채택하지 않았다. 실제 검증·남은 전체 범위는 [현재 작업](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)의2차 절을 따른다.

2026-10-26 전체 감사 후 MMORPG 아키텍처 구현을 시작했다. Mover GC/runtime 정리, 탈것 세션 admission, 커밋 bag/equipment delta, 값 기반 worker 직렬화와 중앙 월드 이벤트 실행·UTC 기간·준비/스폰 예산을 보강했다. 실제 적용·검증과 남은 콘텐츠/서버 연결은 [현재 작업](../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)을 따른다. 운영 엔진·서버/DB·인증 환경은 사용자 답변 기준 아직 미정이다. 기존 애니메이션·전투 제작 기준과 아래 시점별 검증은 유지한다.

2026-10-26 액션 복귀 후속 보강은 가려진 Idle Break·지상 전환 요청·잔여 root-motion 예측을 공통 source 소유권으로 처리한다. 정상 새 이동의 Stop·실제 Falling의 Land·정지 TIP와 GASP 그래프는 유지한다. Editor 빌드·RHI 회귀59개, 실제22조건 7,895표본 재분석·연속 공격2조건 718표본을 확인했다. [현재 계약](../Animation/Architecture/Player_Locomotion_Architecture.md#정지-모션과-발-접지) · [원인·관측 오류·검증 경계](../Animation/Authoring/Player_Animation_Library.md#액션-복귀의-idle-break와-잔여-예측-보강--2026-10-26) · [보관·정리 명세](../../Archives/Validation/ActionRecovery_2026-10-26/ArchiveManifest.json)를 따른다.

2026-10-26 [Cloth 후속 진단과 최적화](../Performance/Reports/ProjectJ_Cloth_Budget_200_2026-10-25.md)는 동일 바이너리 ON/OFF/OFF/ON에서 200명 이동 1,827.665→63.092ms, 전원 공격 2,123.513→79.754ms를 확인했다. 로컬 authored 품질·LOD0, 활성 Cloth 200개를 유지하고 원격 199개에만 인스턴스 예산을 적용했다. 피부 body만 LOD0–2이며 혼합 head/헤어·텍스처는 보존한다. GPU 증가·초기 일괄 생성 지연·60FPS 미달과 실제 원격/출하 빌드 검증 범위를 구분한다.

2026-10-25 전환 직후 직접 ABP200명 비용은 [기준 실측](../Performance/Reports/ProjectJ_DirectRig_200_2026-10-25.md)을 따른다. 리타깃 실행0회였지만 전체 frame은 비슷했고 Cloth/병렬 작업 대기가 남았다. 과거 NullRHI worker CPU와 실RHI frame을 구분하며 이후 Cloth 최적화를 순수 리타깃 제거 효과로 돌리지 않는다.

2026-10-25 리깅/후처리 후속 점검은 [제작 가이드](../Animation/Authoring/Character_Rigging_And_UE5_Postprocess_Playbook.md)의 공식 자료·진단 단계·Root/FK/IK/무기 기준 계약을 따른다. 근본 skin/bind 결함과 원본 clip/phase, 지형 잔차를 구분한다. 대검의 기본 동작을 유지하면서 독립 무기 기준 보존을 제작 선택으로 분리했고 접촉 반복은 검증한 32회로 줄였다. 새 자산에 legacy 318본이나 보정 상한을 일괄 복제하지 않는다. 종료된 montage의 늦은 Weapon Motion Begin은 실행 ID로 새 소유권 취득을 거부해 복귀 전환의 재시작 문제를 수정했다. 최종 회귀 68개와 실제 입력·표면 검수, 남은 도달 잔차는 런타임 기록을 따른다.

리깅 문서의 현재 제작 규칙은 후처리 전 원인 단계 승인, 선택적 보정, authored IK 목표 보존과 의도한 mesh bind/공유 Skeleton 차이의 구분을 적용한다. 모듈러·손 접촉 문서의 이전 Bip01 recipe와 현재 UE5 직접 몸체 연결을 구분하며, 과거 구현/계획은 신규 제작 명령으로 복사하지 않는다.

새 캐릭터·장비·의상·기타 리그의 Blender 제작과 실제 UE 기준 비교, 후처리의 책임·실패 사례·예외 검수는 [리깅·UE5 후처리 제작 가이드](../Animation/Authoring/Character_Rigging_And_UE5_Postprocess_Playbook.md)를 진입점으로 사용한다. 기존 에셋 일괄 교체를 뜻하지 않으며, 새 자산은 제작 단계에서 UE5 골격과 직접 재생·부착·물리 계약을 검증한다.

2026-10-25 `codex/greatsword-ue5-rig-test`의 당시에는 두 경로를 비교했다. 이후 기본 몸체 직접 재생을 채택하고 비호환 리그의 실시간 변환을 퇴역했다. 대검 318본 리그는 첫 경로로 연결했으며, 몸체 Post Process의 손·헤어·치마 최종 포즈를 Body·Head·의상 8개가 공유한다. 이동·전투·장비와 시각 예산은 기존 소유권을 유지한다. 신발의 선택적 지지 표면 데이터와 몸체 후처리 보완도 검수했으며, 새 에셋의 리깅 결함은 DCC에서 먼저 해결하는 제작 원칙을 유지한다. 망토 표면 Cloth, 두 경로의 배타적 연결과 검증 범위는 [플레이어 마스터](../Architecture/Runtime/Player_Character_Master.md)를 따른다. 당시 스펠블레이드 비교용 FBX와 Blender 작업본은 2026-12-20에 퇴역했다. 현재 [칼리스타 제작과 검증](../Animation/Authoring/Spellblade_Calista.md)에서 바인드와 후처리를 확인한다. 기존 Nanite 성능 결과를 새 리그의 성능 승인으로 재사용하지 않는다.

2026-10-24 전신 액션이 가린 Start·Stop·강제 Flying 뒤 Land를 늦게 재생하던 복귀를 보완했다. 기존 GASP State Controller/Chooser/BlendStack을 유지하고, montage·Mover의 표현 소유권과 실제 Falling을 구분해 기존 루프로 복귀한다. 정상 새 출발·정지·실제 낙하 착지와 최근 지상 이력의 TIP는 유지한다. 현재 계약은 [로코모션 아키텍처](../Animation/Architecture/Player_Locomotion_Architecture.md), 재현·실패 구분과 최종 검증은 [애니메이션 라이브러리 기록](../Animation/Authoring/Player_Animation_Library.md)을 따른다.

2026-10-23 애니메이션 소스 수명·취소 경계 재점검과 뒤대각선 Strafe 출발 보완을 마쳤다. 기존 전역 샘플 스타일 대신 유효한 Locomotion Profile의 방향 구간·각도 hysteresis가 앞/옆/뒤 계열을 소유한다. 뒤대각선은 키 순서와 관계없이 기존 후진 모션·회전 커브를 사용하며 몸을 강제 고정하거나 입력 대기 timer를 추가하지 않는다. Editor/Game direct UBT, 관련 회귀 134개·BP/ABP 38개, 실제 Strafe Start/재출발 36회·Pivot 36조건과 지상/공중/루프/몽타주를 확인했다. 확인한 수명 문제·정리·유지 이유·실패 및 남은 검수 범위는 [애니메이션 소스·Strafe 출발 점검](../Animation/Diagnostics/Animation_Source_Review_2026-10-23.md)을 따른다. 아래 100개 등은 각 이전 시점의 결과다.

2026-10-22 Mover 구조의 지속 속성·명령 승인·착지·이력/품질 정책 수정과 200명 현재 → 결과는 [재검증 보고서](../Performance/Reports/ProjectJ_Mover_200_2026-10-22.md)를 따른다. 이전 CMC 성능·빌드 이력을 현재 구현의 검증으로 재사용하지 않는다.

2026-10-23 고정 카메라 Strafe 반전은 native 상태 판단 전에 최종 snapshot을 소비하고, 궤적 계산의 강제 Backward 이력 쓰기를 제거해 보완했다. 키/클립 예외·입력 대기·새 전환 타이머와 생산 에셋 변경 없이 direct Editor UBT, native 100개, 8방향·대각선 키 시차 36조건과 지상/공중/루프/몽타주 검사를 통과했다. 범위·최초 실패·최종 결과는 [라이브러리 검증 기록](../Animation/Authoring/Player_Animation_Library.md)을 따른다.

이 문서는 현재 구조·권위·상태 소유권과 작업 진입점을 설명한다. 현재 이동·애니메이션의 책임 분리는 [플레이어 로코모션 아키텍처](../Animation/Architecture/Player_Locomotion_Architecture.md), 에셋별 제작 규칙과 시점별 검증은 해당 전문 문서를 따른다.

공통 생산 경로는 Mover + `UProject_JPlayerAnimInstance` + `ABP_Player_Master`다. 상태·전환·Chooser 호출·핀 계산은 C++가 소유하고, 포즈 연결과 노드별 실행 시점은 ABP가 소유한다. OTM/Strafe, 전방 세 방향 Strafe Sprint, 공중 방향 재선택·playhead 연속성과 수평 관성을 유지한다. 구형 CMC·독립 MM/단발 경로는 현재 제작 기준이 아니다.

2026-10-21 원본 BP/ABP 실행 흐름 재검토에서 회전 Chooser 입력을 native 타입과 실제 table binding으로 이주하고, AnimInstance owner 교체의 source 유효성과 비표현 월드의 무기 콜백 경계를 보강했다. 후속 점검에서는 client-capable target의 Voice 모듈을 Iris 연결 전에 로드하고, UE 5.8.3 에디터의 영문 기대값 검사 3개의 언어 상태를 실행 경계에서 격리·복원한다. native 67개와 엔진 검사 3개, 총 70개가 경고·실패·미실행 없이 통과했다. 원본과 동일한 부분·프로젝트 고유 차이·PIE 검증 범위는 [애니메이션 흐름 검토](../Animation/Architecture/Player_Animation_Flow_Review_2026-10-21.md)를 따른다. 아래 61/62개는 각 시점의 과거 결과다.

2026-10-22 속도 튜닝은 Run 500/Sprint 750cm/s와 지상 재생률 1.0을 사용한다. 최근 gait 기반 정지 후보 분리와 접지 이후 착지 검색 범위 보정을 적용했고, 착지 수정 회귀 84개와 후속 전환 검색 점검 85개가 각각 실패·경고·미실행 없이 통과했다. 착지 시퀀스의 공중 접근 구간을 접지 뒤 다시 검색하지 않으며, 발 IK·접촉·잠금 해제·경사 보정과 공중 재선택·관성은 유지한다. 실제 PIE 조건과 남은 시각 검수 범위는 [라이브러리 검증 기록](../Animation/Authoring/Player_Animation_Library.md)을 따른다.

2026-10-22 후진 급회전은 기존 Reface 4개를 재사용하는 Chooser 후보를 추가해 최근 Backward 방향에서의 전환 공백을 보완했다. 저속 출발·전방/OTM·점프·발 보정은 유지한다. 새 프로세스 native 회귀 86개가 실패·경고 없이 통과했고, 실제 후진/전방 회전 12조건·반복 회전 8회·공중/착지 8조건을 확인했다. 상세 제작 계약과 최초 실패·최종 검증의 구분은 [라이브러리 검증 기록](../Animation/Authoring/Player_Animation_Library.md)을 따른다.

같은 날짜 완료 후 정리에서는 실제 BP/ABP 39개의 호출·바인딩과 제작/테스트 경로를 확인해 초기 설치 API 6개, 미소비 transient 4필드와 중복 대입을 제거했다. 현재 수입·복원·중복 판별·수리 도구는 유지하고, 진단 노드 순회는 완료 평가 기준의 요청 시 캐시로 바꿨다. direct Editor UBT·native 87개·Python 19개, 실제 지상/급회전/공중/루프/몽타주·관측 수명 검사가 통과했다. 생산 에셋은 이번 정리에서 변경하지 않았다. 옛 `BP_Player_Third`는 처음에는 제작 용도 미확정으로 보존했다가, 사용자 폐기 확정 후 모든 종류의 참조와 제작/테스트 경로를 재확인해 퇴역했다. 현재 제작 시작점은 `BP_Player_Master` 자식이다. 상세 경고 구분·검증 범위는 [라이브러리 정리 기록](../Animation/Authoring/Player_Animation_Library.md)을 따른다.

퇴역 후 direct Editor UBT와 새 프로세스 native 87개·Python 19개를 다시 통과했다. 남은 BP/ABP 38개의 컴파일·파일 해시 동일과 새 PIE의 지상 2,372표본을 확인했으며 삭제된 궤적 클래스 경고는 재현되지 않았다. 공유 입력·Quinn·제작 kit는 유지했고, 미저장 패키지 0개 확인 후 에디터를 정상 종료했다.

공통 Skeleton은 Manny `SK_Mannequin`이다. UEFN 원본에서 변환한 575개 시퀀스·BlendSpace 11개를 라이브러리로 관리한다. 현재 Run/Sprint·점프/착지는 Neutral, Idle/Walk 기본 동작은 Relaxed로 선택하며 원본 뱅크는 Content 밖에 압축 보관하고 최소 변환 kit만 유지한다. [추가 수입·중복 검사](../Animation/Authoring/Player_Animation_Library.md)는 원본 ID·실제 모션·재생 계약·recipe로 기존 Manny 결과를 재사용한다. UE5 호환 몸체는 직접 재생하고, 보존한 Bip01 대검 몸체의 제작·회귀 경로는 Family RTG와 몸체별 손 보정을 사용한다. 현재 시험 브랜치의 새 대검은 위의 직접 재생 경로다. 추가 망토 뼈의 처리는 [스켈레톤·추가 뼈 기준](../Animation/Authoring/HumanoidSkeletonRetargetingStandards.md)을 따른다. Quinn Simple은 같은 Skeleton의 직접 재생을 확인했지만, 체형별 접지·무기 접촉의 실제 플레이 검수는 별개다.

2026-10-21 마지막 IK 수정 기준 direct UBT와 집중 native 회귀 61개, 실제 지상·Sprint 회전·공중/착지·전신 몽타주 검증이 통과했다. 이전 빌드·성능·네트워크 수치를 이 결과에 합산하지 않는다. 팔 기준 포즈, 손가락 마디, Bip01 limb 시작점 누락의 원인·수정·실패 자료는 [전환·검증 기록](../Animation/Architecture/Player_Locomotion_Migration_2026-10-19.md)에 남겼다. 전체 클립 외형·새 군중 성능·Cook/Shipping 완료를 뜻하지 않는다.

원본 보관·퇴역 이후 별도 native 회귀 62개가 경고·실패 없이 통과했다. 생산 모션/그래프/리그 해시와 원본 없는 로드를 확인했고, 실제 입력 재실행 여부는 [보관·검증 결과](../Maintenance/Animation_Source_Archive_2026-10-21.md)에서 구분한다.

MMORPG의 운영 인증·영속 저장·실제 존 이전 등 구현/보류 경계는 [현재 잔여 작업 상태](../Review/Architecture/Project_J_MMO_Remaining_2026-10-19.md)를 따른다. 이전 인계 요청을 새 작업 지시로 자동 재개하지 않는다. 작업 종료 시 정리·검증·사용자 변경 보존은 [변경 마감 기준](../Maintenance/Change_Completion_Policy.md)을 따른다.

## 1. 프로젝트 성격과 현재 범위

- Unreal Engine **5.9.0 정식판 (CL 61469031)** 기반의 3인칭 액션 MMORPG 지향 프로젝트다.
- 핵심은 C++ 기반 캐릭터 이동, GAS, 데이터 기반 직업/장비/전투, 네트워크 권한, 그리고 Mover·데이터 기반 로코모션 애니메이션이다.
- 현재 기본 맵은 `Lvl_ThirdPerson`, 기본 GameMode는 `BP_Project_JGameMode`다. 이 Blueprint는 `Project_JGameMode`를 상속하고, GameState/PlayerState는 C++ 클래스다. 실제 CDO의 Pawn은 `BP_GreatSword`, Controller는 `BP_ThirdPersonPlayerController`의 override다. Third Person 샘플 에셋이 남아 있지만 최종 게임 구조를 의미하지는 않는다.
- 대검은 첫 번째 실제 직업 수직 슬라이스다. 기존 테스트 `BP_Player`는 `BP_Player_Master`로 승격했고 `BP_GreatSword`는 그 자식이다. 공통 컴포넌트·입력·Manny source는 부모, 직업·장비·몸체 프로필은 자식이 공급한다. 테스트용 로컬 능력·속성 기본값과 의상 연결 BP 호출을 정리했다. 생산 대검·현재 테스트 NPC는 공통 `ABP_Player_Master`를 사용하며, NPC는 플레이어 BP를 상속하지 않는다. [마스터 제작 계약](../Architecture/Runtime/Player_Character_Master.md)을 따른다. 구형 `ABP_Player`는 퇴역했다.
- 아직 실제 백엔드/메가서버/거래소/길드/대규모 군중을 완성한 상태가 아니다. 관련 타입과 경계는 장래 확장을 위해 존재한다.
- NPC 타깃 후보는 중앙 스케줄러의 공간 질의를 사용하며, 장비 메시 스트리밍은 `VisualAssetSubsystem`의 요청·수명 관리를 사용한다. 전투/탑승 애니메이션 레이어에는 컴포넌트 로컬 `FStreamableHandle` 경로도 남아 있다. 이를 모든 전투 질의·표현 로딩의 단일 서비스로 일반화하지 않는다. 서버 간 이동은 handover envelope/상태 머신/transport 계약이며 실제 라이브 서버 연결 완료를 의미하지 않는다.

직업·전직·능력 부여 및 DA 작성의 최신 계약은 [2026-09-19 확장 기반](../Architecture/Extensions/Extension_Foundation_2026-09-19.md)을 참고한다. 같은 PlayerState 안의 아바타 교체를 지원한다. 후속 로컬 개발 저장은 `-ProjectJLocalProfile=<name>` Development 단독 실행에서 Progression/Quest와 실제 인벤토리·장비를 함께 다룬다. 기존 AssetManager 레지스트리가 안정적인 ItemId/version을 해석하고, 로컬 보상·소비·장착과 기존 직업·전직 변경은 worker의 lease+상태+receipt 커밋이 확정된 뒤 전체 상태를 설치하고 기존 권위 컴포넌트에 게시한다. 초기 로드도 첫 알림 전에 P/Q/소유물/슬롯을 함께 설치한다. 정상 레벨 상승은 XP 경로를 사용하고 동기 개발/hand-over override setter의 저장 우회는 거부한다.

프로젝트 전용 Windows rollback VFS와 전체 snapshot v2를 유지하며, DB container는 구형 writer의 오해석을 막는 version2다. 현재 세션의 경제 명령은 순번 창64개, checkpoint는 최신 결과1개를 보존하고 이전 세션/순번은 만료로 거부한다. 상태·receipt·순번/정리를 같은 transaction에 확정하므로 기존4096회 누적 한도로 정상 저장이 멈추지 않는다. 입장·큐·백업의 유한 한도와 실패 상태, 실측·재시작 검증은 [현재 잔여 작업 기록](../Review/Architecture/Project_J_MMO_Remaining_2026-10-19.md)을 따른다. `Project_JProfileMigration` commandlet은 원본 read-only 검사·dry-run·별도 결과/rollback 복사본을 지원한다. snapshot v1의 누락된 소유물을 추측하지 않고 명시적 입력으로만 이관한다. 실제 사용자 DB 전환과 운영 인증·네트워크/Shipping 저장·실제 handover는 별도 범위다.

## 2. 모듈 경계

```text
Project_JCore
  ├─ 공용 Gameplay Tag, 인터페이스, MMO 식별자, Asset/GameData/Message Subsystem
  └─ 상호작용 공용 계약

Project_JGAS
  ├─ Project J AbilitySystemComponent, AttributeSet, grant lease 공용 계약
  └─ GAS 소유권 계약

Project_JMount
  └─ 지상/비행 탈것, 탈것 Attribute/Animation/Component

Project_JCharacter
  ├─ Mover Pawn, Locomotion, 상태 선택/Pose Match, Animation
  ├─ Combat, Input, Hit Validation, Server-side rewind
  ├─ Inventory, Equipment, Weapon presentation, Character class
  ├─ UI binding, Networking, Mass/NPC, Validation
  └─ 실질적인 플레이어 게임플레이의 중심 모듈

Project_J
  ├─ GameMode / GameState / PlayerState / PlayerController
  ├─ Social, Gateway, Handover 등 게임·백엔드 경계
  └─ 전역 게임 흐름과 진입점

Project_JMMO
  └─ 값 기반 서비스 계약·CAS 메모리 repository·확장 카탈로그

Project_JCharacterEditor
  └─ 에디터 전용 검증·도구 확장

Project_JAnimationNodes
  └─ UncookedOnly 그래프 wrapper; 실행 노드는 Character 모듈
```

의존성은 아래 방향을 유지한다. 하위 모듈이 Character나 Game 모듈을 역참조하지 않도록 한다.

```text
Project_JCore → Project_JGAS → Project_JMount
       └──────────────────────→ Project_JCharacter → Project_J
Project_JMount ───────────────→ Project_JCharacter
엔진 Core → Project_JMMO → Project_J
Project_JCharacter → Project_JAnimationNodes → Project_JCharacterEditor
```

`Project_JMount`는 Core/GAS 공용 계약 위에 있는 탈것 런타임 모듈이며,
현재 `Project_JCharacter`가 이를 사용한다. 따라서 Character 또는 Game 모듈을
Mount가 역참조하지 않도록 한다.

## 3. 런타임 소유권: 가장 먼저 지켜야 할 규칙

### 플레이어와 NPC는 같은 방식으로 상태를 소유하지 않는다

- `AProject_JPlayerCharacter`는 Avatar다. 카메라, 입력, Locomotion, 전투 표현과 캐릭터 조정을 맡는다.
- 플레이어의 장기 상태(ASC, AttributeSet, Inventory, EquipmentManager, ProgressionComponent)는 기본적으로 `AProject_JPlayerState`에 둔다. 재접속·Possess 변경을 고려한 구조다.
- `AProject_JBaseCharacter`는 플레이어/NPC 공통 기반이다. NPC는 PlayerState 없이 자신에게 로컬 ASC/장비 런타임을 둘 수 있다.
- 어떤 시스템이든 `GetAbilitySystemComponent()`, `GetInventoryComponent()`, `ResolveEquipmentManagerForRuntime()` 같은 해석 경로를 우회해 캐릭터에 직접 상태를 중복 생성하면 안 된다.
- ASC 포인터가 살아 있어도 해당 Pawn이 현재 Avatar가 아니면 활성화·취소·상태 조회·입력 해제 권한이 없다. 후속 [전체 감사](../Review/Audits/Project_J_Whole_Project_Audit_2026-10-13.md)에서 실제 교체 시험과 검토 범위를 확인한다.

### 권한과 표현을 분리한다

- 서버: 장비 변경, Gameplay Effect, 능력 결과, 피해 판정, 이동의 최종 권한을 갖는다.
- 소유 클라이언트: 입력 반응과 GAS 예측을 담당한다.
- 모든 클라이언트: 복제된 상태를 바탕으로 무기 표시, 몽타주 등 시각 표현을 재구성한다.
- **게임플레이 상태**와 **애니메이션/무기 표현 상태**는 같은 값이 아니다. 예를 들어 CombatMode의 서버 권한과 Draw/Sheathe 시각 전환은 별도의 수명 주기를 가진다.

## 4. 핵심 실행 흐름

### 입력 → 게임플레이

```text
Enhanced Input (IA / IMC)
  → UProject_JPlayerInputBindingComponent
  → UProject_JSkillInputRouterComponent
  → InputTag.*
  → UProject_JSkillInputExecutionComponent
  → GAS Ability / Gameplay Event
  → 서버 권한 검증 · Gameplay Effect · 복제
```

- 키 자체가 아닌 `InputTag.*`가 게임플레이 의도다.
- 단일 스킬은 AbilitySet이 부여한 GA가 처리한다.
- 연속 입력 명령은 `CombatCommandSet`, 진행 중 공격 연계는 `ComboDefinition`이 담당한다. 둘을 혼합하지 않는다.

### 장비 → 직업 전투 표현

```text
EquipmentItemDefinition
  → EquipmentManager / EquipmentRuntime
  → CombatStyleDefinition + WeaponAnimProfile + WeaponPresentationProfile
  → AbilitySet / Effects / 장비 스탯
  → Combat animation layer / 무기 Actor 표현
```

- 아이템 정의는 소유·장착·시각·전투 스타일을 연결한다.
- `WeaponAnimProfile`은 전투 이동/발도/납도/링크 레이어다.
- `WeaponPresentationProfile`은 무기 Actor와 손·등 소켓 같은 시각 연결만 가진다.
- `AttackDefinition`은 한 공격의 몽타주, 이동 정책, 타격 사양, 피해 Effect다.
- 각 책임을 하나의 DA에 몰아넣지 않는다. 자세한 분리는 [DataAssetQuickReference](../Gameplay/Authoring/Content_Authoring_System.md#data)를 따른다.

### 이동 → 애니메이션

```text
Enhanced Input / NavMover → GAS 정책 검증 → Mover / Network Prediction
  → 물리 lifecycle·UMoverTrajectoryPredictor → GT 불변 snapshot / Proxy
  → State Controller / Pose Match Chooser / BlendStack (지상)
    + Project_J 값 타입 Chooser·실제 재생 시각 유지 (공중 재선택)
  → Warping / Root Offset / Lean / Aim / 공통 DefaultSlot / 발 접지
  → 전투·탈것 Linked Anim Layer / Pose History
  → UE5 호환 기본 몸체 직접 재생 / 손 접촉 / 의상 물리 / 장비 Leader Pose
```

- 지상 물리는 원본 SmoothWalking 엔진 solver에 native `Project_JGroundMovementLibrary` 계산을 연결한다. 모드 BP는 native 호출 adapter이며 튜닝은 Mover의 `GroundMovementSettings`다. 승인된 native 입력을 직접 소비하고 별도 BP 입력 투영을 만들지 않는다. native AnimInstance가 프레임 계산과 Chooser/재생 요청을 소유하고 포즈 그래프가 소비한다. worker에서 Pawn의 물리 상태를 다시 조회하지 않는다.
- OTM/Strafe facing과 jump/land episode는 물리 결과에서 가져온다. 공격 권위·판정·몽타주 선택은 GAS가 소유하고 root motion은 Mover에 연결한다.
- 몸체·의상 표시 예산과 실제 전투/서버 포즈 요구는 기존 coordinator를 사용한다. 이번 이관을 과거 200명 성능 검증의 재통과로 보고하지 않는다.
- 옛 `Project Unified Locomotion`과 CMC TIP·곡선/MM 후보 정책은 이전 기반 자료다. 현재 계약과 남은 한계는 [Mover 이관](../Animation/Architecture/Player_Locomotion_Migration_2026-10-19.md)을 따른다.

## 5. 현재 콘텐츠/에셋 작업의 기준

### 생산용 휴머노이드 직업

```text
AProject_JPlayerCharacter
  → BP_Player_Master
    → BP_Spellblade
    → BP_Greatsword

ABP_Player_Master
  + ALI_HumanoidCombat
  + ABP_Spellblade
  + ABP_Greatsword_Basic
```

- Spellblade와 Basic 대검은 각자 시작 무기, 입력·커맨드, 공격 데이터와 전투 레이어를 선택한다. 대검은 마네킹 호환 골격을 사용하며 외형은 해당 BP에서 확인한다. 공통 Mover와 GAS 실행부를 재사용한다. 실제 에셋 경로, 복귀 롤백 범위, 버프 방향 제어 및 로컬 카메라 튜닝은 [Spellblade 스킬 인계](../Animation/Authoring/Spellblade_Skill_Handoff.md)를 따른다.
- 새 플레이어 직업은 `BP_Player_Master` 자식 + 기존 직업 layer/DA로 확장한다. 값 차이만 있는 직업마다 native 클래스를 추가하지 않는다. `AProject_JGreatswordCharacter`는 기존 native 테스트 fixture용으로 유지한다. 사람형 NPC는 입력/PlayerState 계약까지 플레이어 부모에서 상속하지 않는다.
- 공통 입력, GAS 소유권, 장비 시스템, SSR, locomotion graph를 직업 Blueprint에 복사하지 않는다.
- `ABP_Player_Master`는 지상 상태 선택·재생/보정, Project_J 점프 재선택·원본 일반 추락, 슬롯·Aim·접지·Pose History·Mount 선택을 소유한다. 실제 BP_Player/GreatSword/NPC 연결을 저장했다. 직업/몸체 DA의 역할은 유지한다.
- State Controller/Chooser는 gameplay 권위를 갖지 않는다. 물리 입력과 lifecycle은 Mover, 전투·장비 상태는 기존 GAS/장비 컴포넌트가 소유한다.
- 직업 layer는 무기 자세/상체 오버레이/직업 고유 전투 이동 등 **차이가 실제로 필요한 부분만** 구현한다.
- 현재 스펠블레이드의 머리카락과 망토는 일체형 몸체의 후처리가 맡는다. 다른 직업의 분리 의상은 해당 포즈·물리 소유권을 유지한다.

### 태그와 데이터의 역할

- `InputTag.*`: 입력 의도
- `State.*`: 지속 상태(CombatMode, Sprinting, Attacking 등)
- `Event.*`: 몽타주 노티파이 등 일회성 Gameplay Event
- `Combo.*`: 콤보 그래프 노드 주소
- `Attack.*`: 개별 공격 정체성
- `Command.*`: 순차 입력 명령 정체성

공유/코드 태그는 `Source/Project_JCore/Public/Project_JGameplayTags.h`, 콘텐츠 태그는 `Config/DefaultGameplayTags.ini`를 먼저 확인한다. 같은 의미의 태그를 자산마다 새로 만들지 않는다.

## 6. 설정과 주요 진입점

| 범주 | 우선 확인 위치 |
| --- | --- |
| 엔진 기본 맵·GameMode | `Config/DefaultEngine.ini` |
| Input Action/Mapping Context 기본 설정 | `Config/DefaultInput.ini` 및 캐릭터의 Input 관련 DA/Blueprint |
| Gameplay Tag | `Config/DefaultGameplayTags.ini`, `Project_JGameplayTags.*` |
| GAS 능력/속성 | `Source/Project_JGAS`와 `Source/Project_JCharacter/Public/AbilitySystem` |
| 플레이어/GameMode/PlayerState | `Source/Project_J/Game/` |
| 캐릭터·이동·애니 | `Source/Project_JCharacter/Public/` 및 `Private/Animation/` |
| 장비·인벤토리 | `Source/Project_JCharacter/Public/Equipment`, `Inventory`, `Components` |
| 탈것 | `Source/Project_JMount` 및 `Docs/Gameplay/Architecture/MountSystemArchitecture.md` |
| 데이터 검증 | `Source/Project_JCharacter/Public/Validation`, `Private/Tests` |

## 7. 새 작업 시작 전 점검 순서

1. 해당 기능이 어느 모듈의 책임인지 먼저 정한다.
2. 해당 시스템의 Data Asset, Gameplay Tag, AbilitySet이 기존에 있는지 `rg`로 확인한다.
3. 플레이어 전용인지, NPC도 공유하는지, 서버 권한이 필요한지 판단한다.
4. 기존 C++ API/컴포넌트를 확장할지, 새 컴포넌트가 정당한지 결정한다.
5. 에셋 연결이 필요한 경우에는 C++/설정 문서로 먼저 확인하고, 실제 Blueprint/DA 값만 에디터에서 최소 범위로 확인한다.
6. C++ 변경 뒤에는 `Project_JEditor Win64 Development` 빌드를 실행한다.
7. 네트워크·표현 변경은 최소 2인 PIE에서 소유자와 simulated proxy를 모두 확인한다.

## 8. 자주 발생하는 오해와 금지 사항

- 생산 휴머노이드는 현재 공통 `ABP_Player_Master`와 직업 Linked Anim Layer를 사용한다. `BP_Player`는 공통 아바타 제작 기반이고, 퇴역한 `ABP_Player`/`ABP_Humanoid_Master`를 새 제작 경로로 복원하지 않는다.
- 아이템 장착 여부와 손에 든/등에 멘 무기 표현을 같은 bool 하나로 처리하지 않는다.
- InputTag를 몽타주 이름 또는 직업 이름으로 과도하게 세분화하지 않는다.
- 직업마다 PlayerCharacter, 공통 AnimGraph, GA 기반 로직을 복사하지 않는다.
- 일반 locomotion을 Root Motion으로 바꾸지 않는다. Root Motion은 커밋된 공격/회피/돌진에 한정한다.
- Client의 애니메이션 결과를 피해·장비·전투 상태의 권위로 사용하지 않는다.
- 현재 필요하지 않은 백엔드/대규모 MMO 시스템을 미리 완성하려 하지 않는다. 계약과 경계만 유지한다.

## 9. 검증 및 디버깅

유용한 PIE 콘솔 명령:

```text
DumpMMOState
DumpAnimBudget
DumpReplicationPolicy
DumpCharacterComponents
DumpCombatState
DumpMMOProfilingSnapshot [MaxDetailedCharacters]
```

현재 로코모션의 회귀·제작·진단 경로는 [플레이어 로코모션 전환 기록](../Animation/Architecture/Player_Locomotion_Migration_2026-10-19.md)의 마지막 절을 따른다. 퇴역한 구형 MM CVar나 전용 노드를 복원하지 않는다. 에셋 Validation 오류는 실제 메시지와 참조를 먼저 확인하고, 폴더 변경 뒤 남은 Redirector/Soft Reference가 원인으로 확인되면 해당 연결을 정리한다.

## 10. 이 문서 다음에 읽을 전문 문서

- 전체 방향/보류 범위: [ProjectOverview](ProjectOverview.md), [MMORPGArchitectureReview](../Review/Architecture/MMORPGArchitectureReview.md), [DeferredMMORPGSystems](../Architecture/Planning/DeferredMMORPGSystems.md)
- GAS·AbilitySet·Input: [SkillSystemArchitecture](../Gameplay/Architecture/SkillSystemArchitecture.md)
- 장비·직업·DA: [DataAssetQuickReference](../Gameplay/Authoring/Content_Authoring_System.md#data), [ContentExpansionGuide](../Gameplay/Authoring/Content_Authoring_System.md#expansion)
- 전투·콤보·무기·애니메이션: [CombatLocomotionArchitecture](../Combat/Architecture/Combat_Animation_System.md#layers), [CombatAnimationComposition](../Combat/Architecture/Combat_Animation_System.md#composition)
- 현재 플레이어 로코모션·원격 표현·회귀: [플레이어 로코모션 전환 기록](../Animation/Architecture/Player_Locomotion_Migration_2026-10-19.md). [MotionMatchingNextSteps](../Animation/Architecture/MotionMatchingNextSteps.md)는 이전 MM 경로의 역사 자료다.
- 탈것: [MountSystemArchitecture](../Gameplay/Architecture/MountSystemArchitecture.md)

## 새 Codex 채팅에 붙여 넣을 최소 컨텍스트

```text
UE 5.9 C++ Project J 작업이다. 먼저 Docs/Overview/ProjectContext.md와 기능별 관련 문서를 읽고,
Source/Config를 좁게 분석한 뒤 작업해줘. BP_Player는 공통 아바타 제작 기반이며,
생산 휴머노이드 기준은 AProject_JPlayerCharacter → 직업 native class → BP_직업,
ABP_Player_Master + 직업 Linked Anim Layer 구조다. 이동은 Mover와 native 이동·애니메이션 계산,
포즈는 State Controller/Pose Match/BlendStack을 사용한다. OTM/Strafe와 현재 점프
공중 재선택·playhead 연속성을 유지하고, 퇴역한 Master/MM fallback을 복원하지 마.
플레이어의 장기 상태는 PlayerState 우선,
서버 권한과 클라이언트 표현을 분리한다. C++ 변경 후에는 Project_JEditor Win64 Development를 빌드해줘.
기존 사용자 코드·에셋 변경을 보존하고 AGENTS.md의 빌드 안전 규칙을 지켜줘.
작업에 필요하면 MCP·컴퓨터 사용을 별도 도구 사용 허락 없이 활용해줘.
현재 요청에 필요한 관련 변경·저장은 진행하되 작업 범위 밖으로 확대하거나 접근 제한을 우회하지 마.
```
