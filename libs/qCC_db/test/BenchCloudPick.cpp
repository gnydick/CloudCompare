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

//! Time of a CPU point pick at the centre pixel of a large cloud, and of the octree build it needs (#237)
/** Owner, 2026-12-04, on the auto-pick pivot by an octree search: "yes, file it and measure first".
    A measurement only: it calls the product code as it is. It needs no OpenGL context.

    Use: BenchCloudPick [key=value ...]
      sizes=<n>[,<n>...]     point counts (default 1000000,10000000,50000000)
      extents=<e>[,<e>...]   side of the cloud in X and Y, in units (default 100)
      reps=<n>               timed octree picks per camera (default 20)
      buildreps=<n>          timed octree builds per cloud, after the first build (default 3)
      brutemax=<n>           the brute-force series runs for the sizes up to this count (default 1000000; 0: never)
      brutereps=<n>          timed brute-force picks per camera (default 5)
      pickwidth=<pixels>     the pick width (default 5: DefaultPickRadius of ccGLWindowInterface.cpp)

    The cloud: a surface, as a scan gives. One point per cell of a square grid over extent x extent (row after row,
    a random place inside the cell); z is a relief of 5 % of the extent plus a noise of 0.05 %. Points only.

    The camera: ccViewportParameters with its defaults (object-centred, f.o.v. 50 degrees), a view of 1920 x 1080.
    The fitted view follows ccGLWindowInterface::updateConstellationCenterAndZoom (pivot = box centre, focal distance =
    box diagonal / distance-to-width ratio); the projection follows ccGLWindowInterface::computeProjectionMatrix
    (near and far from the 8 box corners; no pivot symbol, no custom light). It is built here, not by a window.
    Each pose runs orthographic, then perspective (centred):
      top          the default top view, fitted
      tilt45       the fitted view, the scene turned 45 degrees about X
      oblique      the fitted view, the scene turned 30 degrees about Z, then 60 degrees about X
      topZoom8     top, 8 times nearer (focal distance / 8)
      tilt45Zoom8  tilt45, 8 times nearer
      miss         top, the pivot moved 3 extents along X: the centre ray does not meet the cloud
    The pick is at the centre pixel (960, 540).

    Output (stdout), for each size and extent:
      cloud n=<n> extent=<e> generateMs=<ms> box=(<min>)-(<max>)
      brute n= extent= camera=<ortho|persp> pose=<pose> found=<0|1> index=<i> sqDist=<d> minMs= medianMs= reps=
          pointsTested=not_exposed
        ccGenericPointCloud::pointPicking on a cloud with no octree (the brute-force path). Before the first build.
      build n= extent= firstMs=<ms> minMs= medianMs= reps= octreePoints=<n> pickMaxLevel=<level> cellsAtPickMaxLevel=<n>
        ccGenericPointCloud::computeOctree(nullptr). firstMs: the first build (not in min and median).
        pickMaxLevel: findBestLevelForAGivenPopulationPerCell(10), the deepest level that ccOctree::pointPicking uses.
      pick n= extent= camera= pose= found= index= sqDist= minMs= medianMs= reps= error=<0|1>
          pointsTested=not_exposed cellsVisited=not_exposed
        ccOctree::pointPicking. error=1: a call returned false.
    The times are of this program's clock (QElapsedTimer) around the call only. One untimed call runs before each
    series of picks. medianMs: ccDurationSummary (nearest rank).
    The work counts (points tested, cells visited) are not exposed by the pick functions: the lines say so.
    'found', 'index' and 'sqDist' are those of the last call.
    Returns 0, 1 when an octree pick returned false, 2 for a bad argument or a failed allocation or build.
**/

// qCC_db
#include <ccBBox.h>
#include <ccDurationSummary.h>
#include <ccGenericGLDisplay.h>
#include <ccIncludeGL.h>
#include <ccOctree.h>
#include <ccPointCloud.h>
#include <ccViewportParameters.h>

// Qt
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QRect>
#include <QSysInfo>
#include <QThread>

// System
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace
{
	constexpr int ViewWidth  = 1920;
	constexpr int ViewHeight = 1080;

	struct Options
	{
		std::vector<unsigned> sizes{1000000u, 10000000u, 50000000u};
		std::vector<double>   extents{100.0};
		unsigned              reps      = 20;
		unsigned              buildReps = 3;
		unsigned              bruteMax  = 1000000u;
		unsigned              bruteReps = 5;
		unsigned              pickWidth = 5;
	};

	bool ParseUnsigned(const char* text, unsigned& value)
	{
		char*                    end    = nullptr;
		const unsigned long long parsed = std::strtoull(text, &end, 10);
		if (end == text || *end != '\0' || parsed > std::numeric_limits<unsigned>::max())
		{
			return false;
		}
		value = static_cast<unsigned>(parsed);
		return true;
	}

	bool ParseDouble(const char* text, double& value)
	{
		char* end = nullptr;
		value     = std::strtod(text, &end);
		return end != text && *end == '\0' && std::isfinite(value);
	}

	//! Splits "a,b,c" and parses each part; false for an empty list or a bad part
	template <class T, class Parse>
	bool ParseList(const std::string& text, std::vector<T>& values, Parse parse)
	{
		values.clear();
		std::size_t start = 0;
		while (start <= text.size())
		{
			const std::size_t comma = std::min(text.find(',', start), text.size());
			T                 value{};
			if (!parse(text.substr(start, comma - start).c_str(), value))
			{
				return false;
			}
			values.push_back(value);
			start = comma + 1;
		}
		return !values.empty();
	}

	bool ParseOption(const char* arg, Options& o)
	{
		const char* equal = std::strchr(arg, '=');
		if (!equal)
		{
			return false;
		}
		const std::string key(arg, equal);
		const char*       value = equal + 1;
		if (key == "sizes")
		{
			return ParseList(value, o.sizes, ParseUnsigned) && std::all_of(o.sizes.begin(), o.sizes.end(), [](unsigned n)
			                                                                { return n != 0; });
		}
		if (key == "extents")
		{
			return ParseList(value, o.extents, ParseDouble) && std::all_of(o.extents.begin(), o.extents.end(), [](double e)
			                                                               { return e > 0.0; });
		}
		if (key == "reps")
		{
			return ParseUnsigned(value, o.reps) && o.reps != 0;
		}
		if (key == "buildreps")
		{
			return ParseUnsigned(value, o.buildReps) && o.buildReps != 0;
		}
		if (key == "brutemax")
		{
			return ParseUnsigned(value, o.bruteMax);
		}
		if (key == "brutereps")
		{
			return ParseUnsigned(value, o.bruteReps) && o.bruteReps != 0;
		}
		if (key == "pickwidth")
		{
			return ParseUnsigned(value, o.pickWidth) && o.pickWidth != 0;
		}
		return false;
	}

	//! A surface cloud of 'count' points over extent x extent (see the header)
	/** \return null if the allocation fails **/
	std::unique_ptr<ccPointCloud> MakeSurfaceCloud(unsigned count, double extent)
	{
		auto cloud = std::make_unique<ccPointCloud>(QString());
		if (!cloud->reserve(count))
		{
			return nullptr;
		}
		const unsigned side = static_cast<unsigned>(std::ceil(std::sqrt(static_cast<double>(count))));
		std::uint32_t  state = 12345u;
		auto           next  = [&state]()
		{
			state = state * 1664525u + 1013904223u;
			return static_cast<double>(state >> 8) / static_cast<double>(1u << 24);
		};
		constexpr double TwoPi = 6.283185307179586;
		for (unsigned i = 0; i < count; ++i)
		{
			// one draw per statement: the order of the draws is the same with every compiler
			const double u = (i % side + next()) / side;
			const double v = (i / side + next()) / side;
			const double w = next();
			const double relief = 0.05 * extent * (0.6 * std::sin(TwoPi * 3.0 * u) * std::cos(TwoPi * 2.0 * v) + 0.4 * std::sin(TwoPi * 7.0 * (u + v)));
			const double noise  = 0.0005 * extent * (w - 0.5);
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(extent * u),
			                          static_cast<PointCoordinateType>(extent * v),
			                          static_cast<PointCoordinateType>(relief + noise)));
		}
		return cloud;
	}

	//! A camera pose, relative to the fitted view
	struct Pose
	{
		const char* name;
		double      aboutZ_deg;     //!< the scene turns about Z first
		double      aboutX_deg;     //!< then about X
		double      zoom;           //!< the focal distance of the fitted view is divided by this
		double      pivotShiftX;    //!< the pivot moves along X by this many extents
	};

	constexpr std::array<Pose, 6> Poses{{
	    {"top", 0.0, 0.0, 1.0, 0.0},
	    {"tilt45", 0.0, 45.0, 1.0, 0.0},
	    {"oblique", 30.0, 60.0, 1.0, 0.0},
	    {"topZoom8", 0.0, 0.0, 8.0, 0.0},
	    {"tilt45Zoom8", 0.0, 45.0, 8.0, 0.0},
	    {"miss", 0.0, 0.0, 1.0, 3.0},
	}};

	//! The camera of a pose (see the header: the view and the projection follow the 3D view of the application)
	/** \return false if the viewport parameters did not take the focal distance (the setter changed) **/
	bool MakeCamera(const ccBBox& box, double extent, const Pose& pose, bool perspective, ccGLCameraParameters& camera)
	{
		ccViewportParameters vp; // the defaults of a 3D view: object-centred, f.o.v. 50 degrees
		vp.perspectiveView = perspective;

		constexpr double DegToRad = 0.017453292519943295;
		ccGLMatrixd      aboutZ;
		aboutZ.initFromParameters(pose.aboutZ_deg * DegToRad, CCVector3d(0, 0, 1), CCVector3d(0, 0, 0));
		ccGLMatrixd aboutX;
		aboutX.initFromParameters(-pose.aboutX_deg * DegToRad, CCVector3d(1, 0, 0), CCVector3d(0, 0, 0));
		vp.viewMat = aboutX * aboutZ;

		// updateConstellationCenterAndZoom: the pivot on the box centre, the camera at the distance that shows the diagonal
		const CCVector3d pivot = CCVector3d::fromArray(box.getCenter().u) + CCVector3d(pose.pivotShiftX * extent, 0, 0);
		const double     focal = box.getDiagNormd() / vp.computeDistanceToWidthRatio(ViewWidth, ViewHeight) / pose.zoom;
		vp.setPivotPoint(pivot, false);
		vp.setCameraCenter(pivot + CCVector3d(0, 0, focal), true);
		if (std::abs(vp.getFocalDistance() - focal) > 1.0e-9 * focal)
		{
			return false;
		}

		// computeModelViewMatrix (display scale 1)
		const ccGLMatrixd viewMat = vp.computeViewMatrix();
		camera.modelViewMat       = vp.computeScaleMatrix(QRect(0, 0, ViewWidth, ViewHeight)) * viewMat;

		// computeProjectionMatrix: the depths of the 8 box corners give near and far
		double zMin = std::numeric_limits<double>::max();
		double zMax = std::numeric_limits<double>::lowest();
		for (int i = 0; i < 8; ++i)
		{
			const CCVector3& cx = (i & 1) ? box.maxCorner() : box.minCorner();
			const CCVector3& cy = (i & 2) ? box.maxCorner() : box.minCorner();
			const CCVector3& cz = (i & 4) ? box.maxCorner() : box.minCorner();
			const double     z  = -(viewMat * CCVector3d(cx.x, cy.y, cz.z)).z; // the camera looks toward -Z
			zMin                = std::min(zMin, z);
			zMax                = std::max(zMax, z);
		}
		const double ar      = static_cast<double>(ViewHeight) / ViewWidth;
		const double epsilon = std::max(box.getDiagNormd() / 2000.0, 1.0e-6);
		double       zNear   = zMin;
		double       zFar    = zMax;
		if (perspective)
		{
			const double minZFar = static_cast<double>(CCCoreLib::ZERO_TOLERANCE_F) / vp.zNearCoef;
			if (zFar < minZFar)
			{
				zFar  = minZFar;
				zNear = epsilon;
			}
			else
			{
				zNear = std::max(zMin, zFar * vp.zNearCoef);
			}
			const double delta = zFar / 2;
			if (zFar - zNear < delta)
			{
				zNear -= delta / 2;
				zFar += delta / 2;
			}
			const double xMax    = zNear * vp.computeDistanceToHalfWidthRatio();
			camera.projectionMat = ccGL::Frustum(-xMax, xMax, -xMax * ar, xMax * ar, zNear, zFar);
		}
		else
		{
			const double xMax    = std::abs(vp.getFocalDistance()) * vp.computeDistanceToHalfWidthRatio();
			camera.projectionMat = ccGL::Ortho(-xMax, xMax, -xMax * ar, xMax * ar, zNear - epsilon, zFar + epsilon);
		}

		// getGLCameraScalars
		camera.viewport[0]       = 0;
		camera.viewport[1]       = 0;
		camera.viewport[2]       = ViewWidth;
		camera.viewport[3]       = ViewHeight;
		camera.pixelSize         = vp.computePixelSize(ViewWidth, ViewHeight);
		camera.perspective       = vp.perspectiveView;
		camera.fov_deg           = vp.fov_deg;
		camera.nearClippingDepth = vp.nearClippingDepth;
		camera.farClippingDepth  = vp.farClippingDepth;
		return true;
	}

	//! The times of a series, in nanoseconds
	struct Times
	{
		std::vector<std::int64_t> ns;

		double minMs() const
		{
			return ns.empty() ? 0.0 : static_cast<double>(*std::min_element(ns.begin(), ns.end())) / 1.0e6;
		}
		double medianMs() const
		{
			return static_cast<double>(ccDurationSummary::Of(ns).median()) / 1.0e6;
		}
	};

	//! Result of the last pick of a series
	struct Picked
	{
		bool   found  = false;
		long long index = -1;
		double sqDist = -1.0;
		bool   error  = false;
	};

	//! One untimed call of 'pick', then 'reps' timed calls (the timer is around the call only)
	template <class Pick>
	Times TimeCalls(unsigned reps, Pick pick)
	{
		pick();
		Times times;
		times.ns.reserve(reps);
		QElapsedTimer timer;
		for (unsigned i = 0; i < reps; ++i)
		{
			timer.start();
			pick();
			times.ns.push_back(timer.nsecsElapsed());
		}
		return times;
	}

	//! The brute-force series: the cloud has no octree during it (the function removes it and checks)
	/** \return false if the cloud still has an octree, or a camera could not be made **/
	bool RunBrute(ccPointCloud& cloud, const ccBBox& box, double extent, const Options& o)
	{
		cloud.deleteOctree();
		const CCVector2d click(ViewWidth / 2.0, ViewHeight / 2.0);
		for (const Pose& pose : Poses)
		{
			for (const bool perspective : {false, true})
			{
				ccGLCameraParameters camera;
				if (!MakeCamera(box, extent, pose, perspective, camera) || cloud.getOctree())
				{
					return false;
				}
				Picked      last;
				const Times times = TimeCalls(o.bruteReps, [&]()
				                              {
					                              int    index  = -1;
					                              double sqDist = -1.0;
					                              last.found    = cloud.pointPicking(click, camera, index, sqDist, o.pickWidth, o.pickWidth, false);
					                              last.index    = index;
					                              last.sqDist   = sqDist; });
				std::printf("brute n=%u extent=%g camera=%s pose=%s found=%d index=%lld sqDist=%.6g minMs=%.4f medianMs=%.4f reps=%u pointsTested=not_exposed\n",
				            cloud.size(), extent, perspective ? "persp" : "ortho", pose.name, last.found ? 1 : 0, last.index, last.sqDist,
				            times.minMs(), times.medianMs(), o.bruteReps);
				std::fflush(stdout);
			}
		}
		return true;
	}

	//! The build series; the cloud keeps the octree of the last build. Null: a build failed.
	ccOctree::Shared RunBuild(ccPointCloud& cloud, double extent, const Options& o)
	{
		cloud.deleteOctree();
		QElapsedTimer    timer;
		ccOctree::Shared octree;
		double           firstMs = 0.0;
		Times            times;
		for (unsigned i = 0; i <= o.buildReps; ++i)
		{
			// computeOctree removes the octree of the build before: that is part of a build that replaces one
			timer.start();
			octree                 = cloud.computeOctree(nullptr);
			const std::int64_t ns = timer.nsecsElapsed();
			if (!octree)
			{
				return octree;
			}
			if (i == 0)
			{
				firstMs = static_cast<double>(ns) / 1.0e6;
			}
			else
			{
				times.ns.push_back(ns);
			}
		}
		const unsigned char level = octree->findBestLevelForAGivenPopulationPerCell(10);
		std::printf("build n=%u extent=%g firstMs=%.2f minMs=%.2f medianMs=%.2f reps=%u octreePoints=%u pickMaxLevel=%u cellsAtPickMaxLevel=%u\n",
		            cloud.size(), extent, firstMs, times.minMs(), times.medianMs(), o.buildReps,
		            octree->getNumberOfProjectedPoints(), static_cast<unsigned>(level), octree->getCellNumber(level));
		std::fflush(stdout);
		return octree;
	}

	//! The octree pick series. \return 0, 1 when a pick returned false, 2 when a camera could not be made
	int RunPick(const ccPointCloud& cloud, const ccOctree& octree, const ccBBox& box, double extent, const Options& o)
	{
		int              result = 0;
		const CCVector2d click(ViewWidth / 2.0, ViewHeight / 2.0);
		for (const Pose& pose : Poses)
		{
			for (const bool perspective : {false, true})
			{
				ccGLCameraParameters camera;
				if (!MakeCamera(box, extent, pose, perspective, camera))
				{
					return 2;
				}
				Picked      last;
				const Times times = TimeCalls(o.reps, [&]()
				                              {
					                              ccOctree::PointDescriptor point;
					                              const bool                ok = octree.pointPicking(click, camera, point, o.pickWidth);
					                              last.error                   = last.error || !ok;
					                              last.found                   = ok && point.point;
					                              last.index                   = last.found ? static_cast<long long>(point.pointIndex) : -1;
					                              last.sqDist                  = point.squareDistd; });
				std::printf("pick n=%u extent=%g camera=%s pose=%s found=%d index=%lld sqDist=%.6g minMs=%.4f medianMs=%.4f reps=%u error=%d pointsTested=not_exposed cellsVisited=not_exposed\n",
				            cloud.size(), extent, perspective ? "persp" : "ortho", pose.name, last.found ? 1 : 0, last.index, last.sqDist,
				            times.minMs(), times.medianMs(), o.reps, last.error ? 1 : 0);
				std::fflush(stdout);
				if (last.error)
				{
					result = 1;
				}
			}
		}
		return result;
	}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);

	Options o;
	for (int i = 1; i < argc; ++i)
	{
		if (!ParseOption(argv[i], o))
		{
			std::fprintf(stderr, "BenchCloudPick: bad argument '%s'\n"
			                     "use: BenchCloudPick [sizes=<n>,...] [extents=<e>,...] [reps=<n>] [buildreps=<n>] [brutemax=<n>] [brutereps=<n>] [pickwidth=<pixels>]\n",
			             argv[i]);
			return 2;
		}
	}

	std::printf("config os=\"%s\" cpuArch=%s logicalCores=%d coordBytes=%d cellCodeBytes=%d view=%dx%d pickWidth=%u"
#ifdef NDEBUG
	            " build=release"
#else
	            " build=debug"
#endif
	            "\n",
	            qPrintable(QSysInfo::prettyProductName()), qPrintable(QSysInfo::currentCpuArchitecture()), QThread::idealThreadCount(),
	            static_cast<int>(sizeof(PointCoordinateType)), static_cast<int>(sizeof(CCCoreLib::DgmOctree::CellCode)), ViewWidth, ViewHeight, o.pickWidth);

	int result = 0;
	for (const unsigned size : o.sizes)
	{
		for (const double extent : o.extents)
		{
			QElapsedTimer timer;
			timer.start();
			std::unique_ptr<ccPointCloud> cloud = MakeSurfaceCloud(size, extent);
			if (!cloud)
			{
				std::fprintf(stderr, "BenchCloudPick: not enough memory for %u points\n", size);
				return 2;
			}
			const double generateMs = static_cast<double>(timer.nsecsElapsed()) / 1.0e6;
			const ccBBox box        = cloud->getOwnBB();
			std::printf("cloud n=%u extent=%g generateMs=%.1f box=(%g,%g,%g)-(%g,%g,%g)\n", cloud->size(), extent, generateMs,
			            box.minCorner().x, box.minCorner().y, box.minCorner().z, box.maxCorner().x, box.maxCorner().y, box.maxCorner().z);
			std::fflush(stdout);

			if (size <= o.bruteMax && !RunBrute(*cloud, box, extent, o))
			{
				std::fprintf(stderr, "BenchCloudPick: the brute-force series could not run (an octree exists, or no camera)\n");
				return 2;
			}

			const ccOctree::Shared octree = RunBuild(*cloud, extent, o);
			if (!octree)
			{
				std::fprintf(stderr, "BenchCloudPick: the octree build failed for %u points\n", size);
				return 2;
			}

			const int pickResult = RunPick(*cloud, *octree, box, extent, o);
			if (pickResult == 2)
			{
				std::fprintf(stderr, "BenchCloudPick: no camera\n");
				return 2;
			}
			result = std::max(result, pickResult);
		}
	}
	return result;
}
