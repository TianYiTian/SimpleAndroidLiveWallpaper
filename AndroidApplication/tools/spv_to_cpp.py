#!/usr/bin/env python3
"""将 SPIR-V 二进制文件转换为 C++ uint32_t 数组"""

import pathlib
import struct
import sys

def convert_spv_to_cpp(spv_path: str, symbol_name: str) -> str:
    """将单个 SPIR-V 文件转换为 C++ 数组定义"""
    data = pathlib.Path(spv_path).read_bytes()

    if len(data) % 4 != 0:
        raise ValueError(f"{spv_path}: SPIR-V 字节数不是 4 的倍数")

    words = struct.unpack("<%dI" % (len(data) // 4), data)

    lines = [f"const uint32_t {symbol_name}[] = {{"]

    for i in range(0, len(words), 8):
        chunk = words[i:i+8]
        line = ", ".join(f"0x{w:08x}u" for w in chunk)
        lines.append(f"    {line},")

    lines.append("};")
    lines.append(f"const size_t {symbol_name}Size = sizeof({symbol_name});")

    return "\n".join(lines)

def main():
    shaders = [
        ("build/spv/bitmap.vert.spv", "kBitmapVertSpv"),
        ("build/spv/bitmap.frag.spv", "kBitmapFragSpv"),
        ("build/spv/bitmap_edge_simple.frag.spv", "kBitmapEdgeSimpleFragSpv"),
        ("build/spv/bitmap_edge_detailed.frag.spv", "kBitmapEdgeDetailedFragSpv"),
        ("build/spv/bitmap_frame.frag.spv", "kBitmapFrameFragSpv"),
    ]

    print("#include \"render_core/layer_shaders.h\"")
    print()
    print("namespace render_core {")
    print()

    for spv_path, symbol in shaders:
        print(f"// Generated from {spv_path}")
        print(convert_spv_to_cpp(spv_path, symbol))
        print()

    print("}  // namespace render_core")

if __name__ == "__main__":
    main()
