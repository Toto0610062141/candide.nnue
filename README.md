# Candide-NNUE 0.3

Moteur d'échecs **UCI** écrit en **TOM 1.6** (compilé par `tomc` 2.0.0), avec
évaluation **NNUE HalfKP 256x2-32-32** (réseau `nn-04cf2b4ed1da.nnue`, ère
Stockfish 12) et **accumulateur incrémental** mis à jour coup par coup.

Mission du brief du 23 décembre 2026 : tenir entre 1 000 et 2 000 lignes de code
(ici **1 430** en 0.3, 1 401 en 0.2, 1 213 en 0.1), reproduire les 6 scores
étalons NNUE à l'unité près, passer les perft de référence à écart zéro, jouer
des parties complètes et mesurer force et vitesse en chiffres bruts.

La **0.2** (tag `v0.2`) est le chantier « recherche » : quiescence
captures-seules, table de transposition, null-move, LMR, futilité,
ordonnancement MVV-LVA + killers. La **0.3** est le chantier « quiescence » qui
attaque le goulot mesuré de la 0.2 : **delta pruning** et **ordonnancement
MVV-LVA des captures en quiescence** — arbres jusqu'à **-94 % de nœuds** sur
positions tactiques et **victoire 24,5/40 contre la 0.2**. Toujours **100 % TOM
pur, aucun FFI**. Détails et limites : **[`Rapport-0.3.md`](Rapport-0.3.md)**,
**[`Rapport-0.2.md`](Rapport-0.2.md)** et [`Rapport.md`](Rapport.md).

## Résultats (portes du brief, chiffres bruts mesurés)

| Porte | Résultat 0.3 (0.2 entre parenthèses) |
|---|---|
| 1 — Parité NNUE | 6/6 scores étalons, **écart 0** ; accumulateur incrémental = from scratch (écart 0) — re-vérifié à l'identique (aussi en backend natif une fois tomc corrigé) |
| 2 — Perft | startpos 20/400/8 902/197 281 ; Kiwipete 48/2 039/97 862 ; pos3/4/5 exacts — **écart zéro**, re-vérifié (aussi en natif) |
| 3 — Décompte | **1 430 lignes de code** (1 401) — commande reproductible dans `Rapport.md` |
| 4 — Parties | parties complètes, 0 coup illégal, 0 blocage, `bestmove` à chaque `go` (re-vérifié sur 160 parties de matchs) |
| 5 — Force | vs 0.2 : **24,5/40** (14V/21N/5D) ; vs Candide 1.0 : 35,0/40 (0.2) ; vs 0.1 : 19,5/40 (0.2) ; vs Ch'ti Husarz 1.1 : 0,5/40 (0.2) — PGN : `match-03-02.pgn`, `match-02-*.pgn` |
| 6 — Vitesse | quiescence : **-94 % de nœuds** Kiwipete bench 3, **-87 %** bench 4 ; bench 3 Kiwipete **~×14 plus rapide** à profondeur fixe (596-676 ms vs 9 508-9 616 ms) à nps égal ; recherche 0.2 : -65 % à -89 % de nœuds |

Tous les chiffres, conditions de mesure (machine chargée : comparaisons
appariées) et limites honnêtes sont dans **[`Rapport.md`](Rapport.md)** (0.1),
**[`Rapport-0.2.md`](Rapport-0.2.md)** (0.2) et **[`Rapport-0.3.md`](Rapport-0.3.md)** (0.3).

## Compiler et lancer

Prérequis : `tomc` 2.0.0 et un compilateur C11 (`cc`). Sous Git Bash Windows avec
le zig cc du worktree tomc-perf :

```sh
export PATH=/c/Users/drazi/tomc-perf/build/bin:$PATH   # cc -> zig cc
TMPDIR=$PWD/tmp tomc build main.tom -o candide-nnue.exe
./candide-nnue.exe        # le réseau .nnue doit être dans le dossier courant
```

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
| `recherche.tom` | negamax alpha-bêta fail-soft, quiescence captures-seules avec delta pruning + tri MVV-LVA, TT threadée par valeur, null-move, LMR, futilité, ordonnancement MVV-LVA + killers |
| `main.tom` | boucle UCI, gestion du temps, deepening itératif, commandes de mesure |
| `outils/pilote.py` | arbitre indépendant python-chess : parties, matchs, PGN |
| `Rapport.md` | rapport complet du chantier 0.1 (portes 1–6, chiffres bruts, limites) |
| `Rapport-0.2.md` | addendum 0.2 : étapes de recherche, mesures appariées, matchs, limites |
| `Rapport-0.3.md` | addendum 0.3 : delta pruning + MVV-LVA en quiescence, match 0.3 vs 0.2, validation native |
| `BUG-NATIF.md` | bugs du backend natif de tomc (page de garde + corruption du tas) — **résolus** (commits `5cd1523` et `4cff565` sur `perf/appels`), repros et validation |

100 % TOM, aucun FFI. Style : fonctions pures partout où c'est possible ;
mutations locales encapsulées et commentées (accumulateur NNUE, état UCI de la
boucle principale).
