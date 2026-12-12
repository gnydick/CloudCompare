// ##########################################################################
// #                                                                        #
// #                               QCC_DB                                   #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU Library General Public License as       #
// #  published by the Free Software Foundation; version 2 or later of the  #
// #  License.                                                              #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

//! Draw-time benchmark of a mesh scene: cached GPU buffers against the per-frame shader path
/** Use: BenchMeshDraw <triangleCount> <frames> [mode] [full] [key=value ...]
    Without an OpenGL 2.1 context it prints "no OpenGL 2.1 compatibility context (skip)" and returns 1
    (ctest skips the smoke runs on that line), unless CC_TEST_REQUIRE_GL is "1" (then the line has no "(skip)").
    It prints four lines on stdout, one per series:
      <static|dynamic> <cached|perframe> path=<path> culling=<0|1> ms=<median> meshDrawCalls=<n> trianglesSent=<n>
          meshBlocksDrawn=<n> meshBlocksTotal=<n> meshRuns=<n> cloudDrawCalls=<n> normalLinesSent=<n> layout=<layout>
          normalLinesFromCache=<n>
    'ms' is the median time of one frame (the draw() call of every mesh; no glFinish inside the timed region).
    'path' is the draw path of every mesh in every timed frame, or "Mixed" when they differ.
    The counters are those of the last frame (ccGLDrawStats, summed over the meshes of the scene).
    cloudDrawCalls and normalLinesSent come from the vertices clouds (0 unless normals=1); normalLinesFromCache counts the
    lines that the DrawNormals program drew from the GPU buffers of the clouds (#63).
    'layout' is the cache layout of every mesh (ccGenericMesh::cacheLayout): Indexed, Expanded, or Mixed when they differ.
    'mode': a display mode name of GLTestHarness (modeName), default RGB.
    'full': glFinish goes inside the timed region (full frame time, GPU included).
    'static': nothing changes between frames. 'dynamic': before each frame, one vertex of the first mesh moves
    and pointsHaveChanged() is called.
    The first frame of each mesh series is a warm-up (the cached path builds its buffers then):
    it is left out of the median and printed on stderr. A cloud series has its own warm-up (#204, below).
    A series whose draw takes the glBegin path (Fallback) prints that path and the program goes on.
    Options (key=value, after the positional arguments):
      scene=grid|hidden30|materials16|materialsAlt|planes|trinormals|cloud   default grid
        cloud:        one cloud of <triangleCount> points (CloudFixtures::MakeCloud, colors shown), with its LOD structure
                      built before the series; needs moving=1. Two series, each one of moving level-0 frames:
                        moving <perframe|cached> path=<Cached|Old> ms=<median> pointsSent=<n> lodPasses=<n>
                      perframe: the cloud cache is off, so the frame is the LOD pass of level 0 (the slow path);
                      cached: the stride draw of the cloud cache, at most 'over' points
        grid:         MeshFixtures::MakeGrid of <triangleCount> triangles
        hidden30:     the grid, 30 % of its vertices hidden (MeshFixtures::HideVertices)
        materials16:  the grid, 16 textured materials in 16 blocks of triangles, shown (MeshFixtures::SetMaterialBlocks)
        materialsAlt: the grid, 16 textured materials alternating at each triangle, shown
        planes:       ccPlane objects (2 triangles each; <triangleCount> is not used), one color each
        trinormals:   the grid, lit, with its per-triangle normals shown (display mode TriNormals): the Expanded layout.
                      A mode argument other than TriNormals is refused.
      count=<meshes>      number of meshes of the scene, laid out side by side (default 1)
      zoom=<factor>       the view zooms toward the pivot (the centre of the scene box) by this factor (default 1:
                          the view holds the scene)
      moving=0|1          1: the camera moves (cameraMoving, decimateMeshOnMove, CC_LOD_ACTIVATED), default 0
      over=<count>        the setting "When moved, decimate meshes over" (CC_DRAW_CONTEXT::minLODTriangleCount), or
                          "... clouds over" (minLODPointCount) with scene=cloud; 1 or more; needs moving=1.
                          Default: the CC_DRAW_CONTEXT default. Both paths read it: the per-frame path decimates
                          a mesh over it; a cached mesh sends at most 'over' triangles
                          (ccGLMovingLimit: every N-th triangle, N = ceil(count / over), 'trianglesSent' shows it)
      decimate=0|1        the setting "Decimate meshes on move" (decimateMeshOnMove), or "... clouds on move"
                          (decimateCloudOnMove) with scene=cloud; needs moving=1. Default: 1 when moving=1.
                          0: a moving frame draws every triangle or point on both paths (a cloud builds no LOD structure)
      lod=0|1             the L.O.D. of the window (CC_LOD_ACTIVATED); needs moving=1. Default: 1 when moving=1.
                          0: neither mesh path decimates (both need the flag, #200); a cloud builds no LOD structure.
      culling=0|1        the cached draws skip the blocks out of view (ccGenericMesh::SetBlockCullingEnabled), default 0.
                          The per-frame series never cull. With 1, before the series, for each block size
                          (ccMeshBlockTriangles, then 16384) one line on stdout:
                            share blockTriangles=<n> zoom=<factor> blocksTotal=<n> blocksSkipped=<n> skippedShare=<fraction>
                          The blocks are ranges of each mesh's triangles in mesh order (ccBlockBoxes::ComputeTriangles),
                          summed over the meshes; a block is skipped when the view test of the view of the run rejects its
                          box (ccBlockBoxes::ViewTest::FromGLForPixels, margin TriangleMarginPixels).
      normals=0|1         1: the vertices cloud of each mesh is shown, with its normals as lines (default 0)
      cloudcache=0|1      the clouds draw from their whole-cloud GPU caches (ccGLCacheTestAccess::SetCloudCacheEnabled), default 1.
                          With normals=1: 1 draws the lines from the GPU buffers of the clouds, 0 from RAM (#63)
      vbos=0|1            the setting "Cache geometry in GPU memory" (CC_DRAW_CONTEXT::useVBOs, as the window sets it from
                          its display parameters), default 1. Every scene and every scenario accepts it. 0: no GPU cache
                          and no VBO, on any series (#237):
                            cloud: both series draw on the path Old from the arrays in RAM (the whole-cloud cache needs the
                              setting too, so the "cached" series is a second run of the same path). Each cloud line ends with
                              vbos=<0|1> vboBytes=<n> fromRam=<0|1>: vboBytes is ccPointCloud::vboSize() after the last frame;
                              fromRam is 1 when every frame of the series (warm-up and timed) drew on the path Old with no
                              VBO held. With vbos=0, a series with fromRam=0 is an error: a message on stderr, exit code 1.
                            mesh: the cached series leave the cache ('path' names the path that ran).
      tablechange=0|1     1: a fifth series, "table cached": before each frame, vertex 0 of the first mesh is hidden or
                          shown again (a write of the visibility table through its non-const getter). Each frame then
                          makes the kept list and its index buffer again: 'ms' is the time of one table change.
                          Needs a scene with a visibility table (hidden30); default 0
      scenario=view|orbit|zoom|colors|cut|range   a real user action (#201; the interface both builds implement). Needs scene=grid or
                          scene=cloud. The framebuffer is 1920 x 1080 (ScenarioWidth x ScenarioHeight), with the application
                          defaults: GPU caches on, block culling on (meshes and clouds). The view puts the centre of the
                          object's box at the centre of the picture ("Zoom and center"), keeps the aspect ratio, and fits the
                          whole object with a margin of 5 % of the half size (ScenarioView). Before every frame, outside the
                          timed region, the scenario sets its change and its view (ScenarioRun::beforeFrame).
                        view:   nothing changes
                        orbit:  tilted 45 degrees about X, the view turns about the Z axis through the centre, 360 / frames
                                degrees per frame; the projection holds the bounding sphere (radius + 5 %). Needs moving=1
                        zoom:   zoomed 4 times toward the centre (a quarter of the width)
                        colors: a second scalar field, the first reversed in range (min + max - v); the shown field switches
                                before every frame (cloud: before every other frame, see "A cloud series").
                                Cloud: SF shown, colors not; mesh: display mode SF
                        cut:    a visibility table; frame f hides x < centre (f even) or x > centre (f odd), as the segment
                                tool does; a point at x = centre stays visible
                        range:  (#227) a drag of the SF display range, as on the histogram: before every frame the start of
                                the display range of the shown scalar field moves (frame f even: 1/4 of the range, odd: 1/2).
                                The values do not change. Cloud: SF shown, colors not; mesh: display mode SF
                        Every scenario but orbit is a still camera (moving=1 is refused). decimate= and lod= need no moving=1.
                        zoom=, culling=, cloudcache=, tablechange= and a mode argument are refused (the scenario sets them).
                        Two series, cached then perframe, in the format of the scene, with the scenario as first word:
                          <scenario> <cached|perframe> path=... culling=1 ms=... (mesh: the line above)
                          <scenario> <cached|perframe> path=<Cached|Old> ms=<median> pointsSent=<n> lodPasses=<n> (cloud)
                              submitMs=<median> cloudDrawCalls=<n> blocksDrawn=<n> blocksTotal=<n> bytesBufferBuilds=<n>
                              bytesStreamUploads=<n> order=<random|scan> warmupFrames=<n> warmupSettled=<0|1>
                              vbos=<0|1> vboBytes=<n> fromRam=<0|1>
                              [msSwitch=<median|n/a> msStill=<median|n/a>]
                              [switchEvery=<N> msStill1=<median|n/a> ... msStill<N-1>=<median|n/a>]
                            (cloud, #204) submitMs: the median time of the draw() call alone (before the glFinish of 'full').
                            The counters are those of the last frame (ccGLDrawStats).
                        A cloud series (#204; also the two "moving" series of scene=cloud without a scenario):
                          Warm-up: before the timed frames, untimed frames of the same kind run until the frame time settles:
                            the last WarmUpWindow (5) frames within WarmUpTolerance (5 %) of each other (the largest against
                            the smallest). It stops unsettled after WarmUpMaxFrames (200) frames, or after WarmUpMaxMs (3 s)
                            once the 5 frames exist. warmupFrames: the frames that ran; warmupSettled: 1 when the time
                            settled, 0 when a cap stopped it (the 'ms' of such a series is not a steady time: a GPU that
                            saves power can still be raising its clock). The cached path builds its buffers in the first
                            warm-up frame (its time: first_frame_ms on stderr). Every timed frame counts in the medians.
                          colors: frame 0 switches to the second field, frame 2 back to the first, and so on; the odd frames
                            change nothing. msSwitch: the median of the switch frames; msStill: that of the still frames;
                            'ms' is msSwitch (the user action), or msStill when no frame switches (hold=1: msSwitch=n/a).
                            msStill is the picture right after a switch; a picture with no switch before it is the
                            view time (scenario=view).
                            The warm-up runs both kinds of frame, and each kind must settle.
                          The warm-up ends on a whole number of rounds of the scenario (colors 4 frames, cut 2, range 2), so frame 0
                            of the timed series makes its change; up to 3 more frames run after the frame time settled.
                        order=random|scan   the order of the points of the cloud (CloudFixtures::PointOrder); needs scene=cloud.
                                            random: each point anywhere in the box, so every block spreads over the whole box
                                            and no view skips one. scan: along a Z-order walk of a grid, as a scanner sweeps:
                                            a block holds a compact part of the box, and a zoomed view skips the blocks out of
                                            view (blocksDrawn < blocksTotal). Default: scan with scenario=zoom, else random
                        Diagnostic options of a cloud scenario (#204; they change the run, so stderr names them):
                          series=<letters>   the series, in order: c = cached, p = perframe (default cp; cpcp runs the pair twice)
                          frametimes=1       on stderr, the time of every frame of each series (ms): one line of the warm-up
                                             frames (warmup_ms=), one of the timed frames (frame_ms=)
                          hold=1             the scenario makes no change between frames (colors: the shown field stays)
                          switchevery=<N>    (#227) N = 2 to 40 (SwitchEvery::MaxFrames); needs scene=cloud scenario=colors, no hold=1.
                                             Frames 0, N, 2N... switch the shown field (frame 0 to the second field, frame N
                                             back to the first); the N - 1 frames after each switch change nothing.
                                             Without it a cloud switches every 2 frames (as switchevery=2, on the line of #204).
                                             The line of each series ends with switchEvery=<N> and, for each position
                                             k = 1..N-1 of a still frame after the switch, msStill<k>: the median of the
                                             timed frames f with f mod N = k (n/a: no such frame). msStill stays the
                                             median of every still frame. With frametimes=1, after frame_ms=, one stderr
                                             line per position: still<k>_ms=, the times of those frames in order (frame_ms=
                                             lists every timed frame from frame 0, so frame f is at position f mod N).
                                             The warm-up runs every position, each one must settle, and it ends on a
                                             multiple of 2 N frames. stderr names the option.
                        On stderr, once, for the view of frame 0:
                          BenchMeshDraw: <scenario> objectCentre=(x,y,z) viewCentre=(x,y,z)
                        viewCentre: the point at the picture centre, at the object's depth, read back from the GL matrices
**/

// qCC_db
#include <ccBlockBoxes.h>
#include <ccGLDecimStep.h>
#include <ccGLDrawStats.h>
#include <ccMeshBufferFill.h>
#include <ccGenericMesh.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccPlane.h>
#include <ccPointCloud.h>

// Local
#include "CloudFixtures.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"
#include "OneWayFlagTestAccess.h"
#include "StubDisplay.h"

// Qt
#include <QGuiApplication>
#include <QOpenGLFramebufferObject>
#include <QTest>

// System
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
	using DrawPath = ccGenericMesh::DrawPath;

	const char* PathName(DrawPath path)
	{
		switch (path)
		{
		case DrawPath::None:
			return "None";
		case DrawPath::Cached:
			return "Cached";
		case DrawPath::PerFrameShader:
			return "PerFrameShader";
		case DrawPath::Fallback:
			return "Fallback";
		}
		return "Unknown";
	}

	//! Median of the values (the mean of the two middle values for an even count)
	double Median(std::vector<double> values)
	{
		std::sort(values.begin(), values.end());
		const size_t n = values.size();
		return (n % 2 == 1) ? values[n / 2] : 0.5 * (values[n / 2 - 1] + values[n / 2]);
	}

	//! The scenes of the benchmark
	enum class Scene
	{
		Grid,
		Hidden30,
		Materials16,
		MaterialsAlt,
		Planes,
		TriNormals,
		Cloud
	};

	const char* SceneName(Scene scene)
	{
		switch (scene)
		{
		case Scene::Grid:
			return "grid";
		case Scene::Hidden30:
			return "hidden30";
		case Scene::Materials16:
			return "materials16";
		case Scene::MaterialsAlt:
			return "materialsAlt";
		case Scene::Planes:
			return "planes";
		case Scene::TriNormals:
			return "trinormals";
		case Scene::Cloud:
			return "cloud";
		}
		return "unknown";
	}

	bool ParseScene(const char* text, Scene& scene)
	{
		for (Scene candidate : {Scene::Grid, Scene::Hidden30, Scene::Materials16, Scene::MaterialsAlt, Scene::Planes, Scene::TriNormals, Scene::Cloud})
		{
			if (std::strcmp(text, SceneName(candidate)) == 0)
			{
				scene = candidate;
				return true;
			}
		}
		return false;
	}

	//! The real user actions of scenario= (#201)
	enum class Scenario
	{
		View,
		Orbit,
		Zoom,
		Colors,
		Cut,
		Range
	};

	const char* ScenarioName(Scenario scenario)
	{
		switch (scenario)
		{
		case Scenario::View:
			return "view";
		case Scenario::Orbit:
			return "orbit";
		case Scenario::Zoom:
			return "zoom";
		case Scenario::Colors:
			return "colors";
		case Scenario::Cut:
			return "cut";
		case Scenario::Range:
			return "range";
		}
		return "unknown";
	}

	bool ParseScenario(const char* text, std::optional<Scenario>& scenario)
	{
		for (Scenario candidate : {Scenario::View, Scenario::Orbit, Scenario::Zoom, Scenario::Colors, Scenario::Cut, Scenario::Range})
		{
			if (std::strcmp(text, ScenarioName(candidate)) == 0)
			{
				scenario = candidate;
				return true;
			}
		}
		return false;
	}

	//! scenario=colors: the number of frames from one switch of the shown field to the next
	/** The only source of which frames switch, and to which field: frames 0, N, 2N... switch (frame 0 to the second
	    field, frame N back to the first), the N - 1 frames after each switch change nothing.
	    A value is made by EveryFrame, EveryOtherFrame or FromOption only: its number of frames is 1 to MaxFrames.
	**/
	class SwitchEvery
	{
	  public:
		//! The largest number of frames of switchevery=: the warm-up can still settle every position (see WarmUpMaxFrames)
		static constexpr unsigned MaxFrames = 40;

		//! Each frame shows the other field than the frame before (the mesh scenes)
		static constexpr SwitchEvery EveryFrame() { return SwitchEvery(1); }
		//! The even frames switch, the odd frames change nothing (a cloud, #204)
		static constexpr SwitchEvery EveryOtherFrame() { return SwitchEvery(2); }
		//! switchevery=<frames> (#227); empty when 'frames' is not 2 to MaxFrames
		static std::optional<SwitchEvery> FromOption(unsigned long frames)
		{
			if (frames < 2 || frames > MaxFrames)
			{
				return std::nullopt;
			}
			return SwitchEvery(static_cast<unsigned>(frames));
		}

		unsigned frames() const { return m_frames; }
		//! Whether some frames change nothing (they are timed apart from the switch frames)
		bool hasStillFrames() const { return m_frames > 1; }
		//! The number of frames since the last switch: 0 for a switch frame, else the position 1..N-1 of a still frame
		unsigned sinceSwitch(unsigned f) const { return f % m_frames; }
		//! Whether the last switch at or before frame 'f' shows the second field
		bool showsSecondField(unsigned f) const { return (f / m_frames) % 2 == 0; }
		//! The number of frames after which the switches repeat (to the second field, then back)
		unsigned period() const { return 2 * m_frames; }

	  private:
		constexpr explicit SwitchEvery(unsigned frames)
		    : m_frames(frames)
		{
		}

		unsigned m_frames;
	};

	//! The picture of a scenario run: a window (#201). GLTestHarness::ImageSize stays the size of the tests
	constexpr int ScenarioWidth  = 1920;
	constexpr int ScenarioHeight = 1080;
	//! The zoom of scenario=zoom (as zoom=4: a quarter of the width)
	constexpr double ScenarioZoom = 4.0;
	//! The margin of a scenario view: a share of the half size (fitted views) or of the bounding-sphere radius (orbit)
	constexpr double ScenarioMargin = 0.05;

	//! The configuration of one run
	struct Options
	{
		unsigned long triangleCount = 0;
		unsigned long frames        = 0;
		Mode          mode          = Mode::RGB;
		bool          full          = false;
		Scene         scene         = Scene::Grid;
		unsigned long count         = 1;
		double        zoom          = 1.0;
		bool          moving        = false;
		bool          normals       = false;
		bool          cloudCache    = true;
		bool          tableChange   = false;
		bool          culling       = false;
		//! vbos=: the setting "Cache geometry in GPU memory" (CC_DRAW_CONTEXT::useVBOs)
		bool          vbos          = true;
		//! the setting "When moved, decimate ... over" (over=); empty: the CC_DRAW_CONTEXT default
		std::optional<unsigned long> over;
		//! decimate= and lod=; empty: the value of 'moving'
		std::optional<bool> decimate;
		std::optional<bool> lod;
		//! scenario=; empty: the series of today (static, dynamic)
		std::optional<Scenario> scenario;
		//! the first option given that a scenario sets itself (zoom=, culling=, cloudcache=, tablechange=); empty: none
		std::string scenarioSetKey;
		//! the diagnostic options of a cloud scenario (#204): series=, frametimes=, hold=
		std::string series     = "cp";
		bool        frameTimes = false;
		bool        hold       = false;
		//! the first of series=, frametimes= and hold= given; empty: none (main refuses it without a cloud scenario)
		std::string cloudScenarioKey;
		//! switchevery= (#227); empty: the switch pattern of the scene (main refuses it without colors on a cloud)
		std::optional<SwitchEvery> switchEvery;
		//! order=; empty: the order of the scenario (scan for zoom, else random)
		std::optional<CloudFixtures::PointOrder> order;

		bool decimates() const { return decimate.value_or(moving); }
		bool lodActivated() const { return lod.value_or(moving); }
	};

	//! The meshes of a scene (the grids own their meshes; the planes are owned here)
	struct SceneMeshes
	{
		std::vector<MeshFixtures::Grid>       grids;
		std::vector<std::unique_ptr<ccPlane>> planes;
		std::vector<ccMesh*>                  meshes; //!< every mesh of the scene, in draw order
		ccBBox                                box;    //!< box of the meshes
	};

	//! Builds the meshes of a scene, laid out side by side on a square grid of cells in the XY plane
	/** \return false with a message on stderr when a mesh cannot be built **/
	bool BuildScene(const Options& o, CC_DRAW_CONTEXT& ctx, SceneMeshes& s)
	{
		const unsigned count   = static_cast<unsigned>(o.count);
		const unsigned columns = static_cast<unsigned>(std::ceil(std::sqrt(static_cast<double>(count))));
		s.meshes.reserve(count);

		if (o.scene == Scene::Planes)
		{
			constexpr PointCoordinateType Side = 1;
			constexpr PointCoordinateType Cell = static_cast<PointCoordinateType>(1.5);
			s.planes.reserve(count);
			for (unsigned i = 0; i < count; ++i)
			{
				ccGLMatrix placement;
				placement.setTranslation(CCVector3(static_cast<PointCoordinateType>(i % columns) * Cell,
				                                   static_cast<PointCoordinateType>(i / columns) * Cell,
				                                   0));
				auto plane = std::make_unique<ccPlane>(Side, Side, &placement, QString());
				plane->setColor(ccColor::Rgb(static_cast<ColorCompType>(40 + i % 200), static_cast<ColorCompType>(90 + (i * 7) % 160), 200));
				s.planes.push_back(std::move(plane));
				s.meshes.push_back(s.planes.back().get());
			}
		}
		else
		{
			s.grids.resize(count);
			for (unsigned i = 0; i < count; ++i)
			{
				MeshFixtures::Grid& grid = s.grids[i];
				if (!MeshFixtures::MakeGrid(static_cast<unsigned>(o.triangleCount), grid))
				{
					std::fprintf(stderr, "BenchMeshDraw: cannot build a mesh of %lu triangles\n", o.triangleCount);
					return false;
				}
				grid.mesh->setName(QString());
				bool ok = true;
				switch (o.scene)
				{
				case Scene::Hidden30:
					ok = MeshFixtures::HideVertices(grid, 0.3);
					break;
				case Scene::Materials16:
					ok = MeshFixtures::SetMaterialBlocks(grid, 16, false);
					break;
				case Scene::MaterialsAlt:
					ok = MeshFixtures::SetMaterialBlocks(grid, 16, true);
					break;
				case Scene::Grid:
				case Scene::Planes:
				case Scene::TriNormals:
				case Scene::Cloud:
					break;
				}
				if (!ok)
				{
					std::fprintf(stderr, "BenchMeshDraw: cannot set up the scene %s\n", SceneName(o.scene));
					return false;
				}
				if (i != 0)
				{
					// the cell of the mesh: one grid box plus a gap of 10 %
					const CCVector3 size = s.grids[0].mesh->getOwnBB().getDiagVec();
					grid.cloud->translate(CCVector3(static_cast<PointCoordinateType>(i % columns) * size.x * static_cast<PointCoordinateType>(1.1),
					                                static_cast<PointCoordinateType>(i / columns) * size.y * static_cast<PointCoordinateType>(1.1),
					                                0));
				}
				s.meshes.push_back(grid.mesh.get());
			}
		}

		for (ccMesh* mesh : s.meshes)
		{
			if (!applyMode(*mesh, ctx, o.mode))
			{
				std::fprintf(stderr, "BenchMeshDraw: cannot apply the display mode %s\n", modeName(o.mode));
				return false;
			}
			if (o.scene == Scene::Materials16 || o.scene == Scene::MaterialsAlt)
			{
				mesh->showMaterials(true);
			}
			if (o.normals)
			{
				ccPointCloud* vertices = dynamic_cast<ccPointCloud*>(mesh->getAssociatedCloud());
				if (!vertices || !vertices->hasNormals())
				{
					std::fprintf(stderr, "BenchMeshDraw: normals=1: a mesh of the scene has no vertex normals\n");
					return false;
				}
				vertices->setEnabled(true);
				vertices->setVisible(true);
				vertices->showNormalsAsLines(true);
			}
			s.box += mesh->getOwnBB();
		}
		return s.box.isValid();
	}

	//! Sets the viewport and an orthographic view on the box (the view of GLTestHarness::render), zoomed toward its centre
	void SetView(QOpenGLFunctions_2_1& gl, const ccBBox& box, double zoom)
	{
		const CCVector3 minCorner = box.minCorner();
		const CCVector3 maxCorner = box.maxCorner();
		const CCVector3 center    = box.getCenter();
		const double    marginX   = std::max(0.05 * (static_cast<double>(maxCorner.x) - minCorner.x), 1.0e-3);
		const double    marginY   = std::max(0.05 * (static_cast<double>(maxCorner.y) - minCorner.y), 1.0e-3);
		// at least 1 in depth: the vertex that a dynamic series moves (by up to 0.5) stays in the depth range of a flat scene
		const double    marginZ   = std::max(0.05 * (static_cast<double>(maxCorner.z) - minCorner.z), 1.0);
		const double    halfX     = (0.5 * (static_cast<double>(maxCorner.x) - minCorner.x) + marginX) / zoom;
		const double    halfY     = (0.5 * (static_cast<double>(maxCorner.y) - minCorner.y) + marginY) / zoom;

		gl.glViewport(0, 0, GLTestHarness::ImageSize, GLTestHarness::ImageSize);
		gl.glEnable(GL_DEPTH_TEST);
		gl.glMatrixMode(GL_PROJECTION);
		gl.glLoadIdentity();
		gl.glOrtho(center.x - halfX, center.x + halfX,
		           center.y - halfY, center.y + halfY,
		           -(maxCorner.z + marginZ), -(minCorner.z - marginZ));
		gl.glMatrixMode(GL_MODELVIEW);
		gl.glLoadIdentity();
	}

	//! A bound framebuffer of 'width' x 'height' pixels (RGBA8, depth and stencil)
	/** \return null with a message on stderr when it cannot be made or bound **/
	std::unique_ptr<QOpenGLFramebufferObject> MakeFramebuffer(int width, int height)
	{
		QOpenGLFramebufferObjectFormat fboFormat;
		fboFormat.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
		fboFormat.setInternalTextureFormat(GL_RGBA8);
		auto fbo = std::make_unique<QOpenGLFramebufferObject>(width, height, fboFormat);
		if (!fbo->isValid() || !fbo->bind())
		{
			std::fprintf(stderr, "BenchMeshDraw: cannot bind a framebuffer\n");
			return nullptr;
		}
		return fbo;
	}

	//! One scenario= run (#201): the set-up of the clouds, then the change and the view of each frame
	/** The only route to a scenario frame: Make prepares the clouds, beforeFrame sets the change and the view of frame f
	    (the mesh and the cloud scenes both call it, outside the timed region).
	**/
	class ScenarioRun
	{
	  public:
		//! hold=1 (#204): beforeFrame makes no change, it sets the view only
		void holdChange()
		{
			m_hold = true;
		}

		//! Prepares the clouds (the vertices clouds of a mesh scene): colors adds the second scalar field, cut the visibility table
		/** \param box the box of the object (the scene)
		    \param colorSwitch which frames of scenario=colors switch the shown field
		    \return empty with a message on stderr when a cloud cannot be prepared
		**/
		static std::optional<ScenarioRun> Make(Scenario scenario, std::vector<ccPointCloud*> clouds, const ccBBox& box, unsigned frames, SwitchEvery colorSwitch)
		{
			ScenarioRun run(scenario, std::move(clouds), box, frames, colorSwitch);
			for (ccPointCloud* cloud : run.m_clouds)
			{
				if (scenario == Scenario::Colors)
				{
					const int first = cloud->getCurrentDisplayedScalarFieldIndex();
					if (first < 0)
					{
						std::fprintf(stderr, "BenchMeshDraw: scenario=colors: a cloud shows no scalar field\n");
						return std::nullopt;
					}
					const int second = cloud->addScalarField("BenchMeshDraw.reversed");
					if (second < 0)
					{
						std::fprintf(stderr, "BenchMeshDraw: scenario=colors: cannot add the second scalar field\n");
						return std::nullopt;
					}
					// the first field reversed in its range: other values, the same range
					const ccScalarField::Shared from = cloud->getCCScalarField(first);
					const ccScalarField::Shared to   = cloud->getCCScalarField(second);
					from->computeMinAndMax();
					const ScalarType sum = from->getMin() + from->getMax();
					for (unsigned i = 0; i < cloud->size(); ++i)
					{
						to->setValue(i, sum - from->getValue(i));
					}
					to->computeMinAndMax();
					cloud->setCurrentDisplayedScalarField(first);
					run.m_fields.emplace_back(first, second);
				}
				else if (scenario == Scenario::Cut && !cloud->resetVisibilityArray())
				{
					std::fprintf(stderr, "BenchMeshDraw: scenario=cut: cannot make the visibility table\n");
					return std::nullopt;
				}
				else if (scenario == Scenario::Range && !cloud->getCurrentDisplayedScalarField())
				{
					std::fprintf(stderr, "BenchMeshDraw: scenario=range: a cloud shows no scalar field\n");
					return std::nullopt;
				}
			}
			return run;
		}

		//! Sets the change and the view of frame 'f' (call it outside the timed region)
		void beforeFrame(QOpenGLFunctions_2_1& gl, unsigned f)
		{
			switch (m_hold ? Scenario::View : m_scenario)
			{
			case Scenario::Colors:
				if (isChangeFrame(f))
				{
					// the other field than in the switch before (frame 0 shows the second one)
					const bool second = m_colorSwitch.showsSecondField(f);
					for (std::size_t c = 0; c < m_clouds.size(); ++c)
					{
						m_clouds[c]->setCurrentDisplayedScalarField(second ? m_fields[c].second : m_fields[c].first);
					}
				}
				break;
			case Scenario::Cut:
			{
				// as the segment tool: a write of the visibility table through its non-const getter
				const PointCoordinateType centreX = m_box.getCenter().x;
				const bool                below   = (f % 2 == 0);
				for (ccPointCloud* cloud : m_clouds)
				{
					ccGenericPointCloud::VisibilityTableType& visibility = cloud->getTheVisibilityArray();
					for (unsigned i = 0; i < cloud->size(); ++i)
					{
						const PointCoordinateType x = cloud->getPoint(i)->x;
						visibility[i]               = (below ? x < centreX : x > centreX) ? CCCoreLib::POINT_HIDDEN : CCCoreLib::POINT_VISIBLE;
					}
				}
				break;
			}
			case Scenario::Range:
				// as a drag on the histogram: a display parameter of the shown field changes, its values do not (#227)
				for (ccPointCloud* cloud : m_clouds)
				{
					ccScalarField& sf = *cloud->getCurrentDisplayedScalarField();
					sf.setMinDisplayed(sf.getMin() + (sf.getMax() - sf.getMin()) / (f % 2 == 0 ? 4 : 2));
				}
				break;
			case Scenario::View:
			case Scenario::Orbit:
			case Scenario::Zoom:
				break;
			}
			loadView(gl, f);
		}

		//! Whether the frames of the run are of two kinds, timed apart: the switch frames and the still frames of colors (#204)
		bool splitsFrames() const
		{
			return m_scenario == Scenario::Colors && m_colorSwitch.hasStillFrames();
		}

		//! Whether beforeFrame makes a change in frame 'f' (of a run that splitsFrames: a switch frame; else a still frame)
		bool isChangeFrame(unsigned f) const
		{
			return frameKind(f) == 0;
		}

		//! The number of kinds of frame that frameKind tells apart (1: every frame makes its change)
		unsigned frameKinds() const
		{
			return splitsFrames() ? m_colorSwitch.frames() : 1;
		}

		//! The kind of frame 'f', below frameKinds(): 0 when beforeFrame makes a change in it (a switch frame of a run that
		//! splitsFrames), else the position 1..N-1 of the still frame after the last switch (hold=1: every frame is of kind 1)
		unsigned frameKind(unsigned f) const
		{
			if (m_hold)
			{
				return 1;
			}
			return splitsFrames() ? m_colorSwitch.sinceSwitch(f) : 0;
		}

		//! The number of frames after which the changes of beforeFrame repeat (the view of orbit is not a change)
		/** A series that starts at a multiple of it starts as frame 0 does: its first frame makes its change. **/
		unsigned period() const
		{
			if (m_hold)
			{
				return 1;
			}
			switch (m_scenario)
			{
			case Scenario::Colors:
				return m_colorSwitch.period();
			case Scenario::Cut:
			case Scenario::Range:
				return 2;
			case Scenario::View:
			case Scenario::Orbit:
			case Scenario::Zoom:
				break;
			}
			return 1;
		}

		//! Loads the view of frame 0 and prints the object centre and the view centre on stderr
		/** The view centre is read back from the GL matrices: the point at the picture centre, at the object's depth.
		    \return false with a message when the projection is not orthographic
		**/
		bool printCentres(QOpenGLFunctions_2_1& gl)
		{
			loadView(gl, 0);
			GLdouble p[16];
			GLdouble m[16];
			gl.glGetDoublev(GL_PROJECTION_MATRIX, p);
			gl.glGetDoublev(GL_MODELVIEW_MATRIX, m);
			if (p[3] != 0.0 || p[7] != 0.0 || p[11] != 0.0 || p[15] != 1.0 || p[0] == 0.0 || p[5] == 0.0)
			{
				std::fprintf(stderr, "BenchMeshDraw: the projection is not orthographic: no view centre\n");
				return false;
			}
			const CCVector3d c = m_box.getCenter().toDouble();
			// the eye depth of the object centre (column-major: element (row r, column k) is m[4 k + r])
			const double eyeZ = m[2] * c.x + m[6] * c.y + m[10] * c.z + m[14];
			// the picture centre (NDC x = y = 0) in eye space, at that depth
			const double eye[3] = {-p[12] / p[0], -p[13] / p[5], eyeZ};
			// back to object space: the modelview is a rotation and a translation (loadView), its inverse is R^T (e - t)
			double view[3];
			for (int i = 0; i < 3; ++i)
			{
				view[i] = m[4 * i + 0] * (eye[0] - m[12]) + m[4 * i + 1] * (eye[1] - m[13]) + m[4 * i + 2] * (eye[2] - m[14]);
			}
			std::fprintf(stderr, "BenchMeshDraw: %s objectCentre=(%.3f,%.3f,%.3f) viewCentre=(%.3f,%.3f,%.3f)\n",
			             ScenarioName(m_scenario), c.x, c.y, c.z, view[0], view[1], view[2]);
			return true;
		}

	  private:
		ScenarioRun(Scenario scenario, std::vector<ccPointCloud*> clouds, const ccBBox& box, unsigned frames, SwitchEvery colorSwitch)
		    : m_scenario(scenario)
		    , m_colorSwitch(colorSwitch)
		    , m_clouds(std::move(clouds))
		    , m_box(box)
		    , m_frames(frames)
		{
		}

		//! The view of frame 'f': the centre of the box at the centre of the picture, the aspect ratio of the picture kept
		void loadView(QOpenGLFunctions_2_1& gl, unsigned f) const
		{
			const CCVector3d center = m_box.getCenter().toDouble();
			const CCVector3d size   = m_box.getDiagVec().toDouble();
			const double     aspect = static_cast<double>(ScenarioWidth) / ScenarioHeight;
			// the bounding sphere, with its margin: the depth range of every scenario, and the projection of orbit
			const double radius = std::max(0.5 * size.norm() * (1.0 + ScenarioMargin), 1.0e-3);
			double       halfY  = radius;
			if (m_scenario != Scenario::Orbit)
			{
				// the whole box (the larger of its two half sizes in picture units), with its margin
				halfY = std::max(std::max(0.5 * size.y, 0.5 * size.x / aspect) * (1.0 + ScenarioMargin), 1.0e-3);
				if (m_scenario == Scenario::Zoom)
				{
					halfY /= ScenarioZoom;
				}
			}
			const double halfX = halfY * aspect;

			gl.glViewport(0, 0, ScenarioWidth, ScenarioHeight);
			gl.glEnable(GL_DEPTH_TEST);
			gl.glMatrixMode(GL_PROJECTION);
			gl.glLoadIdentity();
			gl.glOrtho(-halfX, halfX, -halfY, halfY, -radius, radius);
			gl.glMatrixMode(GL_MODELVIEW);
			gl.glLoadIdentity();
			if (m_scenario == Scenario::Orbit)
			{
				gl.glRotated(-45.0, 1.0, 0.0, 0.0);
				gl.glRotated(360.0 * f / m_frames, 0.0, 0.0, 1.0);
			}
			// the pivot: the centre of the box
			gl.glTranslated(-center.x, -center.y, -center.z);
		}

		Scenario                     m_scenario;
		SwitchEvery                  m_colorSwitch;
		bool                         m_hold = false;
		std::vector<ccPointCloud*>   m_clouds;
		std::vector<std::pair<int, int>> m_fields; //!< colors: the first and the second scalar field of each cloud
		ccBBox                       m_box;
		unsigned                     m_frames;
	};

	//! Result of one series of frames
	struct Series
	{
		double        firstMs  = 0.0; //!< time of the warm-up frame
		double        medianMs = 0.0; //!< median of the other frames
		std::string   path;           //!< draw path of every mesh in the timed frames ("Mixed" when they differ)
		ccGLDrawStats last;           //!< counters of the last frame
	};

	//! What changes before each frame of a series
	enum class FrameChange
	{
		None,   //!< static
		Points, //!< dynamic: one vertex of the first mesh moves
		Table,  //!< table: vertex 0 of the first mesh is hidden or shown again (a write of the visibility table)
	};

	//! Name of a change, as the result line prints it
	const char* ChangeName(FrameChange change)
	{
		switch (change)
		{
		case FrameChange::None:
			return "static";
		case FrameChange::Points:
			return "dynamic";
		case FrameChange::Table:
			return "table";
		}
		return "unknown";
	}

	//! What a scenario run does before each frame, outside the timed region (empty: nothing)
	using BeforeFrame = std::function<void(unsigned frame)>;

	//! Draws 'frames' frames of the scene and times each one
	/** \param label the first word of the warm-up line on stderr
	    \param beforeFrame called before each frame, after the change of 'change', outside the timed region (may be empty)
	**/
	void RunSeries(GLTestHarness& h, SceneMeshes& s, bool cached, FrameChange change, unsigned frames, bool full, Series& result,
	               const char* label, const BeforeFrame& beforeFrame)
	{
		const bool dynamic = (change == FrameChange::Points);
		using Clock = std::chrono::steady_clock;

		ccGLCacheTestAccess::SetMeshCacheEnabled(cached);

		QOpenGLFunctions_2_1& gl     = *h.gl();
		CC_DRAW_CONTEXT&      ctx    = h.context();
		ccPointCloud*         first  = static_cast<ccPointCloud*>(s.meshes.front()->getAssociatedCloud());
		CCVector3*            moved  = const_cast<CCVector3*>(first->getPoint(0)); // in-place write, as an editing tool does
		const CCVector3       origin = *moved;
		// const: a read must not touch the visibility stamp
		const unsigned char visibleAtStart = (change == FrameChange::Table) ? std::as_const(*first).getTheVisibilityArray()[0] : CCCoreLib::POINT_VISIBLE;

		bool                pathKnown = false;
		DrawPath            path      = DrawPath::None;
		bool                mixed     = false;
		std::vector<double> times;
		times.reserve(frames);
		for (unsigned f = 0; f < frames; ++f)
		{
			if (dynamic)
			{
				// one vertex moves inside the box (the view stays valid)
				moved->z = origin.z + static_cast<PointCoordinateType>((f % 2 == 0) ? 0.5 : 0.25);
				first->pointsHaveChanged();
			}
			if (change == FrameChange::Table)
			{
				// a non-const access counts as a write: the visibility stamp changes
				first->getTheVisibilityArray()[0] = (f % 2 == 0) ? CCCoreLib::POINT_HIDDEN : CCCoreLib::POINT_VISIBLE;
			}
			if (beforeFrame)
			{
				beforeFrame(f);
			}

			gl.glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

			ccGLDrawStats stats;
			ctx.drawStats = &stats;

			const Clock::time_point start = Clock::now();
			for (ccMesh* mesh : s.meshes)
			{
				mesh->draw(ctx);
			}
			if (full)
			{
				// full frame time: the GPU work of this frame is inside the timed region
				gl.glFinish();
			}
			const Clock::time_point stop = Clock::now();

			ctx.drawStats = nullptr;
			// drains the GPU queue outside the timed region, so each frame starts from the same state
			gl.glFinish();

			if (f != 0)
			{
				for (ccMesh* mesh : s.meshes)
				{
					if (!pathKnown)
					{
						path      = mesh->lastDrawPath();
						pathKnown = true;
					}
					else if (mesh->lastDrawPath() != path)
					{
						mixed = true;
					}
				}
			}
			result.last = stats;
			times.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
		}

		*moved = origin;
		if (dynamic)
		{
			first->pointsHaveChanged();
		}
		if (change == FrameChange::Table)
		{
			first->getTheVisibilityArray()[0] = visibleAtStart;
		}
		result.firstMs  = times.front();
		result.medianMs = Median(std::vector<double>(times.begin() + 1, times.end()));
		result.path     = mixed ? "Mixed" : PathName(path);
		std::fprintf(stderr, "BenchMeshDraw: %s %s first_frame_ms=%.4f\n",
		             label, cached ? "cached" : "perframe", result.firstMs);
	}

	//! Cache layout of every mesh of the scene ("Mixed" when they differ)
	const char* LayoutName(const SceneMeshes& s)
	{
		using Layout       = ccMeshBufferFill::Layout;
		const Layout first = s.meshes.front()->cacheLayout();
		for (const ccMesh* mesh : s.meshes)
		{
			if (mesh->cacheLayout() != first)
			{
				return "Mixed";
			}
		}
		return first == Layout::Expanded ? "Expanded" : "Indexed";
	}

	void PrintSeries(const char* change, const char* cache, const Series& r, const char* layout)
	{
		const ccGLDrawStats& c = r.last;
		std::printf("%s %s path=%s culling=%d ms=%.4f meshDrawCalls=%llu trianglesSent=%llu meshBlocksDrawn=%llu meshBlocksTotal=%llu meshRuns=%llu"
		            " cloudDrawCalls=%llu normalLinesSent=%llu layout=%s normalLinesFromCache=%llu\n",
		            change, cache, r.path.c_str(), ccGenericMesh::IsBlockCullingEnabled() ? 1 : 0, r.medianMs,
		            static_cast<unsigned long long>(c.meshDrawCalls), static_cast<unsigned long long>(c.trianglesSent),
		            static_cast<unsigned long long>(c.meshBlocksDrawn), static_cast<unsigned long long>(c.meshBlocksTotal),
		            static_cast<unsigned long long>(c.meshRuns), static_cast<unsigned long long>(c.cloudDrawCalls),
		            static_cast<unsigned long long>(c.normalLinesSent), layout, static_cast<unsigned long long>(c.normalLinesFromCache));
	}

	//! Prints the share of blocks of 'blockTriangles' triangles that the view of the current GL state skips (culling=1)
	/** \return false with a message on stderr when a table cannot be made or the view gives no view test **/
	bool PrintSkippedShare(QOpenGLFunctions_2_1& gl, const SceneMeshes& s, std::size_t blockTriangles, double zoom)
	{
		const std::optional<ccBlockBoxes::ViewTest> test = ccBlockBoxes::ViewTest::FromGLForPixels(&gl, ccBlockBoxes::TriangleMarginPixels);
		if (!test)
		{
			std::fprintf(stderr, "BenchMeshDraw: culling=1: the view gives no view test\n");
			return false;
		}
		unsigned long long             total   = 0;
		unsigned long long             skipped = 0;
		std::vector<ccBlockBoxes::Box> boxes;
		for (const ccMesh* mesh : s.meshes)
		{
			const ccPointCloud* cloud = dynamic_cast<const ccPointCloud*>(mesh->getAssociatedCloud());
			if (!cloud || cloud->size() == 0)
			{
				std::fprintf(stderr, "BenchMeshDraw: culling=1: a mesh of the scene has no vertices\n");
				return false;
			}
			// the triangle array of a ccMesh: 3 vertex numbers per triangle, in mesh order (the Full sequence)
			static_assert(sizeof(CCCoreLib::VerticesIndexes) == 3 * sizeof(unsigned), "3 vertex numbers per triangle");
			const unsigned* vertices = reinterpret_cast<const unsigned*>(mesh->triVertIndexesData());
			try
			{
				ccBlockBoxes::ComputeTriangles(cloud->getPoint(0), vertices, mesh->size(), blockTriangles, boxes, ccParallel::Mode::Parallel);
			}
			catch (const std::bad_alloc&)
			{
				std::fprintf(stderr, "BenchMeshDraw: culling=1: not enough memory for the block boxes\n");
				return false;
			}
			const ccBlockBoxes::Selection selection = ccBlockBoxes::Selection::InView(boxes, boxes.size(), *test);
			total += selection.blockCount();
			skipped += selection.blockCount() - selection.drawnCount();
		}
		std::printf("share blockTriangles=%llu zoom=%g blocksTotal=%llu blocksSkipped=%llu skippedShare=%.4f\n",
		            static_cast<unsigned long long>(blockTriangles), zoom, total, skipped,
		            total != 0 ? static_cast<double>(skipped) / static_cast<double>(total) : 0.0);
		return true;
	}

	//! The warm-up of a cloud series (#204): see the header
	constexpr unsigned WarmUpWindow    = 5;
	constexpr double   WarmUpTolerance = 0.05;
	constexpr unsigned WarmUpMaxFrames = 200;
	constexpr double   WarmUpMaxMs     = 3000.0;
	// each position of switchevery= needs WarmUpWindow warm-up frames before the frame cap
	static_assert(SwitchEvery::MaxFrames * WarmUpWindow <= WarmUpMaxFrames, "the warm-up cannot settle every position of switchevery=");

	//! The last WarmUpWindow frame times of one kind of frame
	class SettleWindow
	{
	  public:
		void add(double ms)
		{
			m_last[m_count % WarmUpWindow] = ms;
			++m_count;
		}

		bool used() const { return m_count != 0; }

		//! Whether the last WarmUpWindow times are within WarmUpTolerance of each other (the largest against the smallest)
		bool settled() const
		{
			if (m_count < WarmUpWindow)
			{
				return false;
			}
			const auto [low, high] = std::minmax_element(std::begin(m_last), std::end(m_last));
			return *high - *low <= WarmUpTolerance * *low;
		}

	  private:
		double   m_last[WarmUpWindow] = {};
		unsigned m_count              = 0;
	};

	//! The frames of a cloud series: what runs before each one, and its kind
	struct CloudFrames
	{
		BeforeFrame before; //!< called before each frame, outside the timed region (may be empty)
		//! the kind of frame 'f', below 'kinds', when the frames are of several kinds timed apart (colors): 0 a switch frame,
		//! k the k-th still frame after a switch (ScenarioRun::frameKind). Empty: one kind
		std::function<unsigned(unsigned frame)> kind;
		unsigned kinds  = 1; //!< the number of kinds of 'kind' (ScenarioRun::frameKinds); each one settles apart in the warm-up
		unsigned period = 1; //!< the warm-up ends on a multiple of it (ScenarioRun::period)
		//! switchevery= (#227): the frames from one switch to the next, when the line also gives the time of each position
		//! of a still frame after the switch. Empty: the line of #204
		std::optional<unsigned> stillPositions;
	};

	//! "n/a" for no value, else the median of the values with 4 decimals
	std::string MedianText(const std::vector<double>& values)
	{
		if (values.empty())
		{
			return "n/a";
		}
		char text[32];
		std::snprintf(text, sizeof(text), "%.4f", Median(values));
		return text;
	}

	//! Warms up, then times 'frames' level-0 frames of the cloud, its cache on or off; prints one result line
	/** The only route to a timed frame of a cloud: every series warms up first, and its line says how the warm-up ended.
	    \param moving the camera flag of the frames
	    \param label the first word of the result line
	    \param order the order of the points of the cloud (the line names it)
	    \return false (with a message on stderr) when the context has "Use VBOs" off (vbos=0) and a frame did not draw from RAM
	**/
	bool RunCloudSeries(GLTestHarness& h, ccPointCloud& cloud, bool cached, unsigned frames, bool full, bool moving, const char* label,
	                    const CloudFrames& frameSet, CloudFixtures::PointOrder order, bool frameTimes = false)
	{
		using Clock               = std::chrono::steady_clock;
		QOpenGLFunctions_2_1& gl  = *h.gl();
		CC_DRAW_CONTEXT&      ctx = h.context();
		ccGLCacheTestAccess::SetCloudCacheEnabled(cached);
		const char* cache = cached ? "cached" : "perframe";

		struct FrameTime
		{
			double ms       = 0.0; //!< the draw() call, and the glFinish of 'full'
			double submitMs = 0.0; //!< the draw() call alone
		};
		// whether every frame so far drew on the path Old with no VBO held: the arrays in RAM (vbos=, #237)
		bool fromRam = true;
		// one frame, warm-up or timed: the same work
		auto drawFrame = [&](unsigned f, ccGLDrawStats& stats)
		{
			if (frameSet.before)
			{
				frameSet.before(f);
			}
			// a frame of the window: the LOD flags are reset once per paint, level 0
			ctx.cameraMoving             = moving;
			ctx.currentLODLevel          = 0;
			ccOneWayFlagTestAccess::NewRound(ctx.moreLODPointsAvailable);
			ccOneWayFlagTestAccess::NewRound(ctx.higherLODLevelsAvailable);
			gl.glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

			stats                         = ccGLDrawStats();
			ctx.drawStats                 = &stats;
			const Clock::time_point start = Clock::now();
			cloud.draw(ctx);
			const Clock::time_point submitted = Clock::now();
			if (full)
			{
				// full frame time: the GPU work of this frame is inside the timed region
				gl.glFinish();
			}
			const Clock::time_point stop = Clock::now();
			ctx.drawStats                = nullptr;
			// drains the GPU queue outside the timed region, so each frame starts from the same state
			gl.glFinish();
			if (cloud.lastDrawPath() != ccPointCloud::DrawPath::Old || cloud.vboSize() != 0)
			{
				fromRam = false;
			}
			FrameTime time;
			time.ms       = std::chrono::duration<double, std::milli>(stop - start).count();
			time.submitMs = std::chrono::duration<double, std::milli>(submitted - start).count();
			return time;
		};
		const bool     split = static_cast<bool>(frameSet.kind);
		const unsigned kinds = split ? frameSet.kinds : 1;
		// 0: a change frame (every frame of a series that does not split); k: the k-th still frame after a change
		auto kindOf = [&](unsigned f)
		{ return split ? frameSet.kind(f) : 0u; };
		auto isChange = [&](unsigned f)
		{ return kindOf(f) == 0; };

		// warm-up: untimed frames until each kind of frame settles, or a cap
		ccGLDrawStats             last;
		std::vector<double>       warmUpTimes;
		std::vector<SettleWindow> windows(kinds); // by kind of frame
		const unsigned            minFrames   = WarmUpWindow * kinds;
		bool                      settled     = false;
		unsigned                  warmUpCount = 0;
		const Clock::time_point warmUpStart = Clock::now();
		for (;;)
		{
			const double ms = drawFrame(warmUpCount, last).ms;
			windows.at(kindOf(warmUpCount)).add(ms);
			warmUpTimes.push_back(ms);
			++warmUpCount;
			settled = std::all_of(windows.begin(), windows.end(), [](const SettleWindow& w)
			                      { return !w.used() || w.settled(); });
			if (settled || warmUpCount >= WarmUpMaxFrames)
			{
				break;
			}
			if (warmUpCount >= minFrames && std::chrono::duration<double, std::milli>(Clock::now() - warmUpStart).count() >= WarmUpMaxMs)
			{
				break;
			}
		}
		// to the end of the round of the scenario: frame 0 of the timed series then makes its change
		for (; warmUpCount % frameSet.period != 0; ++warmUpCount)
		{
			warmUpTimes.push_back(drawFrame(warmUpCount, last).ms);
		}

		bool                   pathKnown = false;
		bool                   mixed     = false;
		ccPointCloud::DrawPath path      = ccPointCloud::DrawPath::Old;
		std::vector<double>    times, submitTimes;     // every timed frame
		std::vector<double>    switchTimes, stillTimes; // split: the frames of each kind
		std::vector<double>    switchSubmitTimes;
		std::vector<std::vector<double>> stillTimesAt(kinds); // split: the still frames by position after the change (index 0 stays empty)
		times.reserve(frames);
		submitTimes.reserve(frames);
		for (unsigned f = 0; f < frames; ++f)
		{
			const FrameTime time = drawFrame(f, last);
			if (!pathKnown)
			{
				path      = cloud.lastDrawPath();
				pathKnown = true;
			}
			else if (cloud.lastDrawPath() != path)
			{
				mixed = true;
			}
			times.push_back(time.ms);
			submitTimes.push_back(time.submitMs);
			if (split && isChange(f))
			{
				switchTimes.push_back(time.ms);
				switchSubmitTimes.push_back(time.submitMs);
			}
			else if (split)
			{
				stillTimes.push_back(time.ms);
				stillTimesAt.at(kindOf(f)).push_back(time.ms);
			}
		}

		std::fprintf(stderr, "BenchMeshDraw: %s %s first_frame_ms=%.4f\n", label, cache, warmUpTimes.front());
		if (!settled)
		{
			std::fprintf(stderr, "BenchMeshDraw: %s %s the frame time did not settle in %u warm-up frames: its times are not steady times\n",
			             label, cache, warmUpCount);
		}
		if (frameTimes)
		{
			for (const std::vector<double>* list : {&warmUpTimes, &times})
			{
				std::fprintf(stderr, "BenchMeshDraw: %s %s %s=", label, cache, list == &warmUpTimes ? "warmup_ms" : "frame_ms");
				for (double t : *list)
				{
					std::fprintf(stderr, "%.2f,", t);
				}
				std::fprintf(stderr, "\n");
			}
			if (frameSet.stillPositions)
			{
				// the timed still frames again, by position after the switch (#227)
				for (unsigned k = 1; k < kinds; ++k)
				{
					std::fprintf(stderr, "BenchMeshDraw: %s %s still%u_ms=", label, cache, k);
					for (double t : stillTimesAt[k])
					{
						std::fprintf(stderr, "%.2f,", t);
					}
					std::fprintf(stderr, "\n");
				}
			}
		}
		// 'ms' of a series that splits: the switch frames (the user action); no switch frame (hold=1): every frame
		const bool ofSwitches = !switchTimes.empty();
		std::printf("%s %s path=%s ms=%.4f pointsSent=%llu lodPasses=%llu submitMs=%.4f cloudDrawCalls=%llu blocksDrawn=%llu blocksTotal=%llu"
		            " bytesBufferBuilds=%llu bytesStreamUploads=%llu order=%s warmupFrames=%u warmupSettled=%d"
		            " vbos=%d vboBytes=%llu fromRam=%d",
		            label, cache,
		            mixed ? "Mixed" : (path == ccPointCloud::DrawPath::Cached ? "Cached" : "Old"),
		            Median(ofSwitches ? switchTimes : times),
		            static_cast<unsigned long long>(last.pointsSent), static_cast<unsigned long long>(last.lodPasses),
		            Median(ofSwitches ? switchSubmitTimes : submitTimes),
		            static_cast<unsigned long long>(last.cloudDrawCalls), static_cast<unsigned long long>(last.blocksDrawn),
		            static_cast<unsigned long long>(last.blocksTotal), static_cast<unsigned long long>(last.bytesBufferBuilds),
		            static_cast<unsigned long long>(last.bytesStreamUploads), CloudFixtures::PointOrderName(order), warmUpCount, settled ? 1 : 0,
		            ctx.useVBOs ? 1 : 0, static_cast<unsigned long long>(cloud.vboSize()), fromRam ? 1 : 0);
		if (split)
		{
			std::printf(" msSwitch=%s msStill=%s", MedianText(switchTimes).c_str(), MedianText(stillTimes).c_str());
		}
		if (frameSet.stillPositions)
		{
			std::printf(" switchEvery=%u", *frameSet.stillPositions);
			for (unsigned k = 1; k < kinds; ++k)
			{
				std::printf(" msStill%u=%s", k, MedianText(stillTimesAt[k]).c_str());
			}
		}
		std::printf("\n");
		if (!ctx.useVBOs && !fromRam)
		{
			// the line would be labelled vbos=0 with a frame that the GPU cache or a VBO drew
			std::fprintf(stderr, "BenchMeshDraw: %s %s vbos=0: a frame did not draw from RAM (the cloud cache drew it, or the cloud holds a VBO)\n", label, cache);
			return false;
		}
		return true;
	}

	//! scene=cloud: one cloud, moving frames on the slow path (the LOD pass of level 0), then on the cached stride draw
	/** \return the exit code of the program **/
	int RunCloudScene(GLTestHarness& h, const Options& o)
	{
		StubDisplay                   display;
		// zoom: the scan order, so the blocks out of the zoomed view can be skipped (#204)
		const CloudFixtures::PointOrder order = o.order.value_or(o.scenario == Scenario::Zoom ? CloudFixtures::PointOrder::Scan : CloudFixtures::PointOrder::Random);
		std::unique_ptr<ccPointCloud>   cloud = CloudFixtures::MakeCloud(static_cast<unsigned>(o.triangleCount), order);
		if (!cloud)
		{
			std::fprintf(stderr, "BenchMeshDraw: cannot build a cloud of %lu points\n", o.triangleCount);
			return 1;
		}
		cloud->showColors(true);
		if (o.scenario == Scenario::Colors || o.scenario == Scenario::Range)
		{
			// the colors come from the scalar field
			cloud->showColors(false);
			cloud->showSF(true);
		}
		cloud->setDisplay(&display); // an entity draws only in its own display

		CC_DRAW_CONTEXT& ctx    = h.context();
		ctx.display             = &display;
		ctx.drawingFlags        = CC_DRAW_3D | (o.lodActivated() ? CC_LOD_ACTIVATED : 0);
		ctx.decimateCloudOnMove = o.decimates();
		ctx.stereoPassIndex     = 0;
		if (o.over)
		{
			// the setting "When moved, decimate clouds over": both paths read it (task 15)
			ctx.minLODPointCount = static_cast<unsigned>(*o.over);
		}
		std::fprintf(stderr, "BenchMeshDraw: timing=%s scene=cloud points=%lu zoom=%g moving=%d over=%u decimate=%d lod=%d order=%s vbos=%d\n",
		             o.full ? "full" : "cpu", o.triangleCount, o.zoom, o.moving ? 1 : 0, ctx.minLODPointCount, o.decimates() ? 1 : 0,
		             o.lodActivated() ? 1 : 0, CloudFixtures::PointOrderName(order), ctx.useVBOs ? 1 : 0);

		int code = 0;
		{
			std::optional<ScenarioRun> run;
			if (o.scenario)
			{
				// colors: the switch frames and the still frames are timed apart (#204)
				run = ScenarioRun::Make(*o.scenario, {cloud.get()}, cloud->getOwnBB(), static_cast<unsigned>(o.frames), o.switchEvery.value_or(SwitchEvery::EveryOtherFrame()));
			}
			const bool                                atWindowSize = o.scenario.has_value();
			std::unique_ptr<QOpenGLFramebufferObject> fbo          = MakeFramebuffer(atWindowSize ? ScenarioWidth : GLTestHarness::ImageSize,
                                                                            atWindowSize ? ScenarioHeight : GLTestHarness::ImageSize);
			if (!fbo || (o.scenario && (!run || !run->printCentres(*h.gl()))))
			{
				code = 1;
			}
			else
			{
				if (!o.scenario)
				{
					// the view holds the cloud, centred on the centre of its box (the pivot)
					SetView(*h.gl(), cloud->getOwnBB(), o.zoom);
				}
				// else: printCentres loaded the view of frame 0

				// still frames until the LOD structure is ready (as in the application, the draw starts the build).
				// Without decimation or without the L.O.D. flag, the draw never starts the build: nothing to wait for
				ccGLCacheTestAccess::SetCloudCacheEnabled(false);
				ctx.cameraMoving    = false;
				const bool needLod  = o.decimates() && o.lodActivated() && cloud->size() > ctx.minLODPointCount;
				const bool lodReady = !needLod || QTest::qWaitFor([&]()
				                                      {
					                                      ctx.currentLODLevel = 0;
					                                      cloud->draw(ctx);
					                                      h.gl()->glFinish();
					                                      return cloud->hasUsableLOD(); },
				                                      600000);
				if (!lodReady)
				{
					std::fprintf(stderr, "BenchMeshDraw: the LOD structure of the cloud is not ready\n");
					code = 1;
				}
				else if (run)
				{
					// the application defaults (#201): the cloud cache on in the cached series, block culling on
					ccPointCloud::SetBlockCullingEnabled(true);
					const unsigned    n     = static_cast<unsigned>(o.frames);
					const char*       label = ScenarioName(*o.scenario);
					if (o.hold)
					{
						run->holdChange();
					}
					CloudFrames frameSet;
					frameSet.before = [&](unsigned f)
					{ run->beforeFrame(*h.gl(), f); };
					if (run->splitsFrames())
					{
						frameSet.kind = [&](unsigned f)
						{ return run->frameKind(f); };
						frameSet.kinds = run->frameKinds();
					}
					frameSet.period = run->period();
					if (o.switchEvery)
					{
						frameSet.stillPositions = o.switchEvery->frames();
						std::fprintf(stderr, "BenchMeshDraw: diagnostic run (#227): switchevery=%u\n", o.switchEvery->frames());
					}
					if (o.series != "cp" || o.hold)
					{
						std::fprintf(stderr, "BenchMeshDraw: diagnostic run (#204): series=%s hold=%d\n", o.series.c_str(), o.hold ? 1 : 0);
					}
					for (char which : o.series)
					{
						if (!RunCloudSeries(h, *cloud, which == 'c', n, o.full, o.moving, label, frameSet, order, o.frameTimes))
						{
							code = 1;
						}
					}
					std::fflush(stdout);
				}
				else
				{
					const unsigned n = static_cast<unsigned>(o.frames);
					for (bool cached : {false, true})
					{
						if (!RunCloudSeries(h, *cloud, cached, n, o.full, true, "moving", {}, order))
						{
							code = 1;
						}
					}
					std::fflush(stdout);
				}
				fbo->release();
			}
		}
		ccGLCacheTestAccess::SetCloudCacheEnabled(false);
		// the cloud (and its GL buffers) goes before the harness releases the context
		cloud->setDisplay(nullptr);
		cloud.reset();
		return code;
	}

	bool ParseUnsigned(const char* text, unsigned long& value)
	{
		char* end = nullptr;
		value     = std::strtoul(text, &end, 10);
		return end && end != text && *end == '\0';
	}

	bool ParseDouble(const char* text, double& value)
	{
		char* end = nullptr;
		value     = std::strtod(text, &end);
		return end && end != text && *end == '\0';
	}

	bool ParseFlag(const char* text, bool& value)
	{
		if (std::strcmp(text, "0") == 0 || std::strcmp(text, "1") == 0)
		{
			value = (text[0] == '1');
			return true;
		}
		return false;
	}

	//! Display mode of a name given by modeName
	bool ParseMode(const char* text, Mode& mode)
	{
		for (Mode candidate : allModes())
		{
			if (std::strcmp(text, modeName(candidate)) == 0)
			{
				mode = candidate;
				return true;
			}
		}
		return false;
	}

	//! Reads one key=value option. A key whose feature does not exist yet is refused (with a message).
	bool ParseOption(const char* arg, Options& o)
	{
		const char* eq = std::strchr(arg, '=');
		if (!eq)
		{
			return false;
		}
		const std::string key(arg, eq);
		const char*       value = eq + 1;
		if (o.scenarioSetKey.empty() && (key == "zoom" || key == "culling" || key == "cloudcache" || key == "tablechange"))
		{
			// a scenario sets this one itself (main refuses it with scenario=)
			o.scenarioSetKey = key;
		}
		if (key == "scene")
		{
			return ParseScene(value, o.scene);
		}
		if (key == "scenario")
		{
			return ParseScenario(value, o.scenario);
		}
		if (key == "count")
		{
			return ParseUnsigned(value, o.count) && o.count >= 1 && o.count <= 10000000ul;
		}
		if (key == "zoom")
		{
			return ParseDouble(value, o.zoom) && o.zoom >= 1.0;
		}
		if (key == "moving")
		{
			return ParseFlag(value, o.moving);
		}
		if (key == "normals")
		{
			return ParseFlag(value, o.normals);
		}
		if (key == "cloudcache")
		{
			return ParseFlag(value, o.cloudCache);
		}
		if (key == "tablechange")
		{
			return ParseFlag(value, o.tableChange);
		}
		if (key == "vbos")
		{
			// a setting of the window, not of a scenario: every scene and scenario takes it (#237)
			return ParseFlag(value, o.vbos);
		}
		if (key == "culling")
		{
			// 1: the cached draws cull, and the share of skipped blocks is printed first
			return ParseFlag(value, o.culling);
		}
		if (key == "decimate" || key == "lod")
		{
			bool flag = false;
			if (!ParseFlag(value, flag))
			{
				return false;
			}
			(key == "decimate" ? o.decimate : o.lod) = flag;
			return true;
		}
		if (o.cloudScenarioKey.empty() && (key == "series" || key == "frametimes" || key == "hold"))
		{
			// an option of a cloud scenario (main refuses it elsewhere)
			o.cloudScenarioKey = key;
		}
		if (key == "order")
		{
			for (CloudFixtures::PointOrder candidate : {CloudFixtures::PointOrder::Random, CloudFixtures::PointOrder::Scan})
			{
				if (std::strcmp(value, CloudFixtures::PointOrderName(candidate)) == 0)
				{
					o.order = candidate;
					return true;
				}
			}
			std::fprintf(stderr, "BenchMeshDraw: order= is random or scan\n");
			return false;
		}
		if (key == "series")
		{
			o.series = value;
			return !o.series.empty() && o.series.find_first_not_of("cp") == std::string::npos;
		}
		if (key == "frametimes")
		{
			return ParseFlag(value, o.frameTimes);
		}
		if (key == "hold")
		{
			return ParseFlag(value, o.hold);
		}
		if (key == "switchevery")
		{
			unsigned long frames = 0;
			if (ParseUnsigned(value, frames))
			{
				o.switchEvery = SwitchEvery::FromOption(frames);
			}
			if (!o.switchEvery)
			{
				std::fprintf(stderr, "BenchMeshDraw: switchevery= is a number of frames from 2 to %u\n", SwitchEvery::MaxFrames);
			}
			return o.switchEvery.has_value();
		}
		if (key == "over")
		{
			// the one "decimate while moving" setting of both paths (task 15)
			unsigned long over = 0;
			if (!ParseUnsigned(value, over) || over == 0 || over > 0xFFFFFFFFul)
			{
				return false;
			}
			o.over = over;
			return true;
		}
		return false;
	}
} // namespace

int main(int argc, char** argv)
{
	QGuiApplication app(argc, argv);

	Options o;
	bool    ok = (argc >= 3 && ParseUnsigned(argv[1], o.triangleCount) && ParseUnsigned(argv[2], o.frames)
               && o.triangleCount != 0 && o.triangleCount <= 0xFFFFFFFFul && o.frames >= 2);
	bool    modeSeen = false;
	for (int i = 3; ok && i < argc; ++i)
	{
		if (std::strchr(argv[i], '='))
		{
			ok = ParseOption(argv[i], o);
		}
		else if (std::strcmp(argv[i], "full") == 0 && !o.full)
		{
			o.full = true;
		}
		else if (!modeSeen && !o.full)
		{
			ok       = ParseMode(argv[i], o.mode);
			modeSeen = true;
		}
		else
		{
			ok = false;
		}
	}
	if (ok && o.scenario)
	{
		// the scenario sets the view, the culling, the caches and the display mode (#201): an option that would change them
		// would label the run with settings it did not have
		const char* name = ScenarioName(*o.scenario);
		if (o.scene != Scene::Grid && o.scene != Scene::Cloud)
		{
			std::fprintf(stderr, "BenchMeshDraw: scenario= needs scene=grid or scene=cloud\n");
			ok = false;
		}
		else if (!o.scenarioSetKey.empty())
		{
			std::fprintf(stderr, "BenchMeshDraw: scenario= sets %s= itself\n", o.scenarioSetKey.c_str());
			ok = false;
		}
		else if (modeSeen)
		{
			std::fprintf(stderr, "BenchMeshDraw: scenario= sets the display mode itself\n");
			ok = false;
		}
		else if (*o.scenario == Scenario::Orbit && !o.moving)
		{
			std::fprintf(stderr, "BenchMeshDraw: scenario=orbit needs moving=1\n");
			ok = false;
		}
		else if (*o.scenario != Scenario::Orbit && o.moving)
		{
			std::fprintf(stderr, "BenchMeshDraw: scenario=%s needs a still camera (no moving=1)\n", name);
			ok = false;
		}
		else
		{
			// the application defaults: block culling on; the zoom and the display mode of the scenario
			o.culling = true;
			o.zoom    = (*o.scenario == Scenario::Zoom) ? ScenarioZoom : 1.0;
			o.mode    = (*o.scenario == Scenario::Colors || *o.scenario == Scenario::Range) ? Mode::SF : Mode::RGB;
		}
	}
	if (ok && o.order && o.scene != Scene::Cloud)
	{
		// the meshes have one order: the run would be labelled with an order it did not have
		std::fprintf(stderr, "BenchMeshDraw: order= needs scene=cloud\n");
		ok = false;
	}
	if (ok && !o.cloudScenarioKey.empty() && (o.scene != Scene::Cloud || !o.scenario))
	{
		// only the series of a cloud scenario read them
		std::fprintf(stderr, "BenchMeshDraw: series=, frametimes= and hold= need scene=cloud with scenario= (%s= given)\n", o.cloudScenarioKey.c_str());
		ok = false;
	}
	if (ok && o.switchEvery && (o.scene != Scene::Cloud || o.scenario != Scenario::Colors))
	{
		// only colors on a cloud has still frames after a switch
		std::fprintf(stderr, "BenchMeshDraw: switchevery= needs scene=cloud with scenario=colors\n");
		ok = false;
	}
	if (ok && o.switchEvery && o.hold)
	{
		// hold=1 makes no switch: the run would be labelled with positions after a switch that it does not have
		std::fprintf(stderr, "BenchMeshDraw: switchevery= needs a run that switches (no hold=1)\n");
		ok = false;
	}
	if (ok && o.tableChange && o.scene != Scene::Hidden30)
	{
		// a scene with no visibility table has no table to change
		std::fprintf(stderr, "BenchMeshDraw: tablechange=1 needs scene=hidden30\n");
		ok = false;
	}
	if (ok && o.over && !o.moving)
	{
		// a still frame never reads the setting (R3): the run would be labelled with a setting it did not have
		std::fprintf(stderr, "BenchMeshDraw: over= needs moving=1\n");
		ok = false;
	}
	if (ok && (o.decimate || o.lod) && !o.moving && !o.scenario)
	{
		// a still frame never decimates: the run would be labelled with a setting it did not have.
		// A scenario passes the settings of the window on every call, still camera or not (#201)
		std::fprintf(stderr, "BenchMeshDraw: decimate= and lod= need moving=1\n");
		ok = false;
	}
	if (ok && o.scene == Scene::Cloud && !o.moving && !o.scenario)
	{
		// the cloud series compare the two paths of a moving frame only
		std::fprintf(stderr, "BenchMeshDraw: scene=cloud needs moving=1\n");
		ok = false;
	}
	if (ok && o.scene == Scene::TriNormals)
	{
		// the scene is the display mode TriNormals; another mode would label the run with a scene it does not draw
		ok     = (!modeSeen || o.mode == Mode::TriNormals);
		o.mode = Mode::TriNormals;
	}
	if (!ok)
	{
		std::fprintf(stderr, "Use: BenchMeshDraw <triangleCount> <frames> [mode] [full] [scene=grid|hidden30|materials16|materialsAlt|planes|trinormals|cloud] "
		                     "[count=<meshes>] [zoom=<factor>=1+] [moving=0|1] [over=<count>] [decimate=0|1] [lod=0|1] [normals=0|1] [cloudcache=0|1] [culling=0|1] [tablechange=0|1] [vbos=0|1] "
		                     "[scenario=view|orbit|zoom|colors|cut] [order=random|scan] [series=<c|p letters>] [frametimes=0|1] [hold=0|1] [switchevery=<frames>=2..40]\n"
		                     "   (triangleCount >= 1, frames >= 2, mode: a GLTestHarness mode name, default RGB; "
		                     "over=, decimate=, lod= and scene=cloud need moving=1, except decimate=, lod= and scene=cloud with scenario=; "
		                     "culling=1 also prints the share of skipped blocks; order= needs scene=cloud; series=, frametimes= and hold= need "
		                     "scene=cloud with scenario=; switchevery= needs scene=cloud with scenario=colors and no hold=1; "
		                     "scenario=: see the header of BenchMeshDraw.cpp)\n");
		return 2;
	}

	GLTestHarness h;
	if (!h.create())
	{
		// "(skip)": ctest skips a smoke run on this line (SKIP_REGULAR_EXPRESSION), except when GL is required
		// the text of the answer comes from TestMachine, as the answer of a test (#79)
		const TestMachine::Answer answer = TestMachine::AnswerFor(QStringLiteral("no OpenGL 2.1 compatibility context"), TestMachine::MustHaveAll());
		std::fprintf(stderr, "BenchMeshDraw: %s%s\n", answer.text.constData(), answer.fails ? "" : " (skip)");
		return 1;
	}
	{
		// which implementation draws (timings of two implementations are not comparable)
		const GLubyte* renderer = h.gl()->glGetString(GL_RENDERER);
		const GLubyte* version  = h.gl()->glGetString(GL_VERSION);
		std::fprintf(stderr, "BenchMeshDraw: GL_RENDERER = '%s', GL_VERSION = '%s'\n",
		             renderer ? reinterpret_cast<const char*>(renderer) : "(null)",
		             version ? reinterpret_cast<const char*>(version) : "(null)");
	}
	// the one draw context of the run (every scene and scenario draws with it): "Cache geometry in GPU memory" (vbos=, #237)
	h.context().useVBOs = o.vbos;

	if (o.scene == Scene::Cloud)
	{
		return RunCloudScene(h, o);
	}

	{
		SceneMeshes s;
		if (!BuildScene(o, h.context(), s))
		{
			return 1;
		}

		// the camera state of a frame (applyMode reset the flags): as ccGLWindowInterface sets it
		CC_DRAW_CONTEXT& ctx    = h.context();
		ctx.cameraMoving        = o.moving;
		ctx.decimateMeshOnMove  = o.decimates();
		ctx.decimateCloudOnMove = false; // the vertices clouds draw whole (normals=1 times the lines, not the cloud LOD)
		ccGLCacheTestAccess::SetCloudCacheEnabled(o.cloudCache);
		if (o.lodActivated())
		{
			ctx.drawingFlags |= CC_LOD_ACTIVATED;
		}
		// the setting "When moved, decimate meshes over": both paths read it, in a moving frame only (task 15)
		if (o.over)
		{
			ctx.minLODTriangleCount = static_cast<unsigned>(*o.over);
		}

		unsigned long long triangles = 0;
		for (ccMesh* mesh : s.meshes)
		{
			triangles += mesh->size();
		}
		std::fprintf(stderr, "BenchMeshDraw: mode=%s timing=%s scene=%s count=%lu triangles=%llu zoom=%g moving=%d over=%u decimate=%d lod=%d normals=%d cloudcache=%d culling=%d vbos=%d\n",
		             modeName(o.mode), o.full ? "full" : "cpu", SceneName(o.scene), o.count, triangles, o.zoom,
		             o.moving ? 1 : 0, ctx.minLODTriangleCount, o.decimates() ? 1 : 0, o.lodActivated() ? 1 : 0, o.normals ? 1 : 0, o.cloudCache ? 1 : 0, o.culling ? 1 : 0, ctx.useVBOs ? 1 : 0);

		// the draw goes to a framebuffer of the size the GL tests use, or of a window with scenario= (#201)
		const bool                                atWindowSize = o.scenario.has_value();
		std::unique_ptr<QOpenGLFramebufferObject> fbo          = MakeFramebuffer(atWindowSize ? ScenarioWidth : GLTestHarness::ImageSize,
                                                                        atWindowSize ? ScenarioHeight : GLTestHarness::ImageSize);
		if (!fbo)
		{
			return 1;
		}
		// the cached series cull or not (the library default is on: culling=0 turns it off; a scenario turns it on)
		ccGenericMesh::SetBlockCullingEnabled(o.culling);

		const unsigned n = static_cast<unsigned>(o.frames);
		if (o.scenario)
		{
			// two series of the scenario, cached then perframe; the change and the view of each frame come from the run
			std::vector<ccPointCloud*> clouds;
			for (ccMesh* mesh : s.meshes)
			{
				clouds.push_back(static_cast<ccPointCloud*>(mesh->getAssociatedCloud()));
			}
			std::optional<ScenarioRun> run = ScenarioRun::Make(*o.scenario, std::move(clouds), s.box, n, SwitchEvery::EveryFrame());
			if (!run || !run->printCentres(*h.gl()))
			{
				fbo->release();
				return 1;
			}
			const char*       label = ScenarioName(*o.scenario);
			const BeforeFrame hook  = [&](unsigned f)
			{ run->beforeFrame(*h.gl(), f); };
			Series cached, perFrame;
			RunSeries(h, s, true, FrameChange::None, n, o.full, cached, label, hook);
			RunSeries(h, s, false, FrameChange::None, n, o.full, perFrame, label, hook);
			const char* layout = LayoutName(s);
			PrintSeries(label, "cached", cached, layout);
			PrintSeries(label, "perframe", perFrame, layout);
			std::fflush(stdout);
			fbo->release();
			ccGLCacheTestAccess::SetMeshCacheEnabled(false);
			return 0;
		}

		SetView(*h.gl(), s.box, o.zoom);
		if (o.culling)
		{
			// the share of skipped blocks of the view, before the timed series
			const bool shown = PrintSkippedShare(*h.gl(), s, ccMeshBlockTriangles, o.zoom) && PrintSkippedShare(*h.gl(), s, 16384, o.zoom);
			if (!shown)
			{
				fbo->release();
				return 1;
			}
		}

		Series staticCached, staticPerFrame, dynamicCached, dynamicPerFrame;
		RunSeries(h, s, true, FrameChange::None, n, o.full, staticCached, ChangeName(FrameChange::None), {});
		RunSeries(h, s, false, FrameChange::None, n, o.full, staticPerFrame, ChangeName(FrameChange::None), {});
		RunSeries(h, s, true, FrameChange::Points, n, o.full, dynamicCached, ChangeName(FrameChange::Points), {});
		RunSeries(h, s, false, FrameChange::Points, n, o.full, dynamicPerFrame, ChangeName(FrameChange::Points), {});
		Series tableCached;
		if (o.tableChange)
		{
			RunSeries(h, s, true, FrameChange::Table, n, o.full, tableCached, ChangeName(FrameChange::Table), {});
		}
		const char* layout = LayoutName(s);
		PrintSeries("static", "cached", staticCached, layout);
		PrintSeries("static", "perframe", staticPerFrame, layout);
		PrintSeries("dynamic", "cached", dynamicCached, layout);
		PrintSeries("dynamic", "perframe", dynamicPerFrame, layout);
		if (o.tableChange)
		{
			PrintSeries("table", "cached", tableCached, layout);
		}
		std::fflush(stdout);

		fbo->release();
		ccGLCacheTestAccess::SetMeshCacheEnabled(false);
		// the meshes (and their GL buffers) go before the harness releases the context
	}

	return 0;
}
