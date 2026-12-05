#pragma once
// OG-141b: the Application services a whole RetailHud reaches in the unicorn HUD oracles
// (og189_oracle.py / og123 composite and session rigs, og141b_oracle.py), scripted the same way:
// - TouchScreenBase (Application +0x2c) region reads return -1 (no touch), as the oracle's
//   TouchScreen vobj does, so AnimatedButton::update 0x327034 / VirtualButton::update stay idle;
// - SoundManager +0x38 flags 0 and +0x34 station 0 (Radio::show 0x32a661);
// - StringManager::formatAmount 0x34b3c5 (Application +0x44), reached from Cash::drawCash 0x327a71
//   with html false / currency true, formats "$%d" as the oracle's hook does.
// Every other call is not part of those rigs and throws, naming the original call.
#include "retail_hud.h"

#include <array>
#include <stdexcept>
#include <string>
#include <vector>

struct RetailHudOracleInput : RetailHudInput {
    [[noreturn]] static void unreached(const char* call) { throw std::logic_error(std::string(call) + " is not scripted"); }
    int32_t touchInitiatedIn(const std::array<float, 4>&) override { return -1; }
    int32_t touchIn(const std::array<float, 4>&) override { return -1; }
    int32_t swipeDirection(int32_t) override { unreached("getSwipeDirection"); }
    void clearTouchPoint(int32_t) override { unreached("clearTouchPoint"); }
    void raiseVirtualButton(int32_t, int32_t) override { unreached("EventManager::raise"); }
    uint32_t soundFlags() override { return 0; }
    int32_t radioStation() override { return 0; }
    void lastRadioStation() override { unreached("lastRadioStation"); }
    void nextRadioStation() override { unreached("nextRadioStation"); }
    std::string formatAmount(int32_t amount, bool html, bool currency) override
    {
        if (html || !currency) unreached("StringManager::formatAmount(html, !currency)");
        return "$" + std::to_string(amount);
    }
    std::vector<int32_t> touchIds() override { unreached("getTouchIDList"); }
};
