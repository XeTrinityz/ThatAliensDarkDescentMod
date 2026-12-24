#include "pages/common.h"
#include "pages/pages.h"

#include <algorithm>

#include "game/assets.h"

namespace tadm::pages
{
    namespace
    {
        constexpr const char* State = "ASFGameState_BaseManagement";

        ue::UObject* Stores()
        {
            return game::Part(game::State(), "InventoryResourceComponent");
        }

        std::optional<int32_t> Held(const char* tag)
        {
            const auto name = game::Tag(tag);
            return name && Stores() ? game::Return<int32_t>(Stores(), "GetResourceQuantity",
                                          [&name](game::Params& params) { return params.Set("_GameplayTag", *name); })
                                    : std::nullopt;
        }

        Button* AddStock(const std::string& key, const char* label, const char* help, const char* tag, float most, float step, float amount)
        {
            auto* row = Adder("otago.stores." + key, label, help, most, step, amount, [tag](int32_t count) {
                const auto name = game::Tag(tag);
                const auto before = Held(tag);
                if (!name || !before)
                    return Alert(L"The Otago's stores aren't here right now");
                game::Call(Stores(), "AddResources", [&](game::Params& params) {
                    return params.Set("_ResourceTag", *name) && params.Set("_NbMaterial", count);
                });
                const auto now = Held(tag).value_or(*before);
                if (now <= *before)
                    return Alert(L"The game didn't take it");
                Tell(std::format(L"{} on board", now));
            }, &game::OnOtago);
            row->confirm = ForGood;
            row->read = [tag]() -> std::string {
                const auto now = Held(tag);
                return now ? std::format("{}", *now) : std::string{};
            };
            return row;
        }

        Button* AddCrew(const std::string& key, const char* label, const char* help, const char* room, const char* add, const char* field)
        {
            auto* row = Adder("otago.crew." + key, label, help, 10, 1, 1, [room, add, field](int32_t count) {
                const auto place = game::Room(room);
                const auto before = game::Read<int32_t>(place, room, field);
                if (!before || !game::Call(place, add, [count](game::Params& params) { return params.Set("_Count", count); }))
                    return Alert(L"That room isn't here right now");
                const auto joined = game::Read<int32_t>(place, room, field).value_or(*before) - *before;
                if (joined <= 0)
                    return Alert(L"There's no room for more");
                Tell(std::format(L"{} joined", joined));
            }, &game::OnOtago);
            row->confirm = ForGood;
            row->read = [room, field]() -> std::string {
                const auto now = game::Read<int32_t>(game::Room(room), room, field);
                return now ? std::format("{}", *now) : std::string{};
            };
            return row;
        }

        std::function<std::string()> Showing(const char* field)
        {
            return [field]() -> std::string {
                const auto now = game::OnOtago() ? game::Read<int32_t>(game::State(), State, field) : std::nullopt;
                return now ? std::format("{}", *now) : std::string{};
            };
        }

        Button* Change(const char* id, const char* label, const char* help, const char* function, const char* field, int sign, float most)
        {
            auto* row = Adder(id, label, help, most, 1, 1, [function, field, sign](int32_t count) {
                const auto before = game::Read<int32_t>(game::State(), State, field);
                if (!before || !game::Call(game::GameMode(), function, [&](game::Params& params) { return params.Set("_Delta", count * sign); }))
                    return Alert(L"Not in this game version. Check for an update");
                const auto now = game::Read<int32_t>(game::State(), State, field).value_or(*before);
                if (now == *before)
                    return Alert(L"The game didn't change it");
                Tell(std::format(L"Now {}", now));
            }, &game::OnOtago);
            row->confirm = ForGood;
            row->read = Showing(field);
            return row;
        }

        Button* Deployments()
        {
            auto* row = Adder("otago.campaign.deployments", "Add Deployments", "More missions before the day ends", 5, 1, 1, [](int32_t count) {
                const auto offset = reflect::Offset(State, "DeploymentsLeft");
                if (!offset || !game::State())
                    return Alert(L"Not in this game version. Check for an update");
                const int32_t now = ue::Read<int32_t>(game::State(), static_cast<size_t>(*offset)) + count;
                // One more, which the game then takes off itself. That's what updates its screens.
                const int32_t written = now + 1;
                std::memcpy(reinterpret_cast<uint8_t*>(game::State()) + *offset, &written, sizeof(written));
                if (!game::Call(game::State(), "DecreaseDeploymentsLeft"))
                    std::memcpy(reinterpret_cast<uint8_t*>(game::State()) + *offset, &now, sizeof(now));
                Tell(std::format(L"{} left today", now));
            }, &game::OnOtago);
            row->confirm = ForGood;
            row->read = Showing("DeploymentsLeft");
            return row;
        }

        enum Progress
        {
            Available,
            Locked,
            Done,
        };

        std::vector<ue::UObject*> Finished()
        {
            return game::List<ue::UObject*>(game::Room("Laboratory"), "Laboratory", "CompletedResearchProjects");
        }

        void Refill(Browser* browser)
        {
            constexpr const char* Class = "BM_ResearchProject_DataAsset";
            const auto finished = Finished();
            std::vector<xt::browse::Entry> entries;
            for (const auto project : game::Assets(Class))
            {
                xt::browse::Entry entry;
                entry.key = reinterpret_cast<uint64_t>(project);
                entry.name = assets::Text(project, Class, "Name");
                if (entry.name.empty())
                    continue;
                entry.about = assets::Text(project, Class, "Description");
                entry.values = {static_cast<float>(game::Read<int32_t>(project, Class, "XenoSamplesCost").value_or(0)),
                    static_cast<float>(game::Read<int32_t>(project, Class, "Duration").value_or(0))};
                const bool met = game::Return<bool>(game::Room("Laboratory"), "IsProjectConditionMet",
                    [project](game::Params& params) { return params.Set("_DataAsset", project); }).value_or(false);
                entry.state = std::ranges::find(finished, project) != finished.end() ? Done : met ? Available : Locked;
                entry.detail = browser->states[static_cast<size_t>(entry.state)];
                entries.push_back(std::move(entry));
            }
            browser->Set(std::move(entries));
        }

        void AddResearch(catalog::Page& page)
        {
            auto* browser = catalog::Make<Browser>("otago.research.list", "Research", "What the laboratory can work on");
            browser->categories = {{"Projects", "flask", "teal"}};
            browser->columns = {{"Samples", "", {}}, {"Days", "", {}}};
            browser->states = {"Available", "Locked", "Done"};
            browser->primary.label = "Research Now";
            browser->primary.help = "Done at once, for no samples";
            browser->primary.confirm = ForGood;
            browser->primary.run = [browser](const xt::browse::Entry& entry, int) -> xt::browse::Outcome {
                const auto all = game::Assets("BM_ResearchProject_DataAsset");
                const auto it = std::ranges::find(all, reinterpret_cast<ue::UObject*>(entry.key));
                if (it == all.end())
                    return {"The game let go of it. Try again", true};
                const auto project = *it;
                game::Call(game::Room("Laboratory"), "AccomplishResearchProject",
                    [project](game::Params& params) { return params.Set("_DataAsset", project); });
                const auto finished = Finished();
                const bool done = std::ranges::find(finished, project) != finished.end();
                Refill(browser);
                return done ? xt::browse::Outcome{std::format("{} is done", entry.name)} : xt::browse::Outcome{"The game didn't take it", true};
            };
            browser->wait = NeedsGame(nullptr, &game::OnOtago);
            catalog::AddBrowser(page, "Research", browser);
            browser->run->block = Also(browser->run->block, [browser]() -> std::string {
                const auto entry = browser->SelectedEntry();
                return entry && entry->state == Done ? "Already done" : "";
            });
            ticker::WhileMenuOpen([browser, pace = Pace(1000)]() mutable {
                if (browser->Listed() && game::OnOtago() && pace.Due())
                    Refill(browser);
            });
        }
    }

    void AddOtago()
    {
        auto& page = catalog::AddPage("Otago", "home");
        auto& tab = catalog::AddTab(page, "General");
        catalog::Add(tab, "Stores",
            {AddStock("materials", "Add Materials", "For upgrades and gear", "Resource.Material", 1000, 10, 100),
                AddStock("samples", "Add Xeno Samples", "For research", "Resource.XenoSample", 200, 5, 20),
                AddStock("medkits", "Add Medkits", "To take on missions", "Supplies.MedicalSupplies", 50, 1, 5),
                AddStock("tools", "Add Tools", "To take on missions", "Supplies.Tool", 50, 1, 5),
                AddStock("sentries", "Add Sentry Guns", "To take on missions", "Supplies.SentryGun", 20, 1, 1),
                AddStock("ammo", "Add Ammo Clips", "To take on missions", "Supplies.AmmoClip", 50, 1, 5)})
            .Look("package", "emerald");
        catalog::Add(tab, "Crew",
            {AddCrew("physicians", "Add Physicians", "They heal wounded marines faster", "Medbay", "AddPhysicians", "Physicians"),
                AddCrew("engineers", "Add Engineers", "They make materials every day", "Workshop", "AddEngineers", "Engineers")})
            .Look("users", "cyan");
        catalog::Add(tab, "Campaign",
            {Deployments(),
                Change("otago.campaign.clock", "Extend Death Clock", "More days before time runs out", "UpdateCurrentDeathClockTimeAllotment",
                    "CurrentDeathClockTimeAllotment", 1, 50),
                Change("otago.campaign.infestation", "Lower Infestation", "The planet gets less dangerous", "UpdateCurrentInfestation",
                    "CurrentInfestationStep", -1, 10)})
            .Look("calendar", "amber");
        AddResearch(page);
    }
}
