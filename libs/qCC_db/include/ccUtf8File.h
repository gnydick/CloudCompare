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

// Local
#include "qCC_db.h"

// Qt
#include <QByteArray>
#include <QFile>
#include <QString>

// System
#include <memory>
#include <string_view>

//! The whole text of a file as UTF-8 bytes, read as QTextStream reads it (#188)
/** The encoding is the one QTextStream detects: UTF-16 or UTF-32 when the file starts with their byte order mark
    (QStringConverter::encodingForData), UTF-8 otherwise. A leading UTF-8 byte order mark is not part of the text.
    A UTF-8 file is mapped in memory (read whole if it cannot be mapped); another encoding is converted to UTF-8.
    The only constructor is Open(): an object always holds the whole text of its file.
    Use it with ccUtf8Text (lines, tokens, numbers) to read a text file without a QString per line.
**/
class QCC_DB_LIB_API ccUtf8File
{
  public:
	//! Opens the file and gives its text; nullptr if the file cannot be opened or read
	static std::unique_ptr<ccUtf8File> Open(const QString& filename);

	//! The text (UTF-8, no byte order mark); valid as long as this object lives
	std::string_view text() const
	{
		return m_text;
	}

	ccUtf8File(const ccUtf8File&)            = delete;
	ccUtf8File& operator=(const ccUtf8File&) = delete;

  private:
	explicit ccUtf8File(const QString& filename)
	    : m_file(filename)
	{
	}

	QFile            m_file; //!< open while mapped
	QByteArray       m_copy; //!< the text when the file is not mapped
	std::string_view m_text;
};
