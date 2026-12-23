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
