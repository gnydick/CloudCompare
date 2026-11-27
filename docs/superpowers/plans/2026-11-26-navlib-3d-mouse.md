# Navlib 3D Mouse Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** One cap move gives one camera move: the 3Dconnexion driver moves the camera of the active 3D view through Navlib, in CloudCompare and in ccViewer (#53, "3D mouse double-inputs in our build: add 3Dconnexion Navlib support").

**Architecture:**
- A static library `CC3DMouseCore` holds all logic in own types: setting, selection, supervisor, session core. It needs no SDK and no device.
- A Navlib adapter inside `CCAppCommon` is the only code that includes SDK headers. It builds only with `OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB`.
- `cc3DMouseManager` is the product shell: it gives the supervisor a real factory, a driver probe and a dialog presenter.
- Generic camera math goes to `qCC_db` and `qCC_glWindow`.

**Tech Stack:** C++17, Qt 6 (Widgets, `QSettings`, Qt Test), CMake + Ninja, CTest, MSVC 2022, 3DxWare SDK 4 (Navlib C interface, option only).

**Spec:** `docs/superpowers/specs/2026-11-26-navlib-3d-mouse-design.md`
- The spec is binding. The owner approved it on 2026-11-26.
- Owner rulings: `gh issue view 53 --repo gnydick/CloudCompare --comments`.
- Each implementer reads the spec sections that its task names, before it writes code.
- Line numbers in this plan refer to the tree at commit `28242feb`.

## Plan decisions that the spec left to the builder

- Test home: `libs/CCAppCommon/test` for setting, selection, supervisor and session core. `libs/qCC_db/test` for the pose. New folder `libs/qCC_glWindow/test` for view volume, locked angles and hit.
- The tests link `CC3DMouseCore`. They run in the `win-release` tree, which has no 3D mouse option until Task 9.
- File name rule: core files start with `cc3DMouse` or `ccNav` (not `ccNavlib`). Adapter files start with `ccNavlib`.
- Supervisor timer period: 2000 ms. Maximum delay of the Navlib retry: 32000 ms (16 periods).
- Hit test: ray fit tolerance `1.0e-4` (relative). Depth window half size: 2 to 16 pixels.
- Process test on Windows: Toolhelp snapshot (`CreateToolhelp32Snapshot`, `Process32FirstW`, `Process32NextW`). The name compare ignores letter case.
- Setting key: `ccPS::Mouse3DBackEnd()` = `"3DMouseBackEnd"`. No group.
- Compile definition of the adapter branch: `CC_3DMOUSE_NAVLIB`, `PRIVATE` on `CCAppCommon`.
- "Main window ready" event: the application calls `cc3DMouseManager::mainWindowReady()`.
- Orthographic and viewer-centered setter: `C = E - b * ((E - C0) . b)`. `b` is the camera +Z axis in world of the new rotation. `C0` is the camera center that the commit read.
  - The spec gives no formula for this state. This formula ignores the eye depth, as the spec rule does.
- The product port tests that `TDxNavLib.dll` loads before it calls `NlCreate` (see Review Focus 1).
- The warning-form function gets the build options as one more input. The row "Auto, Navlib not built" needs them.
- User preset: `CC_TDXWARE_SDK_DIR` is in the `environment` block of `win-release-app`. The cache variable `TDxWare_SDK_DIR` reads `$env{CC_TDXWARE_SDK_DIR}`.
- The adapter tests need the option and `BUILD_TESTING` together. The test tree gets the 3D mouse options from the command line at Task 9. No preset changes for it.

## Global Constraints

- Branch `navlib-3d-mouse`, worktree `M:\CLionProjects\CloudCompare\.claude\worktrees\mesh-vbo-cache`.
- Every build, test and configure command runs as `cmd //c "M:\claude-tmp\env.bat <command>"`.
- Never use `start` from Bash. It makes a Windows popup.
- No test shows a visible window. No test opens a dialog. No test changes the user's `QSettings` store.
- Test tree: preset `win-release` (`build/`, `BUILD_TESTING` on). Do not edit this preset.
  - Build: `cmake --build --preset win-release --target <target>`
  - Test: `ctest --preset win-release -R <regex> --output-on-failure`. GL tests need `CC_TEST_REQUIRE_GL=1`.
  - `ctest` builds nothing. Build the test targets before each test run.
- Development preset: `win-release-app` in the untracked `CMakeUserPresets.json` (`build/app`, install `build/app-install`).
  - An implementer edits only this preset. No person commits `CMakeUserPresets.json`.
- Tracked release preset: `win-release-vcpkg` in `CMakePresets.json`. It does not change (spec, "Build integration").
  - It needs `CC_VCPKG_ROOT`, `CC_VCPKG_OVERLAY_PORTS` and `CC_QT_DIR`, set after `vcvars64.bat`.
- SDK: `M:\3DxWare_SDK_v4-0-6_r22071` (`TDxWare_SDKConfig.cmake`, `inc/navlib`, `lib/x64/TDxNavLib.lib`). It is not in the repository.
- No SDK header, sample or document goes into the repository. No sample code is copied. SDK samples are reference only.
- Product source names SDK headers in `#include` lines only, and only in `ccNavlib*` files.
- No new dependency other than the SDK.
- 3D mouse code writes log lines only through `cc3DMouseLog`. No `ccLog::Error` call stays in `libs/CCAppCommon/devices/3dConnexion/`.
- All GL work and all widget work stay on the GUI thread.
- Driver profile names: `"CloudCompare3DAccel"` and `"ccViewer3DAccel"`. HID and macOS names: `"CloudCompare"` and `"ccViewer"`.
- SDK credit, exact text: `3D input device development tools and related technology are provided under license from 3Dconnexion. © 3Dconnexion 1992 - 2025. All rights reserved.`
- Before an install into `build/app-install`: run `tasklist`. If `CloudCompare.exe` or `ccViewer.exe` runs, stop and tell the controller. Never kill it.
- TDD: each task that changes behaviour starts with a failing test.
- Commits:
  - New files: `git add -- <paths>` with explicit paths. Never `git add -A` or `git add .`. Never `--no-verify`.
  - Commit: `git commit -m "<msg> (#53)" -- <paths>`.
  - Each message ends with these two lines:
    - `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`
    - `Claude-Session: https://claude.ai/code/session_01Bcj8XzadpZYszDpY4L3Fgc`
- An implementer files no ticket and pushes nothing. The controller cannot push to `master`. The owner pushes.
- A spec question with no answer: stop the task and tell the controller. Do not pick an answer.
- Model tiers (owner rule: the cheapest model that is correct at the first attempt):
  - Fable: code whose design and code cannot be separated, and verdicts.
  - Opus: code with a fixed interface and a fixed test.
  - Sonnet: application builds, installs, whole-suite runs, tickets, file moves.
  - An implementer runs the build and test commands of its own TDD steps.
  - Reviewer after each task: Opus for Tasks 1, 2, 4, 5, 9, 12, 13. Fable for Tasks 3, 6, 7, 8, 10, 11.

## Review Focus

1. **The service runs, but `TDxNavLib.dll` does not load** (driver older than 10.8.12, or a broken install). Expected: no crash; the 3D mouse is inactive; the status item gives the reason; one failure line. Tests in Task 9 and Task 6.
2. **A driver frame with a value that is not finite, or a matrix that is not a rotation.** Expected: the frame is refused; the view keeps its camera. Tests in Task 1 and Task 7.
3. **A view with zero width or zero height** (minimized window, closed splitter). Expected: camera getters give "no data"; no division by zero. Tests in Task 2 and Task 7.
4. **A device pixel ratio above 1** (a 4K screen at 150 %). Expected: the hit pixel and the pointer use GL pixels. Test in Task 2; Task 3 uses that function.
5. **An empty scene** (no entity). Expected: `model.extents` gives "no data"; the orthographic eye is finite; a hit gives "no data". Tests in Task 1 and Task 8.

## File Structure

- `libs/qCC_db`
  - Create `include/ccCameraPose.h`, `src/ccCameraPose.cpp`: pose conversion for `ccViewportParameters`. Pure.
  - Test `test/TestCameraPose.cpp`.
- `libs/qCC_glWindow`
  - Create `include/ccViewVolume.h`, `src/ccViewVolume.cpp`: view volume and its conversions. Pure.
  - Create `include/ccPaintedFrameHit.h`, `src/ccPaintedFrameHit.cpp`: hit math. Pure.
  - Modify `ccGLUtils`: `ViewMatToLockedAngles`.
  - Modify `ccGLWindowInterface`: painted camera record, `getViewVolume`, `hitTestPaintedFrame`, `getCursorPosOnNearPlane`.
  - Create `test/CMakeLists.txt`, `test/TestViewVolume.cpp`, `test/TestLockedAngles.cpp`, `test/TestPaintedFrameHit.cpp`, `test/TestWindowHit.cpp`.
- `libs/CCPluginAPI/include/ccPersistentSettings.h`: the key.
- `libs/CCAppCommon/devices/3dConnexion/` — core (`CC3DMouseCore`)
  - `cc3DMouseBackEndSetting.h/.cpp`: setting, offered values, effective setting, settings reader.
  - `cc3DMouseSelection.h/.cpp`: selection, HID permit, warning form, status text, dialog text.
  - `cc3DMouseLog.h/.cpp`: log helper.
  - `cc3DMouseDriverProbe.h/.cpp`: "driver runs".
  - `cc3DMouseBackEnd.h`: back-end interface, factory interface.
  - `cc3DMouseSupervisor.h/.cpp`: slot, reconcile, timer, menu, dialog request.
  - `cc3DMouseViewHelpers.h/.cpp`: start helper, release helper, selection box.
  - `ccNavTypes.h`, `ccNavPort.h`, `cc3DMouseView.h`: own types of the session core.
  - `ccNavSessionCore.h/.cpp`: the session core.
  - `cc3DMouseGLView.h/.cpp`: the view interface over `ccGLWindowInterface`.
- `libs/CCAppCommon/devices/3dConnexion/` — adapter (option only)
  - `ccNavlibFunctions.h`, `ccNavlibRealFunctions.cpp`: the five navlib functions.
  - `ccNavlibValue.h/.cpp`: value conversion, property names, result codes.
  - `ccNavlibPort.h/.cpp`: accessor table, adapter entry, product port.
  - `ccNavlibBackEnd.h/.cpp`: the Navlib back end for the factory. Its header has no SDK type.
- `libs/CCAppCommon/devices/3dConnexion/` — product shell
  - Modify `cc3DMouseManager.h/.cpp`, `Mouse3DInput.h/.cpp`, `Mouse3DInput_hid.h/.cpp`, `CMakeLists.txt`.
- `libs/CCAppCommon/include/cc3DMouseCredit.h`, `src/cc3DMouseCredit.cpp`: the credit text.
- `libs/CCAppCommon/test/`: `CMakeLists.txt`, `Check3DMouseSources.cmake`, `Fake3DMouse.h`, `FakeNav.h`, and the test files of Tasks 4 to 9.
- Applications: `qCC/mainwindow.h/.cpp`, `qCC/main.cpp`, `qCC/ccAboutDialog.cpp`, `ccViewer/ccviewer.h/.cpp`, `ccViewer/main.cpp`, `ccViewer/ui_templates/ccviewer.ui`.
- `BUILD.md`: one row.

## Controller step before Task 1 (not an implementer task)

- Owner check before the build (spec, "Owner checks before the build").
  - Our build, driver running, "3D mouse > Enable" off. The owner moves the cap.
  - Record the result in #53 "3D mouse double-inputs in our build: add 3Dconnexion Navlib support": "the view moves" or "the view does not move".
- The result does not stop the build. Task 5 needs it for one text.
- "The view does not move": file the follow-up ticket for the split HID report (labels `follow-up`, `mesh-vbo-cache`).

---

### Task 1: Camera pose conversion

**Tier:** Opus.

**Spec sections:** "Camera mapping", "Projection" (extents z values), "Tests" (Pose lines).

**Files:**
- Create: `libs/qCC_db/include/ccCameraPose.h`, `libs/qCC_db/src/ccCameraPose.cpp`
- Modify: `libs/qCC_db/include/CMakeLists.txt`, `libs/qCC_db/src/CMakeLists.txt`, `libs/qCC_db/test/CMakeLists.txt`
- Test: `libs/qCC_db/test/TestCameraPose.cpp`

**Interfaces:**
- Consumes: `ccViewportParameters` (`libs/qCC_db/include/ccViewportParameters.h`), `ccGLMatrixd`, `ccBBox`.
- Produces:

```cpp
namespace ccCameraPose
{
	//! Eye in world coordinates: P + R^T (C - P) object-centered, C viewer-centered
	QCC_DB_LIB_API CCVector3d Eye(const ccViewportParameters& params);
	//! Inverse of params.computeViewMatrix(); translation = Eye(params)
	QCC_DB_LIB_API ccGLMatrixd CameraToWorld(const ccViewportParameters& params);
	struct OrthoEye { CCVector3d eye; double farDepth = 0.0; };
	//! Eye moved back along the camera +Z axis until each box corner has a depth >= 0.1 * box diagonal
	QCC_DB_LIB_API OrthoEye ReportedOrthoEye(const ccViewportParameters& params, const ccBBox& visibleBox);
	//! True when all 16 values are finite, the 3x3 part is a rotation, and the last row is (0, 0, 0, 1)
	QCC_DB_LIB_API bool IsRigid(const ccGLMatrixd& mat, double tolerance = 1.0e-6);
	struct CameraWrite { ccGLMatrixd viewMat; CCVector3d cameraCenter; };
	//! \return false when cameraToWorld is not rigid
	QCC_DB_LIB_API bool FromCameraToWorld(const ccGLMatrixd& cameraToWorld, const ccViewportParameters& params,
	                                      const CCVector3d& pivot, double focalDistance, CameraWrite& out);
	//! Camera center for a new pivot; the eye and the rotation stay
	QCC_DB_LIB_API CCVector3d CameraCenterForPivot(const ccViewportParameters& params, const CCVector3d& newPivot,
	                                               double focalDistance);
}
```

- `FromCameraToWorld` rules: `viewMat = Rn^T`. Viewer-centered perspective: `C = E`. Object-centered perspective: `C = P + viewMat (E - P)`.
  - Object-centered orthographic: the same for x and y; `C.z = P.z + focalDistance`.
  - Viewer-centered orthographic: the formula of "Plan decisions".
- `ReportedOrthoEye` with an invalid box uses the box from -0.5 to 0.5, as `computeProjectionMatrix` does (`ccGLWindowInterface.cpp:1554`–`:1556`).

- [ ] **Step 1: Write the failing tests** in `TestCameraPose`:
  - `identityCameraGivesExpectedValues`: `viewMat` identity, pivot (0,0,0), camera center (0,0,10), object-centered. `CameraToWorld(p).data()` equals `{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,10,1}`.
  - `cameraToWorldIsInverseOfViewMatrix_data/…`: rows object-centered perspective, viewer-centered, orthographic. Rotation 0.7 rad about (1,2,3), pivot (1,2,3), camera center (4,5,16). `CameraToWorld(p) * p.computeViewMatrix()` is the identity inside 1e-12. Values 12 to 14 equal `Eye(p)`.
  - `getThenSetGivesSameCamera_data/…`: the same three rows. `FromCameraToWorld(CameraToWorld(p), p, pivot, focal)` gives `p.viewMat` and `p.getCameraCenter()` inside 1e-9.
  - `pivotChangeKeepsEyeAndRotation`: new pivot (7,-2,5). With the new camera center and pivot, `Eye` is the old eye inside 1e-9.
  - `orthoEyeHasEachCornerInFront`: box (-10,-10,-10) to (10,10,10), eye inside the box. Each corner has a depth above 0 from the reported eye. `farDepth` is the largest corner depth.
  - `orthoEyeOfInvalidBoxIsFinite` (Review Focus 5): each value of the eye and `farDepth` is finite.
  - `orthoSetterIgnoresEyeDepth_data/…`: rows object-centered and viewer-centered. Two matrices that differ only in the eye depth give the same `CameraWrite`.
  - `refusesMatrixThatIsNotRigid_data/…` (Review Focus 2): rows NaN value, infinite value, scale 2, shear. `FromCameraToWorld` returns false.
- [ ] **Step 2: Run** `ctest --preset win-release -R TestCameraPose --output-on-failure`. Expected: the build fails (no header `ccCameraPose.h`).
- [ ] **Step 3: Implement** the namespace. Add the files and the test target (pattern of `TestMeshBufferFill`, `libs/qCC_db/test/CMakeLists.txt`).
- [ ] **Step 4: Run** the same command. Expected: all pass.
- [ ] **Step 5: Commit** `feat: camera pose conversion for viewport parameters (#53)` with the changed paths.

### Task 2: View volume, locked angles and hit math

**Tier:** Opus.

**Spec sections:** "Projection", "Locked rotation axis and bubble view", "Hit test", "Pointer", "Tests" (View volume, Locked angles, Hit math lines).

**Files:**
- Create: `libs/qCC_glWindow/include/ccViewVolume.h`, `libs/qCC_glWindow/src/ccViewVolume.cpp`
- Create: `libs/qCC_glWindow/include/ccPaintedFrameHit.h`, `libs/qCC_glWindow/src/ccPaintedFrameHit.cpp`
- Modify: `libs/qCC_glWindow/include/ccGLUtils.h`, `libs/qCC_glWindow/src/ccGLUtils.cpp`
- Modify: `libs/qCC_glWindow/CMakeLists.txt` (`if ( BUILD_TESTING ) add_subdirectory( test )`), `include/CMakeLists.txt`, `src/CMakeLists.txt`
- Create: `libs/qCC_glWindow/test/CMakeLists.txt`
- Test: `libs/qCC_glWindow/test/TestViewVolume.cpp`, `TestLockedAngles.cpp`, `TestPaintedFrameHit.cpp`

**Interfaces:**
- Consumes: `ccGLCameraParameters` (`libs/qCC_db/include/ccGenericGLDisplay.h:33`), `ccGL::Frustum`, `ccGL::Ortho`, `ccGLUtils::GenerateViewMat` (`ccGLUtils.h:88`).
- Produces:

```cpp
struct CCGLWINDOW_LIB_API ccViewVolume
{
	double left = 0, right = 0, bottom = 0, top = 0, zNear = 0, zFar = 0;
	bool   perspective = false;
	//! left/right are divided by scaleX, bottom/top by scaleY. \return false for a value that is not finite or a scale of 0
	static bool FromProjection(const ccGLMatrixd& projection, bool perspective, double scaleX, double scaleY, ccViewVolume& out);
	//! 2 atan((top - bottom) / (2 zNear))
	double verticalFov_rad() const;
	//! Inverse of ccGLWindowInterface.cpp:1670-1672: tan(fov/2) = tan(vertical/2) * scaleY / heightOverWidth
	static double FovDegFromVertical(double verticalFov_rad, double heightOverWidth, double scaleY);
	//! |f| = halfWidth * scaleX / tan(fov/2) (ccGLWindowInterface.cpp:1716-1719)
	static double FocalFromOrthoHalfWidth(double halfWidth, double fov_deg, double scaleX);
	static double OrthoHalfWidthFromFocal(double focalDistance, double fov_deg, double scaleX);
};

namespace ccPaintedFrameHit
{
	constexpr double RayFitTolerance = 1.0e-4;
	constexpr int    MinHalfSize     = 2;
	constexpr int    MaxHalfSize     = 16;
	//! Pixel (GL coordinates) of a ray that fits the painted camera. \return false: no fit, outside the viewport, or a viewport of size 0
	CCGLWINDOW_LIB_API bool RayToPixel(const ccGLCameraParameters& painted, const CCVector3d& origin, const CCVector3d& direction, CCVector2i& pixel);
	//! clamp(ceil(aperture * viewportWidth / volumeWidth / 2), MinHalfSize, MaxHalfSize)
	CCGLWINDOW_LIB_API int WindowHalfSize(double aperture, double volumeWidth, int viewportWidth);
	//! In front of the origin, and inside selectionBox when it is not null
	CCGLWINDOW_LIB_API bool AcceptHit(const CCVector3d& origin, const CCVector3d& direction, const CCVector3d& hit, const ccBBox* selectionBox);
	//! Widget position to GL pixel: x * ratio, glHeight - 1 - y * ratio
	CCGLWINDOW_LIB_API CCVector2i CursorToGLPixel(const QPoint& localPos, qreal devicePixelRatio, int glHeight);
}

// in ccGLUtils: inverse of GenerateViewMat(vertDir, vertAngle_rad, orthoAngle_rad); roll is dropped; orthoAngle in [-pi/2, pi/2]
static void ViewMatToLockedAngles(const ccGLMatrixd& viewMat, const CCVector3d& vertDir, double& vertAngle_rad, double& orthoAngle_rad);
```

- Ray fit, perspective: the distance from the painted eye to the ray line is at most `RayFitTolerance * max(1, |eye - origin|)`.
- Ray fit, orthographic: `|direction x viewDir|` is at most `RayFitTolerance` for unit vectors.
- The painted eye is `inverse(modelViewMat) * (0,0,0)`. The view direction is the rotated (0,0,-1), as a unit vector.

- [ ] **Step 1: Write the failing tests:**
  - `TestViewVolume::frustumGivesSixValues`: `ccGL::Frustum(-2, 2, -1, 1, 0.5, 100)`, scale (1,1): -2, 2, -1, 1, 0.5, 100. Scale (0.5,0.5): -4, 4, -2, 2, 0.5, 100.
  - `TestViewVolume::orthoGivesSixValues`: `ccGL::Ortho(-3, 3, -2, 2, 1, 50)`, scale (1,1): the same six values.
  - `TestViewVolume::fovConvertsBothWays_data/…`: rows 800×600 (scale 1) and 600×800 (scale 0.75). `fov_deg` 30 goes to the vertical angle and back inside 1e-9.
  - `TestViewVolume::orthoHalfWidthConvertsBothWays`: focal 12.5, `fov_deg` 30, scale 1 and 0.75.
  - `TestViewVolume::zeroScaleOrNotFiniteIsRefused` (Review Focus 3): scale 0, and a NaN matrix value, return false.
  - `TestLockedAngles::returnsGeneratedAngles_data/…`: vertical angle in {-3,-2,-1,0,1,2,3}, tilt in {-1.5,-0.7,0,0.7,1.5}, axis (0,0,1) and (0,1,0). The result equals the input inside 1e-9 (vertical angle modulo 2 pi).
  - `TestLockedAngles::rollGivesAnglesInRange`: a roll of 0.3 rad about camera Z before the view matrix. Both angles are finite; the tilt is in range.
  - `TestPaintedFrameHit::rayThroughEyeGivesPixel`: perspective camera 800×600; the ray from the eye through the world point of pixel (200,450) gives (200,450).
  - `TestPaintedFrameHit::rayThatMissesEyeGivesNoData`: the same ray with the origin moved 1 unit sideways.
  - `TestPaintedFrameHit::orthoRayNotParallelGivesNoData`: direction turned 0.01 rad. A parallel ray gives its pixel.
  - `TestPaintedFrameHit::zeroViewportGivesNoData` (Review Focus 3): viewport width 0.
  - `TestPaintedFrameHit::hitBehindOriginIsRefused`, `hitOutsideSelectionBoxIsRefused`.
  - `TestPaintedFrameHit::windowHalfSizeIsClamped`: aperture 0 gives 2; a very large aperture gives 16.
  - `TestPaintedFrameHit::cursorPixelUsesDevicePixelRatio` (Review Focus 4): position (100,50), ratio 2, GL height 1200 gives (200,1099).
- [ ] **Step 2: Run** `ctest --preset win-release -R "TestViewVolume|TestLockedAngles|TestPaintedFrameHit" --output-on-failure`. Expected: the build fails on the missing names.
- [ ] **Step 3: Implement.** The tests link `QCC_GL_LIB` and `Qt6::Test`.
- [ ] **Step 4: Run** the same command. Expected: all pass.
- [ ] **Step 5: Commit** `feat: view volume, locked-angle and hit math for 3D views (#53)` with the changed paths.

### Task 3: Painted camera, depth hit and view volume of a 3D view

**Tier:** Fable. The record storage, the paint path place and the depth read are design and code together.

**Spec sections:** "Hit test", "Pointer", "Projection" (first block), "Threading and the callback guard" (depth reads), "GL tests".

**Files:**
- Modify: `libs/qCC_glWindow/include/ccGLWindowInterface.h`, `libs/qCC_glWindow/src/ccGLWindowInterface.cpp`
- Modify: `libs/qCC_glWindow/test/CMakeLists.txt`
- Test: `libs/qCC_glWindow/test/TestWindowHit.cpp`

**Interfaces:**
- Consumes: `ccViewVolume`, `ccPaintedFrameHit` (Task 2).
- Produces in `ccGLWindowInterface` (public):

```cpp
//! Camera of the last 3D paint. Only the paint path writes it.
struct PaintedCamera { ccGLCameraParameters camera; bool stereo = false; bool valid = false; };
const PaintedCamera& paintedCamera() const;
//! View volume of the projection matrix that the paint uses. \return false for a view of size 0
bool getViewVolume(ccViewVolume& volume);
//! World point that the ray hits in the last painted frame. \return false = "no data"
bool hitTestPaintedFrame(const CCVector3d& origin, const CCVector3d& direction, double aperture,
                         const ccBBox* selectionBox, CCVector3d& hit);
//! Mouse cursor on the near plane, in world coordinates. \return false when the cursor is outside the view
bool getCursorPosOnNearPlane(CCVector3d& P);
```

- The paint path writes the record where the depth buffer holds the 3D scene, near the auto-pick read (`ccGLWindowInterface.cpp:5174`).
- `hitTestPaintedFrame` uses only the record and the depth buffer. It does not read the live camera.
- It returns false in stereo mode, with no valid record, and for each "no data" case of the spec.
- It reads a depth window of `2 * halfSize + 1` pixels per side, clipped to the viewport. It takes the nearest valid depth.
  - `getGLDepth` reads 3 × 3 at most (`:4187`–`:4203`). Add one protected read for a window, with the same FBO rule (`:4214`–`:4218`).
- `getViewVolume` uses the scale of `computeModelViewMatrix` (`:1749`–`:1759`).
- `getCursorPosOnNearPlane` uses `ccPaintedFrameHit::CursorToGLPixel` with `getDevicePixelRatio()`, then `unproject` at window depth 0.

- [ ] **Step 1: Write the failing GL tests** in `TestWindowHit`:
  - The view comes from `ccGLWindowInterface::Create`. Set `Qt::WA_DontShowOnScreen` on its widget before `show()`.
    - Believed: the paint then runs with no visible window. If no paint runs, stop and tell the controller.
  - No GL context: skip with the rule of `CC_GL_SKIP` (`libs/qCC_db/test/GLTestHarness.h:145`).
  - `hitOnPaintedPlane_data/…`: rows perspective and orthographic. A `ccPlane` of size 10 at z = 0, camera on +Z. The ray through the view center gives a point with `|z| < 1e-3`.
  - `noDataAfterCameraChangeBeforePaint`: `setCameraPos` to another position with no paint. A ray of the new camera returns false.
  - `noDataOnEmptyPixel`: a ray beside the plane returns false.
  - `viewVolumeMatchesProjection`: `getViewVolume` equals `ccViewVolume::FromProjection` of the painted projection matrix.
  - `cursorOutsideViewGivesNoData`.
- [ ] **Step 2: Run** `ctest --preset win-release -R TestWindowHit --output-on-failure` with `CC_TEST_REQUIRE_GL=1`. Expected: the build fails on the missing members.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the same command, then the full suite with `CC_TEST_REQUIRE_GL=1`. Expected: all pass. Report the renderer line.
- [ ] **Step 5: Commit** `feat: hit test of the last painted frame and view volume of a 3D view (#53)` with the changed paths.

### Task 4: Core library, back-end setting and settings reader

**Tier:** Opus.

**Spec sections:** "Back-end setting and menu" (offered values, effective setting, storage), "Code homes", "Tests" (Offered values, Setting text).

**Files:**
- Create: `libs/CCAppCommon/devices/3dConnexion/cc3DMouseBackEndSetting.h`, `.cpp`
- Create: `libs/CCAppCommon/devices/3dConnexion/cc3DMouseLog.h`, `.cpp`
- Modify: `libs/CCAppCommon/devices/3dConnexion/CMakeLists.txt`, `libs/CCAppCommon/CMakeLists.txt`
- Modify: `libs/CCPluginAPI/include/ccPersistentSettings.h`
- Create: `libs/CCAppCommon/test/CMakeLists.txt`, `libs/CCAppCommon/test/Check3DMouseSources.cmake`
- Test: `libs/CCAppCommon/test/Test3DMouseSetting.cpp`

**Interfaces:**
- CMake:
  - `CC3DMouseCore` is a `STATIC` library with `POSITION_INDEPENDENT_CODE ON`. It links `PUBLIC QCC_GL_LIB Qt6::Widgets`.
  - It exists when `BUILD_TESTING`, `OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI` or `OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE` is on.
  - `CCAppCommon` links it `PRIVATE` in both 3D mouse branches.
  - `libs/CCAppCommon/CMakeLists.txt` adds `add_subdirectory( test )` inside `if( BUILD_TESTING )`.
- Produces:

```cpp
namespace cc3DMouse
{
	enum class Platform { Windows, MacOS, Linux };
	struct BuildOptions { bool hid = false; bool navlib = false; bool old3DxWare = false; };
	enum class Setting { Auto, Driver, DirectHID };

	QString                SettingToText(Setting setting);        // "auto", "driver", "hid"
	std::optional<Setting> SettingFromText(const QString& text);  // exact text only
	//! One value or more. The first value is the platform default.
	std::vector<Setting>   OfferedSettings(Platform platform, const BuildOptions& build);

	class EffectiveSetting
	{
	  public:
		Setting value() const;
	  private:
		explicit EffectiveSetting(Setting value);
		friend EffectiveSetting ReadEffectiveSetting(const QSettings&, Platform, const BuildOptions&);
	};
	//! The only maker of an EffectiveSetting
	EffectiveSetting ReadEffectiveSetting(const QSettings& store, Platform platform, const BuildOptions& build);
	void             WriteSetting(QSettings& store, Setting setting);
}

namespace cc3DMouseLog
{
	enum class Level { Print, Warning };
	void Print(const QString& line);
	void Warning(const QString& line);
	//! Tests replace the sink. An empty function puts back the default (ccLog::Print, ccLog::Warning).
	void SetSink(std::function<void(Level, const QString&)> sink);
}

// ccPersistentSettings.h
inline QString Mouse3DBackEnd() { return QStringLiteral("3DMouseBackEnd"); }
```

- `Check3DMouseSources.cmake` is a script test `Check3DMouseSources` (pattern of `CheckDecimateTooltip`, `libs/CCAppCommon/CMakeLists.txt:49`–`:56`). It fails when:
  - a file `cc3DMouse*` or `ccNav*` that is not `ccNavlib*` has an `#include` with `navlib`, `siapp`, `si.h` or `SpaceMouse`;
  - a file of the folder has the text `ccLog::Error`. Until Task 10 the script skips `cc3DMouseManager.cpp`.

- [ ] **Step 1: Write the failing tests** in `Test3DMouseSetting`:
  - `offeredSettings_data/…`: Windows with Navlib: Auto, Driver, DirectHID. Windows HID only: Auto, DirectHID. Windows old 3DxWare: Driver. macOS: Auto, Driver, DirectHID. Linux: DirectHID. No list is empty.
  - `settingTextRoundTrip`: each value converts to its text and back. `"AUTO"`, `" hid"` and `""` give no value.
  - `offeredValueIsItsOwnEffectiveSetting_data/…`: each row above, each offered value, through a test store.
  - `notOfferedValueGivesPlatformDefault_data/…`: stored `driver` on Windows HID only gives Auto. Stored `auto` on Linux gives DirectHID.
  - `emptyStoreAndUnknownTextGiveDefault`.
  - `notOfferedValueStaysInStore`: after the read, the store still holds `driver`.
  - `logHelperHasTwoLevels`: a test sink gets `Print` and `Warning` lines.
  - Each test store is `QSettings(<file in QTemporaryDir>, QSettings::IniFormat)`.
- [ ] **Step 2: Run** `ctest --preset win-release -R "Test3DMouseSetting|Check3DMouseSources" --output-on-failure`. Expected: the build fails (no target, no header).
- [ ] **Step 3: Implement** the library, the files, the key, the script and the test target.
- [ ] **Step 4: Run** the same command. Expected: all pass.
- [ ] **Step 5: Commit** `feat: 3D mouse back-end setting and settings reader (#53)` with the changed paths.

### Task 5: Selection function, HID permit, warning form and texts

**Tier:** Opus.

**Spec sections:** "Back-end selection", "Auto rule", "Direct HID dialog" (warning form, texts), "Tests" (Selection, Warning form, Status text, HID open rule).

**Controller input:** the result of the owner check before the build ("the view moves" or "the view does not move").

**Files:**
- Create: `libs/CCAppCommon/devices/3dConnexion/cc3DMouseSelection.h`, `.cpp`
- Modify: `libs/CCAppCommon/devices/3dConnexion/CMakeLists.txt`, `libs/CCAppCommon/test/CMakeLists.txt`
- Test: `libs/CCAppCommon/test/Test3DMouseSelection.cpp`

**Interfaces:**
- Consumes: `cc3DMouse::Platform`, `BuildOptions`, `Setting`, `EffectiveSetting`, `ReadEffectiveSetting` (Task 4).
- Produces:

```cpp
namespace cc3DMouse
{
	enum class BackEndKind { None, Navlib, HID, MacDriverClient, MacDriverClientThenHID, Old3DxWare };
	enum class NoneReason { NotNone, Disabled, DriverNotRunning };

	struct Selection;
	//! The only maker of a HIDPermit
	Selection Select(Platform platform, const BuildOptions& build, bool enabled, const EffectiveSetting& setting, bool driverRuns);

	class HIDPermit
	{
		HIDPermit() = default;
		friend Selection Select(Platform, const BuildOptions&, bool, const EffectiveSetting&, bool);
	};
	struct Selection
	{
		BackEndKind              kind    = BackEndKind::None;
		NoneReason               reason  = NoneReason::Disabled;
		std::optional<HIDPermit> permit;
		bool                     warning = false;
	};

	enum class WarningForm { Nothing, LineOnly, DialogAndLine };
	enum class WarningCause { Open, Timer };
	WarningForm WarningFormFor(Platform platform, const BuildOptions& build, const EffectiveSetting& setting, WarningCause cause);

	//! Pure part of the HID open rule: false only on Windows with the driver running and no permit
	bool HIDOpenAllowed(Platform platform, bool driverRuns, const HIDPermit* permit);

	enum class OpenOutcome { Open, HIDOpenFailed, NavlibOpenFailed };
	QString StatusText(const Selection& selection, OpenOutcome outcome, long errorCode);
	QString DoubleInputLine(Platform platform);   // the warning line
	QString DoubleInputDialogText(Platform platform);
}
```

- `Select` rows: the tables of "Back-end selection". `MacDriverClientThenHID` is the macOS Auto result.
- `WarningFormFor`: Direct HID on Windows or macOS: `Open` gives `DialogAndLine`, `Timer` gives `LineOnly`. Auto on Windows with no Navlib: `LineOnly` for both causes. Each other case: `Nothing`.
- Status texts (through `QCoreApplication::translate("cc3DMouse", …)`):
  - Navlib open: `Active: 3Dconnexion driver (Navlib)`. HID open: `Active: Direct HID`.
  - HID open with the warning: `Active: Direct HID. The 3Dconnexion driver also runs: each move can arrive twice`.
  - macOS driver client: `Active: 3Dconnexion driver`. Old 3DxWare: `Active: 3Dconnexion driver (3DxWare)`.
  - `Disabled`: `Inactive: disabled`. `DriverNotRunning`: `Inactive: the 3Dconnexion driver does not run`.
  - `HIDOpenFailed`: `Inactive: no 3D mouse found (HID)`. `NavlibOpenFailed`: `Inactive: no Navlib connection (error %1)`.
- Dialog text, Windows:
  - First sentence when "the view moves": `The 3Dconnexion driver also sends input.` When "the view does not move": `The 3Dconnexion driver also runs.`
  - Then: `Each move can arrive twice.` Then: `Stop the 3Dconnexion service, or pick "Auto" in the 3D mouse menu.`
- Dialog text, macOS: `The 3Dconnexion driver helper can hold the device. The cap can then move nothing.` Then: `Quit 3DConnexionHelper, or pick "Auto" in the 3D mouse menu.`
- `DoubleInputLine`: `[3D Mouse]` plus the first two sentences of the dialog text. macOS keeps today's line (`Mouse3DInput_hid.cpp:304`–`:306`).

- [ ] **Step 1: Write the failing tests** in `Test3DMouseSelection`:
  - `windowsSelection_data/…`: 12 rows: setting × driver runs × Navlib built. Each saved value goes through a test store and `ReadEffectiveSetting`. The two rows "Driver, Navlib not built" give the result of Auto.
  - `disabledGivesNone`: each of the 12 rows with `enabled == false` gives `None` with `Disabled`.
  - `permitOnlyForDirectHIDAndAutoWithoutNavlib`, `warningOnlyForHIDWithDriver`, `autoWithNavlibAndNoDriverHasNoPermit`, `noneWithEnableOnHoldsReason`.
  - `macSelection_data/…`: 6 rows. Auto gives `MacDriverClientThenHID` in both. Driver gives `MacDriverClient` in both. DirectHID gives `HID`; the warning only with the driver.
  - `linuxSelection`: `HID`, no warning, for both values of "driver runs".
  - `old3DxWareSelection`: `Old3DxWare`.
  - `warningForm_data/…`: the rows above, and Linux gives `Nothing`.
  - `hidOpenAllowed_data/…`: Windows, driver, no permit: false. With a permit: true. No driver: true. macOS and Linux: true.
  - `statusTextNamesBackEndOrReason_data/…`: each text above. The Navlib text holds `Navlib`. The HID texts hold `HID`.
- [ ] **Step 2: Run** `ctest --preset win-release -R Test3DMouseSelection --output-on-failure`. Expected: the build fails on the missing names.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `ctest --preset win-release -R "Test3DMouse|Check3DMouseSources" --output-on-failure`. Expected: all pass.
- [ ] **Step 5: Commit** `feat: 3D mouse back-end selection with a HID permit (#53)` with the changed paths.

### Task 6: Supervisor: slot, reconcile function, timer, menu and dialog request

**Tier:** Opus.

**Spec sections:** "Back-end selection" (slot, reconcile, failed opens, re-entry, timer), "Back-end setting and menu" (menu, status item, "Enable"), "Direct HID dialog", "Tests" (Reconcile list).

**Files:**
- Create: `libs/CCAppCommon/devices/3dConnexion/cc3DMouseBackEnd.h`
- Create: `libs/CCAppCommon/devices/3dConnexion/cc3DMouseSupervisor.h`, `.cpp`
- Create: `libs/CCAppCommon/test/Fake3DMouse.h`
- Modify: `libs/CCAppCommon/devices/3dConnexion/CMakeLists.txt`, `libs/CCAppCommon/test/CMakeLists.txt`
- Test: `libs/CCAppCommon/test/Test3DMouseSupervisor.cpp`

**Interfaces:**
- Consumes: Tasks 4 and 5.
- Produces:

```cpp
namespace cc3DMouse { struct DriverState { bool runs = false; quint64 processId = 0; }; }

//! One open back end. Its destructor closes it.
class cc3DMouseBackEnd : public QObject
{
  public:
	virtual cc3DMouse::BackEndKind kind() const = 0;
	//! Runs the motion end, then closes. A second call does nothing.
	virtual void close() = 0;
	//! One supervisor timer run (the motion test of a Navlib session)
	virtual void supervise() {}
};
struct cc3DMouseOpenResult { std::unique_ptr<cc3DMouseBackEnd> backEnd; long errorCode = 0; };
class cc3DMouseBackEndFactory
{
  public:
	virtual ~cc3DMouseBackEndFactory() = default;
	//! selection.kind is not None. An empty backEnd is a failed open.
	virtual cc3DMouseOpenResult open(const cc3DMouse::Selection& selection) = 0;
};

class cc3DMouseSupervisor : public QObject
{
	Q_OBJECT
  public:
	struct Config
	{
		cc3DMouse::Platform                      platform;
		cc3DMouse::BuildOptions                  build;
		QSettings*                               store   = nullptr; // not owned
		cc3DMouseBackEndFactory*                 factory = nullptr; // not owned
		std::function<cc3DMouse::DriverState()>  driverProbe;
		std::function<void(const QString& text)> presenter;         // shows the Direct HID dialog
		std::function<int()>                     callbackDepth;     // navlib callback depth
		int                                      timerPeriod_ms    = 2000;
		int                                      maxRetryDelay_ms  = 32000;
		bool                                     runTimer          = true; // tests pass false and call tick()
	};
	cc3DMouseSupervisor(const Config& config, QObject* parent);
	~cc3DMouseSupervisor() override;

	QMenu*                 menu() const;
	QAction*               enableAction() const;
	QAction*               settingAction(cc3DMouse::Setting setting) const; // nullptr when not offered
	QAction*               statusAction() const;
	cc3DMouse::BackEndKind openKind() const;

  public Q_SLOTS:
	void start();           // the first reconcile run
	void tick();            // one supervisor timer run
	void mainWindowReady(); // lets a waiting dialog request go
};
```

- The slot is one `std::unique_ptr<cc3DMouseBackEnd>`. One private `replace` function closes and deletes the held back end before it calls the factory.
- One private `reconcile(cc3DMouse::WarningCause)` is the only caller of `replace`.
- The constructor reads the store one time. The handler of a radio item calls `WriteSetting`, then `ReadEffectiveSetting`, then `reconcile`.
- Menu order: "Enable", separator, the radio items of `OfferedSettings`, separator, the status item (disabled).
  - Item texts through `tr`: `Enable`, `Auto`, `3Dconnexion driver`, `Direct HID`. Menu title `3D mouse`, icon `:/CC/images/im3DxLogo.png`.
- The timer runs only on `Platform::Windows`.
- Navlib retry: after failure n, the next try is `min(2^(n-1), 16)` timer runs later.
- A dialog request is one queued call of the presenter. Before `mainWindowReady()` the request waits.
- At `callbackDepth() > 0` a back-end change does not run. `reconcile` posts one queued call of itself and returns.

- [ ] **Step 1: Write `Fake3DMouse.h`:** `FakeBackEnd` (records `close`, counts open instances), `FakeFactory` (records `open` calls in order; a script of results), `FakeProbe`, `FakePresenter` (records calls; no dialog), `LogCapture` (sink of `cc3DMouseLog`).
- [ ] **Step 2: Write the failing tests** in `Test3DMouseSupervisor`, one per line of the spec list "Reconcile, with a fake factory":
  - `switchClosesOldBeforeOpenNew_data/…` (each pair of HID, Navlib, None), `neverMoreThanOneOpen`.
  - `warningFlagChangeOpensNothing`: one warning line, zero presenter calls, zero factory calls.
  - `tenTicksWithSameInputsLogOnce`.
  - `failedHIDOpenIsNotRetriedByTimer`, `pickOfSameItemRetriesHID`.
  - `failedNavlibOpenIsRetriedWithGrowingDelay`: tries at tick 1, 3, 7, 15, 31, 47. One failure line.
  - `navlibOpenAtThirdTry`: result Navlib; zero HID opens.
  - `failedNavlibOpenLeavesSlotEmpty_data/…`: Auto and Driver.
  - `navlibErrorCodeChangeLogsOneMoreLine`, `navlibSuccessAfterFailureLogsOneLine`.
  - `driverProcessIdChangeReopensSession`.
  - `callDuringRunRepeatsOnce`, `callAtCallbackDepthOneIsQueued`.
  - `noErrorLevelLine`: `LogCapture` holds only `Print` and `Warning` in each test (check in `cleanup()`).
  - `directHIDWithDriverAsksPresenterOnceAfterOpen`, `autoWithoutNavlibAsksPresenterNever`.
  - `reconcileReturnsBeforePresenterRuns`, `startRequestWaitsForMainWindowReady`.
  - `driverStartWhileHIDOpenWritesLineOnly`: `Timer` cause; zero presenter calls.
  - `noneLeavesEnableChecked`, `driverStartOpensNavlibWithNoUserAction`.
  - `manualEnableWithFailedOpenWarnsOnce`: one warning line, the status text, zero presenter calls.
  - `pickStoresTextAndNewSupervisorReadsIt`, `twoStoresKeepTwoValues`.
  - `enableOffKeepsRadioItemsActive`: a pick with "Enable" off is saved and opens nothing.
  - `menuShowsOnlyOfferedItems_data/…`: each row of `OfferedSettings`; one item is checked.
  - `statusItemFollowsResult`: the status text equals `StatusText` after each change.
  - `switchDuringMotionClosesOnce`: `FakeBackEnd::close` runs one time.
  - `queuedSignalOfClosedBackEndMovesNothing`: a signal that the fake back end queued does not reach its receiver after the switch.
  - `libraryMissingKeepsInactive` (Review Focus 1): the factory fails with error code -1 at each try. Zero HID opens; one failure line; the status text holds `error -1`.
- [ ] **Step 3: Run** `ctest --preset win-release -R Test3DMouseSupervisor --output-on-failure`. Expected: the build fails on the missing names.
- [ ] **Step 4: Implement.**
- [ ] **Step 5: Run** `ctest --preset win-release -R "Test3DMouse|Check3DMouseSources" --output-on-failure`. Expected: all pass.
- [ ] **Step 6: Commit** `feat: 3D mouse supervisor with one back-end slot and a reconcile function (#53)` with the changed paths.

### Task 7: Session core 1: guard, session life, target, frame pipeline, commit

**Tier:** Opus.

**Spec sections:** "Session life", "Threading and the callback guard", "Target view", "Camera mapping", "Projection", "Frame pipeline", "Locked rotation axis and bubble view", "Redraw and LOD" (commit line), "Tests" (Session core list, Constants).

**Files:**
- Create: `libs/CCAppCommon/devices/3dConnexion/ccNavTypes.h`, `ccNavPort.h`, `cc3DMouseView.h`
- Create: `libs/CCAppCommon/devices/3dConnexion/ccNavSessionCore.h`, `.cpp`
- Create: `libs/CCAppCommon/test/FakeNav.h`
- Modify: `libs/CCAppCommon/devices/3dConnexion/CMakeLists.txt`, `libs/CCAppCommon/test/CMakeLists.txt`
- Test: `libs/CCAppCommon/test/TestNavSessionFrame.cpp`

**Interfaces:**
- Consumes: `ccCameraPose` (Task 1); `ccViewVolume`, `ccGLUtils::ViewMatToLockedAngles` (Task 2).
- Produces:

```cpp
namespace ccNav
{
	enum class Property { CoordinateSystem, ViewsFront, Motion, Transaction,
	                      ViewAffine, ViewExtents, ViewFov, ViewFrustum, ViewPerspective, ViewRotatable, ViewFocusDistance,
	                      ModelExtents, SelectionExtents, SelectionEmpty, PivotPosition, PivotVisible,
	                      HitLookFrom, HitDirection, HitAperture, HitLookAt, HitSelectionOnly, PointerPosition };
	enum class Result { Ok, InvalidOperation, NoDataAvailable, InvalidArgument, Failed };
	struct Point { CCVector3d p; };
	struct Vector { CCVector3d v; };
	struct Box { CCVector3d min; CCVector3d max; };
	struct Frustum { double left, right, bottom, top, zNear, zFar; };
	using Value = std::variant<std::monostate, bool, long, double, Point, Vector, Box, Frustum, ccGLMatrixd>;
	const ccGLMatrixd& CoordinateSystem(); // {1,0,0,0, 0,0,-1,0, 0,1,0,0, 0,0,0,1}
	const ccGLMatrixd& ViewsFront();       // its inverse
}

class ccNavPort
{
  public:
	virtual ~ccNavPort() = default;
	virtual long create(const QString& applicationName, quint64 cookie) = 0; // 0 = success
	virtual void close() = 0;
	virtual long write(ccNav::Property property, const ccNav::Value& value) = 0;
};

//! The view calls that the session core uses. One object lives for one call.
class cc3DMouseView
{
  public:
	virtual ~cc3DMouseView() = default;
	virtual int                         uniqueID() const = 0;
	virtual bool                        usable() const = 0; // widget visible and enabled
	virtual const ccViewportParameters& viewportParameters() const = 0;
	virtual bool                        viewVolume(ccViewVolume& volume) = 0;
	virtual double                      heightOverWidth() const = 0;
	virtual double                      scaleX() const = 0;
	virtual double                      scaleY() const = 0;
	virtual bool                        bubbleViewMode() const = 0;
	virtual bool                        rotationAxisLocked() const = 0;
	virtual CCVector3d                  lockedRotationAxis() const = 0;
	virtual ccBBox                      visibleObjectsBox() const = 0;
	virtual bool hitTest(const CCVector3d& origin, const CCVector3d& direction, double aperture, const ccBBox* selectionBox, CCVector3d& hit) = 0;
	virtual bool cursorOnNearPlane(CCVector3d& P) = 0;
	virtual void setPivotPoint(const CCVector3d& P) = 0; // setPivotPoint(P, false, false)
	virtual void setBaseViewMat(const ccGLMatrixd& mat) = 0;
	virtual void setLockedRotationAngles(double vertAngle_rad, double orthoAngle_rad) = 0;
	virtual void setCameraPos(const CCVector3d& C) = 0;
	virtual void setFocalDistance(double f) = 0;
	virtual void setFov(float fov_deg) = 0;
	virtual void beginMotion() = 0;      // start helper
	virtual void markMotionFrame() = 0;  // set3DMouseActive(true), redraw(false, true)
	virtual void endMotion() = 0;        // release helper
	virtual void showPivotSymbol(bool state) = 0;
	virtual void redraw() = 0;
};

class ccNavSessionCore : public QObject
{
	Q_OBJECT
  public:
	using ViewHandle = std::unique_ptr<cc3DMouseView>;
	struct Config
	{
		QString                               applicationName;
		ccNavPort*                            port = nullptr; // not owned
		std::function<ViewHandle()>           activeView;     // empty handle: no view
		std::function<ViewHandle(int viewID)> viewFinder;     // empty handle: closed view
		std::function<bool()>                 applicationActive;
		std::function<bool()>                 modalWidgetActive;
		std::function<ccBBox(int viewID)>     selectionBox;   // invalid box: no selection
	};
	ccNavSessionCore(const Config& config, QObject* parent);
	~ccNavSessionCore() override;

	long    open();   // live before port->create; 0 = success
	void    close();  // motion end, live state off, port->close
	bool    isOpen() const;
	quint64 cookie() const; // a new value for each open

	//! The guard. The adapter entry calls only these two functions.
	static ccNav::Result Get(quint64 cookie, ccNav::Property property, ccNav::Value& value);
	static ccNav::Result Set(quint64 cookie, ccNav::Property property, const ccNav::Value& value);
	static int           CallbackDepth();

  public Q_SLOTS:
	void onExternalCameraChange(int viewID); // a camera signal of a view
	void onViewAboutToClose(int viewID);
	void checkTarget();                      // one resolver run with no driver call
};
```

- A target is valid when: `applicationActive()`, not `modalWidgetActive()`, the handle is not empty, and `usable()`.
- The session has no member of a view pointer type. It keeps view IDs.
- The port is used only in `open`, `close` and one queued slot that sends the waiting writes. Accessor code reaches no port call.
- `ViewAffine` set: a matrix that `ccCameraPose::IsRigid` refuses gives `InvalidArgument`. The record does not change.
- `ViewExtents` set: `max.x <= min.x` or a value that is not finite gives `InvalidArgument`. `ViewFov` set: outside `(0, pi)` gives `InvalidArgument`.
- `viewVolume()` false: `ViewFrustum`, `ViewFov`, `ViewExtents` get `NoDataAvailable`.
- Commit order: the six steps of "Frame pipeline". The own-write mark is set for the time of the view writes.
- `Motion` and `PivotPosition` in this task: `Motion` stores the flag and returns `Ok`. Task 8 adds the motion record and the pivot rules.

- [ ] **Step 1: Write `FakeNav.h`:** `FakePort` (records each call with the callback depth; a script for `create`; an option to call `Get` inside `create`), `FakeView` (holds `ccViewportParameters`; records each call in order; its setters follow `ccGLWindowInterface.cpp:1401`–`:1466` for the focal distance), `FakeViews` (active view, finder, application state, modal state).
- [ ] **Step 2: Write the failing tests** in `TestNavSessionFrame`:
  - `coordinateSystemEqualsDocumentedMatrix`: the 16 values above; they equal the rotation of `ccGLUtils::GenerateViewMat(CC_FRONT_VIEW)`. If the two differ, stop and tell the controller.
  - `coordinateSystemTimesViewsFrontIsIdentity`.
  - `guardRefusesOtherThread`: a call from a `QThread` returns `Failed`; the fake view records no call.
  - `guardRefusesClosedSessionCookie`, `exceptionBecomesErrorCode`.
  - `callbackInsideCreateGetsCoordinateSystem`, `failedCreateLeavesNoLiveSession`.
  - `cameraAccessorsRefuseInvalidTarget_data/…`: no view, modal widget, inactive application, view not usable: `InvalidOperation`.
  - `motionAndTransactionAlwaysSucceed_data/…`: the same rows: `Ok`.
  - `transactionAppliesAtZero`, `affineWithoutTransactionAppliesAtOnce`, `readAfterWriteGivesWrittenValue`, `newTransactionStartsEmpty`.
  - `viewAffineLayout`: the get value equals `ccCameraPose::CameraToWorld` of the fake view; orthographic: the translation is `ReportedOrthoEye(...).eye`.
  - `orthoExtentsGiveFocalDistance_data/…`: object-centered and viewer-centered; half width 5, `fov_deg` 30.
  - `orthoPivotWriteKeepsFocalDistance`.
  - `extentsZComeFromReportedEye`: `min.z == -farDepth`, `max.z == farDepth`.
  - `frustumAndFovFromViewVolume`, `fovSetCallsSetFovWithFovDeg`, `focusDistanceNoDataInViewerCenteredMode`.
  - `frameAfterTargetChangeIsDropped`, `frameAfterExternalCameraSignalIsDropped`: one queued `Motion = false` write each.
  - `ownWriteSignalIsNotExternal`, `twoFramesInSequenceBothApply`.
  - `commitSetsMotionFrameMark`, `commitOrderIsFixed`: the fake view records pivot, rotation, camera, focal, fov, mark.
  - `lockedAxisUsesLockedAngles`, `bubbleViewAppliesRotationOnly`.
  - `noPortCallDuringAccessor`: each port call has depth 0.
  - `sessionOpenChangesNoCameraValue`.
  - `frameWithValueNotFiniteIsRefused_data/…` (Review Focus 2): NaN in `ViewAffine`, a scale matrix, infinite extents. The view records no write.
  - `zeroSizeViewGivesNoData` (Review Focus 3).
- [ ] **Step 3: Run** `ctest --preset win-release -R TestNavSessionFrame --output-on-failure`. Expected: the build fails on the missing names.
- [ ] **Step 4: Implement.**
- [ ] **Step 5: Run** `ctest --preset win-release -R "TestNav|Test3DMouse|Check3DMouseSources" --output-on-failure`. Expected: all pass.
- [ ] **Step 6: Commit** `feat: Navlib session core with a guard, a frame record and one commit (#53)` with the changed paths.

### Task 8: Session core 2: motion state, pivot, model, selection, hit, pointer

**Tier:** Opus.

**Spec sections:** "Motion state", "Pivot", "Model and selection", "Hit test" (accessor part), "Pointer", "Redraw and LOD", "Tests" (Session core list, second half).

**Files:**
- Modify: `libs/CCAppCommon/devices/3dConnexion/ccNavSessionCore.h`, `.cpp`
- Modify: `libs/CCAppCommon/test/FakeNav.h`, `libs/CCAppCommon/test/CMakeLists.txt`
- Test: `libs/CCAppCommon/test/TestNavSessionMotion.cpp`

**Interfaces:**
- Consumes: Task 7.
- Produces: no new public name. `close()`, `checkTarget()` and `onViewAboutToClose()` now run the end function.
- One private start function and one private end function are the only code that changes the motion record.
- The end function acts on the view ID of the record, through `viewFinder`. It writes the saved pivot back with `ccCameraPose::CameraCenterForPivot`, then calls `endMotion()`.
- An end that the driver did not ask for posts one queued `Motion = false` write.
- A target change clears the kept driver pivot, after the motion end.
- No code path writes `PivotPosition` or a user pivot to the port.

- [ ] **Step 1: Write the failing tests** in `TestNavSessionMotion`:
  - `motionStartWritesKeptDriverPivot`: the eye and the rotation of the fake view stay inside 1e-9.
  - `motionEndGivesBackSavedPivot_data/…`: auto-pick on and off.
  - `pivotWriteOutsideMotionKeepsViewPivot`, `pivotGetGivesKeptPivotOrViewPivot`.
  - `pivotVisibleOutsideMotionCallsNoView`, `motionStartShowsKeptSymbol`.
  - `modalWidgetDuringMotionEndsItOnce`, `inactiveApplicationDuringMotionEndsItOnce`.
  - `targetChangeDuringMotion`: the old view gets `endMotion` and its saved pivot; the new view gets no call.
  - `motionFalseWithoutValidTarget`: the same result as with a valid target.
  - `frameAfterForcedEndStartsMotionAgain`, `timerRunWithoutValidTargetEndsMotion`.
  - `closedViewDuringMotion`: error codes, no crash, an empty record after it.
  - `closeDuringMotionEndsItOnce`.
  - `noPivotWriteToPort`: `FakePort` holds no `PivotPosition` write in each test (check in `cleanup()`).
  - `modelExtentsOfVisibleBox`, `modelExtentsOfEmptySceneIsNoData` (Review Focus 5).
  - `selectionExtentsAndEmpty`: an invalid selection box gives `SelectionEmpty == true` and `NoDataAvailable`.
  - `hitLookAtUsesStoredRay`: the fake view gets the stored origin, direction and aperture; `HitSelectionOnly` passes the selection box.
  - `hitLookAtNoData`, `hitOnEmptySceneIsNoData` (Review Focus 5), `pointerOutsideViewIsNoData`.
- [ ] **Step 2: Run** `ctest --preset win-release -R TestNavSessionMotion --output-on-failure`. Expected: the new tests fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `ctest --preset win-release -R "TestNav|Test3DMouse|Check3DMouseSources" --output-on-failure`. Expected: all pass.
- [ ] **Step 5: Commit** `feat: motion state, pivot and hit accessors of the Navlib session core (#53)` with the changed paths.

### Task 9: Build option, Navlib adapter, product port, SDK credit

**Tier:** Opus.

**Spec sections:** "Build integration", "SDK license and the public contribution", "Code homes" (adapter), "Projection" (two types), "Tests" (Automatic, with the SDK headers).

**Files:**
- Modify: `libs/CCAppCommon/devices/3dConnexion/CMakeLists.txt`, `libs/CCAppCommon/include/CMakeLists.txt`, `libs/CCAppCommon/src/CMakeLists.txt`
- Create: `libs/CCAppCommon/devices/3dConnexion/ccNavlibFunctions.h`, `ccNavlibRealFunctions.cpp`, `ccNavlibValue.h`, `ccNavlibValue.cpp`, `ccNavlibPort.h`, `ccNavlibPort.cpp`
- Create: `libs/CCAppCommon/include/cc3DMouseCredit.h`, `libs/CCAppCommon/src/cc3DMouseCredit.cpp`
- Modify: `BUILD.md` (Windows table, `:102`–`:106`), `libs/CCAppCommon/test/CMakeLists.txt`
- Test: `libs/CCAppCommon/test/TestNavlibAdapter.cpp`, `libs/CCAppCommon/test/Test3DMouseCredit.cpp`

**Interfaces:**
- Consumes: `ccNav` types, `ccNavPort`, `ccNavSessionCore::Get`, `Set` (Task 7).
- CMake:
  - `option( OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB "Build with the 3Dconnexion Navlib (3D mouse support)" OFF )` inside `if( WIN32 )`.
  - On with `OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI` off: `message( FATAL_ERROR … )`. On with `OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE` on: `message( FATAL_ERROR … )`.
  - `find_package( TDxWare_SDK 4.0 CONFIG )`. Not found: `message( FATAL_ERROR … )` with the name `TDxWare_SDK_DIR`.
  - `target_include_directories( CCAppCommon PRIVATE ${TDxWare_INCLUDE_DIRS} )`, `target_link_libraries( CCAppCommon PRIVATE ${TDxWare_LIBRARIES} )`. No link to the target `3DxWare::Navlib`.
  - `target_compile_definitions( CCAppCommon PRIVATE CC_3DMOUSE_NAVLIB )`. Only `ccNavlib*` sources are inside the branch.
  - No DLL is installed.
- Produces:

```cpp
// ccNavlibFunctions.h (SDK types)
struct ccNavlibFunctions
{
	long (*create)(navlib::nlHandle_t*, const char*, const navlib::accessor_t[], size_t, const navlib::nlCreateOptions_t*);
	long (*close)(navlib::nlHandle_t);
	long (*read)(navlib::nlHandle_t, navlib::property_t, navlib::value_t*);
	long (*write)(navlib::nlHandle_t, navlib::property_t, const navlib::value_t*);
	navlib::propertyType_t (*getType)(navlib::property_t);
	bool (*libraryPresent)(); // TDxNavLib.dll loads
};
const ccNavlibFunctions& ccNavlibRealFunctions(); // the only code that names NlCreate, NlClose, NlReadValue, NlWriteValue, NlGetType

// ccNavlibValue.h (SDK types)
const char*                    ccNavlibPropertyName(ccNav::Property property);
std::optional<ccNav::Property> ccNavlibPropertyFromName(const char* name);
bool                           ccNavlibToCore(const navlib::value_t& in, ccNav::Property property, ccNav::Value& out);
void                           ccNavlibFromCore(const ccNav::Value& in, navlib::propertyType_t wireType, navlib::value_t& out);
long                           ccNavlibResultCode(ccNav::Result result);

// ccNavlibPort.h (SDK types)
class ccNavlibPort : public ccNavPort
{
  public:
	static constexpr long LibraryMissing = -1;
	explicit ccNavlibPort(const ccNavlibFunctions& functions);
	//! The accessor table. Each entry points to the one adapter entry pair.
	static std::vector<navlib::accessor_t> AccessorTable(quint64 cookie);
	long create(const QString& applicationName, quint64 cookie) override;
	void close() override;
	long write(ccNav::Property property, const ccNav::Value& value) override;
};

// cc3DMouseCredit.h (always built)
CCAPPCOMMON_LIB_API QString cc3DMouseSdkCredit(); // the credit text with CC_3DMOUSE_NAVLIB, else an empty text
```

- `create` returns `LibraryMissing` with no `create` call when `libraryPresent()` is false.
- `create` passes `bMultiThreaded = false` and `options = none` (SDK `navlib_types.h:1951`–`:1999`).
- The port asks `getType` for `view.fov`, `view.focusDistance` and `hit.aperture` at construction. It converts with that type.
- Matrix layout: the 16 values of `ccGLMatrixd::data()` go to the matrix value in the same order.
- The table has no entry for `events.keyPress`, `events.keyRelease` and `pivot.user`.
- The adapter test compiles `ccNavlibValue.cpp` and `ccNavlibPort.cpp` with `${TDxWare_INCLUDE_DIRS}`. It does not compile `ccNavlibRealFunctions.cpp`.
- `BUILD.md` row: `| OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB | OFF | 3D mouse support through the 3Dconnexion Navlib (set TDxWare_SDK_DIR to your own 3DxWare SDK 4 folder). Needs OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI. Excludes OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE.`

- [ ] **Step 1: Configure the test tree with the option.** Run `cmake --preset win-release -DOPTION_SUPPORT_3DMOUSE_WITH_HIDAPI=ON -DOPTION_SUPPORT_3DMOUSE_WITH_NAVLIB=ON -DTDxWare_SDK_DIR=M:/3DxWare_SDK_v4-0-6_r22071`. Expected now: a warning for the unused variables. After Step 4: configure passes.
  - Believed: the tree builds hidapi from the submodule `extern/hidapi`. If configure fails on hidapi, stop and tell the controller.
- [ ] **Step 2: Write the failing tests:**
  - `TestNavlibAdapter::tableHoldsEachPropertyOfTheDesign`: 22 names; each `ccNav::Property` has one entry.
  - `tableHasNoKeyEventAndNoUserPivot`.
  - `eachEntryPointsToTheAdapterEntry`: all `fnGet` values are equal; all `fnSet` values are equal or null for a read-only property.
  - `accessAgreesWithSdkTable`: a property with no write access in the SDK table (`navlib.h:542`–`:603`) has no `fnSet`.
  - `valueRoundTrip_data/…`: bool, long, double, point, vector, box, frustum, matrix.
  - `matrixKeepsOrder`: values 0 to 15 stay at index 0 to 15.
  - `twoTypePropertiesFollowGetType_data/…`: `float_type` and `double_type` for the three properties.
  - `createGetsApplicationNameAndOptions`: `"CloudCompare3DAccel"`, `bMultiThreaded == false`.
  - `libraryMissingSkipsCreate` (Review Focus 1): result `LibraryMissing`; zero `create` calls.
  - `resultCodes`: `Ok` gives 0; each other result gives a value that is not 0.
  - `Test3DMouseCredit::creditTextWithOption`: the exact text of "Global Constraints" when the option is on; empty when it is off.
- [ ] **Step 3: Run** `ctest --preset win-release -R "TestNavlibAdapter|Test3DMouseCredit" --output-on-failure`. Expected: the build fails on the missing names.
- [ ] **Step 4: Implement** the option, the adapter, the credit function and the `BUILD.md` row.
- [ ] **Step 5: Run** `cmake --build --preset win-release --target CCAppCommon`, then `ctest --preset win-release -R "TestNav|Test3DMouse|Check3DMouseSources" --output-on-failure`. Expected: all pass.
  - Report each linker warning of `TDxNavLib.lib` (the SDK sample ignores warning 4099).
- [ ] **Step 6: Commit** `feat: Navlib build option, adapter and SDK credit text (#53)` with the changed paths.

### Task 10: HID open rule, driver probe, manager on the supervisor, CloudCompare

**Tier:** Opus.

**Spec sections:** "Back-end selection" (HID open rule, "Driver runs"), "ccViewer" (data that each application gives), "Redraw and LOD" (helpers), "Direct HID dialog" (presenter, ready event).

**Files:**
- Create: `libs/CCAppCommon/devices/3dConnexion/cc3DMouseDriverProbe.h`, `.cpp`, `cc3DMouseViewHelpers.h`, `.cpp`
- Modify: `cc3DMouseManager.h`, `cc3DMouseManager.cpp`, `Mouse3DInput.h`, `Mouse3DInput.cpp`, `Mouse3DInput_hid.h`, `Mouse3DInput_hid.cpp`, `CMakeLists.txt` (same folder)
- Modify: `qCC/mainwindow.h`, `qCC/mainwindow.cpp` (`:452`–`:459`), `qCC/main.cpp` (`:253`–`:256`)
- Modify: `libs/CCAppCommon/test/Check3DMouseSources.cmake`, `libs/CCAppCommon/test/CMakeLists.txt`
- Test: `libs/CCAppCommon/test/Test3DMouseDriverProbe.cpp`

**Interfaces:**
- Consumes: Tasks 4, 5, 6; `ccNavSessionCore::CallbackDepth` (Task 7).
- Produces:

```cpp
// cc3DMouseDriverProbe.h (core)
cc3DMouse::DriverState cc3DMouseFindProcess(const QString& executableName); // Windows; the compare ignores letter case
cc3DMouse::DriverState cc3DMouseDriverProbe(); // Windows: "3DxService.exe". macOS: today's helper test. Linux: not running.

// cc3DMouseViewHelpers.h (core)
void cc3DMouseBeginMotion(ccGLWindowInterface* win); // setLODEnabled(true), set3DMouseActive(true)
void cc3DMouseEndMotion(ccGLWindowInterface* win);   // the steps of cc3DMouseManager.cpp:338-359

// Mouse3DInput.h: the only form of connect
bool connect(QWidget* mainWidget, const QString& appName, const cc3DMouse::Selection& selection);
// Mouse3DInput_hid.h
bool openDevice(const cc3DMouse::HIDPermit* permit);

// cc3DMouseManager.h
struct cc3DMouseAppConfig
{
	ccMainAppInterface*                           app = nullptr;
	QString                                       hidName;    // "CloudCompare" or "ccViewer"
	QString                                       navlibName; // "CloudCompare3DAccel" or "ccViewer3DAccel"
	std::function<ccGLWindowInterface*(int viewID)> viewFinder;
};
class CCAPPCOMMON_LIB_API cc3DMouseManager : public QObject
{
  public:
	cc3DMouseManager(const cc3DMouseAppConfig& config, QObject* parent);
	~cc3DMouseManager() override;
	QMenu* menu();
	void   mainWindowReady();
};
```

- `openDevice` on Windows: `HIDOpenAllowed(Platform::Windows, cc3DMouseDriverProbe().runs, permit)` false returns false before `hid_enumerate`, with one print line.
- `connect` opens what `selection.kind` names: `HID`, `MacDriverClient`, `MacDriverClientThenHID` or `Old3DxWare`.
  - macOS `MacDriverClientThenHID`: the client is deleted before HID opens (`Mouse3DInput.cpp:150`–`:151`).
  - The macOS helper test moves to `cc3DMouseDriverProbe` (`Mouse3DInput_hid.cpp:103`–`:108`).
- The manager owns one `cc3DMouseSupervisor`, one `QSettings` and one private factory.
  - Factory: a `cc3DMouseBackEnd` that owns one `Mouse3DInput`. It connects the six signals to the handlers of the manager (`cc3DMouseManager.cpp:72`–`:77`).
  - `BackEndKind::Navlib` gives a failed open with error code -2 in this task. Task 11 replaces it.
  - Presenter: `QMessageBox::warning(app->getMainWindow(), tr("3D mouse"), text)`.
  - `callbackDepth`: `ccNavSessionCore::CallbackDepth`.
  - Build options: from `CC_3DMOUSE_HID`, `CC_3DMOUSE_NAVLIB` and the old 3DxWare branch.
- `enableDevice`, `releaseDevice`, `m_actionEnable` and the `ccLog::Error` line (`:84`–`:87`) go. The six handlers stay.
- `Mouse3DInput::Apply` calls `cc3DMouseBeginMotion` at `:573`–`:574`. `on3DMouseReleased` calls `cc3DMouseEndMotion`.
- `MainWindow::setupInputDevices` gives the config. The finder searches `MainWindow::GetGLWindows` (`qCC/mainwindow.h:97`) for the ID.
- `MainWindow` gets `void on3DMouseMainWindowReady()`. `qCC/main.cpp` calls it after the splash screen closes.
- `Check3DMouseSources.cmake` now also reads `cc3DMouseManager.cpp`.

- [ ] **Step 1: Write the failing tests** in `Test3DMouseDriverProbe`:
  - `findsOwnProcess`: the file name of `QCoreApplication::applicationFilePath()` gives `runs == true` and `processId == QCoreApplication::applicationPid()`.
  - `findsOwnProcessInOtherLetterCase`: the upper-case name gives the same result.
  - `unknownNameDoesNotRun`: `"cc-no-such-process-53.exe"` gives `runs == false`.
- [ ] **Step 2: Run** `ctest --preset win-release -R Test3DMouseDriverProbe --output-on-failure`. Expected: the build fails (no header).
- [ ] **Step 3: Implement** the probe and the helpers. Then change `Mouse3DInput`, `HIDWorker` and the manager. Then change `MainWindow` and `main.cpp`.
- [ ] **Step 4: Run** `cmake --build --preset win-release --target CCAppCommon CloudCompare`. Expected: no error.
  - The old 3DxWare branch and the macOS branch do not compile on this computer. Read them again by eye and say so in the report.
- [ ] **Step 5: Run** `ctest --preset win-release -R "TestNav|Test3DMouse|Check3DMouseSources" --output-on-failure`. Expected: all pass.
- [ ] **Step 6: Commit** `feat: 3D mouse manager on the supervisor, with a permit for each HID open (#53)` with the changed paths.

### Task 11: Navlib back end in the product, and the About credit

**Tier:** Opus.

**Spec sections:** "Session life", "Target view" (view finder), "Frame pipeline" (camera signals), "Model and selection", "SDK license and the public contribution" (About).

**Files:**
- Create: `libs/CCAppCommon/devices/3dConnexion/cc3DMouseGLView.h`, `.cpp` (core)
- Create: `libs/CCAppCommon/devices/3dConnexion/ccNavlibBackEnd.h`, `.cpp` (option branch)
- Modify: `cc3DMouseViewHelpers.h`, `.cpp`, `cc3DMouseManager.cpp`, `CMakeLists.txt` (same folder)
- Modify: `qCC/ccAboutDialog.cpp` (`:34`–`:49`), `libs/CCAppCommon/test/CMakeLists.txt`
- Test: `libs/CCAppCommon/test/Test3DMouseGLView.cpp`

**Interfaces:**
- Consumes: Tasks 3, 7, 8, 9, 10.
- Produces:

```cpp
// cc3DMouseGLView.h: the view interface over one window, for one call
class cc3DMouseGLView : public cc3DMouseView { public: explicit cc3DMouseGLView(ccGLWindowInterface* win); /* overrides */ };

// cc3DMouseViewHelpers.h: display boxes of the selected entities that the view shows (rule of qCC/mainwindow.cpp:7913-7950)
ccBBox cc3DMouseSelectionBox(const ccHObject::Container& selected, const ccGLWindowInterface* win);

// ccNavlibBackEnd.h: no SDK type
struct ccNavlibBackEndConfig
{
	ccMainAppInterface*                             app = nullptr;
	QString                                         navlibName;
	std::function<ccGLWindowInterface*(int viewID)> viewFinder;
};
cc3DMouseOpenResult ccNavlibOpenBackEnd(const ccNavlibBackEndConfig& config, QObject* parent);
```

- The back end owns one `ccNavlibPort` (real functions) and one `ccNavSessionCore`.
  - `activeView`: `app->getActiveGLWindow()` in a `cc3DMouseGLView`.
  - `applicationActive`: the rule of `cc3DMouseManager.cpp:39`–`:42`. `modalWidgetActive`: `QApplication::activeModalWidget() != nullptr`.
  - `selectionBox`: `cc3DMouseSelectionBox(app->getSelectedEntities(), view)`.
  - `supervise()` calls `checkTarget()`. `QGuiApplication::applicationStateChanged` also calls `checkTarget()`.
  - `close()` calls `ccNavSessionCore::close()`.
- Camera signals: at the first use of a view ID, the back end connects that view's emitter to the session.
  - Signals: `baseViewMatChanged`, `cameraPosChanged`, `pivotPointChanged`, `perspectiveStateChanged`, `fovChanged` go to `onExternalCameraChange(id)`.
  - `aboutToClose` goes to `onViewAboutToClose(id)` and removes the ID from the set of connected IDs.
  - The back end keeps the set of IDs. It keeps no view pointer.
- `cc3DMouseGLView::beginMotion` and `endMotion` call the helpers of Task 10. `usable()` is `asWidget()` visible and enabled.
- The factory of the manager calls `ccNavlibOpenBackEnd` for `BackEndKind::Navlib`, inside `#ifdef CC_3DMOUSE_NAVLIB`.
- `ccAboutDialog` adds `<br>` plus `cc3DMouseSdkCredit()` to `compilationInfo` when the text is not empty.

- [ ] **Step 1: Write the failing GL test** in `Test3DMouseGLView` (the view rule of Task 3, Step 1):
  - `commitThroughRealViewMovesCamera`: a `ccNavSessionCore` with a `FakePort` and a real view. One `ViewAffine` frame gives the expected `viewMat` and camera center in the view.
  - `getThenSetLeavesCameraUnchanged_data/…`: object-centered perspective, viewer-centered perspective, orthographic. The camera values stay inside 1e-9.
  - `ownWriteGivesNoEpochChange`: with the five signals connected, two frames in sequence both apply.
  - `selectionBoxOfShownEntitiesOnly`.
- [ ] **Step 2: Run** `ctest --preset win-release -R Test3DMouseGLView --output-on-failure` with `CC_TEST_REQUIRE_GL=1`. Expected: the build fails on the missing names.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `cmake --build --preset win-release --target CCAppCommon CloudCompare`, then the full suite with `CC_TEST_REQUIRE_GL=1`. Expected: all pass.
- [ ] **Step 5: Commit** `feat: Navlib session as a 3D mouse back end of CloudCompare (#53)` with the changed paths.

### Task 12: ccViewer

**Tier:** Opus.

**Spec sections:** "ccViewer".

**Files:**
- Modify: `ccViewer/ccviewer.h`, `ccViewer/ccviewer.cpp`, `ccViewer/main.cpp` (`:105`), `ccViewer/ui_templates/ccviewer.ui` (`:168`–`:177`, `:184`, `:629`–`:636`)

**Interfaces:**
- Consumes: `cc3DMouseManager`, `cc3DMouseAppConfig` (Task 10); `cc3DMouseSdkCredit` (Task 9).
- `ccViewer` gets `cc3DMouseManager* m_3DMouseManager` and `void on3DMouseMainWindowReady()`.
- Config: `hidName = "ccViewer"`, `navlibName = "ccViewer3DAccel"`. The finder gives `m_glWindow` for its ID, else `nullptr`.
- The constructor creates the manager where `enable3DMouse(true)` is today (`ccviewer.cpp:98`).
  - It puts `manager->menu()` in the Options menu before `menuLights`. `menu3DMouse` and `actionEnable3DMouse` leave the form.
- These go: `m_3dMouseInput`, `enable3DMouse`, `release3DMouse`, the six handlers (`ccviewer.cpp:1099`–`:1362`, `ccviewer.h:167`–`:173`, `:203`, `:212`).
- The destructor deletes the manager where `release3DMouse()` is today (`ccviewer.cpp:180`).
- `getSelectedEntities()` returns a member `mutable ccHObject::Container m_selectedEntities`. It holds `m_selectedObject`, or nothing.
- `doActionAbout` adds the credit text to the About text when it is not empty (`ccviewer.cpp:1086`–`:1095`).
- `ccViewer/main.cpp` calls `w.on3DMouseMainWindowReady()` after `w.show()`.

- [ ] **Step 1: Configure with ccViewer.** Run `cmake --preset win-release -DOPTION_BUILD_CCVIEWER=ON`.
- [ ] **Step 2: Make the changes.**
- [ ] **Step 3: Run** `cmake --build --preset win-release --target ccViewer`. Expected: no error, and no reference to `actionEnable3DMouse`.
- [ ] **Step 4: Run** `grep -n "Mouse3DInput\|enable3DMouse\|release3DMouse" ccViewer/ccviewer.h ccViewer/ccviewer.cpp`. Expected: no line.
- [ ] **Step 5: Run** the full suite with `CC_TEST_REQUIRE_GL=1`. Expected: all pass.
- [ ] **Step 6: Commit** `feat: ccViewer uses the 3D mouse manager and its menu (#53)` with the changed paths.

### Task 13: Application builds, installs and ticket record

**Tier:** Sonnet.

**Files:**
- Modify: `CMakeUserPresets.json` (preset `win-release-app` only; untracked; no commit)

- [ ] **Step 1: Edit the preset `win-release-app`.**
  - Add `"environment": { "CC_TDXWARE_SDK_DIR": "M:/3DxWare_SDK_v4-0-6_r22071" }`.
  - Add the cache variables `"OPTION_BUILD_CCVIEWER": "ON"`, `"TDxWare_SDK_DIR": "$env{CC_TDXWARE_SDK_DIR}"`, `"OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB": "OFF"`.
  - Check: `git status --short` does not list `CMakeUserPresets.json` as tracked.
- [ ] **Step 2: Build with no Navlib.** Run `cmake --preset win-release-app`, then `cmake --build --preset win-release-app`. Expected: no error.
- [ ] **Step 3: Check that the build holds no SDK part.** Run `grep -c TDxNavLib "$(find build/app -name CCAppCommon.dll | head -1)"`. Expected: 0.
- [ ] **Step 4: Install.** Run `tasklist`. If `CloudCompare.exe` or `ccViewer.exe` runs, stop and tell the controller. Else run `cmake --install build/app`.
- [ ] **Step 5: Tell the controller:** "round 1 build is ready" (HID, no Navlib).
- [ ] **Step 6: After the controller says round 1 is done:** set `"OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB": "ON"`. Do Step 2 and Step 4 again.
  - Check: `CCAppCommon.dll` holds the text `TDxNavLib`.
- [ ] **Step 7: Check the tracked preset.** With `CC_VCPKG_ROOT`, `CC_VCPKG_OVERLAY_PORTS` and `CC_QT_DIR` set after vcvars, run `cmake --build --preset win-release-vcpkg --target CCAppCommon CloudCompare`.
  - Expected: no error. `git diff --stat -- CMakePresets.json` is empty.
  - If the variables are not set, tell the controller. Do not guess their values.
- [ ] **Step 8: Record in #53** "3D mouse double-inputs in our build: add 3Dconnexion Navlib support": the list "Learnings to record in ticket #53" of the spec, and each learning of the implementer reports.
- [ ] **Step 9: File the tickets** of the spec list "Follow-up tickets to file" (labels `follow-up`, `mesh-vbo-cache`). Add one ticket: "Compile check of the old 3DxWARE branch of `Mouse3DInput::connect`".
  - Do not file "Hit test for rays that do not fit the painted camera" before the owner checks of the rotation center.

## Controller steps after Task 13 (not implementer tasks)

- **Round 1, owner, build with HID and no Navlib** (spec, last block of "Owner checks of the menu", and the HID line of "Owner checks of ccViewer").
  - The menu shows "Auto" and "Direct HID" only. Auto with the driver: a warning line, no dialog. Direct HID with the driver: the dialog.
- **Round 2, owner, build with Navlib, SpaceMouse Enterprise, driver running.**
  - "Owner checks on the SpaceMouse Enterprise, driver running": each line.
  - "Owner checks of the menu on the SpaceMouse Enterprise": each line.
  - "Owner checks of ccViewer on the SpaceMouse Enterprise": each line.
  - The driver probe (`navlib_probeInterface`) settles the matrix layout, the three property types and the pointer depth.
- Record each result in #53 with its check line.
- Rotation center check fails because of "no data" answers: the second-render hit method becomes part of #53 (spec, "Hit test", pass rule). Stop and plan it.
- A failed check: dispatch a Fable diagnosis first, then an Opus fix task with a failing test.
- The macOS, Linux and old 3DxWARE checks stay deferred.
- **Pre-merge review:** one Fable reviewer reads the whole branch against the spec invariants.
- **Push:** the owner pushes. The controller cannot push to `master`.
- #53 closes only after the owner sees the results and says so.

## Self-review record

- Spec coverage:
  - "Back-end setting and menu": Tasks 4, 6. "Auto rule", "Back-end selection": Tasks 5, 6, 10. "Direct HID dialog": Tasks 5, 6, 10.
  - "ccViewer": Task 12. "Session life", "Threading and the callback guard", "Target view", "Frame pipeline": Task 7.
  - "Motion state", "Pivot", "Model and selection", "Pointer": Task 8. "Camera mapping": Tasks 1, 7. "Projection": Tasks 2, 3, 7.
  - "Hit test": Tasks 2, 3, 8. "Locked rotation axis and bubble view": Tasks 2, 7. "Redraw and LOD": Tasks 7, 8, 10.
  - "Buttons and commands": Task 9 (no key event entry). "Build integration", "SDK license": Tasks 9, 11, 12, 13.
- Not covered by an automated test:
  - The real navlib functions and the real driver. The owner checks cover them.
  - `NlCreate` with `TDxNavLib.dll` absent. No owner check removes the DLL. The port tests the DLL first (Task 9).
  - The macOS branch, the Linux build and the old 3DxWARE branch of `connect`. No computer here compiles them.
  - The dialog in front of the splash screen. An owner check holds it.
- Spec gaps found:
  - Orthographic and viewer-centered: `setPerspectiveState` forces object-centered in orthographic (`ccGLWindowInterface.cpp:3153`). The owner check line cannot reach this state from the menu. The unit tests set it directly.
  - The warning-form inputs of the spec do not hold the build options.
  - The spec says that an owner check confirms the `NlCreate` error with no DLL. The check lists hold no such check.
  - The deferred list names macOS and Linux. The old 3DxWARE branch also cannot compile here.
  - No preset builds ccViewer today. Task 13 turns it on in `win-release-app`.
  - `env.bat` sets no SDK variable. The user preset sets it.
  - The test preset has no 3D mouse option, and no implementer edits it. Task 9 passes the options on the command line.

## Glossary

- **Core (`CC3DMouseCore`)**: the static library with all logic in own types; it makes the tests independent of the SDK and the device.
- **Adapter**: the `ccNavlib*` files; the only code that includes SDK headers.
- **Product shell**: `cc3DMouseManager`; it gives the core the real factory, probe and presenter.
- **Supervisor**: the core class that holds the slot and the reconcile function; the spec calls its owner "the manager".
- **Slot**: the one holder of a back end; `replace` closes before it opens.
- **Reconcile function**: the one function that makes the slot equal to the selection result.
- **Factory**: the interface that opens a back end for a selection result; tests give a fake.
- **Presenter**: the function that shows the Direct HID dialog; tests give a fake.
- **Driver probe**: the function that gives "driver runs" and the process ID.
- **HID permit**: a value that only `Select` makes; `openDevice` needs it while the driver runs.
- **Effective setting**: the saved value or the platform default; only `ReadEffectiveSetting` makes it.
- **Warning form**: "dialog and line", "line only" or "nothing".
- **Session core**: `ccNavSessionCore`; guard, frame record, commit, epoch, motion record, pivot rules.
- **Port**: `ccNavPort`; the navlib functions in own types.
- **Function table**: `ccNavlibFunctions`; the five navlib functions as pointers, so the adapter tests need no driver.
- **Guard**: `ccNavSessionCore::Get` and `Set`; thread, cookie, exception and depth rules.
- **Cookie**: the callback parameter that names one open session.
- **Callback depth**: the count of navlib callbacks on the stack; a back-end change runs only at 0.
- **Target**: the 3D view that one accessor call acts on.
- **View handle**: a `cc3DMouseView` object that lives for one call; the session keeps IDs only.
- **Frame record**: the values of one transaction before the commit.
- **Commit**: the one function that writes a frame to a view.
- **Epoch / read stamp**: the counter of camera changes that the driver has not read, and its value at the driver's last read.
- **Own-write mark**: set during the view writes of the session; a camera signal with the mark set is not external.
- **Motion record**: the view ID and saved pivot of the motion in progress.
- **Start helper / release helper**: `cc3DMouseBeginMotion` and `cc3DMouseEndMotion`; both input paths call them.
- **Painted camera**: the camera of the last 3D paint; the only camera that fits the stored depth buffer.
- **View volume**: left, right, bottom, top, near, far of the projection.
- **Reported eye**: the orthographic eye that the getter moves back until each visible object is in front.
- **Test tree**: the `win-release` build in `build/`; it gets the 3D mouse options from the command line at Task 9.
- **Round 1 / round 2**: the owner checks of the build with no Navlib, then of the build with Navlib.
- **Deferred check**: a check that waits for a computer that can build macOS, Linux or the old 3DxWARE branch.
