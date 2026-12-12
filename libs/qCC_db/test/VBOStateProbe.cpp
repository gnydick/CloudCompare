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

// Compile probes of a rule of #273: the state of the VBOs of a cloud leaves NEW only with the VBO store of the cloud,
// which is in the list of the GPU stores (ccGLCacheList). So "Reset all VBOs" and "Refresh GPU cache" reach
// releaseVBOs for each cloud whose state is not NEW, as upstream: a failed state with no VBO built too.
// CC_PROBE_CASE chooses one piece of code. No build makes the targets of this file: each test builds its own
// (CheckCompileRefused.cmake). Case 0 must compile, so the refusal of case 1 comes from its fault only.

// qCC_db
#include <ccPointCloud.h>

//! A cloud class of a later change
class CloudOfALaterChange : public ccPointCloud
{
  public:
	bool vbosFailed() const
	{
		// case 0: the state is read as before
		return m_vboManager.state == vboSet::FAILED;
	}

#if CC_PROBE_CASE == 1
	void failVBOs()
	{
		// the state is written with no VBO store: no entry of the list would reach this cloud
		m_vboManager.state = vboSet::FAILED;
	}
#endif
};
