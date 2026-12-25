# 다른 PC에서 문서와 사진 열기

## 먼저 확인할 것

프로젝트 루트에서 [문서 목차](../README.md)를 연다. 브랜치나 커밋이 다르면 문서와 그림도 다를 수 있다. 작업자가 전달한 커밋이 현재 체크아웃에 포함됐는지 먼저 확인한다.

이미지 대신 `version https://git-lfs.github.com/spec/v1`로 시작하는 텍스트가 보이면 Git LFS 포인터만 받은 상태다. Git LFS를 설치한 뒤 해당 체크아웃에서 아래 명령으로 문서용 자료만 받는다. 전체 게임을 실행하기 위한 에셋 복구와는 범위가 다르다.

~~~powershell
git lfs install --local
git lfs pull --include="Docs/**" --exclude=""
~~~

| 목적 | 저장소에 있는 근거 | 별도로 준비할 것 |
|---|---|---|
| 스킬 디자인 | [기본 템플릿](../Combat/Authoring/CombatVFXTemplate.md), [검격과 착지 폭발 비교](../Combat/Authoring/SkillVFXTrials.md), [장면 관찰 기록](../Combat/Authoring/CombatVFXDirection.md) | 사진과 글만 볼 때는 UE와 외부 원본 팩이 필요 없다. 비공개 참고 영상은 접근 가능한 환경에서만 대조한다. |
| 시연 재촬영 | [PIE 실행 절차와 입력](../../Scripts/Validation/CombatVFXPreview/README.md), [사용한 재료와 경로](../Combat/Authoring/CombatVFXLibrary.md#새-pc와-재색인) | UE 5.9, 프로젝트 모듈과 플레이 가능한 월드, 사용 권한이 있는 팩의 텍스처 네 개. `-CheckOnly`로 재료부터 검사한다. |
| 무기와 동작 | [장검·검집과 손잡이](../../SourceArt/Weapons/Calista/README.md), [스펠블레이드 공격 이후 복귀](../Animation/Architecture/Post_Attack_Biomechanical_Recovery.md#이전-설정의-검증-기록) | 비교용 원본은 [공유 자료](../Media/Review/)에 있다. 제작 도구와 에디터는 다시 생성할 때 필요하다. |
| 월드 검증 | [비행 화면](../Media/Review/flight_14.png), [같은 실행의 측정값](../Media/Review/flight.json), [검증 조건](../Architecture/Planning/Project_J_MMO_Independent_Audit_2026-11-23.md) | 해당 경로의 과거 표본이다. 최신 월드의 결과는 같은 조건으로 다시 측정한다. |

## 과거 경로를 읽는 법

문서에서 `Saved/`, `Intermediate/`, 사용자 홈, Desktop, 임시 폴더와 당시 PC의 절대 경로는 생성 위치나 진단 이력이다. 프로젝트 내부 경로는 자신의 체크아웃 루트를 기준으로 읽는다. 실행 로그, 비공개 녹화와 편집 가능한 외부 원본 팩은 공유 문서에 포함하지 않는다. [로컬 보관 규칙](Local_Archive_Policy.md)과 [외부 재료 기록](../../THIRD_PARTY_ASSETS.md)을 참고한다.

2026-12-18 정리 목록과 대조한 과거 캡처 중 망토 비교 4장, 로그인 1장, 월드·HUD·패키지 비교 12장은 현재 원본을 확인할 수 없다. 해당 문서의 수치와 관찰 범위를 유지한다. 새로 촬영하면 기존 기록과 구별해 버전과 조건을 적는다.

## 스킬 VFX 영상

[기술별 도감](../Combat/Authoring/Media/Skills.html)은 같은 폴더의 All-Greatsword.mp4와 All-Spellblade.mp4를 사용한다. 적용표의 ID로도 각 구간을 열 수 있다.

[게임 적용 기록](../Combat/Authoring/SkillVFXGameplay.md)에서 MP4를 바로 열거나 [장면별 재생기](../Combat/Authoring/Media/Review.html)를 로컬 브라우저에서 연다. GitHub의 HTML 소스 보기에서는 재생되지 않는다. Media 폴더 안의 HTML과 MP4는 상대 경로를 유지한다. 외부 서버나 사용자별 파일 경로가 필요 없다. MP4 대신 작은 텍스트가 보이면 위 Git LFS 명령으로 문서용 파일을 받는다.

## 게시 전 검사

저장소 루트에서 Node.js로 실행한다. 첫 명령은 Git에 등록한 문서의 작업본을 검사한다. 두 번째는 특정 커밋에 포함된 문서와 경로만 읽는다. `HEAD` 대신 푸시한 원격 추적 브랜치를 넣어도 된다.

~~~powershell
node Scripts/Validation/Validate-DocLinks.mjs
node Scripts/Validation/Validate-DocLinks.mjs --ref HEAD
node --test Scripts/Validation/Validate-DocLinks.test.mjs
~~~

[검사기](../../Scripts/Validation/Validate-DocLinks.mjs)는 루트·Docs·스크립트·소스 등 저장소의 Markdown 및 HTML 문서에서 상대 파일·폴더 경로와 대소문자를 확인한다. 로컬에만 있는 파일은 먼저 공유 여부를 검토한다. 공유할 자료는 주제 문서 옆 또는 `Docs/Media/Review`에 한 번 저장하고 상대 경로로 연결한다. 코드 블록의 실행 결과 예시, 문서 안의 제목 위치, 외부 사이트, LFS 원본 다운로드 성공과 실행 가능 여부는 따로 확인한다.
