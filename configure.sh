#!/usr/bin/env bash
# 生成构建系统(cmake -S/-B), 只需要跑一次; 之后除非改了 CMakeLists.txt/依赖列表, 不需要
# 重新跑。用 Ninja Multi-Config, 单个 Build/ 目录内自动分 Build/Debug、Build/Release,
# 和 Windows 那种单目录多 config 的用法对齐。
# 用法: ./configure.sh
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="$SCRIPT_DIR/Build"
VCPKG_ROOT="${VCPKG_ROOT:-$HOME/dev/vcpkg}"

if [ ! -d "$VCPKG_ROOT" ]; then
    echo "error: VCPKG_ROOT 不存在于 $VCPKG_ROOT, 请设置 VCPKG_ROOT 环境变量指向 vcpkg 目录" >&2
    exit 1
fi

cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR"     -G "Ninja Multi-Config"     -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
