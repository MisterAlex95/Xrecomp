# XRecomp 0.19.12

A new interface, a second screen that is part of the game, and Vulkan as a choice for the original Xbox. **Android
only from this version on**: there are no more macOS, Linux or Windows downloads.

- **New interface, on by default**: a library in rows with large covers, a page for each game, settings by profile with
  a before and after picture, and an in-game menu as a band along the bottom. It works with a controller, by touch and
  with the device held upright, light or dark. The old one is still there: Settings › General › « New interface », No.
- **The bottom screen, on two-screen devices**: in the launcher it follows what the top screen shows. In a game it has
  the tools (save, load, sound, speed, menu) and a gallery of panels, up to three at a time, chosen in the settings:
  - Ambience: the colours of the picture carry on below it, with the time and the battery.
  - Disc: the game's disc turns; touch it to pause.
  - Controller: what you press lights up.
  - Filters: the picture through each filter, one touch to put it on.
  - Detached parts: circle parts of the picture, up to four, and see them large and live; above they can be blurred or
    covered.
  - Touch surface: aim with a finger, and four more buttons you choose for each game.
  - A panel rests by itself when the game slows down or the device gets hot. With one screen nothing changes.
- **Three picture filters**: Old film, Neon and Pocket console. Off by default.
- **Vulkan for the original Xbox, experimental**: Settings › Graphics › Renderer. OpenGL ES stays the default. The
  Compare tool can play the same scene with both.
- **Only original Xbox games are shown** for now. Games of other consoles are hidden, not deleted: their files,
  prepared data and saves stay on the device.
- **Less work for the processor** in the Xbox's picture: textures, geometry and repeated settings.

Your settings, prepared games and saves are kept: install it over the version you have.

## Known problems

- **The panels of the bottom screen have only been tried in an emulator**, on a small demo, never on a real two-screen
  device. Their effect on speed and heat is not measured there; Detached parts and Ambience, which copy the game's
  picture, are the ones to watch.
- The three new filters were tried in the same emulator, with OpenGL ES and Vulkan.
- Vulkan is new: a game may draw wrongly or stop with it. Go back to OpenGL ES if so.

## En français

Une nouvelle interface, un second écran qui fait partie du jeu, et Vulkan au choix pour la première Xbox. **Android
seulement à partir de cette version** : il n'y a plus de téléchargement pour macOS, Linux ou Windows.

- **Nouvelle interface, par défaut** : une bibliothèque en rayons avec de grandes images, une page par jeu, des réglages
  par profil avec une image avant et après, et un menu en jeu en bande au bas de l'écran. Elle marche à la manette, au
  doigt et avec l'appareil debout, en clair ou en sombre. L'ancienne est toujours là : Réglages › Général › « Nouvelle
  interface », Non.
- **L'écran du bas, sur les appareils à deux écrans** : dans le lanceur, il suit ce que montre l'écran du haut. En jeu,
  il a les outils (sauver, charger, son, vitesse, menu) et une galerie de panneaux, trois au plus à la fois, à choisir
  dans les réglages :
  - Ambiance : les couleurs de l'image se prolongent en bas, avec l'heure et la batterie.
  - Disque : le disque du jeu tourne ; touchez-le pour faire une pause.
  - Manette : vos appuis s'allument.
  - Filtres : l'image à travers chaque filtre, un appui pour le mettre.
  - Pièces détachées : entourez des morceaux de l'image, jusqu'à quatre, pour les voir en grand et en direct ; en haut,
    ils peuvent être floutés ou masqués.
  - Surface de jeu : visez au doigt, avec quatre boutons de plus que vous choisissez pour chaque jeu.
  - Un panneau se met au repos tout seul quand le jeu ralentit ou que l'appareil chauffe. Avec un seul écran, rien ne
    change.
- **Trois filtres d'image** : Vieux film, Néon et Console de poche. Désactivés par défaut.
- **Vulkan pour la première Xbox, expérimental** : Réglages › Graphismes › Rendu. OpenGL ES reste le choix par
  défaut. L'outil Comparer peut rejouer la même scène avec les deux.
- **Seuls les jeux de la première Xbox sont affichés** pour le moment. Ceux des autres consoles sont cachés, pas
  effacés : leurs fichiers, leurs données préparées et leurs sauvegardes restent sur l'appareil.
- **Moins de travail pour le processeur** dans l'image de la Xbox : textures, géométrie et réglages répétés.

Vos réglages, jeux préparés et sauvegardes sont gardés : installez-la par-dessus la version que vous avez.

Problèmes connus :

- **Les panneaux de l'écran du bas n'ont été essayés que dans un émulateur**, sur une petite démo, jamais sur un vrai
  appareil à deux écrans. Leur effet sur la vitesse et la chaleur n'y est pas mesuré ; Pièces détachées et Ambiance, qui
  copient l'image du jeu, sont à surveiller.
- Les trois nouveaux filtres ont été essayés dans le même émulateur, en OpenGL ES et avec Vulkan.
- Vulkan est nouveau : un jeu peut mal s'afficher ou s'arrêter avec lui. Revenez alors à OpenGL ES.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### A game's page in the new interface

- its picture, its saved games, a tile for each thing (5f9ecac8)

### Android

- the Xbox's renderers get the release flags of the rest of the runtime (8a1555ce)
- the executor and the renderers are compiled with a profile of the bench (1030b794)

### Benchmark

- the Xbox's CPU time by thread role, renderer totals, an optimisation switch (89236548)
- Compare plays one state with each optimisation on and off (bad402f5)

### Bottom screen

- preparing texts stay centred next to the battery (86246c40)
- one way of counting stages, the whole height used (87db0e61)
- the picture and one main action, like the drawings (4e73f094)
- the pad wakes the launcher's panel, like a finger (eed42331)
- a gallery of panels, their order, one budget (b8cf7ae8)

### Bottom screen gallery

- Ambience (919fe683)
- Disc (e82afa8f)
- Controller (b3437874)
- Filters (a924dc16)
- Detached parts (46bda3db)
- Touch surface (7b86a40e)

### CI

- Android only, no macOS, Linux or Windows build published (738d0e65)
- a small arm64 job for the checks only an arm64 CPU shows (ad4de8c5)

### Consoles without a window

- a quit is never dropped (3bff7926, XBA-368)

### Detached parts

- the document says several, moving and covered (69d7bd6e)
- a part chosen since the panel was opened keeps it lit (b2a573c3)

### Docs

- what each console needs, and Android handhelds (estimates) (ec4f46e3)

### Game settings upright

- everything above the hints on a 16:9 screen (917b7a1f)

### In-game menu

- the setting just changed stays in sight (c9805d6a)

### Launcher

- light look, upright, and sizes for a finger, in the new interface (5fba9b8c)
- errors in plain words, their technical detail folded, in the new interface (71e27c9d)
- no grey or green focus frame, focus kept on Play, readable text over a portrait picture (d7ca9f2d)

### Launcher tests

- a finished download's import may already run after launch (f3bbf001)

### Library

- a game's real state, behind the new interface's setting (07cfef2d)

### Library upright

- tabs under the picture, the picture in full colour (85ee89e2)
- the last rows stay at the bottom, none hidden above a gap (cc450873)

### New interface

- the Xbox's Vulkan driver under the renderer, in Expert (f0b87740)

### NOTICE

- glslang in the APK's list (cc34b49c)

### NV2A

- less work repeated for every object drawn (b78bfddf)
- textures decoded a row or a block at a time (a318a020)

### NV2A GL

- the geometry caches retire old entries instead of starting over (4d7ef74b)

### NV2A Vulkan

- first image, behind RECOMP_GPU=vulkan (25e27361)
- triangles, textures, combiners, depth and stencil (79aab229)
- vertex programs, fixed function and visibility counts on the GPU (32e1e6e7)
- shaders and pipelines kept on disk, made off the drawing thread (30f16683)
- the pipeline states both threads look at are atomic everywhere (bd263752)

### NV2A walk

- index lists, inline vertices and constants go to the executor by runs (537a2174)

### Picture filters

- Old film, Neon and Pocket console (42358f8f)

### Preparing screen

- the percentage in large, and the four steps under it (15bef6b2)

### Profiles

- a line under each name, what it does and what it costs; French screens in tests have French dates (9bef5334)

### README

- pictures and clips in the new style (adf055ca)

### Test

- every text over a game's picture is legible, whatever its colours (4475ee27)

### The bottom screen of the new interface

- a panel for every screen (dfe9b1d7)

### Top screen

- library, game page, settings and in-game menu follow the boards (03b44397)

### Vulkan

- a frame reaches the window without the CPU copying it (4d39f086)
- descriptor sets of textures are kept, and a batch binds its sets in one call (df2a2be5)
- the GPU's own time in the Benchmark (b111ec2d)

### Vulkan driver tests

- a directory each, they run at the same time (d7f2a3ae)

### Vulkan picture tests

- a picture with nothing in it fails, whichever side (a19c8734)

### Xbox only

- a French word the title guard refuses (a156c8d1)

### Xbox renderers

- swizzled surfaces and textures copied in 4x4 squares (77216d14)

### xbox_state_test

- wait until every thread has left the state's call (f7c59aa1)

### Other

- glslang 16.7.0, cut to GLSL to SPIR-V (b6255ce4)
- Vulkan (experimental) in the app's Renderer setting, and as a pass of Compare (19cf5032)
- The app shows the Xbox only for now (9be9814f)
- The Vulkan layer under the Xbox's renderer, for any console: src/vk (d77534fd)
- The renderer bench measures Vulkan too, and frames go to a window as in the app (245d2f36)
- Library in rows, in the new interface (e5ee45c3)
- The Xbox's Vulkan renderer runs on the driver the player chose (46db78ba)
- Game settings by profile, with before and after, in the new interface (83cd2f1a)
- In-game menu as a band, large pictures of the saves, and the rows on the second screen (8d854e58)
- README written again for players, in English and French, with new pictures and clips of the new interface (1f7015f7)
- The new interface is the default (c6e303cf)
- Text stays legible over a white, black or vivid picture (34e25417)

<!-- release:changes end -->
