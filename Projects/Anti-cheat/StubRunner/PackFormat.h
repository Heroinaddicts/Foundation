#pragma once
#include <cstdint>

#pragma pack(push, 1)
struct PackHeader {
    uint64_t _ConfigTextSize;
    uint64_t _ProcessKillerExeSize;
    uint64_t _PayloadExeNameSize;
    uint64_t _PayloadExeSize;
    uint32_t _Version;
};
#pragma pack(pop)

static const char g_PackMagic[8] = { 'X', 'P', 'A', 'C', 'K', '0', '0', '1' };
static const uint32_t g_PackVersion = 4;
