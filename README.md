# Candide-NNUE 0.2

Moteur d'échecs **UCI** écrit en **TOM 1.6** (compilé par `tomc` 2.0.0), avec
évaluation **NNUE HalfKP 256x2-32-32** (réseau `nn-04cf2b4ed1da.nnue`, ère
Stockfish 12) et **accumulateur incrémental** mis à jour coup par coup.

Mission du brief du 23 décembre 2026 : tenir entre 1 000 et 2 000 lignes de code
(ici **1 401** en 0.2, 1 213 en 0.1), reproduire les 6 scores étalons NNUE à
l'unité près, passer les perft de référence à écart zéro, jouer des parties
complètes et mesurer force et vitesse en chiffres bruts.

La **0.2** (tag `v0.2`) est le chantier « recherche » qui suit la 0.1 : à
évaluation et génération de coups inchangées, elle ajoute quiescence
captures-seules, table de transposition, null-move, LMR, futilité et
ordonnancement MVV-LVA + killers — **100 % TOM pur, aucun FFI**. Les arbres de
recherche sont 65 à 89 % plus petits à profondeur fixe. Détails et limites :
**[`Rapport-0.2.md`](Rapport-0.2.md)** (addendum au [`Rapport.md`](Rapport.md)
de la 0.1).

## Résultats (portes du brief, chiffres bruts mesurés)

| Porte | Résultat 0.2 (0.1 entre parenthèses) |
|---|---|
| 1 — Parité NNUE | 6/6 scores étalons, **écart 0** ; accumulateur incrémental = from scratch (écart 0) — re-vérifié à l'identique |
| 2 — Perft | startpos 20/400/8 902/197 281 ; Kiwipete 48/2 039/97 862 ; pos3/4/5 exacts — **écart zéro**, re-vérifié |
| 3 — Décompte | **1 401 lignes de code** (1 213) — commande reproductible dans `Rapport.md` |
| 4 — Parties | parties complètes, 0 coup illégal, 0 blocage, `bestmove` à chaque `go` (re-vérifié sur 120 parties de matchs) |
| 5 — Force | vs Candide 1.0 : **35,0/40** (28,5/40) ; vs 0.1 : **19,5/40** (quasi égalité, 35 nulles) ; vs Ch'ti Husarz 1.1 : **0,5/40** (0/40 pour la 0.1 contre la 1.0) — PGN : `match-02-*.pgn` |
| 6 — Vitesse | nœuds de recherche **-65 % à -89 %** à profondeur fixe (bench apparié 0.1/0.2) ; à temps égal, +1 profondeur sur positions ouvertes ; nps par nœud inchangé (~4 500) |

Tous les chiffres, conditions de mesure (machine chargée : comparaisons
appariées) et limites honnêtes sont dans **[`Rapport.md`](Rapport.md)** (0.1) et
**[`Rapport-0.2.md`](Rapport-0.2.md)** (0.2).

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
| `recherche.tom` | negamax alpha-bêta fail-soft, quiescence captures-seules, TT threadée par valeur, null-move, LMR, futilité, ordonnancement MVV-LVA + killers |
| `main.tom` | boucle UCI, gestion du temps, deepening itératif, commandes de mesure |
| `outils/pilote.py` | arbitre indépendant python-chess : parties, matchs, PGN |
| `Rapport.md` | rapport complet du chantier 0.1 (portes 1–6, chiffres bruts, limites) |
| `Rapport-0.2.md` | addendum 0.2 : étapes de recherche, mesures appariées, matchs, limites |
| `BUG-NATIF.md` | repro du plantage non déterministe du backend natif de tomc (branche perf) |

100 % TOM, aucun FFI. Style : fonctions pures partout où c'est possible ;
mutations locales encapsulées et commentées (accumulateur NNUE, état UCI de la
boucle principale).
