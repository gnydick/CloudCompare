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
#include "ccUtf8Text.h"
#include "qCC_db.h"

// Qt
#include <QByteArray>
#include <QString>
#include <QtGlobal>

// System
#include <cstddef>
#include <memory>
#include <string_view>
#include <vector>

class QIODevice;
class QStringDecoder;

//! The text of a device as UTF-8 bytes, read as QTextStream reads it, in blocks of whole lines (#188)
/** The encoding is the one QTextStream detects: UTF-16 or UTF-32 when the text starts with their byte order mark
    (QStringConverter::encodingForData), UTF-8 otherwise. A leading UTF-8 byte order mark is not part of the text.
    A UTF-8 text is given as its bytes; another encoding is converted to UTF-8.
    The device is read with ordinary read calls into one buffer (no memory mapping): a read error, or a file that
    gets shorter during the read, ends the text where the reading stopped, as QTextStream does (a short read). The
    text is then the bytes read before it, less an incomplete UTF-8 sequence at its end (QTextStream never flushes
    its decoder).
    Memory: one buffer of 'blockSize' bytes, doubled only for a line that does not fit in it. A converted encoding
    adds a raw buffer of 'blockSize' bytes.
    Each block ends with '\n', except the last block of the text, which ends where the text ends: a block is a whole
    number of lines, so ccUtf8Text::LineReader gives the lines of QTextStream::readLine from each block on its own.
**/
class QCC_DB_LIB_API ccUtf8BlockReader
{
  public:
	//! Default size of the buffer (bytes)
	static constexpr std::size_t DefaultBlockSize = std::size_t(1) << 20;

	//! Reads 'device' from its current position; 'device' is open for reading and lives longer than this reader
	explicit ccUtf8BlockReader(QIODevice& device, std::size_t blockSize = DefaultBlockSize);
	~ccUtf8BlockReader();

	ccUtf8BlockReader(const ccUtf8BlockReader&)            = delete;
	ccUtf8BlockReader& operator=(const ccUtf8BlockReader&) = delete;

	//! Gives the next block of the text (never empty); false at the end of the text
	/** The block is valid until the next call.
	**/
	bool next(std::string_view& block);

	//! Bytes read from the device so far (ahead of the blocks given by one buffer at most)
	qint64 deviceBytesRead() const noexcept
	{
		return m_deviceBytesRead;
	}

	//! Whether the text ended at a read error of the device (otherwise at its end, or the device has more)
	bool readError() const noexcept
	{
		return m_readError;
	}

	//! Whether the text ended while the device was not at its end (a read error: QIODevice::atEnd is false)
	/** QTextStream::readLine drops a '\r' at the end of the text only when the device is at its end
	    (QTextStreamPrivate::scan): after such a stop, the last line keeps its final '\r'.
	**/
	bool endedBeforeDeviceEnd() const noexcept
	{
		return m_endedBeforeDeviceEnd;
	}

	//! Bytes of memory held for the text (the buffers)
	std::size_t bufferCapacity() const noexcept
	{
		return m_capacity + m_raw.size();
	}

  private:
	//! Reads more text after the pending bytes; at the end of the device, completes the text instead
	void read();
	//! Moves the pending bytes to the start of the buffer, and doubles the buffer when less than a quarter is free
	void makeRoom();
	//! Appends converted text after the pending bytes
	void append(const char* data, std::size_t size);
	//! Decides the encoding from the first bytes of the device (once at least 4 bytes are read, or at its end)
	void detectEncoding();
	//! Converts raw bytes of a UTF-16 or UTF-32 text and appends them (a high surrogate at the end waits for its pair)
	void convert(const char* data, std::size_t size);
	//! The end of the device: what QTextStream leaves out of the end of the text is removed
	void finish();

	enum class Encoding
	{
		Unknown,   //!< fewer than 4 bytes read so far
		Utf8,      //!< the bytes are the text
		Converted, //!< UTF-16 or UTF-32, converted to UTF-8
	};

	QIODevice&                      m_device;
	std::size_t                     m_blockSize;
	std::unique_ptr<char[]>         m_data;                //!< the buffer
	std::size_t                     m_capacity        = 0; //!< size of the buffer
	std::size_t                     m_begin           = 0; //!< first byte not given yet
	std::size_t                     m_end             = 0; //!< end of the text in the buffer
	std::size_t                     m_searched        = 0; //!< the bytes in [m_begin, m_searched) hold no '\n'
	qint64                          m_deviceBytesRead = 0;
	bool                            m_ended           = false; //!< the device gave no more bytes
	bool                            m_readError       = false;
	bool                            m_endedBeforeDeviceEnd = false;
	Encoding                       m_encoding        = Encoding::Unknown;
	std::unique_ptr<QStringDecoder> m_decoder;  //!< a converted encoding: the decoder of QTextStream (with its state)
	std::vector<char>               m_raw;      //!< a converted encoding: the raw bytes of one read
	QString                         m_heldHigh; //!< a converted encoding: a high surrogate waiting for its pair
};

//! The lines of a device as QTextStream::readLine gives them, as UTF-8 bytes, without a QString per line (#188)
/** The blocks of ccUtf8BlockReader, cut into lines by ccUtf8Text::LineReader. A read error or a file that gets shorter
    ends the lines where the reading stopped, as QTextStream does.
**/
class QCC_DB_LIB_API ccUtf8LineStream
{
  public:
	//! Reads 'device' from its current position; 'device' is open for reading and lives longer than this object
	explicit ccUtf8LineStream(QIODevice& device, std::size_t blockSize = ccUtf8BlockReader::DefaultBlockSize)
	    : m_blocks(device, blockSize)
	{
	}

	//! Gives the next line (without its end of line); false at the end of the text
	/** The line is valid until the next call.
	**/
	bool next(std::string_view& line)
	{
		while (!m_lines.next(line))
		{
			if (!m_blocks.next(m_block))
			{
				return false;
			}
			m_lines = ccUtf8Text::LineReader(m_block);
		}
		// the last line of a text that a read error ended keeps its final '\r', as with QTextStream
		// (LineReader drops it: at the end of a file, QTextStream does)
		const char* blockEnd = m_block.data() + m_block.size();
		if (line.data() + line.size() + 1 == blockEnd && blockEnd[-1] == '\r' && m_blocks.endedBeforeDeviceEnd())
		{
			line = std::string_view(line.data(), line.size() + 1);
		}
		return true;
	}

	//! Bytes read from the device so far (for a progress value)
	qint64 deviceBytesRead() const noexcept
	{
		return m_blocks.deviceBytesRead();
	}

	//! Whether the text ended at a read error of the device
	bool readError() const noexcept
	{
		return m_blocks.readError();
	}

	//! Bytes of memory held for the text
	std::size_t bufferCapacity() const noexcept
	{
		return m_blocks.bufferCapacity();
	}

  private:
	ccUtf8BlockReader      m_blocks;
	std::string_view       m_block; //!< the block of the lines given now
	ccUtf8Text::LineReader m_lines{std::string_view()};
};

//! The whole text of a file as UTF-8 bytes, read as QTextStream reads it (#188)
/** The text of ccUtf8BlockReader, all of it in memory: for a small file, or a test.
    A large file is read with ccUtf8BlockReader or ccUtf8LineStream instead (bounded memory).
    The only constructor is Open(): an object always holds the text of its file.
**/
class QCC_DB_LIB_API ccUtf8File
{
  public:
	//! Reads the text of the file; nullptr if the file cannot be opened
	/** A read error ends the text where the reading stopped, as QTextStream does.
	**/
	static std::unique_ptr<ccUtf8File> Open(const QString& filename);

	//! The text (UTF-8, no byte order mark); valid as long as this object lives
	std::string_view text() const
	{
		return std::string_view(m_text.constData(), static_cast<std::size_t>(m_text.size()));
	}

	ccUtf8File(const ccUtf8File&)            = delete;
	ccUtf8File& operator=(const ccUtf8File&) = delete;

  private:
	ccUtf8File() = default;

	QByteArray m_text;
};
