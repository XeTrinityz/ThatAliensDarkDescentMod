#include "game/markers.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <mutex>
#include <numbers>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <windows.h>

#include <imgui.h>

#include "xt/unreal/engine.h"
#include "xt/unreal/reflect.h"
#include "game/assets.h"
#include "game/game.h"
#include "xt/core/log.h"
#include "xt/features/feature.h"
#include "xt/ui/markers.h"

namespace tadm::markers
{
    namespace
    {
        constexpr const char* Name = "world";
        // The game has hundreds of thousands of objects, so each tick looks through this many.
        constexpr int32_t SearchStep = 4096;
        constexpr ULONGLONG SearchRest = 2000;
        constexpr ULONGLONG DrawStep = 30;
        // A list on screen is waiting for these, so they're looked for faster.
        constexpr int32_t AskedStep = 16384;
        constexpr ULONGLONG AskedFor = 3000;

        struct Type
        {
            const char* className;
            ImU32 colour;
            const char* glyph;
        };
        constexpr std::array<Type, Kinds> Types{{
            {"Alien", IM_COL32(255, 92, 122, 255), "skull"},
            {"Egg", IM_COL32(255, 160, 90, 255), "hive"},
            {"SpawnPoint", IM_COL32(200, 120, 255, 255), "wind"},
            {"HumanoidCivilian", IM_COL32(110, 231, 150, 255), "user"},
            {"SubObjectiveComponent", IM_COL32(255, 255, 255, 255), "flag"},
            {"InteractiveComponent_Search", IM_COL32(93, 217, 255, 255), "package"},
            // Found through the supplies' class, which says what's inside.
            {nullptr, IM_COL32(255, 196, 84, 255), "flask"},
            {"Terminal", IM_COL32(84, 230, 210, 255), "monitor"},
            {"BP_InteractiveComponent_SubLevelTransition_C", IM_COL32(120, 160, 255, 255), "log-out"},
        }};
        // More classes for kinds the game has no shared one for.
        constexpr std::array<std::pair<const char*, Kind>, 4> Extra{{
            {"HumanoidMarine", Kind::Enemy},
            {"Nest", Kind::Egg},
            {"Lift", Kind::Exit},
            {"EscapeZone", Kind::Exit},
        }};

        struct Point
        {
            engine::Weak actor;
            Kind kind;
            ue::FVector at;
            std::string label;
        };

        struct View
        {
            ue::FVector location;
            ue::FRotator rotation;
            float fov = 90;
        };

        std::array<Rows, Kinds> rows{};

        // Game thread. What the last whole search found, and what the one going on has so far.
        std::vector<Point> points;
        std::vector<Point> next;
        std::unordered_map<const void*, int> kindOf;
        int32_t searchAt = 0;
        ULONGLONG searchAgain = 0;
        engine::Weak searchedWorld;
        ULONGLONG drawnAt = 0;
        ULONGLONG askedUntil = 0;

        std::mutex lock;
        engine::Weak camera;
        int32_t povLocation = -1;
        int32_t povRotation = -1;
        int32_t povFov = -1;
        bool shown = false;

        bool Asked()
        {
            return GetTickCount64() < askedUntil;
        }

        float Metres(const ue::FVector& a, const ue::FVector& b)
        {
            const double x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
            return static_cast<float>(std::sqrt(x * x + y * y + z * z) / 100);
        }

        std::optional<ue::FVector> SquadAt()
        {
            const auto marines = game::Marines();
            return marines.empty() ? std::nullopt : game::Where(marines.front());
        }

        const Rows& RowsOf(Kind kind)
        {
            return rows[static_cast<size_t>(kind)];
        }

        // Enumerators of the game's EnumAiState.
        enum Mind : uint8_t
        {
            Stasis = 13,
            Dead = 15,
            OwnStasis = 16,
        };

        uint8_t MindOf(ue::UObject* enemy)
        {
            const auto alien = engine::FindClass("Alien");
            if (alien && engine::IsA(enemy, alien))
                return game::Return<uint8_t>(enemy, "GetAiState").value_or(Dead);
            return game::Return<bool>(enemy, "IsDead").value_or(true) ? Dead : 0;
        }

        bool Sleeps(ue::UObject* enemy)
        {
            const auto mind = MindOf(enemy);
            return mind == Stasis || mind == OwnStasis;
        }

        float HealthOf(ue::UObject* enemy)
        {
            const auto stats = game::Part(enemy, "StatComponent");
            const auto now = reflect::NestedOffset("StatComponent", {"Life", "CurrentValue"});
            const auto most = reflect::NestedOffset("StatComponent", {"Life", "MaxValue"});
            if (!stats || !now || !most)
                return -1;
            const float all = ue::Read<float>(stats, static_cast<size_t>(*most));
            return all > 0 ? std::clamp(ue::Read<float>(stats, static_cast<size_t>(*now)) / all, 0.0f, 1.0f) : -1;
        }

        std::string ClassName(const ue::UObject* object)
        {
            return engine::Name(reinterpret_cast<const ue::UObject*>(ue::ClassOf(object)));
        }

        bool Hidden(ue::UObject* actor)
        {
            return !actor || game::Flag(actor, "bHidden").value_or(false);
        }

        std::string ItemName(ue::FName tag)
        {
            const auto name = engine::Name(tag);
            if (name == "Supplies.AmmoClip")
                return "Ammo";
            if (name == "Supplies.MedicalSupplies")
                return "Medkit";
            if (name == "Supplies.SentryGun")
                return "Sentry Gun";
            if (name == "Resource.XenoSample")
                return "Sample";
            if (name == "Resource.Material")
                return "Materials";
            const auto dot = name.rfind('.');
            return assets::Words(dot == std::string::npos ? name : name.substr(dot + 1));
        }

        // What a crate or a corpse holds, or nothing once it's been searched.
        std::optional<std::pair<Kind, std::string>> Contents(ue::UObject* part)
        {
            struct Item
            {
                ue::FName tag;
                int32_t count;
                int32_t hashNext;
                int32_t hashIndex;
            };
            static_assert(sizeof(Item) == 0x14);
            constexpr const char* Class = "InteractiveComponent_Search";
            const auto offset = reflect::Offset(Class, "DeterminedItems");
            if (!offset || game::Read<bool>(part, Class, "HasSearch").value_or(true))
                return std::nullopt;
            std::string label;
            auto kind = Kind::Loot;
            for (const auto& item : ue::LiveElements<Item>(part, static_cast<size_t>(*offset)))
            {
                if (item.count <= 0)
                    continue;
                if (engine::Name(item.tag).starts_with("Supplies."))
                    kind = Kind::Supplies;
                const auto what = ItemName(item.tag);
                label += (label.empty() ? "" : ", ") +
                    (item.count > 1 ? std::format("{} {}{}", item.count, what, what.ends_with('s') || what == "Ammo" ? "" : "s") : what);
            }
            const auto random = game::Read<ue::TArray<uint8_t>>(part, Class, "RandomItems");
            const auto special = game::Read<ue::TArray<uint8_t>>(part, Class, "SpecialItems");
            if (label.empty() && random && random->Num > 0)
                return std::pair{Kind::Supplies, std::string("Mixed Supplies")};
            if (label.empty() && special && special->Num > 0)
                return std::pair{Kind::Loot, std::string("Rare Find")};
            return label.empty() ? std::nullopt : std::optional(std::pair{kind, label});
        }

        bool Active(ue::UObject* goal)
        {
            constexpr uint8_t Activated = 1;
            return game::Read<uint8_t>(goal, "SubObjectiveComponent", "SubObjectiveStatus").value_or(0) == Activated;
        }

        bool Taken(ue::UObject* civilian)
        {
            return Hidden(civilian) || game::Return<bool>(civilian, "IsDead").value_or(true);
        }

        // Loot and ways out are found by one of their parts, and their marker stands where the actor does.
        ue::UObject* ActorOf(ue::UObject* object)
        {
            const auto part = engine::FindClass("ActorComponent");
            return part && engine::IsA(object, part) ? ue::OuterOf(object) : object;
        }

        // Which kind an object is and what to call it, or nothing when it isn't worth a marker now.
        std::optional<std::pair<Kind, std::string>> Judge(int type, ue::UObject* object)
        {
            // Cutscene sets are made of the same actors.
            if (engine::FullName(object).find("/Cinematics/") != std::string::npos)
                return std::nullopt;
            switch (static_cast<Kind>(type))
            {
            case Kind::Enemy:
            {
                const auto enemies = game::Enemies();
                if (std::ranges::find(enemies, object) == enemies.end())
                    return std::nullopt;
                return std::pair{Kind::Enemy, assets::Words(ClassName(object))};
            }
            case Kind::Egg:
            {
                const auto nest = engine::FindClass("Nest");
                return std::pair{Kind::Egg, std::string(nest && engine::IsA(object, nest) ? "Nest" : "Egg")};
            }
            case Kind::Vent:
                return std::pair{Kind::Vent, std::string("Spawn Point")};
            case Kind::Survivor:
            {
                if (Taken(object))
                    return std::nullopt;
                const auto role = assets::Text(game::Read<ue::UObject*>(object, "Humanoid", "DataAsset").value_or(nullptr), "MarineClassDataAssets", "Name");
                return std::pair{Kind::Survivor, role.empty() ? std::string("Survivor") : role};
            }
            case Kind::Objective:
            {
                if (!Active(object))
                    return std::nullopt;
                const auto text = assets::Text(object, "SubObjectiveComponent", "SubObjectiveText");
                return std::pair{Kind::Objective, text.empty() ? std::string("Objective") : text};
            }
            case Kind::Supplies:
                return Contents(object);
            case Kind::Terminal:
                return std::pair{Kind::Terminal, std::string("Terminal")};
            case Kind::Exit:
            {
                const auto name = ClassName(ActorOf(object));
                const bool lift = name.find("Lift") != std::string::npos || name.find("Elevator") != std::string::npos;
                return std::pair{Kind::Exit, std::string(lift ? "Lift" : "Way Out")};
            }
            default:
                return std::nullopt;
            }
        }

        std::optional<ue::FVector> PlaceOf(Kind kind, ue::UObject* object)
        {
            if (kind != Kind::Objective)
                return game::Where(ActorOf(object));
            const auto at = game::Return<ue::FTransform>(object, "GetSubObjectiveLocation");
            // One with nowhere to go says the middle of the world.
            return at && (at->Translation.X != 0 || at->Translation.Y != 0) ? std::optional(at->Translation) : std::nullopt;
        }

        // Taken, dead or done since the last search.
        bool Gone(const Point& point, ue::UObject* object)
        {
            switch (point.kind)
            {
            case Kind::Enemy:
                return MindOf(object) == Dead;
            case Kind::Survivor:
                return Taken(object);
            case Kind::Objective:
                return !Active(object);
            case Kind::Loot:
            case Kind::Supplies:
                return game::Read<bool>(object, "InteractiveComponent_Search", "HasSearch").value_or(true);
            default:
                return false;
            }
        }

        void Search()
        {
            const auto world = engine::World();
            if (searchedWorld.Get() != world)
            {
                searchedWorld = engine::MakeWeak(world);
                points.clear();
                next.clear();
                searchAt = 0;
                searchAgain = 0;
            }
            if (searchAt == 0)
            {
                if (GetTickCount64() < searchAgain)
                    return;
                // A class can be unloaded and its memory used by another, so this only lasts one search.
                kindOf.clear();
            }
            std::array<const ue::UObject*, Kinds> classes{};
            for (size_t i = 0; i < Kinds; ++i)
                classes[i] = Types[i].className ? engine::FindClass(Types[i].className) : nullptr;

            const int32_t count = engine::ObjectCount();
            const int32_t end = std::min(count, searchAt + (Asked() ? AskedStep : SearchStep));
            for (; searchAt < end; ++searchAt)
            {
                const auto object = engine::ObjectAt(searchAt);
                if (!object)
                    continue;
                const auto [it, added] = kindOf.try_emplace(ue::ClassOf(object), -1);
                if (added)
                {
                    for (size_t i = 0; i < Kinds; ++i)
                        if (classes[i] && engine::IsA(object, classes[i]))
                            it->second = static_cast<int>(i);
                    for (const auto& [name, kind] : Extra)
                        if (const auto type = engine::FindClass(name); type && engine::IsA(object, type))
                            it->second = static_cast<int>(kind);
                }
                if (it->second < 0 || engine::IsTemplate(object))
                    continue;
                auto found = Judge(it->second, object);
                if (!found || !(Asked() || RowsOf(found->first).shown->On()))
                    continue;
                Point point{engine::MakeWeak(object), found->first, {}, std::move(found->second)};
                const auto at = PlaceOf(point.kind, object);
                if (!at)
                    continue;
                point.at = *at;
                // A lift is a stack of actors, one for each level it goes to.
                constexpr double Same = 600;
                if (point.kind == Kind::Exit && std::ranges::any_of(next, [at](const Point& other) {
                        return other.kind == Kind::Exit && std::hypot(other.at.X - at->X, other.at.Y - at->Y, other.at.Z - at->Z) < Same;
                    }))
                    continue;
                next.push_back(std::move(point));
            }
            if (searchAt < count)
                return;

            static size_t logged = 0;
            if (next.size() != logged)
                log::Info("markers found {}", logged = next.size());
            points = std::exchange(next, {});
            searchAt = 0;
            searchAgain = GetTickCount64() + SearchRest;
        }

        void Hide()
        {
            if (!shown)
                return;
            xt::markers::Set(Name, {});
            std::scoped_lock guard(lock);
            shown = false;
            camera = {};
        }

        // Render thread. The camera is read as each frame is drawn, since one from the last tick makes the markers shake.
        bool OnScreen(const float* position, float& x, float& y)
        {
            static int readAt = -1;
            static std::optional<View> view;
            if (const int frame = ImGui::GetFrameCount(); frame != readAt)
            {
                readAt = frame;
                view.reset();
                std::scoped_lock guard(lock);
                if (const auto manager = shown ? camera.Get() : nullptr)
                    view = View{ue::Read<ue::FVector>(manager, static_cast<size_t>(povLocation)),
                        ue::Read<ue::FRotator>(manager, static_cast<size_t>(povRotation)),
                        ue::Read<float>(manager, static_cast<size_t>(povFov))};
            }
            const ImVec2 screen = ImGui::GetIO().DisplaySize;
            if (!view || screen.x < 1 || screen.y < 1)
                return false;

            constexpr double Radians = std::numbers::pi / 180.0;
            const double cp = std::cos(view->rotation.Pitch * Radians), sp = std::sin(view->rotation.Pitch * Radians);
            const double cy = std::cos(view->rotation.Yaw * Radians), sy = std::sin(view->rotation.Yaw * Radians);
            const double cr = std::cos(view->rotation.Roll * Radians), sr = std::sin(view->rotation.Roll * Radians);
            const double dx = position[0] - view->location.X, dy = position[1] - view->location.Y, dz = position[2] - view->location.Z;
            const double depth = dx * cp * cy + dy * cp * sy + dz * sp;
            if (depth < 1)
                return false;
            const double right = dx * (sr * sp * cy - cr * sy) + dy * (sr * sp * sy + cr * cy) - dz * sr * cp;
            const double up = -dx * (cr * sp * cy + sr * sy) + dy * (cy * sr - cr * sp * sy) + dz * cr * cp;
            const double wide = std::tan(view->fov * Radians / 2) * depth;
            x = static_cast<float>(0.5 + right / wide / 2);
            y = static_cast<float>(0.5 - up / wide / 2 * screen.x / screen.y);
            return x >= 0 && x <= 1 && y >= 0 && y <= 1;
        }

        void Show()
        {
            const ULONGLONG now = GetTickCount64();
            if (now - drawnAt < DrawStep)
                return;
            drawnAt = now;
            const auto manager = game::Read<ue::UObject*>(game::Controller(), "PlayerController", "PlayerCameraManager").value_or(nullptr);
            const auto me = manager ? SquadAt() : std::nullopt;
            const auto controller = game::Controller();
            // The game's pause menu, map and cutscenes draw over the world.
            const bool covered = !game::List<ue::UObject*>(controller, "ASFPlayerController", "EscapeMenuOrDecoPopUp_Asked").empty() ||
                game::Read<bool>(controller, "ASFPlayerController", "bIsInMinimap").value_or(false) ||
                game::Return<bool>(controller, "IsInCinematicMode").value_or(false);
            if (!me || covered)
                return Hide();
            if (povLocation < 0)
            {
                const auto at = [](std::string_view field) {
                    return reflect::NestedOffset("PlayerCameraManager", {"CameraCachePrivate", "POV", field}).value_or(-1);
                };
                const auto rotation = at("Rotation"), fov = at("FOV"), location = at("Location");
                if (location < 0 || rotation < 0 || fov < 0)
                    return;
                std::scoped_lock guard(lock);
                povRotation = rotation;
                povFov = fov;
                povLocation = location;
            }

            std::vector<xt::markers::Marker> list;
            for (auto& point : points)
            {
                const auto actor = point.actor.Get();
                const auto& row = RowsOf(point.kind);
                if (!actor || !row.shown->On())
                    continue;
                if (Gone(point, actor))
                    continue;
                if (point.kind == Kind::Enemy && row.sleeping && !row.sleeping->On() && Sleeps(actor))
                    continue;
                const bool person = point.kind == Kind::Enemy || point.kind == Kind::Survivor;
                if (person)
                    point.at = PlaceOf(point.kind, actor).value_or(point.at);
                const float metres = Metres(point.at, *me);
                if (row.range && metres > row.range->Value())
                    continue;
                xt::markers::Marker marker;
                marker.position[0] = static_cast<float>(point.at.X);
                marker.position[1] = static_cast<float>(point.at.Y);
                // A person is found by their middle, and a marker there covers them.
                constexpr double OverHead = 110;
                marker.position[2] = static_cast<float>(point.at.Z + (person ? OverHead : 0));
                const auto& type = Types[static_cast<size_t>(point.kind)];
                marker.colour = type.colour;
                marker.glyph = type.glyph;
                if (row.style)
                    marker.show = xt::markers::Picked(*row.style);
                if (point.kind == Kind::Enemy && row.health && row.health->On())
                    marker.bar = HealthOf(actor);
                marker.label = point.label;
                marker.distance = metres;
                list.push_back(std::move(marker));
            }
            {
                std::scoped_lock guard(lock);
                camera = engine::MakeWeak(manager);
                shown = true;
            }
            xt::markers::Set(Name, std::move(list));
        }
    }

    void Use(const std::array<Rows, Kinds>& each)
    {
        rows = each;
        xt::markers::SetProjector(&OnScreen);
    }

    void Update()
    {
        bool any = false;
        for (const auto& row : rows)
            any |= row.shown && row.shown->On();
        if ((!any && !Asked()) || !game::InMission())
            return Hide();
        Search();
        if (any)
            Show();
        else
            Hide();
    }

    std::vector<Place> Places()
    {
        const auto me = game::InMission() ? SquadAt() : std::nullopt;
        if (!me)
            return {};
        if (!Asked())
        {
            // The search going on may have left kinds out.
            next.clear();
            searchAt = 0;
            searchAgain = 0;
        }
        askedUntil = GetTickCount64() + AskedFor;
        std::vector<Place> places;
        for (const auto& point : points)
        {
            const auto actor = point.actor.Get();
            if (!actor || Gone(point, actor))
                continue;
            const auto at = point.kind == Kind::Enemy || point.kind == Kind::Survivor ? PlaceOf(point.kind, actor).value_or(point.at) : point.at;
            places.push_back({reinterpret_cast<uint64_t>(actor), point.kind, point.label, at, Metres(at, *me)});
        }
        return places;
    }
}
