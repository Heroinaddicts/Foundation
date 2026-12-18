#define FOUNDATION_UTILS_SAFE_MEMORY_BUILD
#include "SafeMemory.hpp"

#if defined(__APPLE__)
#include "SafeString-Posix.hpp"
#endif

// Direct single-file builds still supply these implementations here.
#ifndef FOUNDATION_UTILS_SEPARATE_THREAD_RUNTIME
#define FOUNDATION_UTILS_SAFE_SYSTEM_BUILD
#define FOUNDATION_UTILS_SAFE_THREAD_BUILD
#endif
#include "SafeSystem.hpp"
#include "SafeThread.hpp"

#define FOUNDATION_UTILS_SAFE_TOOLS_BUILD
#include "SafeTools.hpp"

#define FOUNDATION_UTILS_XDUMPER_BUILD
#include "XDumper.hpp"

#include "XAOI.hpp"
#include "JsonCpp/json_reader.hpp"
#include "JsonCpp/json_value.hpp"
#include "JsonCpp/json_writer.hpp"

#define FOUNDATION_UTILS_TINYXML2_BUILD
#include "TinyXML/tinyxml2.hpp"


