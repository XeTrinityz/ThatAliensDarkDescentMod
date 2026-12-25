#pragma once

#include <atomic>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <windows.h>

#include "xt/unreal/engine.h"
#include "xt/unreal/gamethread.h"
#include "xt/unreal/reflect.h"
#include "features/track.h"
#include "game/effects.h"
#include "game/game.h"
#include "game/tuning.h"
#include "tadm.h"
#include "xt/toast.h"
#include "xt/features/browser.h"
#include "xt/features/catalog.h"
#include "xt/features/feature.h"
#include "xt/features/ticker.h"

// Shared by the game pages.
namespace tadm::pages
{
    // Why a row is locked when the ProcessEvent hook didn't go in. The log says what failed.
    inline constexpr const char* NoHook = "Couldn't hook the game. Check the log";

    using Target = ue::UObject* (*)();

    // Set when the game turns out not to have what a row needs, so the row locks instead of doing nothing.
    using Missing = std::shared_ptr<std::atomic<bool>>;

    inline Missing NewMissing()
    {
        return std::make_shared<std::atomic<bool>>(false);
    }

    // Game thread. Calls a function that hands back one bool, like the game's IsFlying. Empty when the
    // function or its parameter doesn't exist.
    inline std::optional<bool> Ask(ue::UObject* object, const char* function, const char* out)
    {
        return game::Return<bool>(object, function, {}, out);
    }

    // What a job on the game thread has to say goes out as a toast under the row it ran for.
    namespace report
    {
        // Game thread. The row whose job is running, and whether the job has said anything yet.
        inline Feature* row = nullptr;
        inline bool said = false;
        // Game thread. Where a browser action's job puts what it has to say, for the browser to show.
        inline xt::browse::Outcome* heard = nullptr;
        // The button being pressed, on the thread that pressed it.
        inline thread_local Feature* pressed = nullptr;

        inline void Say(const std::wstring& message, bool failed)
        {
            const int wide = static_cast<int>(message.size());
            std::string text(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, message.data(), wide, nullptr, 0, nullptr, nullptr)), '\0');
            WideCharToMultiByte(CP_UTF8, 0, message.data(), wide, text.data(), static_cast<int>(text.size()), nullptr, nullptr);
            if (heard)
                *heard = {std::move(text), failed};
            else if (row)
            {
                said = true;
                row->Flash(std::move(text), failed);
            }
            else if (failed)
                toast::Warn(std::move(text));
            else
                toast::Success(std::move(text));
        }
    }

    // Game thread. Says why a job couldn't act, like "No weapon in hand", as a warning.
    inline void Alert(const std::wstring& message)
    {
        report::Say(message, true);
    }

    // Game thread. Says what a job did, in place of the plain Done.
    inline void Tell(const std::wstring& message)
    {
        report::Say(message, false);
    }

    // Game thread. Runs a job for a browser's action and hands back what it said, or Done.
    template <class Job>
    xt::browse::Outcome Heard(Job&& job)
    {
        xt::browse::Outcome said;
        report::heard = &said;
        job();
        report::heard = nullptr;
        return said;
    }

    // Game thread. Runs a row's job, then says Done under the row's name unless the job said something itself.
    template <class Job>
    void RunFor(Feature* row, Job&& job)
    {
        report::row = row;
        report::said = false;
        job();
        if (!report::said)
            row->Flash({});
        report::row = nullptr;
    }

    // Runs a job on the game thread for a row, which then says how it went.
    template <class Job>
    void PostFor(Feature* row, Job job)
    {
        gamethread::Post([row, job = std::move(job)]() mutable { RunFor(row, job); });
    }

    // Runs a job on the game thread, for the row being pressed when there is one.
    template <class Job>
    void PostJob(Job job)
    {
        if (auto* row = report::pressed)
            PostFor(row, std::move(job));
        else
            gamethread::Post([job = std::move(job)]() mutable {
                // A row's job that faulted leaves its row set, and this one isn't that row's.
                report::row = nullptr;
                job();
            });
    }

    // Wraps what a button runs, so the jobs it posts know their row. `self` holds the row once it's made.
    inline std::function<void()> Pressing(std::shared_ptr<Feature*> self, std::function<void()> press)
    {
        return [self, press = std::move(press)] {
            struct Scope
            {
                ~Scope() { report::pressed = nullptr; }
            } scope;
            report::pressed = *self;
            press();
        };
    }

    // For a Choice that runs: the jobs its run posts know their row. Call it once `run` is set.
    inline void Reporting(Choice& row)
    {
        row.run = Pressing(std::make_shared<Feature*>(&row), std::move(row.run));
    }

    // A button whose jobs say how they went.
    inline Button* JobButton(std::string id, std::string label, std::string help, std::function<void()> press)
    {
        auto self = std::make_shared<Feature*>(nullptr);
        auto* row = catalog::Make<Button>(std::move(id), std::move(label), std::move(help), Pressing(self, std::move(press)));
        *self = row;
        return row;
    }

    // The same for a row the page keeps itself, like one made as a list is read.
    inline std::unique_ptr<Button> NewJobButton(std::string id, std::string label, std::string help, std::function<void()> press)
    {
        auto self = std::make_shared<Feature*>(nullptr);
        auto row = std::make_unique<Button>(std::move(id), std::move(label), std::move(help), Pressing(self, std::move(press)));
        *self = row.get();
        return row;
    }

    // Game thread. Calls the action and remembers when it doesn't exist. A row's job says so too. A tick only locks its
    // row.
    inline void Run(const Missing& missing, Target target, const char* function)
    {
        if (const auto object = target())
            if (!game::Call(object, function))
            {
                *missing = true;
                if (report::row)
                    Alert(L"Not in this game version. Check for an update");
            }
    }

    // Why a game row can't be used right now.
    inline std::function<std::string()> NeedsGame(Missing missing = nullptr, bool (*ready)() = &game::HasSave)
    {
        return [missing, ready]() -> std::string {
            if (missing && *missing)
                return "Not in this game version. Check for an update";
            if (!gamethread::Running())
                return NoHook;
            if (!game::HasSave())
                return "Load a save first";
            if (!ready())
                return ready == &game::OnOtago ? "Only on the Otago" : ready == &game::InMission ? "Only on a mission" : "Not ready yet";
            return {};
        };
    }

    // Locks a row the way most game rows are. It only locks the row, so what's on keeps its hold through a loading screen
    // and in the main menu, like day length. A tick that finds a piece of the game
    // missing keeps trying, since some pieces only turn up later.
    inline void Lock(Feature& row, Missing missing = nullptr, bool (*ready)() = &game::HasSave)
    {
        row.wait = NeedsGame(missing, ready);
    }

    // A section made as the menu lists a tab, for the tabs whose sections come and go.
    inline catalog::Section NewSection(std::string heading, Readout* status = nullptr, std::vector<Feature*> rows = {})
    {
        catalog::Section section;
        section.heading = std::move(heading);
        section.status = status;
        section.rows = std::move(rows);
        return section;
    }

    // Metres as the rows show them. Nothing below 0, which means there's nothing there.
    inline std::string Distance(float metres)
    {
        if (metres < 0)
            return {};
        return metres < 1000 ? std::format("{:.0f} m", metres) : std::format("{:.1f} km", metres / 1000);
    }

    // A button whose work runs on the game thread, locked like the rest until the game is ready.
    inline Button* PostButton(const char* id, const char* label, const char* help, bool (*ready)(), void (*run)(const Missing&))
    {
        const auto missing = NewMissing();
        auto* row = JobButton(id, label, help, [missing, run] { PostJob([missing, run] { run(missing); }); });
        Lock(*row, missing, ready);
        return row;
    }

    // A lock with one more reason after `first`, which wins when both apply.
    inline std::function<std::string()> Also(std::function<std::string()> first, std::function<std::string()> then)
    {
        return [first = std::move(first), then = std::move(then)]() -> std::string {
            if (auto why = first ? first() : std::string{}; !why.empty())
                return why;
            return then();
        };
    }

    // A button that runs one of the game's debug actions.
    inline Button* ActionButton(const char* id, const char* label, const char* help, Target target, bool (*ready)(),
        const char* function)
    {
        const auto missing = NewMissing();
        auto* row = JobButton(id, label, help,
            [missing, target, function] { PostJob([missing, target, function] { Run(missing, target, function); }); });
        Lock(*row, missing, ready);
        return row;
    }

    // True once every `every` milliseconds, for ticks that don't need each frame. One per row.
    class Pace
    {
    public:
        explicit Pace(ULONGLONG every) : every(every)
        {
        }

        bool Due()
        {
            const ULONGLONG now = GetTickCount64();
            if (now - last < every)
                return false;
            last = now;
            return true;
        }

    private:
        ULONGLONG every;
        ULONGLONG last = 0;
    };

    // Holds a set of the game's numbers while the row is on, and locks the row when a patch took one of them away.
    template <class Row, class Change>
    void Hold(Row* row, std::vector<tuning::Source> sources, Change change)
    {
        const auto held = std::make_shared<tuning::Held>(std::move(sources));
        const auto missing = NewMissing();
        Lock(*row, missing);
        row->tick = [row, held, missing, change] {
            held->Keep([row, &change](double original) { return change(row, original); });
            if (held->Missing())
                *missing = true;
        };
        row->restore = [held] { held->Drop(); };
    }

    // A slider in percent of the game's own numbers.
    inline Slider* ScaleSlider(const char* id, const char* label, const char* help, float least, float most, float step,
        std::vector<tuning::Source> sources)
    {
        auto* row = catalog::Make<Slider>(id, label, help, least, most, step, 100.0f, "%");
        Hold(row, std::move(sources), [](Slider* slider, double original) { return original * slider->Value() / 100.0; });
        return row;
    }

    // A toggle that holds the game's numbers at one value.
    inline Toggle* FixedToggle(const char* id, const char* label, const char* help, double value, std::vector<tuning::Source> sources)
    {
        auto* row = catalog::Make<Toggle>(id, label, help);
        Hold(row, std::move(sources), [value](Toggle*, double) { return value; });
        return row;
    }

    // A flag the game reads live, held at `held` while the row is on. The tracker puts the old value back.
    inline Toggle* FlagToggle(const char* id, const char* label, const char* help, Target target, bool (*ready)(),
        const char* className, std::vector<const char*> fields, bool held = true)
    {
        auto* row = catalog::Make<Toggle>(id, label, help);
        const auto missing = NewMissing();
        Lock(*row, missing, ready);
        row->tick = [row, missing, target, className, fields = std::move(fields), held] {
            const auto object = target();
            if (!object)
                return;
            for (const auto field : fields)
                if (const auto offset = reflect::Offset(className, field))
                    track::Write<bool>(row, object, *offset, held);
                else
                    *missing = true;
        };
        return row;
    }

    // What goes on a marine for good, or on the Otago, always asks first.
    inline constexpr const char* ForGood = "This goes into your save for good.";

    using Carriers = std::vector<ue::UObject*> (*)();

    inline std::vector<ue::UObject*> JustSquad()
    {
        const auto squad = game::Squad();
        return squad ? std::vector{squad} : std::vector<ue::UObject*>{};
    }

    inline std::vector<ue::UObject*> JustEvents()
    {
        const auto events = game::Events();
        return events ? std::vector{events} : std::vector<ue::UObject*>{};
    }

    // Keeps an effect on everyone `who` lists while the row is on. `make` gives the effect for the row's value. Anyone who
    // joins later gets it too.
    template <class Row, class Make>
    void HoldEffect(Row* row, Carriers who, Make make)
    {
        const auto held = std::make_shared<effects::Held>();
        Lock(*row, nullptr, &game::InMission);
        row->tick = [row, held, who, make, name = "tadm." + row->Id(), pace = Pace(200)]() mutable {
            if (!pace.Due() || !game::InMission())
                return;
            effects::Recipe recipe = make(row);
            recipe.name = name;
            held->Keep(who(), recipe);
        };
        row->restore = [held] { held->Drop(); };
    }

    // A toggle that puts the game's own states on them, like being immune to stress.
    inline Toggle* StateToggle(const char* id, const char* label, const char* help, Carriers who, std::vector<std::string> states)
    {
        auto* row = catalog::Make<Toggle>(id, label, help);
        HoldEffect(row, who, [states = std::move(states)](Toggle*) { return effects::Recipe{{}, states, {}}; });
        return row;
    }

    // A slider in percent of what their stats are.
    inline Slider* StatSlider(const char* id, const char* label, const char* help, float least, float most, float step, Carriers who,
        std::vector<std::string> stats)
    {
        auto* row = catalog::Make<Slider>(id, label, help, least, most, step, 100.0f, "%");
        HoldEffect(row, who, [stats = std::move(stats)](Slider* slider) {
            effects::Recipe recipe;
            for (const auto& stat : stats)
                recipe.changes.push_back({stat, effects::Op::Multiply, slider->Value() / 100.0f});
            return recipe;
        });
        return row;
    }

    // A slider that adds to a stat. `scale` turns the row's number into the game's.
    inline Slider* BonusSlider(const char* id, const char* label, const char* help, float most, float step, const char* unit,
        Carriers who, std::string stat, float scale = 1.0f)
    {
        auto* row = catalog::Make<Slider>(id, label, help, 0.0f, most, step, 0.0f, unit);
        HoldEffect(row, who, [stat = std::move(stat), scale](Slider* slider) {
            return effects::Recipe{{}, {}, {{stat, effects::Op::Add, slider->Value() * scale}}};
        });
        return row;
    }

    // A button and the amount it adds, which sits in the button's options.
    inline Button* Adder(const std::string& id, const char* label, const char* help, float most, float step, float amount,
        std::function<void(int32_t)> add, bool (*ready)())
    {
        auto* count = catalog::Make<Slider>(id + "amount", "Amount", "How much each press adds", step, most, step, amount, "");
        auto* row = JobButton(id, label, help, [count, add = std::move(add)] {
            PostJob([count, add] { add(static_cast<int32_t>(count->Value())); });
        });
        row->options.push_back(count);
        Lock(*row, nullptr, ready);
        return row;
    }
}
