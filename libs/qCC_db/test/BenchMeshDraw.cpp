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

//! Draw-time benchmark of a mesh: cached GPU buffers against the per-frame shader path
/** Use: BenchMeshDraw <triangleCount> <frames> [mode] [full]
    It prints two lines on stdout:
      static cached_ms=<median> perframe_ms=<median>
      dynamic cached_ms=<median> perframe_ms=<median>
    Each value is the median time of one draw() call (no glFinish inside the timed region).
    'mode': a display mode name of GLTestHarness (modeName), default RGB.
    'full': glFinish goes inside the timed region (full frame time, GPU included).
    'static': nothing changes between frames. 'dynamic': before each frame, one vertex moves
    and pointsHaveChanged() is called.
    The first frame of each series is a warm-up (the cached path builds its buffers then):
    it is left out of the median and printed on stderr.
    The mode must be one that both paths draw with shaders (RGB: per-vertex colors).
    The program stops with a message when a draw takes another path than the expected one.
**/

// qCC_db
#include <ccGenericMesh.h>
#include <ccMesh.h>
#include <ccPointCloud.h>

// Local
#include "GLTestHarness.h"
#include "MeshFixtures.h"

// Qt
#include <QGuiApplication>
#include <QOpenGLFramebufferObject>

// System
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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

	//! Sets the viewport and an orthographic view on the box of the mesh (the view of GLTestHarness::render)
	void SetView(QOpenGLFunctions_2_1& gl, const ccBBox& box)
	{
		const CCVector3 minCorner = box.minCorner();
		const CCVector3 maxCorner = box.maxCorner();
		const double    marginX   = std::max(0.05 * (static_cast<double>(maxCorner.x) - minCorner.x), 1.0e-3);
		const double    marginY   = std::max(0.05 * (static_cast<double>(maxCorner.y) - minCorner.y), 1.0e-3);
		const double    marginZ   = std::max(0.05 * (static_cast<double>(maxCorner.z) - minCorner.z), 1.0e-3);

		gl.glViewport(0, 0, GLTestHarness::ImageSize, GLTestHarness::ImageSize);
		gl.glEnable(GL_DEPTH_TEST);
		gl.glMatrixMode(GL_PROJECTION);
		gl.glLoadIdentity();
		gl.glOrtho(minCorner.x - marginX, maxCorner.x + marginX,
		           minCorner.y - marginY, maxCorner.y + marginY,
		           -(maxCorner.z + marginZ), -(minCorner.z - marginZ));
		gl.glMatrixMode(GL_MODELVIEW);
		gl.glLoadIdentity();
	}

	//! Result of one series of frames
	struct Series
	{
		double firstMs  = 0.0; //!< time of the warm-up frame
		double medianMs = 0.0; //!< median of the other frames
	};

	//! Draws 'frames' frames of the mesh and times each draw() call
	/** \return false when a draw takes another path than 'expected' (a message is printed)
	 **/
	bool RunSeries(GLTestHarness&       h,
	               MeshFixtures::Grid&  grid,
	               bool                 cached,
	               bool                 dynamic,
	               unsigned             frames,
	               bool                 full,
	               Series&              result)
	{
		using Clock = std::chrono::steady_clock;

		ccGenericMesh::SetGLCacheEnabled(cached);
		const DrawPath expected = cached ? DrawPath::Cached : DrawPath::PerFrameShader;

		QOpenGLFunctions_2_1& gl  = *h.gl();
		CC_DRAW_CONTEXT&      ctx = h.context();
		CCVector3*            moved = const_cast<CCVector3*>(grid.cloud->getPoint(0)); // in-place write, as an editing tool does
		const CCVector3       origin = *moved;

		std::vector<double> times;
		times.reserve(frames);
		for (unsigned f = 0; f < frames; ++f)
		{
			if (dynamic)
			{
				// one vertex moves inside the box (the view stays valid)
				moved->z = origin.z + static_cast<PointCoordinateType>((f % 2 == 0) ? 0.5 : 0.25);
				grid.cloud->pointsHaveChanged();
			}

			gl.glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

			const Clock::time_point start = Clock::now();
			grid.mesh->draw(ctx);
			if (full)
			{
				// full frame time: the GPU work of this draw is inside the timed region
				gl.glFinish();
			}
			const Clock::time_point stop = Clock::now();

			// drains the GPU queue outside the timed region, so each frame starts from the same state
			gl.glFinish();

			if (grid.mesh->lastDrawPath() != expected)
			{
				std::fprintf(stderr, "BenchMeshDraw: %s %s frame %u took the path %s, expected %s\n",
				             dynamic ? "dynamic" : "static", cached ? "cached" : "perframe",
				             f, PathName(grid.mesh->lastDrawPath()), PathName(expected));
				return false;
			}

			times.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
		}

		*moved          = origin;
		result.firstMs  = times.front();
		result.medianMs = Median(std::vector<double>(times.begin() + 1, times.end()));
		std::fprintf(stderr, "BenchMeshDraw: %s %s first_frame_ms=%.4f\n",
		             dynamic ? "dynamic" : "static", cached ? "cached" : "perframe", result.firstMs);
		return true;
	}

	bool ParseUnsigned(const char* text, unsigned long& value)
	{
		char* end = nullptr;
		value     = std::strtoul(text, &end, 10);
		return end && end != text && *end == '\0';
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
} // namespace

int main(int argc, char** argv)
{
	QGuiApplication app(argc, argv);

	unsigned long triangleCount = 0;
	unsigned long frames        = 0;
	Mode          mode          = Mode::RGB;
	bool          full          = false;
	if (argc < 3 || argc > 5 || !ParseUnsigned(argv[1], triangleCount) || !ParseUnsigned(argv[2], frames)
	    || triangleCount == 0 || triangleCount > 0xFFFFFFFFul || frames < 2
	    || (argc >= 4 && !ParseMode(argv[3], mode))
	    || (argc == 5 && std::strcmp(argv[4], "full") != 0))
	{
		std::fprintf(stderr, "Use: BenchMeshDraw <triangleCount> <frames> [mode] [full]   (triangleCount >= 1, frames >= 2, mode: a GLTestHarness mode name, default RGB)\n");
		return 2;
	}
	full = (argc == 5);

	GLTestHarness h;
	if (!h.create())
	{
		std::fprintf(stderr, "BenchMeshDraw: no OpenGL 2.1 compatibility context\n");
		return 1;
	}
	{
		// which implementation draws (timings of two implementations are not comparable)
		const GLubyte* renderer = h.gl()->glGetString(GL_RENDERER);
		const GLubyte* version  = h.gl()->glGetString(GL_VERSION);
		std::fprintf(stderr, "BenchMeshDraw: GL_RENDERER = '%s', GL_VERSION = '%s'\n",
		             renderer ? reinterpret_cast<const char*>(renderer) : "(null)",
		             version ? reinterpret_cast<const char*>(version) : "(null)");
		std::fprintf(stderr, "BenchMeshDraw: mode=%s timing=%s\n", modeName(mode), full ? "full" : "cpu");
	}

	int exitCode = 0;
	{
		MeshFixtures::Grid grid;
		if (!MeshFixtures::MakeGrid(static_cast<unsigned>(triangleCount), grid))
		{
			std::fprintf(stderr, "BenchMeshDraw: cannot build a mesh of %lu triangles\n", triangleCount);
			return 1;
		}
		grid.mesh->setName(QString());
		if (!applyMode(*grid.mesh, h.context(), mode))
		{
			std::fprintf(stderr, "BenchMeshDraw: cannot apply the display mode %s\n", modeName(mode));
			return 1;
		}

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
		SetView(*h.gl(), grid.mesh->getOwnBB());

		Series staticCached, staticPerFrame, dynamicCached, dynamicPerFrame;
		const unsigned n = static_cast<unsigned>(frames);
		if (RunSeries(h, grid, true, false, n, full, staticCached)
		    && RunSeries(h, grid, false, false, n, full, staticPerFrame)
		    && RunSeries(h, grid, true, true, n, full, dynamicCached)
		    && RunSeries(h, grid, false, true, n, full, dynamicPerFrame))
		{
			std::printf("static cached_ms=%.4f perframe_ms=%.4f\n", staticCached.medianMs, staticPerFrame.medianMs);
			std::printf("dynamic cached_ms=%.4f perframe_ms=%.4f\n", dynamicCached.medianMs, dynamicPerFrame.medianMs);
			std::fflush(stdout);
		}
		else
		{
			exitCode = 3;
		}

		fbo.release();
		ccGenericMesh::SetGLCacheEnabled(false);
		// the mesh (and its GL buffers) goes before the harness releases the context
	}

	return exitCode;
}
