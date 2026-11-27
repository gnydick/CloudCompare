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

#include "cc3DMouseBackEndSetting.h"

// CCPluginAPI
#include <ccPersistentSettings.h>

// Qt
#include <QSettings>

// System
#include <algorithm>

namespace cc3DMouse
{
	QString SettingToText(Setting setting)
	{
		switch (setting)
		{
		case Setting::Auto:
			return QStringLiteral("auto");
		case Setting::Driver:
			return QStringLiteral("driver");
		case Setting::DirectHID:
			return QStringLiteral("hid");
		}
		// Not reached: the switch has a case for each value (MSVC warns on a missing return)
		return QStringLiteral("auto");
	}

	std::optional<Setting> SettingFromText(const QString& text)
	{
		for (Setting setting : {Setting::Auto, Setting::Driver, Setting::DirectHID})
		{
			if (text == SettingToText(setting))
			{
				return setting;
			}
		}
		return std::nullopt;
	}

	std::vector<Setting> OfferedSettings(Platform platform, const BuildOptions& build)
	{
		switch (platform)
		{
		case Platform::MacOS:
			// "3Dconnexion driver" is the macOS driver client
			return {Setting::Auto, Setting::Driver, Setting::DirectHID};
		case Platform::Linux:
			return {Setting::DirectHID};
		case Platform::Windows:
			break;
		}

		// Windows. The order follows the CMake rules: Navlib needs HID and excludes old 3DxWare;
		// old 3DxWare takes precedence over HID.
		if (build.navlib)
		{
			return {Setting::Auto, Setting::Driver, Setting::DirectHID};
		}
		if (build.old3DxWare)
		{
			return {Setting::Driver};
		}
		if (build.hid)
		{
			return {Setting::Auto, Setting::DirectHID};
		}
		// No 3D mouse option (the core library builds for the tests only): the list is not empty all the same
		return {Setting::Auto};
	}

	EffectiveSetting ReadEffectiveSetting(const QSettings& store, Platform platform, const BuildOptions& build)
	{
		const std::vector<Setting> offered = OfferedSettings(platform, build);
		// OfferedSettings returns one value or more: front() is the platform default
		const Setting platformDefault = offered.front();

		const std::optional<Setting> stored = SettingFromText(store.value(ccPS::Mouse3DBackEnd()).toString());
		if (stored && std::find(offered.begin(), offered.end(), *stored) != offered.end())
		{
			return EffectiveSetting(*stored);
		}
		return EffectiveSetting(platformDefault);
	}

	void WriteSetting(QSettings& store, Setting setting)
	{
		store.setValue(ccPS::Mouse3DBackEnd(), SettingToText(setting));
	}
} // namespace cc3DMouse
