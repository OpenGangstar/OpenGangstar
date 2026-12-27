#include "session_achievement_smoke.h"

#include "filesystem.h"
#include "menu_runtime.h"
#include "menu_runtime_fx.h"
#include "retail_achievements.h"
#include "retail_audio.h"
#include "retail_npc.h"
#include "retail_save.h"
#include "retail_text.h"
#include "session_script_checks.h"
#include "session_street.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

namespace {
// Achievements.gmap: 15 is ten kills of the characters of category 0 or 1, 19 is a hundred kills. AchievementManager::recordDeath
// 0x345ba5 counts stat 2 before stat 1, so one kill completes 15 and then 19.
constexpr size_t tenKills = 15, hundredKills = 19;
constexpr int popupSound = 0xd9;

class Achievements : public SessionStreet {
public:
    explicit Achievements(const SessionInputSmoke& game) : SessionStreet(game, "Achievement smoke") {}
    const RetailAchievementState& state() const { return g.session.achievements().state(); }
    RetailMenuFX& fx() const { return g.menu.menuHost().menuFXStack(); }
    bool popup() const { return fx().widget(10)->isVisible(); }

    // A passer-by of category 0 or 1. The spawn points put them on the street round the player, so the player is moved from
    // car to car until one is there.
    RetailNpc* passerBy()
    {
        std::vector<std::array<float, 3>> places;
        for (int list = 0; list < 3; ++list)
            for (auto* entry = lists().first(list); entry; entry = entry->next())
                if (auto* const car = dynamic_cast<RetailVehicle*>(entry); car && car->enabled() && car->sceneNode())
                    places.push_back(car->getPosition());
        for (size_t i = 0; i < 40; ++i) {
            RetailNpc* best = nullptr;
            for (int list = 0; list < 3; ++list)
                for (auto* entry = lists().first(list); entry; entry = entry->next()) {
                    auto* const npc = dynamic_cast<RetailNpc*>(entry);
                    if (npc && npc->enabled() && npc->sceneNode() && !npc->isDead() && !npc->getVehicle() && npc->npcCategory428() >= 0 &&
                        npc->npcCategory428() <= 1 && (!best || away(*npc) < away(*best)))
                        best = npc;
                }
            if (best) return best;
            if (!places.empty()) {
                auto at = places[i % places.size()];
                at[0] += 400;
                player().setPosition(at);
            }
            run(30);
        }
        fail("nobody walks on the street");
    }
    float away(RetailNpc& npc) const
    {
        const auto a = npc.getPosition(), b = player().getPosition();
        return std::hypot(a[0] - b[0], a[1] - b[1]);
    }
    // The attack control with the gun in hand, until `victim` is dead. The death ends in the frame this returns after.
    void shoot(RetailNpc& victim)
    {
        const int kills = state().stat(1);
        const auto place = [&] {
            const auto p = victim.getPosition(), front = victim.getFront();
            player().setPosition({p[0] + 300 * front[0], p[1] + 300 * front[1], p[2]});
        };
        place();
        face(victim.getPosition());
        key('F', true);
        for (int i = 0; state().stat(1) == kills; ++i) {
            if (i > 600) fail("the shots kill nobody");
            if (!victim.isDead()) {
                if (away(victim) > 800 || i % 60 == 59) place();
                face(victim.getPosition());
            }
            run(1);
        }
        key('F', false);
        if (state().stat(1) != kills + 1) fail("one kill counted " + std::to_string(state().stat(1) - kills) + " times");
    }
    std::string text(const char* path) const
    {
        const auto field = fx().fx.findTarget(path);
        if (!field) fail(std::string("no ") + path);
        std::string result;
        for (const auto code : fx().fx.textGlyphs(field).codes) result += code < 128 ? char(code) : '?';
        return result;
    }
};
}

void writeSessionAchievementSave(ResourceFileSystem& assets)
{
    writeSessionScriptSave(assets, 18); // it waits at a checkpoint and shows no cinematic
    std::unique_ptr<IFileStream> file(assets.openSavedFile(retailSaveFilename));
    if (!file) throw std::runtime_error("Achievement smoke: no save.");
    auto blocks = readRetailSave(*file);
    file.reset(); // an open file cannot be replaced
    int changed = 0;
    for (auto& block : blocks)
        if (auto* const stat = block.id == 8 ? std::get_if<SavePair>(&block.value) : nullptr) {
            if (stat->first == 1) stat->second = 99, ++changed;
            if (stat->first == 2) stat->second = 9, ++changed;
        }
    if (changed != 2) throw std::runtime_error("Achievement smoke: the save has no statistics 1 and 2.");
    blocks.erase(std::remove_if(blocks.begin(), blocks.end(), [](const SaveBlock& block) {
        const auto* const id = block.id == 16 ? std::get_if<int32_t>(&block.value) : nullptr;
        return id && (*id == int32_t(tenKills) || *id == int32_t(hundredKills));
    }), blocks.end());
    assets.replaceSaveFile(retailSaveFilename, encodeRetailSave(blocks));
}

void runSessionAchievementSmoke(const SessionInputSmoke& game, RetailStringManager& strings)
{
    Achievements street(game);
    street.untilPlayable();
    const auto& state = street.state();
    if (state.completed(tenKills) || state.completed(hundredKills) || state.hasNewCompletedAchievements() || street.popup())
        street.fail("an achievement is complete already");
    street.player().damageDisabled = true; // PlayerTest +382, the original's own cheat: the police may answer the shots
    street.equip(3);
    street.shoot(*street.passerBy());
    if (!state.completed(tenKills) || !state.completed(hundredKills))
        street.fail("the kill completed not both achievements (" + std::to_string(state.stat(2)) + ", " + std::to_string(state.stat(1)) + ")");

    // ScriptManager::update 0x33f511: the first popup, 5000 ms, one frame without, the second one.
    int count = 0;
    std::string report;
    for (const size_t id : {tenKills, hundredKills}) {
        int waited = 0;
        for (; !street.popup(); ++waited) {
            if (waited > (count ? 1 : 2)) street.fail("popup " + std::to_string(count + 1) + " does not come");
            if (game.sound.playing(popupSound)) street.fail("the popup's sound plays without a popup");
            street.run(1);
        }
        const auto& achievement = state.achievement(id);
        const std::string title = strings.getString(retailMenuAchievement(state, int32_t(id)).title), head = strings.getString(0x308c);
        const auto shownHead = street.text("widgetAchievement.anim.txtAchievement"), shownTitle = street.text("widgetAchievement.anim.txtName");
        if (shownHead != head || shownTitle != title)
            street.fail("the popup says \"" + shownHead + " / " + shownTitle + "\", not \"" + head + " / " + title + '"');
        const auto icon = street.fx().fx.findTarget("widgetAchievement.anim.icon");
        const int frame = street.fx().fx.currentFrame(icon);
        if (achievement.category != 2 || frame != 53) // newmenu.swf: the icon's frame label "performance"
            street.fail("the popup's icon is at frame " + std::to_string(frame));
        if (!game.sound.playing(popupSound)) street.fail("the popup makes no sound");
        int frames = 1; // the update that showed it counts already
        for (; street.popup(); ++frames) {
            if (frames > 200) street.fail("the popup stays");
            if (street.text("widgetAchievement.anim.txtName") != title) street.fail("the popup changes");
            street.run(1);
        }
        game.sound.stop(popupSound); // the smoke is faster than the sound: the next popup has to start it again
        if (frames != 152) // 151 * 33 = 4983 ms, 152 * 33 = 5016 ms
            street.fail("the popup went away in its frame " + std::to_string(frames));
        report += (count ? ", then " : "") + ("\"" + title) + "\" after " + std::to_string(waited) + " frames";
        ++count;
    }
    for (int i = 0; i < 200; ++i) {
        street.run(1);
        if (street.popup()) street.fail("a third popup comes");
    }
    // Menus::Achievement::SetAchievement 0x2e7d51 reads the icon of a category 3 to 12 from the help's table 0x47b1b8. The help's
    // own icon has those ten labels, the popup's has none of them: GotoFrame 0x3ec219 then leaves the icon as it is.
    auto& fx = street.fx();
    const auto icon = fx.fx.findTarget("widgetAchievement.anim.icon"), help = fx.fx.findTarget("widgetHelp.icon");
    const int before = fx.fx.currentFrame(icon), helpBefore = fx.fx.currentFrame(help);
    for (const char* label : {"controle", "getin", "carControlB", "carControlA", "Attack", "weapon", "repair", "Radio", "CB", "wanted"}) {
        if (fx.gotoFrame("widgetAchievement.anim.icon", label, false) || fx.fx.currentFrame(icon) != before)
            street.fail(std::string("the popup's icon has a frame ") + label);
        if (!fx.gotoFrame("widgetHelp.icon", label, false)) street.fail(std::string("the help's icon has no frame ") + label);
    }
    fx.gotoFrame("widgetHelp.icon", helpBefore, false);
    street.say("one kill completed two achievements: " + report + ", 5016 ms each, with the sound 0xd9");
}

void checkSessionAchievementsKept(const SessionInputSmoke& game)
{
    Achievements street(game);
    const auto quiet = [&](int frames) {
        for (int i = 0; i < frames; ++i) {
            if (street.popup() || street.state().hasNewCompletedAchievements()) street.fail("the popup comes again after Continue");
            street.run(1);
        }
    };
    if (!street.state().completed(tenKills) || !street.state().completed(hundredKills)) street.fail("the save lost an achievement");
    if (street.state().stat(1) != 100 || street.state().stat(2) != 10) street.fail("the save lost the kill");
    quiet(200);
    street.untilPlayable();
    street.player().damageDisabled = true;
    street.equip(3);
    street.shoot(*street.passerBy());
    quiet(60);
    street.say("after the quit and Continue both are kept, and neither the start nor kill " + std::to_string(street.state().stat(1)) +
               " shows a popup");
}
