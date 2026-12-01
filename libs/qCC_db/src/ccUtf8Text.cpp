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

#include "ccUtf8Text.h"

// Qt
#include <QString>

namespace
{
	QString Decode(std::string_view text)
	{
		return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
	}
} // namespace

double ccUtf8Text::QtToDouble(std::string_view text)
{
	return Decode(text).toDouble();
}

float ccUtf8Text::QtToFloat(std::string_view text)
{
	return Decode(text).toFloat();
}

int ccUtf8Text::QtToInt(std::string_view text)
{
	return Decode(text).toInt();
}
