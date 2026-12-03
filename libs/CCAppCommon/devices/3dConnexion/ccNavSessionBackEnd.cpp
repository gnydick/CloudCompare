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

#include "ccNavSessionBackEnd.h"

// Local
#include "cc3DMouseGLView.h"
#include "cc3DMouseViewHelpers.h"
#include "ccNavSessionCore.h"

// qCC_glWindow
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>

// Qt
#include <QApplication>
#include <QCoreApplication>
#include <QGuiApplication>

// System
#include <utility>

cc3DMouseOpenResult ccNavSessionBackEnd::Open(const ccNavSessionBackEndConfig& config, std::unique_ptr<ccNavPort> port, QObject* parent)
{
	cc3DMouseBackEndPtr backEnd = cc3DMouseMakeBackEnd<ccNavSessionBackEnd>(Key{}, config, std::move(port), parent);

	cc3DMouseOpenResult result;
	result.errorCode = static_cast<ccNavSessionBackEnd&>(*backEnd).m_session->open();
	if (result.errorCode == 0)
	{
		result.backEnd = std::move(backEnd);
	}
	// else: the deleter of backEnd closes the session and deletes the back end with its port
	return result;
}

ccNavSessionBackEnd::ccNavSessionBackEnd(Key, const ccNavSessionBackEndConfig& config, std::unique_ptr<ccNavPort> port, QObject* parent)
    : m_config(config)
    , m_port(std::move(port))
{
	setParent(parent);

	// The window of a view ID: the active window first (an application can give no finder), then the finder
	auto windowOf = [this](int viewID) -> ccGLWindowInterface*
	{
		ccGLWindowInterface* active = m_config.activeWindow ? m_config.activeWindow() : nullptr;
		if (active != nullptr && active->getUniqueID() == viewID)
		{
			return active;
		}
		return m_config.viewFinder ? m_config.viewFinder(viewID) : nullptr;
	};

	ccNavSessionCore::Config session;
	session.applicationName = m_config.applicationName;
	session.port            = m_port.get();
	session.activeView      = [this]()
	{ return viewOf(m_config.activeWindow ? m_config.activeWindow() : nullptr); };
	session.viewFinder = [this, windowOf](int viewID)
	{ return viewOf(windowOf(viewID)); };
	session.applicationActive = m_config.applicationActive ? m_config.applicationActive : std::function<bool()>(&cc3DMouseApplicationActive);
	session.modalWidgetActive = []()
	{ return qobject_cast<QApplication*>(QCoreApplication::instance()) != nullptr && QApplication::activeModalWidget() != nullptr; };
	session.selectionBox = [this, windowOf](int viewID) -> ccBBox
	{
		if (!m_config.selectedEntities)
		{
			return {};
		}
		return cc3DMouseSelectionBox(m_config.selectedEntities(), windowOf(viewID));
	};
	session.clock_ms = m_config.clock_ms;

	m_session = std::make_unique<ccNavSessionCore>(session, nullptr);

	// a change of the application state is a target change (spec, "Target view")
	if (auto* application = qobject_cast<QGuiApplication*>(QCoreApplication::instance()))
	{
		connect(application, &QGuiApplication::applicationStateChanged, m_session.get(), &ccNavSessionCore::checkTarget);
	}
}

// the session dies first (last member), with its close: the port still exists
ccNavSessionBackEnd::~ccNavSessionBackEnd() = default;

cc3DMouse::BackEndKind ccNavSessionBackEnd::kind() const
{
	return cc3DMouse::BackEndKind::Navlib;
}

void ccNavSessionBackEnd::supervise()
{
	m_session->checkTarget();
}

std::set<int> ccNavSessionBackEnd::connectedViewIDs() const
{
	std::set<int> ids;
	for (const auto& entry : m_connections)
	{
		ids.insert(entry.first);
	}
	return ids;
}

void ccNavSessionBackEnd::doClose()
{
	// exception-free: the deleter of the back end calls it
	try
	{
		// the motion end runs first (inside the close), then the port close
		m_session->close();
	}
	catch (...)
	{
	}
	for (const auto& entry : m_connections)
	{
		for (const QMetaObject::Connection& connection : entry.second)
		{
			QObject::disconnect(connection);
		}
	}
	m_connections.clear();
}

std::unique_ptr<cc3DMouseView> ccNavSessionBackEnd::viewOf(ccGLWindowInterface* win)
{
	if (win == nullptr)
	{
		return {};
	}
	connectView(*win);
	return std::make_unique<cc3DMouseGLView>(win);
}

void ccNavSessionBackEnd::connectView(ccGLWindowInterface& win)
{
	const int viewID = win.getUniqueID();
	if (m_connections.count(viewID) != 0)
	{
		return;
	}

	ccGLWindowSignalEmitter* emitter = win.signalEmitter();
	ccNavSessionCore*        session = m_session.get();
	auto                     changed = [session, viewID]()
	{ session->onExternalCameraChange(viewID); };

	// Direct connections: a view setter emits inside the call, so the session's own write is still marked
	// (a queued signal would arrive after the mark and count as an outside change). The session is the context:
	// the connections end with it.
	std::vector<QMetaObject::Connection>& connections = m_connections[viewID];
	connections.push_back(connect(emitter, &ccGLWindowSignalEmitter::baseViewMatChanged, session, changed, Qt::DirectConnection));
	connections.push_back(connect(emitter, &ccGLWindowSignalEmitter::cameraPosChanged, session, changed, Qt::DirectConnection));
	connections.push_back(connect(emitter, &ccGLWindowSignalEmitter::pivotPointChanged, session, changed, Qt::DirectConnection));
	connections.push_back(connect(emitter, &ccGLWindowSignalEmitter::perspectiveStateChanged, session, changed, Qt::DirectConnection));
	connections.push_back(connect(emitter, &ccGLWindowSignalEmitter::fovChanged, session, changed, Qt::DirectConnection));
	connections.push_back(connect(
	    emitter, &ccGLWindowSignalEmitter::aboutToClose, session, [this, session, viewID]()
	    {
		    session->onViewAboutToClose(viewID);
		    forgetView(viewID); // last: it ends this connection too
	    },
	    Qt::DirectConnection));
}

void ccNavSessionBackEnd::forgetView(int viewID)
{
	auto it = m_connections.find(viewID);
	if (it == m_connections.end())
	{
		return;
	}
	const std::vector<QMetaObject::Connection> connections = std::move(it->second);
	m_connections.erase(it);
	for (const QMetaObject::Connection& connection : connections)
	{
		QObject::disconnect(connection);
	}
}
