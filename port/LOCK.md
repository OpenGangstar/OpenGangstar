# Lock and targeting hosts (OG-187, cluster K03)

`retail_lock.h/.cpp` port Lock.cpp of `libsanangeles.so`: the target-lock billboard singleton.
`world_host_targets.h/.cpp` implement the 13 K03 host methods of HOST_INVENTORY.md over it and the
other native owners.

## Lock

Lock is 12 bytes: +0 a timer value, +4 the target `LevelObject*`, +8 the `CustomBillboardSceneNode*`.

| Original | Native |
| --- | --- |
| `Lock::Lock(const char*, ISceneNode*, bool)` 0x2fd079 | `RetailLock::RetailLock` |
| `Lock::getInstance()` 0x2fd1cd (`s_lock` 0x4b800c) | `RetailLockInstance::getInstance` |
| `Lock::setTarget(LevelObject*)` 0x2fd205 | `RetailLock::setTarget` |
| `Lock::clean()` 0x2fd055 | `RetailLockInstance::clean` |
| `CustomBillboardSceneNode::setParent` 0x2f79e5 / `setLength` 0x2f7a55 (OG-139) | `RetailCustomBillboard`, plus the node `setVisible` that setParent makes |
| `CColladaDatabase::constructScene(name, factory)` 0x297ddc -> `constructScene(true)` 0x297d8d | `RetailGameBillboardFactory::constructScene` (its OG-235 tail `RetailColladaAnimatorDatabase::attachSceneAnimator`) |
| `ISceneNode::setMaterialType` 0x2729b9 (through `setChildrenMaterialType` 0x2f7c71) | `setRetailActorChildrenMaterialType` (OG-234; see "Material type") |
| `ISceneNode::removeChild` 0x2731f5 | `RetailWorldLevelObjectTargets::removeChild` |
| `NPC::notifyTargeted(bool, Character*)` 0x2fedad | `retailNpcNotifyTargeted` |
| `Lock::render()` 0x2fd291 (OG-347; `GS3DStuff::draw` 0x2db999) | `RetailLock::render`, `RetailLockInstance::render` |
| `LevelObject` vt+0x50 `getHealth` / vt+0x4c `getMaxHealth` (Character 0x2f1475 / 0x2f146d, Vehicle 0x307b69 / 0x307b61, LevelObject 0x2f74f1 / 0x2f74ed) | `retailLevelObjectHealth` / `retailLevelObjectMaxHealth` |
| `CustomBillboardSceneNode::setColor` 0x2f7ce9 | `setRetailActorColor(root, colour, 0)` |

### Constructor 0x2fd079

The two arguments after the name are never read. `getInstance` passes `("./sfx_lock.bdae", NULL, true)`;
the name is at .rodata 0x41d8c0. In order, the constructor:

1. Stores +4 = NULL.
2. Calls `device->getVideoDriver()` (vt+0x18, `CIrrDeviceStub::getVideoDriver` 0x1dea21). The result
   is unused, so there is no native statement.
3. Calls `device->getSceneManager()` (vt+0x24).
4. Builds a stack `CGameBillboardFactory`. Its vtable (0x4aad28) overrides only `createScene`.
5. Calls `constructScene("./sfx_lock.bdae", &factory)`. That function always passes `true` to
   `constructScene(bool)`, so after the nodes it runs `constructAnimator() const`. When that returns an
   animator, it does `root->addAnimator` and `drop`.
   * `sfx_lock.bdae` has a `Plane02-node-scale` animation, so the root gets the real
     `RetailColladaAnimator` and its fresh timeline.
   * The factory inherits `CColladaFactory::createAnimator` 0x29d395, so the native DefaultFactory
     `RetailColladaAnimatorDatabase::constructAnimator` is the same construction.
   * Since OG-235 the tail is the factory's: `RetailGameBillboardFactory::constructScene` ends with
     `RetailColladaAnimatorDatabase::attachSceneAnimator` over the application database
     (`RetailLockWorld::animators`, which the `RetailLockInstance` factory borrows), as all 9
     original callers of 0x297ddc run it (Item glow pools `Pool::extend` 0x32262a / 0x32240a
     included: `badge_glow.bdae` and `collectible_glow.bdae` carry no animation, so their roots
     stay without one). `RetailLock` no longer constructs or holds an animator; its
     `setLength(1000)` reads the root through the first-animator view
     (`root.animatorCount()`, then `retailFirstAnimatorTimeline(root)`, ACTOR_SCENE.md), and the
     `sfx_lock.bdae` animation library is decoded once, by the database.
6. Stores +8, the result adjusted from its ISceneNode subobject (+0x64).
7. Calls `setLength(1000)`. The first animator has a timeline, so the original calls
   `setLoop(+0x1fd = false)` (timeline vt+0x40) and stores `getCurrentClipLength()` (vt+0x34) at +0x204.
   That value is 200 ms for `sfx_lock.bdae`; 1000 is used only when there is no timeline.
8. Calls `setChildrenMaterialType(node, 14)`.
9. Calls `setChildrenMaterialFlag(node, flag, false)` for 0x80, 0x100, 0x200 and 0x2, through
   `setRetailActorMaterialFlag`. Each call visits the node's own materials, then every child.
10. Calls `getRootSceneNode()->addChild(node)` (`RetailActorGraph::attachActor`), then
    `billboard->drop()`. After that, the scene-root edge is the only owner; `RetailLock` keeps a weak
    +8.
11. Stores +0 = `device->getTimer()->getRealTime()` (`CTimer` vt+0x8; `RetailScenePoolTimer`).
12. Runs `~CGameBillboardFactory`. The native factory is owned by `RetailLockInstance` instead, because
    `RetailGameBillboardFactory` holds the `CustomBillboardSceneNode` state of each billboard it built.

### setTarget 0x2fd205

1. Stores +4 = target.
2. NULL target: `setParent(NULL)`, which hides the node.
3. Otherwise the category is the raw `s_type[target byte +0x24]` read, not the virtual `getSpawnType`.
   * Category 3 (vehicle): `setScale(2, 2, 2)` and +0x20c = 100.
   * Any other category: `setScale(1, 1, 1)` and +0x20c = 0.
4. Then `setParent(target +0x10)`:
   * a new non-NULL parent is stored, arms the animation and shows the node;
   * the same parent does nothing;
   * NULL (a target without a scene) hides the node.

The NULL path leaves the scale and the Z offset unchanged. The native parent word is the identity of
the target scene's root node (`parentNode()`).

### render 0x2fd291 (OG-347)

`GS3DStuff::draw` 0x2db999 is `Lock::getInstance()->render()`; the session's `GameStateHost::renderLock`
calls `RetailLockInstance::render`. In order, render:

1. Returns when +4 is NULL (no other call).
2. Calls the target's vt+0x50 `getHealth`. A value `<= 0` (signed) runs `setTarget(NULL)`, then the
   billboard's +0x64 ISceneNode `setVisible(false)` (vt+0x50, `ISceneNode::setVisible` 0x27305d) and the
   billboard's vt+0x24 `render`, and returns. `CustomBillboardSceneNode::render` 0x2f7a21 is an empty
   `bx lr`, so it has no native statement.
3. Reads `now = Application::GetInstance()->device->getTimer()->getRealTime()` and compares it, unsigned,
   against `+0 + 750` and `+0 + 1000` (32-bit sums that wrap):
   * `now >= +0 + 750` and `now < +0 + 1000`: `setColor(billboard, SColor 0xffffffff)` (white);
   * otherwise `now < +0 + 1000`: `getHealth` again, then vt+0x4c `getMaxHealth`, and the soft-float
     `v = (u8)__aeabi_f2iz((1.0f - (float)health / (float)maxHealth) * 255.0f)`; the SColor bytes are
     `{v, ~v, 0, 0xff}`, the word `0xff000000 | (255 - v) << 8 | v`;
   * otherwise: `+0 = getTimer()->getRealTime()` (a second read), which restarts the cycle.
4. Shows the billboard (`setVisible(true)`) and calls its empty `render`.

`setColor` 0x2f7ce9 ignores its `this`: for its ISceneNode argument (the billboard's +0x64), an ordinary
(`daem`) or skinned (`daes`) mesh node gets `getMaterial(0)` (vt+0x94) current colour, inlined
`SMaterial::setColor` with the +0x58 / +0x28 dirty logic, and stops; any other node recurses into
`getChildren()`. That is `setRetailActorColor(node, colour, 0)` (`RetailMaterialState::setColor` selector
0). The native setVisible updates the node and the `RetailCustomBillboard` copy of its visibility.

Only Character and Vehicle override vt+0x50 / vt+0x4c (functions.tsv / symbols.tsv); every other LevelObject
keeps LevelObject's `movs r0, #0`, so an Item / Weapon / Rocket target is cleared at its first render.
`__aeabi_f2iz` is the PLT import (libgcc `__fixsfsi`): truncation toward zero, NaN 0, saturation, which a
`getMaxHealth()` of 0 (an infinite quotient) reaches. The soft-float `i2f` / `fdiv` / `fsub` / `fmul` are
single-precision IEEE operations, which the `/fp:strict` x64 build of `retail_lock.cpp` performs in the
same order.

### getInstance and clean

`getInstance` 0x2fd1cd constructs `s_lock` lazily, at the first call. `clean` 0x2fd055 only runs
`operator delete(s_lock)` and sets `s_lock = NULL`:

* Lock has no destructor body.
* The old billboard stays under the scene root.
* The next `getInstance` builds a new Lock and a new billboard.

GS3DStuff calls `clean` at 0x2dea0c and 0x2df4c6.

### Native contracts

* A non-NULL target must be a canonical LevelObject owned by one `std::shared_ptr`. Lock keeps a weak
  lease beside the raw identity.
* `target()` throws on an expired non-NULL identity. The original would read a dangling pointer.
* `targets(object)` (the `Lock::getInstance()->target == object` reads) compares false for an expired
  identity.
* `activateBillboardAnimation()` is the inlined `billboard->activateAnimation()` of
  `Character::shooted` 0x2f6ba2 and `Vehicle::shooted` 0x308eb6, which sets byte +0x1fc = 1. It is
  what `RetailCharacterHost::activateLockBillboard` names.

### Material type

`setChildrenMaterialType` 0x2f7c71 is `setRetailActorChildrenMaterialType` (OG-234,
MATERIAL_RENDERERS.md "Material type setter"): `ISceneNode::setMaterialType` 0x2729b9 on the node,
then every child, with no `notifyMaterialChanged`. Per material, a different type is stored at
SMaterial +4 (`RetailActorMaterial::type`, the word the renderer reads) and sets bit 0 of the dirty
word +0x58. For `sfx_lock.bdae`, `Material__25` decodes to type 0, so the type does change.

The billboard's mesh child still has +0x155 set from its construction, so its first registration
caches the transparent pass of type 14 (`TRANSPARENT_ALPHA_CHANNEL`). `retail_lock_assets` draws the
targeted billboard through `retailActorSceneDrawList`: one type-14 surface in the transparent list.
`RetailLock` keeps no type record.

**Production duplicates (OG-151 consolidation target).** vulkan.cpp keeps its own lock-on state:
`CityRender::payphoneLockTarget` / `payphoneLockMarker` / `payphoneTargetLocked` (toggled with the
payphone fight, the marker drawn by presentCity), city_view `CityPlayback::locoLockTarget` (OG-447: both are
taken by the punch press through PlayerTest::getAttackableTarget 0x303315 and released by the lock button, as
PlayerTest::attack / toggleLock; COMBAT.md "The player's lock and punch (OG-447)"; OG-449: also taken and released
by the left-click camera tap, CAMERA.md "Tap targeting (OG-449)"), and
`CityCameraWorld::lockTargetBase` / `lockTargets`. All of them become `RetailLockInstance` and its
billboard when OG-151 composes the session.

## K03 host methods

| Host method | Production implementation | Original |
| --- | --- | --- |
| `RetailPlayerTargetCamera::mode` | `RetailWorldTargetCamera::mode`: `RetailCameraManager::mode` | CameraManager +0x10 |
| `RetailPlayerTargetCamera::enterMode` | `RetailWorldTargetCamera::enterMode`: `RetailCameraManager::enterMode(host, mode, host.identity(source), t, flag)` over the OG-173 `RetailPlayerCameraHost` | `CameraManager::enterMode` 0x3322bd |
| `RetailPlayerTargetLock::setTarget` | `RetailLockInstance::setTarget`: `getInstance().setTarget(entity as LevelObject)` | `Lock::getInstance` / `setTarget` (0x3012c8) |
| `RetailPlayerTargetHost::notifyNpcTargeted` | `RetailWorldPlayerTargets`: `retailNpcNotifyTargeted` on the native `RetailNpc` (`setTargetingCharacter`), the application `RetailWeaponManager::getCurrentWeapon` and `RetailEventManager` | `NPC::notifyTargeted` 0x2fedad |
| `RetailPlayerTargetHost::camera` | `RetailWorldPlayerTargets::camera`: the `RetailWorldTargetCamera` | `CameraManager::getInstance` 0x332539 |
| `RetailPlayerTargetHost::combatIdle` | `RetailWorldPlayerTargets::combatIdle`: `retailCharacterGoToCombatIdle(source.playerCombat(player))` | `Character::goToCombatIdle` 0x2f2581 |
| `RetailPlayerTargetHost::lock` | `RetailWorldPlayerTargets::lock`: `getInstance()`, then the `RetailLockInstance` | `Lock::getInstance` 0x2fd1cd |
| `RetailLevelObjectHighlightHost::removeChild` | `RetailWorldLevelObjectTargets::removeChild` | `ISceneNode::removeChild` 0x2731f5 |
| `RetailLevelObjectLock::targets` | `RetailLockInstance::targets` | `Lock::getInstance()->target == this` |
| `RetailLevelObjectTargetHost::player` | `RetailWorldLevelObjectTargets::player`: `RetailCharacterHost::player()->target()`; NULL throws | `PlayerTest::GetPlayer` 0x300dc9 (`s_player`) +264 |
| `RetailLevelObjectTargetHost::lock` | `RetailWorldLevelObjectTargets::lock` | `Lock::getInstance` 0x2fd1cd |
| `RetailExplosionHost::lockTarget` | `RetailLockExplosionTargets::lockTarget` (the K15 facade forwards) | `Lock::getInstance()->target` |
| `RetailExplosionHost::lockClearTarget` | `RetailLockExplosionTargets::lockClearTarget` | `Lock::getInstance()->setTarget(0)` |

`RetailPlayerObjectHost::targetWorld()` (OG-170) is answered by returning a `RetailWorldPlayerTargets`.
The PlayerTest constructor's `_SetTarget(0, false)` at world-load step 9 then does the following, as
`tests/retail_lock.cpp` checks:

1. Reads the camera mode.
2. Makes no NPC call.
3. `Lock::getInstance` constructs the Lock, with the `sfx_lock.bdae` billboard.
4. `setTarget(NULL)` hides that billboard.

### NPC::notifyTargeted 0x2fedad

The function always reads `WeaponManager::getCurrentWeapon()` first. Then:

* **Not targeted:** it raises `EvNPC(16, 4, npc)` (vtable 0x4aa128) and does nothing else.
* **Targeted:** it stores NPC +312 = character, then raises `EvNPC(16, state, npc)`. The state is 3
  when `isGun()` (types 1..6 and 8) or `isProjectile()` (type 7) holds, and 4 otherwise. This branch
  dereferences the weapon, so a NULL weapon throws.

The event is the `RetailAiEvent` that the native EvNPC receivers read.

### removeChild 0x2731f5

The original walks the main node's children:

* **Not found:** it returns false and changes nothing. This is the only case native state can reach.
* **Found:** it clears the child's parent and scene manager, drops it, erases it and notifies the
  manager.

`RetailActorGraph` has nested scene edges since OG-244 (SCENE_GRAPH.md), but their only producer here,
`showHighlight(icon >= 0)`, is not ported, and this host borrows no graph. A found child therefore
throws rather than being detached.

### Composition requirements

The owners `RetailWorldPlayerTargets` needs:

* the application `RetailEventManager` (Application +0x38) and `RetailWeaponManager` (+0x50);
* a `RetailWorldTargetCamera`, over the application `RetailCameraManager` and the OG-173
  `RetailPlayerCameraHost`;
* a `RetailPlayerCombatSource`: the Player's `RetailCharacterCombat` view, owned by the K05 Player
  frame host. `RetailPlayerObject` does not implement it;
* the `RetailLockInstance`.

The owners `RetailWorldLevelObjectTargets` needs:

* the session `RetailCharacterHost` (its `player()` is `s_player`);
* the `RetailLockInstance`.

The owners `RetailLockInstance` needs:

* the resource `FileSystemBase`;
* the application `RetailColladaAnimatorDatabase`;
* the `RetailActorGraph`;
* the device timer (`RetailScenePoolTimer`);
* `RetailLevelObjectTables`.

## The Lock's own target (OG-706, deviation)

In a car, a tap (CameraManager::processTouchRelease 0x3331ea) stores the target in the Lock alone, and Vehicle::shoot 0x310909
aims at it. `LevelObject::disable` 0x316e81 looks at Lock+4 only when the object is also the Player's target, so a script that
disables the tapped NPC leaves an object without a scene in the Lock, and the next shot dereferences NULL in GetPosition 0x31684e.
`retailVehicleShoot` clears the Lock when its target has no scene and shoots as without a lock. `disable` stays the original's:
when the script enables the object again before the next shot, the lock is still on it, as in the original.

## The billboard over its target (OG-754)

The billboard is the root node of a CGameBillboardFactory scene, a `CustomBillboardSceneNode`. The animation pass of the
session's graph runs its OnAnimate 0x2f800d, which turns it to the CameraManager's camera and puts it at its parent's position
(100 cm higher over a vehicle). Until OG-754 the session ran the plain `ISceneNode::OnAnimate`, so the arrows stood at the
origin of the city and were never seen. `RetailLockInstance::setBillboardCamera` gives the camera; a visible billboard without
one throws, and so does one whose parent's scene is gone.

## Not ported

* **Material type:** see "Material type" above.

## Validation

`port/build/og187/og187_lock.py` (reference only) runs the original ARM code under unicorn and writes
`tests/retail_lock_original.inc`:

* `Lock::Lock`, `getInstance`, `setTarget`, `clean`;
* `CustomBillboardSceneNode::setParent`, executed rather than used as an endpoint;
* `NPC::notifyTargeted` with the real `Weapon::isGun` / `isProjectile`.

Its endpoints are Application, the device / scene-manager / root / timer virtuals, `constructScene`,
the OG-139 billboard helpers, drop, the factory destructor, the node `setVisible` / `setScale`,
`getCurrentWeapon`, `EventManager::raise`, `~EvNPC` and `new` / `delete`.

`retail_lock_test` compares:

* **NPC::notifyTargeted:** all 80 original lines for targeted 0/1 and weapon types 0..9, including the
  +312 store happening before the raise.
* **The Lock trace, with `--assets`:** all 15 original state lines over the real `sfx_lock.bdae`
  billboard. These are:
  * first and second `getInstance`;
  * 10 setTarget steps: NULL, vehicle, the same vehicle, npc, item, npc, a target without a scene,
    NULL twice, vehicle;
  * `clean`;
  * the rebuilt Lock with a new timer value;
  * a setTarget through `RetailLockInstance`.
* **The constructor's original 16-call list**, with the native effect of each statement:
  * the animator and timeline;
  * the clip length 200;
  * the material type and flags;
  * the scene-root edge;
  * graph-only ownership.
* **The explosion rows**, and the step-9 `_SetTarget(0, false)` over the production
  `RetailWorldPlayerTargets`.
* **Lock::render (OG-347, with `--assets`):** `port/build/reviews/OG-347/work/og347_oracle.py` (reference
  only) executes the original 304 bytes under unicorn (the OG-217 framework, with the soft-float helpers)
  and writes `tests/retail_lock_render_original.inc`: 69 rows over no target, dead targets (0, -1, -100,
  INT32_MIN), the time windows at four +0 values (1000, and 0xfffffe00 / 0xfffffd00 / 0 where the +750 or
  +1000 sums wrap) and 16 health / maxHealth pairs (maxHealth 0, negative, and saturating quotients
  included; (INT32_MAX, -1) is the positive f2iz saturation, which a plain x64 truncation would get wrong). Its endpoints are getHealth / getMaxHealth, GetInstance / getTimer / getRealTime (scripted),
  setTarget, setColor, setVisible and render. `retail_lock_test` replays every row over a real Lock
  (`sfx_lock.bdae`) targeting a native Character over `badge_glow.bdae`: the getHealth / getMaxHealth /
  getRealTime reads in order, the cleared target, the billboard mesh's material0 colour, the billboard
  visibility and +0 after. It also checks the base LevelObject's 0 / 0 and that an expired target throws.
* **The session draw frame (OG-347):** `world_session_test` runs Application::_Draw's StateMachine::draw on
  GS3DStuff after its first update: Lock::render returns at step 9's NULL target, and with the list-0
  pickable Item (getHealth 0) as the target it clears the target and hides the billboard.
