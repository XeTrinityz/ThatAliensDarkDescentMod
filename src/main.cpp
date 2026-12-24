#include <windows.h>

#include "pages/pages.h"
#include "start.h"
#include "xt/entry.h"

XT_MOD({
    .game = "Aliens Dark Descent",
    .version = MOD_VERSION,
    .download = "https://www.nexusmods.com/aliensdarkdescent/mods/99",
    .pages = &tadm::pages::Add,
    .loaded = &tadm::pages::Loaded,
    .start = &tadm::start::Start,
    .stop = &tadm::start::Stop,
    .ticks = {
        .refresh = &tadm::start::Refresh,
        .stopped = &tadm::start::Stopped,
        .second = &tadm::start::Second,
    },
});
