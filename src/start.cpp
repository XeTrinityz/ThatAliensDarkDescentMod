#include "start.h"

#include <stop_token>
#include <windows.h>

#include "xt/unreal/engine.h"
#include "xt/unreal/gamethread.h"
#include "features/track.h"
#include "game/game.h"
#include "game/markers.h"
#include "xt/core/log.h"

namespace tadm::start
{
    void Start()
    {
        // The kit can't ask a start to give up, so the engine's own wait of 60 seconds is the limit.
        if (engine::Init(std::stop_token{}))
            gamethread::Init();
    }

    void Stop()
    {
        engine::RestoreNatives();
        gamethread::Shutdown();
    }

    void Refresh(bool)
    {
        game::Refresh();
        markers::Update();
    }

    void Stopped(const xt::Feature* feature)
    {
        track::Restore(feature);
    }

    void Second()
    {
        track::Prune();
    }
}
