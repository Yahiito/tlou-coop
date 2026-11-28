# tlou-coop — coop local pour The Last of Us Part I (PC)

Plugin `.asi` pour **The Last of Us™ Part I** sur PC (Steam, build `t1xfinal-pc-1.1.5`) :
la **manette 2** contrôle le compagnon (Ellie, ou Tess / Bill / Henry… quand Ellie n'est pas là)
pendant que la manette 1 joue Joel.

> Projet expérimental, fait par rétro-ingénierie. Aucun fichier du jeu n'est inclus : il faut posséder le jeu.

## Ce qui marche
- La manette 2 est cachée au jeu et pilote le compagnon (déplacements relatifs à la caméra, marche/course).
- Le compagnon ne bouge plus tout seul (ses IA suivre/explorer/mener sont coupées) et s'arrête quand on lâche le stick.
- Repli automatique : Ellie → Tess → Bill → Henry → Sam → Tommy…
- **Croix / A + stick** : mode chemin (le compagnon suit la navigation du jeu, peut franchir des obstacles).
- **SELECT / SHARE** sur la manette 2 : la caméra passe derrière le compagnon ; **stick droit** de la manette 2 pour la tourner.

## En cours
- Écran scindé (le moteur a gardé un mode 2 écrans caché, voir `docs/NOTES.md`).
- Lancer briques / bouteilles, ramasser des objets pour Joel, escalade.

## Installation
1. Installer le *Mod Loader for The Last of Us Part I* (Declan7, Nexus Mods), avec `LoadAsi=1`.
2. Copier `tlou-coop.asi` (à compiler, voir plus bas) et `release/tlou-coop.ini` dans le dossier du jeu.
3. Brancher deux manettes (ou une deuxième via Parsec pour jouer à distance).

## Compilation
Depuis Linux avec mingw-w64 :
```sh
./build.sh
```

## Réglages (`tlou-coop.ini`)
Voir les commentaires dans `release/tlou-coop.ini` (compagnon, zone morte, seuil de course, caméra, lancers…).

## Fichiers
- `src/tlou_coop.c` — le plugin.
- `release/tlou-coop.ini` — configuration par défaut.
- `docs/NOTES.md` — journal de rétro-ingénierie (adresses, fonctions du moteur, essais).
- `tools/` — scripts Python d'analyse du binaire (pefile + capstone).

## Licence
MIT — voir `LICENSE`. The Last of Us est une marque de Sony Interactive Entertainment ; projet non officiel.
