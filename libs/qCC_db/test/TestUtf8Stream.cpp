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

//! ccUtf8BlockReader and ccUtf8LineStream read a device as QTextStream reads it, also when the device fails (#188)
/** The device is injected (FailingDevice): it gives its bytes in pieces, then fails (a read error) or ends early (a
    file that got shorter) at a chosen byte. QTextStream over the same device is the reference: the reader before #188
    read the file with it, and a short read ended its text.
**/

// Local
#include "FailingDevice.h"

// qCC_db
#include <ccUtf8File.h>

// Qt
#include <QByteArray>
#include <QIODevice>
#include <QRandomGenerator>
#include <QStringDecoder>
#include <QStringEncoder>
#include <QStringList>
#include <QTest>
#include <QTextStream>

// System
#include <algorithm>
#include <cstring>
#include <string_view>
#include <vector>

namespace
{
	//! The characters of UTF-8 bytes, as QTextStream decodes them inside a text
	/** QString::fromUtf8 drops a byte order mark at the start of its bytes: a line that starts with one would lose it.
	**/
	QString Decode(std::string_view s)
	{
		QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless | QStringConverter::Flag::ConvertInitialBom);
		return decoder.decode(QByteArrayView(s.data(), static_cast<qsizetype>(s.size())));
	}

	//! The lines QTextStream::readLine gives
	QStringList QtLines(QIODevice& device)
	{
		QStringList lines;
		QTextStream stream(&device);
		for (QString line = stream.readLine(); !line.isNull(); line = stream.readLine())
		{
			lines << line;
		}
		return lines;
	}

	//! A random text: lines with CRLF, lone CR, multi-byte and invalid UTF-8, long lines, continuations
	QByteArray RandomUtf8(QRandomGenerator& random, int pieceCount)
	{
		static const char* const Pieces[] = {
		    "v 1 2 3", "f 1/2/3 4/5/6 7/8/9", "\n", "\n", "\n", "\r\n", "\r", " ", "\t", "\\",
		    "\xC3\xA9",         // e acute
		    "\xE2\x82\xAC",     // euro sign
		    "\xF0\x9F\x98\x80", // a character outside the BMP
		    "\xFF",             // invalid
		    "\xE2\x82",         // incomplete
		    "\xEF\xBB\xBF",     // a byte order mark inside the text
		};
		QByteArray text;
		for (int i = 0; i < pieceCount; ++i)
		{
			if (random.bounded(40) == 0)
			{
				text += QByteArray(random.bounded(1, 300), 'x'); // a line longer than the small buffers
			}
			else
			{
				text += Pieces[random.bounded(static_cast<int>(sizeof(Pieces) / sizeof(Pieces[0])))];
			}
		}
		return text;
	}

	//! A random valid text (no lone surrogate), for the UTF-16 and UTF-32 encodings
	QString RandomText(QRandomGenerator& random, int pieceCount)
	{
		static const char16_t* const Pieces[] = {u"v 1 2 3", u"\n", u"\r\n", u"\r", u" ", u"é", u"€", u"\U0001F600", u"\\"};
		QString                      text;
		for (int i = 0; i < pieceCount; ++i)
		{
			text += QString::fromUtf16(Pieces[random.bounded(static_cast<int>(sizeof(Pieces) / sizeof(Pieces[0])))]);
		}
		return text;
	}

	//! Random read sizes, small enough to cut lines, characters and byte order marks (and none: whole reads)
	std::vector<qint64> RandomPieces(QRandomGenerator& random)
	{
		if (random.bounded(3) == 0)
		{
			return {};
		}
		std::vector<qint64> pieces;
		const int           count = random.bounded(1, 8);
		for (int i = 0; i < count; ++i)
		{
			pieces.push_back(random.bounded(1, 50));
		}
		return pieces;
	}

	//! Whether the text holds a surrogate without its pair (UTF-8 has no form for it)
	bool HasLoneSurrogate(const QString& text)
	{
		for (qsizetype i = 0; i < text.size(); ++i)
		{
			if (text[i].isHighSurrogate() && i + 1 < text.size() && text[i + 1].isLowSurrogate())
			{
				++i;
			}
			else if (text[i].isSurrogate())
			{
				return true;
			}
		}
		return false;
	}

	//! Compares the reader with QTextStream on one device setup; 'why' tells the first difference
	/** QTextStream reads the device without the pieces, as it reads a file: its stateful UTF-8 decoder turns an invalid
	    sequence cut by a read into other characters than the same sequence read whole (measured), so the pieces would
	    test Qt, not the reader.
	    'skipped' is set when QTextStream's text holds a lone surrogate (a UTF-16 or UTF-32 text cut inside a surrogate
	    pair): the UTF-8 text cannot hold it, a known divergence (#188 step 1); nothing is compared then.
	**/
	bool SameAsQt(const QByteArray& bytes, qint64 stopAt, FailingDevice::Stop stop, const std::vector<qint64>& pieces, std::size_t blockSize, QString& why, bool* skipped = nullptr)
	{
		// lines
		FailingDevice     qtDevice(bytes, stopAt, stop);
		const QStringList expected = QtLines(qtDevice);
		if (skipped)
		{
			*skipped = HasLoneSurrogate(expected.join(QChar('|')));
			if (*skipped)
			{
				return true;
			}
		}

		FailingDevice    device(bytes, stopAt, stop, pieces);
		ccUtf8LineStream lines(device, blockSize);
		QStringList      actual;
		std::string_view line;
		while (lines.next(line))
		{
			actual << Decode(line);
		}
		if (actual != expected)
		{
			auto units = [](const QString& s)
			{
				QStringList out;
				for (QChar c : s)
				{
					out << QString::number(c.unicode(), 16);
				}
				return out.join(',');
			};
			qsizetype i = 0;
			while (i < std::min(expected.size(), actual.size()) && expected[i] == actual[i])
			{
				++i;
			}
			why = QString("lines differ: %1 expected, %2 given; first at line %3: expected [%4], given [%5]; bytes %6")
			          .arg(expected.size())
			          .arg(actual.size())
			          .arg(i)
			          .arg(i < expected.size() ? units(expected[i]) : QString("none"), i < actual.size() ? units(actual[i]) : QString("none"))
			          .arg(QString::fromLatin1(bytes.left(stopAt).toHex()));
			return false;
		}
		if (lines.readError() != (stop == FailingDevice::Stop::Error))
		{
			why = "readError() does not tell the stop";
			return false;
		}
		if (lines.deviceBytesRead() != std::min<qint64>(stopAt, bytes.size()))
		{
			why = QString("deviceBytesRead() = %1, %2 bytes were given").arg(lines.deviceBytesRead()).arg(std::min<qint64>(stopAt, bytes.size()));
			return false;
		}

		// owned blocks (read on another thread): the same lines, and the last block tells it is the last
		{
			FailingDevice          ownedDevice(bytes, stopAt, stop, pieces);
			ccUtf8OwnedBlockReader ownedBlocks(ownedDevice, blockSize);
			ccUtf8OwnedBlock       owned;
			QStringList            ownedLines;
			bool                   ownedLast = false;
			while (ownedBlocks.next(owned))
			{
				if (ownedLast)
				{
					why = "an owned block follows the one that tells it is the last";
					return false;
				}
				ownedLast = owned.isLast();
				// the block is moved first, as when it goes to a worker thread
				const ccUtf8OwnedBlock moved = std::move(owned);
				ccUtf8BlockLines       blockLines = moved.lines();
				while (blockLines.next(line))
				{
					ownedLines << Decode(line);
				}
				if (moved.deviceBytesRead() <= 0 || moved.deviceBytesRead() > std::min<qint64>(stopAt, bytes.size()))
				{
					why = QString("an owned block tells %1 bytes read").arg(moved.deviceBytesRead());
					return false;
				}
			}
			if (ownedLines != expected)
			{
				why = QString("the lines of the owned blocks differ: %1 expected, %2 given").arg(expected.size()).arg(ownedLines.size());
				return false;
			}
			if (ownedLast != !expected.isEmpty())
			{
				why = "the last owned block does not tell it is the last";
				return false;
			}
			if (ownedBlocks.readError() != (stop == FailingDevice::Stop::Error))
			{
				why = "readError() of the owned blocks does not tell the stop";
				return false;
			}
		}

		// blocks: whole lines, and together the text of QTextStream::readAll
		FailingDevice qtAllDevice(bytes, stopAt, stop);
		const QString expectedText = QTextStream(&qtAllDevice).readAll();

		FailingDevice     blockDevice(bytes, stopAt, stop, pieces);
		ccUtf8BlockReader blocks(blockDevice, blockSize);
		QByteArray        text;
		std::string_view  block;
		bool              last = false; // a block without a final '\n' was given: it must be the last one
		while (blocks.next(block))
		{
			if (last)
			{
				why = "a block that does not end with a line break is followed by another block";
				return false;
			}
			if (block.empty())
			{
				why = "an empty block";
				return false;
			}
			last = (block.back() != '\n');
			text.append(block.data(), static_cast<qsizetype>(block.size()));
		}
		if (Decode(std::string_view(text.constData(), static_cast<std::size_t>(text.size()))) != expectedText)
		{
			why = "the text of the blocks differs from QTextStream::readAll";
			return false;
		}
		return true;
	}
} // namespace

class TestUtf8Stream : public QObject
{
	Q_OBJECT

  private slots:
	// positive control: the comparison sees one changed line, and a stop that QTextStream does not make
	void control()
	{
		const QByteArray bytes("v 1 2 3\nv 4 5 6\nf 1 2 3\n");
		QString          why;
		QVERIFY2(SameAsQt(bytes, bytes.size(), FailingDevice::Stop::End, {}, 4, why), qPrintable(why));

		// a reader that stopped one byte early would differ
		FailingDevice qtDevice(bytes, 13, FailingDevice::Stop::Error);
		FailingDevice shorter(bytes, 12, FailingDevice::Stop::Error);
		QVERIFY(QtLines(qtDevice) != QtLines(shorter));

		// the reported stop is checked
		FailingDevice    device(bytes, 5, FailingDevice::Stop::End);
		ccUtf8LineStream lines(device);
		std::string_view line;
		while (lines.next(line))
		{
		}
		QVERIFY(!lines.readError());
		FailingDevice    failing(bytes, 5, FailingDevice::Stop::Error);
		ccUtf8LineStream failingLines(failing);
		while (failingLines.next(line))
		{
		}
		QVERIFY(failingLines.readError());
	}

	// a read error or an early end mid-file: the lines and the text of QTextStream over the same device
	void utf8MatchesQt()
	{
		QRandomGenerator          random(188);
		const std::size_t         blockSizes[] = {1, 2, 3, 5, 16, 64, ccUtf8BlockReader::DefaultBlockSize};
		const FailingDevice::Stop stops[]      = {FailingDevice::Stop::Error, FailingDevice::Stop::End};
		int                       cases        = 0;
		int                       midText      = 0; // positive control: the stop is inside the text, not at its end
		for (int i = 0; i < 1500; ++i)
		{
			QByteArray bytes = RandomUtf8(random, random.bounded(0, 120));
			if (random.bounded(5) == 0)
			{
				bytes.prepend("\xEF\xBB\xBF");
			}
			const qint64              stopAt    = random.bounded(4) == 0 ? bytes.size() : random.bounded(bytes.size() + 1);
			const FailingDevice::Stop stop      = stops[random.bounded(2)];
			const std::size_t         blockSize = blockSizes[random.bounded(static_cast<int>(sizeof(blockSizes) / sizeof(blockSizes[0])))];
			QString                   why;
			QVERIFY2(SameAsQt(bytes, stopAt, stop, RandomPieces(random), blockSize, why),
			         qPrintable(QString("case %1 (stop at %2 of %3, block %4): %5").arg(i).arg(stopAt).arg(bytes.size()).arg(blockSize).arg(why)));
			++cases;
			midText += (stopAt < bytes.size()) ? 1 : 0;
		}
		QVERIFY(midText > 500);
		qInfo("%d cases, %d stopped inside the text", cases, midText);
	}

	// the same for UTF-16 and UTF-32 (a stop can cut a code unit or a surrogate pair)
	void convertedMatchesQt()
	{
		QRandomGenerator                  random(190);
		const QStringConverter::Encoding  encodings[] = {QStringConverter::Utf16LE, QStringConverter::Utf16BE, QStringConverter::Utf32LE, QStringConverter::Utf32BE};
		const std::size_t                 blockSizes[] = {1, 2, 3, 7, 64, ccUtf8BlockReader::DefaultBlockSize};
		const FailingDevice::Stop         stops[]      = {FailingDevice::Stop::Error, FailingDevice::Stop::End};
		int                               skipped      = 0;
		for (int i = 0; i < 800; ++i)
		{
			const QString             text      = RandomText(random, random.bounded(0, 80));
			const QByteArray          bytes     = QStringEncoder(encodings[random.bounded(4)], QStringConverter::Flag::WriteBom).encode(text);
			const qint64              stopAt    = random.bounded(4) == 0 ? bytes.size() : random.bounded(bytes.size() + 1);
			const FailingDevice::Stop stop      = stops[random.bounded(2)];
			const std::size_t         blockSize = blockSizes[random.bounded(static_cast<int>(sizeof(blockSizes) / sizeof(blockSizes[0])))];
			QString                   why;
			bool                      skip = false;
			QVERIFY2(SameAsQt(bytes, stopAt, stop, RandomPieces(random), blockSize, why, &skip),
			         qPrintable(QString("case %1 (stop at %2 of %3, block %4): %5").arg(i).arg(stopAt).arg(bytes.size()).arg(blockSize).arg(why)));
			skipped += skip ? 1 : 0;
		}
		// most cases are compared
		QVERIFY2(skipped < 100, qPrintable(QString("%1 of 800 cases cut a surrogate pair").arg(skipped)));
		qInfo("800 cases, %d cut a surrogate pair (not compared)", skipped);
	}

	// memory: one buffer of the block size for short lines; a long line doubles it, bounded by the line
	void memoryBounded()
	{
		const std::size_t blockSize = 64 * 1024;
		QByteArray        shortLines;
		while (shortLines.size() < 4 * 1024 * 1024)
		{
			shortLines += "v 1.000000 2.000000 3.000000\n";
		}
		{
			FailingDevice    device(shortLines, shortLines.size(), FailingDevice::Stop::End);
			ccUtf8LineStream lines(device, blockSize);
			std::string_view line;
			qint64           count = 0;
			while (lines.next(line))
			{
				++count;
				QVERIFY(lines.bufferCapacity() == blockSize);
			}
			QCOMPARE(count, static_cast<qint64>(shortLines.count('\n')));
		}

		const qsizetype  longLine = 1024 * 1024;
		const QByteArray withLong = shortLines.left(1000 * 29) + QByteArray(longLine, 'x') + '\n' + shortLines.left(1000 * 29);
		{
			FailingDevice    device(withLong, withLong.size(), FailingDevice::Stop::End);
			ccUtf8LineStream lines(device, blockSize);
			std::string_view line;
			std::size_t      longest = 0;
			while (lines.next(line))
			{
				longest = std::max(longest, line.size());
			}
			QCOMPARE(longest, static_cast<std::size_t>(longLine));
			// positive control: the long line made the buffer grow (the measure sees the memory)
			QVERIFY(lines.bufferCapacity() > blockSize);
			QVERIFY2(lines.bufferCapacity() <= 3 * static_cast<std::size_t>(longLine),
			         qPrintable(QString("buffer of %1 bytes for a line of %2").arg(lines.bufferCapacity()).arg(longLine)));
		}
	}
};

QTEST_MAIN(TestUtf8Stream)
#include "TestUtf8Stream.moc"
