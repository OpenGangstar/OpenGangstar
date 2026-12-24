#include "retail_menu.h"

#include "retail_libgcc.h"

#include <cfloat>
#include <cmath>
#include <cstring>

// OG-130 port of the original menu layer. Every branch below follows the retail Thumb code at the
// address named on its function; MENUS.md lists the evidence (tests/retail_menu.cpp replays the
// og130 unicorn oracle traces of that code).

bool operator==(const RetailFxCursor& a, const RetailFxCursor& b)
{
    return std::memcmp(&a.x, &b.x, 4) == 0 && std::memcmp(&a.y, &b.y, 4) == 0 &&
        std::memcmp(&a.rotation, &b.rotation, 4) == 0 && a.pressed == b.pressed;
}

// ---------------------------------------------------------------- gameswf::matrix (retail build)

namespace {
// infinite_to_fzero: every stored matrix element outside [-FLT_MAX, FLT_MAX] (and NaN) becomes 0.
float finite(float value) { return value >= -FLT_MAX && value <= FLT_MAX ? value : 0.f; }
}

RetailFxMatrix retailFxInverse(const RetailFxMatrix& m) // matrix::set_inverse 0x3df119
{
    RetailFxMatrix out{};
    const float det = m[4] * m[0] - m[1] * m[3];
    if (det == 0.f) {
        out = {1, 0, 0, 0, 1, 0};
        out[2] = finite(-m[2]);
        out[5] = finite(-m[5]);
        return out;
    }
    const float inverse = 1.f / det;
    out[0] = finite(m[4] * inverse);
    out[4] = finite(inverse * m[0]);
    out[1] = finite(-m[1] * inverse);
    out[3] = finite(-m[3] * inverse);
    out[2] = finite(-(out[0] * m[2] + out[1] * m[5]));
    out[5] = finite(-(out[3] * m[2] + out[4] * m[5]));
    return out;
}

std::array<float, 2> retailFxTransform(const RetailFxMatrix& m, float x, float y) // matrix::transform 0x3debc9
{
    return {m[0] * x + m[1] * y + m[2], m[3] * x + m[4] * y + m[5]};
}

RetailFxMatrix retailFxCursorMatrix(float x, float y, float rotation)
{
    // matrix() 0x3df449, concatenate_translation 0x3dfcc9, set_scale_rotation(1, 1, angle) 0x3df025.
    RetailFxMatrix m{1, 0, 0, 0, 1, 0};
    m[2] = finite(x * m[0] + y * m[1] + m[2]);
    m[5] = finite(x * m[3] + y * m[4] + m[5]);
    const float c = std::cos(rotation), s = std::sin(rotation);
    m[0] = finite(1.f * c);
    m[1] = finite(-s * 1.f);
    m[3] = finite(1.f * s);
    m[4] = finite(1.f * c);
    return m;
}

// ---------------------------------------------------------------- RenderFX

// OG-692: gameswf::smart_ptr<character>::operator=(character*) 0x2e77a9.
RetailFxHeld& RetailFxHeld::operator=(RetailFxRef next)
{
    if (next == character) return *this;
    if (next) host->addRef(next);
    const RetailFxRef previous = character;
    character = next;
    if (previous) host->dropRef(previous);
    return *this;
}

std::optional<std::string> RetailRenderFX::loadWorkdir(const std::string& path)
{
    // Load 0x3edde5 scans back from the terminating NUL for '/' or '\'; a positive length keeps
    // that prefix (tu_string(path, length + 1)) and calls player::set_workdir.
    const char* begin = path.c_str();
    const char* p = begin + path.size();
    while (p >= begin && *p != '/') {
        if (*p == '\\') break;
        --p;
    }
    const auto length = static_cast<int>(p - begin) + 1;
    if (length <= 0) return std::nullopt;
    return std::string(begin, static_cast<size_t>(length));
}

RetailFxEvent RetailRenderFX::characterEvent(RetailFxRef character, int32_t type, int32_t index)
{
    RetailFxEvent event;
    event.character = character;
    event.name = host.name(character);
    event.type = type;
    event.controller = index;
    return event;
}

bool RetailRenderFX::gotoFrame(RetailFxRef character, const char* label, bool play) // 0x3ec219
{
    if (!character || !host.isSprite(character)) return false;
    if (!host.gotoLabeledFrame(character, label)) return false;
    host.setPlayState(character, play ? 0 : 1);
    return true;
}

void RetailRenderFX::setEnabled(RetailFxRef character, bool enabled) // 0x3ec271
{
    if (!character || !host.isSprite(character)) return;
    if (host.spriteEnabled(character) != enabled) {
        if (enabled) {
            if (!playAnim(character, "activated")) playAnim(character, "focus_out");
        } else {
            playAnim(character, "disabled");
        }
    }
    host.setSpriteEnabled(character, enabled);
}

bool RetailRenderFX::canHandleMouseEvent(RetailFxRef character) // 0x3eca0d
{
    if (host.name(character).find("btn") == std::string::npos) return host.characterMouseFlag(character);
    if (!host.isSprite(character)) return true;
    return host.spriteEnabled(character);
}

std::array<float, 2> RetailRenderFX::localPosition(RetailFxRef character, float x, float y) // 0x3eccd9
{
    const auto inverse = retailFxInverse(host.worldMatrix(character));
    return retailFxTransform(inverse, x * 20.f, y * 20.f);
}

// OG-285: RenderFX::Find(const char*, gameswf::character*) 0x3ed6e5. A component of `path` ends at the next '.', or at the
// end of the path; it is copied to a char[256] (0x3ed75c), which a longer one would overrun, so that stops here. Of
// FindCharacters(parent, component, 0) (a substring match, pre-order, parent included) only a non-empty name equal to
// the component counts (strstr(part, name) == part and strlen(name) == length). Its depth is the number of +0x84 parent
// steps up to `parent` (0 for parent itself; the walk also ends at a NULL parent), and a depth below the best so far
// (1000 at first) wins. No match is NULL; a path that ends with '.' returns the component before it (0x3ed830).
RetailFxRef RetailRenderFX::find(const char* path, RetailFxRef parent) // 0x3ed6e5
{
    if (!path) return nullptr;
    const char* const end = path + std::strlen(path);
    const char* part = path;
    for (;;) {
        const char* dot = std::strchr(part, '.');
        if (!dot) dot = end;
        const std::string component(part, dot);
        if (component.size() > 255)
            throw RetailMenuError("RenderFX::Find 0x3ed6e5: the " + std::to_string(component.size()) +
                                  "-byte component \"" + component + "\" overruns the original's char[256].");
        RetailFxRef result = nullptr;
        int32_t best = 1000;
        for (const auto candidate : host.findCharacters(parent, component.c_str(), 0)) {
            const std::string name = host.name(candidate);
            if (name.empty() || name != component) continue;
            int32_t depth = 0;
            if (candidate != parent) {
                for (auto at = candidate;;) {
                    ++depth;
                    at = host.parent(at);
                    if (at == parent || !at) break;
                }
            }
            if (depth < best) {
                best = depth;
                result = candidate;
            }
        }
        if (!result) return nullptr;
        parent = result;
        part = dot + 1;
        if (part >= end) return result;
    }
}

RetailFxRef RetailRenderFX::find(const char* path) // 0x3edf1d
{
    if (const auto found = find(path, context)) return found;
    if (const auto found = find(path, host.rootMovie())) return found;
    return host.findTarget(path);
}

// OG-285: RenderFX::ClearFonts(player_context*) 0x3eee95: both glyph providers are cleared, then every edit text under
// each movie of the context is emptied with set_text_value("", false). The context's movie list (+0x14 / +0x18) is the
// one menu movie: this RenderFX is the port's only one.
void RetailRenderFX::clearFonts() // 0x3eee95
{
    host.clearGlyphProviders();
    for (const auto character : host.findCharacters(host.rootMovie(), nullptr, 0))
        if (host.isEditText(character)) host.setEditText(character, "", false);
}

// OG-285: RenderFX::PreloadGlyphs() 0x3edc7d: every edit text under the root movie, its text at size
// (int)(text height / 20.0f). PreloadGlyphs(const char*, ...) 0x3edbd9 returns before the font for an empty text. The
// original first repeats the call for each of the text's filters (+0x11c, 44 bytes each): the filter only selects the
// glyph_texture_cache region (filter_info, 0x3edb02..0x3edb30), and the port's edit texts carry none.
int32_t RetailRenderFX::preloadGlyphs() // 0x3edc7d
{
    for (const auto character : host.findCharacters(host.rootMovie(), nullptr, 0)) {
        if (!host.isEditText(character)) continue;
        const auto text = host.textGlyphs(character);
        if (text.codes.empty()) continue;
        host.preloadGlyphs(text.codes, text.font.c_str(), retailF2iz(text.textHeight / 20.0f), text.bold, text.italic);
    }
    return 1;
}

void RetailRenderFX::sendEvent(RetailFxEvent& event) // 0x3ef139
{
    static constexpr std::array<const char*, 10> callbacks{
        "on_focus_in", "on_focus_out", "on_clicked", nullptr, "onPress",
        nullptr, "onRelease", "onReleaseOutside", "onRollOver", "onRollOut"};
    host.onEvent(event);
    if (event.handled || static_cast<uint32_t>(event.type) > 9) return;
    if (const char* callback = callbacks[static_cast<size_t>(event.type)])
        host.invokeASCallback(event.character, callback);
}

void RetailRenderFX::fsCommand(const char* command, const char* arguments) // 0x3ec399
{
    // ldr r0, [r0, #0xc8]; cbz; vt+0x4(command, arguments).
    if (listenerPresent) host.onFSCommand(command, arguments);
}

void RetailRenderFX::setFocus(RetailFxRef character, int32_t index) // 0x3ef201
{
    auto& controller = controllers.at(static_cast<size_t>(index));
    const RetailFxRef previous = controller.focus;
    if (previous == character) return;
    if (previous && host.isSprite(previous) && host.spriteEnabled(previous)) {
        playAnim(previous, "focus_out");
        auto out = characterEvent(previous, 1, index);
        sendEvent(out);
    }
    controller.focus = character;
    if (!character) return;
    auto in = characterEvent(character, 0, index);
    if (host.canHandleEvent(in)) {
        playAnim(character, "focus_in");
        sendEvent(in);
    } else {
        controller.focus = nullptr;
    }
}

void RetailRenderFX::update(int32_t milliseconds, bool paused) // 0x3f0041
{
    host.advance(static_cast<float>(milliseconds) / 1000.f, paused);
    for (int32_t index = 0; index < 4; ++index) {
        auto& controller = controllers[static_cast<size_t>(index)];
        if (!controller.pressed || host.playState(controller.pressed) != 1) continue;
        auto clicked = characterEvent(controller.pressed, 2, index);
        sendEvent(clicked);
        controller.pressed = nullptr;
    }
}

void RetailRenderFX::updateCursor(const RetailFxCursor& cursor, int32_t index) // 0x3ef511
{
    const int32_t orientation = host.orientation();
    const auto geometry = host.geometry();
    const float width = static_cast<float>(geometry.viewportWidth);
    const float height = static_cast<float>(geometry.viewportHeight);
    float frameWidth, frameHeight;
    if (orientation == 0 || orientation == 2) {
        frameWidth = geometry.frameXMax - geometry.frameXMin;
        frameHeight = geometry.frameYMax - geometry.frameYMin;
    } else {
        frameWidth = geometry.frameYMax - geometry.frameYMin;
        frameHeight = geometry.frameXMax - geometry.frameXMin;
    }
    const float x = (cursor.x - static_cast<float>(geometry.viewportX)) / (width / (frameWidth / 20.f));
    const float y = (cursor.y - static_cast<float>(geometry.viewportY)) / (height / (frameHeight / 20.f));
    auto& controller = controllers.at(static_cast<size_t>(index));
    if (controller.cursorSprite)
        host.setCursorMatrix(controller.cursorSprite, retailFxCursorMatrix(x * 20.f, y * 20.f, cursor.rotation));
    if (!controller.enabled || !context) return;
    if ((inputBehavior & 0x10) && controller.pressed) return;
    host.notifyMouseState(static_cast<int32_t>(x), static_cast<int32_t>(y), 0);

    bool press = false, moved = false, release = false;
    if (cursor.pressed) {
        press = controller.last.pressed == 0;
        moved = !(cursor.x == controller.last.x && cursor.y == controller.last.y);
    } else {
        release = controller.last.pressed != 0;
    }

    // The original counts a reference to each of these for the length of the call (0x3ef6e0 / 0x3ef84c, 0x3ef70c,
    // 0x3ef7aa): an event below may take the character out of the movie.
    const RetailFxHeld target(host, (inputBehavior & 4) ? host.rootMovie() : context);
    const float twipsX = x * 20.f, twipsY = y * 20.f;
    const RetailFxHeld hit(host, host.topmostEntity(target, twipsX, twipsY));
    if (!controller.drag && (press || !(inputBehavior & 8))) setFocus(hit, index);
    if (press || release) {
        if (controller.focus != controller.pressed) controller.pressed = nullptr;
    }
    if (controller.drag && !canHandleMouseEvent(controller.drag)) controller.drag = nullptr;

    if (hit != controller.hover) {
        if (controller.hover && canHandleMouseEvent(controller.hover)) {
            const auto local = localPosition(controller.hover, x, y);
            auto out = characterEvent(controller.hover, 9, index);
            out.x = local[0];
            out.y = local[1];
            out.pressed = cursor.pressed;
            sendEvent(out);
        }
        if (hit && canHandleMouseEvent(hit)) {
            const auto local = localPosition(hit, x, y);
            auto over = characterEvent(hit, 8, index);
            over.x = local[0];
            over.y = local[1];
            over.pressed = cursor.pressed;
            sendEvent(over);
        }
    }
    controller.hover = hit;

    const RetailFxHeld focus(host, controller.focus);
    if (!focus || !canHandleMouseEvent(focus)) {
        controller.last = cursor;
        return;
    }
    const auto local = retailFxTransform(retailFxInverse(host.worldMatrix(focus)), twipsX, twipsY);
    const auto focusEvent = [&](int32_t type) {
        auto event = characterEvent(focus, type, index);
        event.x = local[0];
        event.y = local[1];
        event.pressed = cursor.pressed;
        return event;
    };
    if (press) {
        if ((inputBehavior & 1) || hit) {
            playAnim(focus, "pressed");
            auto event = focusEvent(4);
            sendEvent(event);
        } else {
            resetFocus(index);
        }
    } else if (moved) {
        auto event = focusEvent(5);
        sendEvent(event);
        controller.drag = focus;
    } else if (release) {
        if ((inputBehavior & 1) || hit == focus) {
            auto event = focusEvent(6);
            if (host.canHandleEvent(event)) {
                if (playAnim(focus, "released")) {
                    sendEvent(event);
                    controller.pressed = focus;
                } else {
                    const bool clicked = playAnim(focus, "clicked");
                    sendEvent(event);
                    if (clicked) {
                        controller.pressed = focus;
                    } else {
                        RetailFxEvent done;
                        done.character = focus;
                        done.name = host.name(focus);
                        done.type = 2;
                        done.x = local[0];
                        done.y = local[1];
                        done.controller = index;
                        sendEvent(done);
                    }
                }
            }
        } else {
            auto event = focusEvent(7);
            sendEvent(event);
            resetFocus(index);
        }
        controller.drag = nullptr;
    } else if (!(inputBehavior & 1) && !hit && !controller.drag) {
        resetFocus(index);
    }
    controller.last = cursor;
}

void RetailRenderFX::updateInput(int32_t keys, int32_t index) // 0x3efced
{
    auto& controller = controllers.at(static_cast<size_t>(index));
    const RetailFxHeld focus(host, controller.focus); // counted for the length of the call (0x3efd26)
    if (!focus || !keys || controller.pressed) return;
    RetailFxEvent key = characterEvent(focus, 3, index);
    key.keys = keys;
    sendEvent(key);
    if (key.handled) return;

    const auto world = host.worldMatrix(focus);
    const float focusX = world[2], focusY = world[5];
    const auto candidates = host.findCharacters(context, "btn", 3);
    std::vector<std::array<float, 2>> places;
    for (const auto candidate : candidates) {
        const auto matrix = host.worldMatrix(candidate);
        places.push_back({matrix[2], matrix[5]});
    }
    const auto nearest = retailFxNearest(focusX, focusY, keys, places);
    std::array<RetailFxRef, 4> best{};                 // up, down, left, right
    for (size_t side = 0; side < best.size(); ++side)
        if (nearest[side] >= 0) best[side] = candidates[static_cast<size_t>(nearest[side])];
    if ((keys & 1) && best[0]) setFocus(best[0], index);
    else if ((keys & 2) && best[1]) setFocus(best[1], index);
    else if ((keys & 4) && best[2]) setFocus(best[2], index);
    else if ((keys & 8) && best[3]) setFocus(best[3], index);
    else if ((keys & 0x10) && listenerPresent) {
        playAnim(focus, "clicked");
        controller.pressed = focus;
    }
}

// The search of UpdateInput 0x3efced, on its own because MenuKeyNavigation (OG-705) asks it too.
std::array<int32_t, 4> retailFxNearest(float focusX, float focusY, int32_t keys, const std::vector<std::array<float, 2>>& places)
{
    const float weightX = (keys & 0xc) ? 1.f : 10.f;
    const float weightY = (keys & 3) ? 1.f : 10.f;
    std::array<int32_t, 4> best{-1, -1, -1, -1};       // up, down, left, right
    std::array<float, 4> distance{2147483648.f, 2147483648.f, 2147483648.f, 2147483648.f};
    for (size_t place = 0; place < places.size(); ++place) {
        const auto candidate = static_cast<int32_t>(place);
        const float dx = (places[place][0] - focusX) * weightX;
        const float dy = (places[place][1] - focusY) * weightY;
        const float d2 = dx * dx + dy * dy;
        const auto nonzero = [](float value) {
            const int32_t whole = static_cast<int32_t>(value);
            return static_cast<float>(whole < 0 ? -whole : whole) > 0.f;
        };
        if (dy < 0.f) {
            if (nonzero(dy) && d2 < distance[0]) { distance[0] = d2; best[0] = candidate; }
        }
        if (dy > 0.f) {
            if (nonzero(dy) && d2 < distance[1]) { distance[1] = d2; best[1] = candidate; }
        }
        if (dx < 0.f) {
            if (nonzero(dx) && distance[2] > d2) { distance[2] = d2; best[2] = candidate; }
        }
        if (dx > 0.f) {
            if (nonzero(dx) && distance[3] > d2) { distance[3] = d2; best[3] = candidate; }
        }
    }
    return best;
}

// ---------------------------------------------------------------- MenuManager

const std::array<const char*, retailMenuTextSlots> retailMenuTextFields{
    "Texts.txtCarName", "Texts.txtCopyright", "Texts.txtCutsceneDialog", "Texts.txtCutsceneSkipButton",
    "Texts.txtFailureEvent", "Texts.txtFailureCause", "Texts.txtFailureTouchScreen", "Texts.txtLoadingTitle",
    "Texts.txtLoadingPerc", "Texts.txtMissionObjective", "Texts.txtMissionCompleted", "Texts.txtMissionTitle",
    "Texts.txtRaceTimer", "Texts.txtSplashTouchScreen", "Texts.txtSplashMoreGames", "Texts.txtTimer",
    "Texts.txtWarning"};

const std::array<RetailMenuZone, 2> retailMenuCheatZones{{{0, 0, 100, 50}, {380, 0, 480, 50}}};
const std::array<int32_t, 8> retailMenuCheatSequence{0, 0, 1, 1, 0, 1, 1, 0};

RetailMenuManager::RetailMenuManager(RetailMenuHost& host) : host(host)
{
    textIds.fill(-1);
}

int32_t RetailMenuManager::getTextId(int32_t slot) const // 0x2e3f31
{
    return static_cast<uint32_t>(slot) > 16 ? -1 : textIds[static_cast<size_t>(slot)];
}

const char* RetailMenuManager::getText(int32_t slot) const // 0x2e3f49
{
    return static_cast<uint32_t>(slot) > 16 ? nullptr : texts[static_cast<size_t>(slot)];
}

void RetailMenuManager::setMenuFXText(RetailFxRef field, const char* text, bool html, bool shrink) // 0x2e45c5
{
    if (asianFont && shrink) {
        htmlBuffer = std::string("<font size=\"90%\">") + text + "</font>";
        host.setMenuText(field, htmlBuffer.c_str(), html);
    } else {
        host.setMenuText(field, text, html);
    }
}

bool RetailMenuManager::setText(int32_t slot, const char* text, int32_t* height) // 0x2e51fd
{
    if (static_cast<uint32_t>(slot) > 16) return false;
    const auto s = static_cast<size_t>(slot);
    if (!textFields[s]) {
        textFields[s] = host.findText(retailMenuTextFields[s]);
        if (slot == 2 && dialogBottom == -1) {
            if (!textFields[s]) throw RetailMenuError("MenuManager::setText reads a missing txtCutsceneDialog.");
            // txtCutsceneDialog: the first lookup records the field's _y.
            if (const auto y = host.textY(textFields[s])) dialogBottom = *y;
            else dialogBottom = 0;
        }
        if (!textFields[s]) return false;
    }
    const RetailFxRef field = textFields[s];
    bool format = false;
    if (!host.textVisible(field) && text) {
        ++visibleTextCount;
        host.setTextVisible(field, true);
        texts[s] = text;
        format = true;
    } else if (!host.textVisible(field)) {
        host.setTextVisible(field, text != nullptr);
        texts[s] = text;
        format = text != nullptr;
    } else if (text) {
        host.setTextVisible(field, true);
        texts[s] = text;
        format = true;
    } else {
        --visibleTextCount;
        host.setTextVisible(field, false);
        texts[s] = text;
    }
    if (!format) return true;
    setMenuFXText(field, text, true, false);
    if (height || slot == 2) {
        const int32_t textHeight = host.textHeight(field).value_or(0);
        if (height) *height = textHeight;
        if (slot == 2) {
            const int32_t padded = textHeight + 4;
            if (height) *height = padded;
            const int32_t screen = host.screenHeight();
            int32_t y = dialogBottom;
            if (padded > screen - dialogBottom) y = screen - padded;
            host.setTextY(field, static_cast<double>(y));
        }
    }
    return true;
}

bool RetailMenuManager::setText(int32_t slot, int32_t id, int32_t* height) // 0x2e564d
{
    if (static_cast<uint32_t>(slot) > 16 || getTextId(slot) == id) {
        if (id != -1) return false;
        setText(slot, static_cast<const char*>(nullptr), height);
        return true;
    }
    const char* text = id == -1 ? nullptr : host.string(id);
    if (!setText(slot, text, height)) return false;
    textIds[static_cast<size_t>(slot)] = id;
    return true;
}

bool RetailMenuManager::updateWidgetVisibility() // 0x2e49ad
{
    bool hidden = true;
    for (int32_t index = 0; index < 32; ++index) {
        if (index >= host.widgetCount() || !host.widgetPresent(index))
            throw RetailMenuError("MenuManager::updateWidgetVisibility reads a missing widget.");
        if (host.widgetVisible(index)) {
            hidden = false;
            continue;
        }
        // A hidden widget whose clip is still shown keeps the menu visible until its animation stops.
        if (!host.widgetCharacterVisible(index)) continue;
        if (host.widgetCharacterPlayState(index) == 1) host.hideWidgetCharacter(index);
        else hidden = false;
    }
    return hidden;
}

void RetailMenuManager::update() // 0x2e4e7d
{
    consumedCursorCount = 0;
    if (host.depth() > 0) {
        // __aeabi_i2d 0x2e4eaa, __aeabi_dadd 0x2e4ec0, __aeabi_d2iz 0x2e4ec4 (retail_libgcc.h).
        menuTimeMs = retailD2iz(static_cast<double>(menuTimeMs) + host.timeStamp());
        for (int32_t i = 0; i < cursorCount; ++i) cursors[static_cast<size_t>(i)].pressed = 0;
        auto ids = host.touches();
        if (cheatsUnlockAllowed && !cheatsUnlocked && !ids.empty()) {
            const auto& zone = retailMenuCheatZones[static_cast<size_t>(
                retailMenuCheatSequence[static_cast<size_t>(cheatSequenceIndex)])];
            if (host.touchInZone(zone)) {
                ++cheatSequenceIndex;
                cheatsUnlocked = cheatSequenceIndex == 8;
                host.clearTouches();
                ids = host.touches();
                if (cheatsUnlocked) {
                    if (host.depth() == host.optionSettingsDepth()) host.refreshOptionSettings();
                    host.playSound(0xd9);
                }
            } else {
                cheatSequenceIndex = 0;
            }
        }
        for (const auto id : ids) {
            int32_t slot;
            if (cursorCount <= 0) {
                slot = 0;
                if (cursorIds[0] == -1) {
                    ++cursorCount;
                    cursorIds[0] = id;
                }
            } else if (cursorIds[0] == -1) {
                slot = 0;
                ++cursorCount;
                cursorIds[0] = id;
            } else if (cursorIds[0] == id) {
                slot = 0;
            } else {
                slot = 1;
                while (slot != cursorCount) {
                    const auto current = cursorIds[static_cast<size_t>(slot)];
                    if (current == -1 || current == id) break;
                    ++slot;
                }
                if (slot > 3) continue;
                if (cursorIds[static_cast<size_t>(slot)] == -1) {
                    ++cursorCount;
                    cursorIds[static_cast<size_t>(slot)] = id;
                }
            }
            const auto touch = host.touch(id);
            auto& cursor = cursors[static_cast<size_t>(slot)];
            cursor.pressed = 1;
            cursor.x = static_cast<float>(touch.x);
            cursor.y = static_cast<float>(touch.y);
        }
        for (int32_t i = 0; i < cursorCount; ++i) host.updateCursor(cursors[static_cast<size_t>(i)], i);
        for (int32_t i = 0; i < cursorCount; ++i) {
            if (cursors[static_cast<size_t>(i)].pressed) continue;
            const auto last = static_cast<size_t>(cursorCount - 1);
            cursors[static_cast<size_t>(i)] = cursors[last];
            cursorIds[static_cast<size_t>(i)] = cursorIds[last];
            cursorIds[last] = -1;
            --cursorCount;
            --i;
        }
        if (consumedCursorCount == 0) {
            const int32_t tutorial = host.widgetCount() > 0x17 ? 23 : -1;
            if (tutorial < 0) throw RetailMenuError("MenuManager::update reads a missing tutorial widget.");
            if (host.widgetVisible(tutorial) && host.tutorialCursorPressed(tutorial)) consumeCursor();
        }
    }
    if (!allWidgetsHidden) {
        allWidgetsHidden = updateWidgetVisibility();
        if (!allWidgetsHidden) {
            // getTimeStamp 0x2e5010, __aeabi_d2iz 0x2e5014 (retail_libgcc.h), then the +0xbc object's vt+0x10 at 0x2e501e.
            host.updateMenuFX(retailD2iz(host.timeStamp()));
            return;
        }
    }
    if (visibleTextCount == 0) return;
    host.updateMenuFX(retailD2iz(host.timeStamp())); // the same 0x2e5006..0x2e501e tail
}

void RetailMenuManager::push(const char* name, bool silent) // 0x2e64bd
{
    if (!silent) host.playSound(host.depth() > 0 ? 0xde : 0xdf);
    host.pushState(name);
    allWidgetsHidden = false;
    menuTimeMs = 0;
    if (std::strcmp(name, "Map") == 0) mapView = host.depth();
    host.refreshCurrentState();
}

void RetailMenuManager::switchTo(const char* name, bool silent) // 0x2e62cd
{
    if (host.depth() <= 0 && !silent) host.playSound(0xdf);
    host.switchState(name);
    allWidgetsHidden = false;
    menuTimeMs = 0;
    if (std::strcmp(name, "Map") == 0) mapView = host.depth();
    host.refreshCurrentState();
}

void RetailMenuManager::pop(bool silent) // 0x2e6371
{
    bool leftMap = false;
    if (host.depth() > 0 && host.currentStateName() == "Map") {
        leftMap = true;
        mapView = 0;
    }
    menuTimeMs = 0;
    if (host.depth() > 0) host.popState();
    if (host.depth() > 0) host.refreshCurrentState();
    if (leftMap && !silent) host.playSound(0xda);
}

void RetailMenuManager::popTo(const char* name, bool inclusive, bool silent) // 0x2e6419
{
    while (host.depth() > 0) {
        if (host.currentStateName() == name) break;
        pop(silent);
    }
    if (inclusive) pop(silent);
}

void RetailMenuManager::popAll(bool silent) // 0x2e6461
{
    while (host.depth() > 0) pop(true);
    if (!silent) host.playSound(0xda);
}

// ---------------------------------------------------------------- pause map

std::array<int32_t, 2> retailMapScaledSize(const RetailMenuMapState& map) // Map::getScaledSize 0x2e6565
{
    const float inverse = 1.f / map.scale;
    return {static_cast<int32_t>(static_cast<float>(map.textureWidth) * inverse),
            static_cast<int32_t>(static_cast<float>(map.textureHeight) * inverse)};
}

void RetailMenuMapView::publishSource()
{
    map.source = {view.left, view.top, view.right, view.bottom};
}

void RetailMenuMapView::positionMapOnPoint(float x, float y) // 0x2e6731
{
    const float u = (x - map.worldMinX) / (map.worldMaxX - map.worldMinX);
    const float flipped = -y - map.worldMinY;
    const int32_t width = map.textureWidth, height = map.textureHeight;
    const int32_t px = static_cast<int32_t>(u * static_cast<float>(width));
    const float v = flipped / (map.worldMaxY - map.worldMinY);
    const float pyf = v * static_cast<float>(height);
    const int32_t viewWidth = view.viewWidth, viewHeight = view.viewHeight;
    int32_t left = px - viewWidth / 2;
    int32_t top = static_cast<int32_t>(pyf) - viewHeight / 2;
    if (left < 0) left = 0;
    else if (left + viewWidth > width) left = width - viewWidth;
    if (top < 0) top = 0;
    else if (top + viewHeight > height) top = height - viewWidth;
    view.right = left + viewWidth;
    view.bottom = top + viewHeight;
    view.left = left;
    view.top = top;
    view.zoom = 1.f;
    map.scale = view.zoom;
    map.offsetX = 0;
    map.offsetY = 0;
    publishSource();
}

void RetailMenuMapView::initMap() // 0x2e7165
{
    int32_t width = 0, height = 0;
    host.screenDimensions(width, height);
    view.viewWidth = height;
    view.viewHeight = height;
    view.screenOffset = width - height;
    view.maxZoom = static_cast<float>(map.textureWidth) / static_cast<float>(view.viewWidth);
    map.rotation = 0;
    map.viewX = view.screenOffset;
    map.viewY = 0;
    auto position = host.playerPosition();
    const bool vehicle = host.playerInVehicle();
    if (vehicle) position = host.vehiclePosition();
    positionMapOnPoint(position.x, position.y);
    auto direction = host.playerDirection();
    if (vehicle) direction = host.vehicleDirection();
    const float dot = direction.x * 0.f + direction.y + direction.z * 0.f;
    const float length = static_cast<float>(std::sqrt(static_cast<double>(
        direction.x * direction.x + direction.y * direction.y + direction.z * direction.z)));
    float cosine = dot / length;
    if (cosine < -1.f) cosine = -1.f;
    if (!(cosine < 1.f)) cosine = 1.f;
    float angle = std::acos(cosine);
    if (!(direction.x > 0.f)) angle = -angle;
    marker.heading = angle;
}

void RetailMenuMapView::scrollMap(const TouchPoint& first) // 0x2e6865
{
    const int32_t dx = view.lastX - first.x, dy = view.lastY - first.y;
    const auto size = retailMapScaledSize(map);
    view.left += dx;
    view.right += dx;
    view.top += dy;
    view.bottom += dy;
    if (dx + view.left <= 0) {
        view.left = 0;
        view.right = view.viewWidth;
    } else if (dx + view.right >= size[0]) {
        view.right = size[0];
        view.left = size[0] - view.viewWidth;
    }
    if (dy + view.top <= 0) {
        view.top = 0;
        view.bottom = view.viewHeight;
    } else if (dy + view.bottom >= size[1]) {
        view.bottom = size[1];
        view.top = size[1] - view.viewHeight;
    }
    publishSource();
    view.lastX = first.x;
    view.lastY = first.y;
}

void RetailMenuMapView::zoomMap(const TouchPoint& first, const TouchPoint& last) // 0x2e6db1
{
    const float fy = static_cast<float>(first.y - last.y);
    const float fx = static_cast<float>(first.x - last.x);
    const int32_t distance = static_cast<int32_t>(std::sqrt(fx * fx + fy * fy));
    int32_t delta = distance - view.pinch;
    if (delta < 0) delta = -delta;
    const float previous = view.zoom;
    if (distance < view.pinch) {
        view.zoom = previous + static_cast<float>(delta) * view.zoomSpeed;
        if (view.zoom >= view.maxZoom) view.zoom = view.maxZoom;
    } else if (distance > view.pinch) {
        view.zoom = previous - static_cast<float>(delta) * view.zoomSpeed;
        if (view.zoom <= view.minZoom) view.zoom = view.minZoom;
    }
    view.pinch = distance;
    if (view.zoom == previous) {
        map.scale = view.zoom;
        return;
    }
    const int32_t viewWidth = view.viewWidth, viewHeight = view.viewHeight;
    const float textureWidth = static_cast<float>(map.textureWidth);
    const float oldInverse = 1.f / previous;
    const float textureHeight = static_cast<float>(map.textureHeight);
    const float newInverse = 1.f / view.zoom;
    const int32_t newWidth = static_cast<int32_t>(textureWidth * newInverse);
    const int32_t newHeight = static_cast<int32_t>(textureHeight * newInverse);
    const int32_t halfHeight = viewHeight / 2, halfWidth = viewWidth / 2;
    const int32_t centerY = static_cast<int32_t>(static_cast<float>(newHeight) *
        (static_cast<float>(halfHeight + view.top) / (oldInverse * textureHeight)));
    const int32_t centerX = static_cast<int32_t>(static_cast<float>(newWidth) *
        (static_cast<float>(halfWidth + view.left) / (textureWidth * oldInverse)));
    view.left = centerX - halfWidth;
    view.top = centerY - halfHeight;
    view.right = viewWidth + view.left;
    view.bottom = viewHeight + view.top;
    if (view.left <= 0) {
        view.left = 0;
        view.right = viewWidth;
    } else if (newWidth <= view.right) {
        view.right = newWidth;
        view.left = newWidth - viewWidth;
    }
    if (view.top <= 0) {
        view.top = 0;
        view.bottom = viewHeight;
    } else if (!(newHeight > view.bottom)) {
        view.top = newHeight - viewHeight;
        view.bottom = newHeight;
    }
    publishSource();
    map.scale = view.zoom;
}

void RetailMenuMapView::updateMap() // 0x2e6fe1
{
    std::vector<TouchPoint> points;
    for (const auto& touch : host.touches()) {
        if (touch.originX > view.screenOffset && touch.originX < view.screenOffset + view.viewWidth &&
            touch.originY > 0 && touch.originY < view.viewHeight)
            points.push_back({touch.x, touch.y});
    }
    const auto count = static_cast<int32_t>(points.size());
    if (count == view.mode) {
        if (count == 1) scrollMap(points.front());
        else if (count == 2) zoomMap(points.front(), points.back());
        return;
    }
    view.mode = count;
    if (count == 1) {
        view.lastY = points.front().y;
        view.lastX = points.front().x;
    } else if (count == 2) {
        const float fy = static_cast<float>(points.front().y - points.back().y);
        const float fx = static_cast<float>(points.front().x - points.back().x);
        view.pinch = static_cast<int32_t>(std::sqrt(fx * fx + fy * fy));
    }
}

void RetailMenuMapView::updateMarkers() // 0x2e6949
{
    auto position = host.playerPosition();
    if (host.playerInVehicle()) position = host.vehiclePosition();
    const float u = (position.x - map.worldMinX) / (map.worldMaxX - map.worldMinX);
    const float v = (-position.y - map.worldMinY) / (map.worldMaxY - map.worldMinY);
    const auto size = retailMapScaledSize(map);
    const int32_t px = static_cast<int32_t>(static_cast<float>(size[0]) * u);
    const float pyf = static_cast<float>(size[1]) * v;
    bool visible = false;
    if (px >= view.left) {
        const int32_t py = static_cast<int32_t>(pyf);
        if (py >= view.top && px <= view.right && py <= view.bottom) {
            marker.x = view.screenOffset - view.left + px;
            marker.y = py - view.top;
            visible = true;
        }
    }
    marker.visible = visible;
    for (const auto& [object, flagged] : host.trackedObjects())
        if (flagged) host.updateTrackedFrame(object);
}

// ---------------------------------------------------------------- Shop

void retailShopTrigger(RetailShop& shop, RetailShopHost& host, bool triggered) // 0x305e29
{
    if (!(shop.flags & 2)) return;
    shop.triggered = triggered;
    if (!triggered) return;
    switch (host.metatype()) {
    case retailShopCarRentalMetatype:
        host.pushCarRentalMenu();
        host.recordShopCarRental(shop.id);
        return;
    case retailShopWeaponMetatype:
        host.pushWeaponShopMenu();
        host.recordShopWeapon(shop.id);
        return;
    case retailShopCarRepairMetatype:
        break;
    default:
        return;
    }
    if (!host.playerHasVehicle()) return;
    const int32_t health = host.vehicleHealth();
    if (health == host.vehicleMaxHealth()) {
        host.scriptMessage(0x302d);
        return;
    }
    if (host.vehicleMaxHealth() <= 0) return;
    const int32_t price = host.vehicleRepairPrice();
    const int32_t maximum = host.vehicleMaxHealth();
    const int32_t current = host.vehicleHealth();
    const int32_t divisor = host.vehicleMaxHealth();
    const int32_t cost = static_cast<int32_t>(static_cast<uint32_t>(price) *
        static_cast<uint32_t>(maximum - current)) / divisor;
    if (!host.richAsCroesus() && cost > host.playerCash()) {
        host.scriptMessage(0x302c);
        return;
    }
    host.setRepairCost(cost);
    host.pushCarRepairMenu();
}

void retailShopUpdate(RetailShop& shop, RetailShopHost& host, int32_t elapsed) // 0x305f5d
{
    host.checkpointUpdate(elapsed);
    if (!(shop.flags & 2)) return;
    const auto distance2 = [](const RetailMapVector& a, const RetailMapVector& b) {
        const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
        return dx * dx + dy * dy + dz * dz;
    };
    if (host.metatype() != retailShopCarRepairMetatype) {
        if (host.playerClosestShopIsThis()) return;
        const float radius2 = static_cast<float>(shop.radius * shop.radius);
        const auto player = host.playerPosition();
        const auto position = host.shopPosition();
        if (radius2 > distance2(player, position)) host.setClosestShop();
        return;
    }
    if (!(host.playerFlags() & 0x400) || !host.playerDriving() || !host.playerHasVehicle()) return;
    const auto vehicle = host.vehiclePosition();
    const auto position = host.shopPosition();
    const int32_t d2 = static_cast<int32_t>(distance2(vehicle, position));
    if (d2 < shop.radius * shop.radius) {
        if (!shop.triggered) retailShopTrigger(shop, host, true);
    } else if (shop.triggered) {
        retailShopTrigger(shop, host, false);
    }
}
