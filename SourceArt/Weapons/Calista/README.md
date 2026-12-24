# 칼리스타 장검과 검집

검신, 손잡이, 가드, 검집, 보석, 문양과 표면 재질은 Project J용으로 직접 절차 생성한다. 캐릭터 구매 패키지나 이전 무기의 메시, 리그, 텍스처를 읽지 않는다. 기존 전투 데이터가 사용하는 장착 좌표와 칼끝 위치를 유지한다.

## 원본과 재생성

- [CalistaWeaponGeometry.py](../../../Scripts/Authoring/CalistaWeaponGeometry.py)가 센티미터 단위의 단면, 곡률, 가드와 손잡이, 독립 리그를 정의한다. Blender 5.3에서 실행해 아래 FBX 네 개와 PNG 두 개를 생성했다.
- `T_CalistaSteel_BC.png`는 sRGB 기본색, `T_CalistaSteel_MRE.png`는 선형 R 금속성, G 거칠기, B 발광량이다. 둘 다 1024×1024이며 동일한 UV와 재질 슬롯 `M_CalistaSteel`을 쓴다. FBX에는 작업 PC의 이미지 경로를 넣지 않는다.
- [CalistaWeaponImport.py](../../../Scripts/Authoring/CalistaWeaponImport.py)가 UE 5.9에서 두 텍스처, 머티리얼, 독립 스켈레톤과 네 메시를 `/Game/Weapons/Spellblade`에 만든다. 같은 경로의 다른 제작자가 만든 에셋에는 덮어쓰기를 거부한다.

| 장검과 검집 | 손잡이와 가드 |
|---|---|
| ![칼리스타 장검과 검집의 비례](../../../Docs/Media/Review/CalistaWeaponPreview.png) | ![손잡이와 가드 확대](../../../Docs/Media/Review/CalistaWeaponGrip.png) |

저장소 루트에서 실행한다. `-- --preview`를 생략하면 모델과 텍스처만 출력한다. 미리보기는 `Saved/CalistaWeaponPreview.png`, `Saved/CalistaWeaponGrip.png`에 기록한다.

```powershell
blender --background --factory-startup --disable-autoexec --python-exit-code 1 --python "$PWD/Scripts/Authoring/CalistaWeaponGeometry.py" -- --preview
$editor = "C:/Program Files/Epic Games/UE_5.9/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
& $editor "$PWD/Project_J.uproject" -run=pythonscript -script="$PWD/Scripts/Authoring/CalistaWeaponImport.py" -unattended -nullrhi
& $editor "$PWD/Project_J.uproject" -run=pythonscript -script="$PWD/Scripts/Authoring/CalistaWeaponImport.py" -unattended -nullrhi -CalistaWeaponVerify
```

별도 검증용 프로젝트에서 제작할 때도 그 프로젝트 루트에 같은 `SourceArt/Weapons/Calista` 경로로 원본 여섯 파일을 둔다. UE가 재임포트 경로를 패키지 기준 상대 경로로 저장할 수 있다.

## 런타임 계약

| 부위 | 발도 | 납도 |
|---|---|---|
| 검 또는 검집 | `SK_Spellblade_longblade` | `SK_Spellblade_longblade_in` |
| 보석과 보석 테두리 | `SK_Spellblade_aiguillette` | `SK_Spellblade_aiguillette_in` |
| 본체 LOD0 삼각형 수 | 2,440 | 3,660 |
| 장식 삼각형 수 | 432 | 432 |

네 메시가 독립적인 8본 `SK_Spellblade_longblade_Skeleton`을 공유한다. 모든 버텍스를 `calista_root`에 단일 가중치로 고정한다. 검과 검집은 LOD0/1/2에서 100%/50%/25%의 삼각형을 목표로 하며 전환 화면 크기는 0.35, 0.18이다. 작은 보석 부위는 하나의 LOD를 사용한다. 무기에 전용 애니메이션 블루프린트나 물리 에셋을 붙이지 않는다.

발도 시 `WeaponGrip_R`은 원점, `WeaponGrip_L`은 로컬 +X 14cm다. 오른손은 캐릭터의 `PalmGrip_R`과 무기 루트의 `WeaponGrip_R_Aligned`를 정렬한다. `WeaponGroundProbe_Base`와 `WeaponGroundProbe_Tip`은 검 궤적의 기준이다. 납도형 두 메시에는 등 장착 공간을 동일하게 적용한다.

캐릭터 소켓은 [CalistaGrip.py](../../../Scripts/Authoring/CalistaGrip.py)와 [Fit-CalistaGrip.py](../../../Scripts/Authoring/Fit-CalistaGrip.py)를 따른다. 장착 위치는 칼리스타의 보정된 손 뼈와 손가락을 구부린 공격 자세에 맞췄다. 손목이 원점일 때 손잡이 중심과 검을 쥔 손가락 마디의 거리를 확인하고, 베는 방향에는 타격 시점의 칼끝 이동 방향을 사용했다. 뼈의 기준 축이나 손잡이 두께를 바꾸면 특히 새끼손가락 관통과 왼손의 이른 재접촉을 다시 확인한다. 왼손은 양손으로 잡는 구간에만 접촉을 보정한다.

`-CalistaWeaponVerify`는 패키지를 변경하지 않는다. Project J에서 실행하면 LOD, 소켓과 공유 리그 외에 루트 가중치와 칼끝 간격도 확인한다. 결과는 `Saved/CalistaWeaponVerify.json`에서 확인한다. 렌더링이 필요한 확인은 실제 캐릭터로 발도와 납도, 손 접점, 검집과 등의 간격, 공격 때 칼끝과 궤적, 거리별 LOD를 비교한다.
