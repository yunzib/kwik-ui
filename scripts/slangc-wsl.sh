#!/usr/bin/env bash
# ============================================================================
# scripts/slangc-wsl.sh — WSL 下借用 Windows Vulkan SDK 的 slangc.exe
#
# 背景：着色器只需在**宿主**侧编译（slangc 出 SPIR-V，spv_to_header.cmake 再
# 转成 C 头内嵌进 kwik_render），与目标架构无关。Linux ARM 交叉构建时 WSL 若
# 没装原生 Slang，可直接复用 Windows 已装 Vulkan SDK 的 slangc.exe（WSL2
# interop），无需再下载一份 Linux 版。
#
# 用法：
#   cmake ... -DSLANGC=<仓库>/scripts/slangc-wsl.sh
#   （cmake/toolchain-linux-aarch64.cmake 在找不到原生 slangc 时会自动选中）
#
# 环境变量：
#   KWIK_SLANGC_WIN  slangc.exe 绝对路径，例如
#                    /mnt/c/VulkanSDK/1.4.350.0/Bin/slangc.exe
#                    缺省按 /mnt/c/VulkanSDK/*/Bin/slangc.exe 探测（取字典序最后）
#
# 约束：slangc 的全部参数都是“源文件 / -o 输出文件”这种绝对 Linux 路径，
# 这里逐个经 wslpath 转成 Windows 路径；其它参数（-entry/-stage/...）原样
# 透传。输出经 \\wsl.localhost\... 写回 WSL 文件系统，spv_to_header.cmake
# 随后按 Linux 路径读取，无额外拷贝。
# ============================================================================
set -euo pipefail

exe="${KWIK_SLANGC_WIN:-}"
if [[ -z "$exe" ]]; then
    # 字典序最后 = 版本号最大（1.4.x 位数一致时成立）；多 SDK 并存时用
    # KWIK_SLANGC_WIN 显式指定
    for c in /mnt/c/VulkanSDK/*/Bin/slangc.exe; do
        [[ -f "$c" ]] && exe="$c"
    done
fi
if [[ -z "$exe" || ! -f "$exe" ]]; then
    echo "slangc-wsl: 未找到 slangc.exe（用 KWIK_SLANGC_WIN 指定）" >&2
    exit 127
fi

args=()
for a in "$@"; do
    if [[ "$a" == /* ]]; then
        args+=("$(wslpath -w "$a")")
    else
        args+=("$a")
    fi
done
exec "$exe" "${args[@]}"
