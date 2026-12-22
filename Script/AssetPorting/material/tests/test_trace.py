import contextlib
import io
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import graph_ir
import mgx
import trace
from rules import Rulebook
from test_library import FUNCTION_A, function_bridge, make_export
from test_pipeline import bridge_graph, expression, pin, source

FUNCTION = "/Game/F/MF_Uv.MF_Uv"
CLASS_DEFAULTS = {
    "/Script/Engine.MaterialExpressionScalarParameter": {"ParameterName": "Param", "DefaultValue": 0, "Group": "None"},
    "/Script/Engine.MaterialExpressionStaticSwitchParameter": {"ParameterName": "Param", "DefaultValue": False, "Group": "None"},
    "/Script/Engine.MaterialExpressionStaticBoolParameter": {"ParameterName": "Param", "DefaultValue": False, "Group": "None"},
    "/Script/Engine.MaterialExpressionNamedRerouteDeclaration": {"Name": "None"},
    "/Script/Engine.MaterialExpressionFunctionInput": {"InputName": "Input", "InputType": "FunctionInput_Vector3",
                                                     "bUsePreviewValueAsDefault": False},
    "/Script/Engine.MaterialExpressionFunctionOutput": {"OutputName": "Result"},
    "/Script/Engine.MaterialExpressionTextureSample": {"SamplerType": "SAMPLERTYPE_Color"},
    "/Script/Engine.MaterialExpressionPanner": {"ConstCoordinate": 0},
}


def material_export(extra=(), outputs=None):
    expressions = [
        expression("ScalarParameter_0", properties={"ParameterName": "Strength", "DefaultValue": 0.5, "Group": "Surface"}),
        expression("StaticSwitchParameter_1", [dict(pin(0, "A", source=source("ScalarParameter_0")), name="True"),
                                               dict(pin(1, "B", default={"property": "ConstB", "value": 0.0}), name="False")],
                   properties={"ParameterName": "Use Strength?"}),
        expression("Multiply_2", [pin(0, "A", source=source("StaticSwitchParameter_1")),
                                  pin(1, "B", source=source("StaticSwitchParameter_1"))]),
        expression("NamedRerouteDeclaration_3", [pin(0, "Input", source=source("ScalarParameter_0"))], properties={"Name": "Shared"}),
        expression("NamedRerouteUsage_4", properties={"Declaration": "/Game/M.M:MaterialExpressionNamedRerouteDeclaration_3"}),
        expression("Add_5", [pin(0, "A", source=source("NamedRerouteUsage_4")), pin(1, "B", source=source("Multiply_2"))]),
        expression("Panner_6", [pin(0, "Coordinate", default={"property": "ConstCoordinate", "value": 1}),
                                pin(1, "Time", implicit=True, required=False, requiresBuiltinDefault=True)]),
        *extra,
    ]
    bridge = bridge_graph(expressions, outputs=outputs or {"BaseColor": source("Add_5"), "Emissive": source("Panner_6")},
                          classDefaults=CLASS_DEFAULTS,
                          comments=[{"text": "Surface", "nodes": ["/Game/M.M:MaterialExpressionAdd_5", "/Game/M.M:MaterialExpressionMultiply_2"],
                                     "membershipSource": "graphWidgetCache"}])
    return bridge


def load(bridge, functions=None):
    directory = tempfile.mkdtemp()
    graph_ir.write_export(directory, graph_ir.build_raw(bridge), functions or {}, {"owner": "/Game/M.M"})
    return graph_ir.load_export(directory)


def tracer(export=None, graph="Material", **options):
    export = export or load(material_export())
    return trace.Tracer(export, Rulebook.load_default(), trace.resolve_graph(export, graph), **options)


class TraceTest(unittest.TestCase):
    def test_pins_swizzles_defaults_and_implicit_values_are_resolved(self):
        text = "\n".join(tracer().trace("Emissive"))
        self.assertIn("Coordinate = TextureCoordinate[1]  (property ConstCoordinate)", text)
        self.assertIn("Time = builtin GameTime", text)

    def test_parameter_headers_show_name_default_and_group(self):
        text = "\n".join(tracer().trace("BaseColor"))
        self.assertIn('ScalarParameter "Strength" default=0.5 group="Surface"', text)

    def test_a_repeated_node_is_expanded_once_and_marked_afterwards(self):
        lines = tracer().trace("BaseColor")
        multiply = [line for line in lines if "Multiply_2" in line]
        self.assertEqual(len(multiply), 1)
        self.assertEqual(sum("StaticSwitchParameter_1" in line and "(above)" in line for line in lines), 1)

    def test_named_reroute_shows_its_name_and_expands_the_declaration(self):
        text = "\n".join(tracer().trace("BaseColor"))
        self.assertIn('NamedRerouteUsage "Shared"', text)
        self.assertIn('(declaration) <- NamedRerouteDeclaration_3 : NamedRerouteDeclaration "Shared"', text)

    def test_group_tags_appear_only_where_the_group_changes(self):
        text = "\n".join(tracer().trace("BaseColor"))
        self.assertEqual(text.count('[in "Surface"]'), 1)

    def test_static_switch_shows_both_branches_until_folded(self):
        text = "\n".join(tracer().trace("BaseColor"))
        self.assertIn('select: parameter "Use Strength?" (default False)', text)
        self.assertIn("A(True) <- ScalarParameter_0", text)
        self.assertIn("B(False) = 0.0  (property ConstB)", text)

        folded = "\n".join(tracer(overrides={"Use Strength?": True}).trace("BaseColor"))
        self.assertIn("(--set)", folded)
        self.assertIn("A(True)", folded)
        self.assertNotIn("B(False)", folded)

        by_shader_name = "\n".join(tracer(overrides={"UseStrength": False}).trace("BaseColor"))
        self.assertIn("B(False)", by_shader_name)
        self.assertNotIn("A(True)", by_shader_name)

        defaults = "\n".join(tracer(fold_defaults=True).trace("BaseColor"))
        self.assertIn("B(False)", defaults)
        self.assertNotIn("A(True)", defaults)

    def test_unknown_targets_and_graphs_list_what_exists(self):
        with self.assertRaises(trace.TraceError) as context:
            tracer().trace("Nope")
        self.assertIn("BaseColor", str(context.exception))
        with self.assertRaises(trace.TraceError):
            trace.resolve_graph(load(material_export()), "Missing")

    def test_a_node_id_is_a_valid_target(self):
        lines = tracer().trace("Multiply_2")
        self.assertTrue(lines[0].startswith("[Multiply_2] <- Multiply_2"))


class FunctionTraceTest(unittest.TestCase):
    @staticmethod
    def function_bridge():
        return bridge_graph(
            [
                expression("TextureCoordinate_0"),
                expression("StaticBool_1", properties={}),
                expression("FunctionInput_2", [pin(0, "Preview", source=source("TextureCoordinate_0", owner=FUNCTION))],
                           properties={"InputName": "UVs", "InputType": "FunctionInput_Vector2", "bUsePreviewValueAsDefault": True}),
                expression("FunctionInput_3", [pin(0, "Preview", source=source("StaticBool_1", owner=FUNCTION))],
                           properties={"InputName": "Vertex", "InputType": "FunctionInput_StaticBool", "bUsePreviewValueAsDefault": True}),
                expression("FunctionInput_4", properties={"InputName": "Strict"}),
                expression("StaticSwitch_5", [pin(0, "A", source=source("FunctionInput_2", owner=FUNCTION)),
                                              pin(1, "B", source=source("FunctionInput_2", owner=FUNCTION)),
                                              pin(2, "Value", source=source("FunctionInput_3", owner=FUNCTION))]),
                expression("FunctionOutput_6", [pin(0, "A", source=source("StaticSwitch_5", owner=FUNCTION))]),
            ],
            owner=FUNCTION, owner_class="/Script/Engine.MaterialFunction", classDefaults=CLASS_DEFAULTS)

    def export(self):
        call = expression("MaterialFunctionCall_8", [pin(0, "UVs (V2)"), pin(1, "Vertex (SB)"), pin(2, "Strict (S)")],
                          outputs=("Result",), properties={"MaterialFunction": FUNCTION})
        material = material_export(extra=[call], outputs={"BaseColor": source("MaterialFunctionCall_8")})
        directory = tempfile.mkdtemp()
        function = graph_ir.build_raw(self.function_bridge())
        graph_ir.write_export(directory, graph_ir.build_raw(material), {FUNCTION: function}, {"owner": "/Game/M.M"})
        return graph_ir.load_export(directory)

    def test_unconnected_call_inputs_resolve_to_the_callee_defaults(self):
        text = "\n".join(tracer(self.export()).trace("BaseColor"))
        self.assertIn("function=MF_Uv outputs=Result", text)
        self.assertIn("UVs (V2) = function default: TextureCoordinate_0 (TextureCoordinate) feeds the input's Preview", text)
        self.assertIn("Strict (S) = unconnected; the function requires input 'Strict'", text)
        self.assertIn("trace --graph MF_Uv", text)

    def test_a_function_is_traced_by_stem_and_by_output_name(self):
        export = self.export()
        lines = tracer(export, graph="MF_Uv").trace("Result")
        self.assertTrue(lines[0].startswith("[Result] <- FunctionOutput_6"))

    def test_a_function_input_selector_folds_to_its_default_or_an_override(self):
        export = self.export()
        undecided = "\n".join(tracer(export, graph=FUNCTION).trace("Result"))
        self.assertIn('function input "Vertex", decided at each call site', undecided)

        defaults = "\n".join(tracer(export, graph=FUNCTION, fold_defaults=True).trace("Result"))
        self.assertIn('function input "Vertex", its default False', defaults)

        overridden = "\n".join(tracer(export, graph=FUNCTION, overrides={"Vertex": True}).trace("Result"))
        self.assertIn('function input "Vertex" = True (--set)', overridden)
        self.assertIn("folded to the True branch", overridden)


class AmbiguousFunctionTraceTest(unittest.TestCase):
    FIRST = "/A/MF_Uv.MF_Uv"
    SECOND = "/B/MF_Uv.MF_Uv"

    def export(self):
        functions = {path: function_bridge(path) for path in (self.FIRST, self.SECOND)}
        return make_export(functions, live=(self.FIRST, self.SECOND), dead=())[0]

    def test_call_lines_show_the_full_path_only_when_the_stem_is_ambiguous(self):
        text = "\n".join(tracer(self.export()).trace("BaseColor"))
        self.assertIn(f"function={self.FIRST}", text)
        self.assertIn(f"trace --graph {self.SECOND}", text)

        unique = make_export(live=(FUNCTION_A,))[0]
        self.assertIn("function=MF_A ", "\n".join(tracer(unique).trace("BaseColor")))

    def test_an_ambiguous_stem_lists_the_candidate_paths_and_a_path_resolves(self):
        export = self.export()
        with self.assertRaises(trace.TraceError) as context:
            trace.resolve_graph(export, "MF_Uv")
        self.assertIn(self.FIRST, str(context.exception))
        self.assertIn(self.SECOND, str(context.exception))
        self.assertEqual(trace.resolve_graph(export, self.SECOND), self.SECOND)

    def test_unknown_graphs_list_ambiguous_functions_by_path(self):
        with self.assertRaises(trace.TraceError) as context:
            trace.resolve_graph(self.export(), "Nope")
        self.assertIn(self.FIRST, str(context.exception))

    def test_the_command_header_names_the_function_by_path_when_ambiguous(self):
        export = self.export()
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            code = mgx.main(["trace", export.directory, "--graph", self.FIRST])
        self.assertEqual(code, 0)
        self.assertIn(f"=== {self.FIRST} / Result ===", output.getvalue())


if __name__ == "__main__":
    unittest.main()
