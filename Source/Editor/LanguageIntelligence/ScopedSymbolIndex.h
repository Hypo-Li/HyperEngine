#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace hyp::lang
{
    // Language-neutral source interval used by tree-sitter based providers.
    struct SourceRange
    {
        std::uint32_t startByte = 0;
        std::uint32_t endByte = 0;

        bool contains(std::uint32_t byteOffset) const
        {
            return startByte <= byteOffset && byteOffset < endByte;
        }

        bool operator==(const SourceRange&) const = default;
    };

    // Scope must expose range, parent, children and symbols. A symbol must expose name and declaration.
    // The callback decides language-specific checks such as symbol kind and declaration visibility.
    template <typename Scope>
    std::size_t findInnermostScope(const std::vector<Scope>& scopes, std::uint32_t byteOffset)
    {
        if (scopes.empty())
            return 0;

        std::size_t current = 0;
        while (!scopes[current].children.empty())
        {
            const std::vector<std::size_t>& children = scopes[current].children;
            auto child = std::upper_bound(
                children.begin(), children.end(), byteOffset,
                [&scopes](std::uint32_t position, std::size_t childIndex)
                {
                    return position < scopes[childIndex].range.startByte;
                });
            if (child == children.begin())
                break;
            --child;
            if (!scopes[*child].range.contains(byteOffset))
                break;
            current = *child;
        }
        return current;
    }

    template <typename Scope>
    using ScopedSymbol = typename std::remove_reference_t<decltype(std::declval<Scope>().symbols)>::value_type;

    template <typename Scope, typename IsVisible>
    const ScopedSymbol<Scope>* resolveScopedSymbol(
        const std::vector<Scope>& scopes,
        std::string_view name,
        std::uint32_t byteOffset,
        IsVisible&& isVisible)
    {
        if (scopes.empty())
            return nullptr;

        std::optional<std::size_t> scopeIndex = findInnermostScope(scopes, byteOffset);
        while (scopeIndex)
        {
            const Scope& scope = scopes[*scopeIndex];
            for (auto symbol = scope.symbols.rbegin(); symbol != scope.symbols.rend(); ++symbol)
            {
                if (symbol->name == name && isVisible(*symbol, *scopeIndex, byteOffset))
                    return &*symbol;
            }
            scopeIndex = scope.parent;
        }
        return nullptr;
    }
}
