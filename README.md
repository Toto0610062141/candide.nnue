# Candide-NNUE 0.1

Moteur d'échecs **UCI** écrit en **TOM 1.6** (compilé par `tomc` 2.0.0), avec
évaluation **NNUE HalfKP 256x2-32-32** (réseau `nn-04cf2b4ed1da.nnue`, ère
Stockfish 12) et **accumulateur incrémental** mis à jour coup par coup.

Mission du brief du 23 décembre 2026 : tenir entre 1 000 et 2 000 lignes de code
(ici **1 213**), reproduire les 6 scores étalons NNUE à l'unité près, passer les
perft de référence à écart zéro, jouer des parties complètes et mesurer force et
vitesse en chiffres bruts.

## Résultats (portes du brief, chiffres bruts mesurés)

| Porte | Résultat |
|---|---|
| 1 — Parité NNUE | 6/6 scores étalons, **écart 0** ; accumulateur incrémental = from scratch (écart 0) |
| 2 — Perft | startpos 20/400/8 902/197 281 ; Kiwipete 48/2 039/97 862 ; **écart zéro** (+3 positions classiques) |
| 3 — Décompte | **1 213 lignes de code** (commande reproductible dans `Rapport.md`) |
| 4 — Partie vs Candide 1.0 | parties complètes, 0 coup illégal, 0 blocage, `bestmove` à chaque `go` |
| 5 — Force | vs Candide 1.0 : **22 V / 13 N / 5 D = 28,5/40** à 200 ms/coup (PGN : `match-c10.pgn`) ; vs Candide-300 v5 : en attente du binaire |
| 6 — Vitesse | évaluation incrémentale 5 607–6 191 évals/s (vs 1 426–2 483 from scratch) ; recherche 3 800–6 400 n/s ; perft 359–492 K n/s |

Tous les chiffres, conditions de mesure et limites honnêtes sont dans
**[`Rapport.md`](Rapport.md)**.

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
| `recherche.tom` | negamax alpha-bêta fail-soft, quiescence, ordonnancement en deux passes |
| `main.tom` | boucle UCI, gestion du temps, deepening itératif, commandes de mesure |
| `outils/pilote.py` | arbitre indépendant python-chess : parties, matchs, PGN |
| `Rapport.md` | rapport complet du chantier (portes 1–6, chiffres bruts, limites) |
| `BUG-NATIF.md` | repro du plantage non déterministe du backend natif de tomc (branche perf) |

100 % TOM, aucun FFI. Style : fonctions pures partout où c'est possible ;
mutations locales encapsulées et commentées (accumulateur NNUE, état UCI de la
boucle principale).
