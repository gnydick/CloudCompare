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

// qCC_db
#include <ccColorScale.h>
#include <ccColorScalesManager.h>
#include <ccGLBufferSlot.h>
#include <ccGenericMesh.h>
#include <ccPointCloud.h>
#include <ccScalarField.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"
#include "TestControl.h"

// Qt
#include <QCoreApplication>
#include <QDir>
#include <QObject>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLTexture>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTest>

// System
#include <cstdint>
#include <memory>

namespace
{
	using CachedDrawTestHelpers::Render;

	using DrawPath = ccGenericMesh::DrawPath;

	//! One full chunk of the per-frame mesh path and a ragged last chunk
	constexpr unsigned TriangleCount = 65536 + 5;

	//! Cloud of 'count' points with colors, shown with its RGB (a grid of 100 columns in the XY plane)
	std::unique_ptr<ccPointCloud> MakeColoredCloud(unsigned count)
	{
		auto cloud = std::make_unique<ccPointCloud>(QString()); // no name: no PNG file
		if (!cloud->reserve(count) || !cloud->reserveTheRGBTable())
		{
			return nullptr;
		}
		for (unsigned i = 0; i < count; ++i)
		{
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(i % 100), static_cast<PointCoordinateType>(i / 100), 0));
			cloud->addColor(ccColor::Rgb(static_cast<ColorCompType>(64 + i % 192), 200, 90));
		}
		cloud->showColors(true);
		return cloud;
	}

	//! Draws a colored cloud on the old path (the whole-cloud GPU cache is off), then destroys the cloud
	/** What stays in the context after it is the process statics of that path: the per-frame VBOs of ccPointCloud.
	    \return false when the cloud cannot be built or the draw gives no picture
	**/
	bool DrawCloudOnPerFramePath(GLTestHarness& h)
	{
		std::unique_ptr<ccPointCloud> cloud = MakeColoredCloud(1000);
		if (!cloud)
		{
			return false;
		}
		ccGLCacheTestAccess::SetCloudCacheEnabled(false);
		const QImage image = RenderWithViewRule(h, *cloud);
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
		return GLTestHarness::DrawnFraction(image) > 0.0;
	}

	//! Cloud of 100 x 100 points with a shown scalar field of two values: the lowest in the left half, the highest in the right half
	/** With a relative scale, the left half has the first color of the scale and the right half has its last color.
	    \param scale the color scale of the scalar field
	**/
	std::unique_ptr<ccPointCloud> MakeTwoValueCloud(const ccColorScale::Shared& scale)
	{
		constexpr unsigned Side = 100;
		auto               cloud = std::make_unique<ccPointCloud>(QString()); // no name: no PNG file
		if (!cloud->reserve(Side * Side))
		{
			return nullptr;
		}
		for (unsigned i = 0; i < Side * Side; ++i)
		{
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(i % Side), static_cast<PointCoordinateType>(i / Side), 0));
		}
		const int index = cloud->addScalarField("two values");
		if (index < 0)
		{
			return nullptr;
		}
		ccScalarField::Shared sf = cloud->getCCScalarField(index);
		for (unsigned i = 0; i < Side * Side; ++i)
		{
			sf->setValue(i, (i % Side) < Side / 2 ? 0.0f : 1.0f);
		}
		sf->computeMinAndMax();
		sf->setColorScale(scale);
		cloud->setCurrentDisplayedScalarField(index);
		cloud->showSF(true);
		return cloud;
	}

	//! What the drawn pixels of a picture of MakeTwoValueCloud show, for the scale Blue>Green>Yellow>Red
	struct ScaleEnds
	{
		int blueLeft  = 0; //!< drawn pixels of the left part that are blue (the first color of the scale)
		int redRight  = 0; //!< drawn pixels of the right part that are red (the last color of the scale)
		int otherSeen = 0; //!< drawn pixels of the two parts with another color
	};

	//! Reads the drawn pixels of the two parts of a picture (the 16 columns about the middle are not read)
	ScaleEnds ReadScaleEnds(const QImage& image)
	{
		ScaleEnds    ends;
		const QImage blank = GLTestHarness::BlankImage();
		for (int y = 0; y < image.height(); ++y)
		{
			for (int x = 0; x < image.width(); ++x)
			{
				const QRgb pixel = image.pixel(x, y);
				if (pixel == blank.pixel(x, y) || (x >= image.width() / 2 - 8 && x < image.width() / 2 + 8))
				{
					continue;
				}
				const bool left = (x < image.width() / 2);
				const bool blue = (qBlue(pixel) > 200 && qRed(pixel) < 60 && qGreen(pixel) < 60);
				const bool red  = (qRed(pixel) > 200 && qBlue(pixel) < 60 && qGreen(pixel) < 60);
				if (left && blue)
				{
					++ends.blueLeft;
				}
				else if (!left && red)
				{
					++ends.redRight;
				}
				else
				{
					++ends.otherSeen;
				}
			}
		}
		return ends;
	}

	//! Draws MakeTwoValueCloud with a scale in a harness, then destroys the cloud (the context of the harness is current)
	/** \return the picture, or a null image when the cloud cannot be built or the draw gives none
	 **/
	QImage DrawTwoValueCloud(GLTestHarness& h, const ccColorScale::Shared& scale)
	{
		std::unique_ptr<ccPointCloud> cloud = MakeTwoValueCloud(scale);
		if (!cloud)
		{
			return {};
		}
		const QImage image = RenderWithViewRule(h, *cloud);
		h.makeCurrent();
		cloud.reset();
		return image;
	}

	//! Counts the buffer objects of a context at the moment Qt is about to destroy it
	/** QOpenGLContext::aboutToBeDestroyed is the last moment the context can be current. The count is taken on a
	    surface of this object, because the harness has released its own by then.
	**/
	class EndOfContextCount
	{
	  public:
		explicit EndOfContextCount(QOpenGLContext* context)
		{
			m_surface.setFormat(context->format());
			m_surface.create();
			// a direct connection: the slot runs inside the destruction, with the context still alive
			QObject::connect(context, &QOpenGLContext::aboutToBeDestroyed, &m_surface, [this, context]()
			                 {
				                 if (context->makeCurrent(&m_surface))
				                 {
					                 m_count = GLTestHarness::LiveBufferObjectCount();
					                 context->doneCurrent();
				                 }
				                 m_ran = true; }, Qt::DirectConnection);
		}

		//! Whether the context was destroyed
		bool ran() const
		{
			return m_ran;
		}
		//! The count at the end of the context (-1: the context could not be made current)
		int count() const
		{
			return m_count;
		}

	  private:
		QOffscreenSurface m_surface;
		bool              m_ran   = false;
		int               m_count = -1;
	};

	//! One run of GLHarnessNoTestProbe (a program with a harness and no running test)
	struct ProbeRun
	{
		bool       ran          = false; //!< the program started and ended in the time limit
		bool       endedWithZero = false; //!< it returned 0 from 'main'
		int        exitCode     = -1;
		QByteArray out;
		QByteArray err;

		//! The text of the run, for a failure message
		QString text() const
		{
			return QString("ran %1, exit code %2, output '%3', errors '%4'").arg(ran ? 1 : 0).arg(exitCode).arg(QString::fromLocal8Bit(out).trimmed(), QString::fromLocal8Bit(err).trimmed());
		}
	};

	//! The exit code of GLHarnessNoTestProbe with no usable GL context
	constexpr int ProbeNoGLExitCode = 3;

	//! Runs GLHarnessNoTestProbe (in the folder of this program) with one argument, as a child process
	ProbeRun RunProbe(const char* argument)
	{
		ProbeRun      run;
		const QString program = QDir(QCoreApplication::applicationDirPath()).filePath("GLHarnessNoTestProbe");
		// the messages of Qt go to the error stream of the child, with the default text
		QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
		environment.insert("QT_FORCE_STDERR_LOGGING", "1");
		environment.remove("QT_MESSAGE_PATTERN");
		environment.remove("QT_LOGGING_RULES");
		environment.remove("QT_LOGGING_CONF");
		environment.remove("QT_FATAL_WARNINGS");
		environment.remove("CC_TEST_CONTROL");

		QProcess process;
		process.setProcessEnvironment(environment);
		process.start(program, {QString::fromLatin1(argument)});
		if (!process.waitForStarted(30000) || !process.waitForFinished(60000))
		{
			process.kill();
			process.waitForFinished(5000);
			return run;
		}
		run.ran           = true;
		run.exitCode      = process.exitCode();
		run.endedWithZero = (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0);
		run.out           = process.readAllStandardOutput();
		run.err           = process.readAllStandardError();
		return run;
	}
} // namespace

//! The GL test harness leaves no GL buffer object of qCC_db in a context that ends (#179)
class TestGLHarnessTeardown : public QObject
{
	Q_OBJECT

  private slots:
	void cleanup();

	void bufferObjectCountFollowsEachBuffer();
	void bufferObjectCountNeedsACurrentContext();
	void refusalThatIsNotOfCreateGetsItsAnswerAtTheSkipMacro();
	void noBufferObjectIsLeftWhenTheContextEnds();
	void unsharedSecondHarnessStartsWithNoStaticOfTheFirstGroup();
	void harnessEndFailsATestWhoseObjectOutlivesTheContext();
	void lastHarnessOfAShareGroupChecksTheGroup();
	void namedCallLetsTheContextEndBeforeATestObject();
	void harnessEndWithNoRunningTestStopsTheProgram();

	void defaultScaleDrawsItsColorsInEachHarness();
	void harnessEndFailsATestWhoseScaleTextureOutlivesTheContext();
	void harnessEndFailsATestWhoseTextureOutlivesTheContext();
	void harnessEndTakesATextureThatTheTestDeleted();
	void namedCallLetsTheContextEndBeforeATexture();
};

void TestGLHarnessTeardown::cleanup()
{
	// a failed test can leave a cache off
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	ccGLCacheTestAccess::SetMeshCacheEnabled(true);
}

//! The counter of the other tests: it sees a buffer object from its first binding to its deletion
void TestGLHarnessTeardown::bufferObjectCountFollowsEachBuffer()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	QOpenGLFunctions_2_1* gl = h.gl();

	const int start = GLTestHarness::LiveBufferObjectCount();
	QVERIFY(start >= 0);

	GLuint ids[3] = {0, 0, 0};
	gl->glGenBuffers(3, ids);
	// a name is no buffer object before its first binding (glIsBuffer)
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start);

	gl->glBindBuffer(GL_ARRAY_BUFFER, ids[0]);
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start + 1);
	gl->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ids[1]);
	gl->glBindBuffer(GL_ARRAY_BUFFER, ids[2]);
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start + 3);
	gl->glBindBuffer(GL_ARRAY_BUFFER, 0);
	gl->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start + 3); // unbound buffers still exist

	gl->glDeleteBuffers(1, &ids[1]);
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start + 2);
	gl->glDeleteBuffers(1, &ids[0]);
	gl->glDeleteBuffers(1, &ids[2]);
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start);
	QCOMPARE(gl->glGetError(), static_cast<GLenum>(GL_NO_ERROR));

	// a buffer object that a slot of qCC_db holds
	const std::uint64_t slotsStart = ccGLBufferSlot::LiveBufferCount();
	{
		ccGLBufferSlot    slot;
		const float       values[3] = {1.0f, 2.0f, 3.0f};
		const std::size_t entries   = 3;
		QCOMPARE(slot.upload(gl, QOpenGLBuffer::VertexBuffer, GL_STATIC_DRAW, values, sizeof(values), entries, ccGLBufferSlot::Stamps{}), ccGLBufferSlot::Result::Ok);
		QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart + 1);
		QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start + 1);
	}
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart);
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start);
}

void TestGLHarnessTeardown::bufferObjectCountNeedsACurrentContext()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	QVERIFY(GLTestHarness::LiveBufferObjectCount() >= 0);
	// control (TestGLHarnessTeardownCountControl): the count is taken with the context still current. It is a number
	// of buffers then, as the count of a counter with no test of the current context
	if (!TestControl::Is("count-with-a-current-context"))
	{
		h.doneCurrent();
	}
	const int count = GLTestHarness::LiveBufferObjectCount();
	QVERIFY2(count == -1, qPrintable(QString("the count with no current context is not -1: %1").arg(count)));
}

// Look-alikes of CC_GL_SKIP for the controls of the test below (test code): each one has a fault that the test names
//! It returns, and gives no answer: a function that ends there is a silent pass
#define CC_LOOK_ALIKE_SKIP_THAT_ONLY_RETURNS() return
//! It gives the answer, and does not return: the function goes on with no GL context
#define CC_LOOK_ALIKE_SKIP_THAT_DOES_NOT_RETURN() TestMachine::Lacks(GLTestHarness::NoContextLack(), __FILE__, __LINE__)

//! A refusal that is not of GLTestHarness::create gives no answer to QTest; CC_GL_SKIP gives it, and ends the function (#79)
/** A shared second harness with no first one is refused before any context: 'create' is not called, so the function
    has no skip and no failure yet. A function that ends at CC_GL_SKIP after such a refusal must not be a silent pass.
    A plain run checks the refusal only, and returns: the macro would skip the function, or fail it.
    TestGLSkipMacroGivesTheAnswer runs the function with the name "ends-at-the-skip-macro" and CC_TEST_REQUIRE_GL=1:
    the function then ends at the macro, and must fail with the text of the lack.
    Unchecked by that test: a second failure after the first (CheckTestFailsAt.cmake reads one failure). The tests
    '<program>WithoutDesktopFailsWhenRequired' refuse a failure with another text in the programs that use the macro.
    Controls, each with a look-alike of the macro:
    - TestGLSkipMacroOnlyReturnsControl ("ends-at-a-macro-that-only-returns"): the function passes, and
      CheckTestFailsAt.cmake refuses a function that passes;
    - TestGLSkipMacroDoesNotReturnControl ("ends-at-a-macro-that-does-not-return"): the function goes on, and fails
      at the last line.
    No GL context is necessary.
**/
void TestGLHarnessTeardown::refusalThatIsNotOfCreateGetsItsAnswerAtTheSkipMacro()
{
	GLTestHarnessPair pair;
	const bool        created = pair.createSecond(GLTestHarnessPair::Sharing::Shared);
	QVERIFY(!created);
	QVERIFY2(!QTest::currentTestResolved(), "the refusal gave an answer: the function ends at the skip macro with an answer of 'create'");

	const bool atTheMacro       = TestControl::Is("ends-at-the-skip-macro");
	const bool atOneThatReturns = TestControl::Is("ends-at-a-macro-that-only-returns");
	const bool atOneThatGoesOn  = TestControl::Is("ends-at-a-macro-that-does-not-return");
	if (!atTheMacro && !atOneThatReturns && !atOneThatGoesOn)
	{
		return;
	}
	if (atTheMacro)
	{
		CC_GL_SKIP();
	}
	if (atOneThatReturns)
	{
		CC_LOOK_ALIKE_SKIP_THAT_ONLY_RETURNS();
	}
	if (atOneThatGoesOn)
	{
		CC_LOOK_ALIKE_SKIP_THAT_DOES_NOT_RETURN();
	}
	QFAIL("the function went on past the skip macro");
}

//! With no running test (a bench program), the end of a harness with a GL buffer left stops the program (qFatal)
/** The harness of this program always has a running test: a child process is the program with none
    (GLHarnessNoTestProbe). Positive control: the same program with no GL object left gets past the end of its
    harness and returns 0, so the stop comes from the object that is left.
    Control (TestGLHarnessTeardownFatalRouteControl): the checks of the stop on the run that leaves no object.
**/
void TestGLHarnessTeardown::harnessEndWithNoRunningTestStopsTheProgram()
{
	const ProbeRun clean = RunProbe("leaves-no-object");
	QVERIFY2(clean.ran, "GLHarnessNoTestProbe did not run");
	if (clean.exitCode == ProbeNoGLExitCode)
		CC_GL_SKIP();
	QVERIFY2(clean.endedWithZero && clean.out.contains("the harness ended"), qPrintable("positive control: " + clean.text()));

	const ProbeRun left = RunProbe(TestControl::Is("probe-leaves-no-object") ? "leaves-no-object" : "leaves-a-buffer");
	QVERIFY2(left.ran, "GLHarnessNoTestProbe did not run");
	QVERIFY2(!left.endedWithZero && !left.out.contains("the harness ended"), qPrintable("the program did not stop at the end of the harness: " + left.text()));
	QVERIFY2(left.err.contains("GLTestHarness: 1 GL buffer object(s) of test objects outlive the context of the harness"), qPrintable(left.text()));
}

//! A cloud drawn with per-frame VBOs, a mesh drawn from its GPU cache and with per-frame VBOs; then the context ends
/** Every count is back at its start value: the count of GL at the end of the context, and the count of the slots. **/
void TestGLHarnessTeardown::noBufferObjectIsLeftWhenTheContextEnds()
{
	auto h = std::make_unique<GLTestHarness>();
	if (!h->create())
		CC_GL_SKIP();

	const int           start      = GLTestHarness::LiveBufferObjectCount();
	const std::uint64_t slotsStart = ccGLBufferSlot::LiveBufferCount();
	QVERIFY(start >= 0);

	// the cloud: its per-frame VBOs are process statics, so they stay after the cloud (positive control of the count)
	QVERIFY(DrawCloudOnPerFramePath(*h));
	const int afterCloud = GLTestHarness::LiveBufferObjectCount();
	QVERIFY2(afterCloud > start, "the count does not see the per-frame VBOs of the cloud");
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart); // no slot holds them: only the count of GL sees them

	// the mesh: buffers of its GPU cache (slots), then the per-frame VBOs of the mesh shader path (process statics)
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h->context(), Mode::RGB));
		grid.mesh->setName(QString()); // no PNG file

		QVERIFY(!Render(*h, *grid.mesh, true).isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		QVERIFY(ccGLBufferSlot::LiveBufferCount() > slotsStart);
		const int afterCachedMesh = GLTestHarness::LiveBufferObjectCount();
		QVERIFY(afterCachedMesh > afterCloud);

		h->context().useVBOs = false;
		QVERIFY(!Render(*h, *grid.mesh, true).isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
		h->context().useVBOs = true;

		// the test destroys its mesh with the context current: the mesh frees the buffers of its cache
		h->makeCurrent();
		grid.sub.reset();
		grid.mesh.reset();
	}
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart);
	// the statics of the two per-frame paths are still there (positive control: the end below has something to release)
	QVERIFY(GLTestHarness::LiveBufferObjectCount() > afterCloud);

	EndOfContextCount atEnd(h->context().qGLContext);
	QVERIFY(!atEnd.ran());
	h.reset();
	QVERIFY(atEnd.ran());
	QCOMPARE(atEnd.count(), start);
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart);
}

//! GLTestHarnessPair: the statics of the first group are released when a second, unshared harness is created
/** The statics of qCC_db are of one share group. A draw in the second group would use buffers of the first one. **/
void TestGLHarnessTeardown::unsharedSecondHarnessStartsWithNoStaticOfTheFirstGroup()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();

	const int start = GLTestHarness::LiveBufferObjectCount();
	QVERIFY(start >= 0);
	QVERIFY(DrawCloudOnPerFramePath(*pair.first));
	QVERIFY2(GLTestHarness::LiveBufferObjectCount() > start, "the count does not see the per-frame VBOs of the cloud");

	if (!pair.createSecond(GLTestHarnessPair::Sharing::NotShared))
		CC_GL_SKIP();
	QCOMPARE(QOpenGLContext::currentContext(), pair.second->context().qGLContext);
	const int secondStart = GLTestHarness::LiveBufferObjectCount();

	// the first context is alive, and holds no static any more
	pair.first->makeCurrent();
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start);

	// the next draw in the second group creates its own statics, and none in the first group
	pair.second->makeCurrent();
	QVERIFY(DrawCloudOnPerFramePath(*pair.second));
	QVERIFY(GLTestHarness::LiveBufferObjectCount() > secondStart);
	pair.first->makeCurrent();
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start);
	pair.second->makeCurrent();
}

//! A test that keeps an object with a GL buffer past the end of its harness fails at that end (#179, owner ruling)
/** QEXPECT_FAIL takes the failure that the harness reports. With no failure from the harness, the next
    verification takes the expectation and fails as an unexpected pass: that is how this test can fail.
**/
void TestGLHarnessTeardown::harnessEndFailsATestWhoseObjectOutlivesTheContext()
{
	const std::uint64_t slotsStart = ccGLBufferSlot::LiveBufferCount();
	{
		auto h = std::make_unique<GLTestHarness>();
		if (!h->create())
			CC_GL_SKIP();

		// the test object: a mesh that drew from its GPU cache, so it holds GL buffers
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h->context(), Mode::RGB));
		grid.mesh->setName(QString()); // no PNG file
		QVERIFY(!Render(*h, *grid.mesh, true).isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		QVERIFY(ccGLBufferSlot::LiveBufferCount() > slotsStart);
		QVERIFY(GLTestHarness::LiveBufferObjectCount() > 0);

		// the harness ends first, with no call that allows it
		QEXPECT_FAIL("", "the check of the harness end: the mesh still holds GL buffers", Continue);
		h.reset();
		QVERIFY2(true, "takes the expectation when the harness end reported no failure");

		// (the mesh goes with no context)
	}
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart);
}

//! Two harnesses of one share group: the end of the first one is no end of the buffers, the end of the last one is
void TestGLHarnessTeardown::lastHarnessOfAShareGroupChecksTheGroup()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();
	if (!pair.createSecond(GLTestHarnessPair::Sharing::Shared))
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, pair.second->context(), Mode::RGB));
	grid.mesh->setName(QString()); // no PNG file
	QVERIFY(!Render(*pair.second, *grid.mesh, true).isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);

	// the group lives on in the first context: the buffers of the mesh are still usable there, and no failure comes
	pair.second.reset();
	QVERIFY(!QTest::currentTestFailed());
	pair.first->makeCurrent();
	QVERIFY(GLTestHarness::LiveBufferObjectCount() > 0);

	// the last context of the group ends with the mesh alive: the failure comes
	QEXPECT_FAIL("", "the check of the harness end: the mesh still holds GL buffers", Continue);
	pair.first.reset();
	QVERIFY2(true, "takes the expectation when the harness end reported no failure");
}

//! The subject "the context ends first": GLTestHarness::DestroyContextBeforeTestObjects ends the harness with no failure
void TestGLHarnessTeardown::namedCallLetsTheContextEndBeforeATestObject()
{
	const std::uint64_t slotsStart = ccGLBufferSlot::LiveBufferCount();
	{
		auto h = std::make_unique<GLTestHarness>();
		if (!h->create())
			CC_GL_SKIP();

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h->context(), Mode::RGB));
		grid.mesh->setName(QString()); // no PNG file
		QVERIFY(!Render(*h, *grid.mesh, true).isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		// positive control: the check of the harness end has buffers to find
		QVERIFY(GLTestHarness::LiveBufferObjectCount() > 0);

		GLTestHarness::DestroyContextBeforeTestObjects(h);
		QVERIFY(!h);
		QVERIFY(QOpenGLContext::currentContext() == nullptr);
		QVERIFY(!QTest::currentTestFailed());
		// the mesh still holds its buffers, and goes with no context
		QVERIFY(ccGLBufferSlot::LiveBufferCount() > slotsStart);
	}
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart);
}

//! A default color scale shows its colors in a harness that follows another one (#245)
/** A default scale is one object for the whole process, and it keeps one GL texture. The texture is of the context
    that drew the scale first: a later harness has another context, where that texture name is no texture.
    The expected colors are the first and the last color of the scale (blue and red), not a picture of a run.
**/
void TestGLHarnessTeardown::defaultScaleDrawsItsColorsInEachHarness()
{
	const ccColorScale::Shared scale = ccColorScalesManager::GetDefaultScale(ccColorScalesManager::BGYR);
	QVERIFY(scale);
	QCOMPARE(scale->getColorByRelativePos(0.0)->r, static_cast<ColorCompType>(0));
	QCOMPARE(scale->getColorByRelativePos(0.0)->b, static_cast<ColorCompType>(255));
	QCOMPARE(scale->getColorByRelativePos(1.0)->r, static_cast<ColorCompType>(255));
	QCOMPARE(scale->getColorByRelativePos(1.0)->b, static_cast<ColorCompType>(0));

	QImage first;
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		// positive control: the reading sees a picture with no color of the scale (a scale of the test, black only)
		ccColorScale::Shared black = ccColorScale::Create("black");
		black->insert(ccColorScaleElement(0.0, Qt::black), false);
		black->insert(ccColorScaleElement(1.0, Qt::black), true);
		const QImage    blackImage = DrawTwoValueCloud(h, black);
		const ScaleEnds blackEnds  = ReadScaleEnds(blackImage);
		QVERIFY(!blackImage.isNull());
		QCOMPARE(blackEnds.blueLeft, 0);
		QCOMPARE(blackEnds.redRight, 0);
		QVERIFY2(blackEnds.otherSeen > 1000, "the reading does not see the black points");

		first = DrawTwoValueCloud(h, scale);
		QVERIFY(!first.isNull());
		const ScaleEnds ends = ReadScaleEnds(first);
		QVERIFY2(ends.blueLeft > 1000, qPrintable(QString("first harness: %1 blue pixels in the left part").arg(ends.blueLeft)));
		QVERIFY2(ends.redRight > 1000, qPrintable(QString("first harness: %1 red pixels in the right part").arg(ends.redRight)));
		QCOMPARE(ends.otherSeen, 0);
		// positive control: the comparison of two pictures sees the colors
		QVERIFY(first != blackImage);
	}

	// a second harness, after the end of the first one: a new GL context that shares nothing
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	const QImage second = DrawTwoValueCloud(h, scale);
	QVERIFY(!second.isNull());
	const ScaleEnds ends = ReadScaleEnds(second);
	QVERIFY2(ends.blueLeft > 1000, qPrintable(QString("second harness: %1 blue pixels in the left part").arg(ends.blueLeft)));
	QVERIFY2(ends.redRight > 1000, qPrintable(QString("second harness: %1 red pixels in the right part").arg(ends.redRight)));
	QCOMPARE(ends.otherSeen, 0);
	QCOMPARE(second, first);
}

namespace
{
	//! Creates one texture object in the current context (a name is a texture object from its first binding)
	GLuint MakeTexture(QOpenGLFunctions_2_1* gl)
	{
		GLuint id = 0;
		gl->glGenTextures(1, &id);
		gl->glBindTexture(GL_TEXTURE_2D, id);
		gl->glBindTexture(GL_TEXTURE_2D, 0);
		return id;
	}
} // namespace

//! A test that keeps a color scale with its GL texture past the end of its harness fails at that end (#245)
/** The scale is of the test (not of the manager, whose scales the harness releases). Its texture would be no texture
    in the context of a later harness. QEXPECT_FAIL takes the failure that the harness reports. With no failure from
    the harness, the next verification takes the expectation and fails as an unexpected pass.
**/
void TestGLHarnessTeardown::harnessEndFailsATestWhoseScaleTextureOutlivesTheContext()
{
	ccColorScale::Shared scale = ccColorScale::Create("of the test");
	scale->insert(ccColorScaleElement(0.0, Qt::blue), false);
	scale->insert(ccColorScaleElement(1.0, Qt::red), true);
	{
		auto h = std::make_unique<GLTestHarness>();
		if (!h->create())
			CC_GL_SKIP();

		const QImage image = DrawTwoValueCloud(*h, scale);
		QVERIFY(!image.isNull());
		// positive control: the scale holds a texture object of this context (the cloud is gone, the scale is not)
		const QSharedPointer<QOpenGLTexture> texture = scale->getTexture(h->gl());
		QVERIFY(texture);
		QCOMPARE(h->gl()->glIsTexture(texture->textureId()), static_cast<GLboolean>(GL_TRUE));

		QEXPECT_FAIL("", "the check of the harness end: the scale still holds a GL texture", Continue);
		h.reset();
		QVERIFY2(true, "takes the expectation when the harness end reported no failure");
	}
	// (the scale goes with no context: Qt cannot delete its texture, which died with the context)
}

//! The same with a texture that the test itself created
void TestGLHarnessTeardown::harnessEndFailsATestWhoseTextureOutlivesTheContext()
{
	auto h = std::make_unique<GLTestHarness>();
	if (!h->create())
		CC_GL_SKIP();

	const GLuint id = MakeTexture(h->gl());
	QCOMPARE(h->gl()->glIsTexture(id), static_cast<GLboolean>(GL_TRUE));

	QEXPECT_FAIL("", "the check of the harness end: a GL texture is left", Continue);
	h.reset();
	QVERIFY2(true, "takes the expectation when the harness end reported no failure");
}

//! No failure for a texture that the test deleted, and none for a picture with a default scale and with a material texture
void TestGLHarnessTeardown::harnessEndTakesATextureThatTheTestDeleted()
{
	auto h = std::make_unique<GLTestHarness>();
	if (!h->create())
		CC_GL_SKIP();

	GLuint id = MakeTexture(h->gl());
	QCOMPARE(h->gl()->glIsTexture(id), static_cast<GLboolean>(GL_TRUE));
	h->gl()->glDeleteTextures(1, &id);
	QCOMPARE(h->gl()->glIsTexture(id), static_cast<GLboolean>(GL_FALSE));

	// textures of qCC_db that the harness releases: of a default scale, and of a material
	QVERIFY(!DrawTwoValueCloud(*h, ccColorScalesManager::GetDefaultScale(ccColorScalesManager::BGYR)).isNull());
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h->context(), Mode::Texture));
		grid.mesh->setName(QString()); // no PNG file
		QVERIFY(!Render(*h, *grid.mesh, true).isNull());
		h->makeCurrent();
		grid.sub.reset();
		grid.mesh.reset();
	}

	h.reset();
	QVERIFY(!QTest::currentTestFailed());
}

//! GLTestHarness::DestroyContextBeforeTestObjects ends the harness with no failure for a texture that is left
void TestGLHarnessTeardown::namedCallLetsTheContextEndBeforeATexture()
{
	auto h = std::make_unique<GLTestHarness>();
	if (!h->create())
		CC_GL_SKIP();

	// positive control: the check of the harness end has a texture to find
	const GLuint id = MakeTexture(h->gl());
	QCOMPARE(h->gl()->glIsTexture(id), static_cast<GLboolean>(GL_TRUE));

	GLTestHarness::DestroyContextBeforeTestObjects(h);
	QVERIFY(!h);
	QVERIFY(!QTest::currentTestFailed());
}

QTEST_MAIN(TestGLHarnessTeardown)
#include "TestGLHarnessTeardown.moc"
