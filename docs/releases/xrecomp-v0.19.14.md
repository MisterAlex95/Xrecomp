# XRecomp 0.19.14

**Before you update, save inside your original Xbox games.** A saved state of an original Xbox game loads only in the version
of the app that made it, as with every update so far: the ones you have stay on the device, but this version cannot load
them, and « Resume » starts the game from its beginning.

A saved state now shows a picture of the game, and several original Xbox games draw and run closer to the console.
Android only.

Install it over the version you have. Your settings, prepared games and the games' own saves are kept. The app may offer to
prepare a game again; none of the fixes below needs it.

- **Saved states have their picture.** An original Xbox game keeps the picture of the moment you save, without the menu or
  the touch controls: from the menu, the buttons, the bottom screen, and when you leave the game. You see it in the in-game
  menu, on the bottom screen and on the game's page. A state without a picture shows a small drawing. GBA, PS1, N64 and GameCube games already had theirs.
- **Pictures that were wrong**:
  - Forza Motorsport's races showed only a bare track: the sky, the cars and the full-screen effects are drawn, and its
    compressed volume textures are read.
  - Ninja Gaiden Black's canyon was black.
  - Soulcalibur II showed a squashed picture several times a second.
  - Shadows that came out as green or black floors, and whole screens lost at the far end of the view.
- **Game speed**:
  - Beyond Good & Evil ran 30 % too fast in its first level.
  - Frame cap « Off » now keeps the rate the game asks for. It used to let some games run too fast.
  - Frames shown two at a time are now spaced evenly.
- **A game that hung**: Forza Motorsport stopped while loading its first race.
- **Library check**: a game run straight from its disc image is measured, and a game that starts a second program from its
  disc is prepared for it, then checked again.

## Known problems

- The pictures of saved states were tried in an emulator with a small demo of ours, with OpenGL ES and Vulkan, not with a
  commercial game or on a real device.
- The games named above get further or look better than before; that does not make them playable to the end.
- Saved states of Xbox 360 games also get their picture, not tried in the app.
- Vulkan is still experimental: go back to OpenGL ES if a game draws wrongly or stops with it.

## En français

**Avant de mettre à jour, sauvez à l'intérieur de vos jeux de la première Xbox.** Une sauvegarde d'état d'un jeu de la
première Xbox ne se charge que dans la version de l'app qui l'a faite, comme à chaque mise à jour jusqu'ici : les vôtres
restent sur l'appareil, mais cette version ne peut pas les charger, et « Reprendre » relance le jeu depuis le début.

Une sauvegarde d'état montre maintenant une image du jeu, et plusieurs jeux de la première Xbox s'affichent et tournent plus
près de la console. Android seulement.

Installez-la par-dessus votre version. Vos réglages, vos jeux préparés et les sauvegardes faites dans les jeux sont gardés.
L'app peut proposer de préparer un jeu à nouveau ; aucune correction ci-dessous n'en a besoin.

- **Les sauvegardes d'état ont leur image.** Un jeu de la première Xbox garde l'image du moment où vous sauvez, sans le menu
  ni les commandes tactiles : par le menu, les boutons, l'écran du bas, et quand vous quittez le jeu. Vous la voyez dans le
  menu en jeu, sur l'écran du bas et sur la page du jeu. Un état sans image montre un petit dessin. Les jeux GBA, PS1, N64 et GameCube avaient déjà la leur.
- **Des images fausses** :
  - Les courses de Forza Motorsport ne montraient que la piste nue : le ciel, les voitures et les effets plein écran sont
    dessinés, et ses textures en volume compressées sont lues.
  - Le canyon de Ninja Gaiden Black était noir.
  - Soulcalibur II montrait une image écrasée plusieurs fois par seconde.
  - Des ombres qui devenaient des sols verts ou noirs, et des écrans entiers perdus au fond de la vue.
- **La vitesse des jeux** :
  - Beyond Good & Evil allait 30 % trop vite dans son premier niveau.
  - La limite d'images sur « Non » garde maintenant la cadence demandée par le jeu. Certains jeux allaient trop vite.
  - Les images montrées deux par deux sont maintenant espacées régulièrement.
- **Un jeu qui se figeait** : Forza Motorsport s'arrêtait en chargeant sa première course.
- **Vérification de la bibliothèque** : un jeu lancé directement depuis son image disque est mesuré, et un jeu qui lance un
  deuxième programme de son disque est préparé pour lui, puis vérifié de nouveau.

Problèmes connus : les images des sauvegardes ont été essayées dans un émulateur avec une petite démonstration à nous, pas
avec un jeu du commerce ni sur un vrai appareil ; celles des jeux Xbox 360 n'ont pas été essayées dans l'app. Les jeux cités
vont plus loin ou s'affichent mieux qu'avant, sans être forcément jouables jusqu'au bout. Vulkan reste expérimental.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### Frame cap

- two flips in one segment are paced one by one (6ee5586d)

### Frame cap Off

- the title's own rate, not an unlimited one (aa7fc4b9)

### Kernel

- a virtual memory reservation starts on 64 KB, a decommit stays in it (09d25979)
- KeTickCount advances every millisecond, on its own thread (42a98189)

### Library check

- a game run from its disc image is measured (97b77569)
- a game's other image is prepared, then booted (f0070c9f)

### NV2A

- compressed volume textures are decoded (721d01a8)
- SET_ZMIN_MAX_CONTROL's depth clamp (c71b7b78)
- the emission term of fixed-function lighting (3cdabaa6)
- drop a variable nothing uses (4686ffd3)
- a vertex the float rounding puts just past the far plane is drawn (5576c877)
- 16-bit clear values are 5:6:5, and a texture clamps at its own edge in a larger target (69cb0684)

### Present

- a flip before the frame's copy keeps the picture shown (4e1ab4fb)

### Save states

- the game's picture in every slot (0446685a)

<!-- release:changes end -->
