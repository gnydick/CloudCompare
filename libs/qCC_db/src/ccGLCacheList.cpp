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

#include "../include/ccGLCacheList.h"

// System
#include <algorithm>
#include <iterator>
#include <mutex>
#include <utility>
#include <vector>

namespace
{
	//! The entries of the process, and the mutex that guards them
	struct Entries
	{
		std::mutex                         mutex;
		std::vector<ccGLCacheList::Entry*> list;
	};

	Entries& ProcessEntries()
	{
		// never destroyed, as ccGLProcessMemoryResidency: file-scope statics of qCC_db and of the plugins own meshes
		// (a label marker, a clip box arrow, a plane normal). Their caches leave this list after 'main' returns, in an
		// order that no code here controls. The leak is one object, freed by the process exit
		static Entries* const entries = new Entries;
		return *entries;
	}
} // namespace

ccGLCacheList::Entry::Entry(std::function<void()> release)
    : m_release(std::move(release))
{
	Entries&                          entries = ProcessEntries();
	const std::lock_guard<std::mutex> lock(entries.mutex);
	entries.list.push_back(this);
}

ccGLCacheList::Entry::~Entry()
{
	Entries&                          entries = ProcessEntries();
	const std::lock_guard<std::mutex> lock(entries.mutex);
	// the newest entries are at the end, and they are the ones that leave most often
	const auto it = std::find(entries.list.rbegin(), entries.list.rend(), this);
	if (it != entries.list.rend())
	{
		entries.list.erase(std::next(it).base());
	}
}

std::size_t ccGLCacheList::ReleaseAll()
{
	Entries&                          entries = ProcessEntries();
	const std::lock_guard<std::mutex> lock(entries.mutex);
	for (const Entry* entry : entries.list)
	{
		if (entry->m_release)
		{
			entry->m_release();
		}
	}
	return entries.list.size();
}

std::size_t ccGLCacheList::Count()
{
	Entries&                          entries = ProcessEntries();
	const std::lock_guard<std::mutex> lock(entries.mutex);
	return entries.list.size();
}
