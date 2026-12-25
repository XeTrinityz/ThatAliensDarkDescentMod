#pragma once

#include "xt/features/browser.h"
#include "xt/features/feature.h"

// The xtkit parts the mod uses, under the names its code reads them by, like log::Info or catalog::Make.
namespace xt::catalog {}
namespace xt::guard {}
namespace xt::hooks {}
namespace xt::input {}
namespace xt::log {}
namespace xt::paths {}
namespace xt::scan {}
namespace xt::ticker {}
namespace xt::toast {}
namespace xt::tomlfile {}
namespace xt::unreal::camera {}
namespace xt::unreal::cvar {}
namespace xt::unreal::engine {}
namespace xt::unreal::gamethread {}
namespace xt::unreal::reflect {}
namespace xt::unreal::ue {}

namespace tadm
{
    namespace catalog = xt::catalog;
    namespace guard = xt::guard;
    namespace hooks = xt::hooks;
    namespace input = xt::input;
    namespace log = xt::log;
    namespace paths = xt::paths;
    namespace scan = xt::scan;
    namespace ticker = xt::ticker;
    namespace toast = xt::toast;
    namespace tomlfile = xt::tomlfile;
    namespace camera = xt::unreal::camera;
    namespace cvar = xt::unreal::cvar;
    namespace engine = xt::unreal::engine;
    namespace gamethread = xt::unreal::gamethread;
    namespace reflect = xt::unreal::reflect;
    namespace ue = xt::unreal::ue;

    using xt::Browser;
    using xt::Button;
    using xt::Choice;
    using xt::Feature;
    using xt::Group;
    using xt::Readout;
    using xt::Slider;
    using xt::Stored;
    using xt::TextField;
    using xt::Toggle;
}
