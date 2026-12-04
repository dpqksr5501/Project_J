# Combat VFX Architecture

## Runtime boundary

The server owns hit geometry and timing through `AttackDefinition`, montage notifies, and hit validation. The authoring recipe derives the crescent contact samples and the visible mesh from the same guide. At runtime saved contact data drives gameplay independently of Niagara simulation, culling and individual particle lifetimes.

```text
AttackTag -> CombatPresentationSet -> AttackPresentationProfile -> Cue definition
Montage presentation notify -> CombatPresentationComponent -> Niagara or world mesh burst
Montage hit/release notify -> AttackDefinition contact data -> Server validation -> GameplayEffect
```

`UProject_JCombatPresentationComponent` is non-ticking. Niagara components never replicate; the server sends only a compact active-attack/loop-cue recovery state plus unreliable cue events for responsive remote presentation. It guarantees cleanup when an attack changes, ends, is cancelled, or the owner is destroyed.

## Override order

For one cue of one `AttackTag`, the resolved definition is selected in this order:

1. `CombatStyleDefinition.CombatPresentationSet` (base style)
2. `CharacterAdvancementDefinition.CombatPresentationOverrideSet` (optional advancement override)
3. `WeaponPresentationProfile.CosmeticPresentationOverrideSet` (optional explicit skin override)

An override set changes only cues it contains. This permits Demon Greatsword and Angel Greatsword to reuse the same `Attack.Greatsword.*` damage/combo definitions while replacing their trail or impact presentation. A weapon skin should normally use its override only for intentional cosmetic replacement; it must not duplicate combat data.

## Authoring

The two equipped melee styles share profiles in `WeaponSlashes`, `SkillBursts` and `BuffCasts` under `/Game/DataAssetSets/Presentation/SkillEffects`. `Scripts/Authoring/Bind-SkillEffects.py` binds the sword swings, thrusts, ground strikes, limb impacts and self casts. Each hunting species owns its swing profile next to its blueprint. Both use the same refractive Niagara system and the combat trail scalability policy. GroundPulse emits its burst from the confirmed GameplayCue location.

Tune `AttackDefinition.HitSpec.SlashReachCm` in centimeters. The weapon ribbon follows the visible grip-to-tip direction. During the active hit window, gameplay shifts the sphere sweep center half the reach along the sampled blade direction and increases the radius by the other half. Zero preserves base reach. Baked attacks store the direction with each trajectory key. Re-bake the affected attack after changing its source mesh, tip, or hit window. The particles at the edge of an accent can fade beyond the damage boundary.

Colors, scale, ribbon lifetime and offsets belong to the cue profile. Check the near-camera result with `Scripts/Validation/Verify-DirectedSkillEffectsPIE.py` and the geometric boundary with `ProjectJ.Combat.SlashReach`.

The authoring recipe also wraps the emissive output of the adopted Free Magic light materials in Unreal's EyeAdaptationInverse expression. This keeps the bright edge visible in MainWorld daylight. Smoke and rock retain their original shading. Run the recipe with commandlet rendering enabled when regenerating materials after a pack update.

Ordinary cuts use a short physical tip ribbon and a detached world-space accent. The montage starts the accent during the melee window. The temporary BladeAir sound events have been removed. Two-window flurries have a separate FollowThrough cue for their second swing. Confirmed impacts belong to the existing damage feedback path.

Left or right Ctrl with LMB uses the equipped style's existing RMB sword combo and its crescents. `Bind-CtrlWeaponChord.py` authors this chord in the Spellblade and Greatsword input data. A plain left-Ctrl tap retains the walk toggle. Spellblade Q with LMB retains its authored follow-up when Q and Ctrl are both held.

Spellblade air left click places Attack1 at the release-time aim point. Air right click places Area1 at the locked aim point, with a horizontal reach of 550 cm. A locally authoritative caster can sample the screen center at RMB input. For remote casters the server uses the bounded camera sample when available and the pawn viewpoint as a fallback. T places Area2 500 cm forward. F uses Hit1 at the kicking foot. G releases Attack2 from the authored actor-space offset (+110 cm forward, −4 cm vertical). Local +X points along the strike. Both damage stations use the same frozen frame.

Focus, Mend and Haste share the persistent GAS cue `GameplayCue.Spellblade.BuffTrail`. It attaches the project-owned local-space `/Game/Effects/ProjectJ/Combat/Buffs/NS_SpellbladeBuffSlash` to the character for the duration of the active effects. Losing the last effect, dying or tearing down the cue retires it. Run `Scripts/Validation/Verify-DirectedSkillEffectsPIE.py` to verify the real input routes, ground placement and buff lifetime in MainWorld.

Use `bFinishTrailInPlace` for finite weapon trails that initialize position on spawn and finish existing particles on deactivation. The cue captures its stop policy on activation. Normal ends, combos and interruptions detach the source at its world transform before releasing it to Niagara. The physical ribbon keeps its 85 ms tail. Smoke overlaps the rim of the detached crescent and fades with that mesh. Niagara returns pooled components on completion. A new swing gets an independent trail. During active tracking only, a transform listener on the displayed character mesh cuts off sharp turns (55 degrees of accumulated turn above a 720 degrees/s allowance). A position step over 100 cm, presentation refresh or teardown immediately removes the tracked trail. A tail already detached finishes independently. These decisions stay local to the viewer.

`Sample-BladeArcsPIE.py` records drawn grip and tip sockets in pose-source space for both equipped styles. Set `PROJECT_J_HUNT_PACK_REPORT` to a writable JSON path when running it in isolated MainWorld PIE. The adjacent `.guides.json` contains reduced curves. Review changed windows against the moving blade and merge approved entries into `Scripts/Authoring/BladeArcGuides.json`. Re-sample after edits to the swing, its window, or the base weapon. `BladeArcGuide.py` selects the contact portion, interpolates by distance and restores rigid blade length between fast samples.

The sampler slows world time during contact, preserving the configured montage rate and blend. Set `PROJECT_J_ARCS_VERIFY=1` to replay at normal speed and verify the ordered, detached, non-colliding strokes through blend-out. This mode reports mesh names or an error in the output JSON and leaves the guides untouched.

`Bind-SkillEffects.py` stamps the grip pivot, sample length and cue timing onto each burst. `ForwardSlashAssets.py` generates a tapered crescent per swing in `/Game/Effects/ProjectJ/Combat/ForwardSlash`. Spellblade Release and Greatsword R each bake three crescents into one mesh and use one cue. Their offsets separate the lines across the normal play view and their chord lengths differ. Occasional highlights and thin flakes follow the rim with ordered delays. An overlapping smoke band shares that mesh. A narrow continuous layer at its base keeps the rolling cloud shapes in contact with the outer rim. R uses the strip on its middle crescent. The blade crossing determines the angle and anchor, and the mesh keeps its world transform through the fade. Use `-ProjectJRebuildDetachedArcs` to update the arcs and their material. `-ProjectJRefreshBladeDetails -EnablePlugins=CascadeToNiagaraConverter,NiagaraToolsets` refreshes the skill details. Include NiagaraToolsets when retiring the old blade emitter. A shape digest skips unchanged imports.

`STROKE_SCALE` is 2.42 relative to the original stroke, and the chord caps at 380 cm. A deeper curve makes the silhouette easier to read. The low end of steep arcs is shortened against a level-ground estimate. `EXTRA_HOLD` (0.20 s) extends the fade independently of damage timing. Current strokes last 0.51–0.59 s and have no collision.

`families` in the binding recipe selects a shared material independently of mesh name, direction, stroke weight and timing. Longblade and Greatsword basic ground clicks share Sun, including the Longblade sprint cut. Quick, Twin and Greatsword Q use Moon. Bash and Greatsword RMB use Ember. The legacy material names identify shades of violet. Used Free Magic Niagara systems receive channel-specific violet and dark overrides. Their shard material desaturates the original textures before tinting.

Q's blade arcs sequence their glints along the crescent. Each R keeps four subdued glints near its tips across the three bands. The line, impact, close-range, wide-area and contact Niagara variants under `/Game/Effects/ProjectJ/Combat/SkillDetails` share a detail material. A single finite mesh particle in each existing system carries the spark and haze cards, so the resolved position, ground normal and Niagara pooling remain shared with the primary effect. The line cards reveal from close to far, and burst cards reveal around the local contact. The buff's existing attached system uses a subdued opening pulse. The shared materials use SoftTofu's spark and cloud textures for the crescent and spell haze. Free Magic's Flash2 mask adds a ground pulse. Staged puffs and flying facets share the existing finite detail mesh on strikes. The existing shapes provide the falloffs and the materials control the violet tint. Author the assets with `Bind-SkillEffects.py -ProjectJRefreshBladeDetails -EnablePlugins=CascadeToNiagaraConverter,NiagaraToolsets` in an isolated editor. The converter is used for authoring graphs.

Each viewer snapshots the displayed pose-source frame at the existing cue. The released mesh and server contact use the authored band dimensions for every cosmetic weapon skin. The release frame and three floor probes place the bright rim above the ground. Reuse a non-colliding mesh component per attacker and allocate a second only on overlap for a locally viewed pawn or within 15 m of a local camera. When both are occupied, replace the oldest. Each slot owns its expiry timer and unregisters independently. Custom primitive data supplies start time, duration and viewer opacity. Remote admission, prewarming, cue deduplication and the existing unreliable multicast apply. Smoothing and arrival time can change the absolute position on different viewers.

Run `Scripts/Validation/Verify-SwingContinuityPIE.py` in isolated MainWorld PIE with `PROJECT_J_HUNT_PACK_REPORT` set to an output JSON path. It captures the 2x flurry, tests slot reuse and refresh, and measures detached tails with and without pooling, on rotation and on a position jump. Check the JSON pass flag and adjacent screenshots.

1. Make an `AttackPresentationProfile` per visual attack family and assign Niagara systems to `PresentationCue.Combat.Trail`, `PresentationCue.Combat.Release`, or project-specific cue tags.
2. Add those profiles to a `CombatPresentationSet`, keyed by the stable `Attack.*` tag.
3. Assign the base set to the CombatStyle. Add only changed cues to advancement and skin override sets.
4. For a Notify State-bound trail, assign an internally looping Niagara system, check `Keep Alive Until Notify End`, and place `Project J Combat Presentation Cue` over the exact montage interval. The CueTag must match the profile. This component option tracks the spawned system; it does not make a one-shot Niagara system loop.
5. Select `Destroy Immediately On Notify End` only when no residual particle fade is wanted. Leave it off for a natural trail fade.
6. For a weapon trail, attach the Niagara system to the weapon's existing Base/Tip-authored socket contract. The Niagara asset owns endpoint sampling; gameplay trace sockets remain independent.
7. `Use Remote Spawn Budget` defaults to true, including existing saved cue definitions. Clear it only when the cue must retain its exact instant on remote views, such as a required warning. Verify that exception's cost and readability. Local-controlled/viewed owners retain immediate warm playback. This setting never changes gameplay hit timing.

### Damage on the released accent

The equipped presentation mappings were audited across 40 Spellblade and Greatsword definitions. They contain 27 crescent attacks, seven ground strikes, one kick, one elbow, one Twin2 pulse attack and three support casts. Each `EffectContact` notify belongs to a specific attack definition and montage. The recipe fits bounded stroke samples to the rendered bright bands. The server overlaps nearby pawn and boss-part collision first. It samples the floor only when there are candidates, then checks exact bodies and line of sight. The weapon trace, its rewind path and the released crescent or limb accent share the attack node's victim set. Smoke, particles and the visual fade have their own lifetime.

F samples the right foot at release and again during extension. G tests two stations along the visible traveling core, with the second 0.14 seconds after release. The dedicated server requests an evaluated socket pose for the foot contact. The damage path can run without simulating Niagara and applies the existing GAS effect.

Caps Lock + Q follow-up uses the original `/Game/Free_Magic/VFX_Niagara/NS_Free_Magic_Slash` at 1.35 times its previous scale. Four montage notifies at 0.235, 0.342, 0.457 and 0.585 seconds sample the 229.5 cm radius independently. An eligible target can take four hits of 2.5. The presentation plays one world-space effect with smoke, spirals and sparks.

After changing a crescent's mesh or timing, update its guide, run `Bind-SkillEffects.py -ProjectJBindEffectContacts` and check the saved montage and canonical trajectories. The recipe verifies the mesh probes and reconciles attack-specific notify entries. [Release contact code](../../../Source/Project_JCharacter/Private/Combat/Project_JEffectContact.cpp) · [Authoring recipe](../../../Scripts/Authoring/Bind-SkillEffects.py)

### Terrain placement

The attack definition’s GroundStrike field owns placement, reach, path length and radius. Bind-SkillEffects.py -ProjectJBuildTerrainSkills binds the server release to the frame of the authored accent. The weapon window skips these attacks. QuickFollow, ChordLunge and Greatsword LR1 start 65 cm forward and advance a 420 cm ground wave. AirLight, AirHeavy, GroundGush and Finisher resolve an expanding burst at one ground anchor. Four server samples cover its spread over 0.42 or 0.52 seconds. The local Niagara scale and damage radius are tuned together from the measured bright front. The final radii are 165 cm for AirLight, 320 cm for AirHeavy and GroundGush, and 315 cm for Finisher. Ground Pulse uses its own 350 cm warning. Its burst scale follows the warning. Each cast applies the attack’s existing GAS effect once per target, up to 16 targets. The query checks hostility, line of sight and actual capsule or boss-part contact. A covered boss part can be skipped in favor of an exposed part inside the same area. A released wave retains its own target set through combo transitions. Avatar replacement, death, equipment changes and teleports retire subsequent damage.

The wave samples eight intervals with midpoint checks. The last supported interval ends at a wall or excessive drop. Authority samples once at release and a listen server reuses those points for rendering. The existing cue event carries the authoritative origin and heading to the owning client and observers, including when the load governor suppresses optional broadcasts. Distance, visibility and per-view spawn budgets still control remote rendering. An admitted remote view fits the short-lived particles to its locally resident terrain. A moving platform can have a different pose on each machine. The spike, smoke, debris and detail materials read the height profile from Niagara custom primitive data slots 16–31. Pool reuse overwrites it before activation.

The cue multicast payload includes the ground contact. Use matching builds for server and client when checking this release. The project realtime protocol is 18 in the current source. [Cue RPC](../../../Source/Project_JCharacter/Public/Components/Project_JCombatPresentationComponent.h#L166) · [Realtime protocol](../../../Source/Project_J/Project_J.h#L15)

Verify-TerrainSkillDamagePIE.py casts equipped skills at measured GAS dummies in the Third Person map. The fixtures include multi-target waves, off-axis targets, a ramp, a step, a wall and a drop. The temporary terrain exists only in PIE.

GroundStrike, the air attacks and T project a single anchor onto a walkable surface. GroundPulse reuses the authority warning's location and normal for the impact. Body strikes, weapon ribbons, crescents and buff followers use their own designated frames. Run `Verify-GroundLinePIE.py` with `-ForceLogFlush` to check flat ground, steps, a ramp, an obstruction, a drop and an overhead platform. Epic documents the collision hit data and the tradeoff between per-particle updates and sharing instance data in its Lyra example. [Trace results](https://dev.epicgames.com/documentation/en-us/unreal-engine/traces-in-unreal-engine---overview) · [Niagara Systems as a Service](https://dev.epicgames.com/documentation/en-us/unreal-engine/niagara-systems-as-a-service)

### Package locations and relocation checks

The authored trail systems and EffectTypes live in `/Game/Effects/ProjectJ/Combat/Trails`. Project-owned followers, contact systems and effect accents live under `Buffs`, `Impacts`, `ForwardSlash` and `SkillDetails` within the same combat folder. The Free Magic and SoftTofu packages supply the source Niagara graphs, textures or masks. Account for their direct and soft references when reviewing the dependency chain. [Binding recipe](../../../Scripts/Authoring/Bind-SkillEffects.py) · [Asset provenance](../../../THIRD_PARTY_ASSETS.md)

The recorded relocation check loaded 49 destination packages, inspected hard, soft and management references, and loaded seven legacy paths. It also confirmed the `AS_Greatsword_Base` and `AS_Humanoid_Core` primary asset IDs after both moved to `/Game/DataAssetSets/AbilitySets`. The project-owned curve compression settings live under `/Game/Animation_Logic/Compression`. Keep the package redirects and saved referencers together when committing a move. A same-named package at a former path requires a reference check before it can be retired. The saved verification is `Saved/Validation/TipSlash/ContentOrganization_Verify4.json`. [Package redirects](../../../Config/DefaultEngine.ini) · [AbilitySet scan](../../../Config/DefaultGame.ini)

### Playback and authority evidence

| Coverage | Reproduction and evidence |
| --- | --- |
| Detached crescent and weapon trail | `Verify-SwingContinuityPIE.py` checks overlap and slot reuse, fixed world transforms, pooled and unpooled tails, sharp turns, and refresh. `TipSlash/ApprovedVFXWakeFinal.json` recorded two simultaneous Flurry 2 accents with zero drift. |
| Contact, aim and terrain | `Verify-EffectContactsPIE.py`, `Verify-DirectedSkillEffectsPIE.py` and `Verify-TerrainSkillDamagePIE.py` cover the bright-edge contact, F and G release, RMB aim, and ground waves. `EffectContact/ContactsFinal.json` and the combat baseline describe the tested targets. |
| Remote release and interrupted multi-hit | `Verify-TerrainStrikeNetworkPIE.py` compares server and viewer origin and contact. `Verify-TwinComboNetworkPIE.py` records four hits on normal Twin2 and two after interruption following the second strike. |

PIE and saved-asset checks cover the recorded fixtures. High latency, long-running simultaneous combat, active GPU cost and packaged inclusion require separate measurements. [Implemented skills and tested scenarios](../Reports/Hunting_Combat_Baseline_2026-12-03.md#확인한-플레이와-한계)

## Confirmed impacts

Hunting NPCs use their existing confirmed damage event. Incoming nonlethal hits use the point preserved in the confirmed Gameplay Effect context when present and fall back to the attacker's side of the capsule. An NPC's confirmed outgoing melee uses the validated contact. Incoming hit feedback uses the existing 0.18-second throttle per victim. Death presentation has its own path.

The three base NPC blueprints for Stickman, Stone Golem and Mountain Dragon select `/Game/Effects/ProjectJ/Combat/Impacts/NS_HuntContact`. Golem appearances inherit it. The project copy of Free Magic Hit2 keeps three CPU emitters for smoke, sparks and flash. They spawn up to 23 particles per contact with authored lifetimes below 0.65 s. The short burst uses an AutoRelease pool and the project-owned `NET_HuntContact` spawn-only policy (36 m distance, 24 eligible effect-type instances, non-resuming cull). The system retains up to 16 idle reusable components per world. Author it with `Bind-SkillEffects.py -ProjectJInstallContactImpact -EnablePlugins=NiagaraToolsets`. The toolset edits saved user-parameter defaults and burst inputs and is used only in the editor. Burst orientation and color are shared across surfaces. Local swing/trail cues remain montage-driven and predicted.

Confirmed NPC melee now forwards the sweep point for the validated target. The target origin is the fallback when no usable hit result is available. Both hunting NPCs and the practice target use the same local Niagara pool entry point. The legacy flare override is applied before activation only for systems that expose that parameter.

### Third Person practice target

`/Game/ThirdPerson/Lvl_ThirdPerson` has one placed `BP_TrainingDummy` near PlayerStart. The blueprint lives in `/Game/ThirdPerson/Training` and sets the scarecrow mesh and contact system on a stationary native pawn. `Build-TrainingDummy.py` assembles local wood, straw and sack meshes into one display mesh and saves the placed external actor. Its capsule is the sole gameplay collision primitive. Hit reactions animate the rendered mesh from its base and leave the capsule fixed.

The dummy uses standard GAS targeting and measures the evaluated Health GE damage through an authority-only opt-in sink. Measured modifiers leave its reference Health intact and never enter the real Health-loss event that drives death and rewards. Its world readout shows unlimited health, last damage and hit count. It has no controller, progression or reward ledger. The client animates only during the 0.40-second sway. Run `Verify-TrainingDummyPIE.py` against the saved Third Person map to exercise ordinary input, out-of-range attacks, hit response and uninterrupted attacks beyond the reference health.

## Performance rules

- Reuse the engine Niagara pool (`ProjectJ.Combat.Presentation.Pool=1`); loops use explicit ManualRelease ownership and one-shots use AutoRelease. Value 0 preserves the unpooled comparison path. Notify cancellation, attack/style replacement and world shutdown must retire the exact existing ownership before callbacks; pooled retention is not active simulation or memory returned to the OS.
- Do not tick C++ per trail frame. Use Niagara, authored bounds, culling, and scalability tiers.
- Validate owner and simulated-proxy presentation under URO, cancellation, weapon swap, death, packet loss, and relevance changes.

### Load, creation and active cost

The shared visual-asset subsystem bounds soft loading and callback delivery. It does not grant permission to create every resident cue. Remote warm loops use the existing desired-cue records and world presentation FIFO, shared with remote equipment. Only the matching attack/path/revision can apply; a matching stop before apply removes the desire. Cold loop completion follows the same cue-specific policy. Missed cold one-shots are never replayed late.

Remote warm one-shots acquire a credit at their authored instant or skip it. Live queued work has priority, and the started-tag claim prevents recovery or a later frame from replaying a skipped instant. Queued applications and these immediate remote attempts share four attempts per world per actual engine frame. Repeated or reentrant Tick calls cannot replenish count, 128 visits, or accumulated queued soft time. The queued timer targets 1ms; the first visit and a single callback can exceed it. Immediate one-shot elapsed time is outside that queued timer. This is a conservative creation-attempt policy, not an FPS target or tuned capacity figure.

Local/viewed owners, authored timing exceptions and editor preview playback retain their immediate paths. A later real Play call can promote a pending cue after a view change; there is no new camera observer that flushes all pending work. These exceptions are outside the remote creation count.

Active Niagara instance/particle/GPU cost, pool retention and warning quality require separate effective System/EffectType policies and measurements. The selected native read on 2026-11-01 found the shared vendor EffectType present, but no effective instance/global-budget cull, and `fx.Budget.Enabled=false`. The existing trail's distance override does not impose an active GPU cap. Do not change a shared vendor EffectType or enable the global FX budget as a substitute for validating a project-owned policy's cull/resume and notify lifetime.

### Current persistent trail policy

The saved Spellblade presentation profile's Trail cue selects `NS_CombatTrail` and the project-owned `NET_CombatTrail` in `/Game/Effects/ProjectJ/Combat/Trails`. The original vendor System/EffectType remain unchanged. Emitter/material/readiness data, attachment, notify semantics, the existing 2500cm distance override and fixed bounds are preserved.

The active Spellblade trail profiles let existing particles finish after emission stops. The shared ribbon uses an 85 ms particle lifetime. The separate crescent owns the smoke. The selected montage starts are authored from swing motion and stay separate from hit windows. An attack transition retires the old cue immediately and lets its existing particles finish through Niagara's completion-based pool return.

Spellblade ground light attack 3 uses `AM_Spellblade_Longblade_BasicCut03Ground`. Its saved Trail window is 0.420–0.850 seconds and its hit window is 0.600–0.850 seconds. The 0.420 start was verified by reloading the montage in a fresh Editor process. The earlier 0.483-second authoring pass was also sampled in PIE, where the third swing started its own ribbon after the second swing's tail.

Basic Greatsword resolves its Trail through `DA_CPS_Greatsword_Base` and `DA_AP_Greatsword`. That profile also lets the existing ribbon particles finish when the cue retires. Its montage ComboWindow still controls when buffered input is consumed. Keep that transition point tied to the attack motion and hit timing, and tune the visual tail in the presentation profile and Niagara system.

Rendered standalone PIE compared a single Basic Greatsword light attack with a buffered light 1 → 2 transition. After the profile change, the old Niagara component remained active at the start of light 2 and retired independently of the new cue. `ComboBlendOutWindows` and `ComboInputSubscription` passed. Rendered heavy/Q tail comparison and crowd cost at the new tuning remain separate validation.

The EffectType uses native distance significance, High updates (observed 0.25s), `DeactivateImmediateResume`, and an initial authored count of 128. Locally viewed effects remain protected by Niagara's existing linkage. The value is tunable data; eligible remote instances can exceed it between updates, local effects are exempt, and inactive/pool resources may remain allocated. It is not a measured player capacity, allocation/GPU hard cap or FPS guarantee. The same valid loop can resume when significant again; matching notify/attack retirement releases it from scalability so it cannot return later.

Apply this resume policy to explicitly owned persistent cosmetics. Finite one-shots must not acquire an unowned late-resume lifetime. `Use Remote Spawn Budget=false` exempts creation admission, not EffectType active culling: required warnings need their own appropriate payload/policy and readability validation. Attached effects use dynamic native local linkage; World-attached cues retain their creation-time force-local contract.

For repeatable offline authoring, [the native commandlet](../../../Source/Project_JCharacterEditor/Private/Authoring/Project_JNiagaraScalabilityCommandlet.cpp) accepts an absolute `-Recipe` JSON file. Its nine fields are `SourceSystem`, `DestinationSystem`, `DestinationEffectType`, `PresentationProfile`, `CueTag`, `MaxInstances`, `Frequency`, `CullReaction`, `KeepExistingDistance`. Dry-run is the default. Use the existing cue's exact source, new destination packages and an isolated unattended Editor commandlet; `-Apply` alone enables saving. Apply requires an invocation with `-SCCProvider=None`, preserves normal Git/LFS settings, saves new NET/NS before linking one profile field, and keeps a verified profile backup/partial receipt. Reports are under `Saved/Authoring/NiagaraScalability/<run id>`. Existing destinations are never overwritten and partial failures are not automatically deleted.

The 99 native checks verified actual serialized getters/consumer selection plus cull/resume, exact lease/attack end, local linkage and observer cleanup using a transient test limit of 2. This does not test 128 simultaneous active systems, GPU/pixel quality or Cook/Shipping inclusion. Preserve the earlier Basic weapon measurements and unfinished Spellblade grip/motion validation as separate evidence.


## Shared notify ownership and authoring lifetime

The shared combat-cue notify keeps one admission claim per mesh and notify instance ID before calling the presentation component. A recursive duplicate Begin cannot acquire a second token. After Niagara callbacks, only that exact claim and current source/token may publish; an End or replacement during acquisition causes the old return to release only its own token. End detaches ownership before calling into Niagara. The original Blueprint Super timing hooks remain in their original order.

Begin inspects only the current mesh's executions. Whole-map dead-mesh housekeeping follows the existing native PostGC lifecycle. While the shared notify remains alive, dead entries are detached before callbacks and their still-live component tokens are retired with pinned owners/worlds. BeginDestroy removes the delegate and weak storage without invoking Niagara during GC teardown. Normal active animation ownership and attack/owner teardown remain required; independent collection of a manually invoked notify while its owner survives is outside this added guarantee.

The existing Editor profile validation rejects untracked one-shot cues (`bLooping=false`) whose EffectType uses `DeactivateResume`, `DeactivateImmediateResume`, or `PauseResume`. One-shots may still have scalar cue tokens, but their AutoRelease Niagara component is not tracked for matching notify/attack retirement. Current-quality culling being disabled does not make a platform-wide resume reaction safe. Explicitly owned loops, non-resuming reactions and the existing no-EffectType contract remain unchanged. Validation reads saved policies; it does not assign a runtime default EffectType or modify vendor assets.

[126 implementation and focused evidence](../../Architecture/Planning/Project_J_MMO_Architecture_Work_2026-10-26.md#126차-공유-vfx-notify의-참가자별-수명과-제작-검증) covers real pooled activation reentry, exact End/replacement, shared-mesh full-GC retirement and authoring validation. These checks do not certify all GPU costs or warning readability.
