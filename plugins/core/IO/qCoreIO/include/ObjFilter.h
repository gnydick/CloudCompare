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

//! The work of one OBJ load, counted by the load itself (#188, #190)
struct ObjLoadWork
{
	quint64 lines            = 0; //!< lines of the file that the load read
	quint64 linesReadAsText  = 0; //!< of those: lines that the reader made into a QString (the others are parsed in place)
	quint64 meshTableGrowths = 0; //!< times the capacity of the triangle tables of the mesh changed when the load asked for more room
};

//! The result of one OBJ load, with its work
struct ObjLoadResult
{
	CC_FILE_ERROR error = CC_FERR_NO_ERROR;
	ObjLoadWork   work;
};

//! Wavefront meshes file I/O filter
class ObjFilter : public FileIOFilter
{
  public:
	ObjFilter();

	// inherited from FileIOFilter
	CC_FILE_ERROR loadFile(const QString& filename, ccHObject& container, LoadParameters& parameters) override;

	//! loadFile, with the work of the load (loadFile returns the error of this call)
	ObjLoadResult loadFileCounted(const QString& filename, ccHObject& container, LoadParameters& parameters);

	//! Loads the OBJ text that 'device' gives (loadFile reads its file with it)
	/** 'device' is open for reading. 'filename' names the file: the name of the mesh, the folder of its MTL files.
	    A read error, or a file that gets shorter, ends the text where the reading stopped (a partial load).
	**/
	ObjLoadResult loadDevice(QIODevice& device, const QString& filename, ccHObject& container, LoadParameters& parameters);

	bool          canSave(CC_CLASS_ENUM type, bool& multiple, bool& exclusive) const override;
	CC_FILE_ERROR saveToFile(ccHObject* entity, const QString& filename, const SaveParameters& parameters) override;
};
