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

// Qt
#include <QString>

// System
#include <optional>
#include <vector>

class QSettings;

//! The 3D mouse back-end setting: offered values, stored text and the settings reader (no SDK, no GL)
/** The stored value is a fixed text under the key ccPS::Mouse3DBackEnd(), with no group.
    The setting acts only through the selection function, which takes an EffectiveSetting.
**/
namespace cc3DMouse
{
	//! The platform of the application (an input, so that each platform row runs in the tests on Windows)
	enum class Platform
	{
		Windows,
		MacOS,
		Linux
	};

	//! The 3D mouse options of the build
	/** The CMake rules exclude some combinations (Navlib needs HID; Navlib excludes old 3DxWare).
	    OfferedSettings gives a list for each combination all the same.
	**/
	struct BuildOptions
	{
		bool hid        = false;
		bool navlib     = false;
		bool old3DxWare = false;
	};

	//! The values of the back-end setting (menu items "Auto", "3Dconnexion driver", "Direct HID")
	enum class Setting
	{
		Auto,
		Driver,
		DirectHID
	};

	//! The stored text of a value: "auto", "driver" or "hid" (not the translated item text)
	QString SettingToText(Setting setting);

	//! The value of a stored text; exact text only (no case change, no trim)
	std::optional<Setting> SettingFromText(const QString& text);

	//! The values that the menu offers on a platform, for a build
	/** One value or more. The first value is the platform default.
	**/
	std::vector<Setting> OfferedSettings(Platform platform, const BuildOptions& build);

	class EffectiveSetting;

	//! The only maker of an EffectiveSetting
	/** Gives the stored value when the build offers it, and the platform default when it does not
	    (no stored value, an unknown text, or a value that is not offered).
	    It does not write the store: a value that is not offered stays there until the user picks an item.
	**/
	EffectiveSetting ReadEffectiveSetting(const QSettings& store, Platform platform, const BuildOptions& build);

	//! Stores the text of a value (the handler of the radio items is the only product caller)
	void WriteSetting(QSettings& store, Setting setting);

	//! A setting value that the platform and the build offer
	/** No public constructor: only ReadEffectiveSetting makes one, so a selection function that takes
	    this type cannot get a plain value or a value that the build does not offer.
	**/
	class EffectiveSetting
	{
	  public:
		Setting value() const
		{
			return m_value;
		}

	  private:
		explicit EffectiveSetting(Setting value)
		    : m_value(value)
		{
		}

		friend EffectiveSetting ReadEffectiveSetting(const QSettings&, Platform, const BuildOptions&);

		Setting m_value;
	};
} // namespace cc3DMouse
