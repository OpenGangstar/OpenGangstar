#pragma once

// OG-283a: the native owner of GS3DStuff's two screen-orientation class statics, which the original keeps in
// .data for the whole process (application-wide, not per GS3DStuff state or world session):
//
//   GS3DStuff::s_orientation 0x4b539c  int, .data initial value 3
//   GS3DStuff::b_isAutoOri   0x4b53a0  byte, .data initial value 1 (read with ldrb, stored 0 with strb)
//
// Every reader and writer in libsanangeles.so (GOT slots 0x4b2fc8 / 0x4b25bc, GOT-relative literals 0x2f80 /
// 0x2574):
//
//   GS3DStuff::SetCurrentOrientation 0x2dc289          s_orientation = o; Application::GetInstance()->+0x24
//                                                       IrrlichtDevice vt+0x18 (getVideoDriver) driver vt+0x19c
//                                                       setOrthoOrientation(s_orientation), then vt+0x1a4
//                                                       setOrientation3D(s_orientation) (each a reload)
//   Menus::OptionGameSettings::GetOrientation 0x2e7355 b_isAutoOri ? 2 : (s_orientation == 3 ? 0 : 1)
//   Menus::OptionGameSettings::SetOrientation(int) 0x2e7611 -> SetOrientation(eOrientation) 0x2e75f1:
//                                                       SetCurrentOrientation(0), b_isAutoOri = 0; the argument
//                                                       is not read
//   CDrivingControlHandler::onEvent 0x32dbbc           reads s_orientation (K44 RetailWorldControlsUi::orientation)
//   TouchScreenBase::ConvertCoord 0x34c33d             reads s_orientation (1 / 2 / 3 rotate the touch point)
//   TouchScreenIPhone::OnEvent 0x34cef1                reads s_orientation (1 mirrors the touch point)
//
// The two OptionGameSettings callers are Preferences::SampleAndSave 0x3439e6 / LoadAndApply 0x343b84 (K41
// RetailWorldPreferences) and Application::InitWin32 0x2d588c / 0x2d5890, which runs
// SetOrientation(GetOrientation()) right after Application::Init: the original Win32 build therefore runs with
// s_orientation 0 (no rotation) and b_isAutoOri 0.
//
// The driver is the application's CCommonGLDriver orientation state (RetailVideoDriverOrientation, K02:
// setOrthoOrientation 0x2c460d stores +0x4bc, setOrientation3D 0x2c4625 stores +0x4c0). The application owns one
// RetailGS3DOrientation next to its RetailVideoDriverState and lends it to K41 / K44.
//
// TouchScreenBase::ConvertCoord is the original source compiled natively under
// games/gangstar-wch-patches/0003-win32-touch.patch, whose _WIN32 body is the identity ("the Windows input adapter
// supplies landscape coordinates"). That is ConvertCoord's s_orientation 0 path (no case matches), the value
// Application::InitWin32 leaves; TouchScreenIPhone (the iPhone panel) has no PC equivalent and is not built.

#include <cstdint>

struct RetailVideoDriverOrientation;

class RetailGS3DOrientation {
  public:
    explicit RetailGS3DOrientation(RetailVideoDriverOrientation &driver) : driver(driver) {}
    RetailGS3DOrientation(const RetailGS3DOrientation &) = delete;
    RetailGS3DOrientation &operator=(const RetailGS3DOrientation &) = delete;

    // GS3DStuff::s_orientation 0x4b539c / b_isAutoOri 0x4b53a0.
    std::int32_t orientation() const { return currentOrientation; }
    bool autoOrientation() const { return isAutoOri; }

    // GS3DStuff::SetCurrentOrientation 0x2dc289.
    void setCurrentOrientation(std::int32_t orientation);
    // Menus::OptionGameSettings::GetOrientation 0x2e7355.
    std::int32_t optionOrientation() const;
    // Menus::OptionGameSettings::SetOrientation(int) 0x2e7611 (-> 0x2e75f1); the argument is not read.
    void setOptionOrientation(std::int32_t value);
    // Application::InitWin32 0x2d588c / 0x2d5890, right after Application::Init:
    // SetOrientation(GetOrientation()). appInit 0x2d27e2 runs InitWin32 on every start, so the .data state
    // (3 / auto) is never seen by a frame; the application calls this at its InitWin32 point.
    void initWin32();

  private:
    RetailVideoDriverOrientation &driver;
    std::int32_t currentOrientation = 3; // .data 0x4b539c
    bool isAutoOri = true;               // .data 0x4b53a0
};
