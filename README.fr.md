<p align="center"><picture><source media="(prefers-color-scheme: light)" srcset="docs/images/readme/banner-light.webp"><img src="docs/images/readme/banner-dark.webp" alt="XRecomp : les jeux de la première Xbox, recompilés sur votre appareil Android et joués en code natif"></picture></p>

<p align="center">
<a href="#installer-et-jouer">Installer</a> ·
<a href="#ce-qui-marche-aujourdhui">Ce qui marche</a> ·
<a href="#mon-appareil-suffit-il-">Appareils</a> ·
<a href="#questions">Questions</a> ·
<a href="#compiler-tester-publier">Développement</a> ·
<a href="README.md">English</a>
</p>

XRecomp est une application Android gratuite qui fait tourner les jeux de la **première Xbox** (2001) à partir de vos
propres disques. Ce n'est pas un émulateur qui interprète le jeu pendant la partie : elle traduit le code du jeu une fois,
sur votre appareil, puis exécute le résultat en code natif.

**Aucun jeu n'est fourni**, et l'application est **expérimentale** : les 23 jeux que nous
vérifions démarrent tous sur notre appareil de test, mais aucun n'a encore été joué jusqu'au bout
([résultats](#jeux-vérifiés)).

*Traduction de la [version anglaise](README.md), qui fait foi si les deux diffèrent.*

1. **Votre jeu** : un dossier ou une image d'un disque que vous possédez.
2. **Préparer, une fois** : l'application lit le code du jeu, le traduit en C et le compile, sur votre appareil.
3. **Jouer** : le code du jeu tourne en natif ; l'application tient le rôle du reste de la console.

## En images

| Parcourir la bibliothèque | Préparer un jeu, une fois |
|---|---|
| ![La bibliothèque : on parcourt les rayons, par état puis par nom](docs/images/readme/clip-library.webp) | ![La préparation d'un jeu : la progression, puis Jouer, puis le jeu](docs/images/readme/clip-prepare.webp) |
| **Régler l'image** | **Le menu, en jeu** |
| ![Les profils d'image, avec une vue avant et après](docs/images/readme/clip-picture.webp) | ![Le menu en jeu, sur le jeu en pause](docs/images/readme/clip-menu.webp) |

<sub>Filmé dans la vraie application, sur un émulateur Android. Le jeu qui tourne est [notre petit programme de
test](tools/demo_title/README.md), préparé en moins d'une minute ; un vrai jeu demande bien plus longtemps. Les autres titres
et jaquettes sont inventés. L'application existe aussi en français.</sub>

> **Ces images montrent la nouvelle interface**, celle par défaut depuis la 0.19.12. Elle a été essayée dans un
> émulateur ; son essai complet sur une vraie console portable reste à faire. Pour revenir à l'ancienne : **Réglages ›
> Général › Nouvelle interface**.

## Installer et jouer

Il faut un appareil sous Android 11 avec une puce ARM 64 bits ([lesquels ?](#mon-appareil-suffit-il-)) et un jeu extrait de
votre propre disque : une image (`.iso`, `.xiso`) ou le dossier du disque (celui qui contient `default.xbe`).

1. **Installer.** Téléchargez `xrecomp-v<version>.apk` depuis la
   [dernière version](https://github.com/MisterAlex95/Xrecomp/releases/latest) et ouvrez-le sur l'appareil. Android demande
   une fois d'autoriser les installations depuis votre navigateur ou gestionnaire de fichiers.
2. **Choisir le dossier de vos jeux.** L'application liste ceux qu'elle y trouve.
3. **Préparer.** Ouvrez un jeu et appuyez sur **Préparer**. Laissez l'appareil branché : sur une AYN Thor, comptez
   environ 6 minutes pour la plupart des jeux et jusqu'à 22 pour les plus gros ; davantage avec une puce plus lente,
   jusqu'à une heure avec moins de 6 Go. Vous pouvez quitter l'application
   pendant ce temps. C'est à faire une fois par jeu, et de nouveau après certaines mises à jour.
4. **Jouer**, avec les boutons de l'appareil, une manette ou les commandes tactiles.

Les notes de chaque version disent ce qui change et ce qui échoue encore :
[versions](https://github.com/MisterAlex95/Xrecomp/releases). La [version de
test](https://github.com/MisterAlex95/Xrecomp/releases/tag/xrecomp-latest) suit chaque changement : plus récente, moins
essayée.

Quelque chose échoue ? **Vérifier ma bibliothèque**, dans les options de la bibliothèque, essaie chacun de vos jeux et dit
jusqu'où il va. Ensuite, [dites-le-nous](https://github.com/MisterAlex95/Xrecomp/issues/new?template=game-report.yml) (en
anglais si possible) : ce rapport ne contient aucune donnée de jeu.

## Ce qui marche aujourd'hui

| | État |
|---|---|
| **Jeux** | Les 23 jeux de la première Xbox que nous vérifions démarrent tous sur le seul appareil que nous testons, et 21 tiennent ([liste](#jeux-vérifiés)). D'autres peuvent échouer. Aucun code n'est fait pour un jeu précis : une correction profite à tous |
| **Préparation sur l'appareil** | Marche, sans ordinateur |
| **Image** | Résolution supérieure (2×, 3×…), écran large, filtres d'image. OpenGL ES par défaut, Vulkan à titre d'essai |
| **Commandes** | Boutons intégrés, manettes, commandes tactiles à déplacer et redimensionner |
| **Confort** | Réglages par jeu, codes de triche, mods, avance rapide, copies de vos sauvegardes |
| **Second écran** | Sur les consoles qui en ont deux : des outils (sauver, charger, son, vitesse) et des panneaux au choix, comme les filtres ou des parties de l'image en grand. Essayé dans un émulateur seulement : l'effet sur la vitesse et la chaleur n'est pas connu |
| **États sauvegardés, reprise, retour en arrière** | Pour certains jeux seulement : l'application dit quand un jeu ne le permet pas. Un état sauvegardé montre une image du jeu (depuis la 0.19.14) et ne se charge **que dans la version de l'application qui l'a fait** |

<!-- checked games: begin -->
### Jeux vérifiés

Le 27 décembre 2026, sur une AYN Thor (Snapdragon 8 Gen 2), **Vérifier ma bibliothèque** a préparé chacun de ces 23
jeux sur l'appareil, puis l'a fait tourner trois minutes avec une manette automatique. **Les 23 démarrent et affichent
une image ; 21 ont la meilleure note** : à la fin, ils tournaient, dessinaient et lisaient toujours la manette. Star
Wars: Knights of the Old Republic et Star Wars: Knights of the Old Republic II sont une note en dessous. C'étaient des
versions de test : certaines de leurs corrections sont venues après la 0.19.14, qui peut faire moins bien.

Les chiffres sont des images par seconde, à 4 fois la résolution de la console. Beaucoup de jeux Xbox visent 30.

| Jeu | OpenGL ×4 | Vulkan ×4 |
|---|---|---|
| Beyond Good & Evil | 40 | 58 |
| Black | 30 | 30 |
| Burnout 2: Point of Impact | 59 | 59 |
| Burnout 3: Takedown | 59 | 60 |
| Crash Bandicoot: The Wrath of Cortex | 59 | 59 |
| Crimson Skies | 30 | 30 |
| Dead or Alive 3 | 60 | 59 |
| Doom 3 | 30 | 30 |
| Fable: The Lost Chapters | 30 | 30 |
| Forza Motorsport | 30 | 30 |
| Grand Theft Auto: San Andreas | 30 | 30 |
| Halo 2 | 30 | 30 |
| Halo: Combat Evolved | 30 | 30 |
| Jade Empire | 58 | 58 |
| Jet Set Radio Future | 60 | 60 |
| Max Payne | 59 | 59 |
| Oddworld: Munch's Oddysee | 50 | 50 |
| Project Gotham Racing | 58 | 59 |
| Sonic Heroes | 59 | 60 |
| Soulcalibur II | 56 | 55 |
| Star Wars: Knights of the Old Republic | 54 | 53 |
| Star Wars: Knights of the Old Republic II | 29 | 29 |
| The Elder Scrolls III: Morrowind | 50 | 59 |

<sub>Oddworld est un disque européen : 50 est sa pleine vitesse. Les deux Knights of the Old Republic passent
l'essentiel du test dans des vidéos.</sub>

**Quels réglages ?** Sur cet appareil, le 4× ne coûte rien dans presque tous les jeux : commencez par là, avec OpenGL.
Beyond Good & Evil fait exception : gardez-le en 2× en OpenGL, ou prenez Vulkan pour le 4×.

<details>
<summary><b>Tous les réglages, jeu par jeu</b></summary>

GL : OpenGL ES ; VK : Vulkan ; ×1 : la résolution de la console ; « max » : ×4 avec écran large et filtrage des
textures 16×.

| Jeu | GL ×1 | GL ×2 | GL ×3 | GL ×4 | GL max | VK ×1 | VK ×2 | VK ×3 | VK ×4 | VK max |
|---|---|---|---|---|---|---|---|---|---|---|
| Beyond Good & Evil | 59 | 59 | 50 | 40 | 40 | 59 | 59 | 58 | 58 | 59 |
| Black | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 |
| Burnout 2: Point of Impact | 60 | 59 | 59 | 59 | 59 | 59 | 60 | 59 | 59 | 59 |
| Burnout 3: Takedown | 59 | 59 | 59 | 59 | 59 | 59 | 59 | 59 | 60 | 60 |
| Crash Bandicoot: The Wrath of Cortex | 59 | 59 | 59 | 59 | 60 | 58 | 60 | 60 | 59 | 60 |
| Crimson Skies | 29 | 29 | 29 | 30 | 30 | 23 | 20 | 23 | 30 | 18 |
| Dead or Alive 3 | 59 | 59 | 60 | 60 | 59 | 59 | 59 | 59 | 59 | 59 |
| Doom 3 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 |
| Fable: The Lost Chapters | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 |
| Forza Motorsport | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 |
| Grand Theft Auto: San Andreas | 30 | 30 | arrêt | 30 | arrêt | arrêt | arrêt | 30 | 30 | arrêt |
| Halo 2 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 |
| Halo: Combat Evolved | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 |
| Jade Empire | 59 | 59 | 59 | 58 | 58 | 58 | 59 | 59 | 58 | 59 |
| Jet Set Radio Future | 59 | 59 | 60 | 60 | 59 | 59 | 59 | 59 | 60 | 59 |
| Max Payne | 60 | 59 | 59 | 59 | 59 | 59 | 59 | 59 | 59 | 59 |
| Oddworld: Munch's Oddysee | 50 | 50 | 50 | 50 | 50 | 50 | 50 | 50 | 50 | 50 |
| Project Gotham Racing | 59 | 59 | 59 | 58 | 58 | 59 | 59 | 60 | 59 | 59 |
| Sonic Heroes | 59 | 59 | 60 | 59 | 59 | 59 | 59 | 59 | 60 | 59 |
| Soulcalibur II | 54 | 54 | 54 | 56 | 54 | 55 | 55 | 54 | 55 | 55 |
| Star Wars: Knights of the Old Republic | 56 | 55 | 55 | 54 | 55 | 55 | 55 | 55 | 53 | 51 |
| Star Wars: Knights of the Old Republic II | 29 | 29 | 29 | 29 | 29 | 29 | 29 | 29 | 29 | 29 |
| The Elder Scrolls III: Morrowind | – | – | – | 50 | – | – | – | – | 59 | – |

<sub>Mesuré sur deux jours avec des versions de test successives ; les colonnes ×4 sont les plus récentes. « arrêt » :
le jeu s'est figé pendant ce passage, avec une version d'avant la correction ; les autres colonnes Vulkan de Crimson
Skies datent aussi d'avant son accélération. « – » : pas mesuré.</sub>

</details>

**Ce que cela ne dit pas.** Trois minutes, c'est le début d'un jeu, et aucun n'a été joué jusqu'au bout : un niveau
plus loin peut encore s'afficher mal, ralentir ou s'arrêter. La vérification mesure la vitesse, elle ne juge pas
l'image. Un seul appareil a servi. Psychonauts, essayé seulement sur ordinateur, atteint ses premières scènes.
<!-- checked games: end -->

**Autres consoles.** L'application ne montre que la première Xbox pour le moment, pour bien la réussir d'abord (la 0.19.11
et les précédentes en montrent encore d'autres). Le dépôt contient aussi du travail sur d'autres consoles, plus ou moins
avancé ([liste, en anglais](consoles/README.md)) ; nous ne promettons ni date, ni leur retour dans l'application.

## Mon appareil suffit-il ?

Ce sont des **estimations du 24 décembre 2026**, sauf « testé » : un vrai jeu y a été joué.

| | Minimum | Recommandé |
|---|---|---|
| Android | 11, ARM 64 bits | idem |
| Graphismes | OpenGL ES 3.0 | idem |
| Puce | Snapdragon 865 | Snapdragon 8 Gen 2 |
| Mémoire | 4 Go | 8 Go |
| Stockage libre | le jeu (jusqu'à environ 7 Go) + 2 Go pour préparer | idem |

| Appareil | Première Xbox |
|---|---|
| **AYN Thor** (Snapdragon 8 Gen 2) | **testé** |
| AYN Odin 3, KONKR Pocket FIT 8 Elite, Retroid Pocket 6, Pocket Nova, AYANEO Pocket DS / ACE / S2 | devrait marcher |
| Snapdragon 865 : Thor Lite, Retroid Pocket 5, MANGMI Pocket Max / AIR X Pro | limite |
| Anbernic RG 477M / 477V / 557 | limite (leur puce graphique n'a jamais été essayée) |
| Consoles d'entrée de gamme | peu probable |

Un téléphone avec une puce de la même classe devrait se comporter pareil ; aucun n'a été testé. Le détail et les sources, en
anglais : [docs/android/devices.md](docs/android/devices.md).

## Questions

**Fournissez-vous des jeux, ou dites-vous où en trouver ?** Non. Utilisez des jeux extraits de disques que vous possédez.
Rien du jeu ne quitte votre appareil pendant la préparation.

**Faut-il un BIOS ou des fichiers de la console ?** Non.

**Une mise à jour efface-t-elle mes jeux ou mes sauvegardes ?** Non. Installez la nouvelle version par-dessus l'ancienne.
Certaines mises à jour demandent de préparer un jeu à nouveau. Mais les états sauvegardés des jeux de la première Xbox ne
se chargent pas dans une autre version : **sauvez à l'intérieur du jeu avant de mettre à jour**.

**Y a-t-il une version pour ordinateur ?** Les versions publiées sont pour Android seulement. Le code pour macOS, Linux et
Windows reste dans le dépôt, [à compiler soi-même](docs/DEVELOPMENT.md#on-a-computer) (en anglais).

**Je veux aider.** Essayer les jeux que vous possédez et dire ce que cela donne est le plus utile. Pour le code :
[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) et [CONTRIBUTING.md](CONTRIBUTING.md) (en anglais).

## Compiler, tester, publier

Aucun fichier de jeu n'est nécessaire. Avec Docker, depuis la racine du dépôt :

```bash
docker build -f tools/docker/linux.Dockerfile --target test .      # les tests, comme en CI
docker build -f tools/docker/android.Dockerfile --target prepare-apk-out --output type=local,dest=out .   # l'APK
```

| Chemin | Contenu |
|---|---|
| `android/` | L'application |
| `tools/` | Ce que lance Préparer : lit le code du jeu et le traduit en C (Python) |
| `src/`, `include/` | Ce qui remplace la console : noyau, graphismes, son, manettes (C) |
| `consoles/` | Le travail sur les autres consoles |
| `tests/` | Les tests en C |
| `docs/` | Tout le reste, en anglais : [index](docs/INDEX.md) |

- Sans Docker, le fonctionnement, le plan complet : [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md). La compilation et la
  signature de l'application : [docs/android/toolchain.md](docs/android/toolchain.md).
- Pour essayer l'application sans jeu : [notre petit programme de test](tools/demo_title/README.md).
- Une version est publiée en fusionnant sa demande de fusion, côté mainteneurs :
  [docs/releases/README.md](docs/releases/README.md#making-a-release-maintainers).

## Remerciements et licence

XRecomp est parti de [sp00nznet/xboxrecomp](https://github.com/sp00nznet/xboxrecomp) : le cœur Xbox et le recompilateur sont
l'œuvre de sp00nz et de ses contributeurs ([CONTRIBUTORS.md](CONTRIBUTORS.md)). Le code du son et des graphismes vient de
[xemu](https://xemu.app). Signalez les problèmes de XRecomp ici, pas chez eux.

Licence [MIT](LICENSE), sauf les parties tierces listées dans [NOTICE](NOTICE) et [LICENSES/](LICENSES/) (le code venu de
xemu est sous LGPL-2.1 ou ultérieure). Sécurité : [SECURITY.md](SECURITY.md).

XRecomp n'est ni affilié à Microsoft ou à un éditeur de jeux, ni approuvé par eux. Les marques appartiennent à leurs
propriétaires. Les tickets et demandes qui contiennent du code ou des données de jeu sont supprimés.
