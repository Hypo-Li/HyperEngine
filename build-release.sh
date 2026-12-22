#!/usr/bin/env bash
# Release 编译: -O3 -DNDEBUG(assert 被禁用), 链接 vcpkg 的 release 库。
# 只做编译/链接(cmake --build), 不做 configure——第一次用之前先跑一遍 ./configure.sh。
# 用法: ./build-release.sh [cmake --build 的额外参数, 默认 --target Editor RenderTest]
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$SCRIPT_DIR/Build"

if [ ! -f "$BUILD_DIR/CMakeCache.txt" ]; then
    echo "error: 还没 configure 过, 请先运行 ./configure.sh" >&2
    exit 1
fi

if [ "$#" -gt 0 ]; then
    cmake --build "$BUILD_DIR" --config Release -j"$(nproc)" "$@"
else
    cmake --build "$BUILD_DIR" --config Release -j"$(nproc)" --target Editor RenderTest GSplat2
fi
