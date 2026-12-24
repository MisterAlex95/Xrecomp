# The Xbox renderer's CPU cost, without a game

`run.sh` sends synthetic frames (1000 objects) through the real pushbuffer walker, executor and each back end, over an
OpenGL and a Vulkan that do nothing, and prints the time, the calls and, with valgrind, the instructions of a frame.
Compare two builds by their calls and instructions (or one build with an optimisation off:
`docker run -e RECOMP_PB_RUNS=0 …`): both are stable on a loaded machine, the times are not. `REALGL=1` and `REALVK=1`
keep the driver's own work for our calls and drop only the drawing. It covers neither the title's own code, the sound nor
the GPU, and a gain here is a PC's: the device's comes from the in-game Benchmark
([app-shell.md](../../../docs/android/app-shell.md#game-performance)).

`profile.sh` runs the same scenes to make `src/gpu/nv2a.profdata`, which the release `libmain.so` is compiled with
(`android/app/src/main/cpp/CMakeLists.txt`): the compiler then knows which way the branches of the executor and the
renderers usually go. Only the functions that ran are kept, so nothing a game uses and the bench does not is made slower.
A function whose branches changed since is compiled without it (clang says how many): run the script again after a large
change.
