# West Coast Hustle on x86-64 Windows

The [migration report](MIGRATION.md) is the record of the change to 64 bits.

The Win32 target builds a native executable from port code and portable C++
from the West Coast Hustle submodule. The executable checks the game data
header and presents the Gameloft logo, intro video, and retail splash in a
native Win32 window using a Vulkan swapchain. After the intro's first 7 seconds, a click shows
its skip button at the bottom and a click on the button ends the intro. Enter, Space or the gamepad's A do both.
Click the splash to play the
retail fade into the menu artwork. The primary button clips respond to the
mouse. New Game and Continue then play the game. [STATUS.md](STATUS.md) says what works, how it was checked and
what is open.

Install Git, CMake 3.24 or newer, Visual Studio with the Desktop development
with C++ workload, and the Vulkan SDK headers and `glslc`. Running the executable requires a GPU
driver that exposes 64-bit Vulkan and Windows Media Foundation for the intro
decoder. The build uses the Windows Vulkan loader
at runtime, so it can use headers from an SDK that ships only x64 libraries.

Initialize the game checkout once. In the launcher,
choose **Windows x86-64 (Vulkan)**, select your retail game data ZIP or extracted
folder, and click **Play on Windows**. Play builds the executable if there is none.
When a source file is newer than the executable, for example after an update, the Launcher says so and names
**Build for Windows**. It builds only when you click that, and Play starts the executable as it is. A folder
without the sources shows no such notice. The commands below
show the setup, command-line build, and run from the OpenGangstar repository root.

```powershell
git -c core.longpaths=true submodule update --init --recursive
cmake -S port -B port/build/x64 -A x64
cmake --build port/build/x64 --config Release
& .\port\build\x64\Release\gangstar-wch.exe 'C:\path\to\gameloft\games\gangstar'
```

## Running the program

Pass the extracted data directory containing `Version_pycst.bin`, `system_pycst.bin`,
`gameloft_logo_01.bsprite`, `gameloft_logo_01.bmp`, `intro.mp4`, `newmenu.swf`, and
the four bitmaps exported by that SWF.
Append `--smoke-test` to present the logo, first video frame, and splash
without waiting through the intro.
Use `--opening-smoke-test` to also start New Game without sound, play the first 686 updates of the
opening cinematic, compare its pictures' draws, the HUD and the materials with their recorded values, and exit.
The other `--...-smoke-test` options play one part of the game each; an unknown option names them all. A smoke test that
saves needs a new, empty `--save-dir`. `--retail-session` chose the complete game when the program had a second one. It does
nothing now; the Launcher passes it, so that a program older than the Launcher starts the complete game too.
Click Skip or press Esc during the New Game startup cinematic to move to
the first mission's opening.
Use `--language english`, `french`, `german`, `italian`, `japanese`, or
`spanish` to select the retail menu and dialogue language. English is the
default. Keep `fontall.ttf` in the resource directory for Japanese menu glyphs.
Windows uses `%LOCALAPPDATA%\OpenGangstar\Saves` for writable save files.
Use `--save-dir <folder>` to override it with a directory outside the retail
game data. The game is saved in `Gangstar2.sav` and the options in `Gangstar2.preferences`. An `OpenGangstar.sav` in the same
folder is of the shorter game that older versions also had. The program neither reads nor changes it.
`python -I launcher/test_launcher.py` tests the Launcher without showing a window.
The port builds without the Android APK or ARM toolchain.
CMake applies the Win32 compatibility patches to copies of the state-machine
and touch sources in the build directory.
CMake downloads and verifies pinned zlib, GameSWF, libogg, libvorbis, and
historical Box2D 2.0.1
source archives on the first build. The Win32 build uses static libraries.
The [physics dependency report](PHYSICS_DEPENDENCY.md) records the engine tests.

To inspect a texture from the HTC asset set, append
`--texture 00906_exp.tga`. These files contain DDS images with ATC explicit
alpha compression. The port decodes the base mip level and displays its
transparency over a checkerboard. The same option opens uncompressed retail
bitmaps such as `gameloft_logo_01.bmp` and PNG assets using Windows Imaging
Component.

## When the game stops with an error

The reason goes to three places:

- **stderr**, as before. The Launcher shows it in its log box, with the exit code (1 for an error, 3 for a stop while
  the game closes or in a failed check, a large number for a crash).
- **A log file beside the save data**: `OpenGangstar-errors.log` in the `--save-dir` folder, else in
  `%LOCALAPPDATA%\OpenGangstar\Saves`. Each line is the local time and the reason, and nothing else about the player or
  the computer. A crash leaves the exception code and its address in the program. At 64 KiB the file becomes
  `OpenGangstar-errors.old.log`, which replaces the one before it. A smoke test without `--save-dir` writes no file.
- **A dialog**, only for a player: when the command line holds no option, as after a double click, when the game data
  folder is dropped on `gangstar-wch.exe`, and its output goes to no file or pipe; and with `--error-dialog`. The
  Launcher takes the output, so its log box shows the reason instead. A crash shows none.

No dialog appears with any smoke test option, with any other option unless `--error-dialog` is there too, with
`OPENGANGSTAR_BACKGROUND_WINDOW=1`, `OPENGANGSTAR_FRAME_DUMP`, `OPENGANGSTAR_VULKAN_FAULTS` or
`OPENGANGSTAR_AUDIO_FAULTS`, or with
`OPENGANGSTAR_ERROR_DIALOG=0`. All of these but the last also count as automated: the window opens on a Windows desktop of
its own, where nobody sees it and it cannot take the foreground, and the game plays no sound
([VULKAN_RECOVERY.md](VULKAN_RECOVERY.md)). The same goes
for a run whose output is redirected to a file: to play and keep a log, set `OPENGANGSTAR_BACKGROUND_WINDOW=0`. `OPENGANGSTAR_ERROR_DIALOG=print` writes the dialog's
text to stderr instead (`tests/error_report.cmake`). The C runtime's own message boxes are off, and every test program
links `tests/quiet_crt.cpp`, so a failed assertion there ends the program with exit code 3 and its text on stderr.

## Original startup

The Android JNI bridge calls `appInit` and `appRun`. The recovered startup
path creates an Irrlicht device, then calls `Application::InitWin32` to set up
the resource filesystem, touch input, and accelerometer before calling
`Application::Init`. The frame path ticks Irrlicht's timer before calling
`Application::Update`. The Windows port replaces the JNI bridge and the graphics driver;
[WORLD_LOAD.md](WORLD_LOAD.md) and [SCENE_MANAGER.md](SCENE_MANAGER.md) describe the native counterparts.

The startup logo uses frame zero from the original sprite atlas at the position
specified by `Application::LogoDraw`. The port uploads the atlas to a Vulkan
image and blits its sprite regions onto the swapchain image in draw order.
The recovered `StateMachine` dispatches the startup frame's update and draw
callbacks. The Win32 timer approximates the original 100-frame hold using the
game loop frame rate defined in `system_pycst.bin`.
On Windows the state stack uses native C++ allocation in place of the
Android STLport dependency.

Media Foundation decodes the original MPEG-4 video and AAC audio. Win32
plays PCM audio through the default output. Vulkan presents letterboxed video
frames against the audio playback clock. If the audio output is unavailable,
video uses the Win32 timer.

The startup path follows the `widgetSplash` placement in `newmenu.swf` to
its `show` and `hide` frames and resolves the bitmap shapes through the
movie's exports. The port rounds placement translations to the nearest pixel
on the 480 × 320 stage. The fade uses the SWF frame rate and opacity values.

After the fade, the single-threaded
[GameSWF core](https://github.com/killerdevildog/gameswf/tree/6385d75c9c02c0e4059ce8629854406c3fa9063d)
loads `newmenu.swf` and advances `widgetMainMenu`. The Win32 target excludes
the upstream SDL and OpenGL backends. The port shows the main-menu widget
and hides the other screens placed on the same SWF timeline. GameSWF binds
the four external retail bitmaps by their exported character IDs and preserves
their alpha channels.
The GameSWF adapter gives menu shapes, bitmap fills, and masks to Vulkan, which draws them at the window's size.
The SWF's HTML text fields can resolve the GROBOLDpro face from the retail
`font02.ttf` resource when it is present. With `menu.english` present, the main
buttons use the original English labels. Continue is disabled while there is no save. Windows rasterizes the glyphs, and Vulkan draws them.

New Game loads the world in the original's steps ([WORLD_LOAD.md](WORLD_LOAD.md)) and runs the original scripts
([SCRIPT_VM.md](SCRIPT_VM.md)). [CONTROLS.md](CONTROLS.md), "Keyboard and gamepad", has the whole table of keys: WASD or the arrow
keys walk and steer, E enters and leaves a car, F attacks, Q locks a target, Tab changes the weapon, R turns the radio on and
off, and `[` and `]` change its station.

The main menu and its
Options, Language and confirmation screens are the original touch menus:
click their buttons with the mouse, or use the arrow keys and Enter, or the
D-pad or left stick and A. The original has no key focus for its menus (on
Android its hardware keys only post touches), so this is a Windows addition
(CONTROLS.md "The menus by keyboard and gamepad"). B or Esc is the Android back key: on an
Options or confirmation screen it presses the screen's back button, and on
the main menu itself it does nothing. Esc and B are
the Android Back key and the Applications key and Start the Android Menu key
in game too: Menu or Back pauses, Back leaves a pause submenu, and Back on
the pause map asks to quit (MENUS.md "Android Back and Menu keys"). There
Enter, Space or A also closes a caption or continues a dialog.

The Windows resource filesystem implements the recovered `FileSystemBase`
and `IFileStream` interfaces. Startup reads the version header and textures
through that filesystem using names relative to the extracted data folder.
The resource filesystem is read-only.

Win32 mouse presses, drags, releases, and capture loss feed the recovered
`TouchScreenBase` interface in landscape coordinates. The splash consumes
a new press after the intro finishes, but not on the right strip of the window (STATE_MACHINE.md "The input before the menu"). After the fade, GameSWF receives pointer
events in stage coordinates and uses the retail button frame labels for focus,
selection, and release.
