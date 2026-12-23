// OG-225 (HOST_INVENTORY.md cluster K38): RetailWorldScriptUi, the K38 part of the RetailScriptHost facade
// (world_host_script_ui.h).
//
// Synthetic: the MenuManager, ScriptManager AnimObject, SoundManager and tutorial methods over REAL native
// owners (RetailMenuManager over a recording RetailMenuHost, RetailAnimObject, RetailAudio over a recording
// GLMediaPlayer backend and the K12 RetailWorldSound) against the rows decoded from the original code
// (tests/world_host_script_ui_original.inc, port/build/reviews/OG-225/og225_oracle.py): the dialogArrow
// SetVisible, the MenuManager +0x1a0 read, the ScriptManager +0x28 / +0x38 AnimObjects, the SoundManager
// stop / playEx / playPriorityAudio arguments; then the explicit-throw boundaries (MenuFX::GetState,
// CHudManager::blink of the private buttons, the NULL owners).
// --assets: the CHudManager methods over the real RetailHud (./huds.bsprite) and the K11 RetailWorldHud with a
// real RetailWeaponManager: CHudManager::blink's jump table, limitToWeapon's grayOut predicate, show,
// switchWeapon(int) and the SpyGauge of script opcode 86 (OG-652, tests/world_host_spy_gauge_original.inc).
#include "world_host_script_ui.h"

#include "IFileStream.h"
#include "filesystem.h"
#include "retail_audio.h"
#include "retail_hud.h"
#include "retail_menu.h"
#include "retail_sprite.h"
#include "retail_weapon_manager.h"
#include "world_host_hud.h"
#include "world_host_sound.h"
#include "world_host_wanted.h"
#include "world_session_strict_hosts.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
struct OracleLine {
    const char *section;
    const char *line;
};
const OracleLine oracle[] = {
#include "world_host_script_ui_original.inc"
};

int checks = 0;
void require(bool value, const std::string &what) {
    if (!value)
        throw std::runtime_error("FAILED: " + what);
    ++checks;
}
template <class F> std::string thrown(F f) {
    try {
        f();
    } catch (const std::exception &error) {
        return error.what();
    }
    return {};
}
template <class F> void rejects(F f, const std::string &needle, const std::string &what) {
    const auto message = thrown(f);
    require(!message.empty(), what + " throws");
    require(message.find(needle) != std::string::npos, what + " names " + needle + " (got: " + message + ")");
}
std::vector<std::string> rows(const std::string &section) {
    std::vector<std::string> out;
    for (const auto &row : oracle)
        if (section == row.section)
            out.emplace_back(row.line);
    if (out.empty())
        throw std::runtime_error("no oracle section " + section);
    return out;
}
bool hasRow(const std::string &section, const std::string &line) {
    for (const auto &row : rows(section))
        if (row == line)
            return true;
    return false;
}
std::string fmt(const char *format, ...) {
    char buffer[256];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    return buffer;
}
std::uint32_t bits(float v) {
    std::uint32_t out;
    std::memcpy(&out, &v, sizeof out);
    return out;
}

// ---------------------------------------------------------------- MenuManager's RenderFX host
RetailFxRef ref(std::uintptr_t id) { return reinterpret_cast<RetailFxRef>(id); }
struct MenuHost final : RetailMenuHost {
    std::vector<std::string> calls;
    std::vector<std::string> stack; // MenuFX +0xe4 state stack
    std::map<std::string, RetailFxRef> fields;
    std::map<RetailFxRef, bool> visible;
    std::map<RetailFxRef, std::string> shown;
    std::optional<std::int32_t> dialogY = 200;
    MenuHost() {
        for (int slot = 0; slot < retailMenuTextSlots; ++slot)
            fields[retailMenuTextFields[static_cast<std::size_t>(slot)]] = ref(0x100 + slot);
        fields["dialogArrow"] = ref(0x200);
    }
    [[noreturn]] void unused(const char *what) { throw std::logic_error(std::string("unused ") + what); }
    std::int32_t depth() override { return static_cast<std::int32_t>(stack.size()); }
    double timeStamp() override { unused("timeStamp"); }
    std::vector<std::int32_t> touches() override { unused("touches"); }
    RetailMenuTouch touch(std::int32_t) override { unused("touch"); }
    bool touchInZone(const RetailMenuZone &) override { unused("touchInZone"); }
    void clearTouches() override { unused("clearTouches"); }
    void updateCursor(const RetailFxCursor &, std::int32_t) override { unused("updateCursor"); }
    void updateMenuFX(std::int32_t) override { unused("updateMenuFX"); }
    std::int32_t widgetCount() override { unused("widgetCount"); }
    bool widgetPresent(std::int32_t) override { unused("widgetPresent"); }
    bool widgetVisible(std::int32_t) override { unused("widgetVisible"); }
    bool widgetCharacterVisible(std::int32_t) override { unused("widgetCharacterVisible"); }
    std::int32_t widgetCharacterPlayState(std::int32_t) override { unused("widgetCharacterPlayState"); }
    void hideWidgetCharacter(std::int32_t) override { unused("hideWidgetCharacter"); }
    bool tutorialCursorPressed(std::int32_t) override { unused("tutorialCursorPressed"); }
    std::int32_t optionSettingsDepth() override { unused("optionSettingsDepth"); }
    void refreshOptionSettings() override { unused("refreshOptionSettings"); }
    void playSound(std::int32_t id) override { calls.push_back(fmt("playSound %#x", id)); }
    void pushState(const char *name) override {
        calls.push_back(std::string("push ") + name);
        stack.emplace_back(name);
    }
    void switchState(const char *) override { unused("switchState"); }
    void popState() override {
        calls.push_back("pop " + stack.back());
        stack.pop_back();
    }
    std::string currentStateName() override { return stack.back(); }
    void refreshCurrentState() override { calls.push_back("refresh"); }
    // OG-285a: MenuManager::getState(name) -> MenuState::GetDepth (+0x64, the depth MenuState::Show stored).
    std::map<std::string, std::int32_t> stateDepths;
    std::int32_t stateDepth(const char *name) override {
        calls.push_back(std::string("stateDepth ") + name);
        return stateDepths.at(name);
    }
    RetailFxRef findText(const char *path) override {
        calls.push_back(std::string("find ") + path);
        const auto found = fields.find(path);
        return found == fields.end() ? nullptr : found->second;
    }
    bool textVisible(RetailFxRef field) override { return visible[field]; }
    void setTextVisible(RetailFxRef field, bool value) override {
        calls.push_back(fmt("visible %#zx %d", reinterpret_cast<std::uintptr_t>(field), value ? 1 : 0));
        visible[field] = value;
    }
    void setMenuText(RetailFxRef field, const char *text, bool) override { shown[field] = text; }
    std::optional<std::int32_t> textHeight(RetailFxRef) override { return 16; }
    std::optional<std::int32_t> textY(RetailFxRef) override { return dialogY; }
    void setTextY(RetailFxRef, double) override {}
    std::int32_t screenHeight() override { return 320; }
    const char *string(std::int32_t id) override {
        strings.push_back(std::make_unique<std::string>("S" + std::to_string(id)));
        return strings.back()->c_str();
    }
    std::vector<std::unique_ptr<std::string>> strings;
};

struct Tutorial final : RetailWorldWantedTutorial {
    int pushes = 0;
    void setTutorialIds(std::int32_t, std::int32_t) override { throw std::logic_error("not a K38 callee"); }
    void pushBlockingTutorial() override { ++pushes; }
};

// ---------------------------------------------------------------- SoundManager
struct Media final : RetailMediaBackend {
    std::vector<std::string> rows;
    void playBig(unsigned id, float volume, bool loop) override {
        rows.push_back(fmt("playBig %u %08x %d", id, bits(volume), loop ? 1 : 0));
    }
    void setVolumeBig(unsigned, float) override {}
    void stopBig(unsigned id) override { rows.push_back(fmt("stopBig %u", id)); }
    void stopAll() override { rows.push_back("stopAll"); }
    void setPitch(unsigned, float) override { throw std::logic_error("the Android SoundManager has no pitch"); }
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0; }
    void pump() override {}
};
std::vector<std::string> soundNames() {
    std::vector<std::string> names; // ids 0..52 music (m_), the rest effects (the Res.array table)
    for (int id = 0; id < 274; ++id)
        names.push_back(fmt(id < 53 ? "m_track_%03d_wav" : "sfx_%03d_wav", id));
    return names;
}

// ---------------------------------------------------------------- the owners
struct Owners final : RetailScriptUiOwners {
    MenuHost menuHost;
    RetailMenuManager manager{menuHost};
    Tutorial tutorialOwner;
    Media *media = nullptr;
    RetailAudio audio;
    RetailWorldSound soundPart{RetailWorldSoundOwners{
        audio, []() -> RetailWorldHud & { throw std::logic_error("no K11 HUD read by the K12 rows"); },
        []() -> bool { throw std::logic_error("no ScriptManager read by the K12 rows"); },
        []() -> RetailWorldVehicleScene & { throw std::logic_error("no K08 part read by the K12 rows"); }}};
    RetailWorldHud *worldHud = nullptr;
    RetailWeaponManager *weapons = nullptr;
    RetailAnimObject intro, character;
    bool scriptManagerSetup = true;

    Owners() : Owners(std::make_unique<Media>()) {}
    explicit Owners(std::unique_ptr<Media> backend) : media(backend.get()), audio(soundNames(), std::move(backend)) {
        audio.setMusicVolume(0.75f);
        audio.setSfxVolume(0.5f);
    }
    RetailMenuManager &menu() override { return manager; }
    RetailWorldWantedTutorial &tutorial() override { return tutorialOwner; }
    RetailWorldHud &hud() override {
        if (!worldHud)
            throw std::logic_error("no CHudManager in this case");
        return *worldHud;
    }
    RetailWeaponManager *weaponManager() override { return weapons; }
    RetailWorldSound &sound() override { return soundPart; }
    RetailAnimObject *introAnimation() override { return scriptManagerSetup ? &intro : nullptr; }
    RetailAnimObject *characterAnimation() override { return scriptManagerSetup ? &character : nullptr; }
};

bool sameAnim(const RetailAnimObject &a, const RetailAnimObject &b) {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.animation == b.animation && a.frame == b.frame &&
           a.frameLimit == b.frameLimit && a.speed == b.speed && a.frameStep == b.frameStep;
}

// ---------------------------------------------------------------- MenuManager
void menus() {
    Owners o;
    RetailWorldScriptUi ui(o);
    auto &host = o.menuHost;

    // showDialogArrow / hideDialogArrow: RenderFX::SetVisible("dialogArrow", v) = Find, then vt+0x144.
    require(hasRow("dialogArrow", "SetVisible Find then null skip then vt+0x144"), "oracle SetVisible shape");
    for (const auto &row : rows("dialogArrow")) {
        char which[8] = {}, name[32] = {};
        int value = -1;
        if (std::sscanf(row.c_str(), "%7s renderfx +0xbc name %31s visible %d", which, name, &value) != 3)
            continue;
        host.calls.clear();
        if (std::string(which) == "show")
            ui.showDialogArrow();
        else
            ui.hideDialogArrow();
        const std::vector<std::string> want{std::string("find ") + name, fmt("visible %#zx %d", std::uintptr_t(0x200), value)};
        require(host.calls == want, std::string(which) + "DialogArrow: Find(\"" + name + "\") then vt+0x144");
    }
    host.fields.erase("dialogArrow");
    host.calls.clear();
    ui.showDialogArrow();
    require(host.calls == std::vector<std::string>{"find dialogArrow"}, "SetVisible of a missing character stops at Find");
    host.fields["dialogArrow"] = ref(0x200);

    // setTextId / textId: MenuManager::setText(slot, id, layout) / getTextId.
    host.calls.clear();
    ui.setTextId(9, 0x30f7, nullptr);
    require(ui.textId(9) == 0x30f7, "textId(9) after setTextId");
    require(o.manager.textIds[9] == 0x30f7 && host.shown[ref(0x109)] == "S12535", "setTextId shows StringManager's text");
    require(ui.textId(17) == -1 && ui.textId(-1) == -1, "getTextId outside 0..16 is -1");
    // Dialog's first slot-2 setText records txtCutsceneDialog's _y (+0x1a0), which dialogBottomLimit reads.
    require(hasRow("menu", "dialogBottomLimit MenuManager +0x1a0"), "oracle +0x1a0 row");
    require(ui.dialogBottomLimit() == -1, "MenuManager +0x1a0 starts at -1");
    std::int32_t layout = -1;
    ui.setTextId(2, 77, &layout);
    require(layout == 16 + 4, "slot 2 layout is the padded text height");
    require(ui.dialogBottomLimit() == 200 && o.manager.dialogBottom == 200, "dialogBottomLimit is MenuManager +0x1a0");
    o.manager.dialogBottom = 123;
    require(ui.dialogBottomLimit() == 123, "dialogBottomLimit reads the field at the call");
    ui.setTextId(2, -1, nullptr);
    require(ui.textId(2) == -1 && !host.visible[ref(0x102)], "setTextId(2, -1) hides the dialog");

    // setTextString: the manager keeps the pointer it was given; the part keeps that text alive.
    ui.setTextString(12, "3");
    const char *three = o.manager.texts[12];
    require(three && std::string(three) == "3" && host.shown[ref(0x10c)] == "3", "setTextString shows the text");
    ui.setTextString(12, "2");
    require(o.manager.getText(12) && std::string(o.manager.getText(12)) == "2", "the second setTextString replaces it");
    ui.setTextString(20, "x"); // outside 0..16: setText returns false and stores nothing
    require(std::string(o.manager.getText(12)) == "2", "an out-of-range slot leaves the texts");
    ui.setTextId(12, -1, nullptr); // the race clear
    require(o.manager.getText(12) == nullptr, "setTextId(12, -1) clears the slot");

    // push / popTo / popAll / getDepth over MenuManager's MenuFX stack.
    host.calls.clear();
    ui.menuPush("Tutorial", true);
    require(ui.menuDepth() == 1 && host.calls == std::vector<std::string>{"push Tutorial", "refresh"},
            "menuPush(Tutorial, true): no sound, PushMenu, refresh");
    ui.menuPopTo("Tutorial", true, true);
    require(ui.menuDepth() == 0, "menuPopTo(Tutorial, true, true) pops the Tutorial state");
    ui.menuPush("Tutorial", false);
    require(host.calls.back() == "refresh" && host.calls[host.calls.size() - 3] == "playSound 0xdf",
            "push at depth 0 plays 0xdf");
    host.calls.clear();
    ui.menuPopAll(true);
    require(ui.menuDepth() == 0 && host.calls == std::vector<std::string>{"pop Tutorial"}, "menuPopAll(true) is silent");
    ui.menuPopAll(false);
    require(host.calls.back() == "playSound 0xda", "menuPopAll(false) plays 0xda");

    // menuStateDepth: MenuManager::getState -> MenuState::GetDepth on the menu host (OG-285a).
    require(hasRow("menu", "getState MenuFX +0xbc GetState 0x3ecd89 depth +0x64"), "oracle getState row");
    host.calls.clear();
    host.stateDepths["Tutorial"] = 2;
    require(ui.menuStateDepth("Tutorial") == 2 && host.calls == std::vector<std::string>{"stateDepth Tutorial"},
            "menuStateDepth is the menu host's getState -> GetDepth");
    // A host without the MenuFX layer keeps the default explicit throw.
    struct NoStates final : RetailMenuHost {
        [[noreturn]] void unused() { throw std::logic_error("unused"); }
        std::int32_t depth() override { unused(); }
        double timeStamp() override { unused(); }
        std::vector<std::int32_t> touches() override { unused(); }
        RetailMenuTouch touch(std::int32_t) override { unused(); }
        bool touchInZone(const RetailMenuZone &) override { unused(); }
        void clearTouches() override { unused(); }
        void updateCursor(const RetailFxCursor &, std::int32_t) override { unused(); }
        void updateMenuFX(std::int32_t) override { unused(); }
        std::int32_t widgetCount() override { unused(); }
        bool widgetPresent(std::int32_t) override { unused(); }
        bool widgetVisible(std::int32_t) override { unused(); }
        bool widgetCharacterVisible(std::int32_t) override { unused(); }
        std::int32_t widgetCharacterPlayState(std::int32_t) override { unused(); }
        void hideWidgetCharacter(std::int32_t) override { unused(); }
        bool tutorialCursorPressed(std::int32_t) override { unused(); }
        std::int32_t optionSettingsDepth() override { unused(); }
        void refreshOptionSettings() override { unused(); }
        void playSound(std::int32_t) override { unused(); }
        void pushState(const char *) override { unused(); }
        void switchState(const char *) override { unused(); }
        void popState() override { unused(); }
        std::string currentStateName() override { unused(); }
        void refreshCurrentState() override { unused(); }
        RetailFxRef findText(const char *) override { unused(); }
        bool textVisible(RetailFxRef) override { unused(); }
        void setTextVisible(RetailFxRef, bool) override { unused(); }
        void setMenuText(RetailFxRef, const char *, bool) override { unused(); }
        std::optional<std::int32_t> textHeight(RetailFxRef) override { unused(); }
        std::optional<std::int32_t> textY(RetailFxRef) override { unused(); }
        void setTextY(RetailFxRef, double) override { unused(); }
        std::int32_t screenHeight() override { unused(); }
        const char *string(std::int32_t) override { unused(); }
    } noStates;
    rejects([&] { noStates.stateDepth("Tutorial"); }, "MenuFX::GetState 0x3ecd89", "default stateDepth");

    // pushBlockingTutorial: the session's tutorial owner.
    require(hasRow("blockingTutorial", "new 8 GSBlockingTutorial() _pushState"), "oracle pushState row");
    ui.pushBlockingTutorial();
    require(o.tutorialOwner.pushes == 1, "pushBlockingTutorial reaches the tutorial owner once");
}

// ---------------------------------------------------------------- ScriptManager AnimObjects
void animations() {
    Owners o;
    RetailWorldScriptUi ui(o);
    require(hasRow("animations", "SetDecal ScriptManager +0x28 SetAnim"), "oracle +0x28 row");
    require(hasRow("animations", "Dialog ScriptManager +0x38 SetAnim"), "oracle +0x38 row");
    RetailAnimObject want;
    o.intro.frame = 3;
    want.frame = 3;
    ui.setIntroAnimation(4);
    want.setAnim(4);
    require(sameAnim(o.intro, want), "setIntroAnimation is AnimObject::SetAnim on ScriptManager +0x28");
    require(sameAnim(o.character, RetailAnimObject{}), "setIntroAnimation leaves +0x38");
    RetailAnimObject character;
    ui.setDialogCharacterAnimation(2);
    character.setAnim(2);
    require(sameAnim(o.character, character), "setDialogCharacterAnimation is SetAnim on ScriptManager +0x38");
    ui.setDialogCharacterAnimation(-1);
    character.setAnim(-1);
    require(sameAnim(o.character, character), "setDialogCharacterAnimation(-1)");
    o.scriptManagerSetup = false;
    rejects([&] { ui.setIntroAnimation(1); }, "AnimObject::SetAnim 0x3493d9", "setIntroAnimation before setup");
    rejects([&] { ui.setDialogCharacterAnimation(1); }, "AnimObject::SetAnim 0x3493d9", "SetAnim(+0x38) before setup");
}

// ---------------------------------------------------------------- SoundManager
void sound() {
    Owners o;
    RetailWorldScriptUi ui(o);
    auto &media = *o.media;
    require(hasRow("sound", "stop flag2 nativeStopSoundBig id only"), "oracle stop row");
    ui.soundStop(25, -1, 0);
    ui.soundStop(0x60, -1, 1000); // PlayerTest::getAmbientSound's stop with a fade
    require(media.rows == std::vector<std::string>{"stopBig 25", "stopBig 96"}, "soundStop is nativeStopSoundBig(id)");

    require(hasRow("sound", "playEx flag2 gain volume*(type bit22 ? +0x5c : +0x60) loop passed; fade flag pitch pos cb unread"),
            "oracle playEx row");
    media.rows.clear();
    ui.soundPlayEx(0xdd, false, 1.0f, 0, true, 1.0f);     // an effect
    ui.soundPlayEx(17, true, 0.5f, 250, false, 2.0f);     // music; fade, flag and pitch unread
    require(media.rows == std::vector<std::string>{fmt("playBig 221 %08x 0", bits(1.0f * 0.5f)),
                                                   fmt("playBig 17 %08x 1", bits(0.5f * 0.75f))},
            "soundPlayEx: nativePlaySoundBig(id, volume * bus, loop)");
    require(!o.audio.unknown140(), "soundPlayEx does not write SoundManager +0x8c");

    require(hasRow("sound", "playPriorityAudio beginCutscene then playEx loop=arg volume 1.0"), "oracle priority row");
    media.rows.clear();
    const int depth = o.audio.cutsceneDepth();
    ui.soundPlayPriority(17, true);
    require(o.audio.cutsceneDepth() == depth + 1, "playPriorityAudio begins a cutscene");
    require(media.rows.back() == fmt("playBig 17 %08x 1", bits(0.75f)), "playPriorityAudio loops with flag true");
    ui.soundPlayPriority(18, false);
    require(media.rows.back() == fmt("playBig 18 %08x 0", bits(0.75f)), "playPriorityAudio(id, false)");
}

// ---------------------------------------------------------------- executed original rows (Unicorn)
// og225_exec.py runs MenuManager::show/hideDialogArrow with RenderFX::SetVisible, and SoundManager::stop /
// playEx / playPriorityAudio, with every callee a captured endpoint; the part must make the same calls.
void executed() {
    Owners o;
    RetailWorldScriptUi ui(o);
    auto &host = o.menuHost;
    int arrows = 0;
    for (const auto &row : rows("execArrow")) {
        char which[8] = {}, presence[8] = {};
        if (std::sscanf(row.c_str(), "%7s %7s", which, presence) != 2)
            throw std::runtime_error("bad execArrow row " + row);
        const bool found = std::string(presence) == "found";
        if (found)
            host.fields["dialogArrow"] = ref(0x200);
        else
            host.fields.erase("dialogArrow");
        host.calls.clear();
        std::string(which) == "show" ? ui.showDialogArrow() : ui.hideDialogArrow();
        std::string got = std::string(which) + " " + presence + " Find(fx,dialogArrow)";
        for (const auto &call : host.calls) {
            int visible = -1;
            if (std::sscanf(call.c_str(), "visible %*x %d", &visible) == 1)
                got += fmt(" vt+0x144(%d)", visible);
        }
        require(host.calls.front() == "find dialogArrow" && got == row, "executed " + row + " (got: " + got + ")");
        ++arrows;
    }
    require(arrows == 4, "four executed dialogArrow rows");

    auto &media = *o.media;
    int sounds = 0;
    for (const auto &row : rows("execSound")) {
        int flags = 0, id = 0, loop = 0, fade = 0, flag = 0, ret = 0, a = 0;
        float volume = 0, pitch = 0;
        if (row.rfind("flags 2 ", 0) != 0)
            continue; // SoundManager +0x38 bit 1 clear: RetailAudio's flag-2 gate (owner-tested)
        media.rows.clear();
        const auto calls = row.find("native");
        const auto expected = calls == std::string::npos ? std::string() : row.substr(calls);
        if (std::sscanf(row.c_str(), "flags %d stop(%d,%d,%d)", &flags, &id, &a, &fade) == 4) {
            ui.soundStop(id, a, fade);
        } else if (std::sscanf(row.c_str(), "flags %d playEx(%d,loop %d,vol %f,fade %d,flag %d,pitch %f) ret %d", &flags,
                               &id, &loop, &volume, &fade, &flag, &pitch, &ret) == 8) {
            ui.soundPlayEx(id, loop != 0, volume, fade, flag != 0, pitch);
        } else if (std::sscanf(row.c_str(), "flags %d playPriorityAudio(%d,%d)", &flags, &id, &loop) == 3) {
            const int depth = o.audio.cutsceneDepth();
            ui.soundPlayPriority(id, loop != 0);
            require(row.find("beginCutscene(sm)") != std::string::npos && o.audio.cutsceneDepth() == depth + 1,
                    "executed playPriorityAudio begins a cutscene on the SoundManager");
        } else {
            throw std::runtime_error("bad execSound row " + row);
        }
        std::string got;
        for (const auto &m : media.rows) {
            unsigned mid = 0, gain = 0;
            int mloop = 0;
            if (std::sscanf(m.c_str(), "playBig %u %x %d", &mid, &gain, &mloop) == 3) {
                float g;
                std::memcpy(&g, &gain, sizeof g);
                char text[96];
                std::snprintf(text, sizeof text, "nativePlaySoundBig(%u,%s,%d)", mid, fmt("%.17g", g).c_str(), mloop);
                got = text;
            } else if (std::sscanf(m.c_str(), "stopBig %u", &mid) == 1) {
                got = fmt("nativeStopSoundBig(%u)", mid);
            }
        }
        // Python prints the float32 gain as its shortest repr; compare the values, not the text.
        float wantGain = 0, gotGain = 0;
        unsigned wantId = 0, gotId = 0;
        int wantLoop = 0, gotLoop = 0;
        if (std::sscanf(expected.c_str(), "nativePlaySoundBig(%u,%f,%d)", &wantId, &wantGain, &wantLoop) == 3) {
            require(std::sscanf(got.c_str(), "nativePlaySoundBig(%u,%f,%d)", &gotId, &gotGain, &gotLoop) == 3 &&
                        gotId == wantId && bits(gotGain) == bits(wantGain) && gotLoop == wantLoop,
                    "executed " + row + " (got: " + got + ")");
        } else {
            require(got == expected, "executed " + row + " (got: " + got + ")");
        }
        ++sounds;
    }
    require(sounds == 5, "five executed SoundManager rows with flag 2");
}

// ---------------------------------------------------------------- HUD boundaries without a HUD
void hudBoundaries() {
    Owners o;
    RetailWorldScriptUi ui(o);
    require(hasRow("spyGauge", "CHudManager +0x98 Gauge::setPercentage +0x40 = (int)(+0x38 - +0x38 * f)"),
            "oracle spy gauge row");
    // OG-652: both reach the K11 RetailWorldHud (absent here: the owner throws, reported with the callee's name).
    for (const char *needle : {"CHudManager::showSpyGauge(true) 0x323841", "no CHudManager"})
        rejects([&] { ui.hudShowSpyGauge(true); }, needle, "hudShowSpyGauge without a CHudManager");
    for (const char *needle : {"Gauge::setPercentage 0x327f91", "no CHudManager"})
        rejects([&] { ui.hudSetSpyGauge(0.5f); }, needle, "hudSetSpyGauge without a CHudManager");
    // CHudManager::blink: above 6 (unsigned) returns without reading anything (no HUD here: a read would throw).
    require(hasRow("blink", "above 6 return"), "oracle blink bound");
    ui.hudBlink(7);
    ui.hudBlink(-1);
    ui.hudBlink(0x7fffffff);
    // OG-277: 0..6 resolve the K11 RetailWorldHud (absent here: the owner throws).
    for (int element = 0; element <= 6; ++element)
        rejects([&] { ui.hudBlink(element); }, "no CHudManager", "hudBlink(" + std::to_string(element) + ")");
    // Executed CHudManager::blink: -1 and 7 call nothing; 0..5 blink components other than the selectors;
    // 6 blinks exactly +0xb8 then +0xbc with (true, false).
    require(hasRow("execBlink", "element -1 calls none") && hasRow("execBlink", "element 7 calls none"),
            "executed blink returns above 6 (unsigned)");
    require(hasRow("execBlink", "element 6 calls 0xb8:10 0xbc:10"), "executed blink(6) is the two selectors");
    for (const auto &row : rows("execBlink")) {
        int element = 0;
        require(std::sscanf(row.c_str(), "element %d", &element) == 1, "execBlink row " + row);
        if (element >= 0 && element < 6)
            require(row.find("calls none") == std::string::npos && row.find("0xb8:") == std::string::npos &&
                        row.find("0xbc:") == std::string::npos,
                    "executed blink(" + std::to_string(element) + ") reaches components other than the selectors");
    }
    rejects([&] { ui.hudLimitToWeapon(3); }, "no CHudManager", "hudLimitToWeapon without a HUD");
}

// ---------------------------------------------------------------- the real CHudManager (--assets)
struct WeaponHost final : StrictWeaponHost {
    RetailWeaponNode sceneNodeFromUid(RetailWeaponNode, std::string_view) override { return nullptr; }
    // Weapon::unlock / lock's AchievementManager record (K13), reached by WeaponManager::init.
    std::vector<std::pair<std::int32_t, bool>> recorded;
    void recordWeapon(std::int32_t type, bool locked) override { recorded.push_back({type, locked}); }
};
struct WeaponManagerHost final : StrictWeaponManagerHost {
    void toggleWeaponSelector(bool) override {}
    std::uint32_t playerFlags240() override { return 0; }
    bool playerVehicle() override { return false; }
    RetailWeaponNode playerSceneNode() override { return nullptr; }
    RetailWeaponNode characterSceneNode(const void *) override { return nullptr; }
};
struct WeaponSelf final : RetailWeaponSelf {
    RetailWeaponNode sceneNode() override { return nullptr; }
    std::uint32_t flags4() override { return 0; }
    RetailLevelObject *levelObject() override { return nullptr; }
};
// GameObjectManager::CreateGameObjectFromMetatype of the ten WeaponManager metatypes (tests/world_host_script_game.cpp).
struct WeaponObjects final : RetailWeaponObjects {
    RetailWeaponHost &host;
    std::vector<std::unique_ptr<WeaponSelf>> selves;
    std::vector<std::unique_ptr<RetailWeaponState>> weapons;
    explicit WeaponObjects(RetailWeaponHost &h) : host(h) {}
    RetailWeaponState *createWeapon(std::int32_t metatype) override {
        static constexpr std::array<std::int32_t, 10> metatypes{50, 8, 41, 0, 128, 155, 42, 123, 130, 11};
        std::int32_t type = -1;
        for (std::size_t i = 0; i < metatypes.size(); ++i)
            if (metatypes[i] == metatype)
                type = static_cast<std::int32_t>(i);
        if (type < 0)
            throw std::logic_error("Not a WeaponManager metatype.");
        selves.push_back(std::make_unique<WeaponSelf>());
        weapons.push_back(std::make_unique<RetailWeaponState>(*selves.back(), host, *this));
        weapons.back()->loadScalars(CityWeaponMetatype{"w", type % 7, 12, 0, 1, 1, "", false, false, 100, 1, type});
        return weapons.back().get();
    }
    RetailLevelObject *createRocket() override { throw std::logic_error("createRocket"); }
    void addGameObjectOfType(RetailLevelObject *) override { throw std::logic_error("addGameObjectOfType"); }
    void destroyWeapon(RetailWeaponState &w) override { w.release(); }
};
struct HudPlayer final : RetailWorldHudPlayer {
    std::optional<std::int32_t> vehicleMetatype() override { return std::nullopt; }
};
struct HudControls final : RetailWorldHudControls {
    void analogStickMode(std::int32_t) override {}
    void enableAccelerometer() override {}
    void disableAccelerometer() override {}
    // OG-277: the CControlManager-owned AnalogStick +0x24, Wheel +0x28 and SlideControl +0x50 / +0x54 (their
    // HudElement part; blink reaches only HudElement::blink 0x328819). Unbound: NULL (blink throws).
    bool bound = false;
    std::map<std::uint16_t, RetailHudElement> elements{{std::uint16_t(hudAnalogStick), RetailHudElement(0, false)},
                                                        {std::uint16_t(hudWheel), RetailHudElement(0, false)},
                                                        {std::uint16_t(hudSlide80), RetailHudElement(0, false)},
                                                        {std::uint16_t(hudSlide84), RetailHudElement(0, false)}};
    RetailHudElement *controlElement(std::uint16_t slot) override {
        const auto it = elements.find(slot);
        return bound && it != elements.end() ? &it->second : nullptr;
    }
};

void hud(const std::filesystem::path &root) {
    ResourceFileSystem files(root);
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    if (!file)
        throw std::runtime_error("Missing huds.bsprite");
    const RetailSprite sprite = readRetailSprite(*file);
    RetailHud retail(sprite);
    bool cutscene = true;
    HudPlayer player;
    HudControls controls;
    RetailWorldHud world(retail, cutscene, player, controls);
    Owners o;
    o.worldHud = &world;
    RetailWorldScriptUi ui(o);

    // ---- OG-652: CHudManager::showSpyGauge 0x323841 and Gauge::setPercentage 0x327f91 as opcode 86 calls them. The
    // values are those the original code stored (tests/world_host_spy_gauge_original.inc, og242_oracle.py): the IHud +8
    // words of CWalkingHud and CDrivingHud, the gauge's +8 flags and its fill +0x40 over width 171.
    {
        const auto state = [&](std::uint32_t walking, std::uint32_t driving, std::uint32_t gauge, std::int32_t fill) {
            return retail.walkingFlags() == walking && retail.drivingFlags() == driving && retail.spyGauge.flags == gauge &&
                   retail.spyGauge.fillRight == fill && retail.spyGauge.fillFrame == 141;
        };
        require(state(0x3000f1c1u, 0x19c0e198u, 8u, -1), "the CHudManager ctor's SpyGauge state");
        ui.hudShowSpyGauge(true);
        require(state(0x3200f1c1u, 0x1bc0e198u, 9u, -1), "hudShowSpyGauge(true): both IHud bits 25 and the gauge shown");
        struct Fill {
            std::uint32_t percentage;
            std::int32_t fillRight;
        };
        for (const auto &fill : {Fill{0x00000000u, 171}, Fill{0x3e800000u, 128}, Fill{0x3f000000u, 85},
                                 Fill{0x3eaaaaabu, 114}, Fill{0x3a83126fu, 170}, Fill{0x3f7fbe77u, 0},
                                 Fill{0x3f800000u, 0}}) {
            float percentage;
            std::memcpy(&percentage, &fill.percentage, sizeof percentage);
            ui.hudSetSpyGauge(percentage);
            require(state(0x3200f1c1u, 0x1bc0e198u, 9u, fill.fillRight),
                    fmt("hudSetSpyGauge(0x%08x) stores the original's +0x40 %d", fill.percentage, fill.fillRight));
        }
        ui.hudShowSpyGauge(false);
        require(state(0x3000f1c1u, 0x19c0e198u, 8u, 0), "hudShowSpyGauge(false): bit 25 and the gauge cleared, the fill kept");
    }

    // ---- CHudManager::blink's jump table (OG-277: every case), against the oracle's (offset, force) rows:
    // exactly the listed components change, each as HudElement::blink(true, force) of its prior state.
    std::map<int, std::vector<std::pair<int, int>>> cases;
    for (const auto &row : rows("blink")) {
        int element = 0, offset = 0, force = 0;
        if (std::sscanf(row.c_str(), "case %d off %x force %d", &element, &offset, &force) == 3)
            cases[element].push_back({offset, force});
    }
    require(cases.size() == 7, "oracle blink has cases 0..6");
    const auto componentAt = [&](std::uint16_t slot) -> RetailHudElement * {
        if (auto *c = retail.component(slot))
            return c;
        return controls.controlElement(slot);
    };
    using Snapshot = std::map<std::uint16_t, std::pair<std::uint32_t, std::int32_t>>;
    const auto snapshot = [&] {
        Snapshot out;
        for (std::uint16_t slot = hudAnalogStick; slot <= hudWeaponSelectorExtra; slot += 4)
            if (const auto *c = componentAt(slot))
                out[slot] = {c->flags, c->blinkTimer};
        return out;
    };
    for (const auto &[element, targets] : cases) {
        // A control object the binding lacks: the throw names it and changes nothing.
        bool needsControl = false;
        for (const auto &target : targets)
            needsControl = needsControl || retail.component(static_cast<std::uint16_t>(target.first)) == nullptr;
        controls.bound = false;
        if (needsControl) {
            const auto before = snapshot();
            rejects([&] { ui.hudBlink(element); }, "CHudManager::blink(" + std::to_string(element) + ") 0x323705",
                    "hudBlink(" + std::to_string(element) + ") without the control objects");
            require(snapshot() == before, "a throwing hudBlink changes no component");
        }
        controls.bound = true;
        for (const bool shown : {false, true}) {
            for (const auto &target : targets)
                if (shown)
                    componentAt(static_cast<std::uint16_t>(target.first))->show();
            const auto before = snapshot();
            Snapshot want = before;
            for (const auto &[offset, force] : targets) {
                const auto slot = static_cast<std::uint16_t>(offset);
                require(before.count(slot) == 1, "blink target +" + std::to_string(offset) + " resolves");
                RetailHudElement copy = *componentAt(slot);
                copy.blink(true, force != 0);
                want[slot] = {copy.flags, copy.blinkTimer};
            }
            ui.hudBlink(element);
            require(snapshot() == want, "hudBlink(" + std::to_string(element) + ") shown=" + std::to_string(shown) +
                                            " blinks exactly the oracle's components");
            for (const auto &[offset, force] : targets)
                require(!(shown || force) || componentAt(static_cast<std::uint16_t>(offset))->isBlinking(),
                        "hudBlink(" + std::to_string(element) + ") starts a visible or forced component blinking");
            for (const auto &target : targets)
                componentAt(static_cast<std::uint16_t>(target.first))->reset();
        }
    }
    retail.hide();
    controls.bound = false;

    // ---- CHudManager::show
    ui.hudShow();
    require(!cutscene && retail.isVisible(), "hudShow clears bIsInCutscene and shows the active HUD");

    // ---- limitToWeapon: NULL Application +0x50 first.
    const auto grayBefore = retail.weaponSelector.flags;
    rejects([&] { ui.hudLimitToWeapon(3); }, "Application +0x50", "hudLimitToWeapon without a WeaponManager");
    require(retail.weaponSelector.flags == grayBefore, "the NULL WeaponManager stop changes nothing");

    std::int32_t context = 0; // PlayerTest +0x1ac
    RetailWeaponAmmo ammo{context};
    WeaponHost weaponHost;
    WeaponManagerHost managerHost;
    WeaponObjects objects{weaponHost};
    RetailWeaponManager weapons{ammo, objects, weaponHost, managerHost};
    weapons.init();
    int playerCharacter = 0;
    weapons.setPlayer(&playerCharacter);
    world.bindWeaponManager(&weapons);
    o.weapons = &weapons;

    require(hasRow("limitToWeapon", "manager Application +0x50 context -1"), "oracle limitToWeapon manager row");
    require(hasRow("limitToWeapon", "grayOut +0xb8 +0xbc"), "oracle grayOut row");
    std::map<int, int> gray;
    for (const auto &row : rows("limitToWeapon")) {
        int id = 0, g = 0;
        if (std::sscanf(row.c_str(), "id %d gray %d", &id, &g) == 2)
            gray[id] = g;
    }
    for (const int id : {3, -1, 9, -1}) {
        ui.hudLimitToWeapon(id);
        require(weapons.getWeaponLimitedTo(-1) == id, fmt("limitToWeapon(%d, -1)", id));
        const bool want = gray.at(id) != 0;
        require(((retail.weaponSelector.flags & 32) != 0) == want && ((retail.weaponSelectorExtra.flags & 32) != 0) == want,
                fmt("hudLimitToWeapon(%d) grayOut %d (original predicate)", id, want ? 1 : 0));
        if (id != -1) {
            require(weapons.getCurrentWeapon() == weapons.getWeaponInList(id), fmt("switchWeapon selects %d", id));
            require(retail.ammo.weapon == weapons.getWeaponInList(id), "Ammo::setWeapon of the limited weapon");
        }
    }
    // Every sampled id agrees with id != -1 (the native predicate).
    for (const auto &[id, g] : gray)
        require((id != -1) == (g != 0), fmt("grayOut predicate at %d", id));
    // Executed CHudManager::limitToWeapon: WeaponManager::limitToWeapon(id, -1), then switchWeapon(), then
    // grayOut(id != -1) of +0xb8 and +0xbc, in that order.
    int executedIds = 0;
    for (const auto &row : rows("execLimit")) {
        int id = 0;
        require(std::sscanf(row.c_str(), "id %d", &id) == 1, "execLimit row " + row);
        const int g = id != -1 ? 1 : 0;
        require(row == fmt("id %d limitToWeapon(wm,%d,-1) switchWeapon(hud) grayOut(0xb8,%d) grayOut(0xbc,%d)", id, id, g, g),
                "executed limitToWeapon order and predicate: " + row);
        if (id >= -1 && id < 10) {
            ui.hudLimitToWeapon(id);
            require(weapons.getWeaponLimitedTo(-1) == id && ((retail.weaponSelector.flags & 32) != 0) == (g != 0) &&
                        ((retail.weaponSelectorExtra.flags & 32) != 0) == (g != 0),
                    fmt("hudLimitToWeapon(%d) matches the executed row", id));
        }
        ++executedIds;
    }
    require(executedIds == 6, "six executed limitToWeapon rows");
    ui.hudLimitToWeapon(-1);

    // ---- CHudManager::switchWeapon(int)
    ui.hudSwitchWeapon(0);
    require(weapons.getCurrentWeapon() == weapons.getWeaponInList(0) && retail.ammo.weapon == weapons.getWeaponInList(0),
            "hudSwitchWeapon(0) swaps to weapon 0");
}
} // namespace

int main(int argc, char **argv) {
    try {
        menus();
        animations();
        sound();
        executed();
        hudBoundaries();
        std::cout << "world_host_script_ui: " << checks << " checks passed\n";
        for (int i = 1; i + 1 < argc; ++i)
            if (std::string(argv[i]) == "--assets") {
                hud(argv[i + 1]);
                std::cout << "world_host_script_ui --assets: " << checks << " checks passed\n";
            }
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
