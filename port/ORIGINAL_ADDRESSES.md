# Addresses of the original in the former city game

The city game (`city_*`, removed by OG-746) named places in the original's code that no other file names. This table keeps what
they say. Each address lies in the function given, by the symbol table of `libsanangeles.so`. The statements come from the comments of the removed code.
The last column is the file that has, or names, the same function for the session.

Ten addresses in the removed comments named the wrong function and are not repeated: `NPC::Load` is 0x2fdcfc (not 0x2fe6c1),
`Character::goToCombatIdle` 0x2f2580 (not 0x2f257d), `Character::clean` 0x2f3038 (not 0x2f1b95), `SpawnPoint::getSpawnObject` 0x306734 (not
0x30651d), `Vehicle::setupSceneNode` 0x309a4c (not 0x309a1d),
`MenuManager::consumedCursors` 0x2e3f18 (not 0x2e45a5), `PlayerTest::setAnim` 0x3018d0 (not 0x305661), `AIManager::onEvent` 0x340740 (not
0x34019d), `Vehicle::ResetBodyPosition` 0x30b68c (not 0x309dd1, which is in `Vehicle::resetPreviousPos`) and `Character::isCurrentAnimation`
0x2f156c (not 0x2f1d0c, which is in `Character::goToIdle`).

| Function | Address | What it does | Session |
|---|---|---|---|
| `irr::collada::CAnimationTrack::applyValue` | 0x28dca4, 0x28dca6 | Times are int32: the interval test is a signed compare (`cmp`, `blt`). | `bres_animation.cpp` |
| `GS3DStuff::SetMaterialType` | 0x2dc0b6 to 0x2dc0d2 | Walks the node's children (getChildren) and sets the type in the materials of every node below. | `retail_vehicle.cpp` |
| `GS3DStuff::SetMaterialFlag` | 0x2dc102 to 0x2dc120 | Walks the children in the same way. | `retail_level_object.cpp` |
| `GS3DStuff::checkForDespawn` | 0x2dd0cc to 0x2dd0da | An object with none of the flags +4 & 0x490 is kept; only one that has any of them reaches the distance test. | `world_host_gs3d.cpp` |
| `GS3DStuff::checkForDespawn` | 0x2dd10e | A wreck that has faded (+4 bit 0x800) goes at once, within the car centre, too. | `world_host_gs3d.cpp` |
| `GS3DStuff::checkForDespawn` | 0x2dd1b0 to 0x2dd1bc | A dead car goes straight to the distance test. | `world_host_gs3d.cpp` |
| `GS3DStuff::update` | 0x2e09dc | Asks for the Player's vehicle by getVehicle. | `world_host_gs3d.cpp` |
| `GS3DStuff::update` | 0x2e0b20, 0x2e0b26 | An object that is kept is updated only if its scene node (+0x10) is visible (vt+0x48); a car waits for the Player's Update (0x2e08a4). | `world_host_gs3d.cpp` |
| `Character::startTurn` | 0x2f17ca, 0x2f17ce | A zero direction changes nothing. | `retail_character.h` |
| `Character::startTurn` | 0x2f17f0 | The clip is the literal 201, not a specific animation. | `retail_character.h` |
| `Character::setAnimation` | 0x2f1dc0, 0x2f1dc4 | 0x2f1dc0 is the test for animation -1 (to 0x2f1e74). The test for the animation that runs already (+0x7c) follows at 0x2f1dc4. | `retail_character.cpp` |
| `Character::checkForWeaponReload` | 0x2f2090, 0x2f209a | No weapon returns; so does weapon type 0 (fists). | `retail_character.h` |
| `Character::cleanPhysic` | 0x2f2ffa, 0x2f300c | Deletes the body's user data before DestroyBody. | `retail_character.h` |
| `Character::resetCollisions` | 0x2f3096 | Only with a body (+180). | `retail_character.h` |
| `Character::Update` | 0x2f4116 to 0x2f4166 | Once none of the clips 13 to 16 of the way out of a car runs, it clears +236 bit 0x400 (mask at 0x2f42b8), resets the collisions and calls setVehicle(NULL). A character who died on the way out (clip 175) gets out of the seat here, without exitVehicle. | `retail_character.cpp` |
| `Character::hitByCar` | 0x2f62f2 to 0x2f644a | Clips by direction: 0 and 1 clip 19, 2 clip 18, 3 clip 17, 6 and 7 clip 20, 4 and 5 clip 21. | `retail_character.h` |
| `Character::punch` | 0x2f7376 to 0x2f73a6 | The hit's place is raised by half of the attacker's height above the ground (+156). | `retail_character.cpp` |
| `NPC::isOutsideSearchRadius` | 0x2fd588 | Reads the position by GetPosition (vt+0x30). | `retail_npc.h` |
| `NPC::_arrest` | 0x2fd6ca, 0x2fd6ec | The only reader of the Player's byte +0x1a1. The constructor stores 0 there (0x303700) and nothing else writes it, so it is always clear. | `retail_npc.h` |
| `NPC::notifyAttacked` | 0x2fed5a | Without a source SetTarget is skipped; EvNPC 9 follows. | `retail_npc.cpp` |
| `NPC::OnDespawn` | 0x2fee96 to 0x2fef3e | With the target in sight (+356 bit 0x200) it raises EvNPC 19. | `retail_npc.cpp` |
| `NPC::Update` | 0x2ffe84 to 0x2ffe8c, 0x30048c to 0x3004b8 | In a cinematic an NPC without a controller (+0x1c) that attacks (+356 bit 0x40) and is no cop clears the bit and raises EvNPC 13. One with a controller goes on. | `retail_npc.cpp` |
| `NPC::Update` | 0x2ffebc | CheckDestination also runs in a cinematic with +356 & 0x2800. | `retail_npc.cpp` |
| `NPC::Update` | 0x2ffef4 to 0x2ffefc | Writes 0 to the body's angular velocity (+0x48) and linear velocity (+0x44, +0x40). | `retail_npc.cpp` |
| `NPC::Update` | 0x2fff34, 0x3005a8 | A dead NPC with +0x1c has no fade of its body. | `retail_npc.cpp` |
| `NPC::Update` | 0x30001e | tagForKill: +356 bit 0x100000, set for a script's NPC. | `retail_npc.cpp` |
| `NPC::Update` | 0x3001f8 to 0x300202 | The way to a car starts again (+356 bit 0x2000): goToVehicle (vt+0xe0). | `retail_npc.cpp` |
| `NPC::Update` | 0x300206 to 0x30021a, 0x300768 to 0x300786 | +356 bit 0x40 without 0x800 and 0x2000, and +236 without 0x30000: triggerCombatSFX (record +12) unless +452 is set, then attackTarget. | `retail_npc.cpp` |
| `NPC::Update` | 0x3003a0 to 0x3003b8 | EvNPC 26 comes at twice the weapon's range. | `retail_npc.cpp` |
| `NPC::Update` | 0x300570 | The arrival at a car's door (+356 0x800 or 0x2000) sets no 0x4000 and raises no EvNPC 1. | `retail_npc.cpp` |
| `NPC::SetTarget` | 0x3009e4 to 0x300a0e | A cop in a car goes to the store (+260, 0x300a04) without the alert. With +356 & 0x2800 no target clears both bits, a car keeps them, the Player or a character on foot clears them. | `retail_npc.h` |
| `PlayerTest::hideMesh` | 0x300d86 to 0x300d9e | +0xf0 is written first, then the scene node's setVisible (vt+0x50). | `retail_player.cpp` |
| `PlayerTest::showMesh` | 0x301596 to 0x3015a0 | The same order. | `retail_player.cpp` |
| `PlayerTest::_SetTarget` | 0x30126e to 0x30128c, 0x3012d2 | The old target is told first; then Lock::target gets the new one with +0x108. | `retail_lock.h` |
| `PlayerTest::_SetTarget` | 0x30133e | CameraManager::enterMode(0, Player, 0.3). | `retail_player_object.cpp` |
| `PlayerTest::switchWeapon` | 0x3016c8 | Returns while the switch is locked. | `retail_player_object.cpp` |
| `PlayerTest::Stop` | 0x301a5c to 0x301a64 | The body's velocity becomes 0. | `retail_player_object.cpp` |
| `PlayerTest::orientTowards` | 0x3022f8 to 0x302310 | The facing (+0x38) becomes GetFront. | `retail_player.cpp` |
| `PlayerTest::shoot` | 0x303b98 | After a shot EvPlayer(22, 2) is raised. | `world_host_player_attack.cpp` |
| `PlayerTest::switchAnim` | 0x303e76 to 0x303eec | The cases 7 and 8, the ways out of a car. | `retail_player.cpp` |
| `PlayerTest::updateAnim` | 0x30400a, 0x30400e | The clock runs first; switchAnim follows when it says that the clip has ended. | `retail_player_object.cpp` |
| `PlayerTest::updateCarInteraction` | 0x30449c to 0x30457e | Case 9. 0x3044c4: the body stands at GetPosition / 100 with angle 0. 0x30451c to 0x304532: the facing is the car's -GetRight. | `retail_player.cpp` |
| `PlayerTest::Respawn` | 0x304ba4 to 0x304bd6 | setAnimation(-1), then the idle 165. | `application_world.cpp` |
| `PlayerTest::Update` | 0x304f72 to 0x3050e0, 0x305706 to 0x30575c | Death: neither death bit (+0xf0 0x4000, 0x2000), no health and no clip of a hit by a car. Then die, and lrand48() % 2 chooses sound 138 or 127. | `retail_player_object.cpp` |
| `PlayerTest::Update` | 0x305204 to 0x3052c6 | The lock ends with a target that is dead, hidden (0x30521a) or in a direction too far away (0x305248). | `retail_player_object.cpp` |
| `PlayerTest::Update` | 0x3053c4 to 0x3053e2 | +0xa4 keeps the floor; the position's height is the floor plus the clip's root height. | `retail_player_object.cpp` |
| `PlayerTest::Update` | 0x305428 to 0x30542e | The get-up clip 164 needs health; without it clip 86 stays down. | `retail_player_object.cpp` |
| `PlayerTest::Update` | 0x305484 to 0x30548c | A turn that ends clears its direction; +0x11c keeps the speed. | `retail_player_object.cpp` |
| `PlayerTest::Update` | 0x30568a to 0x3056d0 | With no lock-out bit (+0xf0 & 0xfe) the Player turns to the target: the difference of both positions. | `retail_player_object.cpp` |
| `PlayerTest::Update` | 0x3056fc to 0x305700 | A dead target gives onObjectKilled, then the target is released. | `retail_player_object.cpp` |
| `PlayerTest::attack` | 0x305a3e to 0x305a4e | The sight's branch comes first, without acquireTarget. | `world_host_controls_foot.cpp` |
| `SpawnPoint::spawn` | 0x306900 to 0x306914 | An object that is no NPC (s_type 5) loses its name (+0x1c, delete[]), so a spawned car is unnamed. | `retail_spawn_point.h` |
| `Vehicle::_resetLights` | 0x30807a to 0x3080fc | Clears the flags 0x200 and 2. | `retail_vehicle.cpp` |
| `Vehicle::repair` | 0x30ba0a to 0x30ba18 | Removes the explosion's animator (+952) from the scene node. | `retail_vehicle.h` |
| `Vehicle::UpdatePhysic` | 0x30e006 to 0x30e10a | SetXForm(pivot, angle - turn). | `retail_vehicle.h` |
| `Vehicle::UpdatePhysic` | 0x30ecfe to 0x30ed60, 0x30f8ac to 0x30f8e8 | The maximum of the forward speed: whole above half of the health (+0x398 / +0x394), else 2 * max(ratio, 0.15) of it. On the material of water (0x30ed5c) it is 5 m/s at most (waterDrag). | `retail_vehicle.h` |
| `Vehicle::UpdatePhysic` | 0x30f1ee to 0x30f230, 0x30f266 to 0x30f280, 0x30f650 | The siren of a car of kind 3 (+240), node +884. With bit 27 a hidden one is shown (flags 0x200 and 2 off, type 13) and its timeline loops; without it the node is hidden and the timeline stops at its start. | `retail_vehicle.h` |
| `Vehicle::grabSceneNode` | 0x3105ca, 0x310676 | +0x330 from the pool of p_smoke_00: flag 2 off, material type 25, hidden. | `retail_vehicle.cpp` |
| `Vehicle::grabSceneNode` | 0x3105e4 | +0x380 from the pool of p_fire_00: material type 13, hidden. | `retail_vehicle.cpp` |
| `Vehicle::OnDespawn` | 0x310ecc to 0x310ede, 0x310f54 | Clears the Player's +0xc8 and +0x108 when they name this car. | `retail_vehicle.cpp` |
| `Vehicle::explode` | 0x3130ec, 0x3130f6, 0x313108 | Material flag 2 of the scene off, then the colour of the scene, then that of the interior (+328). | `retail_vehicle.h` |
| `Vehicle::explode` | 0x313244 | Reads the position for applyExplosionDamage. | `retail_vehicle.h` |
| `Vehicle::collision` | 0x3134c0 to 0x3134f8 | The deformation of the front or the rear. | `retail_vehicle.cpp` |
| `Vehicle::openDoorFromInside` | 0x313a2e | setDoorAnim("car_exit_car", left). | `retail_vehicle.cpp` |
| `Vehicle::Update` | 0x3149d8 to 0x314a0a | A wreck's fade (material type 25 and the alpha of the scene); at alpha 0 bit 0x800 of +4. | `retail_vehicle.h` |
| `Vehicle::Update` | 0x313c64 to 0x313cd8 | The nodes of a dead car. The first animator is used without a test (0x313c82); its timeline is tested (0x313c8e). | `retail_vehicle.h` |
| `Vehicle::Update` | 0x313d0c | Below 30 % health and above 0: only the smoke, visible, flag 2 off, at 1666 ms. | `retail_vehicle.h` |
| `Vehicle::Update` | 0x313f9e to 0x31403c | +976 comes from sqrt and is never negative. | `retail_vehicle.h` |
| `GameObjectManager::despawn` | 0x3165b0 | An object with a name is only disabled; the walk goes on. | `world_host_gs3d.cpp` |
| `LevelObject::canSeeLevelObject` | 0x317560 | A hit body whose owner is the other object does not block. | `retail_raycast.cpp` |
| `ContactListener::Add` | 0x320a4a to 0x320be0 | A character hit by a car: GetFront and GetRight, hitByCar (0x320bb4). An NPC without health left after it gives onObjectKilled (0x320be0). | `retail_contacts.cpp` |
| `ContactListener::Add` | 0x32096e to 0x3209c2, 0x320bfe to 0x320c10 | A car of metatype 38 (police) and the Player's car (getVehicle) touch: EvPlayer(22, 4). | `retail_contacts.cpp` |
| `CarBar::update` | 0x327748 to 0x327784 | Needs the seat bit 0x400 and getVehicle; the fill is an integer division, so a maximum of 0 would divide by zero. | `retail_hud.h` |
| `CControlManager::unlock` | 0x32d44c | In a car the handler on foot keeps its word +12. | `retail_controls.cpp` |
| `CControlManager::update` | 0x32d76e to 0x32d776 | With another handler than the one on foot active (a car, the sight) the rest is skipped. | `retail_controls.cpp` |
| `CControlManager::update` | 0x32d778 to 0x32d79e | Combat ends 5000 ms after the last input unless a target is locked. | `retail_controls.cpp` |
| `COnFootControlHandler::handleStickReleased` | 0x32e604 | In combat resumeAttacking follows stopMoving. | `retail_controls.h` |
| `COnFootControlHandler::handleAttackHeld` | 0x32e740 | The flag of a hold of 500 ms; handleAttackPressed clears it (0x32e794). | `retail_controls.h` |
| `Explosion::applyExplosionDamage` | 0x32f85e, 0x32f864 | The victim's place is GetPosition (vt+0x30), so the height counts. | `retail_level_object.h` |
| `CameraManager::update` | 0x33283c to 0x332848 | The shake draws lrand48 three times. | `retail_camera.h` |
| `CameraManager::getClickedTarget` | 0x332d48 to 0x332d90 | In this order: isEnabled, visible, on the screen, +4 bit 2, isDead, getSkinMesh, GetPosition. | `application_input.cpp` |
| `CameraManager::tappedTarget` | 0x33304a | A dead hit is no target. | `application_input.h` |
| `CameraManager::processTouchRelease` | 0x33317c, 0x333188 | A miss lets the target go; so does a tap at the same target. | `application_input.h` |
| `Race::evaluate` | 0x338958 | The loop over the opponents. | `retail_mission.cpp` |
| `Script::executeCommand` | 0x33b5e8 to 0x33b600, 0x33b77c | CamSet (12) while blocking commands are skipped: enterMode(3, 0, 0.0, 0) instead of argument 2 / 1000. | `retail_script_vm.cpp` |
| `Script::executeCommand` | 0x33af0c to 0x33af24, 0x33bf8c, 0x33c782 | ActorGetOut (39) of the Player: stopDriving(6, true); while blocking commands are skipped stopDriving(7, true) and finishedStopDriving at once. | `retail_script_vm.cpp` |
| `Structs::NPCWeapon::Read` | 0x33d8f4 | Opcode 82 (0x33a616): the object's name, then the weapon's type. | `script_program.cpp` |
| `ScriptManager::setState` | 0x33f47c, 0x33f48a | The last used car: SetRotation, then SetPosition. | `world_host_mission_flow.cpp` |
| `ScriptManager::update` | 0x33f91c to 0x33f932 | setState(2) once the bars are down; setState(0) once they are up (0x33f93e to 0x33f954). | `retail_events.cpp` |
| `AchievementManager::recordDeath` | 0x345bb6, 0x345bfc | The branch of the Player. | `retail_achievements.h` |
| `irr::video::SMaterial::operator<` | 0x29ef9a, 0x29efba | The hash and the type compare by the sign of a difference that can wrap (hash prefixes 0x80000000 apart: both a < b and b < a). It is no strict weak ordering: sort with the original's heapsort, never with std::sort. | `retail_batch_grid.cpp` |
| `Character::freeBloodObjects` | 0x2f185c | Called by GS3DStuff::unload (0x2de95c), only with b_isBloodOn: gives the splash's node back to its pool (the call for the puddles passes NULL and does nothing), sets both pool ids to -1 and the splash's node to NULL. SceneNodeManager::tearDown follows (0x2de964). The session needs no counterpart: the pools and both ids are members of the world session, which ends there. | none |
