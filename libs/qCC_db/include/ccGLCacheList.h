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
class QOpenGLContext;
class QOpenGLContextGroup;

//! The list of the GPU stores of the process: the "Refresh GPU cache" command releases every store in it
/** A GPU store is a class that holds GL buffers: a GPU cache (of a cloud, a mesh, an octree), or the chunk VBOs of a
    cloud. A GL buffer of the fork is built only with a Seat (ccGLBufferSlot, ccGLListedBuffer), and only Listed makes
    a Seat. So a class that holds a GL buffer exists only as a Listed object, which is in the list (#273): the command
    reaches a store wherever its object is: in a DB, in a view (the sphere of the pivot symbol), or kept by the
    process for every draw (the arrow of a clip box, the marker of a label).

    The end of a GL share group releases the stores that hold a buffer of it (#262), with no call from any code: each
    GL buffer of a store has a BufferMark, which counts the buffer in its share group and makes the list watch the
    end of that group (QOpenGLContext::aboutToBeDestroyed of its last context). So a store is released at the end of
    its contexts because it holds a buffer, wherever its object is and whatever code ends the context.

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
		    address of a gone one is another owner (#262). A null entity is no object. **/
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

	class Groups;
	template <class Store>
	class Listed;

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
		template <class Store>
		friend class Listed;
		//! The entry of a store of Listed: the end of a share group releases it when 'groups' holds that group
		Entry(Owner owner, std::function<void()> release, std::function<std::size_t()> bytes, const Groups& groups);

		const Owner                        m_owner;
		const std::function<void()>        m_release;
		const std::function<std::size_t()> m_bytes;
		//! The groups of the store (null: an entry with no store, which holds no GL buffer)
		const Groups* const                m_groups = nullptr;
	};

	template <class Store>
	class Listed;
	class BufferMark;

	//! The GL share groups in which one store holds buffers now, with the number of its buffers in each
	/** One per store: Listed owns it. Only the marks of the buffers of the store write it (BufferMark), and only
	    the list reads it, at the end of a share group. A group is compared only, never read through.
	    GL thread only, as the buffers. **/
	class QCC_DB_LIB_API Groups
	{
	  public:
		Groups()                         = default;
		Groups(const Groups&)            = delete;
		Groups& operator=(const Groups&) = delete;

		//! Whether the store holds a buffer of this group
		bool holds(const QOpenGLContextGroup* group) const;

	  private:
		friend class BufferMark;
		void add(const QOpenGLContextGroup* group);
		void remove(const QOpenGLContextGroup* group);

		std::vector<std::pair<const QOpenGLContextGroup*, std::size_t>> m_buffers;
	};

	//! The proof that its holder is a store of the list: a GL buffer of the fork is built only with one
	/** Only Listed makes one, for the constructor of its store. The store hands copies to its buffers.
	    It names the groups of its store: a buffer built with it counts for that store (BufferMark). **/
	class Seat
	{
	  private:
		template <class Store>
		friend class Listed;
		friend class BufferMark;
		// no default constructor: a seat is of one store
		explicit Seat(Groups& groups)
		    : m_groups(&groups)
		{
		}
		Groups* m_groups;
	};

	//! The mark of one GL buffer of a store: while the buffer exists, its store is one that the end of its share group releases
	/** The two classes that hold a GL buffer of the fork (ccGLBufferSlot, ccGLListedBuffer) each have one mark per
	    buffer, built with the seat of their store. They call built() at each creation of the GL buffer and ended()
	    at each destruction; the destructor of the mark calls ended(). GL thread only, as the buffers. **/
	class QCC_DB_LIB_API BufferMark
	{
	  public:
		explicit BufferMark(Seat seat);
		~BufferMark();

		BufferMark(const BufferMark&)            = delete;
		BufferMark& operator=(const BufferMark&) = delete;

		//! The GL buffer was created in the current context: it counts in the share group of that context,
		//! and the list watches the end of that group
		void built();
		//! The GL buffer was destroyed (no effect with no buffer counted)
		void ended();

	  private:
		Groups* const              m_groups;
		//! The share group of the buffer (null: no buffer counted)
		const QOpenGLContextGroup* m_group = nullptr;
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
	    The groups of the store (Groups) are the first base class: they exist before the first buffer of the store
	    and after its last one.
	**/
	template <class Store>
	class Listed final : private Groups
	    , public Store
	{
		static_assert(std::has_virtual_destructor<Store>::value, "a store class of ccGLCacheList has a virtual destructor");

	  public:
		//! Builds the store with a seat and 'args', then joins the list
		template <class... Args>
		explicit Listed(Args&&... args)
		    : Store(Seat(static_cast<Groups&>(*this)), std::forward<Args>(args)...)
		    , m_entry(
		          this->listedOwner(),
		          [this]()
		          { this->releaseListed(); },
		          [this]()
		          { return this->listedBytes(); },
		          static_cast<const Groups&>(*this))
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

	//! The bytes of GPU memory that the stores of the list hold now
	static std::size_t BytesHeld();

	//! Number of entries in the list
	static std::size_t Count();

	ccGLCacheList() = delete;

  private:
	//! Makes the list watch the end of the share group of a context (no effect for a group that it watches)
	static void WatchGroupOf(QOpenGLContext* context);
	//! A watched context ends: the watch goes to another context of its share group, or, for the last one, the
	//! stores that hold a buffer of the group are released
	static void WatchedContextEnds(QOpenGLContext* context);
	//! Releases the stores that hold a buffer of a share group. No GL call, no current context needed.
	static void ReleaseStoresOf(const QOpenGLContextGroup* group);
	//! Releases the stores whose owner is 'wanted', with the access to the list that the caller holds
	/** The one release of a selection of stores (ReleaseOwnedBy, ReleaseShownBy).
	    \param entries the entries, from Access::listForCallbacksOf
	    \return the bytes freed: for each store, the bytes held before its release minus the bytes held after it
	 **/
	static std::size_t ReleaseSelected(const std::vector<Entry*>& entries, const std::function<bool(const Owner&)>& wanted);
};
