#!/usr/bin/env python3
"""Generate GLSL 330 / ESSL 300 shader headers from Slang sources.

Pipeline: shaders/<name>.slang --slangc--> SPIR-V --spirv-cross--> GLSL 330 / ESSL 300
The generated header is committed so GL/GLES-only builds do not need the Vulkan SDK.
Run with --check in CI to verify the committed header matches the Slang sources.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

SHADERS = ["rect", "glyph", "image", "triangle", "backdrop", "backdrop_quad"]

# Binding qualifiers are not valid core GL 3.3 / ESSL 300 syntax without extensions;
# bindings are assigned at runtime through the GL API instead.
RE_BINDING_BLOCK = re.compile(r"layout\(binding\s*=\s*\d+,\s*(std140|std430)\)")
RE_BINDING_SAMPLER = re.compile(r"layout\(binding\s*=\s*\d+\)\s*")

EXTENSION_BLOCK = """#ifdef GL_ARB_shading_language_420pack
#extension GL_ARB_shading_language_420pack : require
#endif
"""


def find_tool(name: str, explicit: str | None) -> str:
    if explicit:
        return explicit
    found = shutil.which(name)
    if found:
        return found
    raise SystemExit(f"required tool not found in PATH: {name}")


def postprocess(src: str, es: bool, stage: str, name: str) -> str:
    out = src.replace(EXTENSION_BLOCK, "")
    out = RE_BINDING_BLOCK.sub(r"layout(\1)", out)
    out = RE_BINDING_SAMPLER.sub("", out)
    if es:
        # Precise SDF / clip / UV math needs highp in ESSL 300.
        out = out.replace("precision mediump float;", "precision highp float;")
    if stage == "vert":
        # GLSL links varyings by name (Vulkan links by location). Normalize both sides
        # to one shared prefix so vertex outputs and fragment inputs match.
        out = out.replace("entryPointParam_vertexMain_", "kwikV_")
        # Integer varyings must be flat on both sides; SPIRV-Cross only emits it on some stages.
        out = re.sub(r"(?m)^out (int|uint) (kwikV_[A-Za-z0-9_]+);", r"flat out \1 \2;", out)
        # Vulkan NDC Y points down (render pass uses positive viewport); GL NDC Y points up.
        # Flip only the final clip-space position so glyph snapping / SDF math stay identical.
        if "void main()" in out:
            out = out.replace("void main()", "void kwik_main()", 1)
            out += "\nvoid main()\n{\n    kwik_main();\n    gl_Position.y = -gl_Position.y;\n}\n"
    else:
        out = re.sub(r"\binput_([A-Za-z0-9_]+)", r"kwikV_\1", out)
        if name == "backdrop_quad":
            # GL FBO textures have texel row 0 at the bottom (opposite of the top-down
            # UV convention used by the shared backdrop shader); flip V when sampling.
            out = out.replace(
                "vec2 viewport = vec2(pc.viewportW, pc.viewportH);",
                "vec2 viewport = vec2(pc.viewportW, pc.viewportH);\n    vec2 viewportFlip = vec2(viewport.x, -viewport.y);",
            )
            out = re.sub(r"/ viewport\b", "/ viewportFlip + vec2(0.0, 1.0)", out)
        # Vulkan SV_Position / gl_FragCoord origin is top-left; GL fragment origin is bottom-left.
        # Reconstruct top-down fragment coordinates for the shared SDF clip math.
        if "gl_FragCoord" in out:
            out = out.replace("gl_FragCoord", "kwikFragCoord()")
            helper = (
                "uniform vec2 uKwikViewportSize;\n"
                "vec4 kwikFragCoord() {\n"
                "    return vec4(gl_FragCoord.x, uKwikViewportSize.y - gl_FragCoord.y, gl_FragCoord.z, gl_FragCoord.w);\n"
                "}\n\n"
            )
            out = out.replace("void main()", helper + "void main()", 1)
    out = re.sub(r"\n{3,}", "\n\n", out)
    return out


def compile_shader(slangc: str, spirv_cross: str, src: Path, work: Path, name: str) -> dict[str, str]:
    results: dict[str, str] = {}
    for stage, entry in (("vert", "vertexMain"), ("frag", "fragmentMain")):
        spv = work / f"{name}.{stage}.spv"
        subprocess.run(
            [
                slangc,
                str(src),
                "-entry",
                entry,
                "-stage",
                "vertex" if stage == "vert" else "fragment",
                "-target",
                "spirv",
                "-profile",
                "glsl_450",
                "-o",
                str(spv),
            ],
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        for suffix, args in (
            ("330", ["--version", "330"]),
            ("es300", ["--version", "300", "--es"]),
        ):
            proc = subprocess.run(
                [spirv_cross, str(spv), *args],
                check=True,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            results[f"{stage}_{suffix}"] = postprocess(proc.stdout, suffix == "es300", stage, name)
    return results


def render_header(all_shaders: dict[str, dict[str, str]], tools_version: str) -> str:
    lines = [
        "// Auto-generated by scripts/gen_gl_shaders.py -- do not edit",
        f"// Toolchain: {tools_version}",
        "// Source: shaders/*.slang -> SPIR-V (slangc) -> GLSL 330 / ESSL 300 (spirv-cross)",
        "#pragma once",
        "",
        "namespace kwik::gl_shader {",
        "",
    ]
    for name in SHADERS:
        entries = all_shaders[name]
        for key in ("vert_330", "frag_330", "vert_es300", "frag_es300"):
            sym = f"{name}_{key}"
            lines.append(f'inline constexpr char k{name.capitalize()}_{key}[] = R"GLSL({entries[key]})GLSL";')
            lines.append("")
    lines.append("} // namespace kwik::gl_shader")
    lines.append("")
    return "\n".join(lines)


def main() -> int:
    root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser()
    parser.add_argument("--slangc")
    parser.add_argument("--spirv-cross", dest="spirv_cross")
    parser.add_argument("--out", default=str(root / "packages/render/gl/generated/gl_shaders.h"))
    parser.add_argument("--check", action="store_true", help="verify generated header matches sources")
    args = parser.parse_args()

    slangc = find_tool("slangc", args.slangc)
    spirv_cross = find_tool("spirv-cross", args.spirv_cross)
    out_path = Path(args.out)
    if not out_path.is_absolute():
        out_path = root / out_path

    version_line = "slangc + spirv-cross (see shaders/ sources; regenerate with scripts/gen_gl_shaders.py)"
    all_shaders: dict[str, dict[str, str]] = {}
    with tempfile.TemporaryDirectory(prefix="kwik_gl_shaders_") as tmp:
        work = Path(tmp)
        for name in SHADERS:
            src = root / "shaders" / f"{name}.slang"
            all_shaders[name] = compile_shader(slangc, spirv_cross, src, work, name)
        generated = render_header(all_shaders, version_line)

    if args.check:
        if not out_path.exists():
            print(f"MISSING: {out_path}")
            return 1
        current = out_path.read_text(encoding="utf-8")
        if current != generated:
            print(f"OUT OF DATE: {out_path} (run scripts/gen_gl_shaders.py)")
            return 1
        print(f"OK: {out_path}")
        return 0

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(generated, encoding="utf-8", newline="\n")
    print(f"generated {out_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
