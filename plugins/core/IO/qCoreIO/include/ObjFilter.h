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

// System
#include <cstddef>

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

	//! How loadDevice reads its text: in blocks of whole lines, parsed on several threads (#188)
	/** A result does not depend on these values (TestObjGolden loads every file with several of them).
	**/
	struct ReadTuning
	{
		//! Size of a block of text (bytes); a block holds whole lines, so a longer line makes a longer block
		std::size_t blockSize = std::size_t(1) << 20;
		//! Number of threads that parse the blocks, beside the calling thread
		/** 0: the calling thread parses the blocks. Negative: one thread per processor core, less the calling thread.
		 **/
		int parseThreads = -1;
	};

	//! Sets how the next loads read their text
	void setReadTuning(const ReadTuning& tuning)
	{
		m_readTuning = tuning;
	}

	//! What the reading of a load did (#188)
	struct ReadStats
	{
		unsigned blocks                = 0; //!< blocks of text parsed
		unsigned blocksParsedByWorkers = 0; //!< blocks parsed by a worker thread (the others: by the calling thread)
		unsigned blocksParsedAgain     = 0; //!< blocks that start inside a line continued with '\': parsed again from it
		unsigned parseThreads          = 0; //!< worker threads started
	};

	//! What the reading of the last load did
	const ReadStats& lastReadStats() const
	{
		return m_readStats;
	}

	bool          canSave(CC_CLASS_ENUM type, bool& multiple, bool& exclusive) const override;
	CC_FILE_ERROR saveToFile(ccHObject* entity, const QString& filename, const SaveParameters& parameters) override;

  private:
	ReadTuning m_readTuning;
	ReadStats  m_readStats;
};
