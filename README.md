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
- **Écran scindé** : **SELECT / SHARE** sur la manette 2 l'active ou le coupe — Joel à gauche, le compagnon à droite, chacun avec sa caméra.
  **Stick droit** de la manette 2 = caméra du compagnon ; ses déplacements suivent sa caméra.
  Chaque vue tourne à environ la moitié des images/s du jeu ; l'anti-aliasing temporel et le DLSS sont coupés tant que l'écran est scindé.
  Avec `SplitScreen=0` dans le `.ini`, SELECT met plutôt toute la caméra sur le compagnon.
  Chaque moitié montre l'image entière (interface et sous-titres visibles, bandes noires en haut et en bas) ; `SplitLayout=0` montre
  plutôt le centre de l'image en pleine hauteur. Les menus, la pause et les chargements repassent automatiquement en plein écran.

### Actions d'Ellie (manette 2)
| Bouton | Action |
|---|---|
| Stick gauche | déplacer (A/Croix maintenu = mode chemin) |
| Stick droit | caméra du compagnon (écran scindé ou caméra compagnon) |
| X / Carré | sauter sur l'ennemi le plus proche (≤ 6 m) — utilise la logique de corps à corps du compagnon (combat engagé) |
| B / Rond | ramasser les objets à ≤ 2,5 m d'Ellie et les donner à Joel |
| RT / R2 | lancer une brique sur l'ennemi le plus proche (≤ 25 m), sinon devant elle |
| RB / R1 | lancer une bouteille (pareil) |
| SELECT / SHARE | écran scindé on/off |

## En cours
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
