#include "StampSequenceProbe.h"

// qCC_db
#include <ccChangeStamp.h>

std::uint64_t probeNextChangeStampValue()
{
	return ccNextChangeStampValue();
}
