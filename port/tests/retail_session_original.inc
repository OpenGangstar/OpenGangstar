// Generated from port/build/reviews/OG-159/og159_original.trace (original ARM world-load
// execution, og159_world.py: World159(OG159, World158) over the OG-158 / OG-156 / OG-157 / OG-155 /
// OG-145 layers, 50,888 lines: in addition to everything World158 runs, the real step-7 sky ctor,
// the step-8 glow arguments, ScriptManager getInstance / loadMissions / loadScript (Race, Mission,
// Script, every Structs command Read), Character::loadBloodObjects, BulletTraceManager, TrailMgr /
// Trail, WantedLevelManager (from its first getInstance at step 5), SoundManager (boot ctor,
// allocBuffers), EventManager, CControlManager and its handlers, isInCinematic,
// setTouchScreenInputs, SetDrawAll and getPlaylist) by
// `retail_session_test --assets <dir> <trace>`: FNV-1a 64 of the complete projected trace and of
// the step 11..13 landmark sequence.
const Digest originalDigest{30950, 0x8a37d611ccf50899ull, 41, 0x1df4533a668806d7ull};
