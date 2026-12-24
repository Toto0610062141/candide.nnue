# Candide-NNUE 0.4 — Rapport du chantier de nuit autonome (25 déc. 2026)

Chantier mené en autonomie nocturne après publication de la v0.3, sur mandat
explicite de Thomas (« sois autonome sur les choix d'opti »). Règle de
décision établie en cours de route, après une régression mesurée :

> **Une optimisation ne se garde que si elle gagne en TEMPS MUR aux
> profondeurs jouables (3-6 en 200 ms/coup), pas seulement en nombre de
> nœuds.** Le compte de nœuds ne prédit pas la force.

Toutes les mesures sont appariées (mêmes commandes, binaires alternés) sur la
machine habituelle (i3-1110G4, 2 cœurs, charge variable — d'où l'usage des
nombres de nœuds ET du temps mur). Matchs : 40 parties à 200 ms/coup, couleurs
alternées, arbitre python-chess, PGN relus (0 coup illégal partout).

## Résultats des expériences (ordre chronologique)

| Étape | Idée | Nœuds (bench) | Temps mur | Match vs 0.3 | Verdict |
|---|---|---|---|---|---|
| G1 | PVS (fenêtres nulles) | Kiwipete b3 : 2752 → 1094 (-60 %) | b3 Kiwipete 560 → 282 ms (×2 plus rapide) | **15,0/40 (perdu)** | **rollbacké** |
| G1b | re-recherche LMR 3 temps | startpos b6 : 18024 → 12406 (-31 %) | b6 startpos -17 %, mais b5 startpos +9 % (pire) | (avec G1 : 15,5/40, perdu) | **rollbacké** |
| G2 | history heuristic | aucun gain même à prof 5 (-2 % / +0,06 % = bruit) | surcoût par nœud | non testé | **rollbacké** |
| G3 | SEE en quiescence | Kiwipete b3 : 2752 → 1572 (-43 %), b5 : 23054 → 17220 (-25 %) | **partout en baisse** (b3 Kiwipete 529 → 310 ms ; b5 4347 → 3470 ms) | **20,5/40 (gagné)** | **GARDÉ** |

Détail des mesures dans les messages de commit (`75ad18c`, `ba18a09`,
`a9fce1c`, `6156222`, `1e24f2c`, `519eaed`).

## Matchs de la nuit

| Match | Score (point de vue de A) | Commentaire |
|---|---|---|
| 0.3 vs Husarz 1.1 | **0/40** (40 mats, 69,2 plis) | l'écart de vitesse brute (~90 000 n/s contre ~5 000) domine tout ; référence 0.2 : 0,5/40 |
| 0.4 (G1+G1b) vs 0.3 | **15,5/40** (3V/25N/12D) | régression malgré -60 % de nœuds → leçon sur le temps mur |
| G1 seul vs 0.3 | **15,0/40** (3V/24N/13D) | PVS seul perd aussi → rollback de G1 |
| SEE vs 0.3 | **20,5/40** (7V/27N/6D, 94,6 plis) | avantage mince (dans le bruit à 40 parties) mais cohérent avec les benchs → **SEE gardé** |
| SEE vs Candide 1.0 | **31,5/40** (24V/15N/1D, 59,8 plis, 0 illégal) | victoire nette ; références : 0.1 = 28,5/40, 0.2 = 35,0/40 — écarts non monotones dans le bruit sur un adversaire saturé, l'échelle fiable reste les matchs internes |

## Bug trouvé et corrigé pendant le chantier

Off-by-one dans la négociation arrière du SEE (une étape de trop dans le
repli de l'algorithme swap) : détecté par traçage manuel sur un cas concret
(pion prend pion défendu : échange nul attendu, +100 obtenu), puis prouvé par
**tests unitaires** (`test-see.tom`, 4 positions étalons, toutes vertes :
0 / -800 / +100 / -400). La version boguée changeait les meilleurs coups et
augmentait les nœuds à prof 5 ; la version corrigée les préserve et réduit
partout. Leçon : **tout algorithme d'évaluation doit avoir ses tests
unitaires avant d'être mesuré en bench**.

## État des lieux à la fin de la nuit

- Arbre de travail = v0.3 + SEE (G3) : **SEE gardé** (match 20,5/40 vs 0.3 +
  benchs favorables partout) ; `NOM_MOTEUR` = « Candide-NNUE 0.4 ».
  Push + tag v0.4 **soumis au feu vert de Thomas** (jamais de push sans son go).
- G1, G1b, G2 : mesurés puis rollbackés (régressions ou absence de gain).
- Décompte : 1 430 lignes (v0.3) → 1 560 avec SEE (budget 2 000).
- Le backend natif de tomc est **fonctionnel** sur le moteur (bugs `5cd1523`
  et `4cff565` résolus et validés de bout en bout, portes 1-2 exactes en
  natif) ; il reste ~3× plus lent que le c11, gap concentré dans le chemin
  d'évaluation NNUE — piste ouverte côté session compilo.
- Conclusion honnête : contre un adversaire ~20× plus rapide (Husarz), seuls
  les gains de **vitesse par nœud** (chantier compilo) peuvent changer le
  résultat ; les gains algorithmiques paient contre des adversaires de force
  comparable (0.3 bat 0.2 : 24,5/40) mais pas contre Husarz (0/40).
