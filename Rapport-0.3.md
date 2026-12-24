# Candide-NNUE 0.3 — Addendum (chantier « quiescence »)

Date : 24 décembre 2026. Moteur : **Candide-NNUE 0.3**. Compilateur : tomc 2.0.0,
backend **C11** (zig cc -O2). Machine : Intel Core i3-1110G4 @ 1,80 GHz, 2 cœurs /
4 threads, **chargée** (autres sessions actives) — les comparaisons sont appariées
et portent sur les **nombres de nœuds**, déterministes.

Cet addendum suit `Rapport.md` (0.1) et `Rapport-0.2.md` (0.2). La 0.3 attaque le
goulot **mesuré** de la 0.2 : sur positions tactiques, la quiescence domine
(Kiwipete, `go movetime 1000` : les versions 0.1 et 0.2 ne complètent que la
profondeur 1 — 3 383 nœuds ≈ 800 ms, arbre de captures à QPROF_MAX = 6 sans
élagage interne ni ordonnancement).

## Ce qui a changé (2 étapes, 2 commits)

| Étape | Changement | Commit |
|---|---|---|
| F1 | **Delta pruning** en quiescence : hors échec, une capture (hors promotion, y compris silencieuse) dont même le gain maximal — valeur de la victime + marge 200 (`MARGE_DELTA`) — n'atteint pas alpha est sautée sans recherche. Jamais en échec (toutes les évasions examinées). | `84b84bf` |
| F2 | **Ordonnancement MVV-LVA** des captures en quiescence : tri par `score_coup` décroissant (insertion triée, tableau local ref == 1, pas de copie COW) ; en échec, ordre de génération conservé. | `3d35323` |

QPROF_MAX mesuré puis **conservé à 6** (bench 3 Kiwipete : Q4 = 1 757,
Q6 = 2 752, Q8 = 3 770 nœuds — le réglage fin se fera sur match, pas sur bench).

## Mesures (nœuds déterministes, binaires appariés)

| Bench | 0.2 (E) | 0.3 F1 | 0.3 F2 (Q6) | Cumul |
|---|---|---|---|---|
| bench 3 startpos | 381 | 381 | 381 | 0 % |
| bench 3 Kiwipete | 42 793 | 11 893 | **2 752** | **-94 %** |
| bench 4 startpos | 2 202 | — | 2 068 | -6 % |
| bench 4 Kiwipete | 39 314 | — | **5 247** | **-87 %** |

Meilleurs coups inchangés (g1f3 / e2a6 / e2e4). Portes re-vérifiées sur le
binaire 0.3 : porte 1 (evals `42 -240 204 152 -57 128`, verif écart 0), porte 2
(perft 197 281 / 97 862 / 62 379 exacts), porte 3 : **1 430 lignes** (commande
filtrée officielle ; budget 2 000).

## Porte 5 — match de validation 0.3 vs 0.2

40 parties à 200 ms/coup, couleurs alternées, arbitre python-chess, PGN relu
(0 coup illégal) : `match-03-02.pgn`.

| Moteur | V | N | D | Score | Plies moyens |
|---|---|---|---|---|---|
| **0.3 (A)** | **14** | **21** | **5** | **24,5/40** | 96,3 |
| 0.2 (B) | 5 | 21 | 14 | 15,5/40 | 96,3 |

A blanc : 5V/13N/2D ; A noir : 9V/8N/3D. 19 mats, 21 nulles (répétition).

**Contraste avec la 0.2** : contrairement au quasi-égalité 0.2 vs 0.1
(19,5/40), le chantier quiescence **se convertit en force** — 24,5/40 contre la
version précédente. Cohérent avec le diagnostic : la quiescence était le goulot
sur positions tactiques, et delta pruning + MVV-LVA y améliorent la précision
d'évaluation là où ça compte. Benchs appariés à l'appui (nps comparables,
~4 100-5 400 des deux côtés) : le bench 3 Kiwipete passe de 9 508-9 616 ms
(0.2) à 596-676 ms (0.3), soit **~×14 plus rapide à profondeur fixe** — à
cadence égale, la 0.3 atteint des profondeurs effectives supérieures sur les
positions tactiques.

## Validation backend natif (chantier compilo, session tomc-perf dédiée)

Le bug de `BUG-NATIF.md` (exit 127 non déterministe en `--backend native`) a
donné lieu à **deux bugs distincts** :

1. **Sondage de pile manquant** (cadres > 4 088 o sous Windows, `call` empilant
   l'adresse de retour sous la page de garde selon l'ASLR → `0xC0000005`) :
   root-causé et corrigé par la session compilo (commit `5cd1523`, branche
   `perf/appels`, validé sur ses reproductibles). **Ce correctif ne corrige pas
   le repro du moteur** (voir 2).
2. **Corruption du tas** (`0xC0000374` STATUS_HEAP_CORRUPTION, code d'arrêt
   exact mesuré via python subprocess) : bug de gestion mémoire dans le codegen
   natif, **localisé par minimisation** (ladder de repros standalone dans
   `tmp/mini*.tom`, tomc `5cd1523` rebuildé dans un worktree détaché isolé) :
   - repro minimal déterministe (5/5 crash natif, 5/5 stable c11) :
     `let r = string_from_bytes([int_to_uint(97)])` puis
     `cur = unwrap_or_result[String, ParseError](r, "")` dans une boucle ;
   - contrôles **stables** : `match` direct sur le résultat de
     `string_from_bytes` ; `unwrap_or_result` sur littéral `Ok("x")` ; fonction
     TOM retournant `Result[String, ParseError]` puis `unwrap_or_result` ;
   - **crash** : `string_from_bytes` passé par une identité `id()` puis
     `unwrap_or_result`.
   - Hypothèse initiale (struct Result mal lue à la sortie de l'appel C) :
     **infirmée par la root-cause réelle**, trouvée par la session compilo dans
     `compiler/ir/ir.c` (émetteur IR commun, pas nativegen.c) : après tout appel
     `@builtin.*`, l'IR libérait tous les arguments, or les ops 0.6 `tom_op_*`
     transfèrent le retain de l'argument au résultat emprunté (discipline c11,
     pas de release appelant) → solde nul → résultat d'`unwrap_or_result` sans
     propriétaire → `cur` pendouille → écriture dans le tas libéré à l'itération
     suivante. Ops concernées : unwrap_or_option/result (arg0 + arg1 défaut),
     filter_option, map_result/flat_map_result (branche Err), map_error_result
     (branche Ok).

**Résolution** : correctif `4cff565` (branche `perf/appels`, `ir.c` uniquement :
`ir_op_borrows_arg0` + omission du release post-appel pour ces ops), poussé le
24 déc. 2026. **Validation de bout en bout faite ici** (worktree détaché isolé,
tomc rebuildé) : mini13 5/5 crash → 10/10 stable ; repro decouper ×200 0/12 →
12/12 stable avec sortie complète ; **moteur complet natif** : evals 5/5 stable
avec scores exacts `42 -240 204 152 -57 128`, perft 4 5/5 stable = 197 281,
verif 3/3 écart 0, go depth 4 et movetime stables — plus aucun 0xC0000374.
Les portes 1-2 passent donc aussi en backend natif. À noter pour le chantier
perf : le natif corrigé reste ~3× plus lent que le c11 sur bench 3
(1 285-1 924 n/s vs 4 169-4 822 n/s) — la perf native reste à travailler
(chantier « forwarding » en pause en attendant le feu vert).

## Limites documentées

- Delta pruning avec marge fixe 200 : peut masquer des suites de captures
  gagnantes dans des cas tactiques rares (compromis classique).
- Pas de TT en quiescence (la TT threadée par valeur coûte une copie COW de
  10 240 Int par stockage — prohibitif au nœud le plus fréquent).
- Pat toujours non détecté en quiescence.
- QPROF_MAX = 6 conservé : le réglage 4/8 se jugera sur match.
