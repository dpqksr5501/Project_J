# 스킬 VFX 기본 템플릿 · 독립 시연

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
