"""Map the texture settings recorded in the manifest to AssetCreator texture spec fields."""

from __future__ import annotations

from typing import Any, Dict, List, Optional

_COMPRESSION = {
    "TC_DEFAULT": "default",
    "TC_MASKS": "default",
    "TC_NORMALMAP": "normal_map",
    "TC_GRAYSCALE": "grayscale",
    "TC_ALPHA": "grayscale",
    "TC_BC7": "high_quality",
    "TC_HDR": "hdr_uncompressed",
    "TC_HDR_COMPRESSED": "hdr",
    "TC_VECTOR_DISPLACEMENTMAP": "none",
}
_ADDRESS = {"TA_WRAP": "repeat", "TA_CLAMP": "clamp", "TA_MIRROR": "mirror"}
_FILTER = {"TF_DEFAULT": "global", "TF_NEAREST": "point", "TF_BILINEAR": "bilinear", "TF_TRILINEAR": "trilinear"}


def _lookup(table: Dict[str, str], value: str, what: str, texture: str) -> str:
    if value not in table:
        raise ValueError(f"{texture}: unsupported UE {what} {value!r}; extend the mapping in textures.py.")
    return table[value]


_PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
_PNG_COLOR_TYPE_OFFSET = 25
_PNG_CHANNELS = {0: 1, 2: 3, 3: 3, 4: 2, 6: 4}


def png_channels(file_path: str) -> Optional[int]:
    """Channel count of a PNG as an image loader decodes it, or None for any other or unreadable file."""
    try:
        with open(file_path, "rb") as handle:
            header = handle.read(_PNG_COLOR_TYPE_OFFSET + 1)
    except OSError:
        return None
    if len(header) <= _PNG_COLOR_TYPE_OFFSET or not header.startswith(_PNG_SIGNATURE):
        return None
    return _PNG_CHANNELS.get(header[_PNG_COLOR_TYPE_OFFSET])


_COLOR_COMPRESSIONS = ("default", "high_quality")


def _enum_key(value: Any) -> str:
    return str(value or "").upper().replace("_", "")


def generates_mips(info: Dict[str, Any]) -> bool:
    """False for a texture UE builds without mips: an explicit No Mipmaps, or From Texture Group with the UI group."""
    mip_gen = _enum_key(info.get("mipGenSettings"))
    if mip_gen == "TMGSNOMIPMAPS":
        return False
    return not (mip_gen == "TMGSFROMTEXTUREGROUP" and _enum_key(info.get("lodGroup")) == "TEXTUREGROUPUI")


def import_settings(
    texture_path: str,
    info: Dict[str, Any],
    source_file: str = "",
    notes: Optional[List[str]] = None,
    reads_only_r: bool = False,
) -> Dict[str, Any]:
    """AssetCreator texture fields (everything except asset and source) for one manifest texture entry.

    The grayscale compression keeps one channel, so it is only used when the material reads nothing but R:
    a single-channel PNG source then always gets it, whatever UE's setting was, and a texture UE compressed as
    grayscale falls back to `default` as soon as anything else is read (UE returns the gray value in RGB too).
    """
    settings: Dict[str, Any] = {
        "srgb": bool(info["srgb"]),
        "compression": _lookup(_COMPRESSION, info["compression"], "compression setting", texture_path),
        "discardAlpha": bool(info["noAlpha"]),
        "flipGreen": bool(info["flipGreen"]),
    }
    if not generates_mips(info):
        settings["mips"] = False
    mapped = settings["compression"]
    single_channel = bool(source_file) and png_channels(source_file) == 1
    if mapped == "grayscale" and not reads_only_r:
        settings["compression"] = "default"
        reason = "the material reads more than R, or it cannot be told which channels"
    elif mapped in _COLOR_COMPRESSIONS and single_channel and reads_only_r:
        settings["compression"] = "grayscale"
        reason = "the source is single-channel and the material reads only R"
    else:
        reason = ""
    if reason and notes is not None:
        notes.append(f"{texture_path}: compression {settings['compression']} instead of {mapped} (UE {info['compression']}): {reason}")
    sampler = {
        "filter": _lookup(_FILTER, info["filter"], "filter", texture_path),
        "addressU": _lookup(_ADDRESS, info["addressX"], "address mode", texture_path),
        "addressV": _lookup(_ADDRESS, info["addressY"], "address mode", texture_path),
    }
    if info.get("dimension") == "3d":
        sampler["addressW"] = _lookup(_ADDRESS, info["addressZ"], "address mode", texture_path)
    settings["sampler"] = sampler
    return settings
