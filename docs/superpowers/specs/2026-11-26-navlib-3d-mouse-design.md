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
- Owner choice, 2026-11-26: "Yes, menu". A saved setting in the 3D mouse menu chooses the back end.
- Owner choice, 2026-11-26: "Same menu in ccViewer". ccViewer gets the same setting and a Navlib session.
- Review 1 (2026-11-26) gave the verdict "Approve with changes". This file holds its changes. See "Review 1".

## Today
- Paths in this section are below `libs/CCAppCommon/devices/3dConnexion/` unless a folder is named.
- Build options: `OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE` (Windows) and `OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI` (`CMakeLists.txt:1`–`:4`).
- The owner's preset sets HIDAPI only (`CMakePresets.json:40`).
- The 3DxWARE option needs `si.h` and `siapp.lib` (`Mouse3DInput.cpp:58`–`:61`, `CMakeLists.txt:41`). The SDK does not contain them.
- `Mouse3DInput::connect` opens the back end (`Mouse3DInput.cpp:119`). It has two callers: the manager and ccViewer.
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
  - A manual "Enable" with no device writes an error line (`cc3DMouseManager.cpp:84`–`:87`).
  - The manager holds the back end in a plain pointer (`cc3DMouseManager.h:61`).
  - The manager ignores input while the application is not active (`cc3DMouseManager.cpp:39`–`:42`, `:328`).
- Saved settings use `QSettings` with key names from `ccPS`.
  - Example: `libs/CCAppCommon/src/ccOptions.cpp:69`–`:93`. Key names: `libs/CCPluginAPI/include/ccPersistentSettings.h:23`–`:133`.
  - CloudCompare and ccViewer have separate stores (`qCC/ccApplication.cpp:92`, `ccViewer/ccViewerApplication.cpp:28`).
- CloudCompare log: a warning line makes the console visible (`qCC/ccConsole.cpp:300`–`:308`).
  - An error line opens a dialog box (`qCC/ccConsole.cpp:338`–`:348`).
- macOS and Linux: the HID open warns when the driver helper runs (`Mouse3DInput_hid.cpp:297`–`:307`).
  - The helper test is a `pgrep` for `3DConnexionHelper` (`Mouse3DInput_hid.cpp:103`–`:108`).
  - On macOS the helper holds the device, and HID then gets no report (`Mouse3DInput_hid.cpp:100`–`:102`).
- Command-line mode builds no `MainWindow`, so no 3D mouse manager exists there (`qCC/main.cpp:229`–`:237`).
  - `-SILENT` is an option of command-line mode only (`qCC/ccCommandLineParser.cpp:164`–`:168`).
- The manager starts inside the `MainWindow` constructor (`qCC/mainwindow.cpp:338`).
  - At that time the main window is not shown, and a splash screen stays on top (`qCC/main.cpp:199`–`:200`, `:244`, `:256`).
- A motion vector moves the active view through `Mouse3DInput::Apply` (`cc3DMouseManager.cpp:326`–`:336`, `Mouse3DInput.cpp:457`–`:583`).
  - `Apply` pans with `moveCamera`, turns with `rotateBaseViewMat`, and zooms the orthographic view through the focal distance.
  - `Apply` also sets LOD and the "3D mouse active" flag at each frame, then redraws (`Mouse3DInput.cpp:552`–`:582`).
- Button handlers call `setView` and the zoom commands (`cc3DMouseManager.cpp:123`–`:214`).
- ccViewer today:
  - It has its own copy of the handlers and uses `Mouse3DInput` directly (`ccViewer/ccviewer.cpp:1099`–`:1362`).
  - Its constructor enables the device before the window shows (`ccviewer.cpp:98`, `ccViewer/main.cpp:98`, `:105`).
  - Its menu is Options > 3D mouse, with one "Enable" action from the form (`ccViewer/ui_templates/ccviewer.ui:168`–`:177`, `:184`).
  - It has no timer and no saved setting for the 3D mouse.
  - Its motion handler has no test for an active application (`ccviewer.cpp:1345`–`:1351`).
  - Its release handler does not clear the "3D mouse active" flag (`ccviewer.cpp:1353`–`:1362`).
  - It is a `ccMainAppInterface` with one 3D view (`ccViewer/ccviewer.h:37`–`:38`, `:77`–`:80`).
  - Its `getSelectedEntities()` returns an empty list (`ccviewer.cpp:1364`–`:1368`).
  - Its logger shows error lines only, each as a dialog box (`ccViewer/ccviewerlog.h:42`–`:48`).
  - Its logger starts after its constructor (`ccViewer/main.cpp:98`–`:103`).
  - It has no command-line mode and no splash screen (`ccViewer/main.cpp:57`, `:105`).
- Camera state: `ccViewportParameters` (`libs/qCC_db/include/ccViewportParameters.h`).
  - `viewMat` holds the rotation only (`:124`–`:125`).
  - `computeViewMatrix` builds the world-to-camera matrix (`libs/qCC_db/src/ccViewportParameters.cpp:230`–`:247`).
  - The rotation center is the pivot (object-centered) or the camera center (viewer-centered) (`ccViewportParameters.cpp:225`–`:228`).
  - Object-centered mode keeps `focalDistance == cameraCenter.z - pivotPoint.z` (`ccViewportParameters.cpp:289`–`:317`).
- Window setters and the focal distance (`libs/qCC_glWindow/src/ccGLWindowInterface.cpp`):
  - `setCameraPos` computes the focal distance again in object-centered mode (`:1418`–`:1432`, `ccViewportParameters.cpp:299`–`:307`).
  - `setPivotPoint` does the same in each call (`:1466`, `ccViewportParameters.cpp:289`–`:297`).
  - `setFocalDistance` writes the focal distance (`:1401`–`:1416`).
- The "3D mouse active" flag is `m_mouseMoved` (`ccGLWindowInterface.cpp:4566`–`:4574`).
  - A mouse press and a mouse release clear it (`:6433`, `:6892`).
  - While it is set, the auto-pick and the LOD refine do not run (`:4935`, `:4976`).
- Projection: `ccGLWindowInterface::computeProjectionMatrix` (`ccGLWindowInterface.cpp:1552`).
  - Perspective: half width at near = `zNear * tan(fov/2)`; half height = half width × height/width (`:1670`–`:1672`).
  - Orthographic: half width = `|focalDistance| * tan(fov/2)` (`:1716`–`:1719`).
  - The model-view matrix also holds a scale for portrait windows (`ccViewportParameters.cpp:249`–`:267`, `ccGLWindowInterface.cpp:1749`–`:1759`).
- The active view is the active MDI sub-window (`qCC/mainwindow.cpp:6618`–`:6637`). More than one 3D view can exist.
  - `ccMainAppInterface` gives the active view only (`libs/CCPluginAPI/include/ccMainAppInterface.h:47`).
  - `MainWindow::GetGLWindows` gives each view (`qCC/mainwindow.h:97`).
  - A view sends `aboutToClose` at its close event (`ccGLWindowInterface.cpp:4677`–`:4686`).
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
1. One cap move gives one camera move. Conditions: a build with Navlib, the driver running, the setting Auto or "3Dconnexion driver".
2. The driver moves the camera of the active 3D view through Navlib accessors.
3. The driver features work: navigation modes, pivot, fit, and the view buttons.
4. HIDAPI stays: for computers without the driver, for builds without Navlib, for Direct HID, for Linux and for macOS.
5. Each application runs one back end at a time, for each setting value and during each switch.
6. The camera does not jump when the session opens, the active view changes, or another input moves the camera.
7. The application does not crash or hang when the driver is absent, stops, or starts again.
8. All GL work and all widget work stay on the GUI thread.
9. A saved setting in the 3D mouse menu chooses the back end: Auto, 3Dconnexion driver, or Direct HID (owner).
   - The setting exists on each platform. Each platform offers only the back ends that it has (owner).
10. A change of the setting switches the back end at once, with no restart (owner).
11. ccViewer has the same menu, the same setting, the same back ends and a Navlib session (owner).
12. No view stays in the motion state after the motion ends, for each cause of the end.

## Non-goals
- No export of CloudCompare commands or images to the driver. A later ticket does it (owner).
- No object move mode (`selection.affine`). The driver moves the camera only. A later ticket does it (owner).
- No user pivot from CloudCompare (`pivot.user`). The driver picks the rotation center (owner).
- No walk mode data (`model.floorPlane`, `model.unitsToMeters`). CloudCompare has no floor and no length unit.
- No change to how the Linux and macOS back ends read the device. Only the choice of back end is new there (owner).
- No removal of the old `OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE` path.
- No change to mouse navigation, and no change to CloudCompare's own pivot pick.
- No application frame timing (`frame.timingSource` stays 0).
- No echo of 3D mouse motion to linked cameras. Today's path has none.
- No new dependency other than the SDK.
- No saved state for the "Enable" action. Each start enables the device, as today.
- No stop of the 3Dconnexion service by the application. The Direct HID dialog only tells the user.
- No "do not show again" option in the Direct HID dialog. (designer's call)
- No dialog for the setting Auto. A warning line and the status item tell the user. (designer's call)
- No hot-plug of a HID device. A device that the user connects later needs a user action, as today.
- No macOS or Linux owner check in this work. This computer cannot run them; they are deferred (owner).

## Anti-goals
- Double input in a build with Navlib with the setting Auto or "3Dconnexion driver".
- HID open while the driver runs, with no warning to the user.
- Two back ends open in one application at the same time, for any setting value or any switch.
- In a build with Navlib: a HID open while the driver runs that the user did not choose.
- A menu value that the build cannot run.
- An inactive 3D mouse with no visible reason.
- A setting change that needs a restart.
- Input from a closed back end that moves a view after a switch.
- A view left in the motion state (LOD, "3D mouse active", driver pivot) after a motion ends.
- A dialog in command-line mode.
- A dialog that opens inside the reconcile function, or behind the splash screen at start.
- A dialog that the supervisor timer opens while the user works.
- An error-level log line from 3D mouse code. It opens a dialog box in each application.
- A navlib close while a navlib callback is on the stack.
- A camera jump when the driver connects.
- A crash or a hang when the driver is absent or starts again.
- A camera write to a view that the driver did not read.
- A hit point computed from a depth buffer and a camera that do not match.
- GL calls or widget calls on a thread that is not the GUI thread.
- A C++ exception that leaves a Navlib callback.
- A pointer to a closed 3D view.
- Session logic that only a build with the SDK can test.

## Constraints
- Platform: Windows x64. The SDK is "3DxWare SDK 4 for Microsoft Windows" (SDK `readme.txt:1`).
- The driver must be 3DxWare 10.8.12 or newer (SDK `readme.txt:9`–`:10`).
- SDK parts in use: `inc/navlib/*.h`, `inc/siappcmd_types.h`, `lib/x64/TDxNavLib.lib`, `TDxWare_SDKConfig.cmake`, and the documents in `doc/`.
  - `navlib_types.h` includes `siappcmd_types.h` (SDK `inc/navlib/navlib_types.h:45`).
- The Navlib C interface has five functions (SDK `inc/navlib/navlib.h:630`–`:671`).
  - `NlCreate`, `NlClose`, `NlReadValue`, `NlWriteValue`, `NlGetType`.
- `TDxNavLib.lib` is a stub. It loads `TDxNavLib.dll` by name at run time.
  - Measured: the library holds `NlLoadLibrary`, `LoadLibraryA` and the name `TDxNavLib`.
  - Doc: "It provides stubs for the driver routines that live in the DLL" (SDK `readme.txt:33`–`:34`).
  - Believed: `NlCreate` returns an error when the DLL is absent. An owner check confirms it.
- Thread rule: with `bMultiThreaded == false`, the navlib calls the accessors on the thread that called `NlCreate` (SDK `doc/navlib.pdf` §3.5.6).
- Navlib frame: Y up, X right, Z out of the screen; the camera looks down its negative Z axis (SDK `doc/navlib.pdf` §3.2).
- Matrix layout: default options use row vectors. The eye position is in `m30, m31, m32` (SDK `samples/GettingStarted/Getting started.pdf`, "Determining Row or Column Vectors").
  - Caution: the header uses other terms. It says "The default is column major order" (SDK `navlib_types.h:1964`–`:1972`).
  - Believed: both texts mean one memory layout, the OpenGL array order. The probe command settles it (see "Tests").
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
   - It throws exceptions (SDK `inc/SpaceMouse/CNavigation3D.hpp:164`–`:166`).
   - It prints to `std::cout` only in a debug build with `TRACE_NAVLIB` (`CNavigation3D.hpp:171`–`:185`). That is not a reason.
   - Its accessor classes use SDK types. Session logic then needs the SDK for each test.
   - Rejected. (designer's call)
3. Full Navlib through the C interface with a CloudCompare adapter. **Chosen.** (designer's call)
   - Five functions and one accessor table.
   - One guard function holds the thread rule and the exception rule for every accessor.
   - The session logic uses own types. It builds and runs its tests with no SDK.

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
   - The process can exist before `NlCreate` can succeed. The timer tries a failed Navlib open again.
2. `NlCreate` success only.
   - Rejected: a failed `NlCreate` with a running driver then opens HID, and double input returns.

### HID open rule (sub-decision of approach 3)
1. The driver test stays inside `HIDWorker::openDevice`. Only a HID permit skips it. **Chosen.** (designer's call)
   - Only the selection function makes a permit. It needs an effective setting.
   - Only the settings reader makes an effective setting.
2. The driver test moves to the manager.
   - Rejected: the rule is then far from the one function that opens the device.
3. `openDevice` gets a true/false argument "ignore the driver".
   - Rejected: each caller can pass true. The rule then depends on review, not on a type.

## Decisions
- 2026-11-26, owner: native Navlib support with the downloaded SDK (option "b").
- 2026-11-26, owner: full Navlib; the driver moves the camera.
- 2026-11-26, owner: no thin Navlib; no old 3DxWare v3 SDK; no stop of the driver.
- 2026-11-26, owner: no code from the SDK samples or from other projects.
- 2026-11-26, owner: driver runs and no Navlib session opens: "Yes, inactive". The 3D mouse stays inactive, with a log line. No HID fallback.
  - This holds in a build with Navlib, for the settings Auto and "3Dconnexion driver".
  - A later ruling replaces it for Auto in a build without Navlib. See "Auto rule".
- 2026-11-26, owner: back-end choice: "Yes, menu". A saved setting in the 3D mouse menu has three values.
  - Values: Auto (default), 3Dconnexion driver, Direct HID. See "Back-end setting and menu".
- 2026-11-26, owner: Direct HID warning: "Dialog box". A modal dialog shows when Direct HID opens while the service runs.
- 2026-11-26, owner: macOS and Linux: "Add a choice there too". Each platform offers only its own back ends.
  - macOS: Auto, the macOS driver, Direct HID. Linux: Direct HID only.
  - macOS and Linux cannot be tested on this computer. Their owner checks are deferred.
- 2026-11-26, owner: command export: "Later ticket".
- 2026-11-26, owner: "I was going to contribute it back to the public". The SDK license rules are in "SDK license and the public contribution".
- 2026-11-26, owner: driver profile: "New name". The name is "CloudCompare3DAccel".
- 2026-11-26, owner: rotation center: "Driver picks". The driver chooses it, not CloudCompare's pivot.
- 2026-11-26, owner: object mode: "Then just camera mode". Object mode is a later ticket.
- 2026-11-26, owner, review 1: SDK text in the public file and source: "Anyone can download the sdk and use it. I think it's ok".
- 2026-11-26, owner, review 1: "Same menu in ccViewer".
- 2026-11-26, owner, review 1: Auto in a build without Navlib: "HID by default. If navlib is detected then flip appropriate settings".
- 2026-11-26, owner, review 1: pivot symbol at the driver's rotation center: "In first version".
- Every other decision below is marked "(designer's call)".

### Code homes
- 3D mouse code: `libs/CCAppCommon/devices/3dConnexion/`.
- Navlib adapter: the accessor table, the value conversion and the product port. It includes SDK headers.
  - It is built on Windows only, when the new option is on.
  - Navlib types stay inside the adapter. No public header of `CCAppCommon` includes an SDK header. (designer's call)
- Session core: the frame record, the commit, the epoch, the motion record, the pivot rules, the guard rules, the resolver. (designer's call)
  - It uses own types and CloudCompare types. It includes no SDK header.
  - It reaches a view through one small view interface. The product gives an adapter for `ccGLWindowInterface`.
  - It reaches the navlib through the port, in own types.
  - Reason: its tests then build and run with no SDK and no GL (review 1, I8).
- Camera pose conversion for `ccViewportParameters`: `libs/qCC_db`, next to that class. It is generic. (designer's call)
- View volume, locked-angle conversion, painted camera and depth hit: `libs/qCC_glWindow`. They are generic. (designer's call)
- `cc3DMouseManager` is the one owner of the 3D mouse, in CloudCompare and in ccViewer.
- The back-end setting, the settings reader, the selection function and the "driver runs" test are not Navlib code. (designer's call)
  - They are in the same folder. They build in each 3D mouse build. They include no SDK header.
- The key name of the setting goes in `ccPersistentSettings.h`, with the other keys (`:23`–`:133`). (designer's call)
- 3D mouse code writes its log lines through one helper. The helper has print level and warning level only. (designer's call)

### Back-end setting and menu
- 2026-11-26, owner: "Yes, menu". The setting has three values:
  - Auto (default): see "Auto rule".
  - 3Dconnexion driver: Navlib only. With no driver, the 3D mouse is inactive and a log line gives the reason.
  - Direct HID: HID only. With the service running, a dialog box tells the user about double input.
  - These lines give the Windows meaning. The rows for each platform are in "Back-end selection".
- 2026-11-26, owner: "Add a choice there too". The setting exists on each platform.
- 2026-11-26, owner: "Same menu in ccViewer". See "ccViewer".
- The setting is one input of the selection function. It has no other effect. (designer's call)
- Menu: the 3D mouse menu keeps "Enable". It gets one group of radio items and one status item. (designer's call)
  - Today's menu code: `cc3DMouseManager.cpp:361`–`:373`.
  - Order: "Enable", a separator, the radio items, a separator, the status item.
  - Item texts: "Auto", "3Dconnexion driver", "Direct HID". They go through `tr`, as "Enable" does (`:366`).
  - The group is exclusive: one item is checked at a time.
  - CloudCompare: the menu is in File (`qCC/mainwindow.cpp:456`). ccViewer: it is in Options (see "ccViewer").
- Status item: one disabled item that gives the state of the 3D mouse. (designer's call; open question 4)
  - Text: the open back end, or the reason for none. It also gives the double input warning.
  - The reconcile function sets it after each change of its result. One pure function makes the text.
  - Reason: ccViewer shows no print line and no warning line (`ccViewer/ccviewerlog.h:42`–`:48`).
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
  - The default is Auto where Auto is offered. Linux: Direct HID. Old 3DxWare build: 3Dconnexion driver.
  - The effective setting is a type with no public constructor. Only the settings reader makes one. (designer's call)
  - The settings reader takes a store, the platform and the build options. Tests give it a test store.
- Storage: `QSettings`, as `ccOptions` does (`libs/CCAppCommon/src/ccOptions.cpp:69`–`:93`). (designer's call)
  - The stored value is a fixed text: `auto`, `driver` or `hid`. It is not the translated item text.
  - No stored value, or an unknown text: the platform default.
  - A stored value that the build does not offer stays in the store until the user picks an item.
  - The manager reads the store one time, in its constructor, before the first selection (`cc3DMouseManager.cpp:44`–`:52`).
  - The handler of the radio items is the only writer. It stores the value, then calls the reconcile function.
  - Believed: the official build uses the same store (same names, `qCC/ccApplication.cpp:92`). It has no code for this key.
  - Limit: a build with Navlib and a build without it can share one store. A saved `driver` acts as Auto in the second build.
- "Enable" stays. It is not saved, as today (`cc3DMouseManager.cpp:51`). (designer's call)
  - "Enable" shows the user's choice. A result of none does not clear the check mark.
  - This changes today's rule (`cc3DMouseManager.cpp:79`–`:98`).
  - Reason: the supervisor timer opens the back end later, when the driver starts.
  - "Enable" off: the radio items stay active. A pick is saved and acts at the next "Enable".
- A user action with no usable back end (for example, "Enable" with no device): (designer's call)
  - one warning line gives the reason, and the status item gives the same reason;
  - no dialog opens. Today's error line goes (`cc3DMouseManager.cpp:84`–`:87`).
  - Reason: an error line opens a dialog inside the reconcile function (`qCC/ccConsole.cpp:338`–`:342`).
  - CloudCompare: the warning line makes the console visible (`qCC/ccConsole.cpp:300`–`:308`).

### Auto rule
- 2026-11-26, owner: "HID by default. If navlib is detected then flip appropriate settings".
- The lines below give the reading of this ruling. (designer's call)
- Auto starts from HID. HID is the back end while Navlib is not detected.
- "Navlib is detected": the build has Navlib, and the driver runs. One pure function gives the answer.
- "Flip appropriate settings": the reconcile function changes the run-time state from HID to Navlib.
  - The state: the open back end, the HID permit, the warning flag, the status item and the log line.
  - Nothing is saved. The stored value stays `auto`.
  - Reason: Auto must go back to HID when the driver stops. A saved flip makes Auto equal to "3Dconnexion driver".
- Build without Navlib: Navlib is never detected. Auto opens HID, also while the driver runs.
  - This replaces the earlier row "Auto, driver runs: inactive" for this build.
  - The double input risk is the user's (owner).
  - The Direct HID dialog does not show for Auto. One warning line and the status item tell the user. (designer's call; open question 3)
    - Reason: the owner's dialog ruling names Direct HID ("Direct HID warning").
    - Reason: Auto is the default. The owner's preset build then shows a dialog at each start (`CMakePresets.json:40`).
    - Reason: the dialog is about a pick. With Auto the user picked nothing.
- Build with Navlib: Auto uses Navlib when the driver runs, and HID when it does not.
  - Navlib is detected and `NlCreate` fails: the 3D mouse is inactive. HID does not open (owner: "Yes, inactive").
  - The new ruling does not change that row. It names builds without Navlib.
- macOS: Auto keeps today's rule. See "Back-end selection".

### Direct HID dialog
- Owner: "Dialog box".
- It is a modal dialog box on the main window, with one "OK" button.
- When: each time HID opens for the setting Direct HID while the driver runs. (designer's call)
  - This covers a pick of "Direct HID", "Enable" on, and the start.
  - Not chosen: one time for each session. The chosen rule keeps no state.
- The driver starts later, while HID is open: a warning line only, and no dialog. (designer's call)
  - Reason: a timer must not open a modal dialog over the user's work.
- A warning line goes to the log in each case, also with the dialog. The status item holds the warning too.
- Windows text: the 3Dconnexion driver also sends input; each move can arrive twice.
  - It tells the user to stop the 3Dconnexion service, or to pick "Auto".
- macOS text: the driver helper can hold the device; the cap can then move nothing. (designer's call)
  - It tells the user to quit the helper, or to pick "Auto".
  - The log line there is today's line (`Mouse3DInput_hid.cpp:297`–`:307`).
- Linux: no dialog. The design knows no driver there.
- The application does not stop the service (owner: "no stop of the driver").
- The dialog does not delay the back end and does not run inside the reconcile function. (designer's call)
  - HID opens first. The reconcile function then posts one queued request for the dialog.
  - Reason: a modal dialog runs an event loop. The timer can then call the reconcile function again.
  - One presenter function shows the dialog. Tests give a fake presenter.
- At the start, the request waits for the "main window ready" event of the application. (designer's call)
  - CloudCompare: the main window is visible and the splash screen is closed (`qCC/main.cpp:244`, `:256`).
  - ccViewer: the window is visible (`ccViewer/main.cpp:105`).
- Warning form: one pure function gives "dialog and line", "line only" or "nothing".
  - Inputs: the platform, the effective setting, and the cause (open or timer).
  - Direct HID, Windows or macOS, cause "open": dialog and line. Cause "timer": line only.
  - Auto, Windows build without Navlib: line only, for each cause.
  - Linux: nothing.
- Command-line mode has no dialog and no warning line. It builds no manager and opens no 3D mouse (`qCC/main.cpp:229`–`:237`).
  - The warning-form function has no command-line input. Such an input is dead code.

### Back-end selection
- Back ends: Navlib session, HID worker, macOS driver client, old 3DxWare. "None" is also a result.
- One pure function gives the wanted back end. (designer's call)
  - Inputs: platform, build options, user "Enable" state, the effective setting, "driver runs".
  - Result: one value that names one back end or none. It cannot name two open back ends.
    - macOS has one more value: "driver client, then HID". It is one open operation with one result.
  - The result also holds the reason for none, the HID permit, and the warning flag.
  - User "Enable" off: none.
  - Windows, Navlib built:
    - Auto, driver runs: Navlib.
    - Auto, no driver: HID, with no permit.
    - 3Dconnexion driver, driver runs: Navlib.
    - 3Dconnexion driver, no driver: none, with one log line that gives the reason (owner).
    - Direct HID, driver runs: HID with the permit, and the warning flag (owner).
    - Direct HID, no driver: HID with the permit.
  - Windows, HID built, Navlib not built:
    - Auto, driver runs: HID with the permit, and the warning flag (owner; see "Auto rule").
    - Auto, no driver: HID with the permit.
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
- `cc3DMouseManager` holds the back end in one slot that can hold one back end or nothing. (designer's call)
  - The slot has one replace operation. It closes the held back end before it builds the next one.
- One reconcile function is the only code that fills the slot. (designer's call)
  - Callers: the manager start, the "Enable" action, the radio items, the supervisor timer.
  - It runs the selection function and compares the result with the last result.
  - Other back end: it closes the open one, then opens the wanted one. The slot is empty between the two steps.
  - Same back end, other warning flag: it writes the warning line or not. It opens and closes nothing.
  - It writes a log line and sets the status item only when the result changes.
  - It opens each back end through one factory. Tests give a fake factory.
  - It shows no dialog. It posts a queued request (see "Direct HID dialog").
  - It writes no error-level line. It uses the log helper (see "Code homes").
- Failed opens: (designer's call)
  - A failed HID open is not tried again by the timer. A new result or a user action tries again.
    - Reason: `openDevice` writes a warning at each failed open (`Mouse3DInput_hid.cpp:242`, `:293`). A timer must not repeat it.
  - A failed Navlib open is tried again by the timer.
    - Reason: `3DxService.exe` can exist before `NlCreate` can succeed. The 3D mouse must not stay inactive.
    - The delay starts at one timer period. It doubles after each failure, up to a fixed maximum.
    - Log: one line at the first failure, one line when the error code changes, one line at success.
    - HID does not open while the timer waits (owner: "Yes, inactive").
- Re-entry: the reconcile function has a re-entry flag. (designer's call)
  - A call during a run sets a "run again" mark and returns. The outer run then runs one more time.
  - A session open or close waits while a navlib callback is on the stack (see "Threading and the callback guard").
    - The reconcile function then posts one queued call of itself and returns.
  - Reason: the timer also fires in a nested event loop.
- A switch is clean (owner: stop one, start the other):
  - HID: the worker thread stops and joins before the next open (`Mouse3DInput.cpp:242`–`:255`).
  - Navlib: `NlClose` returns before the next open.
  - A close during a motion runs the motion end first (see "Motion state").
  - The manager deletes the closed back end. Input that it queued moves no view.
  - Believed: Qt drops the queued signals of a deleted receiver. A test confirms it.
- HID open rule: `HIDWorker::openDevice` (`Mouse3DInput_hid.cpp:231`) calls the same "driver runs" function on Windows.
  - It refuses when the driver runs and the caller gives no HID permit.
  - The permit is a type with no public constructor. Only the selection function makes one.
  - The selection function makes a permit in two cases only:
    - the effective setting is Direct HID;
    - the effective setting is Auto, and the build has no Navlib.
  - The selection function takes the effective setting as its type. A caller cannot pass a plain value.
  - `Mouse3DInput::connect` takes the selection result (`Mouse3DInput.h:55`). The result holds the permit.
    - Today's form of `connect` goes. Its two callers both use the manager now.
    - macOS: `connect` opens the driver client, HID, or the driver client and then HID, as the result says.
    - macOS, Auto: `connect` deletes the client before it opens HID (`Mouse3DInput.cpp:150`–`:151`). One back end stays open.
  - Limit: a caller can give the settings reader a store that it made. That is deliberate misuse. Review holds it.
- Where the refusal applies (Windows, driver runs): each open with no permit.
  - Case: Auto in a build with Navlib, when the driver starts between the selection and the open.
  - The next timer run then gives the result Navlib.
- The setting "3Dconnexion driver" never calls `openDevice`.
- macOS and Linux have no refusal, as before. Their warning stays (`Mouse3DInput_hid.cpp:297`–`:307`).
- A supervisor timer in the manager calls the reconcile function at a low rate. (designer's call)
  - The timer runs on Windows only. (designer's call)
    - Reason: the macOS helper test starts a process and waits for it (`Mouse3DInput_hid.cpp:106`).
    - macOS and Linux run the reconcile function at the start and at each user action.
  - The wanted back end differs from the open one: the manager closes the open one, then opens the wanted one.
  - The driver process identity changed (other process ID): the manager closes the session and opens it again.
  - The timer also runs the motion test of the session (see "Motion state").
- Limit, Auto in a build with Navlib: the driver can start while HID is open. Both paths then act for at most one timer period.
- Limit, Auto in a build without Navlib: with the driver running, both paths can act (owner). A warning line tells the user.
- Limit, Direct HID: with the driver running, both paths can act while the setting stays.
  - The owner accepted this. The dialog and the warning line are the only guard.
- The log and the status item name the open back end after each change.

### ccViewer
- 2026-11-26, owner: "Same menu in ccViewer". ccViewer gets the same menu, setting, back ends and Navlib session.
- ccViewer creates one `cc3DMouseManager`, as `MainWindow` does (`qCC/mainwindow.cpp:452`–`:459`). (designer's call)
  - ccViewer is a `ccMainAppInterface` (`ccViewer/ccviewer.h:37`–`:38`). The manager needs no other type.
  - It has the functions that the manager's button handlers call (`ccviewer.h:102`, `:107`–`:110`, `:145`).
  - It links `CCAppCommon` (`ccViewer/CMakeLists.txt:67`).
- ccViewer's own 3D mouse code goes: (designer's call)
  - the `Mouse3DInput` member, `enable3DMouse`, `release3DMouse` and the six handlers (`ccviewer.cpp:1099`–`:1362`, `ccviewer.h:167`–`:173`, `:203`, `:212`).
  - One copy of the handlers stays, in the manager.
  - Gain: HID input moves nothing while ccViewer is not the active application (`cc3DMouseManager.cpp:328`).
  - Gain: the release steps clear the "3D mouse active" flag (`cc3DMouseManager.cpp:347`).
- Menu: the manager's menu replaces `menu3DMouse` and `actionEnable3DMouse` of the form (`ccViewer/ui_templates/ccviewer.ui:168`–`:177`, `:184`, `:629`).
  - It stays in the Options menu, at the same place.
- Each application gives the manager its data. The manager has no test for the application. (designer's call)
  - Data: the `ccMainAppInterface`, two names, the view finder, and the "main window ready" event.
  - CloudCompare names: "CloudCompare" for HID and macOS (`cc3DMouseManager.cpp:70`), "CloudCompare3DAccel" for Navlib (owner).
  - ccViewer names: "ccViewer" for HID and macOS (`ccviewer.cpp:1122`), "ccViewer3DAccel" for Navlib. (designer's call; open question 2)
- Setting: the same key in ccViewer's own store (`ccViewer/ccViewerApplication.cpp:28`).
  - A pick in one application does not change the other application.
- Supervisor timer: the manager owns it. ccViewer gets it with the manager.
- Start: the ccViewer constructor creates the manager, where it calls `enable3DMouse` today (`ccviewer.cpp:98`).
- Target: `getActiveGLWindow()` gives the one view (`ccviewer.h:77`–`:80`). The view finder gives that view for its ID.
- Selection: `ccViewer::getSelectedEntities()` changes. It returns the selected object (`ccviewer.h:209`). (designer's call)
  - Reason: `selection.extents` and the manager's Fit handler read it (`cc3DMouseManager.cpp:136`).
  - ccViewer's old Fit handler used the selected object (`ccviewer.cpp:1168`–`:1174`). The behavior stays.
- Log: print lines and warning lines do not show in ccViewer (`ccViewer/ccviewerlog.h:42`–`:48`).
  - The status item gives the back end, the reason for none, and the double input warning there.
  - Lines of the manager start are lost. The logger starts later (`ccViewer/main.cpp:98`–`:103`).
- Direct HID dialog: the same rule and the same presenter.
- ccViewer has no command-line mode (`ccViewer/main.cpp:57`).
- Credit: the ccViewer About dialog also shows the SDK credit (see "SDK license and the public contribution").
- CloudCompare and ccViewer can run at the same time, each with a session.
  - Believed: the driver sends input to the application in front. An owner check confirms it.

### Session life
- The manager opens the session on the GUI thread, at its start (`qCC/mainwindow.cpp:452`, `ccViewer/ccviewer.cpp:98`).
  - The reconcile function can also open and close it later, on the GUI thread (setting change, timer).
- `NlCreate` options: `bMultiThreaded = false`, `options = none` (SDK `inc/navlib/navlib_types.h:1951`–`:1999`).
- Application name for `NlCreate`: "CloudCompare3DAccel" (owner). It names the driver profile. ccViewer: see "ccViewer".
  - The old-SDK profile "CloudCompare" of the official build stays as it is.
  - Believed: the driver selects the profile by this name, not by the executable name. An owner check confirms it.
- The session is live before the `NlCreate` call. (designer's call)
  - Doc: `coordinateSystem` "is queried directly after new navigation instance is created" (SDK `navlib.h:97`).
  - Reason: that query can arrive before `NlCreate` returns. A session that is not live refuses it, and Z-up is lost.
  - A failed `NlCreate` ends the live state. Queued writes of a dead session are dropped.
  - No accessor needs the navlib handle.
- The session opens when no 3D view exists. `coordinateSystem` and `views.front` are constants, so they need no view.
- A camera accessor with no valid target returns `invalid_operation`. `motion` and `transaction` differ (see "Motion state").
- The manager closes the session with `NlClose` in its destructor (`qCC/mainwindow.cpp:461`–`:467`).
- A session open changes no camera value.
- The session calls the navlib through a small port. (designer's call)
  - The product port holds the five navlib functions. It is adapter code.
  - The session core sees the port in own types. Tests use a fake port with no SDK header.

### Threading and the callback guard
- Doc: single-threaded mode calls back on the `NlCreate` thread (SDK `doc/navlib.pdf` §3.5.6). That thread is the GUI thread.
- Believed: the navlib sends the calls as window messages. The Qt event loop dispatches them.
- Every accessor goes through one guard function. (designer's call)
  - It returns an error when the calling thread is not the GUI thread.
  - It returns an error when the callback parameter does not name the live session.
  - It catches every C++ exception and returns an error.
  - It counts the callback depth: plus one at entry, minus one at exit.
- The accessor table points only to one adapter entry. That entry converts the value and calls the guard.
- A session open or close runs only at callback depth 0. (designer's call)
  - Reason: nothing else stops `NlClose` while a callback is on the stack.
  - The reconcile function waits with a queued call of itself (see "Back-end selection").
  - Limit: the manager destructor cannot wait. It ends the live state first, then calls `NlClose`.
- No accessor runs an event loop, opens a dialog, or writes an error-level line.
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
  - It is also a motion end for the old view (see "Motion state").
- View finder: one function gives the view for an ID, or nothing. Each application gives it to the manager. (designer's call)
  - CloudCompare: from `MainWindow::GetGLWindows` (`qCC/mainwindow.h:97`). ccViewer: its one view (`ccViewer/ccviewer.h:206`).
  - Reason: `ccMainAppInterface` gives the active view only. A new virtual function changes the plugin interface.

### Motion state
- The session holds one motion record: nothing, or one view ID with the saved pivot of that view. (designer's call)
- One start function and one end function change the record. No other code does.
- `motion` and `transaction` need no valid target. They always return success.
  - Reason: a refused `motion = false` leaves the view in the motion state.
  - That state blocks the auto-pick and the LOD refine (`ccGLWindowInterface.cpp:4935`, `:4976`).
- Start: `motion = true` with a valid target.
  - The record takes the target ID and the pivot of that view.
  - The start helper runs (see "Redraw and LOD"). The pivot start rule runs (see "Pivot").
- `motion = true` with no valid target: the record stays empty.
- A commit to a target that the record does not name runs the start function first.
  - Reason: the driver can write frames after an end that it did not ask for.
- End: the end function acts on the view of the record, not on the target. Causes:
  - `motion = false` from the driver;
  - a resolver call that gives another target ID, or no valid target;
  - `aboutToClose` from the view of the record (`ccGLWindowSignalEmitter.h:166`);
  - a session close or a back-end switch.
- The end function finds the view through the view finder.
  - View found: it writes the saved pivot back, then runs the release helper, then clears the record.
  - View not found: it clears the record.
- An end that the driver did not ask for also posts one queued write of `motion = false`.
  - Doc: that write makes the navlib start the navigation again (SDK `navlib.h:84`–`:86`).
- The driver can stop its calls while the target is not valid. The session then runs the resolver itself: (designer's call)
  - at `QGuiApplication::applicationStateChanged`;
  - at each run of the supervisor timer, while the record holds a view.
- Cases that this section covers: a modal dialog during a cap move, a switch to another application, a view change, a view close.

### Camera mapping
- `V` is the matrix from `computeViewMatrix()`: `X_cam = R (X - c) + c - C`.
  - `R` is `viewMat`, `c` is the rotation center, `C` is `cameraCenter` (`ccViewportParameters.cpp:230`–`:247`).
- The camera looks toward camera -Z, with X right and Y up (`ccGLWindowInterface.cpp:1597`). The navlib camera frame is the same.
- `view.affine` (get) is the inverse of `V`. The scale matrix is not part of it.
- Layout: the 16 values of `ccGLMatrixd::data()` go to `matrix_t::m` in the same order.
  - `ccGLMatrixd` keeps the translation at index 12 to 14 (`libs/qCC_db/include/ccGLMatrixTpl.h:49`).
  - The navlib default keeps the eye position in `m30, m31, m32`.
  - Reference: SDK `samples/3DxTraceNL/3DxTraceNL/CNavigationModel.cpp:289`.
  - Believed, not measured: this layout is right for the driver. See the caution in "Constraints".
- Eye position `E`: `E = P + R^T (C - P)` in object-centered mode (`P` is the pivot); `E = C` in viewer-centered mode.
- `view.affine` (set) gives a rotation `Rn` and an eye `E`. One pure function converts them: (designer's call)
  - `viewMat = Rn^T`;
  - viewer-centered: `C = E`;
  - object-centered, perspective: `C = P + viewMat (E - P)`;
  - object-centered, orthographic: the same for x and y; `C.z = P.z + f`.
  - `f` is the focal distance of the same frame (see "Frame pipeline").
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
- `view.extents` (get, orthographic): `min = (left, bottom, -zf)`, `max = (right, top, zf)`.
  - `zf` is the depth from the reported eye to the farthest corner of the visible box.
  - It is not the far value of CloudCompare's own eye. The getter reports an eye behind that eye (see "Camera mapping").
  - Reference for the form of the z values: SDK `samples/navlib_viewer/src/mcadview.h:260`–`:266`.
- `view.extents` (set): the new half width gives the new focal distance. The y and z values are ignored. (designer's call)
  - `|f| = half width / tan(fov/2)` (`ccGLWindowInterface.cpp:1716`–`:1719`). The sign of `f` stays.
  - The commit writes `f` to the view (see "Frame pipeline").
- `view.focusDistance` (get): `|focalDistance|` in object-centered mode; `no_data_available` in viewer-centered mode. (designer's call)
- The SDK header gives two types for `view.fov`, `view.focusDistance` and `hit.aperture`.
  - Doc comment: `double` (SDK `navlib.h:253`, `:309`, `:393`). Table: `float_type` (`:561`, `:566`, `:579`).
  - `NlGetType` gives the type of a property at run time (SDK `navlib.h:671`). The adapter asks it for these three. (designer's call)
  - Believed: its answer is the type that the driver uses. The probe command confirms it.

### Frame pipeline
- The navlib sets `transaction` above 0, then the frame properties, then `transaction` to 0 (SDK `navlib.h:111`–`:116`).
- `transaction > 0` clears the pending frame record.
- A mutator inside a transaction stores its value in the record. It changes no view. (designer's call)
- A getter inside a transaction returns the value of the record when the record holds one. (designer's call)
  - Reason: a read after a write must give the written value.
- `transaction == 0` runs one commit function, then clears the record.
- A camera mutator outside a transaction commits at once, as a frame with one property. (designer's call)
  - Believed: the camera probe can write and read with no transaction (SDK `doc/navlib.pdf` §2.3.4.3).
- The commit function is the only code that writes the camera of a view.
- The commit reads the view state one time. It computes each new value from that state and the record, with pure functions.
- The commit then calls existing window setters in a fixed order: (designer's call)
  1. `setPivotPoint(P, false, false)` when the commit has a pivot to write (`ccGLWindowInterface.h:274`; see "Pivot");
  2. `setBaseViewMat` (`:380`), or `setLockedRotationAngles` when the axis is locked (`:815`);
  3. `setCameraPos` (`:281`);
  4. `setFocalDistance(f)` when the view is orthographic (`:299`);
  5. `setFov` when the frame has one (`:486`);
  6. the motion flags and one redraw (see "Redraw and LOD").
- Step 4: `f` is the value from `view.extents` of this frame, or the focal distance that the commit read.
  - Reason: steps 1 and 3 compute the focal distance again in object-centered mode (see "Today").
  - Reason: viewer-centered mode has no other write of the focal distance.
  - The orthographic zoom is the focal distance (`ccGLWindowInterface.cpp:1716`–`:1719`).
- The commit does not call `setViewportParameters`. That function clears the projection center offset (`ccGLWindowInterface.cpp:3372`).
- A pivot write of the start function or the end function uses the same write routine (see "Motion state").
- Camera epoch: a counter in the session. (designer's call)
  - It increases when the target ID changes.
  - It increases when the target view emits a camera signal that the session's own write did not cause.
  - Signals: `baseViewMatChanged`, `cameraPosChanged`, `pivotPointChanged`, `perspectiveStateChanged`, `fovChanged` (`ccGLWindowSignalEmitter.h:86`–`:107`).
  - The session sets an "own write" mark for the time of its view writes. The setters emit inside the call (`ccGLWindowInterface.cpp:1426`).
- Read stamp: the epoch and the target ID of the last `view.affine` read. The session keeps it between transactions.
- The commit applies a frame only when the read stamp equals the current epoch and target ID.
  - Otherwise it drops the frame and posts a queued write of `motion = false`.
  - Doc: that write makes the navlib read the camera again (SDK `navlib.h:84`–`:86`).
- A commit does not change the epoch. The driver knows its own write.

### Model and selection
- `model.extents` (get): `getVisibleObjectsBB` of the target (`ccGLWindowInterface.cpp:1532`–`:1550`).
  - An invalid box returns `no_data_available`.
- `selection.extents` (get): the display boxes of the selected entities that the target shows.
  - Source: `ccMainAppInterface::getSelectedEntities()` (`ccMainAppInterface.h:151`).
  - Same rule as `MainWindow::zoomOnSelectedEntities` (`qCC/mainwindow.cpp:7913`–`:7950`).
- `selection.empty` (get): true when that box is invalid.

### Pivot
- 2026-12-03, owner (#234 "Navlib: the rotation centre hops around the screen while the 3D mouse moves"): "the pivot should behave as it does upstream". This supersedes "Driver picks" and each rule below that puts a driver pivot in a view.
  - The session never writes the pivot of a view: not at the start, not in a frame, not at the end.
  - CloudCompare owns the pivot, as with the HID back end (`Mouse3DInput.cpp:609`, `:613`): auto-pick, user picks, auto-pick after the motion.
  - `pivot.position` (set): accepted and dropped. `pivot.position` (get): the pivot of the view at each read.
  - `pivot.user` (get): true, so the navlib is to turn about `pivot.position`. The property has no setter (SDK `navlib.h:573`).
  - Each frame computes the camera center from the driver's eye and the view's pivot. The picture is right for any driver rotation center.
  - Open: the SDK document names an application write of `pivot.user` to turn the navlib's pivot rules off (`doc/navlib.pdf` §3.4.7.3). The session writes none. An owner check with the device tells if the getter is enough.
  - `pivot.visible` and the motion record keep their rules, without the saved pivot.
  - Rejected: driver picks once per push; smoothing.
- Superseded, 2026-11-26, owner: "Driver picks". The driver chooses the rotation center of 3D mouse motion.
- 2026-11-26, owner: the pivot symbol at that center is "In first version".
- The session never writes `pivot.user` or `pivot.position` to the navlib. The navlib's own pivot rules stay on.
  - Doc: an application write of either property turns those rules off (SDK `navlib.h:336`–`:339`, `:349`–`:350`).
- The accessor table has no `pivot.user` entry.
- CloudCompare's pivot and its "Auto-pick rotation center" setting do not change the driver's rotation center.
- `pivot.position` (set): the session keeps the value. This value is the driver pivot.
- The driver pivot is in a view only between the start function and the end function. (designer's call)
  - Start: the record saves the view's pivot. The kept driver pivot then goes to the view.
  - During a motion: a new driver pivot goes to the view through the commit.
  - End: the saved pivot goes back to the view, in each case.
    - With auto-pick on, CloudCompare's own pick then sets its pivot after the still frame (`ccGLWindowInterface.cpp:4934`–`:4951`).
    - Reason: a pick with no candidate writes nothing. The driver pivot must not stay then.
  - Outside a motion: the session only keeps the value.
  - Reason: mouse navigation does not change (non-goal).
- Each pivot write uses the pure pose function. The eye stays, so the picture does not move.
- A target change is first a motion end for the old view. The session then clears the kept driver pivot.
- `pivot.position` (get): the kept driver pivot, or the view's pivot when none is kept. (designer's call)
  - Doc: the navlib asks for it when the application sets a user pivot (SDK `doc/navlib.pdf` §3.4.7.3). This design sets none.
- `pivot.visible` (set): the session keeps the flag. It acts only on the view of the motion record. (designer's call)
  - In a motion: `showPivotSymbol(value)`, then a redraw.
  - Start: the kept flag goes to the view, after the driver pivot.
  - End: the release helper hides the symbol (`cc3DMouseManager.cpp:349`–`:354`).
  - Outside a motion: no view call.
  - Result: a symbol that the driver asks for marks the driver pivot.
  - CloudCompare's pivot visibility setting still decides the drawing (`ccGLWindowInterface.cpp:7145`–`:7152`).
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
  - Source: `QCursor::pos`, `doMapFromGlobal` (`ccGLWindowInterface.h:162`), the device pixel ratio, then `unproject` at window depth 0.
  - The SDK texts differ. The header says "winZ set to 0.0" (`navlib.h:496`–`:497`). The guide says "a value >0.0" (SDK `doc/navlib.pdf` §3.4.6.1).
  - The design follows the header: the near plane is the projection plane (`navlib.h:495`). (designer's call)
  - The probe command reads this getter. An owner check reads the result.
  - A cursor outside the view returns `no_data_available`.

### Locked rotation axis and bubble view
- Locked axis: the commit converts the driver rotation to the two locked angles. (designer's call)
  - It calls `setLockedRotationAngles`, the route that today's 3D mouse code uses (`Mouse3DInput.cpp:429`–`:455`).
  - The conversion is a pure function, the inverse of `ccGLUtils::GenerateViewMat(axis, angle, angle)` (`ccGLUtils.cpp:163`–`:177`).
  - The roll part of the driver rotation is dropped. The tilt stays in `[-pi/2, pi/2]`.
  - Reason: the mouse builds the view from these angles (`ccGLWindowInterface.cpp:6831`). A direct matrix write gives a jump on the next drag.
  - Limit: with roll in the driver rotation, the view and the driver's camera differ.
    - Believed: the pan axes then turn in the view. An owner check with "Lock Horizon" off records it.
- Bubble view: the commit applies the rotation and ignores the eye position. Steps 3 and 4 of the commit do not run. (designer's call)
  - Today's code also turns only in this mode (`Mouse3DInput.cpp:475`, `:528`–`:543`).

### Redraw and LOD
- Start helper: `setLODEnabled(true)` and `set3DMouseActive(true)` on the view of the motion record.
- Commit of a camera frame: `set3DMouseActive(true)`, then `redraw(false, true)`, as today (`Mouse3DInput.cpp:573`–`:575`).
  - Reason: a mouse press or release clears the flag during a cap move (`ccGLWindowInterface.cpp:6433`, `:6892`).
  - With the flag clear, the auto-pick writes the pivot at each paint (`:4934`–`:4950`). The epoch then drops each driver frame.
- Release helper: today's release steps (`cc3DMouseManager.cpp:338`–`:359`), on the view of the motion record.
  - The end function runs it last, after its pivot write.
- The Navlib path and the HID path call the same two helper functions for these steps. (designer's call)
- A back-end close during a motion runs the motion end one time, before the close.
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
  - Reason: HID is the back end of Auto when the driver is absent.
  - Reason: HID is the back end of the Direct HID setting.
  - Reason: `Mouse3DInput.cpp` then compiles as today.
- It excludes `OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE`. CMake stops with an error when both are on.
- CMake finds the SDK with its own package file: `find_package(TDxWare_SDK 4.0 CONFIG REQUIRED)`.
  - The SDK is not in the repository. The user sets the cache variable `TDxWare_SDK_DIR` to an own SDK root folder.
  - A missing SDK stops CMake with a message that names `TDxWare_SDK_DIR`. (designer's call)
  - The package file reports version 4.0.4 for this SDK (SDK `TDxWare_SDKConfigVersion.cmake:1`).
- The link uses `TDxWare_INCLUDE_DIRS` and `TDxWare_LIBRARIES`, `PRIVATE` on `CCAppCommon`.
  - The SDK target `3DxWare::Navlib` has no `IMPORTED_LOCATION` (SDK `TDxWare_SDKTargets.cmake:39`–`:48`).
  - Believed: a direct link to that target fails. The SDK sample links its properties (SDK `samples/3DxTraceNL/3DxTraceNL/CMakeLists.txt`).
- Only the adapter sources are inside the option's CMake branch.
  - The session core builds in each 3D mouse build. Its tests compile its sources with no option on.
- New compile definition for the adapter sources: `PRIVATE` on `CCAppCommon`. `CC_3DMOUSE_SUPPORT` and `CC_3DMOUSE_HID` stay as they are.
- ccViewer needs no new option. It gets the manager and the session through `CCAppCommon` (`ccViewer/CMakeLists.txt:67`).
- No run-time DLL is installed. The driver installs `TDxNavLib.dll` (measured: `C:\Windows\System32`).
- The option goes into the owner's user preset with the SDK path from an environment variable. The shared preset does not change. (designer's call)
- `BUILD.md` gets one row for the option in the Windows table (`BUILD.md:102`–`:106`).

### SDK license and the public contribution
- 2026-11-26, owner: "I was going to contribute it back to the public".
- Authority: SDK `LicenseAgreementSDK.txt`, revision 25349A, read 2026-11-26.
- Allowed, §1: "install, use, copy, modify and distribute in object code form the 3DCONNEXION SDK".
  - An application binary with the linked stub `TDxNavLib.lib` is object code. The SDK license allows its distribution.
- Required, §2: "you must provide attribution to 3Dconnexion" in the About box or the Help file.
- Limited, §3: the license is only "to integrate a hardware or software product to operate and communicate with" 3Dconnexion hardware.
  - This work does only that.
- Forbidden, §5: to disclose "the source code and instructions contained in the 3DCONNEXION SDK" to a third party.
  - SDK headers, samples and documents do not go into the repository or into a source package.
- Owner decision on SDK text in public files (review 1, finding C1), 2026-11-26:
  - "Anyone can download the sdk and use it. I think it's ok".
  - This file and the adapter source can go to the public fork. They name SDK functions and properties.
  - This file keeps its SDK line citations and its short SDK quotes.
  - Facts that the owner had for the decision:
    - the fork `gnydick/CloudCompare` is public;
    - each page footer of SDK `doc/navlib.pdf` says "3Dconnexion Internal" (measured: 26 pages);
    - page 1 of that file holds the text "Public documentation" in its head table;
    - §5 calls the SDK source code and instructions "trade secrets of 3Dconnexion".
  - The decision is the owner's. The design does not judge the license.
- Limited, §1: the license is "personal", "non-transferable" and "non-sublicensable".
  - CloudCompare cannot give SDK rights to other persons.
  - Each person who builds with the option gets the SDK from 3Dconnexion and accepts its license.
- §1 gives no patent license. §6 ends the license after a violation. §7 lets 3Dconnexion change the terms.
- Decisions that follow from the license:
  - The SDK is not committed. `TDxWare_SDK_DIR` points at the builder's own SDK.
  - The option is off by default. A build with the option off holds no SDK part.
  - The product does not ship `TDxNavLib.dll`. The driver installs it.
  - Product source names SDK headers in `#include` lines only. It holds no copy of SDK text or sample code.
- Requirement: the About dialog of each application shows the SDK credit when the option is on (§2).
  - Text, as the license gives it:
  - "3D input device development tools and related technology are provided under license from 3Dconnexion. © 3Dconnexion 1992 - 2025. All rights reserved."
  - CloudCompare builds its About text in `qCC/ccAboutDialog.cpp:34`–`:49`. ccViewer: `ccViewer/ccviewer.cpp:1086`–`:1095`.
  - `CCAppCommon` gives the credit text through one exported function. The text is empty when the option is off. (designer's call)
  - Reason: the option's compile definition is private to `CCAppCommon`.
- Not settled by the license text: open question 1.
  - Until question 1 has an answer, no shared preset and no release build turns the option on. (designer's call)
- Precedent, not an authority: the official build links the old 3DxWare SDK (ticket #53: `SiOpen` in its `CCAppCommon.dll`).

## Invariants
- One back end at a time in each application, for each setting value and during each switch.
  - Mechanism: the manager's slot type holds one back end or nothing.
  - Mechanism: the selection result type names one back end or none. No setting value gives two open back ends.
  - Mechanism, macOS Auto: `connect` deletes the driver client before it opens HID (`Mouse3DInput.cpp:150`–`:151`).
  - Mechanism: one reconcile function is the only code that fills the slot. Start, menu and timer all call it.
  - Mechanism: the slot's one replace operation closes the held back end before it builds the next one.
  - Mechanism: each application has one manager. ccViewer has no other 3D mouse code.
- The setting acts only through the selection function.
  - Mechanism: the setting is an input of that function; no back end and no open function reads the store.
- HID opens on Windows while the driver runs only with a HID permit.
  - Mechanism: the test is inside `HIDWorker::openDevice`, the only function that opens the device.
  - Mechanism: the permit type has no public constructor. Only the selection function makes one.
  - Mechanism: the selection function takes the effective-setting type. Only the settings reader makes that type.
  - Mechanism: `connect` has one form. It takes the selection result.
  - Held by review, not by construction: no product code gives the settings reader a store that it made.
- The menu shows no value that the build cannot run.
  - Mechanism: the radio items come from the offered-values function only.
  - Mechanism: the settings reader changes each value that is not offered to the platform default.
- No dialog in command-line mode.
  - Mechanism: only the manager asks for the dialog, and command-line mode builds no manager.
- No dialog for the setting Auto, and no dialog from the timer.
  - Mechanism: the warning-form function gives "dialog and line" only for Direct HID with the cause "open".
- The reconcile function runs no event loop and does not run inside itself.
  - Mechanism: it does not hold the presenter. It only posts a queued request.
  - Mechanism: the log helper has no error level.
  - Mechanism: the re-entry flag.
- No session open or close while a navlib callback is on the stack.
  - Mechanism: the guard counts the callback depth; open and close run only at depth 0.
  - Limit: the manager destructor (see "Threading and the callback guard").
- A setting change acts at once.
  - Mechanism: one handler is the only writer of the store; it stores the value, then calls the reconcile function.
- Navlib key events cannot reach today's view handlers.
  - Mechanism: the accessor table has no key event entry.
- Accessor work runs on the GUI thread and throws nothing.
  - Mechanism: the accessor table points only to the adapter entry, and that entry calls only the guard.
- A callback during `NlCreate` gets an answer.
  - Mechanism: the session is live before the `NlCreate` call.
- One writer of the camera per frame.
  - Mechanism: mutators write only the pending frame record; one commit function writes the view.
- A frame goes only to the view and the camera state that the driver read.
  - Mechanism: the read stamp holds the epoch and target ID; the commit compares them.
- No pointer to a closed view.
  - Mechanism: the session has no member of a view pointer type; the resolver and the view finder give a view for one call.
- A session open does not move the camera.
  - Mechanism: `NlCreate` needs no view; the pose conversion is exact in both directions (tested).
- A hit point matches the picture it came from.
  - Mechanism: one record holds the painted camera; the hit method takes that record, not the live camera.
- CloudCompare cannot change the driver's rotation center.
  - Mechanism: the session has no code path that writes `pivot.user` or `pivot.position` to the port.
- The motion state of a view ends with the motion.
  - Mechanism: only the start function and the end function change the motion record.
  - Mechanism: the end function acts on the view ID of the record, through the view finder. It needs no valid target.
  - Mechanism: `motion` and `transaction` have no target test.
- The session never writes the pivot of a view (owner, 2026-12-03, #234; it replaces "the driver pivot is in a view only during a driver motion").
  - Mechanism: the view type of the session (`cc3DMouseView`) has no pivot setter; the frame record and the frame plan hold no pivot.
  - Rung: no code route exists inside the session. A new pivot setter on `cc3DMouseView` is the one way to break it.
- A build with the option off holds no SDK part.
  - Mechanism: the adapter sources and the SDK link are inside the option's CMake branch; the SDK is not in the repository.
- The session logic has tests that need no SDK.
  - Mechanism: the session core includes no SDK header; the adapter is the only code that does.
- No navlib call inside a callback.
  - Mechanism: the port is not reachable from accessor code; only queued slots hold it.
- Limit, not held by construction: Auto in a build with Navlib, and a driver that starts while HID is open. The timer bounds the time.
- Limit, not held by construction: HID open with the driver running, for Direct HID and for Auto without Navlib (owner).
- Limit, not held by construction: the dialog at the start shows after the splash screen. An owner check holds it.
- Limit, not held by construction: a view stays in the motion state for at most one timer period when the driver stops its calls.
- Limit: the macOS and Linux rows have unit tests only. No person checked them on a device (deferred).
- Limit, not held by construction: no input from a closed back end after a switch. A test holds it.

## Tests
- Framework: Qt Test with `add_test`, as in `libs/qCC_db/test/CMakeLists.txt`.
- `libs/qCC_glWindow` has no test folder today. The builder adds one in the same style. (designer's call)

### Automatic, no SDK and no GL
- Pose: a known camera gives the expected 16 values (eye in `m30..m32`; right, up and back in the first three rows).
  - This test fixes the layout of this design. It does not prove the layout to the driver. The probe does.
- Pose: get, then set, gives the same `viewMat` and `cameraCenter`. Cases: object-centered perspective, viewer-centered, orthographic.
- Pose: a pivot change through the conversion keeps the eye and the rotation.
- Pose: the orthographic getter reports an eye with every corner of the visible box in front of it.
- Pose: the orthographic setter gives the same result for two eye depths.
- Constants: `coordinateSystem` times `views.front` rotation is the identity; `coordinateSystem` equals the documented matrix.
- View volume: a projection matrix from `ccGL::Frustum` or `ccGL::Ortho` plus a scale gives the expected six values.
- View volume: vertical angle and `fov_deg` convert in both directions; landscape and portrait sizes.
- View volume: orthographic half width and focal distance convert in both directions.
- View volume: the extents z values come from the reported eye, not from the far value.
- Locked angles: the conversion returns the angles that `GenerateViewMat` received, for a grid of angles and two axes.
- Locked angles: a rotation with roll gives angles in range and no error.
- Hit math: a ray through the painted eye gives the expected pixel; a ray that misses the eye gives "no data".
- Hit math: an orthographic ray not parallel to the view direction gives "no data".
- Hit math: a hit behind the origin, or outside the selection box with `selectionOnly`, gives "no data".
- Selection, Windows: each combination gives the result of its row in "Back-end selection".
  - Setting (Auto, 3Dconnexion driver, Direct HID) × driver runs (yes, no) × Navlib built (yes, no): 12 cases.
  - Each saved value goes through the settings reader and a test store first.
  - The two cases "3Dconnexion driver, Navlib not built" give the results of Auto.
  - Each of the 12 cases with "Enable" off gives none.
  - The result holds a permit only for effective Direct HID, and for effective Auto with Navlib not built.
  - The result holds the warning flag only when it names HID and the driver runs.
  - Auto, Navlib built, no driver: HID with no permit.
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
- Warning form: Direct HID on Windows and macOS, cause "open": dialog and line. Cause "timer": line only.
  - Auto, Windows, Navlib not built: line only for both causes. Linux: nothing.
  - Storage tests use a test store. They do not change the user's store.
- Status text: each selection result and each open failure gives a text that names the back end or the reason.
- HID open rule, pure part: Windows, driver runs, no permit: refuse. With a permit: open. No driver: open.
- Reconcile, with a fake factory:
  - each switch between HID, Navlib and none records the close of the old back end before the open of the new one;
  - the count of open fake back ends is never more than one;
  - a change of only the warning flag opens and closes nothing; it writes one warning line and asks for no dialog;
  - ten timer runs with the same inputs write each log line one time and open nothing again;
  - a failed HID open is not tried again by the timer; a pick of the same item tries again;
  - a failed Navlib open is tried again by the timer; the delay grows to the maximum; the log holds one failure line;
  - a Navlib open that succeeds at the third try gives the result Navlib, and no HID open in between;
  - a failed Navlib open leaves the slot empty and opens no HID device; cases: Auto and "3Dconnexion driver";
  - a changed driver process identity closes the session and opens it again;
  - a call during a run opens nothing twice; the run repeats one time after it ends;
  - a call at callback depth 1 opens and closes nothing; the queued call does the work at depth 0;
  - the log helper records no error-level line in any reconcile test;
  - an open for Direct HID with "driver runs" asks the fake presenter one time, after the open;
  - an open for Auto with Navlib not built and "driver runs" asks the fake presenter zero times;
  - the reconcile function returns before the fake presenter runs;
  - a request at the start reaches the fake presenter only after the "main window ready" event;
  - a result of none leaves "Enable" checked; a later "driver runs" opens Navlib with no user action;
  - a manual "Enable" with a failed open writes one warning line, sets the status text, and asks for no dialog;
  - a pick of a radio item stores its text, and a new manager reads the same value;
  - two managers with two test stores keep two values (CloudCompare and ccViewer);
  - a switch during a motion runs the motion end one time;
  - a motion signal that the old back end queued moves no view after the switch.
- Session core, with a fake port, a fake view and a fake view finder:
  - the guard returns an error on a thread that is not the GUI thread, and touches no view;
  - the guard returns an error for a callback parameter of a closed session;
  - an exception inside an accessor becomes an error code;
  - a fake port that calls back inside its create function gets the `coordinateSystem` matrix;
  - a failed create leaves no live session and drops the queued writes;
  - every camera accessor returns `invalid_operation` with no target, with a modal widget, and with an inactive application;
  - `motion` and `transaction` return success in the same three cases;
  - a transaction with `view.affine` changes the view only at `transaction == 0`;
  - a `view.affine` write with no transaction changes the view at once;
  - a `view.affine` read inside a transaction, after a write, gives the written value;
  - a new transaction starts with an empty record;
  - an orthographic frame with `view.extents` gives the new focal distance in the view; object-centered and viewer-centered;
  - an orthographic frame with a pivot write and no `view.extents` keeps the focal distance;
  - a frame after a target change is dropped, and one `motion = false` write is queued;
  - a frame after an external camera signal is dropped, and one `motion = false` write is queued;
  - two frames in sequence with no external change both apply;
  - each commit of a camera frame sets the "3D mouse active" flag of the fake view;
  - the fake port records no call during an accessor;
  - a closed view during a motion gives errors and no crash; the motion record is empty after it;
  - the fake port records no write of `pivot.user` or `pivot.position` in any test;
  - a `pivot.position` write outside a motion does not change the view's pivot;
  - motion start writes the kept driver pivot to the view; the eye and the rotation stay the same;
  - motion end gives back the pivot that the view had before the motion; auto-pick on and off;
  - `pivot.visible = true` outside a motion calls no view function; motion start then shows the symbol;
  - a modal widget during a motion: the release helper runs one time on the motion view, and the pivot goes back;
  - an inactive application during a motion: the same result;
  - a target change during a motion: the old view gets the release helper and its saved pivot; the new view gets nothing;
  - `motion = false` with no valid target: the same result as with a valid target;
  - a frame after a forced end runs the start function again for its target;
  - a timer run with a motion record and no valid target ends the motion.

### Automatic, with the SDK headers
- These tests build only when the option is on. They test the adapter only.
- The accessor table holds each property of this design, and no key event entry and no `pivot.user` entry.
- Each value type converts to the core type and back.
- The three properties with two documented types convert with the type that a fake `NlGetType` gives.
- The create call receives the name that the application gave ("CloudCompare3DAccel").
- The credit function returns the license text with the option on.

### GL tests
- A view paints a known plane; the hit method returns a point on that plane inside a tolerance.
- The hit method returns "no data" after a camera change and before the next paint.
- A GL test skips (`QSKIP`) when no context exists. The builder uses the rule of the mesh cache spec for a required run.

### Owner checks before the build
- Our build, driver running, "3D mouse > Enable" off: move the cap. Record whether the view moves.
  - Reason: this isolates the second input source that ticket #53 calls "believed".
  - The view moves: the driver sends input with no CloudCompare back end open.
    - The design stays. The Direct HID dialog text is then true. Record it in ticket #53.
  - The view does not move: the driver alone sends nothing. The second input comes from the HID path.
    - The design stays (owner: full Navlib). File the follow-up ticket for the split HID report.
    - The text of the Direct HID dialog and of the Auto warning line then says "can", not "does".
  - Neither result stops the build.

### Owner checks on the SpaceMouse Enterprise, driver running
- The build has Navlib. The setting is Auto for this list.
- One cap move gives one camera move. Pan, zoom, turn; perspective and orthographic.
- Orthographic: a zoom with the cap changes the size of the picture, in object-centered and in viewer-centered mode.
- The log names "Navlib" as the back end and shows no HID device line.
- The view does not jump at start, at the first cap move, or after a mouse drag.
- Each view button gives the same view direction as CloudCompare's own button.
- The Fit button shows the whole model in the view. The zoom can differ from CloudCompare's own fit.
- Rotation center (pass rule of "Hit test"), with the driver's automatic rotation center setting:
  - the view turns about a point on the surface that the user looks at; cloud and mesh; perspective and orthographic;
  - the pivot symbol is at the point that the view turns about;
  - the driver log shows `hit.lookat` answers with a point, not only "no data";
  - after a cap move, the mouse turns about its own pivot again; "Auto-pick rotation center" on and off.
- A change of the rotation center setting in 3Dconnexion Settings changes the behavior in CloudCompare.
- 3Dconnexion Settings shows the profile "CloudCompare3DAccel" for our build.
- Help > About shows the 3Dconnexion credit text.
- Two 3D views: the cap moves the active one; a switch gives no jump.
  - A switch during a cap move: the old view shows its full picture and its own pivot.
- Locked rotation axis: the horizon stays level; the next mouse drag gives no jump.
  - With the driver's "Lock Horizon" off: record whether the pan directions stay right.
- Viewer-centered mode: pan, zoom and turn work; no jump at a change of mode.
- Bubble view: the cap turns the view; the eye stays.
- A large cloud: motion uses LOD, and the full picture returns after release.
- A mouse click during a cap move: the cap motion continues, and the full picture returns after release.
- A modal dialog open: the cap moves nothing.
- A modal dialog that opens during a cap move: the full picture returns; after the dialog, the cap works again.
- A switch to another application during a cap move, then back: the full picture is there; the cap works again.
- A cap move during a progress dialog: no crash, no hang, and no camera move.
- Driver probe: copy SDK `doc/navlib.xml` to the driver `Cfg` folder and run `navlib_probeInterface` (SDK `doc/navlib.pdf` §2.3.4).
  - The driver log shows no failed test for the registered properties.
  - This settles the matrix layout, the three property types and the pointer depth.
- Stop `3DxService.exe` while CloudCompare runs: no crash, no hang; HID takes over.
- Start the driver again: Navlib takes over; one cap move gives one camera move.
  - The log holds at most one "Navlib open failed" line for this start.
- Start CloudCompare with no driver: HID works as today.
- The official build's 3D mouse settings still work after our build ran.

### Owner checks of the menu on the SpaceMouse Enterprise
- Build with Navlib, first start: File > 3D mouse shows "Enable", "Auto", "3Dconnexion driver", "Direct HID" and the status item. "Auto" is checked.
- Auto, driver running: the log and the status item name "Navlib". One cap move gives one camera move.
- Auto, driver stopped: the log and the status item name "HID". The cap moves the view.
- 3Dconnexion driver, driver running: the log names "Navlib". One cap move gives one camera move.
- 3Dconnexion driver, driver stopped: the cap moves nothing.
  - The log and the status item give the reason. The log shows no HID device line. "Enable" stays checked.
  - Start the driver: Navlib takes over with no menu action.
- Pick "Direct HID", driver running: the dialog opens one time.
  - The dialog names the double input and the 3Dconnexion service. The log holds a warning line.
  - After "OK": the log names "HID". The cap moves the view. Record whether each move arrives twice.
- Start CloudCompare with saved "Direct HID", driver running: the dialog opens in front, after the splash screen.
  - The main window is ready after "OK".
- "Enable" off, then on, with "Direct HID" and the driver running: the dialog opens again.
- Direct HID, driver stopped: the cap moves the view. No dialog opens.
  - Start the driver: one warning line shows in the console. No dialog opens.
- "Enable" off, then on, with no device connected and no driver: no dialog opens.
  - The console shows one warning line. The status item gives the reason. "Enable" stays checked.
- Command line, with and without `-SILENT`, saved "Direct HID", driver running: no dialog opens, and the job ends.
- Switch between each pair of values with the driver running, with no restart:
  - the log shows the close of the old back end, then the open of the new one;
  - no crash and no hang;
  - back at Auto, one cap move gives one camera move.
- Pick another value during a cap move: the full picture returns; the LOD picture does not stay.
- Pick each value, then start CloudCompare again: the same item is checked, and the log names the same back end.
- Build with HID and no Navlib (today's preset): the menu shows "Auto" and "Direct HID" only.
  - Auto, driver running: the cap moves the view. No dialog opens.
    - The console shows one warning line about double input. The status item holds the same warning.
    - Record whether each move arrives twice.
  - Auto, driver stopped, then started: one more warning line shows. No dialog opens.
  - Direct HID, driver running: the dialog opens, and the cap moves the view.

### Owner checks of ccViewer on the SpaceMouse Enterprise
- Options > 3D mouse shows the same items as CloudCompare, and "Auto" is checked at the first start.
- Build with Navlib, driver running, Auto: the status item names "Navlib". One cap move gives one camera move.
- 3Dconnexion Settings shows the profile "ccViewer3DAccel" for ccViewer.
- Fit with a selected object, and with none; each view button.
- Driver stopped: the status item names "HID" after one timer period. The cap moves the view.
- Driver started again: the status item names "Navlib" with no menu action.
- Pick "Direct HID", driver running: the dialog opens one time, in front of the ccViewer window.
- Start ccViewer with saved "Direct HID", driver running: the dialog opens after the window shows.
- A pick in ccViewer does not change the checked item in CloudCompare.
- CloudCompare and ccViewer run together, both with Navlib: the cap moves only the application in front.
- Help > About of ccViewer shows the 3Dconnexion credit text.
- Build with HID and no Navlib, Auto, driver running: the cap moves the view; the status item holds the warning.
- No dialog box with the title "Error" opens in any check of this list.

### Deferred checks, macOS and Linux
- This computer cannot build or run macOS and Linux (owner). These checks wait for such computers.
- Until then, only the unit tests cover the macOS and Linux rows.
- The macOS branch of `Mouse3DInput::connect` does not compile on Windows (`Mouse3DInput.cpp:136`–`:152`).
  - Its first compile is a deferred check. The same holds for the Linux build.
- macOS, driver helper running:
  - the menu shows "Enable", "Auto", "3Dconnexion driver", "Direct HID" and the status item; "Auto" is checked at the first start;
  - Auto: the log names the driver client, and the cap moves the view;
  - 3Dconnexion driver: the same result;
  - Direct HID: the dialog opens with the macOS text.
- macOS, driver helper stopped:
  - Auto: the log names "HID", and the cap moves the view;
  - 3Dconnexion driver: the cap moves nothing; the log gives the reason;
  - Direct HID: the cap moves the view, and no dialog opens.
- macOS: each value stays after a restart. A switch between values gives no crash and no hang.
- Linux: the menu shows "Enable", one checked item "Direct HID" and the status item. The cap moves the view as today. No dialog opens.
- ccViewer on macOS and Linux: the same menu and the same results.

## Open questions for the owner
1. GPL and the stub library. Can a public CloudCompare binary link `TDxNavLib.lib`?
   - CloudCompare is under the GNU GPL, version 2 or later. A receiver of a GPL binary must be able to pass it on under the GPL.
   - Clause, §1: "a personal limited non-exclusive, non-transferable, non-sublicensable, world-wide, royalty-free, revocable license".
   - The design cannot settle this. The owner and the CloudCompare maintainers decide.
- Answered, review 1: SDK text in public files. See "SDK license and the public contribution".
- Answered (owner, 2026-11-26): ccViewer profile name "ccViewer3DAccel".
- Answered (owner, 2026-11-26): Auto in a build without Navlib, driver running: "Line + status, no dialog".
- Answered (owner, 2026-11-26): status item in the 3D mouse menu: "Yes, add status line".

## Left to the builder
- The class, function and file names.
- The period of the supervisor timer, and the maximum delay of the Navlib retry.
- The tolerances and the pixel window limit of the hit test.
- The Windows API for the process test.
- The exact home of each generic function, inside the rule in "Code homes".
- The storage of the painted camera record, and the place in the paint path that writes it.
- The depth read for a window larger than 3 × 3 pixels (`getGLDepth` reads 3 × 3 at most, `ccGLWindowInterface.cpp:4187`–`:4203`).
- Link options for the stub library. The SDK sample ignores linker warning 4099.
- The form of the queued calls.
- The text of the log lines and of the status item. The level is print or warning, never error.
- The texts of the Direct HID dialog and its log line, inside the content rule in "Direct HID dialog".
- The form of the "main window ready" event of each application.
- The form of the presenter and of the queued dialog request.
- The key name of the setting, inside the rule in "Code homes".
- The form of the permit type, of the effective-setting type, of the slot type and of the back-end factory.
- The form of the view interface, of the view finder and of the own value types of the session core.
- The container that `ccViewer::getSelectedEntities()` returns.
- The test home for the selection, setting, reconcile and session core tests.

## Follow-up tickets to file
- Export CloudCompare commands and images to the driver (command sets).
- Run the deferred macOS and Linux checks on such computers (see "Deferred checks, macOS and Linux").
- A "do not show again" option for the Direct HID dialog, if the owner wants it later.
- Hit test for rays that do not fit the painted camera (second render or CPU ray cast).
  - Not a follow-up if the pass rule pulls it into ticket #53.
- Driver view buttons with a locked rotation axis that is not +Z.
- Object move mode (`selection.affine`).
- A user pivot from CloudCompare for the 3D mouse (`pivot.user`), if the owner wants it later.
- Application frame timing (`frame.timingSource = 1`) when paint time limits the motion.
- The split HID report, if the owner check before the build shows no input from the driver alone.
- Hot-plug of a HID device.

## Learnings to record in ticket #53
- The SDK ships a stub library only. The driver installs `TDxNavLib.dll` (measured in `System32`).
- A driver profile for the old SDK exists for `CloudCompare.exe` (measured).
- The SDK CMake target cannot carry the link alone (measured in the file; the link error is believed).
- The SDK header gives two types for three properties (`navlib.h:253` and `:561`).
- The SDK `.chm` file holds no text for the interface topics.
- The HID path sends the full 6-axis vector for each split report (`Mouse3DInput_hid.cpp:485`–`:489`, `:564`). Its part in the symptom is unknown.
- The source of the second input is not isolated.
- The SDK license allows object code only, and names its source and instructions confidential (§1, §5).
- Assumed: the 3D mouse menu saves its state. True: it saves nothing (`cc3DMouseManager.cpp:51`; no `QSettings` in the folder).
- Assumed: SDK `doc/navlib.pdf` is marked public. True: page 1 says "Public documentation", and each footer says "3Dconnexion Internal".
- Assumed: the Navlib C interface has four functions. True: five; `NlGetType` is the fifth (`navlib.h:671`).
- Assumed: the SDK C++ wrapper always prints to `std::cout`. True: only with `_DEBUG` and `TRACE_NAVLIB` (`CNavigation3D.hpp:171`).
- Assumed: `setCameraPos` keeps the focal distance. True: it computes it again in object-centered mode (`ccGLWindowInterface.cpp:1422`).
- Assumed: an owner rule kept ccViewer on HID only. True: no such rule existed; the owner ruled "Same menu in ccViewer".
- Assumed: a log line is visible in ccViewer. True: ccViewer shows error lines only (`ccViewer/ccviewerlog.h:42`–`:48`).
- Assumed: the SDK texts agree. True: header and guide differ on the matrix terms and on the pointer depth.

## Review 1
- Reviewer: Fable, 2026-11-26, on commit 3a9ced7b. Verdict: "Approve with changes".
- Each code line and SDK line that a finding cites was read again before the change. The other findings are design reasoning.
- C1, SDK text in public files: owner decision recorded in "SDK license and the public contribution". Old open question 2 is answered.
- I1, orthographic zoom: step 4 of the commit and the one read of the view state, in "Frame pipeline".
- I2, motion state with an invalid target: new section "Motion state"; pivot end rule in "Pivot".
- I3, Navlib open retry: "Failed opens" in "Back-end selection".
- I4, permit by construction: effective-setting type and settings reader; one form of `connect`.
- I5, re-entry: re-entry flag, callback depth, log helper with no error level.
- I6, callbacks during `NlCreate`: "Session life".
- I7, mutator outside a transaction and read after write: "Frame pipeline".
- I8, tests with no SDK: session core in "Code homes"; test lists.
- I9, ccViewer: new section "ccViewer"; owner ruling "Same menu in ccViewer".
- M1: flag at each commit, in "Redraw and LOD". M2: limit and owner check for "Lock Horizon".
- M3: five functions; `NlGetType` in "Projection". M4: `siappcmd_types.h` in "Constraints".
- M5: no command-line input in the warning form. M6: `std::cout` reason corrected in "Approaches".
- M7: extents z from the reported eye. M8: pointer depth conflict stated in "Pointer".
- M9: decision rule for the check before the build; Fit check reworded. M10: new owner checks.
- M11: feedback for "Enable" with no device. M12: pivot symbol stays (owner: "In first version").
- Caution, matrix terms: stated in "Constraints"; the probe settles it.
- New owner ruling, Auto with no Navlib: section "Auto rule".
- No finding was rejected.
- One reference of the review was corrected: `doc/navlib.pdf` §2.3.4.3 does not say that the probe writes with no transaction. The rule is marked "believed".

## Glossary
- **Navlib**: the 3Dconnexion navigation library; it computes the camera and calls CloudCompare to read and write it.
- **Driver**: the 3DxWare software (`3DxService.exe`); it owns the device and hosts the navlib.
- **Stub library**: `TDxNavLib.lib`; it lets the build link with no driver DLL in the product.
- **Accessor / mutator**: the read function and the write function for one property; the accessor table is the whole interface to the driver.
- **Property**: a named value such as `view.affine`; each decision in "Camera mapping" is about one property.
- **Session**: one open navlib connection (`NlCreate` to `NlClose`); the unit that the manager opens and closes.
- **Live session**: a session that the guard accepts callbacks for; it starts before `NlCreate`, so creation callbacks get answers.
- **Adapter**: the only code that includes SDK headers; it converts values and holds the accessor table.
- **Session core**: the session logic in own types; it makes the tests independent of the SDK.
- **View interface**: the small set of view calls that the session core uses; tests give a fake view through it.
- **Back end**: one way to get 3D mouse input (Navlib, HID, macOS driver, old 3DxWare); the unit of the one-owner rule.
- **HID**: direct reads of the USB device with hidapi; with the driver running it opens only with a HID permit.
- **Back-end setting**: the saved user choice in the 3D mouse menu; one input of the selection function.
- **Auto**: the default setting value where offered; HID, until Navlib is detected.
- **Navlib is detected**: the build has Navlib and the driver runs; the condition that flips Auto from HID to Navlib.
- **3Dconnexion driver (setting value)**: the driver back end of the platform only (Navlib; macOS driver client); it never opens HID.
- **Direct HID**: the setting value that opens HID in each case; the one value with a dialog.
- **macOS driver client**: today's macOS back end that gets input from the 3Dconnexion driver; "3Dconnexion driver" selects it on macOS.
- **Driver helper**: the macOS driver process `3DConnexionHelper`; it is "driver runs" on macOS.
- **Offered values**: the setting values that one platform and build can run; the source of the radio items.
- **Platform default**: the first offered value; the value in use when the store has none that the build offers.
- **Effective setting**: the saved value, or the platform default; a type that only the settings reader makes.
- **Settings reader**: the one function that turns a store into an effective setting; it closes the permit chain.
- **Direct HID dialog**: the modal warning that the owner ruled; it shows when Direct HID opens while the driver runs.
- **Warning form**: "dialog and line", "line only" or "nothing"; one pure function gives it, so Auto and the timer get no dialog.
- **Presenter**: the one function that shows the dialog; tests replace it.
- **Status item**: the disabled menu item with the state of the 3D mouse; the visible reason in ccViewer.
- **Log helper**: the one log function of the 3D mouse code; it has no error level, so no log line opens a dialog.
- **Command-line mode**: CloudCompare with no main window; no manager exists there, so no dialog can show.
- **Main window ready**: the event after which a dialog can show in front; each application gives it to the manager.
- **Deferred check**: an owner check that waits for a macOS or Linux computer; unit tests cover its rows until then.
- **Selection function**: the pure function that names the one wanted back end; the only user of the setting.
- **Slot**: the manager's one holder for a back end; its type makes two open back ends impossible.
- **Reconcile function**: the one function that makes the slot equal to the selection result; each switch goes through it.
- **Re-entry flag**: the mark that the reconcile function runs; it stops a second run inside the first.
- **HID permit**: a value that only the selection function makes; `openDevice` skips the driver test only with it.
- **Warning flag**: the part of the selection result that says "HID and the driver both run"; it starts the dialog or the line.
- **Warning line**: a log line of warning level; the only warning from the timer and for Auto.
- **Radio items**: menu items of which one is checked at a time; they show the offered values.
- **Port**: the navlib functions behind own types; it lets tests replace the driver.
- **Guard function**: the one entry for every callback; it holds the thread, session, exception and depth rules.
- **Callback depth**: the count of navlib callbacks on the stack; a session opens or closes only at 0.
- **Target**: the 3D view that an accessor call acts on; found again for each call.
- **View finder**: the function that gives a view for an ID; the end function uses it, so no view pointer is stored.
- **Motion record**: the view ID and saved pivot of the motion in progress; it tells the end function which view to release.
- **Start function / end function**: the only two functions that change the motion record; each motion state change goes through them.
- **Camera affine (`view.affine`)**: the camera-to-world matrix; the inverse of CloudCompare's view matrix.
- **Row vectors**: the navlib default matrix layout in the guide; it makes the 16 values equal to the OpenGL array order.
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
- **Read stamp**: the epoch and target ID of the driver's last camera read; the commit compares it with the current values.
- **Own write mark**: the mark that the session writes the view; a camera signal with the mark set is not an external change.
- **Pivot**: the rotation center; the view has one for the mouse, and the driver computes its own for the 3D mouse.
- **Driver pivot**: the last `pivot.position` that the driver sent; the view shows it only during a driver motion.
- **User pivot (`pivot.user`)**: the navlib state that turns off its own pivot rules; this design never sets it.
- **Auto-pick rotation center**: CloudCompare's own pivot pick at the screen center; it runs again after the motion end.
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
- **Lock Horizon**: the driver setting that keeps the camera level; with it off, the driver rotation can hold roll.
- **Locked rotation axis**: the CloudCompare mode that limits rotation to two angles; the commit converts to those angles.
- **Bubble view**: the CloudCompare mode with a fixed eye; the commit applies rotation only.
