# OG-184 host inventory for the production world load (OG-151)

Snapshot: `port/` at `9e371f9`. Every number below was produced by the scripts in this directory,
not estimated. `host_inventory.json` has one record per pure-virtual method. Rebuild both files with:

```
python parse_hosts.py <port> raw.json            # 117 interfaces, 1590 pure virtuals, implementers
python impls.py raw.json impl.json               # per method: production / test overrides and their kind
python build_inventory.py <port> <games/gangstar-wch/config/functions.tsv> raw.json impl.json records.json
python final.py records.json host_inventory.json tables.md
python anchors.py host_inventory.json anchors.md
python verify.py host_inventory.json             # consistency checks: ids, one cluster per open method, acyclic deps
python xcheck.py <port> raw.json                 # independent regex count of "= 0;" declarations (1590)
```

## How the inventory was computed

* **Interfaces.** Every class in `port/*.h` with a pure virtual (`virtual ... = 0;`, plus the one
  `override = 0` redeclaration `RetailPlayerObjectHost::switchCombatAnimation`). That gives 117
  interfaces and 1590 methods. An independent regex count gives the same 1590. No `= 0` virtual exists
  outside `retail_*.h`, except `gameloft_blend_mode_handler` (gameswf_ext.h).
* **Implementations.** Every class in `port/` and `port/tests/` whose transitive bases include the interface.
  This includes nested and local test classes, out-of-class definitions, and the two override macros
  `OG158_UNREACHED` (retail_world_load.cpp) and `OG115_NO` (retail_events.cpp). Each override body is
  classified as follows:
  * `notReached`: `unreached` / `notReached` / `unexpected`.
  * `teardown`: the rig's `TEARDOWN`.
  * `throw`: a single throwing statement, or a `[[noreturn]]` helper of port such as `unbound`, `notOwned` or `unported`.
  * `mixed`: a throwing branch plus other code.
  * `frontier`: the session forwards to its frontier.
  * `hook`: `RetailMissionScriptHost` forwards to a `RetailMissionHooks` / `RetailTravelHooks` `std::function`.
  * `recorded`: writes a trace line.
  * `empty`.
  * `real`.
* **Backing** (per method):
  * `native`: a library class in `port/retail_*` implements the method with a non-throwing body.
    Fallback classes are excluded, and a session validation throw still counts as native.
  * `partial`: the library override has a throwing branch.
  * `hook` and `frontier`: see the override kinds above.
  * `app`: only `vulkan.cpp`, `city_view.cpp` or `menu_runtime.cpp` implement the method.
  * `fallback`: only `RetailWantedState::NativeHost`, the script-index `IndexCreators` or the radio
    `NoVehicleHost` implement it.
  * `throws`: production overrides exist, and all of them throw.
  * `none`: there is no production override.
* **Role.** An interface is a *seam* when the port's own classes implement it: at least 75% native, or
  all methods native or partial. Examples: `RetailCharacter`, `RetailAiNpc`, `RetailSaveTarget`. There
  are 46 seam interfaces with 344 methods. Their 21 non-native methods are native partial branches (last
  table), not host methods. The other 71 interfaces are *host* interfaces with 1246 methods. 70 of those
  methods are already native, almost all of them the session's own steps. The **open host methods**, the
  inventory, are the remaining **1176**.
* **Phase** (load / teardown / frame). The evidence is `tests/retail_world_load.cpp`, the
  original-execution world-load and session rig (the og170/og171 trace).
  * `load`: a rig override that records an original endpoint, or that is implemented without an
    unreached marker.
  * `teardown`: `TEARDOWN`.
  * `frame`: unreached, or an interface the rig never implements.
  * Two corrections apply:
    1. The production step 9 runs the real `RetailPlayerObject::switchContext` 0x301a75
       (`retail_player_object.cpp:631`). The rig does not run it. Its 13 host calls are therefore `load`,
       although the rig marks them unreached.
    2. WORLD_LOAD.md states that RetailRocketObjectHost, RetailExplosionHost, RetailWeaponHost,
       RetailSpawnPointHost and `decodePreloadSound` are not reached by the retail load. They are
       `frame`, although the rig implements some of their bodies.
* **Original callee.** These are the `Class::method` names and addresses in the declaration's own comment
  (or its comment block). They are checked against `functions.tsv` (`verified_in_functions_tsv`, plus
  `candidates` for overloads). A callee is `cited` when its address or exact name appears in production
  code outside every host declaration, and outside throw / `unbound` / "not ported" / host-call sites.
  The JSON lists the cited `file:line symbol`s as native-owner candidates. `uncited` means no native
  code names the callee: this is the deeper-blocker signal. `unknown` means the comment names no class
  callee (a field read, `vt+` call or bare description), which applies to 502 open methods.
  `owner_class` is the callee's original class, and `native_owner` is the port component of that class
  (manual table in `final.py`).

## Totals

| Quantity | Count |
| --- | ---: |
| Interfaces with pure virtuals | 117 |
| Pure-virtual methods | 1590 |
| Seam interfaces / methods (port classes implement them) | 46 / 344 |
| Host interfaces / methods | 71 / 1246 |
| Host methods already native (session steps, RetailPlayerCameraHost, RetailMissionScriptHost real branches) | 70 |
| **Open host methods** | **1176** |
| of which world (load + GS3DStuff::update) / front-end menus (RetailMenuHost, RetailMenuMapHost, RetailRenderFXHost) | 1114 / 62 |
| by backing: none / app / throws / partial / hook / frontier / fallback | 804 / 150 / 100 / 47 / 40 / 22 / 13 |
| by phase: load / teardown / frame | 87 / 15 / 1074 |
| The 12 interfaces WORLD_LOAD.md names ("~380"): total / open | 371 / 363 |
| Callee cited natively / not cited (deeper blocker) / no class callee named | 423 / 251 / 502 |
| Open methods on interfaces with an application (vulkan.cpp / city_view.cpp) duplicate | 379 |
| Clusters | 45 (10..40 methods each) |

The "~380" of WORLD_LOAD.md is exactly the 12 interfaces it lists:

| Interface | Count |
| --- | ---: |
| `RetailVehicleHost` | 90 |
| `RetailControlHost` | 61 |
| `RetailPlayerObjectHost` | 40 |
| `RetailLevelObjectKindsHost` | 34 |
| `RetailNpcHost` | 27 |
| `RetailCameraHost` | 25 |
| `RetailWeaponHost` | 24 |
| `RetailExplosionHost` | 18 |
| `RetailRocketObjectHost` | 15 |
| `RetailSpawnPointHost` | 15 |
| `RetailWantedHost` | 13 |
| `RetailCharacterHost` | 9 |
| **Total** | **371** |

The real open surface is about three times that. The 12 leave out:

* `RetailScriptHost`: 148 open. Production `RetailMissionScriptHost` is 63 `unbound` throws, 45 partial
  bodies and 40 `std::function` hooks bound in vulkan.cpp.
* `RetailPlayerHost`: 51. It is the base of `RetailPlayerObjectHost`, so the production Player host has
  91 methods.
* `RetailSideMissionHost`: 66.
* The NPC combat hosts: 56.
* The AI hosts: 39.
* Mission, revive, reward and mission manager: 72.
* Contacts and visibility: 33.
* Save and preferences: 33.
* Rockets: 32.
* `RetailSessionBoundary` with its bullet host: 25.
* The front-end menus: 62.

## Minimum set for vulkan.cpp to construct RetailSessionHost and run the load

Three tiers, smallest first:

1. **Called during the load: 87 open methods, plus 15 at teardown.** The table is under "Minimum world-load
   set" below. By cluster:

   | Cluster | Methods |
   | --- | ---: |
   | K01 | 27 |
   | K04 | 16 |
   | K02 | 14 |
   | K28 | 11 |
   | K08 | 7 |
   | K03 | 4 |
   | K17 | 4 |
   | K27 (production since OG-195) | 3 |
   | K30 (`RetailMissionHost::setText`; production since OG-217) | 1 |

   The 15 teardown methods (`~Vehicle` / NPC destruction) are 10 in K08, 4 in K17 and 1 in K12.

   By backing, the 87 are 62 none, 22 frontier, 2 fallback (`constructNode`, `getRealTime`) and 1 app.
   The 22 frontier methods are bind-only: WORLD_LOAD.md table A names a native component for each.
   15 of the 87 call a callee that no native code cites:
   * Lock's `getInstance` / `setTarget` behind `RetailPlayerTargetHost`;
   * CHudManager `showCash` / `retroEffect`;
   * the sky texture block `updateContextSky`;
   * the GS3DStuff `SetMaterialFiltering` / `SetCulling` texture-layer and culling state;
   * the loadGame PlayerTest / WeaponManager / AchievementManager words.
2. **Must exist as objects (construction closure): 534 open methods on 29 interfaces.**
   * `RetailSessionOwners` needs the frontier, the boundary and the hosts the boundary returns, plus
     `RetailControlHost` (61 methods, none called during the load).
   * `RetailWorldLoadOwners` needs the target, highlight, factory and timer hosts.
   * `RetailCanonicalCreatorOwners` needs the vehicle, character, npc, kinds, weapon, explosion and rocket hosts.
   * The step-9 Player world needs `RetailPlayerObjectHost` (+ `RetailPlayerHost`) and `RetailWeaponManagerHost`.
   * The step-2 spawn system needs `RetailSpawnPointHost`.
   * `RetailCameraHost` is needed too.

   Under the OG-145 acceptance rule ("no host method that throws or is stubbed"), the load cannot be
   accepted until all 534 are real. If the acceptance is "no host method *reached during the load*
   throws", the 87 + 15 are enough. That is a policy decision for the orchestrator.
3. **Per-frame gameplay: the remaining open world methods.** 1114 world methods are open in total. Waves
   B..D below cover them. The front-end clusters K42 / K43 (62 methods) are reached from MenuManager,
   not from GS3DStuff.

The load also has non-host prerequisites, already stated in WORLD_LOAD.md "Not done: precise blockers":
* the start-up `RetailMaterialRendererRegistry`;
* a renderer path that draws `RetailActorScene`;
* the production `RetailScenePoolManager` timer and CGameFactory / CCarFactory (K01 here);
* replacing vulkan.cpp's own `CityStaticBatches` / sky with the step-3/4/7 objects.

## Consolidation targets: host state already owned by city_view / vulkan.cpp

Production implementations that exist only in the application and run over the approximate city
playback (backing `app`, 150 methods):

| Application implementation | Interface | Methods |
| --- | --- | ---: |
| vulkan.cpp `CityPlayerCarHost` | `RetailPlayerHost` | 49 |
| vulkan.cpp `CityMissionHost` | `RetailMissionHost` | 31 |
| vulkan.cpp `CityMissionHost` | `RetailMissionManagerHost` | 8 |
| vulkan.cpp `CityReviveHost` | `RetailReviveHost` | 18 |
| vulkan.cpp `CityRewardHost` | `RetailRewardHost` | 7 |
| vulkan.cpp `CityWantedHost` | `RetailWantedHost` | 9 |
| city_view.cpp `CityCameraHost` | `RetailCameraHost` | 10 |
| city_view.cpp `CityVisibilityHost` | `RetailVisibilityHost` | 8 |
| menu_runtime.cpp `MenuRuntime` | `RetailMenuHost` | 10 |

vulkan.cpp `CityCheckpointHost` (`RetailCheckpointHost`) also exists. It is a seam, already backed by
`RetailCheckpointBridge`.

State that the session or a host owner also creates:

* **Sky and glow.** vulkan.cpp `CityRender::sky` / `skyTextureState` / `sunGlow` / `sunAnchor`
  duplicate the session's `RetailSkyBox` / `RetailSunGlow` (K02).
* **Wanted level.** `CityRender::wanted` / `wantedHost` / `wantedMeter` duplicate the session's
  `RetailWantedState` and its K32 host (RetailWorldWantedHost, OG-219). `RetailWantedState::NativeHost`
  is removed (OG-219).
* **Minimap.** `retailMinimap` / `retailMap` duplicate the owner of MiniMap `registerForMapTracking`,
  `setFollowedObject` and `Map::setMap` (K01, K04).
* **Achievements.** `achievements` duplicates the owner of every AchievementManager callee (K13, K28).
* **Missions.** `mission`, `missionManager`, `missionHost`, `reward`, `revive` and `reviveHost`
  duplicate the session's `RetailMission` (loadMissions) and the K30 / K31 hosts.
* **Audio.** `audio` is the RetailAudio that `RetailSessionOwners::audio` must be (K12).
* **Scripted player car.** `scriptPlayerCar` / `scriptPlayerCarHost` duplicate the step-9 PlayerTest (K04..K07).
* **Script hooks.** About 25 `std::optional<RetailScriptExecution>` per-mission executions, plus city_view
  `CityPlayback::scripts`, duplicate the session's `RetailScriptExecution`. The `RetailMissionHooks` /
  `RetailTravelHooks` std::functions bound in vulkan.cpp (`bindMissionLifecycle`, `bindRetailScriptWorld`)
  are what `RetailScriptHost` reaches in production (K33..K38).
* **Camera.** city_view `CityRender::manager` (`RetailCameraManager`) duplicates the application
  `RetailSessionOwners::camera`.
* **Lock / target lock.** vulkan.cpp `CityRender::payphoneLockTarget` / `payphoneLockMarker` /
  `payphoneTargetLocked`, city_view `CityPlayback::locoLockTarget` and `CityCameraWorld::lockTargetBase`
  / `lockTargets` duplicate the K03 `RetailLockInstance` (Lock +4 target and its billboard; LOCK.md).
* **World load.** city_view `CitySpawnScheduler` and its `b2World`, and the `CityDistrict::objects`
  decoding, duplicate steps 3..6 (K01, K22).

## Deeper blockers: the original callee is itself unported

* 251 open methods name an original callee that no native code cites. The per-cluster count is in the
  `Uncited callees` column. Their JSON records have `callee_native_status: "uncited"`.
  * The large groups are K09, K21, K23, K25/K26/K44, K33..K38 and K39/K40.
  * In the load set they are Lock (no native Lock at all: `Lock` 0x2fd079 builds the lock billboard),
    CHudManager `showCash` / `retroEffect` / `isNearShop`, `GS3DStuff::SetMaterialFiltering` /
    `SetCulling` (texture-layer filtering and automatic culling that `RetailActorScene` does not model),
    the Box2DUserInfo rebind (`bindBodyUserData`) and the sky texture block.
* Owner classes with no native component:
  * `Lock` (4 open methods, plus the load-reached `RetailPlayerTargetHost::lock` / `RetailPlayerTargetLock::setTarget`, whose comments name no class).
  * The Application statics (10): screen dimensions, the device texture and timer, `irr::os::Randomizer`,
    the touch screen, the target frame rate and the `Application +0x4c` HUD pointer. These are
    application bindings rather than ports.
* `RetailScriptHost`: 63 production bodies throw `unbound(...)` (no hook exists) and 45 more throw on
  some branches.
* `RetailCameraHost`: `RetailPlayerCameraHost` throws on 15 methods (vehicle camera, FPS camera,
  touch, sound listener, lrand48, camera shake). city_view answers 10 of them.
* Seam partial branches (21, last table):
  * `RetailActorAnimationHost`: 5 scene ops.
  * `RetailNpcCombatBinding`: 4.
  * `RetailAiNpcBinding`: `target` / `weaponType`.
  * `RetailActorPose::evaluate`.
  * `RetailLevelObject::metatype`.
  * `RetailGameObjectManager::preflightDestroy`.
  * The canonical factory's `createWeapon` / `createSpawnPoint` before binding.
  * `RetailWeaponGameObjects`.
  * `RetailDriveWellVehicleOf::setFlags511`.
  * `WaveOutMediaBackend::pump`.

  Most are validation or unbound-owner throws inside native code. They are listed so they are not
  mistaken for host methods.

## Implementation pattern and file reservations

Each cluster reserves only new files under `port/`, listed in the cluster table. No two clusters
reserve the same file (checked by `verify.py`). 19 interfaces span several clusters (`anchors.md`, below).

For an interface that spans clusters, one cluster is its **facade owner**. It writes the single production
class, `final : Retail...Host`, in its reserved header, and each override forwards to a part object. The
other clusters write those parts as plain classes in their own files: the HUD (K11), sound (K12),
achievements (K13) and Lock (K03) services, and the vehicle physics / world parts (K09, K10, K45).

The facade owners are:

| Interface | Facade owner | Why |
| --- | --- | --- |
| `RetailVehicleHost` | K08 | K08 owns the facade (no production file yet; RetailWorldSession composes the K08 part `vehicleScene()`, `world_host_vehicle_scene.h`) and its load-reached methods |
| `RetailPlayerObjectHost` and the `RetailPlayerHost` it extends | K04 | `world_host_player.h`: one production Player host class |
| `RetailControlHost` | K25 | |
| `RetailScriptHost` | K33 | a replacement for the hook-based `RetailMissionScriptHost` |
| `RetailSideMissionHost` | K39 | |
| every other interface | the cluster holding most of its methods | |

The facade only links when all its parts exist, because the vtable needs every override. The facade
owner therefore finishes after the parts it forwards to. Its listed dependencies already order that. A
cluster tests its part directly against its own original-execution evidence.

Integration of the facades into vulkan.cpp, and the removal of the duplicates above, stays OG-151 (K01
constructs the session; vulkan.cpp is not reserved by any cluster).

## Clusters (proposed order)

| Wave | Cluster | Title | Methods | Load | Teardown | Uncited callees | Depends on | Files (reserved) |
| --- | --- | --- | ---: | ---: | ---: | ---: | --- | --- |
| A (world load) | K01 | World-load frontier: steps 0-6, 9, 10 bindings and GSLoading | 27 | 27 | 0 | 8 | - | port/world_session.h, port/world_session.cpp (new RetailWorldSession: owners, RetailWorldLoadHost frontier, RetailLoadingHost) |
| A (world load) | K03 | Lock and targeting (Lock singleton, LevelObject target / highlight hosts) | 13 | 4 | 0 | 3 | K01 | port/retail_lock.h, port/retail_lock.cpp (new: Lock 0x2fd079 ctor billboard, getInstance, setTarget), port/world_host_targets.cpp |
| A (world load) | K11 | HUD manager callees (CHudManager, WantedMeter, gauges, weapon HUD) across world hosts | 12 | 0 | 0 | 7 | K01 | port/world_host_hud.h, port/world_host_hud.cpp |
| A (world load) | K13 | AchievementManager and PlayerTest stats callees across world hosts | 10 | 0 | 0 | 10 | K01 | port/world_host_achievements.h, port/world_host_achievements.cpp |
| A (world load) | K04 | Player context switch (step 9 switchContext) and Player construction | 17 | 16 | 0 | 5 | K01, K03 | port/world_host_player.h, port/world_host_player_context.cpp |
| A (world load) | K02 | Session boundary: sky / glow / trail / fog / bullet renderer statements | 25 | 14 | 0 | 1 | K01 | port/world_host_boundary.h, port/world_host_boundary.cpp (OG-191: production) |
| A (world load) | K28 | Script game world (ScriptManager::loadGame / resetGame callees) and script game manager | 23 | 11 | 0 | 3 | K04, K13 | port/world_host_script_game.cpp |
| A (world load) | K08 | Vehicle scene, material and timeline operations (load + teardown) | 29 | 7 | 10 | 8 | K01 | port/world_host_vehicle_scene.h, port/world_host_vehicle_scene.cpp |
| A (world load) | K17 | NPC / Character host (NpcHost, AiBoundNpcHost, CharacterHost, NPC path) | 40 | 4 | 4 | 10 | K01 | port/world_host_npc.h, port/world_host_npc.cpp |
| A (world load) | K27 | Level-object kinds host (Item / Checkpoint / Shop / Path callees) | 32 | 3 | 0 | 7 | K01, K11 (OG-195: done; K13, K20 / K38 / K42 dependencies) | port/world_host_kinds.h, port/world_host_kinds.cpp |
| B (frame services) | K45 | Vehicle PhysicAttributes and the GS3DStuff vehicle step (RetailVehiclePhysicAttributes, RetailWorldVehicles) | 16 | 0 | 0 | 1 | K01 (OG-196: done, 16 of 16) | port/world_host_vehicle_attributes.h, port/world_host_vehicle_attributes.cpp (OG-196: production, composed by RetailWorldSession) |
| B (frame services) | K09 | Vehicle physics, lights, damage, doors (Vehicle-owned callees + PhysicAttributes) | 37 | 0 | 0 | 6 | K08; K20, K21, K45 (OG-197: 13 of 37 + the 4 K22 spawn callees; continuation: 23 real, 4 answered by K08 / K12, 10 open throws) | port/world_host_vehicle_physics.h, port/world_host_vehicle_physics.cpp, port/world_host_world_vehicles.cpp (RetailWorldVehicles over the GOM list; OG-196: answered by K45's RetailWorldEligibleVehicles) |
| B (frame services) | K10 | Vehicle player / mission / event callees (PlayerTest stats, ScriptManager, EventManager, Explosion) | 16 | 0 | 0 | 7 | K08, K13 (OG-198: done; K15, K21 dependencies) | port/world_host_vehicle_world.h, port/world_host_vehicle_world.cpp |
| B (frame services) | K12 | SoundManager / CSound / CarSounds / radio callees across world hosts | 30 | 0 | 1 | 5 | K01 (OG-199: done) | port/world_host_sound.h, port/world_host_sound.cpp |
| B (frame services) | K23 | Contacts and visibility (Box2D user data, RetailContactHost, RetailVisibilityHost) | 33 | 0 | 0 | 0 | K01 (OG-200: done, 33 of 33; K15 / K18 / K20 parts, collision bodies strict) | port/world_host_contacts.h, port/world_host_contacts.cpp, port/world_host_visibility.h, port/world_host_visibility.cpp (OG-200: production, composed by RetailWorldSession) |
| B (frame services) | K22 | Spawn points (RetailSpawnPointHost, RetailSpawnPointActor) | 18 | 2 | 0 | 0 | K09, K20, K21 (OG-201: done, dependencies) | port/world_host_spawn.h, port/world_host_spawn.cpp |
| B (frame services) | K24 | Camera host: vehicle / FPS / touch / listener / shake callees | 16 | 0 | 0 | 1 | K09, K12 (OG-202: done; K11 CHudManager::sniping dependency) | port/world_host_camera.h, port/world_host_camera.cpp (OG-202: production, composed by RetailWorldSession into RetailPlayerCameraHost) |
| C (actors) | K05 | Player object frame host (PlayerTest update callees, observer, shop, direct controller) | 33 | 0 | 0 | 6 | K04 (OG-203: done, 20 RetailPlayerFramePart rows + 13 rows already owned; moveTo stops at Vehicle::isDoorClear 0x30a731) | port/world_host_player_frame.h, port/world_host_player_frame.cpp (OG-203: production, composed by RetailWorldSession into RetailWorldPlayerHost) |
| C (actors) | K06 | Player host: vehicle enter/exit/doors (RetailPlayerHost, vehicle side) | 18 | 0 | 0 | 4 | K04, K09 | port/world_host_player_vehicle.cpp |
| C (actors) | K07 | Player host: script / camera / animation / collision side (RetailPlayerHost rest) | 30 | 0 | 0 | 3 | K04 | port/world_host_player_script.cpp |
| C (actors) | K18 | Character combat host (RetailCharacterCombatHost) | 32 | 0 | 0 | 1 | K17 (OG-206: done) | port/world_host_npc_combat.h, port/world_host_npc_combat.cpp |
| C (actors) | K19 | NPC combat bindings (RetailNpcCombatHost, RetailNpcCombatBindingHost) | 22 | 0 | 0 | 11 | K18 (OG-207: done, 16 real, 6 strict) | port/world_host_npc_combat_binding.h, port/world_host_npc_combat_binding.cpp |
| C (actors) | K20 | NPC / combat vehicle seats (RetailNpcVehicle, RetailCharacterVehicle, RetailCombatSeatVehicle) | 31 | 0 | 0 | 2 | K17, K09 | port/world_host_npc_vehicle.cpp |
| C (actors) | K21 | AI hosts (AiWorld, AiDetectHost, AiCombatSfxHost, AI binding hosts) | 38 | 0 | 0 | 8 | K17; K04, K10, K12, K20, K45 (OG-209: done, dependencies) | port/world_host_ai.h, port/world_host_ai.cpp |
| C (actors) | K14 | WeaponManager / Weapon object hosts | 30 | 0 | 0 | 8 | K01, K11 (OG-210: done; K03, K05, K13 dependencies; K12 the session's, OG-199) | port/world_host_weapon.h, port/world_host_weapon.cpp |
| C (actors) | K15 | Explosion host | 16 | 0 | 0 | 0 | K08, K03 (OG-211: done, 16 of 16) | port/world_host_explosion.h, port/world_host_explosion.cpp |
| C (actors) | K16 | Rocket projectile and Rocket level-object hosts | 30 | 0 | 0 | 6 | K14, K15 | port/world_host_rocket.cpp |
| C (actors) | K25 | Control host A: on-foot / combat / weapon callees | 25 | 0 | 0 | 5 | K04, K14 | port/world_host_controls.h, port/world_host_controls_foot.cpp |
| C (actors) | K26 | Control host B: driving / vehicle / radio callees | 14 | 0 | 0 | 0 | K25, K09, K11 (OG-214: done; K04, K12, K20 dependencies) | port/world_host_controls_drive.h, port/world_host_controls_drive.cpp |
| C (actors) | K44 | Control host C: camera / HUD / menu / tutorial / sound callees | 22 | 0 | 0 | 5 | K25, K11, K12, K24 | port/world_host_controls_ui.cpp |
| D (scripts, missions, save) | K29 | ScriptManager host (RetailScriptManagerHost) | 35 | 0 | 0 | 5 | K28 | port/world_host_script_manager.cpp |
| D (scripts, missions, save) | K30 | Mission host (Mission::idle / update callees) | 33 | 1 | 0 | 9 | K28, K11 (OG-217: done; K13, K31 / K33 / K41 dependencies; K12 the session's, OG-199) | port/world_host_mission.h, port/world_host_mission.cpp |
| D (scripts, missions, save) | K31 | Revive / reward / mission manager hosts | 39 | 0 | 0 | 11 | K30 | port/world_host_mission_flow.cpp |
| D (scripts, missions, save) | K32 | Wanted level and drive-well condition hosts | 25 | 0 | 0 | 0 | K11, K09 (OG-219: done; K13, K38 / K42, K34 dependencies) | port/world_host_wanted.h, port/world_host_wanted.cpp |
| D (scripts, missions, save) | K33 | Script VM host S1: level objects, GOM, items, shops, paths | 31 | 0 | 0 | 19 | K28 | port/world_host_script_objects.cpp |
| D (scripts, missions, save) | K34 | Script VM host S2: vehicles | 22 | 0 | 0 | 2 | K33, K09 | port/world_host_script_vehicles.cpp |
| D (scripts, missions, save) | K35 | Script VM host S3: NPCs, characters, AI | 26 | 0 | 0 | 7 | K33, K17, K21 | port/world_host_script_npcs.cpp |
| D (scripts, missions, save) | K36 | Script VM host S4: player, controls, camera | 19 | 0 | 0 | 4 | K33, K04 | port/world_host_script_player.cpp |
| D (scripts, missions, save) | K37 | Script VM host S5: ScriptManager / mission / race / events / wanted | 27 | 0 | 0 | 11 | K33, K29 | port/world_host_script_flow.cpp |
| D (scripts, missions, save) | K38 | Script VM host S6: menus, HUD, sound, tutorials | 23 | 0 | 0 | 4 | K33, K11, K12 | port/world_host_script_ui.cpp |
| D (scripts, missions, save) | K39 | Side missions A: world callees (characters, NPCs, GOM, vehicles, checkpoints) | 35 | 0 | 0 | 8 | K17, K09 | port/world_host_side_mission.h, port/world_host_side_mission_world.cpp |
| D (scripts, missions, save) | K40 | Side missions B: UI / achievements / script callees | 31 | 0 | 0 | 13 | K39, K11, K13 | port/world_host_side_mission_ui.cpp |
| D (scripts, missions, save) | K41 | SaveGame source and preferences | 33 | 0 | 0 | 10 | K13, K14 | port/world_host_save.cpp |
| E (front-end) | K42 | Menu host (MenuManager over menu_runtime) | 32 | 0 | 0 | 6 | - | port/menu_runtime.cpp (RetailMenuHost methods) |
| E (front-end) | K43 | Menu map and RenderFX hosts | 30 | 0 | 0 | 0 | K42 | port/menu_runtime_map.cpp, port/menu_runtime_renderfx.cpp |

## Interfaces split across clusters

| Interface | Facade owner (anchor) | Open methods per cluster |
| --- | --- | --- |
| `RetailAiCombatSfxHost` | K21 | K21 3, K12 1 |
| `RetailCameraHost` | K24 | K24 16, K12 1 |
| `RetailCharacterCombatHost` | K18 | K18 32, K12 1, K11 1 |
| `RetailCharacterHost` | K17 | K17 7, K12 1, K13 1 |
| `RetailControlHost` | K25 | K25 25, K44 22, K26 14 |
| `RetailExplosionHost` | K15 | K15 16, K03 2 |
| `RetailLevelObjectKindsHost` | K27 | K27 32, K13 2 |
| `RetailNpcHost` | K17 | K17 26, K13 1 |
| `RetailPlayerHost` | K07 | K07 30, K06 18, K12 2, K11 1 |
| `RetailPlayerObjectHost` | K05 | K05 20, K04 16, K11 3, K13 1 |
| `RetailPlayerWeaponHost` | K14 | K14 4, K11 2 |
| `RetailRocketHost` | K16 | K16 16, K12 1 |
| `RetailRocketObjectHost` | K16 | K16 14, K12 1 |
| `RetailScriptHost` | K33 | K33 31, K37 27, K35 26, K38 23, K34 22, K36 19 |
| `RetailSideMissionHost` | K39 | K39 35, K40 31 |
| `RetailVehicleHost` | K09 | K09 37, K08 29, K10 16, K13 4, K12 3, K45 1 |
| `RetailVehicleRadioHost` | K12 | K12 3, K11 1 |
| `RetailWeaponHost` | K14 | K14 21, K12 1, K13 1, K11 1 |
| `RetailWeaponManagerHost` | K14 | K14 5, K11 1 |

## Per-interface summary

| Interface | Header | Role | Methods | Native | Open | none | throws | app | hook | frontier | fallback | partial | Load | Teardown | Production implementers | Test hosts | Clusters |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- | ---: | --- |
| `CarSoundCallbacks` | retail_audio.h | host | 5 | 0 | 5 | 5 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 4 | K12 |
| `RetailActorAnimationIntervals` | retail_actor_animation.h | seam | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | CatalogIntervals, CharacterIntervals, RetailCharacterTimelineIntervals | 0 | - |
| `RetailActorAnimationSceneHost` | retail_actor_animation.h | seam | 14 | 9 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 5 | 0 | 0 | RetailActorAnimationHost | 8 | - |
| `RetailActorAnimationWeaponHost` | retail_actor_animation.h | seam | 2 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | Weapon | 2 | - |
| `RetailActorHeadingHost` | retail_actor_heading.h | seam | 5 | 5 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | Heading | 2 | - |
| `RetailActorSceneAnimator` | retail_actor_scene.h | seam | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailActorPose, RetailColladaAnimator | 6 | - |
| `RetailActorTargetLookup` | retail_actor_target.h | seam | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailCharacterTarget | 1 | - |
| `RetailActorTargetPosition` | retail_actor_target.h | seam | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailLevelObject, RetailTransformation | 7 | - |
| `RetailAiBoundNpcHost` | retail_ai.h | host | 2 | 0 | 2 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 0 | K17 |
| `RetailAiCombatNpc` | retail_ai.h | seam | 2 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailAiNpcBinding | 1 | - |
| `RetailAiCombatSfxHost` | retail_ai.h | host | 4 | 0 | 4 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K12, K21 |
| `RetailAiDetectHost` | retail_ai.h | host | 8 | 0 | 8 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K21 |
| `RetailAiDetectNpc` | retail_ai.h | seam | 11 | 11 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailAiNpcBinding | 1 | - |
| `RetailAiEvents` | retail_ai.h | seam | 4 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailAiEventManagerBinding | 1 | - |
| `RetailAiNpc` | retail_ai.h | seam | 30 | 28 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 2 | 0 | 0 | RetailAiNpcBinding | 1 | - |
| `RetailAiNpcBindingHost` | retail_ai.h | host | 8 | 0 | 8 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 0 | K21 |
| `RetailAiNpcCore` | retail_ai.h | seam | 7 | 7 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailAiNpcBinding | 1 | - |
| `RetailAiVehicle` | retail_ai.h | seam | 21 | 21 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailAiVehicleBinding | 1 | - |
| `RetailAiVehicleBindingHost` | retail_ai.h | host | 3 | 0 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K21 |
| `RetailAiWorld` | retail_ai.h | host | 16 | 0 | 16 | 16 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 2 | K21 |
| `RetailAnimationPoseEvaluator` | retail_animation.h | seam | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | RetailActorPose | 2 | - |
| `RetailBulletTraceHost` | retail_weapon_effects.h | host | 9 | 0 | 9 | 9 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 2 | K02 |
| `RetailCameraHost` | retail_camera.h | host | 25 | 8 | 17 | 0 | 5 | 10 | 0 | 0 | 0 | 2 | 0 | 0 | CityCameraHost, RetailPlayerCameraHost | 1 | K12, K24 |
| `RetailCharacter` | retail_character.h | seam | 7 | 7 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailNpc, RetailPlayerObject | 2 | - |
| `RetailCharacterCombat` | retail_character.h | seam | 39 | 35 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 4 | 0 | 0 | RetailNpcCombatBinding | 1 | - |
| `RetailCharacterCombatHost` | retail_character.h | host | 34 | 0 | 34 | 34 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K11, K12, K18 |
| `RetailCharacterHost` | retail_character.h | host | 9 | 0 | 9 | 9 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | - | 4 | K12, K13, K17 |
| `RetailCharacterPhysics` | retail_character.h | host | 1 | 0 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 4 | K04 |
| `RetailCharacterReloadHost` | retail_character_reload.h | seam | 4 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | Reload | 1 | - |
| `RetailCharacterVehicle` | retail_character.h | host | 8 | 0 | 8 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 2 | K20 |
| `RetailCheckpointHost` | retail_mission_lifecycle.h | seam | 19 | 19 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | CityCheckpointHost, RetailCheckpointBridge | 1 | - |
| `RetailCombatSeatVehicle` | retail_character.h | host | 11 | 0 | 11 | 11 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K20 |
| `RetailCombatWeapon` | retail_character.h | seam | 15 | 15 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailCombatWeaponBinding | 1 | - |
| `RetailContactHost` | retail_contacts.h | host | 25 | 0 | 25 | 25 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 2 | K23 |
| `RetailControlHandler` | retail_controls.h | seam | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailDrivingControlHandler, RetailOnFootControlHandler, RetailSniperControlHandler | 0 | - |
| `RetailControlHost` | retail_controls.h | host | 61 | 0 | 61 | 61 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 3 | K25, K26, K44 |
| `RetailDirectPlayerHost` | retail_actor_controller.h | host | 9 | 0 | 9 | 9 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K05 |
| `RetailDriveWellHost` | retail_side_mission.h | host | 12 | 0 | 12 | 12 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailDriveWellSlot::State (OG-166; vehicle RetailWorldDriveWellVehicles, OG-219) | 1 | K32 |
| `RetailDriveWellVehicle` | retail_mission.h | seam | 6 | 5 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailDriveWellVehicleOf | 1 | - |
| `RetailEventReceiver` | retail_events.h | seam | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailAiManager, RetailCivAgressiveController, RetailCivPassiveController, RetailCopController, RetailCopVehicleController, RetailDrivingControlHandler, RetailGuardController, RetailNpcController, RetailOnFootControlHandler, RetailSniperControlHandler, RetailVehicleController | 4 | - |
| `RetailExplosionHost` | retail_weapon_effects.h | host | 18 | 0 | 18 | 18 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 2 | K03, K15 |
| `RetailGameObjectFactory` | retail_game_object_manager.h | seam | 11 | 9 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 2 | 0 | 0 | IndexCreators, RetailCanonicalGameObjectFactory | 5 | - |
| `RetailGameObjectLifetime` | retail_game_object_list.h | seam | 3 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | RetailGameObjectManager | 7 | - |
| `RetailGameObjectListEntity` | retail_game_object_list.h | seam | 6 | 5 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | RetailCharacter, RetailCheckpointObject, RetailItem, RetailLevelObject, RetailNpc, RetailRocketObject, RetailShopObject, RetailVehicle, RetailWeaponObject | 4 | - |
| `RetailHudTouchReceiver` | retail_hud.h | seam | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailControlCameraReceiver | 1 | - |
| `RetailHudTouchScreen` | retail_hud.h | seam | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailControlHudScreen | 1 | - |
| `RetailLevelObjectFactory` | retail_level_object.h | host | 1 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 1 | 0 | IndexCreators | 10 | K01 |
| `RetailLevelObjectHighlightHost` | retail_level_object.h | host | 1 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | 0 | IndexCreators | 10 | K03 |
| `RetailLevelObjectKindsHost` | retail_level_object_kinds.h | host | 34 | 0 | 34 | 34 | 0 | 0 | 0 | 0 | 0 | 0 | 3 | 0 | RetailWorldKindsHost (OG-195) | 2 | K13, K27 |
| `RetailLevelObjectLock` | retail_level_object.h | host | 1 | 0 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 6 | K03 |
| `RetailLevelObjectTargetHost` | retail_level_object.h | host | 2 | 0 | 2 | 0 | 0 | 0 | 0 | 0 | 2 | 0 | 0 | 0 | IndexCreators | 10 | K03 |
| `RetailLoadingHost` | retail_world_load.h | host | 3 | 0 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 3 | 0 | - | 1 | K01 |
| `RetailMediaBackend` | retail_audio.h | seam | 9 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | WaveOutMediaBackend | 3 | - |
| `RetailMenuHost` | retail_menu.h | host | 32 | 0 | 32 | 0 | 22 | 10 | 0 | 0 | 0 | 0 | 0 | 0 | MenuRuntime | 1 | K42 |
| `RetailMenuMapHost` | retail_menu.h | host | 9 | 0 | 9 | 9 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K43 |
| `RetailMissionHost` | retail_mission_lifecycle.h | host | 33 | 0 | 33 | 0 | 2 | 31 | 0 | 0 | 0 | 0 | 1 | 0 | RetailWorldMissionHost (OG-217), CityMissionHost (vulkan.cpp duplicate, OG-151) | 5 | K30 |
| `RetailMissionManagerHost` | retail_mission_production.h | host | 8 | 0 | 8 | 0 | 0 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | CityMissionHost | 1 | K31 |
| `RetailNpcCombat` | retail_npc.h | seam | 28 | 28 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailNpcCombatBinding | 1 | - |
| `RetailNpcCombatBindingHost` | retail_npc.h | host | 9 | 0 | 9 | 9 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 0 | K19 |
| `RetailNpcCombatHost` | retail_npc.h | host | 13 | 0 | 13 | 13 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K19 |
| `RetailNpcHost` | retail_npc.h | host | 27 | 0 | 27 | 27 | 0 | 0 | 0 | 0 | 0 | 0 | 3 | 4 | - | 2 | K13, K17 |
| `RetailNpcPathHost` | retail_npc_path.h | host | 4 | 0 | 4 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K17 |
| `RetailNpcPathLoadHost` | retail_npc_path.h | seam | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | PathLevelObjectLoad | 4 | - |
| `RetailNpcRandomPosition` | retail_npc_path.h | host | 1 | 0 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 2 | K17 |
| `RetailNpcVehicle` | retail_npc.h | host | 12 | 0 | 12 | 12 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K20 |
| `RetailPhysicsNodeReads` | retail_physics.h | seam | 2 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailActorCollisionBinding, RetailVehicle | 3 | - |
| `RetailPhysicsOwnerReads` | retail_physics.h | seam | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailActorCollisionBinding | 2 | - |
| `RetailPlayerCombatCases` | retail_player.h | seam | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailPlayerObject | 1 | - |
| `RetailPlayerHost` | retail_player.h | host | 51 | 0 | 51 | 0 | 2 | 49 | 0 | 0 | 0 | 0 | 0 | 0 | CityPlayerCarHost | 3 | K06, K07, K11, K12 |
| `RetailPlayerObjectHost` | retail_player_object.h | host | 40 | 0 | 40 | 40 | 0 | 0 | 0 | 0 | 0 | 0 | 16 | 0 | - | 2 | K04, K05, K11, K13 |
| `RetailPlayerObserver` | retail_player_object.h | host | 1 | 0 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K05 |
| `RetailPlayerShop` | retail_player_object.h | host | 3 | 0 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 0 | K05 |
| `RetailPlayerTargetCamera` | retail_character_target.h | host | 2 | 0 | 2 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | - | 3 | K03 |
| `RetailPlayerTargetHost` | retail_character_target.h | host | 4 | 0 | 4 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 2 | 0 | - | 3 | K03 |
| `RetailPlayerTargetLock` | retail_character_target.h | host | 1 | 0 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | - | 9 | K03 |
| `RetailPlayerWeaponHost` | retail_weapon_manager.h | host | 6 | 0 | 6 | 6 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K11, K14 |
| `RetailPreferencesSource` | retail_save.h | host | 7 | 0 | 7 | 7 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K41 |
| `RetailPreferencesTarget` | retail_save.h | host | 10 | 0 | 10 | 10 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K41 |
| `RetailRandomPositionSource` | retail_random_position.h | seam | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailRandom48 | 5 | - |
| `RetailRenderFXHost` | retail_menu.h | host | 21 | 0 | 21 | 21 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K43 |
| `RetailReviveHost` | retail_mission_lifecycle.h | host | 24 | 0 | 24 | 0 | 6 | 18 | 0 | 0 | 0 | 0 | 0 | 0 | CityReviveHost | 1 | K31 |
| `RetailRewardHost` | retail_mission_lifecycle.h | host | 7 | 0 | 7 | 0 | 0 | 7 | 0 | 0 | 0 | 0 | 0 | 0 | CityRewardHost | 2 | K31 |
| `RetailRocketHost` | retail_weapon_effects.h | host | 17 | 0 | 17 | 17 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K12, K16 |
| `RetailRocketObjectHost` | retail_rocket_object.h | host | 15 | 0 | 15 | 15 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K12, K16 |
| `RetailSaveSource` | retail_save.h | host | 16 | 0 | 16 | 16 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 3 | K41 |
| `RetailSaveTarget` | retail_save.h | seam | 19 | 19 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | AchievementRestoreTarget, RetailSavedStateTarget, ScriptManagerSaveTarget | 4 | - |
| `RetailScenePoolFactory` | retail_scene_pool.h | seam | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | IndexCreators, RetailGameBillboardFactory | 12 | - |
| `RetailScenePoolOwner` | retail_scene_pool.h | seam | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailItem, RetailLevelObject, RetailNpc, RetailVehicle | 2 | - |
| `RetailScenePoolTimer` | retail_scene_pool.h | host | 1 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 1 | 0 | IndexCreators | 12 | K01 |
| `RetailScriptGameManager` | retail_script_vm.h | host | 6 | 0 | 6 | 6 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K28 |
| `RetailScriptGameWorld` | retail_script_vm.h | host | 17 | 0 | 17 | 17 | 0 | 0 | 0 | 0 | 0 | 0 | 11 | 0 | - | 2 | K28 |
| `RetailScriptHost` | retail_script_vm.h | host | 182 | 34 | 148 | 0 | 63 | 0 | 40 | 0 | 0 | 45 | 0 | 0 | RetailMissionScriptHost | 2 | K33, K34, K35, K36, K37, K38 |
| `RetailScriptManagerHost` | retail_mission.h | host | 35 | 0 | 35 | 35 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K29 |
| `RetailSessionBoundary` | retail_session.h | host | 16 | 0 | 16 | 16 | 0 | 0 | 0 | 0 | 0 | 0 | 14 | 0 | - | 1 | K02 |
| `RetailShopHost` | retail_menu.h | seam | 22 | 22 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailShopBridge | 1 | - |
| `RetailSideMission` | retail_side_mission.h | seam | 11 | 11 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailAmbulanceSideMission, RetailDeliverySideMission, RetailTaxiSideMission | 0 | - |
| `RetailSideMissionHost` | retail_side_mission.h | host | 66 | 0 | 66 | 66 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K39, K40 |
| `RetailSoundSlotHost` | retail_audio.h | host | 10 | 0 | 10 | 10 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 2 | K12 |
| `RetailSpawnPointActor` | retail_spawn_point.h | host | 3 | 0 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K22 |
| `RetailSpawnPointHost` | retail_spawn_point.h | host | 15 | 0 | 15 | 15 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 2 | K22 |
| `RetailSpecificAnimationHost` | retail_actor_controller.h | seam | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | Specific | 1 | - |
| `RetailTargetEntity` | retail_character_target.h | seam | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailCharacter, RetailLevelObject | 6 | - |
| `RetailVehicleHost` | retail_vehicle.h | host | 90 | 0 | 90 | 90 | 0 | 0 | 0 | 0 | 0 | 0 | 7 | 11 | - | 3 | K08, K09, K10, K12, K13, K45 |
| `RetailVehiclePhysicAttributes` | retail_vehicle.h | host | 11 | 0 | 11 | 11 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K45 |
| `RetailVehicleRadioHost` | retail_radio.h | host | 4 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 4 | 0 | 0 | 0 | NoVehicleHost | 1 | K11, K12 |
| `RetailVisibilityHost` | retail_visibility.h | host | 8 | 0 | 8 | 0 | 0 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | CityVisibilityHost | 2 | K23 |
| `RetailWantedHost` | retail_wanted.h | host | 13 | 0 | 13 | 0 | 0 | 9 | 0 | 0 | 4 | 0 | 0 | 0 | RetailWorldWantedHost (OG-219), CityWantedHost (vulkan.cpp duplicate, OG-151) | 2 | K32 |
| `RetailWeaponCombatHost` | retail_character.h | seam | 9 | 9 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | Combat | 0 | - |
| `RetailWeaponHost` | retail_weapon_manager.h | host | 24 | 0 | 24 | 24 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 4 | K11, K12, K13, K14 |
| `RetailWeaponHud` | retail_weapon_manager.h | host | 2 | 0 | 2 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 1 | K11 |
| `RetailWeaponManagerHost` | retail_weapon_manager.h | host | 6 | 0 | 6 | 6 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 3 | K11, K14 |
| `RetailWeaponObjects` | retail_weapon_manager.h | seam | 4 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 2 | 0 | 0 | RetailWeaponGameObjects | 3 | - |
| `RetailWeaponReloadSound` | retail_weapon.h | seam | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | RetailWeaponState | 6 | - |
| `RetailWeaponSelf` | retail_weapon_manager.h | seam | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | Self | 2 | - |
| `RetailWorldLoadHost` | retail_world_load.h | host | 50 | 28 | 22 | 0 | 0 | 0 | 0 | 22 | 0 | 0 | 22 | 0 | RetailSessionHost | 2 | K01 |
| `RetailWorldVehicles` | retail_world.h | host | 4 | 0 | 4 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - | 3 | K45 |
| `gameloft_blend_mode_handler` | gameswf_ext.h | seam | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | MenuRaster | 0 | - |

## Minimum world-load set (open host methods the production load calls)

| Interface::method | Cluster | Backing | Evidence | Original callee |
| --- | --- | --- | --- | --- |
| `RetailCharacterHost::inCinematic` | K17 | none | rig implements it for the load (no unreached marker) | `ScriptManager::isInCinematic` 0x33d04d; `Character::setAnimation` 0x2f1d91; `ScriptManager::isInCinematic0x33d04d` |
| `RetailPlayerTargetCamera::mode` | K03 | none | rig implements it for the load (no unreached marker) | (no comment) |
| `RetailPlayerTargetLock::setTarget` | K03 | none | rig records an original endpoint line | (no comment) |
| `RetailPlayerTargetHost::camera` | K03 | none | rig records an original endpoint line | Each call resolves the genuine current singleton/owner, with |
| `RetailPlayerTargetHost::lock` | K03 | none | rig records an original endpoint line | (no comment) |
| `RetailLevelObjectFactory::constructNode` | K01 | fallback | rig records an original endpoint line | `CColladaDatabase::constructNode` 0x2971c9 |
| `RetailLevelObjectKindsHost::minimap` | K27 | real (OG-195: RetailWorldKindsHost over the application RetailHud MiniMap) | production since OG-195 | `Application::GetInstance` 0x2d528d; `Application::GetInstance0x2d528d` |
| `RetailLevelObjectKindsHost::wantedLevel` | K27 | real (OG-195: RetailWorldKindsHost over the session WantedLevelManager) | production since OG-195 | `WantedLevelManager::getInstance` 0x2dba05; `WantedLevelManager::getInstance0x2dba05` |
| `RetailLevelObjectKindsHost::setupItemSceneNode` | K27 | real (OG-195: retailItemSetupSceneNode over the session pools and the host CGameBillboardFactory) | production since OG-195 | `Item::setupSceneNode` 0x2fc2e5; `LevelObject::setupSceneNode` 0x316845; `SceneNodeManager::findOrCreatePool` 0x32268d |
| `RetailMissionHost::setText` | K30 | real (OG-217: RetailWorldMissionHost over RetailMenuManager) | production since OG-217 | `MenuManager::setText` 0x2e564d |
| `RetailNpcHost::animationScene` | K17 | none | rig records an original endpoint line | `NPC::setupSceneNode` 0x2fd8bd; `Character::bindAnimation` 0x2f23fd; `GS3DStuff::SetColor` 0x2ded05 |
| `RetailNpcHost::createWeapon` | K17 | none | rig records an original endpoint line | `WeaponManager::createWeapon` 0x33172d; `WeaponManager::createWeapon0x33172d` |
| `RetailNpcHost::weaponCategory` | K17 | none | rig implements it for the load (no unreached marker) | s_type[weapon->getObjectType()] |
| `RetailPlayerObjectHost::realTime` | K04 | none | rig records an original endpoint line | ---- frame IrrlichtDevice timer getRealTime |
| `RetailPlayerObjectHost::targetWorld` | K04 | none | rig implements it for the load (no unreached marker) | `PlayerTest::_SetTarget` 0x301261; `NPC::notifyTargeted` 0x2fedad; `CameraManager::getInstance` 0x332539 |
| `RetailPlayerObjectHost::createPhysicAttributes` | K04 | none | rig records an original endpoint line | `PlayerTest::PlayerTest` 0x303701; `PhysicAttributes::PhysicAttributes` 0x31b29d |
| `RetailPlayerObjectHost::freezeRunningScripts` | K04 | none | production switchContext (rig marks unreached) | `ScriptManager::freezeRunningScripts` 0x33e9c1 |
| `RetailPlayerObjectHost::unlockFrozenScripts` | K04 | none | production switchContext (rig marks unreached) | `ScriptManager::unlockFrozenScripts` 0x33ecc1 |
| `RetailPlayerObjectHost::resetWantedLevel` | K04 | none | production switchContext (rig marks unreached) | `WantedLevelManager::resetWantedLevel` 0x342f7d |
| `RetailPlayerObjectHost::constructContextScene` | K04 | none | production switchContext (rig marks unreached) | `CColladaDatabase::constructScene` |
| `RetailPlayerObjectHost::bindContextAnimation` | K04 | none | production switchContext (rig marks unreached) | `Character::bindAnimation` 0x2f23fd; `Character::bindAnimation0x2f23fd` |
| `RetailPlayerObjectHost::setContextMaterialFiltering` | K04 | none | production switchContext (rig marks unreached) | `GS3DStuff::SetMaterialFiltering` 0x2dc4a9 |
| `RetailPlayerObjectHost::setContextCulling` | K04 | none | production switchContext (rig marks unreached) | `GS3DStuff::SetCulling` 0x2dc079; `ISceneNode::setAutomaticCulling` 0x272a31 |
| `RetailPlayerObjectHost::bindBodyUserData` | K04 | none | production switchContext (rig marks unreached) | `GS3DStuff::FindAMesh` 0x2dc175 |
| `RetailPlayerObjectHost::hudSwitchWeapon` | K04 | none | production switchContext (rig marks unreached) | `CHudManager::switchWeapon` 0x323d19 |
| `RetailPlayerObjectHost::hudShowCash` | K04 | none | production switchContext (rig marks unreached) | `CHudManager::showCash` 0x3237e1 |
| `RetailPlayerObjectHost::updateContextSky` | K04 | none | production switchContext (rig marks unreached) | The sky block: getSkyBoxTexture / getSkyBox material compare |
| `RetailPlayerObjectHost::setMap` | K04 | none | production switchContext (rig marks unreached) | `Map::setMap` 0x328b41 |
| `RetailPlayerObjectHost::retroEffect` | K04 | none | production switchContext (rig marks unreached) | `CHudManager::retroEffect` 0x3235fd |
| `RetailScenePoolTimer::getRealTime` | K01 | fallback | rig implements it for the load (no unreached marker) | (no comment) |
| `RetailScriptGameWorld::firstGameObject` | K28 | none | rig implements it for the load (no unreached marker) | `GameObjectManager::GetFirst` 0x314ff5 |
| `RetailScriptGameWorld::nextGameObject` | K28 | none | rig implements it for the load (no unreached marker) | (no comment) |
| `RetailScriptGameWorld::objectCategory` | K28 | none | rig implements it for the load (no unreached marker) | `LevelObject::s_type` |
| `RetailScriptGameWorld::playerMaxHealth` | K28 | none | rig implements it for the load (no unreached marker) | (PlayerTest +4) vt+0x4c (getMaxHealth) |
| `RetailScriptGameWorld::setPlayerHealth` | K28 | none | rig implements it for the load (no unreached marker) | PlayerTest +0xe0 store |
| `RetailScriptGameWorld::setPlayerCash` | K28 | none | rig implements it for the load (no unreached marker) | `PlayerTest::setCash` 0x300ded |
| `RetailScriptGameWorld::playerSwitchWeapon` | K28 | none | rig implements it for the load (no unreached marker) | `PlayerTest::switchWeapon` 0x3016b5 |
| `RetailScriptGameWorld::setFlag` | K28 | none | rig implements it for the load (no unreached marker) | the seven tutorial / cutscene statics |
| `RetailScriptGameWorld::lockAllWeapons` | K28 | none | rig implements it for the load (no unreached marker) | `WeaponManager::lockAllWeapons` 0x3319a1 |
| `RetailScriptGameWorld::resetNumMissionStat` | K28 | none | rig implements it for the load (no unreached marker) | `AchievementManager::resetNumMissionSt` 0x344ff1; `AchievementManager::resetNumMissionStat` 0x344ff1 |
| `RetailScriptGameWorld::playerSetAnimation` | K28 | none | rig implements it for the load (no unreached marker) | `PlayerTest::GetPlayer` 0x300dc9 |
| `RetailSessionBoundary::texture` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | ---- steps 7 / 8 driver->getTexture(path) (vt+0x54) |
| `RetailSessionBoundary::sunPosition` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | step-4 sunNode->getPosition() (vt+0xb0) |
| `RetailSessionBoundary::attachSkyBox` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | The scene statements around the sky ctor: getMaterial(0) tex |
| `RetailSessionBoundary::addSunGlowBillboard` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | smgr->addBillboardSceneNode(0, (10, 10), (0, 0, 0), -1, whit |
| `RetailSessionBoundary::attachSunGlow` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | The glow node's material calls, setSize, the sun node's getP |
| `RetailSessionBoundary::scriptGameWorld` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | `ScriptManager::loadGame` 0x33ef25; `ScriptManager::resetGame` 0x33ed95 |
| `RetailSessionBoundary::missionHost` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | `ScriptManager::missionIdle` 0x33d2e1; `Mission::idle` 0x3365a5 |
| `RetailSessionBoundary::createTrailMesh` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | `Trail::CreateMeshSceneNode` 0x348cfd |
| `RetailSessionBoundary::applyFog` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | driver->setFog (vt+0xe8) |
| `RetailSessionBoundary::applyOrientation` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | vt+0x1a4, vt+0x19c |
| `RetailSessionBoundary::wantedWorld` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | ---- WantedLevelManager callees outside WantedLevelManager.c |
| `RetailSessionBoundary::createBulletImpacts` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | `CColladaDatabase::constructScene` |
| `RetailSessionBoundary::bulletTraceHost` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | the impact scenes, lrand48, render |
| `RetailSessionBoundary::attachBulletManager` | K02 | production (OG-191) | RetailWorldSessionBoundary (world_host_boundary.h) | root addChild(manager), drop |
| `RetailVehicleHost::constructAnimator` | K08 | none | rig records an original endpoint line | `Vehicle::loadExplosion` 0x309045; `Vehicle::setupSceneNode` 0x309a4d; `CColladaDatabase::constructAnimator` 0x298069 |
| `RetailVehicleHost::animatorTimeline` | K08 | none | rig records an original endpoint line | ISceneNodeAnimator vt+0x44 getTimelineCtrl of an animator fr |
| `RetailVehicleHost::texture` | K08 | none | rig records an original endpoint line | Application device IVideoDriver vt+0x54 getTexture(name) (te |
| `RetailVehicleHost::rootRecord` | K08 | none | rig implements it for the load (no unreached marker) | CRootSceneNode(node)+0x28 record +8 of a CarFactory scene: i |
| `RetailVehicleHost::sceneOperations` | K08 | none | rig records an original endpoint line | `GS3DStuff::SetColor` 0x2ded05; `irr::scene::ISceneNode::getSceneNodeFromUID` 0x273021; `GS3DStuff::SetMaterialFlag` 0x2dc0ed |
| `RetailVehicleHost::gameFactory` | K08 | none | rig implements it for the load (no unreached marker) | `CGameFactory::getInstance` 0x2db9a9 |
| `RetailVehicleHost::carSoundCallbacks` | K08 | none | rig implements it for the load (no unreached marker) | `Vehicle::RegisterCarSoundsCallbacks` 0x3083a5; `CarSounds::s_SoundCallbacks`; `Vehicle::RegisterCarSoundsCallbacks0x3083a5` |
| `RetailWorldLoadHost::setDriverOption` | K01 | frontier | rig implements it for the load (no unreached marker) | `IVideoDriver::setOption` |
| `RetailWorldLoadHost::realTime` | K01 | frontier | rig implements it for the load (no unreached marker) | device->getTimer()->getRealTime() |
| `RetailWorldLoadHost::setTargetFrameRate` | K01 | frontier | rig implements it for the load (no unreached marker) | Application+88 |
| `RetailWorldLoadHost::loadCityVisual` | K01 | frontier | rig implements it for the load (no unreached marker) | `GS3DStuff::loadCityVisual` 0x2df2e5; `GS3DStuff::loadCityPart` 0x2df1f5; `GS3DStuff::loadCityVisual0x2df2e5` |
| `RetailWorldLoadHost::buildCity` | K01 | frontier | rig implements it for the load (no unreached marker) | ---- step 4: the city build (VISIBILITY.md: sun node, lights |
| `RetailWorldLoadHost::createAllSpawnInstances` | K01 | frontier | rig implements it for the load (no unreached marker) | `SpawnPoint::CreateAllSpawnInstances` 0x3065e5; `SpawnPoint::CreateAllSpawnInstances0x3065e5` |
| `RetailWorldLoadHost::setCameraFarValue` | K01 | frontier | rig implements it for the load (no unreached marker) | `CameraManager::getInstance` 0x332539; `CameraManager::getCamera` 0x331dd5; `CameraManager::getInstance0x332539` |
| `RetailWorldLoadHost::createNeighborTris` | K01 | frontier | rig implements it for the load (no unreached marker) | `PhysicAttributes::CreateNeighborTris` 0x31cc69; `PhysicAttributes::CreateNeighborTris0x31cc69` |
| `RetailWorldLoadHost::loadArrays` | K01 | frontier | rig implements it for the load (no unreached marker) | `PhysicAttributes::LoadArrays` 0x319ed5; `PhysicAttributes::LoadArrays0x319ed5` |
| `RetailWorldLoadHost::contactListener` | K01 | frontier | rig implements it for the load (no unreached marker) | `PhysicAttributes::InitWorld` 0x31a951 |
| `RetailWorldLoadHost::contactFilter` | K01 | frontier | rig implements it for the load (no unreached marker) | (no comment) |
| `RetailWorldLoadHost::allocateVisibilityArrays` | K01 | frontier | rig implements it for the load (no unreached marker) | Last/Visible collision, scene-node and spawn-point arrays (n |
| `RetailWorldLoadHost::createSkyBox` | K01 | frontier | rig implements it for the load (no unreached marker) | `CustomSkyBoxSceneNode::CustomSkyBoxSceneNode` 0x2f96e9 |
| `RetailWorldLoadHost::createPlayer` | K01 | frontier | rig implements it for the load (no unreached marker) | `PlayerTest::PlayerTest` 0x303701; `GOM::AddGameObjectOfType` |
| `RetailWorldLoadHost::initWeaponManager` | K01 | frontier | rig implements it for the load (no unreached marker) | `WeaponManager::init` 0x3312cd; `WeaponManager::init0x3312cd` |
| `RetailWorldLoadHost::setWeaponManagerPlayer` | K01 | frontier | rig implements it for the load (no unreached marker) | `WeaponManager::setPlayer` 0x331141; `WeaponManager::setPlayer0x331141` |
| `RetailWorldLoadHost::hasMinimap` | K01 | frontier | rig implements it for the load (no unreached marker) | HudManager->minimap != NULL |
| `RetailWorldLoadHost::followPlayerOnMinimap` | K01 | frontier | rig implements it for the load (no unreached marker) | `MiniMap::setFollowedObject` |
| `RetailWorldLoadHost::switchPlayerContext0` | K01 | frontier | rig implements it for the load (no unreached marker) | `PlayerTest::switchContext` 0x301a75; `PlayerTest::switchContext0x301a75` |
| `RetailWorldLoadHost::itemValue88` | K01 | frontier | rig implements it for the load (no unreached marker) | ---- step 10 (per object of lists 0, 1, 2 in order) category |
| `RetailWorldLoadHost::registerForMapTracking` | K01 | frontier | rig implements it for the load (no unreached marker) | `MiniMap::registerForMapTracking` 0x329679; `MiniMap::registerForMapTracking0x329679` |
| `RetailWorldLoadHost::addWeapon` | K01 | frontier | rig implements it for the load (no unreached marker) | `WeaponManager::addWeapon` 0x3315c5; `WeaponManager::addWeapon0x3315c5` |
| `RetailLoadingHost::setLoadingText` | K01 | none | rig implements it for the load (no unreached marker) | `MenuManager::getInstance` 0x2e4895 |
| `RetailLoadingHost::clearTouchScreen` | K01 | none | rig implements it for the load (no unreached marker) | `Application::GetTouchScreen` |
| `RetailLoadingHost::enterGame` | K01 | none | rig records an original endpoint line | `StateMachine::switchState` |

Teardown (reached when the loaded world is destroyed; the rig marks them `TEARDOWN`):

| Interface::method | Cluster | Original callee |
| --- | --- | --- |
| `RetailNpcHost::removeAI` | K17 | `AIManager::removeAI` 0x3407e5; `AIManager::removeAI0x3407e5` |
| `RetailNpcHost::setMaterialType` | K17 | `GS3DStuff::SetMaterialType` 0x2dc0a5 |
| `RetailNpcHost::setAlpha` | K17 | `GS3DStuff::SetAlpha` 0x2df34d |
| `RetailNpcHost::removeAndDestroy` | K17 | s_gom vt+0xc RemoveAndDestroy |
| `RetailVehicleHost::player` | K08 | `PlayerTest::GetPlayer` 0x300dc9; `PlayerTest::GetPlayer0x300dc9` |
| `RetailVehicleHost::hasNode` | K08 | ---- OG-109: Update / collision / explode / repair / ~Vehicl |
| `RetailVehicleHost::stopSound` | K08 | (no comment) |
| `RetailVehicleHost::saveAndStopRadio` | K08 | savedRadioStation = radioStation; stopRadio() |
| `RetailVehicleHost::stopCarSounds` | K08 | carSoundMode = 2 (RetailVehicleSoundFeed::stopDriving) |
| `RetailVehicleHost::updateCarSounds` | K08 | `Vehicle::UpdateCarSounds` 0x30822d; `Vehicle::UpdateCarSounds0x30822d` |
| `RetailVehicleHost::vehicleDestroyed` | K08 | `EventManager::raise` |
| `RetailVehicleHost::displayOnMinimap` | K08 | `ScriptManager::displayOnMinimap` 0x33e975; `ScriptManager::displayOnMinimap0x33e975` |
| `RetailVehicleHost::destroyCarSounds` | K08 | delete carSounds / carSoundParameters |
| `RetailVehicleHost::dropExplosionAnimator` | K08 | explosionAnimator->drop() |
| `RetailVehicleHost::stopSoundChannel` | K12 | `SoundManager::stop` 0x353375 |

## Cluster tables

### K01 World-load frontier: steps 0-6, 9, 10 bindings and GSLoading (27 methods; load 27, teardown 0)

Files: `port/world_session.h`, `port/world_session.cpp (new RetailWorldSession: owners, RetailWorldLoadHost frontier, RetailLoadingHost)`. Depends on: none.
Bind-only for most: WORLD_LOAD.md "Remaining host methods" table A. Owns the production CGameFactory/CCarFactory (RetailLevelObjectFactory) and the RetailScenePoolTimer (device clock).
OG-239 status: `RetailWorldSession` composes one instance of each finished production part (K03
`RetailWorldLevelObjectTargets` / `RetailLockExplosionTargets`, K09 `RetailWorldVehiclePhysics`, K11
`RetailWorldHud` + `RetailWorldPlayerHud`, K13 `RetailAchievementState` + `RetailWorldAchievements`, K22
`RetailWorldSpawnHost`, K28 `RetailWorldScriptGame`) and borrows only the application owners, the
unported facades and the parts' unported dependencies (WORLD_LOAD.md "Production composition (OG-239)").

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailLevelObjectFactory::constructNode` (retail_level_object.h:41) | load | `CColladaDatabase::constructNode` 0x2971c9 | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | IndexCreators:throw | real 6; recorded 2; throw 2 |
| `RetailScenePoolTimer::getRealTime` (retail_scene_pool.h:22) | load | (no comment) | ? | no callee named | IndexCreators:throw | real 12 |
| `RetailWorldLoadHost::setDriverOption` (retail_world_load.h:185) | load | `IVideoDriver::setOption` | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::realTime` (retail_world_load.h:186) | load | device->getTimer()->getRealTime() | ? | no callee named | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::setTargetFrameRate` (retail_world_load.h:187) | load | Application+88 | Application | no callee named (class port: none (application statics)) | RetailSessionHost:frontier | empty 1; real 1 |
| `RetailWorldLoadHost::loadCityVisual` (retail_world_load.h:189) | load | `GS3DStuff::loadCityVisual` 0x2df2e5; `GS3DStuff::loadCityPart` 0x2df1f5; `GS3DStuff::loadCityVisual0x2df2e5` | GS3DStuff | callee not cited natively (class port: retail_world_load.h / retail_actor_scene.h (partial: no texture-layer filtering, culling)) | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::buildCity` (retail_world_load.h:193) | load | ---- step 4: the city build (VISIBILITY.md: sun node, lights | ? | no callee named | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::createAllSpawnInstances` (retail_world_load.h:195) | load | `SpawnPoint::CreateAllSpawnInstances` 0x3065e5; `SpawnPoint::CreateAllSpawnInstances0x3065e5` | SpawnPoint | cited: retail_spawn_point.h:5 ?; retail_spawn_point.h:152 RetailSpawnPointSystem::createAllSpawnInstances | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::setCameraFarValue` (retail_world_load.h:197) | load | `CameraManager::getInstance` 0x332539; `CameraManager::getCamera` 0x331dd5; `CameraManager::getInstance0x332539` | CameraManager | cited: retail_camera.h:26 retailCameraInitialFov; retail_player_camera.h:41 RetailPlayerCameraHost::enterPlayerMode | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::createNeighborTris` (retail_world_load.h:200) | load | `PhysicAttributes::CreateNeighborTris` 0x31cc69; `PhysicAttributes::CreateNeighborTris0x31cc69` | PhysicAttributes | callee not cited natively (class port: retail_actor_physics.h / retail_height.h (RetailPhysicAttributes paths)) | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::loadArrays` (retail_world_load.h:201) | load | `PhysicAttributes::LoadArrays` 0x319ed5; `PhysicAttributes::LoadArrays0x319ed5` | PhysicAttributes | callee not cited natively (class port: retail_actor_physics.h / retail_height.h (RetailPhysicAttributes paths)) | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::contactListener` (retail_world_load.h:203) | load | `PhysicAttributes::InitWorld` 0x31a951 | PhysicAttributes | cited: retail_world_load.cpp:26 initWorldBounds; retail_world_load.h:7 ? | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::contactFilter` (retail_world_load.h:204) | load | (no comment) | ? | no callee named | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::allocateVisibilityArrays` (retail_world_load.h:206) | load | Last/Visible collision, scene-node and spawn-point arrays (n | ? | no callee named | RetailSessionHost:frontier | empty 1; real 1 |
| `RetailWorldLoadHost::createSkyBox` (retail_world_load.h:209) | load | `CustomSkyBoxSceneNode::CustomSkyBoxSceneNode` 0x2f96e9 | CustomSkyBoxSceneNode | cited: retail_session.cpp:162 texture; retail_sky.h:6 ? | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::createPlayer` (retail_world_load.h:216) | load | `PlayerTest::PlayerTest` 0x303701; `GOM::AddGameObjectOfType` | PlayerTest | cited: retail_factions.h:10 ?; retail_player_object.cpp:171 RetailPlayerObject::RetailPlayerObject | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::initWeaponManager` (retail_world_load.h:217) | load | `WeaponManager::init` 0x3312cd; `WeaponManager::init0x3312cd` | WeaponManager | cited: retail_weapon_manager.h:315 RetailWeaponManager::init | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::setWeaponManagerPlayer` (retail_world_load.h:218) | load | `WeaponManager::setPlayer` 0x331141; `WeaponManager::setPlayer0x331141` | WeaponManager | cited: retail_weapon_manager.h:326 RetailWeaponManager::setPlayer | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::hasMinimap` (retail_world_load.h:219) | load | HudManager->minimap != NULL | CHudManager | no callee named (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::followPlayerOnMinimap` (retail_world_load.h:220) | load | `MiniMap::setFollowedObject` | MiniMap | cited: retail_controls.cpp:1040 playerVehicle | RetailSessionHost:frontier | empty 1; real 1 |
| `RetailWorldLoadHost::switchPlayerContext0` (retail_world_load.h:221) | load | `PlayerTest::switchContext` 0x301a75; `PlayerTest::switchContext0x301a75` | PlayerTest | cited: retail_player_object.cpp:630 RetailPlayerObject::switchContext; retail_player_object.h:178 RetailPlayerObject::switchContext | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::itemValue88` (retail_world_load.h:223) | load | ---- step 10 (per object of lists 0, 1, 2 in order) category | Item | no callee named (class port: retail_level_object_kinds.h RetailItem) | RetailSessionHost:frontier | mixed 1; real 1 |
| `RetailWorldLoadHost::registerForMapTracking` (retail_world_load.h:224) | load | `MiniMap::registerForMapTracking` 0x329679; `MiniMap::registerForMapTracking0x329679` | MiniMap | cited: retail_level_object_kinds.h:201 RetailShopObject::load; retail_minimap.h:112 Tracked::registerForMapTracking | RetailSessionHost:frontier | real 2 |
| `RetailWorldLoadHost::addWeapon` (retail_world_load.h:225) | load | `WeaponManager::addWeapon` 0x3315c5; `WeaponManager::addWeapon0x3315c5` | WeaponManager | cited: retail_weapon_manager.h:316 RetailWeaponManager::addWeapon | RetailSessionHost:frontier | real 2 |
| `RetailLoadingHost::setLoadingText` (retail_world_load.h:330) | load | `MenuManager::getInstance` 0x2e4895 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |
| `RetailLoadingHost::clearTouchScreen` (retail_world_load.h:331) | load | `Application::GetTouchScreen` | Application | callee not cited natively (class port: none (application statics)) | - | real 1 |
| `RetailLoadingHost::enterGame` (retail_world_load.h:332) | load | `StateMachine::switchState` | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | recorded 1 |

#### K01 status (OG-186)

`port/world_session.h/.cpp`: `RetailWorldSession` owns the graph, the scene pools with the device clock,
the tables, the anim_ingame globals, `RetailPhysicAttributesWorld` with its listener / filter, the
class statics, CGameFactory / CCarFactory, the canonical creators, the step-3/4/6 city, build and
terrain objects, the step-9 Player world, `RetailSessionHost` with this frontier, the loader and the
GSLoading state (WORLD_LOAD.md "Production world session (OG-186)"). 24 of the 27 methods run on a
native owner (`constructNode` since OG-247, with a CCarFactory blocker); `enterGame` runs `switchState<GS3DStuff>` on the application StateMachine since OG-249 (STATE_MACHINE.md); the next update runs `GS3DStuff::update` 0x2e078d since OG-250 and the retail load passes SpawnPoint::UpdateSpawnCenters 0x307101 (K07 isInCinematic, OG-205) and stops at `GS3DStuff::checkForDespawn(LevelObject*)` 0x2dd0c1; `createSkyBox` is
RetailSessionHost's own (its frontier call is `setDriverOption`).

| Method | Production owner (RetailWorldSession) |
| --- | --- |
| `RetailLevelObjectFactory::constructNode` | `RetailColladaSceneFactory::constructNode` (OG-247): CColladaDatabase::constructNode 0x2971c9 over `RetailActorScene::constructNode` (one SNode subtree under a fresh root, no onPostLoad, no animator tail; WORLD_LOAD.md "CColladaDatabase::constructNode (OG-247)"). CCarFactory still throws (no caller). The retail load's RPG reaches it. |
| `RetailScenePoolTimer::getRealTime` | `RetailDeviceTimer` (steady_clock ms since its epoch, u32) |
| `setDriverOption` | the application `RetailVideoDriverOptions::setOption` (steps 1 and 7; 0x92 after step 7), ported: CCommonGLDriver::setOption 0x2c5a51 / CNullDriver::setOption 0x2bf775, ctor value 0x12 (0x2c1a86) |
| `realTime` | `RetailDeviceTimer` (the scene pools' clock) |
| `setTargetFrameRate` | the application's Application +0x58 word (borrowed) |
| `loadCityVisual` | the next part of `loadCityAssets` (descriptor checked against the decoded part) |
| `buildCity` | `retailVisibilityCityWorld`, `retailBatchCityStream` + `RetailBatchGrid`, `RetailVisibilityOctTree(roots, 20)` |
| `createAllSpawnInstances` | `RetailSpawnPointSystem::createAllSpawnInstances` (bound after step 2) |
| `setCameraFarValue` | `RetailCameraManager::node.farValue` (application camera) |
| `createNeighborTris` | `loadCityScene` of the heightmap (the one mesh) |
| `loadArrays` | `loadCityNavigation` (city_assets, newly exposed), the session's `RetailPhysicMaterialTypes` (all eight MATERIAL_TYPE_* words, read by Character, NPC, Player, Vehicle, side missions), `RetailHeightTerrain` |
| `contactListener` | `RetailContactListener` over the K23 `RetailWorldContactHost` (OG-200) |
| `contactFilter` | `RetailContactFilter` (live lookup of the Player's owner; SetCurrentJumpShape handler borrowed) |
| `allocateVisibilityArrays` | `RetailVisibilityPass` over the step-4 tree |
| `createSkyBox` | RetailSessionHost (frontier part: `setDriverOption(16, ...)`) |
| `createPlayer` | `retailWorldLoadCreatePlayer` over the session's `RetailPlayerWorld` (+ `RetailWeaponManager`, built at step 9: a documented lifetime deviation from Application +0x50) |
| `initWeaponManager` / `setWeaponManagerPlayer` / `addWeapon` | `RetailWeaponManager::init` / `setPlayer` / `addWeapon` |
| `hasMinimap` / `followPlayerOnMinimap` / `registerForMapTracking` | the application `RetailMiniMap` (CHudManager +0x88); MiniMap +0x44 (0x2e026e..0x2e0276) held in `RetailWorldSession::followed`; `RetailMiniMap::registerForMapTracking` |
| `switchPlayerContext0` | `RetailPlayerObject::switchContext(0, false)` |
| `itemValue88` | `RetailItem::itemType` |
| `RetailLoadingHost::setLoadingText` | the application `RetailMenuManager::setText(8, text, NULL)` |
| `RetailLoadingHost::clearTouchScreen` | the application `TouchScreenBase::clear` |
| `RetailLoadingHost::enterGame` | `switchState<GS3DStuff>` 0x2e2be9 on the application `StateMachine` (`RetailWorldSessionOwners::stateMachine`, OG-249): `RetailGS3DStuff` over the session's owners, then `_switchState` (GSLoading::dtor 0x2e2c99, ~GSLoading, GS3DStuff::ctor 0x2dbef9) |

Retail run (`retail_world_session_assets`): steps 0..4 complete, the first other-cluster method is
K42 `RetailMenuHost::findText` (GSLoading's `MenuManager::setText`, before step 0), and the load stops
in step 5 at a K01 blocker of the production CGameFactory: `./p_smoke_00.bdae` (the first vehicle's
smoke pool, Vehicle::setupSceneNode) is an SInstanceEmitter scene (collada::CParticleSystemSceneNode),
which `RetailActorScene` has no node for.

### K02 Session boundary: sky / glow / trail / fog / bullet renderer statements (25 methods; load 14, teardown 0)

Files: `port/world_host_boundary.h`, `port/world_host_boundary.cpp`. Depends on: K01.
RetailSessionBoundary + RetailBulletTraceHost. Replaces vulkan.cpp CityRender::sky / sunGlow (duplicates).

**OG-191 status.** `RetailWorldSessionBoundary` (world_host_boundary.h) is the production boundary;
RetailWorldSession builds it and hands it to RetailSessionHost (WORLD_LOAD.md "Production session
boundary (OG-191, cluster K02)"). The Prod impl column names each method's native owner.

* **Other clusters.** `scriptGameWorld`, `missionHost` and `wantedWorld` return constructor
  dependencies: K28 `RetailScriptGameWorld`, K30 `RetailMissionHost`, K32 `RetailWantedHost`
  (`RetailWorldSessionOwners`).
* **Blocker.** `decodePreloadSound` throws. SoundManager::_getSoundData 0x352f4d needs
  CSoundDataPool / CSoundDecoderMSWAV, which are not ported. The retail data never reaches it:
  no Res.array entry has 0x100000.
* **Correction.** BulletTraceManager() 0x2f0f89 builds its impacts with DefaultFactory, not
  CGameFactory. Its GOT slot 0x4b4988 holds CColladaDatabase::DefaultFactory 0x4b6460.
  The retail_session.h comment said CGameFactory (corrected).
* **Phase.** `playerContext` is listed as frame, but step 11 reaches it during the load (loadScript's
  opcode-4 setState).
* **Ported for this cluster.** CPositionX / CPositionY library tracks: `./beretta_flash.bdae`
  animates the X translation.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailSessionBoundary::texture` (retail_session.h:77) | load | ---- steps 7 / 8 driver->getTexture(path) (vt+0x54) | (virtual vt+0x54) | no callee named | RetailWorldSessionBoundary -> RetailVideoDriverTextures::getTexture (CTextureManager::getTexture 0x2b8665) | real 1 |
| `RetailSessionBoundary::sunPosition` (retail_session.h:78) | load | step-4 sunNode->getPosition() (vt+0xb0) | (virtual vt+0xb0) | no callee named | RetailWorldSessionBoundary::sunPosition (getSceneNodeFromUID over the session CityAssets) | real 1 |
| `RetailSessionBoundary::attachSkyBox` (retail_session.h:81) | load | The scene statements around the sky ctor: getMaterial(0) tex | ? | no callee named | RetailWorldSessionBoundary::attachSkyBox (root child + retailSkyBoxRelative) | real 1 |
| `RetailSessionBoundary::addSunGlowBillboard` (retail_session.h:83) | load | smgr->addBillboardSceneNode(0, (10, 10), (0, 0, 0), -1, whit | (virtual vt+0x58) | no callee named | RetailWorldSessionBoundary::addSunGlowBillboard (root child) | real 1 |
| `RetailSessionBoundary::attachSunGlow` (retail_session.h:87) | load | The glow node's material calls, setSize, the sun node's getP | ? | no callee named | RetailWorldSessionBoundary::attachSunGlow (camera child) | real 1 |
| `RetailSessionBoundary::scriptGameWorld` (retail_session.h:93) | load | `ScriptManager::loadGame` 0x33ef25; `ScriptManager::resetGame` 0x33ed95 | ScriptManager | cited: retail_script_vm.cpp:1640 ?; retail_script_vm.h:432 ? | RetailWorldSessionBoundary: K28 RetailScriptGameWorld dependency | real 1 |
| `RetailSessionBoundary::missionHost` (retail_session.h:96) | load | `ScriptManager::missionIdle` 0x33d2e1; `Mission::idle` 0x3365a5 | ScriptManager | cited: retail_session.cpp:81 missionIdle; retail_mission_lifecycle.h:4 ? | RetailWorldSessionBoundary: the session's K30 RetailWorldMissionHost (OG-217) | real 1 |
| `RetailSessionBoundary::playerContext` (retail_session.h:97) | frame | `PlayerTest::GetPlayer` 0x300dc9 | PlayerTest | cited: retail_weapon_manager.h:290 RetailWeaponShopEntry::~RetailWeaponManagerHost | RetailWorldSessionBoundary::playerContext (session PlayerTest +428, after step 9) | frontier 1 |
| `RetailSessionBoundary::createTrailMesh` (retail_session.h:99) | load | `Trail::CreateMeshSceneNode` 0x348cfd | GS3DStuff | cited: retail_trail.h:25 RetailTrail::init | retailTrailCreateMeshSceneNode (Trail::CreateMeshSceneNode 0x348cfd) | real 1 |
| `RetailSessionBoundary::applyFog` (retail_session.h:100) | load | driver->setFog (vt+0xe8) | (virtual vt+0xe8) | no callee named | RetailVideoDriverFog::setFog (CCommonGLDriver::setFog 0x2c54d1, unicorn oracle) | real 1 |
| `RetailSessionBoundary::applyOrientation` (retail_session.h:101) | load | vt+0x1a4, vt+0x19c | (virtual vt+0x1a4) | no callee named | RetailVideoDriverOrientation (0x2c4625 / 0x2c460d) | real 1 |
| `RetailSessionBoundary::wantedWorld` (retail_session.h:104) | load | ---- WantedLevelManager callees outside WantedLevelManager.c | WantedLevelManager | no callee named (class port: retail_wanted.h RetailWantedLevelManager (session RetailWantedState)) | RetailWorldSessionBoundary: K32 RetailWantedHost dependency | real 1 |
| `RetailSessionBoundary::decodePreloadSound` (retail_session.h:106) | frame | `SoundManager::_getSoundData` 0x352f4d | SoundManager | callee not cited natively (class port: retail_audio.h RetailAudio) | RetailWorldSessionBoundary: blocker (CSoundDataPool / CSoundDecoderMSWAV unported; no retail preload entry) | real 1 |
| `RetailSessionBoundary::createBulletImpacts` (retail_session.h:110) | load | `CColladaDatabase::constructScene` | ISceneNode | cited: retail_scene_pool.h:148 Pool::?; retail_visibility.cpp:699 construct | RetailWorldSessionBoundary::createBulletImpacts (0x2f0f89 material, DefaultFactory scenes + animator) | real 1 |
| `RetailSessionBoundary::bulletTraceHost` (retail_session.h:111) | load | the impact scenes, lrand48, render | GS3DStuff | no callee named (class port: retail_world_load.h / retail_actor_scene.h (partial: no texture-layer filtering, culling)) | RetailWorldSessionBoundary::BulletHost | real 1 |
| `RetailSessionBoundary::attachBulletManager` (retail_session.h:112) | load | root addChild(manager), drop | GS3DStuff | no callee named (class port: retail_world_load.h / retail_actor_scene.h (partial: no texture-layer filtering, culling)) | RetailWorldSessionBoundary::attachBulletManager (root child) | real 1 |
| `RetailBulletTraceHost::traceRand48` (retail_weapon_effects.h:183) | frame | lrand48 | ? | no callee named | BulletHost -> application RetailRandom48::lrand48 | mixed 1; notReached 1 |
| `RetailBulletTraceHost::impactSetVisible` (retail_weapon_effects.h:185) | frame | Impact node i ("./beretta_flash.bdae" scenes the ctor builds | ? | no callee named | BulletHost -> impact RetailActorSceneNode::setVisible | notReached 1; recorded 1 |
| `RetailBulletTraceHost::impactSetPosition` (retail_weapon_effects.h:186) | frame | (no comment) | ? | no callee named | BulletHost -> impact RetailActorSceneNode::setPosition | notReached 1; recorded 1 |
| `RetailBulletTraceHost::impactSetRotation` (retail_weapon_effects.h:187) | frame | (no comment) | ? | no callee named | BulletHost -> impact RetailActorSceneNode::setRotation | notReached 1; recorded 1 |
| `RetailBulletTraceHost::impactUpdateAbsolutePosition` (retail_weapon_effects.h:188) | frame | (no comment) | ? | no callee named | BulletHost -> impact updateAbsolutePosition | notReached 1; recorded 1 |
| `RetailBulletTraceHost::impactRestartTimeline` (retail_weapon_effects.h:191) | frame | First animator's getTimelineCtrl(); when present: setLoop(fa | ? | no callee named | BulletHost -> RetailTimeline setLoop / jumpTo(startTime) / retailWepaonAnimCallback | notReached 1; recorded 1 |
| `RetailBulletTraceHost::cameraAbsolutePosition` (retail_weapon_effects.h:195) | frame | render: active camera absolute position, setMaterial(materia | ? | no callee named | BulletHost -> RetailCameraManager::node.position | notReached 1; recorded 1 |
| `RetailBulletTraceHost::setMaterialAndIdentity` (retail_weapon_effects.h:196) | frame | (no comment) | ? | no callee named | BulletHost -> RetailBulletTraceDraw (recorded driver state) | notReached 1; recorded 1 |
| `RetailBulletTraceHost::drawTriangles` (retail_weapon_effects.h:197) | frame | (no comment) | ? | no callee named | BulletHost -> RetailBulletTraceDraw (recorded draw, takeBulletTraceDraws) | notReached 1; recorded 1 |

### K03 Lock and targeting (Lock singleton, LevelObject target / highlight hosts) (13 methods; load 4, teardown 0)

Files: `port/retail_lock.h`, `port/retail_lock.cpp (new: Lock 0x2fd079 ctor billboard, getInstance, setTarget)`, `port/world_host_targets.cpp`. Depends on: K01.
Load-critical: PlayerTest ctor _SetTarget(0,false) reaches Lock::getInstance / setTarget at step 9.
OG-187 status: all 13 methods have a production implementation over the native Lock (`retail_lock.h`:
Lock::Lock 0x2fd079, getInstance 0x2fd1cd, setTarget 0x2fd205, clean 0x2fd055) and the hosts of
`world_host_targets.h`. See LOCK.md (original-execution oracle `port/build/og187/og187_lock.py`).
OG-239 status: `RetailWorldSession` composes `RetailWorldLevelObjectTargets` (the world loader's
targets / highlights; `RetailWorldSessionOwners::targets` / `highlights` are gone) and
`RetailLockExplosionTargets` (`lockExplosionTargets()`, the K15 facade's two Lock rows) over its
`RetailLockInstance`.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailPlayerTargetCamera::mode` (retail_character_target.h:46) | load | `CameraManager` +0x10 (`RetailCameraManager::mode`) | ? | native: retail_lock.h / world_host_targets.h (OG-187) | RetailWorldTargetCamera:real (OG-187) | real 3 |
| `RetailPlayerTargetCamera::enterMode` (retail_character_target.h:47) | frame | `CameraManager::enterMode` 0x3322bd | ? | native: retail_lock.h / world_host_targets.h (OG-187) | RetailWorldTargetCamera:real (OG-187) | notReached 1; real 1; recorded 1 |
| `RetailPlayerTargetLock::setTarget` (retail_character_target.h:53) | load | `Lock::getInstance` 0x2fd1cd; `Lock::setTarget` 0x2fd205 | ? | native: retail_lock.h / world_host_targets.h (OG-187) | RetailLockInstance:real (OG-187) | empty 1; real 4; recorded 3; throw 1 |
| `RetailPlayerTargetHost::notifyNpcTargeted` (retail_character_target.h:58) | frame | `NPC::notifyTargeted` 0x2fedad | ? | native: retail_lock.h / world_host_targets.h (OG-187) | RetailWorldPlayerTargets:real (OG-187, retailNpcNotifyTargeted) | notReached 1; real 1; recorded 1 |
| `RetailPlayerTargetHost::camera` (retail_character_target.h:61) | load | `CameraManager::getInstance` 0x332539 | ? | native: retail_lock.h / world_host_targets.h (OG-187) | RetailWorldPlayerTargets:real (OG-187) | real 1; recorded 2 |
| `RetailPlayerTargetHost::combatIdle` (retail_character_target.h:62) | frame | `Character::goToCombatIdle` 0x2f2581 | ? | native: retail_lock.h / world_host_targets.h (OG-187) | RetailWorldPlayerTargets:real (OG-187; the Player combat view is a K05 RetailPlayerCombatSource) | notReached 1; real 1; recorded 1 |
| `RetailPlayerTargetHost::lock` (retail_character_target.h:63) | load | `Lock::getInstance` 0x2fd1cd | ? | native: retail_lock.h / world_host_targets.h (OG-187) | RetailWorldPlayerTargets:real (OG-187) | real 1; recorded 2 |
| `RetailLevelObjectHighlightHost::removeChild` (retail_level_object.h:51) | frame | `ISceneNode::removeChild` 0x2731f5 | ? | native: retail_lock.h / world_host_targets.h (OG-187) | RetailWorldLevelObjectTargets:real (OG-187; a found highlight edge throws: no producer is ported and the host borrows no graph; RetailActorGraph has nested edges since OG-244) | empty 3; notReached 1; real 2; throw 4 |
| `RetailLevelObjectLock::targets` (retail_level_object.h:58) | frame | `Lock::getInstance` 0x2fd1cd (+4 compare) | ? | native: retail_lock.h / world_host_targets.h (OG-187) | RetailLockInstance:real (OG-187) | real 6 |
| `RetailLevelObjectTargetHost::player` (retail_level_object.h:68) | frame | `PlayerTest::GetPlayer` 0x300dc9; `PlayerTest::GetPlayer0x300dc9` | PlayerTest | native: retail_lock.h / world_host_targets.h (OG-187) | RetailWorldLevelObjectTargets:real (OG-187, RetailCharacterHost::player) | mixed 2; notReached 1; real 3; throw 4 |
| `RetailLevelObjectTargetHost::lock` (retail_level_object.h:69) | frame | `Lock::getInstance` 0x2fd1cd; `Lock::getInstance0x2fd1cd` | Lock | native: retail_lock.h / world_host_targets.h (OG-187) | RetailWorldLevelObjectTargets:real (OG-187) | notReached 1; real 6; throw 3 |
| `RetailExplosionHost::lockTarget` (retail_weapon_effects.h:55) | frame | `Lock::getInstance` 0x2fd1cd | Lock | native: retail_lock.h / world_host_targets.h (OG-187) | RetailLockExplosionTargets:real (OG-187; the K15 facade forwards) | notReached 1; real 1 |
| `RetailExplosionHost::lockClearTarget` (retail_weapon_effects.h:56) | frame | `Lock::setTarget` 0x2fd205 | Lock | native: retail_lock.h / world_host_targets.h (OG-187) | RetailLockExplosionTargets:real (OG-187; the K15 facade forwards) | notReached 1; recorded 1 |

### K04 Player context switch (step 9 switchContext) and Player construction (17 methods; load 16, teardown 0)

Files: `port/world_host_player.h`, `port/world_host_player_context.cpp`. Depends on: K01, K03.
Production switchPlayerContext0 runs the real RetailPlayerObject::switchContext; the rig does not.
OG-190 status: all 17 methods have a production implementation: `RetailWorldPlayerHost` (the
RetailPlayerObjectHost facade) and `RetailWorldPlayerContext` / `RetailWorldPlayerPhysics` in
`world_host_player.h`, composed by `RetailWorldSession` at step 9. showCash / retroEffect forward to
the K11 `RetailPlayerHudPart` dependency. retail_world_session_assets: switchPlayerContext0 now stops at
K32 `RetailWantedHost::meterResetTimer` (resetWantedLevel's WantedMeter calls through the production K02
boundary, OG-191); with that and K11
answered (world_host_player_assets), switchContext(0) completes in the original call order.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailCharacterPhysics::resetPhysicInfo` (retail_character.h:103) | frame | `PhysicAttributes::ResetPhysicInfo` 0x319d65; `PhysicInfo::Reset` 0x319cd5; `PhysicAttributes::ResetPhysicInfo0x319d65` | PhysicAttributes | callee not cited natively (class port: retail_actor_physics.h / retail_height.h (RetailPhysicAttributes paths)) | RetailWorldPlayerPhysics:real (OG-190, RetailHeightController::reset = PhysicInfo::Reset per slot + ground bytes) | empty 1; notReached 2; real 1 |
| `RetailPlayerObjectHost::realTime` (retail_player_object.h:76) | load | ---- frame IrrlichtDevice timer getRealTime | ? | no callee named | RetailWorldPlayerContext:real (OG-190, the session RetailDeviceTimer) | recorded 2 |
| `RetailPlayerObjectHost::targetWorld` (retail_player_object.h:100) | load | `PlayerTest::_SetTarget` 0x301261; `NPC::notifyTargeted` 0x2fedad; `CameraManager::getInstance` 0x332539 | PlayerTest | cited: retail_player_object.cpp:600 RetailPlayerObject::setPlayerTarget; retail_player_object.h:189 RetailPlayerObject::setPlayerTarget | RetailWorldPlayerHost:real (OG-190, the session-composed K03 RetailWorldPlayerTargets) | real 2 |
| `RetailPlayerObjectHost::createPhysicAttributes` (retail_player_object.h:119) | load | `PlayerTest::PlayerTest` 0x303701; `PhysicAttributes::PhysicAttributes` 0x31b29d | PlayerTest | cited: retail_factions.h:10 ?; retail_player_object.cpp:171 RetailPlayerObject::RetailPlayerObject | RetailWorldPlayerContext:real (OG-190, RetailWorldPlayerPhysics over the step-6 terrain and s_world) | recorded 1; recorded(out-of-class) 1 |
| `RetailPlayerObjectHost::freezeRunningScripts` (retail_player_object.h:122) | load | `ScriptManager::freezeRunningScripts` 0x33e9c1 | ScriptManager | cited: retail_script_vm.h:347 RetailScriptVm::freezeRunningScripts | RetailWorldPlayerContext:real (OG-190, RetailSessionHost::freezeRunningScripts -> RetailScriptExecution; zero iterations before loadScript) | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::unlockFrozenScripts` (retail_player_object.h:123) | load | `ScriptManager::unlockFrozenScripts` 0x33ecc1 | ScriptManager | cited: retail_script_vm.h:348 RetailScriptVm::unlockFrozenScripts | RetailWorldPlayerContext:real (OG-190, RetailSessionHost::unlockFrozenScripts) | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::resetWantedLevel` (retail_player_object.h:124) | load | `WantedLevelManager::resetWantedLevel` 0x342f7d | WantedLevelManager | cited: retail_wanted.h:67 RetailWantedLevelManager::resetWantedLevel; vulkan.cpp:3136 resetWantedLevel | RetailWorldPlayerContext:real (OG-190, RetailSessionHost::resetWantedLevel; its WantedMeter calls are the K02 wanted world) | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::constructContextScene` (retail_player_object.h:127) | load | `CColladaDatabase::constructScene` | ISceneNode | cited: retail_scene_pool.h:148 Pool::?; retail_visibility.cpp:699 construct | RetailWorldPlayerContext:real (OG-190, DefaultFactory over RetailActorLoadedResource; NULL / particle emitters throw) | notReached 1; recorded(out-of-class) 1 |
| `RetailPlayerObjectHost::bindContextAnimation` (retail_player_object.h:129) | load | `Character::bindAnimation` 0x2f23fd; `Character::bindAnimation0x2f23fd` | Character | cited: retail_character.h:38 RetailCharacterGlobals::?; retail_character.h:198 RetailCharacter::attachAnimation | RetailWorldPlayerContext:real (OG-190, RetailActorAnimationHost + RetailActorAnimationBinding over the Player clock) | notReached 1; recorded(out-of-class) 1 |
| `RetailPlayerObjectHost::setContextMaterialFiltering` (retail_player_object.h:136) | load | `GS3DStuff::SetMaterialFiltering` 0x2dc4a9 | GS3DStuff | callee not cited natively (class port: retail_world_load.h / retail_actor_scene.h (partial: no texture-layer filtering, culling)) | RetailWorldPlayerContext:real (OG-190, GS3DStuff::SetMaterialFiltering 0x2dc4a9 ported; ITexture filter state kept by the part, RetailTextureFilterState) | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::setContextCulling` (retail_player_object.h:139) | load | `GS3DStuff::SetCulling` 0x2dc079; `ISceneNode::setAutomaticCulling` 0x272a31 | GS3DStuff | callee not cited natively (class port: retail_world_load.h / retail_actor_scene.h (partial: no texture-layer filtering, culling)) | RetailWorldPlayerContext:real (OG-190, GS3DStuff::SetCulling 0x2dc079 ported; ISceneNode +0x120 on RetailActorSceneNode::setAutomaticCulling) | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::bindBodyUserData` (retail_player_object.h:141) | load | `GS3DStuff::FindAMesh` 0x2dc175 | GS3DStuff | cited: retail_visibility.cpp:826 findAMesh | RetailWorldPlayerContext:real (OG-190, RetailActorPhysics::rebindLiveMetadata with FindAMesh = RetailActorSceneNode::findMesh) | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::hudSwitchWeapon` (retail_player_object.h:142) | load | `CHudManager::switchWeapon` 0x323d19 | CHudManager | cited: retail_weapon_manager.h:8 ? | RetailWorldPlayerContext:real (OG-190, retailHudSwitchWeapon over the K11 RetailPlayerHudPart::weaponHud) | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::hudShowCash` (retail_player_object.h:143) | load | `CHudManager::showCash` 0x3237e1 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | RetailWorldPlayerContext -> K11 RetailPlayerHudPart::showCash (production: RetailWorldPlayerHud over RetailWorldHud) | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::updateContextSky` (retail_player_object.h:146) | load | The sky block: getSkyBoxTexture / getSkyBox material compare | ? | no callee named | RetailWorldPlayerContext:real (OG-190, retailSwitchContextSky over RetailSessionHost::skyBoxNode / skyBoxTexture) | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::setMap` (retail_player_object.h:147) | load | `Map::setMap` 0x328b41 | MiniMap | cited: retail_minimap.h:66 RetailMapState::setMap | RetailWorldPlayerContext:real (OG-190, RetailVideoDriverTextures removeTexture 0x2c071d / getTexture + RetailMapState::setMap; other types recompute the scale) | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::retroEffect` (retail_player_object.h:148) | load | `CHudManager::retroEffect` 0x3235fd | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | RetailWorldPlayerContext -> K11 RetailPlayerHudPart::retroEffect (production: RetailWorldPlayerHud over RetailWorldHud) | notReached 1; recorded 1 |

### K05 Player object frame host (PlayerTest update callees, observer, shop, direct controller) (33 methods; load 0, teardown 0)

Files: `port/world_host_player_frame.cpp`. Depends on: K04.

OG-203: `RetailWorldPlayerFrame` (world_host_player_frame.h) is the production `RetailPlayerFramePart` of the
K04 facade, built by RetailWorldSession at step 9 (the `playerFrame` session owner is gone). Its 20 rows run
over native owners: the WantedLevelManager word and the session host's `_processWantedLevel`, CControlManager
update / exitSniping, CameraManager::getPosition, Character::updateAnimation over the K04 animator
(`RetailWorldPlayerContext::pose`), the K04 AnimationInfo root, EventManager::raise(EvNPCVehicle 19), the named
Vehicles of the GameObjectManager lists (isDead, Stop, applyDamage, the setVehicle retype and the rent(false)
release), PlayerTest::onObjectKilled 0x304c05 and PlayerTest::orientTowards 0x302241 as ports, the K20 seats
(vehicleObject / vehicleName), Character::ready / switchCombatAnimation over the K05 combat view, and
SaveGame::SampleAndSave. Strict stop: `moveTo` (PlayerTest::moveTo 0x302361 first reaches the unported
Vehicle::isDoorClear 0x30a731). The 13 other rows already have production owners and are not duplicated:
`RetailDirectPlayerHost` is RetailPlayerObject::ControllerHost (retail_player_object.cpp), `RetailPlayerShop` is
RetailWorldKindsHost::ShopView (K27, world_host_kinds.cpp), and `RetailPlayerObserver::call` is a test
observation seam production leaves unset. Test: tests/world_host_player_frame.cpp over
tests/world_host_player_frame_original.inc (the original ARM bodies under unicorn).

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailDirectPlayerHost::isDead` (retail_actor_controller.h:43) | frame | (no comment) | ? | no callee named | - | recorded 1 |
| `RetailDirectPlayerHost::isDown` (retail_actor_controller.h:44) | frame | (no comment) | ? | no callee named | - | recorded 1 |
| `RetailDirectPlayerHost::hasVehicle` (retail_actor_controller.h:45) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailDirectPlayerHost::positionCm` (retail_actor_controller.h:46) | frame | (no comment) | ? | no callee named | - | recorded 1 |
| `RetailDirectPlayerHost::turnToward` (retail_actor_controller.h:47) | frame | (no comment) | ? | no callee named | - | recorded 1 |
| `RetailDirectPlayerHost::selectAnimation` (retail_actor_controller.h:48) | frame | (no comment) | ? | no callee named | - | recorded 1 |
| `RetailDirectPlayerHost::checkWeaponReload` (retail_actor_controller.h:49) | frame | (no comment) | ? | no callee named | - | recorded 1 |
| `RetailDirectPlayerHost::clearTarget` (retail_actor_controller.h:50) | frame | `Player::_SetTarget` | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | - | recorded 1 |
| `RetailDirectPlayerHost::setAnimatedRootTranslation` (retail_actor_controller.h:51) | frame | (no comment) | ? | no callee named | - | recorded 1 |
| `RetailPlayerShop::radius` (retail_player_object.h:55) | frame | `Shop::getRadius` | Shop | callee not cited natively (class port: retail_level_object_kinds.h RetailShopObject) | - | - |
| `RetailPlayerShop::position` (retail_player_object.h:56) | frame | LevelObject vt+0x30 GetPosition | LevelObject | no callee named (class port: retail_level_object.h RetailLevelObject) | - | - |
| `RetailPlayerShop::trigger` (retail_player_object.h:57) | frame | `Shop::trigger` 0x305e29 | Shop | cited: retail_level_object_kinds.h:205 RetailShopObject::trigger; retail_level_object_kinds_shop.cpp:1 ? | - | - |
| `RetailPlayerObserver::call` (retail_player_object.h:66) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailPlayerObjectHost::processWantedLevel` (retail_player_object.h:77) | frame | WantedLevelManager +8 = 0; _processWantedLevel | WantedLevelManager | no callee named (class port: retail_wanted.h RetailWantedLevelManager (session RetailWantedState)) | - | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::controlsUpdate` (retail_player_object.h:78) | frame | `CControlManager::update` 0x32d72d | CControlManager | cited: retail_controls.h:381 RetailControlManager::update | - | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::cameraPosition` (retail_player_object.h:82) | frame | `CameraManager::getPosition` 0x331ff1 | CameraManager | cited: retail_camera.h:323 RetailCameraManager::position | - | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::updateAnimation` (retail_player_object.h:84) | frame | `Character::updateAnimation` 0x2f3489 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | - | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::rootBonePosition` (retail_player_object.h:86) | frame | `ISceneNode::getPosition` 0x272a2d | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | - | notReached 1; real 1 |
| `RetailPlayerObjectHost::raiseNpcVehicleEvent` (retail_player_object.h:88) | frame | `EventManager::raise` 0x35494d; `EventManager::raise` | EventManager | cited: retail_events.h:66 RetailEventManager::raise; vulkan.cpp:2996 raise | - | notReached 2 |
| `RetailPlayerObjectHost::vehicleIsDead` (retail_player_object.h:89) | frame | Vehicle vt+0x54 isDead | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | notReached 2 |
| `RetailPlayerObjectHost::moveTo` (retail_player_object.h:90) | frame | `PlayerTest::moveTo` 0x302361 | PlayerTest | cited: retail_mission.cpp:519 playerInitDriving; retail_player.h:239 RetailPlayerDoorObservation::frame | - | notReached 2 |
| `RetailPlayerObjectHost::onObjectKilled` (retail_player_object.h:91) | frame | `PlayerTest::onObjectKilled` 0x304c05 | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | - | notReached 2 |
| `RetailPlayerObjectHost::orientTowards` (retail_player_object.h:101) | frame | `PlayerTest::orientTowards` 0x302241 | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | - | notReached 2 |
| `RetailPlayerObjectHost::vehicleStop` (retail_player_object.h:102) | frame | Vehicle vt+0x70 Stop | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | notReached 2 |
| `RetailPlayerObjectHost::vehicleObject` (retail_player_object.h:104) | frame | The Vehicle object of a name (and back): the Character +188  | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | notReached 2 |
| `RetailPlayerObjectHost::vehicleName` (retail_player_object.h:105) | frame | (no comment) | ? | no callee named | - | notReached 2 |
| `RetailPlayerObjectHost::ready` (retail_player_object.h:106) | frame | `Character::ready` 0x2f26ad | Character | cited: retail_character.h:280 RetailCharacter::?; retail_character.h:507 RetailCharacterCombatContext::retailCharacterReady | - | notReached 2 |
| `RetailPlayerObjectHost::exitSniping` (retail_player_object.h:108) | frame | `CControlManager::exitSniping` 0x32d45d | CControlManager | cited: retail_controls.h:378 RetailControlManager::exitSniping | - | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::vehicleApplyDamage` (retail_player_object.h:109) | frame | Vehicle vt+0x84 applyDamage | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | notReached 2 |
| `RetailPlayerObjectHost::retypeUsedVehicle` (retail_player_object.h:114) | frame | `PlayerTest::setVehicle` 0x301f01 | PlayerTest | cited: retail_player_object.h:201 RetailPlayerObject::setVehicle; retail_player_object.h:214 RetailPlayerObject::setVehicleName | - | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::releaseRentedVehicle` (retail_player_object.h:116) | frame | `PlayerTest::setLastUsedVehicle` 0x301ebd | PlayerTest | cited: retail_player_object.cpp:383 releaseRentedVehicle | - | empty 1; notReached 1 |
| `RetailPlayerObjectHost::sampleAndSave` (retail_player_object.h:149) | frame | `SaveGame::SampleAndSave` 0x344821 | SaveGame | cited: retail_save.h:116 RetailSaveWeaponState::~RetailSaveSource; retail_save.h:210 RetailPersistenceReader::retailSampleAndSave | - | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::switchCombatAnimation` (retail_player_object.h:152) | frame | `Character::switchCombatAnimation` 0x2f517d | Character | cited: retail_character.h:281 RetailCharacter::?; retail_character.h:510 RetailCharacterCombatContext::retailCharacterSwitchCombatAnimation | - | notReached 1; recorded 1 |

### K06 Player host: vehicle enter/exit/doors (RetailPlayerHost, vehicle side) (18 methods; load 0, teardown 0)

Files: `port/world_host_player_vehicle.cpp`. Depends on: K04, K09.
vulkan.cpp CityPlayerCarHost implements RetailPlayerHost over city_view playback: consolidation target.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailPlayerHost::setDoorVehicle` (retail_player.h:89) | frame | `GS3DStuff::s_vehicle` | GS3DStuff | cited: vulkan.cpp:3823 setDoorVehicle | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::moveToDoor` (retail_player.h:102) | frame | `ISceneNode::getAbsolutePosition` 0x273b3d; `Character::SetPosition` 0x2f2c61 | ISceneNode | cited: retail_character.h:132 RetailCharacter::setPosition | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::syncBodyToPosition` (retail_player.h:104) | frame | `LevelObject::GetPosition` 0x31684d | LevelObject | cited: retail_actor_floor.h:11 RetailActorFloorState::retailActorCachedPosition; retail_level_object.cpp:136 std::runtime_error | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::faceAwayFromVehicleRight` (retail_player.h:106) | frame | `LevelObject::GetRight` 0x317855; `Character::facing` | LevelObject | cited: retail_level_object.cpp:147 std::runtime_error; retail_level_object.h:118 RetailLevelObject::getRight | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::clearDoorVehicle` (retail_player.h:153) | frame | `GS3DStuff::s_vehicle` = 0 (teleportTo 0x304895) | GS3DStuff | world_host_player_context.cpp:310 RetailWorldPlayerHost::clearDoorVehicle -> RetailPlayerVehiclePart (OG-204); replaces the `alignRotationToSceneUp` row: RetailPlayerObject::CarHost answers that itself (retail_player_object.cpp:89) and it never reaches a host (world_host_player_context.cpp:372) | CityPlayerCarHost:- | unlisted 1 |
| `RetailPlayerHost::rotateSceneToVehicle` (retail_player.h:111) | frame | `LevelObject::GetRotation` 0x316899; `ISceneNode::setRotation` 0x272a05 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::copyVehiclePhysicInfo` (retail_player.h:112) | frame | `PhysicAttributes::SetPhysicInfo` 0x31eb15 | PhysicAttributes | cited: retail_camera.h:141 RetailFollowCameraPhysics::ownerHeight; retail_height.h:134 RetailHeightController::setPhysicInfo | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::metatype` (retail_player.h:124) | frame | `LevelObject::GetMetatype` 0x316a51 | LevelObject | cited: retail_level_object.h:142 RetailLevelObject::metatype | CityPlayerCarHost:throw | notReached 2; real 1 |
| `RetailPlayerHost::immobilize` (retail_player.h:126) | frame | `Vehicle::immobilize` 0x30a231 | Vehicle | cited: retail_vehicle.h:561 Tuning::immobilize; vulkan.cpp:3866 insert | CityPlayerCarHost:real | notReached 2; real 1 |
| `RetailPlayerHost::mobilize` (retail_player.h:127) | frame | `Vehicle::mobilize` 0x30a3e5 | Vehicle | cited: vulkan.cpp:3872 erase | CityPlayerCarHost:real | notReached 1; real 1; recorded 1 |
| `RetailPlayerHost::openDoor` (retail_player.h:128) | frame | `Vehicle::openDoor` 0x313a7d | Vehicle | callee not cited natively (class port: retail_vehicle.h RetailVehicle) | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::openDoorFromInside` (retail_player.h:129) | frame | `Vehicle::openDoorFromInside` 0x3139f9 | Vehicle | callee not cited natively (class port: retail_vehicle.h RetailVehicle) | CityPlayerCarHost:real | notReached 2; real 1 |
| `RetailPlayerHost::closeDoor` (retail_player.h:130) | frame | `Vehicle::closeDoor` 0x30a58d | Vehicle | callee not cited natively (class port: retail_vehicle.h RetailVehicle) | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::nearestDoor` (retail_player.h:132) | frame | `Vehicle::getNearestDoorDummy` 0x30b22d; `LevelObject::GetPosition` 0x31684d | Vehicle | cited: retail_actor_floor.h:11 RetailActorFloorState::retailActorCachedPosition; retail_level_object.cpp:136 std::runtime_error | CityPlayerCarHost:mixed | notReached 2; real 1 |
| `RetailPlayerHost::setDriverToPlayer` (retail_player.h:133) | frame | `Vehicle::setDriver` 0x308e49 | Vehicle | cited: retail_player.h:42 ? | CityPlayerCarHost:empty | notReached 1; real 1; recorded 1 |
| `RetailPlayerHost::vehicleStartDriving` (retail_player.h:134) | frame | `Vehicle::startDriving` 0x311149 | Vehicle | cited: retail_vehicle.h:437 RetailVehicle::startDriving | CityPlayerCarHost:empty | notReached 1; real 1; recorded 1 |
| `RetailPlayerHost::vehicleStopDriving` (retail_player.h:135) | frame | `Vehicle::stopDriving` 0x309189 | Vehicle | cited: retail_vehicle.cpp:191 RetailVehicle::freeTireTrails; retail_vehicle.h:438 RetailVehicle::stopDriving | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::vehicleSpeed` (retail_player.h:136) | frame | `Vehicle::GetSpeed` 0x307ba5 | Vehicle | cited: city_view.cpp:3621 speed; retail_mission.h:469 RetailDriveWellVehicleOf | CityPlayerCarHost:mixed | notReached 2; real 1 |

### K07 Player host: script / camera / animation / collision side (RetailPlayerHost rest) (30 methods; load 0, teardown 0)

Files: `port/world_host_player_script.cpp`. Depends on: K04.
OG-205 status: `RetailWorldPlayerScript` (`port/world_host_player_script.h`) is the K04 facade's 18-method
`RetailPlayerScriptPart`, composed by RetailWorldSession (the borrowed `RetailWorldSessionOwners::playerScript`
is gone). 14 answer on native owners (ScriptManager words, CControlManager, CameraManager, EventManager,
Character::setAnimation, lrand48, PhysicAttributes::Init); vehicleFields, playerDrives, positionInVehicle and
justStoleCar(vehicle) are strict stops (port/build/reviews/OG-205/notes.md). The rows isCurrentAnimation,
specificAnimation, setAnim, removeCollisions, resetCollisions, setTarget, ambientSound, showWeapon,
weaponUsableFromVehicle, hideMesh, showMesh and setVehicle are answered by RetailPlayerObject::CarHost itself
(never reach a host); switchCombatAnimation is the K05 part's; initPhysicAttributes is a K07 part method this
table does not list.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailPlayerHost::vehicleFields` (retail_player.h:72) | frame | field reads, no call | ? | no callee named | CityPlayerCarHost:real | notReached 1; real 2 |
| `RetailPlayerHost::isInCinematic` (retail_player.h:74) | frame | `ScriptManager::isInCinematic` 0x33d04d | ScriptManager | cited: retail_mission.cpp:1246 cinematicState; retail_script_vm.h:354 RetailScriptVm::isInCinematic | CityPlayerCarHost:real | notReached 1; real 1; recorded 1 |
| `RetailPlayerHost::areBlockingCommandsSkipped` (retail_player.h:75) | frame | `ScriptManager::areBlockingCommandsSkipped` 0x33d03d | ScriptManager | cited: retail_script_vm.h:353 RetailScriptVm::areBlockingCommandsSkipped; vulkan.cpp:3142 blockingCommandsSkipped | CityPlayerCarHost:real | notReached 1; real 1; recorded 1 |
| `RetailPlayerHost::playerDrives` (retail_player.h:76) | frame | `ScriptManager::playerDrives` 0x33d141 | ScriptManager | cited: retail_mission.h:377 RetailScriptManagerHost::update | CityPlayerCarHost:empty | notReached 1; real 1; recorded 1 |
| `RetailPlayerHost::lockControls` (retail_player.h:77) | frame | `CControlManager::lock` 0x32d1bd | CControlManager | cited: retail_controls.h:372 RetailControlManager::lock | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::unlockControls` (retail_player.h:78) | frame | `CControlManager::unlock` 0x32d445 | CControlManager | cited: retail_controls.h:373 RetailControlManager::unlock; retail_session.h:233 RetailSessionHost::unlockControls | CityPlayerCarHost:empty | notReached 1; real 1; recorded 1 |
| `RetailPlayerHost::enterCar` (retail_player.h:79) | frame | `CControlManager::enterCar` 0x32d38d | CControlManager | cited: retail_controls.h:379 RetailControlManager::enterCar | CityPlayerCarHost:real | notReached 1; real 1; recorded(out-of-class) 1 |
| `RetailPlayerHost::exitCar` (retail_player.h:80) | frame | `CControlManager::exitCar` 0x32d501 | CControlManager | cited: retail_controls.h:380 RetailControlManager::exitCar | CityPlayerCarHost:real | notReached 1; real 1; recorded 1 |
| `RetailPlayerHost::cameraFollowPlayer` (retail_player.h:82) | frame | `CameraManager::enterMode` 0x3322bd | CameraManager | cited: retail_camera.cpp:706 require; retail_camera.h:299 RetailCameraManager::update | CityPlayerCarHost:real | notReached 2; real 1 |
| `RetailPlayerHost::cameraGoBehind` (retail_player.h:83) | frame | `CameraManager::goBehind` 0x332201 | CameraManager | cited: city_view.h:686 CityCameraScene::cityCameraGoBehind; retail_camera.h:303 RetailCameraManager::goBehind | CityPlayerCarHost:mixed | notReached 2; real 1 |
| `RetailPlayerHost::cameraGoToSide` (retail_player.h:84) | frame | `CameraManager::goToSide` 0x332145 | CameraManager | cited: retail_camera.h:302 RetailCameraManager::goToSide | CityPlayerCarHost:real | notReached 2; real 1 |
| `RetailPlayerHost::setTouchScreenInputs` (retail_player.h:85) | frame | `CameraManager::setTouchScreenInputs` 0x331de5 | CameraManager | callee not cited natively (class port: retail_camera.h RetailCameraManager) | CityPlayerCarHost:real | notReached 1; real 1; recorded 1 |
| `RetailPlayerHost::raisePlayerEvent` (retail_player.h:86) | frame | `EventManager::raise` 0x35494d; `EventManager::raise` | EventManager | cited: retail_events.h:66 RetailEventManager::raise; vulkan.cpp:2996 raise | CityPlayerCarHost:real | notReached 1; real 1; recorded 1 |
| `RetailPlayerHost::switchCombatAnimation` (retail_player.h:91) | frame | `Character::switchCombatAnimation` 0x2f517d | Character | cited: retail_character.h:281 RetailCharacter::?; retail_character.h:510 RetailCharacterCombatContext::retailCharacterSwitchCombatAnimation | CityPlayerCarHost:real | notReached 1; real 1; recorded 1 |
| `RetailPlayerHost::isCurrentAnimation` (retail_player.h:92) | frame | `Character::isCurrentAnimation` 0x2f156d | Character | cited: retail_character.cpp:688 isCurrent | CityPlayerCarHost:real | notReached 2; real 1 |
| `RetailPlayerHost::specificAnimation` (retail_player.h:93) | frame | `Character::getSpecificAnimation` 0x2f1a31 | Character | cited: retail_actor_controller.h:23 RetailDirectPlayerState::~RetailSpecificAnimationHost; retail_character.h:176 RetailCharacter::getSpecificAnimation | CityPlayerCarHost:real | notReached 2; real 1 |
| `RetailPlayerHost::setAnimation` (retail_player.h:95) | frame | `Character::setAnimation` | Character | cited: retail_actor_animation_host.h:32 RetailActorAnimationGlobals::?; retail_animation.cpp:295 retailAnimationCanBeInterrupted | CityPlayerCarHost:real | notReached 2; real 1 |
| `RetailPlayerHost::setAnim` (retail_player.h:97) | frame | `PlayerTest::setAnim` 0x3018d1 | PlayerTest | cited: retail_player_object.h:179 RetailPlayerObject::setAnim | CityPlayerCarHost:real | notReached 2; real 1 |
| `RetailPlayerHost::removeCollisions` (retail_player.h:98) | frame | `Character::removeCollisions` 0x2f2b69 | Character | cited: retail_character.h:181 RetailCharacter::removeCollisions | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::resetCollisions` (retail_player.h:99) | frame | `Character::resetCollisions` 0x2f3091 | Character | cited: retail_character.h:182 RetailCharacter::resetCollisions | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::positionInVehicle` (retail_player.h:100) | frame | `Character::positionInVehicle` 0x2f4a79 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::setTarget` (retail_player.h:113) | frame | `PlayerTest::_SetTarget` 0x301261 | PlayerTest | cited: retail_player_object.cpp:600 RetailPlayerObject::setPlayerTarget; retail_player_object.h:189 RetailPlayerObject::setPlayerTarget | CityPlayerCarHost:real | notReached 2; real 1 |
| `RetailPlayerHost::ambientSound` (retail_player.h:114) | frame | `PlayerTest::getAmbientSound` 0x300e0d | PlayerTest | cited: retail_player_object.h:187 RetailPlayerObject::getAmbientSound; vulkan.cpp:3177 ambientSound | CityPlayerCarHost:real | notReached 2; real 1 |
| `RetailPlayerHost::showWeapon` (retail_player.h:115) | frame | `PlayerTest::getWeapon` 0x301745; `Weapon::show` 0x3303d1 | PlayerTest | cited: retail_player_object.h:207 RetailPlayerObject::getWeapon; retail_weapon_manager.h:7 ? | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::weaponUsableFromVehicle` (retail_player.h:117) | frame | `PlayerTest::getWeapon` 0x301745; `Weapon::getWeaponType` 0x330355; `WeaponManager::isWeaponUsableFromVehicle` 0x331145 | PlayerTest | cited: retail_player_object.h:207 RetailPlayerObject::getWeapon; retail_weapon_manager.h:7 ? | CityPlayerCarHost:real | notReached 2; real 1 |
| `RetailPlayerHost::hideMesh` (retail_player.h:118) | frame | `PlayerTest::hideMesh` 0x300d85 | PlayerTest | cited: retail_player_object.h:183 RetailPlayerObject::hideMesh | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::showMesh` (retail_player.h:119) | frame | `PlayerTest::showMesh` 0x301595 | PlayerTest | cited: retail_player_object.h:184 RetailPlayerObject::showMesh | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::justStoleCar` (retail_player.h:120) | frame | `PlayerTest::justStoleCar` 0x301759 | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::setVehicle` (retail_player.h:122) | frame | `PlayerTest::setVehicle` 0x301f01; `Character::setVehicle` 0x2f14ad | PlayerTest | cited: retail_player_object.h:201 RetailPlayerObject::setVehicle; retail_player_object.h:214 RetailPlayerObject::setVehicleName | CityPlayerCarHost:empty | notReached 2; real 1 |
| `RetailPlayerHost::lrand48` (retail_player.h:123) | frame | (no comment) | ? | no callee named | CityPlayerCarHost:throw | mixed 1; notReached 1; recorded 1 |

### K08 Vehicle scene, material and timeline operations (load + teardown) (29 methods; load 7, teardown 10)

Files: `port/world_host_vehicle_scene.h`, `port/world_host_vehicle_scene.cpp` (the facade has no production file yet). Depends on: K01.
VehicleHost scene callees: texture/rootRecord/sceneOperations/gameFactory are the load-reached ones.
OG-193 status: `RetailWorldVehicleScene` (`port/world_host_vehicle_scene.h`, VEHICLE.md "OG-193") answers 24 of
the 29 methods on native owners (RetailWorldSession composes it as `vehicleScene()`; the K08 facade
forwards them) and closes the K09 `startExplosionAnimation` /
`removeExplosionAnimation` rows. Its K12 (`RetailVehicleSceneSound`, the session's RetailWorldSound since OG-199) and texture-filter
(`RetailVehicleSceneTextureFiltering`) callees are constructor dependencies. The open rows name their
blocker: none (`addPooledChild`: real since OG-248; `jumpTimeline` / `setTimelineScale` / `setTimelineLoop` / `timeline`: real since OG-246; `setMaterialType`: real since OG-234).
Oracle `port/build/og193/og193_oracle.py` -> `tests/world_host_vehicle_scene_original.inc`.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailVehicleHost::player` (retail_vehicle.h:168) | teardown | `PlayerTest::GetPlayer` 0x300dc9; `PlayerTest::GetPlayer0x300dc9` | PlayerTest | cited: retail_weapon_manager.h:290 RetailWeaponShopEntry::~RetailWeaponManagerHost | RetailWorldVehicleScene:real (`PlayerTest::GetPlayer` 0x300dc9 as the Character; NULL before step 9) | real 1; teardown 1 |
| `RetailVehicleHost::constructAnimator` (retail_vehicle.h:196) | load | `Vehicle::loadExplosion` 0x309045; `Vehicle::setupSceneNode` 0x309a4d; `CColladaDatabase::constructAnimator` 0x298069 | Vehicle | cited: retail_collada_animator.h:18 ?; retail_vehicle.cpp:345 RetailVehicle::loadExplosion | RetailWorldVehicleScene:real (`RetailVehicleSceneBindings::constructAnimator`, OG-169) | real 1; recorded 2 |
| `RetailVehicleHost::animatorTimeline` (retail_vehicle.h:199) | load | ISceneNodeAnimator vt+0x44 getTimelineCtrl of an animator fr | (virtual vt+0x44) | no callee named | RetailWorldVehicleScene:real (`RetailVehicleSceneBindings::animatorTimeline`) | real 1; recorded 1 |
| `RetailVehicleHost::texture` (retail_vehicle.h:201) | load | Application device IVideoDriver vt+0x54 getTexture(name) (te | Application | no callee named (class port: none (application statics)) | RetailWorldVehicleScene:real (`RetailVideoDriverTextures::getTexture`: the driver's Texture record, NULL for no file) | real 1; recorded 1; throw 1 |
| `RetailVehicleHost::rootRecord` (retail_vehicle.h:208) | load | CRootSceneNode(node)+0x28 record +8 of a CarFactory scene: i | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehicleScene:real (`RetailVehicleSceneBindings::rootRecord` of the CCarFactory composition) | real 2; throw 1 |
| `RetailVehicleHost::sceneOperations` (retail_vehicle.h:215) | load | `GS3DStuff::SetColor` 0x2ded05; `irr::scene::ISceneNode::getSceneNodeFromUID` 0x273021; `GS3DStuff::SetMaterialFlag` 0x2dc0ed | GS3DStuff | cited: retail_player_object.cpp:620 setRetailActorColor; retail_npc.cpp:124 std::runtime_error | RetailWorldVehicleScene:real (`RetailActorAnimationHost` over the CCarFactory construction owner, graph, anim_ingame) | real 1; recorded 1; throw 1 |
| `RetailVehicleHost::gameFactory` (retail_vehicle.h:217) | load | `CGameFactory::getInstance` 0x2db9a9 | ISceneNode | cited: retail_level_object_kinds.cpp:21 RetailLevelObject::load; retail_level_object_kinds.h:113 RetailLevelObjectKindsWorld::? | RetailWorldVehicleScene:real (the session's CGameFactory `RetailColladaSceneFactory`) | real 2; throw 1 |
| `RetailVehicleHost::carSoundCallbacks` (retail_vehicle.h:220) | load | `Vehicle::RegisterCarSoundsCallbacks` 0x3083a5; `CarSounds::s_SoundCallbacks`; `Vehicle::RegisterCarSoundsCallbacks0x3083a5` | Vehicle | cited: retail_audio.h:408 RetailAudio::carSoundCallbacks | RetailWorldVehicleScene:real (K12 `RetailWorldSound::carSoundCallbacks`, RetailAudio's, OG-199) | real 2 |
| `RetailVehicleHost::hasNode` (retail_vehicle.h:225) | teardown | ---- OG-109: Update / collision / explode / repair / ~Vehicl | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehicleScene:real (the original pointer test of the named node) | real 1; teardown 1 |
| `RetailVehicleHost::setVisible` (retail_vehicle.h:226) | frame | `ISceneNode::setVisible` 0x27305d | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldVehicleScene:real (vt+0x50 `setVisible`; NULL throws) | notReached 1; real 1 |
| `RetailVehicleHost::setMaterialType` (retail_vehicle.h:227) | frame | `GS3DStuff::SetMaterialType` 0x2dc0a5; `GS3DStuff::SetMaterialType0x2dc0a5` | GS3DStuff | ported: retail_actor_material.cpp `setRetailActorMaterialType` (0x2dc0a5 -> 0x2729b9 + notifyMaterialChanged 0x2a26c1; the +0x155 / +0x174 pass cache, OG-234) | RetailWorldVehicleScene:real (OG-234) | notReached 1; real 1 |
| `RetailVehicleHost::setMaterialFlag` (retail_vehicle.h:228) | frame | `GS3DStuff::SetMaterialFlag` 0x2dc0ed | GS3DStuff | cited: retail_player_object.cpp:616 setRetailActorMaterialFlag | RetailWorldVehicleScene:real (`setRetailActorMaterialFlag` = GS3DStuff::SetMaterialFlag 0x2dc0ed) | notReached 1; real 1 |
| `RetailVehicleHost::setAlpha` (retail_vehicle.h:229) | frame | `GS3DStuff::SetAlpha` 0x2df34d | GS3DStuff | callee not cited natively (class port: retail_world_load.h / retail_actor_scene.h (partial: no texture-layer filtering, culling)) | RetailWorldVehicleScene:real (`setRetailActorAlpha` = GS3DStuff::SetAlpha 0x2df34d, re-derived) | notReached 1; real 1 |
| `RetailVehicleHost::setColor` (retail_vehicle.h:230) | frame | `GS3DStuff::SetColor` 0x2ded05 | GS3DStuff | cited: retail_player_object.cpp:620 setRetailActorColor | RetailWorldVehicleScene:real (`setRetailActorColor` = GS3DStuff::SetColor 0x2ded05) | notReached 1; real 1 |
| `RetailVehicleHost::setMaterialFiltering` (retail_vehicle.h:231) | frame | `GS3DStuff::SetMaterialFiltering` 0x2dc4a9 | GS3DStuff | cited: retail_player_object.cpp:619 setContextMaterialFiltering | RetailWorldVehicleScene:real (texture-filter owner dependency `RetailVehicleSceneTextureFiltering`, node level) | notReached 1; real 1 |
| `RetailVehicleHost::resetTransform` (retail_vehicle.h:234) | frame | `ISceneNode::resetTransform` 0x272ae1 | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldVehicleScene:real (`retailVehicleSceneResetTransform`: CSceneNode::resetTransform 0x2aed95 / ISceneNode 0x272ae1; oracle) | notReached 1; real 1 |
| `RetailVehicleHost::jumpTimeline` (retail_vehicle.h:237) | frame | `ITimelineController::jumpTo` 0x2b2975 | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldVehicleScene:real (OG-246: the first animator's RetailTimeline, retailFirstAnimatorTimeline; the pooled CGameFactory roots carry constructScene(true)'s animator) | notReached 1; real 1 |
| `RetailVehicleHost::setTimelineScale` (retail_vehicle.h:238) | frame | `ITimelineController::setScale` 0x2b282d | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldVehicleScene:real (OG-246: the first animator's RetailTimeline, retailFirstAnimatorTimeline; the pooled CGameFactory roots carry constructScene(true)'s animator) | notReached 1; real 1 |
| `RetailVehicleHost::stopSound` (retail_vehicle.h:258) | teardown | (no comment) | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehicleScene:real (K12 `stop(id, -1, 0)`; oracle `_cleanupSounds`) | real 1; teardown 1 |
| `RetailVehicleHost::saveAndStopRadio` (retail_vehicle.h:260) | teardown | savedRadioStation = radioStation; stopRadio() | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehicleScene:real (the vehicle's OG-165 `RetailVehicleRadio::saveAndStopRadio`: +196 = K12 +0x34, `stopRadio`; oracle) | recorded 1; teardown 1 |
| `RetailVehicleHost::stopCarSounds` (retail_vehicle.h:262) | teardown | carSoundMode = 2 (RetailVehicleSoundFeed::stopDriving) | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehicleScene:real (`RetailVehicleSoundFeed::stopDriving`: +448 = 2; oracle) | real 1; teardown 1 |
| `RetailVehicleHost::updateCarSounds` (retail_vehicle.h:265) | teardown | `Vehicle::UpdateCarSounds` 0x30822d; `Vehicle::UpdateCarSounds0x30822d` | Vehicle | cited: retail_audio.cpp:721 ?; retail_audio.h:282 Bank::? | RetailWorldVehicleScene:real (`RetailVehicleSoundFeed::update` over the vehicle's CarSounds; NULL throws) | real 1; teardown 1 |
| `RetailVehicleHost::vehicleDestroyed` (retail_vehicle.h:269) | teardown | `EventManager::raise` | EventManager | cited: retail_events.cpp:192 RetailEventManager::raise; vulkan.cpp:2996 raise | RetailWorldVehicleScene:real (EvVehicleDestroyed 20 on the session's `RetailEventManager`) | recorded 1; teardown 1 |
| `RetailVehicleHost::displayOnMinimap` (retail_vehicle.h:273) | teardown | `ScriptManager::displayOnMinimap` 0x33e975; `ScriptManager::displayOnMinimap0x33e975` | ScriptManager | cited: retail_level_object_kinds.cpp:249 flags; retail_level_object_kinds.cpp:266 flags | RetailWorldVehicleScene:real (`retailScriptManagerDisplayOnMinimap` over the application MiniMap) | real 1; teardown 1 |
| `RetailVehicleHost::destroyCarSounds` (retail_vehicle.h:290) | teardown | delete carSounds / carSoundParameters | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehicleScene:real (CarSounds D2 0x3502a8: `stopAllSounds`, then the owner; `RetailVehicle::takeCarSounds`) | recorded 1; teardown 1 |
| `RetailVehicleHost::dropExplosionAnimator` (retail_vehicle.h:291) | teardown | explosionAnimator->drop() | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehicleScene:real (the +952 construction reference drop; `RetailVehicle::takeExplosionAnimator`; NULL throws) | recorded 1; teardown 1 |
| `RetailVehicleHost::setNodePosition` (retail_vehicle.h:302) | frame | `ISceneNode::setPosition` | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldVehicleScene:real (vt+0xb4 `setPosition` 0x2736b9; NULL throws) | notReached 1; real 1 |
| `RetailVehicleHost::setTimelineLoop` (retail_vehicle.h:321) | frame | `ITimelineController::setLoop` | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldVehicleScene:real (OG-246: the first animator's RetailTimeline, retailFirstAnimatorTimeline; the pooled CGameFactory roots carry constructScene(true)'s animator) | notReached 1; real 1 |
| `RetailVehicleHost::addPooledChild` (retail_vehicle.h:328) | frame | mount->addChild(child) (ISceneNode vt+0x6c) of a grabbed poo | ISceneNode | no callee named (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldVehicleScene:real (OG-248: grabSceneNode 0x3107b4..0x310828 addChild 0x273479 = RetailActorGraph's OG-244 nested edge, `addChild(mount, retain(child root))`; an edgeless scene root throws) | mixed 1; real 1 |

### K09 Vehicle physics, lights, damage, doors (Vehicle-owned callees + PhysicAttributes) (37 methods; load 0, teardown 0)

Files: `port/world_host_vehicle_physics.h`, `port/world_host_vehicle_physics.cpp`, `port/world_host_world_vehicles.cpp (RetailWorldVehicles over the GOM list)`. Depends on: K08 (facade); K20, K21, K45 (constructor dependencies).
OG-239 status: `RetailWorldSession` owns the `RetailWorldVehiclePhysics` (`vehiclePhysics()`, built before
the K22 host) over `RetailWorldSessionOwners::spawnAi` (K21), `spawnSeats` (K20) and `vehicleAttributes`
(K45; OG-196: the session's own `vehicleAttributes()`); `spawnDependencies` is gone. The K08 facade forwards the 13 answered rows to `vehiclePhysics()`.
OG-197 status: `RetailWorldVehiclePhysics` (VEHICLE.md "OG-197") answers 13 of the 37 methods on native owners
(the K08 facade forwards them) and is the production K22 `RetailSpawnVehicleCallees` /
`RetailSpawnPhysicCallees`: `Vehicle::clean` 0x310dcd (removeAI over K21, then the ported
`RetailVehicle::clean`), `Vehicle::setSpeed` 0x30bccd (the ported `RetailVehicle::setSpeed` and
`RetailHeightController::setLaneOrdinalFromPosition`), `PhysicAttributes::Init` 0x3200f9 (the ported
`RetailHeightController::init`) and `GetHeight(p, 0, false)` 0x31ff49 on a Vehicle (K45 controller) or a
Character. Oracle `port/build/og197/og197_oracle.py` -> `tests/world_host_vehicle_physics_original.inc`.
The 24 open rows name their blocker. World load: step 5 now stops in `Vehicle::clean`'s first statement,
the K21 `AIManager::getInstance` 0x2dbae9.
OG-197 continuation status (VEHICLE.md "OG-197 continuation"): 23 of the 37 rows are `RetailWorldVehiclePhysics`
real, 4 are answered by other parts (K08 `RetailWorldVehicleScene`: `timeline`, `startExplosionAnimation`,
`removeExplosionAnimation`; K12 `RetailWorldSound`: `playSound`) and 10 stay explicit throws naming the
original address (`std::logic_error` "K09 (OG-197 open): ..."). New real: `Vehicle::_resetLights` 0x30805d,
the UpdatePhysic light / siren tail (`rearDamage` 0x30e948, `setLightMounts` 0x30e9b6..0x30ea04,
`selectLights` 0x30f904 / 0x30f99c, `lightsOff` 0x30ea3a, `siren` 0x30f1ee / 0x30f266) over the OG-234
material setters and the OG-246 animator timeline, `Vehicle::enableSkinning` 0x309171 (the skin's
`RetailActorDeformationPipeline` process, `CColladaSkinnedMesh::setIsSkinningEnabled` 0x2b1111) and the
three ~Vehicle 0x311499 Player rows over `RetailPlayerObject` (K04 / K17) and the K21 `RetailAiWorld`
(`playerUnknown368`, the one PlayerTest +368 record). Oracle `port/build/reviews/OG-197/cont/og197_cont_oracle.py`
-> `tests/world_host_vehicle_lights_original.inc` (19 light / siren cases, 3 skinning, 7 rear damage,
4 light mounts); the retail light pools replay it word for word (tests/world_session.cpp). With OG-248's
K08 `addPooledChild` edges the retail Vehicle enable now completes: `_resetLights`, the mount edges,
CreateBody 0x30fac9 (the K45 PhysicAttributes), `enableSkinning(false)` over the retail skin,
`enableBackfaceCulling` and `toggleInterior`. `RetailHeightController::
initializeSelected` is `init`'s one triangle selection (`selectTriangle`) on any slot plus changed (+0x3c).

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailVehicleHost::playerVehicle` (retail_vehicle.h:169) | frame | (no comment) | ? | native: world_host_vehicle_physics.h (OG-197) | RetailWorldVehiclePhysics:real (`RetailPlayerObject::getVehicle` 0x301231 vt+0x1c, the seat's Vehicle through K20 `RetailSpawnSeatVehicles`; no Player throws) | notReached 1; real 1 |
| `RetailVehicleHost::hasLightMounts` (retail_vehicle.h:178) | frame | UpdatePhysic's light/trail/siren tail. Calls carry the exact | ? | native: RetailVehiclePooledScene (OG-161) | RetailWorldVehiclePhysics:real (+848 && +852 `lightMountRear` / `lightMountFront`; Load 0x30ff41 never writes them) | notReached 1; real 1 |
| `RetailVehicleHost::rearDamage` (retail_vehicle.h:179) | frame | repairVisualState->block->value20 | ? | native: RetailVehicle::damageWeight(1) (+908 +0x3c +0x14; OG-197 cont) | RetailWorldVehiclePhysics:real (UpdatePhysic 0x30e948: the damage morph's rear weight, compared as a double < 0.35 by the caller; NULL +908 throws; oracle 7 cases) | notReached 1; real 1 |
| `RetailVehicleHost::lightMountOffsets` (retail_vehicle.h:180) | frame | sceneOffset856 / 868 | ? | native: RetailVehiclePooledScene (OG-161) | RetailWorldVehiclePhysics:real (+856 / +868 `lightOffsetRear` / `lightOffsetFront`) | notReached 1; throw 1 |
| `RetailVehicleHost::setLightMounts` (retail_vehicle.h:181) | frame | (no comment) | ? | ported: UpdatePhysic 0x30e9b6..0x30ea04 (OG-197 cont) | RetailWorldVehiclePhysics:real (+848 then +852 vt+0xb4 `setPosition` of the rotated offsets; NULL throws; oracle 4 cases, retail dummy_light nodes) | notReached 1; real 1 |
| `RetailVehicleHost::selectLights` (retail_vehicle.h:182) | frame | unknown132 == 3 (reverse) / 1 (forward) | ? | ported: UpdatePhysic 0x30f904 (3) / 0x30f99c (1) (OG-197 cont) | RetailWorldVehiclePhysics:real (lights 0..3 vt+0x50 `setVisible`; the shown pair's timelines jumpTo(+0x10 start), setScale(1) when both exist; oracle 6 cases, retail pools) | notReached 1; real 1 |
| `RetailVehicleHost::lightsOff` (retail_vehicle.h:183) | frame | (no comment) | ? | ported: UpdatePhysic 0x30ea3a..0x30eb24 (OG-197 cont) | RetailWorldVehiclePhysics:real (all four hidden; with four timelines t0 / t1 jumpTo own start, setScale(0), t2 / t3 jumpTo t0 / t1's start, setScale(0); oracle 3 cases, retail pools) | notReached 1; real 1 |
| `RetailVehicleHost::siren` (retail_vehicle.h:184) | frame | pooledNode884 siren lights (unknown240 == 3) | ? | ported: UpdatePhysic 0x30f266 (on) / 0x30f1ee (off) (OG-197 cont) | RetailWorldVehiclePhysics:real (on: vt+0x4c getVisibility, when hidden SetMaterialFlag(512 / 2, 0), SetMaterialType(13), setVisible(1), timeline setLoop(1) / jumpTo / setScale(1); off: setVisible(0), setLoop(0) / jumpTo / setScale(0); oracle 5 cases, retail pool) | notReached 1; real 1 |
| `RetailVehicleHost::loadScene` (retail_vehicle.h:189) | frame | `Vehicle::Load` 0x30ff41 | Vehicle | cited: retail_vehicle.h:372 RetailVehicle::load; retail_world_load.h:122 RetailCanonicalGameObjectFactory::createVehicle | RetailWorldVehiclePhysics:throw (OG-197 open: Load 0x30ff41 non-pooled scene block (unported; only a metatype without a scene pool reaches it)) | notReached 1; recorded 1 |
| `RetailVehicleHost::finishLoadScene` (retail_vehicle.h:190) | frame | (no comment) | ? | no callee named | RetailWorldVehiclePhysics:throw (OG-197 open: Load 0x30ff41 non-pooled tail (unported)) | notReached 1; recorded 1 |
| `RetailVehicleHost::setBodyTexture` (retail_vehicle.h:233) | frame | repairMaterialNode->getMaterial(0).setTexture(0, damaged ? d | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehiclePhysics:throw (OG-197 open: repair 0x30b9a5 +416 getMaterial(0).setTexture(0, +408 / +412): no native RetailActorMaterial texture setter) | notReached 1; real 1 |
| `RetailVehicleHost::timeline` (retail_vehicle.h:236) | frame | (*node->getAnimators().begin())->getTimelineCtrl(); empty wh | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehicleScene:real (OG-246: retailFirstAnimatorTimeline, +0x10 / +0x14 = RetailTimeline::startTime / endTime) | notReached 1; real 1 |
| `RetailVehicleHost::enableSkinning` (retail_vehicle.h:240) | frame | `Vehicle::enableSkinning` 0x309171; `Vehicle::enableSkinning0x309171` | Vehicle | ported: `Vehicle::enableSkinning` 0x309171 -> 0x2b2575 -> `CColladaSkinnedMesh::setIsSkinningEnabled` 0x2b1111 (OG-197 cont) | RetailWorldVehiclePhysics:real (NULL +324 returns; else the vehicle scene's `RetailActorDeformationPipeline::process(mesh).setSkinningEnabled`; oracle 3 cases, retail skin) | notReached 1; real 1 |
| `RetailVehicleHost::toggleInterior` (retail_vehicle.h:241) | frame | `Vehicle::toggleInterior` 0x307e2d; `Vehicle::toggleInterior0x307e2d` | Vehicle | ported: `Vehicle::toggleInterior` 0x307e2d | RetailWorldVehiclePhysics:real (+328 vt+0x50 `setVisible`; NULL throws) | notReached 1; real 1 |
| `RetailVehicleHost::enableBackfaceCulling` (retail_vehicle.h:242) | frame | `Vehicle::enableBackfaceCulling` 0x308045; `Vehicle::enableBackfaceCulling0x308045` | Vehicle | ported: `Vehicle::enableBackfaceCulling` 0x308045 | RetailWorldVehiclePhysics:real (`setRetailActorMaterialFlag`(+692, 512, b) = GS3DStuff::SetMaterialFlag 0x2dc0ed; NULL throws) | notReached 1; real 1 |
| `RetailVehicleHost::startExplosionAnimation` (retail_vehicle.h:246) | frame | explode: sceneNode->addAnimator(explosionAnimator), setClip( | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehicleScene:real (OG-193: addAnimator, setClip(0), setLoop(false), jumpTo(startTime), VehicleExplosionAnimCallback) | notReached 1; recorded 1 |
| `RetailVehicleHost::removeExplosionAnimation` (retail_vehicle.h:247) | frame | repair: sceneNode->removeAnimator(explosionAnimator) | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehicleScene:real (OG-193: vt+0x80 removeAnimator(+952)) | notReached 1; recorded 1 |
| `RetailVehicleHost::resetLights` (retail_vehicle.h:248) | frame | `Vehicle::_resetLights` 0x30805d; `Vehicle::_resetLights0x30805d` | Vehicle | ported: `Vehicle::_resetLights` 0x30805d (OG-197 cont) | RetailWorldVehiclePhysics:real (pairs +832/+836, +840/+844 when both non-NULL: SetMaterialFlag(512, 0) x2, (2, 0) x2, SetMaterialType(13) x2, setVisible(0) x2; oracle 5 cases, retail pools) | notReached 1; recorded 1; real 1 |
| `RetailVehicleHost::setWheelsVisible` (retail_vehicle.h:249) | frame | `Vehicle::showWheels` 0x309079; `Vehicle::hideWheels` 0x3090b1 | Vehicle | ported: `showWheels` 0x309079 / `hideWheels` 0x3090b1 and `GS3DStuff::SetVisibility` 0x2dc039 (`retailGs3dSetVisibility`) | RetailWorldVehiclePhysics:real (SetVisibility over +676..+688; NULL throws) | notReached 1; real 1 |
| `RetailVehicleHost::setDoorSoundSuppression` (retail_vehicle.h:250) | frame | doorSoundSuppression (+904) | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehiclePhysics:throw (OG-197 open: +904, written by Vehicle(int) 0x30a955, repair 0x30b9a5, onDoorClosed 0x3138d5; the door state is not in RetailVehicle) | empty 1; notReached 1 |
| `RetailVehicleHost::isDoorOpened` (retail_vehicle.h:251) | frame | `Vehicle::isDoorOpened` 0x307e59; `Vehicle::isDoorOpened0x307e59` | Vehicle | cited: retail_player.cpp:51 doorOpened | RetailWorldVehiclePhysics:throw (OG-197 open: `Vehicle::isDoorOpened` 0x307e59 = !byte(+1002 / +1003); writers openDoor 0x313a7d, openDoorFromInside 0x3139f9, doorTransitionCallback 0x313955 unported) | notReached 1; real 1 |
| `RetailVehicleHost::doorInTransition` (retail_vehicle.h:252) | frame | left/rightDoorTransition (+1004/+1005) | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehiclePhysics:throw (OG-197 open: +1004 / +1005 of closeDoor 0x30a58d / openDoor 0x313a7d unported) | notReached 1; real 1 |
| `RetailVehicleHost::closeDoor` (retail_vehicle.h:253) | frame | `Vehicle::closeDoor` 0x30a58d; `Vehicle::closeDoor0x30a58d` | Vehicle | callee not cited natively (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehiclePhysics:throw (OG-197 open: `Vehicle::closeDoor` 0x30a58d: +1004 / +1005 = 1, setDoorAnim 0x30a52d over the +760 / +764 door animators (vt+0x38 / vt+0x30 clip, +964, doorTransitionCallback 0x313955) unported) | notReached 1; real 1 |
| `RetailVehicleHost::playSound` (retail_vehicle.h:257) | frame | (no comment) | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldSound:real (`vehiclePlaySound`, OG-199; the K08 facade forwards it) | notReached 1; real 1 |
| `RetailVehicleHost::lrand48` (retail_vehicle.h:259) | frame | (no comment) | Vehicle | native: retail_random48.h RetailRandom48 | RetailWorldVehiclePhysics:real (the application's lrand48 stream) | notReached 1; real 1 |
| `RetailVehicleHost::carSoundMode` (retail_vehicle.h:261) | frame | +448 (RetailVehicleSoundFeed::mode) | Vehicle | native: RetailVehicleSoundFeed::mode (+448) | RetailWorldVehiclePhysics:real (`soundFeed().mode`) | notReached 1; real 1 |
| `RetailVehicleHost::realTime` (retail_vehicle.h:267) | frame | Unported game systems. device->getTimer()->getRealTime() | Vehicle | native: world_session.h RetailDeviceTimer | RetailWorldVehiclePhysics:real (the device timer's `getRealTime`) | notReached 1; real 1 |
| `RetailVehicleHost::characterLastHitVehicles` (retail_vehicle.h:283) | frame | `Vehicle::notifyHitNPCofDespawn` 0x30a311 | Vehicle | cited: retail_vehicle.h:436 RetailVehicle::notifyHitNPCofDespawn | RetailWorldVehiclePhysics:throw (OG-197 open: Character +196 lastHitVehicle is the K23 ContactListener record (OG-200 in flight)) | notReached 1; real 1 |
| `RetailVehicleHost::playerLastHitVehicle` (retail_vehicle.h:284) | frame | (no comment) | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehiclePhysics:throw (OG-197 open: the Player Character +196 (K23, OG-200 in flight)) | notReached 1; real 1 |
| `RetailVehicleHost::playerMoveTarget` (retail_vehicle.h:286) | frame | `Vehicle::~Vehicle` 0x311499 | Vehicle | native: K21 RetailAiWorld::playerUnknown368 (PlayerTest +368 = RetailPlayerScriptState::moveToTarget) | RetailWorldVehiclePhysics:real (~Vehicle 0x311674's +368 == this test; a non-Vehicle object throws) | notReached 1; real 1 |
| `RetailVehicleHost::playerLeaveDestroyedVehicle` (retail_vehicle.h:288) | frame | stopDriving(MovingOut, true), setVehicle(0), +312 = 0, setLa | Vehicle | native: RetailPlayerObject (K04 / K17; OG-197 cont) | RetailWorldVehiclePhysics:real (~Vehicle 0x311690: stopDriving(7, true) 0x304701, setVehicle(0), +312 = 0, setLastUsedVehicle(0) 0x301ebd; no Player throws) | notReached 1; recorded 1; real 1 |
| `RetailVehicleHost::playerStopMovingTo` (retail_vehicle.h:289) | frame | initMoveTo(0), stopMoving(false), flags240 &= ~0x1000 | Vehicle | native: RetailPlayerObject (K04 / K17; OG-197 cont) | RetailWorldVehiclePhysics:real (~Vehicle 0x311674: initMoveTo(0) 0x300dc1 (+368 = 0), stopMoving(false) 0x3019c9, flags240 &= ~0x1000; no Player throws) | notReached 1; recorded 1; real 1 |
| `RetailVehicleHost::removeShadow` (retail_vehicle.h:292) | frame | root->removeChild(enabledSceneNode) | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldVehiclePhysics:throw (OG-197 open: ~Vehicle root->removeChild(+672) of the non-pooled Load 0x30ff41 shadow (unported)) | notReached 1; recorded 1 |
| `RetailVehicleHost::vehicleDeactivated` (retail_vehicle.h:296) | frame | `Vehicle::startDriving` 0x311149; `TrailMgr::SetSegmentWidth` 0x349121 | Vehicle | native: retail_events.h RetailEventManager (RetailSessionHost::events) | RetailWorldVehiclePhysics:real (`raise(RetailAiEvent(21, 0, vehicle))`: EvVehicleDeactivated of startDriving 0x311180 / clean 0x310e50; oracle) | notReached 1; recorded 1 |
| `RetailVehicleHost::startCarSounds` (retail_vehicle.h:297) | frame | (no comment) | Vehicle | native: RetailVehicleSoundFeed::startDriving | RetailWorldVehiclePhysics:real (startDriving 0x3111c0: +448 = 1, +452 = 1) | notReached 1; real 1 |
| `RetailVehicleHost::setNodeRotation` (retail_vehicle.h:303) | frame | (no comment) | ? | native: RetailVehiclePooledScene / the LevelObject scene root | RetailWorldVehiclePhysics:real (vt+0xac `setRotation` 0x272a05 of the named node; NULL throws) | notReached 1; real 1 |
| `RetailVehicleHost::trailManager` (retail_vehicle.h:318) | frame | `Vehicle::grabSceneNode` 0x310499; `GS3DStuff::GetTrailMgr` 0x2daced; `Vehicle::grabSceneNode0x310499` | Vehicle | native: RetailSessionHost::trailManager (GS3DStuff::s_TrailMgr) | RetailWorldVehiclePhysics:real (NULL before step 12 throws) | notReached 1; real 1 |

### K10 Vehicle player / mission / event callees (PlayerTest stats, ScriptManager, EventManager, Explosion) (16 methods; load 0, teardown 0)

Files: `port/world_host_vehicle_world.h`, `port/world_host_vehicle_world.cpp`. Depends on: K08 (facade), K13; K15, K21 (constructor dependencies).
OG-198 status: `RetailWorldVehicleWorld` (`port/world_host_vehicle_world.h`, VEHICLE.md "OG-198") answers all 16
methods; `RetailWorldSession` owns it (`vehicleWorld()`) over the step-9 Player, its K13 `RetailAchievementState`,
the session host's EventManager and ScriptManager state (`RetailSessionHost::scripts()->vm()`), its
`RetailExplosionGlobals`, the application `RetailIrrlichtRandomizer` and the borrowed `explosionHost` (K15) and `ai`
(K21); `RetailWorldSessionOwners` is unchanged (no K10 rig existed). The K08 facade forwards the 16 rows (the rig
facades of tests/world_session.cpp and tests/world_host_npc.cpp do). Ported here: the five PlayerTest statistics
bodies over the new `RetailPlayerObject` words +472 / +476 / +480 (`statDistanceDriven` / `statDriftDistance` /
`statJumpDistance`; PlayerTest() zeroes them and no other original function touches them). Oracle
`port/build/reviews/OG-198/og198_oracle.py` -> `tests/world_host_vehicle_world_original.inc` (123 rows;
world_host_vehicle_world, world_host_vehicle_world_assets).

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailVehicleHost::driftFinished` (retail_vehicle.h:170) | frame | `PlayerTest::driftFinished` 0x301821; `PlayerTest::driftFinished0x301821` | PlayerTest | native: world_host_vehicle_world.h (OG-198) over RetailPlayerObject::statDriftDistance (+476) and RetailAchievementState::recordDrift 0x345a31 | RetailWorldVehicleWorld:real (+476 / 100 > 0 -> recordDrift; +476 = 0; oracle) | notReached 1; recorded 1 |
| `RetailVehicleHost::jumpFinished` (retail_vehicle.h:171) | frame | `PlayerTest::jumpFinished` 0x3017ed; `PlayerTest::jumpFinished0x3017ed` | PlayerTest | native: world_host_vehicle_world.h (OG-198) over RetailPlayerObject::statJumpDistance (+480) and RetailAchievementState::recordJump 0x345871 | RetailWorldVehicleWorld:real (+480 / 100 > 0 -> recordJump; +480 = 0; oracle) | notReached 1; recorded 1 |
| `RetailVehicleHost::addDistanceDriven` (retail_vehicle.h:172) | frame | `PlayerTest::addDistanceDriven` 0x301855 | PlayerTest | native: world_host_vehicle_world.h (OG-198) over RetailPlayerObject::statDistanceDriven (+472) and RetailAchievementState::recordKilometerDriven 0x345ab5 | RetailWorldVehicleWorld:real (f2iz(i2f(+472) + d); > 99999 -> 0 and recordKmDriven; oracle) | notReached 1; real 1 |
| `RetailVehicleHost::addCurrentDriftDistance` (retail_vehicle.h:173) | frame | `PlayerTest::addCurrentDriftDistance` 0x300e2d | PlayerTest | native: world_host_vehicle_world.h (OG-198) over RetailPlayerObject::statDriftDistance (+476) | RetailWorldVehicleWorld:real (f2iz(i2f(+476) + d); oracle) | notReached 1; real 1 |
| `RetailVehicleHost::addCurrentJumpDistance` (retail_vehicle.h:174) | frame | `PlayerTest::addCurrentJumpDistance` 0x300e4d | PlayerTest | native: world_host_vehicle_world.h (OG-198) over RetailPlayerObject::statJumpDistance (+480) | RetailWorldVehicleWorld:real (f2iz(i2f(+480) + d); oracle) | notReached 1; real 1 |
| `RetailVehicleHost::killPlayer` (retail_vehicle.h:268) | frame | `PlayerTest::GetPlayer` 0x300dc9 | PlayerTest | native: RetailCharacter::setHealth of GS3DStuff::playerTest (PlayerTest +0xe0) | RetailWorldVehicleWorld:real (explode 0x31333e / Update 0x314a88: +0xe0 = 0, nothing else; no Player throws; oracle) | notReached 1; recorded 1 |
| `RetailVehicleHost::raiseVehicleEvent` (retail_vehicle.h:272) | frame | `EventManager::raise` | EventManager | cited: retail_events.cpp:192 RetailEventManager::raise; vulkan.cpp:2996 raise | RetailWorldVehicleWorld:real (`raise(RetailAiEvent(19, type, vehicle))`: EvNPCVehicle of cleanupTargetDetection 0x310881; oracle) | notReached 1; real 1 |
| `RetailVehicleHost::taggedKilled` (retail_vehicle.h:274) | frame | `ScriptManager::taggedKilled` 0x33cfed; `ScriptManager::taggedKilled0x33cfed` | ScriptManager | cited: retail_mission.cpp:1172 unbound; retail_script_vm.h:380 ManagerState::taggedKilled | RetailWorldVehicleWorld:real (the session host's RetailScriptVm::taggedKilled; no ScriptManager state throws; oracle) | notReached 1; recorded 1 |
| `RetailVehicleHost::blockingCommandsSkipped` (retail_vehicle.h:278) | frame | `ScriptManager::areBlockingCommandsSkipped` 0x33d03d | ScriptManager | cited: retail_script_vm.h:353 RetailScriptVm::areBlockingCommandsSkipped; vulkan.cpp:3142 blockingCommandsSkipped | RetailWorldVehicleWorld:real (+0x14 > 0 of the session's ScriptManager; its constructor's 0 before loadScript; oracle) | notReached 1; recorded 1 |
| `RetailVehicleHost::drawExplosion` (retail_vehicle.h:279) | frame | `Explosion::drawExplosion` 0x32f6dd | Explosion | native: retail_weapon_effects.h retailDrawExplosion over the session's RetailExplosionGlobals | RetailWorldVehicleWorld:real (the size is unread; K15 RetailExplosionHost dependency; oracle) | notReached 1; real 1 |
| `RetailVehicleHost::applyExplosionDamage` (retail_vehicle.h:280) | frame | `Explosion::applyExplosionDamage` 0x32f769 | Explosion | cited: retail_weapon_effects.h:5 ?; retail_weapon_effects.h:80 RetailExplosionHost::retailApplyExplosionDamage | RetailWorldVehicleWorld:real (retailApplyExplosionDamage with the vehicle as source; K15 RetailExplosionHost dependency; oracle Query bounds) | notReached 1; real 1 |
| `RetailVehicleHost::canSeeLevelObject` (retail_vehicle.h:306) | frame | `LevelObject::canSeeLevelObject` 0x317381 | LevelObject | LevelObject::canSeeLevelObject 0x317381 (IntersectSegmentWithHeightMap 0x31da29 unported): the K21 owner's RetailWorldAiSight | RetailWorldVehicleWorld:real over a dependency (the K21 RetailWorldAiDependencies::sight, shared with RetailWorldAiNpcHost) | notReached 1; real 1 |
| `RetailVehicleHost::objectSpeed` (retail_vehicle.h:307) | frame | LevelObject vt+0x58 GetSpeed of the AI target | LevelObject | native: RetailVehicle::getSpeedKmh (Vehicle::GetSpeed 0x307ba5, the only vt+0x58 override); LevelObject::GetSpeed 0x2f1431 is 0.0f | RetailWorldVehicleWorld:real (oracle) | notReached 1; real 1 |
| `RetailVehicleHost::randomizerRand` (retail_vehicle.h:308) | frame | `irr::os::Randomizer::rand` 0x1e07ed; `Randomizer::rand0x1e07ed` | Application | cited: retail_radio.h:13 ?; retail_randomizer.h:2 ? | RetailWorldVehicleWorld:real (the application RetailIrrlichtRandomizer, RetailWorldSessionOwners::randomizer; oracle) | notReached 1; real 1 |
| `RetailVehicleHost::playerUnknown312` (retail_vehicle.h:309) | frame | PlayerTest+312 (isDrivenByPlayer) | PlayerTest | RetailPlayerScriptState::nearVehicle -> K04 RetailPlayerObjectHost::vehicleObject -> K20 seat (the K21 RetailWorldAiWorld row) | RetailWorldVehicleWorld:real | notReached 1; real 1 |
| `RetailVehicleHost::playerUnknown372` (retail_vehicle.h:310) | frame | PlayerTest+372 word != 0 | PlayerTest | RetailPlayer::carState (+372) (the K21 RetailWorldAiWorld row) | RetailWorldVehicleWorld:real | notReached 1; real 1 |

### K11 HUD manager callees (CHudManager, WantedMeter, gauges, weapon HUD) across world hosts (12 methods; load 0, teardown 0)

Files: `port/world_host_hud.h`, `port/world_host_hud.cpp`. Depends on: K01.
Binds the native RetailHud (retail_hud.h); vulkan.cpp CityRender owns wantedMeter / hudMessage: consolidation.
OG-239 status: `RetailWorldSession` owns one `RetailWorldHud` (`hud()`) over the application's `RetailHud`,
bIsInCutscene word and control objects (`RetailWorldSessionOwners::hud` / `hudInCutscene` / `hudControls`),
binds its WeaponManager at step 9, and feeds its `RetailWorldPlayerHud` adapter to the K04 Player host;
`playerParts.hud`, `minimap` and `map` are gone (the MiniMap and Map are `RetailHud::minimap()` / `map()`).

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailCharacterCombatHost::hitWarning` (retail_character.h:468) | frame | CHudManager component168 timers[index] = 255 | CHudManager | no callee named (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | recorded 1 |
| `RetailPlayerHost::switchHudWeapon` (retail_player.h:81) | frame | `CHudManager::switchWeapon` 0x323d19 | CHudManager | cited: retail_weapon_manager.h:8 ? | CityPlayerCarHost:empty | notReached 1; real 1; recorded 1 |
| `RetailPlayerObjectHost::hudIsNearShop` (retail_player_object.h:79) | frame | `CHudManager::isNearShop` 0x323a45 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::hudNearShop` (retail_player_object.h:80) | frame | `CHudManager::nearShop` 0x323a75 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | notReached 2 |
| `RetailPlayerObjectHost::hudNotNearShop` (retail_player_object.h:81) | frame | `CHudManager::notNearShop` 0x323a5d | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | notReached 1; recorded 1 |
| `RetailVehicleRadioHost::hudShow` (retail_radio.h:96) | frame | `CHudManager::show` 0x3235b1 | CHudManager | cited: retail_hud.h:290 Frame::show; vulkan.cpp:3132 resetWantedLevel | NoVehicleHost:empty | recorded 1 |
| `RetailWeaponHost::toggleWeaponSelector` (retail_weapon_manager.h:46) | frame | `CHudManager::toggleWeaponSelector` 0x3236e9 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | empty 1; notReached 2; recorded 1 |
| `RetailWeaponManagerHost::toggleWeaponSelector` (retail_weapon_manager.h:294) | frame | `CHudManager::toggleWeaponSelector` 0x3236e9 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | empty 1; notReached 1; recorded 1 |
| `RetailWeaponHud::setWeaponAnim` (retail_weapon_manager.h:383) | frame | `AnimatedButton::setWeaponAnim` 0x326fa1 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | recorded 1 |
| `RetailWeaponHud::setAmmoWeapon` (retail_weapon_manager.h:384) | frame | `Ammo::setWeapon` 0x325ed5 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | recorded 1 |
| `RetailPlayerWeaponHost::hudSwitchWeapon` (retail_weapon_manager.h:399) | frame | `CHudManager::switchWeapon` 0x3238ad | CHudManager | cited: retail_weapon_manager.h:8 ? | - | real 1 |
| `RetailPlayerWeaponHost::hudSwitchWeapon` (retail_weapon_manager.h:400) | frame | `CHudManager::switchWeapon` 0x323d19 | CHudManager | cited: retail_weapon_manager.h:8 ? | - | real 1 |

#### K11 status (OG-189)

K11 SpyGauge (OG-242): CHudManager +152 is `RetailHud::spyGauge` (`RetailHudSpyGauge`, retail_hud.h), with `RetailHud::showSpyGauge` / `useSpyBGInSpyGauge` / `useDriveBadBGInSpyGauge` / `useDriveWellBGInSpyGauge` / `setSpyGaugePercentage` (the `RetailSpyGaugeHud` surface). The DriveWell slots, StayBetween and the Script VM DriveBad calls reach it through `RetailMissionConditions::bindSpyGauge`; no condition slot keeps gauge state. OG-264: production owns one application `RetailHud` (`CityRender::hud`), binds it to `CityPlayback::missionConditions` (`bindCitySpyGauge`, also after a checkpoint's playback rebuild) and draws `RetailHud::spyGauge.draw2d`; the world session binds `RetailWorldMissionHost::conditions()` to the application RetailHud. MissionConditionProtectCar's ctor 0x337718 / dtor 0x3378dc HUD calls (useDriveBadBG / useSpyBG) are ported; an unbound StayBetween or ProtectCar throws. `RetailMissionConditionUpdate::spyGauge` and `RetailHudSpyGauge::percentage` are gone. Open: StayBetween's EventManager attach 0x354860 / detach 0x35488c and LevelObject::showHighlight 0x316d08 (0 / -1) (OG-264 notes).

`port/world_host_hud.h/.cpp`: `RetailWorldHud`, the CHudManager part, over the native `RetailHud`
(retail_hud.h). It borrows `bIsInCutscene`, the driving show's Player read
(`RetailWorldHudSessionPlayer` over the session's Player), the AnalogStick / CDrivingControlHandler
(`RetailWorldHudControlBinding`) and the WeaponManager (Application +0x50). retail_hud.* gained
AnimatedButton, HitWarning, the RetroEffect HudElement, Ammo::setWeapon and the CHudManager / IHud
entry points (HUD.md "World-host HUD part (OG-189)"). All 12 methods have a native implementation.
The facade owners (K05, K07, K12, K14, K18) forward to it, and `RetailWeaponHud` is implemented by
`RetailWorldHud` itself.

| Method | Implementation (RetailWorldHud) |
| --- | --- |
| `RetailCharacterCombatHost::hitWarning` (retail_character.h:473) | `hitWarning(i)`: `RetailHudHitWarning::hit` (+168 timers[i] = 255; HitWarning update 0x3284e8 / draw2d 0x328640 ported) |
| `RetailPlayerHost::switchHudWeapon` (retail_player.h:94) | `switchWeapon()`: `retailHudSwitchWeapon` over the bound WeaponManager. The original callee is CHudManager::switchWeapon() 0x3238ac (bl at PlayerTest::updateCarInteraction 0x304304); the header comment names 0x323d19. |
| `RetailPlayerObjectHost::hudIsNearShop` / `hudNearShop` / `hudNotNearShop` (retail_player_object.h:79-81) | `isNearShop` / `nearShop` / `notNearShop` (0x323a44 / 0x323a74 / 0x323a5c over CWalkingHud 0x325920 / 0x3258fc / 0x325934) |
| `RetailVehicleRadioHost::hudShow` (retail_radio.h:96) | `show()` (0x3235b0: bIsInCutscene = false, activeHud->show, the bit-4 Player read and bit-23 accelerometer store) |
| `RetailWeaponHost::toggleWeaponSelector` (retail_weapon_manager.h:46) | `toggleWeaponSelector` (0x3236e8 over CWalkingHud 0x3259ac / CDrivingHud 0x322ffc) |
| `RetailWeaponManagerHost::toggleWeaponSelector` (retail_weapon_manager.h:294) | the same |
| `RetailWeaponHud::setWeaponAnim` (retail_weapon_manager.h:383) | `RetailHudAnimatedButton::setWeaponAnim` on +184 (0x326fa0) |
| `RetailWeaponHud::setAmmoWeapon` (retail_weapon_manager.h:384) | `RetailHudAmmo::setWeapon` (0x325ed4, Ammo +0x38); `ammoWeapon()` makes Ammo::draw2d's reads |
| `RetailPlayerWeaponHost::hudSwitchWeapon()` (retail_weapon_manager.h:399) | `switchWeapon()` (0x3238ac) |
| `RetailPlayerWeaponHost::hudSwitchWeapon(int)` (retail_weapon_manager.h:400) | `switchWeapon(id)` (0x323d18) |

The same object also implements the HUD callees listed under other clusters:

- K04's `hudSwitchWeapon(int)` / `hudShowCash` / `retroEffect`. These are the step-9 `switchContext`
  callees: `switchWeapon(id)`, `showCash` (0x3237e0) and `retroEffect` (0x3235fc).
- `hudWalking` (K04 / K07 / K44): `walking` (0x323b00).
- K30 / K40 `hudVisible` / `hideHud` / `showHud`: `isVisible` / `hide` / `show`.
- K40 `toggleRadio`: `toggleRadio`, which is `toggleRadioCB` 0x3237bc.
- K29 `hudWeaponVisible`: `isWeaponVisible`, which is 0x323634.

Differences from host_inventory.json (re-derived from the current headers):

- The method set is unchanged (12).
- `hitWarning` moved from retail_character.h:468 to :473, and `switchHudWeapon` from retail_player.h:81 to :94.
- The json's production implementations `CityPlayerCarHost:empty` (switchHudWeapon) and `NoVehicleHost:empty` (hudShow) are application stand-ins that OG-151 replaces with forwards to `RetailWorldHud`.

Not wired into `RetailWorldSession`. K01 left no HUD composition point: the session borrows the
HUD's MiniMap (`RetailWorldSessionOwners::minimap`, CHudManager +0x88), and the facade hosts are
borrowed too. OG-151 builds the application `RetailHud` and `RetailWorldHud`, passes
`&hud.minimap()` as that owner, binds `session.weaponManager()` after step 9, and deletes the
vulkan.cpp duplicates (HUD.md "vulkan.cpp duplicate"). No K11 method is reached by
`retail_world_session_assets` before its K01 stop in step 5.

### K12 SoundManager / CSound / CarSounds / radio callees across world hosts (30 methods; load 0, teardown 1)

Files: `port/world_host_sound.h`, `port/world_host_sound.cpp`. Depends on: K01.
Binds RetailAudio (retail_audio.h) owned by vulkan.cpp CityRender::audio: consolidation.

**OG-199 status: done.** `RetailWorldSound` (world_host_sound.h) is the session's one K12 host
(`RetailWorldSession::sound()`) over `RetailWorldSessionOwners::audio`, the application's RetailAudio; it
holds no audio state. It is every K12 dependency the session's parts took as borrowed owners before
(`RetailWorldWeaponSound` K14, `RetailVehicleSceneSound` K08, `RetailPlayerSoundPart` K04,
`RetailWorldMissionSound` K30), and the K21 `RetailWorldAiSound` and K17 `RetailNpcSoundPart` that the
application's AI owner and NPC host reach per call. `RetailWorldSessionOwners::weaponSound`,
`vehicleSceneSound`, `playerSound` and `mission.sound` are gone (`mission` is
`RetailWorldSessionMissionOwners`). 21 of the 30 rows are real; the 9 CSound / pool rows of
`RetailSoundSlotHost` throw, naming the call (no CSound exists on Android; AUDIO.md "OG-199"). Oracle
`port/build/og199/og199_oracle.py` -> `tests/world_host_sound_original.inc` (201 rows; 755 row comparisons).

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailAiCombatSfxHost::playSound` (retail_ai.h:397) | frame | SoundManager: unknown140 = true; playEx(id, 0, false, 1.0f,  | SoundManager | retail_audio.h RetailAudio | RetailWorldSound:real (`aiCombatPlaySound` / `RetailWorldAiSound::playCombatSfx`: +0x8c bracket, playEx 0x352b69) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailSoundSlotHost::stop` (retail_audio.h:50) | frame | CSound vtable +0x0c | SoundManager | retail_audio.h RetailAudio | RetailAudio::SlotHost:throw (no CSound on Android: `_getReadySound` 0x353095 has no caller) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailSoundSlotHost::setVolume` (retail_audio.h:51) | frame | CSound vtable +0x20 | SoundManager | retail_audio.h RetailAudio | RetailAudio::SlotHost:throw (no CSound on Android) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailSoundSlotHost::update` (retail_audio.h:52) | frame | CSound vtable +0x1c | SoundManager | retail_audio.h RetailAudio | RetailAudio::SlotHost:throw (no CSound on Android) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailSoundSlotHost::destroy` (retail_audio.h:53) | frame | CSound vtable +0x04 | SoundManager | retail_audio.h RetailAudio | RetailAudio::SlotHost:throw (no CSound on Android) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailSoundSlotHost::resume` (retail_audio.h:54) | frame | CSound vtable +0x14 (Resume) | SoundManager | retail_audio.h RetailAudio | RetailAudio::SlotHost:throw (no CSound on Android) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailSoundSlotHost::staticSound` (retail_audio.h:55) | frame | `CStaticSoundsPool::GetStaticSound` 0x353d0d | SoundManager | retail_audio.h RetailAudio | RetailAudio::SlotHost:throw (no caller installs a slot) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailSoundSlotHost::streamingSound` (retail_audio.h:56) | frame | _getSoundData 0x352f4d + GetStreamingSound, 0 on failure | SoundManager | retail_audio.h RetailAudio | RetailAudio::SlotHost:throw (no caller installs a slot) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailSoundSlotHost::releaseStatic` (retail_audio.h:57) | frame | `CStaticSoundsPool::ReleaseStaticSound` 0x353be5 | SoundManager | retail_audio.h RetailAudio | RetailAudio::SlotHost:throw (no CSound on Android) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailSoundSlotHost::releaseStreaming` (retail_audio.h:58) | frame | ReleaseSoundData 0x350ab5 + ReleaseStreamingSound | SoundManager | retail_audio.h RetailAudio | RetailAudio::SlotHost:throw (no CSound on Android) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailSoundSlotHost::playerVolume` (retail_audio.h:59) | frame | nativeSetVolumeBig | SoundManager | retail_audio.h RetailAudio | RetailAudio::SlotHost:real (nativeSetVolumeBig; the beginCutscene 0x3533b9 mute, oracle) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `CarSoundCallbacks::isSoundPlaying` (retail_audio.h:167) | frame | `SoundManager::isSoundPlayingCallback` 0x35397d | SoundManager | retail_audio.h RetailAudio | RetailAudio::Callbacks:real (`RetailWorldSound::carSoundCallbacks`; isSoundPlaying(int, int) 0x352c71) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `CarSoundCallbacks::play` (retail_audio.h:168) | frame | `SoundManager::playSoundCallback` 0x353901 | SoundManager | retail_audio.h RetailAudio | RetailAudio::Callbacks:real (`RetailWorldSound::carSoundCallbacks`) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `CarSoundCallbacks::stop` (retail_audio.h:169) | frame | `SoundManager::stopSoundCallback` 0x3538c9 | SoundManager | retail_audio.h RetailAudio | RetailAudio::Callbacks:real (`RetailWorldSound::carSoundCallbacks`) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `CarSoundCallbacks::setPitch` (retail_audio.h:170) | frame | `SoundManager::setPitchCallback` 0x35384d | SoundManager | retail_audio.h RetailAudio | RetailAudio::Callbacks:real (setPitch 0x352921 reaches only the CSound::SetPitch 0x35091d stub) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `CarSoundCallbacks::setVolume` (retail_audio.h:171) | frame | `SoundManager::setVolumeCallback` 0x35387d | SoundManager | retail_audio.h RetailAudio | RetailAudio::Callbacks:real (`RetailWorldSound::carSoundCallbacks`) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailCameraHost::setListener` (retail_camera.h:110) | frame | `SoundManager::setListenerPos` 0x352841 | SoundManager | retail_audio.h RetailAudio | RetailWorldSound:real (`setListener` -> RetailAudio::setListenerPos, `bx lr`); CityCameraHost (city_view.cpp duplicate, OG-151); RetailPlayerCameraHost:throw | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailCharacterHost::playSound` (retail_character.h:73) | frame | `SoundManager::playEx` 0x352b69, +140 bracket | SoundManager | retail_audio.h RetailAudio | RetailWorldSound:real (`characterPlaySound`; `RetailNpcSoundPart::playSound` of RetailWorldNpcHost) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailCharacterCombatHost::combatPlaySound` (retail_character.h:442) | frame | SoundManager: unknown140 = true; playEx(id, 0, false, 1.0f,  | SoundManager | retail_audio.h RetailAudio | RetailWorldSound:real (`combatPlaySound`) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailPlayerHost::playSound` (retail_player.h:87) | frame | SoundManager +140 = 1, playEx, +140 = 0 | SoundManager | retail_audio.h RetailAudio | RetailWorldSound:real (`RetailPlayerSoundPart::playSound` of RetailWorldPlayerHost); CityPlayerCarHost (vulkan.cpp duplicate, OG-151) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailPlayerHost::stopSound` (retail_player.h:88) | frame | `SoundManager::stop` 0x353375 | SoundManager | retail_audio.h RetailAudio | RetailWorldSound:real (`RetailPlayerSoundPart::stopSound`); CityPlayerCarHost (vulkan.cpp duplicate, OG-151) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailVehicleRadioHost::hudHide` (retail_radio.h:95) | frame | `CHudManager::hide` 0x323d68 | SoundManager | retail_audio.h RetailAudio | RetailWorldVehicleRadioHost:real (`RetailWorldSound::radioHudHide`, the session's K11 RetailWorldHud); NoVehicleHost:empty (RadioPlayback stand-in, OG-151) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailVehicleRadioHost::inCinematic` (retail_radio.h:97) | frame | `ScriptManager::isInCinematic` 0x33d04d | SoundManager | retail_audio.h RetailAudio | RetailWorldVehicleRadioHost:real (`radioInCinematic`, the session host's ScriptManager); NoVehicleHost:real | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailVehicleRadioHost::updateCarSounds` (retail_radio.h:98) | frame | `Vehicle::UpdateCarSounds` 0x30822d | SoundManager | retail_audio.h RetailAudio | RetailWorldVehicleRadioHost:real (`radioUpdateCarSounds`: the K08 part's updateCarSounds of that vehicle, +468 / +368); NoVehicleHost:empty | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailRocketObjectHost::playSound` (retail_rocket_object.h:46) | frame | SoundManager playEx, +140 bracket | SoundManager | retail_audio.h RetailAudio | RetailWorldSound:real (`rocketObjectPlaySound`) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailVehicleHost::isSoundPlaying` (retail_vehicle.h:256) | frame | `SoundManager::isSoundPlaying(int)` 0x352c3d | SoundManager | retail_audio.h RetailAudio | RetailWorldSound:real (`vehicleIsSoundPlaying`) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailVehicleHost::stopSoundChannel` (retail_vehicle.h:304) | teardown | `SoundManager::stop` 0x353375 | SoundManager | retail_audio.h RetailAudio | RetailWorldSound:real (`vehicleStopSoundChannel`) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailVehicleHost::setSoundSourcePosition` (retail_vehicle.h:305) | frame | `SoundManager::setSourcePos` 0x35294d | SoundManager | retail_audio.h RetailAudio | RetailWorldSound:real (`vehicleSetSoundSourcePosition` -> RetailAudio::setSourcePos; CSound::SetPosition 0x350905 is `bx lr`) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailRocketHost::playSound` (retail_weapon_effects.h:124) | frame | SoundManager playEx bracketed by +140 | SoundManager | retail_audio.h RetailAudio | RetailWorldSound:real (`rocketPlaySound`) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |
| `RetailWeaponHost::playSound` (retail_weapon_manager.h:44) | frame | `SoundManager::playEx` 0x352b69, +0x8c bracket | SoundManager | retail_audio.h RetailAudio | RetailWorldSound:real (`weaponPlaySound` / `RetailWorldWeaponSound::playWeaponSound` of the K14 hosts) | world_host_sound (755 original rows, og199_oracle.py; _assets: 274 retail sounds, radio catalogue, HUD rows) |

### K13 AchievementManager and PlayerTest stats callees across world hosts (10 methods; load 0, teardown 0)

Files: `port/world_host_achievements.h`, `port/world_host_achievements.cpp`. Depends on: K01.
Binds RetailAchievementState; vulkan.cpp CityRender::achievements is the duplicate owner.
OG-239 status: `RetailWorldSession` owns the world's `RetailAchievementState` (the retail catalogue,
bound to `RetailWorldLoader::gameLoadedWord()`) and its `RetailWorldAchievements` (`achievements()`), fed
to the K04 Player host and, per call through `RetailScriptGameOwners::achievements`, to K28;
`RetailWorldSessionOwners::achievements` is gone. menu_runtime's main-menu instance and
`CityRender::achievements` stay separate owners (OG-151).

**OG-188 status.** `RetailWorldAchievements` in world_host_achievements.h is the K13 facade part:
it holds the body of each method below over one `RetailAchievementState`.

* **Verified against the original.** Each body is the original callee, checked against the
  original ARM code run under unicorn. The test is tests/world_host_achievements.cpp and the oracle
  is port/build/reviews/OG-188/tools/og188_oracle.py.
* **Forwarding still to do.** (OG-195: K27's RetailWorldKindsHost forwards its two rows.) The interface
  facade owners (K04/K05, K08/K09, K14, K17) still
  have to forward their overrides to the part. The Prod impl column therefore names the part, not
  a facade.
* **Ported entry points.** RetailAchievementState gained the AchievementManager entry points it
  lacked:
  * the shop and jump masks: recordOnJump, recordShopCarRental, recordShopWeapon;
  * weapons and wanted level: recordWeapon, recordWantedLevel;
  * the three side-mission counters;
  * recordDrift, recordRanOverPed, recordBadgesEscaped, recordNbArrests, recordCarStolen;
  * recordDestroyedVehicle, recordArmor, recordHealthPack, recordDroppedCash;
  * recordPlayerDeath / recordNpcDeath (together, recordDeath);
  * resetNumMissionStat.

  They, and every earlier counter, use the one original incrementStat 0x3459b1 (wrapping add,
  rule pass always), setMaxStat 0x34582d and updateMaskStat 0x3458d5 bodies. A stat ID outside the
  catalog throws std::out_of_range.

**Duplicate owner.** production's `CityRender::achievements` (vulkan.cpp) differs from the
original manager in these ways:

* **A second, optional instance.** It sits beside menu_runtime's main-menu instance. When
  readRetailAchievements fails it is absent, and every `if (city.achievements)` site drops the stat.
  The original has one static manager for the menu and the game.
* **"Game loaded" (fixed by OG-192).** RetailAchievementState now reads a live GSLoading::s_bGameLoaded
  word at each completion, as addCompletedAchievement 0x34520d does: the world loader's
  (`RetailWorldLoader::gameLoadedWord`) when bound, else the state's own standalone word (loaded;
  `setGameLoaded`). CityRender's standalone instance keeps reading "loaded".
* **Fed from playback summaries, not from the original call sites:**
  * recordJumpRamps(mask), instead of recordOnJump(bit) at Vehicle::UpdatePhysic 0x30f58c;
  * recordVehicleSpeed and recordDamage from per-frame maxima, instead of Vehicle::Update
    0x3148ee, Vehicle::collision 0x31360e and PlayerTest::applyDamage 0x3014c6;
  * recordKilometerDriven from a distance summary;
  * recordChapterEnd at the Script 32 intro scene.
* **Missing feeds.** It never receives recordDeath, recordRanOverPed, recordDestroyedVehicle,
  recordWeapon or the shop masks.
* **Repeated mission end.** `completeOpeningMission` calls Mission::end again on every frame of the
  closing after the MissionOver time. Stat 49, and stats 8/9 through recordMissionCash, therefore
  count once per frame instead of once per MissionOver. This is the OG-178 Script 19 "+3".

To delete it, OG-151 does the following:

1. The session (K01) owns the single state.
2. The facades forward to `RetailWorldAchievements`.
3. The mission host's recordMissionCash / recordMissionEnded and the wanted / badge hooks use
   `state()`.
4. The summary feeds and `CityRender::achievements` are deleted.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailCharacterHost::recordDeath` (retail_character.h:77) | frame | `AchievementManager::recordDeath` 0x345ba5; `AchievementManager::recordDeath0x345ba5` | AchievementManager | ported: world_host_achievements.h RetailWorldAchievements; retail_achievements.h RetailAchievementState (OG-188) | part `RetailWorldAchievements::recordDeath (RetailAchievementState::recordPlayerDeath / recordNpcDeath)`; facade forwarding pending | notReached 2; recorded 2 |
| `RetailLevelObjectKindsHost::recordShopCarRental` (retail_level_object_kinds.h:87) | frame | `AchievementManager::recordShopCarRental` 0x345915 | AchievementManager | ported: world_host_achievements.h RetailWorldAchievements; retail_achievements.h RetailAchievementState (OG-188) | part `RetailWorldAchievements::recordShopCarRental (RetailAchievementState::recordShopCarRental)`; facade forwarding pending | notReached 1; throw 1 |
| `RetailLevelObjectKindsHost::recordShopWeapon` (retail_level_object_kinds.h:88) | frame | `AchievementManager::recordShopWeapon` 0x345925 | AchievementManager | ported: world_host_achievements.h RetailWorldAchievements; retail_achievements.h RetailAchievementState (OG-188) | part `RetailWorldAchievements::recordShopWeapon (RetailAchievementState::recordShopWeapon)`; facade forwarding pending | notReached 1; throw 1 |
| `RetailNpcHost::recordRanOverPed` (retail_npc.h:118) | frame | `AchievementManager::recordRanOverPed` 0x345a49 | AchievementManager | ported: world_host_achievements.h RetailWorldAchievements; retail_achievements.h RetailAchievementState (OG-188) | part `RetailWorldAchievements::recordRanOverPed (RetailAchievementState::recordRanOverPed)`; facade forwarding pending | notReached 1; recorded 1 |
| `RetailPlayerObjectHost::recordDamage` (retail_player_object.h:111) | frame | `AchievementManager::recordDamage` 0x345881 | AchievementManager | ported: world_host_achievements.h RetailWorldAchievements; retail_achievements.h RetailAchievementState (OG-188) | part `RetailWorldAchievements::recordDamage (RetailAchievementState::recordDamage)`; facade forwarding pending | notReached 2 |
| `RetailVehicleHost::recordOnJump` (retail_vehicle.h:175) | frame | `AchievementManager::recordOnJump` 0x345905; `AchievementManager::recordOnJump0x345905` | AchievementManager | ported: world_host_achievements.h RetailWorldAchievements; retail_achievements.h RetailAchievementState (OG-188) | part `RetailWorldAchievements::recordOnJump (RetailAchievementState::recordOnJump)`; facade forwarding pending | notReached 1; real 1 |
| `RetailVehicleHost::recordVehicleSpeed` (retail_vehicle.h:275) | frame | `AchievementManager::recordVehicleSpeed` 0x3458c5 | AchievementManager | ported: world_host_achievements.h RetailWorldAchievements; retail_achievements.h RetailAchievementState (OG-188) | part `RetailWorldAchievements::recordVehicleSpeed (RetailAchievementState::recordVehicleSpeed)`; facade forwarding pending | notReached 1; real 1 |
| `RetailVehicleHost::recordDamage` (retail_vehicle.h:276) | frame | `AchievementManager::recordDamage` 0x345881 | AchievementManager | ported: world_host_achievements.h RetailWorldAchievements; retail_achievements.h RetailAchievementState (OG-188) | part `RetailWorldAchievements::recordDamage (RetailAchievementState::recordDamage)`; facade forwarding pending | notReached 1; real 1 |
| `RetailVehicleHost::recordDestroyedVehicle` (retail_vehicle.h:277) | frame | `AchievementManager::recordDestroyedVehicle` 0x345ae5 | AchievementManager | ported: world_host_achievements.h RetailWorldAchievements; retail_achievements.h RetailAchievementState (OG-188) | part `RetailWorldAchievements::recordDestroyedVehicle (RetailAchievementState::recordDestroyedVehicle)`; facade forwarding pending | notReached 1; recorded 1 |
| `RetailWeaponHost::recordWeapon` (retail_weapon_manager.h:45) | frame | `AchievementManager::recordWeapon` 0x345935 | AchievementManager | ported: world_host_achievements.h RetailWorldAchievements; retail_achievements.h RetailAchievementState (OG-188) | part `RetailWorldAchievements::recordWeapon (RetailAchievementState::recordWeapon)`; facade forwarding pending | empty 1; notReached 2; recorded 1 |

### K14 WeaponManager / Weapon object hosts (30 methods; load 0, teardown 0)

Files: `port/world_host_weapon.h`, `port/world_host_weapon.cpp`. Depends on: K01, K11.
OG-210 status: all 30 methods are bound (29 production bodies; setPhotoTaken is a precise blocker): RetailWorldWeaponHost (21),
RetailWorldWeaponManagerHost (5) and RetailWorldPlayerWeaponHost (4) over the native scenes (RetailActorScene /
RetailActorGraph, the session CGameFactory and animator database), the session's Player and its K03 targets, and
Character::switchWeapon 0x2f28ed / goFromCombatToIdle 0x2f27c9 (ported, world_host_weapon.h). The session composes
them (RetailWorldSession::weaponHost / weaponManagerHost / playerWeaponHost) for the canonical Weapon objects, the
WeaponManager and K28's PlayerTest::switchWeapon; their K11 / K13 rows are the session's parts and K12 playSound
is RetailWorldWeaponSound. Precise blockers (WEAPON.md "OG-210"): moving or dropping an authored scene node
(whole scenes nest under any node since OG-244, SCENE_GRAPH.md), Weapon::photo's CHudManager +0x74 +0x38 byte,
and an animator list the host cannot read. World load (OG-244 / OG-246): initWeaponManager nests the Beretta's
muzzle flash under flash_dummy_gun-node and completes every weapon (the CGameFactory roots carry their
constructScene(bool) 0x297d8d animator since OG-246; since OG-247 weapon 7's ./gun_rpg.bdae gun_rpg-node is a
K01 CColladaDatabase::constructNode 0x2971c9 root without one); switchPlayerContext0 and K28 resetGame's
switchWeapon complete.
OG-243: WeaponManager::createWeapon links the Weapon into no list in the original too (CreateGameObjectFromMetatype,
setVisible(false), AddGameObjectOfType); LevelObject::Load preselects its +0x20 list (0x3171d2), so
GameObjectManager::RemoveAndDestroy of it succeeds natively and in the original.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailWeaponHost::realTime` (retail_weapon_manager.h:41) | frame | `Application::GetInstance` 0x2d528d | Application | callee not cited natively (class port: none (application statics)) | RetailWorldWeaponHost:real (the session's RetailDeviceTimer) | notReached 2; real 1; recorded 1 |
| `RetailWeaponHost::launchRocket` (retail_weapon_manager.h:47) | frame | `Rocket::launch` 0x330015 | Rocket | cited: retail_rocket_object.h:77 RetailRocketObject::launch; retail_weapon_effects.h:3 ? | RetailWorldWeaponHost:real (RetailRocketObject::launch) | notReached 3; recorded 1 |
| `RetailWeaponHost::playBulletTrace` (retail_weapon_manager.h:49) | frame | `GS3DStuff::GetBulletManager` 0x2dacd9; `BulletTraceManager::PlayBulletTrace` 0x2f083d | GS3DStuff | cited: retail_weapon_effects.h:6 ?; retail_weapon_effects.h:208 RetailBulletTraceManager::onAnimate | RetailWorldWeaponHost:real (the session host's RetailBulletTraceManager; NULL before step 12 throws) | notReached 3; recorded 1 |
| `RetailWeaponHost::muzzleOrigin` (retail_weapon_manager.h:52) | frame | `irr::scene::ISceneNode::getParent` 0x272a91 | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldWeaponHost:real (RetailActorSceneNode::parent()->absolute() translation) | mixed 1; notReached 3 |
| `RetailWeaponHost::setPhotoTaken` (retail_weapon_manager.h:53) | frame | `Weapon::photo` 0x330ecd | Weapon | cited: retail_weapon_manager.h:165 Nodes::photo | RetailWorldWeaponHost:blocker (CHudManager +0x74 Background +0x38 not modelled by RetailHud, K11) | notReached 3; real 1 |
| `RetailWeaponHost::setVisible` (retail_weapon_manager.h:55) | frame | ISceneNode. vt+0x50 | ISceneNode | no callee named (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldWeaponHost:real (RetailActorSceneNode::setVisible) | mixed 1; notReached 3 |
| `RetailWeaponHost::addChild` (retail_weapon_manager.h:56) | frame | vt+0x6c | (virtual vt+0x6c) | no callee named | RetailWorldWeaponHost:real for any parent (RetailActorGraph::addChild(parent, reference), OG-244 SCENE_GRAPH.md); an authored child: blocker | mixed 1; notReached 3 |
| `RetailWeaponHost::removeAll` (retail_weapon_manager.h:57) | frame | vt+0x74 | (virtual vt+0x74) | no callee named | RetailWorldWeaponHost:real (RetailActorGraph::removeAll, OG-244); an authored child: blocker | mixed 1; notReached 3 |
| `RetailWeaponHost::remove` (retail_weapon_manager.h:58) | frame | vt+0x78 | (virtual vt+0x78) | no callee named | RetailWorldWeaponHost:real (RetailActorGraph::remove, any parent, OG-244); an authored node: blocker | notReached 3; recorded 1 |
| `RetailWeaponHost::updateAbsolutePosition` (retail_weapon_manager.h:59) | frame | vt+0xd0 | (virtual vt+0xd0) | no callee named | RetailWorldWeaponHost:real (RetailActorSceneNode::updateAbsolutePosition) | notReached 3; recorded 1 |
| `RetailWeaponHost::drop` (retail_weapon_manager.h:60) | frame | `IReferenceCounted::drop` 0x1c5499 | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldWeaponHost:real (the construction reference the host holds) | notReached 3; recorded 1 |
| `RetailWeaponHost::sceneNodeFromUid` (retail_weapon_manager.h:61) | frame | `irr::scene::ISceneNode::getSceneNodeFromUID` 0x273021 | ISceneNode | cited: retail_npc.cpp:124 std::runtime_error | RetailWorldWeaponHost:real (RetailActorSceneNode::findUid; identities resolved per call) | notReached 3; recorded 1 |
| `RetailWeaponHost::firstTimeline` (retail_weapon_manager.h:64) | frame | `irr::scene::ISceneNode::getAnimators` 0x272915 | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldWeaponHost:real for the constructScene(bool) animator (DefaultFactory and, OG-246, CGameFactory) / empty lists; blocker: a first animator that is not a RetailColladaAnimator | notReached 3; recorded 1 |
| `RetailWeaponHost::setLoop` (retail_weapon_manager.h:65) | frame | vt+0x40 | (virtual vt+0x40) | no callee named | RetailWorldWeaponHost:real (RetailTimeline::setLoop) | notReached 3; recorded 1 |
| `RetailWeaponHost::jumpToStart` (retail_weapon_manager.h:66) | frame | jumpTo(+0x10 startTime), vt+0xc | (virtual vt+0xc) | no callee named | RetailWorldWeaponHost:real (RetailTimeline::jumpTo(startTime)) | notReached 3; recorded 1 |
| `RetailWeaponHost::jumpToEnd` (retail_weapon_manager.h:67) | frame | jumpTo(+0x14 endTime), vt+0xc | (virtual vt+0xc) | no callee named | RetailWorldWeaponHost:real (RetailTimeline::jumpTo(currentClipEnd)); no clip backing: blocker | notReached 3; recorded 1 |
| `RetailWeaponHost::setFlashCallback` (retail_weapon_manager.h:69) | frame | `?` 0x330301 | ? | callee not cited natively | RetailWorldWeaponHost:real (RetailTimeline::setCallback(retailWepaonAnimCallback, node)) | notReached 3; real 1 |
| `RetailWeaponHost::constructFlash` (retail_weapon_manager.h:71) | frame | `CColladaDatabase::constructScene` 0x297e45 | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldWeaponHost:real (RetailActorLoadedResource + DefaultFactory RetailActorScene + constructAnimator) | notReached 3; recorded 1 |
| `RetailWeaponHost::constructSecondary` (retail_weapon_manager.h:73) | frame | `irr::collada::CColladaDatabase::constructScene` 0x297ddd; `CColladaDatabase::constructScene`; `CGameFactory::getInstance` 0x2db9a9 | ISceneNode | cited: retail_scene_pool.h:148 Pool::?; retail_scene_pool.h:148 Pool::? | RetailWorldWeaponHost:real (the session CGameFactory scene, its construction's constructScene(true) animator) | notReached 3; recorded 1 |
| `RetailWeaponHost::setMaterialFlag` (retail_weapon_manager.h:74) | frame | `GS3DStuff::SetMaterialFlag` 0x2dc0ed | GS3DStuff | cited: retail_player_object.cpp:616 setRetailActorMaterialFlag | RetailWorldWeaponHost:real (setRetailActorMaterialFlag) | notReached 3; recorded 1 |
| `RetailWeaponHost::addToRoot` (retail_weapon_manager.h:76) | frame | device->getSceneManager() (vt+0x24) ->getRootSceneNode() (vt | (virtual vt+0x24) | no callee named | RetailWorldWeaponHost:real (RetailActorGraph::attachActor / addChild) | notReached 3; recorded 1 |
| `RetailWeaponManagerHost::playerFlags240` (retail_weapon_manager.h:295) | frame | PlayerTest+0xf0 (Character flags240) | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailWorldWeaponManagerHost:real (Player movementState().movementFlags) | notReached 2; real 1 |
| `RetailWeaponManagerHost::playerVehicle` (retail_weapon_manager.h:296) | frame | Character vt+0xbc getVehicle() != NULL | Character | no callee named (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldWeaponManagerHost:real (RetailPlayerObject::getVehicle) | notReached 2; recorded 1 |
| `RetailWeaponManagerHost::playerContextArmor` (retail_weapon_manager.h:297) | frame | PlayerTest+0x1fc[context] | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailWorldWeaponManagerHost:real (RetailPlayerObject::contextArmor) | notReached 2; real 1 |
| `RetailWeaponManagerHost::playerSceneNode` (retail_weapon_manager.h:298) | frame | GetPlayer() Character+16 (swapWeapon) | Character | no callee named (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldWeaponManagerHost:real (Player sceneNode) | notReached 2; real 1 |
| `RetailWeaponManagerHost::characterSceneNode` (retail_weapon_manager.h:300) | frame | `WeaponManager::setPlayer` 0x331141 | WeaponManager | cited: retail_weapon_manager.h:326 RetailWeaponManager::setPlayer | RetailWorldWeaponManagerHost:real (the setPlayer Character = the session Player's sceneNode) | notReached 1; real 2 |
| `RetailPlayerWeaponHost::characterSwitchWeapon` (retail_weapon_manager.h:401) | frame | `Character::switchWeapon` 0x2f28ed | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldPlayerWeaponHost:real (retailCharacterSwitchWeapon 0x2f28ed / retailCharacterGoFromCombatToIdle 0x2f27c9, ported OG-210) | recorded 1 |
| `RetailPlayerWeaponHost::target` (retail_weapon_manager.h:402) | frame | PlayerTest+0x108 | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailWorldPlayerWeaponHost:real (the Player Character target +264) | real 1 |
| `RetailPlayerWeaponHost::category` (retail_weapon_manager.h:403) | frame | `LevelObject::s_type` | LevelObject | cited: retail_camera.h:273 RetailCameraClickCandidate::?; retail_level_object.h:19 ? | RetailWorldPlayerWeaponHost:real (RetailLevelObjectTables::category[cachedMetatype]) | real 1 |
| `RetailPlayerWeaponHost::notifyTargeted` (retail_weapon_manager.h:404) | frame | `NPC::notifyTargeted` 0x2fedad | NPC | callee not cited natively (class port: retail_npc.h RetailNpc) | RetailWorldPlayerWeaponHost:real (K03 RetailWorldPlayerTargets::notifyNpcTargeted) | recorded 1 |

### K15 Explosion host (16 methods; load 0, teardown 0)

Files: `port/world_host_explosion.h`, `port/world_host_explosion.cpp` (OG-211: production `RetailWorldExplosion`, composed by RetailWorldSession as `explosionHost()`; the K15 facade forwards every row). Depends on: K08, K03.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailExplosionHost::queryOwners` (retail_weapon_effects.h:44) | frame | `PhysicAttributes::s_world` | PhysicAttributes | cited: retail_rocket_object.h:53 RetailRocketObjectWorld::?; retail_world_load.h:56 RetailWorld::? | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; recorded 1 |
| `RetailExplosionHost::objectPosition` (retail_weapon_effects.h:45) | frame | vt+0x30 GetPosition | (virtual vt+0x30) | no callee named | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; real 1 |
| `RetailExplosionHost::objectApplyDamage` (retail_weapon_effects.h:46) | frame | vt+0x84 applyDamage | (virtual vt+0x84) | no callee named | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; recorded 1 |
| `RetailExplosionHost::objectCategory` (retail_weapon_effects.h:48) | frame | `LevelObject::s_type` | LevelObject | cited: retail_camera.h:273 RetailCameraClickCandidate::?; retail_level_object.h:19 ? | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; real 1 |
| `RetailExplosionHost::objectFlags240` (retail_weapon_effects.h:49) | frame | Character+236 | Character | no callee named (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; real 1 |
| `RetailExplosionHost::objectHealth` (retail_weapon_effects.h:50) | frame | vt+0x50 getHealth | (virtual vt+0x50) | no callee named | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; real 1 |
| `RetailExplosionHost::objectFlags4` (retail_weapon_effects.h:51) | frame | LevelObject+4 (ldr; was `std::uint32_t &`, split by the OG-211 review) | no callee named (class port: retail_level_object.h RetailLevelObject) | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; real 1 |
| `RetailExplosionHost::storeObjectFlags4` (retail_weapon_effects.h:52) | frame | LevelObject+4 (str) | LevelObject | RetailLevelObject::storeFlags4 (retail_level_object.h) | RetailWorldExplosion:real (OG-211 review; oracle) | added after the inventory snapshot (strict host cluster `unlisted`) |
| `RetailExplosionHost::objectSceneNode` (retail_weapon_effects.h:52) | frame | LevelObject+16 | LevelObject | no callee named (class port: retail_level_object.h RetailLevelObject) | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; real 1 |
| `RetailExplosionHost::objectShadowNode` (retail_weapon_effects.h:53) | frame | Character+176 | Character | no callee named (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; real 1 |
| `RetailExplosionHost::objectIsPlayer` (retail_weapon_effects.h:54) | frame | `Character::isPlayer` 0x2f1999; `Character::isPlayer0x2f1999` | Character | cited: retail_character.cpp:1088 driver; retail_character.h:172 RetailCharacter::isPlayer | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; real 1 |
| `RetailExplosionHost::setNodeVisible` (retail_weapon_effects.h:57) | frame | (no comment) | ? | no callee named | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; recorded 1 |
| `RetailExplosionHost::loadExplosion` (retail_weapon_effects.h:61) | frame | ---- drawExplosion: loadExplosion0x32f... (constructScene of | ? | no callee named | RetailWorldExplosion:real (OG-211; oracle) | real 1; recorded 1 |
| `RetailExplosionHost::setNodePosition` (retail_weapon_effects.h:62) | frame | (no comment) | ? | no callee named | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; recorded 1 |
| `RetailExplosionHost::updateNodeAbsolutePosition` (retail_weapon_effects.h:63) | frame | (no comment) | ? | no callee named | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; recorded 1 |
| `RetailExplosionHost::setMaterialFlag` (retail_weapon_effects.h:64) | frame | `GS3DStuff::SetMaterialFlag` 0x2dc0ed | GS3DStuff | cited: retail_player_object.cpp:616 setRetailActorMaterialFlag | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; recorded 1 |
| `RetailExplosionHost::restartExplosionTimeline` (retail_weapon_effects.h:67) | frame | First animator's getTimelineCtrl(); when present: setLoop(fa | ? | no callee named | RetailWorldExplosion:real (OG-211; oracle) | notReached 1; recorded 1 |

### K16 Rocket projectile and Rocket level-object hosts (30 methods; load 0, teardown 0)

Files: `port/world_host_rocket.cpp`. Depends on: K14, K15.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailRocketObjectHost::rocketOwner` (retail_rocket_object.h:26) | frame | `PlayerTest::GetPlayer` 0x300dc9; `PlayerTest::GetPlayer0x300dc9` | PlayerTest | cited: retail_weapon_manager.h:290 RetailWeaponShopEntry::~RetailWeaponManagerHost | - | real 1 |
| `RetailRocketObjectHost::createPhysicAttributes` (retail_rocket_object.h:28) | frame | `PhysicAttributes::PhysicAttributes` 0x31b29d; `Rocket::Load` 0x32fb19 | PhysicAttributes | cited: retail_camera.h:130 RetailCameraBase::?; retail_rocket_object.h:4 ? | - | real 1 |
| `RetailRocketObjectHost::weaponNodeFromUID` (retail_rocket_object.h:30) | frame | `ISceneNode::getSceneNodeFromUID` 0x273021; `ISceneNode::getSceneNodeFromUID0x273021` | ISceneNode | cited: retail_npc.cpp:124 std::runtime_error | - | notReached 1 |
| `RetailRocketObjectHost::attachToWeaponNode` (retail_rocket_object.h:33) | frame | With that node: node vt+0x6c addChild(rocket scene), the sce | (virtual vt+0x6c) | no callee named | - | notReached 1 |
| `RetailRocketObjectHost::setPhysicInfoFromOwner` (retail_rocket_object.h:35) | frame | `PhysicAttributes::SetPhysicInfo` 0x31eb15; `PhysicAttributes::SetPhysicInfo0x31eb15` | PhysicAttributes | cited: retail_camera.h:141 RetailFollowCameraPhysics::ownerHeight; retail_height.h:134 RetailHeightController::setPhysicInfo | - | notReached 1 |
| `RetailRocketObjectHost::reparentToRootKeepingTransform` (retail_rocket_object.h:37) | frame | The RetailRocketHost scene / physics / sound callees (retail | ? | no callee named | - | notReached 1 |
| `RetailRocketObjectHost::setRotation` (retail_rocket_object.h:38) | frame | scene setRotation | ? | no callee named | - | notReached 1 |
| `RetailRocketObjectHost::updateAbsolutePosition` (retail_rocket_object.h:39) | frame | (no comment) | ? | no callee named | - | notReached 1 |
| `RetailRocketObjectHost::setVisible` (retail_rocket_object.h:40) | frame | (no comment) | ? | no callee named | - | notReached 1 |
| `RetailRocketObjectHost::physicsIndex` (retail_rocket_object.h:41) | frame | `PhysicAttributes::getIndex` | PhysicAttributes | callee not cited natively (class port: retail_actor_physics.h / retail_height.h (RetailPhysicAttributes paths)) | - | notReached 1 |
| `RetailRocketObjectHost::setIsOnGround` (retail_rocket_object.h:42) | frame | `PhysicAttributes::SetIsOnGround` 0x319889 | PhysicAttributes | cited: retail_camera.h:145 RetailFollowCameraPhysics::setIsOnGround | - | notReached 1 |
| `RetailRocketObjectHost::groundHeight` (retail_rocket_object.h:43) | frame | `PhysicAttributes::GetHeight` 0x31ff49 | PhysicAttributes | cited: retail_camera.h:143 RetailFollowCameraPhysics::ownerHeight; retail_npc.cpp:676 actor | - | notReached 1 |
| `RetailRocketObjectHost::rocketBodyData` (retail_rocket_object.h:44) | frame | new PhysicsBodyData(this, FindAMesh) | ? | no callee named | - | notReached 1 |
| `RetailRocketObjectHost::ownerRocketLaunched` (retail_rocket_object.h:45) | frame | `Character::onRocketLaunched` 0x2f1d79 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | - | notReached 1 |
| `RetailRocketHost::rocketObject` (retail_weapon_effects.h:103) | frame | this Rocket as LevelObject | Rocket | no callee named (class port: retail_weapon_effects.h RetailRocket) | - | real 1 |
| `RetailRocketHost::rocketPosition` (retail_weapon_effects.h:104) | frame | `LevelObject::GetPosition` 0x31684d; `LevelObject::GetPosition0x31684d` | LevelObject | cited: retail_actor_floor.h:11 RetailActorFloorState::retailActorCachedPosition; retail_level_object.cpp:136 std::runtime_error | - | real 1 |
| `RetailRocketHost::rocketSetPosition` (retail_weapon_effects.h:105) | frame | `LevelObject::SetPosition` 0x316861 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | - | recorded 1 |
| `RetailRocketHost::rocketRight` (retail_weapon_effects.h:106) | frame | `LevelObject::GetRight` 0x317855; `LevelObject::GetRight0x317855` | LevelObject | cited: retail_level_object.cpp:147 std::runtime_error; retail_level_object.h:118 RetailLevelObject::getRight | - | real 1 |
| `RetailRocketHost::rocketFlags4` (retail_weapon_effects.h:107) | frame | LevelObject+4 | LevelObject | no callee named (class port: retail_level_object.h RetailLevelObject) | - | real 1 |
| `RetailRocketHost::reparentToRootKeepingTransform` (retail_weapon_effects.h:110) | frame | sceneNode (+16): absolute transformation copy, root addChild | ? | no callee named | - | recorded 1 |
| `RetailRocketHost::setRotation` (retail_weapon_effects.h:111) | frame | sceneNode setRotation | ? | no callee named | - | recorded 1 |
| `RetailRocketHost::updateAbsolutePosition` (retail_weapon_effects.h:112) | frame | (no comment) | ? | no callee named | - | recorded 1 |
| `RetailRocketHost::setVisible` (retail_weapon_effects.h:113) | frame | (no comment) | ? | no callee named | - | recorded 1 |
| `RetailRocketHost::copyOwnerPhysicInfo` (retail_weapon_effects.h:115) | frame | PhysicAttributes (+24). SetPhysicInfo(*owner->+24->info, 0) | PhysicAttributes | no callee named (class port: retail_actor_physics.h / retail_height.h (RetailPhysicAttributes paths)) | - | recorded 1 |
| `RetailRocketHost::physicsIndex` (retail_weapon_effects.h:116) | frame | `PhysicAttributes::getIndex` | PhysicAttributes | callee not cited natively (class port: retail_actor_physics.h / retail_height.h (RetailPhysicAttributes paths)) | - | real 1 |
| `RetailRocketHost::setIsOnGround` (retail_weapon_effects.h:117) | frame | `PhysicAttributes::SetIsOnGround` 0x319889 | PhysicAttributes | cited: retail_camera.h:145 RetailFollowCameraPhysics::setIsOnGround | - | recorded 1 |
| `RetailRocketHost::groundHeight` (retail_weapon_effects.h:118) | frame | `PhysicAttributes::GetHeight` 0x31ff49; `PhysicAttributes::GetHeight0x31ff49` | PhysicAttributes | cited: retail_camera.h:143 RetailFollowCameraPhysics::ownerHeight; retail_npc.cpp:676 actor | - | recorded 1 |
| `RetailRocketHost::rocketBodyData` (retail_weapon_effects.h:121) | frame | `GS3DStuff::FindAMesh` 0x2dc175 | GS3DStuff | cited: retail_visibility.cpp:826 findAMesh | - | recorded 1 |
| `RetailRocketHost::gomAdd` (retail_weapon_effects.h:122) | frame | `GameObjectManager::Add` 0x31502d | GameObjectManager | callee not cited natively (class port: retail_game_object_manager.h RetailGameObjectManager) | - | recorded 1 |
| `RetailRocketHost::ownerRocketLaunched` (retail_weapon_effects.h:123) | frame | `Character::onRocketLaunched` 0x2f1d79 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | - | recorded 1 |

### K17 NPC / Character host (NpcHost, AiBoundNpcHost, CharacterHost, NPC path) (40 methods; load 4, teardown 4)

Files: `port/world_host_npc.h`, `port/world_host_npc.cpp`. Depends on: K01.

Production: `RetailWorldNpcHost` (OG-194), passed by the application as both `RetailWorldSessionOwners::characterHost` and `npcHost` over `RetailWorldSessionNpcView` (`RetailHud::minimap()` since OG-239) and `RetailWorldNpcParts` (K21, K19, K20, K29, K12, K13 = the session's `achievements()` when the session composes it); see NPC.md "OG-194".

OG-243 / OG-245 (teardown and per-object view coherence):
* `aiBinding` delegates to the K21 owner, `RetailWorldNpcParts::ai` = `RetailWorldAi::npcView`, the one owner of the per-NPC / per-Vehicle AI views. The host's own per-NPC map (which also held a duplicate `RetailAiNpcBinding`) is gone. The host's combat / random-position records use the same `RetailObjectViews` (retail_object_views.h). Both are keyed by the NPC's address and its shared-ownership identity: a dead NPC's view or record is retired (kept, never handed out again) when another NPC takes its address, and the lookup still answers during the NPC's own D2 (NPC::clean -> removeAI).
* The PhysicAttributes owner identity moved from a host record into the NPC (`RetailNpc::physicsIdentity` / `physicsOwner`, as `RetailPlayerObject`'s `owners.owner`). It lives in a base declared before `RetailCharacter`, so it outlives the PhysicAttributes that ~LevelObject deletes (0x31733e..0x31734c). That removes the use-after-free when the host is destroyed first and the stale identity of a reused address. `RetailWorldNpcHost::physicsOwner` is removed.
* `Character::updateAnimation` 0x2f3489: a NULL +168 root returns true (0x2f349a -> 0x2f3748). The scene node +16 is dereferenced only on the velocity path (vt+0x38 at 0x2f35de, after 0x2f357a / 0x2f3584 / 0x2f359a / 0x2f35b4).
* NPC D2 0x2fdb79 -> `removeAndDestroy` of its createWeapon 0x33172d Weapon is the unlinked Remove 0x314b28 (no list or neighbour write; see retail_game_object_list.h). It is legal inside GameObjectManager::Clear 0x314fa0 and the embedded list destruction. A rejection on that path (an unknown Weapon, a NULL s_gom, a linked removal through a clearing list) is reported by `retailTeardownAbort` (stderr message, then abort), never thrown out of ~RetailNpc. The session runs Clear at GS3DStuff::unload's position (call 0x2de958, after AIManager::clean), and the world loader runs it before it releases the manager.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailAiBoundNpcHost::aiBinding` (retail_ai.h:529) | frame | The controller-facing binding of an NPC (owned by the world) | NPC | world_host_ai.h RetailWorldAi::npcView (the K21 owner of the per-NPC RetailAiNpcBinding, OG-245) | RetailWorldNpcHost:real (OG-194, OG-245) | - |
| `RetailAiBoundNpcHost::combat` (retail_ai.h:531) | frame | The NPC's combat context (its RetailNpcCombatBinding and the | NPC | world_host_npc.h RetailWorldNpcHost (owns the RetailNpcCombatBinding per NPC over the K19 hosts, retired with the AI views' rule, OG-245) | RetailWorldNpcHost:real (OG-194) | - |
| `RetailCharacterHost::player` (retail_character.h:68) | frame | `PlayerTest::GetPlayer` 0x300dc9; `PlayerTest::GetPlayer0x300dc9` | PlayerTest | the session's GS3DStuff::playerTest (RetailWorldNpcSession::player) | RetailWorldNpcHost:real (OG-194) | notReached 1; real 1; recorded 2 |
| `RetailCharacterHost::inCinematic` (retail_character.h:70) | load | `ScriptManager::isInCinematic` 0x33d04d; `Character::setAnimation` 0x2f1d91; `ScriptManager::isInCinematic0x33d04d` | ScriptManager | retail_session.h RetailSessionHost::inCinematic | RetailWorldNpcHost:real (OG-194) | real 3; recorded 1 |
| `RetailCharacterHost::activateLockBillboard` (retail_character.h:76) | frame | `CustomBillboardSceneNode::activateAnimation` | ISceneNode | retail_lock.h RetailLockInstance::activateBillboardAnimation | RetailWorldNpcHost:real (OG-194) | notReached 2; recorded 2 |
| `RetailCharacterHost::raiseNpcEvent` (retail_character.h:80) | frame | `EventManager::raise` 0x35494d; `EventManager::raise0x35494d` | EventManager | retail_events.h RetailEventManager::raise (RetailAiEvent 16) | RetailWorldNpcHost:real (OG-194) | notReached 2; recorded 2 |
| `RetailCharacterHost::raisePlayerEvent` (retail_character.h:81) | frame | (no comment) | ? | retail_events.h RetailEventManager::raise (RetailAiEvent 22) | RetailWorldNpcHost:real (OG-194) | notReached 2; recorded 2 |
| `RetailCharacterHost::showBloodPuddle` (retail_character.h:88) | frame | `Character::showBloodPuddle` 0x2f2cd9; `Character::showBloodPuddle0x2f2cd9` | Character | ported: world_host_npc.cpp (0x2f2cd9; blood on: the nested addChild 0x2f2d1c (OG-244) and setVisible, then getAnimators stops: K01 CGameFactory animator) | RetailWorldNpcHost:real (OG-194; blocker with blood on) | notReached 2; recorded 2 |
| `RetailCharacterHost::reloadRocket` (retail_character.h:89) | frame | `Weapon::reloadRocket` 0x330581; `Weapon::reloadRocket0x330581` | Weapon | retail_weapon_manager.h RetailWeaponState::reloadRocket | RetailWorldNpcHost:real (OG-194) | notReached 2; real 1; recorded 1 |
| `RetailNpcHost::detect` (retail_npc.h:79) | frame | `NPC::_detect` 0x2ff181; `NPC::_detect0x2ff181` | NPC | retail_ai.h RetailAiBoundNpcHost::detect (retailNpcDetect) | RetailWorldNpcHost:real (OG-194, K21 RetailAiDetectHost part) | notReached 1; recorded 1 |
| `RetailNpcHost::attackTarget` (retail_npc.h:80) | frame | `NPC::attackTarget` 0x2fe339 | NPC | retail_ai.h RetailAiBoundNpcHost::attackTarget (retailNpcAttackTarget) | RetailWorldNpcHost:real (OG-194) | notReached 1; recorded 1 |
| `RetailNpcHost::attackCurrentTarget` (retail_npc.h:81) | frame | `NPC::attackTarget` 0x2ff5d1 | NPC | retail_ai.h RetailAiBoundNpcHost::attackCurrentTarget (retailNpcAttackCurrentTarget) | RetailWorldNpcHost:real (OG-194, K19 combat hosts) | notReached 1; recorded 1 |
| `RetailNpcHost::triggerCombatSFX` (retail_npc.h:82) | frame | `NPC::triggerCombatSFX` 0x2fe615 | NPC | retail_ai.h RetailAiBoundNpcHost::triggerCombatSFX (retailNpcTriggerCombatSFX) | RetailWorldNpcHost:real (OG-194, K21 RetailAiCombatSfxHost part) | notReached 1; recorded 1 |
| `RetailNpcHost::removeAI` (retail_npc.h:83) | teardown | `AIManager::removeAI` 0x3407e5; `AIManager::removeAI0x3407e5` | AIManager | retail_ai.h RetailAiBoundNpcHost::removeAI (RetailAiManager::removeAI) | RetailWorldNpcHost:real (OG-194, K21 RetailAiManager) | recorded 1; teardown 1 |
| `RetailNpcHost::isTargetInRange` (retail_npc.h:85) | frame | `Character::isTargetInRange` 0x2f3d41 | Character | retail_ai.h RetailAiBoundNpcHost::isTargetInRange (retailCharacterIsTargetInRange) | RetailWorldNpcHost:real (OG-194) | notReached 1; recorded(out-of-class) 1 |
| `RetailNpcHost::updateAnimation` (retail_npc.h:86) | frame | `Character::updateAnimation` 0x2f3489 | Character | ported: world_host_npc.h retailCharacterUpdateAnimation (0x2f3489 over RetailActorAnimationBinding::advance; NULL +168 returns true at 0x2f349a, the scene node is read only on the 0x2f35de velocity path, OG-245) | RetailWorldNpcHost:real (OG-194) | notReached 1; recorded 1 |
| `RetailNpcHost::switchAnimation` (retail_npc.h:87) | frame | `Character::switchAnimation` 0x2f6af1 | Character | retail_ai.h RetailAiBoundNpcHost::switchAnimation (retailCharacterSwitchAnimation) | RetailWorldNpcHost:real (OG-194) | notReached 1; recorded 1 |
| `RetailNpcHost::goToCombatIdle` (retail_npc.h:88) | frame | `Character::goToCombatIdle` 0x2f2581 | Character | retail_ai.h RetailAiBoundNpcHost::goToCombatIdle (retailCharacterGoToCombatIdle) | RetailWorldNpcHost:real (OG-194) | notReached 1; recorded 1 |
| `RetailNpcHost::updateSceneNode` (retail_npc.h:90) | frame | `NPC::UpdateSceneNode` 0x2fd801; `Character::updatePosition` 0x2f42cd; `NPC::UpdateSceneNode0x2fd801` | NPC | retail_actor_target.h updateRetailNpcSceneNode | RetailWorldNpcHost:real (OG-194) | notReached 1; recorded 1 |
| `RetailNpcHost::enterVehicle` (retail_npc.h:91) | frame | `Character::enterVehicle` 0x2f50c9 | Character | K20 dependency: world_host_npc.h RetailNpcSeatPart::enterVehicle | RetailWorldNpcHost:real (OG-194, K20 part) | notReached 1; recorded 1 |
| `RetailNpcHost::getOutOfVehicle` (retail_npc.h:92) | frame | `Character::getOutOfVehicle` 0x2f4ead | Character | K20 dependency: world_host_npc.h RetailNpcSeatPart::getOutOfVehicle | RetailWorldNpcHost:real (OG-194, K20 part) | notReached 1; recorded 1 |
| `RetailNpcHost::die` (retail_npc.h:95) | frame | `NPC::die` 0x2ff01d; `NPC::die0x2ff01d`; `Character::die` 0x2f2d95 | NPC | retail_ai.h RetailAiBoundNpcHost::die (retailNpcDie) | RetailWorldNpcHost:real (OG-194) | notReached 1; recorded 1 |
| `RetailNpcHost::initPhysic` (retail_npc.h:98) | frame | `Character::initPhysic` 0x2f4465; `Character::initPhysic0x2f4465` | Character | ported: world_host_npc.cpp (0x2f4465: PhysicAttributes(1, 0) over the NPC's own RetailNpc::physicsIdentity (OG-245), RetailActorPhysics::initializeLive; vehicle SetPhysicInfo is the K20 part) | RetailWorldNpcHost:real (OG-194) | notReached 1; recorded 1 |
| `RetailNpcHost::animationScene` (retail_npc.h:105) | load | `NPC::setupSceneNode` 0x2fd8bd; `Character::bindAnimation` 0x2f23fd; `GS3DStuff::SetColor` 0x2ded05 | NPC | retail_actor_animation_host.h RetailActorAnimationHost over the session factory construction | RetailWorldNpcHost:real (OG-194) | real(out-of-class) 1; recorded 1 |
| `RetailNpcHost::setMaterialType` (retail_npc.h:107) | teardown | `GS3DStuff::SetMaterialType` 0x2dc0a5 | GS3DStuff | ported: retail_actor_material.cpp `setRetailActorMaterialType` (0x2dc0a5; OG-234: the material's own SMaterial +4 and the +0x155 / +0x174 pass cache) | RetailWorldNpcHost:real (OG-194, OG-234) | recorded 1; teardown 1 |
| `RetailNpcHost::setAlpha` (retail_npc.h:108) | teardown | `GS3DStuff::SetAlpha` 0x2df34d | GS3DStuff | retail_actor_material.h setRetailActorAlpha | RetailWorldNpcHost:real (OG-194) | recorded 1; teardown 1 |
| `RetailNpcHost::forceDespawn` (retail_npc.h:109) | frame | `GS3DStuff::forceDespawn` 0x2db721 | GS3DStuff | ported: world_host_npc.h retailGameObjectDespawn (GameObjectManager::despawn 0x316579) | RetailWorldNpcHost:real (OG-194) | notReached 1; recorded 1 |
| `RetailNpcHost::displayOnMinimap` (retail_npc.h:111) | frame | `ScriptManager::displayOnMinimap` 0x33e975 | ScriptManager | retail_minimap.h retailDisplayOnMinimap | RetailWorldNpcHost:real (OG-194) | notReached 1; recorded 1 |
| `RetailNpcHost::taggedKilled` (retail_npc.h:112) | frame | `ScriptManager::taggedKilled` 0x33cfed | ScriptManager | K29 dependency: world_host_npc.h RetailNpcScriptPart::taggedKilled | RetailWorldNpcHost:real (OG-194, K29 part) | notReached 1; recorded 1 |
| `RetailNpcHost::createWeapon` (retail_npc.h:114) | load | `WeaponManager::createWeapon` 0x33172d; `WeaponManager::createWeapon0x33172d` | WeaponManager | retail_weapon_manager.h RetailWeaponManager::createWeapon (the session's, step 9) | RetailWorldNpcHost:real (OG-194) | recorded 1; recorded(out-of-class) 1 |
| `RetailNpcHost::removeAndDestroy` (retail_npc.h:115) | teardown | s_gom vt+0xc RemoveAndDestroy | (virtual vt+0xc) | retail_game_object_list.h RetailGameObjectManagerLists::removeAndDestroy (the unlinked Remove 0x314b28 of the createWeapon Weapon, also inside Clear 0x314fa0, OG-243) | RetailWorldNpcHost:real (OG-194) | recorded 1; teardown 1 |
| `RetailNpcHost::weaponCategory` (retail_npc.h:116) | load | s_type[weapon->getObjectType()] | Weapon | LevelObject::s_type (RetailLevelObjectTables::category) of the Weapon object | RetailWorldNpcHost:real (OG-194) | real 2 |
| `RetailNpcHost::randomPosition` (retail_npc.h:121) | frame | `PhysicAttributes::GetNextRandomPos` 0x31cf75; `PhysicAttributes::GetNextRandomPos0x31cf75` | PhysicAttributes | world_host_npc.h RetailWorldNpcRandomPosition (retail_random_position.h RetailRandomPosition) | RetailWorldNpcHost:real (OG-194) | notReached 1; real 1 |
| `RetailNpcHost::targetSpeed` (retail_npc.h:122) | frame | LevelObject vt+0x58 GetSpeed | LevelObject | world_host_npc.h retailLevelObjectGetSpeed (0x2f1431 / 0x307ba5 / PlayerTest 0x2f1449) | RetailWorldNpcHost:real (OG-194) | notReached 1; recorded(out-of-class) 1 |
| `RetailNpcHost::targetVehicleHasDriver` (retail_npc.h:123) | frame | category 3: Vehicle+696 != NULL | Vehicle | retail_vehicle.h RetailVehicle::driverObject | RetailWorldNpcHost:real (OG-194) | notReached 1; real(out-of-class) 1 |
| `RetailNpcRandomPosition::getNextRandomPos` (retail_npc_path.h:59) | frame | (no comment) | ? | retail_random_position.h RetailRandomPosition::next | RetailWorldNpcRandomPosition:real (OG-194) | real(out-of-class) 1; recorded 1 |
| `RetailNpcPathHost::physicAttributes` (retail_npc_path.h:68) | frame | `?` 0x2fe058; `?` 0x2fe070 | PhysicAttributes | native: retail_npc.cpp RetailNpc::PathHost (RetailNpcHost::randomPosition) | RetailNpc::PathHost:real (OG-194 report) | real 1 |
| `RetailNpcPathHost::getPosition` (retail_npc_path.h:69) | frame | (no comment) | ? | native: retail_npc.cpp RetailNpc::PathHost (NPC vt+0x30) | RetailNpc::PathHost:real (OG-194 report) | real 1 |
| `RetailNpcPathHost::goToLocation` (retail_npc_path.h:70) | frame | (no comment) | ? | native: retail_npc.cpp RetailNpc::PathHost (RetailNpc::goToLocation) | RetailNpc::PathHost:real (OG-194 report) | real 1 |
| `RetailNpcPathHost::goToIdle` (retail_npc_path.h:71) | frame | (no comment) | ? | native: retail_npc.cpp RetailNpc::PathHost (Character::goToIdle) | RetailNpc::PathHost:real (OG-194 report) | real 1 |

### K18 Character combat host (RetailCharacterCombatHost) (32 methods; load 0, teardown 0)

Files: `port/world_host_npc_combat.cpp`. Depends on: K17.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailCharacterCombatHost::combatRand48` (retail_character.h:440) | frame | lrand48 | ? | no callee named | RetailWorldCharacterCombat:real (OG-206) | mixed 1 |
| `RetailCharacterCombatHost::combatRealTime` (retail_character.h:443) | frame | device->getTimer()->getRealTime() | ? | no callee named | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::objectCategory` (retail_character.h:445) | frame | ---- Other objects (each a LevelObject identity). s_type[obj | LevelObject | no callee named (class port: retail_level_object.h RetailLevelObject) | RetailWorldCharacterCombat:real (OG-206) | real 1 |
| `RetailCharacterCombatHost::objectPosition` (retail_character.h:446) | frame | vt+0x30 | (virtual vt+0x30) | no callee named | RetailWorldCharacterCombat:real (OG-206) | real 1 |
| `RetailCharacterCombatHost::objectAnimation` (retail_character.h:447) | frame | Character+124 | Character | no callee named (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldCharacterCombat:real (OG-206) | real 1 |
| `RetailCharacterCombatHost::objectIsDead` (retail_character.h:448) | frame | vt+0x54 | (virtual vt+0x54) | no callee named | RetailWorldCharacterCombat:real (OG-206) | real 1 |
| `RetailCharacterCombatHost::objectFlags4` (retail_character.h:449) | frame | LevelObject+4 | LevelObject | no callee named (class port: retail_level_object.h RetailLevelObject) | RetailWorldCharacterCombat:real (OG-206) | real 1 |
| `RetailCharacterCombatHost::objectFaction` (retail_character.h:450) | frame | NPC+424 | NPC | no callee named (class port: retail_npc.h RetailNpc) | RetailWorldCharacterCombat:real (OG-206) | real 1 |
| `RetailCharacterCombatHost::objectPunched` (retail_character.h:451) | frame | `Character::punched` 0x2f6c45; `Character::punched0x2f6c45` | Character | cited: retail_character.h:170 RetailCharacter::punched | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::objectApplyDamage` (retail_character.h:453) | frame | vt+0x84 | (virtual vt+0x84) | no callee named | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::objectShooted` (retail_character.h:455) | frame | vt+0x9c | (virtual vt+0x9c) | no callee named | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::castRay` (retail_character.h:457) | frame | `LevelObject::CastRay` 0x3179d5; `LevelObject::CastRay0x3179d5` | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailWorldCharacterCombat:throws (OG-206: LevelObject::CastRay 0x3179d5 unowned; IntersectSegmentWithHeightMap 0x31da29) | recorded 1 |
| `RetailCharacterCombatHost::playerObject` (retail_character.h:460) | frame | `PlayerTest::GetPlayer` 0x300dc9; `PlayerTest::GetPlayer0x300dc9` | PlayerTest | cited: retail_weapon_manager.h:290 RetailWeaponShopEntry::~RetailWeaponManagerHost | RetailWorldCharacterCombat:real (OG-206) | real 1 |
| `RetailCharacterCombatHost::playerVehicle` (retail_character.h:461) | frame | GetPlayer()->getVehicle() (vt+0xbc) | (virtual vt+0xbc) | no callee named | RetailWorldCharacterCombat:real (OG-206) | mixed 1 |
| `RetailCharacterCombatHost::playerUnknown372` (retail_character.h:462) | frame | PlayerTest+372 | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailWorldCharacterCombat:real (OG-206) | real 1 |
| `RetailCharacterCombatHost::playerFlags240` (retail_character.h:463) | frame | PlayerTest+240 | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailWorldCharacterCombat:real (OG-206) | real 1 |
| `RetailCharacterCombatHost::playerClearHitByCar` (retail_character.h:464) | frame | lastHitVehicle = 0; unknown384[0] = 0 | LevelObject | no callee named (class port: retail_level_object.h RetailLevelObject) | RetailWorldCharacterCombat:throws (OG-206: the Player Character +196 store has no owner, OG-197 / K04) | recorded 1 |
| `RetailCharacterCombatHost::isFactionFriendly` (retail_character.h:465) | frame | `Factions::isFactionFriendly` 0x2fc009; `Factions::isFactionFriendly0x2fc009` | PlayerTest | cited: retail_factions.h:8 ?; retail_factions.h:26 RetailFactions::isFactionFriendly | RetailWorldCharacterCombat:real (OG-206) | real 1 |
| `RetailCharacterCombatHost::cameraPosition` (retail_character.h:466) | frame | `CameraManager::getPosition` 0x331ff1; `CameraManager::getPosition0x331ff1` | CameraManager | cited: retail_camera.h:323 RetailCameraManager::position | RetailWorldCharacterCombat:real (OG-206) | real 1 |
| `RetailCharacterCombatHost::cameraLookAt` (retail_character.h:467) | frame | `CameraManager::getLookAt` 0x332001; `CameraManager::getLookAt0x332001` | CameraManager | cited: retail_camera.h:324 RetailCameraManager::lookAt | RetailWorldCharacterCombat:real (OG-206) | real 1 |
| `RetailCharacterCombatHost::controlUnlock` (retail_character.h:469) | frame | `ControlManager::unlock` | CControlManager | cited: retail_controls.cpp:994 RetailControlManager::unlock | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::addNpcAi` (retail_character.h:470) | frame | `AIManager::addAI` 0x340455 | AIManager | cited: retail_ai.h:343 RetailAiManager::addAI | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::addVehicleAi` (retail_character.h:471) | frame | `AIManager::addAI` 0x340305 | AIManager | cited: retail_ai.h:344 RetailAiManager::addAI | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::raiseNpcEvent` (retail_character.h:472) | frame | EvNPC (16) | EventManager | no callee named (class port: retail_events.h RetailEventManager) | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::raiseNpcDespawn` (retail_character.h:473) | frame | EvNPCDespawn (18) | EventManager | no callee named (class port: retail_events.h RetailEventManager) | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::grabBloodSplash` (retail_character.h:475) | frame | `SceneNodeManager::grab` 0x322389 | ISceneNode | cited: retail_level_object_kinds.cpp:284 world; retail_scene_pool.cpp:203 RetailScenePoolManager::grab | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::setMaterialFlag` (retail_character.h:476) | frame | `GS3DStuff::SetMaterialFlag` 0x2dc0ed | GS3DStuff | cited: retail_player_object.cpp:616 setRetailActorMaterialFlag | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::addToRoot` (retail_character.h:477) | frame | root scene node addChild | ? | no callee named | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::setNodeVisible` (retail_character.h:478) | frame | (no comment) | ? | no callee named | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::setNodePosition` (retail_character.h:479) | frame | (no comment) | ? | no callee named | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::updateNodeAbsolutePosition` (retail_character.h:480) | frame | (no comment) | ? | no callee named | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |
| `RetailCharacterCombatHost::restartBloodSplashTimeline` (retail_character.h:484) | frame | The first animator's getTimelineCtrl(); when present: setLoo | ? | no callee named | RetailWorldCharacterCombat:real (OG-206) | recorded 1 |

### K19 NPC combat bindings (RetailNpcCombatHost, RetailNpcCombatBindingHost) (22 methods; load 0, teardown 0)

Files: `port/world_host_npc_combat_binding.h`, `port/world_host_npc_combat_binding.cpp`. Depends on: K18.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailNpcCombatHost::attackableTarget` (retail_npc.h:361) | frame | `GameObjectManager::getAttackableTarget` 0x3160d9; `GameObjectManager::getAttackableTarget0x3160d9` | GameObjectManager | callee not cited natively (class port: retail_game_object_manager.h RetailGameObjectManager) | RetailWorldNpcCombat:real (OG-207: getAttackableTarget 0x3160d9 ported; isVisibleOnScreen 0x31696d throws for the Player) | recorded 1 |
| `RetailNpcCombatHost::handRemoveAll` (retail_npc.h:362) | frame | `ISceneNode::removeAll` 0x273b4d | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldNpcCombat:real (OG-207) | recorded 1 |
| `RetailNpcCombatHost::handAddChild` (retail_npc.h:363) | frame | `ISceneNode::addChild` 0x273479 | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldNpcCombat:real (OG-207) | recorded 1 |
| `RetailNpcCombatHost::unarmedRange` (retail_npc.h:365) | frame | `WeaponManager::getWeaponInList` 0x3314d5; `WeaponManager::getWeaponInList0x3314d5` | WeaponManager | cited: retail_weapon_manager.h:332 RetailWeaponManager::getWeaponInList | RetailWorldNpcCombat:real (OG-207) | real 1 |
| `RetailNpcCombatHost::objectHealth` (retail_npc.h:366) | frame | vt+0x50 getHealth | (virtual vt+0x50) | no callee named | RetailWorldNpcCombat:real (OG-207) | real 1 |
| `RetailNpcCombatHost::objectVehicle` (retail_npc.h:367) | frame | `Character::getVehicle` 0x2f1459 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldNpcCombat:real (OG-207) | real 1 |
| `RetailNpcCombatHost::objectMovementFlags` (retail_npc.h:368) | frame | Character+236 | Character | no callee named (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldNpcCombat:real (OG-207) | real 1 |
| `RetailNpcCombatHost::vehicleDriver` (retail_npc.h:369) | frame | `Vehicle::getDriver` | Vehicle | cited: retail_player.cpp:275 require | RetailWorldNpcCombat:real (OG-207) | real 1 |
| `RetailNpcCombatHost::raiseNpcDeath` (retail_npc.h:370) | frame | EvNPCDeath (17) | EventManager | no callee named (class port: retail_events.h RetailEventManager) | RetailWorldNpcCombat:real (OG-207) | recorded 1 |
| `RetailNpcCombatHost::dropItem` (retail_npc.h:371) | frame | `Item::drop` 0x2fc851; `Item::drop0x2fc851` | Item | callee not cited natively (class port: retail_level_object_kinds.h RetailItem) | RetailWorldNpcCombat:real (OG-207 review: Item::drop 0x2fc851 ported; RetailItem::storeAmount +104) | recorded 1 |
| `RetailNpcCombatHost::playerUnknown417` (retail_npc.h:373) | frame | `NPC::_arrest` 0x2fd6c1; `NPC::_arrest0x2fd6c1`; `PlayerTest::GetPlayer` 0x300dc9 | NPC | cited: retail_npc.h:320 LoadedWords::?; retail_npc.h:389 RetailNpcCombatContext::retailNpcArrest | RetailWorldNpcCombat:real (OG-207) | real 1 |
| `RetailNpcCombatHost::setPlayerUnknown424` (retail_npc.h:374) | frame | (no comment) | ? | no callee named | RetailWorldNpcCombat:real (OG-207) | real 1 |
| `RetailNpcCombatHost::playerClearTarget` (retail_npc.h:375) | frame | `PlayerTest::_SetTarget` 0x301261; `PlayerTest::_SetTarget0x301261` | PlayerTest | cited: retail_player_object.cpp:600 RetailPlayerObject::setPlayerTarget; retail_player_object.h:189 RetailPlayerObject::setPlayerTarget | RetailWorldNpcCombat:real (OG-207) | recorded 1 |
| `RetailNpcCombatBindingHost::combatWeapon` (retail_npc.h:403) | frame | The combat view of a GOM-owned Weapon object (its scene node | Weapon | no callee named (class port: retail_weapon_manager.h RetailWeaponState / RetailWeaponObject) | RetailWorldNpcCombatBindings:real (OG-207) | - |
| `RetailNpcCombatBindingHost::combatVehicleOf` (retail_npc.h:405) | frame | `NPC::goToVehicle` 0x2fe169 | NPC | cited: retail_npc.h:175 RetailNpc::npcCategory428 | RetailWorldNpcCombatBindings:real (OG-207) | - |
| `RetailNpcCombatBindingHost::seatVehicle` (retail_npc.h:407) | frame | Character+188 as switchMoveAnimation's seat completion reach | Character | no callee named (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldNpcCombatBindings:real (OG-207) | - |
| `RetailNpcCombatBindingHost::hijacked` (retail_npc.h:409) | frame | `Character::hijacked` 0x2f64b9 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldNpcCombatBindings:throws (OG-207: Character::hijacked 0x2f64b9 unported) | - |
| `RetailNpcCombatBindingHost::positionInVehicle` (retail_npc.h:410) | frame | `Character::positionInVehicle` 0x2f4a79 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldNpcCombatBindings:throws (OG-207: Character::positionInVehicle 0x2f4a79 unported) | - |
| `RetailNpcCombatBindingHost::exitVehicle` (retail_npc.h:411) | frame | `Character::exitVehicle` 0x2f6001 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldNpcCombatBindings:throws (OG-207: Character::exitVehicle 0x2f6001 unported) | - |
| `RetailNpcCombatBindingHost::getInVehicle` (retail_npc.h:412) | frame | `Character::getInVehicle` 0x2f390d | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldNpcCombatBindings:throws (OG-207: Character::getInVehicle 0x2f390d unported) | - |
| `RetailNpcCombatBindingHost::closeVehicleDoorFromInside` (retail_npc.h:413) | frame | `Character::closeVehicleDoorFromInside` 0x2f1921 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldNpcCombatBindings:throws (OG-207: Character::closeVehicleDoorFromInside 0x2f1921 unported) | - |
| `RetailNpcCombatBindingHost::throwOutDriver` (retail_npc.h:414) | frame | `Character::throwOutDriver` 0x2f4cf9 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldNpcCombatBindings:throws (OG-207: Character::throwOutDriver 0x2f4cf9 unported) | - |

### K20 NPC / combat vehicle seats (RetailNpcVehicle, RetailCharacterVehicle, RetailCombatSeatVehicle) (31 methods; load 0, teardown 0)

Files: `port/world_host_npc_vehicle.cpp`. Depends on: K17, K09.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailCharacterVehicle::setDriver` (retail_character.h:52) | frame | `Vehicle::setDriver` 0x308e49; `Vehicle::setDriver0x308e49` | Vehicle | cited: retail_player.h:42 ? | - | recorded 2 |
| `RetailCharacterVehicle::isLowVehicle` (retail_character.h:53) | frame | `Vehicle::isLowVehicle` 0x308ef1; `Vehicle::isLowVehicle0x308ef1` | Vehicle | cited: retail_player.cpp:11 retailVehicleSeatedAnimation; retail_player.h:51 RetailPlayerVehicleFields::retailVehicleIsLow | - | real 1; recorded 1 |
| `RetailCharacterVehicle::seatedAnimation` (retail_character.h:54) | frame | `Vehicle::getSeatedAnimation` 0x308f1d; `Vehicle::getSeatedAnimation0x308f1d` | Vehicle | cited: retail_player.cpp:14 retailVehicleSeatedAnimation; retail_player.h:52 RetailPlayerVehicleFields::retailVehicleIsLow | - | real 1; recorded 1 |
| `RetailCharacterVehicle::getPosition` (retail_character.h:55) | frame | vehicle vt+0x30 GetPosition | (virtual vt+0x30) | no callee named | - | recorded 2 |
| `RetailCharacterVehicle::getRight` (retail_character.h:56) | frame | vehicle vt+0x38 GetRight | (virtual vt+0x38) | no callee named | - | real 1; recorded 1 |
| `RetailCharacterVehicle::getFront` (retail_character.h:57) | frame | vehicle vt+0x3c GetFront | (virtual vt+0x3c) | no callee named | - | real 1; recorded 1 |
| `RetailCharacterVehicle::absoluteTransformation` (retail_character.h:58) | frame | sceneNode(+16) vt+0x38 | (virtual vt+0x38) | no callee named | - | real 1; recorded 1 |
| `RetailCharacterVehicle::leftDoorAbsolutePosition` (retail_character.h:59) | frame | leftDoor(+316) vt+0xb8 | (virtual vt+0xb8) | no callee named | - | real 1; recorded 1 |
| `RetailCombatSeatVehicle::seatedAnimation` (retail_character.h:372) | frame | `Vehicle::getSeatedAnimation` 0x308f1d; `Vehicle::getSeatedAnimation0x308f1d` | Vehicle | cited: retail_player.cpp:14 retailVehicleSeatedAnimation; retail_player.h:52 RetailPlayerVehicleFields::retailVehicleIsLow | - | real 1 |
| `RetailCombatSeatVehicle::immobilized` (retail_character.h:373) | frame | Vehicle immobilized byte | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | real 1 |
| `RetailCombatSeatVehicle::mobilize` (retail_character.h:374) | frame | `Vehicle::mobilize` 0x30a3e5; `Vehicle::mobilize0x30a3e5` | Vehicle | cited: vulkan.cpp:3872 erase | - | recorded 1 |
| `RetailCombatSeatVehicle::driver` (retail_character.h:375) | frame | `Vehicle::getDriver` | Vehicle | cited: retail_player.cpp:275 require | - | real 1 |
| `RetailCombatSeatVehicle::named` (retail_character.h:376) | frame | LevelObject+28 != NULL (unknown28) | LevelObject | no callee named (class port: retail_level_object.h RetailLevelObject) | - | real 1 |
| `RetailCombatSeatVehicle::setFlags4Bit80` (retail_character.h:377) | frame | vehicle->unknown4 \\|= 0x80 | ? | no callee named | - | real 1 |
| `RetailCombatSeatVehicle::setAiTarget` (retail_character.h:378) | frame | Vehicle aiTarget | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | real 1 |
| `RetailCombatSeatVehicle::aiTarget` (retail_character.h:379) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailCombatSeatVehicle::flags344` (retail_character.h:380) | frame | Vehicle flags344 | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | real 1 |
| `RetailCombatSeatVehicle::copy188To776` (retail_character.h:381) | frame | unknown776 = unknown188 | ? | no callee named | - | real 1 |
| `RetailCombatSeatVehicle::object` (retail_character.h:382) | frame | the Vehicle as LevelObject | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | real 1 |
| `RetailNpcVehicle::isEnabled` (retail_npc.h:55) | frame | `LevelObject::isEnabled` 0x31683d; `LevelObject::isEnabled0x31683d` | LevelObject | cited: retail_ai.cpp:1027 RetailAiNpcBinding::isEnabled; retail_mission.h:103 RetailTravelHooks::bool | - | real 1 |
| `RetailNpcVehicle::explosionFlag` (retail_npc.h:56) | frame | Vehicle byte +421 (0x1a5) | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | real 1 |
| `RetailNpcVehicle::explosionFinished` (retail_npc.h:57) | frame | Vehicle byte +901 (0x385) | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | real 1 |
| `RetailNpcVehicle::getSpeed` (retail_npc.h:58) | frame | vehicle vt+0x58 GetSpeed | (virtual vt+0x58) | no callee named | - | recorded 1 |
| `RetailNpcVehicle::leftDoor` (retail_npc.h:59) | frame | Vehicle+316 identity | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | real 1 |
| `RetailNpcVehicle::rightDoor` (retail_npc.h:60) | frame | Vehicle+320 identity | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | real 1 |
| `RetailNpcVehicle::doorAbsolutePosition` (retail_npc.h:61) | frame | door vt+0xb8 | (virtual vt+0xb8) | no callee named | - | recorded 1 |
| `RetailNpcVehicle::nearestDoorDummy` (retail_npc.h:62) | frame | `Vehicle::getNearestDoorDummy` 0x30b22d | Vehicle | callee not cited natively (class port: retail_vehicle.h RetailVehicle) | - | recorded 1 |
| `RetailNpcVehicle::collisionRect` (retail_npc.h:65) | frame | `Vehicle::getCollisionRect` 0x30ae3d; `?` 0x2fde70 | Vehicle | callee not cited natively (class port: retail_vehicle.h RetailVehicle) | - | recorded 1 |
| `RetailNpcVehicle::wheelPosition` (retail_npc.h:66) | frame | +512 + 12*wheel | ? | no callee named | - | real 1 |
| `RetailNpcVehicle::setWheelGroundHeight` (retail_npc.h:67) | frame | +656 + 4*wheel | ? | no callee named | - | real 1 |
| `RetailNpcVehicle::levelObject` (retail_npc.h:70) | frame | The same physical Vehicle as its LevelObject base (Vehicle d | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | real 1 |

### K21 AI hosts (AiWorld, AiDetectHost, AiCombatSfxHost, AI binding hosts) (38 methods; load 0, teardown 0)

Files: `port/world_host_ai.h`, `port/world_host_ai.cpp`. Depends on: K17 (constructor dependencies).
OG-209 status: all 38 methods have a production implementation (RetailWorldAiWorld, RetailWorldAiVehicleHost,
RetailWorldAiNpcHost, RetailWorldAiCombatSfx, RetailWorldAiDetect) owned by RetailWorldAi, the AIManager owner
(AIManager::getInstance 0x2dbae9: built by the first call, cleaned by GS3DStuff::unload / tearDown) and
OG-201's RetailSpawnAiBindings (the per-object RetailAiNpcBinding / RetailAiVehicleBinding views). 30 run on
native owners; GameObjectManager::spawnNPC 0x316215, spawnNPCInVehicle 0x316331 and Vehicle::setDriver
0x308e49 are ported (world_host_ai.cpp; setDriver's +968 / +972 are RetailVehicle::setDriverRecord); the
callees of other clusters are the constructor dependencies RetailWorldAiDependencies: K17 combat /
Character::show / getOutOfVehicle, K20 the NPC seat view, K45 the Vehicle PhysicAttributes height controller, LevelObject::
canSeeLevelObject 0x317381 (K10; its PhysicAttributes::IntersectSegmentWithHeightMap 0x31da29 is unported),
K12 the combat SFX playEx, K04 vehicleObject(name); and the session's WantedLevelManager::
_processWantedLevel over its bound K32 wanted host (OG-240; an owner accessor). RetailAiCombatSfxHost::playSound
(K12) is answered by the K12 dependency. Tests: world_host_ai (468 original rows, og209_oracle.py) and
retail_world_session_assets (the world load passes step 5 over the K21 owner; spawnNPCInVehicle(48, -1) end to end over the retail catalogue, SpawnGameObject and a test K20 seat). See AI.md "OG-209".
OG-245: RetailWorldAi is the one owner of the per-NPC / per-Vehicle AI views (K17's aiBinding delegates to npcView).
The views are RetailObjectViews (retail_object_views.h), keyed by address and shared-ownership identity. A dead
object's view is retired when its address is reused, and released by clean(). The lookup answers during the
object's own D2 (an expired weak_from_this still names the same control block).

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailAiVehicleBindingHost::driverNpc` (retail_ai.h:162) | frame | Vehicle+696 (the driver Character) as the controllers' NPC;  | Vehicle | RetailVehicle::driverObject (+696) -> RetailWorldAi::npcView | RetailWorldAiVehicleHost:real native owner (world_host_ai.cpp) | throw 1; real 1 (world_host_ai_test) |
| `RetailAiVehicleBindingHost::setDriver` (retail_ai.h:163) | frame | `Vehicle::setDriver` 0x308e49; `Vehicle::setDriver0x308e49` | Vehicle | retailVehicleSetDriver (Vehicle::setDriver 0x308e49 ported): RetailVehicle::setDriver (+696) and RetailVehicle::setDriverRecord (+968 / +972) | RetailWorldAiVehicleHost:real, ported callee (world_host_ai.cpp) | throw 1; real 1 (world_host_ai_test) |
| `RetailAiVehicleBindingHost::nextRandomPos` (retail_ai.h:165) | frame | `PhysicAttributes::GetNextRandomPos` 0x31cf75 | PhysicAttributes | RetailRandomPosition (0x31cf75) over the K45 dependency RetailWorldAiVehicleAttributes::heightController | RetailWorldAiVehicleHost:real native owner (world_host_ai.cpp) | real 1; real 1 (world_host_ai_test) |
| `RetailAiWorld::player` (retail_ai.h:205) | frame | `PlayerTest::GetPlayer` 0x300dc9; `PlayerTest::GetPlayer0x300dc9` | PlayerTest | GS3DStuff::playerTest (RetailPlayerObject) | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | real 2; real 1 (world_host_ai_test) |
| `RetailAiWorld::playerFlags240` (retail_ai.h:206) | frame | PlayerTest+240 | PlayerTest | RetailPlayerObject movementState().movementFlags | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | mixed 1; real 1; real 1 (world_host_ai_test) |
| `RetailAiWorld::playerVehicle` (retail_ai.h:207) | frame | getVehicle (vt+0x1c / LevelObject vt+0xbc) | (virtual vt+0x1c) | RetailPlayerObject::getVehicle 0x301231 -> K20 RetailSpawnSeatVehicles | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | mixed 1; real 1; real 1 (world_host_ai_test) |
| `RetailAiWorld::objectPosition` (retail_ai.h:209) | frame | LevelObject vt+0x30 GetPosition of the Player or of the Play | LevelObject | RetailLevelObject::getPosition (vt+0x30) | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | mixed 1; real 1; real 1 (world_host_ai_test) |
| `RetailAiWorld::playerUnknown312` (retail_ai.h:210) | frame | PlayerTest+312 | PlayerTest | RetailPlayerScriptState::nearVehicle -> K04 RetailPlayerObjectHost::vehicleObject -> K20 seat | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | real 2; real 1 (world_host_ai_test) |
| `RetailAiWorld::playerUnknown368` (retail_ai.h:211) | frame | PlayerTest+368 | PlayerTest | RetailPlayerScriptState::moveToTarget -> K04 vehicleObject -> K20 seat | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | real 2; real 1 (world_host_ai_test) |
| `RetailAiWorld::playerUnknown372` (retail_ai.h:212) | frame | PlayerTest+372 (word != 0) | PlayerTest | RetailPlayer::carState (+372) | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | real 2; real 1 (world_host_ai_test) |
| `RetailAiWorld::wantedLevel` (retail_ai.h:213) | frame | `WantedLevelManager::getInstance` 0x2dba05 | WantedLevelManager | RetailSessionHost::wantedInstance().level (+8) | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | real 2; real 1 (world_host_ai_test) |
| `RetailAiWorld::processWantedLevel` (retail_ai.h:214) | frame | `WantedLevelManager::_processWantedLevel` 0x342e05; `WantedLevelManager::_processWantedLevel0x342e05` | WantedLevelManager | owner accessor: RetailWantedLevelManager::processWantedLevel over the session's bound K32 wanted host (OG-240; composition line) | RetailWorldAiWorld:real over a dependency (world_host_ai.cpp) | recorded 1; throw 1; real 1 (world_host_ai_test) |
| `RetailAiWorld::lrand48` (retail_ai.h:215) | frame | (no comment) | ? | RetailRandom48 (application stream) | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | mixed 1; real 1; real 1 (world_host_ai_test) |
| `RetailAiWorld::spawnNpcInVehicle` (retail_ai.h:217) | frame | `GameObjectManager::spawnNPCInVehicle` 0x316331 | GameObjectManager | retailGameObjectManagerSpawnNpcInVehicle (0x316331) / retailGameObjectManagerSpawnNpc (0x316215) ported over RetailGameObjectManager::spawnGameObject; seat: K20 RetailWorldAiSeats | RetailWorldAiWorld:real, ported callee (world_host_ai.cpp) | mixed 1; throw 1; real 1 (world_host_ai_test) |
| `RetailAiWorld::gomRemove` (retail_ai.h:218) | frame | s_gom vt+0x8 Remove | (virtual vt+0x8) | RetailGameObjectManagerLists::remove | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | recorded 1; throw 1; real 1 (world_host_ai_test) |
| `RetailAiWorld::gomAdd` (retail_ai.h:219) | frame | `GameObjectManager::Add` 0x31502d; `GameObjectManager::Add0x31502d` | GameObjectManager | RetailGameObjectManagerLists::add | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | recorded 1; throw 1; real 1 (world_host_ai_test) |
| `RetailAiWorld::invalidAiType` (retail_ai.h:221) | frame | `AIManager::addAI` | AIManager | printf (the original format string) | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | recorded 1; throw 1; real 1 (world_host_ai_test) |
| `RetailAiWorld::npc` (retail_ai.h:224) | frame | Identity of a LevelObject as the AI's NPC / Vehicle (the ori | LevelObject | RetailWorldAi::npcView (RetailAiNpcBinding) | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | real 2; real 1 (world_host_ai_test) |
| `RetailAiWorld::vehicle` (retail_ai.h:225) | frame | (no comment) | ? | RetailWorldAi::vehicleView (RetailAiVehicleBinding) | RetailWorldAiWorld:real native owner (world_host_ai.cpp) | real 2; real 1 (world_host_ai_test) |
| `RetailAiCombatSfxHost::realTime` (retail_ai.h:394) | frame | device->getTimer()->getRealTime() | ? | the device timer (RetailDeviceTimer) | RetailWorldAiCombatSfx:real native owner (world_host_ai.cpp) | real 1; real 1 (world_host_ai_test) |
| `RetailAiCombatSfxHost::sfxRand48` (retail_ai.h:395) | frame | lrand48 | ? | RetailRandom48 | RetailWorldAiCombatSfx:real native owner (world_host_ai.cpp) | mixed 1; real 1 (world_host_ai_test) |
| `RetailAiCombatSfxHost::category5Objects` (retail_ai.h:400) | frame | `GameObjectManager::GetFirst` 0x314ff5; `LevelObject::s_type` | GameObjectManager | RetailGameObjectManagerLists::first(0) / next, s_type[+36] == 5 -> npcView | RetailWorldAiCombatSfx:real native owner (world_host_ai.cpp) | recorded 1; real 1 (world_host_ai_test) |
| `RetailAiDetectHost::inCinematic` (retail_ai.h:423) | frame | `ScriptManager::isInCinematic` 0x33d04d; `ScriptManager::isInCinematic0x33d04d` | ScriptManager | RetailSessionHost::inCinematic (0x33d04d) | RetailWorldAiDetect:real native owner (world_host_ai.cpp) | real 1; real 1 (world_host_ai_test) |
| `RetailAiDetectHost::objectHasSceneNode` (retail_ai.h:424) | frame | +16 != NULL | ? | RetailLevelObject::sceneNode | RetailWorldAiDetect:real native owner (world_host_ai.cpp) | real 1; real 1 (world_host_ai_test) |
| `RetailAiDetectHost::objectCategory` (retail_ai.h:425) | frame | `LevelObject::s_type` | LevelObject | RetailLevelObjectTables::category[cachedMetatype] | RetailWorldAiDetect:real native owner (world_host_ai.cpp) | real 1; real 1 (world_host_ai_test) |
| `RetailAiDetectHost::objectMovementFlags` (retail_ai.h:426) | frame | Character+236 | Character | RetailCharacter movementState().movementFlags | RetailWorldAiDetect:real native owner (world_host_ai.cpp) | real 1; real 1 (world_host_ai_test) |
| `RetailAiDetectHost::objectVehicle` (retail_ai.h:427) | frame | `Character::getVehicle` 0x2f1459 | Character | RetailCharacter::getVehicle (vt+0xbc) -> K20 RetailSpawnSeatVehicles | RetailWorldAiDetect:real native owner (world_host_ai.cpp) | real 1; real 1 (world_host_ai_test) |
| `RetailAiDetectHost::objectPosition` (retail_ai.h:428) | frame | vt+0x30 GetPosition | (virtual vt+0x30) | RetailLevelObject::getPosition | RetailWorldAiDetect:real native owner (world_host_ai.cpp) | real 1; real 1 (world_host_ai_test) |
| `RetailAiDetectHost::detectPlayer` (retail_ai.h:429) | frame | GetPlayer() as LevelObject (+4), NULL without one | LevelObject | GS3DStuff::playerTest | RetailWorldAiDetect:real native owner (world_host_ai.cpp) | real 1; real 1 (world_host_ai_test) |
| `RetailAiDetectHost::detectPlayerFlags240` (retail_ai.h:430) | frame | PlayerTest+240 | PlayerTest | RetailPlayerObject movementFlags | RetailWorldAiDetect:real native owner (world_host_ai.cpp) | real 1; real 1 (world_host_ai_test) |
| `RetailAiNpcBindingHost::npcVehicle` (retail_ai.h:442) | frame | The Vehicle a LevelObject identity designates, as the NPC's  | Vehicle | K20 RetailWorldAiSeats::npcVehicle | RetailWorldAiNpcHost:real over a dependency (world_host_ai.cpp) | real 1 (world_host_ai_test) |
| `RetailAiNpcBindingHost::combat` (retail_ai.h:444) | frame | The NPC's combat context (its RetailNpcCombatBinding and the | NPC | K17 RetailWorldAiCharacterCallees::combat | RetailWorldAiNpcHost:real over a dependency (world_host_ai.cpp) | real 1 (world_host_ai_test) |
| `RetailAiNpcBindingHost::canSeeLevelObject` (retail_ai.h:445) | frame | `LevelObject::canSeeLevelObject` 0x317381 | LevelObject | LevelObject::canSeeLevelObject 0x317381 (K10 shares it; IntersectSegmentWithHeightMap 0x31da29 unported): RetailWorldAiSight | RetailWorldAiNpcHost:real over a dependency (world_host_ai.cpp) | real 1 (world_host_ai_test) |
| `RetailAiNpcBindingHost::nextRandomPos` (retail_ai.h:446) | frame | `PhysicAttributes::GetNextRandomPos` 0x31cf75 | PhysicAttributes | RetailRandomPosition (0x31cf75) over the NPC RetailCharacterPhysics height controller | RetailWorldAiNpcHost:real native owner (world_host_ai.cpp) | real 1 (world_host_ai_test) |
| `RetailAiNpcBindingHost::sceneVisible` (retail_ai.h:447) | frame | sceneNode->isVisible | ? | RetailActorScene root visible() (+0x12c, ISceneNode::isVisible 0x272881) | RetailWorldAiNpcHost:real native owner (world_host_ai.cpp) | real 1 (world_host_ai_test) |
| `RetailAiNpcBindingHost::show` (retail_ai.h:448) | frame | `Character::show` 0x2f4659; `Character::show0x2f4659` | Character | K17 RetailWorldAiCharacterCallees::show (Character::show 0x2f4659) | RetailWorldAiNpcHost:real over a dependency (world_host_ai.cpp) | real 1 (world_host_ai_test) |
| `RetailAiNpcBindingHost::getOutOfVehicle` (retail_ai.h:449) | frame | `Character::getOutOfVehicle` 0x2f4ead; `Character::getOutOfVehicle0x2f4ead` | Character | K17 RetailWorldAiCharacterCallees::getOutOfVehicle (0x2f4ead) | RetailWorldAiNpcHost:real over a dependency (world_host_ai.cpp) | real 1 (world_host_ai_test) |
| `RetailAiNpcBindingHost::raiseNpcEvent` (retail_ai.h:450) | frame | EvNPC(state, npc) | EventManager | RetailEventManager::raise(RetailAiEvent(16, state, npc)) | RetailWorldAiNpcHost:real native owner (world_host_ai.cpp) | real 1 (world_host_ai_test) |

### K22 Spawn points (RetailSpawnPointHost, RetailSpawnPointActor) (18 methods; load 2, teardown 0)

Files: `port/world_host_spawn.h`, `port/world_host_spawn.cpp`. Depends on: K09, K20, K21 (constructor dependencies).
Replaces city_view CitySpawnScheduler (OG-151 consolidation, SPAWN_POINT.md "OG-201").
OG-239 status: its K09 callees are the session's own RetailWorldVehiclePhysics (no longer borrowed); the
retail load still stops at the first pool Vehicle's Vehicle::clean, at its K21 AIManager::getInstance.
OG-201 status: all 18 methods have a production implementation, RetailWorldSpawnHost composed by
RetailWorldSession over the native RetailSpawnPointSystem. 12 run on native owners only (playerVehicle
needs K20 for the in-vehicle case); physicInit, physicHeight, vehicleSetSpeed and the Vehicle branch of
clean call the K09 dependency (Vehicle::clean
0x310dcd, Vehicle::setSpeed 0x30bccd, PhysicAttributes::Init 0x3200f9 / GetHeight 0x31ff49 have no
native owner), addVehicleAI / addNpcAI run the native AIManager::addAI over the K21 AIManager and AI
views, playerVehicle maps the Player's seat to its Vehicle through K20. Load-critical: step 5
CreateAllSpawnInstances reaches releaseName and clean. Oracle `port/build/og201/og201_spawn_host.py`.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailSpawnPointActor::getPosition` (retail_spawn_point.h:58) | frame | vt+0x30 `LevelObject::GetPosition` 0x31684d (PlayerTest +4 and Vehicle) | LevelObject | native: world_host_spawn.h (OG-201) | RetailWorldSpawnPlayerActor / RetailWorldSpawnVehicleActor:real (`RetailLevelObject::getPosition`) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointActor::getFront` (retail_spawn_point.h:59) | frame | vt+0x3c `LevelObject::GetFront` 0x31782d (PlayerTest +4 and Vehicle) | LevelObject | native: world_host_spawn.h (OG-201) | RetailWorldSpawnPlayerActor / RetailWorldSpawnVehicleActor:real (`RetailLevelObject::getFront`) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointActor::getSpeed` (retail_spawn_point.h:60) | frame | vt+0x58: PlayerTest +4 `LevelObject::GetSpeed` 0x2f1431 (0.0f); Vehicle `Vehicle::GetSpeed` 0x307ba5 | LevelObject / Vehicle | native: world_host_spawn.h (OG-201) | RetailWorldSpawnPlayerActor:real (0.0f, oracle) / RetailWorldSpawnVehicleActor:real (`RetailVehicle::getSpeedKmh`, oracle) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::cameraPosition` (retail_spawn_point.h:71) | frame | `CameraManager::getInstance` 0x332539, `getCamera` 0x331dd5 (+8), vt+0xb0 getPosition | CameraManager | native: world_host_spawn.h (OG-201) | RetailWorldSpawnHost:real (`RetailCameraManager::node.position`) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::cameraTarget` (retail_spawn_point.h:72) | frame | `getCamera` 0x331dd5, vt+0x11c getTarget | CameraManager | native: world_host_spawn.h (OG-201) | RetailWorldSpawnHost:real (`RetailCameraManager::node.target`) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::playerVehicle` (retail_spawn_point.h:75) | frame | `PlayerTest::GetPlayer` 0x300dc9, vt+0x1c `PlayerTest::getVehicle` 0x301231 | PlayerTest | native: world_host_spawn.h (OG-201) | RetailWorldSpawnHost:real (`RetailPlayerObject::getVehicle`; the seat's Vehicle is a K20 dependency, RetailSpawnSeatVehicles) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::player` (retail_spawn_point.h:76) | frame | `PlayerTest::GetPlayer` 0x300dc9 +4 | PlayerTest | native: world_host_spawn.h (OG-201) | RetailWorldSpawnHost:real (the session's GS3DStuff::playerTest; NULL throws) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::playerWord428` (retail_spawn_point.h:77) | frame | `PlayerTest::GetPlayer` 0x300dc9 +428 | PlayerTest | native: world_host_spawn.h (OG-201) | RetailWorldSpawnHost:real (the session's PlayerTest +428 context word) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::wantedCopLimit` (retail_spawn_point.h:78) | frame | `WantedLevelManager::getInstance` 0x2dba05 +8 | WantedLevelManager | native: world_host_spawn.h (OG-201) | RetailWorldSpawnHost:real (`RetailSessionHost::wantedInstance().copLimit()`) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::physicInit` (retail_spawn_point.h:81) | frame | `PhysicAttributes::Init` 0x3200f9 | PhysicAttributes | dependency K09: RetailSpawnPhysicCallees::init | RetailWorldSpawnHost:dependency (K09) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::physicHeight` (retail_spawn_point.h:83) | frame | `PhysicAttributes::GetHeight(p, 0, false)` 0x31ff49 | PhysicAttributes | dependency K09: RetailSpawnPhysicCallees::height | RetailWorldSpawnHost:dependency (K09) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::vehicleNodeRotation` (retail_spawn_point.h:87) | frame | Vehicle +672 vt+0xac `ISceneNode::setRotation(quaternion)` 0x272a05 | Vehicle | native: world_host_spawn.h (OG-201) | RetailWorldSpawnHost:real (`RetailVehiclePooledScene::shadow` setRotation; NULL throws) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::vehicleNodePosition` (retail_spawn_point.h:88) | frame | Vehicle +672 vt+0xb4 `ISceneNode::setPosition` 0x2736b9 | Vehicle | native: world_host_spawn.h (OG-201) | RetailWorldSpawnHost:real (`RetailVehiclePooledScene::shadow` setPosition; NULL throws) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::vehicleSetSpeed` (retail_spawn_point.h:89) | frame | `Vehicle::setSpeed` 0x30bccd | Vehicle | dependency K09: RetailSpawnVehicleCallees::setSpeed | RetailWorldSpawnHost:dependency (K09) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::addVehicleAI` (retail_spawn_point.h:90) | frame | `AIManager::getInstance` 0x2dbae9, `AIManager::addAI(Vehicle*, 0)` 0x340305 | AIManager | native addAI: retail_ai.h RetailAiManager; manager / view dependency K21: RetailSpawnAiBindings | RetailWorldSpawnHost:real addAI over a K21 dependency | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::addNpcAI` (retail_spawn_point.h:92) | frame | `AIManager::getInstance` 0x2dbae9, `AIManager::addAI(NPC*, 0)` 0x340455 | AIManager | native addAI: retail_ai.h RetailAiManager; manager / view dependency K21: RetailSpawnAiBindings | RetailWorldSpawnHost:real addAI over a K21 dependency | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::clean` (retail_spawn_point.h:96) | load | vt+0x80: `Vehicle::clean` 0x310dcd; `LevelObject::clean` 0x3168b1 (`bx lr`) | Vehicle / LevelObject | Vehicle: dependency K09 RetailSpawnVehicleCallees::clean; LevelObject: native (empty) | RetailWorldSpawnHost:real dispatch (LevelObject empty, oracle) + dependency (K09 Vehicle::clean) | real 1 (world_host_spawn_test) |
| `RetailSpawnPointHost::releaseName` (retail_spawn_point.h:98) | load | inline `delete[] name; name = NULL` (LevelObject +28; 0x3066a8, 0x30690a) | LevelObject | native: retail_level_object.h RetailLevelObject::releaseName | RetailWorldSpawnHost:real (oracle) | real 1 (world_host_spawn_test) |

### K23 Contacts and visibility (Box2D user data, RetailContactHost, RetailVisibilityHost) (33 methods; load 0, teardown 0)

Files: `port/world_host_contacts.h`, `port/world_host_contacts.cpp`, `port/world_host_visibility.h`,
`port/world_host_visibility.cpp`. Depends on: K01; K15, K18, K20 (parts).
city_view CityVisibilityHost is the duplicate implementation (VISIBILITY.md "OG-200": for OG-151).
OG-200 status: `RetailWorldSession` composes `RetailWorldContactHost` (`contactHost()`, the session
ContactListener's host, replacing the borrowed `RetailContactHost`) and `RetailWorldVisibilityHost`
(`visibilityHost()`), resolving the session's owners per call; `RetailWorldSessionOwners::contactHost` became
`contactParts` (Character +196 / PlayerTest +372, K20 / K17) and `visibilityParts` (Explosion / blood-splash
scene nodes, K15 / K18). All 33 methods are bound; the two collision-body methods are strict dependencies
(CreateStaticBodies 0x2ddf79 definitions have no native owner). CONTACT_LISTENER.md / VISIBILITY.md "OG-200".
Oracle `port/build/reviews/OG-200/og200_oracle.py` -> `tests/world_host_contacts_original.inc` (592 rows;
world_host_contacts; retail coverage in retail_world_session_assets).

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailContactHost::npc` (retail_contacts.h:35) | frame | Add 0x320351 / Persist 0x31d7a1 NPC +296 / +356 / +428 / +440 | NPC | native: RetailNpc::contactState() (+296 / +356 its own fields; +428 requireCategory428, +440 pathToFollow re-read) (OG-200) | RetailWorldContactHost:real (owner -> NPC; other class throws) | mixed 1; throw 1 |
| `RetailContactHost::vehicle` (retail_contacts.h:36) | frame | Add / Remove Vehicle +784 / +792 / +344 / +696 / +924 | Vehicle | native: RetailVehicle::contactState() (OG-200) | RetailWorldContactHost:real (owner -> Vehicle; other class throws) | mixed 2 |
| `RetailContactHost::rocket` (retail_contacts.h:37) | frame | Add 0x320612.. Rocket +60 / +92 | Rocket | native: RetailRocketObject::owner() identity (Player: playerOwner, NPC: physicsIdentity) / RetailRocket::explodedPending, re-read per call (RetailObjectViews) (OG-200) | RetailWorldContactHost:real | mixed 1; throw 1 |
| `RetailContactHost::character` (retail_contacts.h:38) | frame | Add 0x320baa Character +196, 0x320764 PlayerTest +372 | Character / PlayerTest | native: RetailWorldContactParts::character (K20 NPC lastHitVehicle / K17 Player field: no native owner) (OG-200) | RetailWorldContactHost:mixed (resolution real; record is the K20 part, strict in the session rigs) | mixed 1; throw 1 |
| `RetailContactHost::playerOwner` (retail_contacts.h:39) | frame | `PlayerTest::GetPlayer` 0x300dc9 (+4) | PlayerTest | native: the session playerPhysicsOwner when GetPlayer() exists (OG-200) | RetailWorldContactHost:real | real 2 |
| `RetailContactHost::playerVehicle` (retail_contacts.h:40) | frame | PlayerTest vt+0x1c `getVehicle` 0x301231 | PlayerTest | native: RetailPlayerObject::getVehicle -> K20 RetailSpawnSeatVehicles::vehicle -> ownerIdentity (OG-200) | RetailWorldContactHost:real | real 2 |
| `RetailContactHost::position` (retail_contacts.h:41) | frame | LevelObject vt+0x30 GetPosition | LevelObject | native: RetailLevelObject::getPosition (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::front` (retail_contacts.h:42) | frame | LevelObject vt+0x3c GetFront | LevelObject | native: RetailLevelObject::getFront (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::right` (retail_contacts.h:43) | frame | LevelObject vt+0x38 GetRight | LevelObject | native: RetailLevelObject::getRight (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::speed` (retail_contacts.h:44) | frame | LevelObject vt+0x58 GetSpeed | LevelObject | native: retailLevelObjectGetSpeed (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::dead` (retail_contacts.h:45) | frame | LevelObject vt+0x54 isDead | LevelObject | native: RetailLevelObject::isDead (OG-200) | RetailWorldContactHost:real | mixed 1; real 1 |
| `RetailContactHost::dying` (retail_contacts.h:46) | frame | `Character::isDying` 0x2f15a1 | Character | native: RetailCharacter::isDying (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::health` (retail_contacts.h:47) | frame | Character vt+0x50 getHealth 0x2f1475 | Character | native: RetailCharacter::getHealth (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::metatype` (retail_contacts.h:48) | frame | `LevelObject::GetMetatype` 0x316a51 | LevelObject | native: RetailLevelObject::metatype (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::destination` (retail_contacts.h:49) | frame | Character +0x5c..+0x64 | Character | native: RetailCharacter::movementState().destinationCm (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::setDestination` (retail_contacts.h:50) | frame | `Character::setDestination` 0x2f2105 | Character | native: RetailCharacter::setDestination (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::runToLocationBase` (retail_contacts.h:51) | frame | `Character::runToLocation` 0x2f3fa5 | Character | native: RetailCharacter::characterRunToLocation (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::setTarget` (retail_contacts.h:52) | frame | Character vt+0xdc SetTarget | Character | native: RetailCharacter::setTarget(Vehicle shared_from_this) (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::hitByCar` (retail_contacts.h:53) | frame | `Character::hitByCar` 0x2f6299 | Character | native: RetailCharacter::hitByCar (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::lockPlayerControls` (retail_contacts.h:54) | frame | `CControlManager::lock` 0x32d1bd | CControlManager | native: RetailControlManager::lock (session host controlManager) (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::playerOnObjectKilled` (retail_contacts.h:55) | frame | `PlayerTest::onObjectKilled` 0x304c05 | PlayerTest | native: RetailPlayerObjectHost::onObjectKilled (K04 facade) (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::playHorn` (retail_contacts.h:56) | frame | `Vehicle::playHorn` 0x312fb9 | Vehicle | native: retailVehiclePlayHorn (ported here) over RetailVehicle, RetailRandom48, RetailWorldSound::playBracketed (K12) (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::explode` (retail_contacts.h:57) | frame | `Rocket::explode` 0x32fbd5 | Rocket | native: RetailRocketObject::explode (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::collision` (retail_contacts.h:58) | frame | `Vehicle::collision` 0x313385 | Vehicle | native: RetailVehicle::collision (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailContactHost::raisePlayerEvent4` (retail_contacts.h:59) | frame | `EventManager::raise` 0x35494d (EvPlayer 22, 4) | EventManager | native: RetailEventManager::raise(RetailAiEvent(22, 4)) (OG-200) | RetailWorldContactHost:real | real 1; throw 1 |
| `RetailVisibilityHost::type` (retail_visibility.h:192) | frame | ISceneNode vt+0xd4 getType | ISceneNode | native: RetailVisibilityWorld::graph type / ESNT_UNKNOWN bullet manager / sky_ / mesh (trail) / RetailActorSceneNode::type (OG-200) | RetailWorldVisibilityHost:real | real 2 |
| `RetailVisibilityHost::visible` (retail_visibility.h:193) | frame | ISceneNode IsVisible | ISceneNode | native: city flags (BuildRootNodes 0x2dbbc9 hiddenNodes) / RetailActorSceneNode::locallyVisible / RetailTrail::visible (OG-200) | RetailWorldVisibilityHost:real | real 2 |
| `RetailVisibilityHost::setVisible` (retail_visibility.h:194) | frame | ISceneNode vt+0x50 setVisible | ISceneNode | native: city flags / RetailActorSceneNode::setVisible (others throw: never written by the pass) (OG-200) | RetailWorldVisibilityHost:real | real 1; recorded 1 |
| `RetailVisibilityHost::children` (retail_visibility.h:196) | frame | `ISceneNode::getChildren` 0x272a84 | ISceneNode | native: graph children minus RetailBatchCityStream::registeredNodes (compile drawAll detach) / RetailActorSceneNode::children (OG-200) | RetailWorldVisibilityHost:real | real 2 |
| `RetailVisibilityHost::updateSpawnPoint` (retail_visibility.h:197) | frame | `SpawnPoint::Update` 0x307781 | SpawnPoint | native: RetailSpawnPointSystem::point(i).update (OG-200) | RetailWorldVisibilityHost:real | real 1; recorded 1 |
| `RetailVisibilityHost::destroyCollisionBodies` (retail_visibility.h:199) | frame | b2World::DestroyBody (inline in 0x2dd7e1) | CollisionBodyDef | native: CreateStaticBodies 0x2ddf79 definitions have no native owner (OG-200) | RetailWorldVisibilityHost:throw (strict dependency) | empty 1; recorded 1 |
| `RetailVisibilityHost::createCollisionBodies` (retail_visibility.h:200) | frame | b2World::CreateBody + CreateShape (inline in 0x2dd7e1) | CollisionBodyDef | native: CreateStaticBodies 0x2ddf79 definitions have no native owner (OG-200) | RetailWorldVisibilityHost:throw (strict dependency) | empty 1; recorded 1 |
| `RetailVisibilityHost::dynamicScene` (retail_visibility.h:202) | frame | GS3DStuff::updateVisibility 0x2ddb2e.. reads | GS3DStuff | native: GOM list 0 objects, K02 boundary sky / sun glow / trails / bullet manager + impacts, Player, Lock billboard, lightsNodes; Explosion (K15) / blood splash (K18) nodes through RetailWorldVisibilityParts (OG-200) | RetailWorldVisibilityHost:mixed (K15 / K18 parts) | real 1; recorded 1 |

### K24 Camera host: vehicle / FPS / touch / listener / shake callees (16 methods; load 0, teardown 0)

Files: `port/world_host_camera.h`, `port/world_host_camera.cpp`. Depends on: K09, K12; K11 (`CHudManager::sniping` dependency).
OG-202 status: `RetailWorldCamera` (`port/world_host_camera.h`, CAMERA.md "OG-202") answers all 16 methods (and the
K12 `setListener` row, the `bx lr` `RetailWorldSound::setListener`). It holds no camera state: `RetailWorldSession`
owns it (`camera()`) and binds it into the session host's OG-173 `RetailPlayerCameraHost`
(`RetailPlayerCameraHost::bindWorld`), which drives the application's one `RetailCameraManager`; the Player rows stay
the OG-173 host's, non-Player LevelObjects get world identities (address + shared-owner identity, never reused,
dead objects throw). `RetailWorldSessionOwners` is unchanged. Strict dependency: `CHudManager::sniping` 0x323abd
(FPSCamera::enter's first callee) swaps CHudManager IHuds RetailHud does not model (K11); the session's owner
throws naming it. `followPhysicsHeight` on a non-Character owner throws naming FollowCamera::init 0x333789. Oracle
`port/build/reviews/OG-202/og202_oracle.py` -> `tests/world_host_camera_original.inc` (177 rows; world_host_camera,
world_host_camera_assets: every retail Car record's +0x128 radio station through onCameraEnter over the retail
RadioStation catalogue). city_view's CityCameraHost remains an approximate duplicate (OG-151; CAMERA.md "OG-202").

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailCameraHost::sceneNodeZAxis` (retail_camera.h:80) | frame | sceneNode(+0x10)->getAbsoluteTransformation() (vt+0x38) word | (virtual vt+0x38) | no callee named | CityCameraHost:real (OG-151 duplicate); RetailPlayerCameraHost:real (the Player's or a world LevelObject's scene root absolute [8..10], OG-202) | real 1 |
| `RetailCameraHost::followPhysicsHeight` (retail_camera.h:87) | frame | FollowCamera's own PhysicAttributes: SetPhysicInfo(*owner->g | PhysicAttributes | no callee named (class port: retail_actor_physics.h / retail_height.h (RetailPhysicAttributes paths)) | CityCameraHost:real (OG-151 duplicate); RetailPlayerCameraHost:real (the Player or a world RetailCharacter; other owners throw FollowCamera::init 0x333789, OG-202) | real 1 |
| `RetailCameraHost::velocityDirection` (retail_camera.h:90) | frame | `Vehicle::getVelDirec` 0x311cdd; `Vehicle::getVelDirec0x311cdd` | Vehicle | cited: city_view.cpp:3612 velocityDirection; retail_vehicle.h:439 RetailVehicle::getVelDirec | CityCameraHost:real (OG-151 duplicate); RetailWorldCamera:real (`RetailVehicle::getVelDirec`) | real 1 |
| `RetailCameraHost::speed` (retail_camera.h:91) | frame | vt+0x58 GetSpeed | (virtual vt+0x58) | no callee named | CityCameraHost:real (OG-151 duplicate); RetailWorldCamera:real (K10 `RetailWorldVehicleWorld::objectSpeed`) | real 1 |
| `RetailCameraHost::basisX` (retail_camera.h:92) | frame | +0x50 | ? | no callee named | CityCameraHost:real (OG-151 duplicate); RetailWorldCamera:real (`RetailVehicle::motionState().basisX`) | real 1 |
| `RetailCameraHost::basisY` (retail_camera.h:93) | frame | +0x44 | ? | no callee named | CityCameraHost:real (OG-151 duplicate); RetailWorldCamera:real (`RetailVehicle::motionState().basisY`) | real 1 |
| `RetailCameraHost::vehicleSettings` (retail_camera.h:94) | frame | (no comment) | ? | no callee named | CityCameraHost:real (OG-151 duplicate); RetailWorldCamera:real (`RetailVehicle::tuning().camera`, Load words 164 / 152 / 100 / 144 / 140) | real 1 |
| `RetailCameraHost::vehicleCameraEnter` (retail_camera.h:95) | frame | `Vehicle::onCameraEnter` 0x30a379; `Vehicle::onCameraEnter0x30a379` | Vehicle | cited: retail_radio.cpp:194 playRadio; retail_radio.h:8 ? | CityCameraHost:real (OG-151 duplicate); RetailWorldCamera:real (`RetailVehicleRadio::onCameraEnter` over flags344 bits 23 / 24, K12 RetailAudio, RetailWorldVehicleRadioHost; oracle) | real 1 |
| `RetailCameraHost::fpsEnter` (retail_camera.h:99) | frame | `FPSCamera::enter` 0x333f71; `FPSCamera::enter0x333f71`; `CHudManager::sniping` 0x323abd | CameraManager | cited: retail_camera.h:215 RetailFpsCamera::enter; retail_player_object.cpp:600 RetailPlayerObject::setPlayerTarget | CityCameraHost:throw (OG-151 duplicate); RetailWorldCamera:real (sniping, _SetTarget(NULL, false), hideMesh, setVisible(false), unlock; oracle) + strict K11 `CHudManager::sniping` 0x323abd | real 1 |
| `RetailCameraHost::fpsExit` (retail_camera.h:102) | frame | `FPSCamera::exit` 0x3340c1; `FPSCamera::exit0x3340c1`; `CControlManager::exitSniping` 0x32d45d | CameraManager | cited: retail_camera.h:216 RetailFpsCamera::exit; retail_controls.h:378 RetailControlManager::exitSniping | CityCameraHost:throw (OG-151 duplicate); RetailWorldCamera:real (exitSniping(false), showMesh, setVisible(true); oracle) | real 1 |
| `RetailCameraHost::menuConsumedCursors` (retail_camera.h:103) | frame | `MenuManager::consumedCursors` 0x2e3f19 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | CityCameraHost:throw (OG-151 duplicate); RetailWorldCamera:real (`RetailMenuManager::consumedCursorCount` +0x19c; oracle) | real 1 |
| `RetailCameraHost::touchPoints` (retail_camera.h:105) | frame | `FPSCamera::updateTouchInputs` 0x334389 | CameraManager | cited: retail_camera.h:221 RetailFpsCamera::updateTouchInputs | CityCameraHost:throw (OG-151 duplicate); RetailWorldCamera:real (TouchScreenBase vt+0x54 / vt+0x44 / vt+0x40; oracle) | real 1 |
| `RetailCameraHost::rotatePlayer` (retail_camera.h:108) | frame | `FPSCamera::scroll` 0x333e41 | CameraManager | cited: retail_camera.h:220 RetailFpsCamera::scroll | CityCameraHost:throw (OG-151 duplicate); RetailWorldCamera:real (`RetailPlayerObject::setRotation` of the scene rotation * set(0, 0, angle)) | real 1 |
| `RetailCameraHost::lrand48` (retail_camera.h:112) | frame | (no comment) | ? | no callee named | CityCameraHost:real (OG-151 duplicate); RetailWorldCamera:real (the application `RetailRandom48`; oracle) | real 1 |
| `RetailCameraHost::cameraShakeTimer` (retail_camera.h:113) | frame | `Explosion::s_cameraShakeTimer` | Explosion | cited: city_view.cpp:2156 ?; city_view.h:400 CityPlayback::? | CityCameraHost:real (OG-151 duplicate); RetailWorldCamera:real (`RetailExplosionGlobals::cameraShakeTimer`; oracle) | real 1 |
| `RetailCameraHost::setCameraShakeTimer` (retail_camera.h:114) | frame | (no comment) | ? | no callee named | CityCameraHost:real (OG-151 duplicate); RetailWorldCamera:real (`RetailExplosionGlobals::cameraShakeTimer`; oracle) | real 1 |

### K25 Control host A: on-foot / combat / weapon callees (25 methods; load 0, teardown 0)

Files: `port/world_host_controls.h`, `port/world_host_controls_foot.cpp`. Depends on: K04, K14.
OG-213 status: all 25 K25 rows have a production body in `RetailWorldControlsFoot` (world_host_controls.h /
world_host_controls_foot.cpp) over the native Player (`RetailPlayerObject`, GS3DStuff::playerTest), the
WeaponManager, the K03 targets (Character::goToCombatIdle, CameraManager +0x10) and the K14 PlayerTest::switchWeapon
part; 24 are real (initDriving through `RetailPlayerObject::initDriving`, the OG-140 RetailPlayer::initDriving
0x301911; goFromCombatToIdle over the K14 `RetailPlayerWeaponSwitch` view; rotatePlayer through
`retailWorldRotatePlayer`, shared with RetailWorldCamera; OG-253: exitVehicleToSidewalk over
`RetailRandomPosition::randomDestination` (GetRandomDestination 0x31aa5d) and the K09 `RetailSpawnPhysicCallees`
(PhysicAttributes::Init 0x3200f9 / GetHeight 0x31ff49)) and 1 throws naming unported callees: attack
(PlayerTest::acquireTarget 0x3035d1 / snipe 0x30577d / photo 0x303079; the statements before them run). The facade `RetailWorldControlHost final : RetailControlHost`
forwards the K26 rows to `RetailControlDrivePart` and the K44 rows to `RetailControlUiPart` (interfaces K26 / K44
implement in their own files). A RetailControlObject is a K25 identity of the Player's vehicle name
(`RetailWorldControlsFoot::vehicleName`). Oracle: tests/world_host_controls_foot_original.inc
(port/build/reviews/OG-213/og213_oracle.py; resumeAttacking, toggleLock, attack); test world_host_controls_foot.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailControlHost::playerExists` (retail_controls.h:213) | frame | `PlayerTest::GetPlayer` 0x300dc9 | PlayerTest | cited: retail_weapon_manager.h:290 RetailWeaponShopEntry::~RetailWeaponManagerHost | RetailWorldControlsFoot:real (GS3DStuff::playerTest != NULL) | notReached 1; real 2 |
| `RetailControlHost::playerFlags240` (retail_controls.h:214) | frame | +240 | ? | no callee named | RetailWorldControlsFoot:real (Character +236 movementFlags) | notReached 1; real 2 |
| `RetailControlHost::playerHealth` (retail_controls.h:215) | frame | Character vt+0x50 getHealth | Character | no callee named (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldControlsFoot:real (RetailCharacter::getHealth) | notReached 1; real 2 |
| `RetailControlHost::playerIsDown` (retail_controls.h:216) | frame | `Character::isDown` 0x2f1581 | Character | cited: retail_character.cpp:680 objectIsDown; retail_character.h:173 RetailCharacter::isDown | RetailWorldControlsFoot:real (RetailCharacter::isDown) | notReached 1; real 2 |
| `RetailControlHost::playerTargetLocked` (retail_controls.h:217) | frame | +0x162 | ? | no callee named | RetailWorldControlsFoot:real (RetailPlayerObject::targetLocked) | notReached 1; real 2 |
| `RetailControlHost::playerCombatMode` (retail_controls.h:218) | frame | +0x164 | ? | no callee named | RetailWorldControlsFoot:real (RetailPlayer::combatMode) | notReached 1; real 2 |
| `RetailControlHost::playerWeaponType` (retail_controls.h:220) | frame | `Weapon::getWeaponType` 0x330355 | Weapon | cited: retail_rocket_object.cpp:74 weaponNodeFromUID; retail_weapon_manager.h:136 Nodes::weaponType | RetailWorldControlsFoot:real (RetailPlayerObject::getWeapon ->weaponType) | notReached 1; real 2 |
| `RetailControlHost::currentWeaponType` (retail_controls.h:221) | frame | `WeaponManager::getCurrentWeapon` 0x3314b9 | WeaponManager | cited: retail_weapon_manager.h:330 RetailWeaponManager::getCurrentWeapon | RetailWorldControlsFoot:real (RetailWeaponManager::getCurrentWeapon ->weaponType) | notReached 1; real 2 |
| `RetailControlHost::playerVehicle` (retail_controls.h:222) | frame | `SavePrimaryInterface::getVehicle` | SaveGame | callee not cited natively (class port: retail_save.h RetailSaveGame) | RetailWorldControlsFoot:real (RetailPlayerObject::getVehicle; identity of the vehicle name) | notReached 1; real 2 |
| `RetailControlHost::goFromCombatToIdle` (retail_controls.h:223) | frame | `Character::goFromCombatToIdle` 0x2f27c9 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailWorldControlsFoot:real (retailCharacterGoFromCombatToIdle over the Player) | empty 1; notReached 1; real 1 |
| `RetailControlHost::goToCombatIdle` (retail_controls.h:224) | frame | `Character::goToCombatIdle` 0x2f2581 | Character | cited: retail_ai.h:539 RetailAiBoundNpcHost::goToCombatIdle; retail_character.h:280 RetailCharacter::? | RetailWorldControlsFoot:real (K03 RetailPlayerTargetHost::combatIdle) | empty 1; notReached 1; real 1 |
| `RetailControlHost::startDriving` (retail_controls.h:225) | frame | `PlayerTest::startDriving` 0x303ab9 | PlayerTest | cited: retail_player.cpp:363 stopSound; retail_player.h:204 Owned::startDriving | RetailWorldControlsFoot:real (RetailPlayerObject::startDriving) | empty 1; notReached 1; real 1 |
| `RetailControlHost::setMovementKey` (retail_controls.h:226) | frame | movementKeys[index] (0 W, 1 A, 2 S, 3 D) | ? | no callee named | RetailWorldControlsFoot:real (RetailPlayerObject::movementKeys) | notReached 1; real 1; recorded 1 |
| `RetailControlHost::stopMoving` (retail_controls.h:227) | frame | `PlayerTest::stopMoving` 0x3019c9 | PlayerTest | cited: retail_player_object.h:181 RetailPlayerObject::stopMoving | RetailWorldControlsFoot:real (RetailPlayerObject::stopMoving) | empty 1; notReached 1; real 1 |
| `RetailControlHost::resumeAttacking` (retail_controls.h:228) | frame | `PlayerTest::resumeAttacking` 0x3015b9 | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailWorldControlsFoot:real (+328 = 1, flags &= ~0x200; oracle) | empty 1; notReached 1; real 1 |
| `RetailControlHost::move` (retail_controls.h:229) | frame | `PlayerTest::move` 0x3026b9 | PlayerTest | cited: retail_player_object.cpp:425 RetailPlayerObject::move; retail_player_object.h:175 RetailPlayerObject::move | RetailWorldControlsFoot:real (RetailPlayerObject::move) | empty 1; notReached 1; real 1 |
| `RetailControlHost::attack` (retail_controls.h:230) | frame | `PlayerTest::attack` 0x305a1d | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailWorldControlsFoot:throw (acquireTarget 0x3035d1 / snipe 0x30577d / photo 0x303079 unported; the statements before them real; oracle) | empty 1; notReached 1; real 1 |
| `RetailControlHost::toggleLock` (retail_controls.h:231) | frame | `PlayerTest::toggleLock` 0x301359 | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailWorldControlsFoot:real (lock bytes / RetailPlayerObject::setPlayerTarget; oracle) | empty 1; notReached 1; real 1 |
| `RetailControlHost::initDriving` (retail_controls.h:232) | frame | `PlayerTest::initDriving` 0x301911 | PlayerTest | cited: city_view.h:686 CityCameraScene::cityCameraGoBehind; retail_player.cpp:342 setTarget | RetailWorldControlsFoot:real (RetailPlayerObject::initDriving, RetailPlayer::initDriving) | empty 1; notReached 1; real 1 |
| `RetailControlHost::switchWeapon` (retail_controls.h:233) | frame | `PlayerTest::switchWeapon` 0x3016b5 | PlayerTest | cited: retail_weapon_manager.h:7 ?; retail_weapon_manager.h:414 RetailPlayerWeaponHost::retailPlayerSwitchWeapon | RetailWorldControlsFoot:real (retailPlayerSwitchWeapon over the K14 part) | empty 1; notReached 1; real 1 |
| `RetailControlHost::hasClosestShop` (retail_controls.h:234) | frame | PlayerTest closestShop != NULL | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailWorldControlsFoot:real (RetailPlayerObject::closestShop) | notReached 1; real 2 |
| `RetailControlHost::triggerClosestShop` (retail_controls.h:235) | frame | closestShop->trigger(true) | ? | no callee named | RetailWorldControlsFoot:real (RetailPlayerShop::trigger(true)) | empty 1; notReached 1; real 1 |
| `RetailControlHost::stopDriving` (retail_controls.h:236) | frame | `PlayerTest::stopDriving` 0x304701 | PlayerTest | cited: retail_player.cpp:299 playSound; retail_player.h:201 Owned::stopDriving | RetailWorldControlsFoot:real (RetailPlayerObject::stopDriving) | empty 1; notReached 1; real 1 |
| `RetailControlHost::exitVehicleToSidewalk` (retail_controls.h:240) | frame | The no-door exit, in order: stopDriving(MovingOut, true), Ge | ? | no callee named | RetailWorldControlsFoot (OG-253: RetailRandomPosition::randomDestination, K09 RetailSpawnPhysicCallees) | empty 1; notReached 1; real 1 |
| `RetailControlHost::rotatePlayer` (retail_controls.h:241) | frame | SetRotation(GetRotation() * quaternion(0, 0, angle)) | ? | no callee named | RetailWorldControlsFoot:real (retailWorldRotatePlayer, shared with RetailWorldCamera::rotatePlayer) | empty 1; notReached 1; real 1 |

### K26 Control host B: driving / vehicle / radio callees (14 methods; load 0, teardown 0)

Files: `port/world_host_controls_drive.h`, `port/world_host_controls_drive.cpp`. Depends on: K25, K09, K11.
OG-214 status: all 14 K26 rows have a production body in `RetailWorldControlsDrive final : RetailControlDrivePart`
(world_host_controls_drive.h / .cpp), the part the K25 facade forwards its K26 rows to. A RetailControlObject is
resolved as K25's identity name (RetailWorldControlsFoot::vehicleName), the K04 RetailPlayerObjectHost::vehicleObject
of that name and the K20 seat's RetailVehicle (RetailSpawnSeatVehicles::vehicle). 11 are real (Vehicle +344 bit 23,
RetailVehicle::accelerate / brake / turn, the +984 / +988 / +992 scriptedControls store, the +510 byte,
LevelObject::canGoToPoint 0x318be5 over the door dummy's absolute position and PhysicAttributes::s_world
(RetailVehicle::canGoToPoint, shared with checkDestination's steering actor), RetailAudio::playRadio / stopRadio / nextRadioStation) and 3 throw naming the missing owner:
setRadioToggle / radioToggleToggled (CHudManager +0x68 ToggleButton 0x32c385 / +0x6c Radio 0x32a815: the native
RetailHud builds neither) and vehicleShoot (Vehicle::shoot 0x310909 unported; the Vehicle is resolved first).
Oracle: tests/world_host_controls_drive_original.inc (port/build/reviews/OG-214/og214_oracle.py; Vehicle::accelerate /
brake / turn, CDrivingControlHandler::onEvent through the native RetailDrivingControlHandler, enterCar's radio
statements); test world_host_controls_drive.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailControlHost::setRadioToggle` (retail_controls.h:247) | frame | radioToggle->toggled; radio +84 bit 0 = !toggled | ? | no callee named | RetailWorldControlsDrive:throw (CHudManager +0x68 ToggleButton 0x32c385 / +0x6c Radio 0x32a815 have no native instance) | empty 1; notReached 1; real 1 |
| `RetailControlHost::radioToggleToggled` (retail_controls.h:248) | frame | radioToggle +64 | ? | no callee named | RetailWorldControlsDrive:throw (CHudManager +0x68 ToggleButton +0x40 has no native instance) | notReached 1; real 2 |
| `RetailControlHost::vehicleRadioOn` (retail_controls.h:250) | frame | Vehicle flags344 & 0x800000 | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailWorldControlsDrive:real (RetailVehicle::driveFlags & 0x800000; oracle) | notReached 1; real 2 |
| `RetailControlHost::setVehicleRadioOn` (retail_controls.h:251) | frame | (no comment) | ? | no callee named | RetailWorldControlsDrive:real (RetailVehicle::aiFlags |= 0x800000 / &= 0xff7fffff; oracle) | empty 1; notReached 1; real 1 |
| `RetailControlHost::vehicleAccelerate` (retail_controls.h:252) | frame | (no comment) | ? | no callee named | RetailWorldControlsDrive:real (RetailVehicle::accelerate, Vehicle::accelerate 0x307d31; oracle) | empty 1; notReached 1; real 1 |
| `RetailControlHost::vehicleBrake` (retail_controls.h:253) | frame | (no comment) | ? | no callee named | RetailWorldControlsDrive:real (RetailVehicle::brake, Vehicle::brake 0x307d49; oracle) | empty 1; notReached 1; real 1 |
| `RetailControlHost::vehicleTurn` (retail_controls.h:254) | frame | (no comment) | ? | no callee named | RetailWorldControlsDrive:real (RetailVehicle::turn, Vehicle::turn 0x307d61; oracle) | empty 1; notReached 1; real 1 |
| `RetailControlHost::vehicleShoot` (retail_controls.h:255) | frame | (no comment) | ? | no callee named | RetailWorldControlsDrive:throw (Vehicle::shoot 0x310909 unported; oracle) | empty 1; notReached 1; real 1 |
| `RetailControlHost::setVehicleControl` (retail_controls.h:256) | frame | +984/+988/+992 | ? | no callee named | RetailWorldControlsDrive:real (RetailVehicleState::scriptedControls[index]; oracle) | empty 1; notReached 1; real 1 |
| `RetailControlHost::vehicleExitBlocked` (retail_controls.h:257) | frame | +510 | ? | no callee named | RetailWorldControlsDrive:real (RetailVehicleState unknown510; oracle) | notReached 1; real 2 |
| `RetailControlHost::vehicleCanExit` (retail_controls.h:258) | frame | canGoToPoint(left/rightDoor abs position) | ? | no callee named | RetailWorldControlsDrive:real (door +316 / +320 absolute position, RetailVehicle::canGoToPoint 0x318be5 over s_world; NULL door throws) | notReached 1; real 2 |
| `RetailControlHost::playRadio` (retail_controls.h:268) | frame | (no comment) | ? | no callee named | RetailWorldControlsDrive:real (RetailAudio::playRadio 0x352f21) | empty 1; notReached 1; real 1 |
| `RetailControlHost::stopRadio` (retail_controls.h:269) | frame | (no comment) | ? | no callee named | RetailWorldControlsDrive:real (RetailAudio::stopRadio 0x353389) | empty 1; notReached 1; real 1 |
| `RetailControlHost::nextRadioStation` (retail_controls.h:270) | frame | (no comment) | ? | no callee named | RetailWorldControlsDrive:real (RetailAudio::nextRadioStation 0x353a55) | empty 1; notReached 1; real 1 |

### K27 Level-object kinds host (Item / Checkpoint / Shop / Path callees) (32 methods; load 3, teardown 0)

Files: `port/world_host_kinds.h`, `port/world_host_kinds.cpp`. Depends on: K01, K11.
Load-reached: wantedLevel, minimap, setupItemSceneNode.
OG-195 status: all 32 K27 methods (and the two K13 rows, forwarded to the session's RetailWorldAchievements)
have a production implementation, RetailWorldKindsHost over native owners (LEVEL_OBJECT.md "OG-195"),
composed by the world session (RetailWorldSession::kindsHost, the canonical creators' RetailLevelObjectKindsHost;
`RetailWorldSessionOwners::kindHost` is gone; since OG-249 its K42 menus are the session's, over the application StateMachine). Other-cluster callees are
dependencies: K20 (RetailSpawnSeatVehicles: the Vehicle of the Player's seat), K38 / K42
(RetailWorldWantedTutorial::setTutorialIds, shared with K32) and K42 (RetailWorldKindsMenus: the StateMachine
shop menus; OG-249: the session's ShopMenus over RetailApplicationStates, each push throws naming the unported GS*Menu constructor). The Player rows reach PlayerTest::getVehicle's K04 Player host (its K07 isInCinematic part, the session's RetailWorldPlayerScript since OG-205: no vehicle).
OG-246: every CGameFactory construction carries constructScene(true)'s animator, so loopCheckpointAnimation /
animateItem read the original's list (an empty list takes the original's empty-list branch).
Oracle: tests/world_host_kinds_original.inc (port/build/reviews/OG-195/og195_oracle.py); tests
world_host_kinds, world_host_kinds_assets and retail_world_session_assets.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailLevelObjectKindsHost::cameraPosition` (retail_level_object_kinds.h:53) | frame | `CameraManager::getInstance` 0x332539; `Checkpoint::Update` 0x2f76f1; `Item::Update` 0x2fc749 | CameraManager | cited: retail_camera.h:26 retailCameraInitialFov; retail_player_camera.h:41 RetailPlayerCameraHost::enterPlayerMode | RetailWorldKindsHost:real (RetailCameraManager camera node position) | notReached 1; real 1; real 1 (world_host_kinds, world_session_assets) |
| `RetailLevelObjectKindsHost::minimap` (retail_level_object_kinds.h:56) | load | `Application::GetInstance` 0x2d528d; `Application::GetInstance0x2d528d` | Application | callee not cited natively (class port: none (application statics)) | RetailWorldKindsHost:real (the application RetailHud MiniMap (CHudManager +0x88)) | real 2; real 1 (world_host_kinds, world_session_assets) |
| `RetailLevelObjectKindsHost::loopCheckpointAnimation` (retail_level_object_kinds.h:61) | frame | `Checkpoint::grabSceneNode` 0x2f763d; `ISceneNode::getAnimators` 0x272915; `Transformation::grabSceneNode` 0x3078b1 | Checkpoint | cited: retail_level_object_kinds.h:172 RetailCheckpointObject::grabSceneNode; retail_level_object_kinds.h:134 RetailTransformation::grabSceneNode | RetailWorldKindsHost:real (RetailTimeline setClip(0) / setLoop(true) of the first RetailColladaAnimator; an empty list skips, 0x2f764e) | notReached 1; real 1; real 1 (world_host_kinds, world_host_kinds_assets, world_session_assets) |
| `RetailLevelObjectKindsHost::tutorialsEnabled` (retail_level_object_kinds.h:63) | frame | `Checkpoint::enable` 0x2f7569 | Checkpoint | cited: retail_level_object_kinds.h:175 RetailCheckpointObject::enable; retail_mission_lifecycle.h:5 ? | RetailWorldKindsHost:real (ScriptManager +0x4e: the session's K29 host byte, OG-254) | notReached 1; real 1; real 1 (world_host_kinds, world_session_assets) |
| `RetailLevelObjectKindsHost::missionFailureCount` (retail_level_object_kinds.h:64) | frame | `Mission::failureCount` 0x335ca5; `ScriptManager::getMission` 0x33d08d; `Mission::failureCount0x335ca5` | Mission | cited: retail_mission_lifecycle.h:108 RetailMission::failureCount | RetailWorldKindsHost:real (the session RetailMission::failureCount) | notReached 1; real 1; real 1 (world_host_kinds, world_session_assets) |
| `RetailLevelObjectKindsHost::inCinematic` (retail_level_object_kinds.h:65) | frame | `ScriptManager::isInCinematic` 0x33d04d; `ScriptManager::isInCinematic0x33d04d` | ScriptManager | cited: retail_mission.cpp:1246 cinematicState; retail_script_vm.h:354 RetailScriptVm::isInCinematic | RetailWorldKindsHost:real (RetailSessionHost::inCinematic) | notReached 1; real 1; real 1 (world_host_kinds, world_session_assets) |
| `RetailLevelObjectKindsHost::setTutorialIds` (retail_level_object_kinds.h:66) | frame | `MenuManager::setTutorialIds` 0x2e3e8d; `MenuManager::setTutorialIds0x2e3e8d` | MenuManager | cited: vulkan.cpp:3015 showWantedTutorial | RetailWorldKindsHost:real (K38 / K42 dependency RetailWorldWantedTutorial::setTutorialIds) | notReached 1; real 1; real 1 (world_host_kinds) |
| `RetailLevelObjectKindsHost::menuDepth` (retail_level_object_kinds.h:67) | frame | `MenuManager::getDepth` 0x2e465d; `MenuManager::getDepth0x2e465d` | MenuManager | cited: retail_menu.h:9 ?; retail_mission.h:225 RetailMissionHooks::int32_t | RetailWorldKindsHost:real (RetailMenuManager::getDepth) | notReached 1; real 1; real 1 (world_host_kinds) |
| `RetailLevelObjectKindsHost::menuPopAll` (retail_level_object_kinds.h:68) | frame | `MenuManager::popAll` 0x2e6461 | MenuManager | cited: retail_menu.cpp:583 RetailMenuManager::popAll; retail_menu.h:10 ? | RetailWorldKindsHost:real (RetailMenuManager::popAll(false)) | notReached 1; real 1; real 1 (world_host_kinds) |
| `RetailLevelObjectKindsHost::menuPushTutorial` (retail_level_object_kinds.h:69) | frame | `MenuManager::push` 0x2e64bd | MenuManager | cited: retail_menu.cpp:541 RetailMenuManager::push; retail_menu.h:10 ? | RetailWorldKindsHost:real (RetailMenuManager::push("Tutorial", true)) | notReached 1; real 1; real 1 (world_host_kinds) |
| `RetailLevelObjectKindsHost::playerClosestShopIs` (retail_level_object_kinds.h:71) | frame | `Shop::Update` 0x305f5d; `Shop::trigger` 0x305e29 | Shop | cited: retail_level_object_kinds.h:204 RetailShopObject::update; retail_level_object_kinds_shop.cpp:1 ? | RetailWorldKindsHost:real (RetailPlayerObject::closestShop == the host Shop view) | notReached 1; real 1; real 1 (world_session_assets) |
| `RetailLevelObjectKindsHost::playerPosition` (retail_level_object_kinds.h:72) | frame | player +4 vt+0x30 | (virtual vt+0x30) | no callee named | RetailWorldKindsHost:real (RetailPlayerObject::getPosition) | notReached 1; real 1; real 1 (world_session_assets) |
| `RetailLevelObjectKindsHost::setClosestShop` (retail_level_object_kinds.h:73) | frame | `PlayerTest::setClosestShop` 0x301091 | PlayerTest | cited: retail_player_object.h:188 RetailPlayerObject::setClosestShop | RetailWorldKindsHost:real (RetailPlayerObject::setClosestShop over the host RetailPlayerShop view) | notReached 1; real 1; real 1 (world_session_assets) |
| `RetailLevelObjectKindsHost::playerFlags` (retail_level_object_kinds.h:74) | frame | PlayerTest +0xf0 | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailWorldKindsHost:real (RetailCharacter::flags240 (PlayerTest +0xf0)) | notReached 1; throw 1; real 1 (world_session_assets) |
| `RetailLevelObjectKindsHost::playerDriving` (retail_level_object_kinds.h:75) | frame | player +4 vt+0xbc | (virtual vt+0xbc) | no callee named | RetailWorldKindsHost:real (RetailPlayerObject::getVehicle (thunk 0x30121c) != NULL) | notReached 1; throw 1; real 1 (world_session_assets: K07 dependency) |
| `RetailLevelObjectKindsHost::playerHasVehicle` (retail_level_object_kinds.h:76) | frame | player vt+0x1c | (virtual vt+0x1c) | no callee named | RetailWorldKindsHost:real (RetailPlayerObject::getVehicle != NULL) | notReached 1; throw 1; real 1 (world_session_assets: K07 dependency) |
| `RetailLevelObjectKindsHost::vehiclePosition` (retail_level_object_kinds.h:77) | frame | vehicle GetPosition | Shop | no callee named (class port: retail_level_object_kinds.h RetailShopObject) | RetailWorldKindsHost:real (RetailVehicle::getPosition via the K20 seat view) | notReached 1; throw 1; real 1 (world_session_assets: K07 dependency) |
| `RetailLevelObjectKindsHost::vehicleHealth` (retail_level_object_kinds.h:78) | frame | vehicle vt+0x50 | (virtual vt+0x50) | no callee named | RetailWorldKindsHost:real (RetailVehicle tuning health (+0x398) via the K20 seat view) | notReached 1; throw 1; real 1 (world_session_assets: K07 dependency) |
| `RetailLevelObjectKindsHost::vehicleMaxHealth` (retail_level_object_kinds.h:79) | frame | vehicle vt+0x4c | (virtual vt+0x4c) | no callee named | RetailWorldKindsHost:real (RetailVehicle tuning maxHealth (+0x394) via the K20 seat view) | notReached 1; throw 1; real 1 (world_session_assets: K07 dependency) |
| `RetailLevelObjectKindsHost::vehicleRepairPrice` (retail_level_object_kinds.h:80) | frame | vehicle +0xc0 | Shop | no callee named (class port: retail_level_object_kinds.h RetailShopObject) | RetailWorldKindsHost:real (RetailVehicle tuning repairPrice (+0xc0) via the K20 seat view) | notReached 1; throw 1; real 1 (world_session_assets: K07 dependency) |
| `RetailLevelObjectKindsHost::richAsCroesus` (retail_level_object_kinds.h:81) | frame | `PlayerTest::isRichAsCroesus` 0x300de5 | PlayerTest | cited: retail_weapon_manager.h:6 ? | RetailWorldKindsHost:real (RetailPlayerWeaponState::richAsCroesus (+0x1a0)) | notReached 1; throw 1; real 1 (world_session_assets) |
| `RetailLevelObjectKindsHost::playerCash` (retail_level_object_kinds.h:82) | frame | PlayerTest +0x1a4 | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailWorldKindsHost:real (RetailPlayerWeaponState::cash (+0x1a4)) | notReached 1; throw 1; real 1 (world_session_assets) |
| `RetailLevelObjectKindsHost::setRepairCost` (retail_level_object_kinds.h:83) | frame | `MenuManager::setRepairCost` 0x2e3eb5 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | RetailWorldKindsHost:real (RetailMenuManager::repairCost (+0x50)) | notReached 1; throw 1; real 1 (world_host_kinds) |
| `RetailLevelObjectKindsHost::pushCarRentalMenu` (retail_level_object_kinds.h:84) | frame | `StateMachine::pushState` | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | RetailWorldKindsHost:real (K42 dependency RetailWorldKindsMenus (pushState<GSCarRentalMenu> 0x305d35); OG-249: the session's ShopMenus, RetailApplicationStates throws at GSCarRentalMenu() 0x2e12dd) | notReached 1; throw 1; real 1 (world_host_kinds) |
| `RetailLevelObjectKindsHost::pushWeaponShopMenu` (retail_level_object_kinds.h:85) | frame | `StateMachine::pushState` | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | RetailWorldKindsHost:real (K42 dependency RetailWorldKindsMenus (pushState<GSWeaponShopMenu> 0x305cd9); OG-249: the session's ShopMenus, RetailApplicationStates throws at GSWeaponShopMenu() 0x2e3bfd) | notReached 1; throw 1; real 1 (world_host_kinds) |
| `RetailLevelObjectKindsHost::pushCarRepairMenu` (retail_level_object_kinds.h:86) | frame | `StateMachine::pushState` | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | RetailWorldKindsHost:real (K42 dependency RetailWorldKindsMenus (pushState<GSCarRepairMenu> 0x305cf9); OG-249: the session's ShopMenus, RetailApplicationStates throws at GSCarRepairMenu() 0x2e16c5) | notReached 1; throw 1; real 1 (world_host_kinds) |
| `RetailLevelObjectKindsHost::scriptMessage` (retail_level_object_kinds.h:89) | frame | `ScriptManager::message` 0x33e8c1 | ScriptManager | cited: retail_mission.cpp:802 retailMissionMessage | RetailWorldKindsHost:real (ScriptManager::message: RetailMission::message over the K30 host) | notReached 1; throw 1; real 1 (world_host_kinds) |
| `RetailLevelObjectKindsHost::wantedLevel` (retail_level_object_kinds.h:91) | load | `WantedLevelManager::getInstance` 0x2dba05; `WantedLevelManager::getInstance0x2dba05` | WantedLevelManager | cited: retail_session.h:239 RetailSessionHost::wantedInstance | RetailWorldKindsHost:real (the session WantedLevelManager +8) | real 1; recorded 1; real 1 (world_host_kinds, world_session_assets) |
| `RetailLevelObjectKindsHost::setupItemSceneNode` (retail_level_object_kinds.h:98) | load | `Item::setupSceneNode` 0x2fc2e5; `LevelObject::setupSceneNode` 0x316845; `SceneNodeManager::findOrCreatePool` 0x32268d | Item | cited: retail_level_object_kinds.h:231 RetailItem::setupSceneNode; retail_scene_pool.cpp:369 RetailGameBillboardFactory::RetailGameBillboardFactory | RetailWorldKindsHost:real (retailItemSetupSceneNode over the session pools and the host CGameBillboardFactory) | mixed 1; recorded 1; real 1 (world_host_kinds_assets, world_session_assets) |
| `RetailLevelObjectKindsHost::animateItem` (retail_level_object_kinds.h:101) | frame | `Item::animate` 0x2fcb9d | Item | callee not cited natively (class port: retail_level_object_kinds.h RetailItem) | RetailWorldKindsHost:real (RetailTimeline setLoop(true) / jumpTo(startTime) of the first animator; an empty list returns, 0x2fcbb4) | notReached 1; real 1; real 1 (world_host_kinds) |
| `RetailLevelObjectKindsHost::placeItemBillboard` (retail_level_object_kinds.h:104) | frame | `Item::grabSceneNode` 0x2fcc2c; `?` 0x2fcca4 | Item | callee not cited natively (class port: retail_level_object_kinds.h RetailItem) | RetailWorldKindsHost:real (billboard root setScale / setPosition / updateAbsolutePosition(false)) | mixed 1; notReached 1; real 1 (world_host_kinds, world_host_kinds_assets) |
| `RetailLevelObjectKindsHost::showItemBillboard` (retail_level_object_kinds.h:107) | frame | `Item::show` 0x2fc56d | Item | cited: retail_level_object_kinds.h:240 RetailItem::show | RetailWorldKindsHost:real (CustomBillboardSceneNode state and root setVisible(true)) | notReached 1; real 1; real 1 (world_host_kinds_assets) |

### K28 Script game world (ScriptManager::loadGame / resetGame callees) and script game manager (23 methods; load 11, teardown 0)

Files: `port/world_host_script_game.cpp`. Depends on: K04, K13.
OG-239 status: `RetailWorldSession` owns `RetailWorldScriptGame` (`scriptGame()`, the K02 boundary's script
game) over a bound `RetailWorldSessionScriptGameOwners`, the HUD MiniMap, the application
`RetailFailureCutsceneStatics` and the K14 `playerWeapons` / K04 `playerRespawn` dependencies;
`RetailWorldSessionOwners::scriptGameWorld` is gone. K13 is resolved per call (RetailScriptGameOwners::achievements).
Load-reached by loadScript -> loadGame(!continuing) at step 11.

**OG-192 status.** `RetailWorldScriptGame` (world_host_script_game.h) is the production
RetailScriptGameWorld: all 17 world methods are bound to native owners (rows below). The six
RetailScriptGameManager methods were already production in the session (OG-171,
retail_session.cpp `RetailSessionHost::ScriptGame`). Owners are resolved per call through
`RetailScriptGameOwners` (production: `RetailWorldSessionScriptGameOwners` over RetailWorldSession).
Other-cluster callees are constructor dependencies: K14 `RetailPlayerWeaponHost` (PlayerTest::switchWeapon's
CHudManager / Character / NPC callees), K04 `RetailPlayerRespawn` (PlayerTest::Respawn 0x3049e5, SaveGame
block 4) and K13 `RetailWorldAchievements`. GSFailure::s_bCutscene* got one owner,
`RetailFailureCutsceneStatics`. Ported functions added to native owners: RetailCharacter::setAnimationByName
(0x2f14f9), retailScriptManagerDisplayOnMinimap (0x33e975), RetailShopObject::lock (0x306341),
RetailAchievementState::statCount / hasNewCompletedAchievements (0x34505d) / popCompletedAchievement
(0x345c1d), RetailSessionHost::wantedTutorialShown (s_bTutoWantedLevel). The test
tests/world_host_script_game.cpp replays the 26 OG-171 og171_oracle.py cases through the production
world over native owners: 23 match the original digests and the 3 shipped-save cases match the raw
digests of the OG-192 review's og192_real_queue.py (the original AchievementManager queue code
executed; tests/world_host_script_game_original.inc). RetailAchievementState reads GSLoading::s_bGameLoaded
live (constructor-flag semantics removed; RetailWorldLoader::gameLoadedWord).
OG-151 duplicates: vulkan.cpp `CityRender::wanted` (both CityRender structs) holds a second
WantedLevelManager::s_bTutoWantedLevel and `CityRender::achievements` a second AchievementManager.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailScriptGameManager::missionIdle` (retail_script_vm.h:469) | frame | `ScriptManager::missionIdle` 0x33d2e1; `Mission::idle` 0x3365a5 | ScriptManager | session (OG-171): retail_session.cpp ScriptGame::missionIdle (RetailMission::idle) | retail_session.cpp RetailSessionHost::ScriptGame::missionIdle | real 1 |
| `RetailScriptGameManager::setWantedLevel` (retail_script_vm.h:470) | frame | `WantedLevelManager::getInstance` 0x2dba05 | WantedLevelManager | session (OG-171): RetailSessionHost::wantedInstance +8 | retail_session.cpp RetailSessionHost::ScriptGame::setWantedLevel | real 1 |
| `RetailScriptGameManager::processWantedLevel` (retail_script_vm.h:471) | frame | `WantedLevelManager::_processWantedLevel` 0x342e05 | WantedLevelManager | session (OG-171): RetailWantedLevelManager::processWantedLevel | retail_session.cpp RetailSessionHost::ScriptGame::processWantedLevel | real 1 |
| `RetailScriptGameManager::resetScripts` (retail_script_vm.h:473) | frame | The Script loop (retailResetGameScriptLoop over the manager' | ScriptManager | session (OG-171): RetailScriptExecution::reset (retailResetGameScriptLoop) | retail_session.cpp RetailSessionHost::ScriptGame::resetScripts | real 1 |
| `RetailScriptGameManager::findScript` (retail_script_vm.h:474) | frame | `ScriptManager::findScript` 0x33d021 | ScriptManager | session (OG-171): RetailScriptVm::scriptCount | retail_session.cpp RetailSessionHost::ScriptGame::findScript | real 1 |
| `RetailScriptGameManager::completeScript` (retail_script_vm.h:475) | frame | `Script::setState` 0x33922d | ScriptManager | session (OG-171): RetailScriptExecution::unlock (Script::setState(2)) | retail_session.cpp RetailSessionHost::ScriptGame::completeScript | real 1 |
| `RetailScriptGameWorld::firstGameObject` (retail_script_vm.h:485) | load | `GameObjectManager::GetFirst` 0x314ff5 | GameObjectManager | ported: RetailGameObjectManagerLists::first(0) over GS3DStuff::s_gom (OG-192) | world_host_script_game.h RetailWorldScriptGame::firstGameObject | real 2 |
| `RetailScriptGameWorld::nextGameObject` (retail_script_vm.h:486) | load | (no comment) | ? | ported: RetailGameObjectListEntity::next (LevelObject +0xc) (OG-192) | world_host_script_game.h RetailWorldScriptGame::nextGameObject | real 2 |
| `RetailScriptGameWorld::objectCategory` (retail_script_vm.h:487) | load | `LevelObject::s_type` | LevelObject | ported: RetailLevelObjectTables::category[cachedMetatype] (OG-192) | world_host_script_game.h RetailWorldScriptGame::objectCategory | real 2 |
| `RetailScriptGameWorld::displayOnMinimap` (retail_script_vm.h:488) | frame | `ScriptManager::displayOnMinimap` 0x33e975 | ScriptManager | ported: retail_level_object.h retailScriptManagerDisplayOnMinimap over retailDisplayOnMinimap / RetailMiniMap (OG-192) | world_host_script_game.h RetailWorldScriptGame::displayOnMinimap | notReached 1; real 1 |
| `RetailScriptGameWorld::setSceneNodeVisible` (retail_script_vm.h:489) | frame | LevelObject +0x10, vt+0x50 | LevelObject | ported: RetailLevelObject::sceneNode root setVisible (OG-192) | world_host_script_game.h RetailWorldScriptGame::setSceneNodeVisible | notReached 1; real 1 |
| `RetailScriptGameWorld::shopLock` (retail_script_vm.h:490) | frame | `Shop::lock` 0x306341 | Shop | ported: retail_level_object_kinds.h RetailShopObject::lock 0x306341 (OG-192) | world_host_script_game.h RetailWorldScriptGame::shopLock | notReached 1; real 1 |
| `RetailScriptGameWorld::playerMaxHealth` (retail_script_vm.h:491) | load | (PlayerTest +4) vt+0x4c (getMaxHealth) | PlayerTest | ported: RetailCharacter::getMaxHealth 0x2f146d on the step-9 RetailPlayerObject (OG-192) | world_host_script_game.h RetailWorldScriptGame::playerMaxHealth | real 2 |
| `RetailScriptGameWorld::setPlayerHealth` (retail_script_vm.h:492) | load | PlayerTest +0xe0 store | PlayerTest | ported: RetailCharacter::setHealth (+0xe0) (OG-192) | world_host_script_game.h RetailWorldScriptGame::setPlayerHealth | real 2 |
| `RetailScriptGameWorld::setPlayerCash` (retail_script_vm.h:493) | load | `PlayerTest::setCash` 0x300ded | PlayerTest | ported: retail_weapon_manager.h retailPlayerSetCash 0x300ded (OG-192) | world_host_script_game.h RetailWorldScriptGame::setPlayerCash | empty 1; real 1 |
| `RetailScriptGameWorld::playerSwitchWeapon` (retail_script_vm.h:494) | load | `PlayerTest::switchWeapon` 0x3016b5 | PlayerTest | ported: retailPlayerSwitchWeapon 0x3016b5; its callees are the K14 RetailPlayerWeaponHost dependency (OG-192) | world_host_script_game.h RetailWorldScriptGame::playerSwitchWeapon | empty 1; real 1 |
| `RetailScriptGameWorld::setPlayerActiveContextArmor` (retail_script_vm.h:495) | frame | PlayerTest +0x1fc[+0x1ac] raw store | PlayerTest | ported: RetailPlayerObject::contextArmor[context()] (contexts outside 0..1 throw) (OG-192) | world_host_script_game.h RetailWorldScriptGame::setPlayerActiveContextArmor | notReached 1; real 1 |
| `RetailScriptGameWorld::setFlag` (retail_script_vm.h:496) | load | the seven tutorial / cutscene statics | ? | ported: RetailLevelObjectKindsGlobals::tutoCallContact, RetailSessionHost::wantedTutorialShown, RetailFailureCutsceneStatics, RetailControlManager::cameraTutorialShown / sniperTutorialShown (OG-192) | world_host_script_game.h RetailWorldScriptGame::setFlag | empty 1; real 1 |
| `RetailScriptGameWorld::lockAllWeapons` (retail_script_vm.h:497) | load | `WeaponManager::lockAllWeapons` 0x3319a1 | WeaponManager | ported: RetailWeaponManager::lockAllWeapons 0x3319a1 (OG-192) | world_host_script_game.h RetailWorldScriptGame::lockAllWeapons | empty 1; real 1 |
| `RetailScriptGameWorld::resetNumMissionStat` (retail_script_vm.h:498) | load | `AchievementManager::resetNumMissionSt` 0x344ff1; `AchievementManager::resetNumMissionStat` 0x344ff1 | AchievementManager | ported: K13 RetailWorldAchievements -> RetailAchievementState::resetNumMissionStat 0x344ff1 (OG-192) | world_host_script_game.h RetailWorldScriptGame::resetNumMissionStat | empty 1; real 1 |
| `RetailScriptGameWorld::playerSetAnimation` (retail_script_vm.h:501) | load | `PlayerTest::GetPlayer` 0x300dc9 | PlayerTest | ported: retail_character.h RetailCharacter::setAnimationByName 0x2f14f9 (OG-192) | world_host_script_game.h RetailWorldScriptGame::playerSetAnimation | empty 1; real 1 |
| `RetailScriptGameWorld::loadAndApplySave` (retail_script_vm.h:504) | frame | `SaveGame::LoadAndApply` 0x34425d; `SaveGame::LoadAndApply` 0x34425d; `SaveGame::GetDefaultFilename` 0x343f65 | SaveGame | ported: retail_save.h loadAndApplyRetailGame over the save directory Gangstar2.sav (OG-192) | world_host_script_game.h RetailWorldScriptGame::loadAndApplySave | notReached 1; real 1 |
| `RetailScriptGameWorld::saveWorld` (retail_script_vm.h:507) | frame | LoadAndApply's callees outside ScriptManager (all of RetailS | ScriptManager | ported: RetailWorldScriptGame::SaveWorld (RetailWeaponSaveTarget + PlayerTest / statics / RetailAchievementState; Respawn is the K04 RetailPlayerRespawn dependency) (OG-192) | world_host_script_game.h RetailWorldScriptGame::saveWorld | notReached 1; real 1 |

### K29 ScriptManager host (RetailScriptManagerHost) (35 methods; load 0, teardown 0)

Files: `port/world_host_script_manager.cpp`. Depends on: K28.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailScriptManagerHost::vehicleNameAnimation` (retail_mission.h:336) | frame | vehicleNameAnimation->animation | ? | no callee named | - | real 1 |
| `RetailScriptManagerHost::vehicleNameAnimationOver` (retail_mission.h:337) | frame | `AnimObject::IsAnimOver` 0x349445 | AnimObject | cited: retail_hud.h:150 RetailAnimObject::isAnimOver; retail_mission_production.h:36 RetailMissionClock::load | - | real 1 |
| `RetailScriptManagerHost::updateVehicleNameAnimation` (retail_mission.h:338) | frame | `AnimObject::Update` 0x349639 | AnimObject | cited: retail_hud.h:149 RetailAnimObject::update; retail_mission_production.h:36 RetailMissionClock::load | - | recorded 1 |
| `RetailScriptManagerHost::setVehicleNameAnimation` (retail_mission.h:339) | frame | `AnimObject::SetAnim` | AnimObject | callee not cited natively (class port: retail_hud.h RetailAnimObject) | - | recorded 1 |
| `RetailScriptManagerHost::setText` (retail_mission.h:340) | frame | `MenuManager::setText` | MenuManager | cited: menu_runtime.h:48 MenuRuntime::setText; retail_hud.h:46 RetailHudCommand::? | - | recorded 1 |
| `RetailScriptManagerHost::textId` (retail_mission.h:341) | frame | `MenuManager::getTextId` 0x2e3f31 | MenuManager | cited: retail_menu.cpp:356 RetailMenuManager::getTextId; retail_menu.h:8 ? | - | real 1 |
| `RetailScriptManagerHost::playerVehicleNameText` (retail_mission.h:342) | frame | `PlayerTest::getVehicle` 0x301231 | PlayerTest | cited: retail_player_object.h:202 RetailPlayerObject::getVehicle | - | real 1 |
| `RetailScriptManagerHost::cinematicState` (retail_mission.h:343) | frame | ScriptManager +16 | ScriptManager | no callee named (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | - | real 1 |
| `RetailScriptManagerHost::setInCutscene` (retail_mission.h:344) | frame | bIsInCutscene = true | ? | no callee named | - | empty 1 |
| `RetailScriptManagerHost::updateSkipButton` (retail_mission.h:345) | frame | skipButton->update(0.0) | ? | no callee named | - | empty 1 |
| `RetailScriptManagerHost::skipButtonTouched` (retail_mission.h:346) | frame | getTouchIDInitiatedInRegion(skip region) != -1 | ? | no callee named | - | real 1 |
| `RetailScriptManagerHost::checkScreenPress` (retail_mission.h:347) | frame | `ScriptManager::checkScreenPress` 0x33f4c9 | ScriptManager | cited: vulkan.cpp:3139 screenPressed | - | recorded 1 |
| `RetailScriptManagerHost::setBarsAnimation` (retail_mission.h:348) | frame | cinematicBars->SetAnim(id, 0) | ? | no callee named | - | recorded 1 |
| `RetailScriptManagerHost::barsAnimation` (retail_mission.h:349) | frame | cinematicBars->animation | ? | no callee named | - | real 1 |
| `RetailScriptManagerHost::barsAnimationOver` (retail_mission.h:350) | frame | cinematicBars->IsAnimOver | ? | no callee named | - | real 1 |
| `RetailScriptManagerHost::updateBars` (retail_mission.h:351) | frame | cinematicBars->Update | ? | no callee named | - | recorded 1 |
| `RetailScriptManagerHost::setManagerState` (retail_mission.h:352) | frame | `ScriptManager::setState` 0x33f1ed | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | - | recorded 1 |
| `RetailScriptManagerHost::playerFlags` (retail_mission.h:353) | frame | PlayerTest flags240 | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | - | real 1 |
| `RetailScriptManagerHost::playerUnknown424` (retail_mission.h:354) | frame | PlayerTest unknown424 byte | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | - | real 1 |
| `RetailScriptManagerHost::missionState` (retail_mission.h:355) | frame | `Mission::getState` 0x335c99 | Mission | cited: retail_mission_lifecycle.h:106 RetailMission::getState | - | real 1 |
| `RetailScriptManagerHost::enterFailure` (retail_mission.h:358) | frame | `Mission::idle` 0x3365a5 | Mission | cited: retail_mission_lifecycle.h:4 ?; retail_mission_lifecycle.h:99 RetailMission::idle | - | recorded 1 |
| `RetailScriptManagerHost::missionUpdate` (retail_mission.h:359) | frame | `Mission::update` 0x3365f1 | Mission | cited: retail_mission_lifecycle.h:4 ?; retail_mission_lifecycle.h:95 RetailMission::update | - | recorded 1 |
| `RetailScriptManagerHost::hasNewCompletedAchievements` (retail_mission.h:360) | frame | AchievementManager | AchievementManager | no callee named (class port: retail_achievements.h RetailAchievementState) | - | real 1 |
| `RetailScriptManagerHost::showNextAchievement` (retail_mission.h:361) | frame | pop, SetAchievement, widget 10 Show/UpdateLocalization, soun | ? | no callee named | - | recorded 1 |
| `RetailScriptManagerHost::hideAchievement` (retail_mission.h:362) | frame | widget 10 Hide(true) | ? | no callee named | - | recorded 1 |
| `RetailScriptManagerHost::tutorialsEnabled` (retail_mission.h:363) | frame | ScriptManager +78 | ScriptManager | K29: the +0x4e byte RetailWorldScriptManagerHost owns (ctor value 1; OG-254 single owner) | RetailWorldScriptManagerHost:real | real 1 |
| `RetailScriptManagerHost::menuDepth` (retail_mission.h:364) | frame | `MenuManager::getDepth` 0x2e465d | MenuManager | cited: retail_menu.h:9 ?; retail_mission.h:225 RetailMissionHooks::int32_t | - | real 1 |
| `RetailScriptManagerHost::hudMessageDisplayed` (retail_mission.h:365) | frame | `CHudManager::isAnyMessageDisplayed` 0x2e7639 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | real 1 |
| `RetailScriptManagerHost::playerFlag383` (retail_mission.h:366) | frame | PlayerTest flag383 | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | - | real 1 |
| `RetailScriptManagerHost::hudWeaponVisible` (retail_mission.h:367) | frame | `CHudManager::isWeaponVisible` 0x323635 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | real 1 |
| `RetailScriptManagerHost::showWeaponTutorial` (retail_mission.h:369) | frame | `CHudManager::blink` 0x323705 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | recorded 1 |
| `RetailScriptManagerHost::introAnimation` (retail_mission.h:370) | frame | introAnimation->animation | ? | no callee named | - | real 1 |
| `RetailScriptManagerHost::introAnimationOver` (retail_mission.h:371) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailScriptManagerHost::updateIntroAnimation` (retail_mission.h:372) | frame | (no comment) | ? | no callee named | - | recorded 1 |
| `RetailScriptManagerHost::updateRevive` (retail_mission.h:373) | frame | revive && revive->update(); true deletes it | ? | no callee named | - | real 1 |

### K30 Mission host (Mission::idle / update callees) (33 methods; load 1, teardown 0)

Files: `port/world_host_mission.h`, `port/world_host_mission.cpp`. Depends on: K28, K11, K13, K01 / K02
(session owners); K12 (sound), K31 (Reward host), K33 (condition targets), K41 (SaveGame source) and the
application screen size are constructor dependencies (RetailWorldMissionDependencies).
OG-217 status: all 33 methods have a production implementation, RetailWorldMissionHost over native owners
(MISSIONS.md "OG-217"), composed by the world session (RetailWorldSession::missionHost, the K02 boundary's
missionHost). loadScript (step 11) runs Mission::idle and resetGame's PlayerTest::switchWeapon on the
session's K14 hosts (OG-210) and completes (rig answers only: K17 inCinematic, two K42 findText). Duplicates: vulkan.cpp CityMissionHost implements the
same interface over the city playback (OG-151; method-by-method analysis in MISSIONS.md "OG-217").

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailMissionHost::clearInCutscene` (retail_mission_lifecycle.h:30) | frame | bIsInCutscene = false | ? | no callee named | RetailWorldMissionHost:real (bIsInCutscene (application byte)); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 1; notReached 1; real 2; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::sampleAndSave` (retail_mission_lifecycle.h:31) | frame | `SaveGame::GetDefaultFilename` 0x343f65 | SaveGame | callee not cited natively (class port: retail_save.h RetailSaveGame) | RetailWorldMissionHost:real (RetailSaveGame over the K41 RetailSaveSource); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::setText` (retail_mission_lifecycle.h:32) | load | `MenuManager::setText` 0x2e564d | MenuManager | cited: menu_runtime.h:48 MenuRuntime::setText; retail_hud.h:46 RetailHudCommand::? | RetailWorldMissionHost:real (RetailMenuManager::setText); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 3; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::setTouchScreenInputs` (retail_mission_lifecycle.h:33) | frame | `CameraManager::setTouchScreenInputs` 0x331de5 | CameraManager | callee not cited natively (class port: retail_camera.h RetailCameraManager) | RetailWorldMissionHost:real (RetailCameraManager::setTouchScreenInputs); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::loadIntroSprite` (retail_mission_lifecycle.h:36) | frame | delete introSprite; introSprite = new ASprite(name); MakeIma | ? | no callee named | RetailWorldMissionHost:real (readRetailSprite + AnimObject::Reset / SetPosition body); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::setIntroAnimation` (retail_mission_lifecycle.h:37) | frame | `AnimObject::SetAnim` 0x3493d9 | AnimObject | cited: retail_hud.h:148 RetailAnimObject::setAnim; retail_mission_production.h:35 RetailMissionClock::? | RetailWorldMissionHost:real (RetailAnimObject::setAnim); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::restartIntroAnimation` (retail_mission_lifecycle.h:38) | frame | `AnimObject::Restart` 0x3493cd | AnimObject | cited: retail_mission_production.h:36 RetailMissionClock::load | RetailWorldMissionHost:real (AnimObject::Restart body); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::introAnimation` (retail_mission_lifecycle.h:39) | frame | introAnimation.animation (+0x10) | ? | no callee named | RetailWorldMissionHost:real (Mission +0x30); CityMissionHost (vulkan.cpp duplicate, OG-151) | notReached 1; real 4; real 1 (world_host_mission_assets) |
| `RetailMissionHost::introAnimationOver` (retail_mission_lifecycle.h:40) | frame | `AnimObject::IsAnimOver` 0x349445 | AnimObject | cited: retail_hud.h:150 RetailAnimObject::isAnimOver; retail_mission_production.h:36 RetailMissionClock::load | RetailWorldMissionHost:real (RetailAnimObject::isAnimOver); CityMissionHost (vulkan.cpp duplicate, OG-151) | notReached 1; real 4; real 1 (world_host_mission_assets) |
| `RetailMissionHost::updateIntroAnimation` (retail_mission_lifecycle.h:41) | frame | `AnimObject::Update` 0x349639 | AnimObject | cited: retail_hud.h:149 RetailAnimObject::update; retail_mission_production.h:36 RetailMissionClock::load | RetailWorldMissionHost:real (RetailAnimObject::update); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::drawIntroAnimation` (retail_mission_lifecycle.h:42) | frame | `AnimObject::Draw` 0x34950d | AnimObject | cited: retail_hud.h:151 RetailAnimObject::draw; retail_mission_production.h:36 RetailMissionClock::load | RetailWorldMissionHost:real (RetailAnimObject::draw, recorded (takeDraws)); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::soundStop` (retail_mission_lifecycle.h:43) | frame | `SoundManager::stop` 0x353375 | SoundManager | cited: retail_audio.cpp:1251 RetailAudio::playRadio; retail_audio.h:354 RetailAudio::stop | RetailWorldMissionHost:real (K12 RetailWorldSound, OG-199); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::playPriorityAudio` (retail_mission_lifecycle.h:44) | frame | `SoundManager::playPriorityAudio` 0x3537cd | SoundManager | cited: retail_audio.cpp:1128 beginCutscene; retail_audio.h:343 RetailAudio::playPriority | RetailWorldMissionHost:real (K12 RetailWorldSound, OG-199); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::playSound` (retail_mission_lifecycle.h:46) | frame | `SoundManager::playEx` 0x352b69 | SoundManager | cited: retail_audio.cpp:1068 type; retail_audio.h:337 RetailAudio::play | RetailWorldMissionHost:real (K12 RetailWorldSound, OG-199); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::hudVisible` (retail_mission_lifecycle.h:47) | frame | `CHudManager::isVisible` 0x3235d5 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | RetailWorldMissionHost:real (K11 RetailWorldHud::isVisible); CityMissionHost (vulkan.cpp duplicate, OG-151) | notReached 1; real 4; real 1 (world_host_mission_assets) |
| `RetailMissionHost::hideHud` (retail_mission_lifecycle.h:48) | frame | `CHudManager::hide` 0x323d69 | CHudManager | cited: retail_hud.h:291 Frame::hide | RetailWorldMissionHost:real (K11 RetailWorldHud::hide); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::showHud` (retail_mission_lifecycle.h:49) | frame | `CHudManager::show` 0x3235b1 | CHudManager | cited: retail_hud.h:290 Frame::show; vulkan.cpp:3132 resetWantedLevel | RetailWorldMissionHost:real (K11 RetailWorldHud::show); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::resetWantedLevel` (retail_mission_lifecycle.h:50) | frame | `WantedLevelManager::resetWantedLevel` 0x342f7d | WantedLevelManager | cited: retail_wanted.h:67 RetailWantedLevelManager::resetWantedLevel; vulkan.cpp:3136 resetWantedLevel | RetailWorldMissionHost:real (RetailSessionHost::resetWantedLevel); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 1; notReached 1; real 2; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::screenPressed` (retail_mission_lifecycle.h:51) | frame | `ScriptManager::checkScreenPress` 0x33f4c9 | ScriptManager | cited: vulkan.cpp:3139 screenPressed | RetailWorldMissionHost:real (checkScreenPress body over TouchScreenBase); CityMissionHost (vulkan.cpp duplicate, OG-151) | notReached 1; real 4; real 1 (world_host_mission_assets) |
| `RetailMissionHost::blockingCommandsSkipped` (retail_mission_lifecycle.h:52) | frame | `ScriptManager::areBlockingCommandsSkipped` 0x33d03d | ScriptManager | cited: retail_script_vm.h:353 RetailScriptVm::areBlockingCommandsSkipped; vulkan.cpp:3142 blockingCommandsSkipped | RetailWorldMissionHost:real (RetailScriptVm::areBlockingCommandsSkipped (session)); CityMissionHost (vulkan.cpp duplicate, OG-151) | notReached 1; real 4; real 1 (world_host_mission_assets) |
| `RetailMissionHost::inCinematic` (retail_mission_lifecycle.h:53) | frame | `ScriptManager::isInCinematic` 0x33d04d | ScriptManager | cited: retail_mission.cpp:1246 cinematicState; retail_script_vm.h:354 RetailScriptVm::isInCinematic | RetailWorldMissionHost:real (RetailSessionHost::inCinematic); CityMissionHost (vulkan.cpp duplicate, OG-151) | notReached 1; real 4; real 1 (world_host_mission_assets) |
| `RetailMissionHost::unloadAllSounds` (retail_mission_lifecycle.h:54) | frame | `nativeUnloadAllSounds` 0x2d232d | ? | callee not cited natively | RetailWorldMissionHost:real (K12 RetailWorldSound, OG-199); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 1; notReached 1; real 2; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::clearPhotoTargets` (retail_mission_lifecycle.h:55) | frame | `PlayerTest::clearPhotoTargets` 0x301061 | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailWorldMissionHost:real (PlayerTest +0x1e4 clear body); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 1; notReached 1; real 2; recorded 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::addCash` (retail_mission_lifecycle.h:56) | frame | `PlayerTest::addCash` 0x301389 | PlayerTest | cited: vulkan.cpp:3157 setMessage | RetailWorldMissionHost:real (PlayerTest::addCash body, RetailReward::setMessage (K31 host)); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 1; notReached 1; real 1; recorded 1; throw 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::recordMissionCash` (retail_mission_lifecycle.h:57) | frame | `AchievementManager::recordMissionCash` 0x345b65 | AchievementManager | callee not cited natively (class port: retail_achievements.h RetailAchievementState) | RetailWorldMissionHost:real (K13 RetailAchievementState); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 1; notReached 1; real 1; recorded 1; throw 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::recordMissionEnded` (retail_mission_lifecycle.h:58) | frame | `AchievementManager::recordMissionEnded` 0x3459dd | AchievementManager | callee not cited natively (class port: retail_achievements.h RetailAchievementState) | RetailWorldMissionHost:real (K13 RetailAchievementState); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 1; notReached 1; real 1; recorded 1; throw 1; real 1 (world_host_mission_assets) |
| `RetailMissionHost::ambientSound` (retail_mission_lifecycle.h:59) | frame | `PlayerTest::getAmbientSound` 0x300e0d | PlayerTest | cited: retail_player_object.h:187 RetailPlayerObject::getAmbientSound; vulkan.cpp:3177 ambientSound | RetailWorldMissionHost:real (RetailPlayerObject::getAmbientSound); CityMissionHost (vulkan.cpp duplicate, OG-151) | notReached 1; real 4; real 1 (world_host_mission_assets) |
| `RetailMissionHost::evaluateCondition` (retail_mission_lifecycle.h:61) | frame | `IMissionCondition::evaluate` | Mission | cited: retail_mission.h:512 Hud::evaluate; retail_mission.h:557 RetailMissionConditions::size | RetailWorldMissionHost:real (RetailMissionConditionSlots (K33 targets)); CityMissionHost (vulkan.cpp duplicate, OG-151) | notReached 1; real 4; real 1 (world_host_mission_assets) |
| `RetailMissionHost::conditionCause` (retail_mission_lifecycle.h:62) | frame | `IMissionCondition::cause` 0x336a6d | Mission | cited: retail_side_mission.h:356 RetailMissionConditionDriveWell::cause | RetailWorldMissionHost:real (RetailMissionConditionSlots); CityMissionHost (vulkan.cpp duplicate, OG-151) | notReached 1; real 4; real 1 (world_host_mission_assets) |
| `RetailMissionHost::drawCondition` (retail_mission_lifecycle.h:63) | frame | `IMissionCondition::draw` | Mission | cited: retail_mission.h:600 Frame::beginDraw | RetailWorldMissionHost:real (RetailMissionConditionSlots); CityMissionHost (vulkan.cpp duplicate, OG-151) | notReached 1; real 4; real 1 (world_host_mission_assets) |
| `RetailMissionHost::deleteCondition` (retail_mission_lifecycle.h:64) | frame | delete conditions[index] (vt+4) | ? | no callee named | RetailWorldMissionHost:real (RetailMissionConditionSlots); CityMissionHost (vulkan.cpp duplicate, OG-151) | notReached 1; real 4; real 1 (world_host_mission_assets) |
| `RetailMissionHost::screenDimensions` (retail_mission_lifecycle.h:65) | frame | `Application::GetScreenDimensions` 0x2d483d | Application | callee not cited natively (class port: none (application statics)) | RetailWorldMissionHost:real (application screen size (dependency)); CityMissionHost (vulkan.cpp duplicate, OG-151) | notReached 1; real 4; real 1 (world_host_mission_assets) |
| `RetailMissionHost::drawRectangle` (retail_mission_lifecycle.h:67) | frame | `IVideoDriver::draw2DRectangle` | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailWorldMissionHost:real (recorded draw2DRectangle (takeDraws)); CityMissionHost (vulkan.cpp duplicate, OG-151) | empty 2; notReached 1; real 1; recorded 1; real 1 (world_host_mission_assets) |

### K31 Revive / reward / mission manager hosts (39 methods; load 0, teardown 0)

Files: `port/world_host_mission_flow.cpp`. Depends on: K30.
vulkan.cpp CityReviveHost / CityRewardHost / CityMissionHost: consolidation targets.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailRewardHost::inCinematic` (retail_mission_lifecycle.h:221) | frame | `ScriptManager::isInCinematic` 0x33d04d | ScriptManager | cited: retail_mission.cpp:1246 cinematicState; retail_script_vm.h:354 RetailScriptVm::isInCinematic | CityRewardHost:real | real 2 |
| `RetailRewardHost::setAnimation` (retail_mission_lifecycle.h:222) | frame | `AnimObject::SetAnim` 0x3493d9 | AnimObject | cited: retail_hud.h:148 RetailAnimObject::setAnim; retail_mission_production.h:35 RetailMissionClock::? | CityRewardHost:real | real 2 |
| `RetailRewardHost::updateAnimation` (retail_mission_lifecycle.h:223) | frame | animation->Update (AnimObject vt+0) | ? | no callee named | CityRewardHost:real | real 2 |
| `RetailRewardHost::animationOver` (retail_mission_lifecycle.h:224) | frame | `AnimObject::IsAnimOver` 0x349445 | AnimObject | cited: retail_hud.h:150 RetailAnimObject::isAnimOver; retail_mission_production.h:36 RetailMissionClock::load | CityRewardHost:real | real 2 |
| `RetailRewardHost::setCash` (retail_mission_lifecycle.h:225) | frame | `Cash::SetCash` 0x3279f1 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | CityRewardHost:real | real 2 |
| `RetailRewardHost::showCash` (retail_mission_lifecycle.h:226) | frame | cash->show (Cash vt+0x10) | (virtual vt+0x10) | no callee named | CityRewardHost:real | real 2 |
| `RetailRewardHost::hideCash` (retail_mission_lifecycle.h:227) | frame | cash->hide (Cash vt+0xc) | (virtual vt+0xc) | no callee named | CityRewardHost:real | real 2 |
| `RetailReviveHost::wantedLevel` (retail_mission_lifecycle.h:250) | frame | `Revive::Revive` 0x338e79 | Mission | cited: retail_mission_lifecycle.h:7 ?; retail_mission_lifecycle.h:279 RetailRevive::RetailRevive | CityReviveHost:real | real 1 |
| `RetailReviveHost::playerCash` (retail_mission_lifecycle.h:251) | frame | PlayerTest +0x1a4 | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | CityReviveHost:real | real 1 |
| `RetailReviveHost::setCash` (retail_mission_lifecycle.h:252) | frame | `Cash::SetCash` 0x3279f1 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | CityReviveHost:real | real 1 |
| `RetailReviveHost::placeCash` (retail_mission_lifecycle.h:253) | frame | `Cash::AlignLeft` 0x327a4d; `Cash::SetPosition` 0x3279e9 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | CityReviveHost:empty | real 1 |
| `RetailReviveHost::subCash` (retail_mission_lifecycle.h:254) | frame | `PlayerTest::subCash` 0x30189d | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | CityReviveHost:real | real 1 |
| `RetailReviveHost::setPlayerCash` (retail_mission_lifecycle.h:256) | frame | `PlayerTest::setCash` 0x300ded | PlayerTest | cited: retail_weapon_manager.h:6 ?; retail_weapon_manager.h:408 RetailPlayerWeaponHost::retailPlayerSetCash | CityReviveHost:real | real 1 |
| `RetailReviveHost::lockAllWeapons` (retail_mission_lifecycle.h:257) | frame | `WeaponManager::lockAllWeapons` 0x3319a1 | WeaponManager | cited: retail_weapon_manager.h:335 RetailWeaponManager::lockAllWeapons | CityReviveHost:throw | real 1 |
| `RetailReviveHost::clearContextArmor` (retail_mission_lifecycle.h:258) | frame | `PlayerTest::setContextArmor` | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | CityReviveHost:real | real 1 |
| `RetailReviveHost::skipButtonVisible` (retail_mission_lifecycle.h:259) | frame | `ScriptManager::isSkipButtonVisible` 0x33d071 | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | CityReviveHost:real | real 1 |
| `RetailReviveHost::hideSkipButton` (retail_mission_lifecycle.h:260) | frame | `ScriptManager::hideSkipButton` 0x33d195 | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | CityReviveHost:throw | real 1 |
| `RetailReviveHost::scriptState` (retail_mission_lifecycle.h:261) | frame | `Script::getState` 0x3390e1 | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | CityReviveHost:mixed | real 1 |
| `RetailReviveHost::lockSwitchWeapon` (retail_mission_lifecycle.h:262) | frame | `PlayerTest::lockSwitchWeapon` 0x300e6d | PlayerTest | cited: retail_weapon_manager.h:6 ?; retail_weapon_manager.h:412 RetailPlayerWeaponHost::retailPlayerLockSwitchWeapon | CityReviveHost:real | real 1 |
| `RetailReviveHost::unlockSwitchWeapon` (retail_mission_lifecycle.h:263) | frame | `PlayerTest::unlockSwitchWeapon` 0x300e79 | PlayerTest | cited: retail_weapon_manager.h:7 ?; retail_weapon_manager.h:413 RetailPlayerWeaponHost::retailPlayerUnlockSwitchWeapon | CityReviveHost:real | real 1 |
| `RetailReviveHost::switchHudWeapon` (retail_mission_lifecycle.h:264) | frame | `CHudManager::switchWeapon` 0x3238ad | CHudManager | cited: retail_weapon_manager.h:8 ? | CityReviveHost:throw | real 1 |
| `RetailReviveHost::cash` (retail_mission_lifecycle.h:265) | frame | `Cash::GetCash` 0x3279f5 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | CityReviveHost:real | real 1 |
| `RetailReviveHost::showCash` (retail_mission_lifecycle.h:266) | frame | cash->show (Cash vt+0x10) | (virtual vt+0x10) | no callee named | CityReviveHost:real | real 1 |
| `RetailReviveHost::animation` (retail_mission_lifecycle.h:267) | frame | AnimObject +0x10 | ? | no callee named | CityReviveHost:real | real 1 |
| `RetailReviveHost::setAnimation` (retail_mission_lifecycle.h:268) | frame | `AnimObject::SetAnim` 0x3493d9 | AnimObject | cited: retail_hud.h:148 RetailAnimObject::setAnim; retail_mission_production.h:35 RetailMissionClock::? | CityReviveHost:real | real 1 |
| `RetailReviveHost::animationOver` (retail_mission_lifecycle.h:269) | frame | `AnimObject::IsAnimOver` 0x349445 | AnimObject | cited: retail_hud.h:150 RetailAnimObject::isAnimOver; retail_mission_production.h:36 RetailMissionClock::load | CityReviveHost:real | real 1 |
| `RetailReviveHost::updateAnimation` (retail_mission_lifecycle.h:270) | frame | Update (vt+0) | ? | no callee named | CityReviveHost:real | real 1 |
| `RetailReviveHost::clearTextString` (retail_mission_lifecycle.h:271) | frame | `MenuManager::setText` 0x2e51fd; `MenuManager::setText` | MenuManager | cited: menu_runtime.h:48 MenuRuntime::setText; retail_hud.h:46 RetailHudCommand::? | CityReviveHost:real | real 1 |
| `RetailReviveHost::keepWeaponsCost` (retail_mission_lifecycle.h:272) | frame | `WeaponManager::getKeepWeaponsWhenBustedCost` 0x331a09 | WeaponManager | cited: retail_weapon_manager.h:319 RetailWeaponManager::getKeepWeaponsWhenBustedCost | CityReviveHost:throw | real 1 |
| `RetailReviveHost::richAsCroesus` (retail_mission_lifecycle.h:273) | frame | `PlayerTest::isRichAsCroesus` 0x300de5 | PlayerTest | cited: retail_weapon_manager.h:6 ? | CityReviveHost:throw | real 1 |
| `RetailReviveHost::pushBustedMenu` (retail_mission_lifecycle.h:274) | frame | `StateMachine::pushState` | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | CityReviveHost:throw | real 1 |
| `RetailMissionManagerHost::playerFlags` (retail_mission_production.h:75) | frame | `PlayerTest::flags240` | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | CityMissionHost:real | real 1 |
| `RetailMissionManagerHost::playerUnknown424` (retail_mission_production.h:76) | frame | PlayerTest +424 (busted) | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | CityMissionHost:real | real 1 |
| `RetailMissionManagerHost::enterFailure` (retail_mission_production.h:79) | frame | `Mission::idle` 0x3365a5 | Mission | cited: retail_mission_lifecycle.h:4 ?; retail_mission_lifecycle.h:99 RetailMission::idle | CityMissionHost:real | recorded 1 |
| `RetailMissionManagerHost::rewindRunningScripts` (retail_mission_production.h:80) | frame | `ScriptManager::rewindRunningScripts` 0x33ec05 | ScriptManager | cited: retail_script_vm.h:349 RetailScriptVm::rewindRunningScripts | CityMissionHost:empty | recorded 1 |
| `RetailMissionManagerHost::introAnimation` (retail_mission_production.h:81) | frame | introAnimation->animation | ? | no callee named | CityMissionHost:real | real 1 |
| `RetailMissionManagerHost::introAnimationOver` (retail_mission_production.h:82) | frame | introAnimation->IsAnimOver | ? | no callee named | CityMissionHost:real | real 1 |
| `RetailMissionManagerHost::updateIntroAnimation` (retail_mission_production.h:83) | frame | introAnimation->Update | ? | no callee named | CityMissionHost:real | recorded 1 |
| `RetailMissionManagerHost::updateRevive` (retail_mission_production.h:84) | frame | revive && revive->update(); true deletes it | ? | no callee named | CityMissionHost:real | recorded 1 |

### K32 Wanted level and drive-well condition hosts (25 methods; load 0, teardown 0)

Files: `port/world_host_wanted.h`, `port/world_host_wanted.cpp`. Depends on: K11, K13, K38 / K42 (tutorial), K34
(script vehicle lookup), K01 / K02 (session owners), all constructor dependencies.
OG-219 status: all 25 methods have a production implementation. The 13 RetailWantedHost methods are
RetailWorldWantedHost, the session boundary's wantedWorld (WANTED.md "OG-219"). The 12 RetailDriveWellHost
methods are RetailDriveWellSlot::State (retail_mission.cpp, OG-166) over RetailWorldDriveWellVehicles<RetailVehicle>
(RetailTravelHooks::driveWellVehicle). OG-219 ported the Vehicle +511 store (RetailVehicle::setStopFlags).
Duplicates: vulkan.cpp CityWantedHost duplicates RetailWorldWantedHost over CityRender copies (OG-151). The
retail_mission.h RetailWantedState::NativeHost fallback is removed: an unbound state throws, tests bind
tests/retail_wanted_test_host.h. OG-239: the world session composes RetailWorldWantedHost over its K11
RetailWorldHud and K13 RetailWorldAchievements (RetailWorldSession::wantedHost); step 9 switchPlayerContext0
passes resetWantedLevel and CHudManager::switchWeapon(0) and stops at K14
RetailWeaponManagerHost::characterSceneNode.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailDriveWellHost::vehicleHealth` (retail_side_mission.h:332) | frame | `Vehicle::getHealth` (vt+0x50) 0x307b69 | Vehicle | native: retail_mission.h RetailDriveWellVehicleOf (RetailVehicle::tuning().health) | RetailDriveWellSlot::State:real (`RetailDriveWellVehicle::health`) | real 1 (world_host_wanted_test) |
| `RetailDriveWellHost::vehicleFlags511` (retail_side_mission.h:333) | frame | Vehicle +511 (bit 1, value 2: a pedestrian was run over; 0x336e42 ldrb) | Vehicle | native: RetailVehicle::stopFlags | RetailDriveWellSlot::State:real (`RetailDriveWellVehicle::flags511`) | real 1 (world_host_wanted_test) |
| `RetailDriveWellHost::setVehicleFlags511` (retail_side_mission.h:334) | frame | Vehicle +511 store: `+511 &= ~2` (0x3370b4 bics, 0x3370b6 strb) | Vehicle | native: RetailVehicle::setStopFlags (OG-219 port) | RetailDriveWellSlot::State:real (`RetailDriveWellVehicle::setFlags511`) | real 1 (world_host_wanted_test) |
| `RetailDriveWellHost::vehicleSpeed` (retail_side_mission.h:335) | frame | `Vehicle::GetSpeed` (vt+0x58) 0x307ba5 | Vehicle | native: RetailVehicle::getSpeedKmh | RetailDriveWellSlot::State:real (`RetailDriveWellVehicle::speedKmh`) | real 1 (world_host_wanted_test) |
| `RetailDriveWellHost::wheelContacts` (retail_side_mission.h:336) | frame | Vehicle +506..+509 | Vehicle | native: RetailVehicle::wheelContacts | RetailDriveWellSlot::State:real (`RetailDriveWellVehicle::wheelContacts`) | real 1 (world_host_wanted_test) |
| `RetailDriveWellHost::skidAmount` (retail_side_mission.h:337) | frame | Vehicle +648 | Vehicle | native: RetailVehicle::skid | RetailDriveWellSlot::State:real (`RetailDriveWellVehicle::skid`) | real 1 (world_host_wanted_test) |
| `RetailDriveWellHost::wantedLevel` (retail_side_mission.h:338) | frame | WantedLevelManager +8 | WantedLevelManager | native: RetailWantedState::level (the session's) | RetailDriveWellSlot::State:real | real 1 (world_host_wanted_test) |
| `RetailDriveWellHost::showSpyGauge` (retail_side_mission.h:339) | frame | `CHudManager::showSpyGauge` 0x323841 | CHudManager | RetailHud::showSpyGauge (OG-242; +152 RetailHud::spyGauge) | RetailDriveWellSlot::State:real (forwards to the bound RetailSpyGaugeHud) | real 1 (world_host_wanted_test, world_host_spy_gauge_test) |
| `RetailDriveWellHost::useDriveWellBackground` (retail_side_mission.h:340) | frame | `CHudManager::useDriveWellBGInSpyGauge` 0x323831 | CHudManager | RetailHud::useDriveWellBGInSpyGauge (OG-242) | RetailDriveWellSlot::State:real | real 1 (world_host_spy_gauge_test) |
| `RetailDriveWellHost::useSpyBackground` (retail_side_mission.h:341) | frame | `CHudManager::useSpyBGInSpyGauge` 0x323811 | CHudManager | RetailHud::useSpyBGInSpyGauge (OG-242) | RetailDriveWellSlot::State:real | real 1 (world_host_spy_gauge_test) |
| `RetailDriveWellHost::setSpyGauge` (retail_side_mission.h:342) | frame | `Gauge::setPercentage` 0x327f91 (CHudManager +0x98) | CHudManager | RetailHud::setSpyGaugePercentage (OG-242; RetailHudSpyGauge::setPercentage) | RetailDriveWellSlot::State:real | real 1 (world_host_spy_gauge_test) |
| `RetailDriveWellHost::log` (retail_side_mission.h:344) | frame | printf(retailDriveWellLog[kind], value) | libc | native: std::printf or RetailMissionHooks::driveWellLog | RetailDriveWellSlot::State:real | real 1 (world_host_wanted_test) |
| `RetailWantedHost::raise` (retail_wanted.h:32) | frame | `EventManager::raise` 0x35494d | EventManager | native: RetailEventManager::raise (the session's, RetailWorldWantedSession::events) | RetailWorldWantedHost:real (the session binds its WantedLevelManager to it, OG-240) | real 1 (world_host_wanted_test) |
| `RetailWantedHost::attach` (retail_wanted.h:34) | frame | `EventManager::attach` 0x354a01 | EventManager | native: RetailEventManager::attach with RetailSessionHost::wantedReceiver | RetailWorldWantedHost:real (as raise) | real 1 (world_host_wanted_test) |
| `RetailWantedHost::detach` (retail_wanted.h:35) | frame | EventManager::detach (WantedLevelManager::clean 0x342ad5) | EventManager | native: RetailEventManager::detach with RetailSessionHost::wantedReceiver | RetailWorldWantedHost:real (as raise) | real 1 (world_host_wanted_test) |
| `RetailWantedHost::meterSetWantedLevel` (retail_wanted.h:38) | frame | CHudManager +164 WantedMeter::setWantedLevel (inline; stores only values <= 5) | CHudManager | K11: RetailWorldHud::hud().wanted (RetailHudWantedMeter::setWantedLevel) | RetailWorldWantedHost:real | real 1 (world_host_wanted_test) |
| `RetailWantedHost::meterResetTimer` (retail_wanted.h:39) | frame | WantedMeter::resetTimer (inline, +80 = 0; resetWantedLevel 0x342f7d / update 0x342fc9) | CHudManager | K11: RetailHudWantedMeter::resetTimer | RetailWorldWantedHost:real (reached by step 9 switchPlayerContext0) | real 1 (world_host_wanted_test) |
| `RetailWantedHost::meterSetTimer` (retail_wanted.h:40) | frame | WantedMeter +80 store (update 0x342fc9) | CHudManager | K11: RetailHudWantedMeter::timer | RetailWorldWantedHost:real | real 1 (world_host_wanted_test) |
| `RetailWantedHost::inCinematic` (retail_wanted.h:42) | frame | `ScriptManager::isInCinematic` 0x33d04d | ScriptManager | native: RetailSessionHost::inCinematic | RetailWorldWantedHost:real | real 1 (world_host_wanted_test) |
| `RetailWantedHost::scriptTutorialsArmed` (retail_wanted.h:43) | frame | ScriptManager +0x4e (+78): ScriptManager ctor 0x33cfc6 stores 1; Menus::OptionGameSettings::Notify 0x2eb036 / 0x2eb062 and Preferences::LoadAndApply block 3 (0x343c16 store 1, 0x343c5c store 0) write it | ScriptManager | K29: RetailWorldScriptManagerHost::tutorialsEnabled, the byte's single owner (OG-254), through RetailWorldWantedSession::scriptTutorialsArmed | RetailWorldWantedHost:real | real 1 (world_host_wanted_test, world_session_assets) |
| `RetailWantedHost::showWantedTutorial` (retail_wanted.h:46) | frame | `MenuManager::setTutorialIds` 0x2e3e8d; `StateMachine::getInstance` 0x2d44c5 ->pushState<GSBlockingTutorial> 0x3391f1 | MenuManager | dependency: RetailWorldWantedTutorial (K38 / K42) | RetailWorldWantedHost:real (forwards to the dependency) | real 1 (world_host_wanted_test) |
| `RetailWantedHost::playerContextWord` (retail_wanted.h:48) | frame | `PlayerTest::GetPlayer` 0x300dc9 +428 | PlayerTest | native: RetailWorldSessionBoundary::playerContext | RetailWorldWantedHost:real | real 1 (world_host_wanted_test) |
| `RetailWantedHost::recordWantedLevel` (retail_wanted.h:50) | frame | `AchievementManager::recordWantedLevel` 0x345989 | AchievementManager | K13: RetailWorldAchievements::state().recordWantedLevel | RetailWorldWantedHost:real | real 1 (world_host_wanted_test) |
| `RetailWantedHost::recordBadgesEscaped` (retail_wanted.h:51) | frame | `AchievementManager::recordBadgesEscaped` 0x345a59 | AchievementManager | K13: RetailWorldAchievements::state().recordBadgesEscaped | RetailWorldWantedHost:real | real 1 (world_host_wanted_test) |
| `RetailWantedHost::copCountMessage` (retail_wanted.h:53) | frame | printf "%i cops: +1 foot cop\n" .. "%i cops: -1 cop car\n" (.rodata 0x4329e0..0x432a28) | libc | native: std::printf (retailWantedCopCountFormats) or the owners' print sink | RetailWorldWantedHost:real | real 1 (world_host_wanted_test) |

### K33 Script VM host S1: level objects, GOM, items, shops, paths (31 methods; load 0, teardown 0)

Files: `port/world_host_script_objects.cpp`. Depends on: K28.
RetailMissionScriptHost answers via RetailMissionHooks/RetailTravelHooks bound in vulkan.cpp.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailScriptHost::gameObjects` (retail_script_vm.h:71) | frame | `GameObjectManager::GetFirst` 0x314ff5; `LevelObject::next` | GameObjectManager | callee not cited natively (class port: retail_game_object_manager.h RetailGameObjectManager) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::isEnabled` (retail_script_vm.h:78) | frame | `LevelObject::isEnabled` 0x31683d | LevelObject | cited: retail_ai.cpp:1027 RetailAiNpcBinding::isEnabled; retail_mission.h:103 RetailTravelHooks::bool | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::enable` (retail_script_vm.h:79) | frame | `LevelObject::enable` 0x316f55 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::disable` (retail_script_vm.h:80) | frame | `LevelObject::disable` 0x316e81 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::isDead` (retail_script_vm.h:81) | frame | `LevelObject::isDead` 0x2f74f5 | LevelObject | cited: retail_level_object.h:143 RetailLevelObject::isDead | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::showHighlight` (retail_script_vm.h:82) | frame | `LevelObject::showHighlight` 0x316d09 | LevelObject | cited: retail_level_object.h:128 RetailLevelObject::showHighlight; vulkan.cpp:8069 bindMissionLifecycle | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::isPhotographed` (retail_script_vm.h:83) | frame | `LevelObject::isPhotographed` 0x2f1441 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::metatype` (retail_script_vm.h:84) | frame | `LevelObject::GetMetatype` 0x316a51 | LevelObject | cited: retail_level_object.h:142 RetailLevelObject::metatype | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::stop` (retail_script_vm.h:85) | frame | `LevelObject::Stop` 0x316839; `PlayerTest::Stop` 0x301a3d | LevelObject | cited: retail_character.cpp:413 setAnimation; retail_vehicle.cpp:627 SetLinearVelocity | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::position` (retail_script_vm.h:87) | frame | `LevelObject::GetPosition` 0x31684d | LevelObject | cited: retail_actor_floor.h:11 RetailActorFloorState::retailActorCachedPosition; retail_level_object.cpp:136 std::runtime_error | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::rotation` (retail_script_vm.h:88) | frame | `LevelObject::GetRotation` 0x316899 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::setPosition` (retail_script_vm.h:89) | frame | `LevelObject::SetPosition` 0x316861 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::setRotation` (retail_script_vm.h:90) | frame | `LevelObject::SetRotation` 0x316881 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::front` (retail_script_vm.h:91) | frame | `LevelObject::GetFront` 0x31782d | LevelObject | cited: retail_level_object.cpp:156 std::runtime_error; retail_level_object.h:118 RetailLevelObject::getRight | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::materialId` (retail_script_vm.h:92) | frame | `LevelObject::GetMatID` 0x316831 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::triangleId` (retail_script_vm.h:93) | frame | `LevelObject::GetTriID` 0x317825 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::objectFlags` (retail_script_vm.h:99) | frame | LevelObject +4 | LevelObject | no callee named (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::setObjectFlags` (retail_script_vm.h:100) | frame | LevelObject +4 | LevelObject | no callee named (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::setAnimation` (retail_script_vm.h:102) | frame | `LevelObject::setAnimation` 0x2f7505 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::setNextAnimation` (retail_script_vm.h:105) | frame | `LevelObject::setNextAnimation` 0x2f7509 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::setNextAnimationIndex` (retail_script_vm.h:108) | frame | `LevelObject::setNextAnimation` 0x2f750d | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::setAnimationSpeedMultiplier` (retail_script_vm.h:111) | frame | `LevelObject::setAnimationSpeedMultiplier` 0x2f7501 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::pathSize` (retail_script_vm.h:170) | frame | `Path::getSize` 0x300b11 | Path | callee not cited natively (class port: retail_level_object_kinds.h RetailPath) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::shopLock` (retail_script_vm.h:175) | frame | `Shop::lock` 0x306341 | Shop | callee not cited natively (class port: retail_level_object_kinds.h RetailShopObject) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::shopUnlock` (retail_script_vm.h:176) | frame | `Shop::unlock` 0x3060dd | Shop | callee not cited natively (class port: retail_level_object_kinds.h RetailShopObject) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::shopTrigger` (retail_script_vm.h:177) | frame | `Shop::trigger` 0x305e29 | Shop | cited: retail_level_object_kinds.h:205 RetailShopObject::trigger; retail_level_object_kinds_shop.cpp:1 ? | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::shopTriggered` (retail_script_vm.h:178) | frame | `Shop::triggered` 0x305ccd | Shop | cited: retail_mission.h:106 RetailTravelHooks::bool | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::lockTarget` (retail_script_vm.h:179) | frame | `Lock::getInstance` 0x2fd1cd | Lock | callee not cited natively (class port: none (Lock 0x2fd079 not ported)) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::placeItem` (retail_script_vm.h:236) | frame | `Item::place` 0x2fc5d1 | Item | callee not cited natively (class port: retail_level_object_kinds.h RetailItem) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::removeAllPlacedItems` (retail_script_vm.h:237) | frame | `Item::removeAllPlacedItems` 0x2fc425 | Item | callee not cited natively (class port: retail_level_object_kinds.h RetailItem) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::lrand48` (retail_script_vm.h:242) | frame | libc lrand48 (opcode 37) | ? | no callee named | RetailMissionScriptHost:throw | recorded 1; throw 1 |

### K34 Script VM host S2: vehicles (22 methods; load 0, teardown 0)

Files: `port/world_host_script_vehicles.cpp`. Depends on: K33, K09.
OG-221 status: all 22 methods have a production body in the plain part `RetailWorldScriptVehicles`
(world_host_script_vehicles.h) that the K33 RetailScriptHost facade forwards to (same names and
signatures). Fields are the native RetailVehicle's (+344 aiFlags, +140 setAiTarget, +188 unknown188, +776
setAiSpeed, +240 kind240, +421 / +901 state(), +511 stopFlags, +506..+509 wheelContacts, +648 skid, +920
tuning().health then the Script's i2f); the Vehicle methods are RetailVehicle's (getPathToFollow,
getCurrentWaypoint, setPathToFollow, loopPathToFollow, driveToLocation, explode, startDriving); Vehicle::setSpeed
and PhysicAttributes::Init are the K09 RetailSpawnVehicleCallees / RetailSpawnPhysicCallees
(RetailWorldVehiclePhysics; `retailWorldSessionScriptVehicleOwners` binds the session's). Native identity
adaptation: vehiclePath recovers the Path handle of Vehicle +300 from the GameObjectManager lists (the
RetailPath whose waypoints() the vehicle keeps). tests/world_host_script_vehicles.cpp replays original
execution (tests/world_host_script_vehicles_original.inc, port/build/reviews/OG-221/og221_oracle.py).

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailScriptHost::initPhysics` (retail_script_vm.h:95) | frame | `PhysicAttributes::Init` 0x3200f9 | PhysicAttributes | callee not cited natively (class port: retail_actor_physics.h / retail_height.h (RetailPhysicAttributes paths)) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::vehicleFlags` (retail_script_vm.h:146) | frame | ---- Vehicle ---- Vehicle +344 | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::setVehicleFlags` (retail_script_vm.h:147) | frame | Vehicle +344 | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::setVehicleAiTarget` (retail_script_vm.h:148) | frame | Vehicle +140 | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehicleCruiseSpeed` (retail_script_vm.h:149) | frame | Vehicle +188 | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::setVehicleTargetSpeed` (retail_script_vm.h:150) | frame | Vehicle +776 | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehicleAiState` (retail_script_vm.h:151) | frame | Vehicle +240 | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehicleExploding` (retail_script_vm.h:152) | frame | Vehicle +421 byte | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::vehicleExplosionFinished` (retail_script_vm.h:153) | frame | Vehicle +901 bool | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::vehicleEventFlags` (retail_script_vm.h:154) | frame | Vehicle +511 byte | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::setVehicleEventFlags` (retail_script_vm.h:155) | frame | Vehicle +511 byte | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehicleWheelContacts` (retail_script_vm.h:156) | frame | Vehicle +506..+509 | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehicleSkid` (retail_script_vm.h:157) | frame | Vehicle +648 | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehiclePath` (retail_script_vm.h:158) | frame | `Vehicle::getPathToFollow` 0x307f29 | Vehicle | cited: retail_vehicle.h:456 RetailVehicle::pathToFollow | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehicleWaypoint` (retail_script_vm.h:159) | frame | `Vehicle::getCurrentWaypoint` 0x307f39 | Vehicle | cited: retail_vehicle.h:458 RetailVehicle::getCurrentWaypoint | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehicleSetPath` (retail_script_vm.h:160) | frame | `Vehicle::setPathToFollow` 0x307f69 | Vehicle | cited: retail_vehicle.h:455 RetailVehicle::setPathToFollow | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehicleLoopPath` (retail_script_vm.h:161) | frame | `Vehicle::loopPathToFollow` 0x307f41 | Vehicle | cited: retail_vehicle.h:459 RetailVehicle::loopPathToFollow | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehicleSetSpeed` (retail_script_vm.h:163) | frame | `Vehicle::setSpeed` 0x30bccd | Vehicle | callee not cited natively (class port: retail_vehicle.h RetailVehicle) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehicleDriveTo` (retail_script_vm.h:164) | frame | `Vehicle::driveToLocation` 0x3093f1 | Vehicle | cited: retail_vehicle.h:451 RetailVehicle::driveToLocation | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehicleExplode` (retail_script_vm.h:165) | frame | `Vehicle::explode` 0x3130a1 | Vehicle | cited: retail_deformation.h:127 RetailDeformationMesh::storeCarDamageWeight; retail_mission.h:109 RetailTravelHooks::bool | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::vehicleStartDriving` (retail_script_vm.h:166) | frame | `Vehicle::startDriving` 0x311149 | Vehicle | cited: retail_vehicle.h:437 RetailVehicle::startDriving | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::vehicleHealth` (retail_script_vm.h:167) | frame | `Vehicle::getHealth` 0x307b69 | Vehicle | cited: retail_mission.h:467 ? | RetailMissionScriptHost:throw | recorded 1; throw 1 |

### K35 Script VM host S3: NPCs, characters, AI (26 methods; load 0, teardown 0)

Files: `port/world_host_script_npcs.cpp`. Depends on: K33, K17, K21.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailScriptHost::vehicle` (retail_script_vm.h:114) | frame | `Character::getVehicle` 0x2f1459 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::setTurnDirection` (retail_script_vm.h:118) | frame | `Character::setTurnDirection` 0x2f2119 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::startTurn` (retail_script_vm.h:119) | frame | `Character::startTurn` 0x2f1781 | Character | cited: retail_character.h:191 RetailCharacter::startTurn | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::initInVehicle` (retail_script_vm.h:120) | frame | `Character::initInVehicle` 0x2f48b1 | Character | cited: retail_character.cpp:460 RetailCharacter::vehicleField | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::goToVehicle` (retail_script_vm.h:121) | frame | `Character::goToVehicle` 0x2f2ed9 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::getOutOfVehicle` (retail_script_vm.h:123) | frame | `Character::getOutOfVehicle` 0x2f4ead | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::setFollowTarget` (retail_script_vm.h:124) | frame | Character +264 | Character | no callee named (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::setHealth` (retail_script_vm.h:125) | frame | Character +220 | Character | no callee named (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::setTarget` (retail_script_vm.h:126) | frame | `Character::SetTarget` 0x2f147d | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::setNpcFlags` (retail_script_vm.h:130) | frame | NPC +356 | NPC | no callee named (class port: retail_npc.h RetailNpc) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::npcFaction` (retail_script_vm.h:131) | frame | NPC +424 | NPC | no callee named (class port: retail_npc.h RetailNpc) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::setNpcFaction` (retail_script_vm.h:132) | frame | NPC +424 | NPC | no callee named (class port: retail_npc.h RetailNpc) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::npcCategory` (retail_script_vm.h:133) | frame | NPC +428 | NPC | no callee named (class port: retail_npc.h RetailNpc) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::setNpcSearchOrigin` (retail_script_vm.h:134) | frame | NPC +360 | NPC | no callee named (class port: retail_npc.h RetailNpc) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::setNpcChaseVehicle` (retail_script_vm.h:135) | frame | NPC +320 | NPC | no callee named (class port: retail_npc.h RetailNpc) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::npcSetWeapon` (retail_script_vm.h:136) | frame | `NPC::SetWeapon` 0x2fda11 | NPC | cited: retail_npc.h:193 RetailNpc::setWeapon | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::npcEquipWeapon` (retail_script_vm.h:137) | frame | `NPC::equipWeapon` 0x2fe269 | NPC | cited: retail_npc.h:319 LoadedWords::?; retail_npc.h:387 RetailNpcCombatContext::retailNpcEquipWeapon | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::npcSetPath` (retail_script_vm.h:138) | frame | `NPC::setPathToFollow` 0x2fd539 | NPC | cited: retail_npc.h:188 RetailNpc::setPathToFollow | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::npcPath` (retail_script_vm.h:139) | frame | `NPC::getPathToFollow` 0x2fd4f9 | NPC | callee not cited natively (class port: retail_npc.h RetailNpc) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::npcWaypoint` (retail_script_vm.h:140) | frame | `NPC::getCurrentWaypoint` 0x2fd509 | NPC | callee not cited natively (class port: retail_npc.h RetailNpc) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::npcLoopPath` (retail_script_vm.h:141) | frame | `NPC::loopPathToFollow` 0x2fd511 | NPC | cited: retail_npc.h:189 RetailNpc::loopPathToFollow | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::npcAttackTarget` (retail_script_vm.h:143) | frame | `NPC::attackTarget` 0x2fe339 | NPC | cited: retail_ai.h:368 RetailAiGlobals::~RetailAiNpcCore | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::aiAddNpc` (retail_script_vm.h:198) | frame | `AIManager::addAI` 0x340455 | AIManager | cited: retail_ai.h:343 RetailAiManager::addAI | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::aiAddVehicle` (retail_script_vm.h:199) | frame | `AIManager::addAI` 0x340305 | AIManager | cited: retail_ai.h:344 RetailAiManager::addAI | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::aiRemoveNpc` (retail_script_vm.h:200) | frame | `AIManager::removeAI` 0x3407e5 | AIManager | cited: retail_ai.h:345 RetailAiManager::removeAI | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::aiRemoveVehicle` (retail_script_vm.h:201) | frame | `AIManager::removeAI` 0x340671 | AIManager | cited: retail_ai.h:346 RetailAiManager::removeAI | RetailMissionScriptHost:throw | recorded 1; throw 1 |

### K36 Script VM host S4: player, controls, camera (19 methods; load 0, teardown 0)

Files: `port/world_host_script_player.cpp`. Depends on: K33, K04.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailScriptHost::sceneNodeVisible` (retail_script_vm.h:98) | frame | `ISceneNode::isVisible` 0x272881 | ISceneNode | callee not cited natively (class port: retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::playerFlags` (retail_script_vm.h:182) | frame | ---- PlayerTest ---- PlayerTest flags240 | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::setPlayerFlags` (retail_script_vm.h:183) | frame | PlayerTest flags240 | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::playerAddPhotoTarget` (retail_script_vm.h:185) | frame | `PlayerTest::addPhotoTarget` 0x300f49 | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::playerAttack` (retail_script_vm.h:186) | frame | `PlayerTest::attack` 0x305a1d | PlayerTest | callee not cited natively (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::playerCarState` (retail_script_vm.h:189) | frame | PlayerTest +372 (unknown372) | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::setPlayerCarState` (retail_script_vm.h:190) | frame | PlayerTest +372 | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::playerInitDriving` (retail_script_vm.h:191) | frame | `PlayerTest::initDriving` 0x301911 | PlayerTest | cited: city_view.h:686 CityCameraScene::cityCameraGoBehind; retail_player.cpp:342 setTarget | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::playerStopDriving` (retail_script_vm.h:192) | frame | `PlayerTest::stopDriving` 0x304701 | PlayerTest | cited: retail_player.cpp:299 playSound; retail_player.h:201 Owned::stopDriving | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::playerFinishedStopDriving` (retail_script_vm.h:193) | frame | `PlayerTest::finishedStopDriving` 0x301df9 | PlayerTest | cited: retail_player.cpp:324 setTouchScreenInputs; retail_player.h:202 Owned::finishedStopDriving | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::playerSwitchContext` (retail_script_vm.h:194) | frame | `PlayerTest::switchContext` 0x301a75 | PlayerTest | cited: retail_player_object.cpp:630 RetailPlayerObject::switchContext; retail_player_object.h:178 RetailPlayerObject::switchContext | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::playerAmbientSound` (retail_script_vm.h:195) | frame | `PlayerTest::getAmbientSound` 0x300e0d | PlayerTest | cited: retail_player_object.h:187 RetailPlayerObject::getAmbientSound; vulkan.cpp:3177 ambientSound | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::cameraEnterMode` (retail_script_vm.h:205) | frame | `CameraManager::enterMode` 0x3322bd | CameraManager | cited: retail_camera.cpp:706 require; retail_camera.h:299 RetailCameraManager::update | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::screenDimensions` (retail_script_vm.h:223) | frame | `Application::GetScreenDimensions` 0x2d483d | Application | callee not cited natively (class port: none (application statics)) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::unlockWeapon` (retail_script_vm.h:234) | frame | `WeaponManager::unlockWeapon` 0x331665 | WeaponManager | cited: retail_weapon_manager.h:317 RetailWeaponManager::unlockWeapon | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::weaponLimitedTo` (retail_script_vm.h:235) | frame | `WeaponManager::getWeaponLimitedTo` 0x3311d1 | WeaponManager | cited: retail_weapon_manager.h:333 RetailWeaponManager::getWeaponLimitedTo | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::setFactionAsEnemy` (retail_script_vm.h:238) | frame | `Factions::setFactionAsEnemy` 0x2fbfcd | PlayerTest | cited: retail_factions.h:7 ?; retail_factions.h:24 RetailFactions::setFactionAsEnemy | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::controlLock` (retail_script_vm.h:240) | frame | `CControlManager::lock` 0x32d1bd | CControlManager | cited: retail_controls.h:372 RetailControlManager::lock | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::controlUnlock` (retail_script_vm.h:241) | frame | `CControlManager::unlock` 0x32d445 | CControlManager | cited: retail_controls.h:373 RetailControlManager::unlock; retail_session.h:233 RetailSessionHost::unlockControls | RetailMissionScriptHost:hook | recorded 1; throw 1 |

### K37 Script VM host S5: ScriptManager / mission / race / events / wanted (27 methods; load 0, teardown 0)

Files: `port/world_host_script_flow.cpp`. Depends on: K33, K29.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailScriptHost::recordEndChapter` (retail_script_vm.h:239) | frame | `AchievementManager::recordEndChapter` 0x345a21 | AchievementManager | callee not cited natively (class port: retail_achievements.h RetailAchievementState) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::raiseNpcDespawn` (retail_script_vm.h:244) | frame | `EventManager::raise` 0x35494d | EventManager | cited: retail_events.h:66 RetailEventManager::raise; vulkan.cpp:2996 raise | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::refreshEvents` (retail_script_vm.h:245) | frame | `EventManager::refresh` 0x3548d9 | EventManager | cited: retail_events.h:63 RetailEventManager::refresh | RetailMissionScriptHost:mixed | empty 1; recorded 1 |
| `RetailScriptHost::wantedLevel` (retail_script_vm.h:256) | frame | ---- Wanted level ---- WantedLevelManager +8 | WantedLevelManager | no callee named (class port: retail_wanted.h RetailWantedLevelManager (session RetailWantedState)) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::raceReset` (retail_script_vm.h:267) | frame | `Race::reset` 0x3386c9 | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::raceEvaluate` (retail_script_vm.h:268) | frame | `Race::evaluate` 0x338891 | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::racePlayerWinner` (retail_script_vm.h:269) | frame | `Race::isPlayerWinner` 0x338639 | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::raceReady` (retail_script_vm.h:270) | frame | `Race::ready` 0x338651 | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::raceGo` (retail_script_vm.h:271) | frame | `Race::go` 0x338659 | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::raceSetPlayerPath` (retail_script_vm.h:272) | frame | `Race::setPlayerPath` 0x33875d | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::raceAddOpponent` (retail_script_vm.h:273) | frame | `Race::addOpponent` 0x3387f9 | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::missionState` (retail_script_vm.h:276) | frame | `Mission::getState` 0x335c99 | Mission | cited: retail_mission_lifecycle.h:106 RetailMission::getState | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::missionUpdate` (retail_script_vm.h:278) | frame | `Mission::update` 0x3365f1 | Mission | cited: retail_mission_lifecycle.h:4 ?; retail_mission_lifecycle.h:95 RetailMission::update | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::missionIdle` (retail_script_vm.h:279) | frame | `ScriptManager::missionIdle` 0x33d2e1; `Mission::idle` 0x3365a5 | ScriptManager | cited: retail_session.cpp:81 missionIdle; retail_mission_lifecycle.h:4 ? | RetailMissionScriptHost:mixed | recorded 2 |
| `RetailScriptHost::missionStart` (retail_script_vm.h:280) | frame | `ScriptManager::missionStart` 0x33e8e9 | ScriptManager | cited: retail_mission.cpp:773 m; vulkan.cpp:3389 beginMissionTitle | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::missionObjective` (retail_script_vm.h:281) | frame | `ScriptManager::missionObjective` 0x33e8d5 | ScriptManager | cited: retail_mission.cpp:787 objective | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::missionOver` (retail_script_vm.h:283) | frame | `ScriptManager::missionOver` 0x33e889 | ScriptManager | cited: retail_mission.cpp:812 end; vulkan.cpp:3401 completeOpeningMission | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::missionFail` (retail_script_vm.h:284) | frame | `ScriptManager::missionFail` 0x33e8ad | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::missionClearConditions` (retail_script_vm.h:285) | frame | `ScriptManager::missionClearConditions` 0x33e855 | ScriptManager | cited: city_view.cpp:2371 add; retail_mission.cpp:827 m | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::missionRegisterCondition` (retail_script_vm.h:288) | frame | `ScriptManager::missionRegisterCondition` 0x33e869 | ScriptManager | cited: city_view.cpp:2163 retailMissionRegisterCondition; retail_mission.cpp:849 retailMissionRegisterCondition | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::cinematicState` (retail_script_vm.h:289) | frame | ScriptManager +16 (cinematicState) | ScriptManager | no callee named (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::setManagerState` (retail_script_vm.h:290) | frame | `ScriptManager::setState` 0x33f1ed | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::tutorialsEnabled` (retail_script_vm.h:291) | frame | ScriptManager +78 (unknown78) | ScriptManager | no callee named (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::screenPressed` (retail_script_vm.h:292) | frame | ScriptManager +24 (checkScreenPress result) | ScriptManager | no callee named (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::moveObject` (retail_script_vm.h:293) | frame | `ScriptManager::moveObject` 0x33f0f9 | ScriptManager | cited: city_assets.h:597 CityCinematicPlacement::?; retail_player.cpp:387 stopDriving | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::displayOnMinimap` (retail_script_vm.h:294) | frame | `ScriptManager::displayOnMinimap` 0x33e975 | ScriptManager | cited: retail_level_object_kinds.cpp:249 flags; retail_level_object_kinds.cpp:266 flags | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::saveGame` (retail_script_vm.h:295) | frame | `ScriptManager::saveGame` 0x33e8fd | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | RetailMissionScriptHost:throw | recorded 2 |

### K38 Script VM host S6: menus, HUD, sound, tutorials (23 methods; load 0, teardown 0)

Files: `port/world_host_script_ui.cpp`. Depends on: K33, K11, K12.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailScriptHost::setTextId` (retail_script_vm.h:210) | frame | `MenuManager::setText` 0x2e564d | MenuManager | cited: menu_runtime.h:48 MenuRuntime::setText; retail_hud.h:46 RetailHudCommand::? | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::setTextString` (retail_script_vm.h:211) | frame | `MenuManager::setText` 0x2e51fd | MenuManager | cited: menu_runtime.h:48 MenuRuntime::setText; retail_hud.h:46 RetailHudCommand::? | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::textId` (retail_script_vm.h:212) | frame | `MenuManager::getTextId` 0x2e3f31 | MenuManager | cited: retail_menu.cpp:356 RetailMenuManager::getTextId; retail_menu.h:8 ? | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::showDialogArrow` (retail_script_vm.h:213) | frame | `MenuManager::showDialogArrow` 0x2e41cd | MenuManager | cited: menu_runtime.h:50 MenuRuntime::setDialogArrow; vulkan.cpp:3636 setDialogArrow | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::hideDialogArrow` (retail_script_vm.h:214) | frame | `MenuManager::hideDialogArrow` 0x2e41a9 | MenuManager | cited: menu_runtime.cpp:575 ?; menu_runtime.h:50 MenuRuntime::setDialogArrow | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::dialogBottomLimit` (retail_script_vm.h:215) | frame | MenuManager +416 | MenuManager | no callee named (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::menuPopTo` (retail_script_vm.h:217) | frame | `MenuManager::popTo` 0x2e6419 | MenuManager | cited: retail_menu.cpp:574 RetailMenuManager::popTo; retail_menu.h:10 ? | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::menuPopAll` (retail_script_vm.h:218) | frame | `MenuManager::popAll` 0x2e6461 | MenuManager | cited: retail_menu.cpp:583 RetailMenuManager::popAll; retail_menu.h:10 ? | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::menuPush` (retail_script_vm.h:219) | frame | `MenuManager::push` 0x2e64bd | MenuManager | cited: retail_menu.cpp:541 RetailMenuManager::push; retail_menu.h:10 ? | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::menuDepth` (retail_script_vm.h:220) | frame | `MenuManager::getDepth` 0x2e465d | MenuManager | cited: retail_menu.h:9 ?; retail_mission.h:225 RetailMissionHooks::int32_t | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::menuStateDepth` (retail_script_vm.h:221) | frame | `MenuState::GetDepth` 0x2e7351; `MenuManager::getState` 0x2e4229 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::pushBlockingTutorial` (retail_script_vm.h:222) | frame | `GSBlockingTutorial* StateMachine::pushState<GSBlockingTutorial>` 0x3391f1; `StateMachine::pushState` | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::hudLimitToWeapon` (retail_script_vm.h:224) | frame | `CHudManager::limitToWeapon` 0x323cdd | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::hudSwitchWeapon` (retail_script_vm.h:225) | frame | `CHudManager::switchWeapon` 0x323d19 | CHudManager | cited: retail_weapon_manager.h:8 ? | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::hudShowSpyGauge` (retail_script_vm.h:226) | frame | `CHudManager::showSpyGauge` 0x323841 | CHudManager | RetailHud::showSpyGauge via RetailMissionConditions::bindSpyGauge (OG-242) | RetailMissionScriptHost:real (unbound list: throw) | recorded 1; real 1 |
| `RetailScriptHost::hudSetSpyGauge` (retail_script_vm.h:227) | frame | `Gauge::setPercentage` 0x327f91 | CHudManager | RetailHud::setSpyGaugePercentage via RetailMissionConditions::bindSpyGauge (OG-242) | RetailMissionScriptHost:real (unbound list: throw) | recorded 1; real 1 |
| `RetailScriptHost::hudBlink` (retail_script_vm.h:228) | frame | `CHudManager::blink` 0x323705 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::hudShow` (retail_script_vm.h:229) | frame | `CHudManager::show` 0x3235b1 | CHudManager | cited: retail_hud.h:290 Frame::show; vulkan.cpp:3132 resetWantedLevel | RetailMissionScriptHost:throw | recorded 1; throw 1 |
| `RetailScriptHost::setIntroAnimation` (retail_script_vm.h:230) | frame | `AnimObject::SetAnim` 0x3493d9 | AnimObject | cited: retail_hud.h:148 RetailAnimObject::setAnim; retail_mission_production.h:35 RetailMissionClock::? | RetailMissionScriptHost:hook | recorded 1; throw 1 |
| `RetailScriptHost::setDialogCharacterAnimation` (retail_script_vm.h:231) | frame | `AnimObject::SetAnim` 0x3493d9 | AnimObject | cited: retail_hud.h:148 RetailAnimObject::setAnim; retail_mission_production.h:35 RetailMissionClock::? | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::soundStop` (retail_script_vm.h:248) | frame | `SoundManager::stop` 0x353375 | SoundManager | cited: retail_audio.cpp:1251 RetailAudio::playRadio; retail_audio.h:354 RetailAudio::stop | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::soundPlayEx` (retail_script_vm.h:251) | frame | `SoundManager::playEx` 0x352b69 | SoundManager | cited: retail_audio.cpp:1068 type; retail_audio.h:337 RetailAudio::play | RetailMissionScriptHost:mixed | recorded 1; throw 1 |
| `RetailScriptHost::soundPlayPriority` (retail_script_vm.h:253) | frame | `SoundManager::playPriorityAudio` 0x3537cd | SoundManager | cited: retail_audio.cpp:1128 beginCutscene; retail_audio.h:343 RetailAudio::playPriority | RetailMissionScriptHost:mixed | recorded 1; throw 1 |

### K39 Side missions A: world callees (characters, NPCs, GOM, vehicles, checkpoints) (35 methods; load 0, teardown 0)

Files: `port/world_host_side_mission.h`, `port/world_host_side_mission_world.cpp`. Depends on: K17, K09.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailSideMissionHost::playerVehicle` (retail_side_mission.h:72) | frame | `Character::getVehicle` 0x2f1459 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | - | real 1 |
| `RetailSideMissionHost::position` (retail_side_mission.h:73) | frame | `LevelObject::GetPosition` 0x31684d | LevelObject | cited: retail_actor_floor.h:11 RetailActorFloorState::retailActorCachedPosition; retail_level_object.cpp:136 std::runtime_error | - | real 1 |
| `RetailSideMissionHost::metatype` (retail_side_mission.h:74) | frame | `LevelObject::GetMetatype` 0x316a51 | LevelObject | cited: retail_level_object.h:142 RetailLevelObject::metatype | - | real 1 |
| `RetailSideMissionHost::immobilized` (retail_side_mission.h:75) | frame | Vehicle +1006 | Vehicle | no callee named (class port: retail_vehicle.h RetailVehicle) | - | real 1 |
| `RetailSideMissionHost::immobilize` (retail_side_mission.h:76) | frame | `Vehicle::immobilize` 0x30a231 | Vehicle | cited: retail_vehicle.h:561 Tuning::immobilize; vulkan.cpp:3866 insert | - | real 1 |
| `RetailSideMissionHost::mobilize` (retail_side_mission.h:77) | frame | `Vehicle::mobilize` 0x30a3e5 | Vehicle | cited: vulkan.cpp:3872 erase | - | real 1 |
| `RetailSideMissionHost::stopVehicle` (retail_side_mission.h:78) | frame | `Vehicle::Stop` 0x309ead; `Vehicle::Stop` 0x309ead | Vehicle | cited: retail_vehicle.h:419 RetailVehicle::stop; retail_vehicle.h:419 RetailVehicle::stop | - | real 1 |
| `RetailSideMissionHost::addCash` (retail_side_mission.h:79) | frame | `PlayerTest::addCash` 0x301389 | PlayerTest | cited: vulkan.cpp:3157 setMessage | - | real 1 |
| `RetailSideMissionHost::gameObjects` (retail_side_mission.h:87) | frame | `GameObjectManager::GetFirst` 0x314ff5 | GameObjectManager | callee not cited natively (class port: retail_game_object_manager.h RetailGameObjectManager) | - | real 1 |
| `RetailSideMissionHost::objectType` (retail_side_mission.h:88) | frame | `LevelObject::s_type` | LevelObject | cited: retail_camera.h:273 RetailCameraClickCandidate::?; retail_level_object.h:19 ? | - | real 1 |
| `RetailSideMissionHost::createGameObject` (retail_side_mission.h:89) | frame | `GameObjectManager::CreateGameObjectFromMetatype` 0x315969 | GameObjectManager | cited: retail_game_object_manager.h:4 ?; retail_game_object_manager.h:164 RetailGameObjectManager::createGameObjectFromMetatype | - | real 1 |
| `RetailSideMissionHost::randomDestination` (retail_side_mission.h:91) | frame | `PhysicAttributes::GetRandomDestination` 0x31aa5d | PhysicAttributes | callee not cited natively (class port: retail_actor_physics.h / retail_height.h (RetailPhysicAttributes paths)) | - | real 1 |
| `RetailSideMissionHost::setPosition` (retail_side_mission.h:93) | frame | vt+0x40 | (virtual vt+0x40) | no callee named | - | real 1 |
| `RetailSideMissionHost::enable` (retail_side_mission.h:94) | frame | `Checkpoint::enable` 0x2f7569; `Checkpoint::enable` 0x2f7569 | Checkpoint | cited: retail_level_object_kinds.h:175 RetailCheckpointObject::enable; retail_mission_lifecycle.h:5 ? | - | real 1 |
| `RetailSideMissionHost::disable` (retail_side_mission.h:95) | frame | `LevelObject::disable` 0x316e81; `LevelObject::disable` 0x316e81 | LevelObject | callee not cited natively (class port: retail_level_object.h RetailLevelObject) | - | real 1 |
| `RetailSideMissionHost::checkpointRadius` (retail_side_mission.h:96) | frame | Checkpoint +84 | Checkpoint | no callee named (class port: retail_level_object_kinds.h RetailCheckpointObject) | - | real 1 |
| `RetailSideMissionHost::removeAndDestroy` (retail_side_mission.h:97) | frame | `GameObjectManager::RemoveAndDestroy` 0x315f05; `GameObjectManager::RemoveAndDestroy` 0x315f05 | GameObjectManager | cited: retail_level_object_kinds.cpp:227 world; retail_npc.cpp:1226 removeAndDestroy | - | real 1 |
| `RetailSideMissionHost::removeObject` (retail_side_mission.h:98) | frame | `GameObjectManager::Remove` 0x314f15; `GameObjectManager::Remove` 0x314f15 | GameObjectManager | cited: retail_character.cpp:332 world; retail_character.cpp:332 world | - | real 1 |
| `RetailSideMissionHost::addObject` (retail_side_mission.h:99) | frame | `GameObjectManager::Add` 0x31502d | GameObjectManager | callee not cited natively (class port: retail_game_object_manager.h RetailGameObjectManager) | - | real 1 |
| `RetailSideMissionHost::spawnNpc` (retail_side_mission.h:101) | frame | `GameObjectManager::spawnNPC` 0x316385 | GameObjectManager | callee not cited natively (class port: retail_game_object_manager.h RetailGameObjectManager) | - | real 1 |
| `RetailSideMissionHost::objectFlags` (retail_side_mission.h:103) | frame | LevelObject +4 | LevelObject | no callee named (class port: retail_level_object.h RetailLevelObject) | - | real 1 |
| `RetailSideMissionHost::setObjectFlags` (retail_side_mission.h:104) | frame | (no comment) | GameObjectManager | no callee named (class port: retail_game_object_manager.h RetailGameObjectManager) | - | real 1 |
| `RetailSideMissionHost::setAnimation` (retail_side_mission.h:108) | frame | `Character::setAnimation` 0x2f1d91; `Character::setAnimation` | Character | cited: retail_actor_animation_host.h:33 RetailActorAnimationGlobals::?; retail_character.cpp:176 CharacterIntervals | - | real 1 |
| `RetailSideMissionHost::isCurrentAnimation` (retail_side_mission.h:109) | frame | `Character::isCurrentAnimation` 0x2f156d | Character | cited: retail_character.cpp:688 isCurrent | - | real 1 |
| `RetailSideMissionHost::die` (retail_side_mission.h:110) | frame | `NPC::die` 0x2ff01d; `NPC::die` 0x2ff01d | NPC | cited: retail_ai.h:540 RetailAiBoundNpcHost::die; retail_npc.h:169 RetailNpc::die | - | real 1 |
| `RetailSideMissionHost::goToIdle` (retail_side_mission.h:111) | frame | `Character::goToIdle` 0x2f1cfd | Character | cited: retail_character.h:177 RetailCharacter::goToIdle | - | real 1 |
| `RetailSideMissionHost::removeAi` (retail_side_mission.h:112) | frame | `AIManager::removeAI` 0x3407e5 | AIManager | cited: retail_ai.h:345 RetailAiManager::removeAI | - | real 1 |
| `RetailSideMissionHost::addAi` (retail_side_mission.h:113) | frame | `AIManager::addAI` 0x340455 | AIManager | cited: retail_ai.h:343 RetailAiManager::addAI | - | real 1 |
| `RetailSideMissionHost::turnToward` (retail_side_mission.h:114) | frame | `Character::turnToward` 0x2f3e99 | Character | cited: retail_actor_heading.h:32 RetailActorHeadingHost::retailActorTurnTowardPoint; retail_character.h:178 RetailCharacter::turnToward | - | real 1 |
| `RetailSideMissionHost::show` (retail_side_mission.h:115) | frame | `Character::show` 0x2f4659 | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | - | real 1 |
| `RetailSideMissionHost::hide` (retail_side_mission.h:116) | frame | `Character::hide` 0x2f31bd | Character | cited: retail_character.h:185 RetailCharacter::hide | - | real 1 |
| `RetailSideMissionHost::resetCollisions` (retail_side_mission.h:117) | frame | `Character::resetCollisions` 0x2f3091 | Character | cited: retail_character.h:182 RetailCharacter::resetCollisions | - | real 1 |
| `RetailSideMissionHost::removeCollisions` (retail_side_mission.h:118) | frame | `Character::removeCollisions` 0x2f2b69 | Character | cited: retail_character.h:181 RetailCharacter::removeCollisions | - | real 1 |
| `RetailSideMissionHost::goToVehicle` (retail_side_mission.h:120) | frame | `NPC::goToVehicle` 0x2fe169; `NPC::goToVehicle` 0x2fe169 | NPC | cited: retail_npc.h:175 RetailNpc::npcCategory428; retail_npc.h:175 RetailNpc::npcCategory428 | - | real 1 |
| `RetailSideMissionHost::getOutOfVehicle` (retail_side_mission.h:121) | frame | `Character::getOutOfVehicle` 0x2f4ead | Character | callee not cited natively (class port: retail_character.h RetailCharacter / RetailCharacterCombat) | - | real 1 |

### K40 Side missions B: UI / achievements / script callees (31 methods; load 0, teardown 0)

Files: `port/world_host_side_mission_ui.cpp`. Depends on: K39, K11, K13.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailSideMissionHost::freezeRunningScripts` (retail_side_mission.h:35) | frame | `ScriptManager::freezeRunningScripts` 0x33e9c1; `PlayerTest::AnyContext` | ScriptManager | cited: retail_script_vm.h:347 RetailScriptVm::freezeRunningScripts | - | real 1 |
| `RetailSideMissionHost::unlockFrozenScripts` (retail_side_mission.h:36) | frame | `ScriptManager::unlockFrozenScripts` 0x33ecc1 | ScriptManager | cited: retail_script_vm.h:348 RetailScriptVm::unlockFrozenScripts | - | real 1 |
| `RetailSideMissionHost::displayOnMinimap` (retail_side_mission.h:38) | frame | `ScriptManager::displayOnMinimap` 0x33e975 | ScriptManager | cited: retail_level_object_kinds.cpp:249 flags; retail_level_object_kinds.cpp:266 flags | - | real 1 |
| `RetailSideMissionHost::missionState` (retail_side_mission.h:39) | frame | `ScriptManager::getMission` 0x33d08d; `Mission::getState` 0x335c99 | ScriptManager | cited: retail_mission_lifecycle.h:106 RetailMission::getState | - | real 1 |
| `RetailSideMissionHost::pauseScripts` (retail_side_mission.h:40) | frame | `ScriptManager::pause` 0x33d105 | ScriptManager | cited: retail_mission.cpp:1160 reset; retail_mission_production.h:91 RetailMissionManager::pause | - | real 1 |
| `RetailSideMissionHost::resumeScripts` (retail_side_mission.h:41) | frame | `ScriptManager::resume` 0x33cffd | ScriptManager | cited: retail_mission.cpp:1160 reset; retail_mission_production.h:92 RetailMissionManager::resume | - | real 1 |
| `RetailSideMissionHost::message172` (retail_side_mission.h:45) | frame | `Message::setMessage` 0x329189 | MenuManager | cited: retail_hud.h:175 RetailHudMessage::setMessage; retail_mission.h:56 RetailScriptObjectIndex::? | - | real 1 |
| `RetailSideMissionHost::message176` (retail_side_mission.h:46) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailSideMissionHost::message176Text` (retail_side_mission.h:47) | frame | `Message::setMessage` 0x328e9d | MenuManager | cited: retail_hud.h:176 RetailHudMessage::setMessage | - | real 1 |
| `RetailSideMissionHost::getString` (retail_side_mission.h:48) | frame | `StringManager::getString` 0x34bb5d | MenuManager | cited: retail_text.h:77 RetailStringManager::getString | - | real 1 |
| `RetailSideMissionHost::setMenuText` (retail_side_mission.h:50) | frame | `MenuManager::setText` 0x2e51fd | MenuManager | cited: menu_runtime.h:48 MenuRuntime::setText; retail_hud.h:46 RetailHudCommand::? | - | real 1 |
| `RetailSideMissionHost::menuText` (retail_side_mission.h:51) | frame | `MenuManager::getText` 0x2e3f49 | MenuManager | cited: retail_menu.cpp:361 RetailMenuManager::getText; retail_menu.h:9 ? | - | real 1 |
| `RetailSideMissionHost::toggleRadio` (retail_side_mission.h:52) | frame | `CHudManager::toggleRadioCB` 0x3237bd | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | real 1 |
| `RetailSideMissionHost::playSound` (retail_side_mission.h:54) | frame | `SoundManager::playEx` 0x352b69 | SoundManager | cited: retail_audio.cpp:1068 type; retail_audio.h:337 RetailAudio::play | - | real 1 |
| `RetailSideMissionHost::clearTouchScreen` (retail_side_mission.h:55) | frame | `TouchScreenBase::clear` 0x34c399 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |
| `RetailSideMissionHost::hideHud` (retail_side_mission.h:56) | frame | `CHudManager::hide` 0x323d69 | CHudManager | cited: retail_hud.h:291 Frame::hide | - | real 1 |
| `RetailSideMissionHost::showHud` (retail_side_mission.h:57) | frame | `CHudManager::show` 0x3235b1 | CHudManager | cited: retail_hud.h:290 Frame::show; vulkan.cpp:3132 resetWantedLevel | - | real 1 |
| `RetailSideMissionHost::menuDepth` (retail_side_mission.h:58) | frame | `MenuManager::getDepth` 0x2e465d | MenuManager | cited: retail_menu.h:9 ?; retail_mission.h:225 RetailMissionHooks::int32_t | - | real 1 |
| `RetailSideMissionHost::hideMenuTexts` (retail_side_mission.h:59) | frame | `MenuManager::hideTexts` 0x2e4185 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |
| `RetailSideMissionHost::showMenuTexts` (retail_side_mission.h:60) | frame | `MenuManager::showTexts` 0x2e4161 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |
| `RetailSideMissionHost::setConfirmMessage` (retail_side_mission.h:62) | frame | `MenuManager::getState` 0x2e4229; `Menus::Dialog::SetMessage` 0x2e75dd | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |
| `RetailSideMissionHost::pushConfirm` (retail_side_mission.h:63) | frame | `MenuManager::push` 0x2e64bd | MenuManager | cited: retail_menu.cpp:541 RetailMenuManager::push; retail_menu.h:10 ? | - | real 1 |
| `RetailSideMissionHost::confirmed` (retail_side_mission.h:65) | frame | `MenuManager::getState` 0x2e4229; `Menus::Confirm::Confirmed` 0x2e7385 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |
| `RetailSideMissionHost::pushFade` (retail_side_mission.h:66) | frame | `GSFade* StateMachine::pushState<GSFade>` 0x346cc1; `StateMachine::pushState` | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |
| `RetailSideMissionHost::pushSideMissionMenu` (retail_side_mission.h:67) | frame | `GSSideMissionMenu* StateMachine::pushState<GSSideMissionMenu>` 0x347a31; `StateMachine::pushState` | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |
| `RetailSideMissionHost::popState` (retail_side_mission.h:68) | frame | `StateMachine::popState` 0x2d63f9 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |
| `RetailSideMissionHost::lrand48` (retail_side_mission.h:69) | frame | lrand48 | ? | no callee named | - | real 1 |
| `RetailSideMissionHost::recordMissionCash` (retail_side_mission.h:80) | frame | `AchievementManager::recordMissionCash` 0x345b65 | AchievementManager | callee not cited natively (class port: retail_achievements.h RetailAchievementState) | - | real 1 |
| `RetailSideMissionHost::recordTaxiSideMission` (retail_side_mission.h:81) | frame | `AchievementManager::recordTaxiSideMission` 0x345a11 | AchievementManager | callee not cited natively (class port: retail_achievements.h RetailAchievementState) | - | real 1 |
| `RetailSideMissionHost::recordDeliverySideMission` (retail_side_mission.h:82) | frame | `AchievementManager::recordDeliverySideMission` 0x3459f1 | AchievementManager | callee not cited natively (class port: retail_achievements.h RetailAchievementState) | - | real 1 |
| `RetailSideMissionHost::recordAmbulanceSideMission` (retail_side_mission.h:83) | frame | `AchievementManager::recordAmbulanceSideMission` 0x345a01 | AchievementManager | callee not cited natively (class port: retail_achievements.h RetailAchievementState) | - | real 1 |

### K41 SaveGame source and preferences (33 methods; load 0, teardown 0)

Files: `port/world_host_save.cpp`. Depends on: K13, K14.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailSaveSource::gameLoaded` (retail_save.h:121) | frame | `GSLoading::isGameLoaded` 0x2e2b19 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 3 |
| `RetailSaveSource::scriptCount` (retail_save.h:122) | frame | ScriptManager +0x08 | ScriptManager | no callee named (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | - | real 3 |
| `RetailSaveSource::savedScript` (retail_save.h:125) | frame | `ScriptManager::findScript` 0x33d021; `Script::getParent` 0x339109 | ScriptManager | cited: retail_script_vm.cpp:250 RetailScriptError; retail_script_vm.h:436 retailResetGameScriptLoop | - | real 3 |
| `RetailSaveSource::cash` (retail_save.h:126) | frame | PlayerTest +0x1a4 | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | - | real 3 |
| `RetailSaveSource::ammo` (retail_save.h:127) | frame | `WeaponManager::getAmmo` 0x331409 | WeaponManager | cited: retail_weapon_manager.h:331 RetailWeaponManager::getAmmo | - | real 2 |
| `RetailSaveSource::weapon` (retail_save.h:129) | frame | `WeaponManager::getWeaponInList` 0x3314d5 | WeaponManager | cited: retail_weapon_manager.h:332 RetailWeaponManager::getWeaponInList | - | real 2 |
| `RetailSaveSource::contextArmor` (retail_save.h:130) | frame | PlayerTest +0x1fc[context] | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | - | real 3 |
| `RetailSaveSource::position` (retail_save.h:131) | frame | PlayerTest +4 vtable +0x30 (GetPosition) | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | - | real 3 |
| `RetailSaveSource::flag` (retail_save.h:132) | frame | (no comment) | ? | no callee named | - | real 3 |
| `RetailSaveSource::statCount` (retail_save.h:133) | frame | `AchievementManager::s_statCount` | AchievementManager | callee not cited natively (class port: retail_achievements.h RetailAchievementState) | - | real 3 |
| `RetailSaveSource::stat` (retail_save.h:134) | frame | `AchievementManager::Stat::getValue` 0x344d8d | AchievementManager | callee not cited natively (class port: retail_achievements.h RetailAchievementState) | - | real 3 |
| `RetailSaveSource::achievementCount` (retail_save.h:135) | frame | `AchievementManager::s_achievementCount` | AchievementManager | callee not cited natively (class port: retail_achievements.h RetailAchievementState) | - | real 3 |
| `RetailSaveSource::achievementCompleted` (retail_save.h:136) | frame | getAchievementFromID(id) +0x14 bit 1 | ? | no callee named | - | real 3 |
| `RetailSaveSource::context` (retail_save.h:137) | frame | PlayerTest +0x1ac | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | - | real 3 |
| `RetailSaveSource::weaponLimit` (retail_save.h:138) | frame | `WeaponManager::getWeaponLimitedTo` 0x3311d1 | WeaponManager | cited: retail_weapon_manager.h:333 RetailWeaponManager::getWeaponLimitedTo | - | real 2 |
| `RetailSaveSource::playerFlag383` (retail_save.h:139) | frame | PlayerTest +0x17f (byte) | PlayerTest | no callee named (class port: retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)) | - | real 3 |
| `RetailPreferencesSource::steeringMode` (retail_save.h:272) | frame | CHudManager +0x18 | CHudManager | no callee named (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | real 1 |
| `RetailPreferencesSource::throttleMode` (retail_save.h:273) | frame | CHudManager +0x1c | CHudManager | no callee named (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | real 1 |
| `RetailPreferencesSource::languagePack` (retail_save.h:274) | frame | StringManager +0x04 | ? | no callee named | - | real 1 |
| `RetailPreferencesSource::scriptFlag4e` (retail_save.h:275) | frame | ScriptManager +0x4e (byte; SampleAndSave `ldrb` 0x343996) | ScriptManager | K29: RetailWorldScriptManagerHost::tutorialsEnabled (OG-254, RetailScriptManagerTutorials) | RetailWorldPreferences:real | real 1 (world_host_save, world_session_assets) |
| `RetailPreferencesSource::effectsVolume` (retail_save.h:276) | frame | SoundManager +0x60 | SoundManager | no callee named (class port: retail_audio.h RetailAudio) | - | real 1 |
| `RetailPreferencesSource::musicVolume` (retail_save.h:277) | frame | SoundManager +0x5c | SoundManager | no callee named (class port: retail_audio.h RetailAudio) | - | real 1 |
| `RetailPreferencesSource::orientation` (retail_save.h:278) | frame | `Menus::OptionGameSettings::GetOrientation` 0x2e7355 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |
| `RetailPreferencesTarget::setSteeringMode` (retail_save.h:284) | frame | `CHudManager::setSteeringMode` 0x2ebd29 | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | real 1 |
| `RetailPreferencesTarget::setThrottleMode` (retail_save.h:285) | frame | `CHudManager::setThrottleMode` 0x2ebc9d | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | real 1 |
| `RetailPreferencesTarget::loadPack` (retail_save.h:286) | frame | `StringManager::loadPack` 0x34bb9d | MenuManager | cited: retail_text.h:72 RetailStringManager::loadPack | - | real 1 |
| `RetailPreferencesTarget::switchPack` (retail_save.h:287) | frame | `StringManager::switchPack` 0x34b315 | MenuManager | cited: retail_text.h:71 RetailStringManager::switchPack | - | real 1 |
| `RetailPreferencesTarget::enableAsianFont` (retail_save.h:288) | frame | `MenuManager::enableAsianFont` 0x2e3f61 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |
| `RetailPreferencesTarget::preloadGlyphs` (retail_save.h:289) | frame | `MenuManager::preloadGlyphs` 0x2e5e4d | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |
| `RetailPreferencesTarget::setScriptFlag4e` (retail_save.h:290) | frame | ScriptManager +0x4e (LoadAndApply block 3: `strb` 1 at 0x343c16, `strb` 0 at 0x343c5c) | ScriptManager | K29: RetailWorldScriptManagerHost::setTutorialsEnabled (OG-254, RetailScriptManagerTutorials) | RetailWorldPreferences:real | real 1 (world_host_save, world_session_assets) |
| `RetailPreferencesTarget::setSfxVolume` (retail_save.h:291) | frame | `SoundManager::setSfxVolume` 0x352bbd | SoundManager | cited: retail_audio.cpp:1078 setVolumeBig; retail_audio.h:339 RetailAudio::setBusVolumes | - | real 1 |
| `RetailPreferencesTarget::setMusicVolume` (retail_save.h:292) | frame | `SoundManager::setMusicVolume` 0x352d29 | SoundManager | cited: retail_audio.cpp:1088 setVolumeBig; retail_audio.h:339 RetailAudio::setBusVolumes | - | real 1 |
| `RetailPreferencesTarget::setOrientation` (retail_save.h:293) | frame | `Menus::OptionGameSettings::SetOrientation` 0x2e7611 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | real 1 |

### K44 Control host C: camera / HUD / menu / tutorial / sound callees (22 methods; load 0, teardown 0)

Files: `port/world_host_controls_ui.cpp`. Depends on: K25, K11, K12, K24.
OG-215 status: all 22 implemented by `RetailWorldControlsUi` (`RetailControlUiPart`, world_host_controls_ui.h) over
`RetailControlsUiOwners` (production: `RetailWorldSessionControlsUiOwners`; the session's MiniMap followed object
is stored through `RetailWorldSession::setMinimapFollowed`). Strict stops (std::logic_error naming the original):
`hudSniping` (CHudManager::sniping 0x323abd, the sniper / camera IHud not modelled by RetailHud), `skipCutscene`
(after the SoundManager bracket: ScriptManager::skipCutscene 0x33d3f1 has no public native owner), `orientation`
(GS3DStuff::s_orientation 0x4b539c), `pushInGameMenu` (RetailApplicationStates: GSInGameMenu unported) and the
`debugKey` branches other than on-foot F22 / F23 (health) and sniper '3' (hideMesh / hide; '4' stops at
Character::show 0x2f4659). Oracle: port/tests/world_host_controls_ui_original.inc (port/build/reviews/OG-215).

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailControlHost::inCinematic` (retail_controls.h:204) | frame | `ScriptManager::isInCinematic` 0x33d04d | ScriptManager | cited: retail_mission.cpp:1246 cinematicState; retail_script_vm.h:354 RetailScriptVm::isInCinematic | - | notReached 1; real 2 |
| `RetailControlHost::raceStarting` (retail_controls.h:205) | frame | `Race::getState` 0x33864d | ScriptManager | callee not cited natively (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | - | notReached 1; real 2 |
| `RetailControlHost::tutorialsEnabled` (retail_controls.h:206) | frame | ScriptManager +78 | ScriptManager | no callee named (class port: retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost) | - | notReached 1; real 2 |
| `RetailControlHost::skipCutscene` (retail_controls.h:210) | frame | `ScriptManager::skipCutscene` 0x33d3f1; `ScriptManager::screenPressed` | ScriptManager | cited: retail_mission.cpp:1151 skipBlockingCommands; retail_mission.h:260 RetailScriptWorldFields::? | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::realTime` (retail_controls.h:211) | frame | device->getTimer()->getRealTime() | ? | no callee named | - | notReached 1; real 2 |
| `RetailControlHost::setPlayerCombatMode` (retail_controls.h:219) | frame | (no comment) | ? | no callee named | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::hudWalking` (retail_controls.h:243) | frame | `CHudManager::walking` 0x323b01 | CHudManager | cited: retail_hud.h:292 Frame::walking | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::hudDriving` (retail_controls.h:244) | frame | `CHudManager::driving` 0x323b35 | CHudManager | cited: retail_hud.h:293 Frame::driving | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::hudSniping` (retail_controls.h:245) | frame | `CHudManager::sniping` 0x323abd | CHudManager | callee not cited natively (class port: retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)) | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::minimapFollow` (retail_controls.h:246) | frame | minimap->setFollowedObject when minimap != NULL | ? | no callee named | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::cameraEnterMode` (retail_controls.h:260) | frame | CameraManager | CameraManager | no callee named (class port: retail_camera.h RetailCameraManager) | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::cameraUpdateUpVector` (retail_controls.h:261) | frame | `CameraManager::updateUpVector` 0x332081 | CameraManager | cited: retail_camera.h:304 RetailCameraManager::updateUpVector | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::fpsZoom` (retail_controls.h:262) | frame | `FPSCamera::zoom` | CameraManager | callee not cited natively (class port: retail_camera.h RetailCameraManager) | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::fpsIncVerticalAngle` (retail_controls.h:263) | frame | `FPSCamera::incVerticalAngle` 0x333db9 | CameraManager | cited: retail_camera.h:217 RetailFpsCamera::incVerticalAngle | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::orientation` (retail_controls.h:264) | frame | `GS3DStuff::s_orientation` | GS3DStuff | callee not cited natively (class port: retail_world_load.h / retail_actor_scene.h (partial: no texture-layer filtering, culling)) | - | notReached 1; real 2 |
| `RetailControlHost::pauseAllSounds` (retail_controls.h:266) | frame | SoundManager / StateMachine / MenuManager | SoundManager | no callee named (class port: retail_audio.h RetailAudio) | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::pushInGameMenu` (retail_controls.h:267) | frame | `StateMachine::pushState` | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::setTutorialIds` (retail_controls.h:271) | frame | (no comment) | ? | no callee named | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::menuDepth` (retail_controls.h:272) | frame | (no comment) | ? | no callee named | - | notReached 1; real 2 |
| `RetailControlHost::popAllMenus` (retail_controls.h:273) | frame | (no comment) | ? | no callee named | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::pushMenu` (retail_controls.h:274) | frame | (no comment) | ? | no callee named | - | empty 1; notReached 1; real 1 |
| `RetailControlHost::debugKey` (retail_controls.h:277) | frame | The original's development keys (on-foot 'B','C','L','T',... | ? | no callee named | - | notReached 1; real 1; recorded 1 |

### K45 Vehicle PhysicAttributes and the GS3DStuff vehicle step (RetailVehiclePhysicAttributes, RetailWorldVehicles) (16 methods; load 0, teardown 0)

Files: `port/world_host_vehicle_attributes.h`, `port/world_host_vehicle_attributes.cpp`. Depends on: K01.
Heights / jump surfaces come from the native RetailHeightController (retail_height.h) and the jump tables.
OG-196 status: all 16 real (VEHICLE.md "OG-196"). `RetailWorldSession` composes `RetailWorldVehicleAttributes`
(`vehicleAttributes()`: `createPhysicAttributes`, the K09 / K21 height-owner lookup, the ContactFilter's
SetCurrentJumpShape of a Vehicle owner) and `RetailWorldEligibleVehicles` (`eligibleVehicles()`);
`RetailWorldSessionOwners::vehicleAttributes` is gone. A Vehicle's PhysicAttributes is
`RetailWorldVehiclePhysicAttributes`: a `RetailJumpController` over the Vehicle's Box2DUserInfo owner and a
`RetailHeightController(terrain, s_world, count, &body, &jump)`, no other state. Oracle
`port/build/reviews/OG-196/og196_oracle.py` -> `tests/world_host_vehicle_attributes_original.inc`
(IsPositionOnJump 21, SetIsOnGround 12, PhysicAttributes(count, body) 4). It found that the constructor
leaves every slot onGround = wasOnGround = 1 (PhysicInfo::Reset 0x319cd5); `RetailHeightController` no
longer clears slots >= 1 at construction. The retail load still does not reach CreateBody (step 9,
OG-246); a retail Vehicle's enable, driven directly by retail_world_session_assets, now completes
(SetMaterialType (OG-234), the K09 _resetLights 0x30805d (OG-197 continuation), the K08 addPooledChild
edges (OG-248), CreateBody, the K09 enableSkinning / backface culling / interior tail).

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailVehiclePhysicAttributes::materialType` (retail_vehicle.h:143) | frame | info[slot].unknown0 | ? | native: world_host_vehicle_attributes.h (OG-196) | RetailWorldVehiclePhysicAttributes:real (PhysicInfo +0x00 ldrh = `RetailHeightController::state(slot).triangle.buffer`) | real 1 |
| `RetailVehiclePhysicAttributes::hasHeightmap` (retail_vehicle.h:144) | frame | info[slot].heightmap != NULL | ? | native: world_host_vehicle_attributes.h (OG-196) | RetailWorldVehiclePhysicAttributes:real (+0x04 node != NULL = `state(slot).hasHeightmap`) | real 1 |
| `RetailVehiclePhysicAttributes::normal` (retail_vehicle.h:145) | frame | info[slot].vector48 | ? | native: world_host_vehicle_attributes.h (OG-196) | RetailWorldVehiclePhysicAttributes:real (+0x30..+0x38 = `state(slot).normal`) | real 1 |
| `RetailVehiclePhysicAttributes::height` (retail_vehicle.h:147) | frame | `PhysicAttributes::GetHeight` 0x31ff49; `PhysicAttributes::GetHeightFrom` 0x320041 | PhysicAttributes | cited: retail_camera.h:143 RetailFollowCameraPhysics::ownerHeight; retail_height.h:128 RetailHeightController::heightFrom | RetailWorldVehiclePhysicAttributes:real (`RetailHeightController::height`: GetHeight 0x31ff49 with the jump composition) | recorded 1 |
| `RetailVehiclePhysicAttributes::heightFrom` (retail_vehicle.h:148) | frame | (no comment) | ? | native: retail_height.h RetailHeightController::heightFrom (OG-196) | RetailWorldVehiclePhysicAttributes:real (`RetailHeightController::heightFrom`: GetHeightFrom 0x320041) | recorded 1 |
| `RetailVehiclePhysicAttributes::isPositionOnJump` (retail_vehicle.h:149) | frame | `PhysicAttributes::IsPositionOnJump` 0x31a67d | PhysicAttributes | ported: retail_jump.h RetailJumpController::isPositionOnJump (OG-196) | RetailWorldVehiclePhysicAttributes:real (byte +0x70, then ((dx*dx+dy*dy)+dz*dz) < 90000 from the +0x64 centre; oracle 21 cases) | recorded 1 |
| `RetailVehiclePhysicAttributes::jumpFlags` (retail_vehicle.h:150) | frame | (no comment) | ? | native: retail_jump.h RetailJumpState::opaqueJumpFlag (OG-196) | RetailWorldVehiclePhysicAttributes:real (ldrb +0x71, UpdatePhysic 0x30f588: SetCurrentJumpShape's metadata +25) | real 1 |
| `RetailVehiclePhysicAttributes::setIsOnGround` (retail_vehicle.h:151) | frame | `PhysicAttributes::SetIsOnGround` 0x319889 | PhysicAttributes | cited: retail_camera.h:145 RetailFollowCameraPhysics::setIsOnGround | RetailWorldVehiclePhysicAttributes:real (`RetailHeightController::setGroundState`: +0x89 = +0x88, +0x88 = v; oracle 12 calls) | recorded 1 |
| `RetailVehiclePhysicAttributes::index` (retail_vehicle.h:152) | frame | getIndex (collision group - 1) | ? | native: world_host_vehicle_attributes.h (OG-196) | RetailWorldVehiclePhysicAttributes:real (+0 s_PoolID entry = `groupIndex() - 1`; oracle 4 constructor cases) | real 1 |
| `RetailVehiclePhysicAttributes::infoFlag84` (retail_vehicle.h:154) | frame | PhysicInfo +84 byte of a slot (_processAIFlags reads and cle | ? | native: world_host_vehicle_attributes.h (OG-196) | RetailWorldVehiclePhysicAttributes:real (+0x54 ldrb, _processAIFlags 0x3126f4 = `state(slot).randomEdge.intersectionSeen`) | real 1 |
| `RetailVehiclePhysicAttributes::setInfoFlag84` (retail_vehicle.h:155) | frame | (no comment) | ? | native: world_host_vehicle_attributes.h (OG-196) | RetailWorldVehiclePhysicAttributes:real (+0x54 strb, _processAIFlags 0x312bf2 = `RetailHeightController::setIntersectionSeen`) | real 1 |
| `RetailVehicleHost::createPhysicAttributes` (retail_vehicle.h:167) | frame | CreateBody's `new PhysicAttributes(5, body)` (owned by the L | PhysicAttributes | native: world_host_vehicle_attributes.h RetailWorldVehicleAttributes (OG-196) | RetailWorldVehicleAttributes:real (PhysicAttributes(count, body) 0x31b29d: `RetailJumpController` over the Vehicle's owner, then `RetailHeightController(terrain, s_world, count, &body, &jump)`; before the step-6 terrain throws; the facades forward it; signature now takes the Vehicle) | notReached 1; real 1 |
| `RetailWorldVehicles::size` (retail_world.h:25) | frame | (no comment) | ? | native: world_host_vehicle_attributes.h RetailWorldEligibleVehicles (OG-196) | RetailWorldEligibleVehicles:real (GS3DStuff::update's vector<Vehicle*> .bss 0x4b6a80; `clear` 0x2e085c / `append` 0x2e0b5c) | real 3 |
| `RetailWorldVehicles::updateFrame` (retail_world.h:26) | frame | (no comment) | ? | native: world_host_vehicle_attributes.h RetailWorldEligibleVehicles (OG-196) | RetailWorldEligibleVehicles:real (vt+0x6c Update(int) 0x313b01, 0x2e08f0; a destroyed entry throws) | empty 1; real 1; recorded 1; throw 1 |
| `RetailWorldVehicles::updatePhysics` (retail_world.h:27) | frame | (no comment) | ? | native: world_host_vehicle_attributes.h RetailWorldEligibleVehicles (OG-196) | RetailWorldEligibleVehicles:real (Vehicle::UpdatePhysic 0x30d6c9, 0x2e093c) | real 1; recorded 1; throw 1 |
| `RetailWorldVehicles::synchronizePhysics` (retail_world.h:28) | frame | (no comment) | ? | native: world_host_vehicle_attributes.h RetailWorldEligibleVehicles (OG-196) | RetailWorldEligibleVehicles:real (Vehicle::stepPhysic 0x3116dd, 0x2e0976) | real 1; recorded 1; throw 1 |

### K42 Menu host (MenuManager over menu_runtime) (32 methods; load 0, teardown 0)

Files: `port/menu_runtime.cpp (RetailMenuHost methods)`. Depends on: none.
Front-end: not reached by GS3DStuff::load or GS3DStuff::update.
OG-229 status: `MenuRuntime::menuHost()` is the K42 RetailMenuHost. Real: the touch endpoints over the
original TouchScreenBase (Application +0x2c, bound with `MenuRuntime::bindManagerOwners`: getTouchIDList /
getTouchPoint + getFirstTouchPoint / isRegionPressed / clear), timeStamp (the bound StateMachine's
getTimeStamp), updateCursor (RetailRenderFX::updateCursor), playSound (RetailAudio::play inside the
SoundManager +0x8c bracket), depth 0 in game, and the Texts / StringManager / screen endpoints. Explicit
throws naming the original symbol: the MenuFX state stack (depth on a menu page, updateMenuFX
MenuFX::Update 0x3f0139, PushMenu / SwitchMenu / PopMenu, GetCurrentState, MenuState::UpdateLocalization),
the MenuManager widgets (+0x1a4 / +0x1a8, MenuWidget::IsVisible 0x2ebe35, Widgets::Tutorial::IsCursorPressed
0x2ebe71) and the OptionGameSettings state (getState / GetDepth, Refresh 0x2e7989): none has a native owner.
Oracle: tests/world_host_menu_original.inc (port/build/reviews/OG-229/og229_oracle.py); tests world_host_menu,
world_host_menu_assets.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailMenuHost::depth` (retail_menu.h:157) | frame | MenuFX +0xe4 | ? | no callee named | MenuRuntime:real | real 1 |
| `RetailMenuHost::timeStamp` (retail_menu.h:158) | frame | `StateMachine::getTimeStamp` 0x2d6195 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | MenuRuntime:throw | real 1 |
| `RetailMenuHost::touches` (retail_menu.h:159) | frame | TouchScreen vt+0x54 (ids) | (virtual vt+0x54) | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::touch` (retail_menu.h:160) | frame | TouchScreen vt+0x40 | (virtual vt+0x40) | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::touchInZone` (retail_menu.h:161) | frame | TouchScreen vt+0x34 | (virtual vt+0x34) | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::clearTouches` (retail_menu.h:162) | frame | `TouchScreenBase::clear` 0x34c399 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | MenuRuntime:throw | real 1 |
| `RetailMenuHost::updateCursor` (retail_menu.h:163) | frame | `RenderFX::UpdateCursor` 0x3ef511 | RenderFX | cited: gameswf_ext.h:179 setLocalMatrix; retail_menu.cpp:168 RetailRenderFX::updateCursor | MenuRuntime:throw | real 1 |
| `RetailMenuHost::updateMenuFX` (retail_menu.h:164) | frame | MenuFX vt+0x10 (Update(int, false)) | (virtual vt+0x10) | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::widgetCount` (retail_menu.h:165) | frame | +0x1a8 | ? | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::widgetPresent` (retail_menu.h:166) | frame | widgets[index] != nullptr | ? | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::widgetVisible` (retail_menu.h:167) | frame | `MenuWidget::IsVisible` 0x2ebe35 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | MenuRuntime:throw | real 1 |
| `RetailMenuHost::widgetCharacterVisible` (retail_menu.h:168) | frame | character vt+0x148 | (virtual vt+0x148) | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::widgetCharacterPlayState` (retail_menu.h:169) | frame | character vt+0x8c | (virtual vt+0x8c) | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::hideWidgetCharacter` (retail_menu.h:170) | frame | character vt+0x144(false) | (virtual vt+0x144) | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::tutorialCursorPressed` (retail_menu.h:171) | frame | `Widgets::Tutorial` | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | MenuRuntime:throw | real 1 |
| `RetailMenuHost::optionSettingsDepth` (retail_menu.h:172) | frame | getState(...)->GetDepth() | ? | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::refreshOptionSettings` (retail_menu.h:173) | frame | `Menus::OptionGameSettings::Refresh` 0x2e7989 | MenuManager | callee not cited natively (class port: retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime) | MenuRuntime:throw | real 1 |
| `RetailMenuHost::playSound` (retail_menu.h:174) | frame | `SoundManager::playEx` 0x352b69 | SoundManager | cited: retail_audio.cpp:1068 type; retail_audio.h:337 RetailAudio::play | MenuRuntime:throw | real 1 |
| `RetailMenuHost::pushState` (retail_menu.h:176) | frame | MenuFX state stack MenuFX vt+0x24 | (virtual vt+0x24) | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::switchState` (retail_menu.h:177) | frame | MenuFX vt+0x28 | (virtual vt+0x28) | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::popState` (retail_menu.h:178) | frame | MenuFX vt+0x2c | (virtual vt+0x2c) | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::currentStateName` (retail_menu.h:179) | frame | GetCurrentState()+8 | ? | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::refreshCurrentState` (retail_menu.h:180) | frame | GetCurrentState() vt+0x30 | (virtual vt+0x30) | no callee named | MenuRuntime:throw | real 1 |
| `RetailMenuHost::findText` (retail_menu.h:182) | frame | `RenderFX::Find` | RenderFX | cited: menu_runtime.cpp:268 findText | MenuRuntime:real | real 1 |
| `RetailMenuHost::textVisible` (retail_menu.h:183) | frame | vt+0x148 | (virtual vt+0x148) | no callee named | MenuRuntime:real | real 1 |
| `RetailMenuHost::setTextVisible` (retail_menu.h:184) | frame | vt+0x144 | (virtual vt+0x144) | no callee named | MenuRuntime:real | real 1 |
| `RetailMenuHost::setMenuText` (retail_menu.h:185) | frame | `RenderFX::SetText` | RenderFX | cited: menu_runtime.cpp:287 setMenuText; vulkan.cpp:3611 ? | MenuRuntime:real | real 1 |
| `RetailMenuHost::textHeight` (retail_menu.h:186) | frame | get_member("textHeight") | ? | no callee named | MenuRuntime:real | real 1 |
| `RetailMenuHost::textY` (retail_menu.h:187) | frame | get_member("_y") | ? | no callee named | MenuRuntime:real | real 1 |
| `RetailMenuHost::setTextY` (retail_menu.h:188) | frame | set_member("_y") | ? | no callee named | MenuRuntime:real | real 1 |
| `RetailMenuHost::screenHeight` (retail_menu.h:189) | frame | `Application::GetScreenDimensions` 0x2d483d | Application | callee not cited natively (class port: none (application statics)) | MenuRuntime:real | real 1 |
| `RetailMenuHost::string` (retail_menu.h:190) | frame | `StringManager::getString` 0x34bb5d | MenuManager | cited: retail_text.h:77 RetailStringManager::getString | MenuRuntime:real | real 1 |

### K43 Menu map and RenderFX hosts (30 methods; load 0, teardown 0)

Files: `port/menu_runtime_map.cpp`, `port/menu_runtime_renderfx.cpp`. Depends on: K42.
Front-end.
OG-230 status: `RetailMenuMapWorldHost` (menu_runtime_map.h) is the K43 RetailMenuMapHost: Application::
GetScreenDimensions, PlayerTest::GetPlayer's LevelObject::GetPosition / GetFront and getVehicle (the seat's
GetPosition / GetFront), the application TouchScreenBase (getTouchIDList, getFirstTouchPoint, getTouchPoint) and
the CHudManager MiniMap +0x3c tracking list with AnimObject::UpdateFrame (RetailMiniMap::tracked,
RetailAnimObject::update). A NULL Player or touch point throws naming the original. No production state
composes it yet (no MenuFX "Map" state is pushed). `RetailMenuRenderFXHost` (menu_runtime_renderfx.h) is the
K43 RetailRenderFXHost over the GameSWF fork and a RenderFX +0xc8 listener; orientation is the base
render_handler::get_orientation 0x3c6428 (MenuRaster does not override it). menu_runtime.cpp still carries its
own RetailRenderFXHost block (K42's file): the consolidation hook is port/build/reviews/OG-230/notes.md.
Oracle: tests/world_host_menu_map_original.inc (port/build/reviews/OG-230/og230_oracle.py); tests
world_host_menu_map, world_host_menu_map_assets.

| Interface::method | Phase | Original callee | Owner | Native owner / citation | Prod impl | Test hosts |
| --- | --- | --- | --- | --- | --- | --- |
| `RetailRenderFXHost::orientation` (retail_menu.h:79) | frame | gameswf render_handler vt+0xa4 | RenderFX | no callee named (class port: menu_runtime.cpp / gameswf_ext (RenderFX)) | - | real 1 |
| `RetailRenderFXHost::geometry` (retail_menu.h:80) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailRenderFXHost::rootMovie` (retail_menu.h:81) | frame | root +0x10 | ? | no callee named | - | real 1 |
| `RetailRenderFXHost::notifyMouseState` (retail_menu.h:82) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailRenderFXHost::topmostEntity` (retail_menu.h:83) | frame | character vt+0x60 | (virtual vt+0x60) | no callee named | - | real 1 |
| `RetailRenderFXHost::worldMatrix` (retail_menu.h:84) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailRenderFXHost::isSprite` (retail_menu.h:85) | frame | is(2) | ? | no callee named | - | real 1 |
| `RetailRenderFXHost::gotoLabeledFrame` (retail_menu.h:86) | frame | vt+0x90 | (virtual vt+0x90) | no callee named | - | real 1 |
| `RetailRenderFXHost::gotoFrame` (retail_menu.h:87) | frame | vt+0x13c | (virtual vt+0x13c) | no callee named | - | throw 1 |
| `RetailRenderFXHost::setPlayState` (retail_menu.h:88) | frame | vt+0x88, 0 play 1 stop | (virtual vt+0x88) | no callee named | - | real 1 |
| `RetailRenderFXHost::playState` (retail_menu.h:89) | frame | vt+0x8c | (virtual vt+0x8c) | no callee named | - | real 1 |
| `RetailRenderFXHost::spriteEnabled` (retail_menu.h:90) | frame | sprite +0x2a4 | ? | no callee named | - | real 1 |
| `RetailRenderFXHost::setSpriteEnabled` (retail_menu.h:91) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailRenderFXHost::characterMouseFlag` (retail_menu.h:92) | frame | character +0x133 | ? | no callee named | - | real 1 |
| `RetailRenderFXHost::name` (retail_menu.h:93) | frame | +0x88 tu_string | ? | no callee named | - | real 1 |
| `RetailRenderFXHost::setCursorMatrix` (retail_menu.h:94) | frame | +0xe0, +0xf8 | ? | no callee named | - | real 1 |
| `RetailRenderFXHost::findCharacters` (retail_menu.h:95) | frame | (no comment) | ? | no callee named | - | mixed 1 |
| `RetailRenderFXHost::invokeASCallback` (retail_menu.h:96) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailRenderFXHost::advance` (retail_menu.h:97) | frame | root::advance | ? | no callee named | - | real 1 |
| `RetailRenderFXHost::onEvent` (retail_menu.h:99) | frame | `RenderFX::EventListener` | RenderFX | cited: menu_runtime.cpp:231 onEvent | - | real 1 |
| `RetailRenderFXHost::canHandleEvent` (retail_menu.h:100) | frame | vt+0x8 | (virtual vt+0x8) | no callee named | - | real 1 |
| `RetailMenuMapHost::screenDimensions` (retail_menu.h:271) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailMenuMapHost::playerPosition` (retail_menu.h:272) | frame | player +4 vt+0x30 | (virtual vt+0x30) | no callee named | - | real 1 |
| `RetailMenuMapHost::playerDirection` (retail_menu.h:273) | frame | player +4 vt+0x3c | (virtual vt+0x3c) | no callee named | - | real 1 |
| `RetailMenuMapHost::playerInVehicle` (retail_menu.h:274) | frame | player vt+0x1c != nullptr | (virtual vt+0x1c) | no callee named | - | real 1 |
| `RetailMenuMapHost::vehiclePosition` (retail_menu.h:275) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailMenuMapHost::vehicleDirection` (retail_menu.h:276) | frame | (no comment) | ? | no callee named | - | real 1 |
| `RetailMenuMapHost::touches` (retail_menu.h:277) | frame | TouchScreen vt+0x54 / vt+0x44 | (virtual vt+0x54) | no callee named | - | real 1 |
| `RetailMenuMapHost::trackedObjects` (retail_menu.h:278) | frame | MiniMap +0x3c list: AnimObject, +0x10 | MiniMap | no callee named (class port: retail_minimap.h RetailMiniMap / RetailMapState) | - | real 1 |
| `RetailMenuMapHost::updateTrackedFrame` (retail_menu.h:279) | frame | `AnimObject::UpdateFrame` 0x3495b1 | AnimObject | cited: retail_hud.cpp:362 size_t; retail_hud.h:149 RetailAnimObject::update | - | real 1 |

## Natively backed host methods (done)

| Interface::method | Production implementation | Phase |
| --- | --- | --- |
| `RetailCameraHost::position` | CityCameraHost:mixed; RetailPlayerCameraHost:real | frame |
| `RetailCameraHost::front` | CityCameraHost:real; RetailPlayerCameraHost:real | frame |
| `RetailCameraHost::right` | CityCameraHost:real; RetailPlayerCameraHost:real | frame |
| `RetailCameraHost::hasSceneNode` | CityCameraHost:real; RetailPlayerCameraHost:real | frame |
| `RetailCameraHost::heightAboveGround` | CityCameraHost:real; RetailPlayerCameraHost:real | frame |
| `RetailCameraHost::cameraOffset` | CityCameraHost:real; RetailPlayerCameraHost:real | frame |
| `RetailCameraHost::setCameraOffset` | CityCameraHost:real; RetailPlayerCameraHost:real | frame |
| `RetailCameraHost::playerTarget` | CityCameraHost:real; RetailPlayerCameraHost:real | frame |
| `RetailScriptHost::player` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::gameObjectByName` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::objectCategory` | RetailMissionScriptHost:recorded | frame |
| `RetailScriptHost::objectName` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::speed` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::movementFlags` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::walkToLocation` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::runToLocation` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::npcFlags` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::npcTagForKill` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::vehicleTagForKill` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::checkpointRadius` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::checkpointMinimumWanted` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::checkpointMaximumWanted` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::checkpointStopsPlayer` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::playerContext` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::setPlayerPendingVehicle` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::setPlayerCheckpointObject` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::setSceneCamera` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::setTouchScreenInputs` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::setTutorialIds` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::setSoundUnknown140` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::setWantedLevel` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::processWantedLevel` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::storeWantedLevel` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::resetWantedLevel` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::lockWantedLevel` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::unlockWantedLevel` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::restoreWantedLevel` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::raceState` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::missionLastObjectiveText` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::missionMessage` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::missionResumeFadeOut` | RetailMissionScriptHost:real | frame |
| `RetailScriptHost::missionSkipFadeOut` | RetailMissionScriptHost:real | frame |
| `RetailWorldLoadHost::loadPerformanceProfile` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::addMaterialRenderer` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::createSunGlow` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::cleanNode` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::setScriptDebug` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::loadMissions` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::mainMenuGameContinue` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::loadScript` | RetailSessionHost:mixed | load |
| `RetailWorldLoadHost::loadHighlights` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::loadBloodObjects` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::setScriptPlayer` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::cameraEnterPlayerMode` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::createBulletManager` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::createTrailManager` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::setFog` | RetailSessionHost:mixed | load |
| `RetailWorldLoadHost::setOrientation` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::wantedLevelManager` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::allocSoundBuffers` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::inCinematic` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::setCameraTouchScreenInputs` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::setDrawAll` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::initControls` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::controlsLocked` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::unlockControls` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::playlist` | RetailSessionHost:real | load |
| `RetailWorldLoadHost::initIPod` | RetailSessionHost:empty | load |
| `RetailWorldLoadHost::useIPodRadio` | RetailSessionHost:empty | load |
| `RetailWorldLoadHost::setPlaylist` | RetailSessionHost:empty | load |

## Seam interfaces: methods with a non-native branch (native partial blockers)

| Interface::method | Backing | Production implementation | Original callee |
| --- | --- | --- | --- |
| `RetailActorAnimationSceneHost::constructAnimator` | partial | RetailActorAnimationHost:mixed | (no comment) |
| `RetailActorAnimationSceneHost::retainAnimatorTimeline` | partial | RetailActorAnimationHost:mixed | (no comment) |
| `RetailActorAnimationSceneHost::bindAnimatorToActor` | partial | RetailActorAnimationHost:mixed | (no comment) |
| `RetailActorAnimationSceneHost::findNodeByUID` | partial | RetailActorAnimationHost:mixed | (no comment) |
| `RetailActorAnimationSceneHost::setFirstChildRenderingLayer` | partial | RetailActorAnimationHost:mixed | (no comment) |
| `RetailAiNpc::target` | partial | RetailAiNpcBinding:mixed | Character+260 |
| `RetailAiNpc::weaponType` | partial | RetailAiNpcBinding:mixed | `Weapon::getWeaponType` 0x330355 |
| `RetailAnimationPoseEvaluator::evaluate` | partial | RetailActorPose:mixed | (no comment) |
| `RetailMediaBackend::pump` | partial | WaveOutMediaBackend:mixed | (no comment) |
| `RetailCharacterCombat::combatTarget` | partial | RetailNpcCombatBinding:mixed | +260 |
| `RetailCharacterCombat::combatRotation` | partial | RetailNpcCombatBinding:mixed | sceneNode getRotation |
| `RetailCharacterCombat::combatSetRotation` | partial | RetailNpcCombatBinding:mixed | sceneNode setRotation |
| `RetailCharacterCombat::combatShadowSetVisible` | partial | RetailNpcCombatBinding:mixed | shadowNode setVisible |
| `RetailGameObjectListEntity::metatype` | partial | RetailLevelObject:mixed | (no comment) |
| `RetailGameObjectLifetime::preflightDestroy` | partial | RetailGameObjectManager:mixed | Throws to reject destroying this entity (active target lease |
| `RetailGameObjectFactory::createWeapon` | partial | IndexCreators:throw; RetailCanonicalGameObjectFactory:mixed | `Weapon::Load` 0x330665; `Weapon::Weapon` 0x330549 |
| `RetailGameObjectFactory::createSpawnPoint` | partial | IndexCreators:throw; RetailCanonicalGameObjectFactory:mixed | `SpawnPoint::Load` 0x306b11; `SpawnPoint::SpawnPoint` 0x306df1 |
| `RetailDriveWellVehicle::setFlags511` | native (OG-219) | RetailDriveWellVehicleOf:real (RetailVehicle::setStopFlags) | Vehicle +511 store (evaluate clears bit 1, value 2) |
| `RetailScenePoolFactory::constructScene` | partial | IndexCreators:throw; RetailGameBillboardFactory:mixed | (no comment) |
| `RetailWeaponObjects::createWeapon` | partial | RetailWeaponGameObjects:mixed | `GameObjectManager::CreateGameObjectFromMetatype` 0x315969 |
| `RetailWeaponObjects::addGameObjectOfType` | partial | RetailWeaponGameObjects:mixed | `GameObjectManager::AddGameObjectOfType` 0x314eed; `LevelObject::s_type` |

## Application state machine (OG-249)

STATE_MACHINE.md. New interfaces (all answered by production owners or the application):

| Interface | Methods | Production owner |
| --- | --- | --- |
| `RetailGSLoadingHost` (retail_state_machine.h) | disableTouchScreen, enableTouchScreen, clearTouchScreen, setText (int / text), screen, setGameLoaded, loadingUpdate | `RetailWorldSession::LoadingCallees`: the application TouchScreenBase and RetailMenuManager, `RetailWorldSessionOwners::loadingScreen`, `RetailWorldLoader::setGameLoaded`, `RetailLoadingState::update` over the loader and the session's `Loading` |
| `RetailLoadingScreen` (retail_state_machine.h) | background, createBackground, beginDraw, paintFrame, endDraw | the application (OG-151: vulkan.cpp); tests: `RigLoadingScreen` over `retailLoadLoadingBackground` |
| `RetailGS3DStuffHost` (retail_state_machine.h) | events, playerAmbientSound, playAmbientSound, showHud, clearTouchScreen, realTime, setLastTime, renderLock | `RetailWorldSession::GameStateHost`: session host EventManager, PlayerTest::getAmbientSound, K12 `playBracketed(id, true)`, K11 `show`, TouchScreenBase, device timer, `RetailWorldLoader::setLastTime`; `renderLock` throws (Lock::render 0x2fd291 unported) |
| `RetailWorldKindsMenus` (K42) | pushCarRentalMenu, pushWeaponShopMenu, pushCarRepairMenu | `RetailWorldSession::ShopMenus` over `RetailApplicationStates` (throws: GS*Menu unported) |

`RetailWorldSessionOwners`: `kindsMenus` removed; `stateMachine` (the application's StateMachine) and
`loadingScreen` added. The rig `StrictKindsMenus` of tests/world_session.cpp, world_host_npc.cpp and
world_host_player.cpp is gone.
