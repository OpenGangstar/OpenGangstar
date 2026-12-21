// OG-119 mission lifecycle tests. The cases in retail_mission_lifecycle_cases.h were produced by
// executing the original ARM Mission/Checkpoint/Reward/Revive functions of the retail
// libsanangeles.so under unicorn (port/build/reviews/OG-119/tools/og119_oracle.py and
// og119_cases.py): only the functions under test (and the Mission.cpp helpers they call) execute,
// every other callee is a recording endpoint. Each callee is a numeric token; the recording hosts
// below emit the same tokens and model the same doubles (configured return queues, AnimObject
// SetAnim/Update/IsAnimOver counters).
#include "retail_mission_lifecycle.h"
#include "retail_game_object_manager.h"
#include "retail_mission.h"
#include "retail_script_vm.h"
#include "retail_mission_lifecycle_cases.h"
#include "filesystem.h"

#include <array>
#include <cstring>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}

using Tokens = std::vector<std::vector<int32_t>>;

std::string show(const Tokens& tokens)
{
    std::ostringstream out;
    for (const auto& t : tokens) {
        out << '[';
        for (size_t i = 0; i < t.size(); ++i) out << (i ? "," : "") << t[i];
        out << ']';
    }
    return out.str();
}

std::string show(const std::vector<int32_t>& values) { return show(Tokens{values}); }

float bitsFloat(int32_t bits)
{
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

// One recording host for every lifecycle class; tokens and doubles match og119_oracle.py.
class Recorder final : public RetailMissionHost, public RetailCheckpointHost, public RetailRewardHost,
                       public RetailReviveHost {
public:
    Recorder(const RetailMissionLifecycleCase& c, RetailMissionTextState& text) : text(text)
    {
        for (const auto& r : c.returns) queues[r[0]] = std::vector<int32_t>(r.begin() + 1, r.end());
        for (const auto& a : c.animLength) lengths[a[0]] = a[1];
        seenRequests = text.hudRequests;
        seenClears = text.hudClears;
    }

    Tokens tokens;
    int32_t width = 480, height = 320;
    bool hasSprite = false;
    struct Anim { int32_t id = -1, left = 0; };
    Anim intro, reward, lost, remaining;
    std::array<float, 3> cpPosition{}, cpCamera{};
    bool tutorials = false, pool = false;
    bool* tuto = nullptr;
    bool seenTuto = false;
    int32_t wanted = 0, cashValue = 0;

    void flush()
    {
        if (text.hudRequests != seenRequests) {
            require(text.hudRequests == seenRequests + 1, "two message172 requests between callees");
            tokens.push_back({33, text.hud.textId, text.hud.durationMs, text.hud.slot});
            seenRequests = text.hudRequests;
        }
        if (text.hudClears != seenClears) {
            require(text.hudClears == seenClears + 1, "two clearMessage calls between callees");
            tokens.push_back({34, text.hudClearAnimation ? 1 : 0});
            seenClears = text.hudClears;
        }
        if (tuto && *tuto != seenTuto) {
            require(*tuto, "s_bTutoCallContact cleared");
            tokens.push_back({56});
            seenTuto = *tuto;
        }
    }
    void t(std::vector<int32_t> token)
    {
        flush();
        tokens.push_back(std::move(token));
    }
    int32_t q(int32_t code)
    {
        const auto found = queues.find(code);
        if (found == queues.end() || found->second.empty()) return 0;
        auto& values = found->second;
        if (values.size() == 1) return values[0];
        const auto value = values[1];
        values.erase(values.begin() + 1);
        return value;
    }
    void arm(Anim& anim, int32_t id)
    {
        anim.id = id;
        const auto found = lengths.find(id);
        anim.left = found == lengths.end() ? 1 : found->second;
    }

    // ---- RetailMissionHost
    void clearInCutscene() override { t({35}); }
    void sampleAndSave() override { t({1}); }
    void setText(int32_t slot, int32_t id) override { t({2, slot, id}); }
    void setTouchScreenInputs(bool enabled) override { t({3, enabled ? 1 : 0}); }
    void loadIntroSprite(const std::string& name) override
    {
        require(name.rfind("sprite", 0) == 0, "unexpected sprite name");
        if (hasSprite) t({93});
        t({4, std::stoi(name.substr(6))});
        t({90, 0, 0});
        t({91});
        t({92});
        hasSprite = true;
    }
    void setIntroAnimation(int32_t id) override { t({5, id}); arm(intro, id); }
    void restartIntroAnimation() override { t({6}); }
    int32_t introAnimation() override { return intro.id; }
    bool introAnimationOver() override { t({8}); return intro.left <= 0; }
    void updateIntroAnimation(int32_t elapsed) override { t({9, elapsed}); --intro.left; }
    void drawIntroAnimation() override { t({10}); }
    void soundStop(int32_t sound) override { t({11, sound}); }
    void playPriorityAudio(int32_t sound) override { t({12, sound}); }
    void playSound(int32_t sound, bool loop) override { t({13, sound, loop ? 1 : 0}); }
    bool hudVisible() override { t({14}); return q(14) != 0; }
    void hideHud() override { t({15}); }
    void showHud() override { t({16}); }
    void resetWantedLevel() override { t({17}); }
    bool screenPressed() override { t({18}); return q(18) != 0; }
    bool blockingCommandsSkipped() override { t({19}); return q(19) != 0; }
    bool inCinematic() override { t({20}); return q(20) != 0; }
    void unloadAllSounds() override { t({21}); }
    void clearPhotoTargets() override { t({22}); }
    void addCash(int32_t amount, int32_t duration) override { t({23, amount, duration}); }
    void recordMissionCash(int32_t amount) override { t({24, amount}); }
    void recordMissionEnded() override { t({25}); }
    int32_t ambientSound() override { t({26}); return q(26); }
    bool evaluateCondition(int32_t index, int32_t elapsed) override { t({27, index, elapsed}); return q(27) != 0; }
    int32_t conditionCause(int32_t index) override { t({28, index}); return q(28); }
    void drawCondition(int32_t index) override { t({29, index}); }
    void deleteCondition(int32_t index) override { t({30, index}); }
    std::array<int32_t, 2> screenDimensions() override { t({31}); return {width, height}; }
    void drawRectangle(uint8_t alpha, int32_t w, int32_t h) override { t({32, alpha, w, h}); }

    // ---- RetailCheckpointHost
    std::array<float, 3> position() override { t({40}); return cpPosition; }
    std::array<float, 3> cameraPosition() override { t({41}); return cpCamera; }
    void show() override { t({42}); }
    void hide() override { t({43}); }
    void levelObjectUpdate(int32_t elapsed) override { t({44, elapsed}); }
    bool hasSceneNodePool() override { return pool; }
    void grabSceneNode() override { t({45}); }
    void dropSceneNode() override { t({46}); }
    void removeFromObjectList() override { t({47}); }
    void addToGameObjects(int32_t list) override { t({48, list}); }
    void levelObjectEnable() override { t({49}); }
    bool tutorialsEnabled() override { return tutorials; }
    int32_t metatype() override { t({50}); return q(50); }
    int32_t missionFailureCount() override { t({51}); return q(51); }
    void setTutorialIds(int32_t a, int32_t b) override { t({52, a, b}); }
    int32_t menuDepth() override { t({53}); return q(53); }
    void menuPopAll() override { t({54, 0}); }
    void menuPushTutorial() override { t({55}); }

    // ---- RetailRewardHost
    void setAnimation(int32_t id) override { t({61, id}); arm(reward, id); }
    void updateAnimation(int32_t elapsed) override { t({62, elapsed}); --reward.left; }
    bool animationOver() override { t({63}); return reward.left <= 0; }
    void setCash(int32_t amount) override { t({64, amount}); }
    void showCash() override { t({rewardMode ? 65 : 87}); }
    void hideCash() override { t({66}); }
    bool rewardMode = false;

    // ---- RetailReviveHost
    int32_t wantedLevel() override { return wanted; }
    int32_t playerCash() override { return cashValue; }
    void placeCash() override { t({95}); t({96, 8, 152}); }
    void subCash(int32_t amount) override { t({97, amount}); }
    void setPlayerCash(int32_t amount) override { t({70, amount}); }
    void lockAllWeapons() override { t({71}); }
    void clearContextArmor() override { t({72}); }
    bool skipButtonVisible() override { t({73}); return q(73) != 0; }
    void hideSkipButton() override { t({74}); }
    int32_t scriptState(int32_t script) override { t({75, script}); return q(1000 + script); }
    void lockSwitchWeapon() override { t({76}); }
    void unlockSwitchWeapon() override { t({77}); }
    void switchHudWeapon() override { t({82}); }
    int32_t cash() override { t({78}); return q(78); }
    Anim& anim(Animation which) { return which == cashLost ? lost : remaining; }
    int32_t animation(Animation which) override { return anim(which).id; }
    void setAnimation(Animation which, int32_t id) override { t({84, which, id}); arm(anim(which), id); }
    bool animationOver(Animation which) override { t({85, which}); return anim(which).left <= 0; }
    void updateAnimation(Animation which, int32_t elapsed) override { t({86, which, elapsed}); --anim(which).left; }
    void clearTextString(int32_t slot) override { t({83, slot}); }
    int32_t keepWeaponsCost() override { t({79}); return q(79); }
    bool richAsCroesus() override { t({80}); return q(80) != 0; }
    void pushBustedMenu() override { t({81}); }

private:
    RetailMissionTextState& text;
    std::map<int32_t, std::vector<int32_t>> queues;
    std::map<int32_t, int32_t> lengths;
    uint32_t seenRequests = 0, seenClears = 0;
};

void compare(const std::string& where, const Tokens& actual, const Tokens& expected,
             const std::vector<int32_t>& fields, const std::vector<int32_t>& expectedFields)
{
    require(actual == expected, where + " callees " + show(actual) + " != original " + show(expected));
    require(fields == expectedFields, where + " state " + show(fields) + " != original " + show(expectedFields));
}

std::vector<CityMissionDefinition> missionRecords(const std::vector<int32_t>& config, size_t& at)
{
    std::vector<CityMissionDefinition> records;
    const auto count = config[at++];
    for (int32_t i = 0; i < count; ++i) {
        const int32_t* r = &config[at];
        records.push_back({r[0], r[1], r[2], "contact" + std::to_string(r[3]), r[4], r[5],
                           "sprite" + std::to_string(r[6]), r[7], r[8]});
        at += 9;
    }
    return records;
}

void runMission(const RetailMissionLifecycleCase& c, size_t index)
{
    RetailMissionTextState text;
    Recorder host(c, text);
    size_t at = 0;
    host.width = c.config[at++];
    host.height = c.config[at++];
    host.intro.id = c.config[at++];
    RetailMission mission(text);
    mission.load(missionRecords(c.config, at));
    const int32_t* f = &c.config[at];
    text.unknown8 = f[1];
    text.unknown12 = f[2];
    text.currentMessage = f[4];
    text.lastObjectiveText = f[5];
    mission.setFields({f[0], f[3], f[6], f[12], f[7], f[8], f[9] != 0, f[10] != 0,
                       f[11] >= 0 ? "sprite" + std::to_string(f[11]) : std::string()});
    host.hasSprite = f[11] >= 0;
    for (size_t k = 0; k < c.ops.size(); ++k) {
        const auto& op = c.ops[k];
        host.tokens.clear();
        switch (op[0]) {
        case 0: { const bool r = mission.start(host, op[1], op[2]); host.flush(); host.tokens.push_back({99, r}); break; }
        case 1: mission.update(host, op[1]); break;
        case 2: { const bool r = mission.end(host); host.flush(); host.tokens.push_back({99, r}); break; }
        case 3: mission.draw(host); break;
        case 4: mission.fail(host); break;
        case 5: mission.idle(host); break;
        case 6: mission.message(host, op[1]); break;
        case 7: { const bool r = mission.objective(host, op[1], op[2] != 0); host.flush(); host.tokens.push_back({99, r}); break; }
        case 8: mission.skipFadeOut(); break;
        case 9: mission.registerCondition(); break;
        default: throw std::logic_error("unknown mission op");
        }
        host.flush();
        const auto m = mission.fields();
        const int32_t sprite = m.introSpriteName.empty() ? -1 : std::stoi(m.introSpriteName.substr(6));
        compare("Mission case " + std::to_string(index) + " op " + std::to_string(k), host.tokens, c.events[k],
                {m.currentMissionId, text.unknown8, text.unknown12, m.unknown16, text.currentMessage,
                 text.lastObjectiveText, m.state, m.conditionCount, m.lastFailureCause, m.failures,
                 m.hudWasVisible, m.skipFade, sprite, host.intro.id},
                c.fields[k]);
    }
}

void runCheckpoint(const RetailMissionLifecycleCase& c, size_t index)
{
    RetailMissionTextState text;
    Recorder host(c, text);
    const auto where = "Checkpoint case " + std::to_string(index);
    RetailCheckpoint checkpoint;
    bool tuto = false;
    host.tuto = &tuto;
    switch (c.kind) {
    case 1:
        checkpoint.flags = static_cast<uint32_t>(c.config[0]);
        for (int i = 0; i < 3; ++i) {
            host.cpPosition[i] = bitsFloat(c.config[4 + i]);
            host.cpCamera[i] = bitsFloat(c.config[7 + i]);
        }
        checkpoint.update(host, c.config[3]);
        break;
    case 2:
    case 3:
        checkpoint.flags = static_cast<uint32_t>(c.config[0]);
        host.pool = c.config[1] != 0;
        if (c.kind == 2) checkpoint.show(host);
        else checkpoint.hide(host);
        break;
    case 4:
        host.tutorials = c.config[0] != 0;
        tuto = host.seenTuto = c.config[2] != 0;
        RetailCheckpoint::enable(host, tuto);
        break;
    case 5: {
        RetailCheckpointRecord record;
        record.unknown80 = c.config[0];
        record.unknown84 = c.config[1];
        record.unknown88 = c.config[2];
        record.unknown92 = c.config[3] != 0;
        const auto fields = retailCheckpointLoad(record);
        // The original also runs Transformation::Load(data, CGameFactory::getInstance()) first (the
        // caller's LevelObject load); only the four Checkpoint stores are this function's.
        require(c.events[0] == Tokens{{58}, {57}}, where + " original Load callees changed");
        compare(where, {}, {}, {fields.radius, fields.minimumWanted, fields.maximumWanted, fields.stopsPlayer},
                c.fields[0]);
        return;
    }
    }
    host.flush();
    compare(where, host.tokens, c.events[0], {static_cast<int32_t>(checkpoint.flags), tuto}, c.fields[0]);
}

void runReward(const RetailMissionLifecycleCase& c, size_t index)
{
    RetailMissionTextState text;
    Recorder host(c, text);
    host.rewardMode = true;
    RetailReward reward(c.config[0]);
    reward.timer = c.config[1];
    reward.currentAnimation = c.config[2];
    reward.countingDown = c.config[3] != 0;
    reward.active = c.config[4] != 0;
    for (size_t k = 0; k < c.ops.size(); ++k) {
        host.tokens.clear();
        const auto& op = c.ops[k];
        if (op[0] == 0) reward.setMessage(host, op[1], op[2]);
        else reward.update(host, op[1] / 1000.0);
        host.flush();
        compare("Reward case " + std::to_string(index) + " op " + std::to_string(k), host.tokens, c.events[k],
                {reward.timer, reward.currentAnimation, reward.countingDown, reward.active}, c.fields[k]);
    }
}

void runRevive(const RetailMissionLifecycleCase& c, size_t index)
{
    RetailMissionTextState text;
    Recorder host(c, text);
    host.wanted = c.config[0];
    host.cashValue = c.config[1];
    std::optional<RetailRevive> revive;
    for (size_t k = 0; k < c.ops.size(); ++k) {
        host.tokens.clear();
        const auto& op = c.ops[k];
        if (op[0] == 0) {
            revive.emplace(host, text, op[1] != 0);
        } else if (op[0] == 1) {
            const bool r = revive->update(host, op[1]);
            host.flush();
            host.tokens.push_back({99, r});
        } else {
            revive->state = op[1];
        }
        host.flush();
        compare("Revive case " + std::to_string(index) + " op " + std::to_string(k), host.tokens, c.events[k],
                {revive->state, revive->cashAnimationTime, revive->busted}, c.fields[k]);
    }
}

void testOriginalCases()
{
    const auto& cases = retailMissionLifecycleCases();
    std::map<int32_t, size_t> perKind;
    size_t operations = 0;
    for (size_t i = 0; i < cases.size(); ++i) {
        const auto& c = cases[i];
        if (c.kind == 0) runMission(c, i);
        else if (c.kind <= 5) runCheckpoint(c, i);
        else if (c.kind == 6) runReward(c, i);
        else runRevive(c, i);
        ++perKind[c.kind];
        operations += c.events.size();
    }
    require(cases.size() == 98 && operations == 295, "original case count changed");
    std::cout << "retail_mission_lifecycle: " << cases.size() << " original cases (" << operations
              << " operations; Mission " << perKind[0] << ", Checkpoint " << perKind[1] + perKind[2] + perKind[3] +
                 perKind[4] + perKind[5]
              << ", Reward " << perKind[6] << ", Revive " << perKind[7] << ") match\n";
}

// The ScriptManager mission wrappers reach the ported Mission when RetailMissionHooks binds it:
// MissionStart blocks until Mission::update leaves the fades (state 3/4), MissionObjective and
// MissionOver run Mission::objective/end, and ScriptManager::missionOver clears bIsInCutscene.
std::vector<uint8_t> word(int32_t value)
{
    const auto bits = static_cast<uint32_t>(value);
    return {static_cast<uint8_t>(bits >> 24), static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 8),
            static_cast<uint8_t>(bits)};
}

void testScriptBinding()
{
    RetailMissionLifecycleCase none{};
    RetailMissionTextState text;
    Recorder host(none, text);
    RetailMission mission(text);
    mission.load({{3, 250, 0x4001, "c", 0, 0, "sprite7", 0x4002, 0}, {4, 100, 0x4011, "c", 0, 0, "sprite8", 0x4012, 0}});
    RetailScriptExecution scripts({{{65, word(1)}, {66, word(0x4005)}, {67, {}}}});
    scripts.reset(0, false, 0u);
    RetailMissionHooks hooks;
    hooks.mission = &mission;
    hooks.missionHost = &host;
    hooks.menuDepth = [] { return 0; };
    int finished = 0;
    std::vector<std::pair<uint32_t, int32_t>> started;
    hooks.startMission = [&](uint32_t id, int32_t duration) { started.emplace_back(id, duration); };
    hooks.finishMission = [&] { ++finished; };
    RetailTravelHooks travel;
    travel.missionText = &text;
    const auto ignore = [](const CityScriptCommand&, int32_t) -> bool { throw std::logic_error("dispatch"); };
    const auto tick = [&] {
        scripts.execute(0, 100, 0, ignore, [] {}, [] {}, false, &travel, {}, &hooks);
    };
    tick();
    require(mission.getState() == 1 && started == std::vector<std::pair<uint32_t, int32_t>>{{1, -1}} &&
                scripts.vm().commandIndex(0) == 0,
            "MissionStart did not start mission 1 and block");
    int ticks = 0;
    while (scripts.state(0) == RetailScriptState::active && ticks < 100) {
        mission.update(host, 100); // ScriptManager::update runs Mission::update before the scripts
        tick();
        ++ticks;
    }
    // 500 ms fade-in (5 updates), 3000 ms intro (30 updates); MissionStart then continues and the
    // script runs to its end (finalize rewinds it and locks it).
    require(ticks == 35 && scripts.state(0) == RetailScriptState::locked && mission.getState() == 5 && finished == 1,
            "MissionStart/Objective/Over did not run through the ported Mission (" + std::to_string(ticks) + ")");
    require(text.lastObjectiveText == 0x4005 && text.currentMessage == 0x4011 && text.hud.textId == 0x4011 &&
                text.hud.durationMs == 3000 && mission.getLastObjectiveText() == -1,
            "objective/end text state differs");
    const auto& last = host.tokens;
    require(!last.empty() && last.back() == std::vector<int32_t>{35}, "missionOver did not clear bIsInCutscene");
    bool sound224 = false, cash = false;
    for (const auto& t : last) {
        sound224 |= t == std::vector<int32_t>{13, 224, 0};
        cash |= t == std::vector<int32_t>{23, 100, 3000};
    }
    require(sound224 && cash, "objective sound or reward cash missing");
    std::cout << "retail_mission_lifecycle: Script VM MissionStart/Objective/Over drive the ported Mission\n";
}

// OG-591: the weapon shop's lock over script 18's shop commands, (command index, opcode) in script order. For every
// command k, the script runs commands 0..k (resetGame first: the first entrance), then Script::rewind restarts it.
constexpr uint32_t script18 = 18;
void sweepScript18ShopRewind(const std::vector<std::pair<uint32_t, int32_t>>& shopCommands, uint32_t commandCount)
{
    for (uint32_t k = 0; k < commandCount; ++k) {
        RetailShopLock shop;
        shop.unlock(); // whatever the record loaded with
        shop.resetGame();
        require(!shop.unlocked() && shop.actions(script18) == 0,
                "OG-591: resetGame did not leave the weapon shop locked at the first entrance");
        for (const auto& [index, opcode] : shopCommands)
            if (index <= k) shop.scriptCommand(script18, opcode);
        const bool lockRan = k >= 141, unlockRan = k >= 144;
        require(shop.unlocked() == unlockRan, "OG-591: the shop lock before the rewind after command " +
                                                  std::to_string(k) + " is " +
                                                  (shop.unlocked() ? "unlocked" : "locked"));
        require(shop.actions(script18) == (lockRan ? 8 : 0) + (unlockRan ? 16 : 0),
                "OG-591: script 18's shop action after command " + std::to_string(k) + " is " +
                    std::to_string(shop.actions(script18)));
        shop.rewind(script18, false);
        require(shop.unlocked() == lockRan, "OG-591: Script::rewind after command " + std::to_string(k) +
                                                " left the weapon shop " + (shop.unlocked() ? "unlocked" : "locked"));
        require(shop.actions(script18) == 0, "OG-591: Script::rewind kept the shop's action entry");
    }
}

void testShopLock()
{
    // Script 18's shop commands as allscripts.gmap holds them (the asset test checks them against the file).
    const std::vector<std::pair<uint32_t, int32_t>> commands{{141, 76}, {144, 77}, {146, 64}};
    sweepScript18ShopRewind(commands, 200);
    {
        // An ended script skips the walk; the map is still cleared.
        RetailShopLock shop;
        shop.scriptCommand(script18, 76);
        shop.rewind(script18, true);
        require(!shop.unlocked() && shop.actions(script18) == 0, "OG-591: an ended script's rewind unlocked the shop");
    }
    {
        // Bit 16 alone (a shop WaitCheckpoint or UnlockShop without a LockShop): the else branch, Shop::lock.
        for (const int32_t opcode : {64, 77, 105}) {
            RetailShopLock shop;
            shop.scriptCommand(29, opcode);
            require(shop.unlocked() && shop.actions(29) == 16, "OG-591: opcode " + std::to_string(opcode) +
                                                                   " did not unlock the shop and record 16");
            shop.rewind(29, false);
            require(!shop.unlocked() && shop.actions(29) == 0, "OG-591: a rewind of bit 16 alone did not lock the shop");
        }
    }
    {
        // Another script's rewind does not reach script 18's entry.
        RetailShopLock shop;
        shop.scriptCommand(script18, 76);
        shop.scriptCommand(script18, 77);
        shop.rewind(25, false);
        require(shop.unlocked() && shop.actions(script18) == 24, "OG-591: script 25's rewind changed script 18's shop");
    }
    bool threw = false;
    try {
        RetailShopLock shop;
        shop.scriptCommand(script18, 21);
    } catch (const std::logic_error&) {
        threw = true;
    }
    require(threw, "OG-591: Enable 21 recorded a shop action");
    std::cout << "retail_mission_lifecycle: the weapon shop lock: first entrance locked, a rewind before 141 keeps it "
                 "locked, at or after 141 unlocks it (Script::rewind 0x339b24 / 0x339bca)\n";
}

void testAssets(const std::string& assetsPath)
{
    ResourceFileSystem files(assetsPath.c_str());
    const auto records = loadCityMissions(files);
    const auto& original = retailMissionLoadRecords();
    require(records.size() == original.size(), "Missions.gmap record count differs from Mission::load");
    for (size_t i = 0; i < records.size(); ++i) {
        const auto& r = records[i];
        const std::vector<int32_t> fields{r.field0, r.cashReward, r.completionTextId,
                                          static_cast<int32_t>(r.contact.size()), r.field16, r.field20,
                                          static_cast<int32_t>(r.sprite.size()), r.field28, r.field32};
        require(fields == original[i], "Missions.gmap record " + std::to_string(i) + " differs from Mission::load");
    }
    RetailMissionTextState text;
    RetailMission mission(text);
    mission.load(records);
    require(mission.missionCount() == 66 && mission.mission(0) && !mission.mission(66) && !mission.mission(-1),
            "RetailMission::load count");
    std::cout << "retail_mission_lifecycle: Mission::load over Missions.gmap matches the original (" << records.size()
              << " records)\n";

    // OG-591: the weapon shop's commands in allscripts.gmap. Script 18 is the only script that names the shop.
    const auto scripts = decodeRetailScriptProgram(loadCityScriptProgram(files));
    const std::string weaponShop = "CheckpointShopWeapon_santamonica00";
    std::vector<std::pair<uint32_t, int32_t>> shopCommands;
    for (uint32_t id = 0; id < scripts.size(); ++id)
        for (uint32_t i = 0; i < scripts[id].size(); ++i) {
            const auto& command = scripts[id][i];
            const bool shopOpcode = command.opcode == 76 || command.opcode == 77 || command.opcode == 64 ||
                                    command.opcode == 105;
            if (!shopOpcode || command.text(1) != weaponShop) continue;
            require(id == script18, "OG-591: script " + std::to_string(id) + " command " + std::to_string(i) +
                                        " names the weapon shop");
            shopCommands.emplace_back(i, command.opcode);
        }
    require(shopCommands == std::vector<std::pair<uint32_t, int32_t>>{{141, 76}, {144, 77}, {146, 64}},
            "OG-591: script 18's weapon shop commands differ from 141 LockShop, 144 UnlockShop, 146 WaitCheckpoint");
    sweepScript18ShopRewind(shopCommands, static_cast<uint32_t>(scripts.at(script18).size()));
    std::cout << "retail_mission_lifecycle: script 18's weapon shop commands (141 / 144 / 146) rewound at each of its "
              << scripts.at(script18).size() << " commands\n";
}
}

int main(int argc, char** argv)
{
    try {
        testOriginalCases();
        testScriptBinding();
        testShopLock();
        if (argc == 3 && std::string(argv[1]) == "--assets") testAssets(argv[2]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
