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

//! ccUtf8Text and ccUtf8File give the answers of the Qt calls they replace (#188)
/** Each test compares with the Qt call itself: every code point (SpaceLength), and many generated texts, valid or
    not (lines, tokens, numbers). The generator is a fixed LCG: the texts are the same on every run.
**/

// qCC_db
#include <ccUtf8File.h>
#include <ccUtf8Text.h>

// Qt
#include <QBuffer>
#include <QObject>
#include <QStringEncoder>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>

// System
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace
{
	class Lcg
	{
	  public:
		explicit Lcg(std::uint64_t seed)
		    : m_state(seed)
		{
		}
		std::uint32_t next()
		{
			m_state = m_state * 6364136223846793005ull + 1442695040888963407ull;
			return static_cast<std::uint32_t>(m_state >> 33);
		}
		std::uint32_t below(std::uint32_t n)
		{
			return next() % n;
		}

	  private:
		std::uint64_t m_state;
	};

	QString Decode(std::string_view s)
	{
		return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
	}

	std::string Printable(std::string_view s)
	{
		std::string out;
		for (unsigned char c : s)
		{
			if (c >= 0x20 && c < 0x7F && c != '\\')
			{
				out += static_cast<char>(c);
			}
			else
			{
				char buffer[8];
				std::snprintf(buffer, sizeof(buffer), "\\x%02X", c);
				out += buffer;
			}
		}
		return out;
	}

	//! Pieces of texts: ASCII, whitespace of every kind, parts of multi-byte characters, invalid bytes
	const char* const Pieces[] = {
	    "a", "v", "1", "0", "-", "+", ".", "e", "/", "#", "\\", " ", "  ", "\t", "\x0b", "\x0c", "\r", "\n", "\r\n",
	    "\xC2\x85", "\xC2\xA0", "\xC2", "\xA0", "\xE1\x9A\x80", "\xE2\x80\x80", "\xE2\x80\x8A", "\xE2\x80\x8B",
	    "\xE2\x80\xA8", "\xE2\x80\xA9", "\xE2\x80\xAF", "\xE2\x81\x9F", "\xE3\x80\x80", "\xE2\x80", "\xE3", "\x80",
	    "\xBF", "\xF0\x9F\x98\x80", "\xF0", "\xFF", "\xFE", "\xED\xA0\x80", "\xC0\xA0", "\xE0\x80\xA0", "\xC3\xA9"};

	std::string RandomText(Lcg& r, std::uint32_t maxPieces)
	{
		std::string s;
		const std::uint32_t n = r.below(maxPieces + 1);
		for (std::uint32_t i = 0; i < n; ++i)
		{
			if (r.below(8) == 0)
			{
				s += static_cast<char>(r.below(256)); // any byte, NUL included
			}
			else
			{
				s += Pieces[r.below(sizeof(Pieces) / sizeof(Pieces[0]))];
			}
		}
		return s;
	}

	//! A number in many forms, valid or not
	std::string RandomNumber(Lcg& r)
	{
		static const char* const Specials[] = {
		    "inf", "-inf", "+inf", "INF", "Inf", "nan", "-nan", "+nan", "NaN", "NAN", "infinity", "-infinity", "1e400",
		    "-1e400", "1e-400", "-1e-400", "4.9e-324", "-4.9e-324", "2.4703282292062327e-324", "2.4703282292062328e-324",
		    "2.2250738585072011e-308", "2.2250738585072014e-308", "1.7976931348623157e308", "1.7976931348623158e308",
		    "1.7976931348623159e308", "3.4028235e38", "3.40282356e38", "3.4028236e38", "-3.4028236e38", "1e-46",
		    "1.4e-45", "7e-46", "7.1e-46", "1.17549435e-38", "1.1754942e-38", "16777217", "0x10", "0X1p3", "1,5",
		    "1.5x", "e5", "-", "+", ".", "1e", "1e+", "--1", "+-1", "1..2", "0.1", "-0", "+0", "-0.0e0", "00001.5",
		    "9007199254740993", "0.30000000000000004", "123456789012345678901234567890", ".e1", "5.e-3", "-.5", " 1",
		    "1 ", "\t2", "1\xC2\xA0", "\xC2\xA0" "1", "\xEF\xBC\x91", "1_000", "2147483647", "2147483648",
		    "-2147483648", "-2147483649", "999999999", "1000000000", "+999999999", "0000000000001", "1e0000000000001",
		    "0." "00000000000000000000000000000000000000000000000000000000000000000000000000001"};
		if (r.below(6) == 0)
		{
			return Specials[r.below(sizeof(Specials) / sizeof(Specials[0]))];
		}
		std::string s;
		switch (r.below(4))
		{
		case 0:
			s += '-';
			break;
		case 1:
			s += '+';
			break;
		default:
			break;
		}
		const std::uint32_t intDigits = r.below(4) == 0 ? r.below(40) : r.below(5);
		for (std::uint32_t i = 0; i < intDigits; ++i)
		{
			s += static_cast<char>('0' + r.below(10));
		}
		if (r.below(4) != 0)
		{
			s += '.';
			const std::uint32_t fracDigits = r.below(4) == 0 ? r.below(70) : r.below(9);
			for (std::uint32_t i = 0; i < fracDigits; ++i)
			{
				s += static_cast<char>('0' + r.below(10));
			}
		}
		if (r.below(3) == 0)
		{
			s += r.below(2) ? 'e' : 'E';
			switch (r.below(3))
			{
			case 0:
				s += '-';
				break;
			case 1:
				s += '+';
				break;
			default:
				break;
			}
			const std::uint32_t expDigits = r.below(5);
			for (std::uint32_t i = 0; i < expDigits; ++i)
			{
				s += static_cast<char>('0' + r.below(10));
			}
		}
		if (r.below(50) == 0)
		{
			s += Pieces[r.below(sizeof(Pieces) / sizeof(Pieces[0]))];
		}
		return s;
	}

	template <typename T>
	bool SameBits(T a, T b)
	{
		return std::memcmp(&a, &b, sizeof(T)) == 0;
	}

	//! Encodes a code point as UTF-8 (no surrogate)
	std::string Utf8(char32_t cp)
	{
		std::string s;
		if (cp < 0x80)
		{
			s += static_cast<char>(cp);
		}
		else if (cp < 0x800)
		{
			s += static_cast<char>(0xC0 | (cp >> 6));
			s += static_cast<char>(0x80 | (cp & 0x3F));
		}
		else if (cp < 0x10000)
		{
			s += static_cast<char>(0xE0 | (cp >> 12));
			s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
			s += static_cast<char>(0x80 | (cp & 0x3F));
		}
		else
		{
			s += static_cast<char>(0xF0 | (cp >> 18));
			s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
			s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
			s += static_cast<char>(0x80 | (cp & 0x3F));
		}
		return s;
	}

	//! The tokens of Qt (QString::simplified().split(' ', Qt::SkipEmptyParts)) and of ccUtf8Text::Tokens are the same
	bool SameTokens(const std::string& line, QString& why)
	{
		const QStringList expected = Decode(line).simplified().split(QChar(' '), Qt::SkipEmptyParts);
		QStringList       actual;
		ccUtf8Text::Tokens tokens(line);
		std::string_view   token;
		while (tokens.next(token))
		{
			actual << Decode(token);
		}
		if (expected != actual)
		{
			why = QString("line '%1': Qt %2 tokens [%3], ccUtf8Text %4 tokens [%5]")
			          .arg(QString::fromStdString(Printable(line)))
			          .arg(expected.size())
			          .arg(expected.join('|'))
			          .arg(actual.size())
			          .arg(actual.join('|'));
			return false;
		}
		return true;
	}

	//! The lines of QTextStream::readLine and of ccUtf8Text::LineReader over ccUtf8File are the same
	/** The text is written to 'filename' and read back both ways.
	**/
	bool SameLines(const std::string& text, const QString& filename, QString& why)
	{
		{
			QFile file(filename);
			if (!file.open(QFile::WriteOnly) || file.write(text.data(), static_cast<qint64>(text.size())) != static_cast<qint64>(text.size()))
			{
				why = "cannot write " + filename;
				return false;
			}
		}
		QStringList expected;
		{
			QFile file(filename);
			if (!file.open(QFile::ReadOnly))
			{
				why = "cannot read " + filename;
				return false;
			}
			QTextStream stream(&file);
			for (QString line = stream.readLine(); !line.isNull(); line = stream.readLine())
			{
				expected << line;
			}
		}
		std::unique_ptr<ccUtf8File> utf8 = ccUtf8File::Open(filename);
		if (!utf8)
		{
			why = "cannot open " + filename;
			return false;
		}
		QStringList            actual;
		ccUtf8Text::LineReader reader(utf8->text());
		std::string_view       line;
		while (reader.next(line))
		{
			actual << Decode(line);
		}
		if (reader.offset() != utf8->text().size())
		{
			why = QString("offset %1 at the end of a text of %2 bytes").arg(reader.offset()).arg(utf8->text().size());
			return false;
		}
		if (expected != actual)
		{
			auto utf16 = [](const QStringList& lines)
			{
				QStringList out;
				for (const QString& l : lines)
				{
					QStringList units;
					for (QChar c : l)
					{
						units << QString::number(c.unicode(), 16);
					}
					out << units.join(',');
				}
				return out.join(" | ");
			};
			why = QString("text '%1': Qt %2 lines [%3], ccUtf8Text %4 lines [%5]")
			          .arg(QString::fromStdString(Printable(text)))
			          .arg(expected.size())
			          .arg(utf16(expected))
			          .arg(actual.size())
			          .arg(utf16(actual));
			return false;
		}
		return true;
	}

	//! ToDouble, ToFloat and ToInt give the bits of the Qt calls
	bool SameNumbers(const std::string& s, QString& why)
	{
		const QString qs = Decode(s);
		const double  d  = ccUtf8Text::ToDouble(s);
		const double  qd = qs.toDouble();
		if (!SameBits(d, qd))
		{
			why = QString("toDouble('%1'): Qt %2, ccUtf8Text %3").arg(QString::fromStdString(Printable(s))).arg(qd, 0, 'g', 17).arg(d, 0, 'g', 17);
			return false;
		}
		const float f  = ccUtf8Text::ToFloat(s);
		const float qf = qs.toFloat();
		if (!SameBits(f, qf))
		{
			why = QString("toFloat('%1'): Qt %2, ccUtf8Text %3").arg(QString::fromStdString(Printable(s))).arg(qf, 0, 'g', 9).arg(f, 0, 'g', 9);
			return false;
		}
		const int i  = ccUtf8Text::ToInt(s);
		const int qi = qs.toInt();
		if (i != qi)
		{
			why = QString("toInt('%1'): Qt %2, ccUtf8Text %3").arg(QString::fromStdString(Printable(s))).arg(qi).arg(i);
			return false;
		}
		return true;
	}
} // namespace

class TestUtf8Text : public QObject
{
	Q_OBJECT
  private slots:

	// SpaceLength is QChar::isSpace, for every code point
	void spaceLengthEveryCodePoint()
	{
		int spaces = 0;
		for (char32_t cp = 0; cp <= 0x10FFFF; ++cp)
		{
			if (cp >= 0xD800 && cp <= 0xDFFF)
			{
				continue; // surrogates have no UTF-8 form
			}
			const std::string s        = Utf8(cp);
			const std::size_t length   = ccUtf8Text::SpaceLength(s.data(), s.data() + s.size());
			const bool        expected = QChar::isSpace(cp);
			if (expected != (length != 0) || (length != 0 && length != s.size()))
			{
				QFAIL(qPrintable(QString("U+%1: QChar::isSpace %2, SpaceLength %3").arg(static_cast<uint>(cp), 4, 16, QChar('0')).arg(expected).arg(length)));
			}
			spaces += expected ? 1 : 0;
		}
		QCOMPARE(spaces, 25); // positive control: the walk saw every separator
	}

	// a truncated multi-byte space is not a space
	void spaceLengthTruncated()
	{
		const char nbsp[] = "\xC2\xA0";
		QCOMPARE(ccUtf8Text::SpaceLength(nbsp, nbsp + 1), static_cast<std::size_t>(0));
		const char ideographic[] = "\xE3\x80\x80";
		QCOMPARE(ccUtf8Text::SpaceLength(ideographic, ideographic + 2), static_cast<std::size_t>(0));
		QCOMPARE(ccUtf8Text::SpaceLength(ideographic, ideographic + 3), static_cast<std::size_t>(3));
	}

	void tokensMatchQt()
	{
		Lcg     r(1);
		QString why;
		for (int i = 0; i < 200000; ++i)
		{
			const std::string line = RandomText(r, 12);
			if (!SameTokens(line, why))
			{
				QFAIL(qPrintable(why));
			}
		}
	}

	// positive control: the comparison sees a tokenizer that splits differently
	void tokensControl()
	{
		const std::string line = "v 1\xC2\xA0" "2";
		const QStringList qt   = Decode(line).simplified().split(QChar(' '), Qt::SkipEmptyParts);
		QCOMPARE(qt.size(), 3);
		QStringList plainSpaceSplit = Decode(line).split(QChar(' '), Qt::SkipEmptyParts); // the wrong rule
		QVERIFY(plainSpaceSplit != qt);
	}

	void linesMatchQt()
	{
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString filename = dir.filePath("lines.txt");
		Lcg           r(2);
		QString       why;
		for (int i = 0; i < 5000; ++i)
		{
			// 'a' first: QTextStream would read a text starting with a UTF-16 or UTF-32 byte order mark as such
			const std::string text = "a" + RandomText(r, 30);
			if (!SameLines(text, filename, why))
			{
				QFAIL(qPrintable(why));
			}
		}
		// the last ones end with an incomplete (or invalid) UTF-8 sequence: QTextStream drops what its decoder waits on
		const char* const Fixed[] = {"a", "a\n", "a\r", "a\r\n", "a\n\n", "a\r\r", "a\r\r\n", "a\n\r", "a\n\r\n\r", "a\r\nb\rc\n",
		                             "a\xE3", "a\xE2\x80", "a\xF0\x9F\x98", "a\xC3\xA9\xE2", "a\xFF", "a\xED\xA0", "a\xC0",
		                             "a\xE3\r", "a\xE3\n", "a\xEF\xBB\xBF", "a\xEF\xBB"};
		for (const char* text : Fixed)
		{
			if (!SameLines(text, filename, why))
			{
				QFAIL(qPrintable(why));
			}
		}
		// the empty text: no line
		ccUtf8Text::LineReader reader{std::string_view()};
		std::string_view       line;
		QVERIFY(!reader.next(line));
	}

	void numbersMatchQt()
	{
		Lcg     r(3);
		QString why;
		int     plain = 0;
		for (int i = 0; i < 1000000; ++i)
		{
			const std::string s = RandomNumber(r);
			if (!SameNumbers(s, why))
			{
				QFAIL(qPrintable(why));
			}
			double unused = 0;
			plain += ccUtf8Text::Detail::ParsePlain(s, unused) ? 1 : 0;
		}
		// positive control: most numbers took the in-place path (the comparison is not only Qt against itself),
		// unless the standard library has no floating-point std::from_chars (then Qt parses them all)
		if (ccUtf8Text::Detail::FloatInPlace)
		{
			QVERIFY2(plain > 500000, qPrintable(QString("%1 numbers parsed in place").arg(plain)));
		}
		else
		{
			QCOMPARE(plain, 0);
		}
		for (int i = 0; i < 200000; ++i)
		{
			const std::string s = RandomText(r, 6);
			if (!SameNumbers(s, why))
			{
				QFAIL(qPrintable(why));
			}
		}
	}

	// the Qt-only path (QtToDouble...: what every number takes without floating-point std::from_chars)
	// gives the values of the default path, on the same number set as numbersMatchQt
	void qtOnlyPathMatchesDefault()
	{
		Lcg     r(3);
		QString why;
		for (int i = 0; i < 1000000; ++i)
		{
			const std::string s = RandomNumber(r);
			if (!SameBits(ccUtf8Text::ToDouble(s), ccUtf8Text::QtToDouble(s))
			    || !SameBits(ccUtf8Text::ToFloat(s), ccUtf8Text::QtToFloat(s))
			    || ccUtf8Text::ToInt(s) != ccUtf8Text::QtToInt(s))
			{
				QFAIL(qPrintable(QString("'%1': the Qt-only path differs from the default path").arg(QString::fromStdString(Printable(s)))));
			}
		}
		for (int i = 0; i < 200000; ++i)
		{
			const std::string s = RandomText(r, 6);
			if (!SameBits(ccUtf8Text::ToDouble(s), ccUtf8Text::QtToDouble(s))
			    || !SameBits(ccUtf8Text::ToFloat(s), ccUtf8Text::QtToFloat(s))
			    || ccUtf8Text::ToInt(s) != ccUtf8Text::QtToInt(s))
			{
				QFAIL(qPrintable(QString("'%1': the Qt-only path differs from the default path").arg(QString::fromStdString(Printable(s)))));
			}
		}
	}

	// this build parses in place where the standard library allows it, and not in TestUtf8TextQtOnly
	void floatInPlaceFollowsLibrary()
	{
#if defined(CC_TEST_QT_ONLY)
		QVERIFY(!ccUtf8Text::Detail::FloatInPlace); // forced by the build of TestUtf8TextQtOnly
#elif defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
		QVERIFY(ccUtf8Text::Detail::FloatInPlace);
#else
		QVERIFY(!ccUtf8Text::Detail::FloatInPlace);
#endif
		qInfo("floating-point std::from_chars in place: %s", ccUtf8Text::Detail::FloatInPlace ? "yes" : "no (Qt parses)");
	}

	// positive control: the bit comparison sees a one-ulp difference and the sign of zero
	void numbersControl()
	{
		QVERIFY(!SameBits(0.1, std::nextafter(0.1, 1.0)));
		QVERIFY(!SameBits(0.0, -0.0));
		QVERIFY(SameBits(ccUtf8Text::ToDouble("-0"), QString("-0").toDouble()));
	}

	void fileEncodings_data()
	{
		QTest::addColumn<QByteArray>("bytes");
		const QString text = QString::fromUtf8("v 1 2 3\r\ng \xC3\xA9t\xC3\xA9\n\xE2\x82\xAC end");
		QTest::newRow("utf8") << text.toUtf8();
		QTest::newRow("utf8 bom") << QByteArray("\xEF\xBB\xBF") + text.toUtf8();
		QTest::newRow("utf8 bom only") << QByteArray("\xEF\xBB\xBF");
		QTest::newRow("empty") << QByteArray();
		QTest::newRow("one byte") << QByteArray("v");
		QTest::newRow("invalid utf8") << QByteArray("v \xFF\xFE 1\n\xE2\x80");
		QTest::newRow("utf16le bom") << QByteArray(QStringEncoder(QStringConverter::Utf16LE, QStringConverter::Flag::WriteBom).encode(text));
		QTest::newRow("utf16be bom") << QByteArray(QStringEncoder(QStringConverter::Utf16BE, QStringConverter::Flag::WriteBom).encode(text));
		QTest::newRow("utf32le bom") << QByteArray(QStringEncoder(QStringConverter::Utf32LE, QStringConverter::Flag::WriteBom).encode(text));
		QTest::newRow("utf32be bom") << QByteArray(QStringEncoder(QStringConverter::Utf32BE, QStringConverter::Flag::WriteBom).encode(text));
		QTest::newRow("utf16le no bom") << QByteArray(QStringEncoder(QStringConverter::Utf16LE).encode(text));
	}

	// ccUtf8File gives the text QTextStream reads
	void fileEncodings()
	{
		QFETCH(QByteArray, bytes);
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString filename = dir.filePath("text.txt");
		{
			QFile file(filename);
			QVERIFY(file.open(QFile::WriteOnly));
			QCOMPARE(file.write(bytes), static_cast<qint64>(bytes.size()));
		}
		QString expected;
		{
			QFile file(filename);
			QVERIFY(file.open(QFile::ReadOnly));
			expected = QTextStream(&file).readAll();
		}
		std::unique_ptr<ccUtf8File> text = ccUtf8File::Open(filename);
		QVERIFY(text);
		QCOMPARE(Decode(text->text()), expected);
	}

	void fileMissing()
	{
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(!ccUtf8File::Open(dir.filePath("missing.txt")));
	}
};

QTEST_MAIN(TestUtf8Text)
#include "TestUtf8Text.moc"
