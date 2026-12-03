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

// The parts that the 3D mouse tests share: build options, value names and a test store

// CCAppCommon (3D mouse core)
#include <cc3DMouseBackEndSetting.h>

// CCPluginAPI
#include <ccPersistentSettings.h>

// Qt
#include <QMetaType>
#include <QtGlobal>
#include <QSettings>
#include <QTemporaryDir>

// System
#include <vector>

Q_DECLARE_METATYPE(cc3DMouse::Platform)
Q_DECLARE_METATYPE(cc3DMouse::BuildOptions)
Q_DECLARE_METATYPE(cc3DMouse::Setting)
Q_DECLARE_METATYPE(std::vector<cc3DMouse::Setting>)

namespace cc3DMouseTest
{
	using cc3DMouse::BuildOptions;
	using cc3DMouse::Platform;
	using cc3DMouse::Setting;

	inline const BuildOptions WindowsNavlib{/*hid*/ true, /*navlib*/ true, /*old3DxWare*/ false};
	inline const BuildOptions WindowsHidOnly{/*hid*/ true, /*navlib*/ false, /*old3DxWare*/ false};
	inline const BuildOptions WindowsOld3DxWare{/*hid*/ false, /*navlib*/ false, /*old3DxWare*/ true};
	inline const BuildOptions HidBuild{/*hid*/ true, /*navlib*/ false, /*old3DxWare*/ false};

	//! The stored text of a value, as a C string for row names
	inline const char* Name(Setting setting)
	{
		switch (setting)
		{
		case Setting::Auto:
			return "auto";
		case Setting::Driver:
			return "driver";
		case Setting::DirectHID:
			return "hid";
		}
		return "?";
	}

	//! A test store: an INI file in a temporary folder (never the user's store)
	class TestStore
	{
	  public:
		TestStore()
		    : m_store(m_dir.filePath(QStringLiteral("test.ini")), QSettings::IniFormat)
		{
		}

		QSettings& store()
		{
			return m_store;
		}

		bool valid() const
		{
			return m_dir.isValid();
		}

	  private:
		QTemporaryDir m_dir;
		QSettings     m_store;
	};

	//! The effective setting of a saved value: WriteSetting into a test store, then ReadEffectiveSetting
	/** The only way for a test to get an EffectiveSetting, as for the product.
	**/
	inline cc3DMouse::EffectiveSetting SavedThenRead(Setting saved, Platform platform, const BuildOptions& build)
	{
		TestStore test;
		if (!test.valid())
		{
			qFatal("The temporary folder of the test store is not valid");
		}
		cc3DMouse::WriteSetting(test.store(), saved);
		return cc3DMouse::ReadEffectiveSetting(test.store(), platform, build);
	}
} // namespace cc3DMouseTest
