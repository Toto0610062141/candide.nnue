# Candide-NNUE 0.5 — Réglage des constantes de quiescence (25 déc. 2026)

Chantier court mené après la publication de la v0.4, en coordination avec la
session compilo « TOMC native backend perf ».

## Contexte : le backend natif est désormais à parité

Le correctif compilo `5c60fe8` (règle E « emprunts » : élision des
retain/release redondants de struct autour des accès empruntés, cause racine
diagnostiquée grâce au mini-repro `repro-nnue.tom` fourni par le moteur) a
**fermé le gap natif ~3×** : bench 3 Kiwipete natif **6 577 n/s vs c11 6 775**
(ratio 0,97, contre ~0,30 avant), perft 4 natif 411 ms (596 avant), portes
natives vertes (evals exacts, verif écart 0, perft exact, nœuds identiques).
Le moteur peut donc être compilé en `--backend native` sans pénalité. Gap
résiduel : `acc_apres` à 2,0× (piste « phase 2 » compilo, en attente du feu
vert de Thomas).

## Méthode

Règle inchangée depuis le chantier de nuit : **une optimisation ne se garde
que si elle gagne en temps mur aux profondeurs jouables ET ne perd pas le
match** (nœuds ≠ force). Trois temps : screening en nombres de nœuds
(déterministes), benchs temps-mur appariés (passes alternées), match 40
parties à 200 ms/coup avec arbitre python-chess indépendant.

## Screening en nœuds (bench 3/4/5, startpos + Kiwipete)

Baseline 0.4 = MARGE_DELTA 200, QPROF_MAX 6, MARGE_FUTILITE 250 :
377 / 1 572 / 1 811 / 3 921 / 4 638 / 17 220 nœuds. Tous les meilleurs coups
identiques à la baseline sur toutes les variantes testées.

| Variante | Kiwipete b3 | Kiwipete b5 | Verdict nœuds |
|---|---|---|---|
| DELTA 300 / QPROF 8 / FUTIL 350 | 2 258 / 2 093 / 1 610 | 18 749 / 18 582 / 17 313 | pires |
| DELTA 150 / FUTIL 150 | 1 377 / 1 572 | 16 437 / 17 164 | mieux / marginal |
| **DELTA 100** | **1 172** (−25 %) | 15 959 | candidat |
| DELTA 50 | 1 151 | 14 850 | marginal vs 100, plus risqué |
| **QPROF 4** | **1 246** (−21 %) | 15 439 | candidat |
| **COMBO D100+Q4** | **975** (−38 %) | **14 191** (−18 %) | candidat principal |

## Benchs temps-mur appariés (3 passes alternées, médianes, Kiwipete)

| Binaire | b3 | b4 | b5 |
|---|---|---|---|
| 0.4 (base) | 230 ms | 593 ms | 2 670 ms |
| DELTA 100 | 181 ms (−21 %) | 547 ms (−8 %) | 2 416 ms (−10 %) |
| QPROF 4 | 183 ms (−20 %) | 531 ms (−10 %) | 2 345 ms (−12 %) |
| **COMBO D100+Q4** | **161 ms (−30 %)** | **516 ms (−13 %)** | **2 332 ms (−13 %)** |

Sur startpos (position calme, peu de captures) les gains sont marginaux
(b5 : 653 ms base contre 651 ms combo). Garde-fous avant match : `evals`
`42 -240 204 152 -57 128` et `verif` écart 0 sur les trois candidats ;
meilleurs coups inchangés partout.

## Match décisif : combo vs 0.4

40 parties à 200 ms/coup, couleurs alternées, plafond 300 plis, PGN relu
(**0 coup illégal**) : **le combo marque 22,0/40** (13V/18N/9D, 93,2 plis en
moyenne ; A blanc 7V/8N/5D, A noir 6V/10N/4D). PGN : `match-05-combo-04.pgn`.

## Verdict : GARDÉ

**0.5 = 0.4 + MARGE_DELTA() = 100 + QPROF_MAX() = 4.** Le combo gagne en
temps mur sur les positions tactiques à toutes les profondeurs mesurées et
ne perd pas le match (22,0/40). `NOM_MOTEUR` passe à « Candide-NNUE 0.5 ».
Binaire préservé : `adversaires/candide-nnue-0.5.exe`.

Portes re-vérifiées sur le binaire 0.5 rebuildé : `evals` exacts, `verif`
écart 0, perft 4 = 197 281, bench 3 = 377/975 nœuds (référence combo),
bench 4 = 1 795/3 326, bench 5 = 4 614/14 191, décompte **1 561 lignes**
(inchangé), `tomc check` + `tomc fmt --check` verts.

## Limites honnêtes

- La marge du match (22,0/40 ≈ 55 %) est **dans le bruit statistique à 40
  parties** ; la décision de garder s'appuie sur la convergence avec les
  gains de temps mur déterministes (mêmes meilleurs coups, nœuds en baisse
  partout), pas sur le score seul.
- Les gains sont **concentrés sur les positions tactiques** (Kiwipete) ;
  sur startpos ils sont marginaux.
- QPROF 4 **réduit la profondeur de quiescence** : c'est un pari tactique,
  que le match ne montre pas perdant mais qu'un adversaire plus fort
  pourrait exploiter. DELTA 50 (encore plus d'élagage) n'a pas été retenu :
  gain marginal en nœuds pour un risque supérieur.
- QPROF 8 (quiescence plus profonde, +33 % de nœuds) n'a pas été testé en
  match : piste « plus fort mais plus lent » laissée ouverte.
- Non testé : TAILLE_TT 1024 vs 2048 (coût de copie COW), razoring prof 2-3.

## Suite possible

Phase 2 compilo sur le gap résiduel `acc_apres` (2,0×) — le repro étalon
`repro-nnue.tom` est prêt des deux côtés ; nouveaux réglages seulement sur
feu vert de Thomas, avec la même règle temps-mur + match.
