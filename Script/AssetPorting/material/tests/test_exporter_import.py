import importlib
import os
import sys
import types
import unittest
import unittest.mock

_MATERIAL_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_UE_EXPORT_DIR = os.path.join(os.path.dirname(_MATERIAL_DIR), "ue_export")
sys.path.insert(0, _MATERIAL_DIR)
sys.path.insert(0, _UE_EXPORT_DIR)


class ExporterImportTest(unittest.TestCase):
    def test_importing_the_exporter_recovers_from_stale_cached_modules(self):
        """UE keeps modules imported earlier in the session alive; the exporter must not bind to those."""
        sys.modules["unreal"] = types.ModuleType("unreal")
        try:
            import graph_ir
            import instances
            import params
            saved = graph_ir.INSTANCES_DIRECTORY
            del graph_ir.INSTANCES_DIRECTORY
            for name in ("instances", "params", "export_material_graph"):
                sys.modules.pop(name, None)

            exporter = importlib.import_module("export_material_graph")

            self.assertEqual(exporter.graph_ir.INSTANCES_DIRECTORY, saved)
            self.assertEqual(exporter.instances.INSTANCE_FORMAT, "ue-material-instance")
        finally:
            sys.modules.pop("unreal", None)
            sys.modules.pop("export_material_graph", None)


class VolumeTextureExportTest(unittest.TestCase):
    def test_volume_texture_uses_address_mode_and_dds(self):
        stub = types.ModuleType("unreal")
        stub.AssetExportTask = types.SimpleNamespace

        class Exporter:
            @staticmethod
            def run_asset_export_task(task):
                with open(task.filename, "wb") as handle:
                    handle.write(b"DDS ")
                return True

        stub.Exporter = Exporter
        sys.modules["unreal"] = stub
        try:
            exporter = importlib.import_module("ExportMaterialGraphV2")
            properties = {
                "srgb": False, "compression_settings": "TC_DEFAULT", "compression_no_alpha": False,
                "flip_green_channel": False, "address_mode": "TA_WRAP", "filter": "TF_DEFAULT",
                "mip_gen_settings": "TMGS_FROM_TEXTURE_GROUP", "lod_group": "TEXTUREGROUP_WORLD",
            }
            texture = types.SimpleNamespace(
                get_class=lambda: types.SimpleNamespace(get_name=lambda: "VolumeTexture"),
                get_editor_property=lambda name: properties[name],
            )
            info = exporter._texture_info(texture)
            self.assertEqual((info["dimension"], info["addressX"], info["addressY"], info["addressZ"]),
                             ("3d", "TA_WRAP", "TA_WRAP", "TA_WRAP"))
            import tempfile
            with tempfile.TemporaryDirectory() as staging:
                path = exporter._export_texture_source("/Game/T/T_Volume", texture, staging)
                self.assertTrue(path.endswith(".dds"))
        finally:
            sys.modules.pop("unreal", None)
            sys.modules.pop("ExportMaterialGraphV2", None)


class ExporterWriteTest(unittest.TestCase):
    def test_exporting_with_instances_collects_parameters_and_writes_the_directory(self):
        import tempfile
        from unittest import mock

        from test_pipeline import simple_material

        stub = types.ModuleType("unreal")
        stub.SystemLibrary = types.SimpleNamespace(get_engine_version=lambda: "5.x")
        stub.Paths = types.SimpleNamespace(project_saved_dir=lambda: tempfile.mkdtemp())
        stub.log = lambda message: None
        sys.modules["unreal"] = stub
        try:
            exporter = importlib.import_module("ExportMaterialGraphV2")
            instance = types.SimpleNamespace(get_path_name=lambda: "/Game/MI/MI_A.MI_A")
            directory = tempfile.mkdtemp()
            with mock.patch.multiple(
                    exporter,
                    _value_types=lambda material: (None, {"available": False}),
                    _graph_semantics=lambda material: simple_material(),
                    _collect_functions=lambda root, value_types: ({}, {}),
                    _collect_textures=lambda graphs, overrides, staging: ({}, {}),
                    _hlsl=lambda material: {"error": "none"},
                    _bridge=lambda: types.SimpleNamespace(get_bridge_version=lambda: 2),
                    _instance_document=lambda item, root_path, parameters: {"owner": item.get_path_name(), "texture": {}}):
                self.assertEqual(exporter._export(object(), [instance], directory), directory)
            self.assertTrue(os.path.isfile(os.path.join(directory, "Material.json")))
            self.assertTrue(os.path.isfile(os.path.join(directory, "Instances", "MI_A.json")))
        finally:
            sys.modules.pop("unreal", None)
            sys.modules.pop("ExportMaterialGraphV2", None)


class FakeAsset:
    def __init__(self, kind, path, root=None):
        self.kind, self.path, self.root = kind, path, root

    def get_class(self):
        return types.SimpleNamespace(get_name=lambda: self.kind)

    def get_path_name(self):
        return self.path


class ExporterBatchTest(unittest.TestCase):
    def setUp(self):
        self.selection = []
        self.assets = {}
        stub = types.ModuleType("unreal")
        stub.EditorUtilityLibrary = types.SimpleNamespace(get_selected_assets=lambda: list(self.selection))
        stub.load_asset = lambda path: self.assets[path]
        sys.modules["unreal"] = stub
        self.exporter = importlib.import_module("ExportMaterialGraphV2")
        self.calls = []
        self.failing = {}

        def fake_export(root, instance_assets, output_directory):
            self.calls.append((root.path, [item.path for item in instance_assets], output_directory))
            if root.path in self.failing:
                raise self.failing[root.path]
            return f"dir/{root.path}"

        self.patches = [
            unittest.mock.patch.object(self.exporter, "_export", fake_export),
            unittest.mock.patch.object(self.exporter, "_instance_chain", lambda instance: ([], instance.root)),
        ]
        for patch in self.patches:
            patch.start()
        self.m1, self.m2 = FakeAsset("Material", "/Game/M1"), FakeAsset("Material", "/Game/M2")
        self.i1 = FakeAsset("MaterialInstanceConstant", "/Game/I1", self.m1)
        self.i2 = FakeAsset("MaterialInstanceConstant", "/Game/I2", self.m2)
        self.i3 = FakeAsset("MaterialInstanceConstant", "/Game/I3", self.m2)

    def tearDown(self):
        for patch in self.patches:
            patch.stop()
        sys.modules.pop("unreal", None)
        sys.modules.pop("ExportMaterialGraphV2", None)

    def test_a_mixed_selection_exports_each_root_once_with_its_selected_instances(self):
        self.selection = [self.i3, self.m1, self.i1, self.i2]
        result = self.exporter.export_selected()
        self.assertEqual(self.calls, [("/Game/M1", ["/Game/I1"], ""), ("/Game/M2", ["/Game/I3", "/Game/I2"], "")])
        self.assertEqual(result, ["dir//Game/M1", "dir//Game/M2"])

    def test_a_selected_material_alone_exports_without_instances(self):
        self.selection = [self.m1, self.m2]
        self.exporter.export_selected()
        self.assertEqual(self.calls, [("/Game/M1", [], ""), ("/Game/M2", [], "")])

    def test_a_selected_instance_pulls_in_its_root_and_duplicates_collapse(self):
        self.selection = [self.i1, self.i1]
        self.exporter.export_selected()
        self.assertEqual(self.calls, [("/Game/M1", ["/Game/I1"], "")])

    def test_one_failing_root_does_not_stop_the_others_and_is_reported(self):
        self.failing = {"/Game/M2": ValueError("bad graph")}
        self.selection = [self.m1, self.m2, FakeAsset("Material", "/Game/M3")]
        with self.assertRaises(RuntimeError) as context:
            self.exporter.export_selected()
        self.assertEqual([call[0] for call in self.calls], ["/Game/M1", "/Game/M2", "/Game/M3"])
        self.assertIn("1 of 3", str(context.exception))
        self.assertIn("/Game/M2: bad graph", str(context.exception))

    def test_a_single_root_keeps_its_original_error(self):
        self.failing = {"/Game/M1": ValueError("bad graph")}
        self.selection = [self.m1]
        with self.assertRaises(ValueError):
            self.exporter.export_selected()

    def test_unsupported_and_empty_selections_are_rejected(self):
        with self.assertRaises(TypeError):
            self.exporter.export_selected()
        self.selection = [self.m1, FakeAsset("MaterialFunction", "/Game/F")]
        with self.assertRaises(TypeError) as context:
            self.exporter.export_selected()
        self.assertIn("/Game/F (MaterialFunction)", str(context.exception))
        self.assertEqual(self.calls, [])

    def test_output_directory_is_only_accepted_for_a_single_root(self):
        self.selection = [self.m1, self.m2]
        with self.assertRaises(ValueError):
            self.exporter.export_selected("out")
        self.selection = [self.i1]
        self.exporter.export_selected("out")
        self.assertEqual(self.calls, [("/Game/M1", ["/Game/I1"], "out")])

    def test_materials_and_instances_can_be_given_by_path(self):
        self.assets = {"/Game/M1": self.m1, "/Game/M2": self.m2, "/Game/I3": self.i3}
        self.exporter.export_materials(["/Game/M1", "/Game/M2"])
        self.exporter.export_material_instances(["/Game/I3"])
        self.assertEqual(self.calls, [("/Game/M1", [], ""), ("/Game/M2", [], ""), ("/Game/M2", ["/Game/I3"], "")])
        with self.assertRaises(TypeError):
            self.exporter.export_materials(["/Game/I3"])


if __name__ == "__main__":
    unittest.main()
