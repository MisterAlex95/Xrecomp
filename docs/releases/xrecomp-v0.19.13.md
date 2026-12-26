# XRecomp 0.19.13

More original Xbox games get further, the picture and the sound cost the processor less, and the bottom screen has two
more panels. Android only.

**Prepare your games again to get all of it.** Your games keep playing as they are, and some of the fixes below reach
them at once; those marked (prepare) need « Prepare again » on the game's page. Nothing is prepared again without you
asking, and saves are kept.

- **Games that stopped early.** Causes found and fixed while running 25 discs we own on a computer:
  - Reads from the disc answer as the console's do. Burnout 2 took its disc for damaged, then waited for ever on its
    loading screen; it now reaches its title screen. Forza Motorsport showed its disc error too.
  - Functions the preparation cut short are whole again (prepare): Ninja Gaiden Black stopped after a second on one.
  - Forza Motorsport's code compiles (prepare).
  - Psychonauts' scripts run (prepare), and its picture is no longer black.
- **Pictures that were wrong**: the menu labels of Crimson Skies all read as the first one, and the text on Morrowind's
  title was drawn as large as its background.
- **Less work for the processor**:
  - Scenes drawn with flat shading, all of GTA San Andreas, are computed by the graphics chip.
  - The sound no longer resets itself 23 times a second, and its registers are called directly (prepare).
  - A game's idle threads give way to the ones that work.
  - A game that holds itself to 30 frames per second (GTA San Andreas, Halo) is no longer slowed to 20.
- **Vulkan, still experimental**: running out of graphics memory no longer loses parts of the picture for good. If it
  keeps happening, the game goes on with OpenGL ES.
- **Two more panels for the bottom screen**, on two-screen devices:
  - Souvenirs: a picture of the game every five minutes while the panel is up, kept on the device only.
  - Companion: a small animal that lives with the game, and jumps when the game shakes the controller.
  - Detached parts copies much less for a small part, with the same picture.
- **Interface**: no text cut in the new interface, one icon and one word for each action, and square screens fit better.

Your settings, prepared games and saves are kept: install it over the version you have.

## What was measured, and what is expected

Measured on a Mac (M1 Max), not on an Android device:

- GTA San Andreas, flat shading: 17.7 ms of drawing a frame before, 3.2 after, with OpenGL.
- Sound registers: 28 % of the main thread of Project Gotham Racing before, 0.4 % after; 27 % of Jade Empire's before,
  under 0.1 % after.

Expected, not measured: the same causes are there on Android, so these games should run better there too. By how much is
not known.

## Known problems

- **Nothing in this version was tried on a real Android device**, only in an emulator with a small demo of ours. The
  games named above were run on a computer. They get further than before; that does not make them playable to the end.
- **The panels of the bottom screen have never been tried on a real two-screen device.** Their effect on speed and heat
  is not measured there; Detached parts and Ambience, which copy the game's picture, are the ones to watch.
- Vulkan is new: a game may draw wrongly or stop with it. Go back to OpenGL ES if so.

## En français

Plus de jeux de la première Xbox vont plus loin, l'image et le son demandent moins au processeur, et l'écran du bas a deux
panneaux de plus. Android seulement.

**Préparez de nouveau vos jeux pour tout avoir.** Vos jeux marchent toujours tels quels, et une partie des corrections les
touche tout de suite ; celles marquées (préparer) demandent « Préparer à nouveau » sur la page du jeu. Rien n'est préparé de
nouveau sans votre demande, et les sauvegardes sont gardées.

- **Des jeux qui s'arrêtaient tôt.** Causes trouvées et corrigées en lançant 25 disques à nous sur un ordinateur :
  - Les lectures du disque répondent comme sur la console. Burnout 2 croyait son disque abîmé, puis attendait sans fin
    sur son écran de chargement ; il arrive maintenant à son écran titre. Forza Motorsport affichait aussi son erreur de
    disque.
  - Des fonctions que la préparation coupait sont de nouveau entières (préparer) : Ninja Gaiden Black s'arrêtait sur
    l'une d'elles au bout d'une seconde.
  - Le code de Forza Motorsport se compile (préparer).
  - Les scripts de Psychonauts tournent (préparer), et son image n'est plus noire.
- **Des images fausses** : les textes du menu de Crimson Skies affichaient tous le premier, et le texte du titre de
  Morrowind était aussi grand que son fond.
- **Moins de travail pour le processeur** :
  - Les scènes à ombrage plat, donc tout GTA San Andreas, sont calculées par la puce graphique.
  - Le son ne se réinitialise plus 23 fois par seconde, et ses registres sont appelés directement (préparer).
  - Les tâches d'un jeu qui attendent laissent la place à celles qui travaillent.
  - Un jeu qui se limite lui-même à 30 images par seconde (GTA San Andreas, Halo) n'est plus ralenti à 20.
- **Vulkan, toujours expérimental** : manquer de mémoire graphique ne fait plus perdre des morceaux d'image pour de bon.
  Si cela se répète, le jeu continue avec OpenGL ES.
- **Deux panneaux de plus pour l'écran du bas**, sur les appareils à deux écrans :
  - Souvenirs : une image du jeu toutes les cinq minutes tant que le panneau est affiché, gardée sur l'appareil
    seulement.
  - Compagnon : un petit animal qui vit avec le jeu, et saute quand le jeu fait vibrer la manette.
  - Pièces détachées copie beaucoup moins pour une petite pièce, avec la même image.
- **Interface** : plus de texte coupé dans la nouvelle interface, une icône et un mot par action, et les écrans carrés
  sont mieux remplis.

Vos réglages, jeux préparés et sauvegardes sont gardés : installez-la par-dessus la version que vous avez.

Mesuré sur un Mac (M1 Max), pas sur un appareil Android :

- GTA San Andreas, ombrage plat : 17,7 ms de dessin par image avant, 3,2 après, avec OpenGL.
- Registres du son : 28 % du fil principal de Project Gotham Racing avant, 0,4 % après ; 27 % de celui de Jade Empire
  avant, moins de 0,1 % après.

Attendu, pas mesuré : les mêmes causes existent sur Android, donc ces jeux devraient y tourner mieux aussi. De combien, on
ne le sait pas.

Problèmes connus :

- **Rien dans cette version n'a été essayé sur un vrai appareil Android**, seulement dans un émulateur avec une petite
  démo à nous. Les jeux cités ont tourné sur un ordinateur. Ils vont plus loin qu'avant ; cela ne veut pas dire qu'on
  peut les finir.
- **Les panneaux de l'écran du bas n'ont jamais été essayés sur un vrai appareil à deux écrans.** Leur effet sur la
  vitesse et la chaleur n'y est pas mesuré ; Pièces détachées et Ambiance, qui copient l'image du jeu, sont à surveiller.
- Vulkan est nouveau : un jeu peut mal s'afficher ou s'arrêter avec lui. Revenez alors à OpenGL ES.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### App

- one icon and one word for each action, no text cut in the new interface (8e39612e)
- the A hint follows the row in Storage, long questions over two lines, clear posters on square screens (10f49d7b)
- a row's name whole above its value, long help and footer notes fit on square screens (8e740530)
- the second screen shows the before and after names under a game's picture (febc037e)
- a game's state is whole under its poster in French (2d110832)

### APU

- no sample-limit interrupt, DirectSound resets the DSPs on it (6c7ef855)

### Bottom screen gallery

- Souvenirs (60374157)
- Companion (1647bf44)
- Reflection, in the test builds (d5b89af0)

### Compat

- a film in the video overlay is not a hang (f8ff8b7c)
- a desktop run keeps one clock when the title restarts itself (93e16e0f)

### Detached parts

- no more pixels than the picture has, drawn once a round (98581634)

### disasm

- about a tenth faster, the same output (1dcb0fc1)
- a function behind a switch's tables is no longer demoted to an alias (65e6aff0)

### Display

- a frame at the address the title scans out is the one shown (b8140368)

### GL

- a texture the title rewrites and sets again is looked at again (afb465ba)

### GPU geometry cache

- vertices rewritten between two draws of a frame are seen (45c3713b)

### Guest stacks

- coroutines made of setjmp and longjmp run (2a9fa6be)

### Kernel

- a buffer in the tiled aperture is guest memory (65954f2c)
- an unbuffered read on an asynchronous handle answers STATUS_PENDING (f170682f)
- a transfer on an asynchronous handle leaves its position alone (a2cb3438)
- a read refused at the end of the file leaves the status block alone (842a3ac0)

### kernel_ksync test

- the writer holds the lock until the reader is seen waiting (8cc0f60b)

### macOS

- one guest thread at a time, for titles lifted there (872d3e43)

### Pacing

- a title with its own 30 fps limiter is no longer divided to 20 (a9a593f4)

### recomp

- a function whose only flag setter is cmpxchg8b declares its snapshot (5f4227ee)

### Software rasteriser

- a flat plane has one depth (d96bcf34)

### Title template

- C++ is on when the Vulkan renderer is asked for without frame generation (b5a28260)

### VkDrivers test

- another file's hash is always another one (20e657e1)

### Vulkan

- running out of GPU memory no longer loses surfaces for good (e8809f39)
- the log says when validation is on (ab464d91)

### Vulkan test

- flat-shaded batches give OpenGL's picture (74380a8d)

### Other

- USB and video registers trap again on hosts with 16 KB pages (a182e3aa)
- An Xbox 360 disc is named as one; coroutines on longjmp documented (e1728963)
- Threads below normal priority give way to the others (Linux, Android) (a9d3d4c8)
- Flat-shaded batches run their vertex program on the GPU (81850ece)
- Lifted code calls the APU's registers, no fault for each access (cc86c909)
- SSE min and max against zero give the x86's answer on arm64 (6c514b06)
- Lifted code calls every APU register it knows, and those it walks to (44c8f437)

<!-- release:changes end -->
