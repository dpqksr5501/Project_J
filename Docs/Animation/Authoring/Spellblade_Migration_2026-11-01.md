# 스펠블레이드 이름과 저장 호환 기록

현재 제작은 [칼리스타 몸체와 직업 동작](Spellblade_Calista.md) 및 [전투 세트](Spellblade_CombatKit.md)를 따른다. 이 문서는 이전 이름으로 저장된 장비와 에셋 참조를 해석할 때 사용한다.

## 5.9 공중 공격과 본 이름 점검

이전 5.9 이관 때는 서로 다른 리그의 보조 본과 공중 공격 창을 이전했다. 당시의 보조 본 이름 제안은 [이력 CSV](Data/SpellbladeMigration_20261101/ProposedAuxiliaryBoneNames.csv)에 있다. 칼리스타의 기준은 전용 151본 골격, 오른손 기준 `PalmGrip_R`, 독립 발차기의 `ball_r`다. 공중 약·강공격의 저장 판정도 새 자세 기준으로 다시 작성했다.

## 이름과 보존 경계

- 2026-11-01 전후의 [패키지 대응표](Data/SpellbladeMigration_20261101/AssetMappings.csv)는 당시에 옮긴 경로를 복구하는 자료다. 그 뒤 직업 분리와 외형 교체가 있었으므로 현재 경로를 대량 생성하는 입력으로 쓰지 않는다.
- `GreatSword` 저장 ID와 `Greatsword.Starter`는 기존 대검의 의미를 유지한다. `Spellblade`와 `Spellblade.Starter`는 별도다. 구형 대검 폴더명이 모든 경우에 현재 대검 직업을 뜻하지는 않는다. [직업별 연결](Spellblade_Skill_Handoff.md#직업별-실행-경로)을 확인한다.
- 2026-12-20에 `SK_Spellblade_Leader`와 `SK_Spellblade_Character` 경로에 칼리스타 통합본을 연결했다. 기존 직업·공격 식별자, 몽타주와 노티파이 시점은 유지했다. 이전 외형의 소스와 분리 의상, 복제 리그 및 그 전용 시험물은 현행 경로에서 제거했다.
- 실제 참조 해석은 [Core Redirects](../../../Config/DefaultEngine.ini)와 [Primary Asset 설정](../../../Config/DefaultGame.ini)이 기준이다. 이전 손 프로필은 `DA_HGP_Spellblade_UE5`로 연결한다. 장착용 롱블레이드와 대검 비교 장면의 소켓은 [별도로 검증](Spellblade_Calista.md)한다.
- 공개 이력 및 과거 원본의 출처는 [외부 에셋 기록](../../../THIRD_PARTY_ASSETS.md)에 남겼다. 이력 확인용 이전 문서·포즈 조사 자료는 당시 Git 버전에서만 열고 새 패키지 제작에 섞지 않는다.
