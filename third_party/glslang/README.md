# glslang (vendored, cut down)

Khronos' reference GLSL compiler. The Xbox's Vulkan renderer (`src/gpu/nv2a_vk.c`) writes a shader per effect a game
uses, as GLSL, and this turns it into the SPIR-V Vulkan takes (`src/gpu/nv2a_vk_glsl.cpp`, its only caller).

## Source

- <https://github.com/KhronosGroup/glslang>, tag `vulkan-sdk-1.4.370.0`, commit
  `d1af4663be4afac702c852479b233a93272165b9` (version 16.7.0).
- Archive: `https://codeload.github.com/KhronosGroup/glslang/tar.gz/d1af4663be4afac702c852479b233a93272165b9`, SHA-256
  `74806a9792383a064bff66be49fa205aaef241a13b4fb517ccb3a41b0a089413`.

## Licence

BSD 3-Clause for most of it, with files under BSD 2-Clause, MIT, Apache 2.0 and NVIDIA's preprocessor licence. The
parser (`glslang_tab.cpp`) is Bison output, under Bison's exception, which allows any licence for the whole.
`LICENSE.txt` is upstream's, unchanged; the app carries it as `LICENSES/BSD-3-Clause-glslang.txt`.

## Trimmed

Kept: the GLSL front end, the SPIR-V writer, the Unix threading file. Left out: the HLSL front end, reflection's C
interface, the optimiser glue (no SPIRV-Tools), the disassembler, the command line tools, the tests, the grammar source,
the resource limits table (ours is in `nv2a_vk_glsl.cpp`) and the headers none of what is left includes. No source file
is changed. `glslang/build_info.h` is what upstream's `build_info.py` writes for this version, and `CMakeLists.txt` is
ours.

`tools/vendor_glslang.py ARCHIVE` checks a downloaded archive's SHA-256 and compares every file here with it.
