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

// Local
#include "../include/ccHObject.h"

// Qt
#include <QMetaObject>
#include <QObject>
#include <QOpenGLContext>
#include <QOpenGLContextGroup>
#include <QtGlobal>

// System
#include <algorithm>
#include <iterator>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
	//! The function of the list whose callbacks run now on this thread (null: none)
	thread_local const char* s_callbacksOf = nullptr;

	//! The entries of the process. Only an Access reads them
	class Entries
	{
	  public:
		//! The one way to the entries: it holds the mutex of the list for its life
		/** A callback of the list runs with the mutex held. A callback that builds or ends an entry, or calls a
		    function of the list, would wait for itself: the GUI would hang, with no text. No code can take the mutex
		    without the check below, in every build: such a callback stops the program with a text that names it. **/
		class Access
		{
		  public:
			//! \param what the caller, as the text of the stop says it ("an entry is built", "Count is called")
			Access(Entries& entries, const char* what)
			    : m_entries(entries)
			{
				if (s_callbacksOf)
				{
					qFatal("ccGLCacheList: %s inside a callback of %s. A callback of the list makes no entry, ends none, and calls no function of the list: the list holds its mutex while it runs.", what, s_callbacksOf);
				}
				m_entries.m_mutex.lock();
			}
			~Access()
			{
				s_callbacksOf = nullptr;
				m_entries.m_mutex.unlock();
			}

			Access(const Access&)            = delete;
			Access& operator=(const Access&) = delete;

			std::vector<ccGLCacheList::Entry*>& list()
			{
				return m_entries.m_list;
			}

			//! The entries, for a function that runs their callbacks
			/** From this call to the end of the access, each Access of this thread is a fault.
			    \param function the name of the caller, as the text of the stop says it **/
			const std::vector<ccGLCacheList::Entry*>& listForCallbacksOf(const char* function)
			{
				s_callbacksOf = function;
				return m_entries.m_list;
			}

		  private:
			Entries& m_entries;
		};

	  private:
		std::mutex                         m_mutex;
		std::vector<ccGLCacheList::Entry*> m_list;
	};

	Entries& ProcessEntries()
	{
		// never destroyed, as ccGLProcessMemoryResidency: file-scope statics of qCC_db and of the plugins own meshes
		// (a label marker, a clip box arrow, a plane normal). Their caches leave this list after 'main' returns, in an
		// order that no code here controls. The leak is one object, freed by the process exit
		static Entries* const entries = new Entries;
		return *entries;
	}

	//! The share groups that the list watches, each with the connection to the end of one of its contexts
	struct Watches
	{
		std::mutex                                                              mutex;
		std::unordered_map<const QOpenGLContextGroup*, QMetaObject::Connection> ofGroup;
	};

	Watches& ProcessWatches()
	{
		// never destroyed, as the entries: a context can end after 'main' returns
		static Watches* const watches = new Watches;
		return *watches;
	}

	//! The connection to the end of a context: the call is direct, on the thread that ends the context
	QMetaObject::Connection ConnectToEndOf(QOpenGLContext* context, void (*ends)(QOpenGLContext*))
	{
		return QObject::connect(
		    context, &QOpenGLContext::aboutToBeDestroyed, context, [context, ends]()
		    { ends(context); },
		    Qt::DirectConnection);
	}
} // namespace

ccGLCacheList::Owner::Owner(const ccHObject* entity)
    : m_key(entity ? entity->glResidencyKey().id().value() : 0)
{
}

ccGLCacheList::Owner ccGLCacheList::Owner::OfObject(const void* object, const ccHObject& shownBy)
{
	Owner owner;
	owner.m_address = object;
	owner.m_shownBy = shownBy.glResidencyKey().id().value();
	return owner;
}

bool ccGLCacheList::Groups::holds(const QOpenGLContextGroup* group) const
{
	for (const auto& entry : m_buffers)
	{
		if (entry.first == group)
		{
			return entry.second != 0;
		}
	}
	return false;
}

void ccGLCacheList::Groups::add(const QOpenGLContextGroup* group)
{
	for (auto& entry : m_buffers)
	{
		if (entry.first == group)
		{
			++entry.second;
			return;
		}
	}
	m_buffers.emplace_back(group, 1);
}

void ccGLCacheList::Groups::remove(const QOpenGLContextGroup* group)
{
	for (auto it = m_buffers.begin(); it != m_buffers.end(); ++it)
	{
		if (it->first == group)
		{
			if (--it->second == 0)
			{
				m_buffers.erase(it);
			}
			return;
		}
	}
}

ccGLCacheList::BufferMark::BufferMark(Seat seat)
    : m_groups(seat.m_groups)
{
}

ccGLCacheList::BufferMark::~BufferMark()
{
	ended();
}

void ccGLCacheList::BufferMark::built()
{
	ended();
	QOpenGLContext* context = QOpenGLContext::currentContext();
	if (!context)
	{
		// no GL buffer is created with no current context
		return;
	}
	m_group = context->shareGroup();
	m_groups->add(m_group);
	WatchGroupOf(context);
}

void ccGLCacheList::BufferMark::ended()
{
	if (m_group)
	{
		m_groups->remove(m_group);
		m_group = nullptr;
	}
}

void ccGLCacheList::WatchGroupOf(QOpenGLContext* context)
{
	Watches&                    watches = ProcessWatches();
	std::lock_guard<std::mutex> lock(watches.mutex);
	const QOpenGLContextGroup*  group = context->shareGroup();
	if (watches.ofGroup.count(group) == 0)
	{
		watches.ofGroup[group] = ConnectToEndOf(context, &ccGLCacheList::WatchedContextEnds);
	}
}

void ccGLCacheList::WatchedContextEnds(QOpenGLContext* context)
{
	QOpenGLContextGroup* group = context->shareGroup();
	{
		Watches&                    watches = ProcessWatches();
		std::lock_guard<std::mutex> lock(watches.mutex);
		const auto                  it = watches.ofGroup.find(group);
		if (it != watches.ofGroup.end())
		{
			QObject::disconnect(it->second);
			watches.ofGroup.erase(it);
		}
		// the group goes on in another context: its buffers stay, and the watch goes to that context
		for (QOpenGLContext* other : group->shares())
		{
			if (other != context)
			{
				watches.ofGroup[group] = ConnectToEndOf(other, &ccGLCacheList::WatchedContextEnds);
				return;
			}
		}
	}
	// the last context of the group: GL frees the buffers of the group with it
	ReleaseStoresOf(group);
}

void ccGLCacheList::ReleaseStoresOf(const QOpenGLContextGroup* group)
{
	Entries::Access access(ProcessEntries(), "the end of a share group releases its stores");
	for (const Entry* entry : access.listForCallbacksOf("the end of a share group"))
	{
		if (entry->m_release && entry->m_groups && entry->m_groups->holds(group))
		{
			entry->m_release();
		}
	}
}

ccGLCacheList::Entry::Entry(std::function<void()> release)
    : Entry(Owner(), std::move(release), nullptr)
{
}

ccGLCacheList::Entry::Entry(Owner owner, std::function<void()> release, std::function<std::size_t()> bytes)
    : m_owner(owner)
    , m_release(std::move(release))
    , m_bytes(std::move(bytes))
{
	Entries::Access access(ProcessEntries(), "an entry is built");
	access.list().push_back(this);
}

ccGLCacheList::Entry::Entry(Owner owner, std::function<void()> release, std::function<std::size_t()> bytes, const Groups& groups)
    : m_owner(owner)
    , m_release(std::move(release))
    , m_bytes(std::move(bytes))
    , m_groups(&groups)
{
	Entries::Access access(ProcessEntries(), "an entry is built");
	access.list().push_back(this);
}

ccGLCacheList::Entry::~Entry()
{
	Entries::Access                     access(ProcessEntries(), "an entry is ended");
	std::vector<ccGLCacheList::Entry*>& list = access.list();
	// the newest entries are at the end, and they are the ones that leave most often
	const auto it = std::find(list.rbegin(), list.rend(), this);
	if (it != list.rend())
	{
		list.erase(std::next(it).base());
	}
}

std::size_t ccGLCacheList::ReleaseAll()
{
	Entries::Access            access(ProcessEntries(), "ReleaseAll is called");
	const std::vector<Entry*>& list = access.listForCallbacksOf("ReleaseAll");
	for (const Entry* entry : list)
	{
		if (entry->m_release)
		{
			entry->m_release();
		}
	}
	return list.size();
}

std::size_t ccGLCacheList::ReleaseOwnedBy(const std::vector<Owner>& owners)
{
	// one pass over the list for any number of owners
	std::unordered_set<std::uint64_t> wantedKeys;
	std::unordered_set<const void*>   wantedAddresses;
	for (const Owner& owner : owners)
	{
		if (owner.m_key != 0)
		{
			wantedKeys.insert(owner.m_key);
		}
		if (owner.m_address)
		{
			wantedAddresses.insert(owner.m_address);
		}
	}
	// an owner is an entity (a key) or another object (an address), never the two
	const auto wanted = [&](const Owner& owner)
	{
		return owner.m_key != 0 ? wantedKeys.count(owner.m_key) != 0 : wantedAddresses.count(owner.m_address) != 0;
	};

	// an empty call takes the access too: a callback that makes it is a fault with any argument
	Entries::Access access(ProcessEntries(), "ReleaseOwnedBy is called");
	if (wantedKeys.empty() && wantedAddresses.empty())
	{
		return 0;
	}
	return ReleaseSelected(access.listForCallbacksOf("ReleaseOwnedBy"), wanted);
}

std::size_t ccGLCacheList::ReleaseShownBy(const ccHObject& entity)
{
	const std::uint64_t key = entity.glResidencyKey().id().value();
	Entries::Access     access(ProcessEntries(), "ReleaseShownBy is called");
	return ReleaseSelected(access.listForCallbacksOf("ReleaseShownBy"), [key](const Owner& owner)
	                       { return owner.shownByKey() == key; });
}

std::size_t ccGLCacheList::ReleaseSelected(const std::vector<Entry*>& entries, const std::function<bool(const Owner&)>& wanted)
{
	std::size_t freed = 0;
	for (const Entry* entry : entries)
	{
		if (!entry->m_release || !wanted(entry->m_owner))
		{
			continue;
		}
		// the bytes freed are measured, not summed by hand: a buffer that a release leaves is not reported as freed
		const std::size_t before = entry->m_bytes ? entry->m_bytes() : 0;
		entry->m_release();
		const std::size_t after = entry->m_bytes ? entry->m_bytes() : 0;
		if (before > after)
		{
			freed += before - after;
		}
	}
	return freed;
}

std::size_t ccGLCacheList::BytesHeld()
{
	Entries::Access access(ProcessEntries(), "BytesHeld is called");
	std::size_t     bytes = 0;
	for (const Entry* entry : access.listForCallbacksOf("BytesHeld"))
	{
		if (entry->m_bytes)
		{
			bytes += entry->m_bytes();
		}
	}
	return bytes;
}

std::size_t ccGLCacheList::Count()
{
	Entries::Access access(ProcessEntries(), "Count is called");
	return access.list().size();
}
