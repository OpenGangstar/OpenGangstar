#include "menu_navigation.h"

#include "menu_runtime_fx.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
// Win32 virtual-key codes; gamepad button bit n is key padBase + n; the left stick's directions follow.
constexpr uint32_t keyEnter = 0x0d, keySpace = 0x20, keyPageUp = 0x21, keyPageDown = 0x22, keyLeft = 0x25, keyUp = 0x26,
                   keyRight = 0x27, keyDown = 0x28, keyNumPlus = 0x6b, keyNumMinus = 0x6d, keyPlus = 0xbb, keyMinus = 0xbd;
constexpr uint32_t padBase = 256, padUp = padBase, padDown = padBase + 1, padLeft = padBase + 2, padRight = padBase + 3,
                   padLeftShoulder = padBase + 8, padRightShoulder = padBase + 9, padA = padBase + 12;
constexpr uint32_t stickUp = padBase + 16, stickDown = stickUp + 1, stickLeft = stickUp + 2, stickRight = stickUp + 3;

bool isScroller(const std::string& name) { return name == "btnScroll" || name == "btnTexts"; }
std::string parentPath(const std::string& path)
{
    const auto dot = path.rfind('.');
    return dot == std::string::npos ? std::string() : path.substr(0, dot);
}
} // namespace

// ---------------------------------------------------------------- keys

std::optional<MenuKeyNavigation::Action> MenuKeyNavigation::actionOf(uint32_t key)
{
    switch (key) {
    case keyUp: case padUp: case stickUp: return up;
    case keyDown: case padDown: case stickDown: return down;
    case keyLeft: case padLeft: case stickLeft: return left;
    case keyRight: case padRight: case stickRight: return right;
    case keyEnter: case keySpace: case padA: return accept;
    case keyPageUp: case padLeftShoulder: return previousPage;
    case keyPageDown: case padRightShoulder: return nextPage;
    default: return std::nullopt;
    }
}

void MenuKeyNavigation::press(uint32_t key, bool isDown)
{
    if (keys.at(key) == isDown) return; // the keyboard's own repeat: the repeat of a direction is step's
    keys[key] = isDown;
    const auto action = actionOf(key);
    if (!action) return;
    auto& state = actions[*action];
    if (isDown) {
        state.edges = std::min(state.edges + 1, 2);
        state.stale = false;
        state.ms = 0;
    }
    state.now = false;
    for (uint32_t other = 0; other < keys.size(); ++other)
        if (keys[other] && actionOf(other) == action) state.now = true;
    if (!state.now) state.stale = false;
}

void MenuKeyNavigation::key(uint32_t virtualKey, bool isDown)
{
    if (virtualKey < padBase) press(virtualKey, isDown);
}

void MenuKeyNavigation::gamepad(const Gamepad& state)
{
    pad = state;
    for (uint32_t bit = 0; bit < 16; ++bit) press(padBase + bit, (state.buttons >> bit & 1) != 0);
    // One direction at a time, and a gap between on and off, so that a stick near the limit does not repeat presses.
    const auto stick = [&](uint32_t key, float along, float across) {
        press(key, along > (keys.at(key) ? 0.35f : 0.5f) && along >= std::fabs(across));
    };
    stick(stickUp, state.leftY, state.leftX);
    stick(stickDown, -state.leftY, state.leftX);
    stick(stickLeft, -state.leftX, state.leftY);
    stick(stickRight, state.leftX, state.leftY);
}

void MenuKeyNavigation::releaseAll()
{
    keys = {};
    pad = {};
    actions = {};
    backWaits = 0;
}

// What was pressed for the last menu is not for this one, and a key that is still down does not repeat into it.
void MenuKeyNavigation::forgetPresses()
{
    for (auto& action : actions) {
        action.edges = 0;
        action.ms = 0;
        action.stale = action.now;
    }
    dragStale = true;
}

int MenuKeyNavigation::take(Action action)
{
    auto& state = actions[action];
    if (!state.edges) return 0;
    --state.edges;
    return 1;
}

// ---------------------------------------------------------------- the buttons on the screen

// The way back of RenderFX::UpdateCursor 0x3ef511's mapping of a touch to the movie.
std::array<float, 2> MenuKeyNavigation::toScreen(float twipsX, float twipsY) const
{
    const auto g = menu.fx.geometry();
    return {float(g.viewportX) + twipsX / (g.frameXMax - g.frameXMin) * float(g.viewportWidth),
            float(g.viewportY) + twipsY / (g.frameYMax - g.frameYMin) * float(g.viewportHeight)};
}

// What a finger at this point reaches (UpdateCursor's hit test under input behaviour 4, the whole movie).
RetailFxRef MenuKeyNavigation::characterAt(float x, float y) const
{
    const auto g = menu.fx.geometry();
    return menu.fx.topmostEntity(menu.fx.rootMovie(),
                                 (x - float(g.viewportX)) / float(g.viewportWidth) * (g.frameXMax - g.frameXMin),
                                 (y - float(g.viewportY)) / float(g.viewportHeight) * (g.frameYMax - g.frameYMin));
}

std::vector<MenuKeyNavigation::Button> MenuKeyNavigation::buttons(bool scrollers) const
{
    std::vector<Button> all;
    if (!menu.getCurrentState()) return all;
    const auto g = menu.fx.geometry();
    const float screenLeft = float(g.viewportX), screenTop = float(g.viewportY);
    const float screenRight = screenLeft + float(g.viewportWidth) - 1, screenBottom = screenTop + float(g.viewportHeight) - 1;
    for (const auto character : menu.fx.findCharacters(menu.fx.rootMovie(), "btn", 0)) {
        const auto name = menu.fx.name(character);
        if (name.rfind("btn", 0) != 0 || isScroller(name) != scrollers) continue;
        if (!menu.fx.isSprite(character) || !menu.renderFX.canHandleMouseEvent(character)) continue;
        bool shownToPlayer = true, owned = false;
        for (auto at = character; at && shownToPlayer; at = menu.host.parent(at)) {
            shownToPlayer = menu.host.visible(at);
            for (const auto& widget : menu.widgets)
                if (widget && widget->character == at && widget->isVisible() && widget->isEnabled()) owned = true;
        }
        const auto parent = menu.host.parent(character);
        if (!shownToPlayer || !owned || !parent) continue;

        const auto bound = menu.fx.bound(character); // in the parent's space
        const auto world = menu.fx.worldMatrix(parent);
        Button button;
        button.character = character;
        button.area = {1e9f, 1e9f, -1e9f, -1e9f};
        for (const float x : {bound.xMin, bound.xMax})
            for (const float y : {bound.yMin, bound.yMax}) {
                const auto twips = retailFxTransform(world, x, y);
                const auto at = toScreen(twips[0], twips[1]);
                button.area = {std::min(button.area[0], at[0]), std::min(button.area[1], at[1]),
                               std::max(button.area[2], at[0]), std::max(button.area[3], at[1])};
            }
        // The middle, or else the point nearest to it where a finger reaches this button and nothing above it.
        const float l = std::max(button.area[0], screenLeft), t = std::max(button.area[1], screenTop);
        const float r = std::min(button.area[2], screenRight), b = std::min(button.area[3], screenBottom);
        if (l > r || t > b) continue;
        float best = 1e9f;
        for (const float u : {0.5f, 0.35f, 0.65f, 0.2f, 0.8f, 0.08f, 0.92f})
            for (const float v : {0.5f, 0.35f, 0.65f, 0.2f, 0.8f, 0.08f, 0.92f}) {
                const float away = std::hypot(u - 0.5f, v - 0.5f);
                if (away >= best) continue;
                const auto x = int16_t(l + u * (r - l)), y = int16_t(t + v * (b - t));
                if (characterAt(x, y) != character) continue;
                best = away;
                button.x = x;
                button.y = y;
            }
        if (best > 1) continue;
        button.path = menu.characterPath(character);
        all.push_back(std::move(button));
    }
    return all;
}

// Widgets::IGMenu +0x44: the button of the page that is up; -1 for the map, which is none of them.
int32_t MenuKeyNavigation::activePage() const
{
    for (const auto& widget : menu.widgets)
        if (widget && widget->isVisible() && std::strcmp(widget->kind.className, "Widgets::IGMenu") == 0)
            if (const int32_t button = widget->word(0x44); button >= 0 && button < 4) return button;
    return -1;
}

const MenuKeyNavigation::Button* MenuKeyNavigation::current(const std::vector<Button>& all) const
{
    for (const auto& button : all)
        if (button.path == wanted) return &button;
    return nullptr;
}

// A question starts on No: a press too many must not buy, quit or start anything. The main menu starts on Continue, or on
// New Game without a save, any other menu at its top left.
const MenuKeyNavigation::Button* MenuKeyNavigation::startButton(const std::vector<Button>& all) const
{
    for (const char* name : {"btnNo", "btnMain0", "btnMain1"})
        for (const auto& button : all)
            if (button.name() == name) return &button;
    const Button* first = nullptr;
    for (const auto& button : all) {
        if (!first || (first->name() == "btnBack" && button.name() != "btnBack") ||
            (button.name() != "btnBack" && button.y + button.x / 8 < first->y + first->x / 8))
            first = &button;
    }
    return first;
}

// The button that RenderFX::UpdateInput 0x3efced's rule finds, among those that lie past this one's edge if there are any:
// a neighbour whose middle is a pixel higher is beside this button and not above it.
const MenuKeyNavigation::Button* MenuKeyNavigation::neighbour(const std::vector<Button>& all, const Button& from,
                                                              Action direction)
{
    const int32_t flags = direction == up ? 1 : direction == down ? 2 : direction == left ? 4 : 8;
    const auto middle = [](const Button& b) {
        return std::array<float, 2>{(b.area[0] + b.area[2]) / 2, (b.area[1] + b.area[3]) / 2};
    };
    const auto here = middle(from);
    for (const bool strict : {true, false}) {
        std::vector<const Button*> candidates;
        std::vector<std::array<float, 2>> places;
        for (const auto& button : all) {
            if (button.path == from.path) continue;
            const auto at = middle(button);
            const bool past = direction == up ? at[1] < from.area[1] : direction == down ? at[1] > from.area[3]
                            : direction == left ? at[0] < from.area[0] : at[0] > from.area[2];
            if (strict && !past) continue;
            candidates.push_back(&button);
            places.push_back(at);
        }
        const auto nearest = retailFxNearest(here[0], here[1], flags, places)[size_t(direction)];
        if (nearest >= 0) return candidates[size_t(nearest)];
    }
    return nullptr;
}

// The other arrow of a row "< value >": left and right turn the value from either of its arrows.
const MenuKeyNavigation::Button* MenuKeyNavigation::sibling(const std::vector<Button>& all, const Button& from,
                                                            Action direction)
{
    const auto name = from.name();
    const char* other = nullptr;
    if (name == "btnLeft" || name == "btnRight") other = direction == left ? "btnLeft" : "btnRight";
    else if (name == "btnArrowLeft" || name == "btnArrowRight") other = direction == left ? "btnArrowLeft" : "btnArrowRight";
    if (!other) return nullptr;
    for (const auto& button : all)
        if (button.name() == other && parentPath(button.path) == parentPath(from.path)) return &button;
    return nullptr;
}

// ---------------------------------------------------------------- the focus picture

void MenuKeyNavigation::show(const Button& button)
{
    const bool moved = area != button.area || shown != button.path;
    area = button.area;
    wanted = shown = button.path;
    if (moved) {
        // A character's bounds also hold its unseen parts.
        constexpr int grid = 24;
        touchArea = {1e9f, 1e9f, -1e9f, -1e9f};
        const float stepX = (area[2] - area[0]) / grid, stepY = (area[3] - area[1]) / grid;
        for (int row = 0; row < grid; ++row)
            for (int column = 0; column < grid; ++column) {
                const float x = area[0] + stepX * float(column), y = area[1] + stepY * float(row);
                if (characterAt(x + stepX / 2, y + stepY / 2) != button.character) continue;
                touchArea = {std::min(touchArea[0], x), std::min(touchArea[1], y), std::max(touchArea[2], x + stepX),
                             std::max(touchArea[3], y + stepY)};
            }
        if (touchArea[0] > touchArea[2]) touchArea = area;
    }
    const RetailFxRef focus = menu.renderFX.controllers[0].focus;
    if (focus == button.character && !replay) return;
    replay = false;
    // MenuManager::clearFocus 0x2e44ed and not SetFocus alone: a volume slider takes any other loss of the focus for the
    // end of a drag.
    retailMenuClearFocus(menu);
    const int32_t without = menu.fx.currentFrame(button.character);
    menu.renderFX.setFocus(button.character, 0);
    // Yes and No also get a frame: their pictures swap colours, which does not say which of the two is in focus.
    framed = menu.fx.currentFrame(button.character) == without || button.name() == "btnYes" || button.name() == "btnNo";
    marked = menu.renderFX.controllers[0].focus;
}

void MenuKeyNavigation::hide()
{
    if (marked && menu.renderFX.controllers[0].focus == marked) retailMenuClearFocus(menu);
    marked = nullptr;
    shown.clear();
    replay = false;
}

// ---------------------------------------------------------------- the fingers

void MenuKeyNavigation::startTap(const Button& button, std::vector<Finger>& out)
{
    tap = Tap{button.x, button.y, std::nullopt, 0};
    out.push_back({Finger::down, 0, tap->x, tap->y});
}

// One step of 10 % on Widgets::Volumes::OnEvent 0x2eff19's slider, whose value is the finger's place on it plus 0.05.
bool MenuKeyNavigation::slide(const Button& slider, Action direction, std::vector<Finger>& out)
{
    auto& host = menu.manager.renderFx();
    const float now = slider.path.find("barSFX") != std::string::npos ? host.sfxVolume() : host.musicVolume();
    const int tenth = int(now * 10 + 0.001f);
    const int next = direction == right ? tenth + 1 : now * 10 > float(tenth) + 0.2f ? tenth : tenth - 1;
    if (next < 0 || (direction == right && now >= 0.999f)) return false;
    const auto bound = menu.fx.bound(slider.character);
    const auto world = menu.fx.worldMatrix(slider.character);
    const auto place = retailFxTransform(world, (float(next) / 10 - 0.05f) * (bound.xMax - bound.xMin), 0);
    // Rounded away from the step below it, or outside the slider's end for 0 and 100 %.
    float x = next == 0 ? std::floor(toScreen(place[0], 0)[0]) - 1 : std::ceil(toScreen(place[0], 0)[0] + 0.01f);
    x = std::max(x, 0.f);
    // The finger lands on the slider and goes to a place beside it.
    float landing = x;
    const float step = x < float(slider.x) ? 1.f : -1.f;
    while (landing != float(slider.x) && characterAt(landing, slider.y) != slider.character) landing += step;
    tap = Tap{int16_t(landing), slider.y, std::nullopt, 0};
    if (landing != x) tap->to = {int16_t(x), slider.y};
    out.push_back({Finger::down, 0, tap->x, tap->y});
    return true;
}

// Down for one MenuManager::update, or for three when the finger moves.
bool MenuKeyNavigation::stepTap(bool cancel, std::vector<Finger>& out)
{
    if (!tap) return false;
    ++tap->frames;
    const auto at = tap->to.value_or(std::array<int16_t, 2>{tap->x, tap->y});
    if (tap->to && tap->frames == 1 && !cancel) out.push_back({Finger::move, 0, at[0], at[1]});
    if (!cancel && tap->frames < (tap->to ? 3 : 1)) return true;
    out.push_back({Finger::up, 0, at[0], at[1]});
    tap.reset();
    replay = true;
    return true;
}

// A finger may land, pass and lift here without a button taking it.
bool MenuKeyNavigation::freeAt(float x, float y, RetailFxRef scroller) const
{
    const auto g = menu.fx.geometry();
    if (x < float(g.viewportX) + 2 || y < float(g.viewportY) + 2 || x > float(g.viewportX + g.viewportWidth) - 3 ||
        y > float(g.viewportY + g.viewportHeight) - 3)
        return false;
    return characterAt(x, y) == scroller;
}

void MenuKeyNavigation::liftDrag(std::vector<Finger>& out)
{
    for (int id = 0; id < drag->fingers; ++id) {
        const float side = drag->fingers == 2 ? (id ? 0.5f : -0.5f) * drag->spread : 0;
        out.push_back({Finger::up, id, int16_t(drag->at[0]), int16_t(drag->at[1] + side)});
    }
    drag.reset();
    replay = true;
}

std::array<float, 3> MenuKeyNavigation::dragKeys() const
{
    const auto axis = [&](uint32_t plus, uint32_t minus) { return float(held(plus)) - float(held(minus)); };
    return {std::clamp(axis('D', 'A') + pad.rightX, -1.f, 1.f), std::clamp(axis('S', 'W') - pad.rightY, -1.f, 1.f),
            std::clamp(axis(keyPlus, keyMinus) + axis(keyNumPlus, keyNumMinus) + pad.rightTrigger - pad.leftTrigger, -1.f, 1.f)};
}

// Moves the map (RetailMenuMapView: one finger scrolls it, two zoom it) or a list, as fingers do: they land on a place
// without a button, go as far as there is none, lift and land again.
bool MenuKeyNavigation::stepDrag(const Frame& frame, bool cancel, std::vector<Finger>& out)
{
    float x = 0, y = 0, zoom = 0;
    const auto* state = menu.getCurrentState();
    const bool map = !cancel && !frame.scrollOnly && state && state->name == "Map";
    if (!cancel && frame.scrollOnly) {
        y = std::clamp(float(held(keyPageDown)) - float(held(keyPageUp)) + float(held(padDown)) - float(held(padUp)), -1.f, 1.f);
    } else if (!cancel) {
        const auto way = dragKeys();
        if (way == std::array<float, 3>{}) dragStale = false;
        if (!dragStale) x = way[0], y = way[1], zoom = way[2];
    }
    if (!map) x = zoom = 0;
    const int fingers = zoom != 0 ? 2 : x != 0 || y != 0 ? 1 : 0;
    if (drag && drag->fingers != fingers) {
        liftDrag(out);
        return true;
    }
    if (!fingers) return false;

    const auto g = menu.fx.geometry();
    const float height = float(g.viewportHeight);
    const float stepLength = std::clamp(float(frame.elapsedMs), 1.f, 100.f) / 1000 * height * 0.8f;
    // The fingers move against the view, and apart to come closer.
    const float moveX = -x * stepLength, moveY = -y * stepLength, spread = zoom * stepLength * 0.6f;
    const auto fits = [&](float atX, float atY, float gap, RetailFxRef scroller) {
        if (fingers == 1) return freeAt(atX, atY, scroller);
        return gap >= 16 && freeAt(atX, atY - gap / 2, nullptr) && freeAt(atX, atY + gap / 2, nullptr);
    };

    if (drag) {
        const float nextX = drag->at[0] + moveX, nextY = drag->at[1] + moveY, nextSpread = drag->spread + spread;
        if (!fits(nextX, nextY, nextSpread, drag->scroller)) {
            liftDrag(out);
            return true;
        }
        drag->at = {nextX, nextY};
        drag->spread = nextSpread;
        for (int id = 0; id < fingers; ++id) {
            const float side = fingers == 2 ? (id ? 0.5f : -0.5f) * drag->spread : 0;
            out.push_back({Finger::move, id, int16_t(nextX), int16_t(nextY + side)});
        }
        return true;
    }

    // Lands where the way is longest.
    std::array<float, 4> area{float(g.viewportX + g.viewportWidth) - height, float(g.viewportY),
                              float(g.viewportX + g.viewportWidth), float(g.viewportY) + height};
    RetailFxRef scroller = nullptr;
    if (!map) {
        const auto lists = buttons(true);
        if (lists.empty()) return false;
        area = lists.front().area;
        scroller = lists.front().character;
    }
    constexpr int grid = 9, farthest = 24;
    int best = 1; // a way of one step moves nothing
    Drag start;
    for (int row = 0; row < grid; ++row)
        for (int column = 0; column < grid; ++column) {
            const float atX = area[0] + (float(column) + 0.5f) / grid * (area[2] - area[0]);
            const float atY = area[1] + (float(row) + 0.5f) / grid * (area[3] - area[1]);
            const float gap = fingers == 1 ? 0 : zoom > 0 ? 20.f : height * 0.6f;
            int way = 0;
            while (way < farthest && fits(atX + moveX * float(way), atY + moveY * float(way), gap + spread * float(way), scroller))
                ++way;
            if (way <= best) continue;
            best = way;
            start = {fingers, {atX, atY}, gap, scroller};
        }
    if (best <= 1) return false;
    drag = start;
    for (int id = 0; id < fingers; ++id) {
        const float side = fingers == 2 ? (id ? 0.5f : -0.5f) * drag->spread : 0;
        out.push_back({Finger::down, id, int16_t(drag->at[0]), int16_t(drag->at[1] + side)});
    }
    return true;
}

// ---------------------------------------------------------------- one frame

bool MenuKeyNavigation::takesBack() const
{
    const auto* state = menu.getCurrentState();
    return state && (state->kind.modal || state->name == "InGameCarRental");
}

void MenuKeyNavigation::back()
{
    backWaits = backPatience;
    backFor = menu.getCurrentState();
}

std::vector<MenuKeyNavigation::Finger> MenuKeyNavigation::step(const Frame& frame)
{
    std::vector<Finger> out;
    const auto* const state = menu.getCurrentState();
    if (state != top || menu.depth() != depth) {
        forgetPresses();
        if (backFor != state) backWaits = 0;
        if (top) chosen[top] = wanted;
        if (menu.depth() < depth) wanted = state ? chosen[state] : std::string();
        else if (menu.depth() > depth) wanted.clear(); // a page change keeps the place on the page buttons
        top = state;
        depth = menu.depth();
        if (!state) chosen.clear();
    }

    const bool cancel = !state || !frame.active || frame.pointer;
    if (cancel) {
        stepTap(true, out);
        // A caption's text scrolls while the game keeps its keys.
        const bool scroll = state && frame.scrollOnly && !frame.pointer && !frame.wait;
        if (scroll || drag) stepDrag(frame, !scroll, out);
        hide();
        visible = false;
        backWaits = 0;
        forgetPresses();
        return out;
    }
    if (stepTap(false, out)) return out;

    bool used = false;
    for (size_t i = 0; i < actionCount; ++i) used = used || actions[i].edges > 0;
    const bool panning = stepDrag(frame, frame.wait, out);
    if (panning || frame.wait || (!visible && !used && !backWaits)) return out;

    // Keys wait for the end of the last press's animation, as in RenderFX::UpdateInput 0x3efced.
    if (menu.renderFX.controllers[0].pressed) return out;
    const auto all = buttons();
    const auto* focused = current(all);
    if (backWaits) {
        for (const char* name : {"btnNo", "btnBack", "btnClose", "btnOk"})
            for (const auto& button : all)
                if (button.name() == name) {
                    backWaits = 0;
                    startTap(button, out);
                    return out;
                }
        --backWaits;
    }
    if (all.empty()) {
        // The menu slides in or out, or has no button now.
        shown.clear();
        return out;
    }
    if (!focused) {
        const bool lost = visible && !wanted.empty();
        focused = startButton(all);
        if (lost && focused->name() != "btnNo")
            for (const auto& button : all) {
                const auto away = [&](const Button& b) {
                    return std::hypot(b.area[0] + b.area[2] - area[0] - area[2], b.area[1] + b.area[3] - area[1] - area[3]);
                };
                if (away(button) < away(*focused)) focused = &button;
            }
        // The player has not seen this button in focus yet, so a press waits for the next one.
        take(accept);
    }
    if (!visible) {
        // The first key only shows where the focus is, except for a page key.
        for (const auto action : {up, down, left, right, accept}) actions[action].edges = 0;
        for (const auto action : {up, down, left, right}) actions[action].stale = actions[action].now;
        visible = true;
    }

    for (const auto page : {previousPage, nextPage}) {
        if (!take(page)) continue;
        // The next page button after the one of the page that is up. The map has no such page: its first button opens the
        // services, and its last one is the quit question, which no page key asks. Nor is the fifth button a page (Twitter).
        const int32_t active = activePage();
        if (active < 0 && page == previousPage) continue;
        const Button* target = nullptr;
        for (int32_t way = 1; way < 4 && !target; ++way) {
            const int32_t index = active < 0 ? way - 1 : (active + (page == nextPage ? way : 4 - way)) % 4;
            for (const auto& button : all)
                if (button.name() == "btnMenu" + std::to_string(index)) target = &button;
        }
        if (!target) continue;
        show(*target);
        startTap(*target, out);
        return out;
    }

    for (const auto direction : {up, down, left, right}) {
        auto& state4 = actions[direction];
        bool go = take(direction) != 0;
        if (!go && state4.now && !state4.stale) {
            state4.ms += frame.elapsedMs;
            if (state4.ms >= repeatDelayMs + repeatMs) {
                state4.ms -= repeatMs;
                go = true;
            }
        }
        if (!go) continue;
        if (direction == left || direction == right) {
            if (focused->name() == "btnVolume") { // at its end too, where a held key must not run on to another button
                const bool moves = slide(*focused, direction, out);
                show(*focused);
                if (moves) return out;
                continue;
            }
            if (const auto* arrow = sibling(all, *focused, direction)) {
                show(*arrow);
                startTap(*arrow, out);
                return out;
            }
        }
        if (const auto* next = neighbour(all, *focused, direction)) focused = next;
    }
    show(*focused);

    if (take(accept)) {
        const Button* target = focused;
        if (focused->name() == "btnVolume") { // a slider has no press of its own: its mute button
            target = nullptr;
            for (const auto& button : all)
                if (button.path == parentPath(focused->path) + ".btnMute") target = &button;
        }
        if (target) startTap(*target, out);
    }
    return out;
}
