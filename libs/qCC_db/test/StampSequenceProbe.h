#pragma once

// A second shared library for TestChangeStamp. It proves that the stamp sequence
// is one sequence for the whole process, not one per library.

#include <cstdint>

#if defined(_WIN32)
#if defined(STAMP_SEQUENCE_PROBE_BUILD)
#define STAMP_SEQUENCE_PROBE_API __declspec(dllexport)
#else
#define STAMP_SEQUENCE_PROBE_API __declspec(dllimport)
#endif
#else
#define STAMP_SEQUENCE_PROBE_API __attribute__((visibility("default")))
#endif

//! Returns ccNextChangeStampValue(), called from inside the probe library
STAMP_SEQUENCE_PROBE_API std::uint64_t probeNextChangeStampValue();
