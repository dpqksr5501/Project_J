# 어쌔신 1번 외형 제작과 검증

UE 5.9에서 `/Game/Character_BPs/Assassin/BP_Assassin`은 `BP_Player_Master`를 상속한다. 기본 메시로 `/Game/Characters/Assassin/Meshes/SK_Assassin_Leader`를 사용하고 네 방향 이동 의도 입력을 연결했다. 이동 클립은 공용 모션 매칭에서 선택한다. 직업 선택과 장비 구성을 바꾸지 않았다. 원본 팩의 다른 외형, 파츠, 데모 맵은 게임에 포함하지 않았다. 원본의 별도 cape 파츠는 UE에서 정점 NaN을 보고했다. 제작에는 1번 통합 메시의 망토 섹션을 사용했다.

## 제작 계약

- Blender에서 공통 161본을 Manny 기준으로 맞추고 원본 보조 26본과 망토 18본을 유지한다. 공통 골격 에셋은 수정하지 않는다. 별도 호환 골격으로 `ABP_Player_Master`를 직접 실행한다.
- `ABP_Assassin_Body`가 몸체 후처리를 맡고 [공용 접촉 리그](Weapon_Hand_Contact_System.md) `IK_Player_Contact`를 사용한다. 맨손 상태에 칼리스타의 그립 보정값을 적용하지 않는다. 현재 `HandGrip_R/L`은 Manny 기준이며 전용 무기의 손바닥 소켓 위치는 미정이다. 전용 무기를 연결할 때 양손 접점과 수납 소켓을 다시 맞춘다.
- 에디터의 `PrepareFullCapeBody`에는 새 캐릭터 전용 물리 에셋 2개와 실제 시뮬레이션 본 이름 목록을 전달한다. 전달받은 물리 에셋의 바디와 제약을 다시 만든다. 공용 물리 에셋이나 다른 캐릭터의 에셋을 넘기지 않는다. 머리카락은 좌우 각 3개다. 망토는 좌·중·우 각 6본을 보존하고 각 열의 04~06만 시뮬레이션한다. 허리 보호 캡슐은 망토 솔버에만 들어간다. `Cloth_11`의 표시 여부와 기존 원격 품질 정책을 따른다.
- FBX는 UE 내 망토 웨이트 보정 전 원본이다. 재임포트 후 [망토 제작 절차](Secondary_Motion_Authoring.md#대검과-어쌔신-망토)에 따라 `Prepare-PlayerCapes.py`의 어쌔신 보정을 다시 적용한다. 척추와 골반이 윗단을 움직이고 골반 기준의 하단 9본이 자락을 움직인다. 본 개수와 실제 물리 계산 개수를 구분한다.
- 로컬 제작 파일은 `Saved/AssassinTest/AssassinRig.blend`와 `SK_Assassin_Leader.fbx`다. Saved는 Git에 포함되지 않는다. 재임포트 시 FBX 바인드 포즈 재생성 경고가 있었으므로 저장 뒤 기준 변환을 다시 확인한다.

## 검증

`UnrealEditor-Cmd.exe`에 Project_J.uproject와 `-ExecutePythonScript=<절대경로>/Scripts/Validation/Verify-AssassinBodyPIE.py -RenderOffscreen -UseFixedTimeStep -FPS=60 -unattended -nop4 -nosound`를 전달한다. 저장된 BP의 기본 메시를 확인한 뒤 테스트 맵의 PIE 세션에서 BP_Assassin을 소환하고 플레이어 컨트롤러로 조종한다. 종료 코드와 함께 `Saved/AssassinTest/play.json`의 pawn_class, passed, checks, 클립 목록과 같은 폴더의 캡처를 확인한다. `reload.json`은 물리 출력 본의 정적 검사 결과다.

| LOD | 삼각형 | 섹션 | 필요 본 |
| --- | ---: | ---: | ---: |
| 0 | 107688 | 12 | 205 |
| 1 | 62458 | 12 | 205 |
| 2 | 32305 | 9 | 205 |
| 3 | 14536 | 8 | 205 |

2026-12-24 공용 리그 통합 후 저장본에서 대기, 출발, 방향 전환, 점프, 착지, 정지를 515프레임 기록했다. 마스터·후처리 클래스, 포즈 선택, 이동, LOD, 눈 감기, 손가락, 망토의 8개 검사가 통과했다. 강제 LOD 순서는 0→1→2→3→0이다. 검지·엄지 끝과 손목 사이 거리 변화는 손가락 움직임을 확인하는 지표다. 무기 파지 정확도는 별도 장비가 필요하다.

모프 재매핑 중 UV 범위가 없는 섹션 메시지가 있었고 원본 EyeBlend의 첫 UV 채널은 단일 좌표다. LOD 0과 1에서 눈 감기를 확인했다. 모든 표정 조합, 무기별 그립, 망토의 모든 충돌, 원격 물리 재진입, Cook과 군중 성능은 미검증이다.
