# 아키텍처

[대규모 월드 실행 구조와 실측 결과](Runtime/MMO_Scale_2026-12-12.md)에서 보상·채널·온라인 거래의 DB 전환, Iris 관심 영역, NPC 병렬 처리와 렌더링 예산, 검증 범위를 확인한다. [통합 점검](../Performance/Reports/ProjectJ_MMO_Audit_Verification_2026-12-13.md#12-최적화-통합-점검)에서 현행 설정과 회귀 범위를 확인한다.

[독립 기술 감사 후속 현황](Planning/Project_J_MMO_Audit_Followup_2026-11-24.md)과 [Wave 3·4 및 A-1~A-3 감사 인계](Planning/Project_J_Wave3_Wave4_Audit_Handoff_2026-11-25.md)는 `점검.md`에서 시작한 권위·연결·수명 점검, Wave 1~4·A-1~A-3 대규모 최적화·영속 Outbox 마감 결과와 운영 인프라 게이트를 연결한다.

[MMORPG 아키텍처 기반 구현·검증 기록](Planning/Project_J_MMO_Architecture_Work_2026-10-26.md)은 167차까지 적용한 수명·요청 승인·변경분 복제·worker 직렬화·월드 이벤트 실행을 다룬다. 당시 적용 결과와 콘텐츠·운영 연결은 [11월 4일 범위 점검](../Review/Audits/Project_J_MMO_Architecture_Readiness_2026-11-04.md)에서 확인할 수 있다.

[2026-10-26 MMORPG 실행·확장 기반 감사](../Review/Audits/Project_J_MMO_Foundation_Audit_2026-10-26.md)는 병렬 처리 전후 GT 비용, Mover/Mass 연결, 저장·복제·스트리밍과 운영 경계를 대조한 이력이다. 빌드·Python 통과와 native GC 묶음 크래시·단독 통과, 미수행 부하를 기록했다.

[최신 PC 소스·BP·DA 정리](../Review/Audits/Project_J_PC_Structure_Cleanup_2026-10-15.md)는 반복 수정 뒤의 실제 호출·상태 소유권을 기준으로 중복 grant, 입력 반환과 애니메이션/편집 정책을 정리한 결과다. 새 추상화보다 기존 PS/ASC·source lease·snapshot 계약을 재사용하며, 유지 이유와 미검증을 분리한다.

현재 후속 구조·수명·실제 데이터 조사는 [심화 감사](../Review/Audits/Project_J_Deep_Structure_Audit_2026-10-13.md)와 [시스템 지도](../Review/Audits/Project_J_Deep_Structure_Map_2026-10-13.md)에 기록한다. DS01–18의 실제 변경·계약 검토·미검증을 구분한다. 최종 전체 회귀 332개·Game/Cook과 기록한 통합 검증을 수행했으며, CPU 일부 증가와 packaged RHI trace 종료 실패는 남아 있다.

## 책임과 확장 기반

| 주제 | 시작점 | 내용 |
| --- | --- | --- |
| 런타임 | [런타임 책임](Runtime/README.md) | 캐릭터·컴포넌트·서비스의 실행·수명과 후속 결과 |
| 콘텐츠·MMO 기반 | [확장 기반](Extensions/README.md) | 모듈·능력·저장 계약, 콘텐츠 카탈로그와 검증 범위 |
| 전체 계획 | [계획](Planning/README.md) | 실행 로드맵과 보류된 MMORPG 시스템 |
| 핵심 시스템 청사진 | [상세 설계 청사진 (길 B)](Blueprints/README.md) · [콘텐츠 제작·연결 실전 가이드](Blueprints/Content_Authoring_Integration_Guide.md) | 백엔드/Nakama·PG·던전/필드보스(BP01), 8×8km 고속 스트리밍·식생 Impostor·렌더링(BP02), 탈것 Mover(BP03), 전투 A09·군중 Mass A03(BP04), PvE/AI/성장/생활(BP05), 운영·안티치트·오디오·CI(BP06) 및 실전 콘텐츠 연결 레시피 |

## 다른 주제의 구조

- [2026-10-13 실제 구조 개선](../Review/Audits/Project_J_Structural_Improvement_2026-10-13.md): 중복 자원 수명·기본값·표시 helper와 책임 분리, private 미사용 제거, 현재 owner/Avatar의 GAS metadata 계약.
- [2026-10-12 애니메이션 병렬 경계](../Animation/Planning/Crowd_Visual_Presentation_Budget_2026-10-12.md#기존-병렬-아키텍처와의-관계): 기존 Proxy·엔진 평가 활용, GT 시각 정책과 NPC/Mass 병렬 계산의 구분.
- [애니메이션](../Animation/README.md): Motion Matching, 상체 합성, 런타임 리타깃과 손 접촉.
- [전투](../Combat/README.md): 이동 정책, 공격 합성, 서버 판정과 VFX.
- [네트워크](../Networking/README.md): 복제 구조, 기준선, Iris/AOI 도입 게이트.
- [성능](../Performance/README.md): 실행 비용, 수집 절차, 기준선과 확장성 검증.
- [전체 구조 검토](../Review/Architecture/README.md): 시점별 감사·제안과 후속 문서.

각 구조 설명의 기준 위치를 해당 주제로 통일한다. 변경 보고서·측정 데이터는 해당 기준 문서에서 연결한다.
