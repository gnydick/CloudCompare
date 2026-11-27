#pragma once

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
// #                    COPYRIGHT: CloudCompare project                     #
// #                                                                        #
// ##########################################################################

#include "cc3DMouseSelection.h"

// Qt
#include <QObject>
#include <QtGlobal>

// System
#include <memory>
#include <type_traits>
#include <utility>

//! The interfaces of a 3D mouse back end and of its factory (no SDK, no GL)
namespace cc3DMouse
{
	//! The answer of the driver probe: "driver runs", and the identity of the driver process
	struct DriverState
	{
		bool    runs      = false;
		quint64 processId = 0;
	};
} // namespace cc3DMouse

//! One open back end
/** It lives only in a cc3DMouseBackEndPtr, whose deleter closes it before the delete.
    So a derived destructor has no close duty, and a back end that a factory builds and drops is closed too.
    Close runs one time by construction: close() is not virtual, and it calls doClose at most one time.
    The supervisor's slot is its only owner: the slot removes a QObject parent that the factory gave.
**/
class cc3DMouseBackEnd : public QObject
{
  public:
	virtual cc3DMouse::BackEndKind kind() const = 0;

	//! Runs the motion end, then closes (doClose). A second call does nothing.
	void close()
	{
		if (m_closed)
		{
			return;
		}
		m_closed = true;
		doClose();
	}

	//! One supervisor timer run (the motion test of a Navlib session)
	/** Pure: each back end states its timer work, so none inherits an empty body by accident.
	**/
	virtual void supervise() = 0;

  protected:
	//! Runs the motion end, then closes. Only close() calls it, at most one time.
	virtual void doClose() = 0;

  private:
	bool m_closed = false;
};

//! The deleter of a back end: close() (the motion end, then the close; nothing for a closed one), then delete
struct cc3DMouseBackEndCloser
{
	void operator()(cc3DMouseBackEnd* backEnd) const
	{
		if (backEnd)
		{
			backEnd->close();
			delete backEnd;
		}
	}
};

//! The owner of a back end: its delete runs the close first
using cc3DMouseBackEndPtr = std::unique_ptr<cc3DMouseBackEnd, cc3DMouseBackEndCloser>;

//! Makes a back end of type T in a cc3DMouseBackEndPtr (the factory's way to build one)
template <class T, class... Args>
cc3DMouseBackEndPtr cc3DMouseMakeBackEnd(Args&&... args)
{
	static_assert(std::is_base_of_v<cc3DMouseBackEnd, T>, "T is a back end");
	return cc3DMouseBackEndPtr(new T(std::forward<Args>(args)...));
}

//! The result of an open: an empty backEnd is a failed open (errorCode: the NlCreate result for Navlib)
struct cc3DMouseOpenResult
{
	cc3DMouseBackEndPtr backEnd;
	long                errorCode = 0;
};

//! Opens the back end that a selection names
class cc3DMouseBackEndFactory
{
  public:
	virtual ~cc3DMouseBackEndFactory() = default;
	//! selection.kind is not None. An empty backEnd is a failed open.
	/** The only caller is the supervisor's slot, which opens nothing for None
	    and has closed and deleted the previous back end before this call.
	**/
	virtual cc3DMouseOpenResult open(const cc3DMouse::Selection& selection) = 0;
};
