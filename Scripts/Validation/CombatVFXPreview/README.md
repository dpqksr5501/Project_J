# 스킬 VFX 검수

## 전체 기술 도감 다시 만들기

[영상 도감](../../../Docs/Combat/Authoring/Media/Skills.html)에는 입력으로 곧장 실행하기 어려운 파생까지 담는다. 아래 두 모드는 저장된 공격 프로필과 몽타주를 플레이어 카메라에서 직접 재생한다. 상태 전환이나 적중 판정 검수는 아래 실전 입력 모드에서 한다.

~~~powershell
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Live allgreat -OutputDirectory Saved\Review\allgreat
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Live allspell -OutputDirectory Saved\Review\allspell
python Scripts/Validation/CombatVFXPreview/ExportCatalog.py allgreat Saved/Review/allgreat
python Scripts/Validation/CombatVFXPreview/ExportCatalog.py allspell Saved/Review/allspell
~~~

각 녹화는 빈 폴더에 30fps PNG를 남긴다. 에디터 화면 혼입을 줄이기 위해 각 동작을 한 차례 예비 재생한다. 출력 전 첫 장면과 기술 전환, 카메라 혼입을 확인한다. 재촬영은 환경변수 `PJ_VFX_RETAKE`에 쉼표로 구분한 ID를 지정하고 다른 빈 폴더에서 실행한다. 이후 변수를 지우고 내보내기 명령의 마지막에 재촬영 폴더를 추가하면 같은 ID만 대체한다.

**등 뒤 시점 확인**. 위치를 초기화해도 이전 이동 방향이 남을 수 있다. 녹화 전에 전진 입력을 짧게 주고 뗀 뒤, 캐릭터·컨트롤러·실제 카메라가 기준 전방에서 각각 2도 미만인지 확인한다. 이 기록이 없는 구버전 촬영본은 도감으로 내보낼 수 없다. report.json의 heading 마지막 값은 메시의 고유 축이고 max_yaw_error는 재생 중 캐릭터와 카메라 사이 최대 수평 각도다. 동작 자체의 회전은 유지한다. 대검 G01·G19와 스펠블레이드 Light01·SprintAttack에서 시작 자세와 검기가 화면 안쪽으로 뻗는지 눈으로도 비교한다.

Windows 맑은 고딕과 Python imageio-ffmpeg가 필요하다. 내보내기는 [적용표](../../../Docs/Combat/Authoring/Media/Skill-Coverage.html)의 ID와 한글 표기를 기준으로 기술 집합과 프레임 수를 검사하고 직업별 MP4와 HTML의 구간 정보를 갱신한다. 새 기술은 적용표에도 추가한다. 화면에서 컴포넌트를 찾지 못한 경우 월드 생성 효과나 조건부 반응인지 별도 확인한다.

## 저장된 게임 연출 녹화

`-Live`는 메인 월드에서 플레이어가 보는 게임 카메라로 촬영한다. 기술을 직접 주입하지 않고 전투 모드에서 입력을 보낸다. 대검은 장비와 플레이어를 바꿔 빙의한다. 훈련 더미와 시작 위치, 최초 시선, HUD만 검수용으로 준비한다. 레벨은 저장하지 않는다. 아래 명령은 프로젝트 루트에서 한 번에 하나씩 실행한다. 출력 폴더는 새 경로를 쓴다.

~~~powershell
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Live great -OutputDirectory Saved\Review\great
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Live spell -OutputDirectory Saved\Review\spell
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Live land -OutputDirectory Saved\Review\land
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Live heavy -OutputDirectory Saved\Review\heavy
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Live arcane -OutputDirectory Saved\Review\arcane
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Live close -OutputDirectory Saved\Review\close
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Live balance -OutputDirectory Saved\Review\balance
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Live branches -OutputDirectory Saved\Review\branches
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Live impacts -OutputDirectory Saved\Review\impacts
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Live air -OutputDirectory Saved\Review\air
~~~

| 장면 | 게임 입력 | 확인할 것 |
|---|---|---|
| great | 좌클릭 3연계, Shift+G | G01과 G25의 반대 방향, G26 종결, G08 이동 중 피격과 종점 연출 구별 |
| spell | 좌클릭 단발, 3연계, 우클릭 | 얇은 청색과 보라색 선의 교차, 각 타의 경사, 단발 1회·연계 4회·우클릭 1회 명중 |
| land | W+R | G24의 접지점과 방사형 충격, 시야 회복. 더미 없는 지형 시험이므로 명중 수는 비워 둔다. |
| heavy | E, 우클릭, R, S+E, W+우클릭, Caps+R, Shift+R, Shift+우클릭 | 회전, 올려베기, 지면, 다방향, 검풍, 고리 안쪽의 빈 공간, 지연 파열, 지반 융기 |
| arcane | Q, E, R, F, A+Q, W+F, Caps+V, Shift+T, X | 단발·연타·모으기, 발차기, 횡이동, 찌르기, 종점 폭발, 회복. 입력별 명중 수는 더미 위치에 따라 다르다. |
| close | F, Shift+T, E 연속 입력 | 발차기는 109cm, Shift+T는 전방 지면 폭심 부근 780cm에 더미를 놓고 E 4연격의 몽타주 순서를 확인한다. arcane과 더미 거리가 달라 전후 비교는 반드시 같은 코스끼리 한다. |
| branches | Shift+Q, D+F, S+우, Shift+F → 좌, S+R, F → 우, E → E → F, Caps+E → 우, Caps+Q → F | 이전 좌클릭 검기를 공유하던 9개 파생기. 각 장면에서 목표 몽타주가 실제 재생돼야 한다. |
| impacts | F, Shift+E → E, T, E → E, Shift+좌, Caps+Q, R | 기본 횡회전과 수직 낙차, 지면 파열과 착지 폭심을 구별한다. |
| air | 점프 후 V·우·좌, Caps+V → R, Shift+T | 공중기와 지면의 시간차, 지면 파열 후 후속기, 폭발 중심을 점검한다. |
| balance | E, Caps+Q, Shift+E, A+E, D+E, Q → 좌클릭 → E | 단독 연격과 Twin1, Phantom, WeaveL/R, Undertow의 공유 검기를 비교한다. 마지막 입력은 콤보 창에 맞춘다. 더미 명중 수와 별개로 각 몽타주가 실제로 재생됐는지 보고서의 sequence를 확인한다. |

고정 60Hz에서 두 프레임마다 PNG 한 장을 저장한다. 원속도 재생은 초당 30장이다. `report.json`의 몽타주 프레임은 60Hz 기준이다. 전후에 같은 입력 목록을 촬영했다면 다음처럼 두 출력 폴더를 비교한다. 카메라, 몽타주 시작 프레임과 순서, 더미 명중 수, 로그에 기록된 접촉 중심과 후보 수가 일치해야 한다. 이 결과만으로 모든 경사나 네트워크 판정을 보증할 수 없다.

비교기가 출력하는 `centre`는 [접촉 처리](../../../Source/Project_JCharacter/Private/Combat/Project_JEffectContact.cpp)에서 후보를 모으는 상자의 중심이다. 명중점이나 빛이 시작되는 좌표와 구분한다. 소켓을 사용하는 공격은 표본 번호, 당시 포즈, 더미가 후보에 들어왔는지와 최종 명중 수를 같이 확인한다. 예를 들어 F의 먼 더미에서 양쪽 모두 0회여도 중심이 달라지면 엄격 비교는 실패로 남기고, 가까운 더미는 별개로 기록한다. Shift+T의 1.15m는 시전자 이동량이고 검수할 지면 폭발은 발동 기준 전방 7.35m다.

~~~powershell
python -B Scripts/Validation/CombatVFXPreview/Compare.py Saved/Review/before/great Saved/Review/great
~~~

### 실제 전투 연출 재생성 범위

[Build-CombatSurfaces.py](../../Authoring/Build-CombatSurfaces.py)를 전용 UE 5.9 전체 편집기의 `-ExecutePythonScript`로 실행하면 현재 장착된 두 전투 스타일의 콤보와 연출 프로필을 읽어 기존 메시와 부모 재질을 갱신한다. 대검은 각 공격의 발동 단계에서 만든 메시를, 스펠블레이드는 활성 프로필에 걸린 검격과 공유 재질을 쓴다. 단일 섹션, 300삼각형 이상 검격의 3단계 LOD, 기존 재질 연결, 전후 프로필의 큐와 몽타주를 검사한다. 연출 프로필, 판정이나 콤보 정의를 설치하는 단계는 없다. 녹화만 할 때는 재생성할 필요가 없다.

재생성 보고서가 필요하면 해당 프로세스에서 `PROJECT_J_HUNT_PACK_REPORT`를 새 디렉터리의 절대 파일 경로로 설정한다. 예를 들어 `run-bake/report.json`에 생성하고 같은 상위 폴더의 `run-spell`에 녹화하면, 장면 시작 전에 저장한 에셋을 다시 열어 대검 형상·LOD 지문과 두 직업의 메시별 삼각형 수, 프로필·큐를 보고서와 비교한다. 성공 기록은 `SURFACE_RELOAD`다. 생성 과정에서 편집기가 겹치면 같은 임시 glTF를 쓸 수 있어 제작기는 잠금 파일을 사용한다. 이전 편집기가 완전히 종료되기 전에 다음 작업을 시작하지 않는다.

- [대검](../../Authoring/GreatswordBursts.py)의 `SURFACES`는 횡베기·직선·이동 경로·검풍·착지·중앙이 빈 고리를 구분한다. 회전 방향은 칼끝의 연속 좌표로 판별하고, 수직에 가까워 불확실할 때는 원래 진행 순서를 유지한다. UV의 V 2~15는 감기는 층, 18~25는 솟는 압력이다. 부피면은 V에 64를 더한 경우에만 구릿빛으로 처리한다. 같은 진행 순서와 이동 코드를 복원한 뒤 색과 농도만 다르게 쓴다.
- [스펠블레이드](../../Authoring/EclipseBrush.py)의 `FANS`는 모션에 따라 선 수, 경사, 폭과 길이를 정한다. 두 번째 접촉은 반대로 교차하고 자체 타격선이 여러 개인 기술은 그 사이의 틈을 보존한다. 접지 소켓을 만드는 U 0~1은 유지한다. 단일 검격의 U 72~79가 기존 보조 띠를 대체하고 U 64~71은 비산에 쓴다. 같은 메시를 쓰는 후속 기술에도 보인다. 새 기술을 등록하기 전에 연출 프로필의 실제 공유 범위와 각 기술의 축을 확인한다.
- 회귀 검사는 [test_combat_surfaces.py](../../Tests/test_combat_surfaces.py)를 사용한다. 검격 장식을 폭발·보호막·이동 연무 전체에 일괄 적용하지 않는다.

## 독립 시연

[제작 순서](../../../Docs/Combat/Authoring/CombatVFXTemplate.md)와 [확대 비교](../../../Docs/Combat/Authoring/SkillVFXBaseline.md)를 먼저 본다. 실시간 스킬 데이터와 분리한 PIE 화면 검사용이다.

## 다른 PC에서 준비하기

[설치 경로와 재색인](../../../Docs/Combat/Authoring/CombatVFXLibrary.md#새-pc와-재색인)을 확인한다. 프로젝트 루트에서 `.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -CheckOnly`를 실행하면 에디터를 열거나 출력 폴더를 만들지 않고 재료 네 개의 존재와 Unreal 패키지 헤더를 확인한다. 실제 로드, 의존성, 월드와 편집기 모듈은 별도 확인이 필요하다.

아래 여섯 시연은 각 장면의 입력·관찰 시점·재료를 고정한 비교 도구다. 새 기술을 이 중 하나에 억지로 끼우지 않는다. 예를 들어 보호막에는 실제 방어 성공과 종료 신호가 필요하다. 현재 시연의 훈련 더미 명중 시각으로 이 사건을 대체할 수 없다. [역할별 선택](../../../Docs/Combat/Authoring/CombatVFXComposition.md#사건별로-고르는-제작-항목)

## 재촬영

전용 UE 5.9 프로세스와 프로젝트의 편집기 모듈, 네 가지 [텍스처](Materials.json), 플레이 가능한 메인 월드가 필요하다. 프로젝트 루트의 PowerShell에서 아래 중 하나를 실행한다. 출력은 새 경로를 지정한다. 프로세스가 종료될 때까지 기다린다.

~~~powershell
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Case reference -OutputDirectory "$env:TEMP\PJ-Skill-Reference"
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Case spell -OutputDirectory "$env:TEMP\PJ-Skill-Cluster"
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Case parallel -OutputDirectory "$env:TEMP\PJ-Skill-Separated"
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Case arc -OutputDirectory "$env:TEMP\PJ-Skill-Arc"
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Case arc-top -OutputDirectory "$env:TEMP\PJ-Skill-ArcTop"
.\Scripts\Validation\CombatVFXPreview\Preview.ps1 -Case land -OutputDirectory "$env:TEMP\PJ-Skill-Landing"
~~~

| Case | 파일과 용도 | 성공 후에도 직접 볼 것 |
|---|---|---|
| reference | [Capture.py](Capture.py)의 update와 [Greatsword.hlsl](Greatsword.hlsl). 선택한 대검 연타와 돌진 | 3회와 1회 명중, 첫 타 초반 접점 시차와 제동 후 가운데 여백 |
| spell / parallel | [Spellblade.py](Spellblade.py)에서 LAYOUT으로 공간 배치를 바꾼다. spell은 사용자가 선호한 원래 교차, parallel은 다발 간격 비교다. LMB 한 번 | 더미 1회 명중, 가는 검격이 상대를 지나갈 때 묶음 사이의 배경, 겹침의 차이 |
| arc / arc-top | 원본의 교차를 유지하며 앞뒤 폭을 좁히고 중앙을 둥글게 다듬은 전방 호를 같은 LMB로 재생한다. 두 번째는 정수리 위 고정 카메라다. | 방출·명중 횟수와 프레임 번호를 맞추고, 위에서 중앙·양끝과 다발의 앞뒤 두께를 확인한 뒤 플레이어 시점에서 높이와 밀도를 본다. |
| land | [Landing.py](Landing.py). 공성 도약 W+R, 표적 없음 | 로그의 Landing valid=1, 최초 지면과 분출 위치, 명중 연출이 없는지 |

[Capture.py](Capture.py)는 기존 [PIE 검사](../Verify-DirectedSkillEffectsPIE.py)의 메인 월드 진입과 종료를 재사용한다. 실제 캐릭터와 입력을 사용하며 기본 카메라는 조종 중인 캐릭터에 둔다. `arc-top`만 조준 방향을 유지한 채 진단용 카메라로 바꾼다. 동시 실행을 피하고 자동 저장 없는 독립 프로세스에서만 사용한다. 기존 파티클·Niagara 표시와 일부 전투 보조 연출을 끄고 로드된 프로필의 cues를 메모리에서 비운다. reference만 스킬 스트로크도 임시 조절한다. 정상 종료와 시연 예외에서 프로필과 스트로크를 복원한다. 세션 전용 머티리얼과 액터를 저장하지 않는다. 실제 조합과 출시 비용은 이 시연으로 확인할 수 없다.

`report.json`의 passed, 입력별 hits와 stats, camera를 먼저 확인하고 `capture-status.txt`에서 방출·접촉을 찾는다. 프로세스 종료 코드가 0이어도 보고서 오류나 프레임 누락은 실패다. `reel`의 PNG는 60Hz 짝수 번호다. 번호순으로 30fps로 재생한다. 프레임 크기는 에디터 설정에 따라 다를 수 있다. `capture.log`에서 원본 명중·착지 로그와 셰이더 오류를 대조한다. 코스를 못 찾거나 바닥이 없으면 지면 반응을 강제로 만들지 않는다.

[Drawing.py](Drawing.py)는 좌표와 그리드를 하나의 표시용 메시로 모은다. [Drawing.hlsl](Drawing.hlsl)은 UV 정수부로 재질 종류와 난수 시드를, 소수부로 결 방향을 읽는다. 투명 합성 순서는 호출 순서의 영향을 받는다. 시간에 따른 동작을 빠르게 검토하는 시안용 코드다. 실제 연결은 [런타임 구조](../../../Docs/Combat/Architecture/CombatVFXArchitecture.md)의 이벤트와 풀 수명에 맞춘다.

## 스펠블레이드와 착지 비교용 그리기 API

파일 하나에 `def draw(fx, t, hit):`를 정의한다. Python 표준 라이브러리만 사용한다. 매 프레임 새로 그린다. 공격 판정 노티파이에서 시작하며 착지형은 발밑 지면이 가까운지도 확인한다. 방출부터 t=0~1.1초, 초당 60회, 출력은 30fps. 좌표는 발동 순간 캐릭터 발밑이 (0,0,0)인 cm 단위 튜플. X 전방, Y 오른쪽, Z 위. 카메라는 뒤 425cm에서 약 15도 내려다본다. hit은 미확인 시 None, 확인하면 (명중 후 경과 초, (x,y,z)). 명중 좌표는 훈련 더미의 원점 위 24cm를 발동 좌표계로 변환한 값이다. 높이를 두 번 더하지 않는다. 이 사례에서 동작 자체는 빗나가도 보이고 명중 강조는 확인 후에만 쓴다. 접촉을 조건으로 일어나는 폭발이나 지속 상태에 이 실행 시간과 명중 좌표를 그대로 사용하지 않는다.

- `fx.strip(rows, mode, seed=0.)` 사각 그리드의 행 목록. 진행 방향으로 2행 이상, 각 행에 폭 방향 정점 2개 이상 같은 열 수. 정점은 `((x,y,z),u,v,(r,g,b),opacity)`다. u는 진행 0~1, v는 폭 0~1. RGB 선형 HDR 각 0~10, opacity 0~1, seed 0~1. 양면 일반 투명 합성. 배경이 비치는 중간톤과 좁은 고광부를 구분한다.
- `fx.card(center,half_axis_u,half_axis_v,color,opacity,mode='soft',seed=0.)` 중심과 두 반축 벡터, 색상은 각각 길이 3의 튜플. 카메라 자동 정렬 없음. `fx.tri(a,b,c,color,opacity)`는 단색 삼각형.
- mode는 soft(방사형 감쇠), dust(가장자리가 풀리는 불규칙 연무), body(폭 양끝이 녹는 붓결과 밝은 속결), thread(가늘고 양끝 가늘어지는 중심선), flat(그대로) 중 하나. body와 thread는 완전한 폭을 위해 v=0.5 열도 넣는다.
- `fx.ground(x,y)`는 주변 실제 지표를 찾으면 발밑 기준 상대 z, 실패하면 None. 고정된 소수의 발생점만 조회한다. 발생점별 난수는 시간과 독립시킨다. 무작위 노이즈가 선의 축을 바꾸지 않게 한다. 종료 시 형상이 남지 않게 한다.
