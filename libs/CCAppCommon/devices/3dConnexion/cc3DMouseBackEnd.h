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

//! One open back end. Its destructor closes it.
/** The supervisor's slot is its only owner: the slot removes a QObject parent that the factory gave.
**/
class cc3DMouseBackEnd : public QObject
{
  public:
	virtual cc3DMouse::BackEndKind kind() const = 0;
	//! Runs the motion end, then closes. A second call does nothing.
	virtual void close() = 0;
	//! One supervisor timer run (the motion test of a Navlib session)
	virtual void supervise() {}
};

//! The result of an open: an empty backEnd is a failed open (errorCode: the NlCreate result for Navlib)
struct cc3DMouseOpenResult
{
	std::unique_ptr<cc3DMouseBackEnd> backEnd;
	long                              errorCode = 0;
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
