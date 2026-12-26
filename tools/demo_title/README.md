# Lighthouse: a small Xbox program of our own

An original scene (an island at dusk, a lighthouse, a boat) drawn with the console's GPU. It is **not a game**: nothing
to play, no sound, nothing taken from a game or an SDK. It exists to try the app end to end (add, prepare, start, menu)
and to make the pictures of the [README](../../README.md) without a real game.

```bash
python3 tools/demo_title/build.py default.xbe                               # « Lighthouse », title ID 58420101
python3 tools/demo_title/build.py default.xbe --name "My test" --id 58420102  # another name in the library
```

It needs a `gcc` that takes `-m32` (no 32-bit library) and GNU `ld` / `objcopy`. Put `default.xbe` in a folder of its own
inside your games folder, open it in the app, **Prepare**, then **Play**.

- `demo.c`: the program: no C library, five kernel calls, a thread of its own (save states can be
  tried with it), a push buffer it fills itself (60 frames per second).
- `build.py`: compiles it and writes the XBE (headers, certificate, two sections, kernel thunk table). The file is not
  signed: it is for XRecomp, not for a console.

## The README's pictures

`docs/images/readme/` was made with this program and 15 copies of it under invented names, with invented covers, in the
real app on an Android emulator (1920 × 1080 for a handheld, 1080 × 2340 for a phone), new interface on. The covers, play
times and states of these 15 titles were written into the app's files for the pictures. The clips are `adb shell
screenrecord` recordings turned into animated WebP with ffmpeg; `clip-prepare` is sped up 8 times while it prepares, and the
black screen of the start is cut.
