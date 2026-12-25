# Candide-NNUE 0.5

Moteur d'échecs **UCI** écrit en **TOM 1.6** (compilé par `tomc` 2.0.0), avec
évaluation **NNUE HalfKP 256x2-32-32** (réseau `nn-04cf2b4ed1da.nnue`, ère
Stockfish 12) et **accumulateur incrémental** mis à jour coup par coup.

Mission du brief du 23 décembre 2026 : tenir entre 1 000 et 2 000 lignes de code
(ici **1 561** en 0.5 et 0.4, 1 430 en 0.3, 1 401 en 0.2, 1 213 en 0.1),
reproduire les 6 scores étalons NNUE à l'unité près, passer les perft de
référence à écart zéro, jouer des parties complètes et mesurer force et
vitesse en chiffres bruts.

La **0.2** (tag `v0.2`) est le chantier « recherche » : quiescence
captures-seules, table de transposition, null-move, LMR, futilité,
ordonnancement MVV-LVA + killers. La **0.3** (tag `v0.3`) est le chantier
« quiescence » : **delta pruning** et **MVV-LVA des captures en quiescence** —
arbres jusqu'à **-94 % de nœuds**, victoire **24,5/40 contre la 0.2**. La
**0.4** (tag `v0.4`) est le chantier de nuit autonome : **SEE (échange
statique) en quiescence**, gardée après mesures (nœuds −1 à −43 %, temps mur
en baisse partout, **20,5/40 contre la 0.3**) ; PVS, re-recherche LMR et
history heuristic mesurés puis **rollbackés**. La **0.5** règle les constantes
de quiescence validées par screening + benchs temps-mur + match : **marge
delta 100** (au lieu de 200) et **profondeur de quiescence 4** (au lieu de 6) —
**−38 % de nœuds** Kiwipete bench 3, temps mur **−13 à −30 %** sur positions
tactiques, **22,0/40 contre la 0.4**. Règle de tout le projet : *nœuds ≠ force,
on ne garde que ce qui gagne en temps mur aux profondeurs jouables et ne perd
pas le match*. Toujours **100 % TOM pur, aucun FFI**. Détails :
**[`Rapport-0.5.md`](Rapport-0.5.md)**, [`Rapport-0.4.md`](Rapport-0.4.md),
**[`Rapport-0.3.md`](Rapport-0.3.md)**, [`Rapport-0.2.md`](Rapport-0.2.md) et
[`Rapport.md`](Rapport.md).

## Résultats (portes du brief, chiffres bruts mesurés)

| Porte | Résultat 0.5 (0.4 entre parenthèses) |
|---|---|
| 1 — Parité NNUE | 6/6 scores étalons `42 -240 204 152 -57 128`, **écart 0** ; accumulateur incrémental = from scratch (écart 0) — re-vérifié à chaque version, **aussi en backend natif** (tomc corrigé `5cd1523`/`4cff565`/`5c60fe8`) |
| 2 — Perft | startpos 20/400/8 902/197 281 ; Kiwipete 48/2 039/97 862 ; pos3/4/5 exacts — **écart zéro**, re-vérifié (aussi en natif : perft 4 = 411 ms) |
| 3 — Décompte | **1 561 lignes de code** (1 561) — commande reproductible dans `Rapport.md` |
| 4 — Parties | parties complètes, 0 coup illégal, 0 blocage, `bestmove` à chaque `go` (re-vérifié sur 280+ parties de matchs, PGN relus) |
| 5 — Force | vs 0.4 : **22,0/40** (13V/18N/9D) ; (0.4 : vs 0.3 = 20,5/40, vs Candide 1.0 = 31,5/40 ; 0.3 : vs 0.2 = 24,5/40, vs Husarz 1.1 = 0/40 ; 0.2 : vs C1.0 = 35,0/40, vs Husarz = 0,5/40) — PGN : `match-05-combo-04.pgn`, `match-04see-*.pgn`, `match-03-*.pgn` |
| 6 — Vitesse | 0.5 : **−38 % de nœuds** Kiwipete bench 3 (1 572 → 975), temps mur **−30 %** (b3) à **−13 %** (b5) sur Kiwipete ; backend natif tomc : **97 % de la vitesse c11** sur bench 3 (gap ~3× fermé par `5c60fe8`, contre ~30 % avant) ; 0.4 : SEE −43 % de nœuds Kiwipete b3 ; 0.3 : −94 % vs 0.2 |

Tous les chiffres, conditions de mesure (machine chargée : comparaisons
appariées) et limites honnêtes sont dans **[`Rapport.md`](Rapport.md)** (0.1),
**[`Rapport-0.2.md`](Rapport-0.2.md)** (0.2), **[`Rapport-0.3.md`](Rapport-0.3.md)**
(0.3), **[`Rapport-0.4.md`](Rapport-0.4.md)** (0.4) et
**[`Rapport-0.5.md`](Rapport-0.5.md)** (0.5).

## Compiler et lancer

Prérequis : `tomc` 2.0.0 et un compilateur C11 (`cc`). Sous Git Bash Windows avec
le zig cc du worktree tomc-perf :

```sh
export PATH=/c/Users/drazi/tomc-perf/build/bin:$PATH   # cc -> zig cc
TMPDIR=$PWD/tmp tomc build main.tom -o candide-nnue.exe
./candide-nnue.exe        # le réseau .nnue doit être dans le dossier courant
```

Le backend natif est désormais à parité avec c11 (tomc ≥ `5c60fe8` sur
`perf/appels`) : `tomc build main.tom --backend native -o candide-nnue-native.exe`.

Protocole UCI standard (`uci`, `isready`, `position`, `go movetime|depth|wtime…`,
`quit`) plus commandes de diagnostic : `perft`, `divide`, `eval`, `evals`
(protocole des 6 positions étalons), `verif` (accumulateur incrémental vs
from scratch), `beval`, `bench`.

## Structure

| Fichier | Rôle |
|---|---|
| `plateau.tom` | position, FEN, `faire` pur, détection d'attaque, codec des coups |
| `coups.tom` | génération pseudo-légale puis légale complète (roques, en passant, promotions), perft, codec UCI |
| `nnue.tom` | chargement et pré-décodage du réseau, accumulateur initial et **incrémental**, passe avant |
| `recherche.tom` | negamax alpha-bêta fail-soft, quiescence prof. max 4 avec delta pruning (marge 100) + tri MVV-LVA + **SEE**, TT threadée par valeur, null-move, LMR, futilité, ordonnancement MVV-LVA + killers |
| `main.tom` | boucle UCI, gestion du temps, deepening itératif, commandes de mesure |
| `test-see.tom` | tests unitaires du SEE (4 positions étalons : 0 / -800 / +100 / -400) |
| `repro-nnue.tom` | mini-repro isolant `evaluer`/`acc_apres` (sommes de contrôle c11/natif) — étalon de l'analyse codegen compilo |
| `outils/pilote.py` | arbitre indépendant python-chess : parties, matchs, PGN |
| `Rapport.md` | rapport complet du chantier 0.1 (portes 1–6, chiffres bruts, limites) |
| `Rapport-0.2.md` | addendum 0.2 : étapes de recherche, mesures appariées, matchs, limites |
| `Rapport-0.3.md` | addendum 0.3 : delta pruning + MVV-LVA en quiescence, match 0.3 vs 0.2, validation native |
| `Rapport-0.4.md` | addendum 0.4 : chantier de nuit autonome, SEE gardé, PVS/LMR/history rollbackés, matchs |
| `Rapport-0.5.md` | addendum 0.5 : réglage des constantes (delta 100, quiescence 4), screening, benchs temps-mur, match 22,0/40, parité native |
| `BUG-NATIF.md` | bugs du backend natif de tomc (page de garde + corruption du tas) — **résolus** (commits `5cd1523` et `4cff565` sur `perf/appels`), repros et validation |

100 % TOM, aucun FFI. Style : fonctions pures partout où c'est possible ;
mutations locales encapsulées et commentées (accumulateur NNUE, état UCI de la
boucle principale).
