# Project J UAF 애니메이션 제작

## 런타임 구조

Project J의 플레이어 기본값은 `ProjectJ.Animation.UAFBlendStack 3`이다. 캐릭터 BP와 Master ABP는 상태 전환, 재생과 동기화, 몽타주와 노티파이, 직업·탑승 레이어 연결을 담당한다. 연결된 UAF 평가 노드는 같은 입력에서 호환 포즈를 샘플링하거나 합성한다. 포즈 입력인 원래 ABP 노드를 보존해 비호환 시퀀스·LOD·블렌드나 전용 서버에서 기존 평가를 사용할 수 있다. A/B 비교는 같은 패키지에 `0`과 `3`을 각각 명시한다. 한 에디터에서 실행을 바꿀 때는 다음 PIE 시작 전에 값을 다시 설정하고 실제 실행값이나 UAF 타이머를 확인한다.

메시 공간 조준·기울기 합성만 비교할 때는 모드 `3`을 양쪽에 두고 `ProjectJ.Animation.UAFMeshSpaceAdditive`를 각각 `0`과 `1`로 설정한다. `0`은 엔진의 메시 공간 노드를, `1`은 호환 입력에서 UAF 합성 커널을 사용한다. 두 경로 모두 같은 그래프에서 조준 가중치와 포즈 입력을 받는다.

기존 장비·전투 스타일·공격 DA가 몽타주와 판정 입력을 고른다. Mover, GAS, 노티파이, 서버의 베이크 스윕과 라이브 소켓 정책은 각 기존 소유자가 처리한다. UAF 평가만 변경할 때는 판정 DA나 네트워크 권위를 옮길 필요가 없다. 플레이어 UAF 적용은 Mass 원거리 주민 표현이나 탈것 자체의 애니메이션과 별개다. [플레이어 로코모션 아키텍처](../Architecture/Player_Locomotion_Architecture.md#마스터-abp의-uaf-평가) · [Epic 5.9 릴리스 노트](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-5-9-release-notes)

`UAF`와 `UAFAnimGraph`는 Editor·Game·Client에 포함된다. 포즈 노드의 기존 입력 연결을 유지해 전용 서버에서는 이전 평가를 사용할 수 있다. 주민용 `UAFMass`와 선택형 `UAFAnimGen`·Kimodo 제작 도구에는 각각 별도 실행 경로가 있다.

## 새 캐릭터·직업·탈것

| 제작 변경 | 연결과 검증 |
| --- | --- |
| 호환 골격의 새 플레이어 외형 | 기존 캐릭터 BP의 소스 메시/마스터 클래스 경로에 연결한다. 마스터의 UAF 평가를 공유한다. 외형 메시가 사용하는 포즈 소스, 손·발 접촉, 카메라 거리별 LOD를 확인한다. |
| 비호환 골격의 새 외형 | 기존 Family/Body 리타깃 프로필과 실제 소스·타깃 메시를 연결한다. 리타깃 전의 공용 마스터에는 UAF가 적용된다. 리타깃 및 후처리 출력은 해당 몸체에서 별도로 검증한다. |
| 새 직업·무기 레이어 | `ALI_HumanoidCombat`의 `CombatUpperBody`를 구현하고 `UProject_JWeaponAnimProfile.CombatAnimationLayerClass`를 연결한다. 새 ABP에는 아래 준비 명령을 한 번 적용한다. 이동에서 발도·공격·납도로 이어지는 흐름을 확인한다. |
| 새 탈것·라이더 레이어 | 같은 라이더 포즈면 기존 Rider Profile을 재사용한다. 새 라이더 포즈면 `ALI_HumanoidMount`의 `MountedLocomotion`과 `UProject_JRiderAnimationProfile.AnimationLayerClass`를 연결한다. 탑승 전, 레이어 로드 및 전환, 하차, 재탑승을 확인한다. 탈것 몸체의 애니메이션은 해당 탈것 BP에서 구성한다. |

프로필의 레이어가 비어 있으면 그 경로는 마스터의 기본 레이어를 사용한다. 명시적인 soft class를 추가했다면 실제 Cook 대상 맵 또는 기존 Asset Manager 참조에서 도달하는지 확인한다. 선택 검증 통과는 Cook 포함, 비동기 활성, 실제 포즈 평가의 근거와 함께 사용한다. [Epic 링크드 애니메이션 레이어](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-blueprint-linking-in-unreal-engine)

## 선택한 에셋 점검

Content Browser의 **Validate Assets** 또는 기존 [선택 에셋 검증](../../Maintenance/Change_Completion_Policy.md#선택-에셋-검증과-cook)을 사용한다. 검사 대상은 선택한 마스터·직업·라이더 ABP와 선택한 무기·라이더 프로필의 클래스 한 개다. 기존 상속 레이어의 연결을 사용할 수 있다. 직접 연결이 있는 지원 노드의 누락·경로 우회·잘못된 모드를 보고한다. 순수 패스스루 레이어는 클립 포즈 평가를 맡지 않는다.

선택 검사는 에디터에서 연결을 읽으며 포즈 평가·컴파일·저장을 수행하지 않는다. 새 제작 에셋의 로딩과 실제 런타임 포즈는 아래 절차와 별도로 확인한다.

에디터 콘솔 예시는 다음과 같다.

```text
ProjectJ.Animation.CheckUAFLayers /Game/Animation_Logic/ABPs/ABP_Mounts/ABP_Rider_Dragon.ABP_Rider_Dragon
```

누락된 연결을 적용할 때는 `-ProjectJUAFMasterInstall`로 시작한 별도 작업 에디터에서 같은 대상에 `ProjectJ.Animation.PrepareUAFLayers`를 실행한다. 수정 중인 패키지를 먼저 저장한다. 이 명령은 지정된 한 패키지의 지원 포즈 노드에 연결하고 기존 소비자를 복원할 수 있도록 유지한다. 컴파일 및 연결 검사 후 저장하고, 이미 올바르게 연결한 대상에는 새 노드를 추가하지 않는다. 우회나 잘못된 연결을 보고하면 그래프에서 소비자를 확인한 뒤 수정한다. 이전 `InstallUAF*` 명령은 기존 이관 재현용이다.

`PrepareUAFLayers`는 저장이나 컴파일이 실패하면 현재 노드의 핀 ID로 기존 연결을 복구하고 재컴파일한다. 엔진이 원래 핀을 없앴거나 복구 컴파일 자체가 실패하면 패키지를 미저장으로 표시하고 원인을 기록한다. 과거 `InstallUAF*`의 여러 패키지 저장은 에셋별로 확정될 수 있다. 여러 에셋을 다룰 때도 `PrepareUAFLayers`를 패키지별로 실행하면 완료된 저장과 실패한 대상을 구분할 수 있다.

## AI 에이전트 작업 순서

1. 변경 요청으로부터 실제 소비자를 찾는다. 캐릭터 BP → Master ABP → 링크드 레이어 → 프로필 DA → 시퀀스/몽타주·노티파이 순으로 지금 실행되는 경로를 확인한다.
2. 기존 공용 마스터, 레이어 인터페이스, 장비·탑승 프로필을 재사용한다. 애니메이션 평가를 옮길 때는 기존 BP와 A/B 입력을 보존한다.
3. 지정된 에셋만 Native Data Validation으로 검사한다. 구조를 바꿨다면 런타임 A/B에서 초기화, LOD 변경, 링크·해제·재진입, 손·발 위치, 커브와 속성을 변경 범위에 맞춰 비교한다.
4. 전투 변경은 실제 공격 DA와 노티파이, 해당 서버 경로까지 확인한다. CPU 변경은 같은 빌드의 동일 워크로드에서 이동 평가 비용, 전체 병렬 작업 CPU, 프레임 시간을 각각 기록한다.
5. 실제 UAF 평가, ABP 폴백, 데이터·상태 소유권과 미검증 범위를 인계한다. Master의 발 접지 솔버 및 몸체 리타깃, 플레이어 래그돌의 물리 진입·복구는 현재 완전 UAF 이관 상태가 아니다.

UE 버전을 올릴 때는 엔진의 UAF·리타깃 API와 프로젝트의 데이터 계약을 다시 확인한다. 먼저 마스터·프로필 선택 검증과 기존 스펠블레이드·대검 A/B 근거를 확인하고, 새 엔진의 실제 동작으로 갱신한다.

2026-11-30 검증에서 새 에디터의 기본값 `3`, 마스터·스펠블레이드·대검·라이더·패스스루 ABP와 실제 프로필 3개의 선택 에셋 검사 8/8, UAF 자동화 2/2가 통과했다. 라이더 복제본에서는 우회와 누락을 검출하고 준비 명령의 재실행을 확인했다. 현재 플레이어의 이동 상태 갱신은 지상과 공중 상태를 게시하므로 실제 래그돌 진입은 별도의 게임플레이 상태 연결이 필요하다. 설치된 5.9 UAF IK Retargeter의 동적 변수는 연결되지 않으므로 몸체별 오버라이드와 원본 메시 포즈 캡처를 이관할 때는 기존 계약을 따로 확인한다.
