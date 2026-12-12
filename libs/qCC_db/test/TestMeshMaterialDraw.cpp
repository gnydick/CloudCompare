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
#include <ccGLDrawStats.h>
#include <ccGLMemoryResidency.h>
#include <ccGenericMesh.h>
#include <ccLog.h>
#include <ccMaterial.h>
#include <ccMaterialDB.h>
#include <ccMaterialSet.h>
#include <ccMesh.h>
#include <ccMeshBufferFill.h>
#include <ccMeshGLCache.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "CloudFixtures.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"
#include "OneWayFlagTestAccess.h"
#include "StubDisplay.h"
#include "TestControl.h"

// Qt
#include <QDir>
#include <QImage>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>

// System
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <utility>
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
		ccGLCacheTestAccess::SetMeshCacheEnabled(false);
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

	//! The meshes of the multi-material picture tests (#9, Task 9)
	enum class MaterialRow
	{
		TwoPlain,         //!< 2 materials with no texture (the texture coordinates of the grid stay: texture ID 0)
		TwoTextures,      //!< 2 textured materials in 2 blocks
		MinusOne,         //!< 2 textured materials, and a block of triangles with the index -1
		TextureIdZero,    //!< a textured material, then a material with no texture (texture ID 0)
		PlainThenTexture, //!< TextureIdZero with the two blocks swapped: a textured run after a run that sets a diffuse colour
		Wire,             //!< TextureIdZero as a wire
		HiddenVertices,   //!< TextureIdZero with a quarter of the vertices hidden (the Kept sequence)
		HiddenSF,         //!< TextureIdZero with the SF shown and NaN values hidden (the Kept sequence)
	};

	//! Replaces the second material of a 2-material textured grid with a material with no texture
	bool SetPlainSecondMaterial(ccMesh& mesh)
	{
		const ccMaterialSet::Shared old = mesh.getMaterialSet();
		if (!old || old->size() != 2)
		{
			return false;
		}
		auto               materials = std::make_shared<ccMaterialSet>("TestMeshMaterialDraw.mixed");
		ccMaterial::Shared plain(new ccMaterial("TestMeshMaterialDraw.plainSecond"));
		plain->setDiffuse(ccColor::Rgbaf(0.1f, 0.5f, 0.9f, 1.0f));
		if (materials->addMaterial(old->at(0)) < 0 || materials->addMaterial(plain) < 0)
		{
			return false;
		}
		mesh.setMaterialSet(materials);
		return materials->at(0)->hasTexture() && !materials->at(1)->hasTexture();
	}

	//! Builds the mesh of a row, materials shown; 'light' also shows the vertex normals with the light on
	bool MakeRowGrid(MaterialRow row, CC_DRAW_CONTEXT& ctx, bool light, MeshFixtures::Grid& grid)
	{
		bool made = false;
		switch (row)
		{
		case MaterialRow::TwoPlain:
			made = MeshFixtures::MakeGrid(TriangleCount, grid) && SetPlainMaterialBlocks(grid);
			break;
		case MaterialRow::TwoTextures:
		case MaterialRow::MinusOne:
			made = MeshFixtures::MakeTexturedGrid(TriangleCount, 2, grid);
			break;
		case MaterialRow::TextureIdZero:
		case MaterialRow::PlainThenTexture:
		case MaterialRow::Wire:
		case MaterialRow::HiddenVertices:
		case MaterialRow::HiddenSF:
			made = MeshFixtures::MakeTexturedGrid(TriangleCount, 2, grid) && SetPlainSecondMaterial(*grid.mesh);
			break;
		}
		if (!made || !applyMode(*grid.mesh, ctx, Mode::Texture)) // keeps the materials of the grid
		{
			return false;
		}
		ccMesh& mesh = *grid.mesh;
		if (light)
		{
			mesh.showNormals(true);
			mesh.showTriNorms(false);
			ctx.drawingFlags |= CC_LIGHT_ENABLED;
		}
		switch (row)
		{
		case MaterialRow::MinusOne:
			// a block of 256 triangles in the first material's half
			for (unsigned t = TriangleCount / 4; t < TriangleCount / 4 + 256; ++t)
			{
				mesh.setTriangleMtlIndex(t, -1);
			}
			break;
		case MaterialRow::PlainThenTexture:
			for (unsigned t = 0; t < mesh.size(); ++t)
			{
				mesh.setTriangleMtlIndex(t, 1 - mesh.getTriangleMtlIndex(t));
			}
			break;
		case MaterialRow::Wire:
			mesh.showWired(true);
			break;
		case MaterialRow::HiddenVertices:
			if (!MeshFixtures::HideVertices(grid, 0.25))
			{
				return false;
			}
			break;
		case MaterialRow::HiddenSF:
			mesh.showSF(true);
			if (!MeshFixtures::HideSFValues(grid, MeshFixtures::SFHiding::NaN))
			{
				return false;
			}
			break;
		default:
			break;
		}
		mesh.setName(QString()); // no PNG file
		return mesh.hasMaterials() && !mesh.hasUniqueMaterial();
	}

	void AddMaterialRows()
	{
		QTest::addColumn<MaterialRow>("row");
		QTest::newRow("2 materials no texture") << MaterialRow::TwoPlain;
		QTest::newRow("2 textures") << MaterialRow::TwoTextures;
		QTest::newRow("a triangle with index -1") << MaterialRow::MinusOne;
		QTest::newRow("a material with texture ID 0") << MaterialRow::TextureIdZero;
		QTest::newRow("a texture after a plain material") << MaterialRow::PlainThenTexture;
		QTest::newRow("with wire") << MaterialRow::Wire;
		QTest::newRow("with hidden vertices") << MaterialRow::HiddenVertices;
		QTest::newRow("with hidden SF values") << MaterialRow::HiddenSF;
	}

	//! A single-material mesh on the same cloud: the given triangles of 'source', their texture coordinates, one material
	/** 'material' null: the triangles keep the index -1 (no material; the default material draws them).
	    The mesh gets the texture coordinates only for a material with a texture image. A run with no texture image
	    draws with no texture (the glBegin rule of a mesh with several materials). A one-material mesh with texture
	    coordinates and no texture image is another case: the upstream shader samples the texture 0 there, and draws
	    black (#158, oneMaterialDrawsTheUpstreamShaderLook). So it is not the reference of such a run.
	    \return null when an allocation fails
	**/
	std::unique_ptr<ccMesh> SingleMaterialMesh(ccGenericMesh& source, const std::vector<unsigned>& local, const ccMaterial::CShared& material)
	{
		std::unique_ptr<ccMesh> mesh = DrawnTrianglesMesh(source, local);
		if (!mesh)
		{
			return nullptr;
		}
		if (material && material->hasTexture() && source.hasPerTriangleTexCoordIndexes() && source.getTexCoordinatesTable())
		{
			mesh->setTexCoordinatesTable(source.getTexCoordinatesTable());
			if (!mesh->reservePerTriangleTexCoordIndexes())
			{
				return nullptr;
			}
			for (unsigned t : local)
			{
				int i1 = -1;
				int i2 = -1;
				int i3 = -1;
				source.getTriangleTexCoordinatesIndexes(t, i1, i2, i3);
				mesh->addTriangleTexCoordIndexes(i1, i2, i3);
			}
		}
		auto materials = std::make_shared<ccMaterialSet>("TestMeshMaterialDraw.single");
		if (materials->addMaterial(material ? material : ccMaterial::CShared(new ccMaterial("TestMeshMaterialDraw.none"))) < 0)
		{
			return nullptr;
		}
		mesh->setMaterialSet(materials);
		if (!mesh->reservePerTriangleMtlIndexes())
		{
			return nullptr;
		}
		for (std::size_t i = 0; i < local.size(); ++i)
		{
			mesh->addTriangleMtlIndex(material ? 0 : -1);
		}
		mesh->resetHasUniqueMaterial();
		mesh->showColors(source.colorsShown());
		mesh->showSF(source.sfShown());
		mesh->showNormals(source.normalsShown());
		mesh->showTriNorms(source.triNormsShown());
		mesh->showMaterials(true);
		mesh->showWired(source.isShownAsWire());
		return mesh;
	}

	//! The R2 colour reference of a multi-material mesh: each run's triangles as a single-material cached mesh, in sequence order
	/** The runs are found here with a plain loop over the drawn triangles (GlBeginTriangles), apart from the code of the caches.
	    A pixel that two runs draw keeps the first run's colour: the depth test (GL_LESS) of one draw keeps the first fragment
	    at an equal depth (the shared edges of a wire).
	    \param why the failure, when the result is null
	**/
	QImage RunsReference(GLTestHarness& h, ccMesh& mesh, QString& why)
	{
		ccPointCloud&                     cloud = *static_cast<ccPointCloud*>(mesh.getAssociatedCloud());
		const ccGenericMesh::DisplayFlags flags = mesh.evaluateDisplayFlags(h.context(), cloud, false);
		const ccMaterialSet::Shared       set   = mesh.getMaterialSet();
		const ccScalarField*              sf    = flags.filterHiddenSF ? flags.displayedSF.get() : nullptr;
		const auto*                       vis   = flags.filterHiddenVertices ? &std::as_const(cloud).getTheVisibilityArray() : nullptr;
		const std::vector<unsigned>       drawn = GlBeginTriangles(mesh, sf, vis);
		QImage                            composite = GLTestHarness::BlankImage();
		const QImage                      blank     = GLTestHarness::BlankImage();
		std::size_t                       begin     = 0;
		while (begin < drawn.size())
		{
			const int   index = mesh.getTriangleMtlIndex(drawn[begin]);
			std::size_t end   = begin + 1;
			while (end < drawn.size() && mesh.getTriangleMtlIndex(drawn[end]) == index)
			{
				++end;
			}
			const std::vector<unsigned> local(drawn.begin() + static_cast<std::ptrdiff_t>(begin), drawn.begin() + static_cast<std::ptrdiff_t>(end));
			const bool                  valid = (index >= 0 && set && static_cast<std::size_t>(index) < set->size());
			std::unique_ptr<ccMesh>     part  = SingleMaterialMesh(mesh, local, valid ? set->at(static_cast<std::size_t>(index)) : ccMaterial::CShared());
			if (!part)
			{
				why = QString("the single-material mesh cannot be made");
				return {};
			}
			QImage image;
			{
				FixedFrame frame(*part, mesh.getOwnBB());
				ccGLCacheTestAccess::SetMeshCacheEnabled(true);
				image = RenderWithViewRule(h, frame);
			}
			if (image.isNull() || part->lastDrawPath() != ccGenericMesh::DrawPath::Cached)
			{
				why = QString("the single-material mesh is not drawn on the cached path");
				return {};
			}
			for (int y = 0; y < image.height(); ++y)
			{
				for (int x = 0; x < image.width(); ++x)
				{
					if (image.pixel(x, y) != blank.pixel(x, y) && composite.pixel(x, y) == blank.pixel(x, y))
					{
						composite.setPixel(x, y, image.pixel(x, y));
					}
				}
			}
			begin = end;
		}
		return composite;
	}

	//! The cached picture of a mesh (cache on, no release first)
	QImage CachedPicture(GLTestHarness& h, ccMesh& mesh)
	{
		ccGLCacheTestAccess::SetMeshCacheEnabled(true);
		return RenderWithViewRule(h, mesh);
	}

	//! Gives every textured material of a grid this diffuse colour (a copy of each material: the set holds const materials)
	bool SetTexturedDiffuse(ccMesh& mesh, const ccColor::Rgbaf& diffuse)
	{
		const ccMaterialSet::Shared old = mesh.getMaterialSet();
		if (!old)
		{
			return false;
		}
		auto materials = std::make_shared<ccMaterialSet>("TestMeshMaterialDraw.diffuse");
		for (const ccMaterial::CShared& source : *old)
		{
			ccMaterial::Shared copy(new ccMaterial(*source));
			if (copy->hasTexture())
			{
				copy->setDiffuse(diffuse);
			}
			if (materials->addMaterial(copy) < 0)
			{
				return false;
			}
		}
		mesh.setMaterialSet(materials);
		return true;
	}

	//! The process budget
	ccGLMemoryBudget& Budget()
	{
		return ccGLProcessMemoryResidency().budget();
	}

	//! The texture database of the materials (one per process)
	ccMaterialDB& TextureDB()
	{
		return *ccMaterial::GetTextureDB();
	}

	//! Bytes that a material texture of w x h texels counts in the budget (B-4, #122): 4 per texel
	/** Written from the rule, not from the code under test. **/
	std::uint64_t TextureBytes(std::uint64_t width, std::uint64_t height)
	{
		return width * height * 4;
	}

	//! Restores the budget limit and the cloud cache switch when the test ends, also when a QVERIFY returns early
	struct BudgetScope
	{
		const std::uint64_t limit = ccGLProcessMemoryResidency().budget().limit();
		const bool          cloud = ccPointCloud::IsGLCacheEnabled();

		BudgetScope()                              = default;
		BudgetScope(const BudgetScope&)            = delete;
		BudgetScope& operator=(const BudgetScope&) = delete;

		~BudgetScope()
		{
			ccGLProcessMemoryResidency().budget().setLimit(limit);
			ccGLCacheTestAccess::SetCloudCacheEnabled(cloud);
		}
	};

	//! Bytes of a 4 x 4 texture of MeshFixtures::SetMaterialBlocks
	const std::uint64_t FixtureTextureBytes = TextureBytes(4, 4);

	//! The picture of a mesh with its cache off (glBegin or the per-frame shader): it makes the textures, and the mesh holds no GPU buffer
	QImage UncachedPicture(GLTestHarness& h, ccMesh& mesh)
	{
		ccGLCacheTestAccess::SetMeshCacheEnabled(false);
		return RenderWithViewRule(h, mesh);
	}

	//! Collects the texts of the texture budget log lines while it lives (it is the ccLog instance then)
	class TextureLog : public ccLog
	{
	  public:
		TextureLog()
		{
			ccLog::RegisterInstance(this);
		}
		~TextureLog() override
		{
			ccLog::RegisterInstance(nullptr);
		}
		void logMessage(const Message& message) override
		{
			if (message.text.contains(QStringLiteral("textures alone use")))
			{
				lines << message.text;
			}
		}
		QStringList lines;
	};

	//! Cloud size of the budget tests: above the LOD minimum of the context, as in TestCloudBudget
	constexpr unsigned CloudCount = 300000;

	//! Bytes that a cloud with its colors shown holds when resident: positions and RGBA colors
	std::uint64_t CloudResidentBytes(unsigned count)
	{
		return static_cast<std::uint64_t>(count) * (sizeof(CCVector3) + 4);
	}

	//! A cloud with its colors shown, in its own display (destroy it before the harness)
	struct BudgetCloud
	{
		StubDisplay                   display;
		std::unique_ptr<ccPointCloud> cloud;

		bool create(unsigned count)
		{
			cloud = CloudFixtures::MakeCloud(count);
			if (!cloud)
			{
				return false;
			}
			cloud->showColors(true);
			cloud->setDisplay(&display);
			return true;
		}

		//! One draw in the view rule, with the context of TestCloudBudget; the context of the caller is restored
		bool draw(GLTestHarness& h)
		{
			CC_DRAW_CONTEXT&      ctx   = h.context();
			const CC_DRAW_CONTEXT saved = ctx;
			ctx.display                 = &display; // an entity draws only in its own display
			ctx.drawingFlags            = CC_DRAW_3D;
			ctx.decimateCloudOnMove     = true;
			ctx.minLODPointCount        = 100000;
			ctx.currentLODLevel         = 0;
			ctx.stereoPassIndex         = 0;
			ctx.cameraMoving            = false;
			const bool drawn            = !RenderWithViewRule(h, *cloud).isNull();
			// the restore, field by field: a context has no assignment, because its LOD flags are one-way (#215).
			// The fields set above, then the fields that the draw of a cloud writes
			ctx.display               = saved.display;
			ctx.drawingFlags          = saved.drawingFlags;
			ctx.decimateCloudOnMove   = saved.decimateCloudOnMove;
			ctx.minLODPointCount      = saved.minLODPointCount;
			ctx.currentLODLevel       = saved.currentLODLevel;
			ctx.stereoPassIndex       = saved.stereoPassIndex;
			ctx.cameraMoving          = saved.cameraMoving;
			ctx.sfColorScaleToDisplay = saved.sfColorScaleToDisplay;
			ccOneWayFlagTestAccess::NewRound(ctx.moreLODPointsAvailable);
			ctx.moreLODPointsAvailable |= saved.moreLODPointsAvailable;
			ccOneWayFlagTestAccess::NewRound(ctx.higherLODLevelsAvailable);
			ctx.higherLODLevelsAvailable |= saved.higherLODLevelsAvailable;
			return drawn;
		}

		//! Whether the cloud holds GPU buffers (its whole-cloud cache, or its old VBOs)
		bool onGpu() const
		{
			return cloud->glCache().byteCount() > 0 || cloud->vboSize() > 0;
		}

		~BudgetCloud()
		{
			if (cloud)
			{
				cloud->setDisplay(nullptr);
			}
		}
	};

	//! Whether the residency asks a holder of the object to give back its bytes
	bool EvictRequested(std::uint64_t ownerId)
	{
		for (const ccGLMemoryResidency::HolderInfo& row : ccGLProcessMemoryResidency().snapshot())
		{
			if (row.ownerId == ownerId && row.evictRequested)
			{
				return true;
			}
		}
		return false;
	}
	//! The one-material meshes of the upstream look tests (#158, #154)
	enum class OneMaterialRow
	{
		GreyDiffuse,     //!< a textured material with the diffuse colour 0.64 grey (a usual value of an OBJ exporter)
		ColouredDiffuse, //!< a textured material with a coloured diffuse colour
		NoTextureImage,  //!< a material with no texture image, on a mesh with texture coordinates (texture ID 0)
	};

	//! The diffuse colour of the material of a row (never white: a draw that applies it shows)
	ccColor::Rgbaf OneMaterialDiffuse(OneMaterialRow row)
	{
		switch (row)
		{
		case OneMaterialRow::GreyDiffuse:
			return ccColor::Rgbaf(0.64f, 0.64f, 0.64f, 1.0f);
		case OneMaterialRow::ColouredDiffuse:
			return ccColor::Rgbaf(0.9f, 0.5f, 0.2f, 1.0f);
		case OneMaterialRow::NoTextureImage:
			break;
		}
		return ccColor::Rgbaf(0.8f, 0.2f, 0.1f, 1.0f);
	}

	//! The texel colour of the first material of MeshFixtures::SetMaterialBlocks: its texture has this one colour
	const QRgb FirstFixtureTexel = qRgb(40, 200, 90);

	//! The colour that upstream (6147c051) draws for a one-material mesh of a row, with no filter, in every drawn pixel
	/** Written from the upstream rule, not from a run. Upstream draws such a mesh with its shader (its glBegin loop draws
	    only a mesh with a filter, with several materials, or with no shader). Its one-material block calls
	    applyGL(light, skipDiffuse = textures shown): glColor stays white. The fragment colour is glColor x the texel.
	    - a texture image: white x the texel = the texel (light off);
	    - no texture image: the block binds the texture 0, and a sampler of a texture with no image gives (0, 0, 0, 1)
	      (OpenGL 2.1, section 2.15.4 "Shader Execution", texture access): black, light on or off (0 x the light = 0).
	**/
	QRgb UpstreamShaderColour(OneMaterialRow row)
	{
		return row == OneMaterialRow::NoTextureImage ? qRgb(0, 0, 0) : FirstFixtureTexel;
	}

	//! Gives a grid one material with no texture image, on every triangle (the texture coordinates of the grid stay)
	bool SetOnePlainMaterial(MeshFixtures::Grid& grid, const ccColor::Rgbaf& diffuse)
	{
		ccMesh& mesh      = *grid.mesh;
		auto    materials = std::make_shared<ccMaterialSet>("TestMeshMaterialDraw.onePlain");
		ccMaterial::Shared material(new ccMaterial("TestMeshMaterialDraw.onePlain.0"));
		material->setDiffuse(diffuse);
		if (materials->addMaterial(material) < 0)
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
		return mesh.hasMaterials() && mesh.hasUniqueMaterial() && !material->hasTexture();
	}

	//! Builds the one-material mesh of a row, materials shown; 'light' also shows the vertex normals with the light on
	/** 'withoutItsTexture' (a control): a textured row gets a material with the same diffuse colour and no texture image.
	 **/
	bool MakeOneMaterialGrid(OneMaterialRow row, CC_DRAW_CONTEXT& ctx, bool light, bool withoutItsTexture, MeshFixtures::Grid& grid)
	{
		const bool plain = (row == OneMaterialRow::NoTextureImage || withoutItsTexture);
		const bool made  = plain ? (MeshFixtures::MakeGrid(TriangleCount, grid) && SetOnePlainMaterial(grid, OneMaterialDiffuse(row)))
		                         : (MeshFixtures::MakeTexturedGrid(TriangleCount, 1, grid) && SetTexturedDiffuse(*grid.mesh, OneMaterialDiffuse(row)));
		if (!made || !applyMode(*grid.mesh, ctx, Mode::Texture)) // keeps the materials of the grid
		{
			return false;
		}
		ccMesh& mesh = *grid.mesh;
		if (light)
		{
			mesh.showNormals(true);
			mesh.showTriNorms(false);
			ctx.drawingFlags |= CC_LIGHT_ENABLED;
		}
		mesh.setName(QString()); // no PNG file
		return mesh.hasMaterials() && mesh.hasUniqueMaterial() && mesh.hasTextures();
	}

	//! Number of the drawn pixels of an image that have not this colour (a pixel is drawn when it is not the blank pixel)
	int DrawnPixelsOfAnotherColour(const QImage& image, QRgb colour, QRgb& firstOther)
	{
		const QImage blank = GLTestHarness::BlankImage();
		int          other = 0;
		for (int y = 0; y < image.height(); ++y)
		{
			for (int x = 0; x < image.width(); ++x)
			{
				const QRgb pixel = image.pixel(x, y);
				if (pixel != blank.pixel(x, y) && pixel != colour)
				{
					if (other == 0)
					{
						firstOther = pixel;
					}
					++other;
				}
			}
		}
		return other;
	}

	//! Gives a one-material grid a copy of its material with a texture of one colour (a 4 x 4 image of the given name)
	/** The copy keeps the colours of the material. 'name' is the name of the texture in the texture database: one per colour.
	 **/
	bool SetOneColourTexture(ccMesh& mesh, QRgb texel, const QString& name)
	{
		const ccMaterialSet::Shared old = mesh.getMaterialSet();
		if (!old || old->size() != 1)
		{
			return false;
		}
		QImage texture(4, 4, QImage::Format_RGB32);
		texture.fill(texel);
		ccMaterial::Shared copy(new ccMaterial(*old->at(0)));
		copy->setTexture(texture, name, false);
		auto materials = std::make_shared<ccMaterialSet>("TestMeshMaterialDraw.oneColour");
		if (materials->addMaterial(copy) < 0)
		{
			return false;
		}
		mesh.setMaterialSet(materials);
		return copy->hasTexture();
	}

	//! The texel of FirstFixtureTexel times the diffuse colour of a row, channel by channel: the colour of a draw that applies the diffuse colour
	QRgb TexelTimesDiffuse(OneMaterialRow row)
	{
		const ccColor::Rgbaf diffuse = OneMaterialDiffuse(row);
		return qRgb(qRound(qRed(FirstFixtureTexel) * diffuse.r), qRound(qGreen(FirstFixtureTexel) * diffuse.g), qRound(qBlue(FirstFixtureTexel) * diffuse.b));
	}

	//! Sets the diffuse terms of the GL state (front and back): the base state of the next draw
	void SetBaseDiffuse(GLTestHarness& h, const ccColor::Rgbaf& diffuse)
	{
		h.makeCurrent();
		h.gl()->glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, diffuse.rgba);
	}

	void AddPathRows()
	{
		QTest::addColumn<bool>("cached");
		QTest::newRow("cached") << true;
		QTest::newRow("per frame shader") << false;
	}

	void AddOneMaterialPathRows(bool withLight)
	{
		QTest::addColumn<OneMaterialRow>("row");
		QTest::addColumn<bool>("light");
		QTest::addColumn<bool>("cached");
		struct Named
		{
			const char*    name;
			OneMaterialRow row;
		};
		// the names have letters, digits and spaces only: a control names a row (CheckTestFailsAt.cmake)
		const Named rows[] = {{"grey diffuse", OneMaterialRow::GreyDiffuse},
		                      {"coloured diffuse", OneMaterialRow::ColouredDiffuse},
		                      {"no texture image", OneMaterialRow::NoTextureImage}};
		for (const Named& named : rows)
		{
			for (int light = 0; light < 2; ++light)
			{
				// with the light on, the upstream colour of a textured row is not one value (it depends on the normal)
				if (light == 1 && (!withLight || named.row != OneMaterialRow::NoTextureImage))
				{
					continue;
				}
				for (int cached = 0; cached < 2; ++cached)
				{
					QTest::addRow("%s light %s %s", named.name, light ? "on" : "off", cached ? "cached" : "per frame shader")
					    << named.row << (light == 1) << (cached == 1);
				}
			}
		}
	}
} // namespace

Q_DECLARE_METATYPE(MaterialRow)
Q_DECLARE_METATYPE(OneMaterialRow)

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

	// several materials or textures on the cached path (#9, Task 9)
	void materialsR1_data();
	void texturedDiffuseR1_data();
	void texturedDiffuseR1();
	void materialsR1();
	void materialsR2_data();
	void materialsR2();
	void materialsPathIsCached();
	void materialsRunCount_data();
	void materialsRunCount();
	void materialIndexOutOfSetDrawsLikeGlBegin();
	void blendedOverlapOrder();
	void pickingOneRun();

	// one material: both shader paths draw the upstream look (#158, #154)
	void oneMaterialDrawsTheUpstreamShaderLook_data();
	void oneMaterialDrawsTheUpstreamShaderLook();
	void oneMaterialCachedEqualsPerFrameShader_data();
	void oneMaterialCachedEqualsPerFrameShader();
	void oneMaterialWithHiddenVerticesDrawsTheGlBeginLook_data();
	void oneMaterialWithHiddenVerticesDrawsTheGlBeginLook();
	void oneMaterialTexturedLitDrawsTheUpstreamColour_data();
	void oneMaterialTexturedLitDrawsTheUpstreamColour();
	void oneMaterialIndexOutOfSetDrawsTheDefaultMaterial_data();
	void oneMaterialIndexOutOfSetDrawsTheDefaultMaterial();

	// texture bytes in the GPU memory budget: counted, never evicted (B-4, #122, Task 10)
	void texturedMeshAddsTextureBytes();
	void sharedTextureCountsOnce();
	void fileChangedGivesBackThenRecounts();
	void textureFillingBudgetSendsCloudToRam();
	void texturesAloneAboveBudgetLogOneLine();
	void twoTexturesAboveBudgetLogOneLine();
};

void TestMeshMaterialDraw::init()
{
	ccGLCacheTestAccess::SetMeshCacheEnabled(false);
}

void TestMeshMaterialDraw::cleanup()
{
	ccGLCacheTestAccess::SetMeshCacheEnabled(false);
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

void TestMeshMaterialDraw::materialsR1_data()
{
	AddMaterialRows();
}

//! R1 (light off): the cached picture of a multi-material mesh equals the glBegin picture (T3: also after a release)
void TestMeshMaterialDraw::materialsR1()
{
	QFETCH(MaterialRow, row);

	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MakeRowGrid(row, h.context(), false, grid));
	QVERIFY(!(h.context().drawingFlags & CC_LIGHT_ENABLED));

	const QImage glBegin = GlBeginPicture(h, *grid.mesh);
	QVERIFY(!glBegin.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Fallback);
	QVERIFY(GLTestHarness::DrawnFraction(glBegin) > 0.1);

	const QImage cached = CachedPicture(h, *grid.mesh);
	QVERIFY(!cached.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached); // a fall back to glBegin would pass without testing the cache

	const QImage rebuilt = ReleaseAndRedraw(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	QVERIFY(rebuilt == cached);

	const PixelDifference difference = MeasureDifference(cached, glBegin);
	QVERIFY(difference.sameSize);
	LogDifference(QTest::currentDataTag(), difference, ccGenericMesh::DrawPath::Cached, ccGenericMesh::DrawPath::Fallback);
	QCOMPARE(difference.differing, 0);
}

void TestMeshMaterialDraw::texturedDiffuseR1_data()
{
	QTest::addColumn<unsigned>("materialCount");
	QTest::addColumn<bool>("coloured");
	// one material with no filter: upstream draws it with its shader, not with glBegin, so glBegin is not its reference
	// (oneMaterialDrawsTheUpstreamShaderLook; with a filter: oneMaterialWithHiddenVerticesDrawsTheGlBeginLook; #158)
	QTest::newRow("2 textured materials, diffuse 0.64 grey") << 2u << false;
	QTest::newRow("2 textured materials, coloured diffuse") << 2u << true;
}

//! R1 (light off) for textured materials whose diffuse colour is not white: glBegin draws diffuse x texture (GL_MODULATE)
void TestMeshMaterialDraw::texturedDiffuseR1()
{
	QFETCH(unsigned, materialCount);
	QFETCH(bool, coloured);

	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeTexturedGrid(TriangleCount, materialCount, grid));
	QVERIFY(SetTexturedDiffuse(*grid.mesh, coloured ? ccColor::Rgbaf(0.9f, 0.5f, 0.2f, 1.0f) : ccColor::Rgbaf(0.64f, 0.64f, 0.64f, 1.0f)));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture)); // keeps the materials of the grid, light off
	grid.mesh->setName(QString());
	QVERIFY(!(h.context().drawingFlags & CC_LIGHT_ENABLED));
	QCOMPARE(grid.mesh->hasUniqueMaterial(), materialCount == 1);

	const QImage glBegin = GlBeginPicture(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Fallback);
	QVERIFY(GLTestHarness::DrawnFraction(glBegin) > 0.1);

	const QImage cached = CachedPicture(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	const QImage rebuilt = ReleaseAndRedraw(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	QVERIFY(rebuilt == cached);

	const PixelDifference difference = MeasureDifference(cached, glBegin);
	QVERIFY(difference.sameSize);
	LogDifference(QTest::currentDataTag(), difference, ccGenericMesh::DrawPath::Cached, ccGenericMesh::DrawPath::Fallback);
	QCOMPARE(difference.differing, 0);
}

void TestMeshMaterialDraw::oneMaterialDrawsTheUpstreamShaderLook_data()
{
	AddOneMaterialPathRows(true);
}

//! A one-material mesh with no filter draws the upstream shader look on the cached path and on the per-frame shader path (#158)
/** The colour is the upstream one (UpstreamShaderColour), from the upstream rule: no picture of a run is the reference.
    Control 'material-without-its-texture' (#274): a material with the same diffuse colour and no texture image, under
    the colour of the textured row. A check that passes with no texture bound passes there too.
    Control 'texture-of-the-texel-times-the-diffuse' (#274): the texture has the colour texel x diffuse, so the picture
    is the one of a draw that applies the diffuse colour. A check that does not see the diffuse colour passes there too.
**/
void TestMeshMaterialDraw::oneMaterialDrawsTheUpstreamShaderLook()
{
	QFETCH(OneMaterialRow, row);
	QFETCH(bool, light);
	QFETCH(bool, cached);

	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	const bool         control = TestControl::Is("material-without-its-texture");
	MeshFixtures::Grid grid;
	QVERIFY(MakeOneMaterialGrid(row, h.context(), light, control, grid));
	if (TestControl::Is("texture-of-the-texel-times-the-diffuse"))
	{
		QVERIFY(row != OneMaterialRow::NoTextureImage);
		QVERIFY(TexelTimesDiffuse(row) != FirstFixtureTexel);
		QVERIFY(SetOneColourTexture(*grid.mesh, TexelTimesDiffuse(row), "TestMeshMaterialDraw.texelTimesDiffuse"));
	}
	QCOMPARE((h.context().drawingFlags & CC_LIGHT_ENABLED) != 0, light);

	// the mesh is one that upstream draws with its shader: one material, textures shown, no filter
	const ccGenericMesh::DisplayFlags flags = grid.mesh->evaluateDisplayFlags(h.context(), *grid.cloud, false);
	QVERIFY(flags.uniqueMaterial && flags.showTextures() && !flags.fallBackDisplay());
	QCOMPARE(flags.lightIsEnabled, light);
	// the diffuse colour is not white, so a draw that applies it does not show the upstream colour
	const ccMaterial::CShared material = grid.mesh->getMaterialSet()->at(0);
	QVERIFY(material->getDiffuseFront().r != 1.0f || material->getDiffuseFront().g != 1.0f || material->getDiffuseFront().b != 1.0f);
	QCOMPARE(material->hasTexture(), row != OneMaterialRow::NoTextureImage && !control);

	const QImage image = cached ? CachedPicture(h, *grid.mesh) : UncachedPicture(h, *grid.mesh);
	QVERIFY(!image.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), cached ? ccGenericMesh::DrawPath::Cached : ccGenericMesh::DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(image) > 0.1);
	if (cached)
	{
		// T3: the cache built again from nothing draws the same picture
		const QImage rebuilt = ReleaseAndRedraw(h, *grid.mesh);
		QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
		QVERIFY(rebuilt == image);
	}

	const QRgb upstream = UpstreamShaderColour(row);
	QVERIFY(upstream != GLTestHarness::BlankImage().pixel(0, 0)); // a drawn pixel of the upstream colour is not a blank one
	QRgb      firstOther = 0;
	const int other      = DrawnPixelsOfAnotherColour(image, upstream, firstOther);
	QVERIFY2(other == 0,
	         qPrintable(QString("a one-material mesh does not show the upstream shader colour: %1 drawn pixels are not (%2, %3, %4), the first is (%5, %6, %7)")
	                        .arg(other)
	                        .arg(qRed(upstream))
	                        .arg(qGreen(upstream))
	                        .arg(qBlue(upstream))
	                        .arg(qRed(firstOther))
	                        .arg(qGreen(firstOther))
	                        .arg(qBlue(firstOther))));
}

void TestMeshMaterialDraw::oneMaterialCachedEqualsPerFrameShader_data()
{
	QTest::addColumn<OneMaterialRow>("row");
	QTest::addColumn<bool>("light");
	// the names have letters, digits and spaces only: a control names a row (CheckTestFailsAt.cmake)
	QTest::newRow("grey diffuse light off") << OneMaterialRow::GreyDiffuse << false;
	QTest::newRow("grey diffuse light on") << OneMaterialRow::GreyDiffuse << true;
	QTest::newRow("coloured diffuse light off") << OneMaterialRow::ColouredDiffuse << false;
	QTest::newRow("coloured diffuse light on") << OneMaterialRow::ColouredDiffuse << true;
	QTest::newRow("no texture image light off") << OneMaterialRow::NoTextureImage << false;
	QTest::newRow("no texture image light on") << OneMaterialRow::NoTextureImage << true;
}

//! The cached path and the per-frame shader path draw one picture of a one-material mesh: a frame that changes path changes no pixel (#158)
/** Control 'cached-draw-of-the-texel-times-the-diffuse' (#274): the cached draw is of the same mesh with a texture of
    the colour texel x diffuse: the picture of a cached draw that applies the diffuse colour, as the cached path did
    before #158. A compare that does not see the diffuse colour passes there too.
**/
void TestMeshMaterialDraw::oneMaterialCachedEqualsPerFrameShader()
{
	QFETCH(OneMaterialRow, row);
	QFETCH(bool, light);

	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MakeOneMaterialGrid(row, h.context(), light, false, grid));
	const ccGenericMesh::DisplayFlags flags = grid.mesh->evaluateDisplayFlags(h.context(), *grid.cloud, false);
	QVERIFY(flags.uniqueMaterial && flags.showTextures() && !flags.fallBackDisplay());
	QCOMPARE(flags.lightIsEnabled, light);

	const QImage perFrame = UncachedPicture(h, *grid.mesh);
	QVERIFY(!perFrame.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(perFrame) > 0.1);

	QImage cached;
	if (TestControl::Is("cached-draw-of-the-texel-times-the-diffuse"))
	{
		// the look-alike (test code): the texture of the cached draw has the colour texel x diffuse
		QVERIFY(row != OneMaterialRow::NoTextureImage);
		QVERIFY(TexelTimesDiffuse(row) != FirstFixtureTexel);
		QVERIFY(SetOneColourTexture(*grid.mesh, TexelTimesDiffuse(row), "TestMeshMaterialDraw.texelTimesDiffuse"));
	}
	cached = CachedPicture(h, *grid.mesh);
	QVERIFY(!cached.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	QVERIFY(GLTestHarness::DrawnFraction(cached) > 0.1);

	const PixelDifference difference = MeasureDifference(cached, perFrame);
	QVERIFY(difference.sameSize);
	LogDifference(QTest::currentDataTag(), difference, ccGenericMesh::DrawPath::Cached, ccGenericMesh::DrawPath::PerFrameShader);
	QVERIFY2(difference.differing == 0,
	         qPrintable(QString("the cached picture and the per-frame shader picture of a one-material mesh differ: %1 pixels, largest step %2")
	                        .arg(difference.differing)
	                        .arg(difference.maxChannel)));
}

void TestMeshMaterialDraw::oneMaterialWithHiddenVerticesDrawsTheGlBeginLook_data()
{
	QTest::addColumn<OneMaterialRow>("row");
	QTest::newRow("grey diffuse") << OneMaterialRow::GreyDiffuse;
	QTest::newRow("coloured diffuse") << OneMaterialRow::ColouredDiffuse;
	QTest::newRow("no texture image") << OneMaterialRow::NoTextureImage;
}

//! A one-material mesh with hidden vertices draws the glBegin look on the cached path, light off (R1, #158)
/** Upstream draws a mesh with a filter with its glBegin loop: the diffuse colour x the texel, and the diffuse colour
    alone for a material with no texture image. So the cached draw of such a mesh does not take the shader rule of a
    one-material mesh with no filter (oneMaterialDrawsTheUpstreamShaderLook).
    Control 'cached-draw-of-a-white-diffuse' (#274): the cached draw is of the same mesh with a white diffuse colour:
    the picture of a draw that skips the diffuse colour. A compare that does not see the diffuse colour passes there too.
**/
void TestMeshMaterialDraw::oneMaterialWithHiddenVerticesDrawsTheGlBeginLook()
{
	QFETCH(OneMaterialRow, row);

	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MakeOneMaterialGrid(row, h.context(), false, false, grid));
	QVERIFY(MeshFixtures::HideVertices(grid, 0.25));
	const ccGenericMesh::DisplayFlags flags = grid.mesh->evaluateDisplayFlags(h.context(), *grid.cloud, false);
	QVERIFY(flags.uniqueMaterial && flags.showTextures() && flags.filterHiddenVertices && flags.fallBackDisplay() && !flags.lightIsEnabled);

	// the draw from RAM takes glBegin by its own choice (no CC_NO_SHADER): the filter is the reason, as in upstream
	const QImage glBegin = UncachedPicture(h, *grid.mesh);
	QVERIFY(!glBegin.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Fallback);
	QVERIFY(GLTestHarness::DrawnFraction(glBegin) > 0.1);

	const bool control = TestControl::Is("cached-draw-of-a-white-diffuse");
	if (control)
	{
		// the look-alike (test code): the material of the cached draw has a white diffuse colour
		const ccMaterialSet::Shared old = grid.mesh->getMaterialSet();
		auto                        materials = std::make_shared<ccMaterialSet>("TestMeshMaterialDraw.white");
		ccMaterial::Shared          copy(new ccMaterial(*old->at(0)));
		copy->setDiffuse(ccColor::Rgbaf(1.0f, 1.0f, 1.0f, 1.0f));
		QVERIFY(materials->addMaterial(copy) >= 0);
		grid.mesh->setMaterialSet(materials);
	}
	const QImage cached = CachedPicture(h, *grid.mesh);
	QVERIFY(!cached.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	const QImage rebuilt = ReleaseAndRedraw(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	QVERIFY(rebuilt == cached);

	const PixelDifference difference = MeasureDifference(cached, glBegin);
	QVERIFY(difference.sameSize);
	LogDifference(QTest::currentDataTag(), difference, ccGenericMesh::DrawPath::Cached, ccGenericMesh::DrawPath::Fallback);
	QVERIFY2(difference.differing == 0,
	         qPrintable(QString("the cached picture of a one-material mesh with hidden vertices is not the glBegin picture: %1 pixels, largest step %2")
	                        .arg(difference.differing)
	                        .arg(difference.maxChannel)));
}

void TestMeshMaterialDraw::oneMaterialTexturedLitDrawsTheUpstreamColour_data()
{
	AddPathRows();
}

//! A textured one-material mesh with the light on draws the upstream colour, on the cached path and on the per-frame shader path (#158)
/** The colour is written from the upstream rule (6147c051), not from a run:
    - upstream draws the mesh with its shader. Its one-material block calls applyGL(light on, skipDiffuse = textures
      shown): it sets the ambient, specular and emission terms of the material, front and back, and NOT the diffuse terms.
      The draw does not apply the default material (one material). So the diffuse terms are the ones of the GL state
      before the draw (the base state): the test sets them to 0.
    - the fragment colour is glColor (white) x the texel x the light colour. The light colour of a side is
      emission + ambient x light ambient + diffuse x light diffuse x max(N.L, 0) + specular x light specular x (...).
      The material of the test has the ambient and specular terms 0. With the diffuse terms 0, only the emission
      stays: 0.25 per side. The light model of the harness has two sides, and the shader adds them: 0.25 + 0.25 = 0.5.
    - so every drawn pixel is the texel x 0.5 = (40, 200, 90) x 0.5 = (20, 100, 45), whatever the normal.
    A draw that applies the diffuse colour of the material (not 0) adds diffuse x max(N.L, 0) on the lit side: it
    does not show that colour.
    Control 'base-diffuse-of-the-material' (#274): the test sets the diffuse terms of the base state to the diffuse
    colour of the material. That is the GL state of a draw with a rule that applies the diffuse colour. A check that
    does not see the diffuse term passes there too.
**/
void TestMeshMaterialDraw::oneMaterialTexturedLitDrawsTheUpstreamColour()
{
	QFETCH(bool, cached);

	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MakeOneMaterialGrid(OneMaterialRow::ColouredDiffuse, h.context(), true, false, grid));
	const ccColor::Rgbaf diffuse = OneMaterialDiffuse(OneMaterialRow::ColouredDiffuse);
	{
		// the light terms of the material: emission 0.25, no ambient, no specular (the diffuse colour stays)
		ccMaterial::Shared copy(new ccMaterial(*grid.mesh->getMaterialSet()->at(0)));
		copy->setAmbient(ccColor::Rgbaf(0.0f, 0.0f, 0.0f, 1.0f));
		copy->setSpecular(ccColor::Rgbaf(0.0f, 0.0f, 0.0f, 1.0f));
		copy->setEmission(ccColor::Rgbaf(0.25f, 0.25f, 0.25f, 1.0f));
		auto materials = std::make_shared<ccMaterialSet>("TestMeshMaterialDraw.lit");
		QVERIFY(materials->addMaterial(copy) >= 0);
		grid.mesh->setMaterialSet(materials);
		QVERIFY(copy->hasTexture());
		QVERIFY(copy->getDiffuseFront().r == diffuse.r && copy->getDiffuseFront().g == diffuse.g && copy->getDiffuseFront().b == diffuse.b);
	}
	QVERIFY(diffuse.r > 0.0f && diffuse.g > 0.0f && diffuse.b > 0.0f); // a draw that applies it adds light

	const ccGenericMesh::DisplayFlags flags = grid.mesh->evaluateDisplayFlags(h.context(), *grid.cloud, false);
	QVERIFY(flags.uniqueMaterial && flags.showTextures() && !flags.fallBackDisplay() && flags.lightIsEnabled);

	// the base state of the draw: no diffuse term (the control: the diffuse colour of the material)
	const bool control = TestControl::Is("base-diffuse-of-the-material");
	SetBaseDiffuse(h, control ? diffuse : ccColor::Rgbaf(0.0f, 0.0f, 0.0f, 1.0f));

	const QImage image = cached ? CachedPicture(h, *grid.mesh) : UncachedPicture(h, *grid.mesh);
	QVERIFY(!image.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), cached ? ccGenericMesh::DrawPath::Cached : ccGenericMesh::DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(image) > 0.1);

	const QRgb upstream   = qRgb(qRed(FirstFixtureTexel) / 2, qGreen(FirstFixtureTexel) / 2, qBlue(FirstFixtureTexel) / 2);
	QCOMPARE(upstream, qRgb(20, 100, 45));
	QRgb      firstOther = 0;
	const int other      = DrawnPixelsOfAnotherColour(image, upstream, firstOther);
	QVERIFY2(other == 0,
	         qPrintable(QString("a lit textured one-material mesh does not show the upstream colour: %1 drawn pixels are not (20, 100, 45), the first is (%2, %3, %4)")
	                        .arg(other)
	                        .arg(qRed(firstOther))
	                        .arg(qGreen(firstOther))
	                        .arg(qBlue(firstOther))));
}

void TestMeshMaterialDraw::oneMaterialIndexOutOfSetDrawsTheDefaultMaterial_data()
{
	AddPathRows();
}

//! A one-material mesh whose material index is outside the set draws the default material with no texture, on both shader paths
/** Every triangle has the index 'set size': the mesh has one material (hasUniqueMaterial), and the set has none for it.
    This pins what the shader paths do. It does not say what the glBegin loop does for such an index (#159).
    - the cached path drew the default material with no texture before #158 (the rule of its runs). It still does.
    - the per-frame shader path did as upstream: 'at()' threw. It now draws as the cached path.
    The colour: with the light off, applyGL of the default material sets glColor to its diffuse colour, and the
    program has no texture. The test gives the default material the diffuse colour (0.2, 0.6, 0.4): (51, 153, 102).
**/
void TestMeshMaterialDraw::oneMaterialIndexOutOfSetDrawsTheDefaultMaterial()
{
	QFETCH(bool, cached);

	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MakeOneMaterialGrid(OneMaterialRow::GreyDiffuse, h.context(), false, false, grid));
	ccMesh&   mesh = *grid.mesh;
	const int size = static_cast<int>(mesh.getMaterialSet()->size());
	QCOMPARE(size, 1);
	for (unsigned t = 0; t < mesh.size(); ++t)
	{
		mesh.setTriangleMtlIndex(t, size);
	}
	mesh.resetHasUniqueMaterial();
	const ccGenericMesh::DisplayFlags flags = mesh.evaluateDisplayFlags(h.context(), *grid.cloud, false);
	QVERIFY(flags.uniqueMaterial && flags.showTextures() && !flags.fallBackDisplay() && !flags.lightIsEnabled);

	QVERIFY(h.context().defaultMat);
	h.context().defaultMat->setDiffuse(ccColor::Rgbaf(0.2f, 0.6f, 0.4f, 1.0f));
	const QRgb expected = qRgb(51, 153, 102); // 255 x (0.2, 0.6, 0.4)

	QImage image;
	try
	{
		image = cached ? CachedPicture(h, mesh) : UncachedPicture(h, mesh);
	}
	catch (const std::exception& e)
	{
		QFAIL(qPrintable(QString("the draw of a material index outside the set throws: %1").arg(e.what())));
	}
	QVERIFY(!image.isNull());
	QCOMPARE(mesh.lastDrawPath(), cached ? ccGenericMesh::DrawPath::Cached : ccGenericMesh::DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(image) > 0.1);

	QRgb      firstOther = 0;
	const int other      = DrawnPixelsOfAnotherColour(image, expected, firstOther);
	QVERIFY2(other == 0,
	         qPrintable(QString("a material index outside the set does not draw the default material: %1 drawn pixels are not (51, 153, 102), the first is (%2, %3, %4)")
	                        .arg(other)
	                        .arg(qRed(firstOther))
	                        .arg(qGreen(firstOther))
	                        .arg(qBlue(firstOther))));
}

void TestMeshMaterialDraw::materialsR2_data()
{
	AddMaterialRows();
}

//! R2 (light on): the coverage equals the glBegin picture; the colours equal the runs as single-material cached meshes
void TestMeshMaterialDraw::materialsR2()
{
	QFETCH(MaterialRow, row);

	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MakeRowGrid(row, h.context(), true, grid));
	QVERIFY(h.context().drawingFlags & CC_LIGHT_ENABLED);

	const QImage glBegin = GlBeginPicture(h, *grid.mesh);
	QVERIFY(!glBegin.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Fallback);
	QVERIFY(GLTestHarness::DrawnFraction(glBegin) > 0.1);

	const QImage cached = CachedPicture(h, *grid.mesh);
	QVERIFY(!cached.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	QVERIFY(grid.mesh->evaluateDisplayFlags(h.context(), *grid.cloud, false).lightIsEnabled);

	const QImage rebuilt = ReleaseAndRedraw(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	QVERIFY(rebuilt == cached);

	QString      why;
	const QImage reference = RunsReference(h, *grid.mesh, why);
	QVERIFY2(!reference.isNull(), qPrintable(why));
	DumpImage(cached, QString("materialsR2.cached.%1").arg(QTest::currentDataTag()));
	DumpImage(reference, QString("materialsR2.reference.%1").arg(QTest::currentDataTag()));

	const PixelDifference colours = MeasureDifference(cached, reference);
	LogDifference(QTest::currentDataTag(), colours, ccGenericMesh::DrawPath::Cached, ccGenericMesh::DrawPath::Cached);
	const QString failure = LitSplitCheck(cached, glBegin, reference);
	QVERIFY2(failure.isEmpty(), qPrintable(failure));
}

//! A multi-material mesh draws from its GPU cache, and a second frame builds nothing
void TestMeshMaterialDraw::materialsPathIsCached()
{
	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MakeRowGrid(MaterialRow::TwoTextures, h.context(), false, grid));

	const QImage first = CachedPicture(h, *grid.mesh);
	QVERIFY(!first.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	const std::vector<unsigned> builds = RebuildCounts(*grid.mesh);
	QVERIFY(Total(builds) > 0u);
	QVERIFY(grid.mesh->vertexCacheForDraw()->reservedBytes() > 0u);

	const QImage second = CachedPicture(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	QCOMPARE(RebuildCounts(*grid.mesh), builds);
	QVERIFY(second == first);
}

void TestMeshMaterialDraw::materialsRunCount_data()
{
	QTest::addColumn<bool>("alternate");
	QTest::newRow("16 blocks") << false;
	QTest::newRow("alternating") << true;
}

//! The cached draw sends one draw call per run of the run table (meshRuns)
void TestMeshMaterialDraw::materialsRunCount()
{
	QFETCH(bool, alternate);

	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(MeshFixtures::SetMaterialBlocks(grid, 16, alternate));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture));
	grid.mesh->setName(QString());

	ccGLDrawStats stats;
	h.context().drawStats = &stats;
	const QImage image    = CachedPicture(h, *grid.mesh);
	h.context().drawStats = nullptr;
	QVERIFY(!image.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);

	const std::vector<ccMeshBufferFill::Run>* runs = grid.mesh->indexCache().runs(ccMeshSequence::Full, ccMeshKeepFilters{});
	QVERIFY(runs);
	QCOMPARE(runs->size(), std::size_t(alternate ? TriangleCount : 16u));
	QCOMPARE(stats.meshRuns, std::uint64_t(runs->size()));
	QCOMPARE(stats.meshDrawCalls, std::uint64_t(runs->size()));
	QCOMPARE(stats.trianglesSent, std::uint64_t(TriangleCount));
}

//! Review Focus 2: an index at or above the set size draws as glBegin draws the index -1 (the default material)
void TestMeshMaterialDraw::materialIndexOutOfSetDrawsLikeGlBegin()
{
	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MakeRowGrid(MaterialRow::TextureIdZero, h.context(), false, grid));
	ccMesh&        mesh  = *grid.mesh;
	const int      size  = static_cast<int>(mesh.getMaterialSet()->size());
	const unsigned first = TriangleCount / 4;
	const unsigned last  = first + 256;

	// the bad indexes: the set size, and far above it
	for (unsigned t = first; t < last; ++t)
	{
		mesh.setTriangleMtlIndex(t, (t % 2 == 0) ? size : 1000);
	}
	const QImage cached = CachedPicture(h, mesh);
	QVERIFY(!cached.isNull());
	QCOMPARE(mesh.lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	const QImage rebuilt = ReleaseAndRedraw(h, mesh);
	QVERIFY(rebuilt == cached);

	// the reference: glBegin with the index -1 in their place (glBegin itself reads out of the set with a bad index)
	for (unsigned t = first; t < last; ++t)
	{
		mesh.setTriangleMtlIndex(t, -1);
	}
	const QImage glBegin = GlBeginPicture(h, mesh);
	QCOMPARE(mesh.lastDrawPath(), ccGenericMesh::DrawPath::Fallback);
	QVERIFY(GLTestHarness::DrawnFraction(glBegin) > 0.1);

	const PixelDifference difference = MeasureDifference(cached, glBegin);
	QVERIFY(difference.sameSize);
	LogDifference("materialIndexOutOfSet", difference, ccGenericMesh::DrawPath::Cached, ccGenericMesh::DrawPath::Fallback);
	QCOMPARE(difference.differing, 0);
}

//! Two overlapping blended materials: the runs draw in sequence order, so the blend equals glBegin (R1)
void TestMeshMaterialDraw::blendedOverlapOrder()
{
	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}
	// the blend function of the 3D view
	h.gl()->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	// two layers of the same 16 x 16 quads: z = 0 (material 0, drawn first), then z = 1 (material 1, nearer the camera)
	constexpr unsigned Side   = 16;
	ccPointCloud*      cloud  = new ccPointCloud("blend.vertices");
	auto               mesh   = std::make_unique<ccMesh>(cloud);
	mesh->addChild(cloud);
	QVERIFY(cloud->reserve(2 * (Side + 1) * (Side + 1)));
	for (unsigned layer = 0; layer < 2; ++layer)
	{
		for (unsigned i = 0; i < (Side + 1) * (Side + 1); ++i)
		{
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(i % (Side + 1)), static_cast<PointCoordinateType>(i / (Side + 1)), static_cast<PointCoordinateType>(layer)));
		}
	}
	QVERIFY(mesh->reserve(2 * 2 * Side * Side));
	for (unsigned layer = 0; layer < 2; ++layer)
	{
		const unsigned base = layer * (Side + 1) * (Side + 1);
		for (unsigned q = 0; q < Side * Side; ++q)
		{
			const unsigned v00 = base + (q / Side) * (Side + 1) + q % Side;
			mesh->addTriangle(v00, v00 + 1, v00 + Side + 2);
			mesh->addTriangle(v00, v00 + Side + 2, v00 + Side + 1);
		}
	}
	auto               materials = std::make_shared<ccMaterialSet>("TestMeshMaterialDraw.blend");
	ccMaterial::Shared below(new ccMaterial("TestMeshMaterialDraw.below"));
	ccMaterial::Shared above(new ccMaterial("TestMeshMaterialDraw.above"));
	below->setDiffuse(ccColor::Rgbaf(0.9f, 0.2f, 0.1f, 0.5f));
	above->setDiffuse(ccColor::Rgbaf(0.1f, 0.3f, 0.9f, 0.5f));
	QVERIFY(materials->addMaterial(below) == 0);
	QVERIFY(materials->addMaterial(above) == 1);
	mesh->setMaterialSet(materials);
	QVERIFY(mesh->reservePerTriangleMtlIndexes());
	for (unsigned t = 0; t < mesh->size(); ++t)
	{
		mesh->addTriangleMtlIndex(t < 2 * Side * Side ? 0 : 1);
	}
	mesh->resetHasUniqueMaterial();
	mesh->showMaterials(true);
	cloud->setEnabled(false);
	QVERIFY(!mesh->hasUniqueMaterial());

	const QImage glBegin = GlBeginPicture(h, *mesh);
	QCOMPARE(mesh->lastDrawPath(), ccGenericMesh::DrawPath::Fallback);
	QVERIFY(GLTestHarness::DrawnFraction(glBegin) > 0.5);

	const QImage cached = CachedPicture(h, *mesh);
	QCOMPARE(mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	const QImage rebuilt = ReleaseAndRedraw(h, *mesh);
	QVERIFY(rebuilt == cached);

	// positive control: the centre pixel is a blend, not one of the two colours alone
	const QRgb centre = cached.pixel(cached.width() / 2, cached.height() / 2);
	QVERIFY(qRed(centre) != 0 && qBlue(centre) != 0);

	const PixelDifference difference = MeasureDifference(cached, glBegin);
	QVERIFY(difference.sameSize);
	LogDifference("blendedOverlapOrder", difference, ccGenericMesh::DrawPath::Cached, ccGenericMesh::DrawPath::Fallback);
	QCOMPARE(difference.differing, 0);
}

//! R5: entity picking of a multi-material mesh is one run, and equals the glBegin picking draw
void TestMeshMaterialDraw::pickingOneRun()
{
	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	CC_DRAW_CONTEXT&   ctx = h.context();
	QVERIFY(MakeRowGrid(MaterialRow::TwoTextures, ctx, false, grid));
	// each draw sets the state again: the picking table restarts, so the picking color is the same
	const auto pickingState = [&]()
	{
		const bool ok = applyMode(*grid.mesh, ctx, Mode::Texture);
		grid.mesh->setName(QString());
		ctx.drawingFlags |= CC_ENTITY_PICKING;
		return ok;
	};

	QVERIFY(pickingState());
	const QImage glBegin = GlBeginPicture(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Fallback);
	QVERIFY(GLTestHarness::DrawnFraction(glBegin) > 0.1);

	QVERIFY(pickingState());
	ccGLDrawStats stats;
	ctx.drawStats       = &stats;
	const QImage cached = CachedPicture(h, *grid.mesh);
	ctx.drawStats       = nullptr;
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	QCOMPARE(stats.meshRuns, std::uint64_t(1));
	QCOMPARE(stats.meshDrawCalls, std::uint64_t(1));

	QVERIFY(pickingState());
	const QImage rebuilt = ReleaseAndRedraw(h, *grid.mesh);
	QVERIFY(rebuilt == cached);

	const PixelDifference difference = MeasureDifference(cached, glBegin);
	QVERIFY(difference.sameSize);
	LogDifference("pickingOneRun", difference, ccGenericMesh::DrawPath::Cached, ccGenericMesh::DrawPath::Fallback);
	QCOMPARE(difference.differing, 0);
	ctx.drawingFlags &= ~CC_ENTITY_PICKING;
}

void TestMeshMaterialDraw::texturedMeshAddsTextureBytes()
{
	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeTexturedGrid(TriangleCount, 2, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture));
	grid.mesh->setName(QString());
	QCOMPARE(TextureDB().textureBytes(), std::uint64_t(0)); // the harness of the last test released its textures
	const std::uint64_t before = Budget().inUse();

	const QImage first = UncachedPicture(h, *grid.mesh);
	QVERIFY(GLTestHarness::DrawnFraction(first) > 0.1);
	QVERIFY(grid.mesh->lastDrawPath() != ccGenericMesh::DrawPath::Cached); // no mesh buffer in the budget
	QCOMPARE(TextureDB().textureBytes(), 2 * FixtureTextureBytes);
	QCOMPARE(Budget().inUse() - before, 2 * FixtureTextureBytes);

	// a second draw makes no texture: the count stays
	QVERIFY(!UncachedPicture(h, *grid.mesh).isNull());
	QCOMPARE(Budget().inUse() - before, 2 * FixtureTextureBytes);

	// the release of the GL textures gives the bytes back
	ccMaterial::ReleaseTextures();
	QCOMPARE(TextureDB().textureBytes(), std::uint64_t(0));
	QCOMPARE(Budget().inUse(), before);
}

void TestMeshMaterialDraw::sharedTextureCountsOnce()
{
	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeTexturedGrid(TriangleCount, 2, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture));
	grid.mesh->setName(QString());

	// positive control: two file names count twice
	QVERIFY(!UncachedPicture(h, *grid.mesh).isNull());
	QCOMPARE(TextureDB().textureBytes(), 2 * FixtureTextureBytes);
	ccMaterial::ReleaseTextures();
	QCOMPARE(TextureDB().textureBytes(), std::uint64_t(0));

	// two materials of one file name: one GL texture, counted once
	const ccMaterialSet::Shared old = grid.mesh->getMaterialSet();
	QVERIFY(old && old->size() == 2);
	const ccMaterial::CShared first = old->at(0);
	ccMaterial::Shared        second(new ccMaterial("TestMeshMaterialDraw.sharedTexture"));
	second->setDiffuse(ccColor::Rgbaf(0.1f, 0.5f, 0.9f, 1.0f));
	second->setTexture(first->getTexture(), first->getTextureFilename(), false);
	QCOMPARE(second->getTextureFilename(), first->getTextureFilename());
	auto materials = std::make_shared<ccMaterialSet>("TestMeshMaterialDraw.shared");
	QVERIFY(materials->addMaterial(first) >= 0);
	QVERIFY(materials->addMaterial(second) >= 0);
	grid.mesh->setMaterialSet(materials);
	QVERIFY(!grid.mesh->hasUniqueMaterial());

	const std::uint64_t before = Budget().inUse();
	QVERIFY(GLTestHarness::DrawnFraction(UncachedPicture(h, *grid.mesh)) > 0.1);
	QCOMPARE(TextureDB().textureBytes(), FixtureTextureBytes);
	QCOMPARE(Budget().inUse() - before, FixtureTextureBytes);
}

void TestMeshMaterialDraw::fileChangedGivesBackThenRecounts()
{
	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}

	QTemporaryDir dir;
	QVERIFY(dir.isValid());
	const QString path = dir.filePath("TestMeshMaterialDraw.fileChanged.png");
	QImage        small(8, 4, QImage::Format_RGB32);
	small.fill(qRgb(200, 60, 30));
	QVERIFY(small.save(path));

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeTexturedGrid(TriangleCount, 1, grid));
	ccMaterial::Shared material(new ccMaterial("TestMeshMaterialDraw.fileTexture"));
	QVERIFY(material->loadAndSetTexture(path));
	auto materials = std::make_shared<ccMaterialSet>("TestMeshMaterialDraw.file");
	QVERIFY(materials->addMaterial(material) >= 0);
	grid.mesh->setMaterialSet(materials);
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture));
	grid.mesh->setName(QString());

	const std::uint64_t before = Budget().inUse();
	QVERIFY(GLTestHarness::DrawnFraction(UncachedPicture(h, *grid.mesh)) > 0.1);
	QCOMPARE(TextureDB().textureBytes(), TextureBytes(8, 4));
	QCOMPARE(Budget().inUse() - before, TextureBytes(8, 4));

	// the file changes on disk (the slot of the file watcher, called here: no event loop runs): its bytes go back
	QImage large(16, 8, QImage::Format_RGB32);
	large.fill(qRgb(30, 60, 200));
	QVERIFY(large.save(path));
	TextureDB().onFileChanged(path);
	QCOMPARE(TextureDB().textureBytes(), std::uint64_t(0));
	QCOMPARE(Budget().inUse(), before);

	// the next bind counts the new texture
	QVERIFY(GLTestHarness::DrawnFraction(UncachedPicture(h, *grid.mesh)) > 0.1);
	QCOMPARE(TextureDB().textureBytes(), TextureBytes(16, 8));
	QCOMPARE(Budget().inUse() - before, TextureBytes(16, 8));
}

void TestMeshMaterialDraw::textureFillingBudgetSendsCloudToRam()
{
	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}
	const BudgetScope scope; // the limit and the cloud cache switch come back, also after a failure
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeTexturedGrid(TriangleCount, 1, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture));
	grid.mesh->setName(QString());
	const int   meshFlags = h.context().drawingFlags;
	BudgetCloud c;
	QVERIFY(c.create(CloudCount));

	// room for the cloud alone
	const std::uint64_t before = Budget().inUse();
	Budget().setLimit(before + CloudResidentBytes(CloudCount));
	ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

	residency.beginFrame();
	QVERIFY(c.draw(h));
	QCOMPARE(c.cloud->lastDrawPath(), ccPointCloud::DrawPath::Cached);
	QVERIFY(c.onGpu());

	// the texture of the mesh is taken past the limit; the trim names the cloud
	h.context().drawingFlags = meshFlags;
	const QImage textured    = UncachedPicture(h, *grid.mesh);
	QVERIFY(GLTestHarness::DrawnFraction(textured) > 0.1);
	QCOMPARE(TextureDB().textureBytes(), FixtureTextureBytes);
	QVERIFY(EvictRequested(c.cloud->getUniqueID()));
	residency.endFrame();
	residency.releaseRequested(); // the end of the paint: the cloud gives back its buffers
	QVERIFY(!c.onGpu());

	// the next frames: the cloud draws from RAM; the texture still draws
	for (int frame = 0; frame < 2; ++frame)
	{
		residency.beginFrame();
		QVERIFY(c.draw(h));
		QCOMPARE(c.cloud->lastDrawPath(), ccPointCloud::DrawPath::Old);
		QVERIFY(!c.onGpu());
		h.context().drawingFlags = meshFlags;
		QVERIFY(UncachedPicture(h, *grid.mesh) == textured);
		QCOMPARE(TextureDB().textureBytes(), FixtureTextureBytes);
		residency.endFrame();
		residency.releaseRequested();
	}

	// positive control: with the texture released, the cloud is resident again
	ccMaterial::ReleaseTextures();
	residency.beginFrame();
	QVERIFY(c.draw(h));
	QCOMPARE(c.cloud->lastDrawPath(), ccPointCloud::DrawPath::Cached);
	QVERIFY(c.onGpu());
	residency.endFrame();
}

void TestMeshMaterialDraw::texturesAloneAboveBudgetLogOneLine()
{
	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}
	const BudgetScope scope; // the limit comes back, also after a failure

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeTexturedGrid(TriangleCount, 1, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture));
	grid.mesh->setName(QString());
	const std::uint64_t before = Budget().inUse();
	const std::uint64_t limit  = before + FixtureTextureBytes / 2;
	Budget().setLimit(limit);

	TextureLog   log;
	const QImage textured = UncachedPicture(h, *grid.mesh);
	QVERIFY(GLTestHarness::DrawnFraction(textured) > 0.1); // the texture draws
	QCOMPARE(TextureDB().textureBytes(), FixtureTextureBytes);
	QCOMPARE(log.lines.size(), 1);
	QCOMPARE(log.lines[0], QString("[GPU memory] textures alone use %1 bytes, above the budget %2").arg(FixtureTextureBytes).arg(limit));

	// no growth: no more line
	QVERIFY(UncachedPicture(h, *grid.mesh) == textured);
	QCOMPARE(log.lines.size(), 1);

	ccMaterial::ReleaseTextures();
}

void TestMeshMaterialDraw::twoTexturesAboveBudgetLogOneLine()
{
	GLTestHarness h;
	if (!h.create())
	{
		CC_GL_SKIP();
	}
	const BudgetScope scope; // the limit comes back, also after a failure

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeTexturedGrid(TriangleCount, 2, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture));
	grid.mesh->setName(QString());
	const std::uint64_t before = Budget().inUse();
	const std::uint64_t limit  = before + FixtureTextureBytes / 2;
	Budget().setLimit(limit);

	// two textures made in one draw: two growths, both above the limit, one line (at the first one)
	TextureLog log;
	QVERIFY(GLTestHarness::DrawnFraction(UncachedPicture(h, *grid.mesh)) > 0.1);
	QCOMPARE(TextureDB().textureBytes(), 2 * FixtureTextureBytes);
	QCOMPARE(log.lines.size(), 1);
	QCOMPARE(log.lines[0], QString("[GPU memory] textures alone use %1 bytes, above the budget %2").arg(FixtureTextureBytes).arg(limit));

	// positive control: the release takes the textures to the limit or below; the next change above it logs again
	ccMaterial::ReleaseTextures();
	QCOMPARE(TextureDB().textureBytes(), std::uint64_t(0));
	QVERIFY(GLTestHarness::DrawnFraction(UncachedPicture(h, *grid.mesh)) > 0.1);
	QCOMPARE(log.lines.size(), 2);

	ccMaterial::ReleaseTextures();
}

QTEST_MAIN(TestMeshMaterialDraw)
#include "TestMeshMaterialDraw.moc"
