#pragma once

// OG-219: the test RetailWantedHost of a RetailWantedState driven without a world (it replaces the
// RetailWantedState::NativeHost fallback the production header no longer carries). It answers as a
// world without a ScriptManager tutorial, cinematic or PlayerTest context: cinematic false, tutorials
// not armed, context 0, and records the raised events, the WantedMeter +76/+80 words and the
// achievement / printf calls.
#include "retail_wanted.h"

#include <cstdint>
#include <stdexcept>
#include <vector>

struct RetailWantedTestHost final : RetailWantedHost {
    std::vector<int32_t> raised;    // EvWantedLevelChanged/EvWantedEscaped ids, in order
    std::vector<int32_t> attached, detached;
    uint32_t meterLevel = 0;        // WantedMeter +76
    uint32_t meterTimer = 0;        // WantedMeter +80
    std::vector<int32_t> recordedLevels;
    int32_t badgesEscaped = 0;
    std::vector<int32_t> copMessages;
    void raise(int32_t id) override { raised.push_back(id); }
    void attach(int32_t id) override { attached.push_back(id); }
    void detach(int32_t id) override { detached.push_back(id); }
    void meterSetWantedLevel(uint32_t value) override { if (value <= 5) meterLevel = value; }
    void meterResetTimer() override { meterTimer = 0; }
    void meterSetTimer(uint32_t value) override { meterTimer = value; }
    bool inCinematic() override { return false; }
    bool scriptTutorialsArmed() override { return false; }
    // _processWantedLevel shows the tutorial only while ScriptManager +78 is set (never here).
    void showWantedTutorial(int32_t, int32_t) override
    {
        throw std::logic_error("WantedLevelManager tutorial with ScriptManager +78 clear");
    }
    int32_t playerContextWord() override { return 0; }
    void recordWantedLevel(int32_t level) override { recordedLevels.push_back(level); }
    void recordBadgesEscaped(int32_t count) override { badgesEscaped += count; }
    void copCountMessage(int32_t kind, int32_t) override { copMessages.push_back(kind); }
};
