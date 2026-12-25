#include "pages/common.h"
#include "pages/pages.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>

#include "game/assets.h"

namespace tadm::pages
{
    namespace
    {
        constexpr const char* CameraClass = "BP_Camera_ReversedFOW_C";
        // What our saves are called after the campaign's own prefix.
        constexpr std::string_view Ours = "ThatMod_";

        // Asf.MetaDataSaveStruct.
        struct SaveInfo
        {
            ue::FString name;
            uint8_t kind;
            int32_t day;
            // 100 ns steps since year 1, on the player's clock.
            int64_t date;
            int32_t progress;
            ue::FString map;
            ue::FString point;
        };
        static_assert(sizeof(SaveInfo) == 0x48 && offsetof(SaveInfo, map) == 0x28);

        // Asf.CampaignSaveSlot, one per campaign.
        struct Slot
        {
            ue::TArray<SaveInfo> saves;
            uint8_t campaign[0x10];
        };
        static_assert(sizeof(Slot) == 0x20);

        ue::UObject* Saves()
        {
            const auto all = game::Assets("LevelSaveGameInstanceSubsystem");
            return all.empty() ? nullptr : all.front();
        }

        // The saves of the campaign being played, the game's own too.
        std::vector<SaveInfo> SavesHere()
        {
            constexpr const char* Class = "LevelSaveGameInstanceSubsystem";
            const auto saves = Saves();
            const auto slot = game::Return<int32_t>(saves, "GetCampaignSlotSelected");
            const auto slots = game::List<Slot>(saves, Class, "CampaignSlots");
            if (!slot || *slot < 0 || static_cast<size_t>(*slot) >= slots.size())
                return {};
            const auto& list = slots[static_cast<size_t>(*slot)].saves;
            return list.Data && list.Num > 0 ? std::vector<SaveInfo>(list.Data, list.Data + list.Num) : std::vector<SaveInfo>{};
        }

        // Our save's number, or 0 for one of the game's.
        int NumberOf(const std::string& name)
        {
            const auto at = name.find(Ours);
            int number = 0;
            if (at != std::string::npos)
                std::from_chars(name.data() + at + Ours.size(), name.data() + name.size(), number);
            return number;
        }

        uint64_t KeyOf(const std::string& name)
        {
            return std::hash<std::string>{}(name) | 1;
        }

        std::string DateText(int64_t ticks)
        {
            using namespace std::chrono;
            constexpr int64_t TicksPerSecond = 10'000'000;
            const local_seconds at = local_days(year{1} / January / 1) + seconds(ticks / TicksPerSecond);
            return std::format("{:%d %b %Y, %H:%M}", at);
        }

        // The same clock the saves use.
        int64_t Now()
        {
            SYSTEMTIME local;
            FILETIME file;
            GetLocalTime(&local);
            SystemTimeToFileTime(&local, &file);
            constexpr int64_t From1601 = 504'911'232'000'000'000;
            return From1601 + static_cast<int64_t>(static_cast<uint64_t>(file.dwHighDateTime) << 32 | file.dwLowDateTime);
        }

        void Refill(Browser* browser)
        {
            std::vector<xt::browse::Entry> entries;
            const int64_t now = Now();
            for (const auto& save : SavesHere())
            {
                const auto name = game::Utf8(save.name);
                const int number = NumberOf(name);
                xt::browse::Entry entry;
                entry.key = KeyOf(name);
                auto place = assets::Words(game::Utf8(save.map));
                entry.name = number ? std::format("{} {}", place, number) : place;
                entry.detail = DateText(save.date);
                entry.about = game::Utf8(save.point);
                entry.category = number ? 0 : 1;
                constexpr double PerHour = 36'000'000'000.0;
                entry.values = {static_cast<float>(save.day), static_cast<float>(std::max<int64_t>(now - save.date, 0) / PerHour)};
                entries.push_back(std::move(entry));
            }
            browser->Set(std::move(entries));
        }

        // Runs `use` with the save's name when it's still there.
        template <class Use>
        bool With(uint64_t key, Use use)
        {
            for (const auto& save : SavesHere())
                if (KeyOf(game::Utf8(save.name)) == key)
                    return use(save.name);
            return false;
        }

        void SaveNow(Browser* browser)
        {
            const auto refused = game::Return<ue::FString>(game::GameMode(), "CanSave");
            if (!refused || refused->Num > 1)
                return Alert(L"The game won't save right now");
            int last = 0;
            for (const auto& save : SavesHere())
                last = std::max(last, NumberOf(game::Utf8(save.name)));
            // The game adds the campaign's prefix itself. The other kinds push out its own autosaves.
            constexpr uint8_t Manual = 0;
            const auto name = std::format(L"ThatMod_{}", last + 1);
            const auto size = static_cast<int32_t>(name.size() + 1);
            if (!game::Call(game::GameMode(), "Save", [&](game::Params& params) {
                    return params.Set("_SaveName", ue::FString{name.c_str(), size, size}) && params.Set("_SaveGameType", Manual) &&
                           params.Set("_bForce", false);
                }))
                return Alert(L"Not in this game version. Check for an update");
            Refill(browser);
            Tell(L"Saved");
        }

        void AddSaves(catalog::Page& page)
        {
            auto* browser = catalog::Make<Browser>("tools.saves.list", "Saves", "Save anywhere, as often as you like");
            browser->categories = {{"Mine", "save", "emerald"}, {"The Game's", "clock", "blue"}};
            browser->columns = {{"Day", "", {}}, {"Age", "", [](float hours) {
                return hours < 0.02f ? std::string("Just now") : hours < 1 ? std::format("{:.0f} min", hours * 60)
                     : hours < 48 ? std::format("{:.0f} h", hours) : std::format("{:.0f} days", hours / 24);
            }}};
            browser->primary.label = "Load";
            browser->primary.help = "Works from a mission or the Otago";
            browser->primary.confirm = "Anything since your last save is lost.";
            browser->primary.run = [](const xt::browse::Entry& entry, int) -> xt::browse::Outcome {
                const bool sent = With(entry.key, [](const ue::FString& name) {
                    return game::Call(game::GameMode(), "LoadAndOpenLevel", [&name](game::Params& params) { return params.Set("_SaveName", name); });
                });
                return sent ? xt::browse::Outcome{"Loading"} : xt::browse::Outcome{"That save is gone", true};
            };
            browser->secondary.label = "Delete";
            browser->secondary.help = "Only the ones you made here";
            browser->secondary.confirm = "The save is gone for good.";
            browser->secondary.run = [browser](const xt::browse::Entry& entry, int) -> xt::browse::Outcome {
                if (entry.category != 0)
                    return {"The game looks after its own", true};
                const bool sent = With(entry.key, [](const ue::FString& name) {
                    return game::Call(Saves(), "RemoveSaveGame", [&name](game::Params& params) { return params.Set("_SaveName", name); });
                });
                Refill(browser);
                return sent ? xt::browse::Outcome{"Deleted"} : xt::browse::Outcome{"That save is gone", true};
            };
            auto* save = JobButton("tools.saves.now", "Save Now", "A new one each time, even mid-mission",
                [browser] { PostJob([browser] { SaveNow(browser); }); });
            Lock(*save);
            browser->extras = {save};
            browser->wait = NeedsGame();
            catalog::AddBrowser(page, "Saves", browser);
            browser->runSecond->danger = true;
            // Newest first, until the player picks another order.
            browser->sort->Pick(4);
            browser->runSecond->block = Also(browser->runSecond->block, [browser]() -> std::string {
                const auto entry = browser->SelectedEntry();
                return entry && entry->category != 0 ? "The game looks after its own" : "";
            });
            ticker::WhileMenuOpen([browser, pace = Pace(1000)]() mutable {
                if (browser->Listed() && game::HasSave() && pace.Due())
                    Refill(browser);
            });
        }

        // The squad's camera. The one on the Otago isn't the player's to move.
        ue::UObject* Camera()
        {
            const auto pawn = game::InMission() ? game::Pawn() : nullptr;
            const auto type = engine::FindClass(CameraClass);
            return pawn && type && engine::IsA(pawn, type) ? pawn : nullptr;
        }

        Slider* Zoom()
        {
            auto* row = catalog::Make<Slider>("tools.camera.zoom", "Zoom Out Limit", "How far the camera can pull back", 100.0f, 500.0f, 10.0f,
                100.0f, "%");
            Lock(*row, nullptr, &game::InMission);
            constexpr std::array Limits{"Zoom_Indoor_Min", "Zoom_Indoor_Max", "Zoom_Outdoor_Min", "Zoom_Outdoor_Max"};
            struct State
            {
                engine::Weak camera;
                std::array<float, 4> own{};
                float held = 0;
            };
            const auto state = std::make_shared<State>();
            row->tick = [row, state, Limits] {
                const auto camera = Camera();
                if (!camera)
                    return;
                if (state->camera.Get() != camera)
                {
                    for (size_t i = 0; i < Limits.size(); ++i)
                        state->own[i] = game::Read<float>(camera, CameraClass, Limits[i]).value_or(0);
                    if (state->own[1] <= 0)
                        return;
                    state->camera = engine::MakeWeak(camera);
                    state->held = 0;
                }
                const float scale = row->Value() / 100;
                if (state->held == scale && game::Read<float>(camera, CameraClass, Limits[1]) == state->own[1] * scale)
                    return;
                state->held = scale;
                game::Call(camera, "OverrideZoomValues", [&](game::Params& params) {
                    return params.Set("_bResetToDefault", false) && params.Set(Limits[0], state->own[0]) &&
                           params.Set(Limits[1], state->own[1] * scale) && params.Set(Limits[2], state->own[2]) &&
                           params.Set(Limits[3], state->own[3] * scale);
                });
            };
            row->restore = [state] {
                if (const auto camera = state->camera.Get())
                    game::Call(camera, "OverrideZoomValues", [](game::Params& params) { return params.Set("_bResetToDefault", true); });
                state->camera = {};
            };
            return row;
        }

        Slider* FieldOfView()
        {
            auto* row = catalog::Make<Slider>("tools.camera.fov", "Field of View", "The game uses 90", 40.0f, 130.0f, 5.0f, 90.0f, "\xC2\xB0");
            Lock(*row, nullptr, &game::InMission);
            row->tick = [row] {
                const auto lens = game::Part(Camera(), "Camera");
                const auto offset = reflect::Offset("CameraComponent", "FieldOfView");
                if (lens && offset)
                    track::Write<float>(row, lens, *offset, row->Value());
            };
            return row;
        }

        Toggle* HideHud()
        {
            auto* row = catalog::Make<Toggle>("tools.camera.hud", "Hide HUD", "Nothing on screen but the game");
            Lock(*row, nullptr, &game::InMission);
            const auto show = [](bool on) {
                game::Call(game::Controller(), "SetVisibilityMainGUI", [on](game::Params& params) { return params.Set("_bIsVisible", on); });
                // The hints on the right aren't part of the rest.
                for (const auto widget : game::Assets("WBP_InGame_DynamicTuto_Pannel_C"))
                    game::Call(widget, "SetRenderOpacity", [on](game::Params& params) { return params.Set("InOpacity", on ? 1.0f : 0.0f); });
            };
            row->tick = [show, pace = Pace(500)]() mutable {
                if (game::InMission() && pace.Due())
                    show(false);
            };
            row->restore = [show] {
                if (game::InMission())
                    show(true);
            };
            return row;
        }
    }

    void AddTools()
    {
        auto& page = catalog::AddPage("Tools", "wrench");
        AddSaves(page);
        auto& tab = catalog::AddTab(page, "Camera");
        catalog::Add(tab, "Camera", {Zoom(), FieldOfView(), HideHud()}).Look("camera", "cyan");
    }
}
