# Navlib 3D mouse — design

## Intent
- Ticket #53: "3D mouse double-inputs in our build: add 3Dconnexion Navlib support".
- Owner symptom: "the 3d mouse is still messed up. it's being detected with the HID and 3dconnexion service so it's double inputting".
- Owner fact: "the official build doesn't work with 3d mouse disabled. but i still have 3dconnexion running and no special settings".
- Owner choice, 2026-11-26: "b", then "full navlib, use fable high for the design and review".
- Full Navlib: CloudCompare gives its camera to the driver through Navlib accessors. The driver moves the camera.
- The SDK at `M:\3DxWare_SDK_v4-0-6_r22071` is the approved dependency. This file calls it "SDK".
- The SDK samples are reference only. This file cites them. No sample code goes into the product.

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
1. With the driver running, one cap move gives one camera move.
2. The driver moves the camera of the active 3D view through Navlib accessors.
3. The driver features work: navigation modes, pivot, fit, and the view buttons.
4. HIDAPI stays for Windows computers without the driver, for Linux and for macOS.
5. One back end owns the device at a time.
6. The camera does not jump when the session opens, the active view changes, or another input moves the camera.
7. CloudCompare does not crash or hang when the driver is absent, stops, or starts again.
8. All GL work and all widget work stay on the GUI thread.

## Non-goals
- No export of CloudCompare commands or images to the driver (see "Buttons and commands").
- No object move mode (`selection.affine`). The driver does not move entities.
- No Navlib session in ccViewer. ccViewer keeps `Mouse3DInput`.
- No walk mode data (`model.floorPlane`, `model.unitsToMeters`). CloudCompare has no floor and no length unit.
- No change to the Linux and macOS back ends.
- No removal of the old `OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE` path.
- No change to mouse navigation, and no change to CloudCompare's own pivot pick.
- No application frame timing (`frame.timingSource` stays 0).
- No echo of 3D mouse motion to linked cameras. Today's path has none.
- No new dependency other than the SDK.

## Anti-goals
- Double input: two paths that move the camera for one cap move.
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
- License (SDK `LicenseAgreementSDK.txt`):
  - §1: distribution in object code form only.
  - §2: an attribution text in the About box or the Help file.
  - §5: the SDK source is confidential. The SDK does not go into the repository.
- No sample code is copied (owner). Citations of samples explain decisions only.
- Generic code goes in the most shared home the project allows.
- Qt 6. The 3D view is a `QOpenGLWidget` or a stereo window behind `ccGLWindowInterface`.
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

## Decisions
- 2026-11-26, owner: native Navlib support with the downloaded SDK (option "b").
- 2026-11-26, owner: full Navlib; the driver moves the camera.
- 2026-11-26, owner: no thin Navlib; no old 3DxWare v3 SDK; no stop of the driver.
- 2026-11-26, owner: no code from the SDK samples or from other projects.
- Every other decision below is marked "(designer's call)".

### Code homes
- New Navlib code: `libs/CCAppCommon/devices/3dConnexion/`. It is built on Windows only, when the new option is on.
- Navlib types stay inside that folder. No public header of `CCAppCommon` includes an SDK header. (designer's call)
- Camera pose conversion for `ccViewportParameters`: `libs/qCC_db`, next to that class. It is generic. (designer's call)
- View volume, locked-angle conversion, painted camera and depth hit: `libs/qCC_glWindow`. They are generic. (designer's call)
- `cc3DMouseManager` stays the one owner of the 3D mouse in CloudCompare.

### Back-end selection
- Back ends: Navlib session, HID worker, macOS driver client, old 3DxWare. "None" is also a result.
- One pure function gives the wanted back end. (designer's call)
  - Inputs: platform, build options, user "Enable" state, "driver runs".
  - User "Enable" off: none.
  - Windows, driver runs, Navlib built: Navlib.
  - Windows, driver runs, Navlib not built: none, with one log line that gives the reason.
  - Windows, no driver, HID built: HID.
  - macOS and Linux: today's rules.
- "Driver runs" on Windows: a process named `3DxService.exe` exists. One function gives the answer. (designer's call)
- Navlib is wanted but `NlCreate` fails: the result is none, with the error code in the log. HID does not open.
- `cc3DMouseManager` holds the back end in one slot that can hold one back end or nothing. (designer's call)
- `HIDWorker::openDevice` (`Mouse3DInput_hid.cpp:231`) calls the same "driver runs" function on Windows. It refuses when the driver runs.
  - This also covers ccViewer, which does not use the manager.
- A supervisor timer in the manager runs the selection function again at a low rate. (designer's call)
  - The wanted back end differs from the open one: the manager closes the open one, then opens the wanted one.
  - The driver process identity changed (other process ID): the manager closes the session and opens it again.
  - The "Enable" action runs the same function (`cc3DMouseManager.cpp:361`–`:373`).
- Limit: the driver can start while HID is open. Both paths then act for at most one timer period.
- The log names the open back end after each change.

### Session life
- The manager opens the session on the GUI thread, in `MainWindow::setupInputDevices` (`qCC/mainwindow.cpp:452`).
- `NlCreate` options: `bMultiThreaded = false`, `options = none` (SDK `inc/navlib/navlib_types.h:1951`–`:1999`).
- Application name: "CloudCompare", as today (`cc3DMouseManager.cpp:70`). (designer's call; see open question 4)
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
  1. `setPivotPoint(P, false, false)` when the frame has a pivot (`ccGLWindowInterface.h:274`);
  2. `setBaseViewMat` (`:380`), or `setLockedRotationAngles` when the axis is locked (`:815`);
  3. `setCameraPos` (`:281`);
  4. `setFov` when the frame has one (`:486`);
  5. one redraw (see "Redraw and LOD").
- The commit does not call `setViewportParameters`. That function clears the projection center offset (`ccGLWindowInterface.cpp:3372`).
- A value that arrives outside a transaction (pivot position, pivot visibility) goes through the same commit function.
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
- CloudCompare's "Auto-pick rotation center" state selects the pivot owner. (designer's call)
  - On (`autoPickPivotAtCenter`, default): the driver owns the pivot of 3D mouse motion. `pivot.user` is false.
  - Off: CloudCompare's pivot is a user pivot. The session writes `pivot.position` to the navlib.
  - Doc: that write also sets `pivot.user` to true (SDK `navlib.h:336`–`:339`).
- `pivot.position` (set): the session keeps the value for the target, and the commit writes it to the view.
  - The pure pose function keeps the eye, so the picture does not move.
- `pivot.position` (get): the pivot of the target.
- Motion start: the session applies the kept driver pivot again when the view's pivot differs. (designer's call)
  - Reason: CloudCompare's own pick moves the pivot after a still frame (`ccGLWindowInterface.cpp:4934`–`:4951`).
- `pivot.visible` (set): `showPivotSymbol(value)`, then a redraw.
  - CloudCompare's pivot visibility setting still decides the drawing (`ccGLWindowInterface.cpp:7145`–`:7152`).
- One sync function writes the pivot mode to the navlib. It runs only from a queued call. (designer's call)
  - Triggers: session open, target change, a pivot signal that the commit did not cause, a change of the auto-pick state.
  - The auto-pick change needs a new signal on `ccGLWindowSignalEmitter`. `setAutoPickPivotAtCenter` emits none today (`ccGLWindowInterface.cpp:1486`).
- Viewer-centered mode draws no pivot symbol (`ccGLWindowInterface.cpp:7147`). The mapping still holds.

### Hit test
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
- The hit must lie in front of the ray origin.
- `hit.selectionOnly == true`: the hit must also lie inside the selection box. (designer's call)
- Every other case returns `no_data_available`. Reference: SDK `samples/navlib_viewer/src/mainfrm.cpp:550`–`:561`.
- Stereo mode returns `no_data_available`. (designer's call)
- Limits:
  - a frame drawn with LOD has few depth values;
  - a query after a camera change and before the next paint returns no data.
- Believed: the driver keeps its last pivot when a hit query returns no data. An owner check confirms the pivot quality.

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
- The frame timing source stays 0. CloudCompare draws on demand (SDK `doc/navlib.pdf` §3.7).
- Qt merges redraw requests. A slow paint drops frames; it does not build a queue.

### Buttons and commands
- The driver handles the view buttons and the fit button through the camera accessors.
  - Doc: after the basic accessors, "the Views as well as the Fit buttons on the 3D Mouse will be functional" (SDK `Getting started.pdf`, "First steps").
- The session does not register `events.keyPress` and `events.keyRelease`. (designer's call)
  - Reason: today's key handlers call `setView` and the zoom (`cc3DMouseManager.cpp:123`–`:214`). A second route gives double input.
- The session exports no command set and no images in this work. (designer's call)
  - Reason: it does not change double input or navigation.
  - Reason: it needs its own decisions: which actions, IDs that stay the same, icons, plugin actions.
  - Effect: buttons can use driver functions and keyboard macros. They cannot use CloudCompare menu actions.
  - See open question 2.
- In a Navlib session, the manager's button handlers get no input. They stay for the HID and macOS back ends.

### Build integration
- New option: `OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB`, Windows only, default off. (designer's call)
- It needs `OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI` on. CMake stops with an error otherwise. (designer's call)
  - Reason: HID is the fallback when the driver is absent.
  - Reason: `Mouse3DInput.cpp` and ccViewer then compile as today.
- It excludes `OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE`. CMake stops with an error when both are on.
- CMake finds the SDK with its own package file: `find_package(TDxWare_SDK 4.0 CONFIG REQUIRED)`.
  - The user sets the cache variable `TDxWare_SDK_DIR` to the SDK root folder.
  - The package file reports version 4.0.4 for this SDK (SDK `TDxWare_SDKConfigVersion.cmake:1`).
- The link uses `TDxWare_INCLUDE_DIRS` and `TDxWare_LIBRARIES`, `PRIVATE` on `CCAppCommon`.
  - The SDK target `3DxWare::Navlib` has no `IMPORTED_LOCATION` (SDK `TDxWare_SDKTargets.cmake:39`–`:48`).
  - Believed: a direct link to that target fails. The SDK sample links its properties (SDK `samples/3DxTraceNL/3DxTraceNL/CMakeLists.txt`).
- New compile definition for the Navlib sources: `PRIVATE` on `CCAppCommon`. `CC_3DMOUSE_SUPPORT` and `CC_3DMOUSE_HID` stay as they are.
- No run-time DLL is installed. The driver installs `TDxNavLib.dll` (measured: `C:\Windows\System32`).
- The option goes into the owner's user preset with the SDK path from an environment variable. The shared preset does not change. (designer's call)
- `BUILD.md` gets one row for the option in the Windows table (`BUILD.md:102`–`:106`).

### License text
- The About dialog shows the attribution text of license §2 when the option is on. (designer's call; see open question 3)
  - File: `qCC/ccAboutDialog.cpp`.

## Invariants
- One back end at a time.
  - Mechanism: the manager's slot type holds one back end or nothing.
  - Mechanism: one selection function is the only code that fills the slot.
- HID does not open on Windows while the driver runs.
  - Mechanism: the test is inside `HIDWorker::openDevice`, the only function that opens the device.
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
- No navlib call inside a callback.
  - Mechanism: the port is not reachable from accessor code; only queued slots hold it.
- Limit, not held by construction: a driver that starts while HID is open. The supervisor timer bounds the time.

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
- Back-end rule: each row of the rule in "Back-end selection" gives the expected back end.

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
- A failed create leaves the manager with no back end and opens no HID device.
- A changed driver process identity closes the session and opens it again.
- A closed view during a motion gives errors and no crash.

### GL tests
- A view paints a known plane; the hit method returns a point on that plane inside a tolerance.
- The hit method returns "no data" after a camera change and before the next paint.
- A GL test skips (`QSKIP`) when no context exists. The builder uses the rule of the mesh cache spec for a required run.

### Owner checks before the build
- Our build, driver running, "3D mouse > Enable" off: move the cap. Record whether the view moves.
  - Reason: this isolates the second input source that ticket #53 calls "believed".

### Owner checks on the SpaceMouse Enterprise, driver running
- One cap move gives one camera move. Pan, zoom, turn; perspective and orthographic.
- The log names "Navlib" as the back end and shows no HID device line.
- The view does not jump at start, at the first cap move, or after a mouse drag.
- The Fit button and each view button give the same view as CloudCompare's own buttons.
- The pivot symbol is at the point that the view turns about. Auto-pick on and off.
- The pivot lands on the surface at the view center (hit test).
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

## Open questions for the owner
1. Driver runs and Navlib cannot open (failed create, a build without the option, ccViewer): the 3D mouse then does nothing in CloudCompare. Is that correct?
2. Command export: is "CloudCompare menu actions on SpaceMouse buttons" part of ticket #53, or a follow-up ticket?
3. License: is the build given to other persons? That decides the attribution text and the GPL question for the SDK library.
4. Driver profile: do our build and the official build share the profile "CloudCompare", or does ours get its own name?
5. Pivot: is "Auto-pick rotation center off means CloudCompare's pivot rules the 3D mouse" the wanted rule?
6. Object move mode (the driver moves selected entities): stay out of scope?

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
- The text of the log lines.

## Follow-up tickets to file
- Export CloudCompare commands and images to the driver (command sets).
- ccViewer: use `cc3DMouseManager`, one copy of the handlers, and Navlib.
- Hit test for rays that do not fit the painted camera (second render or CPU ray cast).
- Driver view buttons with a locked rotation axis that is not +Z.
- Object move mode (`selection.affine`).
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

## Glossary
- **Navlib**: the 3Dconnexion navigation library; it computes the camera and calls CloudCompare to read and write it.
- **Driver**: the 3DxWare software (`3DxService.exe`); it owns the device and hosts the navlib.
- **Stub library**: `TDxNavLib.lib`; it lets the build link with no driver DLL in the product.
- **Accessor / mutator**: the read function and the write function for one property; the accessor table is the whole interface to the driver.
- **Property**: a named value such as `view.affine`; each decision in "Camera mapping" is about one property.
- **Session**: one open navlib connection (`NlCreate` to `NlClose`); the unit that the manager opens and closes.
- **Back end**: one way to get 3D mouse input (Navlib, HID, macOS driver, old 3DxWare); the unit of the one-owner rule.
- **HID**: direct reads of the USB device with hidapi; the path that must stay closed while the driver runs.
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
- **Pivot**: the rotation center; the driver computes it unless CloudCompare gives a user pivot.
- **User pivot (`pivot.user`)**: the navlib state that turns off its own pivot rules.
- **Hit test**: the driver's question "what does this ray hit"; the base of its automatic pivot.
- **Aperture**: the ray diameter on the near plane; it sets the size of the depth window.
- **Painted camera**: the camera of the last 3D paint; the only camera that matches the stored depth buffer.
- **Supervisor timer**: the low-rate check that the open back end is still the wanted one.
- **Profile**: the driver's settings for one application, chosen by the name given to `NlCreate`.
- **Command set**: the list of application actions that the driver can put on buttons; not exported in this work.
- **Probe command**: a driver test of the accessors, run from a device button; it checks the interface on the real driver.
- **LOD**: the reduced drawing during motion; it makes the depth buffer sparse.
- **Locked rotation axis**: the CloudCompare mode that limits rotation to two angles; the commit converts to those angles.
- **Bubble view**: the CloudCompare mode with a fixed eye; the commit applies rotation only.
