# 필수 아키텍처 마감 후 저장 공간 정리 — 2026-11-04

사용자의 로컬 용량 정리 요청에 따라 Project_J의 생성 출력과 이 checkout 전용 OS Temp만 처리했다. 다른 프로젝트·개인 파일·설치 엔진에는 적용하지 않았다. 외부 저장소 생성·업로드·커밋/push는 수행하지 않았다.

## 현재 중앙 보관 위치

`Saved/StorageCleanup_20261104/ArchiveStore`에서 실제 보관 자료750개를 성능 trace73·측정126·로그429·과거 디버그12·에셋/복구 ZIP55·기타50·package payload3·shader payload2로 분류했다. README와 INDEX.csv가 관리 진입점이다. Saved 아래 기존 압축 보관 파일까지 포함하며 SourceArt/Content/Docs의 원본·배포 자산이나 읽지 못한 긴 MockHarness 경로는 이동하지 않았다.

이번 정리의 gzip75개·중복 보존본5개는 같은 볼륨 안에서 이동했다. 기존 압축자료670개는 중앙에 NTFS 하드링크로 연결해 옛 문서/도구의 경로를 유지했다. 실제 파일 데이터를 추가 복사하지 않았으며 전체750항목의 SHA와 링크 동일성을 검증했다. 호환 링크가 있으므로 폴더 크기의 단순 합계는 실제 디스크 사용량과 다를 수 있다. 보관 파일은 불변 자료로 취급하고 변경 작업은 별도 복원 사본에서 수행한다.

`ArchiveLocations.json`을 이동 전에 게시하고 Restore-File.ps1이 새 중앙 위치를 해석하도록 연결했다. 기존 Compressed/Deduplicated 명세는 과거 기록으로 보존했다. 이동 중에는 이미 이동한 중앙 파일과 아직 남은 원래 파일을 모두 해석할 수 있다. 동일 이름/내용의 별도 원본에서 경로가 충돌한 경우 경로 식별자를 추가했고 중간 명세도 보존했다. 최종 새 위치에서 gzip·payload 실제 복원2개와 전후 Source/runtime 동일성을 확인했다. `CentralizationResult.json`·`CentralizationVerification.json`이 근거다.

아래1차의 원래 옆 `.gz`/PreservedPayloads 설명은 당시 배치 기록이다. 현재 실제 저장 경로는 중앙 위치 명세를 따르며 기존 복원 명령은 그대로 사용한다. 외부 보관 시에는 중앙 자료뿐 아니라 부모 폴더의 위치/해시 명세와 복원 도구도 함께 보관한다. 게임 프로젝트 전체 백업이나 폐기한2차 생성물 전체의 복원을 보장하는 묶음은 아니다.

## 추가 빌드·패키징 정리 — 2차

종료한 과거 성공 검증의 Package/Cooked60곳에서 생성 payload516개·12,728,411,531bytes(약11.85GiB)를 추가 폐기했다. 완료 기록과 실제 절대 출력 경로가 일치하는 경우만 선택했으며, 파일별 크기/수정시각·reparse 부재·미사용과 SHA-256을 확인해 삭제 명세를 남겼다. 외부 프로세스 감지로99개 이후 안전 지점에서 중단한 실행도 보존했고, 프로세스 부재·동일 계획/소스를 확인한 명시적 resume으로 완료했다. 최초 부분 결과는 `Phase2/PartialResult1.json`에 유지했다.

`Batch147CanonicalStage1`, `Batch151CanonicalStage1`, `MMOFoundation_20261028_ShippingStage1`과 이들이 사용하는 Cook을 남겼다. 남아 있던 대표 자료249파일의 크기/수정시각을 대조했다. 이는 과거 대표 검증 자료의 보존이며, 앞선1차 보관 자료를 복원하지 않고 모든 과거 package가 바로 실행 가능하다는 보장은 아니다. 소스/설정/현재 runtime provenance, 보호28asset SHA, Git index는 전후 일치했다. 현재 Binaries·Intermediate·DDC와 고유 제작/복구·에셋 원본은 계속 보존한다.

로그·설정·명세 및 내부 Saved/SaveGames/Autosaves/Crashes/Backup은 삭제 목록에서 제외했다. Cook의 내용 폐기 뒤 공식 readiness marker13개는 내용/SHA를 유지한 채 `.retired-20261104` 이름으로 보존해, 불완전한 Cook을 정상 Stage 입력으로 잘못 승인하지 않게 했다. 최근 보존 Cook은 이 처리 대상이 아니다.

**2차에서 폐기한 생성 payload는 바이트 단위 복원을 약속하지 않는다.** 과거 실행의 로그/명세는 남지만 그 실행 이미지를 다시 만들려면 새 이름의 검증 run에서 현재 소스로 Cook·Stage해야 한다.1차의 gzip/중복 보존본은 여전히 복원할 수 있으나, 그것만으로2차 폐기한 package 전체가 복원되지는 않는다. `Saved/StorageCleanup_20261104/Phase2`의 Plan/Deleted/Result·전후 provenance·RetiredReadinessMarkers가 상세 근거다.

2차 삭제 전후 관측은 C:136.50→148.36GiB였다. 이후 별도 관측은 약149.76GiB이며 볼륨의 다른 변동을 이 정리의 회수량으로 합산하지 않는다. 이번 추가 삭제의 논리 합계와 관측 여유 공간을 구분한다.1차와 동일하게 생성물 정리이며 향후 용량 증가의 root-cause fix가 아니다.

## 결과와 보존 — 1차

| 항목 | 결과 |
| --- | --- |
| 관측 C: 여유 공간 | 약105.09→136.73GiB, 관측 증가 약31.63GiB |
| 논리 용량 감소 합계 | 36,563,201,793bytes, 약34.05GiB |
| 종료한 검증/commandlet의 생성 registry cache | 181개·14,484,404,363bytes 제거 |
| 대형 trace/CSV/log·과거 PDB | 75개를 gzip으로 보존, 복원 SHA-256 전부 일치, 8,986,942,559bytes 감소 |
| 동일한 과거 package/shader 출력 | 원래64경로를 해시별 보존본5개로 통합, 13,091,854,871bytes 감소 |
| 실제 복원 확인 | gzip 원자료1개와 중복 payload1개 복원·SHA 일치 후 시험 복원본만 제거 |
| 소스·설정·현재 실행물·Git index | 정리 전후 provenance/index SHA 일치 |

논리 파일 크기 합계와 실제 드라이브 여유 공간 관측은 다른 값이다. 차이의 원인을 이번 정리에서 특정하지 않았으며 논리 합계를 실제 회수량으로 표현하지 않는다. 재생성 파일 정리와 가역 보관이며 향후 저장 공간 증가의 root-cause fix는 아니다.

Source/Config/Content/SourceArt, Git refs/objects/LFS objects, 현재 Binaries/Intermediate/DDC, 고유 월드 제작·staging/백업 자료, 고유 package와 진단 내용은 보존했다. 정상 Git fsmonitor 대기 데몬을 확인하고 유지했으며 filter나 Git 설정은 변경하지 않았다. 엔진/빌드/Insights가 실행 중이면 정리를 거절하고 프로세스를 임의 종료하지 않았다.

최초 파일 집계의78개 오류는 긴 중첩 MockHarness 경로의 WinError3였다. 이 경로는 미확인으로 보존했다. registry 후보 검색에 잡혔던 현재 프로젝트 Intermediate 파일도 소유 범위 검사로 보존했다. 추가 정리 첫 pass가 경계 검사로 중단되기 전 제거한 commandlet cache24개는 고정 inventory와 실제 부재를 대조해 ExtraCaches.json에 기록했다. package 대조 중 SHA가 다른 기존 counterpart1개를 보존했고 해당 두 후보 자체의 일치하는 보존본으로 통합했다. 크기만 같은 파일을 동일 내용으로 취급하지 않았다.

## 근거와 복원

상세 원자료는 `Saved/StorageCleanup_20261104`에 있다. `Result.json`, `DeletedCaches.json`, `ExtraCaches.json`, `Compressed.jsonl`, `Deduplicated.jsonl`, `PreservedDifferentPayloads.json`, `RecoveryChecks.json`과 전후 Source provenance를 연결한다. 보존 payload는 같은 폴더의 `PreservedPayloads`에 있으며 `.gz`는 각 원래 파일 바로 옆에 있다. 이 폴더와 압축본/보존 payload를 삭제하면 복원 계약을 잃으므로 함께 보관한다.

기존 측정 보고서의 원래 path/hash는 과거 기록으로 유지했다. 보관한 trace/CSV/log/PDB를 직접 읽거나 과거 package/cook을 재사용하려면 해당 경로를 먼저 복원해야 한다. 최신 전체 실행물과 당시 전체 package의 동일성을 새로 인증한 것은 아니다.

프로젝트 루트에서 `Restore-File.ps1 -OriginalPath <명세의 원래 절대 경로>`를 사용한다. 이 도구는 명세의 압축본/보존본 SHA와 복원 결과 SHA를 확인하며 기존 원래 파일을 덮어쓰지 않는다. 압축본/보존본은 복원 후에도 남는다. 예:

```powershell
$entry = Get-Content './Saved/StorageCleanup_20261104/Compressed.jsonl' | Select-Object -First 1 | ConvertFrom-Json
& './Saved/StorageCleanup_20261104/Restore-File.ps1' -OriginalPath $entry.original
```

## 2026-12-04 후속 정리

| 대상 | 확인한 생성·복구 근거 | 정리 중 관측한 C: 여유 공간 증가 |
| --- | --- | --- |
| 이전 Stage 9회에서 생성된 파일 221개 | 완료된 UAT 영수증과 Stage 로그를 대조했다. 대표 패키지, 설정·저장 데이터, 진단 로그와 장부에 등재된 파일은 보존했다. | 약 7.51 GiB |
| Win64 Shipping PCH 2개와 가상 텍스처 캐시 1,287개 | Shipping UBT와 에셋 원본이 재생성한다. 에디터·Development 증분 빌드 캐시는 보존했다. | 약 2.24 GiB |
| 별도 로컬 도구의 추출 MongoDB 디버그 심볼 2개 | 원본 ZIP 항목과 각각의 SHA-256이 일치했다. 복원에는 동일 ZIP 항목을 사용한다. | 약 1.97 GiB |

원래 경로와 해시, 완료 영수증, 기록은 기존 `Saved/StorageCleanup_20261104` 장부의 `SupersededScratchStages`, `RetiredLocalUnrealCaches`, `MongoSymbols` 기록에 있다. 정리는 완료된 생성물과 검증한 복제본에 한정했다. Git/LFS 객체, 소스·에셋, 진단 보존본, 사용 중인 Python 플러그인과 OS 가상 메모리 파일은 보존했다.

## 2026-12-10 반복 UBA 오류 로그 정리

12월 8일 `Saved/Validation/BlackveinIntegration`의 종료된 UBT 실행은 `-NoUBA`가 전달된 상태에서도 `C:/ProgramData/Epic/UnrealBuildAccelerator/sessions` 아래 세션 폴더를 만들다 접근 거부를 반복했다. 당시 UBT가 쓴 `Build.log`와 `Build.json`의 합계는 9,307,768,169바이트였다.

첫 정리에서는 두 원본을 압축하고 해제 스트림의 크기와 SHA-256을 검증했다. 당시 보관본은 합계 258,789,206바이트였고 C:의 관측 여유 공간은 약 8.43GiB 늘었다. 당시 원래 경로와 해시는 `BlackveinUBTLogCompression_20261210.json`에 남아 있다.

이후 저장소 안의 기존 `Saved/Validation/BlackveinCombat/UBA`를 `-UBARootDir`로 지정한 UE 5.9 직접 UBT 빌드와 반복 빌드가 모두 종료 코드 0을 반환했다. 두 실행 로그에 세션 폴더 접근 거부가 없었다. 이는 이 저장소의 빌드 명령에서 확인한 우회이며 ProgramData 권한의 교정은 별도 범위다.

후속 요청에 따라 검은맥 광산 압축본 2개, 같은 오류를 반복한 `ResidentGreeting`과 `UAFMasterMigration_20261130`의 UBT 로그 4개, 임시 검증 로그와 자동 SDK 검사 백업을 삭제했다. 삭제 파일은 총 59개로 논리 크기는 2,516,642,405바이트였고, C:의 관측 여유 공간은 2,296,922,112바이트(약 2.14GiB) 늘었다. 압축본 2개의 활성 복원 항목은 제거했다. 삭제 경로와 해시는 `Saved/StorageCleanup_20261104/RetiredClosedRunLogs_20261210.json`에 기록했고, 로컬 플레이·전용 서버·자동 테스트 결과 보고서는 보존했다.

## 2026-12-10 종료된 검증 캐시 정리

종료된 제작·검증 9곳의 전용 Asset Registry 캐시 27개와 `ResidentGreeting`의 교체된 Zen 예약 파일, 실패한 Cook의 셰이더 캐시, 끊어진 레지스트리 참조와 빈 임시 파일을 삭제했다. 파일은 총 31개이며, C:의 관측 여유 공간은 약 1.54GiB 늘었다. 경로·크기·수정 시각·SHA-256은 `Saved/StorageCleanup_20261104/RetiredValidationCaches_20261210.json`에 기록했다. 해당 검증을 다시 실행하면 Unreal이 현재 에셋으로 캐시를 재생성한다.

현재 에디터의 증분 빌드 캐시, 최근 회피 검증에서 사용한 `ResidentGreeting/FileDDC`, 플러그인의 Python 설치 환경, 대표 Cook·패키지와 복구 자료는 보존했다. `Intermediate/UE59Verification`의 큰 성능 트레이스에는 중앙 보관본과 동일한 NTFS 파일을 가리키는 하드링크가 있어 정리 대상에서 제외했다.

## 2026-12-10 중앙 보관소의 반복 트레이스와 폐기된 Stage 정리

원격 망토의 A2/B2와 UAF 밀집 200체의 B Mode 0/1 원본 트레이스를 폐기했다. 각 실험의 변경 전후 대표 원본과 모든 반복의 측정 CSV·설정·결과를 남겼다. UAF B 트레이스의 중앙 경로와 검증 폴더 경로는 각각 같은 NTFS 파일을 가리켜 두 경로를 함께 제거했다.

`Batch129Stage1`과 `Batch129Stage3`는 Stage 실행 파일과 IoStore 목차가 이미 폐기된 상태였다. 두 Stage의 복원 목록에만 연결된 2.22GiB `.ucas` 한 개를 폐기했다. Stage 영수증과 로그, 대표 패키지 복원 매핑은 보존했다. `INDEX.csv`와 활성 복원 명세에서 해당 항목을 제거했다.

고유 파일 5개의 경로 7개를 삭제했고 C:의 관측 여유 공간은 4,357,746,688바이트(약 4.06GiB) 늘었다. 경로·크기·해시와 종료한 복원 항목은 `Saved/StorageCleanup_20261104/RetiredRepeatArchiveRuns_20261210.json`에 기록했다. 폐기한 원본이 다시 필요하면 성능 측정을 재실행하거나 새 검증 경로에서 Cook과 Stage를 실행한다.

## 2026-12-15 혼합 전투 측정 후 공간 회수

정리 시작 시 C 드라이브 여유 공간은 88.26GiB였다. 직전 최적화 6개 커밋(`5d329742..6a300d4e`)에서 새로 참조한 Git 객체의 디스크 크기 합은 885,831바이트였다. 대형 파일은 종료한 UE 검증 실행의 UserDir와 Saved, 중앙 보관소에서 확인했다. 일부는 훨씬 이전 실행에서 누적됐다. 과거 여유 공간과의 차이를 이번 전투 시험에 전부 귀속할 수 없다.

| 구분 | 정리 결과 | 유지한 자료 |
|---|---|---|
| 독립 트레이스 | 고유 원본 315개 중 이전 반복·철회·대안 실험 96개, 30,234,903,416바이트를 영구 폐기했다. | 대표 기준·개선 쌍, 원인 조사와 표본 부족 기록 219개, 46,760,977,176바이트는 중앙에 한 파일씩 남겼다. |
| 검증 텍스트 | CSV·TSV·로그·포즈 등 7,003개, 23,735,402,471바이트를 3,746,547,314바이트로 보관했다. | 6,227개 gzip과 원래 경로별 복원 명세를 남겼다. 동일 내용 776건은 보관본을 재사용했다. |
| 실행별 임시 사본 | 종료된 Network 실행에서 보관본과 해시가 같은 2,293개, 13,672,101,688바이트를 제거했다. | 실패한 시험도 종료 내역과 보관본이 맞는 중복만 정리했다. 실패 로그와 고유 증거를 남겼다. |
| 실행별 생성 파일 | WorldGridMaterial 셰이더 디버그 키 861개, 4,696,687,740바이트와 격리된 Clients·Generator 레지스트리 22개, 3,472,983,541바이트를 제거했다. | 현재 프로젝트의 증분 빌드·에셋 레지스트리·공유 DDC, 제작 자료, 복구 백업, Git/LFS 저장소는 유지했다. |

[트레이스 통계표](../Performance/Reports/Data/ProjectJ_Trace_Frame_Statistics_2026-12-15.csv)는 독립 파일 315개와 리그 복구 ZIP 안의 한 건을 구분한다. ZIP은 그대로 뒀다. 게임 315건, 렌더 168건에 유효 표본이 있다. 과거 11월 폐기 기록과 경로·해시가 같은 gzip 73개와 원본 6개는 이번에 활성 명세에서만 제외했다. 실파일이 이미 없어 회수량에 포함하지 않았다. 하드링크 별칭을 지운 것도 추가 회수로 세지 않았다.

이전 실험 중 50체·분산 배치의 일부, 이전 보행 재시험, 철회한 발 접지 시험과 반복 네트워크 시험 등을 통계로 대체했다. 폐기한 원본의 이벤트와 태스크 관계는 집계표로 재구성할 수 없다. Flow39·51, P2Trace01·CpuTrace19, PerfDec239·240 등의 원본은 보존했다. [혼합 전투 A/B 비교](../Performance/Reports/ProjectJ_MMO_Task_Insights_2026-12-15.md)의 279~282차 입력은 기존 경로에서 다시 검증했다.

`Saved/StorageCleanup_20261104`의 `LocalSpace_20261215_` 접두사 기록을 사용한다. TraceDisposition.json에는 원래 경로·별칭·크기·SHA-256·처분 근거가 있다. TracePrevious.json은 이전 색인과 복원 정보, TraceChanges.jsonl은 처리 결과다. Gzip·GzipReuse·GzipFinal·Temp·DuplicateOnly·Cache·Zip의 JSONL은 항목별 대조 기록이다. [복원 도구](Local_Archive_Policy.md)로 PerfDec240의 Client1.utrace, PerfDec241의 frames.csv, InsightsSmoke의 Smoke.utrace를 실제 복원하고 해시를 대조한 뒤 시험 사본만 지웠다.

최종 대조 때 C 드라이브 여유 공간은 157.87GiB로 시작 시점보다 69.61GiB 늘었다. 같은 시간의 다른 디스크 쓰기와 하드링크 영향이 있어 실제 여유 공간 증가는 파일 크기의 합과 다르다. 보존 트레이스 219개의 SHA-256과 위치·크기를 전수 확인하고 gzip 6,227개를 다시 스트림으로 해제해 원본 해시와 대조했다. 7,003개 원래 경로마다 한 개의 복원 항목을 확인했다.

### 중복 발생 경로와 검증

`Measure-Network.ps1`이 종료한 UE 실행의 CSV와 Mover 캡처를 Temp에서 Saved로 복사하면서 양쪽에 실파일이 남았다. 같은 드라이브에서는 모든 프로세스 종료 후 경로와 해시를 확인하며 이동하도록 변경했다. 영수증의 `source`는 최초 생성 위치이며, 소비자는 `archive`를 사용한다. 다른 드라이브에서는 복사하고 이미 있는 목적지는 덮어쓰지 않는다.

동일 드라이브 이동 18건, 동일 목적지 재사용·내용 충돌·잘못된 역할 각 6건을 작은 시험 파일로 검증했다. Python 회귀 141개가 통과했다. 다른 볼륨과 강제 중단, 새 UE 네트워크 실행은 이 변경 후 시험하지 않았다. 같은 드라이브의 이중 저장 경로를 고쳤으며, 트레이스·실행별 캐시의 보존 기간이나 자동 폐기 정책은 바꾸지 않았다.

## 외부 보관 판단

이번 정리로 공간을 확보했으므로 별도 GitHub 저장소를 즉시 만들 필요는 없다. 소스/에셋 버전 관리와 대형 진단/복구 아카이브를 구분해 보관한다. GitHub는 Git을 백업 도구로 권장하지 않고 일반 파일100MiB 제한을 둔다([공식 안내](https://docs.github.com/en/repositories/working-with-files/managing-large-files/about-large-files-on-github)). 장기 보관이 필요하면 별도 드라이브나 백업 저장소에 원본 에셋/저장소와 보관 명세·압축본·보존 payload를 함께 복사하고 복원 검증 뒤 로컬 보관량을 결정한다. 현재 원격 백업 여부와 다른 디스크 전체의 정리 가능 여부는 검증하지 않았다.
