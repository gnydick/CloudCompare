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
// #          COPYRIGHT: EDF R&D / TELECOM ParisTech (ENST-TSI)             #
// #                                                                        #
// ##########################################################################

// qCC_io
#include <FileIOFilter.h>

class QIODevice;

//! Wavefront meshes file I/O filter
class ObjFilter : public FileIOFilter
{
  public:
	ObjFilter();

	// inherited from FileIOFilter
	CC_FILE_ERROR loadFile(const QString& filename, ccHObject& container, LoadParameters& parameters) override;

	//! Loads the OBJ text that 'device' gives (loadFile reads its file with it)
	/** 'device' is open for reading. 'filename' names the file: the name of the mesh, the folder of its MTL files.
	    A read error, or a file that gets shorter, ends the text where the reading stopped (a partial load).
	**/
	CC_FILE_ERROR loadDevice(QIODevice& device, const QString& filename, ccHObject& container, LoadParameters& parameters);

	bool          canSave(CC_CLASS_ENUM type, bool& multiple, bool& exclusive) const override;
	CC_FILE_ERROR saveToFile(ccHObject* entity, const QString& filename, const SaveParameters& parameters) override;
};
