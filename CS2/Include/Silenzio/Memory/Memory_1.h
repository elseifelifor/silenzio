#pragma once

#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

namespace Silenzio {
namespace Memory {

class Process {
public:
    Process() = default;
    ~Process() { Close(); }

    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;

    bool Attach(const wchar_t* processName);
    void Close();

    bool IsAttached() const { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }
    DWORD Pid() const { return pid_; }
    HANDLE Handle() const { return handle_; }

    bool Read(uintptr_t address, void* buffer, size_t size) const;
    bool Write(uintptr_t address, const void* buffer, size_t size) const;

    template <typename T>
    bool Read(uintptr_t address, T& out) const {
        return Read(address, &out, sizeof(T));
    }

    template <typename T>
    T Read(uintptr_t address) const {
        T v{};
        Read(address, &v, sizeof(T));
        return v;
    }

    template <typename T>
    bool Write(uintptr_t address, const T& value) const {
        return Write(address, &value, sizeof(T));
    }

    uintptr_t ModuleBase(const wchar_t* moduleName) const;
    size_t ModuleSize(const wchar_t* moduleName) const;

private:
    HANDLE handle_ = nullptr;
    DWORD pid_ = 0;
};

// Find process id by exe name (case-insensitive)
DWORD FindPid(const wchar_t* processName);

} // namespace Memory
} // namespace Silenzio
