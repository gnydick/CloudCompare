// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// #          COPYRIGHT: EDF R&D / TELECOM ParisTech (ENST-TSI)             #
// #                                                                        #
// ##########################################################################

#include "../include/ccMaterialDB.h"

// System
#include <cassert>

ccMaterialDB::GLTextures::GLTextures()
    : m_reservation(ccGLProcessMemoryResidency()) // an object of its own in the residency (a new key, #267); pinned: in no list
{
	m_reservation.setPinned(true);
}

QSharedPointer<QOpenGLTexture> ccMaterialDB::GLTextures::get(const QString& name) const
{
	const auto it = m_entries.constFind(name);
	return it != m_entries.constEnd() ? it->texture : nullptr;
}

void ccMaterialDB::GLTextures::set(const QString& name, QSharedPointer<QOpenGLTexture> texture, bool counted)
{
	// the GL texture: width x height x 4 bytes (B-4, #122)
	const std::uint64_t bytes = (counted && texture) ? static_cast<std::uint64_t>(texture->width()) * static_cast<std::uint64_t>(texture->height()) * 4 : 0;
	m_entries[name]           = Entry{std::move(texture), bytes}; // one entry per name: a texture set again replaces its count
	recount();
}

void ccMaterialDB::GLTextures::remove(const QString& name)
{
	if (m_entries.remove(name) != 0)
	{
		recount();
	}
}

void ccMaterialDB::GLTextures::clear()
{
	if (!m_entries.isEmpty())
	{
		m_entries.clear();
		recount();
	}
}

void ccMaterialDB::GLTextures::recount()
{
	std::uint64_t total = 0;
	for (const Entry& entry : m_entries)
	{
		total += entry.bytes;
	}
	const std::uint64_t held = m_reservation.bytes();
	if (total == held)
	{
		return; // no budget call: a texture without a count (the normal LUT) changes nothing
	}

	// pinned: always taken (fitsNow); a growth makes the residency name buffer holders down to the limit
	const ccGLReserveResult result = m_reservation.reserveFor(total);
	assert(result == ccGLReserveResult::Taken);
	(void)result;

	// one line at the change from "at or below the limit" to "above the limit" (every buffer holder is a target then;
	// the textures stay). The flag clears when the total falls to the limit or below
	const std::uint64_t limit      = m_reservation.budget().limit();
	const bool          aboveLimit = total > limit;
	if (aboveLimit && !m_aboveLimit)
	{
		ccLog::Warning(QString("[GPU memory] textures alone use %1 bytes, above the budget %2").arg(total).arg(limit));
	}
	m_aboveLimit = aboveLimit;
}
