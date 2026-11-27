# Navlib 3D mouse — design

## Intent
- Ticket #53: "3D mouse double-inputs in our build: add 3Dconnexion Navlib support".
- Owner symptom: "the 3d mouse is still messed up. it's being detected with the HID and 3dconnexion service so it's double inputting".
- Owner fact: "the official build doesn't work with 3d mouse disabled. but i still have 3dconnexion running and no special settings".
- Owner choice, 2026-11-26: "b", then "full navlib, use fable high for the design and review".
- Full Navlib: CloudCompare gives its camera to the driver through Navlib accessors. The driver moves the camera.
- The SDK at `M:\3DxWare_SDK_v4-0-6_r22071` is the approved dependency. This file calls it "SDK".
- The SDK samples are reference only. This file cites them. No sample code goes into the product.
- Owner aim, 2026-11-26: "I was going to contribute it back to the public".
- Owner choice, 2026-11-26: "Yes, menu". A saved setting in File > 3D mouse chooses the back end.

## Today
- Paths in this section are below `libs/CCAppCommon/devices/3dConnexion/` unless a folder is named.
- Build options: `OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE` (Windows) and `OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI` (`CMakeLists.txt:1`–`:4`).
- The owner's preset sets HIDAPI only (`CMakePresets.json:40`).
- The 3DxWARE option needs `si.h` and `siapp.lib` (`Mouse3DInput.cpp:58`–`:61`, `CMakeLists.txt:41`). The SDK does not contain them.
- `Mouse3DInput::connect` opens the back end (`Mouse3DInput.cpp:119`).
  - macOS: it tries the driver first, then HID (`Mouse3DInput.cpp:137`–`:152`).
  - Windows and Linux with HIDAPI: it opens the HID device at once (`Mouse3DInput.cpp:155`–`:172`).
  - Windows has no check for the 3Dconnexion driver. It only warns when no report arrives (`Mouse3DInput_hid.cpp:397`).
- `HIDWorker` reads reports on its own thread and sends queued signals (`Mouse3DInput_hid.cpp:332`, `Mouse3DInput.cpp:164`–`:169`).
- `cc3DMouseManager` owns one `Mouse3DInput` and a menu with one "Enable" action (`cc3DMouseManager.cpp:60`–`:99`, `:361`–`:373`).
  - `MainWindow` creates it in `setupInputDevices` (`qCC/mainwindow.cpp:452`–`:459`).
  - `MainWindow` puts the menu in the File menu (`qCC/mainwindow.cpp:456`).
  - The menu saves nothing. Each start enables the device (`cc3DMouseManager.cpp:51`).
    - Measured: the folder holds no `QSettings` call (`grep`).
  - A failed connect clears the "Enable" check mark (`cc3DMouseManager.cpp:79`–`:98`).
  - The manager holds the back end in a plain pointer (`cc3DMouseManager.h:61`).
- Saved settings use `QSettings` with key names from `ccPS`.
  - Example: `libs/CCAppCommon/src/ccOptions.cpp:69`–`:93`. Key names: `libs/CCPluginAPI/include/ccPersistentSettings.h:23`–`:133`.
  - CloudCompare and ccViewer have separate stores (`qCC/ccApplication.cpp:92`, `ccViewer/ccViewerApplication.cpp:28`).
- A warning line makes the console visible (`qCC/ccConsole.cpp:300`–`:308`).
  - An error line opens a dialog box (`qCC/ccConsole.cpp:338`–`:348`).
- macOS and Linux: the HID open warns when the driver helper runs (`Mouse3DInput_hid.cpp:297`–`:307`).
  - The helper test is a `pgrep` for `3DConnexionHelper` (`Mouse3DInput_hid.cpp:103`–`:108`).
  - On macOS the helper holds the device, and HID then gets no report (`Mouse3DInput_hid.cpp:100`–`:102`).
- Command-line mode builds no `MainWindow`, so no 3D mouse manager exists there (`qCC/main.cpp:229`–`:237`).
  - `-SILENT` is an option of command-line mode only (`qCC/ccCommandLineParser.cpp:164`–`:168`).
  - `ccApplicationBase::isCommandLine()` gives the mode (`libs/CCAppCommon/include/ccApplicationBase.h:37`).
- The manager starts inside the `MainWindow` constructor (`qCC/mainwindow.cpp:338`).
  - At that time the main window is not shown, and a splash screen stays on top (`qCC/main.cpp:199`–`:200`, `:244`, `:256`).
- A motion vector moves the active view through `Mouse3DInput::Apply` (`cc3DMouseManager.cpp:326`–`:336`, `Mouse3DInput.cpp:457`–`:583`).
  - `Apply` pans with `moveCamera`, turns with `rotateBaseViewMat`, and zooms the orthographic view through the focal distance.
  - `Apply` also sets LOD and the "3D mouse active" flag, then redraws (`Mouse3DInput.cpp:552`–`:582`).
- Button handlers call `setView` and the zoom commands (`cc3DMouseManager.cpp:123`–`:214`).
- ccViewer has its own copy of these handlers and uses `Mouse3DInput` directly (`ccViewer/ccviewer.cpp:1113`–`:1130`, `:1345`–`:1362`).
- Camera state: `ccViewportParameters` (`libs/qCC_db/include/ccViewportParameters.h`).
  - `viewMat` holds the rotation only (`:124`–`:125`).
  - `computeViewMatrix` builds the world-to-camera matrix (`libs/qCC_db/src/ccViewportParameters.cpp:230`–`:247`).
  - The rotation center is the pivot (object-centered) or the camera center (viewer-centered) (`ccViewportParameters.cpp:225`–`:228`).
  - Object-centered mode keeps `focalDistance == cameraCenter.z - pivotPoint.z` (`ccViewportParameters.cpp:289`–`:317`).
- Projection: `ccGLWindowInterface::computeProjectionMatrix` (`libs/qCC_glWindow/src/ccGLWindowInterface.cpp:1552`).
  - Perspective: half width at near = `zNear * tan(fov/2)`; half height = half width × height/width (`:1670`–`:1672`).
  - Orthographic: half width = `|focalDistance| * tan(fov/2)` (`:1716`–`:1719`).
  - The model-view matrix also holds a scale for portrait windows (`ccViewportParameters.cpp:249`–`:267`, `ccGLWindowInterface.cpp:1749`–`:1759`).
- The active view is the active MDI sub-window (`qCC/mainwindow.cpp:6618`–`:6637`). More than one 3D view can exist.
- Depth picking exists: `getClick3DPos` reads the depth buffer and unprojects (`ccGLWindowInterface.cpp:4301`–`:4315`).
  - It runs outside the paint function today, for a double click (`ccGLWindowInterface.cpp:6496`).
  - It is `protected` (`libs/qCC_glWindow/include/ccGLWindowInterface.h:1240`).
- CloudCompare sets the pivot to the point at the screen center after a still frame (`ccGLWindowInterface.cpp:4934`–`:4951`).
- Measured on the owner's computer, 2026-11-26:
  - `3DxService.exe` and `3dxnlserver.exe` run (`tasklist`).
  - `C:\Windows\System32\TDxNavLib.dll` exists.
  - The driver has a profile `CloudCompare.xml` for `CloudCompare.exe`, made for the old SDK (`SiOpenAppName`).
  - That profile reports driver version 17.9.12.
- Not isolated: the source of the second input. Ticket #53 marks it "believed".

## Goals
1. With the driver running and the setting Auto or "3Dconnexion driver", one cap move gives one camera move.
2. The driver moves the camera of the active 3D view through Navlib accessors.
3. The driver features work: navigation modes, pivot, fit, and the view buttons.
4. HIDAPI stays for Windows computers without the driver, for the Direct HID setting, for Linux and for macOS.
5. CloudCompare runs one back end at a time, for each setting value and during each switch.
6. The camera does not jump when the session opens, the active view changes, or another input moves the camera.
7. CloudCompare does not crash or hang when the driver is absent, stops, or starts again.
8. All GL work and all widget work stay on the GUI thread.
9. A saved setting in File > 3D mouse chooses the back end: Auto, 3Dconnexion driver, or Direct HID (owner).
   - The setting exists on each platform. Each platform offers only the back ends that it has (owner).
10. A change of the setting switches the back end at once, with no restart (owner).

## Non-goals
- No export of CloudCompare commands or images to the driver. A later ticket does it (owner).
- No object move mode (`selection.affine`). The driver moves the camera only. A later ticket does it (owner).
- No user pivot from CloudCompare (`pivot.user`). The driver picks the rotation center (owner).
- No Navlib session in ccViewer. ccViewer keeps `Mouse3DInput`.
- No walk mode data (`model.floorPlane`, `model.unitsToMeters`). CloudCompare has no floor and no length unit.
- No change to how the Linux and macOS back ends read the device. Only the choice of back end is new there (owner).
- No removal of the old `OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE` path.
- No change to mouse navigation, and no change to CloudCompare's own pivot pick.
- No application frame timing (`frame.timingSource` stays 0).
- No echo of 3D mouse motion to linked cameras. Today's path has none.
- No new dependency other than the SDK.
- No back-end setting in ccViewer. ccViewer keeps its "Enable" action and its own settings store.
- No saved state for the "Enable" action. Each start enables the device, as today.
- No stop of the 3Dconnexion service by CloudCompare. The Direct HID dialog only tells the user.
- No "do not show again" option in the Direct HID dialog. (designer's call)
- No macOS or Linux owner check in this work. This computer cannot run them; they are deferred (owner).

## Anti-goals
- Double input with the setting Auto or "3Dconnexion driver": two paths that move the camera for one cap move.
- Double input with the setting Direct HID and no warning to the user.
- Two back ends open in CloudCompare at the same time, for any setting value or any switch.
- A HID open while the driver runs that the user did not choose.
- A menu value that the build cannot run.
- An inactive 3D mouse with no log line that gives the reason.
- A setting change that needs a restart.
- Input from a closed back end that moves a view after a switch.
- A view left in the motion state (LOD, "3D mouse active") after a switch.
- A dialog in command-line mode or silent mode.
- A dialog that opens inside the reconcile function, or behind the splash screen at start.
- A dialog that the supervisor timer opens while the user works.
- A camera jump when the driver connects.
- A crash or a hang when the driver is absent or starts again.
- A camera write to a view that the driver did not read.
- A hit point computed from a depth buffer and a camera that do not match.
- GL calls or widget calls on a thread that is not the GUI thread.
- A C++ exception that leaves a Navlib callback.
- A pointer to a closed 3D view.

## Constraints
- Platform: Windows x64. The SDK is "3DxWare SDK 4 for Microsoft Windows" (SDK `readme.txt:1`).
- The driver must be 3DxWare 10.8.12 or newer (SDK `readme.txt:9`–`:10`).
- Approved SDK parts: `inc/navlib/*.h`, `lib/x64/TDxNavLib.lib`, `TDxWare_SDKConfig.cmake`, and the documents in `doc/`.
- The Navlib C interface has four functions: `NlCreate`, `NlClose`, `NlReadValue`, `NlWriteValue` (SDK `inc/navlib/navlib.h:630`–`:664`).
- `TDxNavLib.lib` is a stub. It loads `TDxNavLib.dll` by name at run time.
  - Measured: the library holds `NlLoadLibrary`, `LoadLibraryA` and the name `TDxNavLib`.
  - Doc: "It provides stubs for the driver routines that live in the DLL" (SDK `readme.txt:33`–`:34`).
  - Believed: `NlCreate` returns an error when the DLL is absent. An owner check confirms it.
- Thread rule: with `bMultiThreaded == false`, the navlib calls the accessors on the thread that called `NlCreate` (SDK `doc/navlib.pdf` §3.5.6).
- Navlib frame: Y up, X right, Z out of the screen; the camera looks down its negative Z axis (SDK `doc/navlib.pdf` §3.2).
- Matrix layout: default options use row vectors. The eye position is in `m30, m31, m32` (SDK `samples/GettingStarted/Getting started.pdf`, "Determining Row or Column Vectors").
- The work goes to the public CloudCompare project. CloudCompare is under the GNU GPL, version 2 or later (`license.txt:5`–`:7`).
- The SDK license limits what the public project can hold (see "SDK license and the public contribution").
- The SDK is not in the repository. Each person who builds with the option points `TDxWare_SDK_DIR` at an own SDK.
- No sample code is copied (owner). Citations of samples explain decisions only.
- Generic code goes in the most shared home the project allows.
- Qt 6. The 3D view is a `QOpenGLWidget` or a stereo window behind `ccGLWindowInterface`.
- macOS and Linux cannot be built or run on the owner's computer. Their checks are deferred (owner).
- Not read with profit: `doc/TDx.SpaceMouse.Navigation3D.chm`. Its topics say "Missing <summary> documentation".

## Approaches
1. Thin Navlib: replay the driver's camera changes through today's motion code.
   - Rejected by the owner, 2026-11-26.
2. Full Navlib through the SDK C++ wrapper (`inc/SpaceMouse/*.hpp`).
   - Less table code.
   - It is not in the owner's list of approved parts.
   - It throws exceptions and prints to `std::cout` (SDK `inc/SpaceMouse/CNavigation3D.hpp:167`–`:183`).
   - Rejected. (designer's call)
3. Full Navlib through the C interface with a CloudCompare adapter. **Chosen.** (designer's call)
   - Four functions and one accessor table.
   - One guard function holds the thread rule and the exception rule for every accessor.

### Sessions (sub-decision of approach 3)
1. One session for the application; each accessor call finds the active view. **Chosen.** (designer's call)
   - The navlib asks for `coordinateSystem` and `views.front` once, at creation (SDK `navlib.h:96`–`:100`, `:322`–`:326`).
   - Reference: the SDK viewer finds its active view in each accessor (SDK `samples/navlib_viewer/src/mainfrm.cpp:447`–`:453`).
2. One session per 3D view, with the `active` property.
   - More state, and a session life bound to each view.
   - Rejected.

### Hit test (sub-decision of approach 3)
1. Depth buffer of the last painted frame. **Chosen.** (designer's call)
   - CloudCompare's own pivot pick uses the same data (`ccGLWindowInterface.cpp:5174`–`:5183`).
   - Limit: it answers only for a ray that fits the painted camera.
2. A second render from the ray's point of view (SDK `samples/navlib_viewer/src/mcadview.cpp:977`).
   - Rejected for now: one more render of a large cloud for each query.
3. CPU ray cast through the octrees.
   - Rejected for now: cost and size of the work.

### Driver detection (sub-decision of approach 3)
1. Process test for `3DxService.exe`, plus `NlCreate` success for the session. **Chosen.** (designer's call)
   - Same method as the macOS test (`Mouse3DInput_hid.cpp:103`–`:108`).
2. `NlCreate` success only.
   - Rejected: a failed `NlCreate` with a running driver then opens HID, and double input returns.

### HID open rule (sub-decision of approach 3)
1. The driver test stays inside `HIDWorker::openDevice`. Only a Direct HID permit skips it. **Chosen.** (designer's call)
   - Only the selection function makes a permit, and only for the Direct HID setting.
   - ccViewer has no permit. The refusal holds there.
2. The driver test moves to the manager.
   - Rejected: ccViewer opens HID without the manager (`ccViewer/ccviewer.cpp:1121`–`:1122`).
3. `openDevice` gets a true/false argument "ignore the driver".
   - Rejected: each caller can pass true. The rule then depends on review, not on a type.

## Decisions
- 2026-11-26, owner: native Navlib support with the downloaded SDK (option "b").
- 2026-11-26, owner: full Navlib; the driver moves the camera.
- 2026-11-26, owner: no thin Navlib; no old 3DxWare v3 SDK; no stop of the driver.
- 2026-11-26, owner: no code from the SDK samples or from other projects.
- 2026-11-26, owner: driver runs and no Navlib session opens: "Yes, inactive". The 3D mouse stays inactive, with a log line. No HID fallback.
  - This holds for the settings Auto and "3Dconnexion driver". Direct HID is the user's own choice of HID.
- 2026-11-26, owner: back-end choice: "Yes, menu". A saved setting in File > 3D mouse has three values.
  - Values: Auto (default), 3Dconnexion driver, Direct HID. See "Back-end setting and menu".
  - The ruling replaces the HID refusal only for the Direct HID choice. See "Back-end selection".
- 2026-11-26, owner: Direct HID warning: "Dialog box". A modal dialog shows when Direct HID opens while the service runs.
  - Command-line mode and silent mode get no dialog. A log line gives the warning there.
- 2026-11-26, owner: macOS and Linux: "Add a choice there too". Each platform offers only its own back ends.
  - macOS: Auto, the macOS driver, Direct HID. Linux: Direct HID only.
  - macOS and Linux cannot be tested on this computer. Their owner checks are deferred.
- 2026-11-26, owner: command export: "Later ticket".
- 2026-11-26, owner: "I was going to contribute it back to the public". The SDK license rules are in "SDK license and the public contribution".
- 2026-11-26, owner: driver profile: "New name". The name is "CloudCompare3DAccel".
- 2026-11-26, owner: rotation center: "Driver picks". The driver chooses it, not CloudCompare's pivot.
- 2026-11-26, owner: object mode: "Then just camera mode". Object mode is a later ticket.
- Every other decision below is marked "(designer's call)".

### Code homes
- New Navlib code: `libs/CCAppCommon/devices/3dConnexion/`. It is built on Windows only, when the new option is on.
- Navlib types stay inside that folder. No public header of `CCAppCommon` includes an SDK header. (designer's call)
- Camera pose conversion for `ccViewportParameters`: `libs/qCC_db`, next to that class. It is generic. (designer's call)
- View volume, locked-angle conversion, painted camera and depth hit: `libs/qCC_glWindow`. They are generic. (designer's call)
- `cc3DMouseManager` stays the one owner of the 3D mouse in CloudCompare.
- The back-end setting, the selection function and the "driver runs" test are not Navlib code. (designer's call)
  - They are in the same folder. They build in each 3D mouse build. They include no SDK header.
- The key name of the setting goes in `ccPersistentSettings.h`, with the other keys (`:23`–`:133`). (designer's call)

### Back-end setting and menu
- 2026-11-26, owner: "Yes, menu". The setting has three values:
  - Auto (default): Navlib when the driver runs; HID when it does not.
  - 3Dconnexion driver: Navlib only. With no driver, the 3D mouse is inactive and a log line gives the reason.
  - Direct HID: HID only. With the service running, a dialog box tells the user about double input.
  - These three lines give the Windows meaning. The rows for each platform are in "Back-end selection".
- 2026-11-26, owner: "Add a choice there too". The setting exists on each platform.
- The setting is one input of the selection function. It has no other effect. (designer's call)
- Menu: File > 3D mouse keeps "Enable" and gets one group of radio items below a separator. (designer's call)
  - Today's menu code: `cc3DMouseManager.cpp:361`–`:373`.
  - Item texts: "Auto", "3Dconnexion driver", "Direct HID". They go through `tr`, as "Enable" does (`:366`).
  - The group is exclusive: one item is checked at a time.
- Offered values: one pure function of platform and build options gives the list of items. (designer's call)
  - Windows, Navlib built: Auto, 3Dconnexion driver, Direct HID.
  - Windows, HID built, Navlib not built: Auto, Direct HID.
  - Windows, old 3DxWare build: 3Dconnexion driver. The build has one back end. (designer's call)
  - macOS: Auto, 3Dconnexion driver, Direct HID (owner).
    - "3Dconnexion driver" is the macOS driver client there. The item text is the same on each platform. (designer's call)
  - Linux: Direct HID (owner).
  - Each list has one value or more. The first value of the list is the default of that platform.
- A list with one value still shows its item, checked. (designer's call)
  - Reason: the menu names the back end on each platform. The item code has no special case.
- Effective setting: the saved value when the build offers it; the platform default when it does not.
  - One pure function gives it.
  - The default is Auto where Auto is offered. Linux: Direct HID. Old 3DxWare build: 3Dconnexion driver.
- Storage: `QSettings`, as `ccOptions` does (`libs/CCAppCommon/src/ccOptions.cpp:69`–`:93`). (designer's call)
  - The stored value is a fixed text: `auto`, `driver` or `hid`. It is not the translated item text.
  - No stored value, or an unknown text: the platform default.
  - A stored value that the build does not offer stays in the store until the user picks an item.
  - The manager reads the store one time, in its constructor, before the first selection (`cc3DMouseManager.cpp:44`–`:52`).
  - The handler of the radio items is the only writer. It stores the value, then calls the reconcile function.
  - Believed: the official build uses the same store (same names, `qCC/ccApplication.cpp:92`). It has no code for this key.
- "Enable" stays. It is not saved, as today (`cc3DMouseManager.cpp:51`). (designer's call)
  - "Enable" shows the user's choice. A result of none does not clear the check mark.
  - This changes today's rule (`cc3DMouseManager.cpp:79`–`:98`).
  - Reason: the supervisor timer opens the back end later, when the driver starts.
  - "Enable" off: the radio items stay active. A pick is saved and acts at the next "Enable".
- Direct HID dialog (owner: "Dialog box"):
  - It is a modal dialog box on the main window, with one "OK" button.
  - When: each time HID opens for Direct HID while the driver runs. (designer's call)
    - This covers a pick of "Direct HID", "Enable" on, and the start.
    - Not chosen: one time for each session. The chosen rule keeps no state.
  - The driver starts later, while HID is open: a warning line only, and no dialog. (designer's call)
    - Reason: a timer must not open a modal dialog over the user's work.
  - A warning line goes to the log in each case, also with the dialog.
  - Windows text: the 3Dconnexion driver also sends input; each move can arrive twice.
    - It tells the user to stop the 3Dconnexion service, or to pick "Auto".
  - macOS text: the driver helper can hold the device; the cap can then move nothing. (designer's call)
    - It tells the user to quit the helper, or to pick "Auto".
    - The log line there is today's line (`Mouse3DInput_hid.cpp:297`–`:307`).
  - Linux: no dialog. The design knows no driver there.
  - CloudCompare does not stop the service (owner: "no stop of the driver").
- The dialog does not delay the back end and does not run inside the reconcile function. (designer's call)
  - HID opens first. The reconcile function then posts one queued request for the dialog.
  - Reason: a modal dialog runs an event loop. The timer can then call the reconcile function again.
  - One presenter function shows the dialog. Tests give a fake presenter.
- At the start, the request waits until the main window is visible and the splash screen is closed. (designer's call)
  - Reason: the manager starts before the window shows, below a splash screen that stays on top.
- Command-line mode and silent mode: no dialog; a log line only (owner).
  - Fact: command-line mode builds no manager, so nothing asks for the dialog (`qCC/main.cpp:229`–`:237`).
  - One pure function gives the warning form: dialog and line, or line only.
  - Its inputs: command-line mode (`isCommandLine()`), the platform, and the cause (open or timer).
  - Command-line mode gives "line only" for each other input.
- ccViewer has no setting. It uses today's form of `connect`, which acts as Auto (owner rule for ccViewer; non-goal).

### Back-end selection
- Back ends: Navlib session, HID worker, macOS driver client, old 3DxWare. "None" is also a result.
- One pure function gives the wanted back end. (designer's call)
  - Inputs: platform, build options, user "Enable" state, the effective setting, "driver runs".
  - Result: one value that names one back end or none. It cannot name two open back ends.
    - macOS has one more value: "driver client, then HID". It is one open operation with one result.
  - The result also holds the reason for none, the Direct HID permit, and the warning flag.
  - User "Enable" off: none.
  - Windows, Navlib built:
    - Auto, driver runs: Navlib.
    - Auto, no driver: HID.
    - 3Dconnexion driver, driver runs: Navlib.
    - 3Dconnexion driver, no driver: none, with one log line that gives the reason (owner).
    - Direct HID, driver runs: HID with the permit, and the warning flag (owner).
    - Direct HID, no driver: HID with the permit.
  - Windows, HID built, Navlib not built:
    - Auto, driver runs: none, with one log line that gives the reason (owner). The line names the Direct HID item.
    - Auto, no driver: HID.
    - 3Dconnexion driver: not offered. The effective setting is Auto.
    - Direct HID, driver runs: HID with the permit, and the warning flag (owner).
    - Direct HID, no driver: HID with the permit.
  - macOS (owner: "Add a choice there too"):
    - Auto: the macOS driver client; HID when the client registration fails.
      - This is today's rule (`Mouse3DInput.cpp:136`–`:152`). It does not use "driver runs".
    - 3Dconnexion driver: the macOS driver client only. Registration fails: none, with one log line. (designer's call)
      - HID does not open. This follows the owner rule for Windows.
    - Direct HID, driver runs: HID, and the warning flag.
    - Direct HID, no driver: HID.
  - Linux:
    - Direct HID: HID, as today. The warning flag is never set.
  - Windows, old 3DxWare build:
    - 3Dconnexion driver: old 3DxWare, as today.
- "Driver runs" on Windows: a process named `3DxService.exe` exists. One function gives the answer. (designer's call)
  - macOS: the same function gives today's helper test (`Mouse3DInput_hid.cpp:103`–`:108`). It only sets the warning flag.
  - Linux: the answer is "no". (designer's call)
- Navlib is wanted but `NlCreate` fails: the result is none, with the error code in the log. HID does not open (owner).
  - This holds for Auto and for "3Dconnexion driver".
- The same rule holds for ccViewer: with the driver running, its 3D mouse is inactive (owner).
- `cc3DMouseManager` holds the back end in one slot that can hold one back end or nothing. (designer's call)
  - The slot has one replace operation. It closes the held back end before it builds the next one.
- One reconcile function is the only code that fills the slot. (designer's call)
  - Callers: the manager start, the "Enable" action, the radio items, the supervisor timer.
  - It runs the selection function and compares the result with the last result.
  - Other back end: it closes the open one, then opens the wanted one. The slot is empty between the two steps.
  - Same back end, other warning flag: it writes the warning line or not. It opens and closes nothing.
  - It writes a log line only when the result changes.
  - A failed open is not tried again by the timer. A new result or a user action tries again. (designer's call)
    - Reason: `openDevice` writes a warning at each failed open (`Mouse3DInput_hid.cpp:292`). A timer must not repeat it.
  - It opens each back end through one factory. Tests give a fake factory.
  - It shows no dialog. It posts a queued request (see "Back-end setting and menu").
- A switch is clean (owner: stop one, start the other):
  - HID: the worker thread stops and joins before the next open (`Mouse3DInput.cpp:242`–`:255`).
  - Navlib: `NlClose` returns before the next open.
  - A close during a motion runs the release steps first (see "Redraw and LOD").
  - A session close during a motion is also a motion end for the pivot (see "Pivot").
  - The manager deletes the closed back end. Input that it queued moves no view.
  - Believed: Qt drops the queued signals of a deleted receiver. A test confirms it.
- HID open rule: `HIDWorker::openDevice` (`Mouse3DInput_hid.cpp:231`) calls the same "driver runs" function on Windows.
  - It refuses when the driver runs and the caller gives no Direct HID permit.
  - The permit is a type with no public constructor. Only the selection function makes one.
  - The selection function makes a permit only when the effective setting is Direct HID.
  - `Mouse3DInput::connect` gets a second form that takes the selection result (`Mouse3DInput.h:55`).
    - The result holds the permit. Today's form acts as Auto and gives no permit.
    - macOS: the second form opens the driver client, HID, or the driver client and then HID, as the result says.
    - macOS, Auto: `connect` deletes the client before it opens HID (`Mouse3DInput.cpp:150`–`:151`). One back end stays open.
- Where the refusal still applies (Windows, driver runs):
  - the setting Auto, in a build with Navlib and in a build without Navlib;
  - ccViewer, always: it calls today's form of `connect` (`ccViewer/ccviewer.cpp:1122`);
  - each other caller that has no permit.
- Where the refusal does not apply: the manager opens HID for the Direct HID setting. No other case exists.
- The setting "3Dconnexion driver" never calls `openDevice`.
- macOS and Linux have no refusal, as before. Their warning stays (`Mouse3DInput_hid.cpp:297`–`:307`).
- A supervisor timer in the manager calls the reconcile function at a low rate. (designer's call)
  - The timer runs on Windows only. (designer's call)
    - Reason: the macOS helper test starts a process and waits for it (`Mouse3DInput_hid.cpp:106`).
    - macOS and Linux run the reconcile function at the start and at each user action.
  - The wanted back end differs from the open one: the manager closes the open one, then opens the wanted one.
  - The driver process identity changed (other process ID): the manager closes the session and opens it again.
  - The "Enable" action and the radio items call the same function (`cc3DMouseManager.cpp:361`–`:373`).
- Limit, setting Auto: the driver can start while HID is open. Both paths then act for at most one timer period.
- Limit, setting Direct HID: with the driver running, both paths can act while the setting stays.
  - The owner accepted this. The dialog and the warning line are the only guard.
- The log names the open back end after each change.

### Session life
- The manager opens the session on the GUI thread, in `MainWindow::setupInputDevices` (`qCC/mainwindow.cpp:452`).
  - The reconcile function can also open and close it later, on the GUI thread (setting change, timer).
- `NlCreate` options: `bMultiThreaded = false`, `options = none` (SDK `inc/navlib/navlib_types.h:1951`–`:1999`).
- Application name for `NlCreate`: "CloudCompare3DAccel" (owner). It names the driver profile.
  - The old-SDK profile "CloudCompare" of the official build stays as it is.
  - The HID and macOS back ends keep the name "CloudCompare" (`cc3DMouseManager.cpp:70`).
  - Believed: the driver selects the profile by this name, not by the executable name. An owner check confirms it.
- The session opens when no 3D view exists. `coordinateSystem` and `views.front` are constants, so they need no view.
- An accessor with no valid target returns `invalid_operation`.
- The manager closes the session with `NlClose` in its destructor (`qCC/mainwindow.cpp:461`–`:467`).
- A session open changes no camera value.
- The session calls the navlib through a small port: four function pointers. (designer's call)
  - The product port holds `NlCreate`, `NlClose`, `NlReadValue`, `NlWriteValue`.
  - Tests use a fake port.

### Threading and the callback guard
- Doc: single-threaded mode calls back on the `NlCreate` thread (SDK `doc/navlib.pdf` §3.5.6). That thread is the GUI thread.
- Believed: the navlib sends the calls as window messages. The Qt event loop dispatches them.
- Every accessor goes through one guard function. (designer's call)
  - It returns an error when the calling thread is not the GUI thread.
  - It returns an error when the callback parameter does not name the live session.
  - It catches every C++ exception and returns an error.
- The guard is the only code that the accessor table points to.
- No accessor calls a navlib function. A write to the navlib runs later, from a queued call on the GUI thread. (designer's call)
  - Reason: the SDK documents do not say that a navlib call inside a callback is safe.
- Depth reads use `doMakeCurrent` on the GUI thread, as the double-click pick does (`ccGLWindowInterface.cpp:4178`).

### Target view
- The target is `ccMainAppInterface::getActiveGLWindow()` (`libs/CCPluginAPI/include/ccMainAppInterface.h:47`).
- One resolver function gives the target for each accessor call. (designer's call)
- The target is valid only when all of these are true: (designer's call)
  - the application state is active (same rule as `cc3DMouseManager.cpp:39`–`:42`);
  - no modal widget is active;
  - the view's widget is visible and enabled.
- The session stores no view pointer. It stores the view's unique ID for comparison (`ccGLWindowInterface.h:642`).
- A target with another ID than the last call is a camera epoch change (see "Frame pipeline").

### Camera mapping
- `V` is the matrix from `computeViewMatrix()`: `X_cam = R (X - c) + c - C`.
  - `R` is `viewMat`, `c` is the rotation center, `C` is `cameraCenter` (`ccViewportParameters.cpp:230`–`:247`).
- The camera looks toward camera -Z, with X right and Y up (`ccGLWindowInterface.cpp:1597`). The navlib camera frame is the same.
- `view.affine` (get) is the inverse of `V`. The scale matrix is not part of it.
- Layout: the 16 values of `ccGLMatrixd::data()` go to `matrix_t::m` in the same order.
  - `ccGLMatrixd` keeps the translation at index 12 to 14 (`libs/qCC_db/include/ccGLMatrixTpl.h:49`).
  - The navlib default keeps the eye position in `m30, m31, m32`.
  - Reference: SDK `samples/3DxTraceNL/3DxTraceNL/CNavigationModel.cpp:289`.
- Eye position `E`: `E = P + R^T (C - P)` in object-centered mode (`P` is the pivot); `E = C` in viewer-centered mode.
- `view.affine` (set) gives a rotation `Rn` and an eye `E`. One pure function converts them: (designer's call)
  - `viewMat = Rn^T`;
  - viewer-centered: `C = E`;
  - object-centered, perspective: `C = P + viewMat (E - P)`;
  - object-centered, orthographic: the same for x and y; `C.z = P.z + focalDistance`.
- Orthographic eye depth: the picture does not depend on it.
  - The getter reports an eye that has every visible object in front of it. (designer's call)
  - The setter ignores the depth it receives.
- Units: CloudCompare world units go to the navlib without change.
- `coordinateSystem` is a constant: the rotation of `ccGLUtils::GenerateViewMat(CC_FRONT_VIEW)` with vertical +Z. (designer's call)
  - Values: `[1,0,0,0, 0,0,-1,0, 0,1,0,0, 0,0,0,1]` (`libs/qCC_glWindow/src/ccGLUtils.cpp:96`–`:177`).
  - The SDK guide gives the same matrix for an X-right, Z-up application ("The Coordinate System Matrix").
- `views.front` is a constant: the inverse of that rotation.
- Limit: with a locked rotation axis that is not +Z, the driver's view buttons still use +Z as vertical.
- `view.rotatable` is always true.
- `view.perspective` is `perspectiveView`.

### Projection
- One window method gives the view volume: left, right, bottom, top, near, far, and the perspective flag. (designer's call)
  - It reads the same projection matrix that the paint uses (`getProjectionMatrix`, `ccGLWindowInterface.cpp:1814`).
  - It divides left and right by the x scale, and bottom and top by the y scale, of the model-view scale matrix.
  - The conversion from matrix and scale to the volume is a pure function.
- `view.frustum` (get, perspective) is that volume.
- `view.fov` (get) is the vertical angle: `2 atan((top - bottom) / (2 near))` (SDK `doc/navlib.pdf` §3.5.4).
- `view.fov` (set) converts back to `fov_deg` and calls `setFov` (`ccGLWindowInterface.cpp:3196`).
  - `fov_deg` acts on the width in the code (`:1670`–`:1672`). The comment at `:3419` says "fovy". The code is the authority.
- `view.extents` (get, orthographic): `min = (left, bottom, -far)`, `max = (right, top, far)`.
  - Reference for the z values: SDK `samples/navlib_viewer/src/mcadview.h:260`–`:266`.
- `view.extents` (set): the new half width gives the new focal distance. The y and z values are ignored. (designer's call)
- `view.focusDistance` (get): `|focalDistance|` in object-centered mode; `no_data_available` in viewer-centered mode. (designer's call)
- The SDK header gives two types for `view.fov`, `view.focusDistance` and `hit.aperture`.
  - Doc comment: `double` (SDK `navlib.h:253`, `:309`, `:393`). Table: `float_type` (`:561`, `:566`, `:579`).
  - The builder uses the `value_t` conversions and confirms with the driver's probe command.

### Frame pipeline
- The navlib sets `transaction` above 0, then the frame properties, then `transaction` to 0 (SDK `navlib.h:111`–`:116`).
- A mutator stores its value in one pending frame record. It changes no view. (designer's call)
- `transaction == 0` runs one commit function. It is the only code that writes the camera of a view.
- The commit calls existing window setters in a fixed order: (designer's call)
  1. `setPivotPoint(P, false, false)` when the commit has a pivot to write (`ccGLWindowInterface.h:274`; see "Pivot");
  2. `setBaseViewMat` (`:380`), or `setLockedRotationAngles` when the axis is locked (`:815`);
  3. `setCameraPos` (`:281`);
  4. `setFov` when the frame has one (`:486`);
  5. one redraw (see "Redraw and LOD").
- The commit does not call `setViewportParameters`. That function clears the projection center offset (`ccGLWindowInterface.cpp:3372`).
- A view write outside a transaction (pivot at motion start and end, pivot visibility) goes through the same commit function.
- Camera epoch: a counter in the session. (designer's call)
  - It increases when the target ID changes.
  - It increases when the target view emits a camera signal that the commit did not cause.
  - Signals: `baseViewMatChanged`, `cameraPosChanged`, `pivotPointChanged`, `perspectiveStateChanged`, `fovChanged` (`ccGLWindowSignalEmitter.h:86`–`:107`).
- The `view.affine` getter stores the current epoch and target ID in the pending frame record.
- The commit applies a frame only when its epoch and target ID equal the current ones.
  - Otherwise it drops the frame and posts a queued write of `motion = false`.
  - Doc: that write makes the navlib read the camera again (SDK `navlib.h:84`–`:86`).
- After a commit, the frame record takes the new epoch. The driver knows its own write.

### Model and selection
- `model.extents` (get): `getVisibleObjectsBB` of the target (`ccGLWindowInterface.cpp:1532`–`:1550`).
  - An invalid box returns `no_data_available`.
- `selection.extents` (get): the display boxes of the selected entities that the target shows.
  - Source: `ccMainAppInterface::getSelectedEntities()` (`ccMainAppInterface.h:151`).
  - Same rule as `MainWindow::zoomOnSelectedEntities` (`qCC/mainwindow.cpp:7913`–`:7950`).
- `selection.empty` (get): true when that box is invalid.

### Pivot
- 2026-11-26, owner: "Driver picks". The driver chooses the rotation center of 3D mouse motion.
- The session never writes `pivot.user` or `pivot.position` to the navlib. The navlib's own pivot rules stay on.
  - Doc: an application write of either property turns those rules off (SDK `navlib.h:336`–`:339`, `:349`–`:350`).
- The accessor table has no `pivot.user` entry.
- CloudCompare's pivot and its "Auto-pick rotation center" setting do not change the driver's rotation center.
- `pivot.position` (set): the session keeps the value for the target. This value is the driver pivot.
- The driver pivot is in the view only during a driver motion. (designer's call)
  - Motion start: the session saves the view's pivot. The commit then writes the kept driver pivot to the view.
  - During a motion: a new driver pivot goes to the view through the commit.
  - Motion end, auto-pick off: the commit writes the saved pivot back. The mouse keeps its rotation center.
  - Motion end, auto-pick on: no write. CloudCompare's own pick sets the pivot after the still frame (`ccGLWindowInterface.cpp:4934`–`:4951`).
  - Outside a motion: the session only keeps the value.
  - A session close during a motion is a motion end. The same two rules apply.
  - Reason: mouse navigation does not change (non-goal).
- Each pivot write uses the pure pose function. The eye stays, so the picture does not move.
- A target change clears the kept driver pivot and the saved pivot.
- `pivot.position` (get): the kept driver pivot, or the view's pivot when none is kept. (designer's call)
  - Doc: the navlib asks for it when the application sets a user pivot (SDK `doc/navlib.pdf` §3.4.7.3). This design sets none.
- `pivot.visible` (set): `showPivotSymbol(value)`, then a redraw.
  - CloudCompare's pivot visibility setting still decides the drawing (`ccGLWindowInterface.cpp:7145`–`:7152`).
- Limit: outside a motion, a shown symbol marks CloudCompare's pivot, not the driver's.
- Limit: viewer-centered mode draws no pivot symbol (`ccGLWindowInterface.cpp:7147`). The driver still turns about its own pivot.
- Believed: the driver sends `pivot.position` before it shows the symbol. An owner check confirms it.
- The driver's pivot rules need the hit test. See "Hit test".

### Hit test
- The driver's rotation center depends on this answer (owner: "Driver picks"). The hit test is a required part of this work.
- The navlib sets `hit.lookfrom`, `hit.direction`, `hit.aperture` and `hit.selectionOnly`, then reads `hit.lookat` (SDK `navlib.h:367`–`:421`).
- The view stores the camera of its last 3D paint, next to the depth buffer of that paint. (designer's call)
  - Only the paint path writes this record.
- One window method answers "world point for this ray", or "no data". (designer's call)
  - It uses only that record and that depth buffer. It does not use the live camera.
- The ray must fit the painted camera: (designer's call)
  - perspective: the ray passes through the painted eye, inside a tolerance;
  - orthographic: the ray is parallel to the painted view direction, inside a tolerance.
- The method projects the ray to a pixel, reads the depths in a window around it, and takes the nearest depth.
  - The window size comes from the aperture in pixels, with an upper limit.
  - The window has a minimum size. A point cloud has empty pixels between its points. (designer's call)
- The hit must lie in front of the ray origin.
- `hit.selectionOnly == true`: the hit must also lie inside the selection box. (designer's call)
- Every other case returns `no_data_available`. Reference: SDK `samples/navlib_viewer/src/mainfrm.cpp:550`–`:561`.
- Stereo mode returns `no_data_available`. (designer's call)
- Limits:
  - a frame drawn with LOD has few depth values;
  - a query after a camera change and before the next paint returns no data.
- Believed: the driver asks for a hit at motion start, when the painted camera is the live camera.
- Believed: the driver keeps its last pivot when a hit query returns no data.
- Pass rule for this ticket: the owner checks for the rotation center pass (see "Tests"). (designer's call)
  - The driver log shows each `hit.lookat` answer (SDK `doc/navlib.pdf` §2.3.4). The owner check reads it.
  - If "no data" answers make a check fail, the second-render method becomes part of this ticket.

### Pointer
- `pointer.position` (get): the mouse cursor on the near plane, in world coordinates (SDK `navlib.h:494`–`:497`).
  - Source: `QCursor::pos`, `doMapFromGlobal` (`ccGLWindowInterface.h:162`), the device pixel ratio, then `unproject` at depth 0.
  - A cursor outside the view returns `no_data_available`.

### Locked rotation axis and bubble view
- Locked axis: the commit converts the driver rotation to the two locked angles. (designer's call)
  - It calls `setLockedRotationAngles`, the route that today's 3D mouse code uses (`Mouse3DInput.cpp:429`–`:455`).
  - The conversion is a pure function, the inverse of `ccGLUtils::GenerateViewMat(axis, angle, angle)` (`ccGLUtils.cpp:163`–`:177`).
  - The roll part of the driver rotation is dropped. The tilt stays in `[-pi/2, pi/2]`.
  - Reason: the mouse builds the view from these angles (`ccGLWindowInterface.cpp:6831`). A direct matrix write gives a jump on the next drag.
- Bubble view: the commit applies the rotation and ignores the eye position. (designer's call)
  - Today's code also turns only in this mode (`Mouse3DInput.cpp:475`, `:528`–`:543`).

### Redraw and LOD
- `motion == true`: `setLODEnabled(true)` and `set3DMouseActive(true)`.
- Commit of a frame that changed the view: `redraw(false, true)`, as today (`Mouse3DInput.cpp:573`–`:575`).
- `motion == false`: today's release steps (`cc3DMouseManager.cpp:338`–`:359`).
- The Navlib path and the HID path call the same two helper functions for these steps. (designer's call)
- A back-end close during a motion calls the release helper one time, before the close.
- The frame timing source stays 0. CloudCompare draws on demand (SDK `doc/navlib.pdf` §3.7).
- Qt merges redraw requests. A slow paint drops frames; it does not build a queue.

### Buttons and commands
- The driver handles the view buttons and the fit button through the camera accessors.
  - Doc: after the basic accessors, "the Views as well as the Fit buttons on the 3D Mouse will be functional" (SDK `Getting started.pdf`, "First steps").
- The session does not register `events.keyPress` and `events.keyRelease`. (designer's call)
  - Reason: today's key handlers call `setView` and the zoom (`cc3DMouseManager.cpp:123`–`:214`). A second route gives double input.
- The session exports no command set and no images in this work (owner: "Later ticket").
  - The later ticket decides: which actions, IDs that stay the same, icons, plugin actions.
  - Effect: buttons can use driver functions and keyboard macros. They cannot use CloudCompare menu actions.
- In a Navlib session, the manager's button handlers get no input. They stay for the HID and macOS back ends.

### Build integration
- New option: `OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB`, Windows only, default off. (designer's call)
- It needs `OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI` on. CMake stops with an error otherwise. (designer's call)
  - Reason: HID is the fallback when the driver is absent.
  - Reason: HID is the back end of the Direct HID setting.
  - Reason: `Mouse3DInput.cpp` and ccViewer then compile as today.
- It excludes `OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE`. CMake stops with an error when both are on.
- CMake finds the SDK with its own package file: `find_package(TDxWare_SDK 4.0 CONFIG REQUIRED)`.
  - The SDK is not in the repository. The user sets the cache variable `TDxWare_SDK_DIR` to an own SDK root folder.
  - A missing SDK stops CMake with a message that names `TDxWare_SDK_DIR`. (designer's call)
  - The package file reports version 4.0.4 for this SDK (SDK `TDxWare_SDKConfigVersion.cmake:1`).
- The link uses `TDxWare_INCLUDE_DIRS` and `TDxWare_LIBRARIES`, `PRIVATE` on `CCAppCommon`.
  - The SDK target `3DxWare::Navlib` has no `IMPORTED_LOCATION` (SDK `TDxWare_SDKTargets.cmake:39`–`:48`).
  - Believed: a direct link to that target fails. The SDK sample links its properties (SDK `samples/3DxTraceNL/3DxTraceNL/CMakeLists.txt`).
- New compile definition for the Navlib sources: `PRIVATE` on `CCAppCommon`. `CC_3DMOUSE_SUPPORT` and `CC_3DMOUSE_HID` stay as they are.
- No run-time DLL is installed. The driver installs `TDxNavLib.dll` (measured: `C:\Windows\System32`).
- The option goes into the owner's user preset with the SDK path from an environment variable. The shared preset does not change. (designer's call)
- `BUILD.md` gets one row for the option in the Windows table (`BUILD.md:102`–`:106`).

### SDK license and the public contribution
- 2026-11-26, owner: "I was going to contribute it back to the public".
- Authority: SDK `LicenseAgreementSDK.txt`, revision 25349A, read 2026-11-26.
- Allowed, §1: "install, use, copy, modify and distribute in object code form the 3DCONNEXION SDK".
  - A CloudCompare binary with the linked stub `TDxNavLib.lib` is object code. The SDK license allows its distribution.
- Required, §2: "you must provide attribution to 3Dconnexion" in the About box or the Help file.
- Limited, §3: the license is only "to integrate a hardware or software product to operate and communicate with" 3Dconnexion hardware.
  - This work does only that.
- Forbidden, §5: to disclose "the source code and instructions contained in the 3DCONNEXION SDK" to a third party.
  - SDK headers, samples and documents do not go into the repository or into a source package.
- Limited, §1: the license is "personal", "non-transferable" and "non-sublicensable".
  - CloudCompare cannot give SDK rights to other persons.
  - Each person who builds with the option gets the SDK from 3Dconnexion and accepts its license.
- §1 gives no patent license. §6 ends the license after a violation. §7 lets 3Dconnexion change the terms.
- Decisions that follow from the license:
  - The SDK is not committed. `TDxWare_SDK_DIR` points at the builder's own SDK.
  - The option is off by default. A build with the option off holds no SDK part.
  - The product does not ship `TDxNavLib.dll`. The driver installs it.
  - Product source names SDK headers in `#include` lines only. It holds no copy of SDK text or sample code.
- Requirement: Help > About shows the SDK credit when the option is on (§2).
  - Text, as the license gives it:
  - "3D input device development tools and related technology are provided under license from 3Dconnexion. © 3Dconnexion 1992 - 2025. All rights reserved."
  - The About dialog builds its text in `qCC/ccAboutDialog.cpp:34`–`:49`.
  - `CCAppCommon` gives the credit text through one exported function. The text is empty when the option is off. (designer's call)
  - Reason: the option's compile definition is private to `CCAppCommon`.
- Not settled by the license text: open questions 1 and 2.
  - Until question 1 has an answer, no shared preset and no release build turns the option on. (designer's call)
- Precedent, not an authority: the official build links the old 3DxWare SDK (ticket #53: `SiOpen` in its `CCAppCommon.dll`).

## Invariants
- One back end at a time, for each setting value and during each switch.
  - Mechanism: the manager's slot type holds one back end or nothing.
  - Mechanism: the selection result type names one back end or none. No setting value gives two open back ends.
  - Mechanism, macOS Auto: `connect` deletes the driver client before it opens HID (`Mouse3DInput.cpp:150`–`:151`).
  - Mechanism: one reconcile function is the only code that fills the slot. Start, menu and timer all call it.
  - Mechanism: the slot's one replace operation closes the held back end before it builds the next one.
- The setting acts only through the selection function.
  - Mechanism: the setting is an input of that function; no back end and no open function reads the store.
- HID opens on Windows while the driver runs only for the Direct HID setting.
  - Mechanism: the test is inside `HIDWorker::openDevice`, the only function that opens the device.
  - Mechanism: only a Direct HID permit skips the test. The permit type has no public constructor.
  - Mechanism: only the selection function makes a permit, and only for the effective setting Direct HID.
- The menu shows no value that the build cannot run.
  - Mechanism: the radio items come from the offered-values function only.
  - Mechanism: the effective-setting function changes each value that is not offered to the platform default.
- No dialog in command-line mode or silent mode.
  - Mechanism: only the manager asks for the dialog, and command-line mode builds no manager.
  - Mechanism: the warning-form function gives "line only" for command-line mode.
- The reconcile function runs no event loop.
  - Mechanism: it does not hold the presenter. It only posts a queued request.
- A setting change acts at once.
  - Mechanism: one handler is the only writer of the store; it stores the value, then calls the reconcile function.
- Navlib key events cannot reach today's view handlers.
  - Mechanism: the accessor table has no key event entry.
- Accessor work runs on the GUI thread and throws nothing.
  - Mechanism: the accessor table points only to the guard function.
- One writer of the camera per frame.
  - Mechanism: mutators write only the pending frame record; one commit function writes the view.
- A frame goes only to the view and the camera state that the driver read.
  - Mechanism: the frame record holds the epoch and target ID; the commit compares them.
- No pointer to a closed view.
  - Mechanism: the session has no member of a view pointer type; the resolver gives the view for one call.
- A session open does not move the camera.
  - Mechanism: `NlCreate` needs no view; the pose conversion is exact in both directions (tested).
- A hit point matches the picture it came from.
  - Mechanism: one record holds the painted camera; the hit method takes that record, not the live camera.
- CloudCompare cannot change the driver's rotation center.
  - Mechanism: the session has no code path that writes `pivot.user` or `pivot.position` to the port.
- The driver pivot is in the view only during a driver motion.
  - Mechanism: the pivot mutator writes only the kept value; the commit writes a pivot to the view only with the motion flag set.
- A build with the option off holds no SDK part.
  - Mechanism: the Navlib sources and the SDK link are inside the option's CMake branch; the SDK is not in the repository.
- No navlib call inside a callback.
  - Mechanism: the port is not reachable from accessor code; only queued slots hold it.
- Limit, not held by construction: with Auto, a driver that starts while HID is open. The supervisor timer bounds the time.
- Limit, not held by construction: with Direct HID and the driver running, double input can occur (owner). The dialog tells the user.
- Limit, not held by construction: the dialog at the start shows after the splash screen. An owner check holds it.
- Limit: the macOS and Linux rows have unit tests only. No person checked them on a device (deferred).
- Limit, not held by construction: no input from a closed back end after a switch. A test holds it.

## Tests
- Framework: Qt Test with `add_test`, as in `libs/qCC_db/test/CMakeLists.txt`.
- `libs/qCC_glWindow` has no test folder today. The builder adds one in the same style. (designer's call)

### Automatic, no SDK and no GL
- Pose: a known camera gives the expected 16 values (eye in `m30..m32`; right, up and back in the first three rows).
- Pose: get, then set, gives the same `viewMat` and `cameraCenter`. Cases: object-centered perspective, viewer-centered, orthographic.
- Pose: a pivot change through the conversion keeps the eye and the rotation.
- Pose: the orthographic getter reports an eye with every corner of the visible box in front of it.
- Pose: the orthographic setter gives the same result for two eye depths.
- Constants: `coordinateSystem` times `views.front` rotation is the identity; `coordinateSystem` equals the documented matrix.
- View volume: a projection matrix from `ccGL::Frustum` or `ccGL::Ortho` plus a scale gives the expected six values.
- View volume: vertical angle and `fov_deg` convert in both directions; landscape and portrait sizes.
- View volume: orthographic half width and focal distance convert in both directions.
- Locked angles: the conversion returns the angles that `GenerateViewMat` received, for a grid of angles and two axes.
- Locked angles: a rotation with roll gives angles in range and no error.
- Hit math: a ray through the painted eye gives the expected pixel; a ray that misses the eye gives "no data".
- Hit math: an orthographic ray not parallel to the view direction gives "no data".
- Hit math: a hit behind the origin, or outside the selection box with `selectionOnly`, gives "no data".
- Selection, Windows: each combination gives the result of its row in "Back-end selection".
  - Setting (Auto, 3Dconnexion driver, Direct HID) × driver runs (yes, no) × Navlib built (yes, no): 12 cases.
  - The saved value goes through the effective-setting function first.
  - The two cases "3Dconnexion driver, Navlib not built" give the results of Auto.
  - Each of the 12 cases with "Enable" off gives none.
  - The result holds a permit only in the four Direct HID cases.
  - The result holds the warning flag only in the two cases "Direct HID, driver runs".
  - Each none result with "Enable" on holds a reason.
- Selection, macOS: setting (Auto, 3Dconnexion driver, Direct HID) × driver runs (yes, no): 6 cases.
  - Auto gives "driver client, then HID" in both cases.
  - "3Dconnexion driver" gives "driver client only" in both cases.
  - Direct HID gives HID; the warning flag is set only with "driver runs".
- Selection, Linux: Direct HID gives HID with no warning flag, for both values of "driver runs".
- Selection, old 3DxWare build: "3Dconnexion driver" gives old 3DxWare.
- The platform is an input. The macOS and Linux rows run in the tests on Windows.
- Offered values: each row of "Back-end setting and menu" gives the expected list. No list is empty.
  - Each offered value is its own effective setting. Each other value gives the platform default.
  - The default is Auto on Windows and macOS, and Direct HID on Linux.
- Setting text: each value converts to its text and back. An empty store and an unknown text give the default.
- Warning form: command-line mode gives "line only" for each platform and each cause.
  - Windows and macOS, cause "open": dialog and line. Cause "timer": line only. Linux: no dialog.
  - Storage tests use a test store. They do not change the user's store.
- HID open rule, pure part: Windows, driver runs, no permit: refuse. With a permit: open. No driver: open.
- Reconcile, with a fake factory:
  - each switch between HID, Navlib and none records the close of the old back end before the open of the new one;
  - the count of open fake back ends is never more than one;
  - a change of only the warning flag opens and closes nothing; it writes one warning line and asks for no dialog;
  - ten timer runs with the same inputs write each log line one time and open nothing again;
  - a failed open is not tried again by the timer; a pick of the same item tries again;
  - an open for Direct HID with "driver runs" asks the fake presenter one time, after the open;
  - the reconcile function returns before the fake presenter runs;
  - a request at the start reaches the fake presenter only after the "main window ready" event;
  - a result of none leaves "Enable" checked; a later "driver runs" opens Navlib with no user action;
  - a pick of a radio item stores its text, and a new manager reads the same value;
  - a switch during a motion calls the release helper one time;
  - a motion signal that the old back end queued moves no view after the switch.

### Automatic, with the SDK headers and a fake port
- These tests build only when the option is on.
- The guard returns an error on a thread that is not the GUI thread, and touches no view.
- The guard returns an error for a callback parameter of a closed session.
- An exception inside an accessor becomes an error code.
- Every accessor returns `invalid_operation` with no target, with a modal widget, and with an inactive application.
- A transaction with `view.affine` changes the view only at `transaction == 0`.
- A frame after a target change is dropped, and one `motion = false` write is queued.
- A frame after an external camera signal is dropped, and one `motion = false` write is queued.
- Two frames in sequence with no external change both apply.
- The fake port records no call during an accessor.
- A failed create leaves the manager with no back end and opens no HID device. Cases: Auto and "3Dconnexion driver".
- A changed driver process identity closes the session and opens it again.
- A closed view during a motion gives errors and no crash.
- The create call receives the name "CloudCompare3DAccel".
- The fake port records no write of `pivot.user` or `pivot.position` in any test.
- A `pivot.position` write outside a motion does not change the view's pivot.
- Motion start writes the kept driver pivot to the view; the eye and the rotation stay the same.
- Motion end with auto-pick off gives back the pivot that the view had before the motion.
- Motion end with auto-pick on writes no pivot.
- The credit function returns the license text with the option on.

### GL tests
- A view paints a known plane; the hit method returns a point on that plane inside a tolerance.
- The hit method returns "no data" after a camera change and before the next paint.
- A GL test skips (`QSKIP`) when no context exists. The builder uses the rule of the mesh cache spec for a required run.

### Owner checks before the build
- Our build, driver running, "3D mouse > Enable" off: move the cap. Record whether the view moves.
  - Reason: this isolates the second input source that ticket #53 calls "believed".

### Owner checks on the SpaceMouse Enterprise, driver running
- The setting is Auto for this list.
- One cap move gives one camera move. Pan, zoom, turn; perspective and orthographic.
- The log names "Navlib" as the back end and shows no HID device line.
- The view does not jump at start, at the first cap move, or after a mouse drag.
- The Fit button and each view button give the same view as CloudCompare's own buttons.
- Rotation center (pass rule of "Hit test"), with the driver's automatic rotation center setting:
  - the view turns about a point on the surface that the user looks at; cloud and mesh; perspective and orthographic;
  - the pivot symbol is at the point that the view turns about;
  - the driver log shows `hit.lookat` answers with a point, not only "no data";
  - with "Auto-pick rotation center" off, the mouse turns about its own pivot again after a cap move.
- A change of the rotation center setting in 3Dconnexion Settings changes the behavior in CloudCompare.
- 3Dconnexion Settings shows the profile "CloudCompare3DAccel" for our build.
- Help > About shows the 3Dconnexion credit text.
- Two 3D views: the cap moves the active one; a switch gives no jump.
- Locked rotation axis: the horizon stays level; the next mouse drag gives no jump.
- A large cloud: motion uses LOD, and the full picture returns after release.
- A modal dialog open: the cap moves nothing.
- Driver probe: copy SDK `doc/navlib.xml` to the driver `Cfg` folder and run `navlib_probeInterface` (SDK `doc/navlib.pdf` §2.3.4).
  - The driver log shows no failed test for the registered properties.
- Stop `3DxService.exe` while CloudCompare runs: no crash, no hang; HID takes over.
- Start the driver again: Navlib takes over; one cap move gives one camera move.
- Start CloudCompare with no driver: HID works as today.
- The official build's 3D mouse settings still work after our build ran.

### Owner checks of the menu on the SpaceMouse Enterprise
- Build with Navlib, first start: File > 3D mouse shows "Enable", "Auto", "3Dconnexion driver", "Direct HID". "Auto" is checked.
- Auto, driver running: the log names "Navlib". One cap move gives one camera move.
- Auto, driver stopped: the log names "HID". The cap moves the view.
- 3Dconnexion driver, driver running: the log names "Navlib". One cap move gives one camera move.
- 3Dconnexion driver, driver stopped: the cap moves nothing.
  - The log gives the reason and shows no HID device line. "Enable" stays checked.
  - Start the driver: Navlib takes over with no menu action.
- Pick "Direct HID", driver running: the dialog opens one time.
  - The dialog names the double input and the 3Dconnexion service. The log holds a warning line.
  - After "OK": the log names "HID". The cap moves the view. Record whether each move arrives twice.
- Start CloudCompare with saved "Direct HID", driver running: the dialog opens in front, after the splash screen.
  - The main window is ready after "OK".
- "Enable" off, then on, with "Direct HID" and the driver running: the dialog opens again.
- Direct HID, driver stopped: the cap moves the view. No dialog opens.
  - Start the driver: one warning line shows in the console. No dialog opens.
- Command line with `-SILENT`, saved "Direct HID", driver running: no dialog opens, and the job ends.
- Command line with no `-SILENT`, same state: no Direct HID dialog opens.
- Switch between each pair of values with the driver running, with no restart:
  - the log shows the close of the old back end, then the open of the new one;
  - no crash and no hang;
  - back at Auto, one cap move gives one camera move.
- Pick another value during a cap move: the full picture returns; the LOD picture does not stay.
- Pick each value, then start CloudCompare again: the same item is checked, and the log names the same back end.
- Build with HID and no Navlib (today's preset): the menu shows "Auto" and "Direct HID" only.
  - Auto, driver running: the cap moves nothing. The log gives the reason and names "Direct HID".
  - Direct HID, driver running: the dialog opens, and the cap moves the view.

### Deferred checks, macOS and Linux
- This computer cannot build or run macOS and Linux (owner). These checks wait for such computers.
- Until then, only the unit tests cover the macOS and Linux rows.
- The macOS branch of `Mouse3DInput::connect` does not compile on Windows (`Mouse3DInput.cpp:136`–`:152`).
  - Its first compile is a deferred check. The same holds for the Linux build.
- macOS, driver helper running:
  - the menu shows "Enable", "Auto", "3Dconnexion driver", "Direct HID"; "Auto" is checked at the first start;
  - Auto: the log names the driver client, and the cap moves the view;
  - 3Dconnexion driver: the same result;
  - Direct HID: the dialog opens with the macOS text.
- macOS, driver helper stopped:
  - Auto: the log names "HID", and the cap moves the view;
  - 3Dconnexion driver: the cap moves nothing; the log gives the reason;
  - Direct HID: the cap moves the view, and no dialog opens.
- macOS: each value stays after a restart. A switch between values gives no crash and no hang.
- Linux: the menu shows "Enable" and one checked item "Direct HID". The cap moves the view as today. No dialog opens.

## Open questions for the owner
1. GPL and the stub library. Can a public CloudCompare binary link `TDxNavLib.lib`?
   - CloudCompare is under the GNU GPL, version 2 or later. A receiver of a GPL binary must be able to pass it on under the GPL.
   - Clause, §1: "a personal limited non-exclusive, non-transferable, non-sublicensable, world-wide, royalty-free, revocable license".
   - The design cannot settle this. The owner and the CloudCompare maintainers decide.
2. Confidentiality and public source. Can public source name the SDK interface?
   - Clause, §5: "The source code and instructions contained in the 3DCONNEXION SDK are trade secrets of 3Dconnexion".
   - Clause, §5: "you agree to maintain the confidentiality of such source code and instructions ... and not to disclose them to any third party".
   - The adapter source uses SDK function names and property names.
   - This file cites SDK header lines and quotes short SDK texts. Must they go before the contribution?
   - Fact for the answer: SDK `doc/navlib.pdf` page 1 says "Classification: Public documentation".

## Left to the builder
- The class, function and file names.
- The period of the supervisor timer.
- The tolerances and the pixel window limit of the hit test.
- The Windows API for the process test.
- The exact home of each generic function, inside the rule in "Code homes".
- The storage of the painted camera record, and the place in the paint path that writes it.
- The depth read for a window larger than 3 × 3 pixels (`getGLDepth` reads 3 × 3 at most, `ccGLWindowInterface.cpp:4187`–`:4203`).
- Link options for the stub library. The SDK sample ignores linker warning 4099.
- The form of the queued calls.
- The text of the log lines, and the level of the reason lines.
- The texts of the Direct HID dialog and its log line, inside the content rule in "Back-end setting and menu".
- The event that tells "the main window is visible and the splash screen is closed".
- The form of the presenter and of the queued dialog request.
- The key name of the setting, inside the rule in "Code homes".
- The form of the permit type, of the slot type and of the back-end factory.
- The test home for the selection, setting and reconcile tests.

## Follow-up tickets to file
- Export CloudCompare commands and images to the driver (command sets).
- ccViewer: use `cc3DMouseManager`, one copy of the handlers, Navlib, and the back-end setting.
- Run the deferred macOS and Linux checks on such computers (see "Deferred checks, macOS and Linux").
- A "do not show again" option for the Direct HID dialog, if the owner wants it later.
- Hit test for rays that do not fit the painted camera (second render or CPU ray cast), unless the pass rule pulls it into ticket #53.
- Driver view buttons with a locked rotation axis that is not +Z.
- Object move mode (`selection.affine`).
- A user pivot from CloudCompare for the 3D mouse (`pivot.user`), if the owner wants it later.
- Application frame timing (`frame.timingSource = 1`) when paint time limits the motion.
- `ccviewer.cpp:1104` calls `QObject::disconnect`, not `disconnectDriver`.

## Learnings to record in ticket #53
- The SDK ships a stub library only. The driver installs `TDxNavLib.dll` (measured in `System32`).
- A driver profile for the old SDK exists for `CloudCompare.exe` (measured).
- The SDK CMake target cannot carry the link alone (measured in the file; the link error is believed).
- The SDK header gives two types for three properties (`navlib.h:253` and `:561`).
- The SDK `.chm` file holds no text for the interface topics.
- The HID path sends the full 6-axis vector for each split report (`Mouse3DInput_hid.cpp:485`–`:489`, `:564`). Its part in the symptom is unknown.
- The source of the second input is not isolated.
- The SDK license allows object code only, and names its source and instructions confidential (§1, §5).
- SDK `doc/navlib.pdf` marks itself "Public documentation".
- Assumed: the 3D mouse menu saves its state. True: it saves nothing (`cc3DMouseManager.cpp:51`; no `QSettings` in the folder).

## Glossary
- **Navlib**: the 3Dconnexion navigation library; it computes the camera and calls CloudCompare to read and write it.
- **Driver**: the 3DxWare software (`3DxService.exe`); it owns the device and hosts the navlib.
- **Stub library**: `TDxNavLib.lib`; it lets the build link with no driver DLL in the product.
- **Accessor / mutator**: the read function and the write function for one property; the accessor table is the whole interface to the driver.
- **Property**: a named value such as `view.affine`; each decision in "Camera mapping" is about one property.
- **Session**: one open navlib connection (`NlCreate` to `NlClose`); the unit that the manager opens and closes.
- **Back end**: one way to get 3D mouse input (Navlib, HID, macOS driver, old 3DxWare); the unit of the one-owner rule.
- **HID**: direct reads of the USB device with hidapi; it stays closed while the driver runs, unless the setting is Direct HID.
- **Back-end setting**: the saved user choice in File > 3D mouse; one input of the selection function.
- **Auto**: the default setting value where offered; "the driver when it is there, HID when it is not".
- **3Dconnexion driver (setting value)**: the driver back end of the platform only (Navlib; macOS driver client); it never opens HID.
- **Direct HID**: the setting value that opens HID in each case; the one case where the HID refusal does not apply.
- **macOS driver client**: today's macOS back end that gets input from the 3Dconnexion driver; "3Dconnexion driver" selects it on macOS.
- **Driver helper**: the macOS driver process `3DConnexionHelper`; it is "driver runs" on macOS.
- **Offered values**: the setting values that one platform and build can run; the source of the radio items.
- **Platform default**: the first offered value; the value in use when the store has none that the build offers.
- **Effective setting**: the saved value, or the platform default; the value that the selection function gets.
- **Direct HID dialog**: the modal warning that the owner ruled; it shows when Direct HID opens while the driver runs.
- **Warning form**: "dialog and line" or "line only"; one pure function gives it, so command-line mode gets no dialog.
- **Presenter**: the one function that shows the dialog; tests replace it.
- **Command-line mode / silent mode**: CloudCompare with no main window (`-SILENT` hides its console too); no dialog can show there.
- **Deferred check**: an owner check that waits for a macOS or Linux computer; unit tests cover its rows until then.
- **Selection function**: the pure function that names the one wanted back end; the only user of the setting.
- **Slot**: the manager's one holder for a back end; its type makes two open back ends impossible.
- **Reconcile function**: the one function that makes the slot equal to the selection result; each switch goes through it.
- **Direct HID permit**: a value that only the selection function makes; `openDevice` skips the driver test only with it.
- **Warning flag**: the part of the selection result that says "Direct HID and the driver both run"; it starts the dialog or the line.
- **Warning line**: a log line of warning level; the only warning when the driver starts later, and in command-line mode.
- **Radio items**: menu items of which one is checked at a time; they show the offered values.
- **Port**: the four function pointers to the navlib; it lets tests replace the driver.
- **Guard function**: the one entry for every callback; it holds the thread, session and exception rules.
- **Target**: the 3D view that an accessor call acts on; found again for each call.
- **Camera affine (`view.affine`)**: the camera-to-world matrix; the inverse of CloudCompare's view matrix.
- **Row vectors**: the navlib default matrix layout; it makes the 16 values equal to the OpenGL array order.
- **Eye**: the camera position in world coordinates; `cameraCenter` is the eye only in viewer-centered mode.
- **Object-centered / viewer-centered**: the two CloudCompare rotation modes; they decide how the eye and `cameraCenter` relate.
- **Focal distance**: the eye-to-pivot depth; in orthographic projection it sets the zoom.
- **View volume**: left, right, bottom, top, near, far of the projection; the source of `view.frustum`, `view.fov` and `view.extents`.
- **Extents**: the orthographic view box; the driver zooms an orthographic view by writing it.
- **Transaction**: the bracket around one driver frame; its end is the commit point.
- **Motion flag**: the driver's "navigation active" state; a write of false makes the driver read the camera again.
- **Pending frame record**: the values of one transaction before the commit; it keeps mutators away from the view.
- **Commit**: the one function that writes a frame to a view.
- **Camera epoch**: a counter of camera changes that the driver has not read; it stops a stale frame.
- **Pivot**: the rotation center; the view has one for the mouse, and the driver computes its own for the 3D mouse.
- **Driver pivot**: the last `pivot.position` that the driver sent; the view shows it only during a driver motion.
- **User pivot (`pivot.user`)**: the navlib state that turns off its own pivot rules; this design never sets it.
- **Auto-pick rotation center**: CloudCompare's own pivot pick at the screen center; it decides the pivot write at motion end.
- **Hit test**: the driver's question "what does this ray hit"; the base of its automatic pivot.
- **Aperture**: the ray diameter on the near plane; it sets the size of the depth window.
- **Painted camera**: the camera of the last 3D paint; the only camera that matches the stored depth buffer.
- **Supervisor timer**: the low-rate call of the reconcile function; it sees a driver that starts or stops.
- **Profile**: the driver's settings for one application, chosen by the name given to `NlCreate` ("CloudCompare3DAccel").
- **Command set**: the list of application actions that the driver can put on buttons; not exported in this work.
- **Object code form**: the compiled form of the SDK; the only form that its license lets a product distribute.
- **Attribution (SDK credit)**: the fixed 3Dconnexion text that the license requires in the About box.
- **GPL**: CloudCompare's license; open question 1 asks if it permits a link to the stub library.
- **Probe command**: a driver test of the accessors, run from a device button; it checks the interface on the real driver.
- **LOD**: the reduced drawing during motion; it makes the depth buffer sparse.
- **Locked rotation axis**: the CloudCompare mode that limits rotation to two angles; the commit converts to those angles.
- **Bubble view**: the CloudCompare mode with a fixed eye; the commit applies rotation only.
