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
// ##########################################################################

// Qt
#include <QByteArray>
#include <QIODevice>

// System
#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

//! A test device that gives its bytes in pieces, then fails or ends at a chosen byte (#188)
/** It stands for a file whose read fails (a disk or network error) or that another process makes shorter during the
    read. Used by the tests of the text readers (TestUtf8Stream) and of the OBJ loader (TestObjReadFailure).
**/
class FailingDevice : public QIODevice
{
  public:
	enum class Stop
	{
		Error, //!< a read error (read gives -1), as a failing disk or network
		End,   //!< the end (read gives 0), as a file that got shorter
	};

	//! 'pieces': the most bytes each read gives, in turn (none: no limit); opened for reading
	FailingDevice(QByteArray data, qint64 stopAt, Stop stop, std::vector<qint64> pieces = {})
	    : m_data(std::move(data))
	    , m_stopAt(std::min<qint64>(stopAt, m_data.size()))
	    , m_stop(stop)
	    , m_pieces(std::move(pieces))
	{
		open(QIODevice::ReadOnly);
	}

	//! The size of a file: the whole data when a read fails, the new size when it got shorter
	/** QIODevice::atEnd follows it: true at the early end, false at the read error. QTextStream reads it (a final
	    '\r' is dropped only at the end of the device).
	**/
	qint64 size() const override
	{
		return m_stop == Stop::End ? m_stopAt : m_data.size();
	}

  protected:
	qint64 readData(char* data, qint64 maxSize) override
	{
		if (m_pos >= m_stopAt)
		{
			return m_stop == Stop::Error ? -1 : 0;
		}
		qint64 count = std::min(maxSize, m_stopAt - m_pos);
		if (!m_pieces.empty())
		{
			// the first read of a file gives 4 bytes at least (QTextStream detects the encoding on its first read)
			count = std::min(count, std::max(m_pieces[m_piece++ % m_pieces.size()], 4 - m_pos));
		}
		std::memcpy(data, m_data.constData() + m_pos, static_cast<std::size_t>(count));
		m_pos += count;
		return count;
	}

	qint64 writeData(const char*, qint64) override
	{
		return -1;
	}

  private:
	QByteArray          m_data;
	qint64              m_stopAt;
	Stop                m_stop;
	std::vector<qint64> m_pieces;
	std::size_t         m_piece = 0;
	qint64              m_pos   = 0;
};
