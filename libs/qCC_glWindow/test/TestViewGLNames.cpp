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

// The GL names of the 3D view (#276): a GL name that the fork adds to the view is held by a type that binds it to
// its OpenGL context (ccGLContextBound, ccGLContextDisplayList, both of qCC_db). The compiler cannot refuse a bare
// number (a GLuint member) or a GL call that makes a name, so this test reads the text of the product files of
// the view (libs/qCC_glWindow/include/*.h and src/*.cpp, each file of the two folders).
// A line of code that names a GL object type, or that makes, deletes or replays a GL object by its name, must be
// a line of UpstreamLines: the lines of the GL names that upstream holds in the view (reference commit 6147c051;
// they are out of the scope of #276 and stay as they are). Any other such line fails the test.
// UpstreamLines is a list by hand. It can only make the test fail: a line of the view with no entry fails, and an
// entry with no line fails too, so the list holds no permit that nothing uses.
// What the test does not see:
// - a GL name that a file of another library holds for the view (a class of qCC_db that the view uses);
// - a name behind a type or a call that NamePattern does not have;
// - code after "//" inside a string literal of the same line.
// No GL. Controls (#274): each one runs the test on a copy of the two folders with one fault.

// qCC_db tests
#include <TestControl.h>

// Qt
#include <QDir>
#include <QFile>
#include <QMap>
#include <QObject>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>

// System
#include <utility>

namespace
{
	//! A GL object type, or a call that makes, deletes or replays a GL object by its name
	const char* const NamePattern = "\\b(GLuint|GLsync|GLhandleARB"
	                                "|glGen[A-Z][A-Za-z]*|glDelete[A-Z][A-Za-z]*|glCreate[A-Z][A-Za-z]*|glNewList|glCallLists?"
	                                "|QOpenGLBuffer|QOpenGLTexture|QOpenGLVertexArrayObject|QOpenGLFramebufferObject|QOpenGLShaderProgram)\\b"
	                                "|\\bnew\\s+ccFrameBufferObject\\b|\\bnew\\s+cc[A-Za-z]*Shader\\b";

	//! A line of the view that names a GL object of upstream
	struct UpstreamLine
	{
		const char* file;  //!< the file, from libs/qCC_glWindow
		const char* text;  //!< the line, with single spaces (QString::simplified)
		int         count; //!< how many lines of the file have this text
	};

	//! The lines of the GL names that upstream holds in the view (see the head of the file)
	const UpstreamLine UpstreamLines[] = {
	    // texture names that the callers give
	    {"include/ccGLUtils.h", "static void DisplayTexture2DPosition(GLuint texID, int x, int y, int w, int h, unsigned char alpha = 255, TextureArea area = Full);", 1},
	    {"include/ccGLUtils.h", "inline static void DisplayTexture2D(GLuint texID, int w, int h, unsigned char alpha = 255)", 1},
	    {"src/ccGLUtils.cpp", "void ccGLUtils::DisplayTexture2DPosition(GLuint texID, int x, int y, int w, int h, unsigned char alpha , TextureArea area )", 1},
	    {"src/ccGLUtils.cpp", "#include <QOpenGLTexture>", 1},
	    {"src/ccGLUtils.cpp", "QOpenGLTexture texture(image);", 1},
	    // the framebuffer of Qt
	    {"include/ccGLWindow.h", "GLuint defaultQtFBO() const override;", 1},
	    {"include/ccGLWindowStereo.h", "GLuint defaultQtFBO() const override;", 1},
	    {"include/ccGLWindowInterface.h", "virtual GLuint defaultQtFBO() const = 0;", 1},
	    {"src/ccGLWindow.cpp", "GLuint ccGLWindow::defaultQtFBO() const", 1},
	    {"src/ccGLWindowStereo.cpp", "GLuint ccGLWindowStereo::defaultQtFBO() const", 1},
	    // the display lists of the trihedron and of the circles of the pivot symbol
	    {"include/ccGLWindowInterface.h", "GLuint m_trihedronGLList;", 1},
	    {"include/ccGLWindowInterface.h", "GLuint m_pivotGLList;", 1},
	    {"src/ccGLWindowInterface.cpp", "constexpr GLuint GL_INVALID_LIST_ID = (~0);", 1},
	    {"src/ccGLWindowInterface.cpp", "glFunc->glDeleteLists(m_trihedronGLList, 1);", 1},
	    {"src/ccGLWindowInterface.cpp", "m_trihedronGLList = glFunc->glGenLists(1);", 1},
	    {"src/ccGLWindowInterface.cpp", "glFunc->glNewList(m_trihedronGLList, GL_COMPILE);", 1},
	    {"src/ccGLWindowInterface.cpp", "glFunc->glCallList(m_trihedronGLList);", 1},
	    {"src/ccGLWindowInterface.cpp", "glFunc->glDeleteLists(m_pivotGLList, 1);", 1},
	    {"src/ccGLWindowInterface.cpp", "m_pivotGLList = glFunc->glGenLists(1);", 1},
	    {"src/ccGLWindowInterface.cpp", "glFunc->glNewList(m_pivotGLList, GL_COMPILE);", 1},
	    {"src/ccGLWindowInterface.cpp", "glFunc->glCallList(m_pivotGLList);", 1},
	    // the textures of the texts
	    {"include/ccGLWindowInterface.h", "#include <QOpenGLTexture>", 1},
	    {"include/ccGLWindowInterface.h", "using SharedTexture = QSharedPointer<QOpenGLTexture>;", 1},
	    {"src/ccGLWindowInterface.cpp", "texture.reset(new QOpenGLTexture(QOpenGLTexture::Target2D));", 2},
	    {"src/ccGLWindowInterface.cpp", "texture->setMinificationFilter(QOpenGLTexture::Linear);", 1},
	    {"src/ccGLWindowInterface.cpp", "texture->setMagnificationFilter(QOpenGLTexture::Linear);", 1},
	    {"src/ccGLWindowInterface.cpp", "texture->setFormat(QOpenGLTexture::RGBA8_UNorm);", 1},
	    {"src/ccGLWindowInterface.cpp", "texture->setData(QOpenGLTexture::RGBA, QOpenGLTexture::UInt32_RGBA8_Rev, textImage.bits());", 1},
	    // the shaders
	    {"src/ccGLWindowInterface.cpp", "ccColorRampShader* colorRampShader = new ccColorRampShader();", 1},
	    {"src/ccGLWindowInterface.cpp", "ccShader* renderingShader = new ccShader();", 1},
	    // the frame buffer objects and their textures
	    {"src/ccGLWindowInterface.cpp", "_fbo = new ccFrameBufferObject();", 1},
	    {"src/ccGLWindowInterface.cpp", "fbo = new ccFrameBufferObject();", 1},
	    {"src/ccGLWindowInterface.cpp", "GLuint screenTex = 0;", 1},
	    {"src/ccGLWindowInterface.cpp", "GLuint depthTex = currentFBO->getDepthTexture();", 1},
	    {"src/ccGLWindowInterface.cpp", "GLuint colorTex = currentFBO->getColorTexture();", 1},
	    {"src/ccGLWindowInterface.cpp", "GLuint depthTex = fbo->getDepthTexture();", 1},
	    {"src/ccGLWindowInterface.cpp", "GLuint colorTex = fbo->getColorTexture();", 1},
	};

	//! A source text with no comment: the comments are spaces, the line ends stay
	QString WithoutComments(const QString& text)
	{
		QString out = text;
		enum class In
		{
			Code,
			LineComment,
			BlockComment
		} in = In::Code;
		for (qsizetype i = 0; i < out.size(); ++i)
		{
			const QChar c    = out[i];
			const QChar next = (i + 1 < out.size()) ? out[i + 1] : QChar();
			switch (in)
			{
			case In::Code:
				if (c == '/' && next == '/')
				{
					in     = In::LineComment;
					out[i] = ' ';
				}
				else if (c == '/' && next == '*')
				{
					in         = In::BlockComment;
					out[i]     = ' ';
					out[i + 1] = ' ';
					++i;
				}
				break;
			case In::LineComment:
				if (c == '\n')
				{
					in = In::Code;
				}
				else
				{
					out[i] = ' ';
				}
				break;
			case In::BlockComment:
				if (c == '*' && next == '/')
				{
					in         = In::Code;
					out[i]     = ' ';
					out[i + 1] = ' ';
					++i;
				}
				else if (c != '\n')
				{
					out[i] = ' ';
				}
				break;
			}
		}
		return out;
	}

	//! One line of code that names a GL object
	struct NameLine
	{
		int     line = 0; //!< line number in its file, from 1
		QString text;     //!< the code of the line, with single spaces
	};

	//! The lines of code of a source text that name a GL object (NamePattern)
	QList<NameLine> NameLinesOf(const QString& text)
	{
		static const QRegularExpression pattern(NamePattern);
		QList<NameLine>                 found;
		const QStringList               lines = WithoutComments(text).split('\n');
		for (qsizetype i = 0; i < lines.size(); ++i)
		{
			if (pattern.match(lines[i]).hasMatch())
			{
				found.append(NameLine{static_cast<int>(i) + 1, lines[i].simplified()});
			}
		}
		return found;
	}

	//! The text of a file ("" and 'ok' false when it cannot be read)
	QString TextOf(const QString& path, bool& ok)
	{
		QFile file(path);
		ok = file.open(QIODevice::ReadOnly | QIODevice::Text);
		return ok ? QString::fromUtf8(file.readAll()) : QString();
	}

	//! The product files of the view under a root folder: each header of include, each source of src
	QStringList ViewFiles(const QString& root)
	{
		QStringList files;
		for (const QString& name : QDir(root + "/include").entryList({"*.h"}, QDir::Files, QDir::Name))
		{
			files << "include/" + name;
		}
		for (const QString& name : QDir(root + "/src").entryList({"*.cpp"}, QDir::Files, QDir::Name))
		{
			files << "src/" + name;
		}
		return files;
	}

	//! What the scan of the view found
	struct Verdict
	{
		int         files = 0; //!< files read
		int         names = 0; //!< lines that name a GL object
		QStringList bare;      //!< lines that name a GL object and are no upstream line
		QStringList unused;    //!< upstream lines with no line (or fewer lines than their count) in the view
		QStringList unread;    //!< files that could not be read
	};

	//! Reads the product files of the view under 'root'
	Verdict ScanView(const QString& root)
	{
		QMap<std::pair<QString, QString>, int> left;
		for (const UpstreamLine& entry : UpstreamLines)
		{
			left[{QString(entry.file), QString(entry.text)}] += entry.count;
		}

		Verdict verdict;
		for (const QString& file : ViewFiles(root))
		{
			bool          ok   = false;
			const QString text = TextOf(root + "/" + file, ok);
			if (!ok)
			{
				verdict.unread << file;
				continue;
			}
			++verdict.files;
			for (const NameLine& hit : NameLinesOf(text))
			{
				++verdict.names;
				auto entry = left.find({file, hit.text});
				if (entry == left.end() || entry.value() == 0)
				{
					verdict.bare << QString("%1:%2: %3").arg(file).arg(hit.line).arg(hit.text);
				}
				else
				{
					--entry.value();
				}
			}
		}
		for (auto entry = left.constBegin(); entry != left.constEnd(); ++entry)
		{
			if (entry.value() > 0)
			{
				verdict.unused << QString("%1: %2 (%3 line(s) less than the list says)").arg(entry.key().first, entry.key().second).arg(entry.value());
			}
		}
		return verdict;
	}

	//! Copies the product files of the view to 'to' (the look-alike tree of a control)
	bool CopyView(const QString& from, const QString& to)
	{
		if (!QDir().mkpath(to + "/include") || !QDir().mkpath(to + "/src"))
		{
			return false;
		}
		for (const QString& file : ViewFiles(from))
		{
			if (!QFile::copy(from + "/" + file, to + "/" + file))
			{
				return false;
			}
		}
		return true;
	}

	//! Writes a text file (it replaces the file)
	bool Write(const QString& path, const QString& text)
	{
		QFile::remove(path);
		QFile file(path);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
		{
			return false;
		}
		const QByteArray bytes = text.toUtf8();
		return file.write(bytes) == bytes.size();
	}

	//! Replaces one text of a file of a look-alike tree. \return false when the file has not exactly one such text
	bool ReplaceOnce(const QString& path, const QString& before, const QString& after)
	{
		bool    ok   = false;
		QString text = TextOf(path, ok);
		if (!ok || text.count(before) != 1)
		{
			return false;
		}
		return Write(path, text.replace(before, after));
	}
} // namespace

//! The GL names of the 3D view: the fork holds none as a bare number (no GL)
class TestViewGLNames : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	//! The scan reads code, not comments, and gives each line that names a GL object
	/** Control (TestViewGLNamesScanControl): a sample with one more name. **/
	void scanGivesTheLinesThatNameAGLObject()
	{
		QString sample = "class Sample\n"                                 // 1
		                 "{\n"                                            // 2
		                 "\tGLuint m_list; // a list\n"                   // 3
		                 "\t// GLuint m_inALineComment;\n"                // 4
		                 "\t/* GLuint m_inABlockComment;\n"               // 5
		                 "\t   gl->glGenQueries(1, &id); */\n"            // 6
		                 "\tint   m_count;\n"                             // 7
		                 "\tvoid make() { gl->glGenBuffers(1, &m_b); }\n" // 8
		                 "\tvoid mip() { gl->glGenerateMipmap(t); }\n"    // 9
		                 "\tQOpenGLBuffer   m_buffer;\n"                  // 10
		                 "\tvoid end() { delete new  ccShader(); }\n"     // 11
		                 "};\n";
		if (TestControl::Is("sample-with-one-more-name"))
		{
			sample.replace("\tint   m_count;\n", "\tGLsync m_count;\n");
		}

		QStringList found;
		for (const NameLine& hit : NameLinesOf(sample))
		{
			found << QString("%1: %2").arg(hit.line).arg(hit.text);
		}
		const QStringList expected = {
		    "3: GLuint m_list;",
		    "8: void make() { gl->glGenBuffers(1, &m_b); }",
		    "10: QOpenGLBuffer m_buffer;",
		    "11: void end() { delete new ccShader(); }",
		};
		QVERIFY2(found == expected, qPrintable("the scan of the sample gives other lines than its GL names: " + found.join(" | ")));
	}

	//! Each line of the view that names a GL object is a line of an upstream name: the fork holds no bare GL name there
	/** Controls: a bare member (TestViewGLNamesBareMemberControl), a GL call in a new file
	    (TestViewGLNamesNewFileControl), a second line with the text of an upstream line
	    (TestViewGLNamesSecondUseControl), and an entry of the list with no line (TestViewGLNamesUnusedEntryControl). **/
	void forkHoldsNoBareGLNameInTheView()
	{
		QString       root = QStringLiteral(CC_GL_WINDOW_DIR);
		QTemporaryDir lookAlike;
		const bool    bareMember  = TestControl::Is("bare-member");
		const bool    newFile     = TestControl::Is("gl-call-in-a-new-file");
		const bool    secondUse   = TestControl::Is("second-use-of-an-upstream-line");
		const bool    unusedEntry = TestControl::Is("entry-with-no-line");
		if (bareMember || newFile || secondUse || unusedEntry)
		{
			QVERIFY(lookAlike.isValid());
			QVERIFY2(CopyView(root, lookAlike.path()), "the control could not copy the files of the view");
			root = lookAlike.path();
			if (bareMember)
			{
				QVERIFY(ReplaceOnce(root + "/include/ccGLWindowInterface.h", "\tGLuint m_pivotGLList;\n", "\tGLuint m_pivotGLList;\n\tGLuint m_queryOfTheFork;\n"));
			}
			if (newFile)
			{
				QVERIFY(Write(root + "/src/ccForkHelper.cpp", "void Make(QOpenGLFunctions_2_1* gl, unsigned& id)\n{\n\tgl->glGenQueries(1, &id);\n}\n"));
			}
			if (secondUse)
			{
				QVERIFY(ReplaceOnce(root + "/src/ccGLWindowInterface.cpp", "\tglFunc->glCallList(m_pivotGLList);\n", "\tglFunc->glCallList(m_pivotGLList);\n\tglFunc->glCallList(m_pivotGLList);\n"));
			}
			if (unusedEntry)
			{
				QVERIFY(ReplaceOnce(root + "/include/ccGLWindowInterface.h", "\tGLuint m_trihedronGLList;\n", "\tunsigned m_trihedronGLList;\n"));
			}
		}

		const Verdict verdict = ScanView(root);
		QVERIFY2(verdict.unread.isEmpty(), qPrintable("files of the view that the test could not read: " + verdict.unread.join(", ")));
		// positive controls: the test read the files of the view, and it saw their GL names
		QVERIFY2(verdict.files >= 10, qPrintable(QString("the test read %1 file(s) of the view under %2").arg(verdict.files).arg(root)));
		QVERIFY(verdict.names >= 30);

		QVERIFY2(verdict.bare.isEmpty(),
		         qPrintable("GL name(s) of the 3D view that no type binds to a context (hold the name in ccGLContextBound or ccGLContextDisplayList): " + verdict.bare.join(" | ")));
		QVERIFY2(verdict.unused.isEmpty(),
		         qPrintable("the list of the upstream GL names of the view (UpstreamLines) has an entry that the view does not have: " + verdict.unused.join(" | ")));
	}
};

QTEST_APPLESS_MAIN(TestViewGLNames)
#include "TestViewGLNames.moc"
