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

#include "qCC_db.h"

// System
#include <cstddef>
#include <functional>

//! The list of the GPU caches of the process: the "Refresh GPU cache" command releases every cache in it
/** A GPU cache class holds an Entry as its last member. The cache is then in the list from the end of its
    construction to the start of the destruction of its members, with no call to make. So the command reaches a
    cache wherever its object is: in a DB, in a view (the sphere of the pivot symbol), or kept by the process for
    every draw (the arrow of a clip box, the marker of a label).

    The list is never destroyed, so an entry can leave it at any time of the process exit (a cache of a file-scope
    static object leaves after 'main' returns). A mutex guards the list: an entry may join and leave on any thread.
    ReleaseAll holds the mutex for the whole call, so an entry that leaves on another thread waits for its end.
    The work of a release itself is GUI-thread work, as every use of a GPU cache is.
**/
class QCC_DB_LIB_API ccGLCacheList
{
  public:
	//! The place of one cache in the list
	class QCC_DB_LIB_API Entry
	{
	  public:
		//! Joins the list
		/** \param release releases every GPU buffer of the cache. It makes no GL call, needs no current context, and
		        makes no cache and deletes none (ReleaseAll holds the mutex of the list while it runs).
		 **/
		explicit Entry(std::function<void()> release);
		//! Leaves the list
		~Entry();

		Entry(const Entry&)            = delete;
		Entry& operator=(const Entry&) = delete;

	  private:
		friend class ccGLCacheList;
		const std::function<void()> m_release;
	};

	//! Releases every cache of the list (the "Refresh GPU cache" command). No GL call, no current context needed.
	/** The next draw of each object builds its buffers again. Call it from the GUI thread.
	    \return the number of caches of the list
	 **/
	static std::size_t ReleaseAll();

	//! Number of caches in the list
	static std::size_t Count();

	ccGLCacheList() = delete;
};
