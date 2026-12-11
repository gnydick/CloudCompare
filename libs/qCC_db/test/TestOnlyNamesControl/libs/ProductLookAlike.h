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
