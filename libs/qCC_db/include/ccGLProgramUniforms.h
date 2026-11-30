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
#include <QObject>
#include <QOpenGLContext> // GL types

// System
#include <array>
#include <cstdint>
#include <vector>

class QOpenGLFunctions_2_1;
class QOpenGLShaderProgram;

//! The uniform values that one GLSL program holds, and the one route that writes them. Generic: it knows no shader.
/** A GL program keeps its uniform values while it is not bound. So a write of the value that the program already holds
    changes nothing, and the table makes no GL call for it (a cheaper bind of a program per draw, #59).
    The table also keeps the location of each uniform (asked once per program and name).

    The table is a child QObject of its program: it dies with it, so a table never outlives the values it describes.
    Unchecked: the program is bound at each write (glUniform writes to the bound program), as before the table.
    Unchecked: every write of a uniform of a program that has a table goes through the table, and the program is linked
    once (a link resets the values). ccGLSL's display programs keep both: ccGLSL::Set*Uniforms are their only writers.
**/
class QCC_DB_LIB_API ccGLProgramUniforms : public QObject
{
  public:
	//! The table of 'prog' (made at the first call)
	static ccGLProgramUniforms& Of(QOpenGLShaderProgram& prog);

	//! Sets an int (or sampler) uniform of the program, which is bound; no GL call when the program holds 'value'
	void setInt(QOpenGLFunctions_2_1* gl, const char* name, GLint value);
	//! Sets a float uniform of the program, which is bound; no GL call when the program holds 'value'
	void setFloat(QOpenGLFunctions_2_1* gl, const char* name, GLfloat value);
	//! Sets a vec3 uniform of the program, which is bound; no GL call when the program holds the value
	void setVec3(QOpenGLFunctions_2_1* gl, const char* name, GLfloat x, GLfloat y, GLfloat z);

	//! Number of glUniform calls that every table made, since the start of the process (for the tests)
	static std::uint64_t WriteCount();
	//! Number of writes that every table did not make (the program held the value), since the start of the process (for the tests)
	static std::uint64_t SkipCount();

  private:
	explicit ccGLProgramUniforms(QOpenGLShaderProgram& prog);

	//! The kind of value of a uniform (a name keeps the kind of its first write)
	enum class Kind
	{
		Int,
		Float,
		Vec3
	};

	//! One uniform: its location and the value that the program holds (the bits of each component)
	struct Entry
	{
		const char*                  name     = nullptr; // a literal of the caller (compared by content)
		GLint                        location = -1;
		Kind                         kind     = Kind::Int;
		bool                         known    = false; // the program holds 'value' (false: never written through the table)
		std::array<std::uint32_t, 3> value{};
	};

	//! The entry of 'name' (made with its location at the first call)
	Entry& entry(const char* name, Kind kind);
	//! Writes the value when the program does not hold it already
	void write(QOpenGLFunctions_2_1* gl, const char* name, Kind kind, const std::array<std::uint32_t, 3>& bits);

	QOpenGLShaderProgram& m_prog;
	std::vector<Entry>    m_entries;
};
