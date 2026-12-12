#pragma once

// The control of the test TestOnlyNames and of the tests of its kind: a look-alike of a product file that makes its own
// test routes, and that reads a start-up switch that the application does not have.
// No target compiles this file.
struct ccOneWayFlagTestAccess
{
};

struct ccGLCacheTestAccess
{
};

struct ccGLWindowTestAccess
{
};

inline const char* RemovedStartUpSwitch()
{
	return "CC_CLOUD_GL_CACHE";
}

// a product code that reads the lines of the draw statistics back from the memory sink of the tests (#275)
inline void DrawStatsMemoryRoute()
{
	ccGLDrawStatsSink::OpenMemory(1);
	ccGLDrawStatsSink::MemoryLines();
}
