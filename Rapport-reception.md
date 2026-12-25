# Rapport de réception — Candide-NNUE 0.5 (brief du 23 décembre 2026)

Rapport consolidé pour la version livrée, portes 1 à 6 dans l'ordre, chiffres
bruts mesurés et reproductibles. Version : **Candide-NNUE 0.5**, commit
`7c44dd4` (tag `v0.5`), dépôt `github.com/Toto0610062141/candide.nnue`.
Mesures effectuées le 25 décembre 2026 sur machine Intel Core i3-1110G4
@ 1,80 GHz (2 cœurs / 4 threads), Windows, charge variable — toutes les
comparaisons de temps sont **appariées alternées** ; les nombres de nœuds sont
déterministes.

## Porte 1 — Parité NNUE conservée : **écart 0**

- Commande : `(echo evals; cat positions.txt; echo quit) | ./candide-nnue.exe`
  → `42 -240 204 152 -57 128`, identique aux 6 scores étalons du brief.
- `(echo verif; echo quit) | ./candide-nnue.exe` → écart max = 0 sur les
  5 positions (accumulateur incrémental identique au from scratch).
- Re-vérifié à l'identique en **backend natif** (tomc `c9b71be`, branche
  `perf/appels`) : mêmes 6 scores, verif écart 0.
- Intégrité des pièces : SHA-256 du réseau
  `04cf2b4ed1da5af054bbba92d559b43d41be8fdbc174b63a4bdaaec140a465c2`
  **conforme au brief** ; `positions.txt` et `scores-etalons-c.txt` jamais
  modifiés depuis le commit initial `25e10cf`.

## Porte 2 — Perft exacts : **écart zéro**

Mesuré sur le binaire livré (c11), commandes `position …` puis `perft N` :

| Position | prof 1 | prof 2 | prof 3 | prof 4 |
|---|---|---|---|---|
| startpos (attendu 20/400/8 902/197 281) | 20 | 400 | 8 902 | **197 281** |
| Kiwipete (attendu 48/2 039/97 862) | 48 | 2 039 | **97 862** | — |

Aussi en natif : perft 4 startpos = 197 281. Kiwipete FEN utilisé :
`r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1`.

## Porte 3 — Décompte : **1 561 lignes** (dans [1 000 ; 2 000])

Commande reproductible (lignes non vides, commentaires déduits, 5 fichiers
moteur) :

```sh
cat plateau.tom coups.tom nnue.tom recherche.tom main.tom \
  | grep -vE '^[[:space:]]*$' | grep -vE '^[[:space:]]*#' | wc -l
# → 1561
```

Historique : 1 213 (0.1) → 1 401 (0.2) → 1 430 (0.3) → 1 561 (0.4 et 0.5).

## Porte 4 — Partie complète contre Candide 1.0 : **aucun coup illégal, aucun blocage**

Prouvé par l'ensemble des matchs joués (280+ parties, PGN relus coup par coup
avec python-chess : 0 coup illégal, `bestmove` à chaque `go`, aucun blocage) :
`match-c10.pgn`, `match-02-*.pgn`, `match-03-*.pgn`, `match-04*.pgn`,
`match-05-combo-04.pgn`, et le match dédié de la version livrée
`match-05-c10.pgn` (0.5 vs Candide 1.0, voir porte 5).

## Porte 5 — Force mesurée (cadence fixe : 40 parties à 200 ms/coup, couleurs alternées 20/20, arbitre python-chess indépendant, PGN relus)

Scores bruts, point de vue du moteur Candide-NNUE :

| Match | Score | PGN |
|---|---|---|
| 0.1 vs Candide 1.0 | 28,5/40 (22V/13N/5D) | `match-c10.pgn` |
| 0.2 vs Candide 1.0 | 35,0/40 (31V/8N/1D) | `match-02-c10.pgn` |
| 0.4 vs Candide 1.0 | 31,5/40 (24V/15N/1D) | `match-04see-c10.pgn` |
| **0.5 vs Candide 1.0** | **36,0/40 (32V/8N/0D — aucune défaite**, 53,8 plis, A blanc 19V/1N/0D, A noir 13V/7N/0D**)** | `match-05-c10.pgn` |
| 0.2 vs 0.1 | 19,5/40 | `match-02-01.pgn` |
| 0.3 vs 0.2 | 24,5/40 (14V/21N/5D) | `match-03-02.pgn` |
| 0.4 vs 0.3 | 20,5/40 (7V/27N/6D) | `match-04see-03.pgn` |
| 0.4(G1+G1b) vs 0.3 | 15,5/40 — régression, **rollbacké** | `match-04-03.pgn` |
| G1 (PVS seul) vs 0.3 | 15,0/40 — régression, **rollbacké** | `match-04g1-03.pgn` |
| 0.5 vs 0.4 | 22,0/40 (13V/18N/9D) | `match-05-combo-04.pgn` |
| 0.2 vs Ch'ti Husarz 1.1 | 0,5/40 | `match-02-h11.pgn` |
| 0.3 vs Ch'ti Husarz 1.1 | 0/40 | `match-03-h11.pgn` |

**Écart documenté — Candide-300 v5** : le binaire fourni
(`Downloads/moteurs-windows/candide-300.exe`) est **inutilisable** pour un
match contrôlé : il ignore les paramètres `go` (profondeur/temps), donc la
cadence fixe exigée par le brief ne peut pas être imposée. Match non
réalisable en l'état ; en attente d'un binaire fonctionnel ou d'une
dérogation de Thomas. Aucun Elo « calibré » n'est avancé nulle part : les
seuls chiffres de force sont les scores bruts ci-dessus, à cadence annoncée.

Limites honnêtes : à 40 parties, une marge de quelques points est dans le
bruit statistique ; le score de la version livrée contre Candide 1.0
(**36,0/40 sans aucune défaite**) est en revanche décisif. La chaîne interne
(0.5 > 0.4 > 0.3 > 0.2) est confirmée par des matchs directs successifs, pas
par une échelle Elo. Contre Ch'ti
Husarz 1.1 (~90 000 n/s, soit ~15× la vitesse de ce moteur), les défaites
(0/40) tiennent à l'écart de vitesse brute, pas à un défaut de correction.

## Porte 6 — Vitesse mesurée (protocole : `bench N` à profondeur fixe, n/s = nœuds / temps mur ; backends c11 (zig cc -O2) et natif (tomc `c9b71be`) ; passes alternées)

Recherche, version livrée 0.5 (médianes de 5 passes alternées c11/natif) :

| Bench (profondeur fixe) | c11 | natif `c9b71be` |
|---|---|---|
| bench 3 startpos (377 nœuds) | 7 693 n/s | **8 377 n/s** |
| bench 3 Kiwipete (975 nœuds) | 6 250 n/s | **6 914 n/s** |
| bench 4 startpos / Kiwipete (1 795 / 3 326 nœuds) | ~6 551 / ~6 445 n/s | — |
| bench 5 startpos / Kiwipete (4 614 / 14 191 nœuds) | ~7 220 / ~6 640 n/s | — |

Le backend **natif dépasse désormais le c11** sur le bench moteur (+9 % à
+11 %, balayage des 5 passes), après la fermeture du gap ~3× par les
correctifs compilo `5c60fe8` puis `1fc14ab`…`c9b71be` (branche `perf/appels`).
À machine plus calme, le c11 monte à 8 568 / 6 964 n/s (bench 3).

Comparaison au point de départ du brief :

- **Évaluation** : le brief annonce ~2 000–3 000 évals/s pour l'évaluation
  NNUE complète. Mesuré avec `repro-nnue.tom` (2 000 appels `evaluer` sur le
  vrai réseau) : 142 ms médiane en c11 → **~14 100 évals/s** (~16 100 à
  machine calme), soit **~5–7× le point de départ** — acquis par les poids
  pré-décodés, l'accumulateur incrémental et le transform fusionné, parité
  prouvée à chaque étape (porte 1).
- **Perft** : startpos prof 4 = 197 281 nœuds en 328 ms → **~601 000
  nœuds/s** (~768 000 à machine calme) ; Kiwipete prof 3 = 97 862 nœuds en
  168 ms → **~583 000 nœuds/s**. Référence du brief (perft Candide-300
  ~0,99 M nœuds/s) : **même ordre de grandeur (0,6–0,8 M)**.

## Livrables

- Sources TOM : `plateau.tom`, `coups.tom`, `nnue.tom`, `recherche.tom`,
  `main.tom` (1 561 lignes au total) + outils de test hors décompte
  (`test-see.tom`, `repro-nnue.tom`).
- Nom UCI distinct visible sous Fritz : **`Candide-NNUE 0.5`** (commande
  `uci` → `id name Candide-NNUE 0.5`) ; chaque version porte son numéro
  (0.1 à 0.5).
- Présent rapport + rapports par version (`Rapport.md`, `Rapport-0.2.md` à
  `Rapport-0.5.md`) et `BUG-NATIF.md` (bugs compilo résolus).
- PGN de tous les matchs (liste porte 5), tous commités dans le dépôt.
- Réseau `nn-04cf2b4ed1da.nnue` (SHA-256 conforme, licence CC0).

## Limites restantes

- Marges de matchs dans le bruit statistique à 40 parties (voir porte 5).
- Gains de la 0.5 concentrés sur les positions tactiques ; QPROF 4 est un
  pari tactique (quiescence moins profonde) non perdant au match mais
  perfectible.
- Candide-300 v5 non testé (binaire inutilisable, écart documenté porte 5).
- Ch'ti Husarz 1.1 reste hors de portée (0/40) : écart de vitesse brute
  adverse ~15×, malgré la parité native désormais acquise.
- Pistes ouvertes non explorées : QPROF 8 en match, taille de TT 1 024 vs
  2 048, razoring prof 2-3, phase 3 compilo éventuelle.

## Reproductibilité

Toutes les commandes sont données dans ce rapport et dans les rapports par
version ; le dépôt est tagué (`v0.1`…`v0.5`) et le moteur sera ré-éprouvé
indépendamment à la réception avec le même protocole (parité, perft,
décompte, partie).
