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
#include <QStringConverter>
#include <QStringDecoder>

// System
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

std::unique_ptr<ccUtf8File> ccUtf8File::Open(const QString& filename)
{
	std::unique_ptr<ccUtf8File> result(new ccUtf8File(filename));
	QFile&                      file = result->m_file;
	if (!file.open(QFile::ReadOnly))
	{
		return nullptr;
	}

	qint64      length = file.size();
	const char* data   = nullptr;
	if (length > 0)
	{
		data = reinterpret_cast<const char*>(file.map(0, length));
	}
	if (!data)
	{
		// not mappable (or empty): read it whole
		result->m_copy = file.readAll();
		if (file.error() != QFileDevice::NoError)
		{
			return nullptr;
		}
		data   = result->m_copy.constData();
		length = result->m_copy.size();
	}

	// the encoding detection of QTextStream (it looks at the first block it reads, larger than any byte order mark)
	const std::optional<QStringConverter::Encoding> encoding = QStringConverter::encodingForData(QByteArrayView(data, length));
	if (encoding && *encoding != QStringConverter::Utf8)
	{
		QStringDecoder decoder(*encoding);
		const QString  decoded = decoder.decode(QByteArrayView(data, length));
		result->m_copy         = decoded.toUtf8();
		file.close(); // releases the mapping, if any
		result->m_text = std::string_view(result->m_copy.constData(), static_cast<std::size_t>(result->m_copy.size()));
		return result;
	}

	// UTF-8: the decoder of QTextStream drops a leading byte order mark
	std::size_t start = 0;
	if (length >= 3 && static_cast<unsigned char>(data[0]) == 0xEF && static_cast<unsigned char>(data[1]) == 0xBB && static_cast<unsigned char>(data[2]) == 0xBF)
	{
		start = 3;
	}
	result->m_text = std::string_view(data + start, static_cast<std::size_t>(length) - start);
	result->m_text.remove_suffix(PendingUtf8Bytes(result->m_text));
	return result;
}
