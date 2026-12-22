#pragma once

#include <LanguageIntelligence/TreeSitterEdit.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace hyp::lang
{
    enum class CSharpSyntaxKind
    {
        Namespace,
        Type,
        Method,
        Variable,
        Parameter,
        Property,
        EnumMember,
    };

    struct CSharpSyntaxToken
    {
        std::size_t line = 0;
        std::size_t startCodePoint = 0;
        std::size_t endCodePoint = 0;
        CSharpSyntaxKind kind = CSharpSyntaxKind::Variable;
    };

    // Lightweight syntax-only classifier for the Script editor. It deliberately does not
    // resolve assemblies, compile code, report diagnostics, or provide completion.
    class CSharpSyntaxHighlighter final
    {
    public:
        CSharpSyntaxHighlighter();
        ~CSharpSyntaxHighlighter();

        CSharpSyntaxHighlighter(const CSharpSyntaxHighlighter&) = delete;
        CSharpSyntaxHighlighter& operator=(const CSharpSyntaxHighlighter&) = delete;

        std::vector<CSharpSyntaxToken> analyze(const std::string& source, const std::vector<SourceEdit>& edits = {});

    private:
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };
}
