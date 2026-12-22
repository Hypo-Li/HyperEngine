#!/usr/bin/env python3
# 抓取一份远程托管的 SOG LOD 数据集(lod-meta.json + 若干节点各自的 meta.json + webp),
# 在本地按原始相对路径原样落盘, 使得下载下来的目录可以直接被
# Source/Test/GSplat2/SogLoader.cpp / LodManager 就地读取(不需要改 lod-meta.json 里的任何
# filenames/files 字段, 因为本地相对路径结构和远程完全一致)。
#
# 结构:
#   - 顶层 lod-meta.json 的 "filenames" 数组: 每一项是一个"节点 meta.json"的相对路径(可能带
#     子目录, 例如 "node_0/meta.json")。
#   - 每个节点 meta.json 内部有若干个量化字段对象(means/scales/quats/sh0, 可能还有 shN 等),
#     每个对象都有一个 "files" 数组, 存的是webp 文件名(相对于这个 meta.json 自己所在的目录)。
#
# 这里不写死具体字段名 —— 通用扫描 meta.json 里所有"带 files 数组"的对象, 这样即使数据集
# 之后新增/去掉某个量化分量(比如 shN), 脚本不需要跟着改。
#
# 依赖: requests (pip install requests)
#
# 用法:
#   python FetchSogLod.py <lod-meta.json 的 URL> -o <本地输出目录> [-j 并发数] [--force]

import argparse
import json
import os
import sys
import time
import urllib.parse

import requests

DEFAULT_HEADERS = {
    "User-Agent": "Mozilla/5.0 (compatible; FetchSogLod/1.0)",
}


def fetch_bytes(session: requests.Session, url: str, retries: int = 3, timeout: float = 30.0) -> bytes:
    last_error = None
    for attempt in range(retries):
        try:
            resp = session.get(url, headers=DEFAULT_HEADERS, timeout=timeout)
            resp.raise_for_status()
            return resp.content
        except requests.RequestException as e:
            last_error = e
            if attempt + 1 < retries:
                time.sleep(1.5 * (attempt + 1))
    raise RuntimeError(f"下载失败(重试 {retries} 次仍失败): {url}") from last_error


def save_bytes(dest_path: str, data: bytes) -> None:
    os.makedirs(os.path.dirname(dest_path) or ".", exist_ok=True)
    with open(dest_path, "wb") as f:
        f.write(data)


def download_one(session: requests.Session, url: str, dest_path: str, force: bool) -> str:
    if not force and os.path.isfile(dest_path) and os.path.getsize(dest_path) > 0:
        return "skip"
    data = fetch_bytes(session, url)
    save_bytes(dest_path, data)
    return "ok"


def collect_file_refs(meta_json: dict) -> list:
    # 通用扫描: meta.json 顶层任意字段, 只要值是个 dict 且含有 "files" 数组, 就把里面的文件名
    # 当成要下载的 webp(不假设具体字段名, 兼容 means/scales/quats/sh0/shN 或未来新增字段)。
    refs = []
    for key, value in meta_json.items():
        if isinstance(value, dict):
            files = value.get("files")
            if isinstance(files, list):
                for name in files:
                    if isinstance(name, str) and name:
                        refs.append(name)
    return refs


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.strip().split("\n\n")[0] if __doc__ else "")
    parser.add_argument("lod_meta_url", help="lod-meta.json 的 URL")
    parser.add_argument("-o", "--output", default="lod_dataset", help="本地输出目录(默认 ./lod_dataset)")
    parser.add_argument("-j", "--jobs", type=int, default=8, help="并发下载数(默认 8)")
    parser.add_argument("--force", action="store_true", help="即使本地已存在同名文件也强制重新下载")
    args = parser.parse_args()

    out_dir = args.output
    os.makedirs(out_dir, exist_ok=True)

    session = requests.Session()

    # 1) 下载顶层 lod-meta.json
    print(f"[1/3] 下载 lod-meta.json: {args.lod_meta_url}")
    lod_meta_bytes = fetch_bytes(session, args.lod_meta_url)
    lod_meta_local_path = os.path.join(out_dir, "lod-meta.json")
    save_bytes(lod_meta_local_path, lod_meta_bytes)
    lod_meta = json.loads(lod_meta_bytes)

    filenames = lod_meta.get("filenames")
    if not isinstance(filenames, list) or not filenames:
        print("lod-meta.json 里没有找到非空的 filenames 数组, 没有可下载的节点 meta.json", file=sys.stderr)
        return 1

    # 节点 meta.json 的远程 URL / 本地路径是相对 lod-meta.json 自身位置解析的
    node_meta_tasks = []  # (url, local_path)
    for rel_name in filenames:
        node_url = urllib.parse.urljoin(args.lod_meta_url, rel_name)
        node_local_path = os.path.join(out_dir, rel_name)
        node_meta_tasks.append((rel_name, node_url, node_local_path))

    # 2) 下载所有节点 meta.json(数量通常不大, 顺序下载即可, 顺便直接解析出 webp 引用列表)
    print(f"[2/3] 下载 {len(node_meta_tasks)} 个节点 meta.json ...")
    webp_tasks = []  # (url, local_path)
    failed_meta = []
    for i, (rel_name, node_url, node_local_path) in enumerate(node_meta_tasks):
        try:
            status = download_one(session, node_url, node_local_path, args.force)
        except RuntimeError as e:
            print(f"  [{i + 1}/{len(node_meta_tasks)}] 失败: {rel_name} ({e})", file=sys.stderr)
            failed_meta.append(rel_name)
            continue

        with open(node_local_path, "r", encoding="utf-8") as f:
            node_meta = json.load(f)

        webp_names = collect_file_refs(node_meta)
        node_dir_url = node_url
        node_dir_local = os.path.dirname(node_local_path)
        for webp_name in webp_names:
            webp_url = urllib.parse.urljoin(node_dir_url, webp_name)
            webp_local_path = os.path.join(node_dir_local, webp_name)
            webp_tasks.append((webp_url, webp_local_path))

        print(f"  [{i + 1}/{len(node_meta_tasks)}] {status}: {rel_name} ({len(webp_names)} 个 webp)")

    # 去重(理论上不会跨节点重名, 但同一节点内 means_l/means_u 等本来就各不相同, 这里仅做保险)
    unique_webp_tasks = list({(url, path): None for url, path in webp_tasks}.keys())

    # 3) 并发下载所有 webp 文件
    print(f"[3/3] 下载 {len(unique_webp_tasks)} 个 webp 文件(并发 {args.jobs}) ...")
    from concurrent.futures import ThreadPoolExecutor, as_completed

    ok_count = 0
    skip_count = 0
    failed_webp = []
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = {
            pool.submit(download_one, session, url, path, args.force): (url, path)
            for url, path in unique_webp_tasks
        }
        done = 0
        total = len(futures)
        for future in as_completed(futures):
            url, path = futures[future]
            done += 1
            try:
                status = future.result()
                if status == "ok":
                    ok_count += 1
                else:
                    skip_count += 1
            except RuntimeError as e:
                print(f"  [{done}/{total}] 失败: {path} ({e})", file=sys.stderr)
                failed_webp.append(path)
                continue
            if done % 20 == 0 or done == total:
                print(f"  进度: {done}/{total}")

    print()
    print("完成:")
    print(f"  节点 meta.json: {len(node_meta_tasks) - len(failed_meta)}/{len(node_meta_tasks)} 成功")
    print(f"  webp: 新下载 {ok_count}, 跳过(已存在) {skip_count}, 失败 {len(failed_webp)}")
    print(f"  输出目录: {os.path.abspath(out_dir)}")

    if failed_meta or failed_webp:
        print()
        print("以下文件下载失败, 可以重新运行本脚本(已下载好的会被跳过)重试:", file=sys.stderr)
        for name in failed_meta:
            print(f"  - {name}", file=sys.stderr)
        for path in failed_webp:
            print(f"  - {path}", file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
