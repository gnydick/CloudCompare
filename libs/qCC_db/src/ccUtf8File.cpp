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

#include "ccUtf8File.h"

// Qt
#include <QByteArrayView>
#include <QFile>
#include <QIODevice>
#include <QStringConverter>
#include <QStringDecoder>

// System
#include <algorithm>
#include <cstring>
#include <optional>

namespace
{
	//! Bytes at the end of a UTF-8 text that QTextStream never gives: an incomplete sequence its decoder still waits on
	/** QTextStream decodes with a stateful decoder and does not flush it at the end of the file.
	    Qt itself decides: the decoded tail is compared with the tail minus 0 to 3 bytes.
	**/
	std::size_t PendingUtf8Bytes(std::string_view text)
	{
		// the decoder holds nothing after an ASCII byte: only the bytes after the last one matter
		std::size_t start = text.size();
		while (start > 0 && static_cast<unsigned char>(text[start - 1]) >= 0x80)
		{
			--start;
		}
		if (start == text.size())
		{
			return 0;
		}
		// one ASCII byte first: a byte order mark in the tail is not at the start of the decoded data
		const QByteArray tail = QByteArray("a") + QByteArray(text.data() + start, static_cast<qsizetype>(text.size() - start));
		QStringDecoder   decoder(QStringConverter::Utf8);
		const QString    given = decoder.decode(tail);
		for (qsizetype k = 0; k <= 3 && k < tail.size(); ++k)
		{
			if (QString::fromUtf8(tail.constData(), tail.size() - k) == given)
			{
				return static_cast<std::size_t>(k);
			}
		}
		return 0;
	}
} // namespace

ccUtf8BlockReader::ccUtf8BlockReader(QIODevice& device, std::size_t blockSize)
    : m_device(device)
    , m_blockSize(std::max<std::size_t>(blockSize, 1))
{
}

ccUtf8BlockReader::~ccUtf8BlockReader() = default;

bool ccUtf8BlockReader::next(std::string_view& block)
{
	while (true)
	{
		if (m_ended)
		{
			// the rest of the text, whole lines or not
			if (m_begin == m_end)
			{
				return false;
			}
			block   = std::string_view(m_data.get() + m_begin, m_end - m_begin);
			m_begin = m_end;
			return true;
		}

		// the last '\n' among the bytes not searched yet: the block ends after it
		// (nothing is given before the encoding is known: the first bytes may be a byte order mark)
		if (m_encoding != Encoding::Unknown)
		{
			const char* data = m_data.get();
			for (std::size_t i = m_end; i > m_searched; --i)
			{
				if (data[i - 1] == '\n')
				{
					block      = std::string_view(data + m_begin, i - m_begin);
					m_begin    = i;
					m_searched = m_end; // the bytes after the last '\n' hold none
					return true;
				}
			}
			m_searched = m_end;
		}
		read();
	}
}

void ccUtf8BlockReader::makeRoom()
{
	const std::size_t pending = m_end - m_begin;
	if (m_capacity == 0 || m_capacity - pending < m_capacity / 4 + 1)
	{
		// a line longer than three quarters of the buffer (or the first read): a larger buffer
		const std::size_t       capacity = std::max(m_blockSize, 2 * m_capacity);
		std::unique_ptr<char[]> data(new char[capacity]);
		if (pending != 0)
		{
			std::memcpy(data.get(), m_data.get() + m_begin, pending);
		}
		m_data     = std::move(data);
		m_capacity = capacity;
	}
	else if (m_begin != 0 && pending != 0)
	{
		std::memmove(m_data.get(), m_data.get() + m_begin, pending);
	}
	m_searched -= m_begin;
	m_begin = 0;
	m_end   = pending;
}

void ccUtf8BlockReader::append(const char* data, std::size_t size)
{
	while (m_capacity - m_end < size)
	{
		const std::size_t       capacity = std::max(m_blockSize, 2 * m_capacity);
		std::unique_ptr<char[]> buffer(new char[capacity]);
		if (m_end != 0)
		{
			std::memcpy(buffer.get(), m_data.get(), m_end);
		}
		m_data     = std::move(buffer);
		m_capacity = capacity;
	}
	if (size != 0)
	{
		std::memcpy(m_data.get() + m_end, data, size);
		m_end += size;
	}
}

void ccUtf8BlockReader::read()
{
	makeRoom();

	qint64 count = 0;
	if (m_encoding == Encoding::Converted)
	{
		count = m_device.read(m_raw.data(), static_cast<qint64>(m_raw.size()));
		if (count > 0)
		{
			m_deviceBytesRead += count;
			convert(m_raw.data(), static_cast<std::size_t>(count));
			return;
		}
	}
	else
	{
		count = m_device.read(m_data.get() + m_end, static_cast<qint64>(m_capacity - m_end));
		if (count > 0)
		{
			m_deviceBytesRead += count;
			m_end += static_cast<std::size_t>(count);
			if (m_encoding == Encoding::Unknown && m_end >= 4)
			{
				detectEncoding();
			}
			return;
		}
	}

	// the device gives no more bytes: its end, a read error, or a file that got shorter (a short read for QTextStream)
	m_ended                = true;
	m_readError            = (count < 0);
	m_endedBeforeDeviceEnd = !m_device.atEnd();
	if (m_encoding == Encoding::Unknown)
	{
		detectEncoding();
	}
	finish();
}

void ccUtf8BlockReader::detectEncoding()
{
	// the encoding detection of QTextStream (on the first bytes it reads, more than any byte order mark)
	const std::optional<QStringConverter::Encoding> encoding = QStringConverter::encodingForData(QByteArrayView(m_data.get(), static_cast<qsizetype>(m_end)));
	if (encoding && *encoding != QStringConverter::Utf8)
	{
		m_encoding = Encoding::Converted;
		m_decoder  = std::make_unique<QStringDecoder>(*encoding);
		m_raw.resize(m_blockSize);
		// the bytes read so far are raw bytes: convert them
		const QByteArray raw(m_data.get(), static_cast<qsizetype>(m_end));
		m_begin = m_end = m_searched = 0;
		convert(raw.constData(), static_cast<std::size_t>(raw.size()));
		return;
	}

	m_encoding = Encoding::Utf8;
	// the decoder of QTextStream drops a leading UTF-8 byte order mark
	const unsigned char* bytes = reinterpret_cast<const unsigned char*>(m_data.get());
	if (m_end >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF)
	{
		m_begin = m_searched = 3;
	}
}

void ccUtf8BlockReader::convert(const char* data, std::size_t size)
{
	QString text = m_heldHigh + m_decoder->decode(QByteArrayView(data, static_cast<qsizetype>(size)));
	m_heldHigh.clear();
	if (!text.isEmpty() && text.back().isHighSurrogate())
	{
		// its pair may be in the next read: converted alone, it would not give the character
		m_heldHigh = text.back();
		text.chop(1);
	}
	const QByteArray utf8 = text.toUtf8();
	append(utf8.constData(), static_cast<std::size_t>(utf8.size()));
}

void ccUtf8BlockReader::finish()
{
	if (m_encoding == Encoding::Converted)
	{
		// the decoder is not flushed (as QTextStream): an incomplete code unit in its state is not part of the text
		if (!m_heldHigh.isEmpty())
		{
			const QByteArray utf8 = m_heldHigh.toUtf8();
			m_heldHigh.clear();
			append(utf8.constData(), static_cast<std::size_t>(utf8.size()));
		}
		return;
	}

	// UTF-8: an incomplete sequence at the end is still in the decoder of QTextStream, so not part of its text
	m_end -= PendingUtf8Bytes(std::string_view(m_data.get() + m_begin, m_end - m_begin));
}

ccUtf8OwnedBlockReader::ccUtf8OwnedBlockReader(QIODevice& device, std::size_t blockSize)
    : m_blocks(device, blockSize)
{
}

void ccUtf8OwnedBlockReader::readAhead()
{
	std::string_view block;
	m_hasAhead = m_blocks.next(block);
	if (m_hasAhead)
	{
		m_ahead.assign(block.data(), block.size());
		m_aheadBytes = m_blocks.deviceBytesRead();
	}
}

bool ccUtf8OwnedBlockReader::next(ccUtf8OwnedBlock& block)
{
	if (!m_started)
	{
		m_started = true;
		readAhead();
	}
	if (!m_hasAhead)
	{
		return false;
	}
	block.m_text.swap(m_ahead);
	block.m_deviceBytesRead = m_aheadBytes;
	m_ahead.clear();
	readAhead();
	block.m_last = !m_hasAhead;
	// the reader knows how the text ended once it gave its last block
	block.m_endedBeforeDeviceEnd = block.m_last && m_blocks.endedBeforeDeviceEnd();
	return true;
}

std::unique_ptr<ccUtf8File> ccUtf8File::Open(const QString& filename)
{
	QFile file(filename);
	if (!file.open(QFile::ReadOnly))
	{
		return nullptr;
	}

	std::unique_ptr<ccUtf8File> result(new ccUtf8File);
	ccUtf8BlockReader           blocks(file);
	std::string_view            block;
	while (blocks.next(block))
	{
		result->m_text.append(block.data(), static_cast<qsizetype>(block.size()));
	}
	return result;
}
