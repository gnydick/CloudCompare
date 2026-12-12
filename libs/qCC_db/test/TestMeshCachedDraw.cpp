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

// qCC_db
#include <ccCone.h>
#include <ccCylinder.h>
#include <ccGLBufferSlot.h>
#include <ccGLMemoryResidency.h>
#include <ccGLProgramUniforms.h>
#include <ccGLObjectPriority.h>
#include <ccGLObjectResidency.h>
#include <ccGenericGLDisplay.h>
#include <ccGenericMesh.h>
#include <ccLog.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccPointCloud.h>
#include <ccPlane.h>
#include <ccPointCloudGLCache.h>
#include <ccScalarField.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "CloudFixtures.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"
#include "StubDisplay.h"
#include "TestControl.h"

// Qt
#include <QFont>
#include <QImage>
#include <QObject>
#include <QOpenGLFunctions_2_1>
#include <QOpenGLShaderProgram>
#include <QStringList>
#include <QTest>

// System
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::ApplySFShape;
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::GlBeginTriangles;
	using CachedDrawTestHelpers::IsWire;
	using CachedDrawTestHelpers::ReleaseAndRedraw;
	using CachedDrawTestHelpers::ShaderImageOfDrawn;
	using CachedDrawTestHelpers::IsExpanded;
	using CachedDrawTestHelpers::LitSplitCheck;
	using CachedDrawTestHelpers::RebuildCounts;
	using CachedDrawTestHelpers::Render;
	using CachedDrawTestHelpers::KeptIndexKind;
	using CachedDrawTestHelpers::SFShape;
	using CachedDrawTestHelpers::Total;
	using MeshFixtures::SFHiding;

	using DrawPath = ccGenericMesh::DrawPath;
	using Kind     = ccMeshBufferKind;

	//! Two full chunks of the per-frame path and a ragged last chunk (as in TestMeshDrawPaths)
	constexpr unsigned TriangleCount = 65536 * 2 + 5;

	//! Smallest fraction of the image that a draw of the whole grid must cover (see TestMeshDrawPaths)
	constexpr double MinGridFraction = 0.25;

	//! Triangle count above which the context decimates a mesh during camera motion, in the L.O.D. tests
	constexpr unsigned MinLODTriangleCount = 16;

	//! Start of every warning of the mesh GPU caches
	const char* CacheWarningStart = "[Mesh GPU cache]";

	//! Counts the warnings of the log
	class WarningCounter : public ccLog
	{
	  public:
		void logMessage(const Message& message) override
		{
			if ((message.level & 7) == LOG_WARNING)
			{
				texts << message.text;
				if (message.text.startsWith(QLatin1String(CacheWarningStart)))
				{
					++cacheWarnings;
				}
			}
		}

		//! Number of warnings of the mesh GPU caches
		int cacheWarnings = 0;
		//! Text of every warning
		QStringList texts;
	};

	//! Largest vertex number that the triangles of the mesh use
	bool LargestUsedVertex(ccMesh& mesh, unsigned& maxIndex)
	{
		return mesh.indexCache().maxVertexIndex(maxIndex);
	}

	//! The process budget
	ccGLMemoryBudget& Budget()
	{
		return ccGLProcessMemoryResidency().budget();
	}

	//! Draws one entity with the GPU caches switched on or off, the view rule asserted (null image when it fails)
	QImage RenderInView(GLTestHarness& h, ccHObject& entity, bool cacheEnabled)
	{
		ccGLCacheTestAccess::SetMeshCacheEnabled(cacheEnabled);
		return RenderWithViewRule(h, entity);
	}

	//! Number of log lines of a refusal of the budget
	int RefusalLines(const WarningCounter& counter)
	{
		int lines = 0;
		for (const QString& text : counter.texts)
		{
			if (text.startsWith(QLatin1String(CacheWarningStart)) && text.contains(QLatin1String("bytes refused (budget")))
			{
				++lines;
			}
		}
		return lines;
	}

	//! Bytes of both caches of a mesh in the budget
	std::uint64_t MeshCacheBytes(ccMesh& mesh)
	{
		return mesh.vertexCacheForDraw()->reservedBytes() + mesh.indexCache().reservedBytes();
	}

	//! Whether the residency asks a holder of the object to give back its bytes
	bool EvictRequested(const ccHObject& object)
	{
		for (const ccGLMemoryResidency::HolderInfo& row : ccGLProcessMemoryResidency().snapshot())
		{
			if (row.key == object.glResidencyKey() && row.evictRequested)
			{
				return true;
			}
		}
		return false;
	}

	//! Whether a holder of the object is shown (drawn in the last ended paint of its view)
	bool AnyHolderShown(const ccHObject& object)
	{
		for (const ccGLMemoryResidency::HolderInfo& row : ccGLProcessMemoryResidency().snapshot())
		{
			if (row.key == object.glResidencyKey() && row.shown)
			{
				return true;
			}
		}
		return false;
	}

	//! Two meshes for the tests of #267: the residency must give each one its own record
	/** The subject: look-alikes of two helpers of the clip box (ccClipBox.cpp, DrawUnitArrow), made as there with the
	    unique ID 0. Control "meshes-of-one-family" (#274): a mesh and its sub-mesh, which are one object of the
	    residency on purpose (owner ruling "Part of parent"). So they have the fault that the tests name: one record.
	**/
	struct TwoMeshes
	{
		std::unique_ptr<ccCylinder> shaft;
		std::unique_ptr<ccCone>     head;
		MeshFixtures::Grid          family;
		ccMesh*                     first  = nullptr;
		ccGenericMesh*              second = nullptr;

		bool make()
		{
			if (TestControl::Is("meshes-of-one-family"))
			{
				if (!MeshFixtures::MakeGrid(TriangleCount, family) || !family.sub)
				{
					return false;
				}
				first  = family.mesh.get();
				second = family.sub.get();
				return true;
			}
			shaft.reset(new ccCylinder(0.15f, 0.6f, nullptr, "ArrowShaft", 12, 0));
			head.reset(new ccCone(0.3f, 0, 0.4f, 0, 0, nullptr, "ArrowHead", 24, 0));
			first  = shaft.get();
			second = head.get();
			return shaft->getUniqueID() == 0 && head->getUniqueID() == 0;
		}
	};

	//! The bytes of the caches of a mesh in the budget: both caches of a ccMesh; the index cache of a sub-mesh
	std::uint64_t OwnCacheBytes(ccGenericMesh& mesh)
	{
		ccMesh* const whole = dynamic_cast<ccMesh*>(&mesh);
		return whole ? MeshCacheBytes(*whole) : mesh.indexCache().reservedBytes();
	}

	//! The number of objects of the process residency that hold bytes
	std::size_t RecordsWithBytes()
	{
		std::size_t count = 0;
		for (const auto& entry : ccGLProcessMemoryResidency().owners())
		{
			if (entry.second.bytes > 0)
			{
				++count;
			}
		}
		return count;
	}

	//! A scene of many small meshes (#59): 'count' planes of 1 x 1 on a square grid of spacing 2, children of one group
	/** A plane is a ccMesh: it has its own vertex cache and index cache. 'mixed': the planes take turns over 3 looks
	    (lit; lit with colours; unlit with colours), so consecutive draws change program. Else every plane is lit, with no colour.
	    No name: no PNG file. **/
	std::unique_ptr<ccHObject> MakePlaneScene(unsigned count, bool mixed)
	{
		std::unique_ptr<ccHObject> group(new ccHObject(QString()));
		const unsigned             side = static_cast<unsigned>(std::ceil(std::sqrt(static_cast<double>(count))));
		for (unsigned i = 0; i < count; ++i)
		{
			ccGLMatrix trans;
			trans.setTranslation(CCVector3(2.0f * static_cast<float>(i % side), 2.0f * static_cast<float>(i / side), 0.0f));
			ccPlane* plane = new ccPlane(1, 1, &trans, QString());
			if (mixed)
			{
				const unsigned look = i % 3;
				plane->setColor(ccColor::Rgb(static_cast<ColorCompType>(40 + 3 * i), 200, static_cast<ColorCompType>(250 - 3 * i)));
				plane->showColors(look != 0);
				plane->showNormals(look != 2);
			}
			group->addChild(plane);
		}
		return group;
	}

	//! Whether every plane of a scene of MakePlaneScene drew on the path 'path' in its last draw
	bool AllPlanesDrew(const ccHObject& scene, DrawPath path)
	{
		for (unsigned i = 0; i < scene.getChildrenNumber(); ++i)
		{
			const ccPlane* plane = static_cast<const ccPlane*>(scene.getChild(i));
			if (plane->lastDrawPath() != path)
			{
				return false;
			}
		}
		return scene.getChildrenNumber() != 0;
	}
} // namespace

//! Cached draw of a mesh and the frame order, in an offscreen GL context
class TestMeshCachedDraw : public QObject
{
	Q_OBJECT

  private slots:
	void init();
	void cleanup();

	void switchSetsAndReads();
	void cachedImageEqualsPerFrameImage_data();
	void cachedImageEqualsPerFrameImage();
	void motionFrameEqualsStillFrame();
	void textureStaysDuringMotion();
	void wireStaysDuringMotion();
	void fallbackMeshStillDrawsPoints();
	void slowPathMeshHoldsNoBytes();
	void meshesWithUniqueIDZeroHaveTheirOwnResidencyRecords();
	void slowDrawOfAMeshWithUniqueIDZeroKeepsTheBuffersOfTheOther();
	void useVBOsOffDrawsPerFrame_data();
	void useVBOsOffDrawsPerFrame();
	void bindingsAreZeroAfterDraw_data();
	void bindingsAreZeroAfterDraw();
	void shortColorTableDrawsAsHidden();
	void shortSFDrawsAsHidden();
	void unmapFailureDrawsPerFrameThenRetries();
	void allocationFailureMarksAndWarnsOnce();
	void failedMeshKeepsLOD();
	void clientPointerDrawWorksAfterCachedDraw();
	void cloudVBODrawWorksAfterCachedDraw();
	void pickingPassRebuildsNothing_data();
	void pickingPassRebuildsNothing();
	void layoutToggleBackRebuildsNothing();
	void switchOffUsesPerFramePath();
	void firstCachedDrawRestoresTextureAndArrayState_data();
	void firstCachedDrawRestoresTextureAndArrayState();
	void hiddenSFCachedEqualsFallback_data();
	void hiddenSFCachedEqualsFallback();
	void hiddenSFPickingEqualsFallback_data();
	void hiddenSFPickingEqualsFallback();
	void hiddenSFMotionFrameEqualsStillFrame();
	void hiddenVerticesR1_data();
	void hiddenVerticesR1();
	void hiddenVerticesR2_data();
	void hiddenVerticesR2();
	void hiddenVerticesPickingR5_data();
	void hiddenVerticesPickingR5();
	void hiddenVerticesPathIsCached();
	void shortTableDrawsFull();
	void refusedMeshDrawsUncachedSameImage();
	void meshEvictedForHigherPriorityCloud();
	void meshIsEvictingAsker();
	void hiddenMeshGivesWayToRefusedMesh();
	void placementWinsWhateverDrawOrder_data();
	void placementWinsWhateverDrawOrder();
	void indexBuildFailureReleasesFamily();
	void vertexBuildFailureReleasesFamily();
	void repeatedUnmapFailureReleasesFamilyWarnsOnce();
	void smallMeshesPinLiveBufferCount();
	void manySmallMeshesCacheOnOffEqual();
	void programUniformsWriteOnlyChanges();
	void failedBindRecordsNoUniform();
	void lightChangeBetweenFramesEqualsFreshRender();
	void leaveWireframeKindStaysWithRoom();
	void wireKindGoesWhenOtherMeshNeedsRoom();
	void pictureAfterTrimEqualsBefore();
	void shortTableUsedVertexDrawsAsHidden_data();
	void shortTableUsedVertexDrawsAsHidden();

  private:
	//! Still frame and motion frame of one mode on the cached path: the two images must be equal
	void motionEqualsStill(Mode mode);
};

void TestMeshCachedDraw::init()
{
	ccGLCacheTestAccess::SetMeshCacheEnabled(false);
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::failNextUnmap      = false;
}

void TestMeshCachedDraw::cleanup()
{
	ccLog::RegisterInstance(nullptr);
	Budget().setLimit(ccGLMemoryBudget::FallbackLimit);
	ccGLCacheTestAccess::SetMeshCacheEnabled(false);
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::failNextUnmap      = false;
	ccGLBufferTestHooks::onAllocate         = nullptr;
}

void TestMeshCachedDraw::switchSetsAndReads()
{
	// the default of the switch is checked in TestMeshCacheDefault, a process of its own
	ccGLCacheTestAccess::SetMeshCacheEnabled(true);
	QVERIFY(ccGenericMesh::IsGLCacheEnabled());
	ccGLCacheTestAccess::SetMeshCacheEnabled(false);
	QVERIFY(!ccGenericMesh::IsGLCacheEnabled());
}

void TestMeshCachedDraw::cachedImageEqualsPerFrameImage_data()
{
	addModeRows();
}

void TestMeshCachedDraw::cachedImageEqualsPerFrameImage()
{
	QFETCH(Mode, mode);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), mode));
	grid.mesh->setName(QString()); // no PNG file

	const QImage ref = Render(h, *grid.mesh, false);
	QVERIFY(!ref.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	// the reference has content: two blank images would also be equal
	const double drawn = GLTestHarness::DrawnFraction(ref);
	QVERIFY2(drawn > MinGridFraction, qPrintable(QString::number(drawn)));
	QCOMPARE(Total(RebuildCounts(*grid.mesh)), 0u);

	// the picking table gives the same color to the same entity on the second pass
	QVERIFY(applyMode(*grid.mesh, h.context(), mode));
	const QImage img = Render(h, *grid.mesh, true);
	QVERIFY(!img.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(Total(RebuildCounts(*grid.mesh)) > 0u);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	// every pixel, every channel
	if (img != ref)
	{
		int differing = 0;
		for (int y = 0; y < ref.height(); ++y)
		{
			for (int x = 0; x < ref.width(); ++x)
			{
				if (img.pixel(x, y) != ref.pixel(x, y))
				{
					++differing;
				}
			}
		}
		qWarning("%s: %d of %d pixels differ", modeName(mode), differing, ref.width() * ref.height());
	}
	QVERIFY(img == ref);

	// a second cached frame builds nothing and gives the same image
	const std::vector<unsigned> counts = RebuildCounts(*grid.mesh);
	QVERIFY(applyMode(*grid.mesh, h.context(), mode));
	const QImage again = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(RebuildCounts(*grid.mesh), counts);
	QVERIFY(again == ref);
}

void TestMeshCachedDraw::motionEqualsStill(Mode mode)
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, mode));
	grid.mesh->setName(QString());
	ctx.minLODTriangleCount = MinLODTriangleCount;
	QVERIFY(ctx.decimateMeshOnMove);
	QVERIFY(grid.mesh->size() > ctx.minLODTriangleCount);

	// the per-frame path decimates this mesh during motion: the test can see a L.O.D.
	const QImage perFrameStill = Render(h, *grid.mesh, false);
	ctx.drawingFlags |= CC_LOD_ACTIVATED;
	QVERIFY(grid.mesh->lodWanted(ctx));
	const QImage perFrameMotion = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(perFrameMotion != perFrameStill);

	// the cached path draws the full mesh on both frames
	ctx.drawingFlags &= ~CC_LOD_ACTIVATED;
	const QImage stillImage = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(stillImage == perFrameStill);

	ctx.drawingFlags |= CC_LOD_ACTIVATED;
	QVERIFY(grid.mesh->lodWanted(ctx));
	const QImage motionImage = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(!motionImage.isNull());
	QVERIFY(motionImage == stillImage);
}

void TestMeshCachedDraw::motionFrameEqualsStillFrame()
{
	motionEqualsStill(Mode::RGB);
}

void TestMeshCachedDraw::textureStaysDuringMotion()
{
	motionEqualsStill(Mode::Texture);
}

void TestMeshCachedDraw::wireStaysDuringMotion()
{
	motionEqualsStill(Mode::Wire);
}

void TestMeshCachedDraw::fallbackMeshStillDrawsPoints()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));

	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());
	// no shader sends the mesh to the glBegin path (a visibility table no longer does, #7)
	ctx.drawingFlags |= CC_NO_SHADER;
	ctx.minLODTriangleCount = MinLODTriangleCount;
	QVERIFY(grid.mesh->size() > ctx.minLODTriangleCount);

	const QImage stillImage = Render(h, *grid.mesh, true);
	QVERIFY(!stillImage.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	const double stillDrawn = GLTestHarness::DrawnFraction(stillImage);
	QVERIFY2(stillDrawn > MinGridFraction, qPrintable(QString::number(stillDrawn)));

	ctx.drawingFlags |= CC_LOD_ACTIVATED;
	const QImage motionImage = Render(h, *grid.mesh, true);
	QVERIFY(!motionImage.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	const double motionDrawn = GLTestHarness::DrawnFraction(motionImage);
	QVERIFY2(motionDrawn > 0.0, qPrintable(QString::number(motionDrawn)));
	QVERIFY2(motionDrawn < stillDrawn, qPrintable(QString::number(motionDrawn)));
	QVERIFY(motionImage != stillImage);

	// the fallback path is the same with the switch off
	const QImage motionOff = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	QVERIFY(motionOff == motionImage);

	// no buffer was built for a mesh that never draws from the caches
	QCOMPARE(Total(RebuildCounts(*grid.mesh)), 0u);
}

//! A slow-path draw (here: no shader) marks the family drawn and gives back every buffer (#112 Task 8
//! fix round 1): RAM, reason "No fast path"; it builds again when it returns to the cached path. A mesh that never drew
//! from its caches shows "No fast path" too, not "Not drawn".
void TestMeshCachedDraw::slowPathMeshHoldsNoBytes()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const auto StateOf = [](ccMesh& mesh)
	{
		const std::map<ccGLResidencyKey::Id, ccGLMemoryResidency::OwnerInfo> owners = ccGLProcessMemoryResidency().owners();
		const auto                                                    it     = owners.find(mesh.glResidencyKey());
		return ccGLResidencyStateOf(mesh, it != owners.end() ? &it->second : nullptr, true);
	};

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));

	// positive control: the cached path holds the bytes of the family
	QVERIFY(!Render(h, *grid.mesh, true).isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const std::uint64_t meshBytes = MeshCacheBytes(*grid.mesh);
	QVERIFY(meshBytes > 0);
	QCOMPARE(StateOf(*grid.mesh), ccGLResidencyState::Vram);

	// the slow path (no shader): no buffer is held
	ctx.drawingFlags |= CC_NO_SHADER;
	QVERIFY(!Render(h, *grid.mesh, true).isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	QCOMPARE(MeshCacheBytes(*grid.mesh), std::uint64_t(0));
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(grid.mesh->glResidencyKey()), std::uint64_t(0));
	QCOMPARE(StateOf(*grid.mesh), ccGLResidencyState::RamNoFastPath);

	// back to the cached path: it builds again
	ctx.drawingFlags &= ~CC_NO_SHADER;
	QVERIFY(!Render(h, *grid.mesh, true).isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(MeshCacheBytes(*grid.mesh), meshBytes);
	QCOMPARE(StateOf(*grid.mesh), ccGLResidencyState::Vram);

	// a mesh that never drew from its caches; the budget refused it first: the later slow draw is the reason
	MeshFixtures::Grid slow;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, slow));
	QVERIFY(applyMode(*slow.mesh, ctx, Mode::RGB));
	Budget().setLimit(Budget().inUse());
	QVERIFY(!Render(h, *slow.mesh, true).isNull());
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(slow.mesh->glResidencyKey()), std::uint64_t(0));
	QCOMPARE(StateOf(*slow.mesh), ccGLResidencyState::RamOverBudget); // positive control
	ctx.drawingFlags |= CC_NO_SHADER;
	QVERIFY(!Render(h, *slow.mesh, true).isNull());
	QCOMPARE(slow.mesh->lastDrawPath(), DrawPath::Fallback);
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(slow.mesh->glResidencyKey()), std::uint64_t(0));
	QCOMPARE(StateOf(*slow.mesh), ccGLResidencyState::RamNoFastPath);
}

//! Two meshes with the unique ID 0 (the helpers of the clip box) are two objects of the residency (#267): each one
//! has its own record. Before #267 the record was found by the unique ID, so the two meshes were one object.
void TestMeshCachedDraw::meshesWithUniqueIDZeroHaveTheirOwnResidencyRecords()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const std::size_t before = RecordsWithBytes();
	TwoMeshes         meshes;
	QVERIFY(meshes.make());

	QVERIFY(!Render(h, *meshes.first, true).isNull());
	QCOMPARE(meshes.first->lastDrawPath(), DrawPath::Cached);
	// positive control: the count sees the object of the first mesh
	const std::size_t withFirst = RecordsWithBytes();
	QVERIFY(withFirst > before);
	QVERIFY(!Render(h, *meshes.second, true).isNull());
	QCOMPARE(meshes.second->lastDrawPath(), DrawPath::Cached);
	QVERIFY(OwnCacheBytes(*meshes.second) > 0);

	// the second mesh is one more object
	const std::size_t withBoth = RecordsWithBytes();
	QVERIFY2(withBoth == withFirst + 1,
	         qPrintable(QStringLiteral("two meshes that hold GPU bytes are not two objects of the residency: %1 object(s) with bytes with the first mesh, %2 with both").arg(withFirst).arg(withBoth)));
}

//! The slow draw of one mesh with the unique ID 0 gives back its own buffers only (#267). Before #267 it gave back
//! the buffers of every mesh with the unique ID 0: the release of a family went by the unique ID.
void TestMeshCachedDraw::slowDrawOfAMeshWithUniqueIDZeroKeepsTheBuffersOfTheOther()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	TwoMeshes meshes;
	QVERIFY(meshes.make());
	CC_DRAW_CONTEXT& ctx = h.context();

	QVERIFY(!Render(h, *meshes.first, true).isNull());
	QCOMPARE(meshes.first->lastDrawPath(), DrawPath::Cached);
	QVERIFY(!Render(h, *meshes.second, true).isNull());
	QCOMPARE(meshes.second->lastDrawPath(), DrawPath::Cached);
	const std::uint64_t firstBytes = MeshCacheBytes(*meshes.first);
	QVERIFY(firstBytes > 0);
	QVERIFY(OwnCacheBytes(*meshes.second) > 0);

	// the slow path (no shader) for the second mesh: it holds no buffer after it
	ctx.drawingFlags |= CC_NO_SHADER;
	QVERIFY(!Render(h, *meshes.second, true).isNull());
	ctx.drawingFlags &= ~CC_NO_SHADER;
	QCOMPARE(meshes.second->lastDrawPath(), DrawPath::Fallback);
	// positive control: the slow draw did release
	QCOMPARE(OwnCacheBytes(*meshes.second), std::uint64_t(0));

	const std::uint64_t firstBytesAfter = MeshCacheBytes(*meshes.first);
	QVERIFY2(firstBytesAfter == firstBytes,
	         qPrintable(QStringLiteral("the slow draw of one mesh released the buffers of another mesh: %1 bytes held before, %2 after").arg(firstBytes).arg(firstBytesAfter)));
}

void TestMeshCachedDraw::useVBOsOffDrawsPerFrame_data()
{
	addModeRows();
}

//! "Use VBOs" off (CC_DRAW_CONTEXT::useVBOs: the user setting, or the automatic switch-off) is the slow path kept as a backup
//! (#206, owner ruling of 2026-12-01 "Try level 2 first"): the mesh leaves its GPU caches and holds no byte; it draws on the
//! per-frame shader path. The picture is the picture of that path, so the picture of the cached draw.
//! The per-frame path that fails then gives the immediate mode: TestMeshStreamBufferFailure.
void TestMeshCachedDraw::useVBOsOffDrawsPerFrame()
{
	QFETCH(Mode, mode);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, mode));
	grid.mesh->setName(QString()); // no PNG file

	// reference: the per-frame picture with the mesh cache switched off ("Use VBOs" on, the default)
	QVERIFY(ctx.useVBOs);
	const QImage perFrame = Render(h, *grid.mesh, false);
	QVERIFY(!perFrame.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	const double drawn = GLTestHarness::DrawnFraction(perFrame);
	QVERIFY2(drawn > MinGridFraction, qPrintable(QString::number(drawn))); // two blank images would also be equal

	// positive control: "Use VBOs" on, the mesh draws from its caches and holds their bytes
	QVERIFY(applyMode(*grid.mesh, ctx, mode)); // the picking table gives the same color on the next pass
	const QImage cached = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const std::uint64_t meshBytes = MeshCacheBytes(*grid.mesh);
	QVERIFY(meshBytes > 0);

	// "Use VBOs" off: the per-frame shader path, no buffer held
	QVERIFY(applyMode(*grid.mesh, ctx, mode));
	ctx.useVBOs = false;
	const QImage noVBO = Render(h, *grid.mesh, true);
	QVERIFY(!noVBO.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(MeshCacheBytes(*grid.mesh), std::uint64_t(0));
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(grid.mesh->glResidencyKey()), std::uint64_t(0));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	// every pixel, every channel: the per-frame picture, and so the cached picture
	QCOMPARE(DifferingPixels(noVBO, perFrame), 0);
	QCOMPARE(DifferingPixels(noVBO, cached), 0);

	// "Use VBOs" on again: the caches build again, the same picture
	QVERIFY(applyMode(*grid.mesh, ctx, mode));
	ctx.useVBOs = true;
	const QImage again = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(MeshCacheBytes(*grid.mesh), meshBytes);
	QCOMPARE(DifferingPixels(again, cached), 0);
}

namespace
{
	enum class BindingCase
	{
		CachedDraw,
		ShortColorTable,
		UnmapFailure,
		AllocationFailure
	};
} // namespace

Q_DECLARE_METATYPE(BindingCase)
Q_DECLARE_METATYPE(ccGenericMesh::DrawPath)

void TestMeshCachedDraw::bindingsAreZeroAfterDraw_data()
{
	QTest::addColumn<BindingCase>("testCase");
	QTest::addColumn<Mode>("mode");
	QTest::addColumn<DrawPath>("expectedPath");

	// Wire binds an index buffer and three vertex buffers
	QTest::newRow("cached draw") << BindingCase::CachedDraw << Mode::Wire << DrawPath::Cached;
	QTest::newRow("cached draw without index buffer") << BindingCase::CachedDraw << Mode::TriNormals << DrawPath::Cached;
	// a short table is dropped (#209, #216): the draw stays on the cached path, without the colors
	QTest::newRow("short color table") << BindingCase::ShortColorTable << Mode::RGB << DrawPath::Cached;
	// SF: the scalar field colors are written through a mapped buffer
	QTest::newRow("injected unmap failure") << BindingCase::UnmapFailure << Mode::SF << DrawPath::PerFrameShader;
	QTest::newRow("injected allocation failure") << BindingCase::AllocationFailure << Mode::RGB << DrawPath::PerFrameShader;
}

void TestMeshCachedDraw::bindingsAreZeroAfterDraw()
{
	QFETCH(BindingCase, testCase);
	QFETCH(Mode, mode);
	QFETCH(DrawPath, expectedPath);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), mode));
	grid.mesh->setName(QString());

	switch (testCase)
	{
	case BindingCase::CachedDraw:
		break;
	case BindingCase::ShortColorTable:
	{
		// the last vertex has no color, and no triangle uses it
		unsigned maxVertex = 0;
		QVERIFY(LargestUsedVertex(*grid.mesh, maxVertex));
		QVERIFY(maxVertex + 1 < grid.cloud->size());
		grid.cloud->rgbaColors()->resize(grid.cloud->size() - 1);
		break;
	}
	case BindingCase::UnmapFailure:
		ccGLBufferTestHooks::failNextUnmap = true;
		break;
	case BindingCase::AllocationFailure:
		ccGLBufferTestHooks::failNextAllocation = true;
		break;
	}

	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	const QImage image = Render(h, *grid.mesh, true);

	QVERIFY(!image.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), expectedPath);
	// the injected failure was used by this draw
	QVERIFY(!ccGLBufferTestHooks::failNextUnmap);
	QVERIFY(!ccGLBufferTestHooks::failNextAllocation);
	QVERIFY(GLTestHarness::DrawnFraction(image) > MinGridFraction);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
}

//! A color table one entry short (no triangle uses the last vertex) is dropped (#209, #216): the mesh draws as if its
//! colors were hidden, on the cached path, with one warning. A full table again shows the colors.
void TestMeshCachedDraw::shortColorTableDrawsAsHidden()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	const QImage ref = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	grid.mesh->showColors(false);
	const QImage hidden = Render(h, *grid.mesh, true);
	grid.mesh->showColors(true);
	QVERIFY(DifferingPixels(ref, hidden) > 0); // positive control: the colors are visible

	// the last vertex has no color, and no triangle uses it
	unsigned maxVertex = 0;
	QVERIFY(LargestUsedVertex(*grid.mesh, maxVertex));
	QVERIFY(maxVertex + 1 < grid.cloud->size());
	grid.cloud->rgbaColors()->resize(grid.cloud->size() - 1);
	QVERIFY(grid.mesh->hasColors());

	WarningCounter counter;
	ccLog::RegisterInstance(&counter);

	for (int frame = 0; frame < 2; ++frame)
	{
		const QImage image = Render(h, *grid.mesh, true);
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(DifferingPixels(image, hidden), 0);
	}
	QVERIFY2(counter.texts.size() == 1, qPrintable(counter.texts.join(" | ")));
	QVERIFY2(counter.texts.join(" | ").contains("is drawn without its colors"), qPrintable(counter.texts.join(" | ")));
	QVERIFY2(counter.cacheWarnings == 0, qPrintable(counter.texts.join(" | ")));
	QVERIFY(!grid.mesh->vertexCacheForDraw()->failed());
	QVERIFY(!grid.mesh->indexCache().failed());

	// a full table again: the colors are shown, with no new warning
	QVERIFY(grid.cloud->resizeTheRGBTable());
	const QImage repaired = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(repaired == ref);
	QVERIFY2(counter.texts.size() == 1, qPrintable(counter.texts.join(" | ")));
}

//! A displayed SF one value short (no triangle uses the last vertex) is dropped (#209, #216): the mesh draws as if its
//! SF were hidden, on the cached path, with one warning. No SF color buffer is built.
void TestMeshCachedDraw::shortSFDrawsAsHidden()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::SF));
	grid.mesh->setName(QString());

	// the reference, on the per-frame path: no cached SF color buffer is built
	const QImage ref = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	grid.mesh->showSF(false);
	const QImage hidden = Render(h, *grid.mesh, false);
	grid.mesh->showSF(true);
	QVERIFY(DifferingPixels(ref, hidden) > 0); // positive control: the SF is visible

	// the last vertex has no scalar value, and no triangle uses it
	unsigned maxVertex = 0;
	QVERIFY(LargestUsedVertex(*grid.mesh, maxVertex));
	QVERIFY(maxVertex + 1 < grid.cloud->size());
	QVERIFY(grid.sf->resizeSafe(grid.cloud->size() - 1));
	QVERIFY(grid.sf->size() < grid.cloud->size());

	WarningCounter counter;
	ccLog::RegisterInstance(&counter);

	for (int frame = 0; frame < 2; ++frame)
	{
		const QImage image = Render(h, *grid.mesh, true);
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(DifferingPixels(image, hidden), 0);
	}
	QVERIFY2(counter.texts.size() == 1, qPrintable(counter.texts.join(" | ")));
	QVERIFY2(counter.texts.join(" | ").contains("is drawn without its scalar field"), qPrintable(counter.texts.join(" | ")));
	QVERIFY2(counter.cacheWarnings == 0, qPrintable(counter.texts.join(" | ")));
	QCOMPARE(grid.mesh->vertexCacheForDraw()->slot(Kind::IdxSFColor).rebuildCount(), 0u);
}

void TestMeshCachedDraw::unmapFailureDrawsPerFrameThenRetries()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	// SF: the scalar field colors are written through a mapped buffer
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::SF));
	grid.mesh->setName(QString());

	const QImage ref = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);

	WarningCounter counter;
	ccLog::RegisterInstance(&counter);

	// frame 1: the driver loses the content of a buffer
	ccGLBufferTestHooks::failNextUnmap = true;
	const QImage frame1                = Render(h, *grid.mesh, true);
	QVERIFY(!ccGLBufferTestHooks::failNextUnmap); // the failure was used
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(frame1 == ref);
	QVERIFY2(counter.cacheWarnings == 1, qPrintable(counter.texts.join(" | ")));
	// no failed mark: the next frame tries again
	QVERIFY(!grid.mesh->vertexCacheForDraw()->failed());
	QVERIFY(!grid.mesh->indexCache().failed());

	// frame 2: the build succeeds
	const QImage frame2 = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(frame2 == ref);
	QVERIFY2(counter.cacheWarnings == 1, qPrintable(counter.texts.join(" | ")));
}

void TestMeshCachedDraw::allocationFailureMarksAndWarnsOnce()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	const QImage ref = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);

	WarningCounter counter;
	ccLog::RegisterInstance(&counter);

	ccGLBufferTestHooks::failNextAllocation = true;
	for (int frame = 0; frame < 2; ++frame)
	{
		const QImage image = Render(h, *grid.mesh, true);
		QVERIFY(!ccGLBufferTestHooks::failNextAllocation); // the failure was used by the first frame
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
		QVERIFY(image == ref);
		QVERIFY(grid.mesh->vertexCacheForDraw()->failed() || grid.mesh->indexCache().failed());
	}
	QVERIFY2(counter.cacheWarnings == 1, qPrintable(counter.texts.join(" | ")));
	// the marked mesh holds no buffer, and the second frame tried no build
	QCOMPARE(Total(RebuildCounts(*grid.mesh)), 0u);
}

void TestMeshCachedDraw::failedMeshKeepsLOD()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());
	ctx.minLODTriangleCount = MinLODTriangleCount;
	QVERIFY(grid.mesh->size() > ctx.minLODTriangleCount);

	// still frame: the allocation fails, and the mesh is marked
	ccGLBufferTestHooks::failNextAllocation = true;
	const QImage stillImage                 = Render(h, *grid.mesh, true);
	QVERIFY(!ccGLBufferTestHooks::failNextAllocation);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(grid.mesh->vertexCacheForDraw()->failed() || grid.mesh->indexCache().failed());
	const double stillDrawn = GLTestHarness::DrawnFraction(stillImage);
	QVERIFY2(stillDrawn > MinGridFraction, qPrintable(QString::number(stillDrawn)));

	// motion frame: the marked mesh is decimated, as on the per-frame path today
	ctx.drawingFlags |= CC_LOD_ACTIVATED;
	QVERIFY(grid.mesh->lodWanted(ctx));
	const QImage motionImage = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(!motionImage.isNull());
	QVERIFY(motionImage != stillImage);
	QVERIFY(GLTestHarness::DrawnFraction(motionImage) < stillDrawn);

	// the same frame with the switch off
	const QImage motionOff = Render(h, *grid.mesh, false);
	QVERIFY(motionOff == motionImage);
}

void TestMeshCachedDraw::clientPointerDrawWorksAfterCachedDraw()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// mesh B: wired, on the per-frame path (its draw gives a client pointer to glDrawElements)
	MeshFixtures::Grid gridB;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, gridB));
	QVERIFY(applyMode(*gridB.mesh, h.context(), Mode::Wire));
	gridB.mesh->setName(QString());
	const QImage referenceImageOfB = Render(h, *gridB.mesh, false);
	QCOMPARE(gridB.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(referenceImageOfB) > MinGridFraction);

	// mesh A: wired, on the cached path (its draw binds an index buffer)
	MeshFixtures::Grid gridA;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, gridA));
	QVERIFY(applyMode(*gridA.mesh, h.context(), Mode::Wire));
	gridA.mesh->setName(QString());
	const QImage imageOfA = Render(h, *gridA.mesh, true);
	QCOMPARE(gridA.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(gridA.mesh->indexCache().slot(Kind::WireIndexed).rebuildCount() == 1u);
	QVERIFY(imageOfA == referenceImageOfB); // the two meshes have the same data

	// mesh B again, with the switch off
	const QImage imageOfB = Render(h, *gridB.mesh, false);
	QCOMPARE(gridB.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(imageOfB == referenceImageOfB);

	// and with the switch on, for a mesh that the caches refuse (a failed allocation of its first build): the same
	// client pointer draw
	const QImage imageOfA2 = Render(h, *gridA.mesh, true);
	QCOMPARE(gridA.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(imageOfA2 == referenceImageOfB);
	ccGLBufferTestHooks::failNextAllocation = true;
	const QImage imageOfB2 = Render(h, *gridB.mesh, true);
	QVERIFY(!ccGLBufferTestHooks::failNextAllocation); // the injected failure was used by this draw
	QCOMPARE(gridB.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(imageOfB2 == referenceImageOfB);
}

void TestMeshCachedDraw::cloudVBODrawWorksAfterCachedDraw()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// the display outlives the entities
	StubDisplay display;

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	// the clip plane cuts half of the mesh only: the points of the other half are not hidden by the mesh
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::ClipPlane));
	grid.mesh->setName(QString());

	// mesh alone
	const QImage meshOnly = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);

	// the vertex cloud is visible, with its own display state (the scalar field) and its own VBOs
	// (the old cloud path: the whole-cloud GPU cache of #67 is off, else the cloud holds no VBO)
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	grid.mesh->setDisplay_recursive(&display);
	ctx.display = &display;
	QVERIFY(ctx.useVBOs);
	grid.cloud->setEnabled(true);
	grid.cloud->setVisible(true);
	grid.cloud->showSF(true);
	QCOMPARE(grid.cloud->vboSize(), size_t(0));

	// reference: the mesh on the per-frame path, then the cloud
	const QImage ref = Render(h, *grid.mesh, false);
	QVERIFY(!ref.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(grid.cloud->vboSize() > 0); // the cloud draws from its VBOs
	QVERIFY(ref != meshOnly);           // the points are in the picture

	// the mesh on the cached path, then the cloud
	const size_t vboSize = grid.cloud->vboSize();
	const QImage img     = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(grid.cloud->vboSize(), vboSize);
	QVERIFY(img == ref);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	// a second frame
	const QImage again = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(again == ref);

	// the cloud frees its VBOs while its context is current
	h.makeCurrent();
	grid.cloud->releaseVBOs();
	QCOMPARE(grid.cloud->vboSize(), size_t(0));
	ctx.display = nullptr;
}

void TestMeshCachedDraw::pickingPassRebuildsNothing_data()
{
	QTest::addColumn<Mode>("mode");
	// indexed layout, then expanded layout
	QTest::newRow("RGB") << Mode::RGB;
	QTest::newRow("TriNormals") << Mode::TriNormals;
	QTest::newRow("Texture") << Mode::Texture;
}

void TestMeshCachedDraw::pickingPassRebuildsNothing()
{
	QFETCH(Mode, mode);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, mode));
	grid.mesh->setName(QString());

	// reference of the picking pass, on the per-frame path
	ctx.drawingFlags |= CC_ENTITY_PICKING;
	const QImage pickingRef = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(pickingRef) > MinGridFraction);

	// normal pass
	QVERIFY(applyMode(*grid.mesh, ctx, mode));
	const QImage normalImage = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const ccMeshBufferFill::Layout layout = grid.mesh->cacheLayout();
	const std::vector<unsigned>    before = RebuildCounts(*grid.mesh);
	QVERIFY(Total(before) > 0u);

	// picking pass: the display state of the mesh is the same, the context asks for the picking colors
	ctx.entityPicking.reset();
	ctx.drawingFlags |= CC_ENTITY_PICKING;
	const QImage pickingImage = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(grid.mesh->cacheLayout() == layout);
	QCOMPARE(RebuildCounts(*grid.mesh), before);
	QVERIFY(pickingImage != normalImage);
	QVERIFY(pickingImage == pickingRef);
}

void TestMeshCachedDraw::layoutToggleBackRebuildsNothing()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::TriNormals));
	grid.mesh->setName(QString());

	// expanded layout
	QVERIFY(grid.mesh->triNormsShown());
	QVERIFY(grid.mesh->cacheLayout() == ccMeshBufferFill::Layout::Expanded);
	const QImage first = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(grid.mesh->vertexCacheForDraw()->slot(Kind::ExpPosition).rebuildCount(), 1u);
	QCOMPARE(grid.mesh->vertexCacheForDraw()->slot(Kind::IdxPosition).rebuildCount(), 0u);

	// indexed layout (the vertex normals are shown)
	grid.mesh->showTriNorms(false);
	QVERIFY(grid.mesh->cacheLayout() == ccMeshBufferFill::Layout::Indexed);
	const QImage second = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(grid.mesh->vertexCacheForDraw()->slot(Kind::IdxPosition).rebuildCount(), 1u);
	QVERIFY(second != first);
	const std::vector<unsigned> counts = RebuildCounts(*grid.mesh);

	// back to the expanded layout: its buffers are still there
	grid.mesh->showTriNorms(true);
	QVERIFY(grid.mesh->cacheLayout() == ccMeshBufferFill::Layout::Expanded);
	const QImage third = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(RebuildCounts(*grid.mesh), counts);
	QVERIFY(third == first);
}

void TestMeshCachedDraw::switchOffUsesPerFramePath()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	const QImage cachedImage = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const std::vector<unsigned> counts = RebuildCounts(*grid.mesh);
	QVERIFY(Total(counts) > 0u);

	// switch off: the per-frame path, and the buffers stay as they are
	const QImage perFrameImage = Render(h, *grid.mesh, false);
	QVERIFY(!ccGenericMesh::IsGLCacheEnabled());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(RebuildCounts(*grid.mesh), counts);
	QVERIFY(perFrameImage == cachedImage);
	QVERIFY(GLTestHarness::DrawnFraction(perFrameImage) > MinGridFraction);

	// switch on again: the cached path, with no rebuild
	const QImage cachedAgain = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(RebuildCounts(*grid.mesh), counts);
	QVERIFY(cachedAgain == cachedImage);
}

void TestMeshCachedDraw::firstCachedDrawRestoresTextureAndArrayState_data()
{
	QTest::addColumn<Mode>("mode");
	// meshes with normals: their first cached frame creates the normal acceleration texture
	QTest::newRow("VertexNormals") << Mode::VertexNormals;
	QTest::newRow("TriNormals") << Mode::TriNormals;
	// position, color and texture coordinate arrays
	QTest::newRow("RGB") << Mode::RGB;
	QTest::newRow("Texture") << Mode::Texture;
}

void TestMeshCachedDraw::firstCachedDrawRestoresTextureAndArrayState()
{
	QFETCH(Mode, mode);

	// a new harness: no shader program and no texture exists before the draw
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	QOpenGLFunctions_2_1* gl = h.gl();
	QVERIFY(gl);

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), mode));
	grid.mesh->setName(QString());

	auto textureBinding = [gl](GLenum unit)
	{
		GLint binding = -1;
		gl->glActiveTexture(unit);
		gl->glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
		gl->glActiveTexture(GL_TEXTURE0);
		return binding;
	};
	// the attribute arrays of the mesh programs: position, normal, color, SF, visibility, texture coordinate
	constexpr GLuint AttributeArrayCount = 6;
	auto             enabledArrays       = [gl]()
	{
		unsigned mask = 0;
		for (GLuint i = 0; i < AttributeArrayCount; ++i)
		{
			GLint enabled = -1;
			gl->glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &enabled);
			if (enabled != GL_FALSE)
			{
				mask |= (1u << i);
			}
		}
		return mask;
	};

	h.makeCurrent();
	// the queries see a bound texture and an enabled array
	{
		GLuint texture = 0;
		gl->glGenTextures(1, &texture);
		gl->glActiveTexture(GL_TEXTURE1);
		gl->glBindTexture(GL_TEXTURE_2D, texture);
		gl->glActiveTexture(GL_TEXTURE0);
		QCOMPARE(textureBinding(GL_TEXTURE1), static_cast<GLint>(texture));
		gl->glActiveTexture(GL_TEXTURE1);
		gl->glBindTexture(GL_TEXTURE_2D, 0);
		gl->glActiveTexture(GL_TEXTURE0);
		gl->glDeleteTextures(1, &texture);

		gl->glEnableVertexAttribArray(1);
		QCOMPARE(enabledArrays(), 2u);
		gl->glDisableVertexAttribArray(1);
	}

	const GLint unit0Before = textureBinding(GL_TEXTURE0);
	const GLint unit1Before = textureBinding(GL_TEXTURE1);
	QCOMPARE(enabledArrays(), 0u);

	// first frame, on the cached path
	const QImage image = Render(h, *grid.mesh, true);
	QVERIFY(!image.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(GLTestHarness::DrawnFraction(image) > MinGridFraction);

	QCOMPARE(textureBinding(GL_TEXTURE0), unit0Before);
	QCOMPARE(textureBinding(GL_TEXTURE1), unit1Before);
	QCOMPARE(enabledArrays(), 0u);
	GLint activeUnit = -1;
	gl->glGetIntegerv(GL_ACTIVE_TEXTURE, &activeUnit);
	QCOMPARE(activeUnit, static_cast<GLint>(GL_TEXTURE0));
}

namespace
{
	//! Adds one row per shape and hiding of the displayed SF
	void AddHiddenSFRows()
	{
		QTest::addColumn<SFShape>("shape");
		QTest::addColumn<SFHiding>("hiding");

		const std::pair<const char*, SFShape> shapes[] = {
		    {"indexed", SFShape::Indexed},
		    {"expanded (tri normals)", SFShape::Expanded},
		    {"wire indexed", SFShape::WireIndexed},
		    {"wire expanded", SFShape::WireExpanded},
		};
		const std::pair<const char*, SFHiding> hidings[] = {
		    {"NaN hidden", SFHiding::NaN},
		    {"below start", SFHiding::BelowStart},
		    {"above stop", SFHiding::AboveStop},
		    {"all hidden", SFHiding::All},
		    {"none hidden", SFHiding::None},
		};
		for (const auto& shape : shapes)
		{
			for (const auto& hiding : hidings)
			{
				QTest::newRow(qPrintable(QString("%1, %2").arg(shape.first, hiding.first))) << shape.second << hiding.second;
			}
		}
	}

	//! Path of the reference frame (cache off) of a mesh that shows its SF
	DrawPath ReferencePath(SFHiding hiding)
	{
		// hidden values send the per-frame draw to the glBegin path, which skips the hidden triangles
		return hiding == SFHiding::None ? DrawPath::PerFrameShader : DrawPath::Fallback;
	}
} // namespace

void TestMeshCachedDraw::hiddenSFCachedEqualsFallback_data()
{
	AddHiddenSFRows();
}

void TestMeshCachedDraw::hiddenSFCachedEqualsFallback()
{
	QFETCH(SFShape, shape);
	QFETCH(SFHiding, hiding);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(MeshFixtures::HideSFValues(grid, hiding));
	QVERIFY(ApplySFShape(*grid.mesh, h.context(), shape));

	WarningCounter counter;
	ccLog::RegisterInstance(&counter);

	// the reference: the same mesh with the cache switched off
	const QImage ref = Render(h, *grid.mesh, false);
	QVERIFY(!ref.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ReferencePath(hiding));
	const double drawn = GLTestHarness::DrawnFraction(ref);
	if (hiding == SFHiding::All)
	{
		QCOMPARE(drawn, 0.0);
	}
	else
	{
		// the reference has content: two blank images would also be equal
		QVERIFY2(drawn > 0.1, qPrintable(QString::number(drawn)));
	}
	QCOMPARE(Total(RebuildCounts(*grid.mesh)), 0u);

	const QImage img = Render(h, *grid.mesh, true);
	QVERIFY(!img.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
	// the glBegin path lights a mesh another way than the shader: a lit image with hidden values takes the split check
	const bool litSplit = IsExpanded(shape) && hiding != SFHiding::None && hiding != SFHiding::All;
	if (!litSplit)
	{
		const int differing = DifferingPixels(img, ref);
		QVERIFY2(differing == 0, qPrintable(QString("%1 of %2 pixels differ").arg(differing).arg(ref.width() * ref.height())));
	}
	else
	{
		// the split check is needed: the colors of the glBegin image differ
		QVERIFY(DifferingPixels(img, ref) > 0);
	}

	// the index kind of the draw: the SF kind when values are hidden, else today's kind
	ccMeshIndexCache& indexes = grid.mesh->indexCache();
	const Kind        sfKind  = KeptIndexKind(shape);
	QCOMPARE(indexes.slot(sfKind).rebuildCount(), hiding == SFHiding::None ? 0u : 1u);
	if (hiding == SFHiding::All)
	{
		QCOMPARE(indexes.keptTriangleCount(), std::size_t(0));
		QCOMPARE(indexes.slot(sfKind).entryCount(), std::size_t(0));
	}

	// a second cached frame builds nothing and gives the same image
	const std::vector<unsigned> counts = RebuildCounts(*grid.mesh);
	const QImage                again  = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(RebuildCounts(*grid.mesh), counts);
	QVERIFY(again == img);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	// no refusal of the cached path
	QVERIFY2(counter.cacheWarnings == 0, qPrintable(counter.texts.join(" | ")));

	if (litSplit)
	{
		const auto    apply   = [&](ccMesh& kept) { return ApplySFShape(kept, h.context(), shape); };
		const QString failure = LitSplitCheck(h, img, ref, *grid.mesh, *grid.sf, apply);
		QVERIFY2(failure.isEmpty(), qPrintable(failure));

		// the two parts of the check can fail: the glBegin colors, and a blank coverage
		QVERIFY(LitSplitCheck(h, ref, ref, *grid.mesh, *grid.sf, apply).startsWith("colors"));
		QVERIFY(LitSplitCheck(h, img, GLTestHarness::BlankImage(), *grid.mesh, *grid.sf, apply).startsWith("coverage"));
	}
}

void TestMeshCachedDraw::hiddenSFPickingEqualsFallback_data()
{
	QTest::addColumn<SFShape>("shape");
	QTest::newRow("indexed") << SFShape::Indexed;
	QTest::newRow("expanded (tri normals)") << SFShape::Expanded;
}

void TestMeshCachedDraw::hiddenSFPickingEqualsFallback()
{
	QFETCH(SFShape, shape);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT& ctx = h.context();

	// picking of the whole mesh (no hidden value), with the cache switched off
	QVERIFY(MeshFixtures::HideSFValues(grid, SFHiding::None));
	QVERIFY(ApplySFShape(*grid.mesh, ctx, shape));
	ctx.drawingFlags |= CC_ENTITY_PICKING;
	const QImage wholeRef = Render(h, *grid.mesh, false);

	// reference of the picking pass with hidden values, cache off: the hidden triangles are not picked
	QVERIFY(MeshFixtures::HideSFValues(grid, SFHiding::BelowStart));
	QVERIFY(ApplySFShape(*grid.mesh, ctx, shape));
	ctx.drawingFlags |= CC_ENTITY_PICKING;
	const QImage pickingRef = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	const double drawn = GLTestHarness::DrawnFraction(pickingRef);
	QVERIFY2(drawn > 0.1, qPrintable(QString::number(drawn)));
	// the hidden triangles leave holes: the test can see the filter
	QVERIFY(wholeRef != pickingRef);

	// only the picking pass draws on the cached path
	QVERIFY(ApplySFShape(*grid.mesh, ctx, shape));
	ctx.drawingFlags |= CC_ENTITY_PICKING;
	const QImage pickingImage = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const int differing = DifferingPixels(pickingImage, pickingRef);
	QVERIFY2(differing == 0, qPrintable(QString("%1 of %2 pixels differ").arg(differing).arg(pickingRef.width() * pickingRef.height())));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	// the picking pass draws the positions and the SF kind only: no SF color buffer
	ccMeshVertexCache* vertexCache = grid.mesh->vertexCacheForDraw();
	QVERIFY(vertexCache);
	QCOMPARE(vertexCache->slot(Kind::IdxSFColor).rebuildCount(), 0u);
	QCOMPARE(vertexCache->slot(Kind::ExpSFColor).rebuildCount(), 0u);
	QCOMPARE(grid.mesh->indexCache().slot(KeptIndexKind(shape)).rebuildCount(), 1u);
}

void TestMeshCachedDraw::hiddenSFMotionFrameEqualsStillFrame()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(MeshFixtures::HideSFValues(grid, SFHiding::BelowStart));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(ApplySFShape(*grid.mesh, ctx, SFShape::Indexed));
	ctx.minLODTriangleCount = MinLODTriangleCount;
	QVERIFY(ctx.decimateMeshOnMove);
	QVERIFY(grid.mesh->size() > ctx.minLODTriangleCount);

	// the glBegin path decimates this mesh during motion: the test can see a L.O.D.
	const QImage fallbackStill = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	ctx.drawingFlags |= CC_LOD_ACTIVATED;
	QVERIFY(grid.mesh->lodWanted(ctx));
	const QImage fallbackMotion = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	QVERIFY(fallbackMotion != fallbackStill);

	// the cached path draws the full mesh on both frames
	ctx.drawingFlags &= ~CC_LOD_ACTIVATED;
	const QImage stillImage = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(stillImage == fallbackStill);

	ctx.drawingFlags |= CC_LOD_ACTIVATED;
	QVERIFY(grid.mesh->lodWanted(ctx));
	const QImage motionImage = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(!motionImage.isNull());
	QVERIFY(motionImage == stillImage);
}

namespace
{
	//! How a row of the hidden vertex tests hides triangles
	enum class VertexHiding
	{
		Vertices,      //!< 30 % of the vertices hidden; the SF has no hidden value (grey on)
		VerticesAndSF, //!< 30 % of the vertices hidden, and the SF values below the middle of the range
		AllVertices,   //!< every vertex hidden
	};
} // namespace

Q_DECLARE_METATYPE(VertexHiding)

namespace
{
	//! Sets the hidden vertices (and the hidden SF values) of a row
	bool SetVertexHiding(MeshFixtures::Grid& grid, VertexHiding hiding)
	{
		const SFHiding sfHiding = (hiding == VertexHiding::VerticesAndSF ? SFHiding::BelowStart : SFHiding::None);
		return MeshFixtures::HideSFValues(grid, sfHiding) && MeshFixtures::HideVertices(grid, hiding == VertexHiding::AllVertices ? 1.0 : 0.3);
	}

	//! Sets the display state of a mesh for a shape (the SF shown, no PNG file), the light on or off
	/** Lit: per-vertex normals on the indexed layout, per-triangle normals on the expanded one.
	    Not lit: the expanded layout keeps the per-triangle normals shown, with the light flag off.
	**/
	bool ApplyLitShape(ccMesh& mesh, CC_DRAW_CONTEXT& ctx, SFShape shape, bool lit)
	{
		const Mode mode = IsExpanded(shape) ? Mode::TriNormals : (lit ? Mode::VertexNormals : Mode::SF);
		if (!applyMode(mesh, ctx, mode))
		{
			return false;
		}
		mesh.showSF(true);
		mesh.showWired(IsWire(shape));
		mesh.setName(QString());
		if (!lit)
		{
			ctx.drawingFlags &= ~CC_LIGHT_ENABLED;
		}
		return mesh.cacheLayout() == (IsExpanded(shape) ? ccMeshBufferFill::Layout::Expanded : ccMeshBufferFill::Layout::Indexed);
	}

	//! The glBegin picture of an entity (CC_NO_SHADER, path Fallback), in the view rule
	QImage GlBeginImage(GLTestHarness& h, ccHObject& entity)
	{
		h.context().drawingFlags |= CC_NO_SHADER;
		const QImage image = RenderInView(h, entity, true);
		h.context().drawingFlags &= ~CC_NO_SHADER;
		return image;
	}

	//! The triangles that the glBegin path draws for a row (the reference of the kept list)
	std::vector<unsigned> RowTriangles(ccGenericMesh& mesh, MeshFixtures::Grid& grid, VertexHiding hiding)
	{
		const ccScalarField* sf = (hiding == VertexHiding::VerticesAndSF ? grid.sf : nullptr);
		return GlBeginTriangles(mesh, sf, &std::as_const(*grid.cloud).getTheVisibilityArray());
	}

	//! Adds one row per shape and hiding of the hidden vertex tests
	void AddHiddenVertexRows()
	{
		QTest::addColumn<SFShape>("shape");
		QTest::addColumn<VertexHiding>("hiding");

		const std::pair<const char*, SFShape> shapes[] = {
		    {"indexed", SFShape::Indexed},
		    {"expanded", SFShape::Expanded},
		    {"wire indexed", SFShape::WireIndexed},
		    {"wire expanded", SFShape::WireExpanded},
		};
		const std::pair<const char*, VertexHiding> hidings[] = {
		    {"30 % hidden", VertexHiding::Vertices},
		    {"with hidden SF values", VertexHiding::VerticesAndSF},
		    {"every vertex hidden", VertexHiding::AllVertices},
		};
		for (const auto& shape : shapes)
		{
			for (const auto& hiding : hidings)
			{
				QTest::newRow(qPrintable(QString("%1, %2").arg(shape.first, hiding.first))) << shape.second << hiding.second;
			}
		}
	}
} // namespace

void TestMeshCachedDraw::hiddenVerticesR1_data()
{
	AddHiddenVertexRows();
}

//! R1 (light off) for a mesh with hidden vertices: cached, glBegin and cached after a release all equal (T1, T3, #7)
void TestMeshCachedDraw::hiddenVerticesR1()
{
	QFETCH(SFShape, shape);
	QFETCH(VertexHiding, hiding);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(SetVertexHiding(grid, hiding));
	QVERIFY(ApplyLitShape(*grid.mesh, h.context(), shape, false));

	WarningCounter counter;
	ccLog::RegisterInstance(&counter);

	// the glBegin picture
	const QImage ref = GlBeginImage(h, *grid.mesh);
	QVERIFY(!ref.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	const double drawn = GLTestHarness::DrawnFraction(ref);
	if (hiding == VertexHiding::AllVertices)
	{
		QCOMPARE(drawn, 0.0);
	}
	else
	{
		// the reference has content: two blank images would also be equal (both filters leave about 7 %)
		QVERIFY2(drawn > 0.05, qPrintable(QString::number(drawn)));
	}
	QCOMPARE(Total(RebuildCounts(*grid.mesh)), 0u);

	// the cached picture
	const QImage img = RenderInView(h, *grid.mesh, true);
	QVERIFY(!img.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
	const int differing = DifferingPixels(img, ref);
	QVERIFY2(differing == 0, qPrintable(QString("%1 of %2 pixels differ").arg(differing).arg(ref.width() * ref.height())));

	// the kept kind holds the triangles of the glBegin path
	ccMeshIndexCache& indexes = grid.mesh->indexCache();
	QCOMPARE(indexes.slot(KeptIndexKind(shape)).rebuildCount(), 1u);
	QCOMPARE(indexes.keptTriangleCount(), RowTriangles(*grid.mesh, grid, hiding).size());
	if (hiding == VertexHiding::AllVertices)
	{
		QCOMPARE(indexes.keptTriangleCount(), std::size_t(0));
		QCOMPARE(indexes.slot(KeptIndexKind(shape)).entryCount(), std::size_t(0));
	}

	// T3: the cached picture after a release and a rebuild
	const QImage again = ReleaseAndRedraw(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(again == img);

	// a second frame builds nothing (the draw does not touch the visibility stamp)
	const std::vector<unsigned> counts = RebuildCounts(*grid.mesh);
	QVERIFY(RenderInView(h, *grid.mesh, true) == img);
	QCOMPARE(RebuildCounts(*grid.mesh), counts);

	// no refusal of the cached path
	QVERIFY2(counter.cacheWarnings == 0, qPrintable(counter.texts.join(" | ")));
}

void TestMeshCachedDraw::hiddenVerticesR2_data()
{
	AddHiddenVertexRows();
}

//! R2 (light on) for a mesh with hidden vertices: the split check, for the cached picture and after a release (T3, #7)
void TestMeshCachedDraw::hiddenVerticesR2()
{
	QFETCH(SFShape, shape);
	QFETCH(VertexHiding, hiding);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(SetVertexHiding(grid, hiding));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(ApplyLitShape(*grid.mesh, ctx, shape, true));
	QVERIFY(grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false).lightIsEnabled);

	WarningCounter counter;
	ccLog::RegisterInstance(&counter);

	const QImage ref = GlBeginImage(h, *grid.mesh);
	QVERIFY(!ref.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);

	const QImage img = RenderInView(h, *grid.mesh, true);
	QVERIFY(!img.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(grid.mesh->indexCache().slot(KeptIndexKind(shape)).rebuildCount(), 1u);

	// T3: after a release and a rebuild
	const QImage again = ReleaseAndRedraw(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(again == img);
	QVERIFY2(counter.cacheWarnings == 0, qPrintable(counter.texts.join(" | ")));

	// the split check (the shader image of the drawn triangles sets the visibility table aside: it comes last)
	const auto    apply = [&](ccMesh& drawnMesh) { return ApplyLitShape(drawnMesh, ctx, shape, true); };
	QString       why;
	const QImage  shader  = ShaderImageOfDrawn(h, *grid.mesh, RowTriangles(*grid.mesh, grid, hiding), apply, why);
	QVERIFY2(!shader.isNull(), qPrintable(why));
	const QString failure = LitSplitCheck(img, ref, shader);
	QVERIFY2(failure.isEmpty(), qPrintable(failure));

	if (hiding != VertexHiding::AllVertices)
	{
		// the two parts of the check can fail: the glBegin colors, and a blank coverage
		QVERIFY(LitSplitCheck(ref, ref, shader).startsWith("colors"));
		QVERIFY(LitSplitCheck(img, GLTestHarness::BlankImage(), shader).startsWith("coverage"));
	}
}

void TestMeshCachedDraw::hiddenVerticesPickingR5_data()
{
	QTest::addColumn<SFShape>("shape");
	QTest::newRow("indexed") << SFShape::Indexed;
	QTest::newRow("expanded") << SFShape::Expanded;
}

//! R5: the picking draw of a mesh with hidden vertices equals the glBegin picking draw (#7)
void TestMeshCachedDraw::hiddenVerticesPickingR5()
{
	QFETCH(SFShape, shape);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	// each draw sets the state again: the picking table restarts, so the picking color is the same
	const auto pickingState = [&]()
	{
		const bool ok = ApplyLitShape(*grid.mesh, ctx, shape, false);
		ctx.drawingFlags |= CC_ENTITY_PICKING;
		return ok;
	};

	// picking of the whole mesh (no hidden vertex), glBegin
	QVERIFY(pickingState());
	const QImage wholeRef = GlBeginImage(h, *grid.mesh);

	QVERIFY(SetVertexHiding(grid, VertexHiding::Vertices));
	QVERIFY(pickingState());
	const QImage pickingRef = GlBeginImage(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	const double drawn = GLTestHarness::DrawnFraction(pickingRef);
	QVERIFY2(drawn > 0.1, qPrintable(QString::number(drawn)));
	// the hidden triangles leave holes: the test can see the filter
	QVERIFY(wholeRef != pickingRef);

	QVERIFY(pickingState());
	const QImage pickingImage = RenderInView(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const int differing = DifferingPixels(pickingImage, pickingRef);
	QVERIFY2(differing == 0, qPrintable(QString("%1 of %2 pixels differ").arg(differing).arg(pickingRef.width() * pickingRef.height())));
	QCOMPARE(grid.mesh->indexCache().slot(KeptIndexKind(shape)).rebuildCount(), 1u);

	// T3: after a release and a rebuild
	QVERIFY(pickingState());
	const QImage again = ReleaseAndRedraw(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(again == pickingImage);
}

//! A mesh with a visibility table draws from its GPU cache: the kept kind, bytes in VRAM, no rebuild per frame (#7)
void TestMeshCachedDraw::hiddenVerticesPathIsCached()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());
	QVERIFY(MeshFixtures::HideVertices(grid, 0.3));

	QVERIFY(!RenderInView(h, *grid.mesh, true).isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	ccMeshIndexCache& indexes = grid.mesh->indexCache();
	QCOMPARE(indexes.slot(Kind::TrianglesIndexedKept).rebuildCount(), 1u);
	QCOMPARE(indexes.slot(Kind::TrianglesIndexed).rebuildCount(), 0u);
	QVERIFY(MeshCacheBytes(*grid.mesh) > 0);

	// later frames build nothing and leave the visibility stamp as it was
	const std::uint64_t         stamp  = grid.cloud->visibilityStamp().current();
	const std::vector<unsigned> counts = RebuildCounts(*grid.mesh);
	for (int frame = 0; frame < 3; ++frame)
	{
		QVERIFY(!RenderInView(h, *grid.mesh, true).isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	}
	QCOMPARE(RebuildCounts(*grid.mesh), counts);
	QCOMPARE(grid.cloud->visibilityStamp().current(), stamp);
}

//! Review Focus 1: a visibility table shorter than the cloud (a point added after it) hides nothing: a full cached draw,
//! no stale kept list. The picture equals the picture of the mesh with no table.
void TestMeshCachedDraw::shortTableDrawsFull()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());
	QVERIFY(MeshFixtures::HideVertices(grid, 0.3));

	// positive control: the full table filters
	const QImage filtered = RenderInView(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	ccMeshIndexCache& indexes = grid.mesh->indexCache();
	QCOMPARE(indexes.slot(Kind::TrianglesIndexedKept).rebuildCount(), 1u);

	// a point is added after the table (with a color, a normal and a SF value: every per-vertex table stays full)
	ccPointCloud& cloud = *grid.cloud;
	QVERIFY(cloud.reserve(cloud.size() + 1));
	cloud.addPoint(CCVector3(0, 0, 0));
	cloud.addColor(ccColor::Rgba(1, 2, 3, 255));
	cloud.addNormIndex(1);
	grid.sf->addElement(0);
	QVERIFY(std::as_const(cloud).getTheVisibilityArray().size() < cloud.size());
	QVERIFY(!grid.mesh->evaluateDisplayFlags(ctx, cloud, false).filterHiddenVertices);

	const QImage shortTable = RenderInView(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(shortTable != filtered);
	// the full kind is drawn; the kept kind is not built again
	QCOMPARE(indexes.slot(Kind::TrianglesIndexed).rebuildCount(), 1u);
	QCOMPARE(indexes.slot(Kind::TrianglesIndexedKept).rebuildCount(), 1u);

	// T3 with the short table: the glBegin picture (its coverage) and the cache built again from nothing (its colors).
	// With RGBA colors the glBegin colors differ from the shader colors by 1 in one channel of a few pixels, also with no
	// filter (an owner question): the colors are compared with the fresh build, exactly
	const QImage glBeginShort = GlBeginImage(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	const int coverage = CachedDrawTestHelpers::DifferingCoverage(shortTable, glBeginShort);
	QVERIFY2(coverage == 0, qPrintable(QString("%1 of %2 pixels differ from the glBegin coverage").arg(coverage).arg(shortTable.width() * shortTable.height())));
	const QImage rebuilt = ReleaseAndRedraw(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(DifferingPixels(shortTable, rebuilt), 0);

	// the reference: the same mesh with no table, cached and on the per-frame shader path
	cloud.unallocateVisibilityArray();
	const QImage noTable = RenderInView(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(shortTable == noTable);
	const QImage noTablePerFrame = RenderInView(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(DifferingPixels(shortTable, noTablePerFrame), 0);
}

void TestMeshCachedDraw::refusedMeshDrawsUncachedSameImage()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	const QImage ref = RenderInView(h, *grid.mesh, false);
	QVERIFY(!ref.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	const double drawn = GLTestHarness::DrawnFraction(ref);
	QVERIFY2(drawn > MinGridFraction, qPrintable(QString::number(drawn)));

	// the bytes of the cached draw (RGB, indexed layout), from the buffer layout:
	// 3 indexes per triangle; a position and an RGBA color per vertex
	const std::uint64_t indexBytes  = 3ull * grid.mesh->size() * sizeof(unsigned);
	const std::uint64_t vertexBytes = static_cast<std::uint64_t>(grid.cloud->size()) * (3 * sizeof(PointCoordinateType) + 4);
	const std::uint64_t inUse0      = Budget().inUse();
	// one byte below the mesh cache bytes: the index buffer would fit alone, the object does not
	Budget().setLimit(inUse0 + indexBytes + vertexBytes - 1);

	WarningCounter counter;
	ccLog::RegisterInstance(&counter);
	for (int frame = 0; frame < 3; ++frame)
	{
		ccGLProcessMemoryResidency().beginFrame();
		const QImage image = RenderInView(h, *grid.mesh, true);
		QVERIFY(!image.isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
		if (image != ref)
		{
			qWarning("%d of %d pixels differ", DifferingPixels(image, ref), ref.width() * ref.height());
		}
		QVERIFY(image == ref);
		// one reserve for the object, before any build: a refused mesh builds nothing, not even its index buffer
		QCOMPARE(Total(RebuildCounts(*grid.mesh)), 0u);
		QCOMPARE(grid.mesh->indexCache().reservedBytes(), std::uint64_t(0));
		QCOMPARE(MeshCacheBytes(*grid.mesh), std::uint64_t(0));
		QCOMPARE(Budget().inUse(), inUse0);
		QVERIFY(Budget().inUse() <= Budget().limit());
	}
	// one log line for the refusal episode, and no failed mark: the next draw asks again
	QVERIFY2(RefusalLines(counter) == 1, qPrintable(counter.texts.join(" | ")));
	QVERIFY(!grid.mesh->vertexCacheForDraw()->failed());
	QVERIFY(!grid.mesh->indexCache().failed());

	// positive control: with the exact bytes the mesh is resident, with the same image
	Budget().setLimit(inUse0 + indexBytes + vertexBytes);
	ccGLProcessMemoryResidency().beginFrame();
	const QImage cached = RenderInView(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(cached == ref);
	QCOMPARE(MeshCacheBytes(*grid.mesh), indexBytes + vertexBytes);
	QCOMPARE(Budget().inUse(), Budget().limit());
	QVERIFY2(RefusalLines(counter) == 1, qPrintable(counter.texts.join(" | ")));
}

void TestMeshCachedDraw::meshEvictedForHigherPriorityCloud()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// the display outlives the entities
	StubDisplay display;

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());

	// a cloud with its colors shown, in the display of the mesh (an entity draws only in its own display)
	constexpr unsigned                  CloudCount = 20000;
	const std::unique_ptr<ccPointCloud> cloud      = CloudFixtures::MakeCloud(CloudCount);
	QVERIFY(cloud);
	cloud->showColors(true);
	cloud->setDisplay(&display);
	grid.mesh->setDisplay_recursive(&display);
	ctx.display = &display;
	ccGLSetRankOrder({cloud.get(), grid.mesh.get()}, ccGLProcessMemoryResidency()); // the cloud above the mesh

	const QImage ref = RenderInView(h, *grid.mesh, false);
	QVERIFY(!ref.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(ref) > MinGridFraction);

	// frame 1: the mesh is resident
	const std::uint64_t inUse0 = Budget().inUse();
	ccGLProcessMemoryResidency().beginFrame();
	QVERIFY(RenderInView(h, *grid.mesh, true) == ref);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const std::uint64_t meshBytes = MeshCacheBytes(*grid.mesh);
	QVERIFY(meshBytes > 0);
	QCOMPARE(Budget().inUse(), inUse0 + meshBytes);
	// the bytes of the resident cloud: a position and an RGBA color per point
	const std::uint64_t cloudBytes = static_cast<std::uint64_t>(CloudCount) * (sizeof(CCVector3) + 4);
	Budget().setLimit(inUse0 + meshBytes + cloudBytes - 1); // each fits alone, not both

	// frame 2: the cloud asks; the mesh is named; nothing is taken in this frame
	ccGLProcessMemoryResidency().beginFrame();
	QVERIFY(!RenderWithViewRule(h, *cloud).isNull());
	QCOMPARE(cloud->glCache().byteCount(), std::size_t(0));
	QVERIFY(EvictRequested(*grid.mesh));
	QCOMPARE(MeshCacheBytes(*grid.mesh), meshBytes); // positive control: the target holds its buffers until its draw
	// the next draw of the mesh, in the frame of the request, gives back every buffer and draws uncached
	const QImage evicted = RenderInView(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(evicted == ref);
	QVERIFY(!EvictRequested(*grid.mesh));
	QCOMPARE(MeshCacheBytes(*grid.mesh), std::uint64_t(0));
	QCOMPARE(Budget().inUse(), inUse0);

	// frame 3: the cloud builds and is resident; the mesh draws uncached (it cannot evict the cloud)
	ccGLProcessMemoryResidency().beginFrame();
	QVERIFY(!RenderWithViewRule(h, *cloud).isNull());
	QCOMPARE(cloud->lastDrawPath(), ccPointCloud::DrawPath::Cached);
	QCOMPARE(static_cast<std::uint64_t>(cloud->glCache().byteCount()), cloudBytes);
	const QImage after = RenderInView(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(after == ref);
	QCOMPARE(MeshCacheBytes(*grid.mesh), std::uint64_t(0));
	QCOMPARE(static_cast<std::uint64_t>(cloud->glCache().byteCount()), cloudBytes);
	QVERIFY(Budget().inUse() <= Budget().limit());

	ctx.display = nullptr;
	cloud->setDisplay(nullptr);
}

namespace
{
	//! A mesh grid and a cloud with its colors shown, in one display, on the cached path
	/** Destroy it before the harness; the display outlives the entities (declared first). **/
	struct MeshAndCloud
	{
		StubDisplay                   display;
		MeshFixtures::Grid            grid;
		std::unique_ptr<ccPointCloud> cloud;
		QImage                        meshRef; //!< the mesh on the uncached path

		static constexpr unsigned CloudCount = 20000;

		bool create(GLTestHarness& h)
		{
			if (!MeshFixtures::MakeGrid(TriangleCount, grid) || !applyMode(*grid.mesh, h.context(), Mode::RGB))
			{
				return false;
			}
			grid.mesh->setName(QString());
			cloud = CloudFixtures::MakeCloud(CloudCount);
			if (!cloud)
			{
				return false;
			}
			cloud->showColors(true);
			cloud->setDisplay(&display);
			grid.mesh->setDisplay_recursive(&display);
			h.context().display = &display;
			meshRef             = RenderInView(h, *grid.mesh, false);
			return !meshRef.isNull() && GLTestHarness::DrawnFraction(meshRef) > MinGridFraction;
		}

		//! The bytes of the resident cloud: a position and an RGBA color per point
		static std::uint64_t CloudBytes()
		{
			return static_cast<std::uint64_t>(CloudCount) * (sizeof(CCVector3) + 4);
		}

		//! The bytes of the resident mesh (RGB, indexed layout): 3 indexes per triangle; a position and an RGBA color per vertex
		std::uint64_t meshBytes() const
		{
			return 3ull * grid.mesh->size() * sizeof(unsigned) + static_cast<std::uint64_t>(grid.cloud->size()) * (3 * sizeof(PointCoordinateType) + 4);
		}

		bool drawMesh(GLTestHarness& h)
		{
			const QImage image = RenderInView(h, *grid.mesh, true);
			return !image.isNull() && image == meshRef;
		}

		bool drawCloud(GLTestHarness& h)
		{
			return !RenderWithViewRule(h, *cloud).isNull();
		}

		~MeshAndCloud()
		{
			if (cloud)
			{
				cloud->setDisplay(nullptr);
			}
		}
	};
} // namespace

void TestMeshCachedDraw::meshIsEvictingAsker()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	MeshAndCloud o;
	QVERIFY(o.create(h));
	ccGLSetRankOrder({o.grid.mesh.get(), o.cloud.get()}, ccGLProcessMemoryResidency()); // the mesh above the cloud

	// frame 1: the cloud is resident
	const std::uint64_t inUse0 = Budget().inUse();
	Budget().setLimit(inUse0 + o.meshBytes() + MeshAndCloud::CloudBytes() - 1); // each fits alone, not both
	ccGLProcessMemoryResidency().beginFrame();
	QVERIFY(o.drawCloud(h));
	QCOMPARE(o.cloud->lastDrawPath(), ccPointCloud::DrawPath::Cached);
	QCOMPARE(static_cast<std::uint64_t>(o.cloud->glCache().byteCount()), MeshAndCloud::CloudBytes());

	// frame 2: the mesh asks: the cloud is named; the mesh builds nothing in this frame and draws uncached
	ccGLProcessMemoryResidency().beginFrame();
	QVERIFY(o.drawMesh(h));
	QCOMPARE(o.grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(Total(RebuildCounts(*o.grid.mesh)), 0u);
	QCOMPARE(MeshCacheBytes(*o.grid.mesh), std::uint64_t(0));
	QVERIFY(EvictRequested(*o.cloud));
	// the next draw of the cloud gives back its buffers
	QVERIFY(o.drawCloud(h));
	QCOMPARE(o.cloud->glCache().byteCount(), std::size_t(0));

	// frame 3: the mesh builds and is resident; the cloud stays out
	ccGLProcessMemoryResidency().beginFrame();
	QVERIFY(o.drawMesh(h));
	QCOMPARE(o.grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(MeshCacheBytes(*o.grid.mesh), o.meshBytes());
	QVERIFY(o.drawCloud(h));
	QCOMPARE(o.cloud->glCache().byteCount(), std::size_t(0));
	QVERIFY(Budget().inUse() <= Budget().limit());
	h.context().display = nullptr;
}

//! A hidden resident mesh gives its GPU memory to a shown mesh of a worse rank that the budget refused (B-2, #120)
/** Each paint opens and ends a residency frame as the window does (beginFrame, the draws, endFrame, releaseRequested).
    B is cached at the third paint after the hide (controller ruling: kept), not the second. In the first one, A is
    still shown (it drew in the paint before): it becomes hidden only at the end of a paint without it, because a
    clear at the ask would let the draw order decide. The second paint names A; the third builds B.
**/
void TestMeshCachedDraw::hiddenMeshGivesWayToRefusedMesh()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid gridA;
	MeshFixtures::Grid gridB;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, gridA));
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, gridB));
	QVERIFY(applyMode(*gridA.mesh, h.context(), Mode::RGB));
	QVERIFY(applyMode(*gridB.mesh, h.context(), Mode::RGB));
	ccMesh& a = *gridA.mesh;
	ccMesh& b = *gridB.mesh;
	a.setName(QString());
	b.setName(QString());
	a.setMetaData(QStringLiteral("gpuRank"), QVariant(1)); // A above B
	b.setMetaData(QStringLiteral("gpuRank"), QVariant(5));

	const QImage refB = RenderInView(h, b, false);
	QVERIFY(!refB.isNull());
	QVERIFY(GLTestHarness::DrawnFraction(refB) > MinGridFraction);

	ccGLMemoryResidency&     residency = ccGLProcessMemoryResidency();
	constexpr std::uintptr_t View      = 1;
	enum class A
	{
		Shown,
		Hidden
	};
	// one paint of the view, as the window paints: A, then B (when asked); each image equals the uncached one
	const auto paint = [&](A stateA, bool drawB) -> bool
	{
		residency.beginFrame(View);
		bool ok = true;
		if (stateA == A::Shown)
		{
			const QImage imageA = RenderInView(h, a, true);
			ok                  = !imageA.isNull() && imageA == refB; // the two grids are equal
		}
		else
		{
			// the scene walk reaches the hidden A: it does not draw (the image is blank, not used)
			ccGLCacheTestAccess::SetMeshCacheEnabled(true);
			(void)h.render(a);
		}
		if (drawB)
		{
			const QImage imageB = RenderInView(h, b, true);
			ok                  = ok && !imageB.isNull() && imageB == refB;
		}
		residency.endFrame();
		residency.releaseRequested();
		return ok;
	};

	// paint 1: A alone, resident; then the limit holds one mesh, not both
	const std::uint64_t inUse0 = Budget().inUse();
	QVERIFY(paint(A::Shown, false));
	QCOMPARE(a.lastDrawPath(), DrawPath::Cached);
	const std::uint64_t meshBytes = MeshCacheBytes(a);
	QVERIFY(meshBytes > 0);
	Budget().setLimit(inUse0 + 2 * meshBytes - 1);

	// paint 2: positive control: B is refused while A is shown (A has the better rank)
	QVERIFY(paint(A::Shown, true));
	QCOMPARE(a.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(b.lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(MeshCacheBytes(b), std::uint64_t(0));
	QVERIFY(AnyHolderShown(a));

	// hide A. Paint 3: A is still shown while this paint runs (it drew in the last paint): B is refused again;
	// at the end of the paint A did not draw, so it is hidden
	a.setVisible(false);
	QVERIFY(paint(A::Hidden, true));
	QCOMPARE(b.lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(MeshCacheBytes(a), meshBytes);
	QVERIFY(!AnyHolderShown(a));

	// paint 4: B asks, the hidden A is its target; A gives back its buffers at the end of the paint
	QVERIFY(paint(A::Hidden, true));
	QCOMPARE(b.lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(MeshCacheBytes(a), std::uint64_t(0));

	// paint 5: B builds and is resident
	QVERIFY(paint(A::Hidden, true));
	QCOMPARE(b.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(MeshCacheBytes(b), meshBytes);
	QCOMPARE(MeshCacheBytes(a), std::uint64_t(0));
	QVERIFY(Budget().inUse() <= Budget().limit());
}

namespace
{
	//! Which build of the cached draw fails, after a Taken reserve of the object
	enum class FailingBuild
	{
		Index,  //!< the first build of the draw (the index cache builds first)
		Vertex, //!< the first build of the vertex cache, after the index cache built
	};

	//! A build fails after the joint reserve was Taken: every cache of the object gives back its bytes (all or none, #71)
	void CheckBuildFailureReleasesFamily(FailingBuild failing)
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
		grid.mesh->setName(QString());

		const QImage ref = RenderInView(h, *grid.mesh, false);
		QVERIFY(!ref.isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);

		WarningCounter counter;
		ccLog::RegisterInstance(&counter);

		// the default limit takes the reserve of the object; then the build fails
		const std::uint64_t inUse0   = Budget().inUse();
		ccMeshIndexCache&   indexes  = grid.mesh->indexCache();
		bool                injected = false;
		if (failing == FailingBuild::Index)
		{
			ccGLBufferTestHooks::failNextAllocation = true;
		}
		else
		{
			// the first allocation after the index buffer holds its bytes is a vertex buffer: it fails
			ccGLBufferTestHooks::onAllocate = [&indexes, &injected]() {
				if (!injected && indexes.slot(Kind::TrianglesIndexed).byteCount() > 0)
				{
					injected                                = true;
					ccGLBufferTestHooks::failNextAllocation = true;
				}
			};
		}

		for (int frame = 0; frame < 2; ++frame)
		{
			ccGLProcessMemoryResidency().beginFrame();
			const QImage image = RenderInView(h, *grid.mesh, true);
			QVERIFY(!image.isNull());
			QVERIFY(!ccGLBufferTestHooks::failNextAllocation); // the failure was used by the first frame
			// the mesh draws uncached, with the same image
			QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
			QVERIFY(image == ref);
			// every holder of the object holds 0 bytes, and the budget is back to its value before the draw
			QCOMPARE(grid.mesh->vertexCacheForDraw()->reservedBytes(), std::uint64_t(0));
			QCOMPARE(indexes.reservedBytes(), std::uint64_t(0));
			QCOMPARE(ccGLProcessMemoryResidency().bytesOf(grid.mesh->glResidencyKey()), std::uint64_t(0));
			QCOMPARE(Budget().inUse(), inUse0);
			// the failed mark stays on the cache whose build failed
			if (failing == FailingBuild::Index)
			{
				QVERIFY(indexes.failed());
			}
			else
			{
				QVERIFY(injected);
				QVERIFY(grid.mesh->vertexCacheForDraw()->failed());
			}
		}
		ccGLBufferTestHooks::onAllocate = nullptr;
		// one warning for the failure, no refusal line
		QVERIFY2(counter.cacheWarnings == 1, qPrintable(counter.texts.join(" | ")));
		QCOMPARE(RefusalLines(counter), 0);
	}
} // namespace

void TestMeshCachedDraw::indexBuildFailureReleasesFamily()
{
	CheckBuildFailureReleasesFamily(FailingBuild::Index);
}

void TestMeshCachedDraw::vertexBuildFailureReleasesFamily()
{
	CheckBuildFailureReleasesFamily(FailingBuild::Vertex);
}

void TestMeshCachedDraw::repeatedUnmapFailureReleasesFamilyWarnsOnce()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	// SF: the scalar field colors are written through a mapped buffer
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::SF));
	grid.mesh->setName(QString());

	const QImage ref = RenderInView(h, *grid.mesh, false);
	QVERIFY(!ref.isNull());

	WarningCounter counter;
	ccLog::RegisterInstance(&counter);

	// the driver loses the content of a buffer on two frames in a row
	const std::uint64_t inUse0 = Budget().inUse();
	for (int frame = 0; frame < 2; ++frame)
	{
		ccGLProcessMemoryResidency().beginFrame();
		ccGLBufferTestHooks::failNextUnmap = true;
		const QImage image                 = RenderInView(h, *grid.mesh, true);
		QVERIFY(!ccGLBufferTestHooks::failNextUnmap); // the failure was used
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
		QVERIFY(image == ref);
		// all or none: the object holds no byte after the failed build
		QCOMPARE(ccGLProcessMemoryResidency().bytesOf(grid.mesh->glResidencyKey()), std::uint64_t(0));
		QCOMPARE(Budget().inUse(), inUse0);
	}
	// the release after a failed build keeps the memory of the warning: one warning, not one per frame
	QVERIFY2(counter.cacheWarnings == 1, qPrintable(counter.texts.join(" | ")));
}

void TestMeshCachedDraw::placementWinsWhateverDrawOrder_data()
{
	QTest::addColumn<bool>("meshAbove");
	QTest::addColumn<bool>("meshFirst");
	QTest::newRow("mesh above, mesh drawn first") << true << true;
	QTest::newRow("mesh above, cloud drawn first") << true << false;
	QTest::newRow("cloud above, mesh drawn first") << false << true;
	QTest::newRow("cloud above, cloud drawn first") << false << false;
}

void TestMeshCachedDraw::placementWinsWhateverDrawOrder()
{
	QFETCH(bool, meshAbove);
	QFETCH(bool, meshFirst);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	MeshAndCloud o;
	QVERIFY(o.create(h));
	if (meshAbove)
	{
		ccGLSetRankOrder({o.grid.mesh.get(), o.cloud.get()}, ccGLProcessMemoryResidency());
	}
	else
	{
		ccGLSetRankOrder({o.cloud.get(), o.grid.mesh.get()}, ccGLProcessMemoryResidency());
	}
	const std::uint64_t inUse0 = Budget().inUse();
	Budget().setLimit(inUse0 + o.meshBytes() + MeshAndCloud::CloudBytes() - 1); // each fits alone, not both

	constexpr int         FrameCount  = 6;
	constexpr int         SettleFrame = 3; // from this frame on nothing changes
	std::vector<unsigned> meshCounts;
	unsigned              cloudCount = 0;
	for (int frame = 1; frame <= FrameCount; ++frame)
	{
		ccGLProcessMemoryResidency().beginFrame();
		if (meshFirst)
		{
			QVERIFY(o.drawMesh(h));
			QVERIFY(o.drawCloud(h));
		}
		else
		{
			QVERIFY(o.drawCloud(h));
			QVERIFY(o.drawMesh(h));
		}
		// the end of the paint
		ccGLProcessMemoryResidency().releaseRequested();
		QVERIFY(Budget().inUse() <= Budget().limit());

		if (frame >= SettleFrame)
		{
			// the object placed higher is resident, the other is not
			QCOMPARE(o.grid.mesh->lastDrawPath(), meshAbove ? DrawPath::Cached : DrawPath::PerFrameShader);
			QCOMPARE(o.cloud->lastDrawPath(), meshAbove ? ccPointCloud::DrawPath::Old : ccPointCloud::DrawPath::Cached);
			QCOMPARE(MeshCacheBytes(*o.grid.mesh), meshAbove ? o.meshBytes() : std::uint64_t(0));
			QCOMPARE(static_cast<std::uint64_t>(o.cloud->glCache().byteCount()), meshAbove ? std::uint64_t(0) : MeshAndCloud::CloudBytes());
			// stable: no build in any frame after the settle
			const std::vector<unsigned> counts = RebuildCounts(*o.grid.mesh);
			const unsigned              cloudBuilds = o.cloud->glCache().rebuildCount(ccCloudBufferKind::Position);
			if (frame > SettleFrame)
			{
				QCOMPARE(counts, meshCounts);
				QCOMPARE(cloudBuilds, cloudCount);
			}
			meshCounts = counts;
			cloudCount = cloudBuilds;
		}
	}
	h.context().display = nullptr;
}

//! #59: each small mesh holds its own GL buffers; the live count of the slots grows by the buffers of each plane, and falls back
void TestMeshCachedDraw::smallMeshesPinLiveBufferCount()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	h.context().drawingFlags = CC_DRAW_3D | CC_LIGHT_ENABLED;

	constexpr unsigned Planes = 16;
	// a lit plane draws its 2 triangles expanded (per-triangle normals, glDrawArrays): a position buffer and a normal buffer,
	// no index buffer
	constexpr std::uint64_t BuffersPerPlane = 2;

	const std::uint64_t        before = ccGLBufferSlot::LiveBufferCount();
	std::unique_ptr<ccHObject> scene  = MakePlaneScene(Planes, false);
	QVERIFY(!RenderInView(h, *scene, true).isNull());
	QVERIFY(AllPlanesDrew(*scene, DrawPath::Cached));
	QCOMPARE(ccGLBufferSlot::LiveBufferCount() - before, Planes * BuffersPerPlane);

	// a second frame makes no buffer
	QVERIFY(!RenderInView(h, *scene, true).isNull());
	QCOMPARE(ccGLBufferSlot::LiveBufferCount() - before, Planes * BuffersPerPlane);

	// the planes free their buffers (the context is current: the GL buffers go at once)
	h.makeCurrent();
	scene.reset();
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), before);
}

//! #59 stage 6a: 64 small meshes that change program from one draw to the next: the cached picture equals the per-frame picture
//! in every pixel and channel (R1), and a second cached frame writes no uniform (each program holds the values of the first)
void TestMeshCachedDraw::manySmallMeshesCacheOnOffEqual()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	h.context().drawingFlags = CC_DRAW_3D | CC_LIGHT_ENABLED;

	std::unique_ptr<ccHObject> scene = MakePlaneScene(64, true);

	const QImage off = RenderInView(h, *scene, false);
	QVERIFY(!off.isNull());
	QVERIFY(AllPlanesDrew(*scene, DrawPath::PerFrameShader));
	// the reference has content: two blank images would also be equal
	QVERIFY(GLTestHarness::DrawnFraction(off) > 0.05);

	const QImage on = RenderInView(h, *scene, true);
	QVERIFY(!on.isNull());
	QVERIFY(AllPlanesDrew(*scene, DrawPath::Cached));
	QCOMPARE(DifferingPixels(on, off), 0);

	// a lit plane sets 6 uniforms at its bind (3 of the light, 3 of the normal LUT); an unlit plane with colours sets none
	constexpr std::uint64_t LitPlanes = 64 - 21; // every third plane is unlit
	const std::uint64_t     writes    = ccGLProgramUniforms::WriteCount();
	const std::uint64_t     skips     = ccGLProgramUniforms::SkipCount();
	const QImage            again     = RenderInView(h, *scene, true);
	QVERIFY(AllPlanesDrew(*scene, DrawPath::Cached));
	QCOMPARE(ccGLProgramUniforms::WriteCount(), writes);
	QCOMPARE(ccGLProgramUniforms::SkipCount() - skips, 6 * LitPlanes);
	QCOMPARE(DifferingPixels(again, off), 0);

	h.makeCurrent();
	scene.reset();
}


//! The table of a program writes a uniform only when the program does not hold the value; the program holds each value written.
//! Each program has its own table: a value written to one program is not taken as held by the other.
void TestMeshCachedDraw::programUniformsWriteOnlyChanges()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	h.makeCurrent();
	QOpenGLFunctions_2_1* gl = h.gl();

	// two programs that read an int, a float and a vec3 uniform
	const char* const vertexSrc =
	    "#version 120\n"
	    "void main() { gl_Position = ftransform(); }\n";
	const char* const fragmentSrc =
	    "#version 120\n"
	    "uniform int uFlag;\n"
	    "uniform float uScale;\n"
	    "uniform vec3 uTint;\n"
	    "void main() { gl_FragColor = vec4(uTint * uScale, float(uFlag)); }\n";
	QOpenGLShaderProgram progA;
	QOpenGLShaderProgram progB;
	for (QOpenGLShaderProgram* prog : {&progA, &progB})
	{
		QVERIFY(prog->addShaderFromSourceCode(QOpenGLShader::Vertex, vertexSrc));
		QVERIFY(prog->addShaderFromSourceCode(QOpenGLShader::Fragment, fragmentSrc));
		QVERIFY(prog->link());
	}
	const auto readInt = [gl](QOpenGLShaderProgram& prog)
	{
		GLint value = -1;
		gl->glGetUniformiv(prog.programId(), prog.uniformLocation("uFlag"), &value);
		return value;
	};
	const auto readFloats = [gl](QOpenGLShaderProgram& prog, const char* name)
	{
		std::vector<GLfloat> value(3, -1.0f);
		gl->glGetUniformfv(prog.programId(), prog.uniformLocation(name), value.data());
		return value;
	};

	{
		std::optional<ccGLProgramUniforms::Bound> a = ccGLProgramUniforms::Bind(gl, progA);
		QVERIFY(a);
		const std::uint64_t writes = ccGLProgramUniforms::WriteCount();
		a->setInt("uFlag", 1);
		a->setFloat("uScale", 0.5f);
		a->setVec3("uTint", 0.25f, 0.5f, 0.75f);
		QCOMPARE(ccGLProgramUniforms::WriteCount(), writes + 3);
		QCOMPARE(readInt(progA), 1);
		QCOMPARE(readFloats(progA, "uScale")[0], 0.5f);
		QCOMPARE(readFloats(progA, "uTint"), (std::vector<GLfloat>{0.25f, 0.5f, 0.75f}));
		progA.release();
	}

	{
		// the program keeps its values while it is not bound: the same values make no write
		std::optional<ccGLProgramUniforms::Bound> a = ccGLProgramUniforms::Bind(gl, progA);
		QVERIFY(a);
		const std::uint64_t writes = ccGLProgramUniforms::WriteCount();
		a->setInt("uFlag", 1);
		a->setFloat("uScale", 0.5f);
		a->setVec3("uTint", 0.25f, 0.5f, 0.75f);
		QCOMPARE(ccGLProgramUniforms::WriteCount(), writes);

		// a changed value (one component of the vec3) is written, and the program holds it
		a->setInt("uFlag", 0);
		a->setVec3("uTint", 0.25f, 0.5f, 1.0f);
		QCOMPARE(ccGLProgramUniforms::WriteCount(), writes + 2);
		QCOMPARE(readInt(progA), 0);
		QCOMPARE(readFloats(progA, "uTint"), (std::vector<GLfloat>{0.25f, 0.5f, 1.0f}));
		progA.release();
	}

	{
		// the other program has its own table: the value that program A holds is written to B
		std::optional<ccGLProgramUniforms::Bound> b = ccGLProgramUniforms::Bind(gl, progB);
		QVERIFY(b);
		const std::uint64_t writes = ccGLProgramUniforms::WriteCount();
		b->setInt("uFlag", 0);
		QCOMPARE(ccGLProgramUniforms::WriteCount(), writes + 1);
		QCOMPARE(readInt(progB), 0);
		progB.release();
	}
}

//! A program that does not bind gives no Bound: no write can be made, so no table records a value the program does not hold
void TestMeshCachedDraw::failedBindRecordsNoUniform()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	h.makeCurrent();

	// no shader: the link fails, so the bind fails
	QOpenGLShaderProgram empty;
	QVERIFY(!ccGLProgramUniforms::Bind(h.gl(), empty));
	QVERIFY(!ccGLProgramUniforms::Bind(nullptr, empty));
	h.gl()->glGetError(); // the failed bind may leave a GL error
}

namespace
{
	//! Light 1 of the GL state (the custom light of a 3D view): on with a red diffuse colour, or off.
	//! The harness never sets it, so the state stays from one render to the next.
	void SetLight1(GLTestHarness& h, bool on)
	{
		h.makeCurrent();
		QOpenGLFunctions_2_1* gl     = h.gl();
		const GLfloat         red[4] = {0.8f, 0.1f, 0.1f, 1.0f};
		gl->glLightfv(GL_LIGHT1, GL_DIFFUSE, red);
		if (on)
		{
			gl->glEnable(GL_LIGHT1);
		}
		else
		{
			gl->glDisable(GL_LIGHT1);
		}
	}

	//! The picture of 16 lit planes in a fresh context, cache off: fresh display programs, so each uniform is written at its first bind
	QImage FreshLitPlanesImage(bool light1)
	{
		GLTestHarness h;
		if (!h.create())
		{
			return {};
		}
		h.context().drawingFlags = CC_DRAW_3D | CC_LIGHT_ENABLED;
		SetLight1(h, light1);
		std::unique_ptr<ccHObject> scene = MakePlaneScene(16, false);
		const QImage               image = RenderInView(h, *scene, false);
		if (!AllPlanesDrew(*scene, DrawPath::PerFrameShader))
		{
			return {};
		}
		h.makeCurrent();
		scene.reset();
		return image;
	}
} // namespace

//! I-2 of the review: a light uniform of the same display program changes between frames (light 1 off, on, off), cache on.
//! Each picture equals the picture of a fresh context in the same state: a table that kept a stale value would differ.
void TestMeshCachedDraw::lightChangeBetweenFramesEqualsFreshRender()
{
	{
		GLTestHarness probe;
		if (!probe.create())
			CC_GL_SKIP();
	}

	const QImage freshOff = FreshLitPlanesImage(false);
	const QImage freshOn  = FreshLitPlanesImage(true);
	QVERIFY(!freshOff.isNull());
	QVERIFY(!freshOn.isNull());
	// light 1 changes the picture: a stale light uniform is visible
	QVERIFY(DifferingPixels(freshOff, freshOn) > 0);

	GLTestHarness h;
	QVERIFY(h.create());
	h.context().drawingFlags = CC_DRAW_3D | CC_LIGHT_ENABLED;
	std::unique_ptr<ccHObject> scene = MakePlaneScene(16, false);
	for (const bool light1 : {false, true, false})
	{
		SetLight1(h, light1);
		const QImage image = RenderInView(h, *scene, true);
		QVERIFY(!image.isNull());
		QVERIFY(AllPlanesDrew(*scene, DrawPath::Cached));
		QCOMPARE(DifferingPixels(image, light1 ? freshOn : freshOff), 0);
	}
	SetLight1(h, false);
	scene.reset();
}

namespace
{
	//! B-3 (#29): two equal grids in one view, A above B (ranks 1 and 5), in RGB (the indexed layout)
	/** Each paint opens and ends a residency frame as the window does (beginFrame, the draws, endFrame, releaseRequested).
	    The view rule holds for each grid (RenderWithViewRule): the grids are equal, so are their views.
	**/
	struct UnusedKindScene
	{
		static constexpr std::uintptr_t View = 1;

		MeshFixtures::Grid gridA;
		MeshFixtures::Grid gridB;
		QImage             ref; //!< the solid grid drawn from RAM (cache off)

		ccMesh& a()
		{
			return *gridA.mesh;
		}
		ccMesh& b()
		{
			return *gridB.mesh;
		}

		//! The grids and the reference (the caller checks QTest::currentTestFailed)
		void make(GLTestHarness& h)
		{
			QVERIFY(MeshFixtures::MakeGrid(TriangleCount, gridA));
			QVERIFY(MeshFixtures::MakeGrid(TriangleCount, gridB));
			QVERIFY(applyMode(a(), h.context(), Mode::RGB));
			QVERIFY(applyMode(b(), h.context(), Mode::RGB));
			a().setName(QString());
			b().setName(QString());
			a().setMetaData(QStringLiteral("gpuRank"), QVariant(1));
			b().setMetaData(QStringLiteral("gpuRank"), QVariant(5));
			QVERIFY(a().cacheLayout() == ccMeshBufferFill::Layout::Indexed);
			ref = RenderInView(h, b(), false);
			QVERIFY(!ref.isNull());
			QVERIFY(GLTestHarness::DrawnFraction(ref) > MinGridFraction);
		}

		//! One paint: A (as wire or as solid), then B when 'drawB'. \return the image of A
		QImage paint(GLTestHarness& h, bool wireA, bool drawB, QImage* imageB = nullptr)
		{
			ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
			residency.beginFrame(View);
			a().showWired(wireA);
			const QImage imageA = RenderInView(h, a(), true);
			if (drawB)
			{
				const QImage image = RenderInView(h, b(), true);
				if (imageB)
				{
					*imageB = image;
				}
			}
			residency.endFrame();
			residency.releaseRequested();
			return imageA;
		}

		//! The bytes of the wire kind of A
		std::uint64_t wireBytes()
		{
			return a().indexCache().slot(Kind::WireIndexed).byteCount();
		}
	};

	//! A leaves the wireframe; then B needs room that only the (unused) wire kind of A gives: A is above B, so no whole
	//! object can give way. The paint of B names the wire kind, and A gives it back at the end of the paint.
	/** \param aBytes the bytes of A before the trim  \param wire the bytes of its wire kind (both set on success) **/
	void TrimWireOfA(GLTestHarness& h, UnusedKindScene& scene, std::uint64_t& aBytes, std::uint64_t& wire, QImage& before)
	{
		const std::uint64_t inUse0 = Budget().inUse();
		QVERIFY(!scene.paint(h, true, false).isNull());
		QCOMPARE(scene.a().lastDrawPath(), DrawPath::Cached);
		before = scene.paint(h, false, false);
		QVERIFY(before == scene.ref);
		QCOMPARE(scene.a().lastDrawPath(), DrawPath::Cached);
		wire   = scene.wireBytes();
		aBytes = MeshCacheBytes(scene.a());
		QVERIFY(wire > 0);
		QCOMPARE(Budget().inUse(), inUse0 + aBytes);

		// B (the same grid, solid) holds aBytes - wire: room for it only with the wire kind of A
		const std::uint64_t bBytes = aBytes - wire;
		Budget().setLimit(inUse0 + aBytes + bBytes - wire / 2);
		const std::vector<unsigned> buildsA = RebuildCounts(scene.a());

		QImage imageB;
		QVERIFY(scene.paint(h, false, true, &imageB) == scene.ref);
		QVERIFY(imageB == scene.ref);
		QCOMPARE(scene.a().lastDrawPath(), DrawPath::Cached);
		QCOMPARE(scene.b().lastDrawPath(), DrawPath::PerFrameShader);
		// only the wire kind went: no eviction of A, and its drawn kinds stay
		QVERIFY(!EvictRequested(scene.a()));
		QCOMPARE(scene.wireBytes(), std::uint64_t(0));
		QCOMPARE(MeshCacheBytes(scene.a()), aBytes - wire);
		QVERIFY(scene.a().indexCache().slot(Kind::TrianglesIndexed).byteCount() > 0);
		QVERIFY(RebuildCounts(scene.a()) == buildsA);
	}
} // namespace

//! B-3: leave the wireframe; with room free the wire kind stays (no timer), and a return to the wireframe builds nothing
void TestMeshCachedDraw::leaveWireframeKindStaysWithRoom()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	UnusedKindScene scene;
	scene.make(h);
	if (QTest::currentTestFailed())
		return;

	QVERIFY(!scene.paint(h, true, false).isNull());
	QCOMPARE(scene.a().lastDrawPath(), DrawPath::Cached);
	const std::uint64_t wire = scene.wireBytes();
	QVERIFY(wire > 0);

	// from the second solid paint on, the wire kind is unused: it stays while the budget has room
	for (int paint = 0; paint < 3; ++paint)
	{
		QVERIFY(scene.paint(h, false, false) == scene.ref);
		QCOMPARE(scene.a().lastDrawPath(), DrawPath::Cached);
		QCOMPARE(scene.wireBytes(), wire);
	}
	QVERIFY(scene.a().indexCache().slot(Kind::TrianglesIndexed).byteCount() > 0);

	// back to the wireframe: nothing is built
	const unsigned wireBuilds = scene.a().indexCache().slot(Kind::WireIndexed).rebuildCount();
	QVERIFY(!scene.paint(h, true, false).isNull());
	QCOMPARE(scene.a().lastDrawPath(), DrawPath::Cached);
	QCOMPARE(scene.a().indexCache().slot(Kind::WireIndexed).rebuildCount(), wireBuilds);
}

//! B-3: the unused wire kind goes when another mesh needs the room, before any whole object; then that mesh builds
void TestMeshCachedDraw::wireKindGoesWhenOtherMeshNeedsRoom()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	UnusedKindScene scene;
	scene.make(h);
	if (QTest::currentTestFailed())
		return;

	std::uint64_t aBytes = 0;
	std::uint64_t wire   = 0;
	QImage        before;
	TrimWireOfA(h, scene, aBytes, wire, before);
	if (QTest::currentTestFailed())
		return;

	// the next paint: B builds in the room; A keeps its drawn kinds, with no build
	const std::vector<unsigned> buildsA = RebuildCounts(scene.a());
	QImage                      imageB;
	QVERIFY(scene.paint(h, false, true, &imageB) == scene.ref);
	QVERIFY(imageB == scene.ref);
	QCOMPARE(scene.a().lastDrawPath(), DrawPath::Cached);
	QCOMPARE(scene.b().lastDrawPath(), DrawPath::Cached);
	QCOMPARE(MeshCacheBytes(scene.b()), aBytes - wire);
	QCOMPARE(MeshCacheBytes(scene.a()), aBytes - wire);
	QVERIFY(RebuildCounts(scene.a()) == buildsA);
	QVERIFY(Budget().inUse() <= Budget().limit());
}

//! B-3, R1: the picture of a mesh after a trim of its unused kind equals the picture before, and the cached picture
//! after a release and a rebuild (T3)
void TestMeshCachedDraw::pictureAfterTrimEqualsBefore()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	UnusedKindScene scene;
	scene.make(h);
	if (QTest::currentTestFailed())
		return;

	std::uint64_t aBytes = 0;
	std::uint64_t wire   = 0;
	QImage        before;
	TrimWireOfA(h, scene, aBytes, wire, before);
	if (QTest::currentTestFailed())
		return;

	const QImage after = scene.paint(h, false, true);
	QCOMPARE(scene.a().lastDrawPath(), DrawPath::Cached);
	QCOMPARE(scene.wireBytes(), std::uint64_t(0));
	QCOMPARE(DifferingPixels(after, before), 0);
	QCOMPARE(DifferingPixels(after, scene.ref), 0);

	// the third draw: cached after a release and a rebuild (the room of the released buffers takes them back)
	scene.a().releaseGLCache();
	const QImage rebuilt = scene.paint(h, false, true);
	QCOMPARE(scene.a().lastDrawPath(), DrawPath::Cached);
	QCOMPARE(DifferingPixels(rebuilt, after), 0);
}

//! #209, #216 (owner decision B): a color, normal or SF table shorter than the vertices, where a triangle uses a vertex
//! with no entry, is dropped. The mesh draws as if that table were hidden, on both paths, with one warning per table.
/** The expectation is independent of the short table: the image of the same mesh with that table hidden.
    The cached path is never asked for the dropped kind: it stays Cached, and the cache warns nothing.
    No exception leaves the draw, and no table entry past the end is read (a read would throw for the colors and the
    normals, std::vector::at; it would assert in a debug build for all three).
**/
void TestMeshCachedDraw::shortTableUsedVertexDrawsAsHidden_data()
{
	QTest::addColumn<Mode>("mode");
	QTest::addColumn<bool>("cacheEnabled");
	QTest::addColumn<QString>("table");
	QTest::newRow("colors, cache off") << Mode::RGB << false << QString("colors");
	QTest::newRow("colors, cache on") << Mode::RGB << true << QString("colors");
	QTest::newRow("normals, cache off") << Mode::VertexNormals << false << QString("normals");
	QTest::newRow("normals, cache on") << Mode::VertexNormals << true << QString("normals");
	QTest::newRow("SF, cache off") << Mode::SF << false << QString("scalar field");
	QTest::newRow("SF, cache on") << Mode::SF << true << QString("scalar field");
}

void TestMeshCachedDraw::shortTableUsedVertexDrawsAsHidden()
{
	QFETCH(Mode, mode);
	QFETCH(bool, cacheEnabled);
	QFETCH(QString, table);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), mode));
	grid.mesh->setName(QString());

	auto show = [&](bool state)
	{
		switch (mode)
		{
		case Mode::RGB:
			grid.mesh->showColors(state);
			break;
		case Mode::VertexNormals:
			grid.mesh->showNormals(state);
			grid.mesh->showTriNorms(false); // showNormals also sets the per-triangle normals (as applyMode)
			break;
		default:
			grid.mesh->showSF(state);
			break;
		}
	};
	const DrawPath path = cacheEnabled ? DrawPath::Cached : DrawPath::PerFrameShader;

	// the reference: the same mesh with the table hidden
	const QImage full = Render(h, *grid.mesh, cacheEnabled);
	QCOMPARE(grid.mesh->lastDrawPath(), path);
	show(false);
	const QImage hidden = Render(h, *grid.mesh, cacheEnabled);
	QCOMPARE(grid.mesh->lastDrawPath(), path);
	show(true);
	QVERIFY(!full.isNull() && !hidden.isNull());
	QVERIFY(DifferingPixels(full, hidden) > 0); // positive control: the table is visible when it is full

	// the table loses the entry of the largest vertex that a triangle uses
	unsigned maxVertex = 0;
	QVERIFY(LargestUsedVertex(*grid.mesh, maxVertex));
	switch (mode)
	{
	case Mode::RGB:
		grid.cloud->rgbaColors()->resize(maxVertex);
		QCOMPARE(grid.cloud->rgbaColors()->size(), std::size_t(maxVertex));
		break;
	case Mode::VertexNormals:
		grid.cloud->normals()->resize(maxVertex);
		QCOMPARE(grid.cloud->normals()->size(), std::size_t(maxVertex));
		break;
	case Mode::SF:
		QVERIFY(grid.sf->resizeSafe(maxVertex));
		QCOMPARE(grid.sf->size(), std::size_t(maxVertex));
		break;
	default:
		QFAIL("no row for this mode");
	}

	WarningCounter counter;
	ccLog::RegisterInstance(&counter);

	for (int frame = 0; frame < 3; ++frame)
	{
		QImage image;
		try
		{
			image = Render(h, *grid.mesh, cacheEnabled);
		}
		catch (const std::exception& e)
		{
			QFAIL(qPrintable(QString("the draw threw: %1").arg(e.what())));
		}
		QCOMPARE(grid.mesh->lastDrawPath(), path);
		QCOMPARE(DifferingPixels(image, hidden), 0);
	}

	// one warning naming the table, for the three frames; none from the cache
	const QString texts = counter.texts.join(" | ");
	QVERIFY2(counter.texts.filter("is drawn without its " + table).size() == 1, qPrintable(texts));
	QVERIFY2(counter.texts.size() == 1, qPrintable(texts));
	QVERIFY2(counter.cacheWarnings == 0, qPrintable(texts));
}

QTEST_MAIN(TestMeshCachedDraw)
#include "TestMeshCachedDraw.moc"
