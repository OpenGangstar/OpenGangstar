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

RetailSessionHost::RetailSessionHost(const RetailSessionOwners &owners)
    : o(owners), wantedHost(std::make_unique<WantedHost>(*this)), receiver(std::make_unique<WantedReceiver>()),
      playerCamera(std::make_unique<RetailPlayerCameraHost>(o.camera, o.playerTest)) {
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

RetailWantedLevelManager &RetailSessionHost::wantedInstance() {
    if (!wantedBuilt) {
        wantedBuilt = true; // the guard is released after the ctor; the ctor does not re-enter
        wantedState.manager().construct(*wantedHost);
    }
    return wantedState.manager();
}

// ---------------------------------------------------------------- step 7: the sky box
void RetailSessionHost::createSkyBox(const char *texturePath) {
    o.frontier.setDriverOption(16, false);
    const auto texture = o.boundary.texture(texturePath);
    // CustomSkyBoxSceneNode ctor 0x2f96e9: getTexture("./add-sun.tga"), the anchor's position.
    const auto sunTexture = o.boundary.texture(retailSkyBoxSunTexturePath);
    sky.emplace(texture, skyTexture, sunTexture, o.boundary.sunPosition());
    skyBoxTextureValue = sky->material().textures[0]; // getMaterial(0).TextureLayer[0].Texture
    o.boundary.attachSkyBox(*sky); // setOption(16, true), root addChild, setRotation, drop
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
    o.boundary.loadGame(!continuing);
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
