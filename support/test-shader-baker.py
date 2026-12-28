#!/usr/bin/env python3
"""Exercise Purr's shader baker and pack reader on a rendering Mac.

Run python3 support/test-shader-baker.py /path/to/purr [--driver vulkan].
To test the Metal-only editor, add --vulkan-player /path/to/vulkan-capable-purr.
Temporary exports need a working GPU and Metal exports need Xcode's Metal tools.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory
from zipfile import ZipFile


def make_project(root, driver):
    files = {
        "project.godot": f'''config_version=5
[application]
config/name="Baker regression"
run/main_scene="res://main.tscn"
[rendering]
rendering_device/driver.macos="{driver}"
textures/vram_compression/import_etc2_astc=true
[xr]
shaders/enabled=true
''',
        "export_presets.cfg": '''[preset.0]
name="macOS"
platform="macOS"
runnable=true
export_filter="all_resources"
include_filter=""
exclude_filter=""
export_path=""
[preset.0.options]
binary_format/architecture="arm64"
application/min_macos_version_arm64="13.00"
shader_baker/enabled=true
''',
        "main.tscn": '''[gd_scene load_steps=2 format=3]
[ext_resource type="Script" path="res://main.gd" id="1"]
[node name="Pair" type="Node3D"]
script = ExtResource("1")
''',
        "saved.tres": '''[gd_resource type="ShaderMaterial" load_steps=2 format=3]
[ext_resource type="Shader" path="res://saved.gdshader" id="1"]
[resource]
shader = ExtResource("1")
''',
        "saved.gdshader": '''shader_type spatial;
render_mode unshaded;
void fragment() { ALBEDO = vec3(0.03, 0.22, 0.51); }
''',
        "direct.gdshader": '''shader_type spatial;
render_mode unshaded, shadows_disabled;
#include "res://palette.gdshaderinc"
void fragment() { ALBEDO = panel_colour; }
''',
        "palette.gdshaderinc": '''#include "res://gain.gdshaderinc"
const vec3 panel_colour = vec3(gain, 0.012, 0.03);
''',
        "gain.gdshaderinc": "const float gain = 0.85;\n",
        "values.glsl": '''#[versions]
first = "#define STEP 3u";
second = "#define STEP 8u";
#[compute]
#version 450
VERSION_DEFINES
#include "amount.glslinc"
layout(local_size_x = 1) in;
layout(set = 0, binding = 0, std430) restrict buffer Result {
    uint value;
} result;
void main() {
    result.value = STEP + BASE;
}
''',
        "amount.glslinc": "#define BASE 10u\n",
        "main.gd": '''extends Node3D

func _process(delta: float) -> void:
    RenderingServer.force_draw(false, delta)

func _ready() -> void:
    var file: RDShaderFile = load("res://values.glsl")
    RenderingServer.call_on_render_thread(_check_compute.bind(file))
    add_child(Camera3D.new())
    var direct := ShaderMaterial.new()
    direct.shader = load("res://direct.gdshader")
    for i in 2:
        var panel := MeshInstance3D.new()
        panel.mesh = BoxMesh.new()
        panel.position = Vector3(i - 0.5, 0, -2)
        panel.material_override = direct if i else load("res://saved.tres")
        add_child(panel)
    for i in 8:
        await RenderingServer.frame_post_draw
    var image := get_viewport().get_texture().get_image()
    var size := image.get_size()
    var a := image.get_pixelv(Vector2i(size.x * 0.38, size.y * 0.5))
    var b := image.get_pixelv(Vector2i(size.x * 0.62, size.y * 0.5))
    print("Panel check ", a.b, " ", b.r)
    get_tree().quit(0 if a.b > a.r and b.r > b.b else 1)

func _check_compute(file: RDShaderFile) -> void:
    var first := file.get_spirv("first")
    var second := file.get_spirv("second")
    var a := _read_value(first)
    var b := _read_value(second)
    first.set_stage_bytecode(RenderingDevice.SHADER_STAGE_COMPUTE,
            second.get_stage_bytecode(RenderingDevice.SHADER_STAGE_COMPUTE))
    var edited := _read_value(first)
    print("Compute check ", a, " ", b, " ", edited)

func _read_value(code: RDShaderSPIRV) -> int:
    var device := RenderingServer.get_rendering_device()
    var shader := device.shader_create_from_spirv(code)
    var pipeline := device.compute_pipeline_create(shader)
    var buffer := device.storage_buffer_create(4)
    var output := RDUniform.new()
    output.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
    output.binding = 0
    output.add_id(buffer)
    var uniforms := device.uniform_set_create([output], shader, 0)
    var commands := device.compute_list_begin()
    device.compute_list_bind_compute_pipeline(commands, pipeline)
    device.compute_list_bind_uniform_set(commands, uniforms, 0)
    device.compute_list_dispatch(commands, 1, 1, 1)
    device.compute_list_end()
    var result := device.buffer_get_data(buffer).decode_u32(0)
    for rid in [uniforms, buffer, pipeline, shader]:
        device.free_rid(rid)
    return result
''',
    }
    root.mkdir()
    for name, text in files.items():
        (root / name).write_text(text, encoding="utf-8")


def run(editor, driver, home, *flags):
    (home / "Library/Application Support/Purr").mkdir(exist_ok=True, parents=True)
    command = [editor, "--rendering-driver", driver, "--audio-driver", "Dummy", "--verbose", *flags]
    result = subprocess.run(command, cwd=home, env=dict(os.environ, HOME=str(home)),
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=240)
    if result.returncode or re.search(r"^(?:SCRIPT |SHADER )?ERROR:", result.stdout, re.M):
        raise RuntimeError(f"{command} failed\n{result.stdout}")
    return result.stdout


def check(editor, export_driver, work, vulkan_player=None):
    project = work / "project"
    driver = "vulkan" if vulkan_player else export_driver
    make_project(project, driver)
    group = "SceneForwardClusteredShaderRD/"

    def export(label):
        pack = work / (label + ".zip")
        build = run(editor, export_driver, work / "build", "--path", project, "--export-pack", "macOS", pack)
        expected = 2 if label in ("original", "changed") else 0
        if build.count("Baked compute shader: res://values.glsl") != expected:
            raise RuntimeError(f"{label} did not bake exactly the changed compute versions")
        with ZipFile(pack) as archive:
            keys = {name.split(group)[1] for name in archive.namelist()
                    if group in name and name.endswith(f".{driver}.cache")}
            if driver == "vulkan":
                # Image atomics and the memory model are chosen by the player's GPU.
                for fog in ("VolumetricFogShaderRD", "VolumetricFogProcessShaderRD"):
                    groups = {name.split(f"/{fog}/")[1].split("/")[0] for name in archive.namelist()
                              if f"/{fog}/" in name and name.endswith(".vulkan.cache")}
                    if len(groups) != 4:
                        raise RuntimeError(f"{fog} is missing a device configuration")
        if not keys:
            raise RuntimeError("Pack has no baked scene shaders")
        log = run(vulkan_player or editor, driver, work / label, "--main-pack", pack,
                  "--disable-render-loop", "--quit-after", "200")
        # The third dispatch replaces the first program after load. It must
        # use the edited stage instead of consulting the stored binary.
        expected = "13 18 18" if label == "original" else "34 39 39"
        if (f"Compute check {expected}" not in log or
                log.count("Using baked device shader: res://values.glsl") != 2):
            raise RuntimeError(f"{label} used the wrong compute versions\n{log}")
        pixels = re.search(r"^Panel check ([\d.]+) ([\d.]+)", log, re.M)
        if not pixels:
            raise RuntimeError(f"No rendered panels\n{log}")
        # Starting the player from an editor build must not compile the texture inspector.
        prefixes = ("Shader cache miss for " + group, "Shader cache miss for VolumetricFog",
                    "Shader cache miss for CanvasShaderRD/")
        misses = [line for line in log.splitlines() if line.startswith(prefixes)]
        if misses:
            raise RuntimeError(f"Unexpected startup shader compilation for {label}: " + "\n".join(misses))
        print(label, len(keys), "scene groups, panel samples", *pixels.groups(), flush=True)
        return keys, tuple(map(float, pixels.groups()))

    before, bright = export("original")
    (project / "gain.gdshaderinc").write_text("const float gain = 0.24;\n", encoding="utf-8")
    (project / "amount.glslinc").write_text("#define BASE 31u\n", encoding="utf-8")
    after, dim = export("changed")
    changed = after - before
    if len(changed) < 2 or len(changed) != len(before - after):
        raise RuntimeError("Nested include did not replace the direct shader's groups")
    if abs(bright[0] - dim[0]) > 0.01 or bright[1] - dim[1] < 0.1:
        raise RuntimeError("Include edit should dim only the right panel")

    saved = project / "saved.gdshader"
    saved.write_text(saved.read_text(encoding="utf-8").replace("0.51", "0.17"), encoding="utf-8")
    edited, second = export("saved")
    if len(edited - after) < 2 or len(edited - after) != len(after - edited):
        raise RuntimeError("Saved material retained the wrong shader groups")
    if dim[0] - second[0] < 0.1 or abs(dim[1] - second[1]) > 0.01:
        raise RuntimeError("Saved shader edit should dim only the left panel without recompiling")

    # Damage only a temporary export cache entry, keeping the shader sources unchanged.
    key = sorted(changed)[0]
    entry, = (project / ".godot/exported").glob(f"*/shader_baker/macOS/{driver}/{group}{key}")
    kept = {item: item.stat().st_mtime_ns for item in entry.parents[2].rglob(f"*.{driver}.cache")
            if item != entry}
    if len(kept) < 2:
        raise RuntimeError("No independent shader groups to check for reuse")
    entry.write_bytes(entry.read_bytes()[:16])
    repaired, pixels = export("repaired")
    if repaired != edited or pixels != second or entry.stat().st_size <= 16:
        raise RuntimeError("Truncated cache was reused or an unrelated shader changed")
    if any(item.stat().st_mtime_ns != stamp for item, stamp in kept.items()):
        raise RuntimeError("Repair recompiled an already complete shader group")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--driver", choices=("metal", "vulkan"), default="metal")
    mode.add_argument("--vulkan-player", type=Path,
                      help="Export on Metal and run the pack with this Vulkan-capable Purr binary")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="purr-shaders-") as directory:
        check(args.editor.resolve(), args.driver, Path(directory).resolve(),
              args.vulkan_player.resolve() if args.vulkan_player else None)
