// One archive member shared by the full utilities and standalone network
// builds. Linking both archives extracts the worker primitives only once.
#define FOUNDATION_UTILS_SAFE_SYSTEM_BUILD
#include "SafeSystem.hpp"
#define FOUNDATION_UTILS_SAFE_THREAD_BUILD
#include "SafeThread.hpp"
