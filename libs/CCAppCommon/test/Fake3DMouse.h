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

// The fakes of the supervisor tests: back end, factory, driver probe, dialog presenter and log capture.
// No fake opens a device, a driver connection or a dialog. Each test owns its fakes (no global state).

// CCAppCommon (3D mouse core)
#include <cc3DMouseBackEnd.h>
#include <cc3DMouseLog.h>
#include <cc3DMouseSelection.h>

// Qt
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

// System
#include <algorithm>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace cc3DMouseTest
{
	using cc3DMouse::BackEndKind;

	//! The name of a back-end kind in the event list
	inline QString KindName(BackEndKind kind)
	{
		switch (kind)
		{
		case BackEndKind::None:
			return QStringLiteral("None");
		case BackEndKind::Navlib:
			return QStringLiteral("Navlib");
		case BackEndKind::HID:
			return QStringLiteral("HID");
		case BackEndKind::MacDriverClient:
			return QStringLiteral("MacDriverClient");
		case BackEndKind::MacDriverClientThenHID:
			return QStringLiteral("MacDriverClientThenHID");
		case BackEndKind::Old3DxWare:
			return QStringLiteral("Old3DxWare");
		}
		return QStringLiteral("?");
	}

	//! What the fakes of one test saw, in order
	struct FakeRecord
	{
		//! "open:<kind>", "failed:<kind>", "motionEnd:<kind>", "close:<kind>", "present"
		QStringList events;
		//! The fake back ends that exist now
		int live = 0;
		//! The most fake back ends that existed at one time
		int maxLive = 0;
		//! The most fake back ends that existed when an open started
		int liveAtOpen = 0;
		//! The factory opens that run now (an open inside an open gives 2)
		int openDepth = 0;
		int maxOpenDepth = 0;
		int closes = 0;
		int motionEnds = 0;
		int supervises = 0;

		int count(const QString& event) const
		{
			return static_cast<int>(events.count(event));
		}
	};

	//! A back end that opens nothing. Its doClose runs the motion end first, then closes.
	/** doClose has no once-flag of its own: a count of one close proves the rule of the base class.
	**/
	class FakeBackEnd : public cc3DMouseBackEnd
	{
		Q_OBJECT

	  public:
		FakeBackEnd(FakeRecord& record, BackEndKind kind, std::function<void()> duringClose = {})
		    : m_record(record)
		    , m_kind(kind)
		    , m_duringClose(std::move(duringClose))
		{
			++m_record.live;
			m_record.maxLive = std::max(m_record.maxLive, m_record.live);
			// As the HID worker: device input reaches the GUI side through the event queue of this object
			connect(this, &FakeBackEnd::rawMotion, this, &FakeBackEnd::onRawMotion, Qt::QueuedConnection);
		}

		//! No close here: the deleter of cc3DMouseBackEndPtr closes (a derived destructor has no close duty)
		~FakeBackEnd() override
		{
			--m_record.live;
		}

		BackEndKind kind() const override
		{
			return m_kind;
		}

		void supervise() override
		{
			++m_record.supervises;
		}

		//! A motion starts (the close then runs the motion end)
		void beginMotion()
		{
			m_inMotion = true;
		}

		//! Device input: one queued call that emits motion() later
		void queueMotion()
		{
			Q_EMIT rawMotion();
		}

	  protected:
		void doClose() override
		{
			if (m_duringClose)
			{
				m_duringClose();
			}
			if (m_inMotion)
			{
				m_inMotion = false;
				++m_record.motionEnds;
				m_record.events << QStringLiteral("motionEnd:") + KindName(m_kind);
			}
			++m_record.closes;
			m_record.events << QStringLiteral("close:") + KindName(m_kind);
		}

	  Q_SIGNALS:
		void rawMotion();
		void motion();

	  private Q_SLOTS:
		void onRawMotion()
		{
			Q_EMIT motion();
		}

	  private:
		FakeRecord&                 m_record;
		const BackEndKind           m_kind;
		const std::function<void()> m_duringClose;
		bool                        m_inMotion = false;
	};

	//! A factory with a script of results
	class FakeFactory : public cc3DMouseBackEndFactory
	{
	  public:
		explicit FakeFactory(FakeRecord& record)
		    : m_record(record)
		{
		}

		//! The results of the next opens, in order: no value is a success, a value is a failure with that error code
		std::deque<std::optional<long>> script;
		//! The result of an open when the script is empty (default: success)
		std::optional<long> otherwise;
		//! Runs inside each open, before the result (re-entry tests)
		std::function<void()> duringOpen;
		//! Runs inside the close of each fake back end that opens after it is set
		std::function<void()> duringClose;
		//! A parent that the next fake back ends get (ownership test)
		QObject* parentForNext = nullptr;

		//! The kind of each open, in order
		std::vector<BackEndKind> opens;
		//! The last fake back end that opened; null after its delete
		QPointer<FakeBackEnd> lastOpened;

		int count(BackEndKind kind) const
		{
			return static_cast<int>(std::count(opens.begin(), opens.end(), kind));
		}

		cc3DMouseOpenResult open(const cc3DMouse::Selection& selection) override
		{
			const BackEndKind kind = selection.kind();
			m_record.liveAtOpen    = std::max(m_record.liveAtOpen, m_record.live);
			++m_record.openDepth;
			m_record.maxOpenDepth = std::max(m_record.maxOpenDepth, m_record.openDepth);
			opens.push_back(kind);
			m_record.events << QStringLiteral("open:") + KindName(kind);

			if (duringOpen)
			{
				duringOpen();
			}

			std::optional<long> failure = otherwise;
			if (!script.empty())
			{
				failure = script.front();
				script.pop_front();
			}
			--m_record.openDepth;

			cc3DMouseOpenResult result;
			if (failure)
			{
				m_record.events << QStringLiteral("failed:") + KindName(kind);
				result.errorCode = *failure;
				return result;
			}

			cc3DMouseBackEndPtr backEnd = cc3DMouseMakeBackEnd<FakeBackEnd>(m_record, kind, duringClose);
			if (parentForNext)
			{
				backEnd->setParent(parentForNext);
			}
			lastOpened     = static_cast<FakeBackEnd*>(backEnd.get());
			result.backEnd = std::move(backEnd);
			return result;
		}

	  private:
		FakeRecord& m_record;
	};

	//! A driver probe with a state that the test sets
	struct FakeProbe
	{
		cc3DMouse::DriverState state;
		int                    calls = 0;

		std::function<cc3DMouse::DriverState()> function()
		{
			return [this]()
			{
				++calls;
				return state;
			};
		}
	};

	//! A presenter that records each text (no dialog)
	class FakePresenter
	{
	  public:
		explicit FakePresenter(FakeRecord& record)
		    : m_record(record)
		{
		}

		QStringList texts;

		std::function<void(const QString&)> function()
		{
			return [this](const QString& text)
			{
				texts << text;
				m_record.events << QStringLiteral("present");
			};
		}

	  private:
		FakeRecord& m_record;
	};

	//! The sink of cc3DMouseLog while it exists; the destructor puts back the default sink
	class LogCapture
	{
	  public:
		using Line = std::pair<cc3DMouseLog::Level, QString>;

		LogCapture()
		{
			cc3DMouseLog::SetSink([this](cc3DMouseLog::Level level, const QString& line)
			                      { lines.emplace_back(level, line); });
		}

		~LogCapture()
		{
			cc3DMouseLog::SetSink({});
		}

		LogCapture(const LogCapture&)            = delete;
		LogCapture& operator=(const LogCapture&) = delete;

		std::vector<Line> lines;

		int count(cc3DMouseLog::Level level) const
		{
			return static_cast<int>(std::count_if(lines.begin(), lines.end(), [level](const Line& line)
			                                      { return line.first == level; }));
		}

		int size() const
		{
			return static_cast<int>(lines.size());
		}
	};
} // namespace cc3DMouseTest
