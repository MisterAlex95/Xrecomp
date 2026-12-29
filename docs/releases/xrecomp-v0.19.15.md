# XRecomp 0.19.15

**Before you update, save inside your original Xbox games.** A saved state of an original Xbox game loads only in the version
of the app that made it, as with every update so far: the ones you have stay on the device, but this version cannot load
them, and « Resume » starts the game from its beginning.

Several original Xbox games no longer hang, and the app does less work for each picture. It also fixes a security flaw in a
library the app carries. Android only.

Install it over the version you have. Your settings, prepared games and the games' own saves are kept. The app may offer to
prepare a game again: accept it, one of the improvements below (a game that only waits lets the processor rest) needs it.

- **Security**: the zstd library, which reads compressed disc images (.chd, .rvz), has the fix of CVE-2026-124851: a crafted
  file could make it show what was left in the app's memory. Those images belong to consoles the app hides for now, and what
  is read stays on your device.
- **Games that stopped**:
  - Grand Theft Auto San Andreas could stop for good.
  - Dead or Alive 3 and Soulcalibur II could stop on a division by zero.
  - Soulcalibur II could stay on a black screen when it started.
- **Pictures that were wrong**:
  - Project Gotham Racing's car had no shadow.
  - Morrowind showed white shapes behind its characters.
- **Less work for the device**:
  - A game that only waits no longer keeps a processor core busy.
  - Crimson Skies, Halo, Jet Set Radio Future and Project Gotham Racing read or send far fewer textures again.
  - With Vulkan, small shadows and glows no longer interrupt the picture, as in Beyond Good & Evil.
  - Keeping a rewind point holds the game for about 7 ms instead of 30 on an AYN Thor.
- **Library check**: the game the library shows can be checked alone.

## Known problems

- The gains in speed were mostly measured on a Mac; only the rewind time was measured on an AYN Thor.
- The games named above get further or look better than before; that does not make them playable to the end.
- Vulkan is still experimental: go back to OpenGL ES if a game draws wrongly or stops with it.

## En français

**Avant de mettre à jour, sauvez à l'intérieur de vos jeux de la première Xbox.** Une sauvegarde d'état d'un jeu de la
première Xbox ne se charge que dans la version de l'app qui l'a faite, comme à chaque mise à jour jusqu'ici : les vôtres
restent sur l'appareil, mais cette version ne peut pas les charger, et « Reprendre » relance le jeu depuis le début.

Plusieurs jeux de la première Xbox ne se figent plus, et l'app travaille moins pour chaque image. Une faille de sécurité est
aussi corrigée dans une bibliothèque que l'app embarque. Android seulement.

Installez-la par-dessus votre version. Vos réglages, vos jeux préparés et les sauvegardes faites dans les jeux sont gardés.
L'app peut proposer de préparer un jeu à nouveau : acceptez, une des améliorations ci-dessous (un jeu qui ne fait
qu'attendre laisse le processeur se reposer) en a besoin.

- **Sécurité** : la bibliothèque zstd, qui lit des images disque compressées (.chd, .rvz), reçoit le correctif de
  CVE-2026-124851 : un fichier piégé pouvait lui faire montrer des restes de la mémoire de l'app. Ces images sont celles de
  consoles que l'app cache pour le moment, et ce qui est lu reste sur votre appareil.
- **Des jeux qui s'arrêtaient** :
  - Grand Theft Auto San Andreas pouvait se figer pour de bon.
  - Dead or Alive 3 et Soulcalibur II pouvaient s'arrêter sur une division par zéro.
  - Soulcalibur II pouvait rester sur un écran noir au démarrage.
- **Des images fausses** :
  - La voiture de Project Gotham Racing n'avait pas d'ombre.
  - Morrowind montrait des formes blanches derrière ses personnages.
- **Moins de travail pour l'appareil** :
  - Un jeu qui ne fait qu'attendre n'occupe plus un cœur du processeur.
  - Crimson Skies, Halo, Jet Set Radio Future et Project Gotham Racing relisent ou renvoient bien moins de textures.
  - Avec Vulkan, les petites ombres et lueurs n'interrompent plus l'image, comme dans Beyond Good & Evil.
  - Garder un point de retour en arrière retient le jeu environ 7 ms au lieu de 30 sur un AYN Thor.
- **Vérification de la bibliothèque** : le jeu montré par la bibliothèque peut être vérifié seul.

Problèmes connus : les gains de vitesse ont surtout été mesurés sur un Mac ; seul le retour en arrière l'a été sur un AYN
Thor. Les jeux cités vont plus loin ou s'affichent mieux qu'avant, sans être forcément jouables jusqu'au bout. Vulkan reste
expérimental.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### Compat report

- the renderer is named when it is Vulkan (84e778dd)

### Cube maps

- faces drawn as targets are copied by the GPU (2a16ff02)

### Divide error

- the report gives the guest stack (a3816021)

### Draw signatures

- the stencil and cull state are said (5995f103)

### Fixed function

- a batch with no normal array is lit too (14a8c28d)

### Guest threads

- one at the top priority runs alone, as on the console (df5b4390)
- they stay on one core when Android pauses it (4c0e7c79)
- any raise of its own priority lets a thread run alone (e5251b6a)
- one suspended by another stops (a6e2b676)
- a suspended one leaves its critical sections first (33de1aa4)
- a loop that only waits sleeps (9eaf66b5)

### libchdr's zstd

- the fix of CVE-2026-124851 is backported (9001417f)

### Library check

- the game the library shows is offered alone (1c1a467d)

### Readme

- the 23 games checked on an AYN Thor, with every setting's speed (179d6030)

### Save states

- the game waits for the copy of its memory alone (0f8cf8fc)
- the capture's buffer is kept until it is really too small (727ce877)

### Test park_chain

- its threads start one after the other (465b8c6d)

### Textures

- a heap word after the last level no longer sends them again (cdac7524)
- one long unchanged is looked at an eighth a frame (224cebe9)

### Vertex programs

- a far limit past the zeta format cuts nothing (a7532636)

### Vulkan

- a small target is drawn ahead of the frame it interrupts (0cd9a1dd)

<!-- release:changes end -->
