#include "GlobeTileAddressTemplate.h"

#include <utility>

namespace hyp
{
    std::optional<GlobeTileAddressTemplate> GlobeTileAddressTemplate::parse(std::string_view text, std::string* error)
    {
        auto fail = [error](std::string message) -> std::optional<GlobeTileAddressTemplate>
        {
            if (error)
                *error = std::move(message);
            return std::nullopt;
        };

        GlobeTileAddressTemplate result;
        result.mSource = std::string(text);

        std::string literal;
        size_t position = 0;
        while (position < text.size())
        {
            const char character = text[position];
            if (character == '}')
                return fail("unmatched '}' at position " + std::to_string(position));

            if (character != '{')
            {
                literal.push_back(character);
                ++position;
                continue;
            }

            const size_t close = text.find('}', position + 1);
            if (close == std::string_view::npos)
                return fail("unmatched '{' at position " + std::to_string(position));

            const std::string_view name = text.substr(position + 1, close - position - 1);
            Placeholder placeholder;
            if (name == "z")
                placeholder = Placeholder::Level;
            else if (name == "x")
                placeholder = Placeholder::X;
            else if (name == "y")
                placeholder = Placeholder::Y;
            else if (name == "-y")
                placeholder = Placeholder::FlippedY;
            else
                return fail("unknown placeholder '{" + std::string(name) + "}'");

            result.mSegments.push_back(Segment{ std::move(literal), placeholder });
            literal.clear();
            position = close + 1;
        }

        if (!literal.empty())
            result.mSegments.push_back(Segment{ std::move(literal), std::nullopt });
        return result;
    }

    std::string GlobeTileAddressTemplate::expand(const GlobeTileCoord& key) const
    {
        std::string result;
        for (const Segment& segment : mSegments)
        {
            result += segment.literal;
            if (!segment.placeholder)
                continue;

            switch (*segment.placeholder)
            {
            case Placeholder::Level:
                result += std::to_string(key.level);
                break;
            case Placeholder::X:
                result += std::to_string(key.x);
                break;
            case Placeholder::Y:
                result += std::to_string(key.y);
                break;
            case Placeholder::FlippedY:
                result += std::to_string(flipGlobeTileRow(key.level, key.y));
                break;
            }
        }
        return result;
    }
}
