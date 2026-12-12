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

// The names of the data members that the text of a C++ header declares in a class (#264)
/** For a test that compares the members of a class with a list of another file (ccDataMemberList.h): the compile
    checks of such a list do not see a new member that does not change the size of the class.
    No C++ parser: it reads the declarations of the body of the class as the headers of this project write them.
    Static members, functions, types, and the members of nested classes are not in the result.
**/

// Qt
#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace HeaderDataMembers
{
	//! The text with no comment and no string
	inline QString WithoutComments(const QString& text)
	{
		QString    result;
		const auto size = text.size();
		for (qsizetype i = 0; i < size;)
		{
			if (text.mid(i, 2) == "//")
			{
				while (i < size && text[i] != '\n')
				{
					++i;
				}
			}
			else if (text.mid(i, 2) == "/*")
			{
				const qsizetype end = text.indexOf("*/", i + 2);
				i                   = (end < 0 ? size : end + 2);
				result += ' ';
			}
			else if (text[i] == '"')
			{
				++i;
				while (i < size && text[i] != '"')
				{
					i += (text[i] == '\\' ? 2 : 1);
				}
				++i;
				result += "\"\"";
			}
			else
			{
				result += text[i++];
			}
		}
		return result;
	}

	//! The index after the '}' of the '{' at 'open' (the size of the text when it has none)
	inline qsizetype AfterBlock(const QString& text, qsizetype open)
	{
		int depth = 0;
		for (qsizetype i = open; i < text.size(); ++i)
		{
			if (text[i] == '{')
			{
				++depth;
			}
			else if (text[i] == '}' && --depth == 0)
			{
				return i + 1;
			}
		}
		return text.size();
	}

	//! The body of the definition of a class (between its braces); a null string when the text does not define the class
	inline QString ClassBody(const QString& textWithoutComments, const QString& className)
	{
		// the head of a definition: 'class', an export macro or none, the name, then no ';' before the '{'
		const QRegularExpression head("\\b(?:class|struct)\\s+(?:\\w+\\s+)?" + QRegularExpression::escape(className) + "\\b[^;{]*\\{");
		const auto               match = head.match(textWithoutComments);
		if (!match.hasMatch())
		{
			return {};
		}
		const qsizetype open = match.capturedEnd() - 1;
		const qsizetype end  = AfterBlock(textWithoutComments, open);
		return textWithoutComments.mid(open + 1, end - open - 2);
	}

	//! The names that one declaration of the body of a class declares as data members (none for a function, a type, a static member)
	inline QStringList NamesOfDeclaration(QString declaration)
	{
		static const QRegularExpression accessLabel("\\b(?:public|protected|private|signals|Q_SIGNALS|Q_SLOTS|slots)\\s*:(?!:)");
		static const QRegularExpression templateArguments("<[^<>]*>");
		static const QRegularExpression initializer("=.*$", QRegularExpression::DotMatchesEverythingOption);
		static const QRegularExpression arraySize("\\[[^\\]]*\\]");
		static const QRegularExpression bitField(":\\s*\\d+\\s*$");
		static const QRegularExpression noMember("^(?:using|friend|typedef|enum|class|struct|union|template|Q_DECLARE\\w*|Q_DISABLE\\w*)\\b|\\b(?:static|operator)\\b");
		static const QRegularExpression lastName("(\\w+)\\s*$");

		declaration.remove(accessLabel);
		declaration = declaration.simplified();
		if (declaration.isEmpty() || noMember.match(declaration).hasMatch())
		{
			return {};
		}
		// 'std::map<a, b>' has a comma and 'std::function<void()>' has a bracket: the arguments of a template are no declarator
		for (qsizetype before = -1; before != declaration.size();)
		{
			before = declaration.size();
			declaration.remove(templateArguments);
		}
		declaration.remove(initializer);
		if (declaration.contains('('))
		{
			return {}; // a function
		}

		QStringList names;
		for (QString declarator : declaration.split(','))
		{
			declarator.remove(arraySize);
			declarator.remove(bitField);
			declarator.remove("{}");
			const auto name = lastName.match(declarator);
			if (name.hasMatch())
			{
				names << name.captured(1);
			}
		}
		return names;
	}

	//! The names of the data members that the header text declares in the class, in the order of the text
	/** \param defined set to whether the text defines the class **/
	inline QStringList Of(const QString& headerText, const QString& className, bool* defined = nullptr)
	{
		const QString body = ClassBody(WithoutComments(headerText), className);
		if (defined)
		{
			*defined = !body.isNull();
		}

		QStringList names;
		QString     declaration;
		for (qsizetype i = 0; i < body.size();)
		{
			const QChar c = body[i];
			if (c == '{')
			{
				// a block of the body: a function body ends its declaration; the braces of a type or of a start value do not
				i = AfterBlock(body, i);
				if (declaration.contains('('))
				{
					declaration.clear();
				}
				else
				{
					declaration += "{}";
				}
			}
			else if (c == ';')
			{
				names += NamesOfDeclaration(declaration);
				declaration.clear();
				++i;
			}
			else
			{
				declaration += c;
				++i;
			}
		}
		return names;
	}
} // namespace HeaderDataMembers
