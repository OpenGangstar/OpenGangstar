#pragma once

// OG-763: the skip button of the intro movie, and the tap that ends the splash (STATE_MACHINE.md "The input before the menu").
//
// The movie is not the native library's: GSMoviePlayer::update 0x2e328c calls GLMediaPlayer.loadMovie, which starts the
// activity MyVideoView (classes.dex) over the game, and GSSplash waits for GLMediaPlayer.isVideoDone. MyVideoView's rules:
//   onTouchEvent            a finger that comes down after the first 7000 ms (ENALESKIPTIME) shows the skip button, the next one
//                           hides it. Before, a finger does nothing.
//   MyVideoView$9.onClick   the skip button ends the movie: the same three steps as onCompletion
//   onKeyUp(KEYCODE_BACK)   VideoPause: the task goes to the background; the movie goes on from its position on return
//   onKeyDown / onKeyUp of KEYCODE_MENU: nothing
//   onWindowFocusChanged    without the focus VideoPause, and the button is hidden
// Nothing of it is saved: every start of the program has the whole movie and the same 7 seconds.
#include "session_ui_draws.h"

#include <array>
#include <optional>

class StartupMovieSkip {
public:
    static constexpr double enableSkipMs = 7000; // ENALESKIPTIME 0x1b58
    // The layout videoview.xml: a row of ImageButtons (wrap_content) in the middle of a strip over the whole width at the
    // bottom, whose background is #88aaaaaa. The picture skip.png has 25 x 25 dip. The frame around it is Android's own, not
    // in the package: 10 and 7.5 dip here. One dip is one unit of the 854 x 480 device's screen (569 x 320).
    static constexpr float buttonWidth = 45, buttonHeight = 40, pictureSize = 25;

    bool shown() const { return visible; }
    // A finger on the screen beside the button, with the movie at `positionMs`.
    void tap(double positionMs)
    {
        if (positionMs > enableSkipMs) visible = !visible;
    }
    void hide() { visible = false; }
    // The button on the width x height touch screen (left, top, right, bottom); none while it is hidden.
    std::optional<std::array<float, 4>> region(float width, float height) const
    {
        if (!visible) return std::nullopt;
        return std::array<float, 4>{(width - buttonWidth) / 2, height - buttonHeight, (width + buttonWidth) / 2, height};
    }
    // The strip and the button over the movie, for a screen of width x height units. The picture is drawn here (a triangle to
    // the right and a bar): skip.png is in the APK, not in the game data.
    void draw(SessionUiDraws& frame, float width, float height) const
    {
        const auto at = region(width, height);
        if (!at) return;
        const float x = float(frame.width()) / width, y = float(frame.height()) / height;
        const auto rectangle = [&](float left, float top, float right, float bottom, std::array<float, 4> color) {
            SessionUiDraws::Fill fill;
            fill.multiply = color;
            frame.beginTriangles(fill, {});
            frame.triangle({left * x, top * y}, {right * x, top * y}, {left * x, bottom * y});
            frame.triangle({right * x, top * y}, {right * x, bottom * y}, {left * x, bottom * y});
        };
        const auto [left, top, right, bottom] = *at;
        rectangle(0, top, width, height, {2.f / 3, 2.f / 3, 2.f / 3, 8.f / 15}); // #88aaaaaa
        rectangle(left + 2, top + 2, right - 2, bottom - 2, {0.35f, 0.35f, 0.35f, 1});
        rectangle(left + 3, top + 3, right - 3, bottom - 3, {0.87f, 0.87f, 0.87f, 1});
        const float pictureLeft = left + (buttonWidth - pictureSize) / 2, pictureTop = top + (buttonHeight - pictureSize) / 2;
        const std::array<float, 4> blue{0.16f, 0.42f, 0.78f, 1};
        SessionUiDraws::Fill fill;
        fill.multiply = blue;
        frame.beginTriangles(fill, {});
        frame.triangle({(pictureLeft + 2) * x, (pictureTop + 2) * y}, {(pictureLeft + 17) * x, (pictureTop + pictureSize / 2) * y},
                       {(pictureLeft + 2) * x, (pictureTop + pictureSize - 2) * y});
        rectangle(pictureLeft + 18, pictureTop + 2, pictureLeft + 22, pictureTop + pictureSize - 2, blue);
    }

private:
    bool visible = false; // MyVideoView.flagButton, inverted
};

// GSSplash::update 0x2e3830: TouchScreenBase::isRegionPressed over rect(0, 0, 480, 320) (0x2e3878..0x2e388e). The device screen
// of an 854 x 480 surface is 569 x 320: a finger on its right strip is outside and does nothing. The bounds belong to it
// (0x34c968).
class StartupSplashTap {
public:
    // One pointer event since the splash is up. True when it ends the splash. A finger from before does not count:
    // GSSplash::ctor 0x2e37d8 clears the touch screen.
    bool pointer(short x, short y, bool down, bool motion)
    {
        if (!down) finger = false;
        else if (!motion) finger = true;
        return finger && x >= 0 && x <= 480 && y >= 0 && y <= 320;
    }

private:
    bool finger = false;
};
