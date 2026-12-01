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

//! Draw-time benchmark of a mesh or a cloud on the UPSTREAM library (the baseline of compare-with-upstream.sh)
/** The same arguments and the same stdout lines as BenchMeshDraw of the fork (its header holds the full description),
    so one script and one summary read both builds. Upstream has one draw path and no draw counters, so:
      - the 'cached' series are not drawn: they print ms=n/a (upstream has no GPU cache);
      - every counter, 'path' and 'layout' print n/a (upstream gives none of them);
      - culling=0 is a true value (upstream never culls).
    Use: BenchMeshDraw <triangleCount> <frames> [mode] [full] [key=value ...]
    Without an OpenGL 2.1 context it prints "no OpenGL 2.1 compatibility context (skip)" and returns 1.
    Mesh scenes print four lines on stdout:
      <static|dynamic> <cached|perframe> path=n/a culling=0 ms=<median|n/a> meshDrawCalls=n/a trianglesSent=n/a
          meshBlocksDrawn=n/a meshBlocksTotal=n/a meshRuns=n/a cloudDrawCalls=n/a normalLinesSent=n/a layout=n/a
          normalLinesFromCache=n/a
    scene=cloud prints two lines:
      moving <perframe|cached> path=n/a ms=<median|n/a> pointsSent=n/a lodPasses=n/a
    'ms' is the median time of one frame (the draw() call of every mesh, or of the cloud); 'full' puts glFinish inside
    the timed region. The first frame of each series is a warm-up: left out of the median and printed on stderr.
    Options (key=value, after the positional arguments), as on the fork:
      scene=grid|hidden30|materials16|materialsAlt|planes|trinormals|cloud   default grid
      count=<meshes>   zoom=<factor>   moving=0|1   normals=0|1
      over=<count>     "When moved, decimate meshes over" (minLODTriangleCount), or "... clouds over" (minLODPointCount)
                       with scene=cloud; needs moving=1
      decimate=0|1     decimateMeshOnMove, or decimateCloudOnMove with scene=cloud; needs moving=1; default: moving
      lod=0|1          CC_LOD_ACTIVATED; needs moving=1; default: moving
    Upstream has no 'camera moving' state: a moving frame is the LOD flag (CC_LOD_ACTIVATED) of the window, as
    ccGLWindowInterface sets it while the camera moves. With decimate=0 or lod=0, a moving frame draws every element.
    Options of the fork that upstream does not have stop the program with a message:
      culling= (no block culling), cloudcache= (no whole-cloud GPU cache), tablechange= (no cached index buffer)
**/

// qCC_db
#include <ccGenericMesh.h>
#include <ccMesh.h>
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
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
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

	//! Draws 'frames' frames of the scene and times each one; returns the median of the frames after the warm-up
	double RunSeries(GLTestHarness& h, SceneMeshes& s, bool dynamic, unsigned frames, bool full)
	{
		using Clock = std::chrono::steady_clock;

		QOpenGLFunctions_2_1& gl     = *h.gl();
		CC_DRAW_CONTEXT&      ctx    = h.context();
		ccPointCloud*         first  = static_cast<ccPointCloud*>(s.meshes.front()->getAssociatedCloud());
		CCVector3*            moved  = const_cast<CCVector3*>(first->getPoint(0)); // in-place write, as an editing tool does
		const CCVector3       origin = *moved;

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

			gl.glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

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

			// drains the GPU queue outside the timed region, so each frame starts from the same state
			gl.glFinish();
			times.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
		}

		*moved = origin;
		if (dynamic)
		{
			first->pointsHaveChanged();
		}
		std::fprintf(stderr, "BenchMeshDraw: %s perframe first_frame_ms=%.4f\n", dynamic ? "dynamic" : "static", times.front());
		return Median(std::vector<double>(times.begin() + 1, times.end()));
	}

	//! One result line of a mesh series; an empty time prints n/a (a series upstream does not have)
	void PrintSeries(const char* change, const char* cache, std::optional<double> ms)
	{
		char msText[32] = "n/a";
		if (ms)
		{
			std::snprintf(msText, sizeof(msText), "%.4f", *ms);
		}
		std::printf("%s %s path=n/a culling=0 ms=%s meshDrawCalls=n/a trianglesSent=n/a meshBlocksDrawn=n/a meshBlocksTotal=n/a"
		            " meshRuns=n/a cloudDrawCalls=n/a normalLinesSent=n/a layout=n/a normalLinesFromCache=n/a\n",
		            change, cache, msText);
	}

	//! Times 'frames' moving level-0 frames of the cloud; returns the median of the frames after the warm-up
	double RunCloudSeries(GLTestHarness& h, ccPointCloud& cloud, unsigned frames, bool full)
	{
		using Clock              = std::chrono::steady_clock;
		QOpenGLFunctions_2_1& gl  = *h.gl();
		CC_DRAW_CONTEXT&      ctx = h.context();

		std::vector<double> times;
		times.reserve(frames);
		for (unsigned f = 0; f < frames; ++f)
		{
			// a moving frame of the window: the LOD flags are reset once per paint, level 0
			ctx.currentLODLevel          = 0;
			ctx.moreLODPointsAvailable   = false;
			ctx.higherLODLevelsAvailable = false;
			gl.glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

			const Clock::time_point start = Clock::now();
			cloud.draw(ctx);
			if (full)
			{
				// full frame time: the GPU work of this frame is inside the timed region
				gl.glFinish();
			}
			const Clock::time_point stop = Clock::now();
			// drains the GPU queue outside the timed region, so each frame starts from the same state
			gl.glFinish();
			times.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
		}
		std::fprintf(stderr, "BenchMeshDraw: moving perframe first_frame_ms=%.4f\n", times.front());
		return Median(std::vector<double>(times.begin() + 1, times.end()));
	}

	//! scene=cloud: one cloud, moving frames on upstream's only path; the cached series prints n/a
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
		ctx.drawingFlags        = CC_DRAW_3D;
		ctx.decimateCloudOnMove = o.decimates();
		ctx.stereoPassIndex     = 0;
		if (o.over)
		{
			ctx.minLODPointCount = static_cast<unsigned>(*o.over);
		}
		std::fprintf(stderr, "BenchMeshDraw: upstream timing=%s scene=cloud points=%lu zoom=%g moving=1 over=%u decimate=%d lod=%d\n",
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

				// as on the fork: the draws of a moving frame start the LOD build; wait until it is ready.
				// Without decimation or without the L.O.D. flag, the draw never starts the build: nothing to wait for
				if (o.lodActivated())
				{
					ctx.drawingFlags |= CC_LOD_ACTIVATED;
				}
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
					const double ms = RunCloudSeries(h, *cloud, static_cast<unsigned>(o.frames), o.full);
					std::printf("moving perframe path=n/a ms=%.4f pointsSent=n/a lodPasses=n/a\n", ms);
					// upstream has no whole-cloud GPU cache
					std::printf("moving cached path=n/a ms=n/a pointsSent=n/a lodPasses=n/a\n");
					std::fflush(stdout);
				}
				fbo.release();
			}
		}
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

	//! Reads one key=value option. A key of the fork that upstream does not have is refused with a message.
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
		if (key == "culling" || key == "cloudcache" || key == "tablechange")
		{
			std::fprintf(stderr, "BenchMeshDraw: %s= is not in upstream CloudCompare (no block culling, no whole-cloud GPU cache, "
			                     "no cached index buffer)\n",
			             key.c_str());
			return false;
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
	if (ok && o.over && !o.moving)
	{
		// a still frame never reads the setting: the run would be labelled with a setting it did not have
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
		                     "[count=<meshes>] [zoom=<factor>=1+] [moving=0|1] [over=<count>] [decimate=0|1] [lod=0|1] [normals=0|1]\n"
		                     "   (upstream build: triangleCount >= 1, frames >= 2, mode: a GLTestHarness mode name, default RGB; "
		                     "over=, decimate=, lod= and scene=cloud need moving=1; culling=, cloudcache=, tablechange= are refused)\n");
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

		// the state of a frame (applyMode reset the flags): as ccGLWindowInterface sets it. Upstream has no
		// 'camera moving' state: a moving frame is the LOD flag of the window
		CC_DRAW_CONTEXT& ctx    = h.context();
		ctx.decimateMeshOnMove  = o.decimates();
		ctx.decimateCloudOnMove = false; // the vertices clouds draw whole (normals=1 times the lines, not the cloud LOD)
		if (o.moving && o.lodActivated())
		{
			ctx.drawingFlags |= CC_LOD_ACTIVATED;
		}
		if (o.over)
		{
			ctx.minLODTriangleCount = static_cast<unsigned>(*o.over);
		}

		unsigned long long triangles = 0;
		for (ccMesh* mesh : s.meshes)
		{
			triangles += mesh->size();
		}
		std::fprintf(stderr, "BenchMeshDraw: upstream mode=%s timing=%s scene=%s count=%lu triangles=%llu zoom=%g moving=%d over=%u decimate=%d lod=%d normals=%d\n",
		             modeName(o.mode), o.full ? "full" : "cpu", SceneName(o.scene), o.count, triangles, o.zoom,
		             o.moving ? 1 : 0, ctx.minLODTriangleCount, o.decimates() ? 1 : 0, o.lodActivated() ? 1 : 0, o.normals ? 1 : 0);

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

		// upstream has no GPU cache: only the per-frame series are drawn
		const unsigned n               = static_cast<unsigned>(o.frames);
		const double   staticPerFrame  = RunSeries(h, s, false, n, o.full);
		const double   dynamicPerFrame = RunSeries(h, s, true, n, o.full);
		PrintSeries("static", "cached", std::nullopt);
		PrintSeries("static", "perframe", staticPerFrame);
		PrintSeries("dynamic", "cached", std::nullopt);
		PrintSeries("dynamic", "perframe", dynamicPerFrame);
		std::fflush(stdout);

		fbo.release();
		// the meshes (and their GL buffers) go before the harness releases the context
	}

	return 0;
}
