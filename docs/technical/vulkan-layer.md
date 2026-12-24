# The Vulkan layer

`src/vk/` is what a console's Vulkan renderer stands on. Nothing in it knows the Xbox, which is its first user
([gpu-backend.md](gpu-backend.md#vulkan-experimental)). A CMake project includes `src/vk/host_vk.cmake` and links
`host_vk`; it needs C++ enabled, for glslang.

| File | What it does |
|---|---|
| `host_vk_dev` | Opens Vulkan 1.1 at run time (the player's own driver too), proves it works, else says why. Command buffers, streamed memory, buffers and images, objects freed once the GPU is done with them. |
| `host_vk_maker` | Shaders from GLSL text and pipelines from a key of the console's, made on a worker thread. A batch waits a few milliseconds at most. What a title used is made ahead at its next start. |
| `host_vk_store` | The files behind that: `vulkan.list` and the driver's `vulkan.cache`, in a directory the console gives. |
| `host_vk_sets` | Descriptor sets of textures, written once and bound again for as long as the textures live. |
| `host_vk_share` | A finished frame as a texture of the window's OpenGL context, without the CPU (Android, Linux). |
| `host_vk_glsl` | GLSL to SPIR-V. |

A console brings:
- its GLSL, for Vulkan 1.1;
- a pipeline key that starts with `HostVkKey`, and `make`, which turns a key into a `VkPipeline` (`HostVkMaking`);
- its render passes, layouts and textures;
- where a title's files go.

`tests/host_vk` is the smallest renderer on it: triangles through the maker, read back, then a second run from disk.

Users: the Xbox. The GameCube's GX renderer and the Xbox 360's, both OpenGL today, are the ones that could move to it. The
Nintendo 64's Vulkan renderer (paraLLEl-RDP) has its own layer and stays on it.

Limits today: one renderer per process, one queue.
