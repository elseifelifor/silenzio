// Silenzio - Skins/SkinGameThread.cpp : main-thread game call primitive.

#include "Silenzio/Skins/SkinGameThread.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <initializer_list>
#include <thread>
#include <tlhelp32.h>

namespace Silenzio {
namespace Skins {

namespace {

// Job layout at the start of the page.
enum JobState : uint32_t {
    JOB_IDLE = 0,
    JOB_QUEUED = 1,
    JOB_RUNNING = 2,
    JOB_DONE = 3,
};

constexpr uintptr_t JOB_STATE = 0x00;       // uint32
constexpr uintptr_t JOB_FUNCTION = 0x08;    // uint64
constexpr uintptr_t PAGE_VTABLE = 0x10;     // uint64, real vtable for a later run
constexpr uintptr_t PAGE_MAGIC = 0x18;      // uint64
constexpr uint64_t MAGIC = 0x4854474D41474543ull; // "CEGAMGTH"
constexpr uintptr_t JOB_THREAD = 0x20;      // uint32, id of the main thread
constexpr uintptr_t JOB_NOTHING = 0x30;     // xor eax, eax; ret
constexpr uintptr_t COMMON_STUB = 0x40;
constexpr uintptr_t ENTRY_STUBS = 0x100;
constexpr size_t ENTRY_STUB_SIZE = 16;
constexpr size_t MAX_ENTRIES = 512;
constexpr size_t PAGE_SIZE = 0x4000;

} // namespace

SkinGameThread& SkinGameThread::Instance() {
    static SkinGameThread instance;
    return instance;
}

bool SkinGameThread::Ensure(const Memory::Process& proc,
                            uintptr_t clientBase,
                            size_t clientSize,
                            uintptr_t csgoInputRva) {
    return Instance().EnsureImpl(proc, clientBase, clientSize, csgoInputRva);
}

bool SkinGameThread::IsAvailable() {
    auto& i = Instance();
    std::lock_guard<std::mutex> lock(i.mtx_);
    return i.installed_;
}

bool SkinGameThread::Call(uintptr_t function, DWORD timeoutMs) {
    return Instance().CallImpl(function, timeoutMs);
}

void SkinGameThread::Reset() {
    auto& i = Instance();
    std::lock_guard<std::mutex> lock(i.mtx_);
    i.installed_ = false;
    i.page_ = i.object_ = i.vtable_ = i.copy_ = 0;
    i.entries_.clear();
    i.proc_ = nullptr;
    i.pid_ = 0;
    i.clientBase_ = 0;
    i.clientSize_ = 0;
    i.csgoInputRva_ = 0;
    i.nextInstall_ = {};
}

void SkinGameThread::Shutdown(const Memory::Process& proc) {
    auto& i = Instance();
    std::lock_guard<std::mutex> lock(i.mtx_);
    if (!i.installed_ || !i.proc_)
        return;
    if (proc.IsAttached() && proc.Pid() == i.pid_) {
        i.WaitIdleLocked(500);
        uintptr_t current = 0;
        if (i.object_ && proc.Read(i.object_, current) && current == i.copy_)
            proc.Write(i.object_, &i.vtable_, sizeof(i.vtable_));
    }
    // The page stays allocated: the game might still be inside a stub.
    i.installed_ = false;
    i.page_ = i.object_ = i.vtable_ = i.copy_ = 0;
    i.entries_.clear();
    i.proc_ = nullptr;
    i.pid_ = 0;
    i.clientBase_ = 0;
    i.clientSize_ = 0;
    i.csgoInputRva_ = 0;
    i.nextInstall_ = {};
}

bool SkinGameThread::EnsureImpl(const Memory::Process& proc,
                                uintptr_t clientBase,
                                size_t clientSize,
                                uintptr_t csgoInputRva) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!proc.IsAttached() || !clientBase || !clientSize)
        return false;

    const DWORD pid = proc.Pid();
    if (pid != pid_ || clientBase != clientBase_ || csgoInputRva != csgoInputRva_) {
        // New process or new module base: previous state is meaningless.
        installed_ = false;
        page_ = object_ = vtable_ = copy_ = 0;
        entries_.clear();
        nextInstall_ = {};
    }

    proc_ = &proc;
    pid_ = pid;
    clientBase_ = clientBase;
    clientSize_ = clientSize;
    csgoInputRva_ = csgoInputRva;

    RetryInstallLocked();
    return installed_;
}

void SkinGameThread::RetryInstallLocked() {
    if (installed_ || !proc_ || !proc_->IsAttached() || !csgoInputRva_)
        return;

    const auto now = std::chrono::steady_clock::now();
    if (now < nextInstall_)
        return;
    nextInstall_ = now + std::chrono::seconds(5);

    InitLocked();
}

bool SkinGameThread::WaitIdleLocked(DWORD timeoutMs) {
    if (!proc_ || !page_)
        return false;

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (true) {
        uint32_t state = JOB_IDLE;
        if (!proc_->Read(page_ + JOB_STATE, state))
            return false;

        if (state == JOB_DONE) {
            const uint32_t idle = JOB_IDLE;
            proc_->Write(page_ + JOB_STATE, &idle, sizeof(idle));
            return true;
        }
        if (state == JOB_IDLE)
            return true;
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

uint32_t SkinGameThread::FindMainThread() const {
    if (!proc_)
        return 0;

    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return 0;

    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);

    uint32_t result = 0;
    ULONGLONG earliest = ULLONG_MAX;

    if (Thread32First(snapshot, &entry)) {
        do {
            if (entry.th32OwnerProcessID != pid_)
                continue;

            HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);
            if (!thread)
                continue;

            FILETIME created{}, exited{}, kernel{}, user{};
            if (GetThreadTimes(thread, &created, &exited, &kernel, &user)) {
                const ULONGLONG time =
                    (static_cast<ULONGLONG>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
                if (time < earliest) {
                    earliest = time;
                    result = entry.th32ThreadID;
                }
            }
            CloseHandle(thread);
        } while (Thread32Next(snapshot, &entry));
    }

    CloseHandle(snapshot);
    return result;
}

uintptr_t SkinGameThread::FindLeftoverVtableLocked(uintptr_t copy, uintptr_t client, size_t imageSize) const {
    if (!proc_)
        return 0;

    constexpr size_t TABLE = ENTRY_STUBS + MAX_ENTRIES * ENTRY_STUB_SIZE + sizeof(uintptr_t);
    const uintptr_t page = copy - TABLE;

    uint64_t magic = 0;
    if (proc_->Read(page + PAGE_MAGIC, magic) && magic == MAGIC) {
        uintptr_t real = 0;
        if (proc_->Read(page + PAGE_VTABLE, real))
            return real;
        return 0;
    }

    uint8_t stub[10]{};
    uintptr_t firstEntry = 0;
    if (!proc_->Read(copy, firstEntry))
        return 0;
    if (!proc_->Read(firstEntry, stub, sizeof(stub)))
        return 0;
    if (stub[0] != 0x48 || stub[1] != 0xB8)
        return 0;

    uintptr_t first = 0;
    std::memcpy(&first, &stub[2], sizeof(first));
    uintptr_t rtti = 0;
    if (!proc_->Read(copy - sizeof(uintptr_t), rtti))
        return 0;

    constexpr size_t CHUNK = 1 << 20;
    std::vector<uint8_t> buffer(CHUNK + sizeof(uintptr_t) * 2);

    for (size_t offset = 0; offset < imageSize; offset += CHUNK) {
        const size_t size = std::min(buffer.size(), imageSize - offset);
        if (!proc_->Read(client + offset, buffer.data(), size))
            continue;

        for (size_t i = 0; i + sizeof(uintptr_t) * 2 <= size; i += sizeof(uintptr_t)) {
            uintptr_t a = 0, b = 0;
            std::memcpy(&a, &buffer[i], sizeof(a));
            std::memcpy(&b, &buffer[i + sizeof(uintptr_t)], sizeof(b));
            if (a == rtti && b == first)
                return client + offset + i + sizeof(uintptr_t);
        }
    }
    return 0;
}

void SkinGameThread::InitLocked() {
    if (installed_ || !proc_ || !proc_->IsAttached() || !clientBase_ || !csgoInputRva_)
        return;

    uintptr_t object = 0;
    if (!proc_->Read(clientBase_ + csgoInputRva_, object) || !object) {
        // The input object might not exist yet at startup; retry later.
        return;
    }

    uintptr_t vtable = 0;
    if (!proc_->Read(object, vtable) || !vtable) {
        installed_ = false;
        return;
    }

    auto inClient = [&](uintptr_t address) {
        return address >= clientBase_ && address < clientBase_ + clientSize_;
    };

    // A copy of ours left by an earlier run that was closed without putting the
    // real vtable back.
    if (!inClient(vtable))
        vtable = FindLeftoverVtableLocked(vtable, clientBase_, clientSize_);

    if (!vtable || !inClient(vtable)) {
        installed_ = false;
        return;
    }

    std::vector<uintptr_t> entries;
    for (size_t i = 0; i < MAX_ENTRIES; ++i) {
        uintptr_t entry = 0;
        if (!proc_->Read(vtable + i * sizeof(uintptr_t), entry) || !inClient(entry))
            break;
        entries.push_back(entry);
    }

    const uint32_t mainThread = FindMainThread();
    if (entries.empty() || !mainThread) {
        installed_ = false;
        return;
    }

    const uintptr_t page = proc_->AllocateRemote(PAGE_SIZE, PAGE_EXECUTE_READWRITE);
    if (!page) {
        installed_ = false;
        return;
    }

    std::vector<uint8_t> code(PAGE_SIZE, 0xCC);
    auto put = [&](size_t& at, std::initializer_list<uint8_t> bytes) {
        for (auto b : bytes) code[at++] = b;
    };
    auto put32 = [&](size_t& at, uint32_t value) {
        for (int i = 0; i < 4; ++i) code[at++] = static_cast<uint8_t>(value >> (i * 8));
    };
    auto put64 = [&](size_t& at, uint64_t value) {
        for (int i = 0; i < 8; ++i) code[at++] = static_cast<uint8_t>(value >> (i * 8));
    };

    // Job header
    size_t at = JOB_STATE;
    put32(at, JOB_IDLE);
    at = JOB_THREAD;
    put32(at, mainThread);
    at = PAGE_VTABLE;
    put64(at, vtable);
    at = PAGE_MAGIC;
    put64(at, MAGIC);
    at = JOB_NOTHING;
    put(at, { 0x31, 0xC0, 0xC3 });

    // Common stub: rax holds the real function. Keeps argument registers/XMM.
    at = COMMON_STUB;
    put(at, { 0x50 });                                                          // push rax
    put(at, { 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53 });    // push rcx,rdx,r8,r9,r10,r11
    put(at, { 0x48, 0x83, 0xEC, 0x60 });                                        // sub rsp, 0x60
    put(at, { 0xF3, 0x0F, 0x7F, 0x44, 0x24, 0x20 });                            // movdqu [rsp+20], xmm0
    put(at, { 0xF3, 0x0F, 0x7F, 0x4C, 0x24, 0x30 });                            // movdqu [rsp+30], xmm1
    put(at, { 0xF3, 0x0F, 0x7F, 0x54, 0x24, 0x40 });                            // movdqu [rsp+40], xmm2
    put(at, { 0xF3, 0x0F, 0x7F, 0x5C, 0x24, 0x50 });                            // movdqu [rsp+50], xmm3
    put(at, { 0x49, 0xBB }); put64(at, page);                                   // mov r11, page
    put(at, { 0x65, 0x8B, 0x04, 0x25, 0x48, 0x00, 0x00, 0x00 });               // mov eax, gs:[0x48] (tid)
    put(at, { 0x41, 0x3B, 0x43, static_cast<uint8_t>(JOB_THREAD) });            // cmp eax, [r11+thread]
    put(at, { 0x75 }); size_t skipThread = at++;                                // jne done
    put(at, { 0xB8 }); put32(at, JOB_QUEUED);                                   // mov eax, queued
    put(at, { 0xB9 }); put32(at, JOB_RUNNING);                                  // mov ecx, running
    put(at, { 0xF0, 0x41, 0x0F, 0xB1, 0x0B });                                  // lock cmpxchg [r11], ecx
    put(at, { 0x75 }); size_t skipJob = at++;                                   // jne done
    put(at, { 0x49, 0x8B, 0x43, static_cast<uint8_t>(JOB_FUNCTION) });          // mov rax, [r11+function]
    put(at, { 0xFF, 0xD0 });                                                    // call rax
    put(at, { 0x49, 0xBB }); put64(at, page);                                   // mov r11, page
    put(at, { 0x41, 0xC7, 0x03 }); put32(at, JOB_DONE);                         // mov dword [r11], done

    const size_t done = at;
    code[skipThread] = static_cast<uint8_t>(done - (skipThread + 1));
    code[skipJob] = static_cast<uint8_t>(done - (skipJob + 1));

    put(at, { 0xF3, 0x0F, 0x6F, 0x44, 0x24, 0x20 });
    put(at, { 0xF3, 0x0F, 0x6F, 0x4C, 0x24, 0x30 });
    put(at, { 0xF3, 0x0F, 0x6F, 0x54, 0x24, 0x40 });
    put(at, { 0xF3, 0x0F, 0x6F, 0x5C, 0x24, 0x50 });
    put(at, { 0x48, 0x83, 0xC4, 0x60 });
    put(at, { 0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5A, 0x59 });
    put(at, { 0xC3 });

    if (at > ENTRY_STUBS) {
        proc_->FreeRemote(page);
        installed_ = false;
        return;
    }

    for (size_t i = 0; i < entries.size(); ++i) {
        at = ENTRY_STUBS + i * ENTRY_STUB_SIZE;
        put(at, { 0x48, 0xB8 }); put64(at, entries[i]);
        put(at, { 0xE9 });
        put32(at, static_cast<uint32_t>(static_cast<int32_t>(COMMON_STUB - (at + 4))));
    }

    const size_t table = ENTRY_STUBS + MAX_ENTRIES * ENTRY_STUB_SIZE;
    at = table;
    uintptr_t rtti = 0;
    if (!proc_->Read(vtable - sizeof(uintptr_t), rtti))
        rtti = 0;
    put64(at, rtti);
    const size_t first = at;
    for (size_t i = 0; i < entries.size(); ++i)
        put64(at, page + ENTRY_STUBS + i * ENTRY_STUB_SIZE);

    if (at > PAGE_SIZE) {
        proc_->FreeRemote(page);
        installed_ = false;
        return;
    }

    proc_->Write(page, code.data(), code.size());
    FlushInstructionCache(proc_->Handle(), reinterpret_cast<void*>(page), code.size());

    const uintptr_t copy = page + first;
    if (!proc_->Write(object, &copy, sizeof(copy))) {
        proc_->FreeRemote(page);
        installed_ = false;
        return;
    }

    page_ = page;
    object_ = object;
    vtable_ = vtable;
    copy_ = copy;
    entries_ = entries;
    installed_ = true;
}

bool SkinGameThread::CallImpl(uintptr_t function, DWORD timeoutMs) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!function || !proc_ || !proc_->IsAttached())
        return false;

    RetryInstallLocked();

    // Without the hook run the function on a thread of its own (reference fallback).
    if (!installed_)
        return proc_->CallRemote(function, 0, timeoutMs);

    uintptr_t currentVtable = 0;
    if (!proc_->Read(object_, currentVtable) || currentVtable != copy_) {
        // The game put its own vtable back; allow a later retry, do not call.
        installed_ = false;
        page_ = object_ = vtable_ = copy_ = 0;
        entries_.clear();
        nextInstall_ = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        return false;
    }

    if (!WaitIdleLocked(timeoutMs))
        return false;

    const uintptr_t fn = function;
    const uint32_t queued = JOB_QUEUED;
    if (!proc_->Write(page_ + JOB_FUNCTION, &fn, sizeof(fn)) ||
        !proc_->Write(page_ + JOB_STATE, &queued, sizeof(queued)))
        return false;

    if (!WaitIdleLocked(timeoutMs)) {
        // Cancel: the stub reads the function only after taking the job, so it
        // either already runs with the current value or runs the no-op.
        const uintptr_t nothing = page_ + JOB_NOTHING;
        proc_->Write(page_ + JOB_FUNCTION, &nothing, sizeof(nothing));
        return false;
    }
    return true;
}

} // namespace Skins
} // namespace Silenzio
