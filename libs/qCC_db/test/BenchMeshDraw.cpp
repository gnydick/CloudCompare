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
    The first frame of each series is a warm-up (the cached path builds its buffers then):
    it is left out of the median and printed on stderr.
    A series whose draw takes the glBegin path (Fallback) prints that path and the program goes on.
    Options (key=value, after the positional arguments):
      scene=grid|hidden30|materials16|materialsAlt|planes|trinormals|cloud   default grid
        cloud:        one cloud of <triangleCount> points (CloudFixtures::MakeCloud, colors shown), with its LOD structure
                      built before the series; needs moving=1. Two series, each one of moving level-0 frames:
                        moving <perframe|cached> path=<Cached|Old> ms=<median> pointsSent=<n> lodPasses=<n>
                      perframe: the cloud cache is off, so the frame is the LOD pass of level 0 (the slow path);
                      cached: the stride draw of the cloud cache, at most over x ccGLCachedCloudMovingFactor points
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
                          Default: the CC_DRAW_CONTEXT default. Both paths read it (task 15): the per-frame path decimates
                          a mesh over it; a cached mesh sends at most over x ccGLCachedMeshMovingFactor triangles
                          (ccGLMovingLimit::CachedMesh: every N-th triangle, 'trianglesSent' shows it)
      decimate=0|1        the setting "Decimate meshes on move" (decimateMeshOnMove), or "... clouds on move"
                          (decimateCloudOnMove) with scene=cloud; needs moving=1. Default: 1 when moving=1.
                          0: a moving frame draws every triangle or point on both paths (a cloud builds no LOD structure)
      lod=0|1             the L.O.D. of the window (CC_LOD_ACTIVATED); needs moving=1. Default: 1 when moving=1.
                          0: the per-frame path does not decimate (it needs the flag); a cloud builds no LOD structure.
                          The cached mesh path reads only the camera and 'decimate' (a run with lod=0 shows it)
      culling=0|1        the cached draws skip the blocks out of view (ccGenericMesh::SetBlockCullingEnabled), default 0.
                          The per-frame series never cull. With 1, before the series, for each block size
                          (ccMeshBlockTriangles, then 16384) one line on stdout:
                            share blockTriangles=<n> zoom=<factor> blocksTotal=<n> blocksSkipped=<n> skippedShare=<fraction>
                          The blocks are ranges of each mesh's triangles in mesh order (ccBlockBoxes::ComputeTriangles),
                          summed over the meshes; a block is skipped when the view test of the view of the run rejects its
                          box (ccBlockBoxes::ViewTest::FromGLForPixels, margin TriangleMarginPixels).
      normals=0|1         1: the vertices cloud of each mesh is shown, with its normals as lines (default 0)
      cloudcache=0|1      the clouds draw from their whole-cloud GPU caches (ccPointCloud::SetGLCacheEnabled), default 1.
                          With normals=1: 1 draws the lines from the GPU buffers of the clouds, 0 from RAM (#63)
      tablechange=0|1     1: a fifth series, "table cached": before each frame, vertex 0 of the first mesh is hidden or
                          shown again (a write of the visibility table through its non-const getter). Each frame then
                          makes the kept list and its index buffer again: 'ms' is the time of one table change.
                          Needs a scene with a visibility table (hidden30); default 0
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
#include "GLTestHarness.h"
#include "MeshFixtures.h"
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
		//! the setting "When moved, decimate ... over" (over=); empty: the CC_DRAW_CONTEXT default
		std::optional<unsigned long> over;
		//! decimate= and lod=; empty: the value of 'moving'
		std::optional<bool> decimate;
		std::optional<bool> lod;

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

	//! Draws 'frames' frames of the scene and times each one
	void RunSeries(GLTestHarness& h, SceneMeshes& s, bool cached, FrameChange change, unsigned frames, bool full, Series& result)
	{
		const bool dynamic = (change == FrameChange::Points);
		using Clock = std::chrono::steady_clock;

		ccGenericMesh::SetGLCacheEnabled(cached);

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
		             ChangeName(change), cached ? "cached" : "perframe", result.firstMs);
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

	//! Times 'frames' moving level-0 frames of the cloud, its cache on or off; prints one result line
	void RunCloudSeries(GLTestHarness& h, ccPointCloud& cloud, bool cached, unsigned frames, bool full)
	{
		using Clock              = std::chrono::steady_clock;
		QOpenGLFunctions_2_1& gl  = *h.gl();
		CC_DRAW_CONTEXT&      ctx = h.context();
		ccPointCloud::SetGLCacheEnabled(cached);

		bool                   pathKnown = false;
		bool                   mixed     = false;
		ccPointCloud::DrawPath path      = ccPointCloud::DrawPath::Old;
		ccGLDrawStats          last;
		std::vector<double>    times;
		times.reserve(frames);
		for (unsigned f = 0; f < frames; ++f)
		{
			// a moving frame of the window: the LOD flags are reset once per paint, level 0
			ctx.cameraMoving             = true;
			ctx.currentLODLevel          = 0;
			ctx.moreLODPointsAvailable   = false;
			ctx.higherLODLevelsAvailable = false;
			gl.glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

			ccGLDrawStats stats;
			ctx.drawStats                 = &stats;
			const Clock::time_point start = Clock::now();
			cloud.draw(ctx);
			if (full)
			{
				// full frame time: the GPU work of this frame is inside the timed region
				gl.glFinish();
			}
			const Clock::time_point stop = Clock::now();
			ctx.drawStats                = nullptr;
			// drains the GPU queue outside the timed region, so each frame starts from the same state
			gl.glFinish();

			if (f != 0)
			{
				if (!pathKnown)
				{
					path      = cloud.lastDrawPath();
					pathKnown = true;
				}
				else if (cloud.lastDrawPath() != path)
				{
					mixed = true;
				}
			}
			last = stats;
			times.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
		}
		std::fprintf(stderr, "BenchMeshDraw: moving %s first_frame_ms=%.4f\n", cached ? "cached" : "perframe", times.front());
		std::printf("moving %s path=%s ms=%.4f pointsSent=%llu lodPasses=%llu\n", cached ? "cached" : "perframe",
		            mixed ? "Mixed" : (path == ccPointCloud::DrawPath::Cached ? "Cached" : "Old"),
		            Median(std::vector<double>(times.begin() + 1, times.end())),
		            static_cast<unsigned long long>(last.pointsSent), static_cast<unsigned long long>(last.lodPasses));
	}

	//! scene=cloud: one cloud, moving frames on the slow path (the LOD pass of level 0), then on the cached stride draw
	/** \return the exit code of the program **/
	int RunCloudScene(GLTestHarness& h, const Options& o)
	{
		StubDisplay                   display;
		std::unique_ptr<ccPointCloud> cloud = CloudFixtures::MakeCloud(static_cast<unsigned>(o.triangleCount));
		if (!cloud)
		{
			std::fprintf(stderr, "BenchMeshDraw: cannot build a cloud of %lu points\n", o.triangleCount);
			return 1;
		}
		cloud->showColors(true);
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
		std::fprintf(stderr, "BenchMeshDraw: timing=%s scene=cloud points=%lu zoom=%g moving=1 over=%u decimate=%d lod=%d\n",
		             o.full ? "full" : "cpu", o.triangleCount, o.zoom, ctx.minLODPointCount, o.decimates() ? 1 : 0,
		             o.lodActivated() ? 1 : 0);

		int code = 0;
		{
			QOpenGLFramebufferObjectFormat fboFormat;
			fboFormat.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
			fboFormat.setInternalTextureFormat(GL_RGBA8);
			QOpenGLFramebufferObject fbo(GLTestHarness::ImageSize, GLTestHarness::ImageSize, fboFormat);
			if (!fbo.isValid() || !fbo.bind())
			{
				std::fprintf(stderr, "BenchMeshDraw: cannot bind a framebuffer\n");
				code = 1;
			}
			else
			{
				// the view holds the cloud, centred on the centre of its box (the pivot)
				SetView(*h.gl(), cloud->getOwnBB(), o.zoom);

				// still frames until the LOD structure is ready (as in the application, the draw starts the build).
				// Without decimation or without the L.O.D. flag, the draw never starts the build: nothing to wait for
				ccPointCloud::SetGLCacheEnabled(false);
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
				else
				{
					const unsigned n = static_cast<unsigned>(o.frames);
					RunCloudSeries(h, *cloud, false, n, o.full);
					RunCloudSeries(h, *cloud, true, n, o.full);
					std::fflush(stdout);
				}
				fbo.release();
			}
		}
		ccPointCloud::SetGLCacheEnabled(false);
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
		if (key == "scene")
		{
			return ParseScene(value, o.scene);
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
	if (ok && (o.decimate || o.lod) && !o.moving)
	{
		// a still frame never decimates: the run would be labelled with a setting it did not have
		std::fprintf(stderr, "BenchMeshDraw: decimate= and lod= need moving=1\n");
		ok = false;
	}
	if (ok && o.scene == Scene::Cloud && !o.moving)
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
		                     "[count=<meshes>] [zoom=<factor>=1+] [moving=0|1] [over=<count>] [decimate=0|1] [lod=0|1] [normals=0|1] [cloudcache=0|1] [culling=0|1] [tablechange=0|1]\n"
		                     "   (triangleCount >= 1, frames >= 2, mode: a GLTestHarness mode name, default RGB; "
		                     "over=, decimate=, lod= and scene=cloud need moving=1; culling=1 also prints the share of skipped blocks)\n");
		return 2;
	}

	GLTestHarness h;
	if (!h.create())
	{
		// "(skip)": ctest skips a smoke run on this line (SKIP_REGULAR_EXPRESSION), except when GL is required
		const bool required = (qgetenv("CC_TEST_REQUIRE_GL") == "1");
		std::fprintf(stderr, "BenchMeshDraw: no OpenGL 2.1 compatibility context%s\n", required ? ", and CC_TEST_REQUIRE_GL is 1" : " (skip)");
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
		ccPointCloud::SetGLCacheEnabled(o.cloudCache);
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
		std::fprintf(stderr, "BenchMeshDraw: mode=%s timing=%s scene=%s count=%lu triangles=%llu zoom=%g moving=%d over=%u decimate=%d lod=%d normals=%d cloudcache=%d culling=%d\n",
		             modeName(o.mode), o.full ? "full" : "cpu", SceneName(o.scene), o.count, triangles, o.zoom,
		             o.moving ? 1 : 0, ctx.minLODTriangleCount, o.decimates() ? 1 : 0, o.lodActivated() ? 1 : 0, o.normals ? 1 : 0, o.cloudCache ? 1 : 0, o.culling ? 1 : 0);

		// the draw goes to a framebuffer of the size the GL tests use
		QOpenGLFramebufferObjectFormat fboFormat;
		fboFormat.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
		fboFormat.setInternalTextureFormat(GL_RGBA8);
		QOpenGLFramebufferObject fbo(GLTestHarness::ImageSize, GLTestHarness::ImageSize, fboFormat);
		if (!fbo.isValid() || !fbo.bind())
		{
			std::fprintf(stderr, "BenchMeshDraw: cannot bind a framebuffer\n");
			return 1;
		}
		SetView(*h.gl(), s.box, o.zoom);

		if (o.culling)
		{
			// the share of skipped blocks of the view, before the timed series
			const bool shown = PrintSkippedShare(*h.gl(), s, ccMeshBlockTriangles, o.zoom) && PrintSkippedShare(*h.gl(), s, 16384, o.zoom);
			if (!shown)
			{
				fbo.release();
				return 1;
			}
		}
		// the cached series cull or not (the library default is on: culling=0 turns it off)
		ccGenericMesh::SetBlockCullingEnabled(o.culling);

		Series         staticCached, staticPerFrame, dynamicCached, dynamicPerFrame;
		const unsigned n = static_cast<unsigned>(o.frames);
		RunSeries(h, s, true, FrameChange::None, n, o.full, staticCached);
		RunSeries(h, s, false, FrameChange::None, n, o.full, staticPerFrame);
		RunSeries(h, s, true, FrameChange::Points, n, o.full, dynamicCached);
		RunSeries(h, s, false, FrameChange::Points, n, o.full, dynamicPerFrame);
		Series tableCached;
		if (o.tableChange)
		{
			RunSeries(h, s, true, FrameChange::Table, n, o.full, tableCached);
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

		fbo.release();
		ccGenericMesh::SetGLCacheEnabled(false);
		// the meshes (and their GL buffers) go before the harness releases the context
	}

	return 0;
}
