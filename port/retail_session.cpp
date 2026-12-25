#include "retail_session.h"

#include "game_assets.h"
#include "script_program.h"
#include "retail_ai.h"
#include "retail_character.h"

#include <cstring>
#include <stdexcept>
#include <string>

namespace {
// The original passes "./<name>"; the native asset readers open "<name>" (the file system
// receives ResStream names without "./").
std::string withoutDot(const char *path) {
    std::string name = path ? path : "";
    return name.rfind("./", 0) == 0 ? name.substr(2) : name;
}
void requirePath(const char *path, const char *expected, const char *what) {
    if (withoutDot(path) != expected)
        throw std::invalid_argument(std::string(what) + ": the native reader opens " + expected + ", not " +
                                    (path ? path : "(null)"));
}
} // namespace

RetailSessionFog retailSessionFog(std::int32_t word4) {
    RetailSessionFog fog;
    fog.color = 0xffffdaa0u; // SColor(255, 255, 218, 160)
    fog.fogType = 1;         // the `true` argument (linear fog)
    fog.start = static_cast<float>(word4 - 13000); // __aeabi_i2f(profile+4 + -13000)
    fog.end = static_cast<float>(word4 + 10000);   // __aeabi_i2f(profile+4 + 10000)
    fog.density = 1e-5f;                           // 0x3727c5ac
    fog.pixelFog = false;
    fog.rangeFog = false;
    return fog;
}

// ---------------------------------------------------------------- WantedLevelManager callees
// OG-240: every RetailWantedHost callee (the EventManager raise / attach / detach with this
// session's EventManager and receiver, ScriptManager::isInCinematic and +0x4e (OG-254: the session's K29
// RetailWorldScriptManagerHost byte, read by K32 through its session binding), the meter, tutorial,
// PlayerTest, achievement and printf calls) goes to the boundary's wanted world, in production the
// session's K32 RetailWorldWantedHost (world_host_wanted.h) over this session's EventManager,
// wantedReceiver() and inCinematic(). The session holds no RetailWantedHost of its own.
// OG-278: the session's WantedLevelManager receiver is RetailWantedEventReceiver over wantedState;
// retailWantedEventFields reads the fields the producers' RetailAiEvent carries.
RetailWantedEvent retailWantedEventFields(const RetailEvent &event) {
    RetailWantedEvent fields;
    fields.id = event.eventId(); // 0x343156: blx IEvent vt+8 getEventID
    if (fields.id != retailWantedEvNpc && fields.id != retailWantedEvNpcVehicle && fields.id != retailWantedEvPlayer)
        return fields; // 0x343164: the switch default reads no payload word
    const auto *payload = dynamic_cast<const RetailAiEvent *>(&event);
    if (!payload)
        throw std::logic_error("WantedLevelManager::onEvent 0x343141: event " + std::to_string(fields.id) +
                               " is not an EvNPC / EvNPCVehicle / EvPlayer payload (RetailAiEvent {+8, +12}).");
    if (fields.id == retailWantedEvNpc) {
        // 0x3431b0..0x3431b6: the NPC at +12, then its +428 word, before the +8 state (0x343214).
        RetailLevelObject *npc = payload->subject();
        if (!npc)
            throw std::logic_error("WantedLevelManager::onEvent 0x3431b6: EvNPC +12 is NULL (the original reads "
                                   "NULL +428).");
        auto *character = dynamic_cast<RetailCharacter *>(npc);
        if (!character)
            throw std::logic_error("WantedLevelManager::onEvent 0x3431b6: EvNPC +12 is not a Character (+428 of a "
                                   "LevelObject without the NPC word).");
        fields.npcCategory = character->npcCategory428();
    }
    fields.word8 = payload->value(); // +8: EvNPC / EvPlayer state, EvNPCVehicle type
    return fields;
}

// ---------------------------------------------------------------- OG-171: ScriptManager game reset
// The ScriptManager, Mission and WantedLevelManager that ScriptManager::resetGame 0x33ed95 and
// loadGame 0x33ef25 reach are the session's own.
struct RetailSessionHost::ScriptGame final : RetailScriptGameManager {
    RetailSessionHost &s;
    explicit ScriptGame(RetailSessionHost &session) : s(session) {}
    RetailScriptExecution &scripts() {
        if (!s.scriptExecution)
            throw std::logic_error("ScriptManager::resetGame before loadScript (no Script table).");
        return *s.scriptExecution;
    }
    // ScriptManager::missionIdle 0x33d2e1: `if (+0x3c) Mission::idle()`.
    void missionIdle() override {
        if (s.missionObject)
            s.missionObject->idle(s.o.boundary.missionHost());
    }
    void setWantedLevel(std::int32_t level) override { s.wantedInstance().level = level; }
    void processWantedLevel() override { s.wantedInstance().processWantedLevel(s.wantedState.host()); }
    std::int32_t resetScripts(bool skipAutomaticScripts, std::int32_t scriptId) override {
        // RetailScriptExecution::reset runs RetailScriptVm::resetScripts (retailResetGameScriptLoop)
        // with Script::setState reading PlayerTest::GetPlayer() +428, and returns the loop's +0x5c
        // count. resetGame's two callers (loadGame, SaveGame::LoadAndApply) pass -1; reset throws
        // for any other id outside the loaded scripts (a negative one converts above the count).
        return scripts().reset(s.o.boundary.playerContext(), skipAutomaticScripts,
                               scriptId == -1 ? std::nullopt
                                              : std::optional<std::uint32_t>(static_cast<std::uint32_t>(scriptId)));
    }
    // ScriptManager::findScript 0x33d021: `+8 > id ? scripts[id] : NULL`; the loaded scripts are
    // non-null. A negative id reads before the array in the original.
    bool findScript(std::int32_t id) override {
        if (id < 0)
            throw std::out_of_range("ScriptManager::findScript(" + std::to_string(id) +
                                    "): the original reads before the Script array.");
        return id < static_cast<std::int32_t>(scripts().vm().scriptCount());
    }
    void completeScript(std::int32_t id, std::int32_t context) override {
        scripts().unlock(static_cast<std::uint32_t>(id), context, s.o.boundary.playerContext());
    }
};

void RetailSessionHost::loadGame(bool reset) {
    retailScriptManagerLoadGame(*scriptGame, o.boundary.scriptGameWorld(), unknown92, reset);
}

void RetailSessionHost::resetGame(bool skipAutomaticScripts, std::int32_t scriptId) {
    retailScriptManagerResetGame(*scriptGame, o.boundary.scriptGameWorld(), unknown92, skipAutomaticScripts,
                                 scriptId);
}

RetailSessionHost::RetailSessionHost(const RetailSessionOwners &owners)
    : o(owners), receiver(std::make_unique<RetailWantedEventReceiver>(wantedState)),
      playerCamera(std::make_unique<RetailPlayerCameraHost>(o.camera, o.playerTest)),
      scriptGame(std::make_unique<ScriptGame>(*this)) {
    // Application start: CControlManager::CControlManager 0x32d235 (handlers, init).
    controls = std::make_unique<RetailControlManager>(o.controlHost, eventManager);
    wantedState.bindHost(&o.boundary.wantedWorld());
}

RetailSessionHost::~RetailSessionHost() {
    // GS3DStuff::unload's CameraManager::clean when FollowCamera +0x24 is still bound (its
    // enterPlayerMode bound it in this session's world, whose terrain context must outlive it).
    if (o.camera.follow.physics)
        unloadCamera();
}

void RetailSessionHost::deleteTrailManager() {
    if (!trails)
        return;
    trails->cleanUp();
    trails.reset();
}

void RetailSessionHost::unloadScriptManager(RetailMissionHost &host, const RetailMissionConditions &conditions) {
    // 0x33fce0..0x33fcf4: delete s_playerTest (vt+8) when set, s_playerTest = NULL. **Documented gap (OG-486):** the
    // original deletes GS3DStuff::playerTest here, before GameObjectManager::Clear (GS3DStuff::unload then only stores
    // playerTest = NULL at 0x2dea1c..0x2dea22). The port's Player is the world session's playerTest slot, released at
    // GS3DStuff::tearDown's place (after SpawnPoint::ClearAllSpawnInstances), whose object D2s read
    // PlayerTest::GetPlayer: the original's s_player then still names the freed PlayerTest (its D0 0x30362d stores no
    // NULL), which the port cannot model. Only the pointer store is ported.
    scriptPlayerTest = nullptr;
    // 0x33fcf6..0x33fd04: Race D0 0x338691 (operator delete only), +0x44 = NULL.
    raceObject.reset();
    // 0x33fd02..0x33fd12: Mission D0 0x335f91: Mission::clearConditions 0x335c65 first (the condition D0s, through
    // the host's slots, as ScriptManager::missionClearConditions reaches them), then the Mission's own members.
    if (missionObject) {
        retailMissionClearConditions(*missionObject, host, conditions);
        missionObject.reset();
    }
    // 0x33fd10..0x33fd44: SafeDelete<Script> of each script (Script D2 0x339385: ScriptManager::cleanCommand of each
    // command, then its arrays; no world call), delete[] +0, +0 = NULL; 0x33fd4a: +8 = 0. The VM's ManagerState
    // (s_me, s_fadeIntensity, s_fadeTime, s_raceTimer, s_raceTimeSeconds) goes with it: the next loadScript's VM
    // starts from the values these stores leave.
    scriptExecution.reset();
    // 0x33fd60..0x33fd64: s_failure = 0.
    scriptManager.clearFailure();
}

std::array<std::int32_t, 2> RetailSessionHost::barAnimations() const {
    if (!scriptExecution)
        return firstBarAnimations;
    const auto &manager = scriptExecution->vm().manager();
    return {manager.unknown84, manager.unknown88};
}

RetailEventReceiver &RetailSessionHost::wantedReceiver() { return *receiver; }

void RetailSessionHost::processWantedLevel() { wantedInstance().processWantedLevel(wantedState.host()); }

// OG-254: GS3DStuff::update 0x2e0a5e..0x2e0a76: `blx r3` WantedLevelManager::getInstance, `ldr r1, [r5, #0xc]`,
// `blx r1` with the __aeabi_ui2d(elapsed) double in r2 / r3.
void RetailSessionHost::updateWantedLevel(double elapsedMs) { wantedInstance().update(elapsedMs, wantedState.host()); }

// OG-254: GS3DStuff::update 0x2e0a40..0x2e0a46: ScriptManager::getInstance, update(r10 = elapsed).
void RetailSessionHost::updateScripts(RetailScriptManagerHost &world, std::int32_t elapsed) {
    if (!scriptExecution)
        throw std::logic_error("ScriptManager::update 0x33f511 before ScriptManager::loadScript 0x33ef8d (the session's "
                               "ScriptManager has no Script table; GS3DStuff::load step 11 loads it).");
    scriptManager.update(scriptExecution->vm(), world, elapsed);
}

RetailWantedLevelManager &RetailSessionHost::wantedInstance() {
    if (!wantedBuilt) {
        wantedBuilt = true; // the guard is released after the ctor; the ctor does not re-enter
        wantedState.manager().construct(wantedState.host());
    }
    return wantedState.manager();
}

// ---------------------------------------------------------------- OG-190: switchContext callees
void RetailSessionHost::freezeRunningScripts(std::int32_t context, std::int32_t playerContext) {
    if (scriptExecution) // +8 (loaded count) is 0 until loadScript: the loop runs zero times
        scriptExecution->freezeRunningScripts(std::nullopt, context, playerContext);
}

void RetailSessionHost::bindScriptHost(RetailScriptHost &host) {
    if (scriptExecution)
        throw std::logic_error("RetailSessionHost::bindScriptHost after ScriptManager::loadScript 0x33ef8d.");
    scriptHost = &host;
}

void RetailSessionHost::unlockFrozenScripts(std::int32_t playerContext) {
    if (scriptExecution) // as above: zero iterations before loadScript
        scriptExecution->unlockFrozenScripts(playerContext);
}

void RetailSessionHost::resetWantedLevel() { wantedInstance().resetWantedLevel(wantedState.host()); }

// ---------------------------------------------------------------- step 7: the sky box
void RetailSessionHost::createSkyBox(const char *texturePath) {
    o.frontier.setDriverOption(16, false);
    const auto texture = o.boundary.texture(texturePath);
    // CustomSkyBoxSceneNode ctor 0x2f96e9: getTexture("./add-sun.tga"), the anchor's position.
    const auto sunTexture = o.boundary.texture(retailSkyBoxSunTexturePath);
    sky.emplace(texture, skyTexture, sunTexture, o.boundary.sunPosition());
    skyBoxTextureValue = sky->material().textures[0]; // getMaterial(0).TextureLayer[0].Texture
    o.frontier.setDriverOption(16, true);              // 0x2e001e, the same driver option word
    o.boundary.attachSkyBox(*sky); // root addChild, setRotation, drop
}

// ---------------------------------------------------------------- step 8: the sun glow
void RetailSessionHost::createSunGlow(const char *texturePath) {
    o.boundary.addSunGlowBillboard();
    const auto texture = o.boundary.texture(texturePath);
    glow = retailCreateSunGlow(texture, o.boundary.sunPosition());
    o.boundary.attachSunGlow(*glow);
}

void RetailSessionHost::setSunGlowVisibleTestSeam(bool visible) {
    // ISceneNode::setVisible 0x27305c (vt+0x50) on GS3DStuff::sunGlow's ISceneNode: +0x12c.
    if (!glow)
        throw std::logic_error("ISceneNode::setVisible 0x27305c on GS3DStuff::sunGlow before load step 8's "
                               "createSunGlow.");
    glow->visible = visible;
}

// ---------------------------------------------------------------- step 11: ScriptManager
void RetailSessionHost::loadMissions(const char *path) {
    // ScriptManager::loadMissions 0x33e91d: only while +0x3c (the Mission) is NULL.
    if (missionObject)
        return;
    raceObject.emplace(); // new Race 0x3387c9 -> +0x44
    missionObject = std::make_unique<RetailMission>(text); // new Mission 0x3360c1 -> +0x3c
    requirePath(path, "Missions.gmap", "ScriptManager::loadMissions");
    missionObject->load(loadCityMissions(o.files)); // Mission::load 0x335e61
}

void RetailSessionHost::loadScript(const char *path, bool continuing) {
    // ScriptManager::loadScript 0x33ef8d: the scripts in file order (loadCommand over the
    // loadCityScriptProgram framing), +0x5c = 0, then per script the opcode-4 setState(State2,
    // AnyContext) (Script::setState reads PlayerTest::GetPlayer() +428), addScript; finally
    // loadGame(!continuing).
    requirePath(path, "allscripts.gmap", "ScriptManager::loadScript");
    scriptExecution = std::make_unique<RetailScriptExecution>(loadCityScriptProgram(o.files));
    if (scriptHost)
        scriptExecution->vm().setOwner(*scriptHost);
    scriptExecution->vm().setBarAnimations(firstBarAnimations);
    unknown92 = 0;
    const auto &vm = scriptExecution->vm();
    for (std::uint32_t id = 0; id < vm.scriptCount(); ++id) {
        const auto *first = vm.peekCommand(id, 0);
        if (!first)
            throw std::runtime_error("ScriptManager::loadScript: script " + std::to_string(id) +
                                     " has no command (the original dereferences peekCommand(0) == NULL).");
        if (first->opcode == 4) {
            ++unknown92;
            scriptExecution->unlock(id, RetailScriptVm::anyContext, o.boundary.playerContext());
        }
    }
    loadGame(!continuing); // ScriptManager::loadGame 0x33ef25 (OG-171)
}

void RetailSessionHost::loadHighlights(const char *path) {
    retailLoadHighlights(o.files, path, o.pools, o.gameFactory, highlightTables);
}

void RetailSessionHost::loadBloodObjects(const char *puddle, const char *particle) {
    retailLoadBloodObjects(puddle, particle, o.pools, o.gameFactory, o.character, o.combat);
}

// ---------------------------------------------------------------- step 12
void RetailSessionHost::createBulletManager() {
    // new BulletTraceManager 0x2f0d1d: the trace records, indices and vertex colours (native),
    // then the material and the eight impact scenes (the boundary's); s_bulletManager = it;
    // root addChild(it); drop.
    bullets = std::make_unique<RetailBulletTraceManager>(o.boundary.bulletTraceHost());
    o.boundary.createBulletImpacts();
    o.boundary.attachBulletManager(*bullets);
}

void RetailSessionHost::createTrailManager() {
    trails = std::make_unique<RetailTrailManager>(); // new TrailMgr 0x348f95 -> GS3DStuff::s_TrailMgr
    retailLoadGs3dTrailManager(*trails);              // TrailMgr::Init(4, 60, 0, 600, 25, 0.15) (OG-161)
    for (std::size_t i = 0; i < trails->size(); ++i)  // each Trail::Init's CreateMeshSceneNode
        o.boundary.createTrailMesh(trails->trail(i));
}

void RetailSessionHost::setFog() {
    // GS3DStuff::s_phonePerformanceProfile +4, written at step 0. The original reads the .bss
    // word whether or not step 0 ran; the session's load order always runs it first (checked).
    if (!performance.loaded)
        throw std::logic_error("GS3DStuff::load step 12 setFog before step 0 loadPerformanceProfile.");
    fogValue = retailSessionFog(performance.profile.unknown4);
    o.boundary.applyFog(*fogValue);
}

void RetailSessionHost::setOrientation() { o.boundary.applyOrientation(0, 0); }

// ---------------------------------------------------------------- step 13
void RetailSessionHost::allocSoundBuffers() {
    // SoundManager::allocBuffers 0x353051: every id whose _getSoundType has 0x100000 (preload).
    auto &slots = o.audio.soundSlots();
    for (std::size_t id = 0; id < slots.size(); ++id)
        if (slots.type(static_cast<int>(id)) & RetailSoundType::preload)
            o.boundary.decodePreloadSound(static_cast<int>(id));
}

bool RetailSessionHost::inCinematic() {
    // ScriptManager::isInCinematic 0x33d04d over +0x10.
    return cinematic == 1 || cinematic == 3 || cinematic == 2 || cinematic == 4 || cinematic == 6 || cinematic == 5;
}

bool RetailSessionHost::areBlockingCommandsSkipped() const {
    return scriptExecution ? scriptExecution->vm().areBlockingCommandsSkipped() : false;
}
