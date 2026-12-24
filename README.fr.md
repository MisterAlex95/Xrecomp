<p align="center"><picture><source media="(prefers-color-scheme: light)" srcset="docs/images/readme/banner-light.webp"><img src="docs/images/readme/banner-dark.webp" alt="XRecomp : les jeux de la première Xbox, recompilés sur votre appareil Android et joués en code natif"></picture></p>

<p align="center">
<a href="#installer-et-jouer">Installer</a> ·
<a href="#ce-qui-marche-aujourdhui">Ce qui marche</a> ·
<a href="#mon-appareil-suffit-il-">Appareils</a> ·
<a href="#questions">Questions</a> ·
<a href="README.md">English</a>
</p>

XRecomp est une application Android gratuite qui fait tourner les jeux de la **première Xbox** (2001) à partir de vos
propres disques. Ce n'est pas un émulateur qui interprète le jeu pendant la partie : elle traduit le code du jeu une fois,
sur votre appareil, puis exécute le résultat en code natif.

**Aucun jeu n'est fourni**, et l'application est **expérimentale** : quelques jeux sont jouables aujourd'hui, beaucoup ne le
sont pas encore.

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

> **Ces images montrent la nouvelle interface, encore à l'essai.** Elle est éteinte tant que vous ne l'activez pas :
> **Réglages › Général › Nouvelle interface (essai)**. Elle est dans la
> [version de test](https://github.com/MisterAlex95/Xrecomp/releases/tag/xrecomp-latest), pas dans la 0.19.11 ni avant.

## Installer et jouer

Il faut un appareil sous Android 11 avec une puce ARM 64 bits ([lesquels ?](#mon-appareil-suffit-il-)) et un jeu extrait de
votre propre disque : une image (`.iso`, `.xiso`) ou le dossier du disque (celui qui contient `default.xbe`).

1. **Installer.** Téléchargez `xrecomp-v<version>.apk` depuis la
   [dernière version](https://github.com/MisterAlex95/Xrecomp/releases/latest) et ouvrez-le sur l'appareil. Android demande
   une fois d'autoriser les installations depuis votre navigateur ou gestionnaire de fichiers.
2. **Choisir le dossier de vos jeux.** L'application liste ceux qu'elle y trouve.
3. **Préparer.** Ouvrez un jeu et appuyez sur **Préparer**. Laissez l'appareil branché : comptez 20 à 30 minutes sur une
   console portable rapide avec assez de mémoire, jusqu'à une heure avec moins de 6 Go. Vous pouvez quitter l'application
   pendant ce temps. C'est à faire une fois par jeu, et de nouveau après certaines mises à jour.
4. **Jouer**, avec les boutons de l'appareil, une manette ou les commandes tactiles.

Quelque chose échoue ? **Vérifier ma bibliothèque**, dans les options de la bibliothèque, essaie chacun de vos jeux et dit
jusqu'où il va. Ensuite, [dites-le-nous](https://github.com/MisterAlex95/Xrecomp/issues/new?template=game-report.yml) (en
anglais si possible) : ce rapport ne contient aucune donnée de jeu.

## Ce qui marche aujourd'hui

| | État |
|---|---|
| **Jeux** | Quelques jeux de la première Xbox sont jouables sur le seul appareil que nous testons, d'autres démarrent seulement, beaucoup échouent. Aucun code n'est fait pour un jeu précis : une correction profite à tous |
| **Préparation sur l'appareil** | Marche, sans ordinateur |
| **Image** | Résolution supérieure (2×, 3×…), écran large, filtres d'image. OpenGL ES par défaut, Vulkan à titre d'essai |
| **Commandes** | Boutons intégrés, manettes, commandes tactiles à déplacer et redimensionner |
| **Confort** | Réglages par jeu, codes de triche, mods, avance rapide, copies de vos sauvegardes, panneau sur le second écran des consoles qui en ont deux |
| **États sauvegardés, reprise, retour en arrière** | Pour certains jeux seulement : l'application dit quand un jeu ne le permet pas |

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
Certaines mises à jour demandent de préparer un jeu à nouveau.

**Y a-t-il une version pour ordinateur ?** Les versions publiées sont pour Android seulement. Le code pour macOS, Linux et
Windows reste dans le dépôt, [à compiler soi-même](docs/DEVELOPMENT.md#on-a-computer) (en anglais).

**Je veux aider.** Essayer les jeux que vous possédez et dire ce que cela donne est le plus utile. Pour le code :
[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) et [CONTRIBUTING.md](CONTRIBUTING.md) (en anglais).

## Remerciements et licence

XRecomp est parti de [sp00nznet/xboxrecomp](https://github.com/sp00nznet/xboxrecomp) : le cœur Xbox et le recompilateur sont
l'œuvre de sp00nz et de ses contributeurs ([CONTRIBUTORS.md](CONTRIBUTORS.md)). Le code du son et des graphismes vient de
[xemu](https://xemu.app). Signalez les problèmes de XRecomp ici, pas chez eux.

Licence [MIT](LICENSE), sauf les parties tierces listées dans [NOTICE](NOTICE) et [LICENSES/](LICENSES/) (le code venu de
xemu est sous LGPL-2.1 ou ultérieure). Sécurité : [SECURITY.md](SECURITY.md).

XRecomp n'est ni affilié à Microsoft ou à un éditeur de jeux, ni approuvé par eux. Les marques appartiennent à leurs
propriétaires. Les tickets et demandes qui contiennent du code ou des données de jeu sont supprimés.
