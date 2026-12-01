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

// System
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <string_view>
#include <system_error>
#include <version>

// Floating-point std::from_chars is not in every standard library (Apple libc++ for older macOS targets).
// Without it, every number goes to Qt (QtToDouble...): the values are the same, only slower.
// A build may set CC_UTF8_TEXT_FLOAT_FROM_CHARS to 0 to take the Qt-only path (TestUtf8TextQtOnly does).
#ifndef CC_UTF8_TEXT_FLOAT_FROM_CHARS
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
#define CC_UTF8_TEXT_FLOAT_FROM_CHARS 1
#else
#define CC_UTF8_TEXT_FLOAT_FROM_CHARS 0
#endif
#endif

//! Scanning of UTF-8 text in place, with the rules of Qt's text classes (#188)
/** Each function gives the same result as the Qt call it names, for every byte string (invalid UTF-8 included),
    without making a QString:
    - LineReader::next              QTextStream::readLine (UTF-8, no BOM: see ccUtf8File)
    - SpaceLength, Tokens           QChar::isSpace, QString::simplified().split(' ', Qt::SkipEmptyParts)
    - ToDouble, ToFloat, ToInt      QString::fromUtf8(text).toDouble(), toFloat(), toInt()
    The number functions parse a plain decimal number in place with std::from_chars (correctly rounded, like the
    parser of QString) and hand any other text to Qt itself (QtToDouble...): an unusual form (inf, nan, hexadecimal,
    overflow, underflow, non-ASCII, very long) gets Qt's answer by construction. Where the standard library has no
    floating-point std::from_chars (Detail::FloatInPlace is false), Qt parses every floating-point number.
    TestUtf8Text checks each function against the Qt call (every code point for SpaceLength; random texts for the rest).
**/
namespace ccUtf8Text
{
	//! Byte length of the whitespace character that starts at 'p' (QChar::isSpace of the decoded character), or 0
	/** 'p' < 'end'. The characters: U+0009 to U+000D, U+0020, U+0085, U+00A0, U+1680, U+2000 to U+200A, U+2028,
	    U+2029, U+202F, U+205F, U+3000 (the Unicode separators, as QChar::isSpace).
	**/
	inline std::size_t SpaceLength(const char* p, const char* end) noexcept
	{
		const unsigned char c = static_cast<unsigned char>(*p);
		if (c < 0x80)
		{
			return (c == ' ' || (c >= '\t' && c <= '\r')) ? 1 : 0;
		}
		const std::ptrdiff_t left = end - p;
		if (c == 0xC2)
		{
			// U+0085, U+00A0
			return (left >= 2 && (static_cast<unsigned char>(p[1]) == 0x85 || static_cast<unsigned char>(p[1]) == 0xA0)) ? 2 : 0;
		}
		if (left < 3 || c < 0xE1 || c > 0xE3)
		{
			return 0;
		}
		const unsigned char c1 = static_cast<unsigned char>(p[1]);
		const unsigned char c2 = static_cast<unsigned char>(p[2]);
		switch (c)
		{
		case 0xE1: // U+1680
			return (c1 == 0x9A && c2 == 0x80) ? 3 : 0;
		case 0xE2:
			if (c1 == 0x80)
			{
				// U+2000 to U+200A, U+2028, U+2029, U+202F
				return ((c2 >= 0x80 && c2 <= 0x8A) || c2 == 0xA8 || c2 == 0xA9 || c2 == 0xAF) ? 3 : 0;
			}
			return (c1 == 0x81 && c2 == 0x9F) ? 3 : 0; // U+205F
		default: // 0xE3: U+3000
			return (c1 == 0x80 && c2 == 0x80) ? 3 : 0;
		}
	}

	//! The tokens of a line, separated by whitespace: QString::simplified().split(' ', Qt::SkipEmptyParts)
	class Tokens
	{
	  public:
		explicit Tokens(std::string_view line) noexcept
		    : m_p(line.data())
		    , m_end(line.data() + line.size())
		{
		}

		//! Gives the next token; false at the end of the line
		bool next(std::string_view& token) noexcept
		{
			for (std::size_t n = 0; m_p < m_end && (n = SpaceLength(m_p, m_end)) != 0;)
			{
				m_p += n;
			}
			if (m_p == m_end)
			{
				return false;
			}
			const char* start = m_p;
			while (m_p < m_end && SpaceLength(m_p, m_end) == 0)
			{
				++m_p;
			}
			token = std::string_view(start, static_cast<std::size_t>(m_p - start));
			return true;
		}

	  private:
		const char* m_p;
		const char* m_end;
	};

	//! The lines of a text: QTextStream::readLine
	/** A line ends at "\n" or "\r\n" (not part of the line); a "\r" at the very end of the text is not part of the last
	    line; a lone "\r" elsewhere stays in its line. The text ends after its last "\n": no empty line follows it.
	**/
	class LineReader
	{
	  public:
		explicit LineReader(std::string_view text) noexcept
		    : m_begin(text.data())
		    , m_p(text.data())
		    , m_end(text.data() + text.size())
		{
		}

		//! Gives the next line; false at the end of the text
		bool next(std::string_view& line) noexcept
		{
			if (m_p == m_end)
			{
				return false;
			}
			const char* start = m_p;
			const char* nl    = static_cast<const char*>(std::memchr(m_p, '\n', static_cast<std::size_t>(m_end - m_p)));
			const char* stop  = nl ? nl : m_end;
			m_p               = nl ? nl + 1 : m_end;
			if (stop != start && stop[-1] == '\r')
			{
				--stop;
			}
			line = std::string_view(start, static_cast<std::size_t>(stop - start));
			return true;
		}

		//! Bytes read so far (the lines given and their ends of line)
		std::size_t offset() const noexcept
		{
			return static_cast<std::size_t>(m_p - m_begin);
		}

	  private:
		const char* m_begin;
		const char* m_p;
		const char* m_end;
	};

	//! QString::fromUtf8(text).toDouble()
	QCC_DB_LIB_API double QtToDouble(std::string_view text);
	//! QString::fromUtf8(text).toFloat()
	QCC_DB_LIB_API float QtToFloat(std::string_view text);
	//! QString::fromUtf8(text).toInt()
	QCC_DB_LIB_API int QtToInt(std::string_view text);

	namespace Detail
	{
		//! Longest text parsed in place (a longer one goes to Qt)
		constexpr std::size_t MaxPlainLength = 64;

		//! Whether ParsePlain parses in place (floating-point std::from_chars exists); otherwise Qt parses every number
		constexpr bool FloatInPlace = (CC_UTF8_TEXT_FLOAT_FROM_CHARS != 0);

		//! Parses a plain decimal number [+-]digits[.digits][(e|E)[+-]digits] (one mantissa digit at least) in place
		/** Returns false for any other text, or when the value is not finite, or when it is zero (or subnormal)
		    although a mantissa digit is not 0 (an underflow): Qt gives the answer of those.
		**/
		inline bool ParsePlain(std::string_view text, double& value) noexcept
		{
#if !CC_UTF8_TEXT_FLOAT_FROM_CHARS
			(void)text;
			(void)value;
			return false;
#else
			const std::size_t n = text.size();
			if (n == 0 || n > MaxPlainLength)
			{
				return false;
			}
			const char* s = text.data();
			std::size_t i = (s[0] == '+' || s[0] == '-') ? 1 : 0;
			bool        digit = false;
			bool        nonZero = false;
			for (; i < n && s[i] >= '0' && s[i] <= '9'; ++i)
			{
				digit = true;
				nonZero |= (s[i] != '0');
			}
			if (i < n && s[i] == '.')
			{
				for (++i; i < n && s[i] >= '0' && s[i] <= '9'; ++i)
				{
					digit = true;
					nonZero |= (s[i] != '0');
				}
			}
			if (!digit)
			{
				return false;
			}
			if (i < n && (s[i] == 'e' || s[i] == 'E'))
			{
				++i;
				if (i < n && (s[i] == '+' || s[i] == '-'))
				{
					++i;
				}
				const std::size_t exponentStart = i;
				for (; i < n && s[i] >= '0' && s[i] <= '9'; ++i)
				{
				}
				if (i == exponentStart)
				{
					return false;
				}
			}
			if (i != n)
			{
				return false;
			}
			// std::from_chars takes no '+'
			const char* begin = (s[0] == '+') ? s + 1 : s;
			const auto  r     = std::from_chars(begin, s + n, value);
			if (r.ec != std::errc() || r.ptr != s + n)
			{
				return false;
			}
			return nonZero ? std::isnormal(value) : (value == 0);
#endif
		}

		//! Parses [+-]digits with 1 to 9 digits (no overflow) in place
		inline bool ParsePlainInt(std::string_view text, int& value) noexcept
		{
			const std::size_t n = text.size();
			if (n == 0)
			{
				return false;
			}
			const char* s     = text.data();
			std::size_t i     = (s[0] == '+' || s[0] == '-') ? 1 : 0;
			const std::size_t first = i;
			int         v     = 0;
			for (; i < n && s[i] >= '0' && s[i] <= '9'; ++i)
			{
				v = v * 10 + (s[i] - '0');
			}
			if (i != n || i == first || i - first > 9)
			{
				return false;
			}
			value = (s[0] == '-') ? -v : v;
			return true;
		}
	} // namespace Detail

	//! QString::fromUtf8(text).toDouble(): 0 if the text is not a number, an infinity on overflow
	inline double ToDouble(std::string_view text)
	{
		double value = 0.0;
		return Detail::ParsePlain(text, value) ? value : QtToDouble(text);
	}

	//! QString::fromUtf8(text).toFloat(): the double of ToDouble, rounded to the nearest float
	inline float ToFloat(std::string_view text)
	{
		double value = 0.0;
		if (Detail::ParsePlain(text, value) && std::fabs(value) <= std::numeric_limits<float>::max())
		{
			const float f = static_cast<float>(value);
			if (value == 0 || std::isnormal(f))
			{
				return f;
			}
		}
		return QtToFloat(text);
	}

	//! QString::fromUtf8(text).toInt(): base 10, 0 if the text is not an int (or overflows)
	inline int ToInt(std::string_view text)
	{
		int value = 0;
		return Detail::ParsePlainInt(text, value) ? value : QtToInt(text);
	}
} // namespace ccUtf8Text
