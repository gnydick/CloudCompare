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

#include "cc3DMouseDriverProbe.h"

#if defined(Q_OS_WIN)
// System
#include <windows.h>
// tlhelp32.h needs the types of windows.h
#include <tlhelp32.h>
#elif defined(Q_OS_MACOS)
// Qt
#include <QProcess>
#include <QStringList>
#endif

#ifdef Q_OS_WIN
namespace
{
	//! The owner of a snapshot handle: it closes the handle in each path
	class SnapshotHandle
	{
	  public:
		explicit SnapshotHandle(HANDLE handle)
		    : m_handle(handle)
		{
		}
		~SnapshotHandle()
		{
			if (m_handle != INVALID_HANDLE_VALUE)
			{
				CloseHandle(m_handle);
			}
		}
		SnapshotHandle(const SnapshotHandle&)            = delete;
		SnapshotHandle& operator=(const SnapshotHandle&) = delete;

		HANDLE get() const
		{
			return m_handle;
		}

	  private:
		const HANDLE m_handle;
	};
} // namespace

std::vector<quint64> cc3DMouseFindProcesses(const QString& executableName)
{
	std::vector<quint64> ids;
	SnapshotHandle       snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
	if (snapshot.get() == INVALID_HANDLE_VALUE)
	{
		return ids;
	}

	PROCESSENTRY32W entry{};
	entry.dwSize = sizeof(entry);
	for (BOOL more = Process32FirstW(snapshot.get(), &entry); more; more = Process32NextW(snapshot.get(), &entry))
	{
		if (QString::fromWCharArray(entry.szExeFile).compare(executableName, Qt::CaseInsensitive) == 0)
		{
			ids.push_back(static_cast<quint64>(entry.th32ProcessID));
		}
	}
	return ids;
}

cc3DMouse::DriverState cc3DMouseFindProcess(const QString& executableName)
{
	const std::vector<quint64> ids = cc3DMouseFindProcesses(executableName);
	if (ids.empty())
	{
		return {};
	}
	cc3DMouse::DriverState state;
	state.runs      = true;
	state.processId = ids.front();
	return state;
}
#endif

cc3DMouse::DriverState cc3DMouseDriverProbe()
{
#if defined(Q_OS_WIN)
	return cc3DMouseFindProcess(QStringLiteral("3DxService.exe"));
#elif defined(Q_OS_MACOS)
	// The helper holds an exclusive lock on the device and takes its reports.
	// pgrep -x matches the exact process name. Exit code 0: found.
	cc3DMouse::DriverState state;
	state.runs = (QProcess::execute(QStringLiteral("pgrep"), {QStringLiteral("-x"), QString::fromLatin1(cc3DMouse::MacHelperProcessName)}) == 0);
	return state;
#else
	return {};
#endif
}
