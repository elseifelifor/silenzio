// Silenzio - ESP/GameRadar.cpp : background m_bSpotted writer for the in-game radar.

#include "Silenzio/ESP/GameRadar.h"
#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Config/BuildOffsets.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <unordered_set>

namespace Silenzio {
namespace GameRadar {
namespace {

struct State {
    std::mutex mutex;
    std::condition_variable cv;
    std::thread worker;
    std::atomic<bool> running{ false };
    bool stopping = false;

    const Memory::Process* proc = nullptr;
    DWORD pid = 0;
    std::vector<uintptr_t> targets;
    std::unordered_set<uintptr_t> marked;
};

State& S() {
    static State s;
    return s;
}

bool SameProcess(const Memory::Process& proc, DWORD pid) {
    return proc.IsAttached() && pid != 0 && proc.Pid() == pid;
}

void WriteSpotted(const Memory::Process& proc, uintptr_t pawn, bool spotted) {
    if (!pawn) return;
    uint8_t life = 0xFF;
    if (proc.Read(pawn + bo::m_lifeState, life) && life != 0) return;
    int health = 0;
    if (proc.Read(pawn + bo::m_iHealth, health) && (health <= 0 || health > 100)) return;
    proc.Write<bool>(pawn + bo::m_entitySpottedState + bo::m_bSpotted, spotted);
}

void WriteTargets(const Memory::Process& proc, const std::vector<uintptr_t>& targets, bool spotted) {
    for (const uintptr_t pawn : targets)
        WriteSpotted(proc, pawn, spotted);
}

void WorkerLoop() {
    State& s = S();
    while (true) {
        std::vector<uintptr_t> targets;
        const Memory::Process* proc = nullptr;
        DWORD pid = 0;
        {
            std::unique_lock<std::mutex> lock(s.mutex);
            s.cv.wait_for(lock, std::chrono::milliseconds(5), [&] { return s.stopping; });
            if (s.stopping) break;
            targets = s.targets;
            proc = s.proc;
            pid = s.pid;
        }
        if (!proc || !SameProcess(*proc, pid)) continue;
        for (const uintptr_t pawn : targets)
            WriteSpotted(*proc, pawn, true);
    }
    s.running.store(false);
}

void StopWorkerLocked() {
    State& s = S();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.stopping = true;
    }
    s.cv.notify_all();
    if (s.worker.joinable()) {
        if (s.worker.get_id() != std::this_thread::get_id())
            s.worker.join();
        else
            s.worker.detach();
    }
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.running.store(false);
        s.stopping = false;
    }
}

} // namespace

void Update(const Memory::Process& proc, bool enabled,
            const std::vector<uintptr_t>& enemyPawns) {
    State& s = S();

    if (!enabled || !proc.IsAttached()) {
        // Stop the writer first so it cannot set the flag again after the clear.
        if (s.worker.joinable()) StopWorkerLocked();
        // Turned off (or CS2 detached): clear the flags we wrote once.
        std::vector<uintptr_t> previous;
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            previous.assign(s.marked.begin(), s.marked.end());
            s.marked.clear();
            s.targets.clear();
        }
        if (proc.IsAttached()) {
            for (const uintptr_t pawn : previous) {
                uint8_t life = 0xFF;
                if (proc.Read(pawn + bo::m_lifeState, life) && life == 0)
                    proc.Write<bool>(pawn + bo::m_entitySpottedState + bo::m_bSpotted, false);
            }
        }
        return;
    }

    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.proc = &proc;
        s.pid = proc.Pid();
        s.targets = enemyPawns;
        for (const uintptr_t pawn : enemyPawns) s.marked.insert(pawn);
    }

    // Immediate write so the radar updates the same frame the toggle turns on.
    WriteTargets(proc, enemyPawns, true);

    if (!s.running.load()) {
        if (s.worker.joinable()) StopWorkerLocked();
        s.running.store(true);
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            s.stopping = false;
        }
        s.worker = std::thread(&WorkerLoop);
    }
}

void Reset() {
    State& s = S();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.targets.clear();
        s.marked.clear();
        s.proc = nullptr;
        s.pid = 0;
    }
    if (s.worker.joinable()) StopWorkerLocked();
}

void Shutdown() {
    Reset();
}

bool Active() {
    return S().running.load();
}

} // namespace GameRadar
} // namespace Silenzio
