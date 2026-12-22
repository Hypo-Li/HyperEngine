"""Mechanical slang drafts of the material and of the functions it calls; whatever a rule cannot decide is left as TODO(mgx)."""

from __future__ import annotations

import math
import os
import re
import struct
from dataclasses import dataclass, field
from typing import Any, Callable, Dict, List, Optional, Tuple

import library
from graph_ir import MATERIAL_LABEL, Export, active_outputs, unique_stems
from lower import Lowerer
from params import collect_parameters, node_prop, sanitize_name, sanitize_parameter_name
from rules import Rulebook, chosen_pin

TODO = "TODO(mgx)"
NOTE = "NOTE(mgx)"

_TYPES = {1: "float", 2: "float2", 3: "float3", 4: "float4"}
_WIDTHS = {name: width for width, name in _TYPES.items()}
_VALUE_TYPE = {"Float1": "float", "Float2": "float2", "Float3": "float3", "Float4": "float4"}
_INPUT_TYPES = {"FunctionInput_Scalar": "float", "FunctionInput_Vector2": "float2", "FunctionInput_Vector3": "float3",
                "FunctionInput_Vector4": "float4", "FunctionInput_StaticBool": "bool", "FunctionInput_Bool": "bool",
                "FunctionInput_MaterialAttributes": "MaterialOutput", "FunctionInput_Texture2D": "texture"}
_OUTPUT_TYPES = {"CMOT_Float1": "float", "CMOT_Float2": "float2", "CMOT_Float3": "float3", "CMOT_Float4": "float4"}
_CALL_LABEL_SUFFIX = re.compile(r"^(.*) \([A-Za-z0-9]+\)$")
_ATOM = re.compile(r"^[A-Za-z_][\w.]*(\[\w+\])?$|^\d[\w.]*$")

# MaterialOutput field and type of each UE attribute; the first eight are always assigned (UE's defaults) when a bundle is built.
_FIELDS = {
    "BaseColor": ("baseColor", "float3", "float3(0.0, 0.0, 0.0)"), "Metallic": ("metallic", "float", "0.0"),
    "Specular": ("specular", "float", "0.5"), "Roughness": ("roughness", "float", "0.5"),
    "EmissiveColor": ("emissive", "float3", "float3(0.0, 0.0, 0.0)"), "Opacity": ("opacity", "float", "1.0"),
    "OpacityMask": ("opacity", "float", "1.0"), "Normal": ("normal", "float3", "float3(0.0, 0.0, 1.0)"),
    "AmbientOcclusion": ("occlusion", "float", "1.0"),
    "Anisotropy": ("anisotropy", "float", ""), "Tangent": ("anisotropyTangent", "float3", ""),
    "ClearCoat": ("clearCoat", "float", ""), "ClearCoatRoughness": ("clearCoatRoughness", "float", ""),
    "SubsurfaceColor": ("sheenColor", "float3", ""),
}
_SHADING_MODELS = {"MSM_Unlit": "Unlit", "MSM_DefaultLit": "Standard", "MSM_ClearCoat": "Clear_Coat", "MSM_Cloth": "Sheen"}
_MI_FIELDS = {
    "normalWS": "float3", "tangentWS": "float4", "color": "float4", "viewDirWS": "float3", "time": "float",
    "frameIndex": "uint", "timeWrapCount": "uint", "positionRWS": "float4", "pixelPosition": "float3", "viewportSize": "float2",
    "cloudAltitudeKm": "float", "cloudAltitudeInLayerKm": "float", "cloudNormalizedAltitude": "float", "cloudShadowSampleDistance": "float",
    "relativeWorldToObject": "float3x4", "twoSidedSign": "float", "instanceIndex": "uint", "subInstanceIndex": "uint",
}
_MI_READ = re.compile(r"\bmi\.(texCoords\[(\d)\]|\w+)")
_RESERVED = re.compile(r"^(vector|matrix|input|output|texture|sampler|half|double|in|out|inout|(float|int|uint|bool)\d?(x\d)?)$")
_COMMENT_OR_NAME = re.compile(r"//[^\n]*|/\*.*?\*/|[A-Za-z_]\w*", re.S)
_BASE_ATTRIBUTES = ("BaseColor", "Metallic", "Specular", "Roughness", "EmissiveColor", "Opacity", "Normal", "AmbientOcclusion")
_LOCAL_POSITION = ("mul(mi.positionRWS.xyz, (float3x3)mi.relativeWorldToObject) + float3("
                   "mi.relativeWorldToObject[0].w, mi.relativeWorldToObject[1].w, mi.relativeWorldToObject[2].w)")


def _lower_lead(word: str) -> str:
    if re.fullmatch(r"[A-Z]+s", word):
        return word.lower()
    run = re.match(r"[A-Z]+", word)
    if run is None:
        return word
    if len(run.group(0)) == len(word):
        return word.lower()
    cut = max(len(run.group(0)) - 1, 1)
    return word[:cut].lower() + word[cut:]


def camel(name: str) -> str:
    """lowerCamelCase of a UE name or node id: Multiply_3 -> multiply3, UVs -> uvs, HQEdgeComparison -> hqEdgeComparison."""
    parts = [part for part in name.split("_") if part]
    if not parts:
        return name
    result = ("_" if name.startswith("_") else "") + _lower_lead(parts[0]) + "".join(part[0].upper() + part[1:] for part in parts[1:])
    return result + "Value" if _RESERVED.match(result) else result


def _is_call(text: str) -> bool:
    """`name(...)` whose first parenthesis closes at the very end, so it is one term."""
    match = re.match(r"[A-Za-z_]\w*\(", text)
    if match is None or not text.endswith(")"):
        return False
    depth = 0
    for index in range(match.end() - 1, len(text)):
        depth += text[index] == "("
        depth -= text[index] == ")"
        if depth == 0:
            return index == len(text) - 1
    return False


def number(value: Any) -> str:
    """A float literal that round-trips through a 32-bit float with as few digits as possible."""
    value = float(value)
    if value == int(value) and abs(value) < 1e7:
        return f"{int(value)}.0"
    single = struct.unpack("f", struct.pack("f", value))[0]
    for digits in range(1, 10):
        text = f"{single:.{digits}g}"
        if struct.unpack("f", struct.pack("f", float(text)))[0] == single:
            break
    return text if any(mark in text for mark in ".e") else text + ".0"


@dataclass
class Value:
    text: str
    type: Optional[str] = None
    atom: bool = False
    sampler: str = ""

    @property
    def width(self) -> Optional[int]:
        return _WIDTHS.get(self.type or "")

    @property
    def operand(self) -> str:
        return self.text if self.atom or _ATOM.match(self.text) or _is_call(self.text) else f"({self.text})"


@dataclass
class Param:
    name: str
    type: str
    input_name: str


@dataclass
class Signature:
    name: str
    params: List[Param]
    outputs: List[Tuple[str, str, str]] = field(default_factory=list)
    reads: List[str] = field(default_factory=list)
    struct: str = ""
    library_arity: Optional[int] = None

    @property
    def return_type(self) -> str:
        return self.struct or (self.outputs[0][2] if self.outputs else "float")

    @property
    def arity(self) -> int:
        return len(self.reads) + sum(2 if param.type == "texture" else 1 for param in self.params)


@dataclass
class Context:
    parameters: Dict[str, Any]
    private_textures: Dict[str, str]
    names: Dict[str, str]
    signatures: Dict[str, Signature] = field(default_factory=dict)


@dataclass
class Draft:
    text: str
    todos: int


def count_todos(text: str) -> int:
    """Open points in a draft: every `// TODO(mgx)` line, and a line with only inline markers unless that comment line explains it."""
    count, explained = 0, False
    for line in text.splitlines():
        statement = line.strip().startswith(f"// {TODO}")
        if statement or (TODO in line and not explained):
            count += 1
        explained = statement
    return count


def parameter_name(name: str) -> str:
    """The shader identifier of a UE name, or "" for a name that is only punctuation (UE functions use such inputs as dividers)."""
    try:
        return sanitize_parameter_name(name)
    except ValueError:
        return ""


class Emitter(Lowerer):
    """Walks one graph in dependency order and writes one slang statement per node that needs a local."""

    def __init__(self, export: Export, rulebook: Rulebook, label: str, context: Context) -> None:
        super().__init__(export, rulebook, label)
        self.ctx = context

    def _reset(self) -> None:
        self.defined = set()
        self.group_context = ()
        self.lines: List[str] = []
        self.helpers: List[str] = []
        self.values: Dict[str, List[Value]] = {}
        self.has_select = False
        self.has_units = False
        self.params = self._function_params()

    def draft(self) -> Tuple[Draft, Optional[Signature]]:
        self._reset()
        is_material = self.label == MATERIAL_LABEL
        roots = self._material_roots() if is_material else self._function_roots()
        for _, root in roots:
            for node_id in self._order(root):
                values = self._node_values(node_id)
                if values is not None:
                    self.values[node_id] = values
        text, signature = self._finish_material(roots) if is_material else self._finish_function(roots)
        return Draft(text, count_todos(text)), signature

    def _followed(self, node_id: str) -> List[str]:
        return [] if self.nodes[node_id]["class"] == "FunctionInput" else super()._followed(node_id)

    def _material_roots(self) -> List[Tuple[str, str]]:
        advanced = [("VolumetricAdvancedMaterialOutput", node_id) for node_id, node in self.nodes.items()
                    if node["class"] == "VolumetricAdvancedMaterialOutput"]
        return advanced + [(name, endpoint["from"][0]) for name, endpoint in active_outputs(self.graph).items()]

    def _function_roots(self) -> List[Tuple[str, str]]:
        outputs = [(str(self._prop(node, "OutputName")), node_id) for node_id, node in sorted(self.nodes.items())
                   if node["class"] == "FunctionOutput"]
        return sorted(outputs, key=lambda item: (self._sort_priority(self.nodes[item[1]]), item[0]))

    def _sort_priority(self, node: Dict[str, Any]) -> int:
        value = self._prop(node, "SortPriority")
        return int(value) if isinstance(value, (int, float)) else 0

    def _function_params(self) -> Dict[str, Param]:
        params: Dict[str, Param] = {}
        for node_id, node in sorted(self.nodes.items(), key=lambda item: (self._sort_priority(item[1]), item[0])):
            if node["class"] != "FunctionInput":
                continue
            input_name = str(self._prop(node, "InputName"))
            type_ = _INPUT_TYPES.get(str(self._prop(node, "InputType")), "")
            params[node_id] = Param(camel(parameter_name(input_name)) if parameter_name(input_name) else f"input{len(params)}", type_ or "float", input_name)
            if not type_:
                params[node_id].type = f"/*{TODO}: input type {self._prop(node, 'InputType')}*/float"
        return params

    # ----- values -----

    def _todo(self, message: str) -> Value:
        return Value(f"/*{TODO}: {message}*/0.0", None, True)

    def _literal(self, value: Any) -> Value:
        if isinstance(value, bool):
            return Value("true" if value else "false", "bool", True)
        if isinstance(value, (int, float)):
            return Value(number(value), "float", float(value) >= 0)
        if isinstance(value, list) and 1 <= len(value) <= 4 and all(isinstance(item, (int, float)) for item in value):
            if len(value) == 1:
                return self._literal(value[0])
            return Value(f"{_TYPES[len(value)]}({', '.join(number(item) for item in value)})", _TYPES[len(value)], True)
        return self._todo(f"literal {value!r}")

    def _local(self, node_id: str, text: str, type_: Optional[str]) -> Value:
        comment = self.nodes[node_id].get("comment")
        if comment:
            self.lines.append("// " + " / ".join(comment.replace("\r", "").split("\n")))
        self.lines.append(f"{type_ or 'let'} {node_id} = {text};")
        return Value(node_id, type_, True)

    def _pin_index(self, node_id: str, pin: Any) -> int:
        outputs = self.nodes[node_id]["out"]
        if isinstance(pin, int):
            return pin
        return outputs.index(pin) if pin in outputs else 0

    def _ref(self, source: List[Any], swizzle: str, value_type: str) -> Value:
        node_id, pin = source
        values = self.values.get(node_id)
        if values is None:
            return Value(node_id, None, True)
        index = self._pin_index(node_id, pin)
        value = values[index] if index < len(values) else self._todo(f"{node_id} has no output {pin!r}")
        if swizzle:
            width = len(swizzle)
            if value.width == 1 and width == 1:
                return value
            if swizzle == "rgba"[:width] and value.width in (width, 1 if swizzle == "r" else width):
                return value
            return Value(f"{value.operand}.{swizzle}", _TYPES.get(width), True)
        if value_type and value.type is None and value_type in _VALUE_TYPE:
            return Value(value.text, _VALUE_TYPE[value_type], value.atom)
        return value

    def _entry_value(self, node: Dict[str, Any], entry: Dict[str, Any]) -> Optional[Value]:
        if "from" in entry:
            return self._ref(entry["from"], entry.get("swizzle", ""), entry.get("vt", ""))
        pin_rule = self._rule(node).get("pins", {}).get(entry["pin"], {})
        if "default" in entry:
            value = entry["default"]["value"]
            if pin_rule.get("builtin") == "TextureCoordinate" and pin_rule.get("index") == "$default":
                return Value(f"mi.texCoords[{int(value)}]", "float2", True)
            return self._literal(value)
        if entry.get("implicit"):
            builtin = pin_rule.get("builtin")
            if builtin == "GameTime":
                return Value("mi.time", "float", True)
            if builtin == "VertexNormalWS":
                return Value("mi.normalWS", "float3", True)
            if builtin == "TextureCoordinate":
                return Value(f"mi.texCoords[{pin_rule.get('index', 0)}]", "float2", True)
            if builtin:
                return self._todo(f"builtin {builtin} has no engine input")
            if "prop" in pin_rule:
                return self._literal(self._prop(node, pin_rule["prop"]))
            if "pin" in pin_rule:
                return self._pin(node, pin_rule["pin"], "")
            if pin_rule.get("ignored"):
                return Value("0.0", "float")
            return self._todo(f"implicit pin {entry['pin']} has no rule")
        return None

    def _pin(self, node: Dict[str, Any], name: str, node_id: str) -> Value:
        entry = next((item for item in node["in"] if item["pin"] == name), None)
        if entry is None:
            return self._todo(f"{node_id} has no pin {name}")
        value = self._entry_value(node, entry)
        return value if value is not None else self._todo(f"{node_id} pin {name} is unconnected")

    def _coerce(self, value: Value, type_: Optional[str], what: str) -> str:
        if type_ is None or value.type is None or value.type == type_ or type_ not in _WIDTHS or value.width is None:
            return value.text
        if value.width > _WIDTHS[type_]:
            return f"{value.operand}.{'rgba'[:_WIDTHS[type_]]}"
        if value.width < _WIDTHS[type_] and value.width != 1:
            return f"/*{TODO}: {what} is {value.type}, expected {type_}*/{value.text}"
        return value.text

    def _unsupported_value(self, node: Dict[str, Any], rule: Dict[str, Any]) -> str:
        classes = self.graph.get("classes", {}).get(node["class"], {})
        for name, allowed in rule.get("supportedValues", {}).items():
            value = node["props"].get(name, classes.get(name))
            if value is not None and value not in allowed:
                return f"{name} = {value} is not supported"
        return ""

    def _parameter(self, node: Dict[str, Any]) -> Optional[Any]:
        return self.ctx.parameters.get(str(self._prop(node, "ParameterName")))

    # ----- dispatch -----

    def _node_values(self, node_id: str) -> Optional[List[Value]]:
        node = self.nodes[node_id]
        cls = node["class"]
        rule = self._rule(node)
        kind = rule.get("kind")
        emit = rule.get("emit", {})
        if cls == "VolumetricAdvancedMaterialOutput":
            conservative = next((entry for entry in node["in"] if entry["pin"] == "ConservativeDensity" and "from" in entry), None)
            if conservative:
                value = self._entry_value(node, conservative)
                self.lines.append(f"float4 cloudConservativeDensity = {self._coerce(value, 'float4', 'ConservativeDensity')};")
            else:
                self.lines.append("float4 cloudConservativeDensity = float4(1.0);")
            self.lines.append("mo.conservativeDensity = cloudConservativeDensity.x;")
            self.lines.append("if (mo.conservativeDensity <= 0.0) return;")
            return None
        if kind == "output":
            return None
        if "handler" in emit:
            return getattr(self, "_h_" + emit["handler"])(node_id, node, rule)
        if "expr" in emit:
            return self._h_template(node_id, node, rule)
        handler = {
            "literal": self._h_literal, "alias": self._h_alias, "choose": self._h_choose, "select": self._h_select,
            "call": self._h_call, "custom": self._h_custom, "io": self._h_input, "param": self._h_param,
            "texture": self._h_texture,
        }.get(kind or "")
        if cls in ("MakeMaterialAttributes", "BreakMaterialAttributes"):
            handler = self._h_makeAttributes if cls.startswith("Make") else self._h_breakAttributes
        elif cls in ("TextureObject", "TextureObjectParameter"):
            handler = self._h_textureObject
        elif cls in _BUILTINS:
            handler = getattr(self, _BUILTINS[cls])
        if handler is None:
            self.lines.append(f"// {TODO}: {node_id} is a {cls}, which has no emit rule")
            return None
        return handler(node_id, node, rule)

    # ----- handlers -----

    def _h_template(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        problem = self._unsupported_value(node, rule)
        if problem:
            self.lines.append(f"// {TODO}: {node_id}: {problem}")
            return [self._todo(f"{node_id}: {problem}")]
        emit = rule["emit"]
        template = emit["expr"]
        pins = list(dict.fromkeys(re.findall(r"\{(\w+)\}", template)))
        values = {name: self._pin(node, name, node_id) for name in pins}
        values = {name: Value(f"float({value.text})", "float", True) if value.type == "bool" else value for name, value in values.items()}
        text = re.sub(r"\{(\w+)\}", lambda match: self._placeholder(template, match, values), template)
        return [self._local(node_id, text, self._result_type(emit.get("width", "max"), values))]

    def _h_time(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        if self._prop(node, "bIgnorePause"):
            self.lines.append(f"// {TODO}: {node_id}: time ignoring pause needs an engine input")
            return [self._todo(f"{node_id}: unpaused time")]
        if not self._prop(node, "bOverride_Period"):
            return [Value("mi.time", "float", True)]
        period = self._prop(node, "Period")
        root = self.export.graphs[MATERIAL_LABEL].data
        domain = root.get("materialProps", {}).get("MaterialDomain", root.get("materialDefaults", {}).get("MaterialDomain"))
        if domain != "MD_Volume" or not isinstance(period, (int, float)) or period <= 0:
            self.lines.append(f"// {TODO}: {node_id}: periodic time needs the volume time input and a positive period")
            return [self._todo(f"{node_id}: periodic time")]
        return [self._local(node_id, f"fmod(mi.time + fmod(float(mi.timeWrapCount) * 3600.0, {number(period)}), {number(period)})", "float")]

    def _h_cloudSampleAttribute(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        root = self.export.graphs[MATERIAL_LABEL].data
        domain = root.get("materialProps", {}).get("MaterialDomain", root.get("materialDefaults", {}).get("MaterialDomain"))
        if domain != "MD_Volume":
            self.lines.append(f"// {TODO}: {node_id}: cloud attributes need the volumetric cloud material usage")
            return [self._todo(f"{node_id}: cloud attribute")] * 4
        # UE 的高度和阴影距离为厘米；输入字段分别以公里和米表示。
        return [Value("mi.cloudAltitudeKm * 100000.0", "float"),
                Value("mi.cloudAltitudeInLayerKm * 100000.0", "float"),
                Value("mi.cloudNormalizedAltitude", "float", True),
                Value("mi.cloudShadowSampleDistance * 100.0", "float")]

    def _h_volumetricAdvancedInput(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        if not any(item["class"] == "VolumetricAdvancedMaterialOutput" for item in self.nodes.values()):
            self.lines.append(f"// {TODO}: {node_id}: no volumetric advanced output")
            return [self._todo(f"{node_id}: conservative density")] * 2
        return [Value("cloudConservativeDensity.xyz", "float3", True), Value("cloudConservativeDensity", "float4", True)]

    def _h_curveAtlasRow(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        props = node["props"]
        texture_name = self.ctx.private_textures.get(props.get("Atlas"))
        parameter = self._parameter(node)
        width, height = (props.get(key) for key in ("AtlasWidth", "AtlasHeight"))
        if not texture_name or not parameter or not all(isinstance(value, (int, float)) and value > 0 for value in (width, height)):
            self.lines.append(f"// {TODO}: {node_id}: Curve Atlas texture, row parameter or dimensions are missing")
            return [self._todo(f"{node_id}: Curve Atlas metadata")]
        time = self._pin(node, "InputTime", node_id)
        uv = f"float2(({time.text} * ({number(width)} - 1.0) + 0.5) / {number(width)}, ({parameter.name} + 0.5) / {number(height)})"
        return [self._local(node_id, f"{texture_name}Texture.Sample({texture_name}Sampler, {uv})", "float4")]

    @staticmethod
    def _placeholder(template: str, match: "re.Match[str]", values: Dict[str, Value]) -> str:
        """An argument of a call is written as it is, an operand of an operator is parenthesized unless it is a single term."""
        value = values[match.group(1)]
        is_argument = template[:match.start()].endswith(("(", ", ")) and template[match.end():].startswith((")", ","))
        return value.text if is_argument else value.operand

    @staticmethod
    def _result_type(spec: Any, values: Dict[str, Value]) -> Optional[str]:
        if isinstance(spec, int):
            return _TYPES[spec]
        if spec == "max":
            widths = [value.width for value in values.values()]
            return _TYPES[max(widths)] if widths and all(widths) else None
        return values[spec].type if spec in values and values[spec].width else None

    def _h_literal(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        cls = node["class"]
        if "value" in rule:
            return [self._literal(rule["value"])]
        if cls == "Constant":
            return [self._literal(self._prop(node, "R"))]
        if cls == "StaticBool":
            return [self._literal(bool(self._prop(node, "Value")))]
        if cls == "Constant2Vector":
            red, green = self._prop(node, "R"), self._prop(node, "G")
            return [Value(f"float2({number(red)}, {number(green)})", "float2", True), self._literal(red), self._literal(green)]
        constant = list(self._prop(node, "Constant") or [0, 0, 0, 0])
        if cls == "Constant3Vector":
            return [self._literal(constant[:3]), *(self._literal(item) for item in constant[:3])]
        if cls == "Constant4Vector":
            return [self._literal(constant[:4]), *(self._literal(item) for item in constant[:4]), self._literal(constant[:3])]
        return [self._todo(f"{node_id}: literal {cls}")]

    def _h_shadingModel(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        model = self._prop(node, "ShadingModel") or "MSM_DefaultLit"
        if model not in _SHADING_MODELS:
            self.lines.append(f"// {TODO}: {node_id}: shading model {model} has no engine equivalent")
            return [self._todo(f"{node_id}: shading model {model}")]
        return [Value(f"ShadingModel::{_SHADING_MODELS[model]}", "ShadingModel", True)]

    def _h_param(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        parameter = self._parameter(node)
        if parameter is None:
            self.lines.append(f"// {TODO}: {node_id}: parameter {self._prop(node, 'ParameterName')!r} is not in the parameter list")
            return [self._todo(f"{node_id}: unknown parameter")]
        name = parameter.name
        kind = rule.get("paramType")
        if kind == "float":
            return [Value(name, "float", True)]
        if kind == "bool":
            return [Value(name, "bool", True)]
        if kind == "vector":
            if parameter.reads_alpha:
                vector = Value(name, "float4", True)
                return [Value(f"{name}.rgb", "float3", True), *(Value(f"{name}.{channel}", "float", True) for channel in "rgba"), vector]
            return [Value(name, "float3", True), *(Value(f"{name}.{channel}", "float", True) for channel in "rgb"),
                    self._todo(f"{node_id}: alpha of {name}"), self._todo(f"{node_id}: RGBA of {name}")]
        return [self._todo(f"{node_id}: parameter type {kind}")]

    def _texture_names(self, node: Dict[str, Any]) -> Optional[Tuple[str, str]]:
        rule = self._rule(node)
        if rule.get("paramType") == "texture2d":
            parameter = self._parameter(node)
            return (f"{parameter.name}Texture", f"{parameter.name}Sampler") if parameter else None
        connected = next((entry for entry in node["in"] if entry["pin"] == "TextureObject" and "from" in entry), None)
        if connected is not None:
            value = self._ref(connected["from"], "", "")
            return (value.text, value.sampler) if value.type == "texture" else None
        path = self._prop(node, "Texture")
        name = self.ctx.private_textures.get(path) if isinstance(path, str) else None
        return (f"{name}Texture", f"{name}Sampler") if name else None

    def _h_texture(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        mip = self._prop(node, "MipValueMode")
        if mip not in (None, "TMVM_None", "TMVM_MipBias", "TMVM_MipLevel"):
            self.lines.append(f"// {TODO}: {node_id}: mip value mode {mip}")
            return [self._todo(f"{node_id}: mip mode")]
        names = self._texture_names(node)
        if names is None:
            self.lines.append(f"// {TODO}: {node_id}: texture {self._prop(node, 'Texture')!r} has no shader name")
            return [self._todo(f"{node_id}: texture name")]
        uv = self._pin(node, "Coordinates", node_id)
        if mip == "TMVM_MipLevel":
            level = self._pin(node, "MipValue", node_id)
            call = f"{names[0]}.SampleLevel({names[1]}, {uv.text}, {level.text})"
        elif mip == "TMVM_MipBias":
            bias = self._pin(node, "MipValue", node_id)
            call = f"{names[0]}.SampleBias({names[1]}, {uv.text}, {bias.text})"
        else:
            call = f"{names[0]}.Sample({names[1]}, {uv.text})"
        if self._prop(node, "SamplerType") == "SAMPLERTYPE_Normal":
            normal = self._local(node_id, f"Material::unpackNormal({call}.xy)", "float3")
            return [normal, Value(f"{node_id}.r", "float", True), Value(f"{node_id}.g", "float", True),
                    Value(f"{node_id}.b", "float", True), self._todo(f"{node_id}: alpha of a normal map"),
                    self._todo(f"{node_id}: RGBA of a normal map")]
        sample = self._local(node_id, call, "float4")
        return [Value(f"{node_id}.rgb", "float3", True), Value(f"{node_id}.r", "float", True), Value(f"{node_id}.g", "float", True),
                Value(f"{node_id}.b", "float", True), Value(f"{node_id}.a", "float", True), sample]

    def _h_textureObject(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        names = self._texture_names(node)
        if names is None:
            self.lines.append(f"// {TODO}: {node_id}: texture object has no shader name")
            return [self._todo(f"{node_id}: texture name")]
        return [Value(names[0], "texture", True, names[1])]

    def _h_fontSample(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        parameter = self._parameter(node)
        if parameter is None:
            font_path = self._prop(node, "Font")
            parameter = next(
                (p for p in self.ctx.parameters.values()
                 if p.kind == "font" and (not isinstance(font_path, str) or p.font == font_path)),
                None,
            )
        if parameter is None:
            self.lines.append(f"// {TODO}: {node_id}: font {self._prop(node, 'Font')!r} has no shader parameter")
            return [self._todo(f"{node_id}: font parameter")]
        name = parameter.name
        dist = self._local(
            node_id,
            f"Material::sampleFontDistance({name}Texture, {name}Sampler, mi.texCoords[2].x, mi.texCoords[0], {name}SdfType)",
            "float",
        )
        return [
            Value(f"float3({dist.text})", "float3"),
            dist,
            dist,
            dist,
            dist,
            Value(f"float4({dist.text})", "float4"),
        ]

    def _h_vertexColor(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        return [
            Value("mi.color.rgb", "float3", True),
            Value("mi.color.r", "float", True),
            Value("mi.color.g", "float", True),
            Value("mi.color.b", "float", True),
            Value("mi.color.a", "float", True),
            Value("mi.color", "float4", True),
        ]

    def _h_alias(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        if node["class"] == "NamedRerouteUsage":
            declaration = node["props"].get("Declaration", {}).get("ref")
            values = self.values.get(declaration)
            return values[:1] if values else [self._todo(f"{node_id}: declaration {declaration}")]
        source = next((entry for entry in node["in"] if "from" in entry), None)
        if source is None:
            return [self._todo(f"{node_id}: unconnected")]
        return [self._entry_value(node, source)]

    def _h_choose(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        entry = next((item for item in node["in"] if item["pin"] == chosen_pin(node, rule)), None)
        value = self._entry_value(node, entry) if entry else None
        return [value if value is not None else self._todo(f"{node_id}: the chosen input is unconnected")]

    def _h_select(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        self.has_select = True
        if rule.get("param"):
            parameter = self._parameter(node)
            if parameter is None:
                return [self._todo(f"{node_id}: unknown parameter")]
            condition = Value(parameter.name, "bool", True)
        else:
            condition = self._pin(node, rule["cond"], node_id)
        true_value, false_value = self._pin(node, rule["true"], node_id), self._pin(node, rule["false"], node_id)
        type_ = true_value.type if true_value.type == false_value.type else self._result_type("max", {"a": true_value, "b": false_value})
        return [self._local(node_id, f"{condition.operand} ? {true_value.operand} : {false_value.operand}", type_)]

    def _h_input(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        param = self.params[node_id]
        if param.type == "texture":
            return [Value(param.name, "texture", True, param.name + "Sampler")]
        return [Value(param.name, param.type, True)]

    @staticmethod
    def _input_name(entry: Dict[str, Any]) -> str:
        match = _CALL_LABEL_SUFFIX.match(entry["pin"])
        return match.group(1) if match else entry["pin"]

    def _callee_default(self, path: str, param: Param) -> Optional[Value]:
        callee = self.export.graphs.get(path)
        if callee is None:
            return None
        data = callee.data
        for node_id, node in data["nodes"].items():
            if node["class"] != "FunctionInput" or str(node_prop(data, node, "InputName")) != param.input_name:
                continue
            if not node_prop(data, node, "bUsePreviewValueAsDefault"):
                return None
            preview = next((entry for entry in node["in"] if entry["pin"] == "Preview"), None)
            if preview is None:
                return None
            if "default" in preview:
                value = preview["default"]["value"]
                if isinstance(value, list):
                    width = _WIDTHS.get(param.type, 1)
                    return self._literal(value[0] if param.type == "bool" else value[:width])
                return self._literal(value)
            if "from" in preview and not data["nodes"][preview["from"][0]]["in"]:
                sub = Emitter(self.export, self.rulebook, path, self.ctx)
                sub._reset()
                values = sub._node_values(preview["from"][0])
                if values is not None and not sub.lines:
                    return values[sub._pin_index(preview["from"][0], preview["from"][1])]
        return None

    def _h_call(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        path = node["props"].get("MaterialFunction", "")
        signature = self.ctx.signatures.get(path)
        if signature is None:
            self.lines.append(f"// {TODO}: {node_id}: function {path!r} has no draft")
            return [self._todo(f"{node_id}: function")]
        if signature.library_arity is not None and signature.library_arity != signature.arity:
            self.lines.append(f"// {TODO}: {node_id}: the library file of {signature.name} takes {signature.library_arity} "
                              f"parameters, this call passes {signature.arity}")
        arguments: List[str] = [f"mi.{item}" for item in signature.reads]
        for param in signature.params:
            entry = next((item for item in node["in"] if self._input_name(item) == param.input_name), None)
            value = self._entry_value(node, entry) if entry is not None else None
            if value is None:
                value = self._callee_default(path, param)
            if value is None:
                self.lines.append(f"// {TODO}: {node_id}: input {param.input_name!r} of {signature.name} is unconnected and has no default")
                value = self._todo(f"{node_id}: {param.input_name}")
            if param.type == "texture":
                arguments += [value.text, value.sampler or value.text + "Sampler"]
            else:
                arguments.append(self._coerce(value, param.type, f"{node_id} input {param.input_name}"))
        call = f"{signature.name}({', '.join(arguments)})"
        if not signature.struct:
            return [self._local(node_id, call, signature.return_type)]
        result = self._local(node_id, call, signature.struct)
        fields = {ue_name: (field_name, type_) for ue_name, field_name, type_ in signature.outputs}
        values = []
        for index, name in enumerate(node["out"]):
            field_name, type_ = fields.get(name) or (signature.outputs[index][1:] if index < len(signature.outputs) else ("", None))
            values.append(Value(f"{result.text}.{field_name}", type_, True) if field_name else self._todo(f"{node_id}: output {name!r}"))
        return values

    def _h_custom(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        function = camel(f"{self._function_label()}_{node_id}")
        parameters: List[str] = []
        arguments: List[str] = []
        for entry in node["in"]:
            value = self._entry_value(node, entry) or self._todo(f"{node_id}: {entry['pin']}")
            if value.type == "texture":
                parameters += [f"Texture2D<float4> {entry['pin']}", f"SamplerState {entry['pin']}Sampler"]
                arguments += [value.text, value.sampler]
            else:
                parameters.append(f"{value.type or 'float'} {entry['pin']}")
                arguments.append(value.text)
        additional = self._prop(node, "AdditionalOutputs") or []
        output = _OUTPUT_TYPES.get(str(self._prop(node, "OutputType")), "float")
        code = str(self._prop(node, "Code")).strip("\n")
        body = code if re.search(r"\breturn\b", code) else f"return {code.strip()};"
        if additional:
            struct_name = function[0].upper() + function[1:] + "Result"
            fields = [(item["OutputName"], _OUTPUT_TYPES.get(item["OutputType"], "float")) for item in additional]
            declarations = "\n".join(f"    {type_} {name};" for name, type_ in fields)
            assigns = "\n".join(f"    result.{name} = {name};" for name, _ in fields)
            body = re.sub(r"\breturn\s+([^;]+);", lambda m: f"{{ {output} _returnValue = {m.group(1)}; FILL_OUTPUTS; return result; }}", body)
            body = body.replace("FILL_OUTPUTS;", assigns)
            body = body.replace("return result;", "return result;")
            body = "\n".join([f"    {struct_name} result;", *[f"    {type_} {name} = {type_}(0);" for name, type_ in fields], *[f"    {line}" for line in body.splitlines()]])
            self.helpers.append(f"struct {struct_name}\n{{\n{declarations}\n}};\n{struct_name} {function}({', '.join(parameters)})\n{{\n{body}\n}}")
            call_name = camel(node_id) + "Result"
            self.lines.append(f"let {call_name} = {function}({', '.join(arguments)});")
            return [Value(f"{call_name}.{name}", type_, True) for name, type_ in fields]
        self.helpers.append(f"// {TODO}: {node_id} is a Custom node; verify its copied UE HLSL against the HyperEngine shader contract\n"
                            f"{output} {function}({', '.join(parameters)})\n{{\n"
                            + "\n".join(f"    {line}" if line else "" for line in body.splitlines()) + "\n}")
        return [self._local(node_id, f"{function}({', '.join(arguments)})", output)]

    def _function_label(self) -> str:
        if self.label == MATERIAL_LABEL:
            return "Material"
        return self.ctx.names.get(self.label, "Function")

    def _h_makeAttributes(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        entries = {entry["pin"]: entry for entry in node["in"]}
        lines = [f"MaterialOutput {node_id};"]
        for attribute in _BASE_ATTRIBUTES + ("Anisotropy", "Tangent", "ClearCoat", "ClearCoatRoughness", "SubsurfaceColor"):
            field_name, type_, default = _FIELDS[attribute]
            entry = entries.get(attribute)
            value = self._entry_value(node, entry) if entry is not None else None
            if value is None:
                if default:
                    lines.append(f"{node_id}.{field_name} = {default};")
                continue
            lines.append(f"{node_id}.{field_name} = {self._coerce(value, type_, f'{node_id} {attribute}')};")
        if "from" in entries.get("OpacityMask", {}):
            if "from" in entries.get("Opacity", {}):
                lines.append(f"// {TODO}: {node_id}: both Opacity and OpacityMask are connected, MaterialOutput has one opacity")
            else:
                value = self._entry_value(node, entries["OpacityMask"])
                lines.append(f"{node_id}.opacity = {self._coerce(value, 'float', f'{node_id} OpacityMask')};")
        for attribute, entry in entries.items():
            if attribute not in _FIELDS and attribute != "ShadingModel" and ("from" in entry):
                lines.append(f"// {TODO}: {node_id}: attribute {attribute} has no MaterialOutput field")
        if "from" in entries.get("ShadingModel", {}):
            lines.append(f"{node_id}.shadingModel = {self._entry_value(node, entries['ShadingModel']).text};")
        self.lines.extend(lines)
        return [Value(node_id, "MaterialOutput", True)]

    def _h_breakAttributes(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        source = next((entry for entry in node["in"] if "from" in entry), None)
        bundle = self._entry_value(node, source) if source else None
        if bundle is None:
            return [self._todo(f"{node_id}: unconnected")]
        values = []
        for name in node["out"]:
            field_name = _FIELDS.get(name, ("", "", ""))[0]
            type_ = _FIELDS.get(name, ("", None, ""))[1]
            values.append(Value(f"{bundle.operand}.{field_name}", type_, True) if field_name
                          else self._todo(f"{node_id}: attribute {name} has no MaterialOutput field"))
        return values

    def _h_appendVector(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        first, second = self._pin(node, "A", node_id), self._pin(node, "B", node_id)
        if first.width and second.width and first.width + second.width <= 4:
            type_ = _TYPES[first.width + second.width]
            return [self._local(node_id, f"{type_}({first.text}, {second.text})", type_)]
        self.lines.append(f"// {TODO}: {node_id}: AppendVector of widths {first.width} and {second.width}")
        return [self._todo(f"{node_id}: AppendVector width")]

    def _h_componentMask(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        source = self._pin(node, "Input", node_id)
        mask = "".join(channel for channel in "rgba" if self._prop(node, channel.upper()))
        if not mask:
            return [self._todo(f"{node_id}: empty mask")]
        return [self._local(node_id, f"{source.operand}.{mask}", _TYPES[len(mask)])]

    def _h_ifNode(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        """UE's If: with AEqualsB connected a value within the threshold of B takes it, otherwise it is a plain A >= B choice."""
        a, b = self._pin(node, "A", node_id), self._pin(node, "B", node_id)
        greater, less = self._pin(node, "AGreaterThanB", node_id), self._pin(node, "ALessThanB", node_id)
        equals_entry = next((entry for entry in node["in"] if entry["pin"] == "AEqualsB" and "from" in entry), None)
        choose = f"select({a.operand} >= {b.operand}, {greater.text}, {less.text})"
        values = {"greater": greater, "less": less}
        if equals_entry is not None:
            equals = self._entry_value(node, equals_entry)
            values["equals"] = equals
            threshold = number(self._prop(node, "EqualsThreshold"))
            choose = f"select(abs({a.operand} - {b.operand}) > {threshold}, {choose}, {equals.text})"
        return [self._local(node_id, choose, self._result_type("max", values))]

    def _h_sphereMask(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        first, second = self._pin(node, "A", node_id), self._pin(node, "B", node_id)
        if first.width is None or second.width is None:
            self.lines.append(f"// {TODO}: {node_id}: SphereMask of operands whose width is unknown")
            return [self._todo(f"{node_id}: SphereMask width")]
        delta = f"{first.operand} - {second.operand}"
        distance = f"abs({delta})" if first.width == 1 and second.width == 1 else f"length({delta})"
        pins = {entry["pin"]: entry for entry in node["in"]}
        radius = pins.get("Radius")
        if radius is not None and "from" in radius:
            inverse_radius = f"1.0 / max(0.00001, {self._entry_value(node, radius).text})"
        else:
            inverse_radius = number(1.0 / max(0.00001, float(self._prop(node, "AttenuationRadius"))))
        hardness = pins.get("Hardness")
        if hardness is not None and "from" in hardness:
            inverse_hardness = f"1.0 / max(1.0 - {self._entry_value(node, hardness).operand}, 0.00001)"
        else:
            inverse_hardness = number(1.0 / max(1.0 - float(self._prop(node, "HardnessPercent")) * 0.01, 0.00001))
        return [self._local(node_id, f"saturate((1.0 - {distance} * ({inverse_radius})) * ({inverse_hardness}))", "float")]

    def _h_periodic(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        source = self._pin(node, "Input", node_id)
        period = float(self._prop(node, "Period") or 0)
        argument = f"{source.operand} * {number(2.0 * math.pi / period)}" if period > 0 else source.text
        return [self._local(node_id, f"{rule['emit']['function']}({argument})", source.type)]

    # ----- built-ins -----

    def _b_textureCoordinate(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        index = int(self._prop(node, "CoordinateIndex") or 0)
        if index > 3 or self._prop(node, "UnMirrorU") or self._prop(node, "UnMirrorV"):
            self.lines.append(f"// {TODO}: {node_id}: texture coordinate {index} or its mirroring is not supported")
            return [self._todo(f"{node_id}: texture coordinate")]
        u, v = self._prop(node, "UTiling"), self._prop(node, "VTiling")
        text = f"mi.texCoords[{index}]"
        if (u, v) != (1, 1):
            text += f" * float2({number(u)}, {number(v)})"
        return [Value(text, "float2", (u, v) == (1, 1))]

    def _b_simple(self, text: str, type_: str, units: bool = False) -> Callable[..., List[Value]]:
        def handler(node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
            self.has_units = self.has_units or units
            return [Value(text, type_, True)]
        return handler

    def _b_pixelDepth(self, node_id, node, rule):
        return self._b_simple("mi.positionRWS.w", "float", True)(node_id, node, rule)

    def _b_cameraVector(self, node_id, node, rule):
        return self._b_simple("mi.viewDirWS", "float3")(node_id, node, rule)

    def _h_worldPosition(self, node_id, node, rule):
        root = self.export.graphs[MATERIAL_LABEL].data
        domain = root.get("materialProps", {}).get("MaterialDomain", root.get("materialDefaults", {}).get("MaterialDomain"))
        if domain == "MD_Volume":
            offset = self._prop(node, "WorldPositionShaderOffset")
            if offset == "WPT_CameraRelative":
                return [Value("mi.positionRWS.xyz * 100.0", "float3")]
            return [Value("(float3(mi.positionWS.tile) * WORLD_TILE_SIZE + mi.positionWS.offset) * 100.0", "float3")]
        return [Value("mi.positionRWS.xyz", "float3", True), Value("mi.positionRWS.w", "float", True)]

    def _h_rotator(self, node_id, node, rule):
        coordinate = self._pin(node, "Coordinate", node_id)
        time = self._pin(node, "Time", node_id)
        speed = number(self._prop(node, "Speed") or 0.0)
        center_x = number(self._prop(node, "CenterX") or 0.0)
        center_y = number(self._prop(node, "CenterY") or 0.0)
        angle = f"{camel(node_id)}Angle"
        self.lines.append(f"float {angle} = -({time.text}) * {speed};")
        return [self._local(node_id, f"mul({coordinate.text} - float2({center_x}, {center_y}), float2x2(cos({angle}), sin({angle}), -sin({angle}), cos({angle}))) + float2({center_x}, {center_y})", "float2")]

    def _h_textureProperty(self, node_id, node, rule):
        value = self._pin(node, "TextureObject", node_id)
        if value.type != "texture" or self._prop(node, "Property") != "TMTM_TextureSize":
            self.lines.append(f"// {TODO}: {node_id}: unsupported texture property")
            return [self._todo(f"{node_id}: texture property")]
        width, height = f"{camel(node_id)}Width", f"{camel(node_id)}Height"
        self.lines.append(f"uint {width}, {height};")
        self.lines.append(f"{value.text}.GetDimensions({width}, {height});")
        return [self._local(node_id, f"float2({width}, {height})", "float2")]

    def _h_transformPosition(self, node_id, node, rule):
        source = self._prop(node, "TransformSourceType")
        target = self._prop(node, "TransformType")
        value = self._pin(node, "Input", node_id)
        if source == target:
            return [value]
        if (source, target) == ("TRANSFORMPOSSOURCE_World", "TRANSFORMPOSSOURCE_Local"):
            result = self._local(node_id, _LOCAL_POSITION.replace("mi.positionRWS.xyz", value.text), "float3")
            return [result]
        self.lines.append(f"// {TODO}: {node_id}: local-to-world position needs the inverse transform")
        return [self._todo(f"{node_id}: local-to-world transform")]

    def _h_transform(self, node_id, node, rule):
        value = self._pin(node, "Input", node_id)
        source = self._prop(node, "TransformSourceType")
        target = self._prop(node, "TransformType")
        if source == target or (source, target) == ("TRANSFORMSOURCE_World", "TRANSFORMSOURCE_Local"):
            if source != target:
                return [self._local(node_id, f"mul({value.text}, (float3x3)mi.relativeWorldToObject)", value.type)]
            return [value]
        self.lines.append(f"// {TODO}: {node_id}: transform {source} to {target} needs an engine matrix")
        return [self._todo(f"{node_id}: transform")]

    def _h_fresnel(self, node_id, node, rule):
        normal = self._pin(node, "Normal", node_id)
        exponent = self._pin(node, "ExponentIn", node_id)
        base = self._pin(node, "BaseReflectFractionIn", node_id)
        facing = f"saturate(1.0 - dot(normalize({normal.text}), normalize(mi.viewDirWS)))"
        result = self._local(node_id, f"{base.text} + (1.0 - {base.text}) * pow({facing}, {exponent.text})", "float")
        return [result]

    def _b_vertexNormal(self, node_id, node, rule):
        return self._b_simple("mi.normalWS", "float3")(node_id, node, rule)

    def _b_screenPosition(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        return [Value("mi.pixelPosition.xy / mi.viewportSize", "float2"), Value("mi.pixelPosition.xy", "float2")]

    def _b_viewProperty(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        problem = self._unsupported_value(node, rule)
        if problem:
            self.lines.append(f"// {TODO}: {node_id}: {problem}")
            return [self._todo(f"{node_id}: {problem}"), self._todo(f"{node_id}: {problem}")]
        return [Value("float(mi.frameIndex % 8u)", "float"), self._todo(f"{node_id}: InvProperty")]

    def _b_localPosition(self, node_id: str, node: Dict[str, Any], rule: Dict[str, Any]) -> List[Value]:
        problem = self._unsupported_value(node, rule)
        if problem:
            self.lines.append(f"// {TODO}: {node_id}: {problem}")
            return [self._todo(f"{node_id}: {problem}")] * 3
        self.has_units = True
        position = self._local(node_id, _LOCAL_POSITION, "float3")
        return [position, Value(f"{node_id}.xy", "float2", True), Value(f"{node_id}.z", "float", True)]

    # ----- assembly -----

    def _notes(self) -> List[str]:
        notes = []
        if self.has_select:
            notes.append(f"// {NOTE}: static switches are written as ?: and evaluate both sides; use if where a side samples a texture or calls a function")
        if self.has_units:
            notes.append(f"// {NOTE}: PixelDepth and LocalPosition are in meters; UE constants compared with them are in centimeters")
        return notes

    def _finish_function(self, roots: List[Tuple[str, str]]) -> Tuple[str, Signature]:
        path = self.label
        name = self.ctx.names.get(path, sanitize_name(path.rsplit("/", 1)[-1].split(".", 1)[0]))
        outputs: List[Tuple[str, str, str, Value]] = []
        for output_name, node_id in roots:
            entry = next((item for item in self.nodes[node_id]["in"] if "from" in item), None)
            value = self._entry_value(self.nodes[node_id], entry) if entry else self._todo(f"output {output_name!r} is unconnected")
            type_ = value.type or f"float /*{TODO}: the type of output {output_name!r} is unknown*/"
            outputs.append((output_name, camel(parameter_name(output_name)) if parameter_name(output_name) else f"output{len(outputs)}", type_, value))
        struct_name = f"{name}Result" if len(outputs) > 1 else ""
        body_lines = list(self.lines)
        if struct_name:
            body_lines.append(f"{struct_name} result;")
            body_lines += [f"result.{field_name} = {self._coerce(value, type_, f'output {ue_name}')};" for ue_name, field_name, type_, value in outputs]
            body_lines.append("return result;")
        else:
            body_lines.append(f"return {outputs[0][3].text if outputs else '0.0'};")
        body_text, reads, read_params = self._lift_input_reads("\n".join(body_lines))
        signature = Signature(name, list(self.params.values()), [item[:3] for item in outputs], reads, struct_name)
        self.ctx.signatures[path] = signature

        parameters = read_params + [
            f"Texture2D<float4> {p.name}, SamplerState {p.name}Sampler" if p.type == "texture" else f"{p.type} {p.name}"
            for p in signature.params]
        header = [f"// ue-function: {path}", f"// hash: {library.semantic_hash(self.graph)}", f"// name: {name}", *self._notes()]
        if any(p.type == "MaterialOutput" for p in signature.params) or any(item[2] == "MaterialOutput" for item in outputs):
            header.append(f"// {TODO}: {name} takes or returns a MaterialOutput; inline it into evaluateMaterial() instead of keeping a library function")
        blocks = ["\n".join(header)] + self.helpers
        if struct_name:
            fields = "".join(f"    {type_} {field_name};\n" for _, field_name, type_, _ in outputs)
            blocks.append(f"struct {struct_name}\n{{\n{fields}}};")
        body = [f"    {line}" for line in body_text.splitlines()]
        blocks.append(f"{signature.return_type} {name}({', '.join(parameters)})\n{{\n" + "\n".join(body) + "\n}")
        return self._camelize_code("\n\n".join(blocks) + "\n"), signature

    def _lift_input_reads(self, body: str) -> Tuple[str, List[str], List[str]]:
        """Replace every `mi.<field>` of a function body by a parameter; return the body, the field keys and the parameter declarations."""
        code = re.sub(r"//[^\n]*|/\*.*?\*/", "", body, flags=re.S)
        found = {match.group(1) for match in _MI_READ.finditer(code)}
        order = [*_MI_FIELDS, *(f"texCoords[{index}]" for index in range(4))]
        keys = [key for key in order if key in found]
        taken = {p.name for p in self.params.values()} | {camel(node_id) for node_id in self.nodes}
        names: Dict[str, str] = {}
        declarations: List[str] = []
        for key in keys:
            base = f"texCoord{key[-2]}" if key.startswith("texCoords[") else key
            name = base if base not in taken else "mi" + base[0].upper() + base[1:]
            taken.add(name)
            names[key] = name
            declarations.append(f"{'float2' if key.startswith('texCoords[') else _MI_FIELDS[key]} {name}")
        lifted = _MI_READ.sub(lambda match: names.get(match.group(1), match.group(0)), body)
        return lifted, keys, declarations

    def _camelize_code(self, text: str) -> str:
        known = set(self.nodes)
        return _COMMENT_OR_NAME.sub(lambda match: camel(match.group(0)) if match.group(0) in known else match.group(0), text)

    def _finish_material(self, roots: List[Tuple[str, str]]) -> Tuple[str, None]:
        statements: List[str] = []
        outputs = active_outputs(self.graph)
        volume = self.graph.get("materialProps", {}).get("MaterialDomain", self.graph.get("materialDefaults", {}).get("MaterialDomain")) == "MD_Volume"
        for name, endpoint in outputs.items():
            value = self._ref(endpoint["from"], endpoint.get("swizzle", ""), "")
            if name == "MaterialAttributes":
                statements.append(f"mo = {value.text};")
            elif volume and name in ("BaseColor", "SubsurfaceColor"):
                field_name = "albedo" if name == "BaseColor" else "extinction"
                statements.append(f"mo.{field_name} = {self._coerce(value, 'float3', name)};")
            elif name in _FIELDS:
                field_name, type_, _ = _FIELDS[name]
                statements.append(f"mo.{field_name} = {self._coerce(value, type_, name)};")
            else:
                statements.append(f"// {TODO}: output {name} has no MaterialOutput field")
        for node in self.nodes.values():
            if node["class"] != "VolumetricAdvancedMaterialOutput":
                continue
            for pin, field in (("PhaseG", "phaseG"), ("PhaseG2", "phaseG2"), ("PhaseBlend", "phaseBlend"),
                               ("MultiScatteringContribution", "multiScatteringContribution"),
                               ("MultiScatteringOcclusion", "multiScatteringOcclusion"),
                               ("MultiScatteringEccentricity", "multiScatteringEccentricity")):
                entry = next((entry for entry in node["in"] if entry["pin"] == pin and "from" in entry), None)
                if entry:
                    statements.append(f"mo.{field} = {self._entry_value(node, entry).text};")
            statements.append(f"mo.multiScatteringOctaveCount = {int(self._prop(node, 'MultiScatteringApproximationOctaveCount') or 0)}u;")
        body = [f"    {line}" for line in self.lines + statements]
        blocks = ["\n".join(self._notes())] if self._notes() else []
        blocks += self.helpers
        blocks.append("void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo)\n{\n" + "\n".join(body) + "\n}")
        return self._camelize_code("\n\n".join(blocks) + "\n"), None


_BUILTINS = {
    "TextureCoordinate": "_b_textureCoordinate", "PixelDepth": "_b_pixelDepth", "CameraVectorWS": "_b_cameraVector",
    "VertexNormalWS": "_b_vertexNormal", "ScreenPosition": "_b_screenPosition", "ViewProperty": "_b_viewProperty",
    "LocalPosition": "_b_localPosition",
}


EMITTED_DIRECTORY = "emitted"


@dataclass
class DraftFile:
    relative: str
    lines: int
    todos: int
    note: str = ""


def write_drafts(
    export: Export,
    drafts: Dict[str, Draft],
    entries: List[library.FunctionEntry],
    directory: str,
    install: bool = False,
    include_reuse: bool = False,
) -> Tuple[List[DraftFile], List[str]]:
    """Write Material.slang and Functions/<name>.slang drafts; return the files and the functions left out because the library has them.

    With `install`, a draft of a function the library lacks or has stale, and without any TODO, is also written into the library.
    """
    stems = unique_stems([label for label in export.graphs if label != MATERIAL_LABEL])
    for name in ["Material.slang"] + [f"Functions/{item}" for item in _slang_files(os.path.join(directory, "Functions"))]:
        if os.path.isfile(os.path.join(directory, *name.split("/"))):
            os.remove(os.path.join(directory, *name.split("/")))

    files: List[DraftFile] = []
    skipped: List[str] = []
    jobs = [("Material.slang", MATERIAL_LABEL, None)]
    for entry in entries:
        if entry.status == library.REUSE and not include_reuse:
            skipped.append(entry.path)
        else:
            jobs.append((f"Functions/{stems[entry.path]}.slang", entry.path, entry))
    for relative, label, entry in jobs:
        draft = drafts[label]
        _write(os.path.join(directory, *relative.split("/")), draft.text)
        note = f"library: {entry.status}" if entry else ""
        if install and entry is not None and entry.status in (library.MISSING, library.STALE) and draft.todos == 0:
            _write(entry.file, draft.text)
            note = f"installed as {entry.relative}"
        files.append(DraftFile(relative, len(draft.text.splitlines()), draft.todos, note))
    return files, skipped


def _write(path: str, text: str) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as handle:
        handle.write(text)


def _slang_files(directory: str) -> List[str]:
    return [name for name in os.listdir(directory) if name.endswith(".slang")] if os.path.isdir(directory) else []


def build_context(export: Export, rulebook: Rulebook, library_directory: str) -> Tuple[Context, List[library.FunctionEntry]]:
    found = collect_parameters(export, rulebook)
    entries = library.library_status(export, rulebook, library_directory)
    context = Context({parameter.ue_name: parameter for parameter in found.parameters},
                      {private.texture: private.name for private in found.private_textures},
                      {entry.path: entry.name for entry in entries})
    return context, entries


def emit_export(export: Export, rulebook: Rulebook, library_directory: str) -> Tuple[Dict[str, Draft], List[library.FunctionEntry]]:
    """Draft every live function (callee first) and the material; the key is the function path or the material label."""
    context, entries = build_context(export, rulebook, library_directory)
    drafts: Dict[str, Draft] = {}
    for entry in entries:
        draft, signature = Emitter(export, rulebook, entry.path, context).draft()
        drafts[entry.path] = draft
        if signature is not None and entry.status == library.REUSE:
            signature.library_arity = library.declared_arity(entry.file, signature.name)
    drafts[MATERIAL_LABEL] = Emitter(export, rulebook, MATERIAL_LABEL, context).draft()[0]
    return drafts, entries
