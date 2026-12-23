#include "pages/common.h"
#include "pages/pages.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "game/assets.h"
#include "game/markers.h"
#include "xt/ui/markers.h"

namespace tadm::pages
{
    namespace
    {
        constexpr const char* CalmId = "mission.hive.calm";

        // Asf.DamageStruct. Only what a kill needs is filled in, the rest stays empty like the engine leaves it.
        struct Damage
        {
            float least = 0;
            float most = 0;
            uint8_t canStop = 1;
            uint8_t pad[7]{};
            ue::UObject* giver = nullptr;
            uint8_t rest[0xB8]{};
        };
        static_assert(sizeof(Damage) == 0xD0 && offsetof(Damage, giver) == 0x10);

        Slider* Anger()
        {
            auto* row = catalog::Make<Slider>("mission.hive.anger", "Aggressiveness", "How angry the hive is right now", 0.0f, 10.0f, 1.0f,
                0.0f, "");
            Lock(*row, nullptr, &game::InMission);
            row->read = []() -> std::optional<float> {
                const auto hive = game::Hive();
                const auto now = hive ? game::Return<int32_t>(hive, "GetCurrentAggressiveness") : std::nullopt;
                return now ? std::optional(static_cast<float>(*now)) : std::nullopt;
            };
            row->write = [](float value) {
                // The game refuses a change while it's locked. The lock's own row takes hold again on its next tick.
                effects::End(game::Events(), std::string("tadm.") + CalmId);
                game::Call(game::Hive(), "SetAggressiveness",
                    [value](game::Params& params) { return params.Set("_NewAggressiveness", static_cast<int32_t>(value)); });
            };
            return row;
        }

        Slider* HiveLevel()
        {
            auto* row = catalog::Make<Slider>("mission.hive.level", "Infestation Level", "How strong waves are, kept in saves", 1.0f, 5.0f, 1.0f,
                1.0f, "");
            Lock(*row, nullptr, &game::InMission);
            row->read = []() -> std::optional<float> {
                const auto events = game::Events();
                const auto now = events ? game::Return<int32_t>(events, "GetHiveSize") : std::nullopt;
                return now ? std::optional(static_cast<float>(*now)) : std::nullopt;
            };
            row->write = [](float value) {
                game::Call(game::Events(), "SetHiveSize",
                    [value](game::Params& params) { return params.Set("_NewHiveSize", static_cast<int32_t>(value)); });
            };
            return row;
        }

        Button* Onslaught()
        {
            return PostButton("mission.hive.onslaught", "Start Massive Onslaught", "Everything comes at you at once", &game::InMission,
                [](const Missing&) {
                    constexpr uint8_t Massive = 0;
                    if (!game::Hive() || !game::Call(game::Hive(), "ForceOnslaughtOfType",
                                             [](game::Params& params) { return params.Set("OnslaughtType", Massive); }))
                        return Alert(L"There's no hive here");
                    Tell(L"Here they come");
                });
        }

        Button* KillNearby()
        {
            auto* range = catalog::Make<Slider>("mission.enemies.killrange", "Range", "How far it reaches", 10.0f, 200.0f, 10.0f, 50.0f, "m");
            auto* row = JobButton("mission.enemies.kill", "Kill Nearby", "Drops every enemy around the squad", [range] {
                PostJob([range] {
                    const auto marines = game::Marines();
                    const auto me = marines.empty() ? std::nullopt : game::Where(marines.front());
                    int killed = 0;
                    for (const auto enemy : game::Enemies())
                    {
                        const auto at = game::Where(enemy);
                        const auto body = game::Part(enemy, "DamageReceiverComponent");
                        if (!me || !at || !body || std::hypot(at->X - me->X, at->Y - me->Y, at->Z - me->Z) > range->Value() * 100)
                            continue;
                        Damage hit;
                        hit.least = hit.most = 100000;
                        hit.giver = marines.front();
                        if (game::Call(body, "DoDamage", [&hit](game::Params& params) { return params.Set("Damage", hit); }))
                            ++killed;
                    }
                    if (!killed)
                        return Alert(L"No enemies in range");
                    Tell(std::format(L"{} killed", killed));
                });
            });
            row->options.push_back(range);
            Lock(*row, nullptr, &game::InMission);
            return row;
        }

        bool Asked(const char* asks)
        {
            return !game::List<ue::UObject*>(game::Controller(), "ASFPlayerController", asks).empty();
        }

        // Pausing is always the game's.
        bool TimeCanChange()
        {
            return game::InMission() && game::Controller() && !Asked("Pause_Asks");
        }

        bool Ordering()
        {
            return Asked("SlowMo_Asks");
        }

        void SetSpeed(float speed)
        {
            const auto statics = game::Defaults("GameplayStatics");
            const auto now = game::Return<float>(statics, "GetGlobalTimeDilation",
                [](game::Params& params) { return params.Set<ue::UObject*>("WorldContextObject", game::State()); });
            // The engine's own least.
            speed = std::max(speed, 0.0001f);
            if (!now || std::abs(*now - speed) < 0.0001f)
                return;
            game::Call(statics, "SetGlobalTimeDilation", [speed](game::Params& params) {
                return params.Set<ue::UObject*>("WorldContextObject", game::State()) && params.Set("TimeDilation", speed);
            });
            // The camera keeps its pace, like the game does it while ordering.
            const auto offset = reflect::Offset("Actor", "CustomTimeDilation");
            const float pace = 1 / speed;
            if (const auto camera = game::Pawn(); camera && offset)
                std::memcpy(reinterpret_cast<uint8_t*>(camera) + *offset, &pace, sizeof(pace));
        }

        constexpr float OrderPace = 0.2f;

        Slider* GameSpeed()
        {
            auto* row = catalog::Make<Slider>("mission.time.speed", "Game Speed", "Slows down or speeds up everything", 10.0f, 500.0f, 10.0f,
                100.0f, "%");
            Lock(*row, nullptr, &game::InMission);
            row->tick = [row] {
                if (TimeCanChange() && !Ordering())
                    SetSpeed(row->Value() / 100.0f);
            };
            row->restore = [] {
                if (TimeCanChange() && !Ordering())
                    SetSpeed(1);
            };
            return row;
        }

        Slider* OrderSpeed()
        {
            auto* row = catalog::Make<Slider>("mission.time.orders", "Time While Ordering", "0 stops it, the game uses 20", 0.0f, 100.0f,
                5.0f, 20.0f, "%");
            Lock(*row, nullptr, &game::InMission);
            row->tick = [row] {
                if (TimeCanChange() && Ordering())
                    SetSpeed(row->Value() / 100.0f);
            };
            row->restore = [] {
                if (TimeCanChange() && Ordering())
                    SetSpeed(OrderPace);
            };
            return row;
        }

        Button* RevealMap()
        {
            auto* row = PostButton("mission.map.reveal", "Reveal Map", "Clears the darkness on this level", &game::InMission,
                [](const Missing&) {
                    const auto fog = game::Actor("FOWRevertedManagerActor");
                    if (!fog || !game::Call(fog, "ClearFOW", [](game::Params& params) { return params.Set("OnlyMinimap", false); }))
                        return Alert(L"There's no map to reveal here");
                    Tell(L"The whole level is on your map");
                });
            row->confirm = "The map stays revealed in your save.";
            return row;
        }

        enum Progress
        {
            Active,
            Waiting,
            Done,
            Failed,
        };

        std::vector<ue::UObject*> Objectives()
        {
            const auto mission = game::Read<ue::UObject*>(game::State(), "ASFGameState_TacticalMode", "CurrentMission").value_or(nullptr);
            std::vector<ue::UObject*> all;
            for (const char* list : {"ActivatedObjectives", "RemainingMainObjectives", "RemainingSecondaryObjectives", "RemainingTertiaryObjectives",
                     "SucceededMainObjectives", "SucceededSecondaryObjectives", "SucceededTertiaryObjectives", "FailedSecondaryObjectives",
                     "FailedTertiaryObjectives"})
                for (const auto objective : game::List<ue::UObject*>(mission, "Mission", list))
                    if (objective && std::ranges::find(all, objective) == all.end())
                        all.push_back(objective);
            return all;
        }

        Progress ProgressOf(ue::UObject* objective)
        {
            switch (game::Read<uint8_t>(objective, "Objective", "ObjectiveStatus").value_or(0))
            {
            case 1:
                return Active;
            case 2:
            case 4:
                return Failed;
            case 3:
                return Done;
            default:
                return Waiting;
            }
        }

        void RefillObjectives(Browser* browser)
        {
            std::vector<xt::browse::Entry> entries;
            for (const auto objective : Objectives())
            {
                xt::browse::Entry entry;
                entry.key = reinterpret_cast<uint64_t>(objective);
                entry.name = assets::Text(objective, "Objective", "ObjectiveText");
                // One the player hasn't found yet may have no text.
                if (entry.name.empty())
                    continue;
                entry.category = std::min<int>(game::Read<uint8_t>(objective, "Objective", "ObjectiveTier").value_or(0), 2);
                entry.state = ProgressOf(objective);
                entry.values[0] = static_cast<float>(entry.state);
                entries.push_back(std::move(entry));
            }
            browser->Set(std::move(entries));
        }

        ue::UObject* ObjectiveOf(uint64_t key)
        {
            const auto all = Objectives();
            const auto it = std::ranges::find(all, reinterpret_cast<ue::UObject*>(key));
            return it == all.end() ? nullptr : *it;
        }

        void AddObjectives(catalog::Page& page)
        {
            auto* browser = catalog::Make<Browser>("mission.objectives.list", "Objectives", "Everything this mission asks for");
            browser->categories = {{"Main", "flag", "amber"}, {"Secondary", "flag", "cyan"}, {"Other", "flag", "purple"}};
            browser->states = {"Active", "Not Started", "Done", "Failed"};
            browser->columns = {{"Progress", "", [browser](float state) { return browser->states[static_cast<size_t>(state)]; }}};
            browser->primary.label = "Track";
            browser->primary.help = "Follow this one on screen";
            browser->primary.run = [browser](const xt::browse::Entry& entry, int) -> xt::browse::Outcome {
                const auto objective = ObjectiveOf(entry.key);
                if (!objective || !game::Call(objective, "SetObjectiveAsFocused", [](game::Params& params) { return params.Set("_bIsFocused", true); }))
                    return {"It's gone", true};
                return {std::format("Following {}", entry.name)};
            };
            browser->secondary.label = "Complete";
            browser->secondary.help = "Gets you past one that's stuck";
            browser->secondary.confirm = "The game counts it as done for good. A main one can skip part of the story.";
            browser->secondary.run = [browser](const xt::browse::Entry& entry, int) -> xt::browse::Outcome {
                const auto objective = ObjectiveOf(entry.key);
                if (!objective)
                    return {"It's gone", true};
                game::Call(objective, "ForceSucceed", [](game::Params& params) { return params.Set("_bBlockRewards", false); });
                const bool done = ProgressOf(objective) == Done;
                RefillObjectives(browser);
                return done ? xt::browse::Outcome{"Completed"} : xt::browse::Outcome{"The game didn't take it", true};
            };
            browser->wait = NeedsGame(nullptr, &game::InMission);
            catalog::AddBrowser(page, "Objectives", browser);
            browser->runSecond->danger = true;
            // Active ones first, until the player picks another order.
            browser->sort->Pick(2);
            for (auto* row : {browser->run, browser->runSecond})
                row->block = Also(row->block, [browser]() -> std::string {
                    const auto entry = browser->SelectedEntry();
                    return entry && entry->state != Active ? "It isn't active" : "";
                });
            ticker::WhileMenuOpen([browser, pace = Pace(1000)]() mutable {
                if (browser->Listed() && game::InMission() && pace.Due())
                    RefillObjectives(browser);
            });
        }

        void AddMarkers(catalog::Page& page)
        {
            auto& tab = catalog::AddTab(page, "Markers");
            const auto kind = [](const std::string& key, const char* label, const char* help, float range) {
                const std::string id = "mission.markers." + key;
                markers::Rows rows;
                rows.shown = catalog::Make<Toggle>(id, label, help);
                Lock(*rows.shown, nullptr, &game::InMission);
                rows.range = catalog::Make<Slider>(id + "range", "Range", "How far away they show", 10.0f, 500.0f, 10.0f, range, "m");
                rows.style = xt::markers::ShowRow(id + "style");
                rows.shown->options.push_back(rows.range);
                rows.shown->options.push_back(rows.style);
                return rows;
            };
            auto enemies = kind("enemies", "Enemies", "Xenos and hostile humans, through walls", 150);
            enemies.health = catalog::Make<Toggle>("mission.markers.enemieshealth", "Health", "What each one has left", true);
            enemies.sleeping = catalog::Make<Toggle>("mission.markers.enemiessleeping", "Dormant", "Ones that haven't woken up", true);
            enemies.shown->options.push_back(enemies.health);
            enemies.shown->options.push_back(enemies.sleeping);
            const auto eggs = kind("eggs", "Eggs and Nests", "What to burn or stay away from", 150);
            const auto vents = kind("vents", "Spawn Points", "Where xenos crawl out", 100);
            const auto survivors = kind("survivors", "Survivors", "Colonists to rescue, cocooned ones too", 300);
            const auto objectives = kind("objectives", "Objectives", "Where active ones want you", 500);
            const auto supplies = kind("supplies", "Supplies", "Ammo, tools, medkits and sentries", 150);
            const auto loot = kind("loot", "Materials and Samples", "What the Otago needs", 150);
            const auto terminals = kind("terminals", "Terminals", "Consoles you can use", 150);
            const auto exits = kind("exits", "Lifts and Exits", "Ways to another level", 500);
            catalog::Add(tab, "Threats", {enemies.shown, eggs.shown, vents.shown}).Look("skull", "rose");
            catalog::Add(tab, "Things to Find", {survivors.shown, supplies.shown, loot.shown}).Look("search", "emerald");
            catalog::Add(tab, "Places", {objectives.shown, terminals.shown, exits.shown}).Look("map-pin", "cyan");
            xt::markers::AddRows(tab, "mission.look");
            markers::Use({enemies, eggs, vents, survivors, objectives, supplies, loot, terminals, exits});
        }
    }

    void AddMission()
    {
        auto& page = catalog::AddPage("Mission", "crosshair");
        auto& tab = catalog::AddTab(page, "General");
        catalog::Add(tab, "Hive",
            {Anger(), StateToggle(CalmId, "Lock Aggressiveness", "It stays where it is", &JustEvents, {"Event.Tactical.Lock.Aggressiveness"}),
                StateToggle("mission.hive.spawns", "No Reinforcements", "No new xenos come for the squad", &JustEvents,
                    {"Event.Tactical.Lock.SystemicSpawn"}),
                StateToggle("mission.hive.ambushes", "No Ambushes", "Nothing waits for you to walk past", &JustEvents,
                    {"Event.Tactical.Lock.Ambush", "Event.Tactical.Lock.EmptyAmbush"}),
                HiveLevel(), Onslaught()})
            .Look("hive", "purple");
        catalog::Add(tab, "Enemies",
            {StatSlider("mission.enemies.speed", "Enemy Speed", "How fast they move", 10, 200, 10, &game::Enemies,
                 {"Stat.Character.MovementSpeed"}),
                KillNearby()})
            .Look("skull", "rose");
        catalog::Add(tab, "Time", {GameSpeed(), OrderSpeed()}).Look("clock", "blue");
        catalog::Add(tab, "Map", {RevealMap()}).Look("map", "cyan");
        AddObjectives(page);
        AddMarkers(page);
    }
}
