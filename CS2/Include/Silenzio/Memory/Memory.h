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

    // Remote execution / patching helpers used by the ported runtime features.
    bool PatchCode(uintptr_t address, const void* bytes, size_t size) const;
    uintptr_t AllocateRemote(size_t size, DWORD protection = PAGE_READWRITE) const;
    void FreeRemote(uintptr_t address) const;
    bool StartRemote(uintptr_t function, uintptr_t argument = 0) const;
    bool CallRemote(uintptr_t function, uintptr_t argument = 0, DWORD timeoutMs = 2000) const;

    uintptr_t FindExport(const char* moduleName, const char* exportName) const;
    uintptr_t FindInterface(const char* moduleName, const char* interfaceName) const;
    // Signature pattern uses 0x00 bytes as wildcards (matching the reference
    // Keydak project's pattern convention). Base defaults to the process's
    // client.dll module when moduleName is nullptr.
    uintptr_t FindSignature(const std::vector<std::uint8_t>& pattern,
                            const char* moduleName = nullptr) const;

private:
    HANDLE handle_ = nullptr;
    DWORD pid_ = 0;
};

// Find process id by exe name (case-insensitive)
DWORD FindPid(const wchar_t* processName);

} // namespace Memory
} // namespace Silenzio
