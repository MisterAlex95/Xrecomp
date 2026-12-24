# Devices: what each console needs, and Android handhelds

**Estimates, 2026-12-24.** Only what is marked **tested** below was played on a real device; every other verdict is an
estimate from the code's requirements, the chip and the few devices we know. Shops change prices, memory versions and
stock often: check before buying.

Words used:

| Word | Meaning |
|---|---|
| **tested** | played on that device: the game and the version are given |
| should work | the hardware looks sufficient for a game that XRecomp already runs |
| borderline | may start and run, with slow scenes, a lower resolution or a doubt on the driver |
| unlikely | too slow, or too little memory, for most games |
| cannot | a hard requirement is missing |

A verdict is about the hardware, not about every game: a game that starts is not a playable game, and many games do not
run on any device yet ([what runs today](../../README.md#-whats-running-today)).

## What the app requires

| | Requirement | Where it comes from |
|---|---|---|
| Android | 11 or later (API 30) | `minSdk` in `android/app/build.gradle` |
| CPU | 64-bit ARM, with a 64-bit Android (`arm64-v8a`). ARMv8.0 is enough: no newer instruction is assumed | `abiFilters`; `tools/prepare/cpu.py` adds the ARMv8.1 atomics only where the device has them |
| Graphics | OpenGL ES 3.0 | `android/app/src/main/AndroidManifest.xml` (required), used by the Xbox, Xbox 360 and GameCube renderers |
| Vulkan | **not required.** The fast N64 renderer (paraLLEl-RDP) uses Vulkan 1.1 with 8-bit and 16-bit storage; without them the N64 draws on the CPU, much slower. Frame generation needs Vulkan 1.1 (1.3 for its better model) | `consoles/n64/runtime/n64_rdp_vk.cpp`, `src/framegen/lsfg_bridge.cpp` |
| Memory page | 4 KB or 16 KB | games are linked with `max-page-size=16384` ([prepare.md](prepare.md)); a 16 KB device has not been tried |
| Storage for the app | about 60 MB to download (0.19.11), more once installed | the release's APK |
| Storage to prepare a game | 2 GB free in internal storage, or Prepare refuses; most of it is given back | `PREPARE_MIN_FREE`, `LauncherActivity.java` |

**N64 on Adreno**: on the Adreno 740, Qualcomm's own Vulkan driver did not compile the renderer's shaders, a Mesa
Turnip driver does (Settings › Graphics, [Vulkan drivers](app-shell.md#vulkan-drivers)). Turnip's device list has the
Adreno 610, 650, 722, 740, 750, 830 and 840 [T1]; the 8xx are recent, and not every downloadable build has every GPU.
**Mali and PowerVR** have no Turnip: their own driver must do, and **we have tried none**. Every Mali verdict below
carries that doubt, for the N64's Vulkan and for the OpenGL ES renderers alike.

## What each console needs

RAM is the device's total, Android's own share (about 1.5 to 3 GB) included. « Play » and « Prepare » are separate:
Prepare compiles the game on the device once, and can need more than the game.

| Console | RAM to play: minimum / recommended | RAM to Prepare: minimum / recommended | Chip and GPU: minimum | Chip and GPU: recommended | Disk per game, besides the 2 GB free to Prepare |
|---|---|---|---|---|---|
| **Xbox** | 4 / 8 GB | 4 / 8 GB (12 GB: full speed) | Snapdragon 865, Adreno 650 | Snapdragon 8 Gen 2, Adreno 740 | the disc image, up to about 7 GB; pack about 60 MB (one measured) |
| **Xbox 360** (early: no retail game playable yet) | 6 / 12 GB | 6 / 12 GB | Snapdragon 8 Gen 2, Adreno 740 | the fastest there is (Snapdragon 8 Elite) | up to about 8 GB per disc; pack not measured on a device |
| **GameCube** (first version) | 3 / 6 GB | 4 / 6 GB | Snapdragon 865, Adreno 650 | Snapdragon 8 Gen 2 or better | up to 1.4 GB per disc |
| **Nintendo 64** | 3 / 4 GB (8 GB for 4× and more) | 3 / 4 GB | 2.4 GHz Cortex-A76 class, Vulkan 1.1 | Snapdragon 865 with a Turnip driver | up to 64 MB; pack about 3 MB |
| **PlayStation** | 2 / 3 GB | 3 / 4 GB | four Cortex-A55 at 1.8 GHz | Cortex-A75 class or better | up to 0.7 GB per disc; pack a few MB |
| **Game Boy Advance** | 2 / 3 GB | 2 / 3 GB | four Cortex-A55 at 1.8 GHz | anything above | up to 32 MB; pack a few MB |

Where these numbers come from:

- **Measured**: the Prepare's memory and pack sizes ([prepare.md](prepare.md#measurements)), on the build host with
  the device's compiler. Xbox: one compile takes 163 MB in the median and up to 0.6 GB in the worst file seen. Xbox 360:
  about 200 MB a file, up to 0.39 GB. GBA, PS1, N64: about 160 MB. The lifter: up to 0.26 GB.
- **From the code**: the console's own memory (Xbox 64 MB, Xbox 360 512 MB, GameCube 40 MB, N64 8 MB, PS1 2 MB) and how
  many compiles run at once. Xbox and Xbox 360: `(free memory − 3 GB) / 512 MB`, from 1 to 5, so 5 need 5.5 GB
  **free**, which is a 12 GB device. The others keep 1 GB and count 256 MB each. With less, Prepare still runs, one
  file at a time: the app says 40 to 60 minutes under 6 GB instead of 20 to 30, and warns under 5.5 GB.
- **Estimated**: the total RAM of the table, and the chips. **The memory a game takes while it runs has not been
  measured on a device yet**, and no device with 3 to 6 GB has been tried.

The other consoles of the repository (DS, PSP, PS2, Dreamcast, 3DS) are not in the app.

## Android handhelds

Every row is an estimate, except the cells marked **tested**. « Sold » is the maker's own shop on 2026-12-24 unless
another source is named. Handhelds that run Linux only are left out (Anbernic's H700, RK3326 and RG DS Plus models,
TrimUI, and everything Powkiddy sells today).

### Snapdragon 8 Gen 2 class and above

| Handheld | Chip, GPU | RAM | Android | Sold | Xbox | Xbox 360 | GameCube | N64 | PS1 | GBA |
|---|---|---|---|---|---|---|---|---|---|---|
| **AYN Thor** Base / Pro / Max [A1] | Snapdragon 8 Gen 2, Adreno 740 | 8 / 12 / 16 GB | 13 | yes | **tested** (1) | borderline (2) | borderline | **tested** (3) | **tested** (4) | **tested** (5) |
| AYN Odin 3 [A2], Odin 3 Portal [A3] | Dragonwing Q8 (Snapdragon 8 Elite class [S1]), Adreno 830 [S1] | 8 to 16 GB | 15 | yes | should work | borderline (2) | should work (6) | borderline (7) | should work | should work |
| Retroid Pocket 6 [R1], Pocket Nova [R2] | Snapdragon 8 Gen 2 / QCS8550, Adreno 740 | 8 / 12 GB | 13 | yes | should work | borderline (2) | borderline | should work | should work | should work |
| KONKR Pocket FIT, 8 Elite [Y1] | Snapdragon 8 Elite, Adreno 830 [S2] | 8 to 16 GB | 16 [S2] | 8 GB only | should work | borderline (2) | should work (6) | borderline (7) | should work | should work |
| KONKR Pocket FIT G3 Gen 3 [Y2], AYANEO Pocket S2 / S2 Pro [Y3] | Snapdragon G3 Gen 3, Adreno A33 [S2] [S3] | 8 to 16 GB | 14 [S2] [S3] | FIT: some, S2: sold out | should work | borderline (2) | borderline | should work | should work | should work |
| AYANEO Pocket DS [Y4], ACE, DMG, EVO | Snapdragon G3x Gen 2, Adreno A32 [S3] | 8 to 16 GB | 13 [S3] | DS, DMG: some; ACE, EVO: sold out | should work | borderline (2) | borderline | should work | should work | should work |
| AYANEO Pocket VERT [Y5] | Snapdragon 8+ Gen 1, Adreno 730 [S4] | 8 / 12 GB | 14 [S4] | 12 GB only | should work | unlikely | borderline | should work | should work | should work |

### Snapdragon 865 class and Dimensity 8300

| Handheld | Chip, GPU | RAM | Android | Sold | Xbox | Xbox 360 | GameCube | N64 | PS1 | GBA |
|---|---|---|---|---|---|---|---|---|---|---|
| AYN Thor Lite [A1] | Snapdragon 865, Adreno 650 | 8 GB | 13 | yes | borderline | unlikely | borderline | should work | should work | should work |
| Retroid Pocket 5 [R3], Flip 2 (865) [R4] | Snapdragon 865, Adreno 650 | 8 / 12 GB | 13 | 5: yes; Flip 2: out of stock | borderline | unlikely | borderline | should work | should work | should work |
| MANGMI Pocket Max [M1], AIR X Pro [M2], AIR Y Pro [M3] | Snapdragon 865, Adreno 650 | 8 GB (AIR Y Pro: 4 or 8 GB) | 13 (AIR Y Pro: not checked) | yes | borderline (4 GB: long Prepare) | unlikely | borderline | should work | should work | should work |
| AYANEO Pocket MICRO 2 [Y6] | Snapdragon 865, Adreno 650 [S5] | 6 to 12 GB | 13 [S5] | 12 GB only | borderline | unlikely | borderline | should work | should work | should work |
| Anbernic RG DDS [B1] | Snapdragon G2 Gen 2, Adreno A22 | 8 / 12 GB | 16 | yes | borderline | unlikely | borderline | borderline (7) | should work | should work |
| Retroid Pocket Duo [R5], Duo Lite « Plus » [R6] | Dragonwing Q-7790, Adreno 722 | 8 GB | 16 | yes | borderline | unlikely | borderline | borderline (7) | should work | should work |
| Anbernic RG 477M [B2], RG 477V [B3], RG 557 [B4] | Dimensity 8300, **Mali**-G615 | 8 / 12 GB | 14 | yes | borderline (8) | unlikely | borderline (8) | borderline (8) | should work | should work |

### Mid-range and entry level

| Handheld | Chip, GPU | RAM | Android | Sold | Xbox | Xbox 360 | GameCube | N64 | PS1 | GBA |
|---|---|---|---|---|---|---|---|---|---|---|
| Anbernic RG 476H [B5], RG 406V, RG Cube, RG Slide, RG556 | Unisoc T820, **Mali**-G57 | 8 GB | 13 | yes | unlikely | unlikely | unlikely | borderline (8) | should work | should work |
| Retroid Pocket Classic [R7], Anbernic RG 47G1 [B6], RG 55G1 | Snapdragon G1 Gen 2, Adreno A12 | 4 / 6 GB; 4 / 8 GB | 14 | Classic: out of stock; Anbernic: yes | unlikely | unlikely | unlikely | borderline (7) | should work | should work |
| GameMT EX8 [S6] | Helio G99, **Mali**-G57 MC2 | 6 GB | 14 | resellers | unlikely | unlikely | unlikely | borderline (8) | should work | should work |
| GameMT E5 Ultra [S7] | Unisoc T620, **Mali**-G57 MP1 | 6 GB | 14 | resellers | unlikely | unlikely | unlikely | unlikely | should work | should work |
| KONKR Pocket ADVANCE [Y7], AYANEO Pocket AIR Mini [Y8] | Helio G90T, **Mali**-G76 [S8] | 3 to 6 GB; 3 / 4 GB | 12; 11 [S8] | yes | unlikely | unlikely | unlikely | borderline (8) | should work | should work |
| MANGMI AIR X [M4], AIR Y [M3], Retroid Pocket Duo Lite [R6] | Snapdragon 662 / QCS6125, Adreno 610 | 4 GB; 3 GB; 4 / 6 GB | 14; not checked; 15 | yes | unlikely | unlikely | unlikely | unlikely | should work | should work |
| Anbernic RG Rotate [B7], RG VITA [B8], RG405M / V | Unisoc T618, **Mali**-G52 | 3 GB (405: 4 GB) | 12 | yes | unlikely | unlikely | unlikely | unlikely | should work | should work |
| KONKR Pocket BLOCK [Y9] | Helio G85, **Mali**-G52 [S9] | 2 / 3 GB | 12 [S9] | yes | unlikely | unlikely | unlikely | unlikely | borderline (9) | should work |
| Anbernic RG VITA Pro [B8], RG552 [B9] | RK3576 / RK3399, **Mali** | 4 GB | 14 / 11 | yes | unlikely | unlikely | unlikely | unlikely | should work | should work |
| Anbernic RG DS [B10] | RK3568, **Mali**-G52 | 3 GB | 14 | yes | unlikely | unlikely | unlikely | unlikely | borderline (9) | should work |
| Anbernic RG353V [B11] | RK3566, **Mali** | 2 GB | 11 | yes | unlikely | unlikely | unlikely | unlikely | borderline (9) | borderline (9) |
| MagicX Zero 40 [X1] | Allwinner A133P, **PowerVR** GE8300 | 2 GB | 10 [S10] | yes | cannot | cannot | cannot | cannot | cannot | cannot |

No longer sold by their maker, or sold out everywhere on its shop: Retroid Pocket 4 / 4 Pro, Pocket G2 (stopped in
March 2026 [S11]), Powkiddy X28 (Android 11, Unisoc T618: as the T618 row), Anbernic RG505. AYN Odin 2 and Odin 2 Mini
have left AYN's shop and one Odin 2 Portal version remains (Snapdragon 8 Gen 2: as the first table's AYN Thor row, all
estimates).

Notes:

1. *Grand Theft Auto: San Andreas*, on the build just before 0.19.11: menus, intro movie and in game, picture
   complete; no speed was noted. *Star Wars: Knights
   of the Old Republic*: in game, November 2026, version not recorded. Which Thor (8, 12 or 16 GB) was not recorded.
2. Enough machine, but no retail Xbox 360 game is playable yet. *Warhammer: Battle March* went past its logos on a Thor
   with 0.13.12; that is not a playable game.
3. *The Legend of Zelda: Ocarina of Time* (PAL), Turnip driver, 4× resolution: 50 fps, its full speed, with 0.7.0; about
   40 % speed at 8× with 0.8.0.
4. *Crash Bandicoot*, 0.3.0 and 0.4.0.
5. *Pokémon Pinball: Ruby & Sapphire*, 0.3.0 and 0.4.0, 60 fps.
6. One commercial game ran at full speed on a phone with a newer GPU of this family (Adreno 840, 0.13.7). Not tried on
   these handhelds.
7. Depends on a Turnip driver that covers this GPU; without one, the slow CPU renderer.
8. Mali: no Mali device was tried with any renderer.
9. Little memory or a slow CPU: Android may close the app, mostly during Prepare.

## The most useful device to test next

1. **A Snapdragon 865 handheld** (Thor Lite, Retroid Pocket 5, MANGMI AIR X Pro or Pocket Max): it is the lowest chip we
   give for the Xbox and the GameCube, many models share it, and none was tried.
2. **A Dimensity 8300 Anbernic** (RG 477M / 477V / 557): the first Mali, which decides every Mali row.

With one, run the in-game menu's **Benchmark** from a save state and send its result
([game performance](app-shell.md#game-performance)); a [game report](https://github.com/MisterAlex95/Xrecomp/issues/new?template=game-report.yml)
with the device, the game and the version turns an estimate into « tested ».

## Sources

Read on 2026-12-24. Makers' shops first:

- AYN: [A1](https://www.ayntec.com/products/ayn-thor), [A2](https://www.ayntec.com/products/ayn-odin-3),
  [A3](https://www.ayntec.com/products/odin3-portal).
- Retroid: [R1](https://www.goretroid.com/products/retroid-pocket-6-handheld),
  [R2](https://www.goretroid.com/products/retroid-pocket-nova-handheld),
  [R3](https://www.goretroid.com/products/retroid-pocket-5-handheld),
  [R4](https://www.goretroid.com/products/retroid-pocket-flip-2),
  [R5](https://www.goretroid.com/products/retroid-pocket-duo-handheld),
  [R6](https://www.goretroid.com/products/retroid-pocket-duo-lite-handheld),
  [R7](https://www.goretroid.com/products/retroid-pocket-classic).
- Anbernic: [B1](https://anbernic.com/products/rg-dds), [B2](https://anbernic.com/products/rg477m),
  [B3](https://anbernic.com/products/rg477v), [B4](https://anbernic.com/products/rg557),
  [B5](https://anbernic.com/products/rg476h), [B6](https://anbernic.com/products/rg-47g1),
  [B7](https://anbernic.com/products/rg-rotate), [B8](https://anbernic.com/products/rgvita-rgvita-pro),
  [B9](https://anbernic.com/products/anbernic-rg552), [B10](https://anbernic.com/products/rgds),
  [B11](https://anbernic.com/products/rg353v-rg353vs).
- MANGMI: [M1](https://mangmi.com/products/mangmi-pocket-max), [M2](https://mangmi.com/products/mangmi-air-x-pro),
  [M3](https://mangmi.com/products/mangmi-air-y-air-y-pro), [M4](https://mangmi.com/products/mangmi-air-x).
- AYANEO and KONKR (memory and stock; their pages give the chip as pictures, so the chip comes from the second list):
  [Y1](https://shop.ayaneo.com/products/konkr-pocket-fit-8-elite),
  [Y2](https://shop.ayaneo.com/products/konkr-pocket-fit-g3-gen3),
  [Y3](https://shop.ayaneo.com/products/ayaneo-pocket-s2-g3-gen3),
  [Y4](https://shop.ayaneo.com/products/ayaneo-pocket-ds-g3x-gen2),
  [Y5](https://shop.ayaneo.com/products/ayaneo-pocket-vert),
  [Y6](https://shop.ayaneo.com/products/ayaneo-pocket-micro-2),
  [Y7](https://shop.ayaneo.com/products/konkr-pocket-advance),
  [Y8](https://shop.ayaneo.com/products/ayaneo-pocket-air-mini),
  [Y9](https://shop.ayaneo.com/products/konkr-pocket-block).
- MagicX: [X1](https://shop.magicx.team/products/magicx-zero-40).

Others, less certain than a maker's page:

- S1: [Notebookcheck, the Odin 3's real chip](https://www.notebookcheck.net/AYN-says-Odin-3-doesn-t-feature-Snapdragon-8-Elite-as-originally-marketed.1267702.0.html).
- S2: Retro Catalog, KONKR Pocket FIT [G3 Gen 3](https://retrocatalog.com/retro-handhelds/konkr-pocket-fit) and
  [8 Elite](https://retrocatalog.com/retro-handhelds/konkr-pocket-fit-elite).
- S3: [Handheld Picker, Pocket S2](https://www.handheldpicker.com/handhelds/ayaneo-pocket-s2);
  [Retro Catalog, Pocket DMG](https://retrocatalog.com/retro-handhelds/ayaneo-pocket-dmg);
  [Handheld Picker, Pocket DS](https://www.handheldpicker.com/blog/ayaneo-pocket-ds-review-2026).
- S4: [DROIX, Pocket VERT](https://droix.net/blogs/ayaneo-pocket-vert-review/).
- S5: [Retro Handhelds, Pocket MICRO 2](https://retrohandhelds.gg/ayaneo-pocket-micro-2-first-impressions/).
- S6: [Retro Handhelds, GameMT EX8](https://retrohandhelds.gg/gamemt-ex8-review/).
- S7: [Retro Catalog, GameMT E5 Ultra](https://retrocatalog.com/retro-handhelds/gamemt-e5-ultra).
- S8: Retro Catalog, [Pocket ADVANCE](https://retrocatalog.com/retro-handhelds/konkr-pocket-advance) and
  [Pocket AIR Mini](https://retrocatalog.com/retro-handhelds/ayaneo-pocket-air-mini).
- S9: [Retro Catalog, Pocket BLOCK](https://retrocatalog.com/retro-handhelds/konkr-pocket-block).
- S10: [Retro Catalog, Zero 40](https://retrocatalog.com/retro-handhelds/zero-40).
- S11: [Stares Back, Retroid's 2026 models](https://staresback.gg/blog/retroid-pocket-2026-rp6-at-244-vs-the-229-nova).
- T1: Mesa's `src/freedreno/common/freedreno_devices.py`, main branch
  ([mirror](https://github.com/chaotic-cx/mesa-mirror/blob/main/src/freedreno/common/freedreno_devices.py)).
