#include "world_host_script_manager.h"

#include "FileSystemBase.h"
#include "IFileStream.h"
#include "TouchScreenBase.h"
#include "../core/Rect.h"
#include "retail_achievements.h"
#include "menu_runtime_fx.h"
#include "retail_menu.h"
#include "retail_player_object.h"
#include "retail_spawn_point.h"
#include "retail_vehicle.h"
#include "retail_visibility.h"
#include "world_host_hud.h"
#include "world_host_spawn.h"
#include "world_session.h"

#include <stdexcept>
#include <string>
#include <utility>

// ---------------------------------------------------------------- ScriptManager::setup sprites
const char *retailScriptManagerHudSpritePath(std::int32_t windowWidth)
{
    // 0x33eafc: ldr sWindowWidth; cmp #800 (0xc8 << 2); ble -> "./cinematics_hud_2.bsprite".
    return windowWidth > 800 ? "./cinematics_hud.bsprite" : "./cinematics_hud_2.bsprite";
}

namespace {
RetailSprite readSetupSprite(FileSystemBase &files, const char *name)
{
    // new ASprite(name) 0x349ac1 reads the resource through CResFileManager.
    const std::unique_ptr<IFileStream> file(files.openResource(name));
    if (!file)
        throw std::runtime_error(std::string("ASprite(\"") + name + "\") 0x349ac1 (ScriptManager::setup 0x33ea88): "
                                                                "the resource does not open.");
    return readRetailSprite(*file);
}

// AnimObject::IsAnimOver 0x349445 over the AnimObject's sprite. ASprite::GetAnimDuration 0x349d81 indexes
// the animation table without a bound; RetailAnimObject::isAnimOver covers the table's ids. Animation -1
// reads the 12 bytes before the table (header comment): the parts table's last 12 bytes, whose first
// int16 (parts[n - 2] +4, its y) is the record's frame count. A count <= 0 is a duration of 0, which
// IsAnimOver answers false (`cmp r0, #1; ble`).
bool animationOver(const RetailAnimObject &animation, const RetailSprite &sprite, const char *object)
{
    return retailScriptManagerAnimationOver(animation, sprite, object);
}

[[noreturn]] void unowned(const char *method, const char *callee)
{
    throw std::logic_error(std::string("RetailScriptManagerHost::") + method + ": " + callee + " has no native owner.");
}

// OG-401: widget 10 lives in the MenuManager's +0xbc MenuFX; it is resolved before any effect (the
// AchievementManager pop), and a MenuManager without it is this host's strict stop.
void requireAchievementWidget(const RetailMenuManager &menu, const char *method)
{
    try {
        (void)retailMenuAchievementWidgetOwner(menu, "ScriptManager::update 0x33f511");
    } catch (const RetailMenuError &error) {
        unowned(method, ("MenuManager +0x1a4 widgets[10] (" + std::string(error.what()) + ")").c_str());
    }
}
} // namespace

bool retailScriptManagerAnimationOver(const RetailAnimObject &animation, const RetailSprite &sprite,
                                      const char *object)
{
    if (animation.animation != -1)
        return animation.isAnimOver(sprite);
    const auto parts = sprite.parts.size();
    if (parts < 2)
        throw std::logic_error(std::string("AnimObject::IsAnimOver 0x349445 (") + object +
                               ") on animation -1 reads before the parts table (not reproduced).");
    if (sprite.parts[parts - 2].y <= 0)
        return false;
    throw std::logic_error(std::string("AnimObject::IsAnimOver 0x349445 (") + object +
                           ") on animation -1 reads animation frames the -1 record selects (not reproduced).");
}

RetailScriptManagerSprites loadRetailScriptManagerSprites(FileSystemBase &files, std::int32_t windowWidth)
{
    RetailScriptManagerSprites sprites;
    sprites.intro = readSetupSprite(files, "./intro.bsprite");
    sprites.cinematicsHud = readSetupSprite(files, retailScriptManagerHudSpritePath(windowWidth));
    sprites.cinematicsChar = readSetupSprite(files, "./cinematics_char.bsprite");
    return sprites;
}

// ---------------------------------------------------------------- the session binding
RetailPlayerObject &RetailWorldScriptManagerSessionBinding::player(const char *read)
{
    // PlayerTest::GetPlayer 0x300dc9 returns PlayerTest::s_player, NULL before world-load step 9.
    if (auto *p = session().player().get())
        return *p;
    throw std::logic_error(std::string(read) + " before GS3DStuff::load step 9 built the Player (PlayerTest::GetPlayer "
                                               "is NULL; the original dereferences it).");
}

std::int32_t RetailWorldScriptManagerSessionBinding::cinematicState() { return session().host().cinematicState(); }
RetailMission *RetailWorldScriptManagerSessionBinding::mission() { return session().host().mission(); }
RetailAchievementState &RetailWorldScriptManagerSessionBinding::achievements() { return session().achievementState(); }

std::uint32_t RetailWorldScriptManagerSessionBinding::playerFlags240()
{
    return player("PlayerTest +0xf0 (ScriptManager::update)").movementState().movementFlags;
}
bool RetailWorldScriptManagerSessionBinding::playerByte424()
{
    return player("PlayerTest +0x1a8 (ScriptManager::update)").unknown424;
}
bool RetailWorldScriptManagerSessionBinding::playerFlag383()
{
    return player("PlayerTest +0x17f (ScriptManager::update)").flag383;
}
void RetailWorldScriptManagerSessionBinding::setPlayerFlag383()
{
    player("PlayerTest +0x17f (ScriptManager::update 0x33f782)").flag383 = true;
}

// 0x33f97a: GetPlayer()->getVehicle() (vt+0x1c); the Vehicle's +0x1a8 word (Vehicle::Load 0x30ff6c stores
// Structs::Car +0x50 there: RetailVehicle::Tuning::vehicleIndex).
std::optional<std::int32_t> RetailWorldScriptManagerSessionBinding::playerVehicleIndex()
{
    const auto seat = player("PlayerTest::getVehicle 0x301231 (ScriptManager::update)").getVehicle();
    if (!seat)
        return std::nullopt;
    return seats.vehicle(*seat).tuning().vehicleIndex;
}

// ---- OG-327: the ScriptManager::setState 0x33f1ed rows
RetailScriptExecution &RetailWorldScriptManagerSessionBinding::scripts(const char *read)
{
    // The Script table (+0 / +8) and +0x14 / +0x4d belong to the session's ScriptManager once loadScript built it.
    if (auto *s = session().host().scripts())
        return *s;
    throw std::logic_error(std::string(read) + " before ScriptManager::loadScript 0x33ef8d built the Script table.");
}

// ScriptManager::s_playerTest (GOT 0x1ea0, setState's loads at 0x33f25a / 0x33f3e6 / 0x33f40a): stored at
// GS3DStuff::load step 9, dereferenced without a NULL test.
RetailPlayerObject &RetailWorldScriptManagerSessionBinding::scriptPlayer(const char *read)
{
    if (auto *p = session().host().scriptPlayer())
        return *p;
    throw std::logic_error(std::string(read) + " on a NULL ScriptManager::s_playerTest (the original dereferences it).");
}

void RetailWorldScriptManagerSessionBinding::setCinematicState(std::int32_t state) { session().host().setCinematicState(state); }
bool RetailWorldScriptManagerSessionBinding::cutsceneSkipped()
{
    return scripts("ScriptManager +0x4d (ScriptManager::setState 0x33f3d0)").worldFields().cutsceneSkipped;
}
void RetailWorldScriptManagerSessionBinding::clearCutsceneSkipped()
{
    scripts("ScriptManager +0x4d (ScriptManager::setState 0x33f49a)").worldFields().cutsceneSkipped = false;
}
void RetailWorldScriptManagerSessionBinding::resumeBlockingCommands()
{
    scripts("ScriptManager::resumeBlockingCommands 0x33d3d1").vm().resumeBlockingCommands();
}
void RetailWorldScriptManagerSessionBinding::setCutsceneSkipped()
{
    scripts("ScriptManager +0x4d (ScriptManager::skipCutscene 0x33d3f1)").worldFields().cutsceneSkipped = true;
}
void RetailWorldScriptManagerSessionBinding::skipBlockingCommands()
{
    scripts("ScriptManager::skipBlockingCommands 0x33d035").vm().skipBlockingCommands();
}
// CameraManager::getInstance()->setTouchScreenInputs 0x331de5 / updateUpVector 0x332081 on the application
// CameraManager (the session host's and the K25 owner's binding of it).
void RetailWorldScriptManagerSessionBinding::setCameraTouchScreenInputs(bool value)
{
    session().host().setCameraTouchScreenInputs(value);
}
void RetailWorldScriptManagerSessionBinding::cameraUpdateUpVector(float angle)
{
    session().controlsUi().cameraUpdateUpVector(angle);
}
void RetailWorldScriptManagerSessionBinding::lockControls() { session().host().controlManager().lock(); }
void RetailWorldScriptManagerSessionBinding::unlockControls() { session().host().controlManager().unlock(); }
// WantedLevelManager::getInstance 0x2dba05 (setState's `blx r4` before each call) over its K32 host.
void RetailWorldScriptManagerSessionBinding::storeWantedLevel() { session().host().wantedInstance().storeWantedLevel(); }
void RetailWorldScriptManagerSessionBinding::resetWantedLevel()
{
    auto &host = session().host();
    host.wantedInstance().resetWantedLevel(host.wantedHost());
}
void RetailWorldScriptManagerSessionBinding::lockWantedLevel(std::int32_t level)
{
    session().host().wantedInstance().lock(level);
}
void RetailWorldScriptManagerSessionBinding::unlockWantedLevel() { session().host().wantedInstance().unlock(); }
void RetailWorldScriptManagerSessionBinding::restoreWantedLevel()
{
    auto &host = session().host();
    host.wantedInstance().restoreWantedLevel(host.wantedHost());
}
void RetailWorldScriptManagerSessionBinding::playerClearTarget()
{
    scriptPlayer("PlayerTest::_SetTarget 0x301261 (ScriptManager::setState 0x33f264)").setPlayerTarget(nullptr, false);
}
void RetailWorldScriptManagerSessionBinding::playerGoToIdle()
{
    scriptPlayer("Character::goToIdle 0x2f1cfd (ScriptManager::setState 0x33f26e)").goToIdle();
}
// Character::setNextAnimation(int, int, bool, bool, bool) 0x2f1f35: `ldr r3, [r0, #0xec]; lsls r2, r3, #0x14; bmi`
// (bit 0x800 set: nothing), else `str r1, [r0, #0xf4]`.
void RetailWorldScriptManagerSessionBinding::playerSetNextAnimation(std::int32_t id)
{
    auto &player = scriptPlayer("Character::setNextAnimation 0x2f1f35 (ScriptManager::setState 0x33f426)");
    if (!(player.movementState().movementFlags & 0x800u))
        player.nextAnimationWord() = id;
}
void RetailWorldScriptManagerSessionBinding::clearPlayerUnknown377()
{
    scriptPlayer("PlayerTest +0x179 (ScriptManager::setState 0x33f3f0)").carState().unknown377 = false;
}
bool RetailWorldScriptManagerSessionBinding::playerHasLastUsedVehicle()
{
    return static_cast<bool>(scriptPlayer("PlayerTest +0x13c (ScriptManager::setState 0x33f2b8)").lastUsedVehicle);
}

// ---- OG-650: the PlayerTest +0x13c relocation
namespace {
// GS3DStuff::getSceneOctTree 0x2dad45 +4: the root list (+0 data, +8 used); a root's +8 is its SpawnPoint.
struct SessionSpawnRoots {
    const std::vector<RetailVisibilityRoot> &roots;
    RetailSpawnPointSystem &spawns;
    const char *site;
    const RetailSpawnPoint &point(std::size_t i) const { return spawns.point(static_cast<std::size_t>(roots[i].spawn)); }
    std::size_t count() const { return roots.size(); }
    bool parkedCar(std::size_t i) const
    {
        if (roots[i].spawn < 0) // a NULL SpawnPoint
            return false;
        const auto group = point(i).spawnGroup();
        const auto *constants = spawns.spawnConstants(group); // s_metatypesSpawnCst[+0x26]
        if (!constants)
            throw std::logic_error(std::string(site) + ": SpawnPoint::s_metatypesSpawnCst of group " +
                                   std::to_string(group) + " is NULL (the original dereferences it).");
        return constants->type == 11;
    }
    std::array<float, 3> position(std::size_t i) const { return point(i).position(); }
    bool hasCloseNeighbors(std::size_t i) const { return point(i).hasCloseNeighbors(); }
};
} // namespace

const RetailSpawnPoint *retailNearestFreeParkedCarPoint(RetailWorldSession &session, const std::array<float, 3> &from,
                                                        const char *site)
{
    auto *tree = session.octTree();
    auto *spawns = session.spawnPoints();
    if (!tree || !spawns)
        throw std::logic_error(std::string(site) + ": GS3DStuff::getSceneOctTree 0x2dad45 is NULL (before "
                                                   "GS3DStuff::load step 4; the original dereferences it).");
    const SessionSpawnRoots roots{tree->roots(), *spawns, site};
    const auto best = retailNearestFreeParkedCarPoint(roots, from);
    return best ? &roots.point(*best) : nullptr;
}

void RetailWorldScriptManagerSessionBinding::relocateLastUsedVehicle()
{
    static constexpr char site[] = "ScriptManager::setState 0x33f1ed (the PlayerTest +0x13c relocation)";
    auto &player = scriptPlayer(site);
    auto *vehicle = dynamic_cast<RetailVehicle *>(&player.objectWords().require(player.lastUsedVehicle, site));
    if (!vehicle)
        throw std::logic_error(std::string(site) + ": PlayerTest +0x13c is not a Vehicle.");
    struct World {
        RetailWorldScriptManagerSessionBinding &self;
        RetailWorldSession &s;
        RetailPlayerObject &player;
        RetailVehicle &vehicle;
        bool sceneNodeVisible() const // 0x33f2c0 +0x10, 0x33f2ca vt+0x48 ISceneNode::isVisible 0x272881
        {
            const auto *scene = vehicle.sceneNode();
            return scene && scene->root().visible();
        }
        bool hasDriver() const { return vehicle.driverObject() != nullptr; } // 0x33f2d6 +0x2b8
        std::int32_t missionState() const                                    // 0x33f440..0x33f444
        {
            if (const auto *mission = self.mission())
                return mission->getState();
            throw std::logic_error("Mission::getState 0x335c99 (ScriptManager::setState 0x33f444) with a NULL "
                                   "ScriptManager +0x3c (the original dereferences it).");
        }
        bool named() const { return vehicle.name() && *vehicle.name(); }   // 0x33f2e0..0x33f2ea +0x1c
        bool released() const { return (vehicle.flags() & 0x400u) != 0; } // 0x33f434 +4
        const RetailSpawnPoint *nearestFreePoint() const // 0x33f2ee; 0x33f302 (s_playerTest +4) vt+0x30 GetPosition
        {
            return retailNearestFreeParkedCarPoint(s, player.getPosition(), site);
        }
        void place(const RetailSpawnPoint &best) const
        {
            RetailSpawnVector position = best.position();                    // 0x33f45a..0x33f466
            position[2] = s.vehiclePhysics().height(vehicle, position); // 0x33f46e GetHeight(+0x18, pos, 0, false)
            vehicle.setRotation(best.rotation());                            // 0x33f480 vt+0x48
            vehicle.setPosition(position);                                   // 0x33f48c vt+0x40
        }
    };
    if (retailRelocateLastUsedVehicle(World{*this, session(), player, *vehicle}) ==
        RetailLastUsedVehicleRelocation::noFreePoint)
        throw std::logic_error(std::string(site) + ": no free parked-car SpawnPoint in the scene octree (the original "
                                                   "reads +4 of the NULL best point at 0x33f45a).");
}

// GS3DStuff::forceDespawn(int) 0x2dc395:
//   0x2dc3aa  GameObjectManager::GetFirst(s_gom, 0) 0x314ff5; 0x2dc3b0 PlayerTest::GetPlayer 0x300dc9 (once);
//   0x2dc3ba  +4 & 0x490 (`movs r3, #0x92; lsls r3, #3`), else next (+0xc);
//   0x2dc3c4  LevelObject::s_type[byte +0x24] == type, else next;
//   0x2dc3e0  GetPlayer() +0x170 / +0x138 / +0x13c (pointer compares) equal: next;
//   0x2dc406  GameObjectManager::despawn 0x316579; its result is the next object.
void RetailWorldScriptManagerSessionBinding::forceDespawn(std::int32_t type)
{
    auto &s = session();
    auto *gom = s.loader().manager();
    if (!gom)
        throw std::logic_error("GS3DStuff::forceDespawn(int) 0x2dc395: GS3DStuff::gom is NULL (before "
                               "GameObjectManager::Setup; the original dereferences it).");
    RetailPlayerObject *player = s.player().get();
    for (auto *entity = gom->lists().first(0); entity;) {
        auto *object = dynamic_cast<RetailLevelObject *>(entity);
        if (!object)
            throw std::logic_error("GS3DStuff::forceDespawn(int) 0x2dc395: a GameObjectManager list-0 entry that is "
                                   "not a LevelObject.");
        if ((object->flags() & 0x490u) && s.tables().category[object->cachedMetatype()] == type) {
            if (!player)
                throw std::logic_error("GS3DStuff::forceDespawn(int) 0x2dc3e4: PlayerTest::GetPlayer 0x300dc9 is NULL "
                                       "(the original dereferences it).");
            auto &words = player->objectWords();
            const auto &script = player->scriptState();
            if (!words.holds(script.moveToTarget, object) && !words.holds(script.nearVehicle, object) &&
                !words.holds(player->lastUsedVehicle, object)) {
                entity = retailGameObjectDespawn(*object, RetailDespawnOwners{s.lock(), s.host().events(), s.tables(),
                                                                              gom->lists(), s.spawnPoints()});
                continue;
            }
        }
        entity = entity->next();
    }
}

// ---------------------------------------------------------------- RetailWorldScriptManagerHost
RetailWorldScriptManagerHost::RetailWorldScriptManagerHost(RetailWorldScriptManagerOwners owners,
                                                           RetailScriptManagerSprites sprites)
    : o(owners), setupSprites(std::move(sprites)), tutorials(owners.tutorials ? *owners.tutorials : ownTutorials)
{
    // setup 0x33ebac..0x33ebca: new VirtualButton(+0x20, 1, EvVButton::ButtonType 0x12, false) 0x32c4d1,
    // then vt+0xc (HudElement::hide 0x325dfd).
    skip = std::make_unique<RetailVirtualButton>(setupSprites.cinematicsHud, 1, 0x12, false, o.touchScreen, o.events);
    skip->hide();
}

RetailWorldScriptManagerHost::~RetailWorldScriptManagerHost() = default;

RetailMission &RetailWorldScriptManagerHost::mission(const char *read)
{
    // ScriptManager +0x3c is NULL until loadMissions (step 11) creates the Mission.
    if (auto *m = o.session.mission())
        return *m;
    throw std::logic_error(std::string(read) + " before ScriptManager::loadMissions 0x33e91d created the Mission "
                                               "(ScriptManager +0x3c is NULL; the original dereferences it).");
}

// +0x34 AnimObject.
std::int32_t RetailWorldScriptManagerHost::vehicleNameAnimation() { return vehicleName.animation; }
bool RetailWorldScriptManagerHost::vehicleNameAnimationOver()
{
    return animationOver(vehicleName, o.hudSprite, "ScriptManager +0x34");
}
// AnimObject vt+0 Update(int) 0x349639 = UpdateFrame 0x3495b1 (the elapsed time is not read).
void RetailWorldScriptManagerHost::updateVehicleNameAnimation(std::int32_t) { vehicleName.update(o.hudSprite); }
void RetailWorldScriptManagerHost::setVehicleNameAnimation(std::int32_t animation) { vehicleName.setAnim(animation); }

// MenuManager::setText(slot, id, NULL) 0x2e564d; the result is not read.
void RetailWorldScriptManagerHost::setText(std::int32_t slot, std::int32_t id) { (void)o.menu.setText(slot, id, nullptr); }
std::int32_t RetailWorldScriptManagerHost::textId(std::int32_t slot) { return o.menu.getTextId(slot); }

std::optional<std::int32_t> RetailWorldScriptManagerHost::playerVehicleNameText() { return o.session.playerVehicleIndex(); }

std::int32_t RetailWorldScriptManagerHost::cinematicState() { return o.session.cinematicState(); }

// 0x33f8c0: strb #1, [bIsInCutscene].
void RetailWorldScriptManagerHost::setInCutscene() { o.inCutscene = true; }

// 0x33f8ca: skipButton (+0x48) vt+8 update(0.0).
void RetailWorldScriptManagerHost::updateSkipButton() { skip->update(); } // VirtualButton::update(0.0) 0x32c475

// 0x33f8d6: Application +0x2c TouchScreen vt+0x38 getTouchIDInitiatedInRegion(skipButton->getTouchRegion()).
bool RetailWorldScriptManagerHost::skipButtonTouched()
{
    const auto &region = skip->touchRegion;
    const irr::core::rect<float> rect(region[0], region[1], region[2], region[3]);
    return o.touchScreen.getTouchIDInitiatedInRegion(rect) != -1;
}

// ScriptManager::checkScreenPress 0x33f4c9 (its stored +0x18 result is not read by update).
void RetailWorldScriptManagerHost::checkScreenPress() { (void)o.missionHost.screenPressed(); }

// +0x2c AnimObject: SetAnim(id, 0) 0x349401 is SetAnim(id) then +0x18 = 0.
void RetailWorldScriptManagerHost::setBarsAnimation(std::int32_t animation)
{
    bars.setAnim(animation);
    bars.frameLimit = 0;
}
std::int32_t RetailWorldScriptManagerHost::barsAnimation() { return bars.animation; }
bool RetailWorldScriptManagerHost::barsAnimationOver()
{
    return animationOver(bars, setupSprites.cinematicsHud, "ScriptManager +0x2c cinematicBars");
}
void RetailWorldScriptManagerHost::updateBars(std::int32_t) { bars.update(setupSprites.cinematicsHud); }

// ScriptManager::showSkipButton 0x33d1b9 / hideSkipButton 0x33d195: `if (+0x48)` (setup always builds it),
// skipButton vt+0x10 show 0x325e0d / vt+0xc hide 0x325dfd (VirtualButton vtable 0x4ac8b0), then
// MenuManager::setText(eText 3, 0x1028 / -1, NULL) 0x2e564d.
void RetailWorldScriptManagerHost::showSkipButton()
{
    skip->show();
    (void)o.menu.setText(3, 0x1028, nullptr);
}
void RetailWorldScriptManagerHost::hideSkipButton()
{
    skip->hide();
    (void)o.menu.setText(3, -1, nullptr);
}

// ScriptManager::skipCutscene 0x33d3f1: `if (+0x4d || !isInCinematic()) return;` (isInCinematic 0x33d04d: +0x10 in
// 1..6), hideSkipButton, skipBlockingCommands (++ +0x14), +0x4d = 1, then Mission::update(0) on +0x3c. The scripts run
// on through their blocking commands in the next executeRunningScripts; setState 3 / 6 takes the count back.
// RetailScriptExecution::skipCutscene is CityRender's: it leaves the hideSkipButton call to its host.
void RetailWorldScriptManagerHost::skipCutscene()
{
    const auto state = o.session.cinematicState();
    if (o.session.cutsceneSkipped() || state < 1 || state > 6)
        return;
    hideSkipButton();
    o.session.skipBlockingCommands();
    o.session.setCutsceneSkipped();
    missionUpdate(0);
}

// ScriptManager::setState 0x33f1ed. The jump table 0x42f270 (`cmp r2, #6; bls`, then pc-relative words): State0
// 0x33f3fa, State1 0x33f430, State2 / State5 0x33f214 (the store only), State3 / State6 0x33f3c6, State4
// 0x33f234; a state above 6 takes the store only. Every path ends in the +0x10 store at 0x33f218.
void RetailWorldScriptManagerHost::setManagerState(std::int32_t state)
{
    // 0x33f1fa..0x33f206: ldr r3, [r0, #0x10]; cmp r3, r10; beq return. An unchanged state does nothing.
    if (state == o.session.cinematicState())
        return;
    switch (state) {
    case 0:
        // 0x33f3fa: CHudManager::show (Application +0x4c), CameraManager::setTouchScreenInputs(true),
        // s_playerTest + 4 vt+0x98 (-1, 1, false, false, false), CControlManager::unlock (Application +0x48).
        o.hud.show();
        o.session.setCameraTouchScreenInputs(true);
        o.session.playerSetNextAnimation(-1);
        o.session.unlockControls();
        break;
    case 4:
        // 0x33f234: bIsInCutscene = 1; +0x2c AnimObject +0x10 (animation) = -1 (a plain store, not SetAnim).
        o.inCutscene = true;
        bars.animation = -1;
        [[fallthrough]];
    case 1:
        // 0x33f246 (State1 enters at 0x33f430 with the same bIsInCutscene address): bIsInCutscene = 1;
        // CHudManager::hide; showSkipButton; _SetTarget(s_playerTest, 0, false); Character::goToIdle;
        // CameraManager::setTouchScreenInputs(false) / updateUpVector(0.0f); CControlManager::lock;
        // WantedLevelManager storeWantedLevel / resetWantedLevel / lock(0); GS3DStuff::forceDespawn(3), (5).
        o.inCutscene = true;
        o.hud.hide();
        showSkipButton();
        o.session.playerClearTarget();
        o.session.playerGoToIdle();
        o.session.setCameraTouchScreenInputs(false);
        o.session.cameraUpdateUpVector(0.0f);
        o.session.lockControls();
        o.session.storeWantedLevel();
        o.session.resetWantedLevel();
        o.session.lockWantedLevel(0);
        o.session.forceDespawn(3);
        o.session.forceDespawn(5);
        // 0x33f2b0..0x33f2be: s_playerTest +0x13c (lastUsedVehicle); NULL leaves for the store. OG-650: else the
        // relocation 0x33f2c0..0x33f48e, whose every exit is the store.
        if (o.session.playerHasLastUsedVehicle())
            o.session.relocateLastUsedVehicle();
        break;
    case 3:
    case 6:
        // 0x33f3c6: hideSkipButton; +0x4d set: resumeBlockingCommands 0x33d3d1, +0x4d = 0; WantedLevelManager
        // unlock / restoreWantedLevel; s_playerTest +0x179 = 0; bIsInCutscene = 0.
        hideSkipButton();
        if (o.session.cutsceneSkipped()) {
            o.session.resumeBlockingCommands();
            o.session.clearCutsceneSkipped();
        }
        o.session.unlockWantedLevel();
        o.session.restoreWantedLevel();
        o.session.clearPlayerUnknown377();
        o.inCutscene = false;
        break;
    default: // State2, State5 and any state above 6: the store only.
        break;
    }
    o.session.setCinematicState(state); // 0x33f214..0x33f218
}

std::uint32_t RetailWorldScriptManagerHost::playerFlags() { return o.session.playerFlags240(); }
bool RetailWorldScriptManagerHost::playerUnknown424() { return o.session.playerByte424(); }

std::int32_t RetailWorldScriptManagerHost::missionState()
{
    return mission("Mission::getState 0x335c99 (ScriptManager::update)").getState();
}

void RetailWorldScriptManagerHost::enterFailure()
{
    // 0x33f5ea..0x33f632: ScriptManager::getInstance()->setState(0), MenuManager::popAll(false),
    // Mission::idle, Explosion::s_cameraShakeTimer = 0, setText(2, -1), hideDialogArrow, +0x38 SetAnim(-1),
    // StateMachine::getInstance()->pushState<GSFailure>. The block's single owner is K31 (OG-266): it holds
    // every callee (the +0x38 AnimObject it sets is this host's, through RetailWorldScriptManagerSetupObjects).
    o.missionFlow.enterFailure();
}

void RetailWorldScriptManagerHost::missionUpdate(std::int32_t elapsed)
{
    mission("Mission::update 0x3365f1 (ScriptManager::update)").update(o.missionHost, elapsed);
}

bool RetailWorldScriptManagerHost::hasNewCompletedAchievements()
{
    return o.session.achievements().hasNewCompletedAchievements();
}

void RetailWorldScriptManagerHost::showNextAchievement()
{
    // 0x33f848: popCompletedAchievement 0x345c1d, then the popup on the MenuManager's widget 10
    // (retailMenuScriptShowAchievement, OG-401). The MenuFX is resolved first: a MenuManager without it
    // stops naming MenuManager +0x1a4 widgets[10] before the pop (which would otherwise be lost).
    requireAchievementWidget(o.menu, "showNextAchievement");
    auto &achievements = o.session.achievements();
    const auto id = achievements.popCompletedAchievement();
    if (!id)
        throw std::logic_error("ScriptManager::update 0x33f84a: AchievementManager::popCompletedAchievement 0x345c1d "
                               "with no completed achievement (hasNewCompletedAchievements was true).");
    retailMenuScriptShowAchievement(o.menu, retailMenuAchievement(achievements, static_cast<std::int32_t>(*id)));
}

void RetailWorldScriptManagerHost::hideAchievement()
{
    requireAchievementWidget(o.menu, "hideAchievement");
    retailMenuScriptHideAchievement(o.menu); // 0x33f6de: widget 10 vt+8 Hide(true) (OG-401)
}

bool RetailWorldScriptManagerHost::tutorialsEnabled() { return tutorials.tutorialsEnabled(); }
std::int32_t RetailWorldScriptManagerHost::menuDepth() { return o.menu.getDepth(); }

bool RetailWorldScriptManagerHost::hudMessageDisplayed()
{
    // CHudManager::isAnyMessageDisplayed 0x2e7639: +0xb0 first, then +0xac.
    const auto &hud = o.hud.hud();
    return hud.message176.isDisplayed() || hud.message172.isDisplayed();
}

bool RetailWorldScriptManagerHost::playerFlag383() { return o.session.playerFlag383(); }
bool RetailWorldScriptManagerHost::hudWeaponVisible() { return o.hud.isWeaponVisible(); }

void RetailWorldScriptManagerHost::showWeaponTutorial()
{
    // OG-650. 0x33f758..0x33f784, after update's tests (no popAll: the menu depth is <= 0 here, 0x33f710).
    o.menu.setTutorialIds(0x3074, 0x3075); // 0x33f760 (literals 0x33f824 / 0x33f828)
    o.menu.push("Tutorial", true);         // 0x33f76e
    o.hud.blink(6);                        // 0x33f778: the weapon selector components
    o.session.setPlayerFlag383();          // 0x33f782: GetPlayer() +0x17f = 1
}

// +0x28 AnimObject over intro.bsprite.
std::int32_t RetailWorldScriptManagerHost::introAnimation() { return intro.animation; }
bool RetailWorldScriptManagerHost::introAnimationOver()
{
    return animationOver(intro, setupSprites.intro, "ScriptManager +0x28 intro");
}
void RetailWorldScriptManagerHost::updateIntroAnimation(std::int32_t) { intro.update(setupSprites.intro); }

// 0x33f680: if (+0x40 && +0x40->update(elapsed)) SafeDelete(+0x40): the +0x40 slot's owner (K31) runs it.
bool RetailWorldScriptManagerHost::updateRevive(std::int32_t elapsed) { return o.missionFlow.updateRevive(elapsed); }
