#include "core/gamethread.h"

#include <atomic>
#include <windows.h>
#include <tlhelp32.h>

#include "core/engine.h"
#include "tadm.h"
#include "xt/core/hooks.h"
#include "xt/core/log.h"
#include "xt/features/game.h"
#include "xt/features/ticker.h"

namespace tadm::gamethread
{
    namespace
    {
        DWORD gameThread = 0;
        engine::ProcessEventFn original = nullptr;
        std::atomic<bool> installed = false;
        // Set once the detour has really run, so a hook that never got enabled doesn't count.
        std::atomic<bool> ran = false;
        // Game thread only. How deep the game thread is in ProcessEvent calls that came through the detour.
        int depth = 0;
        ue::UFunction* watched = nullptr;
        void (*beforeWatched)() = nullptr;

        // UE runs its game thread on the process's main thread, which is the oldest one.
        DWORD FindMainThread()
        {
            const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            if (snapshot == INVALID_HANDLE_VALUE)
                return 0;

            DWORD best = 0;
            ULONGLONG oldest = ~0ull;
            THREADENTRY32 entry{sizeof(entry)};
            for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry))
            {
                if (entry.th32OwnerProcessID != GetCurrentProcessId())
                    continue;
                const HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);
                if (!thread)
                    continue;
                FILETIME created, exited, kernel, user;
                if (GetThreadTimes(thread, &created, &exited, &kernel, &user))
                {
                    const ULONGLONG time = (static_cast<ULONGLONG>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
                    if (time < oldest)
                    {
                        oldest = time;
                        best = entry.th32ThreadID;
                    }
                }
                CloseHandle(thread);
            }
            CloseHandle(snapshot);
            return best;
        }

        // Another mod can catch a fault from inside the call and carry on, which would leave the depth up and stop every
        // tick after it.
        void Nested(ue::UObject* object, ue::UFunction* function, void* params)
        {
            ++depth;
            __try
            {
                if (function == watched && beforeWatched)
                    beforeWatched();
                original(object, function, params);
            }
            __finally
            {
                --depth;
            }
        }

        void Detour(ue::UObject* object, ue::UFunction* function, void* params)
        {
            hooks::Guard guard;
            if (!ran.load(std::memory_order_relaxed))
                ran.store(true, std::memory_order_relaxed);
            if (GetCurrentThreadId() != gameThread)
            {
                original(object, function, params);
                return;
            }
            // Jobs and ticks call into the game, and those calls come back through here. Only the outermost call runs
            // them, so a job never lands in the middle of a tick. The kit does its work once a frame.
            if (depth == 0)
            {
                depth = 1;
                xt::ticker::Tick();
                depth = 0;
            }
            Nested(object, function, params);
        }
    }

    bool Init()
    {
        gameThread = FindMainThread();
        if (!gameThread)
        {
            log::Error("game thread not found");
            return false;
        }
        log::Info("game thread {}", gameThread);

        const auto target = engine::ProcessEventAddress();
        if (!target)
            return false;
        installed = hooks::Create("ProcessEvent", reinterpret_cast<void*>(target), reinterpret_cast<void*>(&Detour),
            reinterpret_cast<void**>(&original));
        return installed;
    }

    bool Post(std::function<void()> job)
    {
        if (!installed)
            return false;
        xt::game::Post(std::move(job));
        return true;
    }

    void Shutdown()
    {
        installed = false;
    }

    bool Running()
    {
        return installed && ran;
    }

    void ProcessEvent(ue::UObject* object, ue::UFunction* function, void* params)
    {
        const auto call = original ? original : engine::ProcessEventAddress();
        if (call)
            call(object, function, params);
    }

    void Watch(ue::UFunction* function, void (*before)())
    {
        watched = function;
        beforeWatched = before;
    }

    bool IsGameThread()
    {
        return GetCurrentThreadId() == gameThread;
    }
}
