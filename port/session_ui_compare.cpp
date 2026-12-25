#include "session_ui_compare.h"

#include "session_ui_reference.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

SessionUiCompare::SessionUiCompare()
{
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, "OPENGANGSTAR_UI_COMPARE") != 0 || !value) return;
    const std::string text = value;
    std::free(value);
    if (text.empty() || text.size() > 6 || text.find_first_not_of("0123456789") != std::string::npos || std::stoul(text) == 0)
        throw std::invalid_argument("OPENGANGSTAR_UI_COMPARE must be a positive number of frames, not \"" + text + "\".");
    every = std::stoul(text);
}

void SessionUiCompare::frame(const SessionUiRenderer& renderer, const SessionUiDraws& draws,
                             const std::function<void(const Image&, const std::string&)>& dump)
{
    if (renderer.snapshots() != draws.layers().size() + 1)
        throw std::logic_error("SessionUiCompare: the device handed over other pictures than the list has layers.");
    std::string wrong;
    auto before = renderer.snapshot(0);
    for (std::size_t i = 0; i < draws.layers().size(); ++i) {
        const auto first = draws.layers()[i].firstOp, last = draws.layerEnd(i);
        if (first == last) continue;
        auto after = renderer.snapshot(i + 1);
        const auto found = sessionUiCheck(draws, first, last, before, after);
        const std::string name = draws.layers()[i].name;
        auto& layer = layers[name];
        ++layer.frames;
        layer.changed += found.changed;
        layer.one += found.one;
        layer.two += found.two;
        layer.more += found.more;
        layer.undecided += found.undecided;
        layer.otherSide += found.otherSide;
        layer.most = std::max(layer.most, found.most);
        if (found.changed > layer.largest || found.wrong) {
            layer.largest = std::max(layer.largest, found.changed);
            auto difference = after;
            for (std::size_t at = 0; at < difference.bgra.size(); ++at) {
                std::uint32_t steps = 0xff000000u;
                for (unsigned shift = 0; shift < 24; shift += 8)
                    steps |= std::uint32_t(std::min(255, 64 * std::abs(int((found.reference.bgra[at] >> shift) & 255) -
                                                                       int((after.bgra[at] >> shift) & 255)))) << shift;
                difference.bgra[at] = steps;
            }
            dump(before, name + "_below");
            dump(after, name + "_device");
            dump(found.reference, name + "_reference");
            dump(difference, name + "_difference_x64");
        }
        if (found.wrong && wrong.empty())
            wrong = "The 2D layer \"" + name + "\" differs from the CPU reference in " + std::to_string(found.wrong) +
                    " pixels, by up to " + std::to_string(found.wrongBy) + " steps of 255, first at " +
                    std::to_string(found.wrongAt % after.width) + "," + std::to_string(found.wrongAt / after.width) +
                    ", in frame " + std::to_string(frames) + ".";
        before = std::move(after);
    }
    if (!wrong.empty()) throw std::runtime_error(wrong);
}

void SessionUiCompare::report() const
{
    for (const auto& [name, layer] : layers)
        std::cout << "2D layer \"" << name << "\" against the CPU reference in " << layer.frames << " frames: " << layer.changed
                  << " pixels drawn, " << layer.one << " off by 1 step, " << layer.two << " by 2, " << layer.more
                  << " by more, at most " << layer.most << "; " << layer.undecided << " undecided, " << layer.otherSide
                  << " of them on the other side.\n";
}
