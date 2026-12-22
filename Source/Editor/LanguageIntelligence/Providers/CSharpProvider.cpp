#include "CSharpProvider.h"

#include <LanguageIntelligence/ScopedSymbolIndex.h>

#include <tree_sitter/api.h>

#include <compare>
#include <map>
#include <set>
#include <string_view>

extern "C" const TSLanguage* tree_sitter_c_sharp(void);

namespace hyp::lang
{
    namespace
    {
        struct ByteRange
        {
            uint32_t start = 0;
            uint32_t end = 0;
            auto operator<=>(const ByteRange&) const = default;
        };

        struct CSharpSymbol
        {
            std::string name;
            CSharpSyntaxKind kind = CSharpSyntaxKind::Variable;
            SourceRange declaration;
        };

        struct CSharpScope
        {
            SourceRange range;
            std::optional<size_t> parent;
            std::vector<size_t> children;
            std::vector<CSharpSymbol> symbols;
        };

        bool isIdentifier(TSNode node)
        {
            return !ts_node_is_null(node) && std::string_view(ts_node_type(node)) == "identifier";
        }

        ByteRange rangeOf(TSNode node) { return { ts_node_start_byte(node), ts_node_end_byte(node) }; }
        SourceRange sourceRangeOf(TSNode node) { return { ts_node_start_byte(node), ts_node_end_byte(node) }; }

        std::string_view nodeText(TSNode node, std::string_view source)
        {
            const ByteRange range = rangeOf(node);
            return range.start <= range.end && range.end <= source.size()
                ? source.substr(range.start, range.end - range.start) : std::string_view{};
        }

        TSNode fieldOf(TSNode node, const char* name)
        {
            return ts_node_child_by_field_name(node, name, static_cast<uint32_t>(std::char_traits<char>::length(name)));
        }

        void addToken(std::map<ByteRange, CSharpSyntaxKind>& tokens, TSNode node, CSharpSyntaxKind kind)
        {
            if (isIdentifier(node))
                tokens.insert_or_assign(rangeOf(node), kind);
        }

        void addIdentifiers(std::map<ByteRange, CSharpSyntaxKind>& tokens, TSNode node, CSharpSyntaxKind kind)
        {
            if (ts_node_is_null(node))
                return;
            if (isIdentifier(node))
            {
                addToken(tokens, node, kind);
                return;
            }
            for (uint32_t i = 0; i < ts_node_named_child_count(node); ++i)
                addIdentifiers(tokens, ts_node_named_child(node, i), kind);
        }

        void addLastIdentifier(std::map<ByteRange, CSharpSyntaxKind>& tokens, TSNode node, CSharpSyntaxKind kind)
        {
            for (uint32_t i = ts_node_named_child_count(node); i > 0; --i)
            {
                const TSNode child = ts_node_named_child(node, i - 1);
                if (isIdentifier(child))
                {
                    addToken(tokens, child, kind);
                    return;
                }
                const size_t count = tokens.size();
                addLastIdentifier(tokens, child, kind);
                if (tokens.size() != count)
                    return;
            }
        }

        size_t addScope(std::vector<CSharpScope>& scopes, SourceRange range, size_t parent)
        {
            const size_t result = scopes.size();
            scopes.push_back({ range, parent, {}, {} });
            scopes[parent].children.push_back(result);
            return result;
        }

        void addSymbol(
            std::vector<CSharpScope>& scopes,
            std::map<ByteRange, CSharpSyntaxKind>& tokens,
            std::set<ByteRange>& declarations,
            size_t scope,
            TSNode node,
            CSharpSyntaxKind kind,
            std::string_view source)
        {
            if (!isIdentifier(node))
                return;
            const ByteRange range = rangeOf(node);
            scopes[scope].symbols.push_back({ std::string(nodeText(node, source)), kind, sourceRangeOf(node) });
            declarations.insert(range);
            addToken(tokens, node, kind);
        }

        void collectParameters(
            TSNode node, std::vector<CSharpScope>& scopes, std::map<ByteRange, CSharpSyntaxKind>& tokens,
            std::set<ByteRange>& declarations, size_t scope, std::string_view source)
        {
            if (ts_node_is_null(node))
                return;
            const std::string_view type = ts_node_type(node);
            if (type == "parameter" || type == "implicit_parameter")
            {
                addSymbol(scopes, tokens, declarations, scope, fieldOf(node, "name"), CSharpSyntaxKind::Parameter, source);
                return;
            }
            for (uint32_t i = 0; i < ts_node_named_child_count(node); ++i)
                collectParameters(ts_node_named_child(node, i), scopes, tokens, declarations, scope, source);
        }

        bool isFunction(std::string_view type)
        {
            return type == "method_declaration" || type == "constructor_declaration" ||
                type == "destructor_declaration" || type == "local_function_statement";
        }

        void collectDeclarations(
            TSNode node, std::vector<CSharpScope>& scopes, std::map<ByteRange, CSharpSyntaxKind>& tokens,
            std::set<ByteRange>& declarations, size_t scope, std::string_view source, size_t depth, bool reuseBlock = false)
        {
            if (ts_node_is_null(node) || depth > 1024)
                return;
            const std::string_view type = ts_node_type(node);
            if (isFunction(type))
            {
                addSymbol(scopes, tokens, declarations, scope, fieldOf(node, "name"), CSharpSyntaxKind::Method, source);
                const size_t functionScope = addScope(scopes, sourceRangeOf(node), scope);
                collectParameters(fieldOf(node, "parameters"), scopes, tokens, declarations, functionScope, source);
                collectDeclarations(fieldOf(node, "body"), scopes, tokens, declarations, functionScope, source, depth + 1, true);
                return;
            }
            if (type == "lambda_expression")
            {
                const size_t lambdaScope = addScope(scopes, sourceRangeOf(node), scope);
                collectParameters(fieldOf(node, "parameters"), scopes, tokens, declarations, lambdaScope, source);
                collectDeclarations(fieldOf(node, "body"), scopes, tokens, declarations, lambdaScope, source, depth + 1, true);
                return;
            }
            if (type == "block" && !reuseBlock)
                scope = addScope(scopes, sourceRangeOf(node), scope);

            if (type == "class_declaration" || type == "struct_declaration" || type == "interface_declaration" ||
                type == "enum_declaration" || type == "delegate_declaration" || type == "record_declaration")
                addSymbol(scopes, tokens, declarations, scope, fieldOf(node, "name"), CSharpSyntaxKind::Type, source);
            else if (type == "property_declaration" || type == "indexer_declaration")
                addSymbol(scopes, tokens, declarations, scope, fieldOf(node, "name"), CSharpSyntaxKind::Property, source);
            else if (type == "enum_member_declaration")
                addSymbol(scopes, tokens, declarations, scope, fieldOf(node, "name"), CSharpSyntaxKind::EnumMember, source);
            else if (type == "variable_declarator" || type == "using_variable_declarator")
                addSymbol(scopes, tokens, declarations, scope, fieldOf(node, "name"), CSharpSyntaxKind::Variable, source);
            else if (type == "catch_declaration")
                addSymbol(scopes, tokens, declarations, scope, fieldOf(node, "name"), CSharpSyntaxKind::Variable, source);

            for (uint32_t i = 0; i < ts_node_named_child_count(node); ++i)
                collectDeclarations(ts_node_named_child(node, i), scopes, tokens, declarations, scope, source, depth + 1);
        }

        void collectUsages(
            TSNode node, const std::vector<CSharpScope>& scopes, std::map<ByteRange, CSharpSyntaxKind>& tokens,
            const std::set<ByteRange>& declarations, std::string_view source, size_t depth)
        {
            if (ts_node_is_null(node) || depth > 1024)
                return;
            if (isIdentifier(node))
            {
                const ByteRange range = rangeOf(node);
                if (!declarations.contains(range))
                    if (const CSharpSymbol* symbol = resolveScopedSymbol(scopes, nodeText(node, source), range.start,
                        [](const CSharpSymbol& symbol, size_t scope, uint32_t position)
                        {
                            return scope == 0 || symbol.declaration.startByte <= position;
                        }))
                        tokens.insert_or_assign(range, symbol->kind);
                return;
            }
            for (uint32_t i = 0; i < ts_node_named_child_count(node); ++i)
                collectUsages(ts_node_named_child(node, i), scopes, tokens, declarations, source, depth + 1);
        }

        void collectStructuralTokens(std::map<ByteRange, CSharpSyntaxKind>& tokens, TSNode node)
        {
            if (ts_node_is_null(node))
                return;
            for (uint32_t i = 0; i < ts_node_named_child_count(node); ++i)
                collectStructuralTokens(tokens, ts_node_named_child(node, i));

            const std::string_view type = ts_node_type(node);
            if (type == "namespace_declaration" || type == "file_scoped_namespace_declaration" || type == "using_directive")
                addIdentifiers(tokens, type == "using_directive" ? node : fieldOf(node, "name"), CSharpSyntaxKind::Namespace);
            else if (type == "base_list")
                addIdentifiers(tokens, node, CSharpSyntaxKind::Type);
            else if (type == "variable_declaration" || type == "parameter" || type == "property_declaration" ||
                type == "object_creation_expression")
                addIdentifiers(tokens, fieldOf(node, "type"), CSharpSyntaxKind::Type);
            else if (type == "method_declaration")
                addIdentifiers(tokens, fieldOf(node, "returns"), CSharpSyntaxKind::Type);
            else if (type == "member_access_expression" || type == "member_binding_expression")
                addLastIdentifier(tokens, fieldOf(node, "name"), CSharpSyntaxKind::Property);
            else if (type == "invocation_expression")
                addLastIdentifier(tokens, fieldOf(node, "function"), CSharpSyntaxKind::Method);
        }

        CSharpSyntaxToken positionToken(std::string_view source, ByteRange range, CSharpSyntaxKind kind)
        {
            CSharpSyntaxToken result{ .kind = kind };
            size_t line = 0;
            size_t column = 0;
            for (size_t offset = 0; offset < source.size();)
            {
                if (offset == range.start)
                {
                    result.line = line;
                    result.startCodePoint = column;
                }
                if (offset == range.end)
                {
                    result.endCodePoint = column;
                    return result;
                }
                const unsigned char byte = static_cast<unsigned char>(source[offset]);
                const size_t width = byte < 0x80 ? 1 : byte < 0xE0 ? 2 : byte < 0xF0 ? 3 : 4;
                if (byte == '\n') { ++line; column = 0; }
                else { ++column; }
                offset += width;
            }
            result.endCodePoint = column;
            return result;
        }

        TSInputEdit toTSInputEdit(const SourceEdit& edit)
        {
            return TSInputEdit{ edit.startByte, edit.oldEndByte, edit.newEndByte,
                { edit.startPoint.row, edit.startPoint.column }, { edit.oldEndPoint.row, edit.oldEndPoint.column },
                { edit.newEndPoint.row, edit.newEndPoint.column } };
        }
    }

    struct CSharpSyntaxHighlighter::Impl
    {
        Impl() { parser = ts_parser_new(); valid = parser && ts_parser_set_language(parser, tree_sitter_c_sharp()); }
        ~Impl()
        {
            if (previousTree)
                ts_tree_delete(previousTree);
            ts_parser_delete(parser);
        }

        TSParser* parser = nullptr;
        TSTree* previousTree = nullptr;
        bool valid = false;
    };

    CSharpSyntaxHighlighter::CSharpSyntaxHighlighter() : mImpl(std::make_unique<Impl>()) {}
    CSharpSyntaxHighlighter::~CSharpSyntaxHighlighter() = default;

    std::vector<CSharpSyntaxToken> CSharpSyntaxHighlighter::analyze(
        const std::string& source,
        const std::vector<SourceEdit>& edits)
    {
        if (!mImpl->valid)
            return {};
        if (source.size() > UINT32_MAX)
            return {};

        const bool incremental = mImpl->previousTree && !edits.empty();
        if (incremental)
            for (const SourceEdit& edit : edits)
            {
                const TSInputEdit input = toTSInputEdit(edit);
                ts_tree_edit(mImpl->previousTree, &input);
            }
        else
        {
            if (mImpl->previousTree)
                ts_tree_delete(mImpl->previousTree);
            mImpl->previousTree = nullptr;
        }

        TSTree* newTree = ts_parser_parse_string(
            mImpl->parser, mImpl->previousTree, source.c_str(), static_cast<uint32_t>(source.size()));
        if (mImpl->previousTree)
            ts_tree_delete(mImpl->previousTree);
        mImpl->previousTree = newTree;
        if (!mImpl->previousTree)
            return {};

        std::map<ByteRange, CSharpSyntaxKind> tokens;
        std::set<ByteRange> declarations;
        std::vector<CSharpScope> scopes{ { { 0, static_cast<uint32_t>(source.size()) }, std::nullopt, {}, {} } };
        const TSNode root = ts_tree_root_node(mImpl->previousTree);
        collectDeclarations(root, scopes, tokens, declarations, 0, source, 0);
        collectUsages(root, scopes, tokens, declarations, source, 0);
        collectStructuralTokens(tokens, root);

        std::vector<CSharpSyntaxToken> result;
        result.reserve(tokens.size());
        for (const auto& [range, kind] : tokens)
            result.emplace_back(positionToken(source, range, kind));
        return result;
    }
}
