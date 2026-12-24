#include "pages/common.h"
#include "pages/pages.h"

#include <algorithm>

namespace tadm::pages
{
    namespace
    {
        bool HealAll(ue::UObject* marine)
        {
            const auto body = game::Part(marine, "DamageReceiverComponent");
            if (!body)
                return false;
            for (const auto& wound : game::List<ue::FName>(marine, "Humanoid", "ReceivedWounds"))
                game::Call(body, "HealWound", [&wound](game::Params& params) { return params.Set("_WoundTag", wound); });
            game::Call(body, "HealHeavyWound");
            game::Call(body, "HealLightWound");
            game::Call(marine, "ClearWounds");
            // Healing stops at each marine's own maximum.
            constexpr float Plenty = 1000;
            for (const char* heal : {"HealLife", "HealArmor"})
                game::Call(body, heal, [](game::Params& params) { return params.Set("_Value", Plenty); });
            for (const auto stress : game::ComponentsOf(marine, "Stress_Component"))
                game::Call(stress, "ClearStress");
            return true;
        }

        void Heal(const Missing&)
        {
            int healed = 0;
            for (const auto marine : game::Marines())
                healed += HealAll(marine);
            if (!healed)
                return Alert(L"There's nobody to heal");
            Tell(std::format(L"{} healed", healed));
        }

        struct Stock
        {
            int32_t held;
            int32_t most;
        };

        std::optional<Stock> StockOf(const char* tag)
        {
            const auto key = game::Tag(tag);
            const auto ask = [&key](const char* function) {
                return game::Return<int32_t>(game::Inventory(), function, [&key](game::Params& params) { return params.Set("_Tag", *key); });
            };
            const auto held = key && game::Inventory() ? ask("GetQuantity") : std::nullopt;
            const auto most = held ? ask("GetCapacity") : std::nullopt;
            return most ? std::optional(Stock{*held, *most}) : std::nullopt;
        }

        Button* AddSupply(const std::string& key, const char* label, const char* help, const char* tag, float most, float amount)
        {
            const std::string id = "squad.supplies." + key;
            auto* past = catalog::Make<Toggle>(id + "past", "Past the Limit", "Makes room when you can't carry more");
            auto* row = Adder(id, label, help, most, 1, amount, [tag, past](int32_t count) {
                const auto name = game::Tag(tag);
                const auto before = StockOf(tag);
                if (!name || !before)
                    return Alert(L"The squad isn't here right now");
                if (const int32_t room = before->most - before->held; past->On() && room < count)
                    game::Call(game::Inventory(), "AddCapacity", [&](game::Params& params) {
                        return params.Set("_Tag", *name) && params.Set("_Quantity", count - room);
                    });
                game::Call(game::Inventory(), "AddQuantity", [&](game::Params& params) {
                    return params.Set("_Tag", *name) && params.Set("_Quantity", count) && params.Set("_Reserved", false);
                });
                const auto added = StockOf(tag).value_or(*before).held - before->held;
                if (added <= 0)
                    return Alert(L"The squad can't carry more");
                Tell(std::format(L"Added {}", added));
            }, &game::InMission);
            row->options.push_back(past);
            row->read = [tag]() -> std::string {
                const auto stock = StockOf(tag);
                constexpr int32_t NoLimit = 1000000;
                return !stock ? "" : stock->most > NoLimit ? std::format("{}", stock->held) : std::format("{}/{}", stock->held, stock->most);
            };
            return row;
        }

        Toggle* EndlessCommand()
        {
            auto* row = catalog::Make<Toggle>("squad.supplies.command", "Infinite Command Points", "Skills never run you dry");
            Lock(*row, nullptr, &game::InMission);
            row->tick = [pace = Pace(200)]() mutable {
                if (!pace.Due() || !game::InMission())
                    return;
                const auto stock = StockOf("Resource.Tactical.CommandPoint");
                if (stock && stock->held < stock->most)
                    game::Call(game::Part(game::Squad(), "BP_CommandPointsComponent"), "RefillAllCommandPoints");
            };
            return row;
        }

        // Whole and not a share, since each shot costs one.
        Toggle* EndlessAmmo()
        {
            auto* row = catalog::Make<Toggle>("squad.weapons.ammo", "Infinite Ammo", "Firing doesn't use any up");
            HoldEffect(row, &game::Marines, [](Toggle*) {
                return effects::Recipe{{}, {}, {{"Stat.Weapon.AmmoCostPerFire", effects::Op::Set, 0}}};
            });
            return row;
        }
    }

    void AddSquad()
    {
        auto& page = catalog::AddPage("Squad", "users");
        auto& tab = catalog::AddTab(page, "General");
        catalog::Add(tab, "Survival",
            {StateToggle("squad.survival.god", "Invincibility", "Nothing wounds or kills your squad", &game::Marines,
                 {"State.Character.ImmuneToWound", "State.Character.ImmuneToDeath"}),
                StateToggle("squad.survival.stress", "No Stress", "Nobody panics", &game::Marines, {"State.Character.ImmuneToStress"}),
                StateToggle("squad.survival.unseen", "Ignored by Enemies", "Nothing notices or attacks the squad", &game::Marines,
                    {"State.Character.Undetectable", "State.Character.Targeted.Disable"}),
                PostButton("squad.survival.heal", "Heal Squad", "Life, armor, wounds and stress", &game::InMission, &Heal)})
            .Look("shield", "rose");
        catalog::Add(tab, "Movement",
            {StatSlider("squad.move.speed", "Move Speed", "How fast the squad walks and runs", 50, 300, 10, &game::Marines,
                {"Stat.Character.MovementSpeed"})})
            .Look("footsteps", "cyan");
        catalog::Add(tab, "Weapons",
            {StateToggle("squad.weapons.oneshot", "One-Hit Kills", "Every hit that lands kills", &game::Enemies, {"Utility.ForceOneShot"}),
                EndlessAmmo(),
                StatSlider("squad.weapons.damage", "Damage", "How hard the squad's shots hit", 50, 1000, 50, &game::Marines,
                    {"Stat.Weapon.Damage"}),
                BonusSlider("squad.weapons.accuracy", "Extra Accuracy", "Added to each marine's own", 100, 5, "%", &game::Marines,
                    "Stat.Character.Precision"),
                BonusSlider("squad.weapons.critical", "Extra Critical Chance", "Added to each weapon's own", 100, 5, "%", &game::Marines,
                    "Stat.Weapon.CriticalChance", 0.01f),
                StatSlider("squad.weapons.reload", "Reload Time", "Lower is faster", 10, 200, 10, &game::Marines,
                    {"Stat.Weapon.ReloadTime"}),
                StatSlider("squad.weapons.range", "Range", "How far away they open fire", 50, 300, 10, &game::Marines,
                    {"Stat.Weapon.Range"})})
            .Look("crosshair", "amber");
        catalog::Add(tab, "Supplies",
            {StateToggle("squad.supplies.endless", "Infinite Supplies", "Using tools and medkits costs nothing", &JustSquad,
                 {"State.Character.InfiniteResources"}),
                EndlessCommand(), AddSupply("ammo", "Add Ammo Clips", "For reloading", "Supplies.AmmoClip", 50, 5),
                AddSupply("tools", "Add Tools", "For welding, repairs and hacking", "Supplies.Tool", 50, 5),
                AddSupply("medkits", "Add Medkits", "For wounds and stress", "Supplies.MedicalSupplies", 50, 5),
                AddSupply("sentries", "Add Sentry Guns", "To set up where you hold out", "Supplies.SentryGun", 20, 1)})
            .Look("package", "emerald");
    }
}
