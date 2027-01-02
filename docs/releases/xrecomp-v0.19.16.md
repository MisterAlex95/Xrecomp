# XRecomp 0.19.16

**Before you update, save inside your original Xbox games.** A saved state of an original Xbox game loads only in the version
of the app that made it, as with every update so far: the ones you have stay on the device, but this version cannot load
them, and « Resume » starts the game from its beginning.

One fix, for original Xbox games. Android only.

Install it over the version you have. Your settings, prepared games and the games' own saves are kept. If the app offers to
prepare a game again, accept it.

- **Rayman 3** no longer stays on a black screen after its opening videos: it reaches its menu, makes a save and starts its
  first level. The game waited for the controller's rumble to stop, and the app never told it that it had. Other games that
  wait this way benefit too.

## Known problems

- This was checked with the European version of the game on a computer, not on an Android device, and only up to the start of
  the first level.

## En français

**Avant de mettre à jour, sauvez à l'intérieur de vos jeux de la première Xbox.** Une sauvegarde d'état d'un jeu de la
première Xbox ne se charge que dans la version de l'app qui l'a faite, comme à chaque mise à jour jusqu'ici : les vôtres
restent sur l'appareil, mais cette version ne peut pas les charger, et « Reprendre » relance le jeu depuis le début.

Un correctif, pour les jeux de la première Xbox. Android seulement.

Installez-la par-dessus votre version. Vos réglages, vos jeux préparés et les sauvegardes faites dans les jeux sont gardés.
Si l'app propose de préparer un jeu à nouveau, acceptez.

- **Rayman 3** ne reste plus sur un écran noir après ses vidéos d'ouverture : il arrive à son menu, crée une sauvegarde et
  lance son premier niveau. Le jeu attendait la fin des vibrations de la manette, et l'app ne la lui annonçait jamais.
  D'autres jeux qui attendent de cette façon en profitent aussi.

Problème connu : vérifié avec la version européenne du jeu sur un ordinateur, pas sur un appareil Android, et seulement
jusqu'au début du premier niveau.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### Kernel objects

- an event opened by handle has an object to signal (eb17cb67)

<!-- release:changes end -->
