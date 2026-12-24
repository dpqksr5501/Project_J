# 칼리스타 스펠블레이드 제작과 검증

2026-12-20 기준. 캐릭터·갑옷·장검과 직업 전용 동작을 교체했다. 기존 스킬의 입력, 피해, 이동 축, 장거리 이동, 선입력과 카메라 연출을 유지한다. 다음 작업자는 [실행 경로](Spellblade_Skill_Handoff.md), [전투 세트](Spellblade_CombatKit.md), [콤보표](../../Combat/Authoring/SpellbladeChainGuide.md)를 함께 본다.

## 어디서 무엇을 실행하나

공용 이동, 직업 레이어와 무기별 시퀀스의 위치는 [애니메이션 폴더와 실제 재생 경로](Animation_Package_Ownership.md)를 본다. 같은 역할의 장검 제작 원형과 `Arts` 파생본은 콤보 노드가 선택한 전체 패키지 경로로 구분한다.

| 역할 | 실제 연결 |
| --- | --- |
| 플레이어 | `BP_Player_Master → BP_Spellblade`. `CharacterMesh0` 하나가 `/Game/Characters/Spellblade/Meshes/SK_Spellblade_Leader`를 그린다. |
| 외형과 골격 | Fab에서 취득한 Ida Faber의 Calista UE5 01, 전용 `SK_Spellblade_Character` 151본. 보이는 갑옷과 망토도 같은 메시다. 기본 속옷과 피부, 방어구 다섯 부위와 교체용 반망토는 [장비·가방 제작 지침](../../Gameplay/Authoring/ModularCharacterEquipmentGuide.md)을 따른다. 재질·텍스처의 런타임 의존성은 `/Game/IdaFaber` 아래 67개다. |
| 이동 | `ABP_Player_Master`의 Pose History, Chooser와 기존 Motion Matching 데이터베이스를 사용한다. 전투 레이어는 `ABP_Spellblade`, 최종 후처리는 `ABP_Spellblade_Body`다. |
| 전투 | `DA_Spellblade_Equip → DA_CombatStyle_Spellblade_Longblade`. 콤보 그래프·추가 능력과 연출 프로필이 실행 대상을 정한다. |
| 무기 | `BP_Spellblade_Weapon`에 [프로젝트 제작 검·검집·장식](../../../SourceArt/Weapons/Calista/README.md)을 장착한다. 8본 무기와 몸체는 별개다. |
| 기록 | [동작별 출처표](Data/SpellbladeCombatKit/MotionProvenance.json)는 프로젝트 경로, 역할, 원본, 선택적 보조 동작과 베이크 입력의 SHA-256을 담는다. 검끝 표본을 사용하는 공격에는 몽타주 기준의 리본 시작·종료 시각도 기록한다. [외부 에셋 관리](../../../THIRD_PARTY_ASSETS.md)도 확인한다. |

한 캐릭터에 두 번째 보이지 않는 몸체나 매 프레임 리타깃을 추가하지 않는다. 다른 직업의 모듈 장비, 직접 포즈를 지원하지 않는 외형, 원격 표시 단계와 서버 전투 포즈 경로는 별개다. 일체형 몸체도 기존 표시 예산에 참여하며, 장비가 없다는 이유로 원격 애니메이션 예산을 우회하지 않는다. 권위 이동은 Mover, 공격과 선입력은 GAS·콤보 그래프, 손·발·머리·망토의 화면 보정은 로컬 표현 계층이 맡는다.

## 전투 대기와 움직임

몸통이 숙여 보일 때 전투 동작 원본만 보면 잘못된 관절을 수정할 수 있다. 발도 후 서 있는 캐릭터의 실제 재생 기록에서 공용 `M_Neutral_Stand_Idle_Loop`과 간헐적인 Idle Break를 확인했다. 첫 측면 검사에서는 골반이 두 발목의 앞뒤 중간에 가까웠지만 가슴과 머리가 각각 약 4cm와 7.4cm 앞에 있었다.

- **다리와 몸통의 기본 동작**은 `ABP_Player_Master`가 선택한다. 공용 서기, 골반·다리, 발 고정, 이동 거리와 속도는 직업의 대기 자세를 위해 바꾸지 않는다.
- **몸통의 대기 자세**는 `ABP_Spellblade.CombatUpperBody`에서 입력 포즈에 `AS_Spellblade_ReadyPosture`의 로컬 회전을 더한다. `spine_01·02·03`으로 숙임을 나누고 `neck_01`에서 시선을 맞춘다. 이동과 호흡, 상체 비틀림은 남는다. 기존 `GraphCombatSpeed`와 `BS_Spellblade_Longblade`가 쓰는 0~500cm/s 축에서 영향이 1에서 0으로 줄어든다. 별도 타이머나 서버 상태를 두지 않는다.
- **팔과 검**은 같은 레이어에서 양 쇄골부터 기존 Blend Space를 사용한다. `Ready`에서 오른손이 잡는 위치를 가슴 좌표와 팔 길이로 정하고 실제 손잡이 위치에 맞춰 제작 단계에서 왼손 위치와 팔꿈치 굽힘을 계산한다. `Forward`의 달리는 팔 자세와 방어 동작은 유지한다. [그립 기준](../../../Scripts/Authoring/CalistaGrip.py)의 `READY_GRIP_REACH`와 [트랙 제작](../../../Scripts/Authoring/Bake-CalistaMotions.py)을 함께 본다.
- **재제작**은 [직업 레이어 제작 코드](../../../Source/Project_JCharacterEditor/Private/Authoring/Project_JSpellbladeStance.inl)의 `ReadyPosture`와 `BindReadyPosture`가 맡는다. UE 5.9 명령줄에서 `-run=Project_JSpellbladePolish -ApplyGuardLayer`로 제작하고 새 프로세스에서 `-VerifyGuardLayer`로 확인한다. 보정 포즈는 Blend Space 옆에 저장하며 장검 시퀀스 193개와 별도로 공용 서기 기준, 역할과 데이터 모델 지문을 대조한다. 새로운 체형은 같은 수치를 복사하기 전에 옆모습·지지발·검을 쥔 양손·이동 개시를 비교한다.

## 발도와 공격 연결

- **Tab 장비 전환** [발도·납도 제작기](../../../Scripts/Authoring/CalistaWeaponTransition.py)는 무기 부착 시점과 실제 전투 대기의 가슴·검 손잡이 좌표를 기준으로 양팔을 맞춘다. 왼손은 손잡이가 몸 앞으로 온 다음에 따라간다. 상체 전환에 쓰는 네 시퀀스에 키를 저장한다. 하체 모션 매칭과 기존 공격 후 자세 복귀는 유지한다.
- **동작 재사용** 장착 공격 시퀀스 138개에서 주 동작 원본은 85개다. 노드 137개 가운데 4연타의 복귀 구간이 별도 시퀀스를 쓴다. 같은 원본이라도 각 타격 시점, 손잡이·칼끝의 방향, 전후 연계와 사용 슬롯을 따로 확인한다. [호환 골격 변환](../../../Scripts/Authoring/CalistaCompatibleTracks.py)에서 대상 기준 자세를 한 번만 적용한다.
- **연계 베이크** [전환 보정](../../../Scripts/Authoring/CalistaComboFit.py)은 실제 장착 그래프 877개 입력 연결에서 같은 두 몽타주와 시간 구간을 묶어 전신 전환 793개와 대기 출발 56개를 계산한다. 전환 가능 시간 안에서 두 몽타주를 각자의 재생률로 진행시킨다. 골반과 오른팔의 준비·마무리 구간에만 보정량을 나누고, 왼손과 IK 키를 마지막에 맞춘다. 별도 상체·공중 슬롯에는 전신 규칙을 적용하지 않는다.
- **저장 전 점검** 보정에 쓴 7개 시작 시점과 21개 위상보다 촘촘한 11×25 조합으로 다시 확인한다. 평지에서 칼끝이 바닥 아래이거나 블렌드 중간에서 관절 회전 방향이 뒤집히면 저장을 중단한다. 233,475개 자세 표본의 최저 높이는 약 3.12 cm였다. 무기 길이, 캐릭터 비율 또는 슬롯을 바꾸면 새 기준으로 검사한다. 이 검사는 지형, 이동 애니메이션과 압축까지 적용한 플레이 검수와 함께 쓴다.
- **실제 화면** Q → Shift+F에서 연계 중 한 프레임의 골반 회전 최댓값이 약 174°에서 6.3°로 줄었다. E 연타 마지막 동작의 칼끝 최저점은 메시 기준 약 −27 cm에서 +12 cm가 됐다. 검이 어깨에서 멈추는지, 수평 베기와 수직 베기의 검기가 일치하는지, 발도 중 재입력과 피격 취소도 따로 본다. 이 작업은 편집기 제작 단계에서 끝난다. 게임 중 보정 계산, 복제 필드나 RPC가 추가되지 않는다.

## 지지발과 준비 동작

- 이번에 검사한 공격 몽타주 137개 중 133개는 루트 모션이 켜진 시퀀스를 하나 이상 포함한다. `Kick`과 `Focus`·`Haste`·`Mend`는 예외다. 이 값은 원본 이동을 그대로 쓰는 공격의 수를 뜻하지 않는다. 실제 거리를 확인할 때는 시퀀스의 루트 키, 몽타주의 사용 구간, 공격 정의의 이동 정책과 Mover의 캡슐 이동을 함께 본다.
- [지지발 제작](../../../Scripts/Authoring/CalistaFootwork.py)의 `SEQUENCE_TRAVEL`을 루트 키 생성과 발 위치 계산이 공유한다. 좌클릭은 42·53·38cm를 전진한다. 둘째 타와 셋째 타의 첫 발 위치는 직전 착지점에서 그 타의 전진량을 뺀 좌표다. E 연타의 파일명 `Direct_Light01..03`과 좌클릭의 `Direct_BasicCut01..03Ground`를 구분한다.
- 지지발 보정은 공격 20개, 시퀀스 21개에 적용한다. `Flurry_4`는 이동과 복귀를 따로 저장한다. `CONTACTS`의 좌표는 동작 시작점 기준 앞·오른쪽 거리(cm), 누적 발끝 각도(도), 뒤꿈치 들림(cm)이다. 앞꿈치를 유지하는 회전과 발을 옮기는 스텝을 나눠 적는다. 베이크할 때 루트 이동이 반영된 허벅지 위치에서 무릎과 발목을 풀고 마지막에 IK 본을 맞춘다. 독립 F는 Combat Master Bundle의 `AS_HK_Kick1`을 사용한다. 왼쪽 다리는 첫 타격에 맞춰 앞꿈치를 먼저 디디고 뒤꿈치로 방향을 맞춘다. 타격 소켓인 오른쪽 `ball_r`은 원본을 따른다. `F → 우클릭`의 후속 `KickMoon`은 별도의 검 공격이다.
- Q → 좌클릭, W+F, Shift+F → G, Caps+G, V → D+F → 우클릭의 원본 선택을 바꿨다. E 3타와 Shift+T는 [준비 구간 보정](../../../Scripts/Authoring/CalistaMotionTiming.py)의 `lead_from`으로 진입 자세만 바꾼다. 기존 보간 곡선의 시작점을 바꾸면 이후 타격 중의 접선까지 달라질 수 있다. 새 진입값은 첫 근접 판정 두 샘플 전에 원래 시간 곡선에 합류하며 역재생 구간이 생기면 제작에 실패한다.
- 실제 자세 복귀는 [공통 회복 노드](../Architecture/Post_Attack_Biomechanical_Recovery.md)가 맡는다. 이동기 거리나 콤보 입력 시간은 이 제작 정보로 조정하지 않는다. 공격 판정은 저장본 재검사에서 소켓과 구간, 키 시간, 칼끝 위치·방향을 함께 비교한다. 소켓에서 먼 다리만 변경해도 시퀀스 버전이 달라질 수 있다. `stale melee window`가 나오면 기존 궤적 제작기로 관련 데이터를 다시 생성하고 `-KitCheck`와 실제 궤적 대조를 반복한다.

### 장화와 맨발의 접지

`BP_Spellblade`의 메시 상대 Z는 -98cm다. 평지에서 캡슐 반높이 96cm와 Mover의 바닥 간격 약 2cm를 합치면 메시 원점이 지면에 온다. 부모 BP와 다른 직업에 이 값을 일괄 적용하지 않는다. 메시 전체를 올리면 기존 발 배치가 다시 지면을 찾으므로 장화의 두께는 최종 포즈에서 따로 처리한다.

`SK_Spellblade_Leader`에 `UProject_JFootContactData`를 저장한다. [CalistaSoles.py](../../../Scripts/Authoring/CalistaSoles.py)가 LOD0에서 Boots와 SkinFeet의 발별 최저점 위 0.7cm까지의 스킨 정점을 수집한다. 현 메시에서 한 발당 장화 37개, 맨발 123개다. 의상 재구성 시 자동 생성하며, 기존 메시의 가중치나 바인드만 바꿨다면 `Build-CalistaOutfit.py`에 `-ApplyCalistaOutfit -RebakeCalistaSoles`를 함께 준다. 의상 제작 단계 전체가 저장되므로 변경 대상을 확인한다.

장비의 가림 처리는 모든 LOD에 동일하게 적용된다. 기존 FootClearance 노드는 LOD0에서 표시 중인 슬롯만 사용하고 슬롯 미지정 데이터는 기존처럼 메시 전체에 적용한다. 슬롯마다 지면 검사를 더 하거나 네트워크로 보정값을 보내지 않는다. 검수할 때 비전투 대기, 발도, 공격과 복귀, 장화 해제 순으로 앞코와 굽을 낮은 카메라에서 확인한다. `inspect_foot_clearance`의 요청량과 적용량 비교는 한도 초과를 찾기 위한 검사다. 경사면이나 계단 모서리는 별도 화면 확인이 필요하다.

## 바인드와 최적화

- 원본에서 양팔과 손가락의 회전축을 맞추고 기존 149개 본의 바인드 위치를 검증했다. `center_of_mass`와 `interaction`을 보완했다. 공용 마네킹 골격은 변경하지 않는다.
- 손톱에 겹쳐 있던 같은 방향 삼각형 1,288개만 통합본에서 제거했다. 모서리 정점, 노멀, UV와 스킨을 무시한 위치 기반 일괄 용접은 금지한다. 이후 기본 의상과 가려졌던 피부를 추가한 최종 LOD0는 렌더 정점 50,580개, 모프 60개다.
- 머리 20본과 망토 10본은 후처리의 개별 RigidBody 경로를 사용한다. 망토에는 다리 충돌을 반영했다. 같은 영역의 표면 천 시뮬레이션이 이중으로 움직이지 않게 했다. [보조 움직임](Secondary_Motion_Authoring.md)과 [LOD 기준](Mesh_LOD_Authoring.md)을 참조한다.

| 몸체 | 전체 삼각형 | 갑옷 착용 | 방어구 해제 | 전체 섹션 | 중복 면 | 위치 기준 비다양체 모서리 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| LOD0 | 86,121 | 70,999 | 55,868 | 22 | 0 | 0 |
| LOD1 | 45,212 | 36,900 | 24,366 | 22 | 0 | 0 |
| LOD2 | 19,204 | 15,908 | 9,201 | 22 | 0 | 0 |
| LOD3 | 9,731 | 7,848 | 4,728 | 21 | 0 | 2 |

갑옷 착용·해제 열은 본체의 해당 재질 표시 상태에 따른 삼각형 수다. 별도 무기와 잔상은 제외했다. UE 5.9 Geometry Script 렌더 데이터에서 같은 위치의 중복 면과 퇴화 삼각형은 네 단계 모두 0개였다. LOD3의 마지막 열 두 건은 `MAT_CALISTA_LEGS`의 허리 장식 부근에서 서로 다른 면의 모서리가 같은 위치로 축소된 경우다. 인덱스 공유로 생긴 비다양체 모서리와 구분하며 의상 끝단을 강제로 합치지 않았다. LOD2·3은 모프를 평가하지 않는다.

## 제작 순서

구매 원본과 내보낸 샘플은 허가된 비공개 작업 공간에 둔다. 아래 `Scripts` 경로는 저장소 루트 기준이다. UE Python 단계는 에디터가 닫힌 상태에서 UE 5.9 `UnrealEditor-Cmd.exe`에 프로젝트와 `-run=pythonscript -script=<스크립트 절대 경로>`를 전달한다. 소스 모션을 읽을 때는 해당 라이브러리 프로젝트의 엔진을 사용한다. 일반 Python 단계에는 NumPy와 SciPy가 필요하다. 기존 통합본의 동작만 바꿀 때는 몸체나 무기를 다시 가져오지 않는다.

1. **공급 패키지에서 처음 만들 때** 구매한 `Uproject.zip`의 UE5 콘텐츠를 별도 `Saved/CalistaStage` 프로젝트에서 연다. [Stage-CalistaBody](../../../Scripts/Authoring/Stage-CalistaBody.py)가 `SK_CALISTA_01`과 `SKEL_UE5_F`를 중립 경로에 준비한다. 같은 원본의 기준 골격과 2단계의 기준 포즈를 사용해 일반 Python으로 [CalistaBind](../../../Scripts/Authoring/CalistaBind.py)를 실행한다. 다시 Stage에 `-ApplyCalistaBind`를 준다. 라이브 경로에 공급사의 데모 프로젝트 전체를 풀지 않는다.
2. **동작 원본** [Export-CalistaMotionSources](../../../Scripts/Authoring/Export-CalistaMotionSources.py)는 라이브러리의 Combat Master Combat Anims Bundle에서 UE5 Manny 애니메이션만 읽는다. `PROJECT_J_MOTION_EXPORT`는 이 프로젝트의 `Saved/CalistaMotionSources` 절대 경로다. 이번 추출은 UE 5.8의 별도 프로젝트에서 진행했다. 라이브러리에서 149개를 비교했다. 제작 입력으로 남긴 100개 가운데 97개가 주 동작 또는 보조 자세에 쓰인다. 공급사 프로젝트의 GameFeatureData 설정 오류 2건으로 추출 프로세스의 종료 코드는 1이었으며 저장된 샘플 149개의 본 계층과 프레임 길이, 이전 71개의 바이트 일치를 별도로 확인했다. 공급사의 별도 프로젝트 시작 오류와 샘플 누락을 구분하고 `index.json` 및 전체 샘플의 본·프레임을 확인한다.
3. **몸체 배치** 처음 연결하거나 구매본 버전을 바꿀 때만 통합본의 메시·골격과 도달 가능한 구매 재질 의존성을 옮긴다. 프로젝트에서 [Prepare-CalistaBody](../../../Scripts/Authoring/Prepare-CalistaBody.py), [무기 임포트](../../../Scripts/Authoring/CalistaWeaponImport.py), [Fit-CalistaGrip](../../../Scripts/Authoring/Fit-CalistaGrip.py) 순으로 검사한다. 기존 무기 검사에는 `-CalistaWeaponVerify`를 쓴다. [Refresh-CalistaRigs](../../../Scripts/Authoring/Refresh-CalistaRigs.py)는 먼저 읽기 전용으로 실행해 계약값을 기록한다. 실제 골격 갱신 때만 `-ApplyCalistaRigs`로 저장하고 새 프로세스에서 `-VerifyCalistaRigs -CalistaRigContract=<기존 값>`으로 확인한다. 칼리스타 전용 리타깃 리그 두 개만 갱신한다. 공용 `IK_Player_Contact`의 미리보기 메시는 Manny로 유지하고 [접촉 검사](../../../Scripts/Validation/Verify-PlayerContact.py)를 함께 실행한다.
4. **장비와 가방** 기본형을 새로 만들었을 때만 일반 Python에서 `python Scripts/Authoring/Stage-CalistaOutfit.py "<구매한 Uproject.zip>" --stage`로 누락된 제작 원본을 준비한다. [준비 도구](../../../Scripts/Authoring/Stage-CalistaOutfit.py)의 영수증은 이번에 새로 푼 파일과 SHA-256만 기록한다. [Build-CalistaOutfit](../../../Scripts/Authoring/Build-CalistaOutfit.py)을 먼저 저장 없이 실행하고 `-ApplyCalistaOutfit`으로 구역, LOD, 망토 조건과 기본 장비를 설치한다. 이미 분리한 메시에는 면을 덧붙이지 않는다. 기본형을 다시 만들지 않았다면 재검사에 공급사의 분리 메시가 필요 없다.
5. **아이콘** [Render-CalistaIcons](../../../Scripts/Authoring/Render-CalistaIcons.py)는 실제 렌더러가 필요하다. `UnrealEditor.exe`에 프로젝트와 `-RenderOffscreen -ExecutePythonScript=<스크립트 절대 경로> -ApplyCalistaIcons`를 전달한다. 저장 전에는 마지막 옵션을 빼고 미리 본다. 별도 언리얼 프로세스에서 Build-CalistaOutfit에 `-VerifyCalistaOutfit -VerifyCalistaIcons`를 전달해 BP 기본값과 무기·갑옷 7개의 소프트 참조를 재확인한다. 검증 후 공급사 제작용 메시를 치울 때는 영수증과 현재 해시가 일치하고 묶음 외부의 실제 참조가 없는지 먼저 검사한다. 기본 의상 재질과 텍스처는 계속 사용한다.
6. **동작 재제작** [Capture-CalistaContract](../../../Scripts/Authoring/Capture-CalistaContract.py)로 현재 길이·샘플 수·루트 설정·노티파이·몽타주 구간과 진입 블렌드, 노드별 재생률·유효한 연계 시간, 두 골격의 기준 자세를 수집한다. 전이 또는 슬롯을 바꿨으면 예전 캡처를 재사용하지 않는다. `Saved/CalistaStudy.json`과 `CalistaFitted.json`은 매 실행마다 갱신되므로 비교 전 기준을 별도로 남긴다. `python Scripts/Authoring/Bake-CalistaMotions.py`가 `Saved/CalistaTracks`에 89개 트랙의 데이터를 만든다. [모션 선택](../../../Scripts/Authoring/CalistaMotionPlan.py), [동작 위상](../../../Scripts/Authoring/CalistaMotionTiming.py), [손·검 기준](../../../Scripts/Authoring/CalistaGrip.py)을 변경 이유에 따라 따로 조정한다.
7. **저장** [Install-CalistaMotions](../../../Scripts/Authoring/Install-CalistaMotions.py)로 동작을 설치한다. `-ReinstallCalista`는 입력과 저장 상태가 어긋났을 때만 쓴다. 발도·납도·전투 대기·가드·이동·공격을 포함한 193개 시퀀스 중 155개는 전용 골격, 38개는 호환 마네킹 골격이다. `python Scripts/Authoring/Bake-CalistaMotions.py --write-provenance`로 기존 베이크의 출처표를 갱신한다. [검선 제작](../../Combat/Authoring/CombatEffectScalability.md#검을-휘둘렀을-때와-검으로-공격했을-때)에서 설명하는 `-RefreshStrikeCues`로 해당 몽타주의 리본을 맞춘다. 해시는 베이크한 로컬 트랙을 식별하며 권리 증명이나 런타임 포즈 비교를 대신하지 않는다.
8. **판정** [CalistaTraceSockets](../../../Scripts/Authoring/CalistaTraceSockets.py)에서 손잡이와 칼끝, 발차기 지점을 확인하고 [타격 궤적](Spellblade_CombatKit.md#근접-타격-궤적-베이크)을 다시 베이크하고 검기와 접촉 위치를 함께 맞춘다. 새 에디터의 `-KitCheck`, [출처·참조 감사](../../../Scripts/Validation/Audit-SpellbladeSources.py), 별도 Data Validation을 거친다. 소켓 목록만 달라져도 검증값이 바뀔 수 있다.
9. **교체 마감** 활성 직업과 다른 직업의 참조, 소프트 참조, 프로젝트 설정, 제작용 복사 원본, LOD 검토 맵과 테스트를 확인한다. 의존성 검증 뒤 이전 전용 패키지 137개와 이전 제작 파일을 정리했다. 첫 배치에서 구매 패키지의 불필요한 사본 196개를 제외했다. 장비 구역을 만들 때 다시 필요한 제작용 메시·골격·물리 에셋 72개는 해시와 묶음 외부 참조를 별도로 검증한 뒤 작업 트리에서 정리했다. 대응하는 과거 버전은 Git 이력에 남아 있다.

배포 직전에는 편집 가능한 유료 패키지의 공유 범위와 공모전 제출 형식을 다시 확인한다. 공개 저장소로 자동 게시하거나 원본 압축 파일을 동봉하지 않는다. 변경된 기존 경로는 Git이 이미 추적하므로 `.gitignore` 하나에 의존할 수 없다.

## 시퀀스를 저장한 뒤

[출처·참조 감사](../../../Scripts/Validation/Audit-SpellbladeSources.py)를 별도 UE 5.9 프로세스에서 `-run=pythonscript -script=<스크립트 절대 경로> -VerifyBakedKeys`로 실행한다. `Saved/CalistaTracks`가 있어야 한다. 로컬 제작 입력이 없는 환경에서는 마지막 옵션을 빼고 출처·패키지·참조만 검증한다.

- `Saved/CalistaAuditAfter.json`에서 `verifiedSequences`가 `sequences`와 같은지, `errors`가 비어 있는지 확인한다. 기록한 입력 해시, 시퀀스 경로와 본 목록·프레임 수, 루트 이동을 포함한 각 로컬 키의 위치·회전·스케일을 대조한다. 별도 제작 포즈 `ReadyPosture`에는 전용 검사를 쓴다.
- 이번 재검사에서 193개 시퀀스 31,835프레임 × 89본, 총 2,833,315개 변환을 읽었다. 회전 차이가 기본 기준을 넘은 96개 키 중 95개는 UE의 성분별 동등 조건을 만족하고 기준 자세와 일치했다. 나머지 1개는 ±90° 부근에서 회전자를 거쳐 다시 만든 값과 일치했다. 최대 원본 회전 차이는 0.052° 이내였다. 이 두 결과를 재현할 수 없는 차이는 오류로 기록한다.
- 새로 계산한 193개 트랙의 해시는 전부 출처표와 일치했다. 감사 범위는 파일 695개, 동작·보정 출처 태그 194개, 공급사 의존성 67개다. 게임에서 압축·리타깃·레이어가 적용된 결과는 아래 플레이 검사로 구분해 확인한다.

## 플레이 화면 검수와 녹화

일상 검수에는 필요한 장면의 스크린샷과 로컬 입력·몽타주 기록을 쓴다. 사용자가 녹화를 요청한 경우에만 영상을 만든다. 고해상도 스크린샷의 추가 렌더가 타격 프레임 검사에 간섭할 수 있으므로 입력 검사와 분리한다.

이번 UE 5.9 환경에서 매 프레임 `shot`으로 찍은 3,441장 중 12장에 편집 뷰가 섞였다. 별도 에디터 세션에서 `-EnablePlugins=MediaIOFramework`를 적용하고, 플레이어가 준비된 **1인 PIE**의 활성 게임 뷰포트에 `FileMediaOutput`과 `capture_active_scene_viewport`를 연결했다. 1920×1080, 고정 60 Hz, 원본 뷰포트 크기 조정과 프레임 누락 방지 설정으로 다시 찍었다. 동시 접속 판정 검사는 별도 프로세스에서 실행한다.

프레임 번호와 키를 누른 시점을 기록한다. 선입력이 있어 다음 몽타주 시작 시점과 다를 수 있다. 자막은 입력 순서만 표시한다. 촬영 종료 시 대기 중인 프레임을 모두 저장하고, 원본 프레임 수·타임스탬프·에디터 화면 혼입을 검사하고, 완성본을 끝까지 디코딩한다. 이전 검수 영상 교체는 사용자가 지정한 대상만 처리한다.

## 플레이 검증과 해석

- **팀 작업본 확인** Git LFS가 설치된 환경에서 `git lfs pull` 후 [출처 감사](../../../Scripts/Validation/Audit-SpellbladeSources.py)를 UE Python으로 실행한다. `/Game/IdaFaber` 의존성은 67개다. 로컬 제작 트랙까지 갖춘 환경에서만 `-VerifyBakedKeys`를 추가한다. 이번 확인에서 시퀀스 193개, 31,835프레임, 변환 2,833,315개를 대조했고 감사 오류는 없었다. 플레이에는 `Saved/CalistaTracks`가 필요하지 않다.
- **접지와 녹화** 평지에서 장화 착용, 전투 전환, 좌클릭 공격, 복귀와 맨발 표시를 확인했다. 470프레임에서 양발의 보정 요청이 10cm를 넘지 않았다. 별도 오프스크린 콤보 촬영에서 14개 경로의 55회 입력이 일치했지만, 원본 중 15프레임에는 배경만 보였다. 편집본에서는 제외했다. 재검사 시 편집 전 프레임과 플레이어 카메라를 대조한다. 일반 플레이 재현 및 원인은 미확정이다.

- **의상** [장비 PIE 검사](../../../Scripts/Validation/Verify-CalistaEquipmentPIE.py)는 리슨 서버, 소유자, 관찰자의 세 시점에서 확인한다. `PktLag=65`, `PktLoss=2`에서 최초 지급·망토 교체·오래된 요청 거절과 복구를 포함한 37단계를 통과했다. 방어구 다섯 부위의 모든 착용 조합 32개와 실제 반망토를 확인했다. 다른 캐릭터가 비공개 가방을 받지 않고 같은 외형을 표시하는지, 인스턴스 ID 7개가 유지되는지도 검사한다.
- **마을 첫걸음** `L_MainWorld` 최초 입장에서는 플레이어를 생성한 뒤 출발점의 Landscape 셀이 활성화됐다. 정지 중 캡슐 밑면과 지면 사이가 34.02cm였다가 첫 전진 시 한 프레임에 31.87cm 내려가며 망토가 위로 뒤집혔다. 같은 위치에서 로딩 후 생성한 실험은 지면을 찾았지만 최초 입장 문제를 해결하지 못해 생성 시 탐색 코드는 제거했다. [메인 월드 시작점](../../World/World_Map_Authoring_and_Replacement.md#처음-입장하는-지상-캐릭터)의 저장 높이를 수정한 뒤 새 세션에서 간격은 2.02cm였다. 정지 14프레임과 전진 32프레임을 포함한 비교에서 한 프레임의 최대 수직 변화는 캡슐 31.87→0.41cm, 메시 기준 골반 31.25→1.96cm였다. 60Hz에서 같은 방향으로 첫 이동을 비교했다. 망토 물리와 네트워크 이동 설정은 그대로다.
- **이동과 자세 전환** [이동 검사](../../../Scripts/Validation/Verify-CalistaLocomotionPIE.py)를 `-UseFixedTimeStep -FPS=30`, 60, 120으로 따로 실행하고 `PROJECT_J_HUNT_PACK_REPORT`에 각 결과 경로를 준다. 전투·비전투 이동과 방향 전환, 점프·착지, 3타 후 복귀 등 21개 조건이 세 실행에서 모두 성립했고 기록 누락은 없었다. 전투 대기 몸통 기울기는 2.11~2.12도, 그립 오차는 기록 정밀도에서 0cm였다. 60·120Hz는 통과, 30Hz는 오른손 6구간이 경고로 남아 원본 판정이 실패다.
- **경고 판독** [구간 비교](../../../Scripts/Validation/Compare-CalistaLocomotion.py)에 30·60·120Hz JSON 순서로 경로를 준다. 최초 비교는 5구간만 연속성을 재확인했다. 0.65초의 점프 전 전진 입력을 30Hz에서는 20프레임인 약 0.667초 동안 유지했다. 60·120Hz만 `-CalistaCompare30Hz`를 추가해 30Hz 단위의 입력 길이로 다시 기록한 뒤 원래 30Hz 기록과 대조하면 6구간 모두 중간 위치가 같은 방향으로 이어진다. 검사 한계나 게임 동작을 바꾸지 않는다. 이 검사는 해당 구간의 위치 불연속을 구별하며 모든 전환에서 떨림이 없다는 보장은 하지 않는다.
- **표시 거리** [몸체 검사](../../../Scripts/Validation/Validate-SpellbladeBodyLOD.py)에서 `PROJECT_J_BODY_LOD_REPORT`는 `Saved/Validation` 아래의 새 JSON 경로, `PROJECT_J_BODY_LOD_UAF_MODE`는 0 또는 3이다. 각각 3,900프레임 동안 LOD 0→1→2→3→0, 이동·발도·납도를 통과했다. 납도 시에는 부착 위치, 발도 후에는 장검의 `WeaponGrip_R_Aligned`와 `PalmGrip_R`를 비교한다. 캐릭터 손 본 원점과 무기 액터 원점 사이의 그립 오프셋은 오차에서 제외한다.
- **연계와 권위** [실제 키 입력 검사](../../../Scripts/Validation/Verify-SpellbladeBranchesPIE.py)에 `-Cardinal -ComboNet -ComboLag=65 -ComboLoss=2`를 줬다. `CalistaWornBranches`에서 28개 경로와 서버 몽타주 88회가 모두 맞았다. 이번 검증은 [직업 그래프](Spellblade_CombatKit.md)의 137개 노드, 877개 연결 중 대표 경로를 재생했다. 자동화 검사의 경로 수와 전체 조합 수를 구분한다.
- **지면 판정** [방향성 연출 검사](../../../Scripts/Validation/Verify-DirectedSkillEffectsPIE.py)의 메인 월드 첫 경로는 누적 이동으로 출발점에서 약 31.8m 떨어진 건물 벽에 닿았다. 공중 약공격의 이펙트는 이미 로드된 상태였지만 지면까지의 경로가 같은 건물에 막혀 `No ground contact`가 기록됐다. 열린 지면에서는 동일한 공격이 재생됐다. 메인 월드의 독립된 시나리오는 첫 위치와 시점에서 각각 시작한다. 한 시나리오 내부의 이동과 연계, 서버의 가림 판정은 그대로 사용한다. 지면이 없을 때 생성 위치를 시전자로 대체하지 않는다. 새 세션의 `CalistaVillageCues`에서는 같은 시작점에서 공격 이펙트 9종과 이동 중 버프 3종을 통과했다. X·C·Z의 유지 시간은 각 6초였다. 이동 전후 부착 거리의 차이는 세 경우 모두 기록 정밀도에서 0cm였다.
- **발도와 연계 개편 후** 파이썬 검사 240개, UE 5.9 이동·자세 검사 1,782프레임에서 21개 항목과 정지·이동 복귀 4개 조건이 통과했다. 점프 이륙의 캡슐과 루트 간격 변화 한 건은 검토 대상으로 남았으며 다음 프레임에 되돌아가는 현상은 없었다. 두 플레이어 PIE에서 `PktLag=65`, `PktLoss=2`로 28개 입력 경로와 이동 판정 8개 배치를 확인했다. 877개 전이 각각을 네트워크로 실행한 결과나 200인 부하 측정으로 해석하지 않는다.
- **최초 교체 시점의 점검** UE 5.9 에디터 빌드와 직업·전투·장비·UI·저장·애니메이션 관련 자동 검사 79개, `Scripts/Tests`의 파이썬 검사 207개가 통과했다. 의존성 감사에서는 대상 파일 699개, 동작·보정 198개의 출처 태그와 공급사 의존성 67개를 확인했고 오류는 0건이었다. 감사 범위는 스펠블레이드 교체분이다.
- **지지발·복귀 보정 후** 137개 장착 공격의 저장본을 보정 전과 대조했다. 근접 판정 키 2,004개의 소켓과 구간, 표본 시점은 모두 같았다. 위치 오차와 무기 길이를 곱한 방향 벡터 차이는 각각 0.001cm 이하였다. `Kick`·`ShortDash`·`Twin2`의 연출 큐를 추가했고 `WeaveR`의 시각 효과 접점은 재제작으로 소폭 달라졌다. [전투 효과 제작 기준](../../Combat/Authoring/CombatEffectScalability.md)과 [하체 복귀 측정](../Architecture/Post_Attack_Biomechanical_Recovery.md#12월-20일-평지-비교)을 참고한다.
- **2026-12-20 복귀 검사** 파이썬 검사 246개, UE 네이티브 검사 10개와 통합 검사 2개를 통과했다. 1,782프레임의 이동·장비 전환 검사 21개와 정지·이동 복귀 4개 조건을 다시 확인했다. 이륙 505프레임에서 캡슐과 루트 간격이 6.96cm 변한 기록은 보정 전후에 동일했다. 2인 PIE에서 `PktLag=65`, `PktLoss=2`로 28개 경로의 공격 모션 88회가 클라이언트와 서버에서 같은 순서로 시작했다. 별도 적중 검사에서는 여덟 배치의 표적 30개에서 타격 횟수가 일치했다. 이 수치는 평지의 대표 경로와 고정된 표적 조건에 한정된다.
- **신체 타격과 검선 분리** 137개 공격과 877개 입력 연결을 저장 후 다시 열어 검사했다. 직전 저장본과 대조한 근접 키 2,004개와 접촉 이벤트 690개가 같았다. 이동과 함께 리본을 켜던 62개 기술에서 실제 재생률 기준 발행 시간 중앙값은 369ms에서 130ms로 줄었다. 이는 손에 붙은 새 검선의 발행 구간이며 공중에 남는 효과의 수명과 구별한다. 발차기와 어깨 타격은 각각 `ball_r`, `lowerarm_r` 판정과 두 접점을 유지한다. 칼자루 타격은 이전 검격의 입자가 꺼지는 동안 추가로 검을 따라 그리지 않는다. 발차기에서 `KickMoon`으로 이으면 후속 베기에는 검기가 보인다.
- **검선 구간 재검사** 30Hz 고정 프레임에서 지상 131종을 86개 입력 경로로 묶고 공중 3종과 버프 3종을 별도 재생했다. 최종 검사에서 137종의 5,726개 관찰 프레임에 걸쳐 검선이 필요한 119종과 불필요한 18종의 분류가 일치했다. 이는 타격 시점의 노티파이와 캐릭터에 부착된 `NS_CombatTrail` 비교다. 검선이 있는 119종은 각 동작에서 한 번 이상 부착됐고 허용 창 밖의 부착은 없었다. 이전 타격에서 분리돼 사라지는 입자는 제외했다. `S+E` 후퇴 베기는 30Hz에서 검선 생성 직전의 이동이 약 1.7m라 끊김 방지 처리가 리본까지 제거했다. 단일 이동 베기 11종에서 도착 시점을 고려해 리본의 시작을 조정한 뒤 `S+E`는 두 번 모두 개선됐다. 변경 전에는 각각 0·1프레임, 변경 후에는 5·6프레임 동안 검선이 부착됐다. 재베이크 대상의 지문 11개는 바뀌었고 소켓·구간·표본 시점·위치·방향은 같았다.
- **60Hz 교차 검사** 평지의 같은 86개 경로에서 공격 169회와 지상 동작 131종을 다시 재생했다. 장착 프로필에 맞춰 `PlayCue`와 실제 생성 기록을 비교한 결과 167회의 `NS_CombatTrail` 발행이 서로 일치했다. 연타 한 동작이 여러 번 발행할 수 있다. 이동 베기 11종과 주요 연타 등을 포함한 21개 경로에서는 추가로 2,380프레임의 무기 부착 상태를 확인했다. 29종에서 창 밖 부착은 없었고 `S+E`는 11프레임 동안 검선을 유지했다. 공중 공격과 버프에서는 별도로 확인한 30Hz 결과를 쓴다. 재현용 대표 입력은 [검선 관찰](../../../Scripts/Validation/SpellbladeTrail.py)을 참고한다.
- **검증 범위** 로컬 200체의 표시 비용은 [군중 측정](../../Performance/CaptureGuides/ProjectJ_MMO_System_Validation_2026-12-15.md#칼리스타-일체형-장비-확인)을 참고한다. 지연과 손실이 있는 소수의 PIE 클라이언트, 로컬 합성 군중과 실제 서버의 대규모 부하를 구분한다.
