# Candide-NNUE 0.2 — Addendum au rapport (chantier « recherche »)

Date : 24 décembre 2026. Moteur : **Candide-NNUE 0.2** (`id name Candide-NNUE 0.2`,
`id author neonissart`). Compilateur : **tomc 2.0.0** (branche `perf/backend-natif`,
commit `e76e89f`), backend **C11** (zig cc -O2). Machine : PC Windows, **Intel Core
i3-1110G4 @ 1,80 GHz, 2 cœurs / 4 threads**.

Cet addendum complète `Rapport.md` (0.1, gelé au tag `v0.1`). La 0.2 ne change
**ni l'évaluation NNUE ni la génération de coups** : toutes les optimisations
portent sur la **recherche** (suite au match 0/40 contre Ch'ti Husarz 1.0, où
l'écart tenait à la vitesse de recherche, ~7 000 nps contre ~52 000, à réseau
identique). 100 % TOM pur, aucun FFI, comme la 0.1.

⚠️ Conditions de mesure : la machine était **chargée à ~99 % par des processus
étrangers** pendant toutes les mesures 0.2. Les nps bruts sont donc bruités ;
les comparaisons 0.1 / 0.2 sont **appariées** (mêmes commandes, exécutions
alternées) et portent surtout sur les **nombres de nœuds**, qui sont
déterministes et indépendants de la charge.

## Ce qui a changé (5 étapes, 5 commits)

| Étape | Changement | Fichier(s) |
|---|---|---|
| A | Quiescence « captures seules » : drapeau `captures` sur tous les générateurs (captures, en passant, promotions y compris par avance ; roques et calmes sautés) | `coups.tom`, `recherche.tom` |
| B | Table de transposition : mappage direct 2 048 entrées × 5 Int (clé 64 bits rotation-xor, coup, score, prof+drapeau), **threadée par valeur** (COW), sonde avec coupe/resserrement et coup favori, stockage avec drapeau vs fenêtre d'origine, scores de mat ajustés par ply ; persiste entre les `go` | `recherche.tom`, `main.tom` |
| C | Null-move : `faire_nul` (trait passé, acumulateur réutilisé), condition `prof ≥ 3, ply > 0, hors échec, matériel non-pion > 0`, recherche de vérification à fenêtre nulle en `prof - 3` | `plateau.tom`, `recherche.tom` |
| D | LMR (coups calmes tardifs — à partir du 4ᵉ calme, `prof ≥ 3`, hors échec — cherchés à `prof - 2` puis re-cherchés à `prof - 1` s'ils dépassent alpha) + futilité (à `prof 1` hors échec, si stand-pat + 250 ≤ alpha, seuls les bruyants sont cherchés) | `recherche.tom` |
| E | Ordonnancement en **liste unique** par nœud : favori (coup TT ou racine), bruyants triés par `score_coup` décroissant (**MVV-LVA** : promotions, captures valeur de victime moins agresseur, en passant), **killers** du ply (2 par ply, threadés par valeur comme la TT, stockés sur coupure bêta par un coup calme, réinitialisés à chaque `go`), puis calmes dans l'ordre de génération | `recherche.tom`, `main.tom` |

Limites documentées de ces choix : LMR sans vérification « le coup donne échec »
(coût) ; null-move à réduction fixe R = 3 ; TT à mappage direct sans
réhashage (écrasement par collision d'index) et copiée (COW) à chaque
stockage ; killers non persistés entre les `go` ; pat non détecté dans la
quiescence (détecté par la recherche principale à `prof ≥ 1`).

## Portes re-vérifiées sur la 0.2 (binaire reconstruit)

| Porte | Résultat 0.2 |
|---|---|
| 1 — Parité NNUE | `evals` = `42 -240 204 152 -57 128` (**écart 0**, inchangé) ; `verif` : accumulateur incrémental = from scratch, **écart 0** |
| 2 — Perft | startpos 20/400/8 902/197 281 ; Kiwipete 48/2 039/97 862 ; pos3 14/191/2 812 ; pos4 6/264/9 467 ; pos5 44/1 486/62 379 — **écart zéro partout** (pos5 recoupé avec python-chess) |
| 3 — Décompte | **1 401 lignes de code** (commande officielle du Rapport 0.1) ; 1 765 lignes brutes `wc -l` avec commentaires |
| 4 — Parties | smoke test vs Candide 1.0 : mat en 19 demi-coups, 0 coup illégal (voir matchs porte 5) |
| 6 — Vitesse | voir tableau comparatif ci-dessous |

Commande porte 3 (à la racine du projet) :

```sh
cat plateau.tom coups.tom nnue.tom recherche.tom main.tom \
  | grep -vE '^[[:space:]]*$' | grep -vE '^[[:space:]]*#' | wc -l
# -> 1401   (plateau 309, coups 233, nnue 250, recherche 302, main 307)
```

## Porte 6 — comparaison appariée 0.1 vs 0.2 (nœuds déterministes)

`bench 3` et `bench 4` (startpos + Kiwipete), binaires 0.1 (tag v0.1) et 0.2
exécutés en alternance sur la même machine chargée :

| Bench | 0.1 nœuds | 0.2 nœuds | Écart | 0.1 temps | 0.2 temps |
|---|---|---|---|---|---|
| bench 3 startpos | 2 041 | 381 | **-81 %** | 302–440 ms | 68–88 ms |
| bench 3 Kiwipete | 123 428 | 42 793 | **-65 %** | 29,7–32,4 s | 8,7–11,2 s |
| bench 4 startpos | 14 156 | 2 202 | **-84 %** | 3,2 s | 0,5 s |
| bench 4 Kiwipete | 356 510 | 39 314 | **-89 %** | 83,8 s | 9,1 s |

nps mesurés comparables des deux côtés (~3 800–6 800 n/s, bruit de charge) :
le gain vient entièrement de la **réduction de l'arbre** (élagage +
ordonnancement), pas du débit par nœud. Contribution par étape (bench 3,
nœuds startpos / Kiwipete) : 0.1 = 2 041 / 123 428 ; après D (LMR+futilité) =
518 / 82 145 ; après E (MVV-LVA+killers) = 381 / 42 793. Les étapes B (TT) et
C (null-move) ne se déclenchent qu'à `prof ≥ 3-4` : invisibles à prof 3,
mesurées à prof 4 (14 156 → 13 926 nœuds pour C seul).

À cadence égale (200 ms/coup), la 0.2 atteint donc une profondeur effective
nettement supérieure à la 0.1 — c'est l'hypothèse testée par les matchs
ci-dessous.

## Porte 5 — matchs (200 ms/coup, 40 parties, couleurs alternées, arbitre python-chess)

PGN relus et validés par python-chess (0 coup illégal sur les 80 parties).

**0.2 vs Candide 1.0** (`match-02-c10.pgn`) — étalon comparable au 28,5/40 de la 0.1 :

| Version | V | N | D | Score | Plies moyens |
|---|---|---|---|---|---|
| 0.1 (rappel) | 22 | 13 | 5 | 28,5/40 | 69,8 |
| **0.2** | **31** | **8** | **1** | **35,0/40** | 55,9 |

A blanc : 15V/4N/1D ; A noir : 16V/4N/0D. Les victoires arrivent plus vite
(55,9 plis en moyenne contre 69,8).

**0.2 vs 0.1** (`match-02-01.pgn`) — mesure directe du gain, à évaluation
strictement identique :

| Version | V | N | D | Score | Plies moyens |
|---|---|---|---|---|---|
| **0.2 (A)** | 2 | 35 | 3 | 19,5/40 | 106,0 |
| 0.1 (B) | 3 | 35 | 2 | 20,5/40 | 106,0 |

Résultat honnête : **quasi égalité** (19,5 contre 20,5, soit une partie
d'écart — dans le bruit), avec 35 nulles sur 40, presque toutes par triple
répétition au-delà de 100 plis. Explication mesurée : à cadence fixe, le gain
de nœuds ne se convertit en profondeur supplémentaire que sur les positions
ouvertes. Mesures à `go movetime` :

| Position | 0.1 à 200 ms | 0.2 à 200 ms | 0.1 à 1000 ms | 0.2 à 1000 ms |
|---|---|---|---|---|
| startpos | profondeur 2 complétée | **profondeur 3** | — | — |
| Kiwipete | profondeur 1 (3383 nœuds ≈ 800 ms) | profondeur 1 (3383 nœuds ≈ 800 ms) | prof 1 seule | prof 1 seule |

Sur Kiwipete, la **quiescence domine** (arbre de captures à QPROF_MAX = 6) :
3383 nœuds ≈ 800 ms dans les deux versions, donc même à 1 s aucune des deux
ne dépasse la profondeur 1. Les élagages de la 0.2 (LMR dès prof 3, null-move
dès prof 3, TT) ne s'activent qu'au-delà — d'où l'égalité contre la 0.1 à
cette cadence, et la progression contre Candide 1.0 (positions d'ouverture
plus ouvertes, où la 0.2 gagne une profondeur).

**0.2 vs Ch'ti Husarz 1.1** (`match-02-h11.pgn`) : **0,5/40** (0V/1N/39D).
39 défaites par mat, une nulle par triple répétition (round 28, 94 plis,
navette dame/roi) ; 0/20 à blanc, 0,5/20 à noir ; 68,3 plis en moyenne
(min 44, max 117). PGN relu : 0 coup illégal.

Comparaison honnête avec le 0/40 de la 0.1 contre Husarz **1.0** : ce n'est
pas directement comparable — la 1.1 parcourt le même arbre que la 1.0 mais
**2,1× plus vite** (rapport de l'auteur). Le constat reste le même : l'écart
tenu est la **vitesse brute par nœud**, ~90 000 nps pour Husarz 1.1 sur cette
machine contre ~4 500 pour la 0.2 (×20), alors que nos arbres sont désormais
65 à 89 % plus petits à profondeur fixe. La piste restante n'est donc plus
algorithmique (la recherche a été traitée) mais **compilateur/matériel** :
notre coût par nœud est dominé par l'évaluation NNUE compilée en C11 via
zig cc, contre une propagation vectorisée clang/AVX2 côté Husarz (×2 à 3
rien qu'au choix du compilateur d'après son propre rapport) ; le backend
natif de tomc reste bloqué par le bug documenté dans `BUG-NATIF.md`.

## Reproductibilité

Identique à la 0.1 (`Rapport.md`), avec en plus :

```sh
# comparaison appariée (binaire 0.1 préservé hors git)
printf 'bench 3\nquit\n' | ./adversaires/candide-nnue-0.1.exe
printf 'bench 3\nquit\n' | ./candide-nnue.exe
# matchs
python outils/pilote.py match ./candide-nnue.exe ./adversaires/candide-1.0.exe 40 200 match-02-c10.pgn 300
python outils/pilote.py match ./candide-nnue.exe ./adversaires/candide-nnue-0.1.exe 40 200 match-02-01.pgn 300
python outils/pilote.py match ./candide-nnue.exe <chti-husarz.exe> 40 200 match-02-h11.pgn 300
```
