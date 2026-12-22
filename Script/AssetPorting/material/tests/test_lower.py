import contextlib
import io
import os
import re
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import graph_ir
import lower
import mgx
import test_attributes
import test_library
from rules import Rulebook
from test_pipeline import bridge_graph, expression, pin, source
from test_trace import FunctionTraceTest, load, material_export
from test_scaffold import MATERIAL_DEFAULTS

RULEBOOK = Rulebook.load_default()
NODE_REFERENCE = re.compile(r"\b([A-Za-z0-9]+_\d+)\b")


def lowered(export, graph="Material", **options):
    return lower.lower_graph(export, RULEBOOK, graph, **options)


def definitions(lines):
    return [match.group(1) for line in lines if (match := re.match(r"^(\w+) = ", line))]


def simple_export(expressions, outputs, **extra):
    return load(bridge_graph(expressions, outputs=outputs, materialDefaults=dict(MATERIAL_DEFAULTS), **extra))


class OrderTest(unittest.TestCase):
    def test_every_line_reads_only_lines_above_it_and_defines_a_node_once(self):
        export = load(material_export())
        lines = lowered(export)
        ids = set(export.graphs["Material"].nodes)
        defined = set()
        for line in lines:
            match = re.match(r"^(\w+) = (.*)", line)
            if not match:
                continue
            for reference in set(NODE_REFERENCE.findall(match.group(2))) & ids:
                self.assertIn(reference, defined, line)
            self.assertNotIn(match.group(1), defined)
            defined.add(match.group(1))

    def test_a_node_shared_by_two_outputs_is_defined_under_the_first_one_only(self):
        lines = lowered(load(material_export()))
        names = definitions(lines)
        self.assertEqual(len(names), len(set(names)))
        self.assertLess(lines.index("# BaseColor"), lines.index("# Emissive"))
        self.assertEqual([line for line in lines if line.startswith("[")], [
            "[BaseColor] = Add_5", "[Emissive] = Panner_6"])

    def test_unknown_targets_are_rejected_with_the_list_of_outputs(self):
        with self.assertRaises(lower.TraceError) as context:
            lowered(load(material_export()), targets=["Nope"])
        self.assertIn("BaseColor", str(context.exception))

    def test_a_node_id_is_a_valid_target(self):
        lines = lowered(load(material_export()), targets=["Multiply_2"])
        self.assertEqual(definitions(lines)[-1], "Multiply_2")


class LineContentTest(unittest.TestCase):
    def test_parameters_show_name_default_and_group(self):
        text = "\n".join(lowered(load(material_export())))
        self.assertIn('ScalarParameter_0 = ScalarParameter "Strength" default=0.5 group="Surface"', text)

    def test_unconnected_pins_show_the_value_the_engine_will_use(self):
        text = "\n".join(lowered(load(material_export())))
        self.assertIn("Coordinate=TextureCoordinate[1]", text)
        self.assertIn("Time=builtin GameTime", text)

    def test_literals_and_masks_show_their_effective_values_not_only_the_changed_ones(self):
        defaults = {"/Script/Engine.MaterialExpressionConstant": {"R": 0},
                    "/Script/Engine.MaterialExpressionComponentMask": {"R": False, "G": False, "B": False, "A": False}}
        export = simple_export(
            [expression("Constant_0"),
             expression("ComponentMask_1", [pin(0, "Input", source=source("Constant_0"))], properties={"G": True})],
            {"BaseColor": source("ComponentMask_1")}, classDefaults=defaults)
        text = "\n".join(lowered(export))
        self.assertIn('Constant_0 = Constant {"R":0}', text)
        self.assertIn('ComponentMask_1 = ComponentMask {"R":false,"G":true,"B":false,"A":false}(Input=Constant_0)', text)

    def test_a_pin_that_is_unconnected_and_means_nothing_is_left_out(self):
        text = "\n".join(lowered(test_attributes.default_export()))
        make = next(line for line in text.splitlines() if line.startswith("MakeMaterialAttributes_2 = "))
        self.assertEqual(make, "MakeMaterialAttributes_2 = MakeMaterialAttributes(BaseColor=Constant_0, Roughness=Constant_0)")

    def test_a_named_reroute_points_at_its_declaration_which_comes_first(self):
        lines = lowered(load(material_export()))
        usage = next(line for line in lines if line.startswith("NamedRerouteUsage_4 = "))
        self.assertIn("declaration=NamedRerouteDeclaration_3", usage)
        names = definitions(lines)
        self.assertLess(names.index("NamedRerouteDeclaration_3"), names.index("NamedRerouteUsage_4"))

    def test_comments_and_comment_boxes_are_kept(self):
        text = "\n".join(lowered(load(material_export())))
        self.assertIn('[in "Surface"]', text)

    def test_custom_code_follows_its_line_and_the_inputs_list_is_not_repeated(self):
        export = simple_export(
            [expression("Constant_0", properties={"R": 1.0}),
             expression("Custom_1", [pin(0, "A", source=source("Constant_0"))],
                        properties={"Code": "return A;\nmore();", "OutputType": "CMOT_Float1", "Inputs": [{"InputName": "A"}]})],
            {"BaseColor": source("Custom_1")})
        lines = lowered(export)
        index = next(i for i, line in enumerate(lines) if line.startswith("Custom_1 = "))
        self.assertNotIn("Inputs", lines[index])
        self.assertIn("CMOT_Float1", lines[index])
        self.assertEqual(lines[index + 1:index + 3], ["    | return A;", "    | more();"])


class SwitchTest(unittest.TestCase):
    @staticmethod
    def export():
        return simple_export(
            [expression("Constant_1", properties={"R": 1.0}), expression("Constant_2", properties={"R": 2.0}),
             expression("StaticSwitchParameter_3", [dict(pin(0, "A", source=source("Constant_1")), name="True"),
                                                    dict(pin(1, "B", source=source("Constant_2")), name="False")],
                        properties={"ParameterName": "Flag", "DefaultValue": False})],
            {"BaseColor": source("StaticSwitchParameter_3")})

    def test_both_branches_are_kept_until_the_switch_is_folded(self):
        names = definitions(lowered(self.export()))
        self.assertIn("Constant_1", names)
        self.assertIn("Constant_2", names)

    def test_a_folded_switch_keeps_only_the_chosen_branch(self):
        lines = lowered(self.export(), overrides={"Flag": True})
        text = "\n".join(lines)
        self.assertIn("folded to the True branch", text)
        self.assertIn("-> Constant_1", text)
        self.assertNotIn("Constant_2", definitions(lines))
        self.assertIn("# static switches folded: Flag=True", text)
        self.assertNotIn("Constant_1", definitions(lowered(self.export(), fold_defaults=True)))

    def test_a_constant_switch_shows_only_the_chosen_input(self):
        export = test_attributes.default_export()
        lines = lowered(export, test_attributes.FUNCTION)
        text = "\n".join(lines)
        self.assertIn("choose Normal", text)
        self.assertNotIn("MakeMaterialAttributes_1", definitions(lines))


class FunctionTest(unittest.TestCase):
    def test_call_pins_show_the_callee_default_and_the_function_is_lowered_with_its_inputs(self):
        export = FunctionTraceTest().export()
        material = "\n".join(lowered(export))
        self.assertIn("function=MF_Uv", material)
        self.assertIn("UVs (V2)=function default: TextureCoordinate_0", material)
        self.assertIn("Strict (S)=unconnected; the function requires input 'Strict'", material)
        function = "\n".join(lowered(export, "/Game/F/MF_Uv.MF_Uv"))
        self.assertIn('FunctionInput_2 = FunctionInput "UVs" (Vector2) has default', function)
        self.assertIn('FunctionOutput_6 = FunctionOutput "Result"', function)

    def test_a_material_attributes_chain_ends_in_the_attributes_output(self):
        lines = lowered(test_attributes.default_export())
        self.assertEqual(lines[-1], "[MaterialAttributes] = MaterialFunctionCall_3")
        self.assertNotIn("Constant_9", definitions(lines))


class ExportFilesTest(unittest.TestCase):
    def test_the_material_and_every_live_function_get_a_file_and_dead_ones_do_not(self):
        export, _ = test_library.make_export()
        directory = os.path.join(tempfile.mkdtemp(), "lowered")
        written = dict(lower.lower_export(export, RULEBOOK, directory))
        self.assertEqual(sorted(written), ["Functions/MF_A.txt", "Functions/MF_B.txt", "Material.txt"])
        for relative, count in written.items():
            with open(os.path.join(directory, *relative.split("/")), encoding="utf-8") as handle:
                self.assertEqual(len(handle.read().splitlines()), count)
        self.assertFalse(os.path.exists(os.path.join(directory, "Functions", "MF_Dead.txt")))

    def test_files_from_an_earlier_run_are_replaced_and_other_files_are_kept(self):
        export, _ = test_library.make_export()
        directory = tempfile.mkdtemp()
        os.makedirs(os.path.join(directory, "Functions"))
        for name in (os.path.join("Functions", "Old.txt"), "Material.txt", "notes.md"):
            with open(os.path.join(directory, name), "w", encoding="utf-8") as handle:
                handle.write("old")
        lower.lower_export(export, RULEBOOK, directory)
        self.assertFalse(os.path.exists(os.path.join(directory, "Functions", "Old.txt")))
        self.assertTrue(os.path.isfile(os.path.join(directory, "notes.md")))
        with open(os.path.join(directory, "Material.txt"), encoding="utf-8") as handle:
            self.assertNotEqual(handle.read(), "old")

    def test_functions_with_the_same_name_get_different_files(self):
        first, second = "/Game/A/MF.MF", "/Game/B/MF.MF"
        functions = {first: test_library.function_bridge(first), second: test_library.function_bridge(second)}
        export, _ = test_library.make_export(functions, live=(first, second), dead=())
        written = [relative for relative, _ in lower.lower_export(export, RULEBOOK, tempfile.mkdtemp())]
        self.assertEqual(len(set(written)), 3)
        self.assertTrue(any(re.fullmatch(r"Functions/MF_[0-9a-f]{6}\.txt", name) for name in written))


class CommandTest(unittest.TestCase):
    @staticmethod
    def run_command(arguments):
        output, errors = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
            code = mgx.main(arguments)
        return code, output.getvalue(), errors.getvalue()

    def test_the_command_writes_the_files_next_to_the_export_by_default(self):
        export, _ = test_library.make_export()
        code, text, _ = self.run_command(["lower", export.directory])
        self.assertEqual(code, 0)
        self.assertIn("Material.txt", text)
        self.assertTrue(os.path.isfile(os.path.join(export.directory, "lowered", "Material.txt")))

    def test_a_graph_is_printed_instead_of_written(self):
        export, _ = test_library.make_export()
        code, text, _ = self.run_command(["lower", export.directory, "--graph", "MF_A"])
        self.assertEqual(code, 0)
        self.assertIn("FunctionOutput_2", text)
        self.assertFalse(os.path.exists(os.path.join(export.directory, "lowered")))

    def test_bad_switch_arguments_and_unknown_targets_fail(self):
        export, _ = test_library.make_export()
        self.assertEqual(self.run_command(["lower", export.directory, "--set", "Flag"])[0], 64)
        code, _, errors = self.run_command(["lower", export.directory, "--graph", "Material", "--target", "Nope"])
        self.assertEqual(code, 2)
        self.assertIn("Nope", errors)


if __name__ == "__main__":
    unittest.main()
