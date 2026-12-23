#include "pages/pages.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include "game/markers.h"
#include "pages/common.h"
#include "xt/core/log.h"

namespace tadm::pages
{
    namespace
    {
        // The browser's categories. The kinds come first, in their own order.
        constexpr int SpotCategory = static_cast<int>(markers::Kinds);

        // Game thread. Only good in the level it was marked in.
        struct Spot
        {
            engine::Weak world;
            ue::FVector at;
            int number;
        };
        std::vector<Spot> spots;

        std::optional<ue::FVector> Leader()
        {
            const auto marines = game::Marines();
            return marines.empty() ? std::nullopt : game::Where(marines.front());
        }

        // The nearest place a marine can walk on. Anywhere else drops them through the level.
        std::optional<ue::FVector> Ground(ue::UObject* marine, const ue::FVector& at)
        {
            std::optional<ue::FVector> found;
            game::Call(
                marine, "ProjectPointToNavigationForPawn",
                [&](game::Params& params) {
                    return params.Set("Point", at) && params.Set("QueryExtent", ue::FVector{400, 400, 300});
                },
                [&](game::Params& params) {
                    if (params.Get<bool>("ReturnValue").value_or(false))
                        found = params.Get<ue::FVector>("ProjectedLocation");
                });
            return found;
        }

        // Somewhere close they can walk to from there, so the squad doesn't land on one spot.
        std::optional<ue::FVector> Beside(ue::UObject* marine, const ue::FVector& ground)
        {
            constexpr float Spread = 250;
            std::optional<ue::FVector> found;
            game::Call(
                marine, "GetRandomReachablePointInRadiusForPawn",
                [&](game::Params& params) { return params.Set("Origin", ground) && params.Set("Radius", Spread); },
                [&](game::Params& params) {
                    if (params.Get<bool>("ReturnValue").value_or(false))
                        found = params.Get<ue::FVector>("RandomLocation");
                });
            return found;
        }

        bool Move(ue::UObject* marine, ue::FVector to)
        {
            const auto capsule = game::Read<ue::UObject*>(marine, "Character", "CapsuleComponent").value_or(nullptr);
            const auto half = game::Read<float>(capsule, "CapsuleComponent", "CapsuleHalfHeight");
            const auto facing = game::Return<ue::FRotator>(marine, "K2_GetActorRotation");
            if (!half || !facing)
                return false;
            to.Z += *half + 5;
            return game::Return<bool>(marine, "K2_TeleportTo", [&](game::Params& params) {
                return params.Set("DestLocation", to) && params.Set("DestRotation", *facing);
            }).value_or(false);
        }

        bool MoveSquad(const ue::FVector& to)
        {
            const auto marines = game::Marines();
            const auto ground = marines.empty() ? std::nullopt : Ground(marines.front(), to);
            if (!ground)
                return false;
            // Each picked spot is random, so ask again while it's on top of someone.
            constexpr int Tries = 12;
            constexpr float Apart = 90;
            std::vector<ue::FVector> taken;
            int moved = 0;
            for (const auto marine : marines)
            {
                auto spot = *ground;
                for (int i = 0; i < Tries && std::ranges::any_of(taken, [&spot](const ue::FVector& other) {
                         return std::hypot(other.X - spot.X, other.Y - spot.Y) < Apart;
                     }); ++i)
                    spot = Beside(marine, *ground).value_or(spot);
                taken.push_back(spot);
                moved += Move(marine, spot) || Move(marine, *ground);
            }
            if (!moved)
                return false;
            game::Call(game::Pawn(), "SetActorToFocus", [&marines](game::Params& params) {
                return params.Set("ActorToFocus", marines.front()) && params.Set("SetFirstLocation", true);
            });
            return true;
        }

        xt::browse::Outcome Go(const xt::browse::Entry& entry)
        {
            if (game::Return<bool>(game::Controller(), "IsInCinematicMode").value_or(false))
                return {"Wait until the scene is over", true};
            if (entry.category == SpotCategory)
            {
                const auto spot = std::ranges::find(spots, static_cast<int>(entry.key), &Spot::number);
                if (spot == spots.end() || spot->world.Get() != engine::World())
                    return {"That spot is gone", true};
                return MoveSquad(spot->at) ? xt::browse::Outcome{} : xt::browse::Outcome{"No safe ground there", true};
            }
            const auto places = markers::Places();
            const auto place = std::ranges::find(places, entry.key, &markers::Place::key);
            if (place == places.end())
                return {"It's gone", true};
            if (!MoveSquad(place->at))
            {
                log::Info("couldn't land at {}, {:.0f} m away", place->label, place->metres);
                return {"No safe ground there", true};
            }
            log::Info("teleported to {}", place->label);
            return {};
        }

        void Refill(Browser* browser)
        {
            std::vector<xt::browse::Entry> entries;
            for (const auto& place : markers::Places())
            {
                xt::browse::Entry entry;
                entry.key = place.key;
                entry.name = place.label;
                entry.category = static_cast<int>(place.kind);
                entry.values[0] = place.metres;
                entries.push_back(std::move(entry));
            }
            const auto me = Leader();
            for (const auto& spot : spots)
                if (me && spot.world.Get() == engine::World())
                {
                    xt::browse::Entry entry;
                    entry.key = static_cast<uint64_t>(spot.number);
                    entry.name = std::format("Spot {}", spot.number);
                    entry.category = SpotCategory;
                    entry.values[0] = std::hypot(spot.at.X - me->X, spot.at.Y - me->Y, spot.at.Z - me->Z) / 100;
                    entries.push_back(std::move(entry));
                }
            browser->Set(std::move(entries));
        }
    }

    void AddTravel()
    {
        auto& page = catalog::AddPage("Travel", "map-pin");
        auto* browser = catalog::Make<Browser>("travel.places.list", "Teleport", "Everything worth going to");
        browser->categories = {{"Enemies", "skull", "rose"}, {"Eggs and Nests", "hive", "amber"}, {"Spawn Points", "wind", "purple"},
            {"Survivors", "user", "emerald"}, {"Objectives", "flag", "blue"}, {"Supplies", "package", "cyan"},
            {"Materials and Samples", "flask", "amber"}, {"Terminals", "monitor", "teal"}, {"Lifts and Exits", "log-out", "blue"},
            {"My Spots", "map-pin", "teal"}};
        browser->columns = {{"Distance", "", [](float metres) { return Distance(metres); }}};
        browser->primary.label = "Teleport";
        browser->primary.help = "The whole squad lands beside it";
        browser->primary.run = [browser](const xt::browse::Entry& entry, int) {
            const auto said = Go(entry);
            Refill(browser);
            return said;
        };
        browser->secondary.label = "Forget Spot";
        browser->secondary.help = "Takes it off the list";
        browser->secondary.run = [browser](const xt::browse::Entry& entry, int) -> xt::browse::Outcome {
            std::erase_if(spots, [&entry](const Spot& spot) { return static_cast<uint64_t>(spot.number) == entry.key; });
            Refill(browser);
            return {"Forgotten"};
        };
        auto* mark = JobButton("travel.places.mark", "Mark Spot", "Adds where the squad is to the list", [browser] {
            PostJob([browser] {
                const auto at = Leader();
                if (!at)
                    return Alert(L"The squad isn't here right now");
                static int number = 0;
                spots.push_back({engine::MakeWeak(engine::World()), *at, ++number});
                Refill(browser);
                Tell(std::format(L"Marked spot {}", number));
            });
        });
        Lock(*mark, nullptr, &game::InMission);
        browser->extras = {mark};
        browser->wait = NeedsGame(nullptr, &game::InMission);
        catalog::AddBrowser(page, "Teleport", browser);
        browser->runSecond->block = Also(browser->runSecond->block, [browser]() -> std::string {
            const auto entry = browser->SelectedEntry();
            return entry && entry->category != SpotCategory ? "Not one of your spots" : "";
        });
        // Nearest first, until the player picks another order.
        browser->sort->Pick(2);
        ticker::WhileMenuOpen([browser, pace = Pace(500)]() mutable {
            if (browser->Listed() && game::InMission() && pace.Due())
                Refill(browser);
        });
    }
}
