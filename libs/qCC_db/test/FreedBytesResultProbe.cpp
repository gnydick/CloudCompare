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

// Code that drops a result of the release of the GPU memory of clouds (#269). No test program has this file:
// the tests build it with the "dropped result" diagnostic as an error, and the compiler must refuse it
// (CheckCompileRefused.cmake). CC_PROBE_DROP names the result that the code drops; 0: none (the control, which compiles).

// qCC_db
#include <ccHObject.h>
#include <ccPointCloud.h>

std::size_t FreedBytesResultProbe(ccPointCloud& cloud, const ccHObject& root)
{
#if CC_PROBE_DROP == 1
	cloud.releaseGPUMemory(); // the bytes freed by one cloud
	return 0;
#elif CC_PROBE_DROP == 2
	ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root); // the bytes freed by the clouds of a tree
	return 0;
#elif CC_PROBE_DROP == 3
	const ccPointCloud::FreedGPUBytes freed = cloud.releaseGPUMemory();
	freed.bytes(); // the count
	return 0;
#elif CC_PROBE_DROP == 4
	const ccPointCloud::FreedGPUBytes freed = ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root);
	freed.resetAllVBOsMessages(true); // the messages
	return 0;
#else
	const ccPointCloud::FreedGPUBytes one = cloud.releaseGPUMemory();
	const ccPointCloud::FreedGPUBytes all = ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root);
	return one.bytes() + all.bytes() + all.resetAllVBOsMessages(true).size();
#endif
}
