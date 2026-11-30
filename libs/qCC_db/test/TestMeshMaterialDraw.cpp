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

// Local
#include "CachedDrawTestHelpers.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"

// Qt
#include <QDir>
#include <QImage>
#include <QObject>
#include <QString>
#include <QTest>

// System
#include <memory>
#include <vector>

using namespace CachedDrawTestHelpers;

namespace
{
	//! Triangles of the grids of these tests
	constexpr unsigned TriangleCount = 4096;

	//! The draw path, as text (for the log lines)
	const char* PathName(ccGenericMesh::DrawPath path)
	{
		switch (path)
		{
		case ccGenericMesh::DrawPath::None:
			return "None";
		case ccGenericMesh::DrawPath::Cached:
			return "Cached";
		case ccGenericMesh::DrawPath::PerFrameShader:
			return "PerFrameShader";
		case ccGenericMesh::DrawPath::Fallback:
			return "Fallback";
		}
		return "?";
	}

	//! Prints the raw counts of one comparison (one line, the same form for every test)
	void LogDifference(const char* name, const PixelDifference& difference, ccGenericMesh::DrawPath shaderPath, ccGenericMesh::DrawPath glBeginPath)
	{
		qInfo("TestMeshMaterialDraw %s: differing=%d maxChannel=%d overOneStep=%d shaderPath=%s glBeginPath=%s",
		      name,
		      difference.differing,
		      difference.maxChannel,
		      difference.overOneStep,
		      PathName(shaderPath),
		      PathName(glBeginPath));
	}

	//! The glBegin picture of a mesh (CC_NO_SHADER, no cache), in the view rule
	QImage GlBeginPicture(GLTestHarness& h, ccMesh& mesh)
	{
		ccGenericMesh::SetGLCacheEnabled(false);
		h.context().drawingFlags |= CC_NO_SHADER;
		const QImage image = RenderWithViewRule(h, mesh);
		h.context().drawingFlags &= ~CC_NO_SHADER;
		return image;
	}

	//! Writes an image to '<CC_TEST_DUMP_DIR>/<name>.png' when the variable is set
	void DumpImage(const QImage& image, const QString& name)
	{
		const QString dir = qEnvironmentVariable("CC_TEST_DUMP_DIR");
		if (!dir.isEmpty())
		{
			image.save(QDir(dir).filePath(name + ".png"));
		}
	}

	//! Gives a grid two materials with no texture: the first half of the triangles, then the second half
	/** \return false when an allocation fails
	 **/
	bool SetPlainMaterialBlocks(MeshFixtures::Grid& grid)
	{
		ccMesh& mesh = *grid.mesh;

		auto materials = std::make_shared<ccMaterialSet>("TestMeshMaterialDraw.materials");
		for (unsigned m = 0; m < 2; ++m)
		{
			ccMaterial::Shared material(new ccMaterial(QString("TestMeshMaterialDraw.plain.%1").arg(m)));
			material->setDiffuse(m == 0 ? ccColor::Rgbaf(0.8f, 0.2f, 0.1f, 1.0f) : ccColor::Rgbaf(0.1f, 0.5f, 0.9f, 1.0f));
			if (materials->addMaterial(material) < 0)
			{
				return false;
			}
		}
		mesh.setMaterialSet(materials);
		if (!mesh.reservePerTriangleMtlIndexes())
		{
			return false;
		}
		for (unsigned t = 0; t < mesh.size(); ++t)
		{
			mesh.addTriangleMtlIndex(t < mesh.size() / 2 ? 0 : 1);
		}
		mesh.resetHasUniqueMaterial();
		return mesh.hasMaterials() && !mesh.hasUniqueMaterial();
	}
} // namespace

//! Pictures of textured and multi-material meshes, shader against glBegin, light off (#9)
class TestMeshMaterialDraw : public QObject
{
	Q_OBJECT

  private slots:
	void init();
	void cleanup();

	void measureDifferenceCountsRawSteps();
	void texturedOneMaterialShaderEqualsGlBegin();
	void twoMaterialsNoTextureShaderEqualsGlBegin();
};

void TestMeshMaterialDraw::init()
{
	ccGenericMesh::SetGLCacheEnabled(false);
}

void TestMeshMaterialDraw::cleanup()
{
	ccGenericMesh::SetGLCacheEnabled(false);
}

void TestMeshMaterialDraw::measureDifferenceCountsRawSteps()
{
	// positive control: the measure sees a difference of 1 step, and one of more
	const QImage a = GLTestHarness::BlankImage();
	QImage       b = a;

	const PixelDifference same = MeasureDifference(a, b);
	QCOMPARE(same.differing, 0);
	QCOMPARE(same.maxChannel, 0);
	QCOMPARE(same.overOneStep, 0);

	const QRgb base = a.pixel(3, 4);
	b.setPixel(3, 4, qRgba(qRed(base) ^ 1, qGreen(base), qBlue(base), qAlpha(base)));
	const PixelDifference oneStep = MeasureDifference(a, b);
	QCOMPARE(oneStep.differing, 1);
	QCOMPARE(oneStep.maxChannel, 1);
	QCOMPARE(oneStep.overOneStep, 0);
	QCOMPARE(DifferingPixels(a, b), 1);

	b.setPixel(5, 6, qRgba(qRed(base) ^ 8, qGreen(base), qBlue(base), qAlpha(base)));
	const PixelDifference twoPixels = MeasureDifference(a, b);
	QCOMPARE(twoPixels.differing, 2);
	QCOMPARE(twoPixels.maxChannel, 8);
	QCOMPARE(twoPixels.overOneStep, 1);

	// images of two sizes are never equal
	const PixelDifference sizes = MeasureDifference(a, QImage());
	QVERIFY(!sizes.sameSize);
	QVERIFY(sizes.differing > 0);
	QVERIFY(same.sameSize);
}

void TestMeshMaterialDraw::texturedOneMaterialShaderEqualsGlBegin()
{
	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeTexturedGrid(TriangleCount, 1, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture)); // materials shown, light off
	QVERIFY(grid.mesh->hasMaterials());
	QVERIFY(!(h.context().drawingFlags & CC_LIGHT_ENABLED));

	grid.mesh->setName("texturedOneMaterial.shader");
	const QImage shader     = ReleaseAndRedraw(h, *grid.mesh);
	const auto   shaderPath = grid.mesh->lastDrawPath();
	QVERIFY(!shader.isNull());
	QCOMPARE(shaderPath, ccGenericMesh::DrawPath::Cached); // a fall back to glBegin would pass the comparison without testing the cache

	grid.mesh->setName("texturedOneMaterial.glBegin");
	const QImage glBegin     = GlBeginPicture(h, *grid.mesh);
	const auto   glBeginPath = grid.mesh->lastDrawPath();
	QVERIFY(!glBegin.isNull());
	QCOMPARE(glBeginPath, ccGenericMesh::DrawPath::Fallback);

	// both pictures show the mesh
	QVERIFY(GLTestHarness::DrawnFraction(glBegin) > 0.1);
	QVERIFY(GLTestHarness::DrawnFraction(shader) > 0.1);

	const PixelDifference difference = MeasureDifference(shader, glBegin);
	QVERIFY(difference.sameSize);
	LogDifference("texturedOneMaterial", difference, shaderPath, glBeginPath);
	QCOMPARE(difference.differing, DifferingPixels(shader, glBegin));
	QCOMPARE(difference.differing, 0);
}

void TestMeshMaterialDraw::twoMaterialsNoTextureShaderEqualsGlBegin()
{
	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(SetPlainMaterialBlocks(grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture)); // has materials: only shows them, light off
	QVERIFY(!grid.mesh->getMaterialSet()->at(0)->hasTexture() && !grid.mesh->getMaterialSet()->at(1)->hasTexture()); // the texture coordinates of the grid stay, unused
	QVERIFY(!(h.context().drawingFlags & CC_LIGHT_ENABLED));

	// the glBegin picture of the 2-material mesh
	grid.mesh->setName("twoMaterialsNoTexture.glBegin");
	const QImage glBegin     = GlBeginPicture(h, *grid.mesh);
	const auto   glBeginPath = grid.mesh->lastDrawPath();
	QVERIFY(!glBegin.isNull());
	QCOMPARE(glBeginPath, ccGenericMesh::DrawPath::Fallback);
	QVERIFY(GLTestHarness::DrawnFraction(glBegin) > 0.1);
	grid.mesh->setName(QString());

	// the shader pictures: the triangles of each material as a single-material mesh, in the view of the whole mesh
	QImage       composite = GLTestHarness::BlankImage();
	const QImage blank     = GLTestHarness::BlankImage();
	for (int m = 0; m < 2; ++m)
	{
		std::vector<unsigned> local;
		for (unsigned t = 0; t < grid.mesh->size(); ++t)
		{
			if (grid.mesh->getTriangleMtlIndex(t) == m)
			{
				local.push_back(t);
			}
		}
		QVERIFY(!local.empty());

		const ccMaterial::CShared source = grid.mesh->getMaterialSet()->at(m);
		auto                     apply  = [&source](ccMesh& mesh)
		{
			auto materials = std::make_shared<ccMaterialSet>("TestMeshMaterialDraw.single");
			if (materials->addMaterial(ccMaterial::Shared(new ccMaterial(*source))) < 0)
			{
				return false;
			}
			mesh.setMaterialSet(materials);
			if (!mesh.reservePerTriangleMtlIndexes())
			{
				return false;
			}
			for (unsigned t = 0; t < mesh.size(); ++t)
			{
				mesh.addTriangleMtlIndex(0);
			}
			mesh.resetHasUniqueMaterial();
			mesh.showMaterials(true);
			return mesh.hasMaterials();
		};

		QString      why;
		const QImage part = ShaderImageOfDrawn(h, *grid.mesh, local, apply, why);
		QVERIFY2(!part.isNull(), qPrintable(why));

		// the later material draws over the earlier one, as a later triangle does in one draw
		for (int y = 0; y < part.height(); ++y)
		{
			for (int x = 0; x < part.width(); ++x)
			{
				if (part.pixel(x, y) != blank.pixel(x, y))
				{
					composite.setPixel(x, y, part.pixel(x, y));
				}
			}
		}
	}
	DumpImage(composite, "twoMaterialsNoTexture.shader");

	QVERIFY(GLTestHarness::DrawnFraction(composite) > 0.1);
	const PixelDifference difference = MeasureDifference(composite, glBegin);
	QVERIFY(difference.sameSize);
	LogDifference("twoMaterialsNoTexture", difference, ccGenericMesh::DrawPath::PerFrameShader, glBeginPath);
	QCOMPARE(difference.differing, DifferingPixels(composite, glBegin));
	QCOMPARE(difference.differing, 0);
}

QTEST_MAIN(TestMeshMaterialDraw)
#include "TestMeshMaterialDraw.moc"
