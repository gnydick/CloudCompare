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
// ##########################################################################

// qCC_db
#include <ccUtf8Text.h>

// System
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

//! One corner of an OBJ face or polyline: 'v', 'v/vt', 'v//vn' or 'v/vt/vn' (an index not written is 0)
struct ObjCorner
{
	int v  = 0; //!< vertex index, as written (1-based, or negative: relative)
	int vt = 0; //!< texture coordinates index, as written
	int vn = 0; //!< normal index, as written
};

//! The content of one logical line of an OBJ file (continued lines already joined), parsed in place (#188)
/** The parse reads nothing but the bytes of the line: no state of the file (counts, materials, groups).
    The loader (ObjFilter::loadDevice) applies the lines in file order; the lines are parsed in blocks on worker
    threads with this class (ObjParsedLines.h; #188, step 2).
    The rules are those of the QString reader it replaces: tokens of QString::simplified().split(' '), numbers of
    QString::toDouble / toFloat / toInt (ccUtf8Text). The only writer of the values is parse().
**/
class ObjLine
{
  public:
	//! What the line is, from its first token
	enum class Kind
	{
		Skip,     //!< empty, or a comment ('#' or '/' first)
		Other,    //!< a first token the loader does not read
		Vertex,   //!< "v"
		TexCoord, //!< "vt"
		Normal,   //!< "vn"
		Group,    //!< "g" or "o"
		Face,     //!< a first token that starts with 'f'
		Polyline, //!< a first token that starts with 'l'
		UseMtl,   //!< "usemtl"
		MtlLib,   //!< "mtllib"
	};

	//! Parses a line (no end of line). The object keeps its buffers from one line to the next.
	void parse(std::string_view line)
	{
		m_kind            = Kind::Skip;
		m_tokenCount      = 0;
		m_values[0]       = m_values[1] = m_values[2] = 0.0;
		m_uv[0]           = m_uv[1] = 0.0f;
		m_malformedCorner = false;
		m_corners.clear();

		ccUtf8Text::Tokens tokens(line);
		std::string_view   token;
		if (!tokens.next(token))
		{
			return;
		}
		m_tokenCount = 1;
		if (token.front() == '/' || token.front() == '#')
		{
			return;
		}
		if (token == "v" || token == "vn")
		{
			m_kind = (token == "v" ? Kind::Vertex : Kind::Normal);
			for (; m_tokenCount <= 3 && tokens.next(token); ++m_tokenCount)
			{
				m_values[m_tokenCount - 1] = ccUtf8Text::ToDouble(token);
			}
		}
		else if (token == "vt")
		{
			m_kind = Kind::TexCoord;
			for (; m_tokenCount <= 2 && tokens.next(token); ++m_tokenCount)
			{
				m_uv[m_tokenCount - 1] = ccUtf8Text::ToFloat(token);
			}
		}
		else if (token == "g" || token == "o")
		{
			m_kind = Kind::Group;
		}
		else if (token.front() == 'f' || token.front() == 'l')
		{
			m_kind = (token.front() == 'f' ? Kind::Face : Kind::Polyline);
			for (; tokens.next(token); ++m_tokenCount)
			{
				if (!m_malformedCorner)
				{
					m_malformedCorner = !readCorner(token);
				}
			}
			return;
		}
		else if (token == "usemtl")
		{
			m_kind = Kind::UseMtl;
		}
		else if (token == "mtllib")
		{
			m_kind = Kind::MtlLib;
		}
		else
		{
			m_kind = Kind::Other;
			return;
		}
		// the other tokens are counted only
		while (tokens.next(token))
		{
			++m_tokenCount;
		}
	}

	Kind kind() const
	{
		return m_kind;
	}
	//! Number of tokens of the line, the first one included
	int tokenCount() const
	{
		return m_tokenCount;
	}
	//! Vertex, Normal: value 'i' (0, 1 or 2) as QString::toDouble reads it; 0 if the line has no such value
	double value(int i) const
	{
		return m_values[i];
	}
	//! TexCoord: value 'i' (0 or 1) as QString::toFloat reads it; 0 if the line has no such value
	float uv(int i) const
	{
		return m_uv[i];
	}
	//! Face, Polyline: the corners, up to the first malformed one (excluded)
	const std::vector<ObjCorner>& corners() const
	{
		return m_corners;
	}
	//! Face, Polyline: whether a corner has no vertex index ("/2", "//3"); corners() stops before it
	bool malformedCorner() const
	{
		return m_malformedCorner;
	}

  private:
	//! Reads a corner ('/' separated: vertex, texture coordinates, normal; more parts are ignored)
	bool readCorner(std::string_view token)
	{
		ObjCorner              corner;
		const std::size_t      slash1 = token.find('/');
		const std::string_view v      = token.substr(0, slash1);
		if (v.empty())
		{
			return false;
		}
		corner.v = ccUtf8Text::ToInt(v);
		if (slash1 != std::string_view::npos)
		{
			const std::string_view rest   = token.substr(slash1 + 1);
			const std::size_t      slash2 = rest.find('/');
			const std::string_view vt     = rest.substr(0, slash2);
			if (!vt.empty())
			{
				corner.vt = ccUtf8Text::ToInt(vt);
			}
			if (slash2 != std::string_view::npos)
			{
				const std::string_view rest2 = rest.substr(slash2 + 1);
				const std::string_view vn    = rest2.substr(0, rest2.find('/'));
				if (!vn.empty())
				{
					corner.vn = ccUtf8Text::ToInt(vn);
				}
			}
		}
		m_corners.push_back(corner);
		return true;
	}

	Kind                   m_kind            = Kind::Skip;
	int                    m_tokenCount      = 0;
	double                 m_values[3]       = {0.0, 0.0, 0.0};
	float                  m_uv[2]           = {0.0f, 0.0f};
	bool                   m_malformedCorner = false;
	std::vector<ObjCorner> m_corners;
};

//! Joins the lines of an OBJ text that are continued with '\' into one line (#188)
/** A line that ends with '\' goes on with the next line of the text: the '\' is removed, the next line is
    appended, and so on while the joined text ends with '\'. So an empty next line uncovers the character before the
    '\', and "a\\" then an empty line takes one more line. The only place of that rule: the lines of a block, the
    line continued over the end of a block and the join that a cancel stops all come from add().
**/
class ObjLineJoiner
{
  public:
	//! Adds the next line of the text; true when a whole line is there: line()
	bool add(std::string_view physicalLine)
	{
		if (!m_open)
		{
			m_pieces.clear();
			if (physicalLine.empty() || physicalLine.back() != '\\')
			{
				// the common case: the line is given as it is (not copied)
				m_single = physicalLine;
				return true;
			}
			m_joined.assign(physicalLine.data(), physicalLine.size());
		}
		else
		{
			m_joined.pop_back(); // the '\'
			m_joined.append(physicalLine.data(), physicalLine.size());
		}
		m_pieces.emplace_back(physicalLine);
		m_open = (!m_joined.empty() && m_joined.back() == '\\');
		return !m_open;
	}

	//! Whether the line goes on with the next line of the text (add() gave false)
	bool open() const
	{
		return m_open;
	}

	//! The line: whole after add() gave true, joined so far otherwise
	/** Valid until the next add(), and as long as the text given to the last add() (a line that is not continued is
	    not copied).
	**/
	std::string_view line() const
	{
		return m_pieces.empty() ? m_single : std::string_view(m_joined);
	}

	//! The lines of the text joined in line(), in order; none if the line is not continued
	const std::vector<std::string>& pieces() const
	{
		return m_pieces;
	}

	//! Number of lines joined to the first one
	std::size_t continuationLines() const
	{
		return m_pieces.empty() ? 0 : m_pieces.size() - 1;
	}

  private:
	bool                     m_open = false;
	std::string              m_joined; //!< open: not empty, ends with '\'
	std::string_view         m_single; //!< a line that is not continued
	std::vector<std::string> m_pieces;
};
