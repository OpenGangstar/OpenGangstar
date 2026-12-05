// OG-354: ScriptManager::draw 0x33fe71 and ScriptManager::getAvailableMissionScripts 0x33fc01 against the original
// bodies executed under Unicorn (retail_script_manager_draw_original.inc, port/build/reviews/OG-354/og354_oracle.py),
// plus the paint rasteriser's refusals.
#include "retail_script_manager_draw.h"
#include "retail_script_vm.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

struct Row {
    const char *section;
    const char *line;
};
const Row original[] = {
#include "retail_script_manager_draw_original.inc"
};

void require(bool condition, const std::string &message)
{
    if (!condition)
        throw std::runtime_error(message);
}

std::vector<std::string> expected(const std::string &section)
{
    std::vector<std::string> rows;
    for (const auto &row : original)
        if (section == row.section)
            rows.emplace_back(row.line);
    require(!rows.empty(), "no original rows for " + section);
    return rows;
}

void compare(const std::string &section, const std::vector<std::string> &actual)
{
    const auto want = expected(section);
    if (want == actual)
        return;
    std::string message = section + ": native trace differs from the original\n";
    for (std::size_t i = 0; i < std::max(want.size(), actual.size()); ++i)
        message += "  original: " + (i < want.size() ? want[i] : std::string("-")) +
                   "\n  native:   " + (i < actual.size() ? actual[i] : std::string("-")) + "\n";
    throw std::runtime_error(message);
}

struct DrawCase {
    const char *section;
    bool paused = false, cinematic = false;
    std::int32_t intro = -1, character = -1, fade = -999, name = -1;
    bool mission = false, skip = false, revive = false;
};

class RecordingHost final : public RetailScriptManagerDrawHost {
  public:
    explicit RecordingHost(const DrawCase &c) : c(c), fade(c.fade) {}
    std::vector<std::string> log;
    std::int32_t fade;

    bool paused() override { return c.paused; }
    std::array<std::int32_t, 2> screenDimensions() override {
        log.emplace_back("Application::GetScreenDimensions");
        return {1024, 768};
    }
    bool inCinematic() override {
        log.emplace_back("ScriptManager::isInCinematic");
        return c.cinematic;
    }
    void drawCinematicBars() override { log.emplace_back("AnimObject::Draw bars"); }
    std::int32_t introAnimation() override { return c.intro; }
    void drawIntroAnimation() override { log.emplace_back("AnimObject::Draw intro"); }
    std::int32_t characterAnimation() override { return c.character; }
    void setUnknown48Animation(std::int32_t id, std::int32_t flags) override {
        log.emplace_back("AnimObject::SetAnim unknown48 " + std::to_string(id) + " " + std::to_string(flags));
    }
    void drawUnknown48Animation() override { log.emplace_back("AnimObject::Draw unknown48"); }
    void drawCharacterAnimation() override { log.emplace_back("AnimObject::Draw character"); }
    std::int32_t fadeIntensity() override { return fade; }
    void setFadeIntensity(std::int32_t value) override { fade = value; }
    void drawFade() override { log.emplace_back("ScriptManager::drawFade " + std::to_string(fade)); }
    std::int32_t vehicleNameAnimation() override { return c.name; }
    void drawVehicleNameAnimation() override { log.emplace_back("AnimObject::Draw vehicleName"); }
    bool hasMission() override { return c.mission; }
    void drawMission() override { log.emplace_back("Mission::draw"); }
    bool skipButtonVisible() override {
        log.emplace_back("skipButton vt+0x14 isVisible");
        return c.skip;
    }
    void drawSkipButton() override { log.emplace_back("skipButton vt+0x3c draw2d"); }
    bool hasRevive() override { return c.revive; }
    void drawRevive() override { log.emplace_back("Revive::draw2d"); }

  private:
    const DrawCase &c;
};

void testDraw()
{
    std::vector<DrawCase> cases;
    auto add = [&](const char *section) -> DrawCase & {
        cases.push_back({});
        cases.back().section = section;
        return cases.back();
    };
    {
        auto &c = add("draw paused");
        c.paused = c.cinematic = c.mission = c.skip = c.revive = true;
        c.intro = 2, c.character = 1, c.fade = 300, c.name = 4;
    }
    add("draw idle");
    add("draw cinematic").cinematic = true;
    {
        auto &c = add("draw all");
        c.cinematic = c.mission = c.skip = c.revive = true;
        c.intro = 2, c.character = 1, c.fade = 128, c.name = 4;
    }
    add("draw fade high").fade = 300;
    add("draw fade low").fade = -5;
    add("draw fade 255").fade = 255;
    add("draw fade 0").fade = 0;
    add("draw fade -1000").fade = -1000;
    add("draw intro only").intro = 0;
    add("draw character only").character = 0;
    add("draw name only").name = 0;
    {
        auto &c = add("draw mission skip");
        c.mission = c.skip = true;
    }
    add("draw revive").revive = true;
    {
        auto &c = add("draw anim -2");
        c.intro = c.character = c.name = -2;
    }
    for (const auto &c : cases) {
        RecordingHost host(c);
        retailScriptManagerDraw(host);
        host.log.push_back("= s_fadeIntensity " + std::to_string(host.fade));
        compare(c.section, host.log);
    }
}

struct FakeScript {
    std::int32_t state, mission;
    std::optional<std::int32_t> opcode;
};

class FakeScripts {
  public:
    FakeScripts(std::vector<FakeScript> scripts, std::int32_t current) : scripts(std::move(scripts)), current(current) {
        for (const auto &s : this->scripts) {
            commands.emplace_back();
            if (s.opcode)
                commands.back().opcode = *s.opcode;
        }
    }
    std::vector<std::string> log;
    std::int32_t count() const { return static_cast<std::int32_t>(scripts.size()); }
    bool running(std::int32_t i) {
        log.push_back("Script::getState " + std::to_string(i));
        return scripts[std::size_t(i)].state == 2;
    }
    const RetailScriptCommand *peekCommand(std::int32_t i) {
        log.push_back("Script::peekCommand " + std::to_string(i) + " 0");
        return scripts[std::size_t(i)].opcode ? &commands[std::size_t(i)] : nullptr;
    }
    std::int32_t missionId(std::int32_t i) {
        log.push_back("Script::getMissionId " + std::to_string(i));
        return scripts[std::size_t(i)].mission;
    }
    std::int32_t currentMissionId() const { return current; }

  private:
    std::vector<FakeScript> scripts;
    std::vector<RetailScriptCommand> commands;
    std::int32_t current;
};

void runAvailable(const char *section, std::vector<FakeScript> table, std::int32_t current, std::size_t preset)
{
    FakeScripts scripts(std::move(table), current);
    std::vector<std::uint32_t> output(preset, 0xdead0000u);
    const auto result = retailAvailableMissionScriptLoop(scripts, output);
    std::string vector;
    for (const auto v : output)
        vector += (vector.empty() ? "" : " ") + (v >= 0xdead0000u ? std::string("pre") : std::to_string(v));
    scripts.log.push_back("= result " + std::to_string(result) + " vector " + (vector.empty() ? "-" : vector));
    compare(section, scripts.log);
}

void testAvailable()
{
    runAvailable("available empty", {}, 3, 0);
    runAvailable("available mixed",
                 {{2, 5, 64}, {2, 3, 64}, {0, 7, 64}, {2, -1, 64}, {2, 8, 4}, {2, 9, std::nullopt}, {3, 6, 64},
                  {2, 10, 64}},
                 3, 0);
    runAvailable("available preset", {{2, 5, 64}, {2, 6, 64}}, -1, 2);

    // The Script VM overload: no running script never reaches the Mission; a NULL Mission on the read path throws.
    std::vector<std::vector<RetailScriptCommand>> program(1);
    RetailScriptCommand start;
    start.opcode = 65;
    start.integers[1] = 4;
    program[0].push_back(start);
    RetailScriptVm vm(std::move(program));
    std::vector<std::uint32_t> out;
    require(retailGetAvailableMissionScripts(vm, nullptr, out) == 0 && out.empty(),
            "a locked script is not available");
}

void testPaintRefusals()
{
    RetailSprite sprite;
    Image atlas, frame;
    const std::optional<std::int32_t> ortho = 0;
    RetailHudCommand command;
    command.op = RetailHudCommand::Op::resetWorldTransform;
    bool threw = false;
    try {
        retailPaintSpriteCommand(sprite, atlas, command, ortho, frame, "test caller");
    } catch (const std::logic_error &e) {
        threw = std::string(e.what()).find("test caller") != std::string::npos;
    }
    require(threw, "a setTransform command is refused naming the caller");
    command.op = RetailHudCommand::Op::paintFrame;
    command.tinted = true;
    threw = false;
    try {
        retailPaintSpriteCommand(sprite, atlas, command, ortho, frame, "test caller");
    } catch (const std::logic_error &e) {
        threw = std::string(e.what()).find("s_global_color") != std::string::npos;
    }
    require(threw, "a tinted paint is refused");
}

} // namespace

int main()
{
    try {
        testDraw();
        testAvailable();
        testPaintRefusals();
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
    std::cout << "retail_script_manager_draw: " << (sizeof(original) / sizeof(original[0])) << " original rows match\n";
    return 0;
}
