# BUG backend natif (branche perf/backend-natif @ e76e89f) — repro

Constat fait pendant le chantier moteur Candide-NNUE (24 déc. 2026) : le
backend `--backend native` de tomc produit des binaires qui plantent de
façon **non déterministe** sur des programmes pourtant stables en `--backend
c11` (même source TOM). Le moteur Candide-NNUE sert de test de non-régression
du compilateur (brief) : il détecte ce bug.

## Repro minimal (100 % de plantage en natif, 0 % en c11)

Programme `repro.tom` (à placer à la racine d'un projet pour résoudre
`import plateau`, ici le projet candide-nnue) :

```toml
import plateau

def pause():
    let _r = stdin_read_line()

def main() -> Int:
    let _r0 = stdout_write("etape 0\n")
    pause()
    let mut i = 0
    while i < 200:
        let mots = plateau.decouper("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1")
        i = i + 1
    let _r1 = stdout_write("etape 1 ok\n")
    pause()
    return 0
```

Commandes :

```sh
tomc build repro.tom --backend native -o repro-n.exe   # puis : printf '\n\n' | ./repro-n.exe
tomc build repro.tom -o repro-c.exe                     # puis : printf '\n\n' | ./repro-c.exe
```

Résultats mesurés (12 runs chacun) : natif 12/12 exit 127 sans sortie ;
c11 12/12 exit 0 avec les deux lignes.

## Localisation observée

- Avec des `pause()` (stdin_read_line vide stdout) entre les étapes, le point
  de crash **varie selon les runs** (après « etape 0 », après « etape 2 »,
  après « etape 3 ») : signature d'une corruption mémoire dont l'effet dépend
  du layout du tas.
- `decouper` (plateau.tom) combine : `byte_len`/`byte_at`, `concat` octet par
  octet, `string_from_bytes([int_to_uint(...)])` (littéral tableau 1 élément
  passé en argument), `array_push[String]`, `unwrap_or_result` générique.
- Testées isolément en natif, chacune passe (6/6) : boucle `concat` seule,
  `string_from_bytes` sur littéral tableau seule, `array_push[String]` seule,
  court-circuit de `or` avec `byte_at` hors bornes évité. Le plantage
  n'apparaît qu'avec la combinaison complète de `decouper`.
- Le moteur complet (plateau+coups+nnue+recherche+main) en natif : plantages
  non déterministes (~30-50 % des runs, exit 127, sortie perdue car buffer
  stdout non vidée) ; en c11 : 10/10 runs stables, toutes les portes vertes.

## Hypothèse

Bug de génération de code du backend natif (gestion mémoire : retain/release,
tableaux temporaires, ou chaînes) sur Windows x64. À investiguer par le
chantier perf/backend-natif. Le backend c11 (zig cc -O2) est stable et
conforme sur les mêmes sources : toutes les mesures du rapport moteur sont
faites en c11 tant que ce bug n'est pas corrigé.

## Addendum (24 déc. 2026, soir) — deux bugs distincts, bug heap localisé

La session compilo « TOMC native backend perf » (worktree tomc-perf) a
root-causé et corrigé un **premier bug** : sondage de pile manquant dans le
prologue du backend natif pour les cadres > 4 088 o sous Windows (le `call`
empile l'adresse de retour à [RSP-8] sous le bas du cadre non sondé → page de
garde sautée selon l'ASLR → `0xC0000005` intermittent). Correctif commit
`5cd1523` (branche `perf/appels`), validé sur ses reproductibles.

**Ce correctif ne corrige pas le présent repro.** Validation de bout en bout
faite ici avec tomc `5cd1523` rebuildé dans un worktree détaché isolé :
repro « decouper ×200 » toujours 0/12 stable en natif (12/12 en c11), et le
moteur complet buildé en natif plante aussi (evals, verif, go : 5/5 crash ;
perft 4 : 2/5 OK avec résultat exact 197 281).

**Code d'arrêt exact (python subprocess) : `0xC0000374` =
STATUS_HEAP_CORRUPTION** — ni `0xC0000005` (access violation), ni `0xC00000FD`
(stack overflow). C'est un **second bug, distinct** : corruption du tas dans le
codegen natif.

**Localisation par minimisation** (repros standalone `tmp/mini*.tom`, tomc
`5cd1523`, rates sur 5 runs natifs, c11 toujours stable) :
- repro minimal déterministe (5/5 crash) : `let r = string_from_bytes([int_to_uint(97)])`
  puis `cur = unwrap_or_result[String, ParseError](r, "")` dans une boucle ;
- contrôles **stables** (5/5) : `match` direct sur le résultat de
  `string_from_bytes` ; `unwrap_or_result` sur littéral `Ok("x")` ; fonction
  TOM `g() -> Result[String, ParseError]` puis `unwrap_or_result` ;
- **crash** (5/5) : `string_from_bytes` passé par une identité `id()` puis
  `unwrap_or_result` ; sans `concat`, sans `array_push`, avec constante au lieu
  de `byte_at`, avec littéral tableau pré-lié — tous crashent encore.

Hypothèse transmise à la session compilo (investigation en cours, prioritaire) :
le codegen natif de l'appel au builtin runtime C `string_from_bytes` lit mal la
struct `Result[String, ParseError]` retournée par l'ABI C (pointeur / longueur /
refcount garbage) — cohérent avec les observations débogueur de la session
(malloc géant → OOM sous débogueur, crash silencieux sinon) et avec les
contrôles (littéraux de chaîne immortels stables, `match` qui emprunte sans
retain/release stable, `unwrap_or_result` qui retain/release le payload →
corruption du tas). Le backend C11 reste la référence pour toutes les mesures
tant que ce bug n'est pas corrigé.

**Résolution (24 déc. 2026, soir)** : root-cause trouvée par la session compilo
dans `compiler/ir/ir.c` (émetteur IR commun, pas nativegen.c) — après tout appel
`@builtin.*`, l'IR libérait les arguments alors que les ops 0.6 `tom_op_*`
transfèrent le retain de l'argument au résultat emprunté (discipline c11) ;
ops concernées : unwrap_or_option/result (arg0 + arg1), filter_option,
map_result/flat_map_result (Err), map_error_result (Ok). Correctif `4cff565`
(branche `perf/appels`, `ir.c` uniquement). **Validation de bout en bout sur le
moteur** (worktree détaché isolé, tomc rebuildé) : repro decouper ×200 12/12
stable ; moteur natif complet stable ×5 runs avec portes exactes (evals
42/-240/204/152/-57/128, perft 4 = 197 281, verif écart 0, go depth 4 et
movetime stables) — plus aucun 0xC0000374. **Le backend natif est désormais
utilisable sur ce moteur** ; il reste ~3× plus lent que le c11 (bench 3 :
1 285-1 924 n/s vs 4 169-4 822 n/s), la perf native reste le chantier ouvert.
L'hypothèse « struct Result mal lue à la sortie de l'appel C » ci-dessus est
infirmée par cette root-cause.
