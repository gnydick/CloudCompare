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

// Clouds and point counts shared by the tests of the cloud draw paths

// qCC_db
#include <ccChunk.h>
#include <ccGenericPointCloud.h>
#include <ccPointCloud.h>
#include <ccPointCloudLOD.h>
#include <ccScalarField.h>

// CCCoreLib
#include <CCConst.h>

// Qt
#include <QString>

// System
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>

namespace CloudFixtures
{
	//! The order of the points of MakeCloud
	enum class PointOrder
	{
		Random, //!< each point anywhere in the box: every block of ccChunk::SIZE points spreads over the whole box
		Scan    //!< along a Z-order walk of a grid in XY (as a scanner sweeps): a block of points holds a compact part of the box
	};

	//! Name of an order, as a program prints it
	inline const char* PointOrderName(PointOrder order)
	{
		switch (order)
		{
		case PointOrder::Random:
			return "random";
		case PointOrder::Scan:
			return "scan";
		}
		return "unknown";
	}

	//! Side of the grid of PointOrder::Scan, in cells (a power of 2: the Z-order walk covers the square)
	constexpr unsigned ScanGridSide = 1024;

	//! The cell (column, row) of point 'index' of 'count' in PointOrder::Scan
	/** The points share the ScanGridSide x ScanGridSide cells evenly, in index order: point i is in cell
	    floor(i x cells / count) of the Z-order walk (the even bits of the cell number are the column, the odd bits the row).
	**/
	inline void ScanCell(unsigned index, unsigned count, unsigned& column, unsigned& row)
	{
		constexpr std::uint64_t Cells = static_cast<std::uint64_t>(ScanGridSide) * ScanGridSide;
		const std::uint64_t     cell  = static_cast<std::uint64_t>(index) * Cells / count;
		column                        = 0;
		row                           = 0;
		for (unsigned bit = 0; (1u << bit) < ScanGridSide; ++bit)
		{
			column |= static_cast<unsigned>((cell >> (2 * bit)) & 1u) << bit;
			row |= static_cast<unsigned>((cell >> (2 * bit + 1)) & 1u) << bit;
		}
	}

	//! A cloud with points, RGB colors, normals and one SF (displayed), nothing shown
	/** The points spread over a box of 10 x 10 x 1 (deterministic), so the points land all over the image.
	    PointOrder::Scan: point i lies at random inside its cell of ScanCell (the cells split the 10 x 10 square).
	    No name: no PNG file.
	    \return null if an allocation fails
	**/
	inline std::unique_ptr<ccPointCloud> MakeCloud(unsigned count, PointOrder order = PointOrder::Random)
	{
		auto cloud = std::make_unique<ccPointCloud>(QString());
		if (!cloud->reserve(count) || !cloud->reserveTheRGBTable() || !cloud->reserveTheNormsTable())
		{
			return nullptr;
		}
		std::uint32_t state = 12345u;
		auto          next  = [&state]()
		{
			state = state * 1664525u + 1013904223u;
			return static_cast<double>(state >> 8) / static_cast<double>(1u << 24);
		};
		for (unsigned i = 0; i < count; ++i)
		{
			switch (order)
			{
			case PointOrder::Random:
				cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(10.0 * next()),
				                          static_cast<PointCoordinateType>(10.0 * next()),
				                          static_cast<PointCoordinateType>(next())));
				break;
			case PointOrder::Scan:
			{
				unsigned column = 0;
				unsigned row    = 0;
				ScanCell(i, count, column, row);
				// one draw per statement: the order of the draws is the same with every compiler
				const double x = 10.0 * (column + next()) / ScanGridSide;
				const double y = 10.0 * (row + next()) / ScanGridSide;
				const double z = next();
				cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(x), static_cast<PointCoordinateType>(y), static_cast<PointCoordinateType>(z)));
				break;
			}
			}
			cloud->addColor(ccColor::Rgb(static_cast<ColorCompType>(64 + i % 192), static_cast<ColorCompType>(i % 251), static_cast<ColorCompType>(255 - i % 200)));
			CCVector3 n(static_cast<PointCoordinateType>(next() - 0.5), static_cast<PointCoordinateType>(next() - 0.5), 1);
			n.normalize();
			cloud->addNorm(n);
		}
		const int index = cloud->addScalarField("sf");
		if (index < 0)
		{
			return nullptr;
		}
		ccScalarField::Shared sf = cloud->getCCScalarField(index);
		for (unsigned i = 0; i < count; ++i)
		{
			sf->setValue(i, static_cast<ScalarType>((i * 7919u) % 1000u));
		}
		sf->computeMinAndMax();
		cloud->setCurrentDisplayedScalarField(index);
		return cloud;
	}

	//! A cloud that tells whether its LOD structure is being built (the state is not public in ccPointCloud)
	class LODBuildProbeCloud : public ccPointCloud
	{
	  public:
		explicit LODBuildProbeCloud(const QString& name = QString())
		    : ccPointCloud(name)
		{
		}

		//! Whether the build thread of the LOD structure runs its build now
		/** The states of a build go one way: not initialized, under construction, initialized. True before and after
		    a draw means true during the draw.
		**/
		bool lodUnderConstruction() const
		{
			return m_lod && m_lod->isUnderConstruction();
		}
	};

	//! A cloud of points in a cube, with a chosen number of points in each of the 8 octants of the cube
	/** The cube has its low corner at 'origin' and the side 'side'. Each corner of the cube is a point of the cloud (the
	    first point of its octant), so the box of the cloud is the cube, and the octree of the cloud splits it at its mid planes:
	    the 8 cells of octree level 1 are the 8 octants, with the point counts given.
	    The other points of an octant lie at random (deterministic) inside it, 2 % of the side or more away from the mid
	    planes and from the faces of the cube.
	    Octant o: bit 0 is the high half in X, bit 1 in Y, bit 2 in Z. Points only: no color, no normal, no SF.
	    \tparam Cloud the class of the cloud (ccPointCloud, or a class of a test that derives from it)
	    \param pointsPerOctant the number of points of each octant, 1 or more (the corner)
	    \return null if an octant has no point, or if an allocation fails
	**/
	template <class Cloud = ccPointCloud>
	std::unique_ptr<Cloud> MakeOctantCloud(const std::array<unsigned, 8>& pointsPerOctant, const CCVector3& origin, PointCoordinateType side)
	{
		unsigned count = 0;
		for (unsigned octantCount : pointsPerOctant)
		{
			if (octantCount == 0)
			{
				return nullptr;
			}
			count += octantCount;
		}
		auto cloud = std::make_unique<Cloud>(QString());
		if (!cloud->reserve(count))
		{
			return nullptr;
		}
		std::uint32_t state = 24680u;
		auto          next  = [&state]()
		{
			state = state * 1664525u + 1013904223u;
			return static_cast<double>(state >> 8) / static_cast<double>(1u << 24);
		};
		for (unsigned octant = 0; octant < 8; ++octant)
		{
			const bool high[3] = {(octant & 1u) != 0, (octant & 2u) != 0, (octant & 4u) != 0};
			// the corner of the cube in this octant
			cloud->addPoint(origin + CCVector3(high[0] ? side : 0, high[1] ? side : 0, high[2] ? side : 0));
			for (unsigned i = 1; i < pointsPerOctant[octant]; ++i)
			{
				// each coordinate in [0.02, 0.48] of the side (low half) or in [0.52, 0.98] (high half)
				// one draw per statement: the order of the draws is the same with every compiler
				const double x = (high[0] ? 0.52 : 0.02) + 0.46 * next();
				const double y = (high[1] ? 0.52 : 0.02) + 0.46 * next();
				const double z = (high[2] ? 0.52 : 0.02) + 0.46 * next();
				cloud->addPoint(origin + CCVector3(static_cast<PointCoordinateType>(x * side), static_cast<PointCoordinateType>(y * side), static_cast<PointCoordinateType>(z * side)));
			}
		}
		return cloud;
	}

	//! Number of points that a decimated draw sends: floor(block size / step) for each block of 65,536
	inline std::uint64_t DecimatedPointCount(unsigned count, unsigned decimStep)
	{
		std::uint64_t total = 0;
		for (unsigned start = 0; start < count; start += ccChunk::SIZE)
		{
			const unsigned block = std::min<unsigned>(ccChunk::SIZE, count - start);
			total += block / decimStep;
		}
		return total;
	}

	//! Number of blocks of 65,536 of a cloud
	inline std::uint64_t BlockCount(unsigned count)
	{
		return (static_cast<std::uint64_t>(count) + ccChunk::SIZE - 1) / ccChunk::SIZE;
	}

	//! Hides the points whose index modulo 3 is 'hiddenRest', shows the others
	/** A write through the non-const getter, as the segment tool does (it touches the visibility stamp).
	    \return false when the visibility table cannot be made
	**/
	inline bool HideEveryThird(ccPointCloud& cloud, unsigned hiddenRest)
	{
		if (!cloud.isVisibilityTableInstantiated() && !cloud.resetVisibilityArray())
		{
			return false;
		}
		ccGenericPointCloud::VisibilityTableType& visibility = cloud.getTheVisibilityArray();
		for (unsigned i = 0; i < cloud.size(); ++i)
		{
			visibility[i] = (i % 3 == hiddenRest) ? CCCoreLib::POINT_HIDDEN : CCCoreLib::POINT_VISIBLE;
		}
		return true;
	}

	//! Number of visible points among those that a draw of step 'decimStep' sends, the points i % 3 == hiddenRest hidden
	/** The points of the draw (the old path's stride draw): per block of ccChunk::SIZE, the first floor(size / step) points
	    of step 'decimStep' (as DecimatedPointCount). Counted from the rule of HideEveryThird, not from the code under test.
	**/
	inline std::uint64_t VisibleSent(unsigned count, unsigned hiddenRest, unsigned decimStep)
	{
		std::uint64_t total = 0;
		for (unsigned start = 0; start < count; start += ccChunk::SIZE)
		{
			const unsigned block = std::min<unsigned>(ccChunk::SIZE, count - start);
			for (unsigned k = 0; k < block / decimStep; ++k)
			{
				total += ((start + k * decimStep) % 3 != hiddenRest) ? 1 : 0;
			}
		}
		return total;
	}
} // namespace CloudFixtures
