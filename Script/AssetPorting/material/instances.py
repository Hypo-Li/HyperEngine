"""Material instance export documents: flatten a UE instance chain into overrides on the root material."""

from __future__ import annotations

import json
import os
from typing import Any, Dict, Iterable, List, Optional

from graph_ir import INSTANCES_DIRECTORY, Export
from params import Parameter

INSTANCE_FORMAT = "ue-material-instance"
INSTANCE_VERSION = 1
SUPPORTED_BASE_PROPERTIES = ("BlendMode", "OpacityMaskClipValue", "TwoSided")


def flatten_overrides(parameters: Iterable[Parameter], effective: Dict[str, Any]) -> Dict[str, Dict[str, Any]]:
    """Keep only the parameters whose effective value differs from the root material's default."""
    scalar: Dict[str, Any] = {}
    vector: Dict[str, List[float]] = {}
    texture: Dict[str, str] = {}
    static_switch: Dict[str, bool] = {}
    for parameter in parameters:
        if parameter.ue_name not in effective:
            raise ValueError(f"No effective value was read for parameter {parameter.ue_name!r}.")
        value = effective[parameter.ue_name]
        if parameter.kind == "float":
            if float(value) != float(parameter.default):
                scalar[parameter.ue_name] = float(value)
        elif parameter.kind == "bool":
            if bool(value) != bool(parameter.default):
                static_switch[parameter.ue_name] = bool(value)
        elif parameter.kind == "vector":
            if [float(c) for c in value] != [float(c) for c in parameter.default]:
                vector[parameter.ue_name] = [float(c) for c in value]
        elif parameter.kind in ("texture2d", "texture3d"):
            if value != parameter.texture:
                if not value:
                    raise ValueError(f"Instance clears the texture of parameter {parameter.ue_name!r}; that has no engine equivalent.")
                texture[parameter.ue_name] = value
    return {"scalar": scalar, "vector": vector, "texture": texture, "staticSwitch": static_switch}


def merge_base_overrides(chain: List[Dict[str, Any]]) -> Dict[str, Any]:
    """chain is leaf first; the instance closest to the leaf wins."""
    merged: Dict[str, Any] = {}
    for overrides in reversed(chain):
        merged.update(overrides)
    return merged


def build_instance_doc(
    owner: str,
    parent: str,
    chain: List[str],
    overrides: Dict[str, Dict[str, Any]],
    base_properties: Dict[str, Any],
    unsupported_base_properties: List[str],
) -> Dict[str, Any]:
    document: Dict[str, Any] = {
        "format": INSTANCE_FORMAT, "version": INSTANCE_VERSION,
        "owner": owner, "parent": parent, "chain": chain,
        **overrides, "baseProperties": base_properties,
    }
    if unsupported_base_properties:
        document["unsupportedBaseProperties"] = sorted(unsupported_base_properties)
    return document


def texture_overrides(documents: Iterable[Dict[str, Any]]) -> List[str]:
    return sorted({path for document in documents for path in document["texture"].values()})


def load_instances(export: Export) -> Dict[str, Dict[str, Any]]:
    """Every Instances/*.json of the export, keyed by instance asset path."""
    directory = os.path.join(export.data_directory, INSTANCES_DIRECTORY)
    documents: Dict[str, Dict[str, Any]] = {}
    if not os.path.isdir(directory):
        return documents
    for file_name in sorted(os.listdir(directory)):
        if not file_name.endswith(".json"):
            continue
        with open(os.path.join(directory, file_name), encoding="utf-8") as handle:
            document = json.load(handle)
        if document.get("format") != INSTANCE_FORMAT or document.get("version") != INSTANCE_VERSION:
            raise ValueError(f"{file_name} is not a version {INSTANCE_VERSION} material instance document.")
        documents[document["owner"]] = document
    return documents
