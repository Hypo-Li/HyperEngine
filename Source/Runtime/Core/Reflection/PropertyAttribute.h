#pragma once
#include "../Common/HString.h"

#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

namespace hyp
{
    class Object;

    namespace attr
    {
        struct Range
        {
            float min;
            float max;
            // 0 表示用控件自己的默认速度
            float speed;

            Range(float min, float max, float speed = 0.0f) noexcept :
                min(min), max(max), speed(speed) {}
        };

        struct Tooltip
        {
            std::string text;

            explicit Tooltip(std::string text) :
                text(std::move(text)) {}
        };

        struct Format
        {
            std::string text;

            explicit Format(std::string text) :
                text(std::move(text)) {}
        };

        struct Category
        {
            HString name;

            explicit Category(HString name) :
                name(name) {}
        };

        struct Hidden
        {
        };

        struct ReadOnly
        {
        };

        struct AssetPicker
        {
        };

        struct LinearColor
        {
        };

        struct Affects
        {
            using Resolver = std::function<const void*(const Object&)>;

            std::vector<Resolver> resolvers;

            template <typename... Members>
            static Affects members(Members... pointers)
            {
                Affects affects;
                (affects.resolvers.push_back(makeResolver(pointers)), ...);
                return affects;
            }

        private:
            template <typename Owner, typename T>
            static Resolver makeResolver(T Owner::* member)
            {
                return [member](const Object& object) -> const void* { return std::addressof(static_cast<const Owner&>(object).*member); };
            }
        };

        using Condition = std::function<bool(const Object&)>;

        struct EnableIf
        {
            Condition condition;

            explicit EnableIf(Condition condition) :
                condition(std::move(condition)) {}

            template <typename Owner>
            static EnableIf member(bool Owner::* flag)
            {
                return EnableIf([flag](const Object& object) { return static_cast<const Owner&>(object).*flag; });
            }
        };

        struct ShowIf
        {
            Condition condition;

            explicit ShowIf(Condition condition) :
                condition(std::move(condition)) {}

            template <typename Owner>
            static ShowIf member(bool Owner::* flag)
            {
                return ShowIf([flag](const Object& object) { return static_cast<const Owner&>(object).*flag; });
            }
        };

        struct DisplayPriority
        {
            int value;

            explicit DisplayPriority(int value) noexcept :
                value(value) {}
        };

        struct ElementLabel
        {
            std::function<std::string(size_t)> label;

            explicit ElementLabel(std::function<std::string(size_t)> label) :
                label(std::move(label)) {}
        };

        using Attribute = std::variant<Range, Tooltip, Format, Category, Hidden, ReadOnly, AssetPicker, LinearColor, Affects, EnableIf, ShowIf, DisplayPriority, ElementLabel>;
    }
}
