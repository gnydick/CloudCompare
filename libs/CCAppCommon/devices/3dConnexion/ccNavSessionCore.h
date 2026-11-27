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
    - the commit is the only code that writes the camera of a view: a pure function plans the whole frame,
      and the plan is applied in one fixed order, or not at all;
    - a frame applies only when the read stamp (epoch, target ID) of the last view.affine read is current.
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
	};

	ccNavSessionCore(const Config& config, QObject* parent);
	//! Closes the session (see close)
	~ccNavSessionCore() override;

	//! Opens a new session: live before port->create; 0 = success
	/** An open session is closed first. A failed create ends the live state and drops the waiting writes.
	    \return the result of port->create, or OpenRefused off the GUI thread or without a port
	**/
	long open();
	//! Ends the live state, drops the waiting writes and the frame record, then calls port->close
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

  public Q_SLOTS:
	void onExternalCameraChange(int viewID); // a camera signal of a view
	void onViewAboutToClose(int viewID);
	void checkTarget();                      // one resolver run with no driver call

  private:
	//! The accessor code (defined in the .cpp): it holds no port and no view pointer
	class Engine;
	//! The waiting writes (defined in the .cpp): the engine can only push to it
	class WriteQueue;

	//! The one guard function of Get and Set
	template <class Call>
	static ccNav::Result Guard(quint64 cookie, Call&& call);
	//! The live session of a cookie, or nullptr (GUI thread only)
	static ccNavSessionCore* Live(quint64 cookie);

	//! The queued slot: sends the waiting writes at callback depth 0, while the session is live
	void sendWrites();
	void postSendWrites();

	ccNavPort* const            m_port;
	const QString               m_applicationName;
	std::unique_ptr<WriteQueue> m_writes;
	std::unique_ptr<Engine>     m_engine;
	quint64                     m_cookie     = 0;
	bool                        m_sendPosted = false;
};
