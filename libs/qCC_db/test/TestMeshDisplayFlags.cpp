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
#include <ccGLDrawContext.h>
#include <ccGenericMesh.h>
#include <ccMaterial.h>
#include <ccMaterialSet.h>
#include <ccMesh.h>
#include <ccMeshBufferFill.h>
#include <ccPointCloud.h>
#include <ccScalarField.h>

// Local
#include "GLTestHarness.h"
#include "MeshFixtures.h"

// Qt
#include <QObject>
#include <QTest>

// System
#include <cmath>
#include <type_traits>
#include <utility>

namespace
{
	//! Size of the test mesh (above the LOD limit of the tests)
	constexpr unsigned TriangleCount = 1000;
	//! LOD limit of the tests
	constexpr unsigned MinLODTriangleCount = 16;

	//! Reasons for the glBegin path
	enum class Reason
	{
		VisibilityTable,
		TwoMaterials,
		HiddenSFValues,
		NoShader
	};

	//! Whether two evaluations are equal, member by member
	bool SameFlags(const ccGenericMesh::DisplayFlags& a, const ccGenericMesh::DisplayFlags& b)
	{
		return a.glParams.showSF == b.glParams.showSF
		       && a.glParams.showColors == b.glParams.showColors
		       && a.glParams.showNorms == b.glParams.showNorms
		       && a.lodEnabled == b.lodEnabled
		       && a.decimStep == b.decimStep
		       && a.showWired == b.showWired
		       && a.filterHiddenVertices == b.filterHiddenVertices
		       && a.applyMaterials == b.applyMaterials
		       && a.uniqueMaterial == b.uniqueMaterial
		       && a.showTextures() == b.showTextures()
		       && a.showTriNormals() == b.showTriNormals()
		       && a.lightIsEnabled == b.lightIsEnabled
		       && a.showOverridenColor == b.showOverridenColor
		       && a.entityPickingMode == b.entityPickingMode
		       && a.sfMayHaveHiddenValues == b.sfMayHaveHiddenValues
		       && a.displayedSF == b.displayedSF
		       && a.colorScale == b.colorScale
		       && a.filterHiddenSF == b.filterHiddenSF
		       && a.cacheRefused == b.cacheRefused
		       && a.useVBOsOff == b.useVBOsOff
		       && a.droppedShortTables == b.droppedShortTables
		       && a.fallBackDisplay() == b.fallBackDisplay();
	}

	//! Whether a caller can write the 'showTextures' value of the flags
	template <class T, class = void>
	struct CanWriteShowTextures : std::false_type
	{
	};
	template <class T>
	struct CanWriteShowTextures<T, std::void_t<decltype(std::declval<T&>().showTextures = true)>> : std::true_type
	{
	};

	//! Whether a caller can write the 'showTriNormals' value of the flags
	template <class T, class = void>
	struct CanWriteShowTriNormals : std::false_type
	{
	};
	template <class T>
	struct CanWriteShowTriNormals<T, std::void_t<decltype(std::declval<T&>().showTriNormals = true)>> : std::true_type
	{
	};

	//! Whether a caller can write the 'lodEnabled' value of the flags (the control of the two checks above)
	template <class T, class = void>
	struct CanWriteLodEnabled : std::false_type
	{
	};
	template <class T>
	struct CanWriteLodEnabled<T, std::void_t<decltype(std::declval<T&>().lodEnabled = true)>> : std::true_type
	{
	};
} // namespace

Q_DECLARE_METATYPE(Reason)

//! The display-flag evaluation of a mesh (no GL context)
class TestMeshDisplayFlags : public QObject
{
	Q_OBJECT

  private slots:
	void lodWantedFollowsTheContext();
	void lodOffKeepsWireAndTexture();
	void plainModesGiveNoFallback_data();
	void plainModesGiveNoFallback();
	void fallbackReasons_data();
	void fallbackReasons();
	void severalMaterialsKeepTheCache();
	void useVBOsOffClosesTheCacheOnly();
	void pickingTurnsOffColorsNormalsAndLight();
	void pickingKeepsSFWithHiddenValues();
	void hiddenSFSetsFilterOnly();
	void hiddenSFInPickingSetsFilter();
	void greySFSetsNoFilter();
	void hiddenSFWithHiddenVerticesFiltersBoth();
	void visibilityTableSetsFilterOnly();
	void shortVisibilityTableSetsNoFilter();
	void lightAndNormalsGoTogether();
	void colorOverrideClearsShowColors();
	void shortTableDropRules();
	void evaluationIsRepeatable_data();
	void evaluationIsRepeatable();
	void perTriangleFlagsAreNotStored();
	void perTriangleFlagsNeedTheExpandedLayout();
	void layoutOfTheFlagsIsTheLayoutOfTheMesh_data();
	void layoutOfTheFlagsIsTheLayoutOfTheMesh();
	void flagsKeepTheirLayoutWhenTheMeshChanges();
};

void TestMeshDisplayFlags::lodWantedFollowsTheContext()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));

	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	ctx.minLODTriangleCount = MinLODTriangleCount;
	QVERIFY(ctx.decimateMeshOnMove);

	// still camera
	QVERIFY(!grid.mesh->lodWanted(ctx));

	// camera in motion
	ctx.drawingFlags |= CC_LOD_ACTIVATED;
	QVERIFY(grid.mesh->lodWanted(ctx));

	// the option is off
	ctx.decimateMeshOnMove = false;
	QVERIFY(!grid.mesh->lodWanted(ctx));
	ctx.decimateMeshOnMove = true;

	// the mesh is not above the limit
	ctx.minLODTriangleCount = TriangleCount;
	QVERIFY(!grid.mesh->lodWanted(ctx));
	ctx.minLODTriangleCount = TriangleCount - 1;
	QVERIFY(grid.mesh->lodWanted(ctx));
}

void TestMeshDisplayFlags::lodOffKeepsWireAndTexture()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));

	// textured, wired mesh, camera in motion
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::Texture));
	grid.mesh->showWired(true);
	ctx.drawingFlags |= CC_LOD_ACTIVATED;
	ctx.minLODTriangleCount = MinLODTriangleCount;
	QVERIFY(grid.mesh->hasTextures());
	QVERIFY(grid.mesh->lodWanted(ctx));

	// the input decides, not the context
	const auto a = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(!a.lodEnabled);
	QVERIFY(a.showWired);
	QVERIFY(a.showTextures());
	QVERIFY(a.applyMaterials);
	QVERIFY(a.uniqueMaterial);
	QCOMPARE(a.decimStep, 1u);
	QVERIFY(!a.fallBackDisplay());

	const auto b = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, true);
	QVERIFY(b.lodEnabled);
	QVERIFY(!b.showWired);
	QVERIFY(!b.showTextures());
	QVERIFY(b.applyMaterials);
	QVERIFY(b.decimStep > 1u);
	QCOMPARE(b.decimStep, static_cast<unsigned>(std::ceil(TriangleCount * 3.0 / MinLODTriangleCount)));
}

void TestMeshDisplayFlags::plainModesGiveNoFallback_data()
{
	addModeRows();
}

void TestMeshDisplayFlags::plainModesGiveNoFallback()
{
	QFETCH(Mode, mode);

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, mode));

	const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, grid.mesh->lodWanted(ctx));

	QVERIFY(!flags.fallBackDisplay());
	QVERIFY(!flags.cacheRefused);
	QVERIFY(!flags.filterHiddenSF);
	QVERIFY(!flags.lodEnabled);
	QCOMPARE(flags.decimStep, 1u);
	QVERIFY(!flags.filterHiddenVertices);
	QCOMPARE(flags.showWired, mode == Mode::Wire);
	QCOMPARE(flags.showTextures(), mode == Mode::Texture);
	QCOMPARE(flags.applyMaterials, mode == Mode::Texture);
	QCOMPARE(flags.uniqueMaterial, mode == Mode::Texture);
	QCOMPARE(flags.entityPickingMode, mode == Mode::Picking);
	QCOMPARE(flags.showOverridenColor, mode == Mode::ColorOverride);
	QCOMPARE(flags.glParams.showSF, mode == Mode::SF);
	QCOMPARE(flags.displayedSF.get() != nullptr, mode == Mode::SF);
	QCOMPARE(flags.colorScale.get() != nullptr, mode == Mode::SF);
	QVERIFY(!flags.sfMayHaveHiddenValues);

	const bool withNormals = (mode == Mode::VertexNormals || mode == Mode::TriNormals);
	QCOMPARE(flags.glParams.showNorms, withNormals);
	QCOMPARE(flags.lightIsEnabled, withNormals);
	QCOMPARE(flags.showTriNormals(), mode == Mode::TriNormals);

	const bool withColors = (mode == Mode::RGB || mode == Mode::Wire || mode == Mode::Stipple || mode == Mode::ClipPlane || mode == Mode::GLTransform);
	QCOMPARE(flags.glParams.showColors, withColors);
}

void TestMeshDisplayFlags::fallbackReasons_data()
{
	QTest::addColumn<Reason>("reason");
	QTest::newRow("visibility table") << Reason::VisibilityTable;
	QTest::newRow("two materials shown") << Reason::TwoMaterials;
	QTest::newRow("SF with hidden values") << Reason::HiddenSFValues;
	QTest::newRow("CC_NO_SHADER") << Reason::NoShader;
}

void TestMeshDisplayFlags::fallbackReasons()
{
	QFETCH(Reason, reason);

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;

	// the mode without the reason gives no fallback
	const Mode mode = (reason == Reason::TwoMaterials ? Mode::Texture : reason == Reason::HiddenSFValues ? Mode::SF
	                                                                                                     : Mode::RGB);
	QVERIFY(applyMode(*grid.mesh, ctx, mode));
	QVERIFY(!grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false).fallBackDisplay());

	switch (reason)
	{
	case Reason::VisibilityTable:
		QVERIFY(grid.cloud->resetVisibilityArray());
		QVERIFY(std::as_const(*grid.cloud).getTheVisibilityArray().size() >= grid.cloud->size());
		break;

	case Reason::TwoMaterials:
	{
		ccMaterialSet::Shared materials = grid.mesh->getMaterialSet();
		QVERIFY(materials);
		QCOMPARE(materials->size(), size_t(1));
		materials->addMaterial(ccMaterial::Shared(new ccMaterial("TestMeshDisplayFlags.second")));
		QCOMPARE(materials->size(), size_t(2));
		grid.mesh->setTriangleMtlIndex(TriangleCount / 2, 1);
		grid.mesh->resetHasUniqueMaterial();
		QVERIFY(!grid.mesh->hasUniqueMaterial());
		break;
	}

	case Reason::HiddenSFValues:
		QVERIFY(!grid.sf->mayHaveHiddenValues());
		grid.sf->showNaNValuesInGrey(false);
		QVERIFY(grid.sf->mayHaveHiddenValues());
		break;

	case Reason::NoShader:
		ctx.drawingFlags |= CC_NO_SHADER;
		break;
	}

	const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);

	QVERIFY(flags.fallBackDisplay());
	// the filters (hidden SF values, hidden vertices) and several materials leave the cache open: its kept kinds hide the
	// same triangles, and its run table changes the material at each run (#9)
	QCOMPARE(flags.filterHiddenSF, reason == Reason::HiddenSFValues);
	QCOMPARE(flags.cacheRefused, reason == Reason::NoShader);
	QVERIFY(!flags.useVBOsOff);
	QCOMPARE(flags.cacheClosed(), reason == Reason::NoShader);
	QCOMPARE(flags.filterHiddenVertices, reason == Reason::VisibilityTable);
	QCOMPARE(flags.sfMayHaveHiddenValues, reason == Reason::HiddenSFValues);
	if (reason == Reason::TwoMaterials)
	{
		QVERIFY(flags.applyMaterials);
		QVERIFY(flags.showTextures());
		QVERIFY(!flags.uniqueMaterial);
	}
}

//! "Use VBOs" off (#206, owner ruling of 2026-12-01 "Try level 2 first"): the mesh leaves its GPU cache, for a reason of its own;
//! it keeps the per-frame shader path (no fallback to glBegin)
void TestMeshDisplayFlags::useVBOsOffClosesTheCacheOnly()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));

	// positive control: "Use VBOs" on (the default) leaves the cache open
	QVERIFY(ctx.useVBOs);
	const auto on = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(!on.useVBOsOff);
	QVERIFY(!on.cacheClosed());
	QVERIFY(!on.fallBackDisplay());

	ctx.useVBOs      = false;
	const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(flags.useVBOsOff);
	QVERIFY(flags.cacheClosed());
	QVERIFY(!flags.cacheRefused);
	QVERIFY(!flags.fallBackDisplay());
}

//! Several materials shown no longer refuse the cache (#9); a draw from RAM still takes the glBegin path
void TestMeshDisplayFlags::severalMaterialsKeepTheCache()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(MeshFixtures::SetMaterialBlocks(grid, 4, false));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::Texture)); // keeps the 4 materials of the grid
	QVERIFY(!grid.mesh->hasUniqueMaterial());

	const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(flags.applyMaterials);
	QVERIFY(flags.showTextures());
	QVERIFY(!flags.uniqueMaterial);
	QVERIFY(!flags.cacheRefused);
	// the per-frame shader path draws one material: a draw from RAM keeps the glBegin path
	QVERIFY(flags.fallBackDisplay());

	// positive control: the materials hidden, nothing asks for glBegin
	grid.mesh->showMaterials(false);
	const auto hidden = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(!hidden.applyMaterials);
	QVERIFY(!hidden.fallBackDisplay());
}

void TestMeshDisplayFlags::pickingTurnsOffColorsNormalsAndLight()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;

	// a mesh with colors, normals, light, a texture and a forced sun light
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::Texture));
	grid.mesh->showColors(true);
	grid.mesh->showNormals(true);
	grid.mesh->forceSunLightOn(true);
	ctx.drawingFlags |= CC_LIGHT_ENABLED;

	// precondition: all of them are on without picking
	const auto shown = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(!shown.entityPickingMode);
	QVERIFY(shown.glParams.showColors);
	QVERIFY(shown.glParams.showNorms);
	QVERIFY(shown.showTriNormals());
	QVERIFY(shown.lightIsEnabled);
	QVERIFY(shown.applyMaterials);
	QVERIFY(shown.uniqueMaterial);
	QVERIFY(shown.showTextures());

	ctx.drawingFlags |= CC_ENTITY_PICKING;
	const auto picked = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);

	QVERIFY(picked.entityPickingMode);
	QVERIFY(!picked.glParams.showColors);
	QVERIFY(!picked.glParams.showNorms);
	QVERIFY(!picked.glParams.showSF);
	QVERIFY(!picked.showTriNormals());
	QVERIFY(!picked.lightIsEnabled);
	QVERIFY(!picked.applyMaterials);
	QVERIFY(!picked.uniqueMaterial);
	QVERIFY(!picked.showTextures());
	QVERIFY(!picked.showOverridenColor);
	QVERIFY(!picked.fallBackDisplay());

	// a color override changes nothing in picking mode
	grid.mesh->setTempColor(ccColor::Rgba(255, 128, 0, 255), true);
	QVERIFY(grid.mesh->isColorOverridden());
	const auto pickedOverride = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(!pickedOverride.glParams.showColors);
	QVERIFY(!pickedOverride.showOverridenColor);

	// the evaluation registers no entity
	QCOMPARE(ctx.entityPicking.getLastID(), 0u);
}

void TestMeshDisplayFlags::pickingKeepsSFWithHiddenValues()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::SF));
	ctx.drawingFlags |= CC_ENTITY_PICKING;

	// no hidden value: the SF is off
	QVERIFY(!grid.sf->mayHaveHiddenValues());
	const auto plain = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(plain.entityPickingMode);
	QVERIFY(!plain.glParams.showSF);
	QVERIFY(!plain.fallBackDisplay());

	// hidden values: the SF stays, so the hidden triangles are not picked
	grid.sf->showNaNValuesInGrey(false);
	QVERIFY(grid.sf->mayHaveHiddenValues());
	const auto hidden = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(hidden.entityPickingMode);
	QVERIFY(hidden.glParams.showSF);
	QVERIFY(hidden.sfMayHaveHiddenValues);
	QVERIFY(hidden.displayedSF);
	QVERIFY(hidden.fallBackDisplay());
}

//! Makes the displayed SF of the grid hide its lowest values (display start above min)
static bool HideLowSFValues(MeshFixtures::Grid& grid)
{
	grid.sf->showNaNValuesInGrey(false);
	const auto& range = grid.sf->displayRange();
	grid.sf->setMinDisplayed(range.min() + (range.max() - range.min()) / 2);
	return grid.sf->displayRange().start() > grid.sf->displayRange().min() && grid.sf->mayHaveHiddenValues();
}

void TestMeshDisplayFlags::hiddenSFSetsFilterOnly()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::SF));

	// precondition: no hidden value, no filter
	const auto plain = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(!plain.filterHiddenSF);
	QVERIFY(!plain.cacheRefused);
	QVERIFY(!plain.fallBackDisplay());

	QVERIFY(HideLowSFValues(grid));
	const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(flags.glParams.showSF);
	QVERIFY(flags.sfMayHaveHiddenValues);
	QVERIFY(flags.filterHiddenSF);
	QVERIFY(!flags.cacheRefused);
	QVERIFY(flags.fallBackDisplay());
}

void TestMeshDisplayFlags::hiddenSFInPickingSetsFilter()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::SF));
	ctx.drawingFlags |= CC_ENTITY_PICKING;
	QVERIFY(HideLowSFValues(grid));

	const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(flags.entityPickingMode);
	QVERIFY(flags.glParams.showSF);
	QVERIFY(flags.filterHiddenSF);
	QVERIFY(!flags.cacheRefused);
	QVERIFY(flags.fallBackDisplay());
}

void TestMeshDisplayFlags::greySFSetsNoFilter()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::SF));
	QVERIFY(HideLowSFValues(grid));

	// the same range, with the hidden values in grey
	grid.sf->showNaNValuesInGrey(true);
	QVERIFY(!grid.sf->mayHaveHiddenValues());
	const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(flags.glParams.showSF);
	QVERIFY(!flags.filterHiddenSF);
	QVERIFY(!flags.cacheRefused);
	QVERIFY(!flags.fallBackDisplay());
}

//! Both filters at once: the cache stays open (one kept list serves both, #7); a draw from RAM still uses glBegin
void TestMeshDisplayFlags::hiddenSFWithHiddenVerticesFiltersBoth()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::SF));
	QVERIFY(HideLowSFValues(grid));
	QVERIFY(grid.cloud->resetVisibilityArray());

	const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(flags.filterHiddenVertices);
	QVERIFY(flags.filterHiddenSF);
	QVERIFY(!flags.cacheRefused);
	QVERIFY(flags.fallBackDisplay());
}

//! A visibility table sets the vertex filter only: it does not refuse the cache (#7); a draw from RAM still uses glBegin
void TestMeshDisplayFlags::visibilityTableSetsFilterOnly()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));

	// positive control: no table, no filter
	const auto plain = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(!plain.filterHiddenVertices);
	QVERIFY(!plain.fallBackDisplay());

	QVERIFY(MeshFixtures::HideVertices(grid, 0.3));
	const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(flags.filterHiddenVertices);
	QVERIFY(!flags.filterHiddenSF);
	QVERIFY(!flags.cacheRefused);
	QVERIFY(flags.fallBackDisplay());
}

//! A table shorter than the cloud (points added after it) hides nothing: no filter, a full draw (Review Focus 1)
void TestMeshDisplayFlags::shortVisibilityTableSetsNoFilter()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	QVERIFY(MeshFixtures::HideVertices(grid, 0.3));
	QVERIFY(grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false).filterHiddenVertices); // positive control

	QVERIFY(grid.cloud->reserve(grid.cloud->size() + 1));
	grid.cloud->addPoint(CCVector3(0, 0, 0));
	QVERIFY(std::as_const(*grid.cloud).getTheVisibilityArray().size() < grid.cloud->size());

	const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(!flags.filterHiddenVertices);
	QVERIFY(!flags.cacheRefused);
	QVERIFY(!flags.fallBackDisplay());
}

void TestMeshDisplayFlags::lightAndNormalsGoTogether()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;

	// normals shown, no light: no normals
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::VertexNormals));
	ctx.drawingFlags &= ~CC_LIGHT_ENABLED;
	const auto noLight = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(!noLight.lightIsEnabled);
	QVERIFY(!noLight.glParams.showNorms);

	// the forced sun light is a light
	grid.mesh->forceSunLightOn(true);
	const auto sun = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(sun.lightIsEnabled);
	QVERIFY(sun.glParams.showNorms);
	QVERIFY(!sun.showTriNormals());
	grid.mesh->forceSunLightOn(false);

	// light, no normals shown: no light
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	ctx.drawingFlags |= CC_LIGHT_ENABLED;
	const auto noNormals = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(!noNormals.glParams.showNorms);
	QVERIFY(!noNormals.lightIsEnabled);
}

void TestMeshDisplayFlags::colorOverrideClearsShowColors()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;

	// precondition: without the override, the colors are shown
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	const auto rgb = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(rgb.glParams.showColors);
	QVERIFY(!rgb.showOverridenColor);

	QVERIFY(applyMode(*grid.mesh, ctx, Mode::ColorOverride));
	QVERIFY(grid.mesh->isColorOverridden());
	const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(!flags.glParams.showColors);
	QVERIFY(flags.showOverridenColor);
	QVERIFY(!flags.glParams.showSF);
	QVERIFY(!flags.fallBackDisplay());

	// the override also hides a shown SF
	grid.mesh->showSF(true);
	const auto withSF = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(!withSF.glParams.showSF);
	QVERIFY(!withSF.glParams.showColors);
	QVERIFY(withSF.showOverridenColor);
}

//! The drop of a short per-vertex table (#209, #216) gives the flags of the same mesh with that table hidden
void TestMeshDisplayFlags::shortTableDropRules()
{
	using Table = ccGenericMesh::ShortTable;
	CC_DRAW_CONTEXT ctx;

	// a short SF with the colors on: the colors are shown, as with the SF hidden
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, ctx, Mode::SF));
		grid.mesh->showColors(true);
		QVERIFY(grid.mesh->hasColors());
		const auto full = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
		QVERIFY(full.glParams.showSF && !full.glParams.showColors); // positive control
		QCOMPARE(full.droppedShortTables, 0u);

		QVERIFY(grid.sf->resizeSafe(grid.cloud->size() - 1));
		const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
		grid.mesh->showSF(false);
		const auto hidden = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
		QVERIFY(!flags.glParams.showSF && flags.glParams.showColors);
		QVERIFY(!flags.filterHiddenSF);
		QCOMPARE(flags.droppedShortTables, static_cast<unsigned>(Table::ScalarField));
		QCOMPARE(flags.glParams.showColors, hidden.glParams.showColors);
		QCOMPARE(flags.glParams.showNorms, hidden.glParams.showNorms);
	}

	// a short color table under a color override: no table is read, nothing is dropped
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, ctx, Mode::ColorOverride));
		grid.cloud->rgbaColors()->resize(grid.cloud->size() - 1);
		const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
		QVERIFY(flags.showOverridenColor);
		QCOMPARE(flags.droppedShortTables, 0u);
	}

	// short vertex normals: dropped when the vertex normals are shown, the light goes off as with no normals
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, ctx, Mode::VertexNormals));
		QVERIFY(grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false).glParams.showNorms); // positive control
		grid.cloud->normals()->resize(grid.cloud->size() - 1);
		const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
		QVERIFY(!flags.glParams.showNorms);
		QVERIFY(!flags.lightIsEnabled);
		QCOMPARE(flags.droppedShortTables, static_cast<unsigned>(Table::Normals));

		// the per-triangle normals do not read the vertex normals: nothing is dropped
		QVERIFY(applyMode(*grid.mesh, ctx, Mode::TriNormals));
		const auto tri = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
		QVERIFY(tri.showTriNormals() && tri.glParams.showNorms);
		QCOMPARE(tri.droppedShortTables, 0u);
	}
}

void TestMeshDisplayFlags::evaluationIsRepeatable_data()
{
	addModeRows();
}

void TestMeshDisplayFlags::evaluationIsRepeatable()
{
	QFETCH(Mode, mode);

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, mode));
	ctx.drawingFlags |= CC_LOD_ACTIVATED;
	ctx.minLODTriangleCount = MinLODTriangleCount;

	for (bool lod : {false, true})
	{
		const auto first  = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, lod);
		const auto second = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, lod);
		QCOMPARE(first.lodEnabled, lod);
		QVERIFY2(SameFlags(first, second), lod ? "LOD on" : "LOD off");
	}

	// the two inputs differ, so the comparison can see a difference
	QVERIFY(!SameFlags(grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false),
	                   grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, true)));

	// evaluation A after evaluation B gives evaluation A again
	const auto a1 = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, true);
	const auto a2 = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(SameFlags(a1, a2));

	// the evaluation registers no entity
	QCOMPARE(ctx.entityPicking.getLastID(), 0u);
}

void TestMeshDisplayFlags::perTriangleFlagsAreNotStored()
{
	// #213: the buffer layout and these two values come from one source, so no caller can set one of them alone
	QVERIFY(!CanWriteShowTextures<ccGenericMesh::DisplayFlags>::value);
	QVERIFY(!CanWriteShowTriNormals<ccGenericMesh::DisplayFlags>::value);
	// the check can see a value that a caller can write
	QVERIFY(CanWriteLodEnabled<ccGenericMesh::DisplayFlags>::value);
}

void TestMeshDisplayFlags::perTriangleFlagsNeedTheExpandedLayout()
{
	// every value of the four inputs: a per-triangle normal or a texture is shown only with the Expanded layout (#213)
	unsigned shownWithExpanded = 0;
	for (unsigned bits = 0; bits < 16; ++bits)
	{
		ccGenericMesh::DisplayFlags flags;
		flags.perTriangle.triNormals = (bits & 1u) != 0;
		flags.perTriangle.textures   = (bits & 2u) != 0;
		flags.lodEnabled             = (bits & 4u) != 0;
		flags.entityPickingMode      = (bits & 8u) != 0;

		const bool expanded = (flags.cacheLayout() == ccMeshBufferFill::Layout::Expanded);
		QCOMPARE(expanded, flags.perTriangle.triNormals || flags.perTriangle.textures);
		if (flags.showTriNormals() || flags.showTextures())
		{
			QVERIFY2(expanded, qPrintable(QString("inputs %1").arg(bits)));
			++shownWithExpanded;
		}
		// the rules of the two values
		QCOMPARE(flags.showTriNormals(), flags.perTriangle.triNormals && !flags.entityPickingMode);
		QCOMPARE(flags.showTextures(), flags.perTriangle.textures && !flags.lodEnabled && !flags.entityPickingMode);
	}
	// without picking: 3 of the 4 (triNormals, textures) pairs show a value with no LOD, and 2 with LOD (textures alone shows nothing)
	QCOMPARE(shownWithExpanded, 5u);
}

void TestMeshDisplayFlags::layoutOfTheFlagsIsTheLayoutOfTheMesh_data()
{
	QTest::addColumn<Mode>("mode");
	QTest::addColumn<bool>("expanded");

	QTest::newRow("RGB") << Mode::RGB << false;
	QTest::newRow("per-triangle normals") << Mode::TriNormals << true;
	QTest::newRow("texture") << Mode::Texture << true;
}

void TestMeshDisplayFlags::layoutOfTheFlagsIsTheLayoutOfTheMesh()
{
	QFETCH(Mode, mode);
	QFETCH(bool, expanded);

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, mode));
	ctx.minLODTriangleCount = MinLODTriangleCount;

	const ccMeshBufferFill::Layout expected = expanded ? ccMeshBufferFill::Layout::Expanded : ccMeshBufferFill::Layout::Indexed;
	QVERIFY(grid.mesh->cacheLayout() == expected);

	// the layout does not depend on the L.O.D. or on entity picking
	for (bool lod : {false, true})
	{
		for (bool picking : {false, true})
		{
			CC_DRAW_CONTEXT drawCtx = ctx;
			if (picking)
			{
				drawCtx.drawingFlags |= CC_ENTITY_PICKING;
			}
			const auto flags = grid.mesh->evaluateDisplayFlags(drawCtx, *grid.cloud, lod);
			QCOMPARE(flags.entityPickingMode, picking);
			QVERIFY(flags.cacheLayout() == expected);
			QVERIFY(!(flags.showTriNormals() || flags.showTextures()) || flags.cacheLayout() == ccMeshBufferFill::Layout::Expanded);
		}
	}
}

void TestMeshDisplayFlags::flagsKeepTheirLayoutWhenTheMeshChanges()
{
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT ctx;
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::TriNormals));

	const auto flags = grid.mesh->evaluateDisplayFlags(ctx, *grid.cloud, false);
	QVERIFY(flags.showTriNormals());
	QVERIFY(flags.cacheLayout() == ccMeshBufferFill::Layout::Expanded);

	// the mesh changes after the evaluation: its own layout follows (so the check below can see a change)
	grid.mesh->showTriNorms(false);
	QVERIFY(grid.mesh->cacheLayout() == ccMeshBufferFill::Layout::Indexed);

	// the flags of the draw still agree with themselves: before #213 the draw read the layout of the mesh a second time
	QVERIFY(flags.showTriNormals());
	QVERIFY(flags.cacheLayout() == ccMeshBufferFill::Layout::Expanded);
}

QTEST_MAIN(TestMeshDisplayFlags)
#include "TestMeshDisplayFlags.moc"
