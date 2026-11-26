#pragma once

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
#include <ccAdvancedTypes.h>
#include <ccMesh.h>
#include <ccPointCloud.h>
#include <ccScalarField.h>
#include <ccSubMesh.h>

// System
#include <limits>
#include <memory>

//! Test meshes shared by the mesh buffer tests
namespace MeshFixtures
{
	//! Number of quads per grid row
	constexpr unsigned GridWidth = 256;
	//! Number of entries of the per-triangle normals table
	constexpr unsigned TriNormalCount = 97;
	//! Number of entries of the texture coordinates table
	constexpr unsigned TexCoordCount = 61;

	//! A grid mesh with every source of the mesh buffers
	/** Members are destroyed in reverse order: the sub-mesh first, then the mesh (which owns the cloud).
	 **/
	struct Grid
	{
		//! The mesh. It owns the cloud (a child).
		std::unique_ptr<ccMesh> mesh;
		//! The vertices: points, RGBA colors, normals and one scalar field
		ccPointCloud* cloud = nullptr;
		//! The scalar field of the cloud (also the displayed one)
		ccScalarField* sf = nullptr;
		//! Sub-mesh of every third triangle of the mesh (0, 3, 6...)
		std::unique_ptr<ccSubMesh> sub;
	};

	//! Builds a grid mesh of 'triangleCount' triangles with shared vertices
	/** Vertices: RGBA colors, compressed normals (all codes above 0) and one scalar field (no NaN value).
	    Triangles: per-triangle normals (every 11th triangle has one index at -1)
	    and texture coordinates (no coordinate is 0; every 13th triangle has one index at -1).
	    \return false if an allocation fails (the caller asserts it)
	**/
	inline bool MakeGrid(unsigned triangleCount, Grid& grid)
	{
		const unsigned quadCount   = (triangleCount + 1) / 2;
		const unsigned rowCount    = (quadCount + GridWidth - 1) / GridWidth;
		const unsigned vertexCount = (GridWidth + 1) * (rowCount + 1);

		// vertices
		ccPointCloud* cloud = new ccPointCloud("grid.vertices");
		grid.mesh           = std::make_unique<ccMesh>(cloud);
		grid.mesh->setName("grid");
		grid.mesh->addChild(cloud);
		grid.cloud = cloud;

		if (!cloud->reserve(vertexCount) || !cloud->reserveTheRGBTable() || !cloud->reserveTheNormsTable())
		{
			return false;
		}
		for (unsigned i = 0; i < vertexCount; ++i)
		{
			const unsigned x = i % (GridWidth + 1);
			const unsigned y = i / (GridWidth + 1);
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(x),
			                          static_cast<PointCoordinateType>(y),
			                          static_cast<PointCoordinateType>((i * 7u) % 5u)));
			cloud->addColor(ccColor::Rgba(static_cast<ColorCompType>(i % 251u),
			                              static_cast<ColorCompType>((i * 3u) % 253u),
			                              static_cast<ColorCompType>((i * 5u) % 239u),
			                              static_cast<ColorCompType>(1u + i % 255u)));
			cloud->addNormIndex(1u + (i * 37u) % 65521u);
		}

		// scalar field
		const int sfIndex = cloud->addScalarField("grid.sf");
		if (sfIndex < 0)
		{
			return false;
		}
		grid.sf = cloud->getCurrentDisplayedScalarField().get();
		if (!grid.sf)
		{
			cloud->setCurrentDisplayedScalarField(sfIndex);
			grid.sf = cloud->getCurrentDisplayedScalarField().get();
		}
		if (!grid.sf || grid.sf->size() != vertexCount)
		{
			return false;
		}
		for (unsigned i = 0; i < vertexCount; ++i)
		{
			grid.sf->setValue(i, static_cast<ScalarType>((i * 11u) % 1009u));
		}
		grid.sf->computeMinAndMax();

		// triangles
		if (triangleCount != 0 && !grid.mesh->reserve(triangleCount))
		{
			return false;
		}
		for (unsigned t = 0; t < triangleCount; ++t)
		{
			const unsigned quad = t / 2;
			const unsigned v00  = (quad / GridWidth) * (GridWidth + 1) + quad % GridWidth;
			const unsigned v10  = v00 + 1;
			const unsigned v01  = v00 + GridWidth + 1;
			const unsigned v11  = v01 + 1;
			if (t % 2 == 0)
			{
				grid.mesh->addTriangle(v00, v10, v11);
			}
			else
			{
				grid.mesh->addTriangle(v00, v11, v01);
			}
		}

		if (triangleCount != 0)
		{
			// per-triangle normals
			NormsIndexesTableType::Shared triNormals = std::make_shared<NormsIndexesTableType>();
			if (!triNormals->reserveSafe(TriNormalCount))
			{
				return false;
			}
			for (unsigned i = 0; i < TriNormalCount; ++i)
			{
				triNormals->emplace_back(static_cast<CompressedNormType>(1000u + i * 3u));
			}
			grid.mesh->setTriNormsTable(triNormals);
			if (!grid.mesh->reservePerTriangleNormalIndexes())
			{
				return false;
			}
			for (unsigned t = 0; t < triangleCount; ++t)
			{
				const int i1 = static_cast<int>(t % TriNormalCount);
				const int i2 = static_cast<int>((t + 1) % TriNormalCount);
				const int i3 = (t % 11u == 5u ? -1 : static_cast<int>((t + 2) % TriNormalCount));
				grid.mesh->addTriangleNormalIndexes(i1, i2, i3);
			}

			// texture coordinates
			TextureCoordsContainer::Shared texCoords = std::make_shared<TextureCoordsContainer>();
			if (!texCoords->reserveSafe(TexCoordCount))
			{
				return false;
			}
			for (unsigned i = 0; i < TexCoordCount; ++i)
			{
				texCoords->emplace_back(TexCoords2D(0.25f + static_cast<float>(i), 0.5f + static_cast<float>(i) * 2.0f));
			}
			grid.mesh->setTexCoordinatesTable(texCoords);
			if (!grid.mesh->reservePerTriangleTexCoordIndexes())
			{
				return false;
			}
			for (unsigned t = 0; t < triangleCount; ++t)
			{
				const int i1 = static_cast<int>(t % TexCoordCount);
				const int i2 = (t % 13u == 7u ? -1 : static_cast<int>((t + 1) % TexCoordCount));
				const int i3 = static_cast<int>((t + 2) % TexCoordCount);
				grid.mesh->addTriangleTexCoordIndexes(i1, i2, i3);
			}
		}

		// sub-mesh of every third triangle
		grid.sub = std::make_unique<ccSubMesh>(grid.mesh.get());
		for (unsigned t = 0; t < triangleCount; t += 3)
		{
			if (!grid.sub->addTriangleIndex(t))
			{
				return false;
			}
		}

		return grid.mesh->size() == triangleCount
		       && cloud->size() == vertexCount
		       && cloud->hasColors()
		       && cloud->hasNormals()
		       && (triangleCount == 0 || (grid.mesh->hasTriNormals() && grid.mesh->hasPerTriangleTexCoordIndexes()))
		       && grid.sub->size() == (triangleCount + 2) / 3;
	}

	//! How the displayed SF of a grid hides values
	enum class SFHiding
	{
		None,       //!< no hidden value: grey display on
		NaN,        //!< every 5th vertex has a NaN value
		BelowStart, //!< the values below the middle of the range
		AboveStop,  //!< the values above the middle of the range
		All,        //!< every value is NaN
	};

	//! Sets the hidden values of the displayed SF of a grid (grey display off, except for None)
	/** \return false when the SF does not say what the hiding asks (mayHaveHiddenValues)
	 **/
	inline bool HideSFValues(Grid& grid, SFHiding hiding)
	{
		ccScalarField& sf = *grid.sf;
		if (hiding == SFHiding::NaN || hiding == SFHiding::All)
		{
			for (unsigned i = 0; i < sf.size(); ++i)
			{
				if (hiding == SFHiding::All || i % 5u == 0)
				{
					sf.setValue(i, std::numeric_limits<ScalarType>::quiet_NaN());
				}
			}
			sf.computeMinAndMax();
		}
		sf.showNaNValuesInGrey(hiding == SFHiding::None);

		const ScalarType middle = sf.displayRange().min() + (sf.displayRange().max() - sf.displayRange().min()) / 2;
		if (hiding == SFHiding::BelowStart)
		{
			sf.setMinDisplayed(middle);
		}
		else if (hiding == SFHiding::AboveStop)
		{
			sf.setMaxDisplayed(middle);
		}
		return sf.mayHaveHiddenValues() == (hiding != SFHiding::None);
	}
} // namespace MeshFixtures
