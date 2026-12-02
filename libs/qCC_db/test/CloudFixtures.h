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
#include <ccScalarField.h>

// CCCoreLib
#include <CCConst.h>

// Qt
#include <QString>

// System
#include <algorithm>
#include <cstdint>
#include <memory>

namespace CloudFixtures
{
	//! A cloud with points, RGB colors, normals and one SF (displayed), nothing shown
	/** The points spread over a box of 10 x 10 x 1 (deterministic), so the points land all over the image.
	    No name: no PNG file.
	    \return null if an allocation fails
	**/
	inline std::unique_ptr<ccPointCloud> MakeCloud(unsigned count)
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
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(10.0 * next()),
			                          static_cast<PointCoordinateType>(10.0 * next()),
			                          static_cast<PointCoordinateType>(next())));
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
