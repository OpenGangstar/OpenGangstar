# Lost swapchains, surfaces and devices (OG-648)

A resized, minimised or moved window, a sleeping display, a changed display mode and a restarted driver make Vulkan calls
fail. The game used to end with the VkResult. It now gets the picture back and goes on (`recoverVulkan` in `vulkan.cpp`,
`vulkan_recovery.h`).

## What each result does

| Result | Effect |
| --- | --- |
| `VK_SUBOPTIMAL_KHR` | the picture was shown; a new swapchain only if the surface's size or transform is another one now |
| `VK_ERROR_OUT_OF_DATE_KHR`, `VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT` | a new swapchain (the port asks for no exclusive full screen, so the second one should not come) |
| `VK_ERROR_SURFACE_LOST_KHR`, `VK_ERROR_NATIVE_WINDOW_IN_USE_KHR`, `VK_ERROR_INITIALIZATION_FAILED` of a new swapchain | a new surface and swapchain |
| `VK_ERROR_DEVICE_LOST` | a new instance, surface, device and swapchain, and every texture, buffer and pipeline again |
| out of memory, any other error | the program ends with the error report (README.md "When the game stops with an error"), which names the result |

| Call | What it can return | Where |
| --- | --- | --- |
| `vkGetPhysicalDeviceSurfaceCapabilitiesKHR` | surface lost, out of memory; an extent of 0 x 0 | `surfaceCapabilities` |
| `vkCreateWin32SurfaceKHR` | out of memory | `createSurface` |
| `vkCreateDevice` | device lost, initialization failed, out of memory | `openDevice` |
| `vkCreateSwapchainKHR` | device lost, surface lost, window in use, initialization failed, out of memory | `createSwapchain` |
| the image, memory, view and framebuffer calls behind the session's picture | device lost, out of memory | `SessionPicture::buildTargets` |
| `vkAcquireNextImageKHR` | suboptimal, out of date, surface lost, device lost, full screen lost, out of memory | `beginFrame` |
| `vkQueueSubmit` | device lost, out of memory | `finishFrame`, `submitAndWait` (texture uploads) |
| `vkQueuePresentKHR` | as the acquisition | `finishFrame` |
| `vkQueueWaitIdle`, `vkDeviceWaitIdle` | device lost, out of memory | `finishFrame`, `submitAndWait`, the menu text layer; the ones before a destruction ignore it |

All presenting paths end in `beginFrame` and `finishFrame`: `SessionPicture::show` for the logo, the intro movie, the splash,
the main menu, the loading screens and the retail session (OG-752, OG-755), and `presentCity` for CityRender.

## A frame

- Every frame starts with `prepareFrame`. It makes again what the last calls lost, before anything is measured or
  recorded with the window's size.
- A result inside a frame is only noted. The frame is finished without being shown and the game's own update runs to its
  end, so no step of the game is lost or done twice. A frame without an image is recorded for the old targets and not
  submitted.
- The time limit is 30 seconds while the window has an area. After it the program ends with the error report. A lost
  surface or device is looked for four times a second. Closing the window meanwhile ends the program as always.
- The time that a recovery takes is no time of the game. Neither is the time in which the player moves the window: Windows
  keeps the program in a loop of its own then.
- No wait is without an end. `vkAcquireNextImageKHR` gets one second; after `VK_TIMEOUT` the frame is not shown and the next
  one asks again. `vkQueueWaitIdle` and `vkDeviceWaitIdle` take no time limit, but the specification ("Lost Device") has
  them return in finite time also when the device is lost.

## Semaphores

The queue is idle after each frame, so nothing but the presentation engine can still use an object. A presentation waits
for the semaphore of its swapchain image. As the Khronos guide "Swapchain Semaphore Reuse" says, that one is free only
when the same image has been acquired again and the semaphore of that acquisition has been waited for: the return of
`vkAcquireNextImageKHR` alone does not mean that the presentation engine is done with the image. A replaced swapchain is
therefore handed over as `oldSwapchain` and kept with its semaphores until a frame has been drawn into an image of the new
one that was presented before (`SwapchainHistory`). A window that changes in every frame never gives that proof; more than
eight replaced swapchains are not kept, the oldest goes when the queue is idle. The specification leaves no proof either when
the surface or the device goes: they are destroyed when the queue is idle. `VK_EXT_swapchain_maintenance1` has a fence for
that case. The port does not use the extension. A failed `vkCreateSwapchainKHR` retires the old swapchain all the same, so
it is not handed over a second time. The implementation may then free its images too, so no frame is recorded for them:
the frame waits for the new swapchain. A `vkQueuePresentKHR` that returns out of date or surface lost still waits for its
semaphore.

## Minimised, and without the focus

The original stands still while it is hidden: `onPause` and a lost window focus stop the sounds and call `appPause`
0x2d2731, whose `Application::Pause` 0x2d4269 also saves (MENUS.md on `Application::Resume`).

- **Without the focus, minimised, locked or asleep** the application is paused, as the original's (OG-724;
  STATE_MACHINE.md "Pause and resume"). A 16 ms timer looks for the window; the processor has nothing to do. The time that
  passed is none of the game's.
- **The pause does not wait for the display device**, the resume does: `Application::Resume` runs in the first frame in
  which the window has an area and the device is back. The 30 seconds below do not run while the player is away. A loss
  of the focus inside a frame that waits for the device is answered after that frame; until then the sounds go on.
- **Automated runs** are not paused by these messages. Minimised, or while there is nothing to draw on, they stand still
  without a pause: the sounds stop within 0.3 s, when their queued buffers are played, and go on from there.
- A program that is started without an area waits for one.

## A lost device

The device is rebuilt, because everything on it has a source in memory or in the game data:

- the model textures are read from the game data again (`prepareCityMaterialTextures`);
- the HUD, caption and portrait textures keep their pixels (`CityTexture::source`);
- the geometry is `CityRender::vertices` and `CityRender::indices`, with the last pose of everything that moves;
- the retail session's `SessionFrameRenderer` is built again from the session, with the driver state that lasts from frame
  to frame;
- `SessionPicture` makes its picture and the 2D renderer's objects again, and the next frame's draws upload the textures they
  need: a draw names its pixels in memory. When only the surface or the window's size changed, the picture and the
  framebuffers over it are made again and the pipelines, the geometry and the textures stay.

The pictures after it are the same to the last byte as without the loss (`vulkan_recovery` below). It takes about a second.

Limits: after a driver reset Windows may refuse a new device for a while. The game tries for 30 seconds and then ends with
the error report. It does not save at that moment: the original saves only in `Application::Pause` and at its own save
points, and a lost device is neither, so the player continues from the last save. A real driver restart was
never provoked. The tests inject the results.

## Tests

`OPENGANGSTAR_VULKAN_FAULTS` makes calls fail (off without it). It is a list of `<call>:<frame>:<result>[*<times>]`, for
example `present:60:deviceLost,createDevice:61:deviceLost*2`. Calls, results and the entries that change the game's own
window (`window:30:640x360`, `window:50:minimize`, `window:60:restore`) are in `vulkan_recovery.h`. A presentation, a wait
and the creation of a swapchain do their work before the result is replaced (a made swapchain is destroyed; the old one is
retired all the same), the others are not called. Frames count from 1 over the whole run: logo, movie,
splash and menu are 1 to 4 in a smoke test. Each injected result, each loss and each recovery is a line on stderr.

- `vulkan_recovery`: the results, their names, the switch, and what `SwapchainHistory` hands over, keeps and gives back.
- `vulkan_recovery_city`, `vulkan_recovery_session` (`tests/vulkan_recovery.cmake`): every result in every presenting path,
  losses during a recovery, the window's changes. The output and the pictures must be those of a run without them.
- `vulkan_recovery_validation_city`, `vulkan_recovery_validation_session`: a mix of all under
  `VK_LAYER_KHRONOS_validation`, without an error.

## The desktop of an automated run (OG-749)

A window that is shown with `SW_SHOWNOACTIVATE` and has `WS_EX_NOACTIVATE` still took the foreground when it was minimised
and restored. An automated run therefore opens its window on a Windows desktop of its own (`CreateDesktopW`,
`SetThreadDesktop`; private_desktop.h), named `OpenGangstar-<process id>`. Nothing on it can reach the user's windows, the
keyboard or the mouse. Swapchains, pictures, sound and the frame clock are the same there, and the logs of the session
smokes did not change.

- A run is automated with any `--*-smoke-test`, with `OPENGANGSTAR_BACKGROUND_WINDOW=1`, `OPENGANGSTAR_FRAME_DUMP` or
  `OPENGANGSTAR_VULKAN_FAULTS`, or when its output or its errors go to a disk file. Its window cannot be seen; a run without
  a smoke option says so on stderr. `OPENGANGSTAR_BACKGROUND_WINDOW=0` shows the window of such a run, but not of a smoke
  test. A command that takes the output through a pipe, as the Launcher does, is no automated run.
- When Windows refuses the desktop the run ends with the reason and exit code 1. It never opens its window elsewhere.
- The desktop goes with its last user: at the end of the run, or with the process after a crash or a kill.
- `GetForegroundWindow` is never the window of such a run, so it does not read the gamepad.
- No error dialog opens in an automated run, with `--error-dialog` neither: nobody could answer it.
- A graphics driver's own threads may keep a hidden window on the user's desktop. It is never shown.

`private_desktop` tests the desktop, a refused one, and its end after a crash and a kill.
