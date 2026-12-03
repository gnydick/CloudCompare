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
#include <optional>
#include <string>
#include <vector>

class QOpenGLFunctions_2_1;
class QOpenGLShaderProgram;

//! The uniform values that one GLSL program holds, and the one route that writes them. Generic: it knows no shader.
/** A GL program keeps its uniform values while it is not bound. So a write of the value that the program already holds
    changes nothing, and the table makes no GL call for it (a cheaper bind of a program per draw, #59).
    The table also keeps the location of each uniform (asked once per program and name).

    A write needs a Bound, and only Bind makes one, after a successful QOpenGLShaderProgram::bind. So the table never
    records a value that a failed bind kept from the program.
    The table is a child QObject of its program: it dies with it, so a table never outlives the values it describes.
    Bind compares the GL program id with the id of the last bind: when it changed, the table forgets every value.
    (Qt keeps one GL program per QOpenGLShaderProgram for its life: believed unreachable today; a guard for a change.)

    Unchecked: a second link() of a program resets its values to 0, and the table cannot see it (Qt has no hook for it).
    ccGLSL's display programs link once, before their first bind.
    Unchecked: every write of a uniform of a program goes through its table. ccGLSL::Set*Uniforms are the only writers of
    the display programs.
    Unchecked: no other program is bound while a Bound is used (a Bound is made and used in one short scope).
**/
class QCC_DB_LIB_API ccGLProgramUniforms : public QObject
{
  public:
	//! The proof of a successful bind of a program, and the only route that writes its uniforms
	class QCC_DB_LIB_API Bound
	{
	  public:
		Bound(Bound&&) noexcept = default;
		Bound(const Bound&)            = delete;
		Bound& operator=(const Bound&) = delete;
		Bound& operator=(Bound&&)      = delete;

		//! Sets an int (or sampler) uniform; no GL call when the program holds 'value'
		void setInt(const char* name, GLint value);
		//! Sets a float uniform; no GL call when the program holds 'value'
		void setFloat(const char* name, GLfloat value);
		//! Sets a vec3 uniform; no GL call when the program holds the value
		void setVec3(const char* name, GLfloat x, GLfloat y, GLfloat z);

		//! The GL functions of the bind
		QOpenGLFunctions_2_1* gl() const
		{
			return m_gl;
		}

	  private:
		friend class ccGLProgramUniforms;
		Bound(ccGLProgramUniforms& table, QOpenGLFunctions_2_1* gl)
		    : m_table(&table)
		    , m_gl(gl)
		{
		}

		ccGLProgramUniforms*  m_table;
		QOpenGLFunctions_2_1* m_gl;
	};

	//! Binds 'prog' (QOpenGLShaderProgram::bind). Empty when 'gl' is null or the bind fails: then nothing can be written.
	static std::optional<Bound> Bind(QOpenGLFunctions_2_1* gl, QOpenGLShaderProgram& prog);

	//! Number of glUniform calls that every table made, since the start of the process (for the tests)
	static std::uint64_t WriteCount();
	//! Number of writes that every table did not make (the program held the value), since the start of the process (for the tests)
	static std::uint64_t SkipCount();

  private:
	explicit ccGLProgramUniforms(QOpenGLShaderProgram& prog);

	//! The table of 'prog' (made at the first call)
	static ccGLProgramUniforms& Of(QOpenGLShaderProgram& prog);

	//! The kind of value of a uniform
	enum class Kind
	{
		Int,
		Float,
		Vec3
	};

	//! One uniform: its location and the value that the program holds (the bits of each component)
	struct Entry
	{
		std::string                  name;
		GLint                        location = -1;
		Kind                         kind     = Kind::Int;
		bool                         known    = false; // the program holds 'value' and 'kind'
		std::array<std::uint32_t, 3> value{};
	};

	//! The entry of 'name' (made with its location at the first call)
	Entry& entry(const char* name);
	//! Writes the value when the program does not hold it already
	void write(QOpenGLFunctions_2_1* gl, const char* name, Kind kind, const std::array<std::uint32_t, 3>& bits);

	QOpenGLShaderProgram& m_prog;
	//! The GL program id of the last bind (0: none)
	GLuint             m_programId = 0;
	std::vector<Entry> m_entries;
};
