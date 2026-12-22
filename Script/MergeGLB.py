import argparse
import hashlib
import io
import json
import struct
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image

GLB_MAGIC = 0x46546C67
GLB_VERSION = 2
CHUNK_JSON = 0x4E4F534A
CHUNK_BIN = 0x004E4942
GLB_SIZE_LIMIT = 0xFFFFFFFF

COMPONENT_DTYPES = {
    5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32,
}
TYPE_COMPONENTS = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}

PBR_TEXTURE_KEYS = ('baseColorTexture', 'metallicRoughnessTexture')
MATERIAL_TEXTURE_KEYS = ('normalTexture', 'occlusionTexture', 'emissiveTexture')


class GlbFile:
    def __init__(self, path):
        self.file = open(path, 'rb')
        magic, version, _ = struct.unpack('<III', self.file.read(12))
        if magic != GLB_MAGIC or version != GLB_VERSION:
            raise ValueError(f'{path}: not a glTF 2.0 binary')
        json_length, chunk_type = struct.unpack('<II', self.file.read(8))
        if chunk_type != CHUNK_JSON:
            raise ValueError(f'{path}: first chunk is not JSON')
        self.doc = json.loads(self.file.read(json_length))
        self.bin_offset = 12 + 8 + json_length + 8
        self.image_digests = {}

    def close(self):
        self.file.close()

    def read_view_bytes(self, view_index, offset, size):
        view = self.doc['bufferViews'][view_index]
        self.file.seek(self.bin_offset + view.get('byteOffset', 0) + offset)
        return self.file.read(size)

    def read_accessor(self, index):
        accessor = self.doc['accessors'][index]
        view = self.doc['bufferViews'][accessor['bufferView']]
        if 'byteStride' in view or 'sparse' in accessor:
            raise ValueError('strided or sparse accessors are not supported')
        dtype = np.dtype(COMPONENT_DTYPES[accessor['componentType']])
        components = TYPE_COMPONENTS[accessor['type']]
        size = accessor['count'] * components * dtype.itemsize
        data = self.read_view_bytes(accessor['bufferView'], accessor.get('byteOffset', 0), size)
        return np.frombuffer(data, dtype=dtype).reshape(accessor['count'], components)

    def read_float_attribute(self, index, components):
        accessor = self.doc['accessors'][index]
        if accessor['componentType'] != 5126 or accessor['type'] != f'VEC{components}':
            raise ValueError('attribute is not float VEC%d' % components)
        return self.read_accessor(index)

    def image_digest(self, source, merger):
        if source not in self.image_digests:
            image = self.doc['images'][source]
            data = self.read_view_bytes(image['bufferView'], 0, self.doc['bufferViews'][image['bufferView']]['byteLength'])
            self.image_digests[source] = merger.register_image(data)
        return self.image_digests[source]


def quaternion_to_matrix(q):
    x, y, z, w = q
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 0],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), 0],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), 0],
        [0, 0, 0, 1],
    ])


def node_local_matrix(node):
    if 'matrix' in node:
        return np.array(node['matrix'], dtype=np.float64).reshape(4, 4).T
    translation = np.eye(4)
    translation[:3, 3] = node.get('translation', [0, 0, 0])
    scale = np.diag(list(node.get('scale', [1, 1, 1])) + [1])
    return translation @ quaternion_to_matrix(node.get('rotation', [0, 0, 0, 1])) @ scale


def make_world_matrix_getter(doc):
    nodes = doc.get('nodes', [])
    parents = {}
    for index, node in enumerate(nodes):
        for child in node.get('children', []):
            parents[child] = index
    cache = {}

    def world(index):
        if index not in cache:
            matrix = node_local_matrix(nodes[index])
            if index in parents:
                matrix = world(parents[index]) @ matrix
            cache[index] = matrix
        return cache[index]

    return world


def round_floats(value):
    if isinstance(value, float):
        return round(value, 5)
    if isinstance(value, list):
        return [round_floats(v) for v in value]
    if isinstance(value, dict):
        return {k: round_floats(v) for k, v in value.items()}
    return value


def encode_image(raw):
    if raw[:8] == b'\x89PNG\r\n\x1a\n':
        return 'image/png', raw
    if raw[:2] == b'\xff\xd8':
        return 'image/jpeg', raw
    image = Image.open(io.BytesIO(raw))
    image.load()
    if image.mode not in ('L', 'LA', 'RGB', 'RGBA'):
        image = image.convert('RGBA')
    out = io.BytesIO()
    image.save(out, format='PNG', compress_level=3)
    return 'image/png', out.getvalue()


class Group:
    def __init__(self, material):
        self.material = material
        self.positions = []
        self.normals = []
        self.uv0 = []
        self.uv1 = []
        self.indices = []
        self.vertex_count = 0
        self.triangle_count = 0


class Merger:
    def __init__(self):
        self.image_ids = {}
        self.raw_images = []
        self.samplers = {}
        self.textures = {}
        self.material_ids = {}
        self.materials = []
        self.groups = {}
        self.input_vertices = 0
        self.input_triangles = 0
        self.flipped_instances = 0
        self.bounds_min = np.full(3, np.inf)
        self.bounds_max = np.full(3, -np.inf)

    def register_image(self, data):
        digest = hashlib.md5(data).hexdigest()
        if digest not in self.image_ids:
            self.image_ids[digest] = len(self.raw_images)
            self.raw_images.append(data)
        return self.image_ids[digest]

    def texture_index(self, glb, texture_index):
        texture = glb.doc['textures'][texture_index]
        image_id = glb.image_digest(texture['source'], self)
        sampler_id = None
        if 'sampler' in texture:
            sampler_key = json.dumps(glb.doc['samplers'][texture['sampler']], sort_keys=True)
            sampler_id = self.samplers.setdefault(sampler_key, len(self.samplers))
        return self.textures.setdefault((image_id, sampler_id), len(self.textures))

    def remap_texture_info(self, glb, info):
        remapped = dict(info)
        remapped['index'] = self.texture_index(glb, info['index'])
        return remapped

    def material_index(self, glb, material_index):
        source = glb.doc['materials'][material_index] if material_index is not None else {}
        material = {k: v for k, v in source.items() if k != 'name'}
        if 'pbrMetallicRoughness' in material:
            pbr = dict(material['pbrMetallicRoughness'])
            for key in PBR_TEXTURE_KEYS:
                if key in pbr:
                    pbr[key] = self.remap_texture_info(glb, pbr[key])
            material['pbrMetallicRoughness'] = pbr
        for key in MATERIAL_TEXTURE_KEYS:
            if key in material:
                material[key] = self.remap_texture_info(glb, material[key])
        key = json.dumps(round_floats(material), sort_keys=True)
        if key not in self.material_ids:
            self.material_ids[key] = len(self.materials)
            named = dict(material)
            named['name'] = source.get('name', f'Material{len(self.materials)}')
            self.materials.append(named)
            self.groups[self.material_ids[key]] = Group(self.material_ids[key])
        return self.material_ids[key]

    def add_file(self, glb):
        doc = glb.doc
        world = make_world_matrix_getter(doc)
        material_cache = {}
        for node_index, node in enumerate(doc.get('nodes', [])):
            if 'mesh' not in node:
                continue
            matrix = world(node_index)
            linear = matrix[:3, :3]
            flip = np.linalg.det(linear) < 0
            normal_matrix = np.linalg.inv(linear)
            if flip:
                self.flipped_instances += 1
            for primitive in doc['meshes'][node['mesh']]['primitives']:
                if primitive.get('mode', 4) != 4 or 'indices' not in primitive:
                    raise ValueError('only indexed triangle lists are supported')
                material_id = primitive.get('material')
                if material_id not in material_cache:
                    material_cache[material_id] = self.material_index(glb, material_id)
                group = self.groups[material_cache[material_id]]
                self.add_primitive(glb, group, primitive, matrix, normal_matrix, flip)

    def add_primitive(self, glb, group, primitive, matrix, normal_matrix, flip):
        attributes = primitive['attributes']
        positions = glb.read_float_attribute(attributes['POSITION'], 3).astype(np.float64)
        count = positions.shape[0]
        positions = positions @ matrix[:3, :3].T + matrix[:3, 3]
        normals = glb.read_float_attribute(attributes['NORMAL'], 3).astype(np.float64) @ normal_matrix
        lengths = np.linalg.norm(normals, axis=1, keepdims=True)
        normals = normals / np.maximum(lengths, 1e-20)
        uv0 = glb.read_float_attribute(attributes['TEXCOORD_0'], 2) if 'TEXCOORD_0' in attributes else np.zeros((count, 2), np.float32)
        uv1 = glb.read_float_attribute(attributes['TEXCOORD_1'], 2) if 'TEXCOORD_1' in attributes else np.zeros((count, 2), np.float32)
        indices = glb.read_accessor(primitive['indices']).reshape(-1, 3).astype(np.uint32)
        if flip:
            indices = indices[:, [0, 2, 1]]
        if group.vertex_count + count > GLB_SIZE_LIMIT:
            raise ValueError('vertex count overflows 32-bit indices')
        group.indices.append(indices + np.uint32(group.vertex_count))
        group.positions.append(positions.astype(np.float32))
        group.normals.append(normals.astype(np.float32))
        group.uv0.append(np.ascontiguousarray(uv0))
        group.uv1.append(np.ascontiguousarray(uv1))
        group.vertex_count += count
        group.triangle_count += indices.shape[0]
        self.input_vertices += count
        self.input_triangles += indices.shape[0]
        self.bounds_min = np.minimum(self.bounds_min, positions.min(axis=0))
        self.bounds_max = np.maximum(self.bounds_max, positions.max(axis=0))


class BinaryLayout:
    def __init__(self):
        self.blobs = []
        self.size = 0
        self.views = []

    def add(self, data, target=None):
        if isinstance(data, np.ndarray):
            data = np.ascontiguousarray(data)
            length = data.nbytes
        else:
            length = len(data)
        view = {'buffer': 0, 'byteOffset': self.size, 'byteLength': length}
        if target is not None:
            view['target'] = target
        self.views.append(view)
        self.blobs.append(data)
        self.size += (length + 3) & ~3
        return len(self.views) - 1


def build_output(merger, encoded_images):
    layout = BinaryLayout()
    accessors = []
    primitives = []

    def add_accessor(array, component_type, accessor_type, target, with_bounds=False):
        view = layout.add(array, target)
        accessor = {
            'bufferView': view, 'componentType': component_type,
            'count': int(array.shape[0]) if array.ndim == 2 and accessor_type != 'SCALAR' else int(array.size),
            'type': accessor_type,
        }
        if with_bounds:
            accessor['min'] = [float(v) for v in array.min(axis=0)]
            accessor['max'] = [float(v) for v in array.max(axis=0)]
        accessors.append(accessor)
        return len(accessors) - 1

    for group in merger.groups.values():
        if group.vertex_count == 0:
            continue
        positions = np.concatenate(group.positions)
        group.positions = None
        position_accessor = add_accessor(positions, 5126, 'VEC3', 34962, with_bounds=True)
        normal_accessor = add_accessor(np.concatenate(group.normals), 5126, 'VEC3', 34962)
        group.normals = None
        uv0_accessor = add_accessor(np.concatenate(group.uv0), 5126, 'VEC2', 34962)
        group.uv0 = None
        uv1_accessor = add_accessor(np.concatenate(group.uv1), 5126, 'VEC2', 34962)
        group.uv1 = None
        index_accessor = add_accessor(np.concatenate(group.indices).reshape(-1), 5125, 'SCALAR', 34963)
        group.indices = None
        primitives.append({
            'attributes': {'POSITION': position_accessor, 'NORMAL': normal_accessor, 'TEXCOORD_0': uv0_accessor, 'TEXCOORD_1': uv1_accessor},
            'indices': index_accessor,
            'material': group.material,
            'mode': 4,
        })

    geometry_bytes = layout.size
    images = []
    for mime, data in encoded_images:
        images.append({'bufferView': layout.add(data), 'mimeType': mime})
    image_bytes = layout.size - geometry_bytes

    doc = {
        'asset': {'version': '2.0', 'generator': 'MergeGLB.py'},
        'scene': 0,
        'scenes': [{'nodes': [0]}],
        'nodes': [{'mesh': 0, 'name': 'Merged'}],
        'meshes': [{'name': 'Merged', 'primitives': primitives}],
        'materials': merger.materials,
        'accessors': accessors,
        'bufferViews': layout.views,
        'buffers': [{'byteLength': layout.size}],
    }
    if images:
        doc['images'] = images
    if merger.textures:
        textures = []
        for (image_id, sampler_id) in merger.textures:
            texture = {'source': image_id}
            if sampler_id is not None:
                texture['sampler'] = sampler_id
            textures.append(texture)
        doc['textures'] = textures
    if merger.samplers:
        doc['samplers'] = [json.loads(k) for k in merger.samplers]
    return doc, layout, geometry_bytes, image_bytes


def write_glb(path, doc, layout):
    json_bytes = json.dumps(doc, separators=(',', ':')).encode('utf-8')
    json_bytes += b' ' * (-len(json_bytes) % 4)
    total = 12 + 8 + len(json_bytes) + 8 + layout.size
    with open(path, 'wb') as out:
        out.write(struct.pack('<III', GLB_MAGIC, GLB_VERSION, total))
        out.write(struct.pack('<II', len(json_bytes), CHUNK_JSON))
        out.write(json_bytes)
        out.write(struct.pack('<II', layout.size, CHUNK_BIN))
        for blob in layout.blobs:
            out.write(blob)
            length = blob.nbytes if isinstance(blob, np.ndarray) else len(blob)
            out.write(b'\0' * (-length % 4))
    return total


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    parser = argparse.ArgumentParser(description='Bake node transforms and merge same-material meshes of many .glb files into one .glb')
    parser.add_argument('input_dir', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--limit', type=int, default=0, help='only process the first N files')
    args = parser.parse_args()

    files = sorted(args.input_dir.glob('*.glb'))
    if args.limit:
        files = files[:args.limit]
    merger = Merger()
    start = time.time()
    for number, path in enumerate(files, 1):
        glb = GlbFile(path)
        merger.add_file(glb)
        glb.close()
        print(f'[{number}/{len(files)}] {path.name}: materials {len(merger.materials)}, images {len(merger.raw_images)}, '
              f'vertices {merger.input_vertices}, triangles {merger.input_triangles} ({time.time() - start:.0f}s)', flush=True)

    with ThreadPoolExecutor(max_workers=8) as pool:
        encoded_images = list(pool.map(encode_image, merger.raw_images))
    merger.raw_images = None

    doc, layout, geometry_bytes, image_bytes = build_output(merger, encoded_images)
    total = 12 + 8 + 8 + layout.size
    print(f'geometry {geometry_bytes / 2**20:.0f} MB, images {image_bytes / 2**20:.0f} MB, total about {total / 2**20:.0f} MB')
    if total > GLB_SIZE_LIMIT:
        print('result exceeds the 4 GB glb limit, nothing written')
        return 2

    args.output.parent.mkdir(parents=True, exist_ok=True)
    total = write_glb(args.output, doc, layout)
    print(f'wrote {args.output} ({total / 2**20:.0f} MB): {len(doc["materials"])} materials, {len(doc.get("textures", []))} textures, '
          f'{len(doc.get("images", []))} images, {merger.input_vertices} vertices, {merger.input_triangles} triangles, '
          f'{merger.flipped_instances} mirrored instances')
    print('bounds min', merger.bounds_min.tolist(), 'max', merger.bounds_max.tolist())
    return 0


if __name__ == '__main__':
    sys.exit(main())
