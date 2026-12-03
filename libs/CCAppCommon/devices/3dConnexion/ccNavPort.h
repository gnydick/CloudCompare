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

#include "ccNavTypes.h"

// Qt
#include <QString>
#include <QtGlobal>

//! The navlib functions that the session core calls, in own types (spec, "Session life")
/** The product port (adapter code) holds the navlib functions. The tests use a fake port.
    The session core calls it only from open, close and its queued write slot, never from an accessor.
**/
class ccNavPort
{
  public:
	virtual ~ccNavPort() = default;

	//! Creates the navlib instance; the cookie is the callback parameter of each accessor
	/** \return 0 on success, else the navlib error code
	**/
	virtual long create(const QString& applicationName, quint64 cookie) = 0;
	//! Closes the navlib instance (no-op when none is open)
	virtual void close() = 0;
	//! Writes one property to the navlib instance
	/** \return 0 on success, else the navlib error code
	**/
	virtual long write(ccNav::Property property, const ccNav::Value& value) = 0;
};
