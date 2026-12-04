#pragma once

// Silenzio CS2 external — core

#include <windows.h>
#include <cstdint>
#include <cstdarg>
#include <string>
#include <vector>
#include <cstdio>

#define SILENZIO_VERSION "0.1.0"

namespace Silenzio {

inline void Log(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    printf("[Silenzio] %s\n", buf);
    fflush(stdout);
}

bool Init();
void Shutdown();
bool IsCS2Running();

} // namespace Silenzio
