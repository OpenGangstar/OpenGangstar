#include "retail_session.h"

#include "city_assets.h"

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
// The EventManager calls go to the session's EventManager with the manager's receiver;
// ScriptManager::isInCinematic and ScriptManager +78 are the session's ScriptManager; the rest
// are the boundary's wanted world.
struct RetailSessionHost::WantedReceiver final : RetailEventReceiver {
    // WantedLevelManager::onEvent 0x343141 reads the EvNPC / EvNPCVehicle / EvPlayer fields; their
    // producers (NPC, cop vehicles, PlayerTest) are not ported, so no event that carries them
    // exists natively (checked).
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        throw std::logic_error("WantedLevelManager::onEvent: event " + std::to_string(event.eventId()) +
                               " has no native producer carrying its EvPlayer/EvNPC fields.");
    }
};

struct RetailSessionHost::WantedHost final : RetailWantedHost {
    RetailSessionHost &s;
    explicit WantedHost(RetailSessionHost &session) : s(session) {}
    RetailWantedHost &world() { return s.o.boundary.wantedWorld(); }
    void raise(std::int32_t id) override { s.eventManager.raise(RetailEvent(id)); }
    void attach(std::int32_t id) override { s.eventManager.attach(id, s.receiver.get()); }
    void detach(std::int32_t id) override { s.eventManager.detach(id, s.receiver.get()); }
    void meterSetWantedLevel(std::uint32_t level) override { world().meterSetWantedLevel(level); }
    void meterResetTimer() override { world().meterResetTimer(); }
    void meterSetTimer(std::uint32_t timer) override { world().meterSetTimer(timer); }
    bool inCinematic() override { return s.inCinematic(); }
    bool scriptTutorialsArmed() override { return true; } // ScriptManager ctor: +0x4e (+78) = 1
    void showWantedTutorial(std::int32_t title, std::int32_t textId) override {
        world().showWantedTutorial(title, textId);
    }
    std::int32_t playerContextWord() override { return world().playerContextWord(); }
    void recordWantedLevel(std::int32_t level) override { world().recordWantedLevel(level); }
    void recordBadgesEscaped(std::int32_t count) override { world().recordBadgesEscaped(count); }
    void copCountMessage(std::int32_t kind, std::int32_t count) override { world().copCountMessage(kind, count); }
};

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
    void processWantedLevel() override { s.wantedInstance().processWantedLevel(*s.wantedHost); }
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
    : o(owners), wantedHost(std::make_unique<WantedHost>(*this)), receiver(std::make_unique<WantedReceiver>()),
      playerCamera(std::make_unique<RetailPlayerCameraHost>(o.camera, o.playerTest)),
      scriptGame(std::make_unique<ScriptGame>(*this)) {
    // Application start: CControlManager::CControlManager 0x32d235 (handlers, init).
    controls = std::make_unique<RetailControlManager>(o.controlHost, eventManager);
    wantedState.bindHost(wantedHost.get());
}

RetailSessionHost::~RetailSessionHost() {
    // GS3DStuff::unload's CameraManager::clean when FollowCamera +0x24 is still bound (its
    // enterPlayerMode bound it in this session's world, whose terrain context must outlive it).
    if (o.camera.follow.physics)
        unloadCamera();
}

RetailEventReceiver &RetailSessionHost::wantedReceiver() { return *receiver; }

void RetailSessionHost::processWantedLevel() { wantedInstance().processWantedLevel(*wantedHost); }

RetailWantedLevelManager &RetailSessionHost::wantedInstance() {
    if (!wantedBuilt) {
        wantedBuilt = true; // the guard is released after the ctor; the ctor does not re-enter
        wantedState.manager().construct(*wantedHost);
    }
    return wantedState.manager();
}

// ---------------------------------------------------------------- OG-190: switchContext callees
void RetailSessionHost::freezeRunningScripts(std::int32_t context, std::int32_t playerContext) {
    if (scriptExecution) // +8 (loaded count) is 0 until loadScript: the loop runs zero times
        scriptExecution->freezeRunningScripts(std::nullopt, context, playerContext);
}

void RetailSessionHost::unlockFrozenScripts(std::int32_t playerContext) {
    if (scriptExecution) // as above: zero iterations before loadScript
        scriptExecution->unlockFrozenScripts(playerContext);
}

void RetailSessionHost::resetWantedLevel() { wantedInstance().resetWantedLevel(*wantedHost); }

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
