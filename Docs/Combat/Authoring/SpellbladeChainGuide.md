# 스펠블레이드 입력과 다음 공격

시작 가능 62개 · 후속 전용 75개 · 입력 연결 877개

입력 연결은 각 동작에서 받을 수 있는 명령을 센다. 같은 출발과 도착을 잇는 여러 키를 합치면 793쌍이다. 두 수치 모두 여러 기술을 묶은 콤보의 총개수와는 다르다.

[대표 콤보와 방향](SpellbladeMobility.md) · [선입력과 전환](../Architecture/ComboTiming.md)

현재 동작의 맨 오른쪽에서 키를 고른 뒤 화살표 다음 ID 행으로 이동한다. LMB는 좌클릭, RMB는 우클릭이다. /는 같은 후속을 선택할 수 있는 다른 입력이다. 같은 키도 다시 눌러야 한다.

거리는 평지 기준이다. 원본은 별도 이동 거리를 지정하지 않은 동작이다. 검흔 폭발은 기존 검흔이 있을 때만 추가로 발생한다. 방어 성공·직각 이동·기준 위치·시전 자원·재사용 시간과 입력 창은 별도로 검사한다.

저장한 에셋의 `-KitCheck` 결과를 사용한다. [생성기](../../../Scripts/Authoring/Write-SpellbladeGuide.py)에 검사 JSON 경로를 넘겨 갱신한다. 직접 편집하지 않는다.

## 시작 가능

| 기술 ID | 시작 키 | 이동과 접촉 | 검흔 | 다음 키 → 기술 ID |
|---|---|---|---|---|
| SprintAttack | 질주 중 LMB | 전 6m 경로 | — | LMB / Shift+LMB → Light01 · Q → QuickSkill · RMB → RightAttack · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR |
| AirHeavy | 공중 RMB | 원본 | — | 종료 |
| AirLight | 공중 LMB | 원본 | — | 종료 |
| DownCut | 공중 V | 원본 | — | 종료 |
| Light01 | LMB | 원본 | — | LMB → Light02 · LMB+RMB → ChordLunge · Shift+F → Eclipse · E → Flurry_1 · Shift+Q → Orbit · F → Kick · W+E → StarRun · Q → QuickSkill · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · V → Crescent · S+G → Ward · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR · A+G → FootL · D+G → FootR · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn |
| RightAttack | RMB | 원본 | 폭발 | LMB / Shift+LMB → Slipcut · Q → Mirror · W+E → StarRun · S+F → Sever · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR |
| QuickSkill | Q | 원본 | 가로 검흔 | Q 유지+LMB / LMB → QuickFollow · F / W+F → Pierce · Shift+F → Eclipse · RMB → RightAttack · A+E → WeaveL · D+E → WeaveR · A+G → FootL · D+G → FootR · Shift+A+F → RailL · Shift+A+Q → ShadeL · Shift+D+F → RailR · Shift+D+Q → ShadeR · Shift+S+F → Fade · Shift+W+F → Dawn |
| ChargeRelease | R | 원본 | 폭발 | T → Finisher · Shift+G → Horizon |
| Finisher | T | 원본 | — | 종료 |
| ChordLunge | LMB+RMB | 전 10m 경로 | 가로 검흔 | R → ChargeRelease · Shift+F → Eclipse · F → Needle · E → Flurry_1 |
| Kick | F | 원본 | 가로 검흔 | LMB / Shift+LMB → Skewer · RMB → KickMoon · E → Flurry_1 · Shift+F → Eclipse |
| Flurry_1 | E | 원본 | 가로 검흔 | LMB / E → Flurry_2 · Shift+Q → Orbit · Shift+F → Eclipse · RMB → Revolve · W+E → StarRun · Shift+R → Rift · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR · A+E → RakeL · A+G → FootL · D+E → RakeR · D+G → FootR · S+E → Vacate · Shift+A+F → RailL · Shift+A+Q → ShadeL · Shift+D+F → RailR · Shift+D+Q → ShadeR · Shift+E → Skip · Shift+S+F → Fade · Shift+W+F → Dawn · V → Crescent · W+Q → Glide |
| Focus | Z | 원본 | — | 종료 |
| Mend | X | 원본 | — | 종료 |
| Haste | C | 원본 | — | 종료 |
| ShortDash | G | 전 5m 종점 | 가로 검흔 | LMB → Light01 · Q → QuickSkill · W+Q → Pursuit · Shift+F → Eclipse · A+Q → VeilL · D+Q → VeilR · F → Breakout · RMB → RightAttack · E → Flurry_1 |
| Bash1 | Caps+E | 전 6m 경로 | — | Caps+E / E / LMB → Bash2 · RMB → Split · Q → QuickSkill · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · A+E → RakeL · A+G → FootL · D+E → RakeR · D+G → FootR · W+E → NeedleRain |
| Twin1 | Caps+Q | 전 7m 경로 | 가로 검흔 | Caps+Q / Q / RMB → Twin2 · Shift+Q → Orbit · F → Gyre · Shift+F → Eclipse · A+G → FootL · D+G → FootR |
| GroundGush | Caps+V | 전 20m 경로+종점 | 이동 검흔 | F → Wake · R → Hammer · S+V → MistOut · Shift+T → Nightfall |
| Eclipse | Shift+F | 전 21m 경로 | 이동 검흔 | LMB / Shift+LMB → Sweep · RMB → Reprise · F / Shift+F / W+F → Afterstep · E → Flurry_1 · Shift+Q → Orbit · V → Recall · G → RearArc · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR · A+R → WindL · D+R → WindR · Shift+A+F → RailL · Shift+A+Q → ShadeL · Shift+D+F → RailR · Shift+D+Q → ShadeR · Shift+S+F → Fade · Shift+W+F → Dawn |
| Orbit | Shift+Q | 전 15m 경로 | 이동 검흔 | LMB / Shift+LMB → Turning · E → Flurry_1 · T → Finisher · Caps+G → Void · S+G → Ward · Shift+A+F → RailL · Shift+A+Q → ShadeL · Shift+D+F → RailR · Shift+D+Q → ShadeR · Shift+S+F → Fade · Shift+W+F → Dawn |
| Phantom | Shift+E | 전 19m 경로 | — | E / LMB / Shift+LMB → Flurry_2 · R → ChargeRelease · S+F → Sever |
| Rift | Shift+R | 전 1.7m 종점 | 폭발 | T → Finisher · LMB / Shift+LMB → Light01 |
| Nightfall | Shift+T | 전 1.15m 종점 | — | 종료 |
| Horizon | Shift+G | 전 34m 경로 | 이동 검흔 | LMB / Shift+LMB → Sweep · E → Flurry_1 · Shift+F → Eclipse · Q → QuickSkill · G → RearArc · Caps+G → Void · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · A+F → BreakL · D+F → BreakR |
| Flash | Shift+LMB | 전 11m 경로 | 가로 검흔 | Q 유지+LMB / LMB / Shift+LMB → QuickFollow · F / W+F → Pierce · Shift+F → Eclipse |
| Pierce | W+F | 전 15m 경로 | — | R → ChargeRelease · LMB / Shift+LMB → Light01 · Shift+Q → Orbit |
| Sever | S+F | 후 14m 경로 | 이동 검흔 | Shift+G → Horizon · Q → QuickSkill · RMB → WakeWave · Caps+R → Gate · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR |
| FlankL | A+F | 좌 13m 경로 | 이동 검흔 | LMB / Shift+LMB → Light02 · Q → QuickSkill · RMB → Turning · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR |
| FlankR | D+F | 우 13m 경로 | 이동 검흔 | LMB / Shift+LMB → Light02 · Q → QuickSkill · RMB → Turning · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR |
| Pursuit | W+Q | 전 16m 종점 | 이동 검흔 | Q 유지+LMB / LMB / Shift+LMB → QuickFollow · F / W+F → Pierce · Shift+F → Eclipse |
| Reflux | S+Q | 후 12m 경로 | — | Shift+F → Eclipse · R → ChargeRelease · RMB → WakeWave · S+G → Ward |
| VeilL | A+Q | 좌 9m 이동 | — | Q 유지+LMB / LMB / Shift+LMB → QuickFollow · F / W+F → Pierce · Shift+F → Eclipse · V → Emerge · RMB → CrossBack · E → Flurry_1 · A+F → FlankL · D+F → FlankR · Caps+R → Gate |
| VeilR | D+Q | 우 9m 이동 | — | Q 유지+LMB / LMB / Shift+LMB → QuickFollow · F / W+F → Pierce · Shift+F → Eclipse · V → Emerge · RMB → CrossBack · E → Flurry_1 · A+F → FlankL · D+F → FlankR · Caps+R → Gate |
| HalfMoon | S+RMB | 후 9m 경로 | 이동 검흔 | Q → QuickSkill · Shift+F → Eclipse · RMB → WakeWave · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR |
| StarRun | W+E | 전 22m 경로 | 이동 검흔 | E → StarFall · RMB → Reprise · LMB / Shift+LMB → Sweep · Q → QuickSkill · G → RearArc · Caps+R → Gate · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn |
| Ebb | S+E | 후 13m 경로 | 이동 검흔 | R → ChargeRelease · Shift+F → Eclipse · LMB / Shift+LMB → Light01 · RMB → WakeWave · V → Crescent |
| WeaveL | A+E | 좌 12m 경로 | 이동 검흔 | E / LMB / Shift+LMB → Flurry_2 · RMB → RightAttack · R → ChargeRelease |
| WeaveR | D+E | 우 12m 경로 | 이동 검흔 | E / LMB / Shift+LMB → Flurry_2 · RMB → RightAttack · R → ChargeRelease |
| SkyDivide | W+R | 전 24m 종점 | 이동 검흔 | RMB → RightAttack · T → Finisher · R → ChargeRelease |
| Dusk | S+R | 후 16m 경로 | 폭발 | Shift+G → Horizon · Q → QuickSkill · Shift+V → Fork · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · A+V → DrawL · D+V → DrawR |
| HaloL | A+R | 좌 16m 경로 | 이동 검흔 | RMB → Corona · LMB / Shift+LMB → Turning · E → Flurry_1 |
| HaloR | D+R | 우 16m 경로 | 이동 검흔 | RMB → Corona · LMB / Shift+LMB → Turning · E → Flurry_1 |
| Crescent | V | 전 19m 경로 | 이동 검흔 | RMB → Recall · Q / V → Refract · Shift+F → Eclipse · Shift+Q → Orbit · A+V → DrawL · D+V → DrawR · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · A+F → BreakL · D+F → BreakR · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn |
| Fork | Shift+V | 전 26m 경로 | 이동 검흔 | Q → Reverse · G → RearArc · Shift+F → Eclipse · E → Flurry_1 · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn |
| Ward | S+G | 후 1.2m 반격 | — | LMB / Shift+LMB → Riposte (방어 성공) · RMB → WakeWave · S+F → Sever · W+V → Flashpoint (방어 성공) |
| Gate | Caps+R | 전 16m 경로 | 이동 검흔 | LMB / Shift+LMB → Converge · E → Traverse · Shift+Q → Orbit · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn |
| Void | Caps+G | 전 14m 경로+종점 | — | RMB → Collapse · R → Rupture · Shift+G → Horizon |
| MistIn | W+G | 전 15m 이동 | — | V / LMB / Shift+LMB → Emerge · RMB → CrossBack · E → Flurry_1 · A+F → FlankL · D+F → FlankR · Caps+R → Gate · F → Pierce · Shift+F → Eclipse |
| MistOut | S+V | 후 15m 이동 | — | V / LMB / Shift+LMB → Emerge · RMB → CrossBack · E → Flurry_1 · A+F → FlankL · D+F → FlankR · Caps+R → Gate · F → Pierce · Shift+F → Eclipse · W+V → Chase |
| DrawL | A+V | 좌 17m 경로 | 이동 검흔 | LMB / Shift+LMB → Turning · RMB → CrossBack · Q → Refract · F → HollowThrust · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · R → Stitch |
| DrawR | D+V | 우 17m 경로 | 이동 검흔 | LMB / Shift+LMB → Turning · RMB → CrossBack · Q → Refract · F → HollowThrust · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · R → Stitch |
| Sundering | W+V | 전 30m 경로 | 이동 검흔 | RMB → CrossBack · LMB / Shift+LMB → Sweep · F → FallingStar · Q → Sidewind · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · A+F → BreakL · D+F → BreakR · Shift+E → Skip |
| HookL | A+G | 좌 12m 경로 | — | LMB / Shift+LMB → Emerge · RMB → RearArc · V → Sundering · Q → Spiral · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR |
| HookR | D+G | 우 12m 경로 | — | LMB / Shift+LMB → Emerge · RMB → RearArc · V → Sundering · Q → Spiral · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR |
| BlackSun | Caps+F | 전 8m 경로+종점 | 폭발 | LMB / Shift+LMB → Spiral · R → Zenith · G → FallingStar |
| Dawn | Shift+W+F | 전 24m 경로 | 이동 검흔 | A+F → BreakL · A+G → FootL · D+F → BreakR · D+G → FootR · LMB → Light01 · Q → Crossing · R → Stitch · S+G → Ward · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · V → Refract |
| Fade | Shift+S+F | 후 17m 경로 | 이동 검흔 | A+G → FootL · D+G → FootR · E → Flurry_1 · LMB → Light01 · S+G → Ward · Shift+A+F → RailL · Shift+D+F → RailR · Shift+W+F → Dawn · W+V → Chase |
| ShadeL | Shift+A+Q | 좌 16m 이동 | — | A+R → WindL · D+R → WindR · LMB → Quiet · V → Crescent |
| ShadeR | Shift+D+Q | 우 16m 이동 | — | A+R → WindL · D+R → WindR · LMB → Quiet · V → Crescent |
| RailL | Shift+A+F | 좌 22m 경로 | 이동 검흔 | A+G → FootL · D+G → FootR · F → Sheath · LMB → Light01 · RMB → Fold · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn · V → Crescent |
| RailR | Shift+D+F | 우 22m 경로 | 이동 검흔 | A+G → FootL · D+G → FootR · F → Sheath · LMB → Light01 · RMB → Fold · Shift+A+F → RailL · Shift+S+F → Fade · Shift+W+F → Dawn · V → Crescent |

## 후속 전용

| 기술 ID | 시작 키 | 이동과 접촉 | 검흔 | 다음 키 → 기술 ID |
|---|---|---|---|---|
| Light02 | — | 원본 | 가로 검흔 | LMB → Light03 · LMB+RMB → ChordLunge · Shift+F → Eclipse · RMB → RightAttack · Shift+E → Phantom · F → Kick · A+R → HaloL · D+R → HaloR · R → ChargeRelease · Caps+R → Gate · Shift+V → Fork · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR · A+G → FootL · D+G → FootR · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn · V → Crescent |
| Light03 | — | 원본 | 폭발 | F → Overtake · RMB → Backlash · Shift+F → Eclipse · Shift+Q → Orbit · Caps+G → Void · V → Crescent · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR |
| QuickFollow | — | 전 8m 경로 | 가로 검흔 | E → Undertow · RMB → Scatter · W+E → StarRun · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn |
| Flurry_2 | — | 원본 | — | LMB / E → Flurry_3 · Shift+Q → Orbit · S+F → Sever · R → ChargeRelease · F → Vault · A+E → WeaveL · D+E → WeaveR · S+R → Dusk · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR · A+G → FootL · D+G → FootR · S+E → Vacate · Shift+A+F → RailL · Shift+A+Q → ShadeL · Shift+D+F → RailR · Shift+D+Q → ShadeR · Shift+E → Skip · Shift+S+F → Fade · Shift+W+F → Dawn · V → Crescent · W+E → NeedleRain · W+Q → Glide |
| Flurry_3 | — | 원본 | — | LMB / E → Flurry_4 · Shift+Q → Orbit · Shift+R → Rift · RMB → FinalEdge · S+R → Dusk · A+E → RakeL · A+G → FootL · D+E → RakeR · D+G → FootR · S+E → Vacate · Shift+A+F → RailL · Shift+A+Q → ShadeL · Shift+D+F → RailR · Shift+D+Q → ShadeR · Shift+E → Skip · Shift+S+F → Fade · Shift+W+F → Dawn · V → Crescent · W+E → NeedleRain · W+Q → Glide |
| Flurry_4 | — | 원본 | 폭발 | 종료 |
| Bash2 | — | 원본 | 가로 검흔 | Caps+E / E / LMB → Bash3 · Shift+F → Eclipse · RMB → RightAttack · Shift+Q → Orbit · A+G → FootL · D+G → FootR · S+E → Vacate · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn · W+E → NeedleRain · W+Q → Glide |
| Bash3 | — | 원본 | — | Caps+E / E / LMB → Bash4 · Shift+R → Rift · W+E → StarRun · T → Finisher · A+E → RakeL · D+E → RakeR · Shift+E → Skip |
| Bash4 | — | 원본 | 폭발 | 종료 |
| Twin2 | — | 원본 | — | 종료 |
| Sweep | — | 전 5m 경로 | 폭발 | E → Flurry_1 · RMB → RightAttack · Q → QuickSkill · Shift+R → Rift · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · Shift+A+F → RailL · Shift+A+Q → ShadeL · Shift+D+F → RailR · Shift+D+Q → ShadeR · Shift+S+F → Fade · Shift+W+F → Dawn |
| Reprise | — | 후 8m 경로 | 폭발 | R → ChargeRelease |
| Afterstep | — | 전 18m 경로 | 이동 검흔 | LMB / Shift+LMB → Sweep · RMB → Reprise · Q → QuickSkill · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · A+R → WindL · D+R → WindR · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn |
| Turning | — | 전 6m 경로 | 폭발 | LMB / Shift+LMB → Light01 · R → ChargeRelease · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR |
| Overtake | — | 전 18m 경로 | 이동 검흔 | LMB / Shift+LMB → Sweep · RMB → Reprise · E → Flurry_1 · W+G → MistIn · S+V → MistOut · A+V → DrawL · D+V → DrawR |
| Backlash | — | 후 10m 경로 | 폭발 | Q → QuickSkill · Shift+G → Horizon · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR |
| Slipcut | — | 우 8m 경로 | 가로 검흔 | LMB / Shift+LMB → Light02 · R → ChargeRelease · F → Kick |
| Mirror | — | 좌 10m 경로 | 이동 검흔 | R → ChargeRelease · E → Flurry_1 · LMB / Shift+LMB → Turning |
| Skewer | — | 전 12m 경로 | — | Q → QuickSkill · R → ChargeRelease · LMB / Shift+LMB → Light01 · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR |
| KickMoon | — | 후 6m 경로 | 폭발 | W+E → StarRun · Q → QuickSkill · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR |
| Undertow | — | 전 15m 경로 | — | E / LMB / Shift+LMB → Flurry_2 · RMB → RightAttack |
| Scatter | — | 후 7m 종점 | 폭발 | Shift+G → Horizon · Q → QuickSkill · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR |
| Breakout | — | 전 11m 경로 | 이동 검흔 | LMB / Shift+LMB → Turning · RMB → Reprise · E → Flurry_1 |
| Revolve | — | 우 10m 경로 | 이동 검흔 | LMB / Shift+LMB → Light03 · E → Flurry_2 · R → ChargeRelease |
| Vault | — | 전 13m 경로 | 이동 검흔 | E → Flurry_3 · LMB / Shift+LMB → Light03 · RMB → Reprise |
| FinalEdge | — | 후 2m 종점 | 폭발 | 종료 |
| Needle | — | 전 14m 경로 | 이동 검흔 | LMB / Shift+LMB → Sweep · RMB → RightAttack |
| Split | — | 좌 9m 경로 | 이동 검흔 | E / LMB / Shift+LMB → Bash2 · RMB → RightAttack |
| Gyre | — | 전 14m 경로 | 이동 검흔 | RMB → Twin2 · LMB / Shift+LMB → Turning · R → ChargeRelease |
| StarFall | — | 전 10m 종점 | 폭발 | LMB / Shift+LMB → Light01 · Shift+F → Eclipse · T → Finisher |
| Corona | — | 전 1.4m 종점 | 폭발 | 종료 |
| Recall | — | 기준 후 16m 경로 | 폭발 | E → Flurry_1 · R → ChargeRelease · Shift+Q → Orbit |
| Refract | — | 전 16m 경로 | 가로 검흔 | Shift+G → Horizon · Shift+F → Eclipse · Caps+R → Gate · Q / LMB / Shift+LMB → ThirdFlash · RMB → CrossBack · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · A+F → BreakL · D+F → BreakR · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn |
| Reverse | — | 직전 후 12m 경로 | 이동 검흔 | Shift+F → Eclipse · RMB → RightAttack · S+G → Ward |
| RearArc | — | 직전 후 13m 경로 | 폭발 | LMB / Shift+LMB → Light01 · E → Flurry_1 · Caps+G → Void |
| Riposte | — | 전 14m 경로 | 이동 검흔 | E → Flurry_1 · R → ChargeRelease · Shift+F → Eclipse · Shift+E → Phantom · W+V → Flashpoint (방어 성공) |
| WakeWave | — | 후 10m 경로 | 가로 검흔 | V → Crescent · Shift+V → Fork · Shift+G → Horizon · A+V → DrawL · D+V → DrawR |
| Converge | — | 제자리 종점 | 가로 검흔 | E → Traverse · R → ChargeRelease · Caps+G → Void · Caps+F → BlackSun |
| Traverse | — | 전 20m 경로 | 이동 검흔 | LMB / Shift+LMB → Converge · G → RearArc · Shift+Q → Orbit · Shift+A+F → RailL · Shift+A+Q → ShadeL · Shift+D+F → RailR · Shift+D+Q → ShadeR · Shift+S+F → Fade · Shift+W+F → Dawn |
| Collapse | — | 제자리 종점 | 폭발 | Shift+Q → Orbit · T → Finisher · Shift+E → Phantom |
| Rupture | — | 전 23m 경로+종점 | 폭발 | T → Finisher · Shift+F → Eclipse · Shift+T → Nightfall |
| CrossBack | — | 후 9m 경로 | 폭발 | V → Crescent · Shift+G → Horizon · Q → Sidewind · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR |
| HollowThrust | — | 전 17m 경로 | 이동 검흔 | LMB / Shift+LMB → Sweep · RMB → CrossBack · E → Flurry_1 |
| Sidewind | — | 좌 14m 경로 | 이동 검흔 | LMB / Shift+LMB → Emerge · F → HollowThrust · Shift+Q → Orbit |
| Emerge | — | 전 7m 경로 | 폭발 | LMB / Shift+LMB → Light02 · Q → QuickSkill · Shift+F → Eclipse · W+Q → Pursuit · A+Q → VeilL · D+Q → VeilR · Shift+A+F → RailL · Shift+A+Q → ShadeL · Shift+D+F → RailR · Shift+D+Q → ShadeR · Shift+S+F → Fade · Shift+W+F → Dawn |
| FallingStar | — | 전 20m 경로 | 이동 검흔 | R → Zenith · T → Finisher · LMB / Shift+LMB → Turning · A+R → WindL · D+R → WindR |
| Zenith | — | 제자리 종점 | 폭발 | T → Finisher · Shift+G → Horizon |
| ThirdFlash | — | 전 14m 경로 | 폭발 | E → Flurry_1 · Shift+Q → Orbit · Shift+F → Eclipse · A+F → BreakL · D+F → BreakR · Shift+A+F → RailL · Shift+A+Q → ShadeL · Shift+D+F → RailR · Shift+D+Q → ShadeR · Shift+S+F → Fade · Shift+W+F → Dawn |
| Spiral | — | 전 11m 경로 | 이동 검흔 | E → Flurry_1 · RMB → RightAttack · R → ChargeRelease |
| FootL | — | 좌 4m 경로 | — | E → Flurry_1 · LMB → Light01 · RMB → RightAttack · S+G → Ward · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn |
| FootR | — | 우 4m 경로 | — | E → Flurry_1 · LMB → Light01 · RMB → RightAttack · S+G → Ward · Shift+A+F → RailL · Shift+D+F → RailR · Shift+S+F → Fade · Shift+W+F → Dawn |
| NeedleRain | — | 전 18m 경로 | 이동 검흔 | E → Flurry_3 · R → Downstroke |
| RakeL | — | 좌 15m 경로 | 이동 검흔 | E → Flurry_3 · F → Sheath · Q → Crossing |
| RakeR | — | 우 15m 경로 | 이동 검흔 | E → Flurry_3 · F → Sheath · Q → Crossing |
| Vacate | — | 후 12m 경로 | — | LMB → Light01 · W+V → Chase |
| Skip | — | 전 23m 경로 | 이동 검흔 | A+F → BreakL · D+F → BreakR · V → Refract |
| Glide | — | 전 12m 이동 | — | LMB → Quiet · V → Crescent |
| BreakL | — | 직전 좌 20m 경로 | 이동 검흔 | F → HollowThrust · RMB → Fold · Shift+G → LongNight (직각 이동) |
| BreakR | — | 직전 우 20m 경로 | 이동 검흔 | F → HollowThrust · RMB → Fold · Shift+G → LongNight (직각 이동) |
| Fold | — | 횡단 반대 18m 경로 | 폭발 | LMB → Light01 · S+R → ScatterStep |
| Stitch | — | 전 11m 경로 | 가로 검흔 | Q → Crossing · R → Still |
| Sheath | — | 전 6m 종점 | 폭발 | A+G → FootL · D+G → FootR · E → Flurry_1 · LMB → Quiet |
| WindL | — | 좌 16m 경로 | 가로 검흔 | E → Flurry_1 · S+R → ScatterStep |
| WindR | — | 우 16m 경로 | 가로 검흔 | E → Flurry_1 · S+R → ScatterStep |
| ScatterStep | — | 후 14m 경로 | — | LMB → Light01 · W+V → Chase |
| Chase | — | 전 26m 경로 | 이동 검흔 | F → HollowThrust · R → Downstroke · S+V → Moonset |
| Crossing | — | 전 17m 경로 | 이동 검흔 | LMB → Light01 · R → Downstroke · Shift+G → LongNight (직각 이동) |
| Downstroke | — | 전 12m 종점 | 폭발 | F → Wake · LMB → Light01 |
| Quiet | — | 전 5m 경로 | — | A+G → FootL · D+G → FootR · E → Flurry_1 |
| Flashpoint | — | 전 22m 경로 | 이동 검흔 | S+V → Moonset · V → Refract |
| Hammer | — | 전 8m 종점 | 폭발 | R → Still · S+V → MistOut |
| Wake | — | 전 19m 경로 | 이동 검흔 | LMB → Light01 · R → Hammer |
| LongNight | — | 전 32m 경로 | 이동 검흔 | F → HollowThrust · R → Still · S+V → Moonset |
| Moonset | — | 후 10m 경로 | 폭발 | Q → QuickSkill · W+V → Chase |
| Still | — | 제자리 종점 | 폭발 | 종료 |
