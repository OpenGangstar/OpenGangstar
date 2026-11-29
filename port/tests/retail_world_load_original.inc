// Generated from port/build/reviews/OG-170/stack/og170_world_load.trace (original ARM
// world-load execution, og170_world.py World170(OG170, World158) of the combined OG-167 + OG-170
// stack: og158_world.py (the OG158
// mixin) over og156_world.py over og157_world.py over og155_world.py over og145_world.py: the real
// NPC::init (OG-145), the real Item, Checkpoint, Shop and Path ctor / Load / WarmUp (OG-155), the
// real Vehicle/NPC setupSceneNode, Character::bindAnimation, Vehicle::loadExplosion and
// Vehicle::Init*Sounds / CarSounds::Init (OG-157), the real Transformation, SceneCamera and
// SpawnPoint ctor / Load with the real Transformation::GetRight / GetFront (OG-156), the real
// PlayerTest(b2World*) at step 9 (OG-158) with the real PlayerTest::_SetTarget and Factions::init
// inside it (OG-170); 48,863 lines) by `retail_world_load_test --assets <dir> <trace>`: FNV-1a 64
// of the complete projected original trace (steps 0..13; 65 Vehicle/NPC pool setups with their
// parameter words, 21 Vehicle::Load sound states, the step-9 Player constructor calls, `player`
// and `og170` lines, 118 NPC::init and their states, 546 Item/Checkpoint/Shop/Path states, 1,529
// Transformation and 950 SceneCamera states, 3,025 GetRight/GetFront lines, 3,133 SpawnPoint
// states, 19 spawn groups, the Randomizer seed, the state switch), and of the step 11..13
// landmark sequence.
const Digest originalDigest{30668, 0x07e706bddac8cef9ull, 48, 0x4ca6cd1cde6a30b5ull};
