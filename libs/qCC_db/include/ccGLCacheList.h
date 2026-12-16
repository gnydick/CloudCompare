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
#include <cstdint>
#include <functional>
#include <type_traits>
#include <utility>
#include <vector>

class ccHObject;

//! The list of the GPU stores of the process: the "Refresh GPU cache" command releases every store in it
/** A GPU store is a class that holds GL buffers: a GPU cache (of a cloud, a mesh, an octree), or the chunk VBOs of a
    cloud. A GL buffer of the fork is built only with a Seat (ccGLBufferSlot, ccGLListedBuffer), and only Listed makes
    a Seat. So a class that holds a GL buffer exists only as a Listed object, which is in the list (#273): the command
    reaches a store wherever its object is: in a DB, in a view (the sphere of the pivot symbol), or kept by the
    process for every draw (the arrow of a clip box, the marker of a label).

    The list is never destroyed, so an entry can leave it at any time of the process exit (a cache of a file-scope
    static object leaves after 'main' returns). A mutex guards the list: an entry may join and leave on any thread.
    Each function of the list holds the mutex for its whole call, so an entry that leaves on another thread waits for
    its end. The work of a release itself is GUI-thread work, as every use of a GPU store is.
**/
class QCC_DB_LIB_API ccGLCacheList
{
  public:
	//! The object whose GPU memory a store holds (compared only, never read through)
	class QCC_DB_LIB_API Owner
	{
	  public:
		//! No object
		Owner() = default;
		//! An entity (alive at this call): the number of its residency key (ccHObject::glResidencyKey, #267)
		/** Every class of one entity gives the same owner. A key is never made twice: an entity that is made at the
		    address of a gone one is another owner. A null entity is no object. **/
		explicit Owner(const ccHObject* entity);
		//! An object that is no ccHObject (an octree): its address, and the entity that shows it (alive at this call)
		/** The close of the view of 'shownBy' releases the stores of the object (ReleaseShownBy, #284): no store
		    of an object can be made with no entity whose view close reaches it. **/
		static Owner OfObject(const void* object, const ccHObject& shownBy);

		bool operator==(const Owner& other) const
		{
			return m_key == other.m_key && m_address == other.m_address && m_shownBy == other.m_shownBy;
		}
		bool operator!=(const Owner& other) const
		{
			return !(*this == other);
		}

	  private:
		friend class ccGLCacheList;
		//! The number of the residency key of an entity (0: no entity; no key is 0)
		std::uint64_t m_key = 0;
		//! The address of an object that is no entity (null: none)
		const void* m_address = nullptr;
		//! The number of the residency key of the entity that shows the object of 'm_address' (0: an entity, or no object)
		std::uint64_t m_shownBy = 0;

		//! The number of the residency key of the entity whose view close releases the store (0: none)
		std::uint64_t shownByKey() const
		{
			return m_key != 0 ? m_key : m_shownBy;
		}
	};

	//! The place of one store in the list
	/** A store does not hold one itself: Listed does. An entry alone gives no Seat, so it holds no GL buffer. **/
	class QCC_DB_LIB_API Entry
	{
	  public:
		//! Joins the list, with no owner and 0 bytes
		/** \param release see the other constructor **/
		explicit Entry(std::function<void()> release);
		//! Joins the list
		/** \param owner the object whose GPU memory the store holds
		    \param release releases every GPU buffer of the store. It makes no GL call and needs no current context.
		        It makes no entry, ends none, and calls no function of the list: the list holds its mutex while it
		        runs, and it stops the program (qFatal, in every build) at a callback that does.
		    \param bytes the bytes of GPU memory that the store holds now. The same rules as 'release'.
		 **/
		Entry(Owner owner, std::function<void()> release, std::function<std::size_t()> bytes);
		//! Leaves the list
		~Entry();

		Entry(const Entry&)            = delete;
		Entry& operator=(const Entry&) = delete;

	  private:
		friend class ccGLCacheList;
		const Owner                        m_owner;
		const std::function<void()>        m_release;
		const std::function<std::size_t()> m_bytes;
	};

	template <class Store>
	class Listed;

	//! The proof that its holder is a store of the list: a GL buffer of the fork is built only with one
	/** Only Listed makes one, for the constructor of its store. The store hands copies to its buffers. **/
	class Seat
	{
	  private:
		template <class Store>
		friend class Listed;
		// not defaulted: a defaulted one lets 'Seat{}' build a seat from any code (C++17 aggregate initialization)
		Seat()
		{
		}
	};

	//! A store of the class 'Store', in the list for its whole life: the only way to an object of a store class
	/** 'Store' is a class with:
	    - constructors whose first parameter is a Seat (so no other code can build one);
	    - a virtual destructor (so its owner can hold it by a pointer to 'Store');
	    - void releaseListed(): releases every GPU buffer of the store, and gives its bytes back to the budget.
	      No GL call, no current context needed; it makes no store and ends none;
	    - std::size_t listedBytes() const: the bytes of GPU memory that the store holds now. The same rules;
	    - Owner listedOwner() const: the object whose GPU memory the store holds.
	    The three functions can be protected: only the list calls them.

	    The store joins the list when every member of 'Store' is built, and leaves it before any of them goes: the
	    entry is the one member of this class, which is final. No store class has to place a member for that.
	**/
	template <class Store>
	class Listed final : public Store
	{
		static_assert(std::has_virtual_destructor<Store>::value, "a store class of ccGLCacheList has a virtual destructor");

	  public:
		//! Builds the store with a seat and 'args', then joins the list
		template <class... Args>
		explicit Listed(Args&&... args)
		    : Store(Seat(), std::forward<Args>(args)...)
		    , m_entry(
		          this->listedOwner(),
		          [this]()
		          { this->releaseListed(); },
		          [this]()
		          { return this->listedBytes(); })
		{
		}

	  private:
		Entry m_entry;
	};

	//! Releases every store of the list (the "Refresh GPU cache" command). No GL call, no current context needed.
	/** The next draw of each object builds its buffers again. Call it from the GUI thread.
	    \return the number of entries of the list
	 **/
	static std::size_t ReleaseAll();

	//! Releases the stores of these owners, and no other (the "Reset all VBOs" command: the clouds of the DB tree)
	/** As ReleaseAll for those stores. An entry with no owner is never one of them.
	    \return the bytes freed: for each store, the bytes held before its release minus the bytes held after it
	 **/
	[[nodiscard]] static std::size_t ReleaseOwnedBy(const std::vector<Owner>& owners);

	//! Releases the stores that an entity shows, and no other: the stores that it owns, and those of the objects
	//! that it shows (Owner::OfObject). The removal of an entity from its view calls it (ccHObject::removeFromDisplay, #284)
	/** As ReleaseAll for those stores. An entry with no owner is never one of them.
	    \return the bytes freed, as ReleaseOwnedBy
	 **/
	static std::size_t ReleaseShownBy(const ccHObject& entity);

	//! Releases the stores that these entities show, and no other (the "Reset all VBOs" command: the clouds of the
	//! DB tree, with the octree of each, #299). The rule of ReleaseShownBy, in one pass over the list for all of them
	/** A null entity shows no store.
	    \return the bytes freed, as ReleaseOwnedBy
	 **/
	[[nodiscard]] static std::size_t ReleaseShownBy(const std::vector<const ccHObject*>& entities);

	//! The bytes of GPU memory that the stores of the list hold now
	static std::size_t BytesHeld();

	//! Number of entries in the list
	static std::size_t Count();

	ccGLCacheList() = delete;

  private:
	//! Releases the stores whose owner is 'wanted', with the access to the list that the caller holds
	/** The one release of a selection of stores (ReleaseOwnedBy, ReleaseShownBy).
	    \param entries the entries, from Access::listForCallbacksOf
	    \return the bytes freed: for each store, the bytes held before its release minus the bytes held after it
	 **/
	static std::size_t ReleaseSelected(const std::vector<Entry*>& entries, const std::function<bool(const Owner&)>& wanted);
};
