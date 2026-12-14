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

#include "../include/ccGLObjectPriority.h"

// Local
#include "../include/ccHObject.h"

// Qt
#include <QMetaType>
#include <QVariant>

namespace
{
	const QString RankKey = QStringLiteral("gpuRank");

	//! The largest magnitude of a good rank: a rank at the int64 limits would stop bottomRank() or topRank() there,
	//! and the next new objects would tie (#112 M8). Only a hand-made file holds such a rank.
	constexpr qlonglong RankBound = 1ll << 62;

	//! Whether the value holds an integer type (a string or a double is not one, even when it converts)
	bool IsInteger(const QVariant& value)
	{
		switch (value.typeId())
		{
		case QMetaType::Int:
		case QMetaType::UInt:
		case QMetaType::LongLong:
		case QMetaType::ULongLong:
		case QMetaType::Short:
		case QMetaType::UShort:
		case QMetaType::Char:
		case QMetaType::SChar:
		case QMetaType::UChar:
			return true;
		default:
			return false;
		}
	}

	//! Writes the rank and notes it in the residency
	void WriteRank(ccHObject& object, ccGLMemoryResidency& residency, std::int64_t rank)
	{
		object.setMetaData(RankKey, QVariant(static_cast<qlonglong>(rank)));
		residency.setRankOf(object.glResidencyKey(), rank);
	}
} // namespace

std::int64_t ccGLRankOf(ccHObject& object, ccGLMemoryResidency& residency)
{
	const QVariant value = object.getMetaData(RankKey);
	bool           ok    = false;
	// a ULongLong above the int64 range does not convert: it goes to the bottom too
	const qlonglong rank = IsInteger(value) ? value.toLongLong(&ok) : 0;
	if (ok && !(value.typeId() == QMetaType::ULongLong && value.toULongLong() > static_cast<qulonglong>(INT64_MAX))
	    && rank >= -RankBound && rank <= RankBound
	    && !residency.rankTakenByOther(rank, object.glResidencyKey()))
	{
		residency.noteRank(rank);
		return rank;
	}
	const std::int64_t bottom = residency.bottomRank();
	WriteRank(object, residency, bottom);
	return bottom;
}

void ccGLMoveToTop(ccHObject& object, ccGLMemoryResidency& residency)
{
	WriteRank(object, residency, residency.topRank());
}

void ccGLMoveToBottom(ccHObject& object, ccGLMemoryResidency& residency)
{
	WriteRank(object, residency, residency.bottomRank());
}

void ccGLSetRankOrder(const std::vector<ccHObject*>& ordered, ccGLMemoryResidency& residency)
{
	qlonglong rank = 1;
	for (ccHObject* object : ordered)
	{
		if (object)
		{
			WriteRank(*object, residency, rank);
			++rank;
		}
	}
}
