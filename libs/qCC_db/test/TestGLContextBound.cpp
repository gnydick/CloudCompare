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

// A value that belongs to one OpenGL context: ccGLContextBound (#81)
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
// The tests make no GL object: the value is a number, and the subject is who can read it.

#include "GLTestHarness.h"
#include "TestControl.h"

// qCC_db
#include <ccGLContextBound.h>

// Qt
#include <QObject>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QTest>

// System
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace
{
	//! The values of the tests
	constexpr int FirstValue  = 11;
	constexpr int SecondValue = 22;

	//! Gives a value to ccGLContextBound::currentOrMake, and counts its calls
	struct Maker
	{
		int value = 0;
		int calls = 0;

		std::optional<int> operator()()
		{
			++calls;
			return value;
		}
	};

	//! A context that counts the links to its end signal (QOpenGLContext::aboutToBeDestroyed)
	class EndLinkCountingContext : public QOpenGLContext
	{
	  public:
		int endLinks() const
		{
			return receivers(SIGNAL(aboutToBeDestroyed()));
		}
	};

	//! Look-alike of ccGLContextBound<int> with a fault: no function tests the current context (the controls of #274)
	/** It gives its value with no current context, and in another context than the one of the value. **/
	class HolderWithoutContextCheck
	{
	  public:
		bool bound() const
		{
			return m_value.has_value();
		}

		int* current()
		{
			return m_value ? &*m_value : nullptr;
		}

		template <class Make>
		int* currentOrMake(Make&& make)
		{
			if (!m_value)
			{
				m_value = std::forward<Make>(make)();
			}
			return current();
		}

		std::optional<int> takeCurrent()
		{
			std::optional<int> value = m_value;
			m_value.reset();
			return value;
		}

	  private:
		std::optional<int> m_value;
	};

	//! The value that the holder gives in the current context, or -1 when it gives none
	template <class Holder>
	int CurrentValue(Holder& bound)
	{
		const int* value = bound.current();
		return value ? *value : -1;
	}
} // namespace

class TestGLContextBound : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	//! The connection to the end of the context holds the address of the holder: it cannot be copied or moved
	void holderStaysInPlace()
	{
		QVERIFY(!std::is_copy_constructible<ccGLContextBound<int>>::value);
		QVERIFY(!std::is_copy_assignable<ccGLContextBound<int>>::value);
		QVERIFY(!std::is_move_constructible<ccGLContextBound<int>>::value);
		QVERIFY(!std::is_move_assignable<ccGLContextBound<int>>::value);
	}

	//! Control (TestGLContextBoundNoContextControl): the same checks on a holder with no test of the current context
	void noCurrentContextGivesNoValue()
	{
		if (TestControl::Is("holder-without-context-check"))
		{
			NoCurrentContextGivesNoValue<HolderWithoutContextCheck>();
		}
		else
		{
			NoCurrentContextGivesNoValue<ccGLContextBound<int>>();
		}
	}

  private:
	template <class Holder>
	void NoCurrentContextGivesNoValue()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		Holder bound;
		Maker  maker{FirstValue};

		h.doneCurrent();
		QVERIFY(!QOpenGLContext::currentContext());
		QVERIFY2(!bound.currentOrMake(maker), "a value was given with no current context");
		QCOMPARE(maker.calls, 0);
		QVERIFY(!bound.bound());

		// positive control: with the context current, the same call makes the value
		h.makeCurrent();
		QVERIFY(bound.currentOrMake(maker));
		QCOMPARE(maker.calls, 1);
		QCOMPARE(CurrentValue(bound), FirstValue);

		// the value of a context that is not current is not given
		h.doneCurrent();
		QVERIFY(bound.bound());
		QCOMPARE(CurrentValue(bound), -1);
		QVERIFY(!bound.takeCurrent());
		QVERIFY(bound.bound());
		h.makeCurrent();
	}

  private Q_SLOTS:
	//! The held value is used again: 'make' runs once per bound context
	void heldValueIsNotMadeAgain()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		ccGLContextBound<int> bound;
		Maker                 maker{FirstValue};
		int*                  first = bound.currentOrMake(maker);
		QVERIFY(first);
		maker.value = SecondValue;
		QCOMPARE(bound.currentOrMake(maker), first);
		QCOMPARE(maker.calls, 1);
		QCOMPARE(CurrentValue(bound), FirstValue);
	}

	void makeWithNoValueBindsNothing()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		ccGLContextBound<int> bound;
		int                   calls = 0;
		auto                  fails = [&calls]() -> std::optional<int>
		{
			++calls;
			return std::nullopt;
		};
		QVERIFY(!bound.currentOrMake(fails));
		QCOMPARE(calls, 1);
		QVERIFY(!bound.bound());
		QVERIFY(!bound.current());
	}

	void otherLiveContextGetsNoValue_data()
	{
		QTest::addColumn<bool>("shared");
		// a share group shares some GL objects, never all of them (a query object is of one context): the rule is the context
		QTest::newRow("shared") << true;
		QTest::newRow("not shared") << false;
	}

	//! In another context, while the context of the value lives: no value, no new value, and the held one stays
	/** Control (TestGLContextBoundOtherContextControl): the same checks on a holder with no test of the current context. **/
	void otherLiveContextGetsNoValue()
	{
		QFETCH(bool, shared);
		if (TestControl::Is("holder-without-context-check"))
		{
			OtherLiveContextGetsNoValue<HolderWithoutContextCheck>(shared);
		}
		else
		{
			OtherLiveContextGetsNoValue<ccGLContextBound<int>>(shared);
		}
	}

  private:
	template <class Holder>
	void OtherLiveContextGetsNoValue(bool shared)
	{
		GLTestHarnessPair pair;
		if (!pair.createFirst())
			CC_GL_SKIP();
		Holder bound;
		Maker  maker{FirstValue};
		QVERIFY(bound.currentOrMake(maker));

		QVERIFY(pair.createSecond(shared ? GLTestHarnessPair::Sharing::Shared : GLTestHarnessPair::Sharing::NotShared));
		maker.value = SecondValue;
		QVERIFY(bound.bound());
		QVERIFY2(CurrentValue(bound) == -1, "the value of a context was given in another context");
		QVERIFY(!bound.currentOrMake(maker));
		QCOMPARE(maker.calls, 1);
		QVERIFY(!bound.takeCurrent());
		QVERIFY(bound.bound());

		// positive control: back in its context, the value is there, and can be taken out
		pair.first->makeCurrent();
		QCOMPARE(CurrentValue(bound), FirstValue);
		const std::optional<int> taken = bound.takeCurrent();
		QVERIFY(taken.has_value());
		QCOMPARE(*taken, FirstValue);
		QVERIFY(!bound.bound());
		QVERIFY(!bound.current());

		// with no value held, the other context can bind its own
		pair.second->makeCurrent();
		QVERIFY(bound.currentOrMake(maker));
		QCOMPARE(maker.calls, 2);
		QCOMPARE(CurrentValue(bound), SecondValue);
	}

  private Q_SLOTS:
	//! The end of the context drops the value: the next context makes its own
	void contextEndDropsTheValue()
	{
		GLTestHarnessPair pair;
		if (!pair.createFirst())
			CC_GL_SKIP();
		ccGLContextBound<int> bound;
		Maker                 maker{FirstValue};
		QVERIFY(bound.currentOrMake(maker));
		QVERIFY(bound.bound());

		pair.first.reset();
		QVERIFY(!bound.bound());
		QVERIFY(!bound.current());

		QVERIFY(pair.createSecond(GLTestHarnessPair::Sharing::NotShared));
		QVERIFY(!bound.current());
		maker.value = SecondValue;
		QVERIFY(bound.currentOrMake(maker));
		QCOMPARE(maker.calls, 2);
		QCOMPARE(CurrentValue(bound), SecondValue);
	}

	//! A QOpenGLContext object that creates its GL context again (QOpenGLContext::create) ends the first one:
	//! the object is the same, the value is dropped (the end signal does it, not the address of the object)
	void sameContextObjectCreatedAgainDropsTheValue()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		QOpenGLContext context;
		context.setFormat(h.context().qGLContext->format());
		QVERIFY(context.create());
		QOffscreenSurface surface;
		surface.setFormat(context.format());
		surface.create();
		QVERIFY(context.makeCurrent(&surface));

		ccGLContextBound<int> bound;
		Maker                 maker{FirstValue};
		QVERIFY(bound.currentOrMake(maker));
		// positive control: before the second create, the value is there
		QCOMPARE(CurrentValue(bound), FirstValue);

		context.doneCurrent();
		QVERIFY(context.create());
		QVERIFY(context.makeCurrent(&surface));
		QVERIFY(!bound.bound());
		QVERIFY(!bound.current());
		maker.value = SecondValue;
		QVERIFY(bound.currentOrMake(maker));
		QCOMPARE(maker.calls, 2);
		QCOMPARE(CurrentValue(bound), SecondValue);

		context.doneCurrent();
		h.makeCurrent();
	}

	//! The holder is linked to the end of its context only while it holds a value of it
	/** A link left after the holder ends would call a freed object when the context ends. **/
	void linkToTheContextEndLivesWithTheValue()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		EndLinkCountingContext context;
		context.setFormat(h.context().qGLContext->format());
		QVERIFY(context.create());
		QOffscreenSurface surface;
		surface.setFormat(context.format());
		surface.create();
		QVERIFY(context.makeCurrent(&surface));
		const int linksBefore = context.endLinks();

		Maker maker{FirstValue};
		{
			ccGLContextBound<int> bound;
			QVERIFY(bound.currentOrMake(maker));
			// positive control: the count sees the link of a holder
			QCOMPARE(context.endLinks(), linksBefore + 1);
			// the same value again: no second link
			QVERIFY(bound.currentOrMake(maker));
			QCOMPARE(context.endLinks(), linksBefore + 1);

			QVERIFY(bound.takeCurrent().has_value());
			QCOMPARE(context.endLinks(), linksBefore);

			QVERIFY(bound.currentOrMake(maker));
			QCOMPARE(context.endLinks(), linksBefore + 1);
		}
		// the holder ended with a value held
		QCOMPARE(context.endLinks(), linksBefore);

		context.doneCurrent();
		h.makeCurrent();
	}
};

QTEST_MAIN(TestGLContextBound)
#include "TestGLContextBound.moc"
