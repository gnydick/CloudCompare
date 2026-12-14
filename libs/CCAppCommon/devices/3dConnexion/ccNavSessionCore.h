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
// #                    COPYRIGHT: CloudCompare project                     #
// #                                                                        #
// ##########################################################################

#include "cc3DMouseTiming.h"
#include "cc3DMouseView.h"
#include "ccNavPort.h"
#include "ccNavTypes.h"

// Qt
#include <QObject>
#include <QString>
#include <QtGlobal>

// System
#include <functional>
#include <memory>

//! The Navlib session core: the guard, the session life, the target, the frame pipeline and the commit (no SDK)
/** By construction (spec, "Invariants"):
    - the session is live (its cookie is registered) before port->create, so a callback inside create gets an answer;
    - Get and Set are the only entries: they refuse a call off the GUI thread or with a cookie that is not live,
      catch each exception, and count the callback depth;
    - the accessor code lives in a private engine (defined in the .cpp) that holds no port:
      it can only push a write to the write queue, and one queued call sends the queue at callback depth 0;
    - the engine has no member of a view pointer type: it keeps view IDs, and gets a view for one call;
    - mutators write only the pending frame record; its mutators refuse values that are not finite or not valid;
    - accessor code gets a read-only view; one camera writer type is the only code that calls a view setter,
      and only the commit, the motion start, the motion end and pivot.visible in a motion hold a writable view;
    - a pure function plans the whole frame, and the plan is applied in one fixed order, or not at all;
    - a frame applies only when the read stamp (epoch, target ID) of the last view.affine read is current;
    - the motion record (a view ID) changes only in its start and end functions;
      the end acts on the view of the record through the view finder, and runs the release helper;
      an end that the driver did not ask for posts one motion = false write;
    - the session never writes the pivot of a view (#234): cc3DMouseView has no pivot setter,
      the frame record and the frame plan hold no pivot, and pivot.position (get) is the pivot of the view;
      no code path writes pivot.position or pivot.user to the port.
**/
class ccNavSessionCore : public QObject
{
	Q_OBJECT

  public:
	using ViewHandle = std::unique_ptr<cc3DMouseView>;

	struct Config
	{
		QString                               applicationName;
		ccNavPort*                            port = nullptr; // not owned; null: each open fails
		std::function<ViewHandle()>           activeView;     // empty handle: no view; empty function: no view
		std::function<ViewHandle(int viewID)> viewFinder;     // empty handle: closed view; empty function: closed view
		std::function<bool()>                 applicationActive; // empty function: active
		std::function<bool()>                 modalWidgetActive; // empty function: no modal widget
		std::function<ccBBox(int viewID)>     selectionBox;      // invalid box: no selection; empty function: no selection
		std::function<qint64()>               clock_ms;          // monotonic milliseconds; empty function: a QElapsedTimer
		//! A held motion with no driver frame for this time ends at the next checkTarget (spec gap, controller ruling)
		/** With checkTarget at each supervisor tick (2000 ms), a held motion ends 2000 to 3999 ms after its last frame:
		    the idle limit plus the phase of the tick.
		**/
		int motionIdleLimit_ms = cc3DMouse::SupervisorPeriod_ms;
	};

	ccNavSessionCore(const Config& config, QObject* parent);
	//! Closes the session (see close)
	~ccNavSessionCore() override;

	//! Opens a new session: live before port->create; 0 = success
	/** An open session is closed first. A failed create ends the live state and drops the waiting writes.
	    \return the result of port->create, or OpenRefused off the GUI thread, at callback depth > 0, or without a port
	**/
	long open();
	//! Ends a motion, ends the live state, drops the waiting write and the frame record, then calls port->close
	/** Off the GUI thread it queues itself to the GUI thread and returns (it cannot refuse).
	**/
	void close();
	bool isOpen() const;
	//! The callback parameter of the last open (a new value for each open; 0 before the first open)
	quint64 cookie() const;

	//! The result of an open that did not call port->create
	static constexpr long OpenRefused = -1;

	//! The guard. The adapter entry calls only these two functions.
	/** Failed: the calling thread is not the GUI thread, the cookie does not name a live session,
	    or the accessor threw an exception.
	**/
	static ccNav::Result Get(quint64 cookie, ccNav::Property property, ccNav::Value& value);
	static ccNav::Result Set(quint64 cookie, ccNav::Property property, const ccNav::Value& value);
	//! The number of Get and Set calls on the stack of the GUI thread
	static int CallbackDepth();

	//! The slots enter the engine with the thread rule and the exception catch of the guard (no callback depth)
  public Q_SLOTS:
	void onExternalCameraChange(int viewID); // a camera signal of a view
	void onViewAboutToClose(int viewID);     // a motion end when the record names the view
	void checkTarget();                      // one resolver run with no driver call (applicationStateChanged, supervisor timer)

  private:
	//! The accessor code (defined in the .cpp): it holds no port and no view pointer
	class Engine;
	//! The one waiting write, motion = false (defined in the .cpp): the engine can only post it
	class MotionFalsePost;

	//! The one guard function of Get and Set
	template <class Call>
	static ccNav::Result Guard(quint64 cookie, Call&& call);
	//! The live session of a cookie, or nullptr (GUI thread only)
	static ccNavSessionCore* Live(quint64 cookie);

	//! The close on the GUI thread (close queues itself here from another thread)
	void closeNow();
	//! The end of a live state (close and failed create): the motion end, then no cookie, no waiting write, a new engine state
	void endLife();

	//! The queued slot: sends the waiting motion = false write at callback depth 0, while the session is live
	void sendWrites();
	void postSendWrites();

	ccNavPort* const                 m_port;
	const QString                    m_applicationName;
	std::unique_ptr<MotionFalsePost> m_motionFalse;
	std::unique_ptr<Engine>          m_engine;
	quint64                          m_cookie     = 0;
	bool                             m_sendPosted = false;
};
