// Code that drops a [[nodiscard]] result (#268). No program has this file: the tests of each folder of the fork build it
// with the flags of that folder only, and the compiler must refuse it (cmake/DroppedResultAsError.cmake).
// CC_PROBE_DROP 1: the code drops the result; 0: it keeps it (the control, which compiles).

[[nodiscard]] static int Result() noexcept
{
	return 1;
}

int DroppedResultProbe()
{
#if CC_PROBE_DROP
	Result();
	return 0;
#else
	return Result();
#endif
}
