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

// A display list that belongs to one OpenGL context: ccGLContextDisplayList (#276)
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
// The tests read the lists from GL (DisplayListNames), not from the object. The picture of a list is one GL state
// (the line width): a test sees which list ran from the width that GL holds after the call.
// Controls (#274): each test body is a template over the list class. A control runs it on a look-alike with a fault
// (FaultyList): the bare list name of the view code of before #276, and two more.

#include "DisplayListNames.h"
#include "GLTestHarness.h"
#include "TestControl.h"

// qCC_db
#include <ccGLContextDisplayList.h>

// Qt
#include <QObject>
#include <QOpenGLContext>
#include <QOpenGLFunctions_2_1>
#include <QTest>

// System
#include <set>
#include <type_traits>

namespace
{
	using Draw = ccGLContextDisplayList::Draw;

	//! Line width that GL holds before a call of a list
	constexpr GLfloat WidthBeforeACall = 1.0f;
	//! Line width that the picture of the tested list sets
	constexpr GLfloat WidthOfTheList = 3.0f;
	//! Line width that the lists of another owner set
	constexpr GLfloat WidthOfAnotherOwner = 7.0f;

	//! The line width of the current context
	GLfloat LineWidth()
	{
		GLfloat               width = -1.0f;
		QOpenGLFunctions_2_1* gl    = DisplayListNames::CurrentGL();
		if (gl)
		{
			gl->glGetFloatv(GL_LINE_WIDTH, &width);
		}
		return width;
	}

	void SetLineWidth(GLfloat width)
	{
		QOpenGLFunctions_2_1* gl = DisplayListNames::CurrentGL();
		if (gl)
		{
			gl->glLineWidth(width);
		}
	}

	//! The picture of the tested list: it sets the line width, and counts its calls
	struct Picture
	{
		int calls = 0;

		void operator()()
		{
			++calls;
			SetLineWidth(WidthOfTheList);
		}
	};

	//! Calls the list with the line width of before a call. \return what the list did
	template <class List>
	Draw CallWithResetWidth(List& list, Picture& picture)
	{
		SetLineWidth(WidthBeforeACall);
		return list.call(picture);
	}

	//! The faults of the look-alikes of ccGLContextDisplayList
	enum class Fault
	{
		BareName,         //!< a bare list name, as the view code of before #276: no test of the context, no release at its end
		KeptAtFree,       //!< BareName, and the release drops the name with no delete
		CompiledEachCall, //!< BareName, and each call compiles the list again
	};

	//! Look-alike of ccGLContextDisplayList with a fault (the controls of #274)
	template <Fault TheFault>
	class FaultyList
	{
	  public:
		template <class Compile>
		Draw call(Compile&& compile)
		{
			QOpenGLFunctions_2_1* gl = DisplayListNames::CurrentGL();
			if (!gl)
			{
				// no test of the context
				compile();
				return Draw::Direct;
			}
			bool compiled = false;
			if (m_name == 0 || TheFault == Fault::CompiledEachCall)
			{
				if (m_name == 0)
				{
					m_name = gl->glGenLists(1);
				}
				gl->glNewList(m_name, GL_COMPILE);
				compile();
				gl->glEndList();
				compiled = true;
			}
			gl->glCallList(m_name);
			return compiled ? Draw::Compiled : Draw::Replayed;
		}

		void free()
		{
			QOpenGLFunctions_2_1* gl = DisplayListNames::CurrentGL();
			if (m_name != 0 && gl && TheFault != Fault::KeptAtFree)
			{
				gl->glDeleteLists(m_name, 1);
			}
			m_name = 0;
		}

	  private:
		GLuint m_name = 0;
	};

	//! The union of two sets of names
	std::set<GLuint> Both(std::set<GLuint> a, const std::set<GLuint>& b)
	{
		a.insert(b.begin(), b.end());
		return a;
	}
} // namespace

//! Runs a test body on the list class, or on the look-alike of the control of this run
#define RUN_ON_THE_LIST(Body, ...) \
	do \
	{ \
		if (TestControl::Is("bare-list-name")) \
			Body<FaultyList<Fault::BareName>>(__VA_ARGS__); \
		else if (TestControl::Is("list-kept-at-free")) \
			Body<FaultyList<Fault::KeptAtFree>>(__VA_ARGS__); \
		else if (TestControl::Is("list-compiled-at-each-call")) \
			Body<FaultyList<Fault::CompiledEachCall>>(__VA_ARGS__); \
		else \
			Body<ccGLContextDisplayList>(__VA_ARGS__); \
	} while (false)

class TestGLContextDisplayList : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	//! The connection to the end of the context holds the address of the object: it cannot be copied or moved
	void listStaysInPlace()
	{
		QVERIFY(!std::is_copy_constructible<ccGLContextDisplayList>::value);
		QVERIFY(!std::is_copy_assignable<ccGLContextDisplayList>::value);
		QVERIFY(!std::is_move_constructible<ccGLContextDisplayList>::value);
		QVERIFY(!std::is_move_assignable<ccGLContextDisplayList>::value);
	}

	//! In one context, the list is compiled once, and each call replays it
	/** Control (TestGLContextDisplayListCompiledEachCallControl): a list that compiles at each call. **/
	void listIsCompiledOnceAndReplayedInItsContext()
	{
		RUN_ON_THE_LIST(ListIsCompiledOnceAndReplayedInItsContext);
	}

	//! The name of the list of an ended context is the name of a list of another owner in the next context:
	//! a call there compiles a new list, and does not replay the list of the other owner
	/** Control (TestGLContextDisplayListStaleNameReplayedControl): a bare list name. **/
	void nameOfAnEndedContextIsNotReplayed()
	{
		RUN_ON_THE_LIST(NameOfAnEndedContextIsNotReplayed);
	}

	//! The release in the next context deletes no list of another owner
	/** Control (TestGLContextDisplayListStaleNameDeletedControl): a bare list name. **/
	void nameOfAnEndedContextIsNotDeleted()
	{
		RUN_ON_THE_LIST(NameOfAnEndedContextIsNotDeleted);
	}

	void otherLiveContextGetsThePictureWithNoList_data()
	{
		QTest::addColumn<bool>("shared");
		QTest::newRow("shared") << true;
		QTest::newRow("not shared") << false;
	}

	//! In another context, while the context of the list lives: the picture is sent with no list, the list stays,
	//! a release there deletes nothing, and the released list is compiled again in its own context
	/** Control (TestGLContextDisplayListOtherContextControl, row "not shared"): a bare list name. **/
	void otherLiveContextGetsThePictureWithNoList()
	{
		QFETCH(bool, shared);
		RUN_ON_THE_LIST(OtherLiveContextGetsThePictureWithNoList, shared);
	}

	//! The release deletes the list in its context, and the next call compiles a new one
	/** Control (TestGLContextDisplayListKeptAtFreeControl): a release that drops the name with no delete. **/
	void freeDeletesTheListInItsContext()
	{
		RUN_ON_THE_LIST(FreeDeletesTheListInItsContext);
	}

	//! With no current context: no picture is sent, and nothing is held
	/** Control (TestGLContextDisplayListNoContextControl): a list with no test of the context. **/
	void noCurrentContextSendsNoPicture()
	{
		RUN_ON_THE_LIST(NoCurrentContextSendsNoPicture);
	}

	//! The end of the object deletes its list, when the context of the list is the current one
	/** Control (TestGLContextDisplayListNoReleaseAtEndControl): a bare list name has no release at its end. **/
	void endOfTheObjectDeletesItsListInItsContext()
	{
		RUN_ON_THE_LIST(EndOfTheObjectDeletesItsListInItsContext);
	}

  private:
	template <class List>
	void ListIsCompiledOnceAndReplayedInItsContext()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		const std::set<GLuint> before = DisplayListNames::Live();
		List                   list;
		Picture                picture;

		QCOMPARE(CallWithResetWidth(list, picture), Draw::Compiled);
		QCOMPARE(picture.calls, 1);
		QCOMPARE(LineWidth(), WidthOfTheList);
		QCOMPARE(DisplayListNames::Added(before, DisplayListNames::Live()).size(), size_t(1));

		for (int i = 0; i < 2; ++i)
		{
			const Draw draw = CallWithResetWidth(list, picture);
			QVERIFY2(picture.calls == 1, "the list was compiled again in its context");
			QCOMPARE(draw, Draw::Replayed);
			QVERIFY2(LineWidth() == WidthOfTheList, "the replay of the list did not send its picture");
		}
		QCOMPARE(DisplayListNames::Added(before, DisplayListNames::Live()).size(), size_t(1));

		list.free();
	}

	//! The start of the two tests of the next context: a list of the first context, the end of that context, and a
	//! second context where the name of that list is the name of a list of another owner
	/** \param[out] others the lists of the other owner in the second context (the caller deletes them)
	    \return false when a step failed (the test failed, or is skipped)
	**/
	template <class List>
	bool ListOfAnEndedContext(GLTestHarnessPair& pair, List& list, Picture& picture, GLuint& name, std::set<GLuint>& others)
	{
		auto body = [&]()
		{
			if (!pair.createFirst())
				CC_GL_SKIP();
			const std::set<GLuint> before = DisplayListNames::Live();
			QCOMPARE(CallWithResetWidth(list, picture), Draw::Compiled);
			const std::set<GLuint> added = DisplayListNames::Added(before, DisplayListNames::Live());
			QCOMPARE(added.size(), size_t(1));
			name = *added.begin();

			pair.first.reset();
			QVERIFY(pair.createSecond(GLTestHarnessPair::Sharing::NotShared));
			others = DisplayListNames::MakeUpTo(name, [](QOpenGLFunctions_2_1* gl)
			                                    { gl->glLineWidth(WidthOfAnotherOwner); });
			// positive control: the name is a list of the other owner, and that list sets the other width
			QVERIFY(others.count(name) == 1);
			SetLineWidth(WidthBeforeACall);
			DisplayListNames::CurrentGL()->glCallList(name);
			QCOMPARE(LineWidth(), WidthOfAnotherOwner);
		};
		body();
		return !QTest::currentTestFailed() && pair.second != nullptr;
	}

	template <class List>
	void NameOfAnEndedContextIsNotReplayed()
	{
		GLTestHarnessPair pair;
		List              list;
		Picture           picture;
		GLuint            name = 0;
		std::set<GLuint>  others;
		if (!ListOfAnEndedContext(pair, list, picture, name, others))
		{
			return;
		}

		const Draw draw = CallWithResetWidth(list, picture);
		QVERIFY2(LineWidth() != WidthOfAnotherOwner, "the list of another owner was replayed: it has the name of the list of the ended context");
		QCOMPARE(LineWidth(), WidthOfTheList);
		QCOMPARE(draw, Draw::Compiled);
		QCOMPARE(picture.calls, 2);
		// the new list has a name of its own
		QCOMPARE(DisplayListNames::Added(others, DisplayListNames::Live()).size(), size_t(1));

		// and the release deletes that new list only
		list.free();
		QVERIFY(DisplayListNames::Live() == others);
		DisplayListNames::Delete(others);
	}

	template <class List>
	void NameOfAnEndedContextIsNotDeleted()
	{
		GLTestHarnessPair pair;
		List              list;
		Picture           picture;
		GLuint            name = 0;
		std::set<GLuint>  others;
		if (!ListOfAnEndedContext(pair, list, picture, name, others))
		{
			return;
		}

		list.free();
		QVERIFY2(DisplayListNames::Live().count(name) == 1, "a list of another owner was deleted: it has the name of the list of the ended context");
		QVERIFY(DisplayListNames::Live() == others);
		DisplayListNames::Delete(others);
	}

	template <class List>
	void OtherLiveContextGetsThePictureWithNoList(bool shared)
	{
		GLTestHarnessPair pair;
		if (!pair.createFirst())
			CC_GL_SKIP();
		const std::set<GLuint> firstBefore = DisplayListNames::Live();
		List                   list;
		Picture                picture;
		QCOMPARE(CallWithResetWidth(list, picture), Draw::Compiled);
		const std::set<GLuint> added = DisplayListNames::Added(firstBefore, DisplayListNames::Live());
		QCOMPARE(added.size(), size_t(1));
		const GLuint name = *added.begin();

		QVERIFY(pair.createSecond(shared ? GLTestHarnessPair::Sharing::Shared : GLTestHarnessPair::Sharing::NotShared));
		const std::set<GLuint> secondBefore = DisplayListNames::Live();
		// positive control: a share group shares its display lists
		QCOMPARE(secondBefore.count(name), size_t(shared ? 1 : 0));

		const Draw draw = CallWithResetWidth(list, picture);
		QVERIFY2(LineWidth() == WidthOfTheList, "the picture was not sent in another context than the one of the list");
		QCOMPARE(draw, Draw::Direct);
		QCOMPARE(picture.calls, 2);
		QVERIFY2(DisplayListNames::Live() == secondBefore, "a list was made in another context while the list of the first context lives");

		// a release in the other context deletes nothing
		list.free();
		QVERIFY(DisplayListNames::Live() == secondBefore);
		pair.first->makeCurrent();
		QVERIFY2(DisplayListNames::Live().count(name) == 1, "the release in another context deleted the list");

		// back in its context, the released list is not replayed: the call deletes it and compiles a new one
		QCOMPARE(CallWithResetWidth(list, picture), Draw::Compiled);
		QCOMPARE(picture.calls, 3);
		QCOMPARE(LineWidth(), WidthOfTheList);
		QVERIFY2(DisplayListNames::Live().size() == firstBefore.size() + 1, "the released list is still in GL after the next call in its context");

		list.free();
		QVERIFY(DisplayListNames::Live() == firstBefore);
		pair.second->makeCurrent();
	}

	template <class List>
	void FreeDeletesTheListInItsContext()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		const std::set<GLuint> before = DisplayListNames::Live();
		List                   list;
		Picture                picture;

		// a release with no list changes nothing
		list.free();
		QVERIFY(DisplayListNames::Live() == before);

		QCOMPARE(CallWithResetWidth(list, picture), Draw::Compiled);
		// positive control: the list is in GL
		QCOMPARE(DisplayListNames::Added(before, DisplayListNames::Live()).size(), size_t(1));

		list.free();
		QVERIFY2(DisplayListNames::Live() == before, "the list is still in GL after its release");

		QCOMPARE(CallWithResetWidth(list, picture), Draw::Compiled);
		QCOMPARE(picture.calls, 2);
		QCOMPARE(LineWidth(), WidthOfTheList);
		list.free();
		QVERIFY(DisplayListNames::Live() == before);
	}

	template <class List>
	void NoCurrentContextSendsNoPicture()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		const std::set<GLuint> before = DisplayListNames::Live();
		List                   list;
		Picture                picture;

		h.doneCurrent();
		QVERIFY(!QOpenGLContext::currentContext());
		const Draw draw = list.call(picture);
		QVERIFY2(picture.calls == 0, "the picture was sent with no current context");
		QCOMPARE(draw, Draw::NoContext);
		list.free();

		// positive control: with the context current, the same call compiles the list
		h.makeCurrent();
		QVERIFY(DisplayListNames::Live() == before);
		QCOMPARE(CallWithResetWidth(list, picture), Draw::Compiled);
		QCOMPARE(picture.calls, 1);

		// a release with no current context deletes nothing; the next call in the context of the list does it
		h.doneCurrent();
		list.free();
		h.makeCurrent();
		QCOMPARE(DisplayListNames::Added(before, DisplayListNames::Live()).size(), size_t(1));
		QCOMPARE(CallWithResetWidth(list, picture), Draw::Compiled);
		QCOMPARE(picture.calls, 2);
		QCOMPARE(DisplayListNames::Added(before, DisplayListNames::Live()).size(), size_t(1));
		list.free();
		QVERIFY(DisplayListNames::Live() == before);
	}

	template <class List>
	void EndOfTheObjectDeletesItsListInItsContext()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		const std::set<GLuint> before = DisplayListNames::Live();
		{
			List    list;
			Picture picture;
			QCOMPARE(CallWithResetWidth(list, picture), Draw::Compiled);
			// positive control: the list is in GL
			QCOMPARE(DisplayListNames::Added(before, DisplayListNames::Live()).size(), size_t(1));
		}
		const std::set<GLuint> after = DisplayListNames::Live();
		DisplayListNames::Delete(DisplayListNames::Added(before, after));
		QVERIFY2(after == before, "the list is still in GL after the end of its owner");
	}
};

QTEST_MAIN(TestGLContextDisplayList)
#include "TestGLContextDisplayList.moc"
