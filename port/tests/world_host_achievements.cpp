// OG-188 (K13): RetailWorldAchievements and the AchievementManager counters of
// RetailAchievementState against original execution. world_host_achievements_oracle.inc is the
// original ARM AchievementManager (init, every record* entry point, resetNumMissionStat, reset)
// run under unicorn over a synthetic catalog (port/build/reviews/OG-188/tools/og188_oracle.py), once with
// GSLoading::isGameLoaded true and once false, plus a 20-stat boundary catalog whose last stat is
// recordRepair's setMaxStat(19). The sequences include zero and negative cash amounts. After every
// call the test compares every stat word, the completion bit of every achievement and the
// completed-achievement queue order, and for recordDeath the Character reads (isPlayer, isCop) in
// call order.
#include "filesystem.h"
#include "retail_achievements.h"
#include "world_host_achievements.h"

#include <cstdint>
#include <deque>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
#include "world_host_achievements_oracle.inc"

[[noreturn]] void fail(const std::string &message) { throw std::runtime_error(message); }

template <size_t R, size_t A>
RetailAchievements oracleCatalog(int32_t statCount, const RetailAchievementRule (&rules)[R],
                                 const std::vector<int32_t> (&achievements)[A])
{
    RetailAchievements catalog;
    catalog.rules.assign(std::begin(rules), std::end(rules));
    for (const auto &required : achievements) catalog.achievements.push_back({0, required, 0, 0});
    for (int32_t i = 0; i < statCount; ++i) catalog.stats.push_back({i, i % 4, 100 + i});
    // updateProgressStat 0x344f51 hard-codes 63 missions and 90 percent; these are the defaults.
    if (catalog.missionCount != 63 || catalog.missionPercent != 90) fail("Unexpected progress defaults.");
    return catalog;
}

class Subject final : public RetailAchievementDeathSubject {
  public:
    Subject(bool player, int32_t category, bool cop) : player(player), category(category), cop(cop) {}
    bool isPlayer() override { reads += reads.empty() ? "isPlayer" : " isPlayer"; return player; }
    // The +428 word is a plain load in the original; the oracle does not log it.
    int32_t category428() override { return category; }
    bool isCop() override { reads += reads.empty() ? "isCop" : " isCop"; return cop; }
    std::string reads;

  private:
    bool player;
    int32_t category;
    bool cop;
};

std::string run(RetailWorldAchievements &world, const OracleStep &step)
{
    auto &state = world.state();
    switch (step.op) {
    case Op_death: {
        Subject subject(step.a != 0, step.b, step.c != 0);
        world.recordDeath(subject);
        return subject.reads;
    }
    case Op_carRental: world.recordShopCarRental(step.a); break;
    case Op_shopWeapon: world.recordShopWeapon(step.a); break;
    case Op_ranOver: world.recordRanOverPed(); break;
    case Op_damage: world.recordDamage(step.a); break;
    case Op_onJump: world.recordOnJump(step.a); break;
    case Op_speed: world.recordVehicleSpeed(step.a); break;
    case Op_destroyed: world.recordDestroyedVehicle(); break;
    case Op_weapon: world.recordWeapon(step.a, step.b != 0); break;
    case Op_wanted: state.recordWantedLevel(step.a); break;
    case Op_delivery: state.recordDeliverySideMission(); break;
    case Op_ambulance: state.recordAmbulanceSideMission(); break;
    case Op_taxi: state.recordTaxiSideMission(); break;
    case Op_drift: state.recordDrift(step.a); break;
    case Op_badges: state.recordBadgesEscaped(step.a); break;
    case Op_arrests: state.recordNbArrests(); break;
    case Op_carStolen: state.recordCarStolen(step.a); break;
    case Op_armor: state.recordArmor(step.a); break;
    case Op_health: state.recordHealthPack(step.a); break;
    case Op_droppedCash: state.recordDroppedCash(step.a); break;
    case Op_resetNum: state.resetNumMissionStat(); break;
    case Op_missionEnded: state.recordMissionEnded(); break;
    case Op_endChapter: state.recordChapterEnd(); break;
    case Op_missionCash: state.recordMissionCash(step.a); break;
    case Op_cashSpent: state.recordCashSpent(step.a); break;
    case Op_km: state.recordKilometerDriven(); break;
    case Op_repair: state.recordRepair(step.a); break;
    case Op_jump: state.recordJump(step.a); break;
    case Op_reset: state.reset(); break;
    }
    return {};
}

template <size_t N>
void verifySequence(RetailAchievements catalog, const OracleStep (&steps)[N], bool gameLoaded, const char *name)
{
    const auto statCount = catalog.stats.size();
    RetailAchievementState state(std::move(catalog), gameLoaded);
    RetailWorldAchievements world(state);
    std::vector<size_t> queue;
    for (size_t index = 0; index < N; ++index) {
        const auto &step = steps[index];
        const auto where = std::string(name) + " step " + std::to_string(index);
        const auto reads = run(world, step);
        if (reads != step.tokens) fail(where + ": Character reads '" + reads + "', original '" + step.tokens + "'.");
        if (step.op == Op_reset) queue.clear();
        for (const auto id : state.takeNotifications()) queue.push_back(id);
        if (step.stats.size() != statCount) fail(where + ": the oracle step has the wrong stat count.");
        for (size_t stat = 0; stat < statCount; ++stat)
            if (state.stat(stat) != step.stats[stat])
                fail(where + ": stat " + std::to_string(stat) + " is " + std::to_string(state.stat(stat)) +
                     ", original " + std::to_string(step.stats[stat]) + ".");
        for (size_t id = 0; step.complete[id]; ++id)
            if (state.completed(id) != (step.complete[id] == '1'))
                fail(where + ": achievement " + std::to_string(id) + " completion differs from the original.");
        if (queue != step.order) fail(where + ": the completed-achievement queue differs from the original.");
    }
}

template <typename Call> void expectOutOfRange(size_t stats, const char *what, Call call)
{
    RetailAchievements small;
    small.stats.resize(stats);
    RetailAchievementState state(small);
    RetailWorldAchievements world(state);
    try {
        call(world, state);
    } catch (const std::out_of_range &) {
        return;
    }
    fail(std::string(what) + " outside the catalog did not throw.");
}

void verifyBoundaries()
{
    // A catalog without the counted stat throws instead of indexing past it (the original's
    // s_stats[id] is unchecked). incrementStat, setMaxStat and updateMaskStat each one ID past the
    // last stat.
    expectOutOfRange(20, "incrementStat(20)", [](RetailWorldAchievements &w, RetailAchievementState &) { w.recordRanOverPed(); });
    expectOutOfRange(16, "setMaxStat(16)", [](RetailWorldAchievements &, RetailAchievementState &s) { s.recordJump(5); });
    expectOutOfRange(18, "setMaxStat(18)", [](RetailWorldAchievements &w, RetailAchievementState &) { w.recordDamage(-5); });
    expectOutOfRange(41, "updateMaskStat(41)", [](RetailWorldAchievements &w, RetailAchievementState &) { w.recordOnJump(0); });
    expectOutOfRange(49, "incrementStat(49)", [](RetailWorldAchievements &, RetailAchievementState &s) { s.recordMissionEnded(); });
    expectOutOfRange(5, "resetNumMissionStat", [](RetailWorldAchievements &, RetailAchievementState &s) { s.resetNumMissionStat(); });
}

void verifyAssets(const std::filesystem::path &assets)
{
    // The retail constants asset must give the numbers updateProgressStat 0x344f51 hard-codes
    // (cmp r5, #0x3f; movs r3, #0x5a; the 63.0 double), or the native progress diverges.
    ResourceFileSystem files(assets);
    const auto catalog = readRetailAchievements(files);
    if (catalog.missionCount != 63 || catalog.missionPercent != 90)
        fail("Gameplay_pycst AchievementsCst differs from the original's 63 missions / 90 percent.");
    // Every stat ID the AchievementManager entry points name (0..49) exists in the retail catalog.
    if (catalog.stats.size() < 50) fail("The retail catalog has fewer than 50 stats.");
    std::cout << "Retail achievements: " << catalog.stats.size() << " stats, " << catalog.rules.size() << " rules, "
              << catalog.achievements.size() << " achievements.\n";
}
}

int main(int argc, char **argv)
{
    try {
        verifySequence(oracleCatalog(oracleStatCount, oracleRules, oracleAchievements), oracleStepsLoaded, true, "game loaded");
        verifySequence(oracleCatalog(oracleStatCount, oracleRules, oracleAchievements), oracleStepsMenu, false, "not loaded");
        verifySequence(oracleCatalog(boundaryStatCount, boundaryRules, boundaryAchievements), boundaryStepsMenu, false,
                       "boundary");
        verifyBoundaries();
        if (argc == 3 && std::string(argv[1]) == "--assets") verifyAssets(argv[2]);
        std::cout << "World host achievements match the original AchievementManager.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
