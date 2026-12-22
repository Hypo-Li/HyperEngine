"""Import exported UE material instances using an existing HyperEngine template.

mgx owns parameter and texture interpretation. This wrapper selects instance entries
from its spec so AssetCreator does not recreate the template or unrelated instances.
"""

from __future__ import annotations

import argparse
import fnmatch
import json
import subprocess
import sys
from pathlib import Path


REPO = Path(__file__).resolve().parents[3]
DEFAULT_CREATOR = REPO / "Build/Source/Tool/AssetCreator/Release/AssetCreator.exe"


def _default_project_asset(export: Path) -> str:
    manifest = export / "manifest.json"
    if manifest.is_file():
        owner = str(json.loads(manifest.read_text(encoding="utf-8")).get("owner") or "")
        parts = [part for part in owner.split(".", 1)[0].strip("/").split("/") if part]
        if parts and parts[0] in ("Game", "Engine"):
            parts = parts[1:]
        if parts:
            return "Project/" + "/".join(parts)
    return f"Project/{export.name}"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("export", type=Path, help="MaterialGraphExportsV2/<root> directory")
    parser.add_argument("--match", action="append", default=[],
                        help="Instance filename glob without .json; repeatable (default: all)")
    parser.add_argument("--template", help="Existing template asset path")
    parser.add_argument("--texture-dir", help="Texture asset directory")
    parser.add_argument("--instance-dir", help="Instance asset directory")
    parser.add_argument("--on-exists", choices=("skip", "replace", "error"), default="skip",
                        help="What to do with an existing instance (default: skip)")
    parser.add_argument("--replace-textures", action="store_true",
                        help="Re-import the textures the selected instances use (default: reuse existing ones)")
    parser.add_argument("--assetcreator", type=Path, default=DEFAULT_CREATOR)
    parser.add_argument("--validate-only", action="store_true")
    args = parser.parse_args()

    export = args.export.resolve()
    source = export / f"{export.name}.slang"
    prior_spec = export / "spec.json"
    all_spec = export / "spec_instances_batch_all.json"
    creator = args.assetcreator.resolve()
    if not source.is_file():
        parser.error(f"missing translated material source: {source}")
    if not creator.is_file():
        parser.error(f"missing AssetCreator: {creator}")

    default_asset = _default_project_asset(export)
    prior = json.loads(prior_spec.read_text(encoding="utf-8")) if prior_spec.is_file() else {}
    prior_materials = prior.get("materials", [])
    template = args.template or (prior_materials[0]["asset"] if prior_materials else default_asset)
    prior_textures = prior.get("textures", [])
    texture_dir = args.texture_dir or (prior_textures[0]["asset"].rsplit("/", 1)[0]
                                        if prior_textures else template.rsplit("/", 1)[0])
    instance_dir = args.instance_dir or template.rsplit("/", 1)[0]

    command = [sys.executable, str(Path(__file__).with_name("mgx.py")), "scaffold",
               str(export), "--source", str(source), "--out", str(all_spec),
               "--asset", template, "--texture-dir", texture_dir,
               "--instance-dir", instance_dir, "--on-exists", "replace"]
    scaffold = subprocess.run(command, text=True, capture_output=True)
    if scaffold.returncode:
        sys.stderr.write(scaffold.stdout + scaffold.stderr)
        return scaffold.returncode
    print(scaffold.stdout.splitlines()[-1])

    spec = json.loads(all_spec.read_text(encoding="utf-8"))
    selected = [item for item in spec["instances"]
                if not args.match or any(fnmatch.fnmatchcase(item["asset"].rsplit("/", 1)[-1], pattern)
                                         for pattern in args.match)]
    if not selected:
        print("No exported instances matched.", file=sys.stderr)
        return 2
    if len({item["asset"] for item in selected}) != len(selected):
        print("Duplicate instance asset paths in export.", file=sys.stderr)
        return 2

    selected_textures = {param["texture"] for item in selected
                         for param in item.get("parameters", []) if param["type"] in ("texture2d", "texture3d")}
    textures = [item for item in spec["textures"] if item["asset"] in selected_textures]
    unresolved = selected_textures - {item["asset"] for item in textures}
    if unresolved:
        print(f"Missing exported texture entries: {sorted(unresolved)}", file=sys.stderr)
        return 2
    for item in selected:
        item["onExists"] = args.on_exists
    if args.replace_textures:
        for item in textures:
            item["onExists"] = "replace"

    batch_spec = export / "spec_instances_batch.json"
    batch_spec.write_text(json.dumps({"textures": textures, "instances": selected},
                                     ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"Selected {len(selected)} instance(s), {len(textures)} texture(s): {batch_spec}")
    validate = subprocess.run([str(creator), str(batch_spec), "--validate"], cwd=creator.parent)
    if validate.returncode or args.validate_only:
        return validate.returncode
    return subprocess.run([str(creator), str(batch_spec)], cwd=creator.parent).returncode


if __name__ == "__main__":
    raise SystemExit(main())
