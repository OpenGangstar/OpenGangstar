// OG-130: replays the unicorn traces of the retail menu code (port/build/reviews/OG-130/og130_*.py,
// generated into retail_menu_fixtures.inc) through the native port in retail_menu.cpp. Every host
// below implements the same deterministic endpoint semantics as the oracle and records the same
// endpoint events; each step compares the events and the resulting original-layout state exactly.
#include "retail_menu.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "retail_menu_fixtures.inc"

#include <filesystem>
#include <fstream>
#include <zlib.h>

namespace {
using Event = std::vector<int64_t>;
int failures = 0;
size_t comparedEvents = 0, comparedSteps = 0;

uint32_t bits(float f) { uint32_t b; std::memcpy(&b, &f, 4); return b; }
float fromBits(int64_t b) { const auto u = static_cast<uint32_t>(b); float f; std::memcpy(&f, &u, 4); return f; }
double doubleBits(int64_t b) { const auto u = static_cast<uint64_t>(b); double d; std::memcpy(&d, &u, 8); return d; }
uint64_t bits(double d) { uint64_t b; std::memcpy(&b, &d, 8); return b; }
int64_t stringId(const char* text)
{
    if (!text) return -1;
    for (size_t i = 0; i < std::size(og130Strings); ++i)
        if (std::strcmp(og130Strings[i], text) == 0) return static_cast<int64_t>(i);
    return -2;
}

struct Stream {
    const int64_t* data; size_t size; size_t at = 0;
    template <size_t N> explicit Stream(const int64_t (&values)[N]) : data(values), size(N) {}
    int64_t next()
    {
        if (at >= size) throw std::runtime_error("fixture stream overrun");
        return data[at++];
    }
    int32_t i() { return static_cast<int32_t>(next()); }
    float f() { return fromBits(next()); }
    std::vector<Event> events()
    {
        std::vector<Event> out(static_cast<size_t>(next()));
        for (auto& e : out) {
            e.resize(static_cast<size_t>(next()));
            for (auto& v : e) v = next();
        }
        return out;
    }
    bool done() const { return at == size; }
};

void check(bool ok, const std::string& what)
{
    if (!ok) {
        ++failures;
        if (failures < 40) std::cerr << "FAIL " << what << '\n';
    }
}

std::string show(const std::vector<Event>& events)
{
    std::string s;
    for (const auto& e : events) {
        s += '(';
        for (auto v : e) s += std::to_string(v) + ',';
        s += ')';
    }
    return s;
}

void compareEvents(const std::vector<Event>& expected, const std::vector<Event>& actual, const std::string& where)
{
    comparedEvents += expected.size();
    check(expected == actual, where + " events\n  expected " + show(expected) + "\n  actual   " + show(actual));
}

void compareValues(const std::vector<int64_t>& expected, const std::vector<int64_t>& actual, const std::string& where)
{
    std::string e, a;
    for (auto v : expected) e += std::to_string(v) + ' ';
    for (auto v : actual) a += std::to_string(v) + ' ';
    check(expected == actual, where + " state\n  expected " + e + "\n  actual   " + a);
}

std::vector<int64_t> take(Stream& s, size_t n)
{
    std::vector<int64_t> out(n);
    for (auto& v : out) v = s.next();
    return out;
}

// ------------------------------------------------------------------ Shop

struct ShopHost : RetailShopHost {
    std::vector<Event> events;
    int32_t type = 0;
    RetailMapVector shop{}, player{}, vehicle{};
    int32_t closest = 0, flags = 0, driving = 0, cash = 0, rich = 0, hasVehicle = 0, health = 0, max = 0, price = 0;
    void checkpointUpdate(int32_t elapsed) override { events.push_back({1, elapsed}); }
    int32_t metatype() override { return type; }
    RetailMapVector shopPosition() override { return shop; }
    bool playerClosestShopIsThis() override { return closest != 0; }
    RetailMapVector playerPosition() override { return player; }
    void setClosestShop() override { events.push_back({2}); }
    uint32_t playerFlags() override { return static_cast<uint32_t>(flags); }
    bool playerDriving() override { return driving != 0; }
    bool playerHasVehicle() override { return hasVehicle != 0; }
    RetailMapVector vehiclePosition() override { return vehicle; }
    int32_t vehicleHealth() override { return health; }
    int32_t vehicleMaxHealth() override { return max; }
    int32_t vehicleRepairPrice() override { return price; }
    bool richAsCroesus() override { return rich != 0; }
    int32_t playerCash() override { return cash; }
    void setRepairCost(int32_t cost) override { events.push_back({3, cost}); }
    void pushCarRentalMenu() override { events.push_back({4}); }
    void pushWeaponShopMenu() override { events.push_back({5}); }
    void pushCarRepairMenu() override { events.push_back({6}); }
    void recordShopCarRental(int32_t id) override { events.push_back({7, id}); }
    void recordShopWeapon(int32_t id) override { events.push_back({8, id}); }
    void scriptMessage(int32_t id) override { events.push_back({9, id}); }
};

RetailMapVector vec3(Stream& s) { const float x = s.f(), y = s.f(), z = s.f(); return {x, y, z}; }

void testShop()
{
    Stream s(og130Shop);
    const auto scenarios = s.i();
    for (int32_t n = 0; n < scenarios; ++n) {
        ShopHost host;
        RetailShop shop;
        host.type = s.i();
        shop.flags = static_cast<uint32_t>(s.i());
        shop.radius = s.i();
        shop.id = s.i();
        host.shop = vec3(s);
        const auto ops = s.i();
        for (int32_t o = 0; o < ops; ++o) {
            const auto op = s.i(), arg = s.i();
            host.player = vec3(s);
            host.closest = s.i(); host.flags = s.i(); host.driving = s.i(); host.cash = s.i(); host.rich = s.i();
            host.hasVehicle = s.i();
            host.vehicle = vec3(s);
            host.health = s.i(); host.max = s.i(); host.price = s.i();
            const auto expected = s.events();
            const auto triggered = s.next();
            host.events.clear();
            if (op == 0) retailShopTrigger(shop, host, arg != 0);
            else retailShopUpdate(shop, host, arg);
            const auto where = "shop " + std::to_string(n) + "." + std::to_string(o);
            compareEvents(expected, host.events, where);
            check(triggered == (shop.triggered ? 1 : 0), where + " triggered");
            ++comparedSteps;
        }
    }
    check(s.done(), "shop stream fully consumed");
}

// ------------------------------------------------------------------ MenuManager

struct Widget { int32_t visible = 0, charVisible = 0, play = 0, pressed = 0; };

struct MenuHost : RetailMenuHost {
    std::vector<Event> events;
    int32_t currentDepth = 0;
    double time = 33.0;
    std::deque<std::vector<int32_t>> lists;
    std::map<int32_t, std::pair<int16_t, int16_t>> positions;
    std::deque<int32_t> zones;
    int32_t optionDepth = 0;
    std::array<Widget, 32> widgets{};
    std::vector<int32_t> stack;  // state indices
    // texts
    std::array<int32_t, retailMenuTextSlots> fieldVisible{};
    std::set<int32_t> missing;
    std::map<std::pair<int32_t, std::string>, double> members;
    std::map<int32_t, std::string> strings;
    std::array<std::string, retailMenuTextSlots> stored;
    static constexpr const char* states[] = {"Map", "Pause", "Busted", "Failure", "OptionGameSettings", "IGMenu"};
    static int32_t stateIndex(const char* name)
    {
        for (int32_t i = 0; i < 6; ++i) if (std::strcmp(states[i], name) == 0) return i;
        throw std::runtime_error("unknown state");
    }
    static RetailFxRef fieldRef(int32_t slot) { return reinterpret_cast<RetailFxRef>(static_cast<intptr_t>(0x1000 + slot)); }
    static int32_t fieldSlot(RetailFxRef ref) { return static_cast<int32_t>(reinterpret_cast<intptr_t>(ref) - 0x1000); }

    int32_t depth() override { return currentDepth; }
    double timeStamp() override { return time; }
    std::vector<int32_t> touches() override { return lists.empty() ? std::vector<int32_t>{} : lists.front(); }
    RetailMenuTouch touch(int32_t id) override
    {
        const auto& p = positions.at(id);
        return {id, p.first, p.second, 0, 0};
    }
    bool touchInZone(const RetailMenuZone& zone) override
    {
        events.push_back({13, &zone == &retailMenuCheatZones[0] ? 0 : 1});
        const auto r = zones.front();
        zones.pop_front();
        return r != 0;
    }
    void clearTouches() override
    {
        events.push_back({12});
        if (!lists.empty()) lists.pop_front();
    }
    void updateCursor(const RetailFxCursor& c, int32_t index) override
    {
        events.push_back({10, bits(c.x), bits(c.y), bits(c.rotation), c.pressed, index});
    }
    void updateMenuFX(int32_t ms) override { events.push_back({11, ms, 0}); }
    int32_t widgetCount() override { return 32; }
    bool widgetPresent(int32_t) override { return true; }
    bool widgetVisible(int32_t i) override { return widgets.at(static_cast<size_t>(i)).visible != 0; }
    bool widgetCharacterVisible(int32_t i) override { return widgets.at(static_cast<size_t>(i)).charVisible != 0; }
    int32_t widgetCharacterPlayState(int32_t i) override { return widgets.at(static_cast<size_t>(i)).play; }
    void hideWidgetCharacter(int32_t i) override { events.push_back({16, i}); }
    bool tutorialCursorPressed(int32_t i) override { return widgets.at(static_cast<size_t>(i)).pressed != 0; }
    int32_t optionSettingsDepth() override { return optionDepth; }
    void refreshOptionSettings() override { events.push_back({14}); }
    void playSound(int32_t id) override { events.push_back({15, id}); }
    void pushState(const char* name) override
    {
        events.push_back({20, stateIndex(name)});
        stack.push_back(stateIndex(name));
        currentDepth = static_cast<int32_t>(stack.size());
    }
    void switchState(const char* name) override
    {
        events.push_back({21, stateIndex(name)});
        if (stack.empty()) stack.push_back(stateIndex(name));
        else stack.back() = stateIndex(name);
        currentDepth = static_cast<int32_t>(stack.size());
    }
    void popState() override
    {
        events.push_back({22});
        stack.pop_back();
        currentDepth = static_cast<int32_t>(stack.size());
    }
    std::string currentStateName() override { return states[stack.back()]; }
    void refreshCurrentState() override { events.push_back({23, stack.back()}); }
    RetailFxRef findText(const char* path) override
    {
        int32_t slot = -1;
        for (int32_t i = 0; i < retailMenuTextSlots; ++i)
            if (std::strcmp(retailMenuTextFields[static_cast<size_t>(i)], path) == 0) slot = i;
        events.push_back({30, slot});
        return missing.count(slot) ? nullptr : fieldRef(slot);
    }
    bool textVisible(RetailFxRef field) override { return fieldVisible[static_cast<size_t>(fieldSlot(field))] != 0; }
    void setTextVisible(RetailFxRef field, bool visible) override
    {
        events.push_back({31, fieldSlot(field), visible ? 1 : 0});
        fieldVisible[static_cast<size_t>(fieldSlot(field))] = visible;
    }
    void setMenuText(RetailFxRef field, const char* text, bool html) override
    {
        events.push_back({32, fieldSlot(field), stringId(text), html ? 1 : 0});
    }
    std::optional<int32_t> member(RetailFxRef field, const char* name)
    {
        const auto it = members.find({fieldSlot(field), name});
        if (it == members.end()) return std::nullopt;
        return static_cast<int32_t>(it->second);
    }
    std::optional<int32_t> textHeight(RetailFxRef field) override { return member(field, "textHeight"); }
    std::optional<int32_t> textY(RetailFxRef field) override { return member(field, "_y"); }
    void setTextY(RetailFxRef field, double y) override
    {
        const auto b = bits(y);
        events.push_back({33, fieldSlot(field), static_cast<int64_t>(b & 0xffffffff), static_cast<int64_t>(b >> 32)});
    }
    int32_t screenHeight() override { return 320; }
    const char* string(int32_t id) override
    {
        const auto it = strings.find(id);
        return it == strings.end() ? nullptr : (it->second.empty() ? nullptr : it->second.c_str());
    }
};

std::vector<int64_t> updateState(const RetailMenuManager& m)
{
    std::vector<int64_t> out;
    for (const auto& c : m.cursors) out.insert(out.end(), {bits(c.x), bits(c.y), bits(c.rotation), c.pressed});
    for (auto id : m.cursorIds) out.push_back(id);
    out.insert(out.end(), {m.cursorCount, m.menuTimeMs, m.allWidgetsHidden ? 1 : 0, m.cheatsUnlocked ? 1 : 0,
                           m.consumedCursorCount, m.cheatSequenceIndex});
    return out;
}

void testMenuUpdate()
{
    Stream s(og130MenuUpdate);
    const auto scenarios = s.i();
    for (int32_t n = 0; n < scenarios; ++n) {
        MenuHost host;
        RetailMenuManager menu(host);
        menu.cheatsUnlockAllowed = s.i() != 0;
        const auto steps = s.i();
        for (int32_t k = 0; k < steps; ++k) {
            host.currentDepth = s.i();
            host.time = doubleBits(s.next());
            host.lists.clear();
            for (auto l = s.i(); l > 0; --l) {
                std::vector<int32_t> ids(static_cast<size_t>(s.i()));
                for (auto& id : ids) id = s.i();
                host.lists.push_back(ids);
            }
            for (auto p = s.i(); p > 0; --p) {
                const auto id = s.i(); const auto x = s.i(); const auto y = s.i();
                host.positions[id] = {static_cast<int16_t>(x), static_cast<int16_t>(y)};
            }
            host.zones.clear();
            for (auto z = s.i(); z > 0; --z) host.zones.push_back(s.i());
            host.optionDepth = s.i();
            for (auto v = s.i(); v > 0; --v) { const auto i = s.i(); host.widgets[static_cast<size_t>(i)].visible = s.i(); }
            for (auto v = s.i(); v > 0; --v) {
                const auto i = s.i();
                host.widgets[static_cast<size_t>(i)].charVisible = s.i();
                host.widgets[static_cast<size_t>(i)].play = s.i();
            }
            const auto tv = s.i(), tp = s.i();
            if (tv >= 0) { host.widgets[23].visible = tv; host.widgets[23].pressed = tp; }
            const auto texts = s.i();
            if (texts >= 0) menu.visibleTextCount = texts;
            const auto expected = s.events();
            const auto state = take(s, 16 + 4 + 6);
            host.events.clear();
            menu.update();
            const auto where = "menu update " + std::to_string(n) + "." + std::to_string(k);
            compareEvents(expected, host.events, where);
            compareValues(state, updateState(menu), where);
            check(host.zones.empty(), where + " zone results consumed");
            ++comparedSteps;
        }
    }
    check(s.done(), "menu update stream fully consumed");
}

std::vector<int64_t> textState(const RetailMenuManager& m)
{
    std::vector<int64_t> out(m.textIds.begin(), m.textIds.end());
    for (auto t : m.texts) out.push_back(stringId(t));
    for (auto f : m.textFields) out.push_back(f ? 1 : 0);
    out.insert(out.end(), {m.visibleTextCount, m.dialogBottom, m.mapView, m.menuTimeMs, m.allWidgetsHidden ? 1 : 0});
    return out;
}

void testMenuText()
{
    Stream s(og130MenuText);
    MenuHost host;
    RetailMenuManager menu(host);
    for (auto n = s.i(); n > 0; --n) {
        const auto slot = s.i();
        const std::string name = og130Strings[s.i()];
        host.members[{slot, name}] = doubleBits(s.next());
    }
    for (auto n = s.i(); n > 0; --n) {
        const auto id = s.i(); const auto text = s.i();
        host.strings[id] = text < 0 ? std::string() : og130Strings[text];
    }
    const auto ops = s.i();
    std::vector<std::string> inputs;
    inputs.reserve(static_cast<size_t>(ops));
    for (int32_t k = 0; k < ops; ++k) {
        const auto op = s.i(), slot = s.i();
        const auto value = s.next(), flag = s.next();
        if (op == 2) { host.members[{slot, og130Strings[value]}] = doubleBits(flag); continue; }
        if (op == 3) { host.missing.insert(slot); continue; }
        const auto ret = s.next(), height = s.next();
        const auto expected = s.events();
        const auto state = take(s, 17 * 3 + 5);
        host.events.clear();
        int32_t out = static_cast<int32_t>(0xdeadbeef);
        int64_t result = 0;
        inputs.push_back(value < 0 ? std::string() : (op == 0 ? std::string() : og130Strings[value]));
        const char* text = value < 0 ? nullptr : inputs.back().c_str();
        if (op == 0) result = menu.setText(slot, static_cast<int32_t>(value), flag ? &out : nullptr);
        else if (op == 1) result = menu.setText(slot, text, flag ? &out : nullptr);
        else {
            menu.asianFont = (flag & 1) != 0;
            menu.setMenuFXText(MenuHost::fieldRef(slot), text, (flag & 4) != 0, (flag & 2) != 0);
        }
        const auto where = "menu text " + std::to_string(k);
        compareEvents(expected, host.events, where);
        check(ret == result, where + " return");
        check(height == out, where + " height");
        compareValues(state, textState(menu), where);
        ++comparedSteps;
    }
    check(s.done(), "menu text stream fully consumed");
}

void testMenuStack()
{
    Stream s(og130MenuStack);
    MenuHost host;
    RetailMenuManager menu(host);
    const auto ops = s.i();
    for (int32_t k = 0; k < ops; ++k) {
        const auto op = s.i(), name = s.i(), a = s.i(), b = s.i();
        const auto expected = s.events();
        std::vector<int64_t> stack(static_cast<size_t>(s.next()));
        for (auto& v : stack) v = s.next();
        const auto state = take(s, 17 * 3 + 5);
        menu.allWidgetsHidden = true;
        menu.menuTimeMs = 77;
        host.events.clear();
        const char* state0 = name >= 0 ? MenuHost::states[name] : nullptr;
        switch (op) {
        case 0: menu.push(state0, a != 0); break;
        case 1: menu.switchTo(state0, a != 0); break;
        case 2: menu.pop(a != 0); break;
        case 3: menu.popAll(a != 0); break;
        default: menu.popTo(state0, a != 0, b != 0); break;
        }
        const auto where = "menu stack " + std::to_string(k);
        compareEvents(expected, host.events, where);
        compareValues(stack, std::vector<int64_t>(host.stack.begin(), host.stack.end()), where + " stack");
        compareValues(state, textState(menu), where);
        ++comparedSteps;
    }
    check(s.done(), "menu stack stream fully consumed");
}

// ------------------------------------------------------------------ map

struct MapHost : RetailMenuMapHost {
    std::vector<Event> events;
    int32_t width = 0, height = 0;
    RetailMapVector pos{}, dir{}, vpos{}, vdir{};
    bool vehicle = false;
    std::vector<RetailMenuTouch> current;
    std::vector<std::pair<int32_t, bool>> tracked;
    void screenDimensions(int32_t& w, int32_t& h) override { w = width; h = height; }
    RetailMapVector playerPosition() override { return pos; }
    RetailMapVector playerDirection() override { return dir; }
    bool playerInVehicle() override { return vehicle; }
    RetailMapVector vehiclePosition() override { return vpos; }
    RetailMapVector vehicleDirection() override { return vdir; }
    std::vector<RetailMenuTouch> touches() override { return current; }
    std::vector<std::pair<int32_t, bool>> trackedObjects() override { return tracked; }
    void updateTrackedFrame(int32_t object) override { events.push_back({60, object}); }
};

std::vector<int64_t> mapState(const RetailMenuMapView& v, const RetailMenuMapState& m, const RetailMapMarker& k)
{
    const auto& w = v.view;
    const auto u = [](int64_t x) { return static_cast<int64_t>(static_cast<uint32_t>(x)); };
    std::vector<int64_t> out{w.viewWidth, w.viewHeight, w.left, w.top, w.right, w.bottom, w.screenOffset, bits(w.zoom), bits(w.maxZoom),
            bits(w.minZoom), 0, w.lastX, w.lastY, w.pinch, w.mode, bits(w.zoomSpeed),
            bits(m.rotation), bits(m.scale), bits(m.offsetX), bits(m.offsetY), m.viewX, m.viewY,
            m.source[0], m.source[1], m.source[2], m.source[3],
            bits(k.heading), k.x, k.y, k.visible ? 1 : 0};
    for (auto& x : out) x = u(x);
    return out;
}

void testMap()
{
    Stream s(og130Map);
    const auto scenes = s.i();
    for (int32_t n = 0; n < scenes; ++n) {
        MapHost host;
        RetailMenuMapState map;
        RetailMapMarker marker;
        map.textureWidth = s.i(); map.textureHeight = s.i();
        host.width = s.i(); host.height = s.i();
        map.worldMinX = s.f(); map.worldMinY = s.f(); map.worldMaxX = s.f(); map.worldMaxY = s.f();
        RetailMenuMapView view(host, map, marker);
        view.view.minZoom = s.f();
        view.view.zoomSpeed = s.f();
        host.pos = vec3(s); host.dir = vec3(s); host.vehicle = s.i() != 0; host.vpos = vec3(s); host.vdir = vec3(s);
        const auto expectStep = [&](const std::string& where) {
            const auto expected = s.events();
            auto state = take(s, 16 + 10 + 4);
            for (auto& x : state) x = static_cast<uint32_t>(x);
            compareEvents(expected, host.events, where);
            compareValues(state, mapState(view, map, marker), where);
            ++comparedSteps;
        };
        host.events.clear();
        view.initMap();
        expectStep("map " + std::to_string(n) + " init");
        const auto steps = s.i();
        for (int32_t k = 0; k < steps; ++k) {
            host.events.clear();
            if (s.i() == 0) {
                host.current.clear();
                for (auto t = s.i(); t > 0; --t) {
                    RetailMenuTouch touch{};
                    touch.id = s.i(); touch.x = static_cast<int16_t>(s.i()); touch.y = static_cast<int16_t>(s.i());
                    touch.originX = static_cast<int16_t>(s.i()); touch.originY = static_cast<int16_t>(s.i());
                    host.current.push_back(touch);
                }
                view.updateMap();
            } else {
                host.pos = vec3(s); host.vehicle = s.i() != 0; host.vpos = vec3(s);
                host.tracked.clear();
                for (auto t = s.i(); t > 0; --t) { const auto o = s.i(); host.tracked.push_back({o, s.i() != 0}); }
                view.updateMarkers();
            }
            expectStep("map " + std::to_string(n) + "." + std::to_string(k));
        }
    }
    check(s.done(), "map stream fully consumed");
}

// ------------------------------------------------------------------ RenderFX

struct FxChar {
    int32_t id, name, sprite, enabled, flag, labels;
    std::array<int32_t, 4> rect;
    RetailFxMatrix matrix;
    int32_t anim;
    int32_t play = 1, ticks = 0;
};

struct FxHost : RetailRenderFXHost {
    // OG-692: the references RetailFxHeld counts; a character let go more often than held throws.
    std::map<RetailFxRef, int> references;
    void addRef(RetailFxRef c) override { ++references[c]; }
    void dropRef(RetailFxRef c) override
    {
        const auto found = references.find(c);
        if (found == references.end()) throw std::logic_error("dropRef without addRef");
        if (!--found->second) references.erase(found);
    }
    std::vector<Event> events;
    std::map<int32_t, FxChar> chars;
    std::vector<int32_t> hitOrder, findResult;
    std::set<std::pair<int32_t, int32_t>> deny, handled;
    int32_t orient = 0;
    RetailFxGeometry geo{};
    static constexpr const char* labels[] = {"focus_in", "focus_out", "pressed", "released", "clicked", "activated", "disabled"};
    static constexpr const char* callbacks[] = {"on_focus_in", "on_focus_out", "on_clicked", "onPress", "onRelease",
                                                "onReleaseOutside", "onRollOver", "onRollOut"};
    static RetailFxRef ref(int32_t id) { return id ? reinterpret_cast<RetailFxRef>(static_cast<intptr_t>(id)) : nullptr; }
    static int32_t id(RetailFxRef r) { return static_cast<int32_t>(reinterpret_cast<intptr_t>(r)); }
    FxChar& c(RetailFxRef r) { return chars.at(id(r)); }
    static int32_t index(const char* const* table, size_t n, const char* s)
    {
        for (size_t i = 0; i < n; ++i) if (std::strcmp(table[i], s) == 0) return static_cast<int32_t>(i);
        throw std::runtime_error(std::string("unknown name ") + s);
    }

    int32_t orientation() override { return orient; }
    RetailFxGeometry geometry() override { return geo; }
    RetailFxRef rootMovie() override { return ref(100); }
    void notifyMouseState(int32_t x, int32_t y, int32_t b) override { events.push_back({40, x, y, b}); }
    RetailFxRef topmostEntity(RetailFxRef target, float x, float y) override
    {
        events.push_back({41, id(target), bits(x), bits(y)});
        for (auto h : hitOrder) {
            const auto& r = chars.at(h).rect;
            if (r[0] <= x && x <= r[1] && r[2] <= y && y <= r[3]) return ref(h);
        }
        return nullptr;
    }
    RetailFxMatrix worldMatrix(RetailFxRef r) override { return c(r).matrix; }
    bool isSprite(RetailFxRef r) override { return c(r).sprite != 0; }
    bool gotoLabeledFrame(RetailFxRef r, const char* label) override
    {
        const auto l = index(labels, std::size(labels), label);
        const int32_t ok = (c(r).labels >> l) & 1;
        events.push_back({42, id(r), l, ok});
        return ok != 0;
    }
    void gotoFrame(RetailFxRef, int32_t) override { throw std::runtime_error("unexpected gotoFrame"); }
    void setPlayState(RetailFxRef r, int32_t state) override
    {
        events.push_back({43, id(r), state});
        c(r).play = state;
        c(r).ticks = 0;
    }
    int32_t playState(RetailFxRef r) override { return c(r).play; }
    bool spriteEnabled(RetailFxRef r) override { return c(r).enabled != 0; }
    void setSpriteEnabled(RetailFxRef r, bool enabled) override { c(r).enabled = enabled; }
    bool characterMouseFlag(RetailFxRef r) override { return c(r).flag != 0; }
    std::string name(RetailFxRef r) override { return og130Strings[c(r).name]; }
    void setCursorMatrix(RetailFxRef sprite, const RetailFxMatrix& m) override
    {
        Event e{47, id(sprite)};
        for (auto v : m) e.push_back(bits(v));
        events.insert(events.begin(), e);
    }
    std::vector<RetailFxRef> findCharacters(RetailFxRef root, const char* pattern, int32_t depth) override
    {
        if (std::strcmp(pattern, "btn") != 0) throw std::runtime_error("unexpected pattern");
        events.push_back({49, id(root), depth});
        std::vector<RetailFxRef> out;
        for (auto f : findResult) out.push_back(ref(f));
        return out;
    }
    void invokeASCallback(RetailFxRef r, const char* callback) override
    {
        events.push_back({44, id(r), index(callbacks, std::size(callbacks), callback)});
    }
    void advance(float seconds, bool paused) override
    {
        events.push_back({48, bits(seconds), paused ? 1 : 0});
        for (auto& [k, ch] : chars) {
            if (ch.play == 0 && ++ch.ticks >= ch.anim) ch.play = 1;
        }
    }
    Event tuple(int64_t code, const RetailFxEvent& e)
    {
        if (e.character && e.name != og130Strings[c(e.character).name]) throw std::runtime_error("event name");
        return {code, e.type, id(e.character), bits(e.x), bits(e.y), bits(e.z), e.pressed, e.type == 3 ? e.keys : 0,
                e.controller};
    }
    void onEvent(RetailFxEvent& e) override
    {
        events.push_back(tuple(45, e));
        if (handled.count({e.type, id(e.character)})) e.handled = true;
    }
    bool canHandleEvent(RetailFxEvent& e) override
    {
        events.push_back(tuple(46, e));
        return !deny.count({e.type, id(e.character)});
    }
};

void testRenderFX()
{
    Stream s(og130Rfx);
    FxHost host;
    std::vector<int32_t> order;
    for (auto n = s.i(); n > 0; --n) {
        FxChar ch{};
        ch.id = s.i(); ch.name = s.i(); ch.sprite = s.i(); ch.enabled = s.i(); ch.flag = s.i(); ch.labels = s.i();
        for (auto& v : ch.rect) v = s.i();
        for (auto& v : ch.matrix) v = s.f();
        ch.anim = s.i();
        host.chars[ch.id] = ch;
        order.push_back(ch.id);
    }
    for (auto n = s.i(); n > 0; --n) host.hitOrder.push_back(s.i());
    for (auto n = s.i(); n > 0; --n) host.findResult.push_back(s.i());
    for (auto n = s.i(); n > 0; --n) { const auto t = s.i(); host.deny.insert({t, s.i()}); }
    for (auto n = s.i(); n > 0; --n) { const auto t = s.i(); host.handled.insert({t, s.i()}); }
    host.geo = {0, 0, 480, 320, 0.f, 9600.f, 0.f, 6400.f};
    RetailRenderFX fx(host);
    fx.context = FxHost::ref(101);
    fx.controllers[0].cursorSprite = FxHost::ref(6);
    fx.controllers[0].enabled = true;
    fx.controllers[1].enabled = true;
    const auto ops = s.i();
    for (int32_t k = 0; k < ops; ++k) {
        const auto op = s.i();
        host.events.clear();
        if (op == 0) {
            const auto index = s.i();
            RetailFxCursor cursor;
            cursor.x = s.f(); cursor.y = s.f(); cursor.rotation = s.f(); cursor.pressed = s.i();
            fx.updateCursor(cursor, index);
        } else if (op == 1) {
            const auto index = s.i();
            fx.updateInput(s.i(), index);
        } else if (op == 2) {
            const auto ms = s.i();
            fx.update(ms, s.i() != 0);
        } else if (op == 3) {
            const auto character = s.i();
            fx.setEnabled(FxHost::ref(character), s.i() != 0);
        } else {
            if (op == 4) fx.inputBehavior = s.i();
            else if (op == 5) host.orient = s.i();
            else if (op == 6) {
                host.geo.viewportX = s.i(); host.geo.viewportY = s.i();
                host.geo.viewportWidth = s.i(); host.geo.viewportHeight = s.i();
                host.geo.frameXMin = s.f(); host.geo.frameXMax = s.f(); host.geo.frameYMin = s.f(); host.geo.frameYMax = s.f();
            } else fx.context = FxHost::ref(s.i());
            continue;
        }
        const auto expected = s.events();
        auto state = take(s, 4 * 10 + 2 * order.size());
        std::vector<int64_t> actual;
        std::map<RetailFxRef, int> named;
        for (const auto& c : fx.controllers)
            for (const RetailFxRef r : {RetailFxRef(c.focus), RetailFxRef(c.hover), RetailFxRef(c.cursorSprite), RetailFxRef(c.pressed),
                                        RetailFxRef(c.drag)})
                if (r) ++named[r];
        if (named != host.references) throw std::runtime_error("RenderFX::Controller does not hold the characters it names.");
        for (const auto& c : fx.controllers) {
            actual.insert(actual.end(), {bits(c.last.x), bits(c.last.y), bits(c.last.rotation), c.last.pressed,
                                         FxHost::id(c.focus), FxHost::id(c.hover), FxHost::id(c.cursorSprite),
                                         FxHost::id(c.pressed), FxHost::id(c.drag), c.enabled ? 1 : 0});
        }
        for (auto id : order) actual.push_back(host.chars.at(id).enabled);
        for (auto id : order) actual.push_back(host.chars.at(id).play);
        const auto where = "renderfx " + std::to_string(k);
        compareEvents(expected, host.events, where);
        compareValues(state, actual, where);
        ++comparedSteps;
    }
    check(s.done(), "renderfx stream fully consumed");
}

// OG-692: the controllers count a reference to each character they hold, and a character that an event takes out of the
// movie is still there for the rest of the call.
void testRenderFXReferences()
{
    struct Removing final : FxHost {
        std::set<int32_t> removed; // no longer in the movie: dead once nothing holds it
        int32_t removeOnFocusIn = 0;
        bool removeNextOnFocusOut = false; // character 1's focus_out takes character 2, the next focus, out
        void alive(RetailFxRef c)
        {
            if (removed.count(id(c)) && !references.count(c)) throw std::logic_error("read of a destroyed character");
        }
        std::string name(RetailFxRef c) override
        {
            alive(c);
            return FxHost::name(c);
        }
        bool gotoLabeledFrame(RetailFxRef c, const char* label) override
        {
            alive(c);
            if (id(c) == removeOnFocusIn && std::strcmp(label, "focus_in") == 0) removed.insert(id(c));
            if (removeNextOnFocusOut && id(c) == 1 && std::strcmp(label, "focus_out") == 0) removed.insert(2);
            return FxHost::gotoLabeledFrame(c, label);
        }
    } host;
    for (const int32_t id : {1, 2}) {
        FxChar ch{};
        ch.id = id; ch.name = id; ch.sprite = 1; ch.enabled = 1; ch.flag = 1; ch.labels = 0x7f;
        ch.rect[0] = (id - 1) * 2000; ch.rect[1] = id * 2000 - 1; ch.rect[2] = 0; ch.rect[3] = 2000;
        host.chars[id] = ch;
        host.hitOrder.push_back(id);
    }
    host.geo = {0, 0, 480, 320, 0.f, 9600.f, 0.f, 6400.f};
    {
        RetailRenderFX fx(host);
        fx.context = FxHost::ref(1);
        fx.controllers[0].enabled = true;
        fx.setFocus(FxHost::ref(1), 0);
        check(host.references.count(FxHost::ref(1)) == 1, "the focus holds its character");
        host.removed.insert(1); // the frame change under the finger
        fx.setFocus(FxHost::ref(2), 0);
        check(host.references.count(FxHost::ref(1)) == 0, "the old focus is let go");
        check(host.references.count(FxHost::ref(2)) == 1, "the new focus is held");
        fx.setFocus(nullptr, 0);
        check(host.references.empty(), "no focus holds nothing");

        // The hit's own focus_in takes it out of the movie; updateCursor goes on with it.
        host.removed.clear();
        host.removeOnFocusIn = 2;
        RetailFxCursor cursor;
        cursor.x = 150; cursor.y = 50; cursor.pressed = 1;
        fx.updateCursor(cursor, 0);
        check(fx.controllers[0].focus == FxHost::ref(2) && host.removed.count(2) == 1, "the removed character has the focus");
        fx.updateInput(1, 0);

        // The old focus's focus_out takes the character under the finger out, and the listener refuses it the focus: only
        // the call holds it while the hover events read it.
        cursor.pressed = 0;
        fx.updateCursor(cursor, 0);
        host.removeOnFocusIn = 0;
        fx.setFocus(FxHost::ref(1), 0);
        fx.controllers[0].hover = nullptr;
        fx.controllers[0].pressed = nullptr;
        host.removed.clear();
        host.removeNextOnFocusOut = true;
        host.deny.insert({0, 2});
        cursor.pressed = 1;
        fx.updateCursor(cursor, 0);
        check(!fx.controllers[0].focus && fx.controllers[0].hover == FxHost::ref(2) && host.removed.count(2) == 1,
              "the character under the finger lives for the length of the call");
    }
    check(host.references.empty(), "RenderFX::~RenderFX lets every character go");
}

void testWorkdir()
{
    check(RetailRenderFX::loadWorkdir("newmenu.swf") == std::nullopt, "workdir without separator");
    check(RetailRenderFX::loadWorkdir("data/ui/menu.swf") == std::optional<std::string>("data/ui/"), "workdir slash");
    check(RetailRenderFX::loadWorkdir("data\\menu.swf") == std::optional<std::string>("data\\"), "workdir backslash");
    check(RetailRenderFX::loadWorkdir("/menu.swf") == std::optional<std::string>("/"), "workdir root");
    check(RetailRenderFX::loadWorkdir("") == std::nullopt, "workdir empty");
}

// --assets: the retail newmenu.swf (the in-game MenuFX movie) carries every MenuManager text field
// path component and the RenderFX animation labels the menu code plays; "pressed" and "clicked" are
// absent, so retail buttons take PlayAnim's failure branches (UpdateCursor press, release fallback).
void testAssets(const std::filesystem::path& root)
{
    std::ifstream file(root / "newmenu.swf", std::ios::binary);
    const std::vector<unsigned char> swf((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (swf.size() < 8 || swf[0] != 'C' || swf[1] != 'W' || swf[2] != 'S') throw std::runtime_error("newmenu.swf is not CWS");
    uLongf size = static_cast<uLongf>(swf[4] | swf[5] << 8 | swf[6] << 16 | static_cast<uint32_t>(swf[7]) << 24) - 8;
    std::vector<unsigned char> body(size);
    if (uncompress(body.data(), &size, swf.data() + 8, static_cast<uLong>(swf.size() - 8)) != Z_OK)
        throw std::runtime_error("newmenu.swf did not inflate");
    const std::string data(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(size));
    const auto count = [&](const std::string& token) {
        size_t n = 0;
        for (auto at = data.find(token); at != std::string::npos; at = data.find(token, at + 1)) ++n;
        return n;
    };
    size_t fields = 0;
    for (const char* path : retailMenuTextFields) {
        const std::string leaf = std::string(path).substr(6) + '\0';
        check(count(leaf) > 0, std::string("newmenu.swf text field ") + path);
        fields += count(leaf) > 0;
    }
    check(count(std::string("Texts", 6)) > 0, "newmenu.swf Texts clip");
    for (const char* label : {"focus_in", "focus_out", "released", "activated", "disabled"})
        check(count(std::string(label) + '\0') > 0, std::string("newmenu.swf label ") + label);
    for (const char* label : {"pressed", "clicked"})
        check(count(std::string(label) + '\0') == 0, std::string("newmenu.swf has no label ") + label);
    std::cout << "retail_menu assets: " << fields << "/" << retailMenuTextFields.size() << " MenuManager text fields, "
              << count("btn") << " btn name occurrences in newmenu.swf.\n";
}
}

int wmain(int argc, wchar_t** argv)
{
    try {
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") testAssets(argv[i + 1]);
        testShop();
        testMenuUpdate();
        testMenuText();
        testMenuStack();
        testMap();
        testRenderFX();
        testRenderFXReferences();
        testWorkdir();
    } catch (const std::exception& error) {
        std::cerr << "retail_menu: " << error.what() << '\n';
        return 1;
    }
    std::cout << "retail_menu: " << comparedSteps << " original-trace steps, " << comparedEvents
              << " endpoint events, " << failures << " failures.\n";
    return failures ? 1 : 0;
}
