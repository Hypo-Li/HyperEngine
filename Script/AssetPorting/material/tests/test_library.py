import contextlib
import copy
import io
import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import graph_ir
import library
import mgx
from rules import Rulebook
from test_pipeline import bridge_graph, expression, pin, source
from test_scaffold import MATERIAL_DEFAULTS

FUNCTION_A = "/Engine/Functions/F/MF_A.MF_A"
FUNCTION_B = "/Game/F/MF_B.MF_B"
FUNCTION_DEAD = "/Game/F/MF_Dead.MF_Dead"
RULEBOOK = Rulebook.load_default()


def function_bridge(path, callee=None, input_name="X"):
    expressions = [expression("FunctionInput_0", properties={"InputName": input_name})]
    last = "FunctionInput_0"
    if callee:
        expressions.append(expression("MaterialFunctionCall_1", [pin(0, "A", source=source("FunctionInput_0", owner=path))],
                                      properties={"MaterialFunction": callee}))
        last = "MaterialFunctionCall_1"
    expressions.append(expression("FunctionOutput_2", [pin(0, "A", source=source(last, owner=path))], outputs=(),
                                  properties={"OutputName": "Result"}))
    return bridge_graph(expressions, owner=path, owner_class="/Script/Engine.MaterialFunction")


def material_bridge(live, dead=()):
    expressions = [expression(f"MaterialFunctionCall_{index}", properties={"MaterialFunction": path})
                   for index, path in enumerate(live)]
    expressions += [expression(f"MaterialFunctionCall_{50 + index}", properties={"MaterialFunction": path})
                    for index, path in enumerate(dead)]
    inputs = [pin(index, "AB"[index], source=source(f"MaterialFunctionCall_{index}")) for index in range(len(live))]
    expressions.append(expression("Add_99", inputs))
    return bridge_graph(expressions, outputs={"BaseColor": source("Add_99")}, materialDefaults=dict(MATERIAL_DEFAULTS))


def default_functions():
    return {FUNCTION_A: function_bridge(FUNCTION_A, callee=FUNCTION_B), FUNCTION_B: function_bridge(FUNCTION_B),
            FUNCTION_DEAD: function_bridge(FUNCTION_DEAD)}


def make_export(functions=None, live=(FUNCTION_A,), dead=(FUNCTION_DEAD,)):
    """Return (export, library directory); the library sits next to the export directory as by default."""
    parent = tempfile.mkdtemp()
    graphs = {path: graph_ir.build_raw(bridge) for path, bridge in (functions or default_functions()).items()}
    root = graph_ir.build_raw(material_bridge(live, dead))
    graph_ir.write_export(os.path.join(parent, "M_Test"), root, graphs, {"owner": "/Game/M.M"})
    return graph_ir.load_export(os.path.join(parent, "M_Test")), os.path.join(parent, library.LIBRARY_DIRECTORY)


def write_cache(directory, export, path, name, graph_hash=None, header=True, owner=None):
    file = os.path.join(directory, *library.relative_file(path).split("/"))
    os.makedirs(os.path.dirname(file), exist_ok=True)
    body = f"float {name}(float x) {{ return x; }}\n"
    if header:
        graph_hash = graph_hash or library.semantic_hash(export.graphs[path].data)
        body = library.format_header(owner or path, graph_hash, name) + "\n" + body
    with open(file, "w", encoding="utf-8") as handle:
        handle.write(body)
    return file


def statuses(entries):
    return {entry.path: entry.status for entry in entries}


class LibraryLayoutTest(unittest.TestCase):
    def test_files_mirror_the_asset_path_without_a_project_level(self):
        self.assertEqual(library.relative_file(FUNCTION_A), "Engine/Functions/F/MF_A.slang")
        self.assertEqual(library.relative_file(FUNCTION_B), "Game/F/MF_B.slang")

    def test_the_default_library_sits_next_to_the_material_export_directories(self):
        export, directory = make_export()
        self.assertEqual(library.default_library(export), os.path.abspath(directory))

    def test_header_round_trips_and_rejects_partial_headers(self):
        text = library.format_header(FUNCTION_A, "0123456789ab", "MF_A") + "\nfloat MF_A() { return 0; }"
        self.assertEqual(library.parse_header(text), library.CacheHeader(FUNCTION_A, "0123456789ab", "MF_A"))
        self.assertIsNone(library.parse_header("// ue-function: /A/B.B\nfloat x;"))
        self.assertIsNone(library.parse_header("float x;\n// name: x"))


class SemanticHashTest(unittest.TestCase):
    @staticmethod
    def graph():
        return graph_ir.build_raw(function_bridge(FUNCTION_B, callee=FUNCTION_A))

    def test_layout_comments_groups_and_value_types_do_not_change_the_hash(self):
        graph = self.graph()
        changed = copy.deepcopy(graph)
        for node in changed["nodes"].values():
            node["pos"] = [999, -999]
            node["comment"] = "edited"
            for entry in node["in"]:
                entry["vt"] = "float3"
        changed["groups"] = [{"comment": "Box", "nodes": ["FunctionInput_0"], "source": ""}]
        self.assertEqual(library.semantic_hash(graph), library.semantic_hash(changed))

    def test_properties_connections_and_outputs_change_the_hash(self):
        graph = self.graph()
        renamed = copy.deepcopy(graph)
        renamed["nodes"]["FunctionInput_0"]["props"]["InputName"] = "Other"
        rewired = copy.deepcopy(graph)
        rewired["nodes"]["FunctionOutput_2"]["in"][0]["from"] = ["FunctionInput_0", 0]
        hashes = {library.semantic_hash(item) for item in (graph, renamed, rewired)}
        self.assertEqual(len(hashes), 3)
        self.assertRegex(library.semantic_hash(graph), r"^[0-9a-f]{12}$")


class LibraryStatusTest(unittest.TestCase):
    def test_live_functions_are_listed_callee_first_and_dead_calls_are_left_out(self):
        export, _ = make_export()
        self.assertEqual(library.live_functions(export, RULEBOOK), [FUNCTION_B, FUNCTION_A])

    def test_status_is_missing_reuse_stale_or_conflict(self):
        export, directory = make_export()
        self.assertEqual(statuses(library.library_status(export, RULEBOOK, directory)),
                         {FUNCTION_B: library.MISSING, FUNCTION_A: library.MISSING})

        write_cache(directory, export, FUNCTION_B, "MF_B")
        write_cache(directory, export, FUNCTION_A, "MF_A")
        self.assertEqual(statuses(library.library_status(export, RULEBOOK, directory)),
                         {FUNCTION_B: library.REUSE, FUNCTION_A: library.REUSE})

        write_cache(directory, export, FUNCTION_B, "MF_B", graph_hash="000000000000")
        write_cache(directory, export, FUNCTION_A, "MF_A", header=False)
        found = {entry.path: entry for entry in library.library_status(export, RULEBOOK, directory)}
        self.assertEqual(found[FUNCTION_B].status, library.STALE)
        self.assertEqual(found[FUNCTION_B].name, "MF_B")
        self.assertEqual(found[FUNCTION_A].status, library.CONFLICT)

        write_cache(directory, export, FUNCTION_A, "MF_A", owner=FUNCTION_DEAD)
        found = {entry.path: entry for entry in library.library_status(export, RULEBOOK, directory)}
        self.assertEqual(found[FUNCTION_A].status, library.CONFLICT)
        self.assertIn(FUNCTION_DEAD, found[FUNCTION_A].detail)

    def test_an_edited_function_makes_its_cache_stale_and_the_header_carries_the_new_hash(self):
        export, directory = make_export()
        write_cache(directory, export, FUNCTION_B, "MF_B")
        edited = default_functions()
        edited[FUNCTION_B] = function_bridge(FUNCTION_B, input_name="Changed")
        new_export, _ = make_export(edited)
        entry = {e.path: e for e in library.library_status(new_export, RULEBOOK, directory)}[FUNCTION_B]
        self.assertEqual(entry.status, library.STALE)
        self.assertEqual(entry.header, library.format_header(FUNCTION_B, library.semantic_hash(new_export.graphs[FUNCTION_B].data), "MF_B"))

    def test_functions_with_the_same_stem_get_distinct_suggested_names(self):
        first, second = "/Game/A/MF.MF", "/Game/B/MF.MF"
        functions = {first: function_bridge(first), second: function_bridge(second)}
        export, directory = make_export(functions, live=(first, second), dead=())
        entries = library.library_status(export, RULEBOOK, directory)
        names = {entry.path: entry.name for entry in entries}
        self.assertEqual(len(set(names.values())), 2)
        self.assertEqual(names[first], "MF")
        self.assertRegex(names[second], r"^MF_[0-9a-f]{6}$")
        self.assertEqual(library.name_clashes(entries), {})

    def test_a_suggested_name_avoids_the_names_already_cached(self):
        first, second = "/Game/A/MF.MF", "/Game/B/MF.MF"
        functions = {first: function_bridge(first), second: function_bridge(second)}
        export, directory = make_export(functions, live=(first, second), dead=())
        write_cache(directory, export, second, "MF")
        names = {entry.path: entry.name for entry in library.library_status(export, RULEBOOK, directory)}
        self.assertEqual(names[second], "MF")
        self.assertNotEqual(names[first], "MF")

    def test_two_caches_with_the_same_name_are_a_clash(self):
        export, directory = make_export()
        write_cache(directory, export, FUNCTION_B, "Shared")
        write_cache(directory, export, FUNCTION_A, "Shared")
        entries = library.library_status(export, RULEBOOK, directory)
        self.assertEqual(library.name_clashes(entries), {"Shared": [FUNCTION_B, FUNCTION_A]})
        self.assertTrue(any("Shared" in line for line in library.problems(entries)))

    def test_a_redefinition_in_the_material_source_is_detected(self):
        export, directory = make_export()
        write_cache(directory, export, FUNCTION_B, "MF_B")
        write_cache(directory, export, FUNCTION_A, "MF_A")
        entries = library.library_status(export, RULEBOOK, directory)
        call_only = "void evaluateMaterial() { float a = MF_A(1.0); }"
        self.assertEqual(library.redefinitions(entries, call_only), [])
        self.assertEqual(library.redefinitions(entries, "float3 MF_A(float3 x)\n{ return x; }"), ["MF_A"])
        self.assertEqual(library.redefinitions(entries, "// float MF_A(float x) { }"), [])


class FunctionsCommandTest(unittest.TestCase):
    @staticmethod
    def run_command(arguments):
        output = io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(io.StringIO()):
            code = mgx.main(arguments)
        return code, output.getvalue()

    def test_missing_functions_are_listed_with_the_header_to_write_and_do_not_fail(self):
        export, directory = make_export()
        code, text = self.run_command(["functions", export.directory, "--functions", directory])
        self.assertEqual(code, 0)
        self.assertLess(text.index(FUNCTION_B), text.index(FUNCTION_A))
        self.assertIn("[missing]", text)
        self.assertIn(f"// ue-function: {FUNCTION_A}", text)
        self.assertIn("// name: MF_A", text)
        self.assertNotIn(FUNCTION_DEAD, text)

    def test_reused_functions_show_no_header(self):
        export, directory = make_export()
        write_cache(directory, export, FUNCTION_B, "MF_B")
        write_cache(directory, export, FUNCTION_A, "MF_A")
        code, text = self.run_command(["functions", export.directory, "--functions", directory])
        self.assertEqual(code, 0)
        self.assertEqual(text.count("[reuse]"), 2)
        self.assertNotIn("header to write", text)

    def test_conflicts_and_name_clashes_fail(self):
        export, directory = make_export()
        write_cache(directory, export, FUNCTION_B, "Shared")
        write_cache(directory, export, FUNCTION_A, "Shared")
        code, text = self.run_command(["functions", export.directory, "--functions", directory])
        self.assertEqual(code, 1)
        self.assertIn("shader name 'Shared'", text)

        write_cache(directory, export, FUNCTION_A, "MF_A", header=False)
        self.assertEqual(self.run_command(["functions", export.directory, "--functions", directory])[0], 1)

    def test_the_default_library_is_used_without_the_flag(self):
        export, directory = make_export()
        write_cache(directory, export, FUNCTION_B, "MF_B")
        write_cache(directory, export, FUNCTION_A, "MF_A")
        self.assertIn("[reuse]", self.run_command(["functions", export.directory])[1])


class ScaffoldAssemblyTest(unittest.TestCase):
    ROOT = "void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo) { mo.metallic = MF_A(1.0); }"

    @staticmethod
    def run_command(arguments):
        return FunctionsCommandTest.run_command(arguments)

    def prepare(self):
        export, directory = make_export()
        write_cache(directory, export, FUNCTION_B, "MF_B")
        write_cache(directory, export, FUNCTION_A, "MF_A")
        work = tempfile.mkdtemp()
        root = os.path.join(work, "M.slang")
        with open(root, "w", encoding="utf-8") as handle:
            handle.write(self.ROOT)
        return export, directory, work, root

    def test_library_files_are_put_in_front_of_the_root_source_callee_first(self):
        export, directory, work, root = self.prepare()
        out = os.path.join(work, "spec.json")
        code, _ = self.run_command(["scaffold", export.directory, "--functions", directory, "--source", root, "--out", out])
        self.assertEqual(code, 0)
        with open(out, encoding="utf-8") as handle:
            self.assertEqual(json.load(handle)["materials"][0]["sourceFile"], "spec.slang")
        with open(os.path.join(work, "spec.slang"), encoding="utf-8") as handle:
            combined = handle.read()
        self.assertLess(combined.index("float MF_B("), combined.index("float MF_A("))
        self.assertLess(combined.index("float MF_A("), combined.index("evaluateMaterial"))

    def test_a_missing_stale_or_conflicting_function_stops_the_scaffold(self):
        export, directory, work, root = self.prepare()
        out = os.path.join(work, "spec.json")
        write_cache(directory, export, FUNCTION_B, "MF_B", graph_hash="000000000000")
        code, _ = self.run_command(["scaffold", export.directory, "--functions", directory, "--source", root, "--out", out])
        self.assertEqual(code, 2)
        self.assertFalse(os.path.exists(out))
        self.assertFalse(os.path.exists(os.path.join(work, "spec.slang")))

        os.remove(os.path.join(directory, *library.relative_file(FUNCTION_B).split("/")))
        self.assertEqual(self.run_command(["scaffold", export.directory, "--functions", directory, "--source", root, "--out", out])[0], 2)

    def test_a_source_that_defines_a_library_function_again_is_refused(self):
        export, directory, work, root = self.prepare()
        with open(root, "w", encoding="utf-8") as handle:
            handle.write("float MF_B(float x) { return x; }\n" + self.ROOT)
        code, _ = self.run_command(["scaffold", export.directory, "--functions", directory, "--source", root,
                                    "--out", os.path.join(work, "spec.json")])
        self.assertEqual(code, 2)

    def test_a_material_without_live_functions_still_references_the_single_source_in_place(self):
        export, directory = make_export(live=(), dead=())
        work = tempfile.mkdtemp()
        root = os.path.join(work, "M.slang")
        with open(root, "w", encoding="utf-8") as handle:
            handle.write("void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo) { }")
        out = os.path.join(work, "spec.json")
        self.assertEqual(self.run_command(["scaffold", export.directory, "--functions", directory, "--source", root, "--out", out])[0], 0)
        with open(out, encoding="utf-8") as handle:
            self.assertEqual(json.load(handle)["materials"][0]["sourceFile"], "M.slang")


if __name__ == "__main__":
    unittest.main()
