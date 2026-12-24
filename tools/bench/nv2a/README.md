# The Xbox renderer's CPU cost, without a game

`run.sh` sends synthetic frames (1000 objects) through the real pushbuffer walker, executor and each back end, over an
OpenGL and a Vulkan that do nothing, and prints the time, the calls and, with valgrind, the instructions of a frame.
Compare two builds by their calls and instructions (or one build with an optimisation off:
`docker run -e RECOMP_PB_RUNS=0 …`): both are stable on a loaded machine, the times are not. `REALGL=1` and `REALVK=1`
keep the driver's own work for our calls and drop only the drawing. It covers neither the title's own code, the sound nor
the GPU, and a gain here is a PC's: the device's comes from the in-game Benchmark
([app-shell.md](../../../docs/android/app-shell.md#game-performance)).
