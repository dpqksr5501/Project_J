# 기여 안내

Project J는 개인 학습·기술 연구·포트폴리오를 위한 UE 5.9.0 정식판 (CL 61469031) C++ MMORPG 프로토타입이다. 엔진 설치와 호환 범위는 [버전 전환 안내](README.md#58에서-59로-전환)를 확인한다. 작업 전 [프로젝트 맥락](Docs/Overview/ProjectContext.md), [작업 규칙](AGENTS.md), [변경 마감 기준](Docs/Maintenance/Change_Completion_Policy.md)을 따른다.

## C++와 시스템 개선

실제 호출자·데이터 소비·상태 소유권을 확인하고 기존 모듈과 서비스를 우선 활용한다. 서버 권한·예측 상태·클라이언트 표현, Game Thread·worker의 책임을 구분한다. 취소·실패·재진입·캐릭터 교체·파괴·월드 종료 중 변경에 관련된 경로도 확인한다.

기존 사용자 변경을 보존하고, 교체한 경로의 잔여 호출·등록/해제를 함께 정리한다. 테스트·샘플·제작 자원은 참조가 없다는 이유만으로 삭제하지 않는다. 엔진·외부 코드 변경은 원본 버전과 프로젝트 수정, 해당 배포 조건을 구분한다.

## 콘텐츠 제작과 통합

캐릭터·모션·무기·의상·이펙트를 실제 플레이에 연결하는 작업은 다음 가이드를 따른다. 새 콘텐츠는 권리 확인 → 골격·크기·축·소켓 합의 → 제작·프로필 연결 → 플레이 품질 확인 → 원격·군중·취소/교체/파괴 검토 순으로 진행한다.

| 분야 | 연결 방식과 확인할 부분 | 제작 가이드 |
| --- | --- | --- |
| 캐릭터·몬스터 | Skeletal Mesh·프로필·AnimBP 연결. 골격·비율·리타기팅과 발/손 접촉 확인 | [리깅·UE5 후처리](Docs/Animation/Authoring/Character_Rigging_And_UE5_Postprocess_Playbook.md) |
| 의상·방어구·무기 | 장비 정의·표현 프로필과 부착 위치 구성. 호환 파츠의 Leader Pose, 소켓·그립·클리핑·LOD 확인 | [모듈러 장비](Docs/Gameplay/Authoring/ModularCharacterEquipmentGuide.md) · [LOD 제작](Docs/Animation/Authoring/Mesh_LOD_Authoring.md) |
| 이동·전투 애니메이션 | Pose Match/Chooser용 이동 데이터·무기별 프로필·공격 몽타주 구성. root motion과 전환·공격/복귀 타이밍 확인 | [이동 확장](Docs/Animation/Authoring/DataDrivenLocomotionExtensionGuide.md) · [UAF 레이어와 프로필 점검](Docs/Animation/Authoring/UAF_Presentation_Authoring.md) · [공격·콤보](Docs/Combat/Authoring/SpellbladeCombatAuthoringGuide.md) |
| Niagara 이펙트 | 공격 태그별 표현 프로필·몽타주 Notify에 연결. 무기 소켓·Trail 구간·잔상·중단 시 정리 확인 | [전투 VFX](Docs/Combat/Architecture/CombatVFXArchitecture.md#authoring) |
| 캐릭터 사운드 | 이벤트·접촉 위치·Physical Surface별 오디오 프로필 구성. 타이밍·기본음 대체·원격 청취·군중 비용 확인 | [캐릭터 오디오](Docs/Animation/Architecture/Foley_Audio_System.md) |
| 직업·스킬·콤보 | 입력 태그·AbilitySet·콤보 그래프·AttackDefinition 조합. 입력 분기와 판정·이동·연출의 일치 확인 | [직업 도구](Docs/Gameplay/Authoring/Content_Authoring_System.md#tool) · [장비·직업 데이터](Docs/Gameplay/Authoring/Content_Authoring_System.md#data) |

캐릭터 호환성은 이름이나 특정 골격 규격만으로 보장하지 않는다. 실제 골격·애니메이션·소켓·IK를 검수한다. Data Asset은 선택·튜닝, Blueprint/AnimBP는 에셋 조합·포즈 표현, C++는 권한·상태·입력·복제·작업 수명을 담당한다. 기존 데이터로 표현하기 어려운 동작은 C++ 확장 범위를 함께 정한다.

## 에셋 출처와 제출 조건

에셋 제안에는 아래 정보를 함께 제공하고 [THIRD_PARTY_ASSETS.md](THIRD_PARTY_ASSETS.md)의 해당 항목을 갱신한다.

| 항목 | 필요한 정보 |
| --- | --- |
| 식별 | 에셋명·버전·실제 경로, 구성 파일·의존 자원·파생본 |
| 출처 | 원 제작자·권리자, 공식 상품/배포 페이지, 취득 경로·원 게임. 추출자는 원 권리자와 구분 |
| 이용 조건 | 적용 라이선스 URL·버전·취득일·확인일, 수정·원본/수정본 공개·빌드·영상·공모전·상업적 이용 범위와 필수 크레딧 |
| 제작 내용 | 리깅·리타기팅·LOD·소켓·노티파이·재질 등 프로젝트 변경과 실제 검수, 미확인 사항 |

구매 증빙·개인정보·계정 정보는 공개 PR에 첨부하지 않는다. **공개 재배포 권한이 불명확한 추출 에셋이나 구매 팩 원본은 브랜치·PR·Issue 첨부·LFS로 올리지 않고 출처와 권리 근거부터 텍스트로 제시한다.** 출처 표기나 학습 목적이 이용 허락을 대신하지 않는다. 직접 제작한 리그·리소스에도 외부 아트가 포함되어 있다면 그 조건을 확인한다. 공개 Git/LFS 공유 권한과 무료·유료 패키지 배포 권한은 각각 기록한다.

기존 파일을 교체·삭제하거나 Git/LFS 이력을 변경할 때는 정확한 경로·근거·참조 영향과 보존 방법을 설명하고 해당 작업 범위를 확인한다. 외부 에셋은 도입 시 편집 가능한 원본과 게임 빌드의 공유 조건을 각각 확인한다.

## PR과 검증

### 작업 브랜치에서 `main`과의 충돌 처리

변경은 작업 브랜치에 커밋하고 `main`을 대상으로 PR을 연다. `main`은 리뷰 승인 1건과 최신 `main` 기준 **Asset and conflict checks** 통과를 요구한다. GitHub는 PR에 실제 충돌이 있으면 충돌 경고를 표시하고 해결 전까지 병합 버튼을 비활성화한다. 사람과 AI 작업자는 같은 절차를 따른다. [GitHub의 PR 충돌 표시](https://docs.github.com/en/pull-requests/reference/merge-conflicts) · [필수 검사 워크플로](.github/workflows/asset-and-conflict-checks.yml)

GitHub Desktop에서는 **Current branch**에서 자신의 작업 브랜치를 선택하고 최신 `main`을 그 브랜치에 병합한다. 명령줄에서는 미커밋 변경을 정리한 뒤 아래처럼 작업한다. 포크에서는 Project J 원본을 가리키는 원격 이름에 맞춰 `origin`을 `upstream` 등으로 바꾼다.

```powershell
git fetch origin
git -c rerere.enabled=false merge --no-commit --no-autostash origin/main
```

충돌이 있으면 Git이 경로를 표시하고 병합을 멈춘다. 텍스트에는 충돌 표시가 남고, `.uasset`과 `.umap` 같은 LFS 바이너리는 파일 단위로 충돌이 표시된다. 위 명령의 `--no-commit`은 분기한 브랜치의 병합 커밋을 검토 때까지 보류한다. [Git 병합](https://git-scm.com/docs/git-merge)

- `git status`로 충돌을 확인하고 **충돌 구간에서는 들어오는 `main` 변경을 유지**한다. 같은 파일의 나머지 작업은 살려 두고 해결한 파일만 `git add -- <경로>`로 올린다. 필요한 기능은 `main`의 구조 위에 다시 적용한다.
- 바이너리, 이름 변경, 삭제와 수정의 충돌은 별도로 검토한다. `git show -s MERGE_HEAD`로 병합 대상을 확인한다. `main`에 해당 파일이 있으면 `git --literal-pathspecs restore --source=MERGE_HEAD --staged --worktree -- <경로>`로 해당 파일 전체를 채택할 수 있다. `main`에서 삭제됐으면 그 경로만 `git --literal-pathspecs rm -- <경로>`로 해결한다. 이동한 에셋은 기존·새 경로와 Blueprint·맵 참조를 함께 검토한다. [Git restore](https://git-scm.com/docs/git-restore) · [GitHub의 삭제 충돌 해결](https://docs.github.com/en/pull-requests/how-tos/merge-and-close-pull-requests/resolving-a-merge-conflict-using-the-command-line)
- `git diff --name-only --diff-filter=U`가 비어 있는지 확인한다. 병합 커밋을 만들기 전 `git diff --cached --check`와 `git diff --cached --stat MERGE_HEAD`로 남은 문제와 `main` 대비 변경 범위를 확인한다. 필요하면 `python Scripts/Validation/Validate-LfsAssets.py --staged`로 로컬에서 먼저 검사한다. `.umap`·Blueprint의 로드와 참조는 에디터에서 해당 에셋을 열어 확인한다.
- 이미 병합을 시작했다면 `MERGE_HEAD`를 확인하고 남은 충돌을 처리한다. 커밋 전에 병합을 취소하려면 `git merge --abort`를 사용한다. [GitHub Desktop 브랜치 동기화](https://docs.github.com/en/desktop/working-with-your-remote-repository-on-github-or-github-enterprise/syncing-your-branch-in-github-desktop)
- 병합을 검토한 뒤 작업 브랜치에 커밋·푸시해 PR을 갱신한다. PR 리뷰어는 겹친 부분에서 유지한 `main` 동작과 다시 적용한 변경을 확인한다. 검사가 끝난 뒤 `main`이 앞서면 작업 브랜치를 갱신해 다시 검사한다.

필수 검사는 문서 변경만 있는 `main` 대상 PR에서도 실행된다. 커밋에 남은 충돌 표시를 찾고, 추가·수정된 LFS 에셋의 포인터와 구조 손상을 확인한다. `.gitattributes` 변경으로 기존 LFS 경로에서 추적 속성이 빠지는 경우도 검사한다. CI는 GitHub LFS에서 필요한 바이트 구간만 요청한다. 더 작아진 바이너리가 이전 파일의 앞부분과 일치하거나 이전 파일과 비교할 수 없으면 경고를 표시한다. 축소 이유가 있는지 리뷰에서 확인한다. 이 검사는 패키지 전체의 로드·참조 검증을 보완한다. [Git LFS 포인터 명세](https://github.com/git-lfs/git-lfs/blob/main/docs/spec.md#the-pointer) · [Git LFS 전송 방식](https://github.com/git-lfs/git-lfs/blob/main/docs/api/basic-transfers.md)

새 측정·진단·복구 자료는 [중앙 보관 규칙](Docs/Maintenance/Local_Archive_Policy.md)을 따른다. 대형 로컬 원자료는 Saved 중앙 보관소와 해시/위치 명세로 관리하고, PR에는 작은 공유 결과·조건·한계를 연결한다. 기존 복원 경로를 확인하며 동일 압축 사본을 반복 추가하지 않는다.

PR에는 문제의 재현 조건, 변경 후 동작과 범위, 기존 구조를 유지하거나 바꾼 이유, 수행한 검증과 남은 항목을 적는다. 다른 날짜의 측정이나 이전 빌드를 현재 변경의 결과로 쓰지 않는다.

C++ 변경은 관련 빌드·집중 회귀, 에셋 변경은 참조·실제 플레이·품질과 관련 수명 경로를 확인한다. 성능 비교는 동일 조건에서 진행하고 CPU·Frame·GPU·네트워크 지표를 구분한다. 문서만 바뀌면 빌드 대신 링크·표·앵커·다이어그램을 확인한다. Unreal 빌드의 직접 UBT 사용과 기존 프로세스 정상 종료 규칙은 [AGENTS.md](AGENTS.md)를 따른다.

문서 추가·이동 시 카탈로그와 연결 링크를 갱신한다.

```powershell
node Scripts/Documentation/Update-DocumentCatalog.mjs
node Scripts/Validation/Validate-DocLinks.mjs
git diff --check -- README.md THIRD_PARTY_ASSETS.md CONTRIBUTING.md Docs
```

기존 링크 검사기는 루트의 `THIRD_PARTY_ASSETS.md`·`CONTRIBUTING.md`와 URL fragment를 검사하지 않으므로 별도로 확인한다. Git 비교는 관련 텍스트 경로로 좁힌다. 전체 에셋 diff/status가 LFS clean filter를 실행할 수 있으며, 오류를 숨기려고 필터를 끄거나 LFS 객체·인덱스·작업 에셋을 삭제하지 않는다.
