using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Reflection;
using System.Text.Json;
using System.Text.RegularExpressions;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.Emit;
using Microsoft.CodeAnalysis.Text;

namespace HyperEngine.ScriptCompiler;

public static unsafe partial class CompilerBridge
{
    private sealed class CompileRequest
    {
        public string OutputDirectory { get; set; } = "";
        public bool EmitDebugSymbols { get; set; } = true;
        public bool Optimize { get; set; }
        public List<string> MetadataReferences { get; set; } = [];
        public List<ScriptSource> Scripts { get; set; } = [];
    }

    private sealed class ScriptSource
    {
        public string Path { get; set; } = "";
        public string Source { get; set; } = "";
        public string AssemblyName { get; set; } = "Game";
        public List<string> References { get; set; } = [];
    }

    private sealed class CompileResult
    {
        public bool Succeeded { get; set; }
        public string Error { get; set; } = "";
        public List<CompileOutput> Outputs { get; set; } = [];
        public List<CompileDiagnostic> Diagnostics { get; set; } = [];
        public List<ScriptFileMetadata> Metadata { get; set; } = [];
    }

    private sealed class CompileOutput
    {
        public string AssemblyName { get; set; } = "";
        public string AssemblyPath { get; set; } = "";
        public string DebugSymbolsPath { get; set; } = "";
    }

    private sealed class CompileDiagnostic
    {
        public string Severity { get; set; } = "error";
        public string AssemblyName { get; set; } = "";
        public string Id { get; set; } = "";
        public string Message { get; set; } = "";
        public string SourcePath { get; set; } = "";
        public int Line { get; set; }
        public int Column { get; set; }
    }

    private sealed class AssemblyGroup(string name)
    {
        public string Name { get; } = name;
        public List<ScriptSource> Scripts { get; } = [];
        public HashSet<string> References { get; } = new(StringComparer.OrdinalIgnoreCase);
    }

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        PropertyNameCaseInsensitive = true,
        WriteIndented = true
    };

    [GeneratedRegex("^[A-Za-z_][A-Za-z0-9_.]*$")]
    private static partial Regex AssemblyNameRegex();

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int Compile(byte* requestPath, byte* resultPath)
    {
        string requestFile = Marshal.PtrToStringUTF8((nint)requestPath) ?? "";
        string resultFile = Marshal.PtrToStringUTF8((nint)resultPath) ?? "";
        CompileResult result;
        try
        {
            CompileRequest request = JsonSerializer.Deserialize<CompileRequest>(
                File.ReadAllText(requestFile), JsonOptions) ?? throw new InvalidDataException("Empty compile request.");
            result = CompileCore(request);
        }
        catch (Exception exception)
        {
            result = new CompileResult { Error = exception.ToString() };
        }

        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(resultFile))!);
            File.WriteAllText(resultFile, JsonSerializer.Serialize(result, JsonOptions));
        }
        catch
        {
            return 2;
        }
        return result.Succeeded ? 0 : 1;
    }

    private static CompileResult CompileCore(CompileRequest request)
    {
        var result = new CompileResult();
        Directory.CreateDirectory(request.OutputDirectory);

        Dictionary<string, AssemblyGroup> groups = new(StringComparer.OrdinalIgnoreCase);
        foreach (ScriptSource script in request.Scripts)
        {
            string assemblyName = string.IsNullOrWhiteSpace(script.AssemblyName) ? "Game" : script.AssemblyName;
            if (!AssemblyNameRegex().IsMatch(assemblyName))
            {
                AddEngineDiagnostic(result, assemblyName, "HYP0001",
                    $"Invalid assembly name '{assemblyName}'.", script.Path);
                continue;
            }
            if (!groups.TryGetValue(assemblyName, out AssemblyGroup? group))
            {
                group = new AssemblyGroup(assemblyName);
                groups.Add(assemblyName, group);
            }
            group.Scripts.Add(script);
            foreach (string reference in script.References.Where(value => !string.IsNullOrWhiteSpace(value)))
                group.References.Add(reference);
        }

        List<AssemblyGroup>? order = TopologicalSort(groups, result);
        if (order is null || result.Diagnostics.Any(item => item.Severity == "error"))
            return result;

        List<MetadataReference> frameworkReferences = GetFrameworkReferences();
        Dictionary<string, MetadataReference> externalReferences = new(StringComparer.OrdinalIgnoreCase);
        foreach (string referencePath in request.MetadataReferences)
        {
            if (!File.Exists(referencePath))
            {
                AddEngineDiagnostic(result, "", "HYP0004", $"Metadata reference does not exist: {referencePath}", "");
                continue;
            }
            string fullPath = Path.GetFullPath(referencePath);
            MetadataReference metadataReference = MetadataReference.CreateFromFile(fullPath);
            frameworkReferences.Add(metadataReference);
            try
            {
                string? assemblyName = AssemblyName.GetAssemblyName(fullPath).Name;
                if (!string.IsNullOrWhiteSpace(assemblyName))
                    externalReferences[assemblyName] = metadataReference;
            }
            catch (BadImageFormatException)
            {
                AddEngineDiagnostic(result, "", "HYP0006",
                    $"Metadata reference is not a managed assembly: {referencePath}", "");
            }
        }
        if (result.Diagnostics.Any(item => item.Severity == "error"))
            return result;

        Dictionary<string, string> compiledAssemblies = new(StringComparer.OrdinalIgnoreCase);
        foreach (AssemblyGroup group in order)
        {
            List<MetadataReference> references = [.. frameworkReferences];
            bool missingDependency = false;
            foreach (string dependency in group.References)
            {
                if (groups.ContainsKey(dependency))
                {
                    if (!compiledAssemblies.TryGetValue(dependency, out string? dependencyPath))
                    {
                        AddEngineDiagnostic(result, group.Name, "HYP0005",
                            $"Assembly '{dependency}' could not be compiled.", "");
                        missingDependency = true;
                    }
                    else
                    {
                        references.Add(MetadataReference.CreateFromFile(dependencyPath));
                    }
                }
                else
                {
                    if (externalReferences.TryGetValue(dependency, out MetadataReference? externalReference))
                    {
                        references.Add(externalReference);
                    }
                    else
                    {
                        AddEngineDiagnostic(result, group.Name, "HYP0002",
                            $"Assembly reference '{dependency}' does not match a script assembly or metadata reference.", "");
                        missingDependency = true;
                    }
                }
            }
            if (missingDependency)
                continue;

            IEnumerable<SyntaxTree> syntaxTrees = group.Scripts.Select(script =>
                CSharpSyntaxTree.ParseText(SourceText.From(script.Source, System.Text.Encoding.UTF8),
                    new CSharpParseOptions(LanguageVersion.Latest), script.Path));
            var options = new CSharpCompilationOptions(OutputKind.DynamicallyLinkedLibrary,
                optimizationLevel: request.Optimize ? OptimizationLevel.Release : OptimizationLevel.Debug,
                deterministic: true, nullableContextOptions: NullableContextOptions.Enable);
            CSharpCompilation compilation = CSharpCompilation.Create(group.Name, syntaxTrees, references, options);

            string assemblyPath = Path.GetFullPath(Path.Combine(request.OutputDirectory, group.Name + ".dll"));
            string pdbPath = Path.GetFullPath(Path.Combine(request.OutputDirectory, group.Name + ".pdb"));
            using FileStream assemblyStream = File.Create(assemblyPath);
            using FileStream? pdbStream = request.EmitDebugSymbols ? File.Create(pdbPath) : null;
            EmitResult emitted = compilation.Emit(assemblyStream, pdbStream,
                options: request.EmitDebugSymbols ? new EmitOptions(debugInformationFormat: DebugInformationFormat.PortablePdb) : null);
            AddRoslynDiagnostics(result, group.Name, emitted.Diagnostics);
            if (!emitted.Success)
            {
                assemblyStream.Dispose();
                File.Delete(assemblyPath);
                if (pdbStream is not null)
                {
                    pdbStream.Dispose();
                    File.Delete(pdbPath);
                }
                continue;
            }

            compiledAssemblies[group.Name] = assemblyPath;
            ExtractMetadata(result, group.Name, compilation);
            result.Outputs.Add(new CompileOutput
            {
                AssemblyName = group.Name,
                AssemblyPath = assemblyPath,
                DebugSymbolsPath = request.EmitDebugSymbols ? pdbPath : ""
            });
        }

        result.Succeeded = result.Outputs.Count == groups.Count
            && !result.Diagnostics.Any(item => item.Severity == "error");
        return result;
    }

    private static List<AssemblyGroup>? TopologicalSort(
        Dictionary<string, AssemblyGroup> groups, CompileResult result)
    {
        var order = new List<AssemblyGroup>();
        var states = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);

        bool Visit(AssemblyGroup group)
        {
            if (states.TryGetValue(group.Name, out int state))
            {
                if (state == 2)
                    return true;
                if (state == 1)
                {
                    AddEngineDiagnostic(result, group.Name, "HYP0003",
                        $"Circular script assembly dependency involving '{group.Name}'.", "");
                    return false;
                }
            }

            states[group.Name] = 1;
            foreach (string dependency in group.References.Order(StringComparer.OrdinalIgnoreCase))
            {
                if (groups.TryGetValue(dependency, out AssemblyGroup? dependencyGroup) && !Visit(dependencyGroup))
                    return false;
            }
            states[group.Name] = 2;
            order.Add(group);
            return true;
        }

        foreach (AssemblyGroup group in groups.Values.OrderBy(item => item.Name, StringComparer.OrdinalIgnoreCase))
        {
            if (!Visit(group))
                return null;
        }
        return order;
    }

    private static List<MetadataReference> GetFrameworkReferences()
    {
        string? trustedAssemblies = AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES") as string;
        if (string.IsNullOrEmpty(trustedAssemblies))
            throw new InvalidOperationException("The runtime did not provide trusted platform assemblies.");
        return trustedAssemblies.Split(Path.PathSeparator)
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .Select(path => (MetadataReference)MetadataReference.CreateFromFile(path))
            .ToList();
    }

    private static void AddRoslynDiagnostics(CompileResult result, string assemblyName,
        IEnumerable<Diagnostic> diagnostics)
    {
        foreach (Diagnostic diagnostic in diagnostics)
        {
            FileLinePositionSpan span = diagnostic.Location.GetLineSpan();
            result.Diagnostics.Add(new CompileDiagnostic
            {
                Severity = diagnostic.Severity switch
                {
                    DiagnosticSeverity.Info => "info",
                    DiagnosticSeverity.Warning => "warning",
                    DiagnosticSeverity.Error => "error",
                    _ => "info"
                },
                AssemblyName = assemblyName,
                Id = diagnostic.Id,
                Message = diagnostic.GetMessage(),
                SourcePath = span.Path ?? "",
                Line = span.IsValid ? span.StartLinePosition.Line + 1 : 0,
                Column = span.IsValid ? span.StartLinePosition.Character + 1 : 0
            });
        }
    }

    private static void AddEngineDiagnostic(CompileResult result, string assemblyName,
        string id, string message, string sourcePath)
    {
        result.Diagnostics.Add(new CompileDiagnostic
        {
            AssemblyName = assemblyName,
            Id = id,
            Message = message,
            SourcePath = sourcePath
        });
    }
}
