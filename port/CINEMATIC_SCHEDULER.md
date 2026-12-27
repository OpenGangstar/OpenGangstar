# Waiting for a moving actor in a cinematic

The Script VM (`retail_script_vm.*`) runs the original commands in their order. A command that waits holds the script, not the
world: actors, animations and physics go on. This document keeps the evidence for that rule and for the wait itself.

Retail Script 33 shows why the order matters:

| Command index | Command |
| --- | --- |
| 42 | ActorWalkTo(Player, Marker_Pedro_C3M1_02C) |
| 43 | Wait(700 ms) |
| 44 | ActorPlayLoop for Latisha |
| 45 | Wait(300 ms) |
| 46 | Dialogue with duration zero, held until input |
| 47 | Wait(400 ms) |
| 48 | WaitForStop(Player), opcode 5 |
| 49 | MoveActorTo(Marker_Pedro_C3M1_02A, Player) |

The placement of command 49 must not come before the walk of command 42 has reached its end, however long the dialogue is held.
A fixed duration of the walk cannot replace the wait: it would count the held dialogue as zero movement time. Script 36 also
binds actor-relative movement to live positions, so a duration cannot be known at load time.

The original scene and game objects advance independently of script
blocking: `GS3DStuff::update` at 0x002e078d updates the scene manager and then
objects, while `PlayerTest::UpdateSceneNode` at 0x00302685 advances position through
`Character::updatePosition` at 0x002f42cd.

Opcodes 25/26 are ActorWalkTo/ActorRunTo; 34/35 are ActorWalkPath/ActorRunPath
(Script.cpp case 34 clears NPC flags356 bit 0x8000, case 35 sets it).
Only skipped destination commands relocate through ScriptManager::moveObject.
Path commands still initialize the original NPC path/AI behavior on skip.

The predicates of WaitForStop come from
`Script::executeCommand` at 0x00339cb9, opcode-5 branch 0x0033b6be. Player/category-1
movement flags masked by 0xfe must be zero; categories 2/3 require virtual
GetSpeed() to equal zero; category 5 is NPC and requires flags356 bit 0x4000 to be
set. Category 3 is vehicle. Although NPC/Character vtables inherit a zero-speed
accessor, that accessor does not govern category-5 NPC waits. Query the actual category's
predicate; do not substitute a compiled path duration or body velocity.

ACTOR_MOVEMENT.md records the original controller and frame-order evidence.
Player teleport resets and ordinary NPC placement have different effects: a
transform copy of a non-player does not cancel its destination or animation
state. The player's walk completes at a horizontal distance strictly below 100 cm.

Steering queries (ACTOR_COLLISION.md) exclude ownerless local cliff shapes even though physical contacts can
block against them. An unobstructed destination query therefore does not prove
that a body can move through the terrain.
