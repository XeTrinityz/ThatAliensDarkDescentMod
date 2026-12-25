#include "pages/common.h"
#include "pages/pages.h"

#include <algorithm>
#include <array>
#include <string_view>

#include "game/assets.h"

namespace tadm::pages
{
    namespace
    {
        enum State
        {
            Ready,
            Wounded,
            Tired,
            Traumatized,
            InCare,
        };

        enum Kind
        {
            Perk,
            Upgrade,
            Weapon,
            Role,
            Trait,
        };

        int32_t Int(ue::UObject* marine, const char* field)
        {
            return game::Read<int32_t>(marine, "Humanoid", field).value_or(0);
        }

        bool Is(ue::UObject* marine, const char* question)
        {
            return game::Return<bool>(marine, question).value_or(false);
        }

        // The menu's key for a marine. Theirs starts at 0, which the browser keeps for nobody.
        uint64_t KeyOf(ue::UObject* marine)
        {
            return static_cast<uint64_t>(Int(marine, "HumanoidID")) + 1;
        }

        ue::UObject* MarineOf(uint64_t key)
        {
            for (const auto marine : game::Marines())
                if (KeyOf(marine) == key)
                    return marine;
            return nullptr;
        }

        std::string NameOf(ue::UObject* marine)
        {
            const auto offset = reflect::NestedOffset("Humanoid", {"Customization", "Name"});
            const auto name = offset ? game::Utf8(ue::Read<ue::FString>(marine, static_cast<size_t>(*offset))) : std::string{};
            return name.empty() ? "Marine" : name;
        }

        ue::UObject* RoleOf(ue::UObject* marine)
        {
            return game::Read<ue::UObject*>(marine, "Humanoid", "DataAsset").value_or(nullptr);
        }

        ue::UObject* TraumaOf(ue::UObject* marine)
        {
            return game::Read<ue::UObject*>(marine, "Humanoid", "AC_Trauma").value_or(nullptr);
        }

        int ShownLevel(ue::UObject* marine)
        {
            return Int(marine, "Level") - Int(marine, "LevelGain");
        }

        std::string Titles(const std::vector<ue::UObject*>& list)
        {
            std::string text;
            for (const auto asset : list)
                if (const auto title = assets::Text(asset, "MarineAttributeDataAssets", "Title");
                    !title.empty() && !engine::Name(asset).starts_with("PDA_Attribute_WeaponTraining"))
                    text += (text.empty() ? "" : ", ") + title;
            return text;
        }

        State StateOf(ue::UObject* marine)
        {
            if (Is(marine, "IsTreated") || Is(marine, "IsInIntensiveTraining"))
                return InCare;
            // On a mission the game answers yes for everyone.
            const bool wounded = game::InMission() ? !game::List<ue::FName>(marine, "Humanoid", "ReceivedWounds").empty() : Is(marine, "IsWounded");
            if (wounded)
                return Wounded;
            if (Is(marine, "IsTired") || Is(marine, "IsExhausted"))
                return Tired;
            const auto trauma = TraumaOf(marine);
            return trauma && Is(trauma, "HasAnyTrauma") ? Traumatized : Ready;
        }

        void RefillRoster(Browser* browser)
        {
            std::vector<xt::browse::Entry> entries;
            for (const auto marine : game::Marines())
            {
                xt::browse::Entry entry;
                entry.key = KeyOf(marine);
                entry.name = NameOf(marine);
                const auto role = assets::Text(RoleOf(marine), "MarineClassDataAssets", "Name");
                const int waiting = Int(marine, "LevelGain");
                entry.state = StateOf(marine);
                constexpr std::array Conditions{"", ", wounded", ", tired", ", traumatized", ", in care"};
                entry.detail = role + Conditions[static_cast<size_t>(entry.state)] + (waiting ? std::format(", {} to choose", waiting) : "");
                entry.tags = role;
                const auto perks = Titles(game::List<ue::UObject*>(marine, "Humanoid", "PerkAttributes"));
                const auto gear = Titles(game::List<ue::UObject*>(marine, "Humanoid", "UpgradeAssets"));
                const auto trait = game::Read<ue::UObject*>(marine, "Humanoid", "Trait").value_or(nullptr);
                const auto flaw = assets::Text(trait, "Trait_DataAsset", "Title");
                entry.about = std::format("Perks: {}\nGear: {}\nTrait: {}", perks.empty() ? "none" : perks, gear.empty() ? "none" : gear,
                    flaw.empty() ? "none" : flaw);
                entry.values = {static_cast<float>(ShownLevel(marine)), static_cast<float>(Int(marine, "NbXPPoints")),
                    static_cast<float>(Int(marine, "MissionCount"))};
                entries.push_back(std::move(entry));
            }
            browser->Set(std::move(entries));
        }

        // Promotions wait for the player in the game's own armory, the way ones from a mission do.
        xt::browse::Outcome Promote(const xt::browse::Entry& entry, int count)
        {
            const auto marine = MarineOf(entry.key);
            const auto level = reflect::Offset("Humanoid", "Level");
            const auto gain = reflect::Offset("Humanoid", "LevelGain");
            const auto points = reflect::Offset("Humanoid", "NbXPPoints");
            const auto most = game::Return<int32_t>(game::GameMode(), "GetMaxLevel");
            if (!marine || !level || !gain || !points || !most)
                return {"They're gone", true};
            const int before = Int(marine, "Level");
            const int after = std::min(before + count, *most);
            if (after <= before)
                return {"Already at the highest level", true};
            const auto needed = game::Return<int32_t>(game::GameMode(), "XpPointsRequiredForLevel",
                [after](game::Params& params) { return params.Set("Level", after); });
            const auto write = [marine](int32_t offset, int32_t value) {
                std::memcpy(reinterpret_cast<uint8_t*>(marine) + offset, &value, sizeof(value));
            };
            write(*level, after);
            write(*gain, Int(marine, "LevelGain") + after - before);
            write(*points, std::max(needed.value_or(0), Int(marine, "NbXPPoints")));
            for (const char* fill : {"FillRandomizedClassPicks", "FillRandomizedPerkPicks"})
                game::Call(marine, fill);
            return {std::format("{} can be promoted in the armory", entry.name)};
        }

        void ClearStates(ue::UObject* marine)
        {
            struct Element
            {
                ue::UObject* asset;
                int32_t turns;
                int32_t hashNext;
                int32_t hashIndex;
            };
            static_assert(sizeof(Element) == 0x18);
            const auto offset = reflect::Offset("Humanoid", "StateAttributes");
            if (!offset)
                return;
            for (const auto& state : ue::LiveElements<Element>(marine, static_cast<size_t>(*offset)))
                if (const auto tag = game::Read<ue::FName>(state.asset, "MarineAttributeDataAssets", "AttributeTag"))
                    game::Call(marine, "RemoveState", [&tag](game::Params& params) { return params.Set("_AttributeTag", *tag); });
        }

        void Recover(ue::UObject* marine)
        {
            const auto id = Int(marine, "HumanoidID");
            const auto withId = [id](game::Params& params) { return params.Set("_MarineID", id); };
            if (const auto asylum = game::Room("Asylum");
                asylum && game::Return<bool>(asylum, "IsMarineTreated", withId).value_or(false))
                game::Call(asylum, "StopTreatment", withId);
            if (const auto trauma = TraumaOf(marine))
            {
                if (Is(trauma, "HasAnyTrauma"))
                    game::Call(trauma, "RemoveTrauma");
                // Read after, since removing a trauma takes its points with it.
                const auto points = game::Return<int32_t>(trauma, "GetTotalTraumaPoints").value_or(0);
                if (points > 0)
                    game::Call(trauma, "DecreaseTraumaPoint", [points](game::Params& params) { return params.Set("_TraumaPoint", points); });
            }
            if (const auto medbay = game::Room("Medbay"); medbay && Is(marine, "IsWounded"))
                game::Call(medbay, "RemoveWoundedMarine", withId);
            game::Call(marine, "ClearWounds");
            game::Call(marine, "ResetLostHealth");
            ClearStates(marine);
        }

        // What's listed for the marine picked. The key is the asset itself.
        struct Lesson
        {
            ue::UObject* asset;
            Kind kind;
            std::string title;
            std::string about;
        };

        std::vector<Lesson> Lessons()
        {
            std::vector<Lesson> lessons;
            const auto is = [](ue::UObject* asset, std::string_view className) {
                const auto type = engine::FindClass(className);
                return type && engine::IsA(asset, type);
            };
            for (const auto asset : game::Assets("MarineAttributeDataAssets"))
            {
                const auto name = engine::Name(asset);
                if (is(asset, "XenoTech_DataAsset") || name.ends_with("_Weyland") || name.ends_with("_Tired") || name.ends_with("_Exhausted") ||
                    name.find("TacticalDroneWeapon") != std::string::npos || name.find("BasicMelee") != std::string::npos)
                    continue;
                auto title = assets::Text(asset, "MarineAttributeDataAssets", "Title");
                if (title.empty())
                    continue;
                if (const auto level = name.rfind("_Level"); level != std::string::npos && title.find("Level") == std::string::npos)
                    title += " " + name.substr(level + 6);
                const auto kind = is(asset, "UpgradeDataAssets") ? Upgrade : is(asset, "WeaponAttribute_DataAsset") ? Weapon : Perk;
                lessons.push_back({asset, kind, std::move(title), assets::Text(asset, "MarineAttributeDataAssets", "Description")});
            }
            for (const auto asset : game::Assets("MarineClassDataAssets"))
                // The other ones, like PDA_Class_Weyland, belong to enemies.
                if (const auto name = engine::Name(asset); name.starts_with("PDA_Class") && !name.starts_with("PDA_Class_"))
                    lessons.push_back({asset, Role, assets::Text(asset, "MarineClassDataAssets", "Name"),
                        assets::Text(asset, "MarineClassDataAssets", "Description")});
            for (const auto asset : game::Assets("Trait_DataAsset"))
                if (const auto title = assets::Text(asset, "Trait_DataAsset", "Title"); !title.empty())
                    lessons.push_back({asset, Trait, title, assets::Text(asset, "Trait_DataAsset", "Description")});
            return lessons;
        }

        std::optional<ue::FName> TagOf(const Lesson& lesson)
        {
            return game::Read<ue::FName>(lesson.asset, "MarineAttributeDataAssets", "AttributeTag");
        }

        bool Has(ue::UObject* marine, const Lesson& lesson)
        {
            const auto in = [&](const char* field) {
                const auto list = game::List<ue::UObject*>(marine, "Humanoid", field);
                return std::ranges::find(list, lesson.asset) != list.end();
            };
            switch (lesson.kind)
            {
            case Perk:
                return in("PerkAttributes");
            case Upgrade:
                return in("UpgradeAssets");
            case Weapon:
                return in("WeaponAttributes");
            case Role:
                return RoleOf(marine) == lesson.asset;
            default:
                return game::Read<ue::UObject*>(marine, "Humanoid", "Trait").value_or(nullptr) == lesson.asset;
            }
        }

        // Game thread. The marines in the order the choice shows them.
        std::vector<uint64_t> order;

        ue::UObject* Student(const Choice* who)
        {
            const auto at = static_cast<size_t>(who->Index());
            return at < order.size() ? MarineOf(order[at]) : nullptr;
        }

        void RefillLessons(Browser* browser, Choice* who)
        {
            std::vector<uint64_t> keys;
            std::vector<std::string> names;
            for (const auto marine : game::Marines())
            {
                keys.push_back(KeyOf(marine));
                names.push_back(NameOf(marine));
            }
            if (keys != order)
            {
                order = keys;
                who->Offer(names.empty() ? std::vector<std::string>{"Nobody"} : names);
            }
            const auto marine = Student(who);
            std::vector<xt::browse::Entry> entries;
            for (const auto& lesson : marine ? Lessons() : std::vector<Lesson>{})
            {
                xt::browse::Entry entry;
                entry.key = reinterpret_cast<uint64_t>(lesson.asset);
                entry.name = lesson.title;
                entry.about = lesson.about;
                entry.category = lesson.kind;
                entry.state = Has(marine, lesson) ? 0 : 1;
                entry.detail = entry.state == 0 ? "Has it" : "";
                entries.push_back(std::move(entry));
            }
            browser->Set(std::move(entries));
        }

        xt::browse::Outcome Teach(ue::UObject* marine, const xt::browse::Entry& entry, bool give)
        {
            if (!marine)
                return {"Pick a marine first", true};
            const auto lessons = Lessons();
            const auto it = std::ranges::find_if(lessons, [&entry](const Lesson& lesson) {
                return reinterpret_cast<uint64_t>(lesson.asset) == entry.key;
            });
            if (it == lessons.end())
                return {"The game let go of it. Try again", true};
            const auto& lesson = *it;
            if (Has(marine, lesson) == give)
                return {give ? "They already have it" : "They don't have it", true};
            const auto with = [&](const char* function, const char* name) {
                return game::Call(marine, function, [&](game::Params& params) { return params.Set<ue::UObject*>(name, lesson.asset); });
            };
            const auto without = [&](const char* function, const char* name) {
                const auto tag = TagOf(lesson);
                return tag && game::Call(marine, function, [&](game::Params& params) { return params.Set(name, *tag); });
            };
            switch (lesson.kind)
            {
            case Perk:
                give ? with("AddPerk", "_Attribute") : without("RemovePerk", "_AttributeTag");
                break;
            case Upgrade:
                give ? with("AddUpgrade", "_Upgrade") : without("RemoveUpgrade", "_UpgradeTag");
                break;
            case Weapon:
                game::Call(marine, "ApplyWeaponAttribute", [&](game::Params& params) {
                    return params.Set<ue::UObject*>("_WeaponAttribute", lesson.asset) && params.Set("_UpdateMesh", true);
                });
                break;
            case Role:
                with("SetClass", "_ClassAsset");
                break;
            case Trait:
                give ? with("SetTrait", "_Trait") : with("RemoveTrait", "_Asset");
                break;
            }
            if (Has(marine, lesson) != give)
                return {"The game didn't take it", true};
            const auto name = NameOf(marine);
            return {give ? std::format("{} has {}", name, lesson.title) : std::format("{} lost {}", name, lesson.title)};
        }

        void AddRoster(catalog::Page& page)
        {
            auto* browser = catalog::Make<Browser>("marines.roster.list", "Roster", "Everyone under your command");
            browser->categories = {{"Marines", "user", "cyan"}};
            browser->columns = {{"Level", "", {}}, {"XP", "", {}}, {"Missions", "", {}}};
            browser->states = {"Ready", "Wounded", "Tired", "Traumatized", "In Care"};
            browser->primary.label = "Promote";
            browser->primary.help = "Choose their perks in the armory";
            browser->primary.confirm = ForGood;
            browser->primary.run = [browser](const xt::browse::Entry& entry, int count) {
                auto said = Promote(entry, count);
                RefillRoster(browser);
                return said;
            };
            browser->secondary.label = "Make Ready";
            browser->secondary.help = "No wounds, trauma or tiredness left";
            browser->secondary.confirm = ForGood;
            browser->secondary.run = [browser](const xt::browse::Entry& entry, int) -> xt::browse::Outcome {
                const auto marine = MarineOf(entry.key);
                if (!marine)
                    return {"They're gone", true};
                Recover(marine);
                RefillRoster(browser);
                return {std::format("{} is ready", entry.name)};
            };
            const auto reroll = [browser](const char* id, const char* label, const char* help, const char* field, const char* fill) {
                auto* row = JobButton(id, label, help, [browser, field, fill] {
                    PostJob([browser, field, fill] {
                        const auto marine = MarineOf(browser->SelectedKey());
                        const auto offset = reflect::Offset("Humanoid", field);
                        if (!marine || !offset)
                            return Alert(L"Pick a marine first");
                        // The game only fills an empty list. Its memory stays the engine's.
                        constexpr int32_t None = 0;
                        std::memcpy(reinterpret_cast<uint8_t*>(marine) + *offset + offsetof(ue::TArray<void*>, Num), &None, sizeof(None));
                        game::Call(marine, fill);
                        if (game::List<ue::UObject*>(marine, "Humanoid", field).empty())
                            return Alert(L"They have nothing to choose right now");
                        Tell(L"New choices for their next promotion");
                    });
                });
                row->confirm = ForGood;
                Lock(*row, nullptr, &game::OnOtago);
                return row;
            };
            browser->more = [rows = std::vector<Feature*>{
                                 reroll("marines.roster.perks", "Reroll Perks", "New perks to choose from", "RandomizedCommonPerkPicks",
                                     "FillRandomizedPerkPicks"),
                                 reroll("marines.roster.classes", "Reroll Classes", "New classes to choose from", "RandomizedClassPicks",
                                     "FillRandomizedClassPicks")}](const xt::browse::Entry&) { return rows; };
            auto* everyone = JobButton("marines.roster.everyone", "Make Everyone Ready", "No wounds, trauma or tiredness left", [browser] {
                PostJob([browser] {
                    const auto marines = game::Marines();
                    if (marines.empty())
                        return Alert(L"There's nobody here");
                    for (const auto marine : marines)
                        Recover(marine);
                    RefillRoster(browser);
                    Tell(std::format(L"{} marines are ready", marines.size()));
                });
            });
            everyone->confirm = ForGood;
            Lock(*everyone, nullptr, &game::OnOtago);
            browser->extras = {everyone};
            browser->wait = NeedsGame();
            catalog::AddBrowser(page, "Roster", browser);
            for (auto* row : {browser->run, browser->runSecond})
                row->block = Also(row->block, []() -> std::string { return game::OnOtago() ? "" : "Only on the Otago"; });
            ticker::WhileMenuOpen([browser, pace = Pace(1000)]() mutable {
                if (browser->Listed() && game::HasSave() && pace.Due())
                    RefillRoster(browser);
            });
        }

        void AddTraining(catalog::Page& page)
        {
            auto* browser = catalog::Make<Browser>("marines.training.list", "Training", "Everything a marine can have");
            browser->categories = {{"Perks", "medal", "amber"}, {"Gear", "backpack", "cyan"}, {"Weapons", "rifle", "rose"},
                {"Classes", "rank", "blue"}, {"Traits", "user", "purple"}};
            browser->states = {"Has", "Missing"};
            auto* who = catalog::Make<Choice>("marines.training.marine", "Marine", "Who it's for", std::vector<std::string>{"Nobody"});
            who->saved = false;
            browser->picks = {who};
            browser->primary.label = "Give";
            browser->primary.help = "Free, whatever their level";
            browser->primary.confirm = ForGood;
            browser->primary.run = [browser, who](const xt::browse::Entry& entry, int) {
                auto said = Teach(Student(who), entry, true);
                RefillLessons(browser, who);
                return said;
            };
            browser->secondary.label = "Take Away";
            browser->secondary.help = "They lose it";
            browser->secondary.confirm = ForGood;
            browser->secondary.run = [browser, who](const xt::browse::Entry& entry, int) {
                auto said = Teach(Student(who), entry, false);
                RefillLessons(browser, who);
                return said;
            };
            browser->wait = NeedsGame();
            catalog::AddBrowser(page, "Training", browser);
            browser->runSecond->block = Also(browser->runSecond->block, [browser]() -> std::string {
                const auto entry = browser->SelectedEntry();
                return entry && (entry->category == Weapon || entry->category == Role) ? "Give them another one" : "";
            });
            ticker::WhileMenuOpen([browser, who, last = -1, pace = Pace(1000)]() mutable {
                if (!browser->Listed() || !game::HasSave() || (!pace.Due() && last == who->Index()))
                    return;
                last = who->Index();
                RefillLessons(browser, who);
            });
        }
    }

    void AddMarines()
    {
        auto& page = catalog::AddPage("Marines", "user");
        AddRoster(page);
        AddTraining(page);
    }
}
