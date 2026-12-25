# 전투

직업·전직과 무관하게 [스킬 VFX 기본 템플릿](Authoring/CombatVFXTemplate.md)에서 시작한다. 먼저 [선택한 플레이 화면과 확대 컷](Authoring/SkillVFXBaseline.md)과 [실패 사례와 선택 이유](Authoring/SkillVFXDecisions.md)를 보고, [직업을 바꿔 재현한 결과](Authoring/SkillVFXTrials.md)에서 새 제작자가 놓친 조건을 확인한다.

[실제 게임 시연과 선호 기준](Authoring/SkillVFXGameplay.md) · [입력별 영상](Authoring/Media/Review.html) · [유형별 조합](Authoring/CombatVFXComposition.md) · [레퍼런스와 반려 장면](Authoring/CombatVFXDirection.md) · [원본 팩과 재료 검색](Authoring/CombatVFXLibrary.md) · [QA와 인계](Authoring/CombatVFXReview.md) · [독립 시연 실행](../../Scripts/Validation/CombatVFXPreview/README.md)

[스펠블레이드 기동 전투와 VFX](Authoring/SpellbladeMobility.md)에서 네 방향 이동, 근접 보스전과 장거리 횡단 예시를 확인한다. [모든 기술의 입력과 후속](Authoring/SpellbladeChainGuide.md)은 저장본 검사 결과를 사용한다.

## 2026-12-20 저장본

| 직업 | 시작 / 후속 전용 | 기술 수 | 전투 노드 | 입력 연결 |
| --- | ---: | ---: | ---: | ---: |
| [대검](Authoring/GreatswordArts.md) | 34 / 56 | 90 | 93 | 473 |
| [스펠블레이드](Authoring/SpellbladeArts.md) | 62 / 75 | 137 | 137 | 877 |

대검 14·15·62는 좌우 동작을 별도 노드로 저장한다. 스펠블레이드 뇌광절은 전진 하나로 통합했다. 입력 연결에는 보조키 유지 등 같은 기술을 여는 다른 입력도 포함한다. 대검은 F → E 폭쇄 추진, Shift+우클릭 지반 뒤집기부터 확인할 수 있다. 스펠블레이드의 [발도와 이동 연계](Authoring/SpellbladeArts.md#발도와-이동-연계)는 V·Shift+V·S+G·Caps+R·Caps+G로 시작할 수 있다.

[전투 이펙트 폴더](Authoring/CombatEffectScalability.md#콘텐츠-브라우저에서-찾기)는 `Greatsword`, `Spellblade`, `Shared`로 나눈다. [공통 전투 이펙트 최적화](Authoring/CombatEffectScalability.md)에서 직업별 제작과 공통 재생 예산, 메시 단계와 나이아가라 검사 방법을 확인한다.

[대검 전투 기술](Authoring/GreatswordArts.md)에서 시작 키와 후속기, 장거리 이동, 가드, 판정 설정과 검증 절차를 확인한다.

연타와 취소를 조정할 때는 [공통 연계 타이밍과 자세 복귀](Architecture/ComboTiming.md)와 [스펠블레이드 입력 예시](Authoring/SpellbladeArts.md#연타와-분기)를 함께 본다.

[사냥과 전투 스킬 적용 현황](Reports/Hunting_Combat_Baseline_2026-12-03.md)에서 현재 초원 사냥, 산악룡, 허수아비, 스킬별 판정과 실제 검증 범위를 확인한다. 공격 후 자세를 다듬을 때는 [스펠블레이드 복귀 재작업 기준](../Animation/Authoring/Spellblade_Skill_Handoff.md#복귀-재작업-기준)에서 현재 몸체·하체 인계와 이전 롤백 범위를 확인한다.

전용 서버 근접 공격은 라이브 소켓의 `GameplayPose`와 검증된 베이크 공격의 `MontageTiming`을 분리한다. 라이브 경로는 본 갱신으로 소켓을 읽고, 베이크 경로는 `OnPostTickPose`에서 캡처한 Mover 루트와 몽타주 시각을 사용한다. 두 경로의 요청 종료와 기존 정책 복원을 회귀로 확인했다. 기존 SpellbladeKit 검증 시점에는 기본 `Light01`을 포함한 활성 근접 공격 26개, 타격 창 28개에 베이크를 적용했다. [공격 데이터와 전용 서버 검증](../Architecture/Planning/Project_J_MMO_Audit_Followup_2026-11-24.md#스펠블레이드-실전-공격-전체-베이크) · [베이크 제작 절차](../Animation/Authoring/Spellblade_CombatKit.md#근접-타격-궤적-베이크) [라이브 공격의 본 평가 구간](../Performance/Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#L323)은 요청 수명 안에서만 조절한다. 대검 1타의 끝점과 오른손 이동이 달라 실제 타격 범위 대조가 남았다.

실제 R 도중 빠른 RMB 연계와 공통 마우스 수명, Avatar 교체·원격 입력의 최신 증거는 [2026-10-13 전체 감사](../Review/Audits/Project_J_Whole_Project_Audit_2026-10-13.md)를 읽는다. 입력 grace나 클립별 예외를 추가하지 않고 공통 press/release 계약을 수정했다.

늦은 Controller 도착에 따른 GAS ActorInfo cache 누락과 전투·탑승 레이어 자원 수명 공통화는 [구조 개선 후속](../Review/Audits/Project_J_Structural_Improvement_2026-10-13.md)을 읽는다. 전투 판정·예측·능력/콤보 상태는 기존 owner가 유지한다.

## 전투 자료실을 함께 쓰는 방법

다른 PC에서는 [문서와 이미지 준비](../Maintenance/PortableDocs.md)를 먼저 확인한다. 자료실이 없어도 [기술별 제작 예시](Authoring/CombatVFXComposition.md), [플레이 화면과 비교 기록](Authoring/SkillVFXTrials.md), [레퍼런스 관찰 요약](Authoring/CombatVFXDirection.md)으로 검토할 수 있다.

접근 권한이 있는 환경에서는 Project_J 루트에서 `../MMO_Action_Reference/guides/00-start.md`를 열고 그 자료실의 `guides/01-direction.md`에서 확정된 방향을 확인한다. 웹 서버를 켜거나 매번 인계 파일을 받을 필요는 없다. 두 저장소는 독립적으로 갱신한다.

| 필요한 판단 | 자료실에서 고를 근거 |
| --- | --- |
| 직업과 전투 흐름 | `guides/02-classes.md`부터 `04-combos.md` 중 해당 부분. 같은 첫 행동에서 갈라지는 선택과 멈추는 경우를 본다. |
| 모션 재사용과 복귀 | `guides/05-reuse.md`, `07-feedback.md`, `13-variants.md`. 몸의 끝 자세와 실제 유효 시점, 다음 선택을 비교한다. |
| 연출의 크기와 환경 반응 | `guides/06-presentation.md`, `14-quality.md`. 큰 형태와 풍부한 입자를 선호한다. 실전 카메라에서 정점과 다음 입력을 비교한다. [스펠블레이드 단독·연계 검수](Authoring/SpellbladeArts.md)는 재현 예시다. |

시각 근거는 자료실의 `data/visual.json`에서 질문에 맞는 항목을 고르거나 `data/records/`에서 해당 자료의 구간을 찾는다. 사진과 발췌 경로는 자료실 루트 기준이다. Git LFS 포인터는 미디어로 볼 수 없다. 파일이 없다면 아래 구현 문서와 로컬에 남아 있는 관련 기록을 활용하고, 영상으로 확인하지 못한 부분을 구분한다. 비공개 미디어·분석 파일은 자료실에서만 관리한다.

## 기준·설계

| 문서 | 범위 |
| --- | --- |
| [전투 애니메이션 통합 가이드](Architecture/Combat_Animation_System.md) | 상체·FullBody 선택, 이동 정책, 레이어·콤보·입력·첫 공격 작성 |
| [전투 확장 기반](Architecture/ScalableCombatFoundation.md) | 서버 권한과 확장 계약 |
| [VFX 구조·연결](Architecture/CombatVFXArchitecture.md) | 전투 이펙트 책임과 작성 방법 |

## 제작

- [무기 메시·텍스처 제작 규격](Authoring/Weapon_Asset_Standards.md): BaseColor/Normal 최대 2K, ORM 최대 1K, 원본 보존·스트리밍·예외·검수 기준.
- [대검 공격·콤보 작성](Authoring/SpellbladeCombatAuthoringGuide.md).
- 손 접촉 구간과 왼팔 ABP는 [양손 파지 가이드](../Animation/Authoring/Secondary_Hand_Contact.md).
- 직업·전직 데이터 연결은 [게임플레이 제작](../Gameplay/README.md).

## 구현·후속 기록

- [Combat Strafe 구현](Reports/CombatStrafe_Implementation_2026-08-04.md).
- [Combat Strafe TIP 구현](Reports/CombatStrafe_TurnInPlace_Implementation_2026-08-12.md) → [TIP 순간 튐 후속 분석](../Animation/Diagnostics/Project_J_TIP_Visual_Pop_Trace_2026-09-24.md).
- [발도·납도 원샷 복구](Reports/CombatIntro_StaleOneShot_Resolution_2026-08-12.md).
- [초기 Combat Strafe 인계](../Handoffs/CombatStrafe_2026-08-03/CombatStrafe_Handoff_2026-08-03.md).
