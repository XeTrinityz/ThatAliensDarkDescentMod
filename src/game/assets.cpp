#include "game/assets.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <map>
#include <utility>

#include "xt/unreal/engine.h"
#include "xt/unreal/reflect.h"
#include "game/game.h"

namespace tadm::assets
{
    namespace
    {
        // "{ NegativeValue | PrecisionsMalus }" names a property of the asset, or one the game works out itself.
        std::string Value(ue::UObject* asset, std::string_view inside)
        {
            if (const auto bar = inside.rfind('|'); bar != std::string_view::npos)
                inside.remove_prefix(bar + 1);
            while (!inside.empty() && inside.front() == ' ')
                inside.remove_prefix(1);
            while (!inside.empty() && inside.back() == ' ')
                inside.remove_suffix(1);
            const auto numbers = reflect::Numbers(asset, inside);
            return numbers.empty() ? std::string{} : std::format("{:g}", std::round(std::abs(numbers.front().Get()) * 100) / 100);
        }

        std::string Plain(ue::UObject* asset, const std::string& text)
        {
            std::string out;
            for (size_t i = 0; i < text.size(); ++i)
            {
                const char close = text[i] == '<' ? '>' : text[i] == '{' ? '}' : '\0';
                const auto end = close ? text.find(close, i) : std::string::npos;
                if (end == std::string::npos)
                {
                    out += text[i];
                    continue;
                }
                if (close == '}')
                {
                    const auto value = Value(asset, std::string_view(text).substr(i + 1, end - i - 1));
                    // A number we can't find would leave a hole in the sentence.
                    out += value.empty() ? "some" : value;
                }
                i = end;
            }
            return out;
        }
    }

    std::string Text(ue::UObject* asset, std::string_view className, std::string_view property)
    {
        struct Kept
        {
            engine::Weak asset;
            std::string text;
        };
        static std::map<std::pair<ue::UObject*, std::string>, Kept> known;
        if (!asset)
            return {};
        auto& kept = known[{asset, std::string(property)}];
        if (kept.asset.Get() != asset)
        {
            const auto text = game::Read<ue::FText>(asset, className, property);
            kept = {engine::MakeWeak(asset), text ? Plain(asset, game::TextString(*text)) : std::string{}};
        }
        return kept.text;
    }

    std::string Words(std::string name)
    {
        for (const std::string_view start : {"BP_Alien_", "BP_Humanoid", "BP_", "LVL_CO_", "LVL_GM_", "LVL_IN_", "LVL_SP_", "LVL_SS_", "LVL_OS_", "LVL_"})
            if (name.starts_with(start))
            {
                name.erase(0, start.size());
                break;
            }
        for (const std::string_view end : {"_C", "_Persistent", "_MASTER"})
            if (name.ends_with(end))
                name.erase(name.size() - end.size());
        std::string words;
        for (size_t i = 0; i < name.size(); ++i)
        {
            if (name[i] == '_')
            {
                if (!words.empty() && words.back() != ' ')
                    words += ' ';
                continue;
            }
            const bool upper = std::isupper(static_cast<unsigned char>(name[i])) != 0;
            if (upper && i && std::islower(static_cast<unsigned char>(name[i - 1])))
                words += ' ';
            words += name[i];
        }
        while (!words.empty() && words.back() == ' ')
            words.pop_back();
        // A second version of something, like FaceHugger2.
        if (words.size() > 1 && std::isdigit(static_cast<unsigned char>(words.back())) &&
            std::isalpha(static_cast<unsigned char>(words[words.size() - 2])))
            words.pop_back();
        return words == "Face Hugger" ? "Facehugger" : words;
    }
}
