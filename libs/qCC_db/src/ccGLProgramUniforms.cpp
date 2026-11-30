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

#include "../include/ccGLProgramUniforms.h"

// Qt
#include <QOpenGLFunctions_2_1>
#include <QOpenGLShaderProgram>

// System
#include <atomic>
#include <cassert>
#include <cstring>

namespace
{
	std::atomic<std::uint64_t> s_writeCount{0};
	std::atomic<std::uint64_t> s_skipCount{0};

	//! The bits of a float (a value compares equal only to the same bits)
	std::uint32_t BitsOf(GLfloat value)
	{
		static_assert(sizeof(GLfloat) == sizeof(std::uint32_t), "a GLfloat is 32 bits");
		std::uint32_t bits = 0;
		std::memcpy(&bits, &value, sizeof(bits));
		return bits;
	}

	GLfloat FloatOf(std::uint32_t bits)
	{
		GLfloat value = 0;
		std::memcpy(&value, &bits, sizeof(value));
		return value;
	}
} // namespace

ccGLProgramUniforms::ccGLProgramUniforms(QOpenGLShaderProgram& prog)
    : QObject(&prog) // a child of its program: it dies with it
    , m_prog(prog)
{
}

ccGLProgramUniforms& ccGLProgramUniforms::Of(QOpenGLShaderProgram& prog)
{
	for (QObject* child : prog.children())
	{
		if (auto* table = dynamic_cast<ccGLProgramUniforms*>(child))
		{
			return *table;
		}
	}
	// owned by 'prog' (QObject parent)
	return *new ccGLProgramUniforms(prog);
}

std::optional<ccGLProgramUniforms::Bound> ccGLProgramUniforms::Bind(QOpenGLFunctions_2_1* gl, QOpenGLShaderProgram& prog)
{
	if (!gl || !prog.bind())
	{
		// no Bound: no write, so the table records nothing that the program does not hold
		return std::nullopt;
	}

	ccGLProgramUniforms& table = Of(prog);
	const GLuint         id    = prog.programId();
	if (id != table.m_programId)
	{
		// another GL program: it holds none of the recorded values
		for (Entry& e : table.m_entries)
		{
			e.known = false;
		}
		table.m_programId = id;
	}
	return Bound(table, gl);
}

std::uint64_t ccGLProgramUniforms::WriteCount()
{
	return s_writeCount.load(std::memory_order_relaxed);
}

std::uint64_t ccGLProgramUniforms::SkipCount()
{
	return s_skipCount.load(std::memory_order_relaxed);
}

ccGLProgramUniforms::Entry& ccGLProgramUniforms::entry(const char* name)
{
	for (Entry& e : m_entries)
	{
		if (e.name == name)
		{
			return e;
		}
	}
	Entry e;
	e.name     = name;
	e.location = m_prog.uniformLocation(name);
	m_entries.push_back(e);
	return m_entries.back();
}

void ccGLProgramUniforms::write(QOpenGLFunctions_2_1* gl, const char* name, Kind kind, const std::array<std::uint32_t, 3>& bits)
{
	if (!name)
	{
		assert(false);
		return;
	}

	Entry& e = entry(name);
	if (e.known && e.kind == kind && e.value == bits)
	{
		// the program holds the value
		s_skipCount.fetch_add(1, std::memory_order_relaxed);
		return;
	}

	switch (kind)
	{
	case Kind::Int:
		gl->glUniform1i(e.location, static_cast<GLint>(bits[0]));
		break;
	case Kind::Float:
		gl->glUniform1f(e.location, FloatOf(bits[0]));
		break;
	case Kind::Vec3:
		gl->glUniform3f(e.location, FloatOf(bits[0]), FloatOf(bits[1]), FloatOf(bits[2]));
		break;
	}
	s_writeCount.fetch_add(1, std::memory_order_relaxed);

	e.kind  = kind;
	e.value = bits;
	e.known = true;
}

void ccGLProgramUniforms::Bound::setInt(const char* name, GLint value)
{
	m_table->write(m_gl, name, Kind::Int, {static_cast<std::uint32_t>(value), 0, 0});
}

void ccGLProgramUniforms::Bound::setFloat(const char* name, GLfloat value)
{
	m_table->write(m_gl, name, Kind::Float, {BitsOf(value), 0, 0});
}

void ccGLProgramUniforms::Bound::setVec3(const char* name, GLfloat x, GLfloat y, GLfloat z)
{
	m_table->write(m_gl, name, Kind::Vec3, {BitsOf(x), BitsOf(y), BitsOf(z)});
}
