using System.Globalization;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;

namespace HyperEngine.ScriptCompiler;

public static partial class CompilerBridge
{
    private const string EngineNamespace = "HyperEngine";
    private const string EntityScriptTypeName = "global::" + EngineNamespace + ".EntityScript";

    private static readonly HashSet<string> SupportedEngineStructs = ["float2", "float3", "float4", "double3"];

    private sealed class ScriptFileMetadata
    {
        public string Path { get; set; } = "";
        public List<ScriptTypeMetadata> Types { get; set; } = [];
    }

    private sealed class ScriptTypeMetadata
    {
        public string FullName { get; set; } = "";
        public string Kind { get; set; } = "";
        public string BaseTypeName { get; set; } = "";
        public bool IsAbstract { get; set; }
        public List<ScriptFieldMetadata> Fields { get; set; } = [];
        public List<string> EnumMembers { get; set; } = [];
    }

    private sealed class ScriptFieldMetadata
    {
        public string Name { get; set; } = "";
        public string TypeName { get; set; } = "";
        public string DefaultValue { get; set; } = "";
    }

    private static void ExtractMetadata(CompileResult result, string assemblyName, CSharpCompilation compilation)
    {
        foreach (SyntaxTree tree in compilation.SyntaxTrees)
        {
            SemanticModel model = compilation.GetSemanticModel(tree);
            var file = new ScriptFileMetadata { Path = tree.FilePath };
            foreach (BaseTypeDeclarationSyntax declaration in tree.GetRoot().DescendantNodes().OfType<BaseTypeDeclarationSyntax>())
            {
                if (model.GetDeclaredSymbol(declaration) is not INamedTypeSymbol symbol)
                    continue;

                ScriptTypeMetadata? type = symbol.TypeKind switch
                {
                    TypeKind.Enum => ExtractEnum(symbol),
                    TypeKind.Class => ExtractScriptClass(result, assemblyName, model, symbol),
                    _ => null
                };
                if (type is not null)
                    file.Types.Add(type);
            }
            result.Metadata.Add(file);
        }
    }

    private static ScriptTypeMetadata ExtractEnum(INamedTypeSymbol symbol)
    {
        return new ScriptTypeMetadata
        {
            FullName = symbol.ToDisplayString(),
            Kind = "enum",
            EnumMembers = symbol.GetMembers().OfType<IFieldSymbol>()
                .Where(field => field.IsConst).Select(field => field.Name).ToList()
        };
    }

    private static ScriptTypeMetadata? ExtractScriptClass(CompileResult result, string assemblyName,
        SemanticModel model, INamedTypeSymbol symbol)
    {
        bool isEntityScript = false;
        for (INamedTypeSymbol? baseType = symbol.BaseType; baseType is not null; baseType = baseType.BaseType)
        {
            if (baseType.ToDisplayString(SymbolDisplayFormat.FullyQualifiedFormat) == EntityScriptTypeName)
            {
                isEntityScript = true;
                break;
            }
        }
        if (!isEntityScript)
            return null;

        var type = new ScriptTypeMetadata
        {
            FullName = symbol.ToDisplayString(),
            Kind = "entityScript",
            BaseTypeName = symbol.BaseType?.ToDisplayString() ?? "",
            IsAbstract = symbol.IsAbstract
        };

        foreach (IFieldSymbol field in symbol.GetMembers().OfType<IFieldSymbol>())
        {
            if (field.IsStatic || field.IsConst || field.IsReadOnly || field.IsImplicitlyDeclared
                || field.DeclaredAccessibility != Accessibility.Public)
            {
                continue;
            }
            if (field.GetAttributes().Any(attribute =>
                attribute.AttributeClass?.ToDisplayString() == "System.NonSerializedAttribute"))
            {
                continue;
            }

            string? typeName = GetSupportedTypeName(field.Type);
            if (typeName is null)
            {
                AddUnsupportedFieldWarning(result, assemblyName, symbol, field);
                continue;
            }

            type.Fields.Add(new ScriptFieldMetadata
            {
                Name = field.Name,
                TypeName = typeName,
                DefaultValue = GetDefaultValue(model, field)
            });
        }
        return type;
    }

    private static string? GetSupportedTypeName(ITypeSymbol type)
    {
        switch (type.SpecialType)
        {
            case SpecialType.System_Boolean: return "bool";
            case SpecialType.System_Int32: return "int";
            case SpecialType.System_Single: return "float";
            case SpecialType.System_Double: return "double";
            case SpecialType.System_String: return "string";
        }

        if (type.TypeKind == TypeKind.Enum)
            return type.ToDisplayString();
        if (type.ContainingNamespace?.ToDisplayString() == EngineNamespace && SupportedEngineStructs.Contains(type.Name))
            return type.Name;
        return null;
    }

    private static string GetDefaultValue(SemanticModel model, IFieldSymbol field)
    {
        foreach (SyntaxReference reference in field.DeclaringSyntaxReferences)
        {
            if (reference.GetSyntax() is not VariableDeclaratorSyntax declarator)
                continue;
            if (declarator.Initializer?.Value is not { } value)
                return FormatZero(field.Type);

            Optional<object?> constant = model.GetConstantValue(value);
            return constant.HasValue && constant.Value is not null ? FormatConstant(field.Type, constant.Value) : "";
        }
        return "";
    }

    private static string FormatZero(ITypeSymbol type)
    {
        switch (type.SpecialType)
        {
            case SpecialType.System_Boolean: return "false";
            case SpecialType.System_Int32:
            case SpecialType.System_Single:
            case SpecialType.System_Double: return "0";
            case SpecialType.System_String: return "";
        }

        if (type is INamedTypeSymbol { TypeKind: TypeKind.Enum } enumType)
        {
            foreach (IFieldSymbol member in enumType.GetMembers().OfType<IFieldSymbol>())
            {
                if (member.HasConstantValue && Convert.ToDecimal(member.ConstantValue) == 0m)
                    return member.Name;
            }
            return "";
        }
        return "0";
    }

    private static string FormatConstant(ITypeSymbol type, object value)
    {
        if (type is INamedTypeSymbol { TypeKind: TypeKind.Enum } enumType)
        {
            foreach (IFieldSymbol member in enumType.GetMembers().OfType<IFieldSymbol>())
            {
                if (member.HasConstantValue && Equals(member.ConstantValue, value))
                    return member.Name;
            }
        }

        return value switch
        {
            bool boolean => boolean ? "true" : "false",
            float single => single.ToString("R", CultureInfo.InvariantCulture),
            double number => number.ToString("R", CultureInfo.InvariantCulture),
            IFormattable formattable => formattable.ToString(null, CultureInfo.InvariantCulture),
            _ => value.ToString() ?? ""
        };
    }

    private static void AddUnsupportedFieldWarning(CompileResult result, string assemblyName,
        INamedTypeSymbol owner, IFieldSymbol field)
    {
        FileLinePositionSpan span = field.Locations.Length > 0 ? field.Locations[0].GetLineSpan() : default;
        result.Diagnostics.Add(new CompileDiagnostic
        {
            Severity = "warning",
            AssemblyName = assemblyName,
            Id = "HYP0007",
            Message = $"Field '{owner.Name}.{field.Name}' has type '{field.Type.ToDisplayString()}', which scripts cannot expose yet.",
            SourcePath = span.Path ?? "",
            Line = span.IsValid ? span.StartLinePosition.Line + 1 : 0,
            Column = span.IsValid ? span.StartLinePosition.Character + 1 : 0
        });
    }
}
