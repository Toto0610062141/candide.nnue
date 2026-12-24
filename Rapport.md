# Candide-NNUE 0.1 — Rapport du chantier (brief « moteur d'échecs TOM NNUE HalfKP »)

Date : 24 décembre 2026. Moteur : **Candide-NNUE 0.1** (`id name Candide-NNUE 0.1`,
`id author neonissart`). Compilateur : **tomc 2.0.0** (branche `perf/backend-natif`,
commit `e76e89f`), backend **C11** (zig cc -O2). Machine : PC Windows, **Intel Core
i3-1110G4 @ 1,80 GHz, 2 cœurs / 4 threads**. Toutes les mesures ci-dessous sont des
chiffres bruts mesurés sur cette machine, backend C11 (voir « Limites » pour le
backend natif).

Sources livrées (racine du projet `candide-nnue`) : `plateau.tom`, `coups.tom`,
`nnue.tom`, `recherche.tom`, `main.tom` — 100 % TOM, aucun FFI, aucun fichier C.
Outils de mesure (non comptés dans les lignes moteur) : `outils/pilote.py`
(arbitre python-chess, matchs, PGN), `outils/debug.py`. Réseau :
`nn-04cf2b4ed1da.nnue` (inchangé, SHA-256 `04cf2b4ed1da…c2`).

## Décompte (porte 3)

Règle du brief : lignes non vides, commentaires et lignes d'aération déduits,
somme de tous les fichiers moteur, une instruction par ligne.

| Fichier | Lignes de code |
|---|---|
| plateau.tom | 304 |
| coups.tom | 226 |
| nnue.tom | 250 |
| recherche.tom | 134 |
| main.tom | 299 |
| **Total** | **1 213** |

Commande reproductible (à la racine du projet) :

```sh
cat plateau.tom coups.tom nnue.tom recherche.tom main.tom \
  | grep -vE '^[[:space:]]*$' | grep -vE '^[[:space:]]*#' | wc -l
# -> 1213
```

Les sources passent `tomc check` sans diagnostic et `tomc fmt --check` (format
canonical du compilateur). Si l'on compte aussi les outils Python de mesure
(`outils/*.py`, ~250 lignes), le total reste dans le budget : ~1 460.

## Porte 1 — Parité NNUE : écart maximal 0

Protocole : commande `evals` du moteur (une FEN par ligne sur stdin, un score par
ligne), sur `positions.txt` (les 6 positions témoins, inchangées), comparé à
`scores-etalons-c.txt` (étalon C nnue-probe).

| Position | Étalon C | Candide-NNUE 0.1 | Écart |
|---|---|---|---|
| Initiale, trait aux Blancs | 42 | 42 | 0 |
| Kiwipete, trait aux Blancs | −240 | −240 | 0 |
| Kiwipete, trait aux Noirs | 204 | 204 | 0 |
| Finale R+P contre R | 152 | 152 | 0 |
| Milieu de partie asymétrique | −57 | −57 | 0 |
| Finale de dames, trait aux Noirs | 128 | 128 | 0 |

**6/6, écart maximal 0.** Reproduit après chaque modification du module NNUE
(pré-décodage des poids, transform précalculé, `enveloppe16` sans division,
formatage) — dernière vérification sur le binaire livré.

Preuve de l'**accumulateur incrémental** (commande `verif`) : sur 5 positions de
départ (initiale, Kiwipete, position en passant, position promotions, finale
pion) × 120 demi-coups aléatoires légaux × 5 graines `TOM_SEED`, l'accumulateur
mis à jour coup par coup (`acc_apres`) est comparé à chaque pli à l'accumulateur
recalculé from scratch (`acc_initial`) : **écart maximal 0 sur les 512 valeurs et
sur les scores d'évaluation, partout** (roques, prises en passant et promotions
couverts). C'est la preuve que la marche demandée par le brief — évaluation
complète → évaluation de moteur incrémentale — est exacte, pas seulement rapide.

## Porte 2 — Perft exacts : écart zéro

| Position | prof 1 | prof 2 | prof 3 | prof 4 |
|---|---|---|---|---|
| Initiale | 20 ✓ | 400 ✓ | 8 902 ✓ | 197 281 ✓ |
| Kiwipete | 48 ✓ | 2 039 ✓ | 97 862 ✓ | — |

Vérifications supplémentaires (positions classiques, références ChessProgramming) :
pos3 (en passant) 14 / 191 / 2 812 ✓ ; pos4 (promotions) 6 / 264 / 9 467 ✓ ;
pos5 44 / 1 486 / 62 379 ✓. **Un seul nœud d'écart = échec : aucun écart.**

## Porte 4 — Partie complète contre Candide 1.0

Trois parties complètes à `go movetime 200` (pilote `outils/pilote.py`, arbitre
python-chess indépendant qui valide chaque `bestmove` contre les coups légaux) :

| Partie | Candide-NNUE | Résultat | Demi-coups |
|---|---|---|---|
| 1 | Blancs | gagne par mat | 23 |
| 2 | Blancs | gagne par mat | 63 |
| 3 | Noirs | nulle (triple répétition) | 140 |

**Aucun coup illégal, aucun blocage, un `bestmove` à chaque `go`** (y compris
`bestmove 0000` sur position terminale, convention UCI). Confirmé à plus grande
échelle par le match de la porte 5 : 40 parties, 0 coup illégal, 0 blocage.

## Porte 5 — Force mesurée (matchs, scores bruts)

Protocole commun : cadence fixe **`go movetime 200` ms/coup** pour les deux
moteurs ; 40 parties ; ouvertures = 24 lignes du protocole SYBIL-TOM jouées
depuis la position initiale, chaque ouverture avec les deux couleurs (alternance
à chaque partie) ; arbitre python-chess indépendant (mat, pat, matériel
insuffisant, 50 coups, triple répétition ; plafond 300 demi-coups = nulle ;
coup illégal ou absence de `bestmove` = défaite de son auteur) ; PGN enregistrés
et relus (tous les coups rejouables légaux).

### Contre Candide 1.0 (binaire compilé ici depuis `candide.tom`, livre absent)

**Score brut pour Candide-NNUE : 22 victoires / 13 nulles / 5 défaites = 28,5/40.**
Fins de partie : 27 mats, 13 triples répétitions. Durée : 24 à 146 demi-coups,
moyenne 69,8. **0 coup illégal, 0 blocage.** PGN : `match-c10.pgn` (40 parties).
Conditions : Candide 1.0 joué **sans livre d'ouvertures** (son `BookPath` par
défaut pointe vers un chemin inexistant sur cette machine) ; Candide-NNUE charge
son réseau (~0,7 s) au démarrage de chaque partie, hors budget de temps de coup.

### Contre Candide-300 v5 : **en attente du binaire**

Le binaire trouvé (`Downloads/moteurs-windows/candide-300.exe`, `id name
Candide-300`) **ignore tous les paramètres de `go`** : `go movetime 200`,
`go depth 1`, `go depth 2`, `go depth 5` prennent tous ~11 s sur Kiwipete et
~1,2 s sur la position initiale, avec toujours le même coup. Il ne peut donc pas
honorer une cadence fixe. Thomas a confirmé fournir le binaire v5 qui gère la
cadence ; le match sera lancé à `movetime 200` dès réception, avec le même
protocole, et ce rapport sera complété. (Premier essai avorté : 2 parties
perdues par forfait de l'adversaire sur timeout du pilote — données écartées.)

Aucune échelle Elo n'est citée : les scores ci-dessus sont bruts, dans les
conditions annoncées. Pour mémoire, le protocole interne de Thomas mesurait
Candide 1.0 à ≈ 70 000–100 000 nœuds/s (prof. 5–6) ; le présent moteur fait
3 800–6 400 nœuds/s (porte 6) et atteint typiquement la profondeur 2–3 à
200 ms/coup.

## Porte 6 — Vitesse mesurée

Protocole annoncé : backend C11 (zig cc -O2), machine i3-1110G4 2C/4T, tomc
2.0.0 (`perf/backend-natif@e76e89f`). Trois mesures complémentaires, commandes
du moteur :

- `beval N` : N évaluations de la position courante (accumulateur incrémental
  fixe), hors génération de coups — débit d'évaluation isolé ;
- `bench <prof>` : recherche pleine largeur (alpha-bêta + quiescence) à
  profondeur fixe, sans limite de temps, sur la position initiale et Kiwipete —
  nœuds/seconde de recherche ;
- `perft <n>` : génération de coups seule.

| Mesure | Résultat (samples) |
|---|---|
| Évaluation isolée incrémentale (`beval 3000`, initiale) | 5 607 – 6 191 évals/s (535 ms, 323 ms) ; somme de contrôle 126 000 = 3000 × 42 ✓ |
| **Point de départ** : évaluation complète from scratch (module de référence `nnue_eval.exe bench 3000`, même machine) | 1 208 – 2 104 ms pour 3 000 évals → **≈ 1 426 – 2 483 évals/s** (4 samples) |
| Recherche `bench 3`, initiale | 2 041 nœuds en 318–402 ms → **5 077 – 6 418 n/s** |
| Recherche `bench 3`, Kiwipete | 123 428 nœuds en 29 873–32 477 ms → **3 800 – 4 131 n/s** |
| Recherche `bench 4`, initiale | 14 156 nœuds en 2 440 ms → **5 801 n/s** |
| Recherche `bench 4`, Kiwipete | 356 510 nœuds en 93 529 ms → **3 811 n/s** |
| Perft initiale prof 4 | 197 281 nœuds en 549–630 ms → **≈ 313 000 – 359 000 n/s** |
| Perft Kiwipete prof 3 | 97 862 nœuds en 199–736 ms → **≈ 133 000 – 492 000 n/s** |
| Référence : perft de candide-300.exe (même machine) | prof 5 : 4 865 609 nœuds en 8 817 ms → **≈ 552 000 n/s** (le brief annonçait ~0,99 M n/s, mesuré ailleurs) |

Lecture honnête : la marche « évaluation complète → accumulateur incrémental +
poids pré-décodés » multiplie le débit d'évaluation par **≈ 2,5 à 4×** sur cette
machine (1 426–2 483 → 5 607–6 191 évals/s), et la recherche tenue à 200 ms/coup
atteint la profondeur 2–3. La génération de coups (mailbox, accès tableaux
vérifiés) est du même ordre que celle de Candide-300. Le coût dominant restant
est la passe avant du réseau (16 384 multiply-add de la couche 1, accès tableaux
à bornes vérifiées — levier côté compilateur, cf. limites).

## Limites restantes (honnêtes)

1. **Pas de table de transposition** en 0.1 : TOM n'a pas de variables globales
   et les `Array[T]` copient à l'écriture (COW) — une grande table mutée en
   place coûterait une copie par écriture. L'ordonnancement repose sur deux
   passes (captures/promotions puis calmes) et le meilleur coup de l'itération
   précédente. C'est le principal levier de force inexploité.
2. **Profondeur faible à 200 ms** (2–3) : 13 des 40 parties contre Candide 1.0
   finissent en nulle par triple répétition, signe que le moteur ne convertit
   pas ses avantages à cette cadence.
3. **Backend natif instable** : le backend `--backend native` de la branche perf
   produit des binaires qui plantent de façon non déterministe sur ces sources
   (repro minimal 100 % dans `BUG-NATIF.md` : `decouper` ×200 → 12/12 plantages
   en natif, 12/12 OK en C11). Signalé au chantier compilateur ; toutes les
   mesures du présent rapport sont en C11. À re-tester après correction — le
   présent moteur sert de test de non-régression.
4. **Candide 1.0 joué sans livre** (BookPath absent) ; le match contre
   Candide-300 v5 attend le binaire qui gère `go` (voir porte 5).
5. Pas de détection de répétition dans le moteur (l'arbitre s'en charge) ;
   quiescence bornée à 6 plis ; pas de null-move, LMR, killers ; règle des
   50 coups détectée (`demi >= 100` → nulle).
6. Pistes chiffrées à explorer : génération « captures seules » en quiescence
   (la majorité des nœuds), tri MVV-LVA complet, TT (après résolution du point 1
   ou via le chantier compilateur), backend natif une fois stable.

## Reproductibilité

```sh
# build (depuis la racine du projet, réseau .nnue dans le dossier courant)
export PATH=/c/Users/drazi/tomc-perf/build/bin:$PATH   # cc = zig cc
TMPDIR=$PWD/tmp tomc build main.tom -o candide-nnue.exe

# porte 1 : ./candide-nnue.exe < (printf 'evals\n'; cat positions.txt)
# porte 2 : printf 'position startpos\nperft 1\nperft 2\nperft 3\nperft 4\n...
# verif   : TOM_SEED=2026 ./candide-nnue.exe  (commande "verif")
# porte 6 : commandes "beval 3000", "bench 3", "bench 4", "perft 4"
# porte 5 : python outils/pilote.py match ./candide-nnue.exe <adversaire> 40 200 sortie.pgn 300
```

Compilateur de référence pour la reception : tomc 2.0.0 ; le brief précise que
toute optimisation du compilateur doit garder la parité de la porte 1 à
l'identique — les commandes ci-dessus la re-vérifient en une minute.
