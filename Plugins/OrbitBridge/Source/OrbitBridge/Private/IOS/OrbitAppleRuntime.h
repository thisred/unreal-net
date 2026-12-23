#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif

    // Returns the process-wide Orbit.Host.Entry.Dispatch pointer or a UTF-8 startup error.
    int OrbitAppleStart(void** entry, char* error, size_t capacity);

#ifdef __cplusplus
}
#endif
