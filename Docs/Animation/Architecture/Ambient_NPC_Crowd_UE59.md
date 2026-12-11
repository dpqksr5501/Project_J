# UE 5.9 비전투 주민 군중

`Lvl_ThirdPerson`에 배치된 `BP_NPC_Test` 주민 한 명이 MassCharacters 원거리 표현을 사용한다. 근거리 애니메이션은 `ABP_NPC_Mover_Unarmed`와 `BS_Idle_Walk_Run`이다. 동일한 `BP_NPC_Test`를 사용하는 동료는 블루프린트 클래스 기본값에 따라 기존 ABP를 쓴다.

## 실행 구조

`ProjectJ.NPC.AmbientCrowd`의 기본값 `1`은 배치된 주민 또는 전용 주민 클래스에서 `Enable Ambient Crowd Presentation`을 켰을 때 `ATP_NPC_Ambient`와 별도 Nanite 메시를 사용한다. 값 `0`이면 전체를 일반 스켈레탈 메시로 그린다. Editor, Game, Client 타깃에서 실행하며 전용 서버에서는 표시 서브시스템을 만들지 않는다. 로컬 관찰자 모두가 22 m 밖일 때 인스턴스 등록을 시작하고, 누군가 15 m 안으로 들어오면 기존 메시로 돌아간다. 원거리 등록은 프레임당 최대 네 명이며 근거리 복귀에는 이 한도를 적용하지 않는다.

일반 주민의 이동과 복제는 기존 Mover가 담당한다. 두 관찰자가 같은 주민을 서로 다른 표현으로 볼 수 있다. 전투·게임플레이에 필요한 포즈, 몽타주, 공중·물리 상태, 소켓 장착물·모듈러 메시 또는 렌더링 경로와 호환되지 않는 몸체에는 기존 메시를 사용한다. 공급자 에셋은 로컬 월드에서 경로당 한 번 비동기로 불러오며, 해당 공급자의 마지막 주민이 떠나면 로드 요청과 배치를 정리한다. 로딩이나 렌더 준비 중에는 기존 메시가 표시된다. 기존 CMC 기반 Mass 이동·VAT 경로에는 자체 이동 소유권이 있다.

원거리 재생 좌표는 Mover의 실제 평면 속도에서 얻는다. `UMassCharacterInstancedAnimationProcessor`가 인스턴스의 BlendSpace 입력을 계산한다. 기존 표시에 복귀할 때 GPU 트랙의 재생 위치로 ABP의 BlendSpace 재생 위치를 맞춘다. 근거리 Control Rig가 다시 평가되므로 재생 위치 측정과 접지 화면 검증이 각각 필요하다. 원거리 표현은 원본 메시의 렌더 프록시와 실제 틱을 중지한다. 원본의 가시성, `HiddenInGame`, 틱 요청과 소재가 바뀌면 인스턴스를 해제하고 원본 요청을 적용한다. 서버에 생성되는 주민 수, AI, 복제 비용은 이번 군중 표시 경로의 범위 밖이다.

전용 메시, 머티리얼과 트랜스폼 공급자는 `Scripts/Authoring/Configure-AmbientCrowdProvider.py`로 생성한다. 원거리 전용 메시에는 Physics Asset을 할당하지 않고, 공급자의 바운드는 `Conservative`로 지정한다. 5.9에서 Physics Asset과 `Per Sequence` 바운드를 함께 사용하면 렌더러 접근 위반이 재현된다. 충돌과 물리는 기존 주민 메시에서 처리한다. 별도 모션매칭 그래프와 소켓에 장착물이 연결된 주민은 기존 표현으로 보낸다. [5.9 독립 재현 사례](https://forums.unrealengine.com/t/5-9-instanced-skinned-mesh-astpd-crashes-with-mesh-physics-asset-unless-bounds-quality-is-conservative/2856855)

## 시작 마을 주민의 접근 시선

`AProject_JResidentNPC`는 권위 서버에서 주변 플레이어의 거리, 정면 각도와 시야를 확인한다. 기본 진입 거리 5m, 해제 거리 6m다. 계속 유효한 대상을 유지하며, 새 대상은 가까운 후보 최대 네 명에서 찾는다. 대상이 없을 때는 0.45초, 추적할 때는 0.2초 간격으로 검사한다. 시선 대상이 바뀔 때 Pawn 참조를 복제한다.

표시 클라이언트는 복제된 대상 방향을 게임 스레드에서 계산하고, 기존 Anim BP의 최종 포즈에서 `head` 본 회전에만 보간된 각도를 적용한다. `Build-StarterResidents.py`는 Manny 메시와 `ABP_NPC_Mover_Unarmed`를 설정한 `BP_StarterResident`를 제작한다. `L_MainWorld`의 `MainWorld_PlayerStart` 앞에는 `Resident_StarterGuard`와 `Resident_StarterQuartermaster`가 배치돼 있다.

메인 월드 D3D12 2인 PIE에서 두 화면이 같은 경비병의 대상을 표시했다. 더 가까운 두 번째 플레이어가 들어와도 먼저 선택한 대상을 유지했고, 그 대상이 떠나면 남은 플레이어를 바라본 뒤 둘 다 떠났을 때 기본 포즈로 복귀했다. 로컬 PIE 결과는 `Saved/Validation/ResidentGreeting/ResidentPIE-Loopback.json`에 있다.

## 재현

`Scripts/Validation/Measure-RenderedCrowd.ps1`에서 `-AmbientNPCOnly -AmbientNPCMode Independent -AmbientNPCCount 50 -Count 50 -CrowdDistance Far -CrowdLayout Dense -CrowdLocomotion OTM -Movement -LocalPlayer -DisableEditorPython -ForceResolution`으로 실제 RHI를 실행한다. 인원수 두 인수를 함께 50·100·200으로 바꾸고, `Dense`와 `Dispersed`를 각각 사용한다. `-AmbientNPCBaseline`은 전 구간을 기존 표현으로 실행한다. 두 표현 비교 모드에서는 같은 실행의 홀수 구간이 MassCharacters이고 짝수 구간이 일반 메시다. `ambient_npc_pose.csv`에서 실제 인스턴스 전환 인원을, `frames.csv`에서 프레임·게임 스레드·GPU 시간을 확인한다. 최초 구간의 워밍업과 전환·캡처 프레임은 분석에서 제외한다.

`Scripts/Validation/Validate-AmbientCrowdPIE.py`는 렌더링 편집기에서 `-ProjectJAmbientCrowdPIE`와 `-ExecutePythonScript`로 실행한다. `PROJECT_J_AMBIENT_PIE_REPORT`는 프로젝트의 `Saved/Validation` 아래에서 에디터의 실제 `ProjectSavedDir/Validation`에도 속하는 새 JSON 경로를 사용한다. `-UserDir`을 프로젝트 `Saved/Validation` 아래에 지정했다면 그 디렉터리의 `Saved/Validation`에 보고서와 캡처를 둔다. `PROJECT_J_AMBIENT_PIE_LOG`는 `-ABSLOG` 경로를 사용한다. `PROJECT_J_AMBIENT_PIE_BACKEND`와 `ProjectJ.NPC.AmbientCrowd`는 동일한 값을 준다. `PROJECT_J_AMBIENT_PIE_CHECK_MATERIAL=1`은 Mass 사용 중인 원거리 관찰자에서 머티리얼 변경과 복구를 검사한다. `PROJECT_J_AMBIENT_PIE_CHECK_VISIBILITY=1`은 독립 가시성, 숨김, 틱 변경과 인스턴스 복귀를 검사한다. 실행 중 설정한 PIE 네트워크 설정과 테스트 바닥·카메라는 저장 대상에서 제외한다.

에디터의 값 `2`와 `-AmbientNPCUAF`는 UAFMass의 컴포넌트 경로를 시험한다. Mover의 평면 속도와 메시 위치를 Mass trajectory에 쓰고, UAFMass의 `CharacterTrajectoryToUAFProcessor`가 주민별 UAF 컴포넌트에 전달한다. 프로젝트는 네이티브 trajectory 입력과 BlendSpace 그래프 변수를 분리하고, 평가 중인 그래프에 속도를 쓴다. 근거리에서는 UAF 재생 위치를 받아 기존 ABP를 재개한다. 이 경로는 기존 스켈레탈 메시를 사용한다. Preview 2에서 Mass 엔티티의 개별 포즈를 GPU 인스턴스에 전달하는 경로는 검증 범위 밖이다.

## UAFMass 2인 PIE

`Build25`의 2인 D3D12 PIE `NetworkUAF09`에서 동일한 복제 주민을 호스트와 클라이언트가 번갈아 가까이 관찰했다. 원거리 UAF 활성화와 속도 입력, 근거리 ABP 복귀가 모두 일어났다. 근거리 복귀 시 NPC 위치의 최대 샘플 간 변화는 호스트 20.5cm, 클라이언트 37.5cm였다.

원거리 발 사이 거리 변화는 호스트 0.031cm, 클라이언트 0.033cm로 5cm 조건을 충족하지 못했다. 근거리 복귀 시 최대 발 본 이동량은 각각 69.7cm와 82.2cm였다. 안정된 근거리 구간의 최대치는 각각 20.4cm와 20.6cm였다. 그래프 바인딩 오류를 해결한 뒤에도 보행 포즈와 전환 연속성이 재현성 있게 실패했다. 기존 ABP가 기본 표현이다.

## MassCharacters 성능

5.9 Preview 2 CL 60738873의 실제 D3D12 1280×720에서 주변 비전투 주민만 50·100·200명으로 늘렸다. 한 로컬 플레이어, 같은 카메라, 주민 메시별 기존 애니메이션 또는 MassCharacters를 한 실행 안에서 교대로 측정했다. 아래 시간은 밀리초다.

| 인원·배치 | 프레임 중앙값 기존 → Mass | 프레임 p95 기존 → Mass | 게임 스레드 중앙값 기존 → Mass | GPU 중앙값 기존 → Mass |
| --- | ---: | ---: | ---: | ---: |
| 50 밀집 | 6.20 → 6.11 | 7.02 → 7.28 | 3.36 → 2.97 | 2.22 → 2.06 |
| 50 분산 | 6.40 → 5.95 | 7.77 → 6.90 | 3.44 → 2.89 | 2.23 → 2.06 |
| 100 밀집 | 8.66 → 7.03 | 11.97 → 15.23 | 5.26 → 3.94 | 2.22 → 2.08 |
| 100 분산 | 8.70 → 6.69 | 10.10 → 8.51 | 5.16 → 3.67 | 2.40 → 2.09 |
| 200 밀집 | 11.93 → 10.17 | 13.38 → 11.47 | 7.66 → 6.40 | 2.71 → 2.10 |
| 200 분산 | 12.14 → 10.24 | 13.59 → 11.55 | 7.82 → 6.46 | 2.74 → 2.13 |

이 측정에서 GPU와 게임 스레드 중앙값은 모든 조건에서 줄었다. 50·100명 밀집은 프레임 p95가 늘었다. 동기화된 이동 입력, 단순한 테스트 장면 및 단일 로컬 관찰자 조건의 값이며, 거리별 화면 품질과 멀티플레이 부하는 별도 검증이다.

## UAFMass 성능 진단

같은 장면·배치·인원·해상도와 D3D12 설정으로 `AmbientMass59_UAF5_*` 여섯 조건을 실행했다. UAFMass와 같은 실행에서 교대로 측정한 ABP 구간을 직접 대조했다. 이전 MassCharacters 및 단독 ABP 실행은 별도 빌드에서 보존한 값이다. 전환과 화면 캡처 프레임을 제외한 안정 구간에서 모든 주민의 표현 전환과 이동을 확인했다. 원거리 보행 포즈가 검증에 실패했으므로 UAFMass 수치는 현재 구현의 비용 진단에만 사용한다.

| 인원·배치 | 단독 ABP | MassCharacters | UAF 실행의 ABP | UAFMass |
| --- | ---: | ---: | ---: | ---: |
| 50 밀집 | 6.44 / 7.94 | 6.11 / 7.28 | 7.72 / 9.32 | 8.06 / 9.34 |
| 50 분산 | 6.60 / 8.15 | 5.95 / 6.90 | 6.58 / 9.16 | 7.05 / 8.18 |
| 100 밀집 | 8.80 / 10.79 | 7.03 / 15.23 | 8.63 / 9.96 | 8.98 / 13.41 |
| 100 분산 | 9.82 / 11.72 | 6.69 / 8.51 | 9.96 / 10.86 | 10.01 / 11.22 |
| 200 밀집 | 11.78 / 13.45 | 10.17 / 11.47 | 13.47 / 17.34 | 16.76 / 19.60 |
| 200 분산 | 11.38 / 12.77 | 10.24 / 11.55 | 12.05 / 15.54 | 14.49 / 17.38 |

값은 프레임 시간 중앙값과 p95이며 단위는 ms다. 200명 밀집과 분산에서 같은 실행의 ABP보다 UAFMass 프레임 중앙값이 각각 약 24%와 20% 높았다. 200명 밀집의 게임 스레드 중앙값은 8.74 → 10.94ms, GPU 중앙값은 2.79 → 3.07ms였다. 이 비교는 단일 로컬 관찰자의 렌더링 비용을 측정했다. 50·100·200명 네트워크 부하는 포함하지 않았다.

로컬 원자료는 `Saved/Validation/AmbientCrowd59/NetworkUAF09.json`, `Comparison_UAF5.json` 및 `Saved/Validation/WholeProjectAudit_20261013/AmbientMass59_UAF5_*`에 있다. 기존 결과는 원래 경로에서 읽을 수 있다.

## 시작 맵 적용 검증

`Lvl_ThirdPerson`의 배치 주민 외부 액터만 활성화했다. 기존 배치에서 스켈레탈 메시가 캡슐과 분리돼 있었다. 2인 PIE에서 MassCharacters를 꺼도 캡슐이 이동하는 동안 메시가 시작 좌표에 남았다. 배치 액터의 메시를 클래스 기본과 같이 캡슐 아래에 연결하고 상대 위치를 `(0, 0, -92)` cm로 복구했다. MassCharacters는 캡슐의 상대 변환을 따르는 메시만 등록한다.

복구 후 2인 D3D12 PIE `NetworkMassRuntime03`에서 동일한 복제 주민을 각 관찰자가 번갈아 근거리 ABP와 원거리 Mass로 봤다. 230개 표본에서 검사한 캡슐·메시 수평 오차는 호스트와 클라이언트 모두 0cm였다. 접근 구간에서 샘플 간 최대 NPC 이동은 각각 20.5cm와 39.9cm였고, 복귀 후 발 본이 움직였다. `NetworkBaselineRuntime01`에 분리된 메시의 ABP 재현을 보존했다.

머티리얼 호환은 처음 인스턴스에 등록할 때만 검사하고 있었다. 호환 검사를 활성 인스턴스에도 적용한 뒤 Editor와 Win64 Development Game을 다시 빌드했다. 후속 2인 D3D12 PIE `CommitMassMaterial01`에서 먼 클라이언트의 머티리얼을 변경하니 기존 메시로 복귀했고, 기본 머티리얼을 돌리자 Mass에 재등록됐다. 같은 실행의 접근 구간 이동량 상한 관측치는 호스트 28.5cm, 클라이언트 52.9cm였으며 두 관찰자의 캡슐·메시 수평 오차는 0cm였다.

Editor와 Win64 Development Game을 직접 빌드했다. 시작 맵 중심 1,893개 Windows 패키지를 오류와 경고 없이 쿠킹했다. 패키지의 일반 시작 맵 실행에서 배치 주민 등록과 정상 종료를 확인했다. 같은 패키지에서 50·200명 밀집 주민을 ABP와 MassCharacters로 교대했다. D3D12 1280×720, 로컬 관찰자 1명, 예열·캡처 제외 구간의 프레임 시간은 다음과 같다.

| 주민 | 중앙값 ABP → Mass (ms) | p95 (ms) | p99 (ms) |
| --- | ---: | ---: | ---: |
| 50명 밀집 | 5.02 → 4.63 | 6.38 → 5.74 | 7.38 → 8.15 |
| 200명 밀집 | 9.91 → 8.00 | 10.90 → 8.93 | 11.49 → 9.24 |

`AmbientMass59_RuntimePack02_*` 두 실행에서 각 조건의 모든 주민이 Mass 인스턴스로 전환했고, ABP 구간에서 인스턴스 수는 0이었다. 100명과 분산 조건은 앞 절의 에디터 실측이다. 2인 PIE는 단일 주민의 표시 전환을 확인했다. 큰 규모의 네트워크 부하, 실제 대화 도중의 전환, DX12 외의 렌더링 환경은 별도 검증 범위다. 로컬과 원격 플레이어는 공용 ABP와 애니메이션 예산을 유지하고 [호환 포즈의 플레이어 UAF 평가](Player_Locomotion_Architecture.md#마스터-abp의-uaf-평가)를 별도로 사용한다.

원본 외부 액터 백업 `Saved/StorageCleanup_20261104/ArchiveStore/05_AssetAndRecoveryBackups/3246810eaa476f67_PlacedThirdPersonResident_beforeMassCharacters.uasset`은 9,819바이트다. SHA-256은 `3246810eaa476f675c74dad9112db79dae683da91f5dc92c71c2c313098d725a`다. 적용 전 전체 액터 상태가 필요한 경우에만 이 백업을 사용한다. 표시 기능만 되돌릴 때는 해당 주민의 `Enable Ambient Crowd Presentation` 또는 `ProjectJ.NPC.AmbientCrowd`를 끈다.
