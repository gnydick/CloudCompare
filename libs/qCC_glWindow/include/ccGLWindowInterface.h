#pragma once

// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// #          COPYRIGHT: EDF R&D / TELECOM ParisTech (ENST-TSI)             #
// #                                                                        #
// ##########################################################################

// Local
#include "ccGLWindowSignalEmitter.h"

// qCC_db
#include <ccBBox.h>
#include <ccGLAsyncPointRead.h>
#include <ccGLContextDisplayList.h>
#include <ccGLDrawStats.h>
#include <ccGLUtils.h>
#include <ccGenericGLDisplay.h>
#include <ccLODCycle.h>

// qCC
#include "ccGuiParameters.h"
#include "ccLODFrameRateTest.h"

// Qt
#include <QElapsedTimer>
#include <QOpenGLExtraFunctions>
#include <QOpenGLTexture>
#include <QPointF>
#include <QTimer>

// system
#include <array>
#include <cassert>
#include <cstdint>
#include <list>
#include <memory>
#include <optional>

class QDragEnterEvent;
class QDropEvent;
class QEvent;
class QLayout;
class QMouseEvent;
class QOpenGLDebugMessage;
class QOpenGLContext;
class QWheelEvent;

class ccColorRampShader;
class ccFrameBufferObject;
class ccGlFilter;
class ccInteractor;
class ccPolyline;
class ccShader;
class ccSphere;

struct HotZone;
struct ccViewVolume;

//! OpenGL 3D view interface
class CCGLWINDOW_LIB_API ccGLWindowInterface : public ccGenericGLDisplay
{
  public:
	//! Picking mode
	enum PICKING_MODE
	{
		NO_PICKING,
		ENTITY_PICKING,
		ENTITY_RECT_PICKING,
		FAST_PICKING,
		POINT_PICKING,
		TRIANGLE_PICKING,
		POINT_OR_TRIANGLE_PICKING,
		POINT_OR_TRIANGLE_OR_LABEL_PICKING,
		LABEL_PICKING,
		DEFAULT_PICKING,
	};

	//! Interaction flags (mostly with the mouse)
	enum INTERACTION_FLAG
	{
		// no interaction
		INTERACT_NONE = 0,

		// camera interactions
		INTERACT_ROTATE          = 1,
		INTERACT_PAN             = 2,
		INTERACT_CTRL_PAN        = 4,
		INTERACT_ZOOM_CAMERA     = 8,
		INTERACT_2D_ITEMS        = 16, // labels, etc.
		INTERACT_CLICKABLE_ITEMS = 32, // hot zone

		// options / modifiers
		INTERACT_TRANSFORM_ENTITIES = 64,

		// signals
		INTERACT_SIG_RB_CLICKED      = 128,  // right button clicked
		INTERACT_SIG_LB_CLICKED      = 256,  // left button clicked
		INTERACT_SIG_MOUSE_MOVED     = 512,  // mouse moved (only if a button is clicked)
		INTERACT_SIG_BUTTON_RELEASED = 1024, // mouse button released
		INTERACT_SIG_MB_CLICKED      = 2048, // middle button clicked
		INTERACT_SEND_ALL_SIGNALS    = INTERACT_SIG_RB_CLICKED | INTERACT_SIG_LB_CLICKED | INTERACT_SIG_MB_CLICKED | INTERACT_SIG_MOUSE_MOVED | INTERACT_SIG_BUTTON_RELEASED,

		// default modes
		MODE_PAN_ONLY           = INTERACT_PAN | INTERACT_ZOOM_CAMERA | INTERACT_2D_ITEMS | INTERACT_CLICKABLE_ITEMS,
		MODE_TRANSFORM_CAMERA   = INTERACT_ROTATE | MODE_PAN_ONLY,
		MODE_TRANSFORM_ENTITIES = INTERACT_ROTATE | INTERACT_PAN | INTERACT_ZOOM_CAMERA | INTERACT_TRANSFORM_ENTITIES | INTERACT_CLICKABLE_ITEMS,
	};

	Q_DECLARE_FLAGS(INTERACTION_FLAGS, INTERACTION_FLAG)

	//! Default message positions on screen
	enum MessagePosition
	{
		LOWER_LEFT_MESSAGE,
		UPPER_CENTER_MESSAGE,
		SCREEN_CENTER_MESSAGE,
	};

	//! Message type
	enum MessageType
	{
		CUSTOM_MESSAGE = 0,
		SCREEN_SIZE_MESSAGE,
		PERSPECTIVE_STATE_MESSAGE,
		SUN_LIGHT_STATE_MESSAGE,
		CUSTOM_LIGHT_STATE_MESSAGE,
		MANUAL_TRANSFORMATION_MESSAGE,
		MANUAL_SEGMENTATION_MESSAGE,
		ROTAION_LOCK_MESSAGE,
		FULL_SCREEN_MESSAGE,
	};

	//! Pivot symbol visibility
	enum PivotVisibility
	{
		PIVOT_HIDE,
		PIVOT_SHOW_ON_MOVE,
		PIVOT_ALWAYS_SHOW,
	};

	//! Default constructor
	ccGLWindowInterface(QObject* parent = nullptr, bool silentInitialization = false);

	//! Destructor
	virtual ~ccGLWindowInterface();

	//! Returns whether this window is a stereo display or not
	virtual bool isStereo() const = 0;

	// Qt-equivalent shortcuts
	virtual qreal           getDevicePixelRatio() const     = 0;
	virtual QFont           getFont() const                 = 0;
	virtual QOpenGLContext* getOpenGLContext() const        = 0;
	virtual void            setWindowCursor(const QCursor&) = 0;
	virtual void            doMakeCurrent() {};
	virtual QObject*        asQObject()                          = 0;
	virtual const QObject*  asQObject() const                    = 0;
	virtual QString         getWindowTitle() const               = 0;
	virtual void            doGrabMouse()                        = 0;
	virtual void            doReleaseMouse()                     = 0;
	virtual QPoint          doMapFromGlobal(const QPoint&) const = 0;
	virtual void            doShowMaximized()                    = 0;
	virtual void            doResize(int w, int h)               = 0;
	virtual void            doResize(const QSize&)               = 0;
	virtual QImage          doGrabFramebuffer()                  = 0;

	// inherited from ccGenericGLDisplay
	void refresh(bool only2D = false) override;
	void redraw(bool only2D = false, bool resetLOD = true) override;

	//! Sets 'scene graph' root
	void setSceneDB(ccHObject* root);

	//! Returns current 'scene graph' root
	inline ccHObject* getSceneDB()
	{
		return m_globalDBRoot;
	}

	// replacement for the missing methods of QGLWidget
	void renderText(int x, int y, const QString& str, uint16_t uniqueID = 0, const QFont& font = QFont());
	void renderText(double x, double y, double z, const QString& str, const QFont& font = QFont());

	// inherited from ccGenericGLDisplay
	void toBeRefreshed() override;
	void invalidateViewport() override
	{
		m_validProjectionMatrix = false;
	}
	void deprecate3DLayer() override
	{
		m_updateFBO = true;
	}
	void                        display3DLabel(const QString& str, const CCVector3& pos3D, const ccColor::Rgba* color = nullptr, const QFont& font = QFont()) override;
	void                        displayText(QString text, int x, int y, unsigned char align = ALIGN_DEFAULT, float bkgAlpha = 0.0f, const ccColor::Rgba* color = nullptr, const QFont* font = nullptr) override;
	QFont                       getTextDisplayFont() const override;  // takes rendering zoom into account!
	QFont                       getLabelDisplayFont() const override; // takes rendering zoom into account!
	const ccViewportParameters& getViewportParameters() const override
	{
		return m_viewportParams;
	}
	// FIXME(RJ): temporary helper for migration
	QPointF toCenteredGLCoordinates(const QPointF& coordinates) const;
	QPointF toCenteredGLCoordinates(int x, int y) const override;
	QPointF toCornerGLCoordinates(int x, int y) const override;
	void    setupProjectiveViewport(const ccGLMatrixd& cameraMatrix,
	                                float              fov_deg                = 0.0f,
	                                bool               viewerBasedPerspective = true,
	                                bool               bubbleViewMode         = false,
	                                const QPointF&     projectionCenterOffset = QPointF()) override;
	void    aboutToBeRemoved(ccDrawableObject* entity) override;
	void    getGLCameraParameters(ccGLCameraParameters& params) override;

	//! Displays a status message in the bottom-left corner
	/** WARNING: currently, 'append' is not supported for SCREEN_CENTER_MESSAGE
	    \param message message (if message is empty and append is 'false', all messages will be cleared)
	    \param pos message position on screen
	    \param append whether to append the message or to replace existing one(s) (only messages of the same type are impacted)
	    \param displayMaxDelay_sec minimum display duration
	    \param type message type (if not custom, only one message of this type at a time is accepted)
	**/
	void displayNewMessage(const QString&  message,
	                       MessagePosition pos,
	                       bool            append              = false,
	                       int             displayMaxDelay_sec = 2,
	                       MessageType     type                = CUSTOM_MESSAGE);

	//! Activates sun light
	void setSunLight(bool state);
	//! Toggles sun light
	void toggleSunLight();
	//! Returns whether sun light is enabled or not
	inline bool sunLightEnabled() const
	{
		return m_sunLightEnabled;
	}
	//! Activates custom light
	void setCustomLight(bool state);
	//! Toggles custom light
	void toggleCustomLight();
	//! Returns whether custom light is enabled or not
	inline bool customLightEnabled() const
	{
		return m_customLightEnabled;
	}
	//! Returns the current position of the custom light
	CCVector3f getCustomLightPosition() const
	{
		return CCVector3f(m_customLightPos);
	}
	//! Sets the position of the custom light
	void setCustomLightPosition(const CCVector3f& pos);

	//! Sets pivot visibility
	void setPivotVisibility(PivotVisibility vis);

	//! Returns pivot visibility
	inline PivotVisibility getPivotVisibility() const
	{
		return m_pivotVisibility;
	}

	//! Shows or hide the pivot symbol
	/** Warnings:
	    - not to be mistaken with setPivotVisibility
	    - only taken into account if pivot visibility is set to PIVOT_SHOW_ON_MOVE
	**/
	void showPivotSymbol(bool state);

	//! Sets pivot point
	/** Emits the 'pivotPointChanged' signal.
	 **/
	void setPivotPoint(const CCVector3d& P,
	                   bool              autoUpdateCameraPos = false,
	                   bool              verbose             = false);

	//! Sets camera position
	/** Emits the 'cameraPosChanged' signal.
	 **/
	void setCameraPos(const CCVector3d& P);

	//! Displaces camera
	/** Values are given in objects world along the current camera
	    viewing directions (we use the right hand rule):
	    * X: horizontal axis (right)
	    * Y: vertical axis (up)
	    * Z: depth axis (pointing out of the screen)
	    \param v displacement vector
	**/
	void moveCamera(CCVector3d& v);

	//! Sets the OpenGL camera 'focal' distance to achieve a given width (in 'metric' units)
	/** The camera will be positionned relatively to the current pivot point
	 **/
	void setCameraFocalToFitWidth(double width);

	//! Sets the focal distance
	/** Emits the 'cameraPosChanged' signal on a change, in every camera mode.
	 **/
	void setFocalDistance(double focalDistance);

	//! Set perspective state/mode
	/** Persepctive mode can be:
	    - object-centered (moving the mouse make the object rotate)
	    - viewer-centered (moving the mouse make the camera move)
	    \warning Disables bubble-view mode automatically

	    \param state whether perspective mode is enabled or not
	    \param objectCenteredView whether view is object- or viewer-centered (forced to true in ortho. mode)
	**/
	void setPerspectiveState(bool state, bool objectCenteredView);

	//! Toggles perspective mode
	/** If perspective is activated, the user must specify if it should be
	    object or viewer based (see setPerspectiveState)
	**/
	void togglePerspective(bool objectCentered);

	//! Returns perspective mode
	bool getPerspectiveState(bool& objectCentered) const;

	//! Shortcut: returns whether object-based perspective mode is enabled
	bool objectPerspectiveEnabled() const;
	//! Shortcut: returns whether viewer-based perspective mode is enabled
	bool viewerPerspectiveEnabled() const;

	//! Sets bubble-view mode state
	/** Bubble-view is a kind of viewer-based perspective mode where
	    the user can't displace the camera (apart from up-down or
	    left-right rotations). The f.o.v. is also maximized.

	    \warning Any call to a method that changes the perpsective will
	    automatically disable this mode.
	**/
	void setBubbleViewMode(bool state);

	//! Returns whether bubble-view mode is enabled or no
	inline bool bubbleViewModeEnabled() const
	{
		return m_bubbleViewModeEnabled;
	}

	//! Set bubble-view f.o.v. (in degrees)
	void setBubbleViewFov(float fov_deg);

	//! Center and zoom on a given bounding box
	/** If no bounding box is defined, the current displayed 'scene graph'
	    bounding box is used.
	    \param boundingBox bounding box to zoom on
	**/
	void updateConstellationCenterAndZoom(const ccBBox* boundingBox = nullptr);

	//! Returns the visible objects bounding-box
	void getVisibleObjectsBB(ccBBox& box) const;

	//! Rotates the base view matrix
	/** Warning: 'base view' marix is either:
	    - the rotation around the object in object-centered mode
	    - the rotation around the camera center in viewer-centered mode
	    (see setPerspectiveState).
	**/
	void rotateBaseViewMat(const ccGLMatrixd& rotMat);

	//! Returns the base view matrix
	/** Warning: 'base view' marix is either:
	    - the rotation around the object in object-centered mode
	    - the rotation around the camera center in viewer-centered mode
	    (see setPerspectiveState).
	**/
	const ccGLMatrixd& getBaseViewMat() const
	{
		return m_viewportParams.viewMat;
	}

	//! Sets the base view matrix
	/** Warning: 'base view' marix is either:
	    - the rotation around the object in object-centered mode
	    - the rotation around the camera center in viewer-centered mode
	    (see setPerspectiveState).
	**/
	void setBaseViewMat(ccGLMatrixd& mat);

	//! Sets camera to a predefined view (top, bottom, etc.)
	void setView(CC_VIEW_ORIENTATION orientation, bool redraw = true);

	//! Sets camera to a custom view (forward and up directions must be specified)
	void setCustomView(const CCVector3d& forward, const CCVector3d& up, bool forceRedraw = true);

	//! Sets current interaction flags
	void setInteractionMode(INTERACTION_FLAGS flags);

	//! Notifies the window that a 3D mouse is currently driving the view
	/** This enables mesh decimation-on-move (the same behaviour as when the
	    regular mouse is dragged) so that interaction with large meshes stays
	    smooth. Call with false when the 3D mouse is released so that the
	    standard LOD refinement cycle can restore full quality.
	**/
	void set3DMouseActive(bool state);

	//! Returns the current interaction flags
	inline virtual INTERACTION_FLAGS getInteractionMode() const
	{
		return m_interactionFlags;
	}

	//! Sets current picking mode
	/** Picking can be applied to entities (default), points, triangles, etc.)
	    \param mode					picking mode
	    \param defaultCursorShape	default cursor shape for default, entity or no picking modes
	**/
	void setPickingMode(PICKING_MODE mode = DEFAULT_PICKING, Qt::CursorShape defaultCursorShape = Qt::ArrowCursor);

	//! Returns current picking mode
	inline virtual PICKING_MODE getPickingMode() const
	{
		return m_pickingMode;
	}

	//! Locks picking mode
	/** \warning Bes sure to unlock it at some point ;)
	 **/
	inline virtual void lockPickingMode(bool state)
	{
		m_pickingModeLocked = state;
	}

	//! Returns whether picking mode is locked or not
	inline virtual bool isPickingModeLocked() const
	{
		return m_pickingModeLocked;
	}

	//! Specify whether this 3D window can be closed by the user or not
	inline void setUnclosable(bool state)
	{
		m_unclosable = state;
	}

	//! Returns context information
	virtual void getContext(CC_DRAW_CONTEXT& context);

	//! Minimum point size
	static constexpr float MIN_POINT_SIZE_F = 1.0f;
	//! Maximum point size
	static constexpr float MAX_POINT_SIZE_F = 16.0f;

	//! Sets point size
	/** \param size point size (between MIN_POINT_SIZE_F and MAX_POINT_SIZE_F)
	    \param silent whether this function can log and/or display messages on the screen
	**/
	void setPointSize(float size, bool silent = false);

	//! Minimum line width
	static constexpr float MIN_LINE_WIDTH_F = 1.0f;
	//! Maximum line width
	static constexpr float MAX_LINE_WIDTH_F = 16.0f;

	//! Sets line width
	/** \param width lines width (between MIN_LINE_WIDTH_F and MAX_LINE_WIDTH_F)
	    \param silent whether this function can log and/or display messages on the screen
	**/
	void setLineWidth(float width, bool silent = false);

	//! Returns current font size
	int getFontPointSize() const;
	//! Returns current font size for labels
	int getLabelFontPointSize() const;

	//! Returns window own DB
	inline ccHObject* getOwnDB()
	{
		return m_winDBRoot;
	}
	//! Adds an entity to window own DB
	/** By default no dependency link is established between the entity and the window (DB).
	 **/
	void addToOwnDB(ccHObject* obj, bool noDependency = true);
	//! Removes an entity from window own DB
	void removeFromOwnDB(ccHObject* obj);

	//! Sets viewport parameters (all at once)
	void setViewportParameters(const ccViewportParameters& params);

	//! Sets current camera f.o.v. (field of view) in degrees
	/** FOV is only used in perspective mode.
	 **/
	void setFov(float fov);
	//! Returns the current f.o.v. (field of view) in degrees
	float getFov() const;

	//! Whether to allow near and far clipping planes or not
	void setClippingPlanesEnabled(bool enabled);

	//! Whether to near and far clipping planes are enabled or not
	inline bool clippingPlanesEnabled() const
	{
		return m_clippingPlanesEnabled;
	}

	//! Sets near clipping plane depth (or disable it if NaN)
	/** \return whether the plane depth was actually changed
	 **/
	bool setNearClippingPlaneDepth(double depth);

	//! Sets far clipping plane depth (or disable it if NaN)
	/** \return whether the plane depth was actually changed
	 **/
	bool setFarClippingPlaneDepth(double depth);

	//! Invalidate current visualization state
	/** Forces view matrix update and 3D/FBO display.
	 **/
	inline void invalidateVisualization()
	{
		m_validModelviewMatrix = false;
	}

	//! Renders screen to an image
	QImage renderToImage(float zoomFactor         = 1.0f,
	                     bool  dontScaleFeatures  = false,
	                     bool  renderOverlayItems = false,
	                     bool  silent             = false);

	//! Renders screen to a file
	bool renderToFile(QString filename,
	                  float   zoomFactor         = 1.0f,
	                  bool    dontScaleFeatures  = false,
	                  bool    renderOverlayItems = false);

	static void    SetShaderPath(const QString& path);
	static QString GetShaderPath();

	void               setShader(ccShader* shader);
	void               setGlFilter(ccGlFilter* filter);
	inline ccGlFilter* getGlFilter()
	{
		return m_activeGLFilter;
	}
	inline const ccGlFilter* getGlFilter() const
	{
		return m_activeGLFilter;
	}

	inline bool areShadersEnabled() const
	{
		return m_shadersEnabled;
	}
	inline bool areGLFiltersEnabled() const
	{
		return m_glFiltersEnabled;
	}

	//! Returns the actual pixel size on screen (taking zoom or perspective parameters into account)
	/** In perspective mode, this value is approximate (especially if we are in 'viewer-based' viewing mode).
	 **/
	double computeActualPixelSize() const;

	//! Returns whether the ColorRamp shader is supported or not
	inline bool hasColorRampShader() const
	{
		return m_colorRampShader != nullptr;
	}

	//! Returns whether rectangular picking is allowed or not
	inline bool isRectangularPickingAllowed() const
	{
		return m_allowRectangularEntityPicking;
	}

	//! Sets whether rectangular picking is allowed or not
	inline void setRectangularPickingAllowed(bool state)
	{
		m_allowRectangularEntityPicking = state;
	}

	//! Returns current parameters for this display (const version)
	/** Warning: may return overridden parameters!
	 **/
	const ccGui::ParamStruct& getDisplayParameters() const;

	//! Sets current parameters for this display
	void setDisplayParameters(const ccGui::ParamStruct& params, bool thisWindowOnly = false);

	//! Whether display parameters are overidden for this window
	inline bool hasOverriddenDisplayParameters() const
	{
		return m_overriddenDisplayParametersEnabled;
	}

	//! Sets picking radius
	inline void setPickingRadius(int radius)
	{
		m_pickRadius = radius;
	}
	//! Returns the current picking radius
	inline int getPickingRadius() const
	{
		return m_pickRadius;
	}

	//! Sets whether overlay entities (scale and trihedron) should be displayed or not
	inline void displayOverlayEntities(bool showScale, bool showTrihedron)
	{
		m_showScale     = showScale;
		m_showTrihedron = showTrihedron;
	}

	//! Returns whether the scale bar is displayed or not
	inline bool scaleIsDisplayed() const
	{
		return m_showScale;
	}

	//! Returns whether the trihedron is displayed or not
	inline bool trihedronIsDisplayed() const
	{
		return m_showTrihedron;
	}

	//! Computes the trihedron size (in pixels)
	float computeTrihedronLength() const;

	//! Returns the height of the 'GL filter' banner
	int getGlFilterBannerHeight() const;

	//! Returns the extents of the vertical area available for displaying the color ramp
	void computeColorRampAreaLimits(int& yStart, int& yStop) const;

	//! Backprojects a 2D points on a 3D triangle
	/** \warning Uses the current display parameters!
	    \param P2D point on the screen
	    \param A3D first vertex of the 3D triangle
	    \param B3D second vertex of the 3D triangle
	    \param C3D third vertex of the 3D triangle
	    \return backprojected point
	**/
	CCVector3 backprojectPointOnTriangle(const CCVector2i& P2D,
	                                     const CCVector3&  A3D,
	                                     const CCVector3&  B3D,
	                                     const CCVector3&  C3D);

	//! Returns unique ID
	inline int getUniqueID() const
	{
		return m_uniqueID;
	}

	//! Returns the widget width (in pixels)
	virtual int qtWidth() const = 0;
	//! Returns the widget height (in pixels)
	virtual int qtHeight() const = 0;
	//! Returns the widget size (in pixels)
	virtual QSize qtSize() const = 0;

	//! Returns the OpenGL context width
	inline int glWidth() const
	{
		return m_glViewport.width();
	}
	//! Returns the OpenGL context height
	inline int glHeight() const
	{
		return m_glViewport.height();
	}
	//! Returns the OpenGL context size
	inline QSize glSize() const
	{
		return m_glViewport.size();
	}

	//! Returns some pieces of information about the 3D view (resolution, pixel size, image size, camera orientation, etc.)
	QStringList getWindowInfo(double scaling = 1.0) const;

  public: // LOD
	//! Returns whether LOD is enabled on this display or not
	inline bool isLODEnabled() const
	{
		return m_LODEnabled;
	}

	//! Enables or disables LOD on this display
	/** \return success
	 **/
	bool setLODEnabled(bool state);

  public: // fullscreen
	//! Toggles (exclusive) full-screen mode
	void toggleExclusiveFullScreen(bool state);

	//! Returns whether the window is in exclusive full screen mode or not
	inline bool exclusiveFullScreen() const
	{
		return m_exclusiveFullscreen;
	}

  public: // debug traces on screen
	//! Shows debug info on screen
	inline void enableDebugTrace(bool state)
	{
		m_showDebugTraces = state;
	}

	//! Toggles debug info on screen
	inline void toggleDebugTrace()
	{
		m_showDebugTraces = !m_showDebugTraces;
	}

  public: // stereo mode
	//! Seterovision parameters
	struct CCGLWINDOW_LIB_API StereoParams
	{
		StereoParams();

		//! Glass/HMD type
		enum GlassType
		{
			RED_BLUE               = 1,
			BLUE_RED               = 2,
			RED_CYAN               = 3,
			CYAN_RED               = 4,
			NVIDIA_VISION          = 5,
			GENERIC_STEREO_DISPLAY = 6,
			SIDE_BY_SIDE           = 7
		};

		//! Whether stereo-mode is of type 'anaglyph'
		inline bool isAnaglyph() const
		{
			return glassType <= 4;
		}

		//! Whether the stereo-mode required quad-buffering or not
		inline bool quadBufferingRequired() const
		{
			switch (glassType)
			{
			case RED_BLUE:
			case BLUE_RED:
			case RED_CYAN:
			case CYAN_RED:
			case SIDE_BY_SIDE:
				return false;
			case NVIDIA_VISION:
			case GENERIC_STEREO_DISPLAY:
				return true;
			default:
				// unhandled type
				break;
			}

			assert(false);
			return false;
		}

		int       screenWidth_mm    = 0;
		int       screenDistance_mm = 0;
		int       eyeSeparation_mm  = 0;
		int       stereoStrength    = 0;
		GlassType glassType;
	};

	//! Enables stereo display mode
	virtual bool enableStereoMode(const StereoParams& params);

	//! Disables stereo display mode
	virtual void disableStereoMode();

	//! Returns whether the stereo display mode is enabled or not
	inline bool stereoModeIsEnabled() const
	{
		return m_stereoModeEnabled;
	}

	//! Returns the current stereo mode parameters
	inline const StereoParams& getStereoParams() const
	{
		return m_stereoParams;
	}

	//! Sets whether to display the coordinates of the point below the cursor position
	inline void showCursorCoordinates(bool state)
	{
		m_showCursorCoordinates = state;
	}
	//! Whether the coordinates of the point below the cursor position are displayed or not
	inline bool cursorCoordinatesShown() const
	{
		return m_showCursorCoordinates;
	}

	//! Toggles the automatic setting of the pivot point at the center of the screen
	void setAutoPickPivotAtCenter(bool state);
	//! Whether the pivot point is automatically set at the center of the screen
	inline bool autoPickPivotAtCenter() const
	{
		return m_autoPickPivotAtCenter;
	}

	//! When the auto-pick moves the pivot (#236)
	enum class AutoPickPivotMode
	{
		//! Only when an object is at the centre pixel (default)
		OnlyOnObject,
		//! Also with background at the centre pixel: the point of the centre ray at the depth of the current pivot
		/** The pivot stays when it has no depth in the view (behind the camera, or outside the depth range).
		 **/
		Always
	};

	//! All the modes (the one list for a loop over them: the settings text, the menu of the application)
	static std::array<AutoPickPivotMode, 2> AutoPickPivotModes()
	{
		return {AutoPickPivotMode::OnlyOnObject, AutoPickPivotMode::Always};
	}

	//! Sets when the auto-pick moves the pivot (used while the auto-pick is on: setAutoPickPivotAtCenter)
	void setAutoPickPivotMode(AutoPickPivotMode mode);
	//! When the auto-pick moves the pivot
	inline AutoPickPivotMode autoPickPivotMode() const
	{
		return m_autoPickPivotMode;
	}

	//! The text of a mode in the persistent settings
	static QString AutoPickPivotModeSettingText(AutoPickPivotMode mode);
	//! The mode of a text of the persistent settings. Another text (or none): the default mode, OnlyOnObject
	static AutoPickPivotMode AutoPickPivotModeFromSettingText(const QString& text);

	//! Sets whether the auto-pick reads the depth without waiting for the GPU (all views; default: true)
	/** On: a 3D paint starts a request (ccGLAsyncPointRead); a later paint, or a timer, reads its result.
	    Off: each 3D paint reads the depth synchronously, as before #73.
	    Start-up switch: environment variable CC_ASYNC_AUTOPICK=0 turns it off (qCC/main.cpp).
	**/
	static void SetAsyncAutoPickEnabled(bool state);
	//! Whether the auto-pick reads the depth without waiting for the GPU
	static bool IsAsyncAutoPickEnabled();

	//! Lock the rotation axis
	void lockRotationAxis(bool state, const CCVector3d& axis);

	//! Returns whether the rotation axis is locaked or not
	inline bool isRotationAxisLocked() const
	{
		return m_rotationAxisLocked;
	}

	//! Returns the default 'vertical' orientation
	inline CCVector3d getDefaultVertDir() const
	{
		return m_rotationAxisLocked ? m_lockedRotationAxis : CCVector3d(0, 0, 1);
	}

	//! Sets the current view position if the rotation axis is locked
	void setLockedRotationAngles(double lockedRotationAngle_rad, double lockedRotationOrthoAngle_rad);
	//! Returns the current view angular position if the rotation axis is locked
	void getLockedRotationAngles(double& lockedRotationAngle_rad, double& lockedRotationOrthoAngle_rad) const;

  public: // other methods
	//! Applies a 1:1 global zoom
	void zoomGlobal();

	// called when receiving mouse wheel is rotated
	void onWheelEvent(float wheelDelta_deg);

	//! Tests frame rate
	void startFrameRateTest();

	//! Tests the frame rate with LOD on (#65): 10 s of turning (every frame a moving frame), then the still view
	/** The still phase ends when the LOD cycle reports the full picture, or after 60 s (incomplete).
	    It uses the view of the user as it is. It restores the view matrix at the end.
	    It ends before that (#94): cancelled on user input, on a change of the view parameters that is not its own
	    (a command from outside the 3D view), on a change of the scene (an object or its display properties,
	    a display setting, a shader, a GL filter, a light, the size of the view), and when the view is hidden
	    in the moving phase; incomplete when the view
	    paints no frame for twice the time of the moving phase.
	    It does not start (one console line, no change of the view) when ccLODFrameRateTestScene::Check refuses the scene:
	    no displayed cloud above the LOD minimum draws LOD, the LOD structure of one of them is not ready or is broken,
	    "decimate clouds on move" is off, or this view draws no LOD.
	**/
	void startLODFrameRateTest();

	//! Whether the LOD frame-rate test of this view is in progress
	bool isLODFrameRateTestInProgress() const
	{
		return m_lodFrameRateTest != nullptr;
	}

	//! Statistics of the last paint (all zero when ccGLDrawStats is off)
	const ccGLDrawStats& lastDrawStats() const
	{
		return m_lastDrawStats;
	}

	//! Request an update of the display
	/** The request will be executed if not in auto refresh mode already
	 **/
	virtual void requestUpdate() = 0;

	//! Returns the signal emitter (const version)
	const ccGLWindowSignalEmitter* signalEmitter() const
	{
		return m_signalEmitter;
	}
	//! Returns the signal emitter
	ccGLWindowSignalEmitter* signalEmitter()
	{
		return m_signalEmitter;
	}

	static void Create(ccGLWindowInterface*& window,
	                   QWidget*&             widget,
	                   bool                  stereoMode           = false,
	                   bool                  silentInitialization = false);

	static ccGLWindowInterface* FromWidget(QWidget* widget);
	static ccGLWindowInterface* FromEmitter(QObject* object);
	static ccGLWindowInterface* FromQObject(QObject* object);

	static bool StereoSupported();
	static void SetStereoSupported(bool state);
	static bool TestStereoSupport(bool forceRetest = false);

	bool isQuadBufferSupported() const;

	//! Sets the display scale (multiplier)
	void setDisplayScale(const CCVector2d& scale)
	{
		m_displayScale = scale;
	}
	//! Returns the display scale (multiplier)
	const CCVector2d& getDisplayScale() const
	{
		return m_displayScale;
	}

  public: // painted frame, view volume and cursor
	//! Camera of the last 3D paint. Only the paint path writes it.
	/** It is the camera of the depths that hitTestPaintedFrame reads: the depths of the main FBO.
	    'valid' is false:
	    - before the first 3D paint, and while the view has no main FBO;
	    - from a change of that depth buffer to the next 3D paint
	      (resize, FBO change, depth clear, screen capture to the main FBO, release of the GL state).
	**/
	struct PaintedCamera
	{
		ccGLCameraParameters camera;
		bool                 stereo = false;
		bool                 valid  = false;
	};

	//! Returns the camera of the last 3D paint
	const PaintedCamera& paintedCamera() const
	{
		return m_paintedCamera;
	}

	//! View volume of the projection matrix that the paint uses
	/** \return false for a view of size 0, and for a projection that ccViewVolume::FromProjection refuses; volume is then not written
	 **/
	bool getViewVolume(ccViewVolume& volume);

	//! Computes the scale part of the model view matrix (aspect ratio and display scale)
	/** getViewVolume divides by its x and y scales. Public for the 3D mouse view (it reads the same scales).
	**/
	ccGLMatrixd computeModelViewScaleMatrix() const;

	//! World point that the ray hits in the last painted frame
	/** It uses only the painted camera and the depth buffer of that paint. It does not read the live camera.
	    The ray must fit the painted camera (ccPaintedFrameHit::RayToPixel).
	    It reads a window of depths around the pixel of the ray (ccPaintedFrameHit::WindowHalfSize) and takes the nearest one.
	    The hit is the point of the ray at that depth.
	    \warning Call it on the GUI thread only (it makes the GL context current).
	    \param origin ray origin (world)
	    \param direction ray direction (world)
	    \param aperture ray diameter, in the units of the view volume
	    \param selectionBox if not null, the hit must be inside this box
	    \param hit the hit point (not written when the result is false)
	    \return false = "no data": a call from another thread, stereo mode (of the view or of the painted frame),
	            no valid painted camera, a ray that does not fit, no depth in the window,
	            a hit behind the origin or outside the selection box
	**/
	bool hitTestPaintedFrame(const CCVector3d& origin, const CCVector3d& direction, double aperture, const ccBBox* selectionBox, CCVector3d& hit);

	//! Mouse cursor on the near plane, in world coordinates
	/** It is getNearPlanePos at the position of the cursor (QCursor::pos, doMapFromGlobal).
	    \return false when the cursor is outside the view, or the view has size 0; P is then not written
	 **/
	bool getCursorPosOnNearPlane(CCVector3d& P);

	//! Position of the widget on the near plane, in world coordinates
	/** \param localPos position in the widget (Qt coordinates, as doMapFromGlobal gives it)
	    \param P the point at window depth 0 (not written when the result is false)
	    \return false when the position is outside the view, or the view has size 0
	**/
	bool getNearPlanePos(const QPoint& localPos, CCVector3d& P);

  protected: // rendering
	// Default OpenGL functions set
	using ccQOpenGLFunctions = QOpenGLFunctions_2_1;

	//! Returns the set of OpenGL functions
	virtual ccQOpenGLFunctions* functions() const = 0;

	//! Called when the screen is resized
	void onResizeGL(int w, int h);

	//! Sets the OpenGL viewport
	void setGLViewport(const QRect& rect);
	//! Sets the OpenGL viewport (shortut)
	inline void setGLViewport(int x, int y, int w, int h)
	{
		setGLViewport(QRect(x, y, w, h));
	}

	//! Initialize the OpenGL context
	bool initialize();

	//! Releases all textures, GL lists, etc.
	void uninitializeGL();

	//! Rendering method
	void doPaintGL();

	//! Rendering method custom initialzation step (to be overridden)
	virtual bool initPaintGL()
	{
		return true;
	}
	//! Swap the OpenGL buffers if necessary (to be overridden)
	virtual void swapGLBuffers()
	{
	}

	//! Called at the very beginning of the initialization process (see initialize)
	virtual bool preInitialize(bool& firstTime)
	{
		Q_UNUSED(firstTime);
		return true;
	}
	//! Called at the very end of the initialization process (see initialize)
	virtual bool postInitialize(bool firstTime)
	{
		Q_UNUSED(firstTime);
		return true;
	}

	// On some versions of Qt, QGLWidget::renderText seems to need glColorf instead of glColorub!
	//  See https://bugreports.qt-project.org/browse/QTBUG-6217
	template <class QOpenGLFunctions>
	static void glColor3ubv_safe(QOpenGLFunctions* glFunc, const ccColor::Rgb& color)
	{
		assert(glFunc);
		glFunc->glColor3f(color.r / 255.0f,
		                  color.g / 255.0f,
		                  color.b / 255.0f);
	}

	template <class QOpenGLFunctions>
	static void glColor4ubv_safe(QOpenGLFunctions* glFunc, const ccColor::Rgba& color)
	{
		assert(glFunc);
		glFunc->glColor4f(color.r / 255.0f,
		                  color.g / 255.0f,
		                  color.b / 255.0f,
		                  color.a / 255.0f);
	}

	//! LOD state
	struct CCGLWINDOW_LIB_API LODState
	{
		LODState()
		    : inProgress(false)
		    , level(0)
		    , startIndex(0)
		    , progressIndicator(0)
		{
		}

		//! LOD display in progress
		bool inProgress;
		//! Currently rendered LOD level
		unsigned char level;
		//! Currently rendered LOD start index
		unsigned startIndex;
		//! Currently LOD progress indicator
		unsigned progressIndicator;
		//! The LOD cycle of the level (#215): draw3D takes a new one at each level-0 frame, the later levels keep it
		ccLODCycle cycle;
	};

	//! Stereo rendering pass
	enum StereoRenderingPass
	{
		MONO_OR_LEFT_RENDERING_PASS = 0,
		RIGHT_RENDERING_PASS        = 1
	};

	//! Proof that a paint of the view tested the pending auto-pick request at its start (#73)
	/** Only beginAutoPickPaint builds one, and it tests the pending request first. It cannot be copied or kept.
	    A 3D pass needs one to change the asynchronous state of the auto-pick (AutoPickAsync): to start a request,
	    or to say which pass waits for the pending one. A render that is no paint of the view (screen capture)
	    has none, so it cannot change that state.
	**/
	class AutoPickPaintTurn;

	//! Proof that a 3D pass of a paint of the view takes the asynchronous read of the auto-pick (#83)
	/** Only autoPickAfterScene builds one, from the proof of the paint, and only when the pass is mono, not in capture
	    mode, and the asynchronous read is on. The functions of AutoPickAsync that a 3D pass calls take one. So a pass
	    with the synchronous read (stereo, capture mode, asynchronous read off, screen capture) cannot change the
	    asynchronous state: a pass that waits for the pending request still waits after it.
	**/
	class AutoPickAsyncPass;

	//! The place of a paint of the view in the order of its paints (#266)
	/** Only the proof of a paint (AutoPickPaintTurn) makes one: each proof has the next number. No code builds one
	    from a count, so no code gives an older paint the number of a newer one.
	**/
	class AutoPickPaintNumber;

	//! The end of a request of the auto-pick: what the read found, and the number of the paint that started it (#266)
	/** Only the asynchronous state (AutoPickAsync::poll) builds one, with the number that the request holds since its start.
	 **/
	class AutoPickEnd;

	//! A point that the auto-pick gives to the pivot, with the number of the paint that it comes from (#266)
	/** No code builds one from a point alone: the point of a synchronous read comes with the proof of its paint, the
	    point of a request with the end of that request. applyAutoPickPivot takes this type only, and the point in
	    it is read only through the comparison of the paints (AutoPickNewest::take).
	**/
	class AutoPickPoint;

	//! Rendering params
	struct RenderingParams
	{
		// Next LOD state
		LODState nextLODState;

		// Current pass
		StereoRenderingPass pass = MONO_OR_LEFT_RENDERING_PASS;

		// 2D background
		bool drawBackground  = true;
		bool clearDepthLayer = true;
		bool clearColorLayer = true;

		// 3D central layer
		bool draw3DPass  = true;
		bool useFBO      = false;
		bool draw3DCross = false;

		// 2D foreground
		bool drawForeground = true;

		//! Candidate pivot point(s) (will be used when the mouse is released)
		/** Up to 2 candidates, if stereo mode is enabled **/
		CCVector3d autoPivotCandidates[2];
		bool       hasAutoPivotCandidates[2] = {false, false};

		//! The proof of the paint that owns the pass (doPaintGL sets it). None: the pass is no paint of the view.
		const AutoPickPaintTurn* autoPickTurn = nullptr;
	};

	//! Draws the background layer
	/** Background + 2D background objects
	 **/
	void drawBackground(CC_DRAW_CONTEXT& context, RenderingParams& params);

	//! Draws the main 3D layer
	void draw3D(CC_DRAW_CONTEXT& context, RenderingParams& params);

	//! Starts the frame of the GPU memory residency of this paint, at its first 3D pass only (#112)
	/** A new frame of the residency for this view, the focus setting, then the limit from the setting.
	    The second eye of a stereo paint is the same frame.
	**/
	void beginResidencyFrame(QOpenGLFunctions_2_1* glFunc);

	//! Ends the frame that beginResidencyFrame started, after the last 3D pass of the paint (no effect when none started)
	/** Each eviction target that no draw served gives back its buffers now (ccGLMemoryResidency::releaseRequested).
	    Then, while the residency has work left for this view (ccGLMemoryResidency::settlingIn: an eviction takes one
	    paint, the build of the asker the next one), the view asks for one more 3D paint, with no input. At most
	    MaxSettlePaints of them in a row; a redraw() starts a new count.
	**/
	void endResidencyFrame();

	//! The most paints in a row that endResidencyFrame asks for (a bound for a residency that does not settle)
	static constexpr int MaxSettlePaints = 8;

	//! The end of redraw(): the 3D layer is out of date (unless only2D), and a paint is requested (no LOD reset, no new count)
	void requestPaint(bool only2D);

	//! Draws the foreground layer
	/** 2D foreground objects / text
	 **/
	void drawForeground(CC_DRAW_CONTEXT& context, RenderingParams& params);

	//! Renders the next L.O.D. level
	void renderNextLODLevel();

	//! Full rendering pass (drawBackground + draw3D + drawForeground)
	void fullRenderingPass(CC_DRAW_CONTEXT& context, RenderingParams& params);

	//! Draws pivot point symbol in 3D
	void drawPivot();

	//! Draws the sphere of the pivot symbol, with the sun light (#210)
	/** The one draw of the sphere: the GPU cache draw and the display list (the backup) both come here,
	    so they have the same GL state and the same sphere (see drawPivot).
	    \param sphere the sphere of the symbol
	    \param intoDisplayList whether a display list is being compiled: the sphere then draws with glBegin (CC_NO_SHADER);
	           else the sphere draws from its mesh GPU cache (ccGenericMesh picks the path)
	**/
	void drawPivotSphere(ccSphere& sphere, bool intoDisplayList);

	//! Releases the GL objects of the pivot symbol: its display lists and the GPU buffers of its sphere
	/** The next draw of the symbol builds them again. Call it with the GL context of the view current.
	    \param glFunc the GL functions (nullptr: the display list of the circles is forgotten, not deleted)
	**/
	void releasePivotSymbol(ccQOpenGLFunctions* glFunc);

  protected: // other methods
	// Qt-equivalent shortcuts
	virtual QSurfaceFormat getSurfaceFormat() const        = 0;
	virtual void           doSetMouseTracking(bool enable) = 0;
	virtual void           doShowFullScreen()              = 0;
	virtual void           doShowNormal()                  = 0;

	void processMousePressEvent(QMouseEvent* event);
	void processMouseDoubleClickEvent(QMouseEvent* event);
	void processMouseMoveEvent(QMouseEvent* event);
	void processMouseReleaseEvent(QMouseEvent* event);
	void processWheelEvent(QWheelEvent* event);

	//! Converts the wheel rotation of a modifier + wheel action to a number of steps (one per wheel notch)
	int modifierWheelSteps(const QWheelEvent* event, Qt::KeyboardModifiers modifiers);

	//! Enables stereo display mode (advanced mode)
	bool enableStereoMode(const StereoParams& params, bool needSecondFBO, bool needAutoRefresh);

	//! Action when a 'drag' event is received
	void doDragEnterEvent(QDragEnterEvent* event);

	//! Action when a 'drop' event is received
	void doDropEvent(QDropEvent* event);

	//! Reacts to the itemPickedFast signal
	void onItemPickedFast(ccHObject* pickedEntity, int pickedItemIndex, int x, int y);

	//! Checks for scheduled redraw
	void checkScheduledRedraw();

	//! Performs standard picking at the last clicked mouse position (see m_lastMousePos)
	void doPicking();

	//! Binds an FBO or releases the current one (if input is nullptr)
	/** This method must be called instead of the FBO's own 'start' and 'stop' methods
	    so as to properly handle the interactions with QOpenGLWidget's own FBO.
	**/
	bool bindFBO(ccFrameBufferObject* fbo);

	// these methods are now protected to prevent issues with Retina or other high DPI displays
	//(see glWidth(), glHeight(), qtWidth(), qtHeight(), qtSize(), glSize()
	virtual int   width() const  = 0;
	virtual int   height() const = 0;
	virtual QSize size() const   = 0;

	//! Returns the current (OpenGL) view matrix
	/** Warning: may be different from the 'view' matrix returned by getBaseViewMat.
	    Will call automatically updateModelViewMatrix if necessary.
	**/
	const ccGLMatrixd& getModelViewMatrix();
	//! Returns the current (OpenGL) projection matrix
	/** Will call automatically updateProjectionMatrix if necessary.
	 **/
	const ccGLMatrixd& getProjectionMatrix();

	//! Processes the clickable items
	/** \return true if an item has been clicked
	 **/
	bool processClickableItems(int x, int y);

	//! Sets current font size
	/** Warning: only used internally.
	    Change 'defaultFontSize' with setDisplayParameters instead!
	**/
	void setFontPointSize(int pixelSize);

	virtual GLuint defaultQtFBO() const = 0;

	//! Computes the model view matrix
	ccGLMatrixd computeModelViewMatrix() const;

	//! Optional output metrics (from computeProjectionMatrix)
	struct ProjectionMetrics;

	//! Computes the projection matrix
	/** \param[in]  withGLfeatures whether to take additional elements (pivot symbol, custom light, etc.) into account or not
	    \param[out] metrics [optional] output other metrics (Znear and Zfar, etc.)
	    \param[out] eyeOffset [optional] eye offset (for stereo display)
	**/
	ccGLMatrixd computeProjectionMatrix(bool               withGLfeatures,
	                                    ProjectionMetrics* metrics   = nullptr,
	                                    double*            eyeOffset = nullptr) const;
	void        updateModelViewMatrix();
	void        updateProjectionMatrix();
	void        setStandardOrthoCenter();
	void        setStandardOrthoCorner();

	// Lights controls (OpenGL scripts)
	void glSetSunLightParameters(ccQOpenGLFunctions* glFunc);
	void glEnableSunLight(ccQOpenGLFunctions* glFunc);
	void glDisableSunLight(ccQOpenGLFunctions* glFunc);
	void glSetCustomLightParameters(ccQOpenGLFunctions* glFunc);
	void glEnableCustomLight(ccQOpenGLFunctions* glFunc);
	void glDisableCustomLight(ccQOpenGLFunctions* glFunc);
	void drawCustomLight();

	//! Picking parameters
	struct PickingParameters
	{
		//! Default constructor
		PickingParameters(PICKING_MODE _mode          = NO_PICKING,
		                  int          _centerX       = 0,
		                  int          _centerY       = 0,
		                  int          _pickWidth     = 5,
		                  int          _pickHeight    = 5,
		                  bool         _pickInSceneDB = true,
		                  bool         _pickInLocalDB = true)
		    : mode(_mode)
		    , centerX(_centerX)
		    , centerY(_centerY)
		    , pickWidth(_pickWidth)
		    , pickHeight(_pickHeight)
		    , pickInSceneDB(_pickInSceneDB)
		    , pickInLocalDB(_pickInLocalDB)
		{
		}

		PICKING_MODE mode;
		int          centerX;
		int          centerY;
		int          pickWidth;
		int          pickHeight;
		bool         pickInSceneDB;
		bool         pickInLocalDB;
	};

	//! Starts picking process
	/** \param params picking parameters
	 **/
	void startPicking(PickingParameters& params);

	//! Performs the picking with OpenGL (color-based)
	void startOpenGLPicking(const PickingParameters& params);

	//! Starts OpenGL picking process
	void startCPUBasedPointPicking(const PickingParameters& params);

	//! Processes the picking process result and sends the corresponding signal
	void processPickingResult(const PickingParameters&       params,
	                          ccHObject*                     pickedEntity,
	                          int                            pickedItemIndex,
	                          const CCVector3*               nearestPoint   = nullptr,
	                          const CCVector3d*              nearestPointBC = nullptr, // barycentric coordinates
	                          const std::unordered_set<int>* selectedIDs    = nullptr);

	//! Updates currently active items list (m_activeItems)
	/** The items must be currently displayed in this context
	    AND at least one of them must be under the mouse cursor.
	**/
	void updateActiveItemsList(const QPointF& position, bool extendToSelectedLabels = false);

	//! Currently active items
	/** Active items can be moved with mouse, etc.
	 **/
	std::unordered_set<ccInteractor*> m_activeItems;

	//! Inits FBO (frame buffer object)
	bool initFBO(int w, int h);
	//! Inits FBO (safe)
	bool initFBOSafe(ccFrameBufferObject*& fbo, int w, int h);
	//! Releases any active FBO
	void removeFBO();
	//! Releases any active FBO (safe)
	void removeFBOSafe(ccFrameBufferObject*& fbo);

	//! Inits active GL filter (advanced shader)
	bool initGLFilter(int w, int h, bool silent = false);
	//! Releases active GL filter
	void removeGLFilter();

	//! Converts a given (mouse) position in pixels to an orientation
	/** The orientation vector origin is the current pivot point!
	 **/
	CCVector3d convertMousePositionToOrientation(const QPointF& position);

	//! Draws the 'hot zone' (+/- icons for point size), 'leave bubble-view' button, etc.
	void drawClickableItems(int xStart, int& yStart);

	// Graphical features controls
	void drawCross();
	void drawTrihedron();
	void drawScale(const ccColor::Rgbub& color);

	//! Disables current LOD rendering cycle
	void stopLODCycle();

	//! Schedules a full redraw
	/** Any previously scheduled redraw will be cancelled.
	    \warning The redraw will be cancelled if redraw/update is called before.
	    \param maxDelay_ms the maximum delay for the call to redraw (in ms)
	**/
	void scheduleFullRedraw(unsigned maxDelay_ms);

	//! Cancels any scheduled redraw
	/** See ccGLWindowInterface::scheduleFullRedraw.
	 **/
	void cancelScheduledRedraw();

	//! Logs a GL error
	/** Logs a warning or error message corresponding to the input GL error.
	    If error == GL_NO_ERROR, nothing is logged.

	    \param error GL error code
	    \param context name of the method/object that catched the error
	**/
	static void LogGLError(GLenum error, const char* context);

	//! Logs a GL error (shortcut)
	void logGLError(const char* context) const;

	//! Toggles auto-refresh mode
	void toggleAutoRefresh(bool state, int period_ms = 0);

	//! Returns the (relative) depth value at a given pixel position (synchronous read: waits for the GPU)
	/** \return the (relative) depth or 1.0 if none is defined
	 **/
	GLfloat getGLDepth(int x, int y, bool extendToNeighbors = false);

	//! Returns the approximate 3D position of the clicked pixel (synchronous read: waits for the GPU)
	bool getClick3DPos(int x, int y, CCVector3d& P3D);

	//! Whether an auto-pick request waits for its depth (the tests read it)
	bool autoPickRequestPending() const;

	//! Whether a 3D pass got no request because one was pending (a new pass follows when it ends; the tests read it)
	bool autoPickPassSkipped() const;

	//! Fills the fields of the camera parameters that are not matrices (viewport, pixel size, projection mode...)
	/** It reads members only: it starts no computation on the scene.
	**/
	void getGLCameraScalars(ccGLCameraParameters& params) const;


	//! Returns the nearest (relative) depth in a window of pixels of the 3D layer
	/** The window is (2 * halfSize + 1) pixels per side around (x, y), clipped to 'bounds'.
	    The read is synchronous (no PBO).
	    \param x pixel X (GL coordinates)
	    \param y pixel Y (GL coordinates)
	    \param halfSize half size of the window (at most ccPaintedFrameHit::MaxHalfSize)
	    \param bounds limits of the window (GL coordinates)
	    \return the nearest depth or 1.0 if none is defined
	**/
	GLfloat getNearestGLDepth(int x, int y, int halfSize, const QRect& bounds);

	//! Computes the default increment (for moving the perspective camera, the cutting planes, etc.)
	double computeDefaultIncrement() const;

	bool processEvents(QEvent* evt);

	//! Stops frame rate test
	void stopFrameRateTest();

	//! Returns whether the frame rate test is in progress or not
	bool isFrameRateTestInProgress();

	//! Updates the frame rate test
	/** \return whether the frame rate test is in progress or not
	 **/
	void updateFrameRateTest();

	//! Turns the view by one step of the frame-rate tests (both tests use it)
	void turnViewForFrameRateTest();

	//! startLODFrameRateTest with other durations, and another clock (the tests use short durations, and a clock that they step)
	void startLODFrameRateTest(std::int64_t movingMs, std::int64_t stillTimeoutMs, ccLODFrameRateTest::Clock clock = {});

	//! Why the LOD frame-rate test cannot start now (empty: it can)
	QString lodFrameRateTestRefusal() const;

	//! The facts of this view for the check of the LOD frame-rate test (the one place that reads them)
	ccLODFrameRateTestSceneFacts lodFrameRateTestSceneFacts() const;

	//! The scene of this view for the LOD frame-rate test: what the view shows, and how (the one place that reads it)
	/** Not the view parameters (the test has them apart). A change of one of these values during a test is a change
	    from outside: the view changes none of them by itself.
	    The state of the objects comes from the member lists of ccLODFrameRateTestObjectState (#264, #280); the state
	    of the view from the list of its own data members (ccLODFrameRateTestViewMembers.h, #280).
	**/
	ccStateSnapshot lodFrameRateTestScene() const;

	//! A turn of the timer of the LOD frame-rate test (both phases: the test reads its clock at each turn)
	void onLODFrameRateTestTimerTurn();

	//! Updates the LOD frame-rate test after a paint
	/** \param lodPassPainted whether the paint drew an LOD pass
	    \param fullPicture whether the LOD cycle reported the full picture in this paint
	**/
	void updateLODFrameRateTest(bool lodPassPainted, bool fullPicture);

	//! Does the step that the LOD frame-rate test answered to an event
	/** \param insidePaint whether the event is a paint (the end of the test redraws: it then waits for the end of the paint)
	 **/
	void doLODFrameRateTestStep(ccLODFrameRateTest::Step step, bool insidePaint);

	//! Ends the LOD frame-rate test for a step: now, or after the paint that runs
	void endLODFrameRateTest(ccLODFrameRateTest::Stop cause, bool insidePaint);

	//! Ends the LOD frame-rate test: logs its line, restores the view (nothing when no test runs)
	/** The one exit of a test: every end comes here.
	 **/
	void stopLODFrameRateTest(ccLODFrameRateTest::Stop cause);

  protected: // members
	//! Unique ID
	int m_uniqueID;

	//! Initialization state
	bool m_initialized;

	//! Trihedron GL list
	GLuint m_trihedronGLList;

	//! Pivot symbol GL list: the 3 circles and the 3 axis lines
	GLuint m_pivotGLList;
	//! Pivot symbol GL list: the sphere, drawn with glBegin (#210)
	/** The backup of m_pivotSphere: it draws when "Use VBOs" is off or the mesh GPU caches are off.
	    It has the fixed-function look; the GPU cache draw has the look of the mesh shader (owner ruling of 2026-12-03).
	    The list is of the GL context that made it: the type gives no way to its name in another context (#276).
	 **/
	ccGLContextDisplayList m_pivotSphereList;
	//! Sphere of the pivot symbol, while it draws from its mesh GPU cache (null while the display list draws; #210)
	/** Its radius depends on the size of the view: releasePivotSymbol deletes it with the display lists.
	 **/
	std::unique_ptr<ccSphere> m_pivotSphere;

	//! Viewport parameters (zoom, etc.)
	ccViewportParameters m_viewportParams;
	//! Projection center offset in normalized screen coordinates (+X right, +Y up)
	QPointF m_projectiveViewportCenterOffset;

	//! Last mouse position
	QPointF m_lastMousePos;

	//! Complete visualization matrix (GL style - double version)
	ccGLMatrixd m_viewMatd;
	//! Whether the model veiw matrix is valid (or need to be recomputed)
	bool m_validModelviewMatrix;
	//! Projection matrix (GL style - double version)
	ccGLMatrixd m_projMatd;
	//! Whether the projection matrix is valid (or need to be recomputed)
	bool m_validProjectionMatrix;
	//! Bounding-box of the currently visible objects (updated by computeProjectionMatrix)
	ccBBox m_visibleObjectsBBox;

	//! GL viewport
	QRect m_glViewport;

	//! Whether L.O.D. (level of detail) is enabled or not
	bool m_LODEnabled;
	//! Whether the display should be refreshed on next call to 'refresh'
	bool m_shouldBeRefreshed;
	//! Whether the mouse (cursor) has moved after being pressed or not
	bool m_mouseMoved;
	//! Whether the mouse is currently pressed or not
	bool m_mouseButtonPressed;
	//! Whether this 3D window can be closed by the user or not
	bool m_unclosable;
	//! Current intercation flags
	INTERACTION_FLAGS m_interactionFlags;
	//! Current picking mode
	PICKING_MODE m_pickingMode;
	//! Whether picking mode is locked or not
	bool m_pickingModeLocked;

	//! Display capturing mode options
	struct CCGLWINDOW_LIB_API CaptureModeOptions
	{
		//! Default constructor
		CaptureModeOptions()
		    : enabled(false)
		    , zoomFactor(1.0f)
		    , renderOverlayItems(false)
		{
		}

		bool  enabled;
		float zoomFactor;
		bool  renderOverlayItems;
	};

	//! Display capturing mode options
	CaptureModeOptions m_captureMode;

	//! Temporary Message to display in the lower-left corner
	struct CCGLWINDOW_LIB_API MessageToDisplay
	{
		MessageToDisplay()
		    : messageValidity_sec(0)
		    , position(LOWER_LEFT_MESSAGE)
		    , type(CUSTOM_MESSAGE)
		{
		}

		//! Message
		QString message;
		//! Message end time (sec)
		qint64 messageValidity_sec;
		//! Message position on screen
		MessagePosition position;
		//! Message type
		MessageType type;
	};

	//! List of messages to display
	std::list<MessageToDisplay> m_messagesToDisplay;

	//! Last click time (msec)
	qint64 m_lastClickTime_ticks;

	//! Sun light position
	/** Relative to screen.
	 **/
	float m_sunLightPos[4];
	//! Whether sun light is enabled or not
	bool m_sunLightEnabled;

	//! Custom light position
	/** Relative to object.
	 **/
	float m_customLightPos[4];
	//! Whether custom light is enabled or not
	bool m_customLightEnabled;

	//! Clickable item
	struct CCGLWINDOW_LIB_API ClickableItem
	{
		enum Role
		{
			NO_ROLE,
			INCREASE_POINT_SIZE,
			DECREASE_POINT_SIZE,
			INCREASE_LINE_WIDTH,
			DECREASE_LINE_WIDTH,
			LEAVE_BUBBLE_VIEW_MODE,
			LEAVE_FULLSCREEN_MODE,
		};

		ClickableItem()
		    : role(NO_ROLE)
		{
		}
		ClickableItem(Role _role, QRect _area)
		    : role(_role)
		    , area(_area)
		{
		}

		Role  role;
		QRect area;
	};

	//! Currently displayed clickable items
	std::vector<ClickableItem> m_clickableItems;

	//! Whether clickable items are visible (= mouse over) or not
	bool m_clickableItemsVisible;

	//! Currently active shader
	ccShader* m_activeShader;
	//! Whether shaders are enabled or not
	bool m_shadersEnabled;

	//! Currently active FBO (frame buffer object)
	ccFrameBufferObject* m_activeFbo;
	//! First default FBO (frame buffer object)
	ccFrameBufferObject* m_fbo;
	//! Second default FBO (frame buffer object) - used for stereo rendering
	ccFrameBufferObject* m_fbo2;
	//! Picking FBO (frame buffer object)
	ccFrameBufferObject* m_pickingFbo;
	//! Whether to always use FBO or only for GL filters
	bool m_alwaysUseFBO;
	//! Whether FBO should be updated (or simply displayed as a texture = faster!)
	bool m_updateFBO;

	// Color ramp shader
	ccColorRampShader* m_colorRampShader;
	// Custom rendering shader (OpenGL 3.3+)
	ccShader* m_customRenderingShader;

	//! Active GL filter
	ccGlFilter* m_activeGLFilter;
	//! Whether GL filters are enabled or not
	bool m_glFiltersEnabled;

	//! Window own DB
	ccHObject* m_winDBRoot;

	//! CC main DB
	ccHObject* m_globalDBRoot;

	//! Default font
	QFont m_font;

	//! Pivot symbol visibility
	PivotVisibility m_pivotVisibility;

	//! Whether pivot symbol should be shown or not
	bool m_pivotSymbolShown;

	//! Whether rectangular picking is allowed or not
	bool m_allowRectangularEntityPicking;

	//! Rectangular picking polyline
	ccPolyline* m_rectPickingPoly;

	//! Overridden display parameter
	ccGui::ParamStruct m_overriddenDisplayParameters;

	//! Whether display parameters are overidden for this window
	bool m_overriddenDisplayParametersEnabled;

	//! Whether to display the scale bar
	bool m_showScale;

	//! Whether to display the trihedron
	bool m_showTrihedron;

	//! Whether initialization should be silent or not (i.e. no message to console)
	bool m_silentInitialization;

	//! Bubble-view mode state
	bool m_bubbleViewModeEnabled;
	//! Bubble-view mode f.o.v. (degrees)
	float m_bubbleViewFov_deg;
	//! Pre-bubble-view camera parameters (backup)
	ccViewportParameters m_preBubbleViewParameters;

	//! Current LOD state
	LODState m_currentLODState;

	//! LOD refresh signal sent
	bool m_LODPendingRefresh;
	//! LOD refresh signal should be ignored
	bool m_LODPendingIgnore;

	//! Statistics of the last paint (reset at each paint; filled only when ccGLDrawStats::IsEnabled())
	ccGLDrawStats m_lastDrawStats;

	//! The LOD frame-rate test in progress (none: no test)
	std::unique_ptr<ccLODFrameRateTest> m_lodFrameRateTest;
	//! Result of the last LOD frame-rate test of this view (the tests read it)
	std::optional<ccLODFrameRateTestResult> m_lastLODFrameRateTestResult;

	//! Internal timer
	QElapsedTimer m_timer;

	//! Touch event in progress
	bool m_touchInProgress;
	//! Touch gesture initial distance
	qreal m_touchBaseDist;

	//! Wheel rotation of the current modifier + wheel action not turned into steps yet (in degrees)
	float m_modifierWheelRotation_deg;
	//! Keyboard modifiers of the current modifier + wheel action
	Qt::KeyboardModifiers m_modifierWheelModifiers;
	//! Timestamp of the last event of the current modifier + wheel action (in ms)
	quint64 m_modifierWheelTimestamp;

	//! Scheduler timer
	QTimer m_scheduleTimer;
	//! Scheduled full redraw (no LOD)
	qint64 m_scheduledFullRedrawTime;

	//! Seterovision mode parameters
	StereoParams m_stereoParams;

	//! Whether seterovision mode is enabled or not
	bool m_stereoModeEnabled;

	//! Whether this paint started a frame of the GPU memory residency (beginResidencyFrame) that is not ended yet
	bool m_residencyFrameOpen = false;

	//! The paints that endResidencyFrame asked for since the last redraw()
	int m_settlePaints = 0;

	//! Former parent object (for exclusive full-screen display)
	QWidget* m_formerParent;

	//! Wether exclusive full screen is enabled or not
	bool m_exclusiveFullscreen;

	//! Former geometry (for exclusive full-screen display)
	QByteArray m_formerGeometry;

	//! Debug traces visibility
	bool m_showDebugTraces;

	//! Picking radius (pixels)
	int m_pickRadius;

	QOpenGLExtraFunctions m_glExtFunc;

	//! Whether FBO support is on
	bool m_glExtFuncSupported;

	//! Auto-refresh mode
	bool m_autoRefresh;
	//! Auto-refresh timer
	QTimer m_autoRefreshTimer;

	//! Hot zone
	HotZone* m_hotZone;

	//! Whether to display the coordinates of the point below the cursor position
	bool m_showCursorCoordinates;

	//! Whether the pivot point is automatically picked at the center of the screen (when possible)
	bool m_autoPickPivotAtCenter;

	//! When the auto-pick moves the pivot. Only autoPickTarget uses it.
	AutoPickPivotMode m_autoPickPivotMode;

	//! Deferred picking
	QTimer m_deferredPickingTimer;

	//! Ignore next mouse release event
	bool m_ignoreMouseReleaseEvent;

	//! Wheter the rotation axis is locked or not
	bool m_rotationAxisLocked;
	//! Locked rotation axis
	CCVector3d m_lockedRotationAxis;
	//! Locked rotation angle
	double m_lockedRotationAngle_rad;
	//! Locked rotation orthogonal angle
	double m_lockedRotationOrthoAngle_rad;
	//! Locked rotation base matrix
	ccGLMatrixd m_lockedRotationBaseMat;

	//! Shared texture type
	using SharedTexture = QSharedPointer<QOpenGLTexture>;

	//! Reserved textures (for renderText)
	QMap<uint16_t, SharedTexture> m_uniqueTextures;

	//! Texture pool (for renderText)
	std::vector<SharedTexture> m_texturePool;

	//! Last texture pool index
	size_t m_texturePoolLastIndex;

	//! Whether to near and far clipping planes are enabled or not
	bool m_clippingPlanesEnabled;

	//! Default mouse cursor
	Qt::CursorShape m_defaultCursorShape;

	//! Signal emitter
	ccGLWindowSignalEmitter* m_signalEmitter;

	//! Display scale
	CCVector2d m_displayScale;

  private: // auto-pick of the pivot at the view centre (#73)
	//! Binds the buffer that holds the depths of the 3D layer, for the life of the object
	/** The main FBO if there is one, else the buffer that is bound. The destructor binds the former FBO again.
	 **/
	class DepthSourceBinding;

	//! The auto-pick step of a 3D pass, after the scene and before the pivot symbol (draw3D)
	/** The one place that chooses the read of the pass, and the only builder of AutoPickAsyncPass:
	    a pass of a paint of the view (renderingParams.autoPickTurn), mono, not in capture mode, asynchronous read on:
	    the asynchronous step (asyncAutoPickAfterScene).
	    Any other pass (stereo, capture mode, asynchronous read off, or no proof: screen capture): the synchronous
	    read (syncAutoPick), and no change of the asynchronous state.
	**/
	void autoPickAfterScene(CC_DRAW_CONTEXT& CONTEXT, RenderingParams& renderingParams);

	//! The auto-pick step of a 3D pass with the asynchronous read
	/** Starts a request (startAutoPickRequest) when the frame ends its LOD cycle, the mouse does not move the view,
	    and no request is pending (AutoPickAsync::claim). Asynchronous read not supported: the synchronous read (syncAutoPick).
	**/
	void asyncAutoPickAfterScene(const AutoPickAsyncPass& pass, CC_DRAW_CONTEXT& CONTEXT, RenderingParams& renderingParams);

	//! The synchronous read of the centre pixel (as before #73): a pivot candidate of the pass (autoPickTarget)
	void syncAutoPick(CC_DRAW_CONTEXT& CONTEXT, RenderingParams& renderingParams);

	//! The asynchronous state of the auto-pick (defined below)
	class AutoPickAsync;

	//! The order of the points that the pivot takes from the auto-pick (defined below)
	class AutoPickNewest;

	//! Proof that no request is pending for the newest pass (defined below)
	class AutoPickNoRequest;

	//! Starts the request of the centre pixel of the main FBO (if any), with the camera of the frame in it
	/** \param noRequest the proof that no request is pending (AutoPickAsync::claim)
	    \return false when the asynchronous read is not supported (no PBO or no query)
	**/
	bool startAutoPickRequest(AutoPickNoRequest&& noRequest, const ccGLCameraParameters& camera, ccGLDrawStats* stats);

	//! Caller of pollAutoPickRequest
	enum class AutoPickPollSite
	{
		PaintStart, //!< the start of a paint, before its 3D layer
		Timer       //!< the poll timer (no paint)
	};

	//! The start of a paint of the view, before its first draw: tests the pending request (pollAutoPickRequest)
	/** \return the proof for the passes of this paint (RenderingParams::autoPickTurn)
	 **/
	AutoPickPaintTurn beginAutoPickPaint(ccGLDrawStats* stats);

	//! Tests the pending request without waiting. Ready: gives its point to the pivot (autoPickTarget, applyAutoPickPivot).
	/** The start of each paint (beginAutoPickPaint) and the poll timer call it. 'stats' gets the poll time.
	    When the request ends and a newer 3D pass got none (AutoPickEnd::passWaited), the 3D layer is
	    deprecated, so a new pass starts the request of the camera of that time: the paint that polls
	    draws it (PaintStart), or a redraw is asked (Timer).
	**/
	void pollAutoPickRequest(ccGLDrawStats* stats, AutoPickPollSite site);

	//! The poll timer: makes the context current and polls
	void onAutoPickPollTimer();

	//! The point that a finished read of the centre pixel gives to the pivot (#236)
	/** The one place that uses the mode (m_autoPickPivotMode). Both reads end here: the synchronous one
	    (syncAutoPick) and the asynchronous one (pollAutoPickRequest).
	    \param picked whether the read found an object at the centre pixel ('P' is then its point)
	    \param P the point for the pivot: the picked one, or (mode Always) the point of the centre ray at the
	             window depth of the current pivot, with the current camera
	    \return false when the pivot stays: no object and mode OnlyOnObject, or mode Always and the current
	            pivot has no window depth in 0..1 (behind the camera, or outside the depth range)
	**/
	bool autoPickTarget(bool picked, CCVector3d& P);

	//! Sets an auto-picked point as the pivot, when the auto-pick is on and the mouse does not move the view
	/** The only place that gives a point of the auto-pick to the pivot. A point of an older paint than the last
	    point that the pivot took is dropped (AutoPickNewest::take): the pivot comes from the newest paint that gave
	    a point (#266). So the point of a request that ends after a newer synchronous read changes nothing.
	**/
	void applyAutoPickPivot(const AutoPickPoint& point);

	//! Drops the pending request (resize, FBO change, release of the GL state)
	void cancelAutoPickRequest();

	//! The centre pixel of the view (GL pixels, origin: upper left, as getClick3DPos takes it)
	QPoint autoPickPixel() const;

	//! GL row (origin: lower left) of a pixel row of the view (origin: upper left)
	int toGLRow(int y) const;

  protected: // auto-pick: the proofs of a paint and of its pass, and the point for the pivot (declared with RenderingParams)
	class AutoPickPaintNumber
	{
	  public:
		//! Whether this paint came before 'other'
		bool olderThan(const AutoPickPaintNumber& other) const
		{
			return m_value < other.m_value;
		}

	  private:
		//! The only builder: each proof of a paint takes the next number
		friend class AutoPickPaintTurn;

		explicit AutoPickPaintNumber(std::uint64_t value)
		    : m_value(value)
		{
		}

		std::uint64_t m_value;
	};

	class AutoPickPaintTurn
	{
	  public:
		AutoPickPaintTurn(const AutoPickPaintTurn&)            = delete;
		AutoPickPaintTurn& operator=(const AutoPickPaintTurn&) = delete;

		//! The number of the paint: larger than the number of every paint before it
		AutoPickPaintNumber number() const
		{
			return m_number;
		}

	  private:
		//! The only builder: it tests the pending request first
		friend AutoPickPaintTurn ccGLWindowInterface::beginAutoPickPaint(ccGLDrawStats* stats);

		//! Takes the next number (NextNumber). User-provided, so the type is no aggregate: "AutoPickPaintTurn{}" builds none
		AutoPickPaintTurn();

		//! The next number of the process (the paints of one view get growing numbers); the count is inside the function
		static std::uint64_t NextNumber();

		AutoPickPaintNumber m_number;
	};

	class AutoPickAsyncPass
	{
	  public:
		AutoPickAsyncPass(const AutoPickAsyncPass&)            = delete;
		AutoPickAsyncPass& operator=(const AutoPickAsyncPass&) = delete;

		//! The number of the paint of the pass: a request that the pass starts holds it
		AutoPickPaintNumber paint() const
		{
			return m_paint;
		}

	  private:
		//! The only builder: it chooses the read of the pass first
		friend void ccGLWindowInterface::autoPickAfterScene(CC_DRAW_CONTEXT& CONTEXT, RenderingParams& renderingParams);

		//! From the proof of the paint: a render that is no paint of the view has no pass of this kind
		explicit AutoPickAsyncPass(const AutoPickPaintTurn& turn)
		    : m_paint(turn.number())
		{
		}

		AutoPickPaintNumber m_paint;
	};

	class AutoPickEnd
	{
	  public:
		//! Whether the read found an object at the pixel (point() is then its point)
		bool picked() const
		{
			return m_picked;
		}

		//! The point of the object at the pixel, with the camera of the paint that started the request
		const CCVector3d& point() const
		{
			return m_point;
		}

		//! Whether a newer 3D pass got no request because this one was pending: a new pass must follow
		bool passWaited() const
		{
			return m_passWaited;
		}

	  private:
		//! The only builder (AutoPickAsync::poll)
		friend class AutoPickAsync;
		//! Reads the paint
		friend class AutoPickPoint;

		AutoPickEnd(AutoPickPaintNumber paint, bool picked, const CCVector3d& point, bool passWaited)
		    : m_paint(paint)
		    , m_picked(picked)
		    , m_point(point)
		    , m_passWaited(passWaited)
		{
		}

		AutoPickPaintNumber m_paint;
		bool                m_picked;
		CCVector3d          m_point;
		bool                m_passWaited;
	};

	class AutoPickPoint
	{
	  public:
		//! The point of the synchronous read of a paint of the view
		AutoPickPoint(const AutoPickPaintTurn& turn, const CCVector3d& point)
		    : m_paint(turn.number())
		    , m_point(point)
		{
		}

		//! The point that an ended request gives (autoPickTarget): its paint is the one that started the request
		AutoPickPoint(const AutoPickEnd& end, const CCVector3d& point)
		    : m_paint(end.m_paint)
		    , m_point(point)
		{
		}

	  private:
		//! The only reader of the point: it compares the paint first
		friend class AutoPickNewest;

		AutoPickPaintNumber m_paint;
		CCVector3d          m_point;
	};

  private: // auto-pick: the asynchronous state, and the order of the points of the pivot
	//! Proof that no request is pending for the newest pass, so the pass can start one (#83, #266)
	/** Only AutoPickAsync::claim builds one, and only when no request is pending. AutoPickAsync::start takes one, so
	    a pass starts no request over a pending one. It holds the number of the paint of the pass.
	**/
	class AutoPickNoRequest
	{
	  public:
		AutoPickNoRequest(AutoPickNoRequest&&)                 = default;
		AutoPickNoRequest(const AutoPickNoRequest&)            = delete;
		AutoPickNoRequest& operator=(const AutoPickNoRequest&) = delete;

	  private:
		//! The only builder (claim) and the only reader (start)
		friend class AutoPickAsync;

		explicit AutoPickNoRequest(AutoPickPaintNumber paint)
		    : m_paint(paint)
		{
		}

		AutoPickPaintNumber m_paint;
	};

	//! The asynchronous state of the auto-pick: the request, the paint that started it, and whether a newer 3D pass waits for its end
	/** A 3D pass changes it only with the proof that it takes the asynchronous read (AutoPickAsyncPass, built from
	    the proof of its paint): newestPass and claim take one, and start takes the proof that claim gives. The poll,
	    the cancel and the release need none.
	    'A pass waits' is a field of the record of the request: only claim sets it, and only when a request is pending
	    (#83). The record ends with the request (poll, cancel, releaseGL), and passSkipped is false with no pending request.
	**/
	class AutoPickAsync
	{
	  public:
		//! Whether a request waits for its depth
		bool pending() const
		{
			return m_read.pending();
		}

		//! The newest 3D pass of the view could start a request but one was pending (and still is)
		bool passSkipped() const
		{
			return m_read.pending() && m_request && m_request->passWaits;
		}

		//! A 3D pass with the asynchronous read begins its auto-pick step: it is the newest pass, and it waits for nothing yet
		void newestPass(const AutoPickAsyncPass&)
		{
			if (m_request)
			{
				m_request->passWaits = false;
			}
		}

		//! The newest pass asks for a request of its own
		/** A pending request is not replaced: the pass then waits for its end, and a new pass must follow that end
		    (AutoPickEnd::passWaited).
		    \return the proof that no request is pending (for start); or nothing: one is pending, and the pass waits
		**/
		[[nodiscard]] std::optional<AutoPickNoRequest> claim(const AutoPickAsyncPass& pass)
		{
			if (m_read.pending())
			{
				if (m_request)
				{
					m_request->passWaits = true;
				}
				return std::nullopt;
			}
			// the record of a request that ended with its GL objects, if any
			m_request.reset();
			return AutoPickNoRequest(pass.paint());
		}

		//! Starts the request of the newest pass (ccGLAsyncPointRead::start); the request holds the number of its paint
		bool start(AutoPickNoRequest&& noRequest, QOpenGLFunctions_2_1* gl, int x, int y, const ccGLCameraParameters& camera, ccGLDrawStats* stats)
		{
			m_request.reset();
			if (!m_read.start(gl, x, y, camera, stats))
			{
				return false;
			}
			m_request = Request{noRequest.m_paint, false};
			return true;
		}

		//! Tests the pending request without waiting (ccGLAsyncPointRead::poll)
		/** \return the end of the request, when this poll saw it: no request is pending after it, and no pass waits
		 **/
		[[nodiscard]] std::optional<AutoPickEnd> poll(QOpenGLFunctions_2_1* gl, ccGLDrawStats* stats)
		{
			CCVector3d point(0, 0, 0);
			bool       picked = false;
			switch (m_read.poll(gl, point, stats))
			{
			case ccGLAsyncPointRead::PollResult::NotPending:
			case ccGLAsyncPointRead::PollResult::NotReady:
				return std::nullopt;
			case ccGLAsyncPointRead::PollResult::NoPoint:
				break;
			case ccGLAsyncPointRead::PollResult::Point:
				picked = true;
				break;
			}

			// the request ended: its record ends with it
			std::optional<Request> request;
			request.swap(m_request);
			if (!request)
			{
				// start is the only code that makes a request pending, and it makes the record: not reached.
				// A point with no paint has no place in the order of the points, so it is dropped (debug and release)
				assert(false);
				return std::nullopt;
			}
			return AutoPickEnd(request->paint, picked, point, request->passWaits);
		}

		//! Drops the pending request; no pass waits for it any more
		void cancel()
		{
			m_read.cancel();
			m_request.reset();
		}

		//! Deletes the GL objects (ccGLAsyncPointRead::releaseGL). A pending request is dropped with them.
		void releaseGL(QOpenGLFunctions_2_1* gl)
		{
			m_read.releaseGL(gl);
			m_request.reset();
		}

	  private:
		//! What the state holds for the request since its start
		struct Request
		{
			//! The paint whose pass started the request
			AutoPickPaintNumber paint;
			//! A newer pass got no request, because this one was pending
			bool passWaits;
		};

		ccGLAsyncPointRead     m_read;
		std::optional<Request> m_request;
	};

	//! The order of the points that the pivot takes from the auto-pick: the newest paint wins (#266)
	/** The only reader of the point in an AutoPickPoint. So no code gives a point of the auto-pick to the pivot
	    without the comparison of its paint with the paint of the last point taken.
	**/
	class AutoPickNewest
	{
	  public:
		//! The point for the pivot; or nothing: the point is of an older paint than the last point taken
		/** A point that is given is the last point taken from then on.
		    Only a point that the pivot took makes an older result stale. The reason: in upstream (synchronous
		    only), a later paint with no point keeps the earlier pivot, so this reading matches upstream.
		**/
		[[nodiscard]] std::optional<CCVector3d> take(const AutoPickPoint& point)
		{
			if (m_last && point.m_paint.olderThan(*m_last))
			{
				return std::nullopt;
			}
			m_last = point.m_paint;
			return point.m_point;
		}

	  private:
		//! The paint of the last point taken (none yet: every point is taken)
		std::optional<AutoPickPaintNumber> m_last;
	};

	//! The asynchronous state of the auto-pick
	AutoPickAsync m_autoPick;

	//! The order of the points that the pivot took from the auto-pick (applyAutoPickPivot)
	AutoPickNewest m_autoPickNewest;

	//! The route of the tests to holdAutoPickPollForTest. No product file defines this type (test TestOnlyNamesGLWindow)
	friend struct ccGLWindowTestAccess;

	//! The DB roots that this view draws: its scene DB and its own DB (each may be null)
	/** The source of the walks over 'the objects of this view' (the LOD frame-rate test, #94). A new DB root of the view goes here.
	 **/
	std::array<ccHObject*, 2> dbRoots() const
	{
		return {m_globalDBRoot, m_winDBRoot};
	}

	//! Test hook: while held, polls do not test the pending request (it stays pending). Never held in the application.
	/** Private, and no class that derives from the view is a friend: held by product code, the auto-pick would stop
	    with no sign (#83). Only the tests have a route to it (ccGLWindowTestAccess).
	**/
	void holdAutoPickPollForTest(bool state);

	//! Test hook (holdAutoPickPollForTest)
	bool m_autoPickPollHeldForTest = false;

	//! Polls a pending request when no paint comes (single shot)
	QTimer m_autoPickPollTimer;

  private: // painted camera
	//! Whether the buffer that OpenGL draws to is the one that hitTestPaintedFrame reads (the main FBO)
	bool drawsToHitBuffer() const;

	//! Stores the camera of a 3D pass, if the pass draws to the main FBO
	/** draw3D is its only caller.
	**/
	void recordPaintedCamera(const ccGLMatrixd& modelViewMat, const ccGLMatrixd& projectionMat);

	//! The depths of the painted camera are not in the main FBO any more
	void invalidatePaintedCamera();

	//! Call it with each clear of the depths of the bound buffer: it clears the record if that buffer is the main FBO
	void onDepthCleared();

	//! Camera of the last 3D paint (see paintedCamera)
	/** Private: a derived class cannot write it. Only the two functions above write it.
	**/
	PaintedCamera m_paintedCamera;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(ccGLWindowInterface::INTERACTION_FLAGS);
