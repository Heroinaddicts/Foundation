#pragma once
#include <libssh2.h>

// Inject configuration failures only. libssh2 still generates the SSH packets.
namespace probe {
    enum class Failure { None, Flag, MissingDelayed, Downstream, Upstream };
    inline Failure failure = Failure::None;
    inline int attempts = 0;

    inline int Flag(LIBSSH2_SESSION* session, int flag, int value) {
        if (flag == LIBSSH2_FLAG_COMPRESS) {
            ++attempts;
            if (failure == Failure::Flag) return LIBSSH2_ERROR_METHOD_NOT_SUPPORTED;
        }
        return libssh2_session_flag(session, flag, value);
    }

    inline int Algorithms(LIBSSH2_SESSION* session, int type, const char*** methods) {
        if (failure == Failure::MissingDelayed) return 0;
        return libssh2_session_supported_algs(session, type, methods);
    }

    inline int Preference(LIBSSH2_SESSION* session, int type, const char* methods) {
        if ((type == LIBSSH2_METHOD_COMP_SC && failure == Failure::Downstream)
            || (type == LIBSSH2_METHOD_COMP_CS && failure == Failure::Upstream))
            return LIBSSH2_ERROR_METHOD_NOT_SUPPORTED;
        return libssh2_session_method_pref(session, type, methods);
    }
}

#define libssh2_session_flag probe::Flag
#define libssh2_session_supported_algs probe::Algorithms
#define libssh2_session_method_pref probe::Preference
