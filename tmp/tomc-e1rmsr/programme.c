/* Produit par tomc 0.5 (backend C11). Ne pas modifier : régénérer depuis le source TOM. */
/* TOM runtime 0.3 — inclus dans chaque programme C produit par tomc.
 * C11 standard ; aucune dépendance hors bibliothèque C et libm.
 * Sémantique : OD-001/053 (dépassement vérifié), OD-002 (division),
 * OD-040 (code de sortie), OD-058 (prélude), OD-010 (pas de GC en 0.1).
 * Erreur d'exécution : message sur stderr avec position, code de sortie 101.
 * Épuisement de la pile (POSIX) : TOM-RUN-007, code 101, sans position. */
#ifndef TOM_RUNTIME_H
#define TOM_RUNTIME_H

#if (defined(__unix__) || defined(__APPLE__)) && !defined(TOM_RT_NO_STACK_GUARD)
#define TOM_RT_STACK_GUARD 1
#if !defined(_XOPEN_SOURCE) && !defined(__APPLE__)
#define _XOPEN_SOURCE 700
#endif
#endif

#include <dirent.h>
#include <errno.h>
#include <stddef.h>
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#ifdef TOM_RT_STACK_GUARD
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

/* mkdir portable : Windows ne connaît que _mkdir(chemin), sans mode. */
#ifdef _WIN32
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#define tom_rt_mkdir(p) _mkdir(p)
#else
#define tom_rt_mkdir(p) mkdir((p), 0777)
#endif

#define TOM_RT_EXIT_RUNTIME_ERROR 101

typedef uint8_t tom_unit;
#define TOM_UNIT ((tom_unit)0)

/* ---- Chaînes et tableaux à comptage de références (0.3, DR-06) ----
 * tom_str : pointeur vers un en-tête { compteur, longueur } suivi des
 * données UTF-8 (sans terminateur imposé, un octet nul est ajouté par
 * commodité après les données). Les littéraux sont immortels (compteur
 * TOM_REF_IMMORTAL, jamais libérés) ; les chaînes produites ont un
 * compteur à 1, détenu par le temporaire qui les reçoit. tom_str_retain /
 * tom_str_release partagent et libèrent (voir docs/COMPILER.md). */
#define TOM_REF_IMMORTAL ((size_t)-1)

/* Déclaration anticipée (tom_arr_at émet TOM-RUN-008) ; la définition
 * suit plus bas, après les types du prélude. */
static _Noreturn void tom_rt_fail(const char *code, int line, int col, const char *fmt, ...);

typedef struct tom_str_hdr {
    size_t ref;
    int64_t len;
    char data[];
} *tom_str;

/* Littéral : objet statique en lecture seule, une seule fois par
 * occurrence, sans allocation. Le compteur immortel garantit que
 * retain/release n'écrivent jamais dedans. */
#ifdef __GNUC__
#define TOM_STR(lit, n) (__extension__({ static const struct { size_t ref; int64_t len; char data[sizeof(lit)]; } \
    tom_s = { TOM_REF_IMMORTAL, (int64_t)(n), lit }; (tom_str)(void *)&tom_s; }))
#else
#define TOM_STR(lit, n) tom_str_lit((lit), (n))
#endif

static void tom_rt_oom(void) {
    fputs("tom: mémoire insuffisante\n", stderr);
    exit(TOM_RT_EXIT_RUNTIME_ERROR);
}

static tom_str tom_str_alloc(int64_t n) {
    tom_str s = malloc(sizeof(struct tom_str_hdr) + (size_t)n + 1);
    if (!s) tom_rt_oom();
    s->ref = 1;
    s->len = n;
    s->data[n] = '\0';
    return s;
}

/* Littéral immortel : copie des données, compteur spécial, jamais libéré. */
static tom_str tom_str_lit(const char *lit, size_t n) {
    tom_str s = tom_str_alloc((int64_t)n);
    s->ref = TOM_REF_IMMORTAL;
    if (n > 0) memcpy(s->data, lit, n);
    return s;
}

static inline tom_str tom_str_retain(tom_str s) {
    if (s && s->ref != TOM_REF_IMMORTAL) s->ref++;
    return s;
}

static inline void tom_str_release(tom_str s) {
    if (s && s->ref != TOM_REF_IMMORTAL && --s->ref == 0) free(s);
}

/* ---- Tableaux Array[T] (0.3, DR-06) ----
 * tom_arr : pointeur vers un en-tête { compteur, longueur, capacité,
 * taille d'élément, fonctions de retain/release d'un élément } suivi des
 * éléments. Les fonctions de retain/release d'élément sont fournies par
 * le code produit (une par type élément) ; NULL pour les types sans
 * composante à compteur. Sémantique de valeur par copie à l'écriture :
 * tom_arr_detach remplace le tableau partagé par une copie privée. */
typedef struct tom_arr_hdr {
    size_t ref;
    int64_t len;
    int64_t cap;
    size_t elem_size;
    void (*retain_elem)(void *);
    void (*release_elem)(void *);
    char data[];
} *tom_arr;

static tom_arr tom_arr_new(int64_t len, size_t elem_size, void (*retain)(void *),
                           void (*release)(void *)) {
    tom_arr a = malloc(sizeof(struct tom_arr_hdr) + elem_size * (size_t)(len > 0 ? len : 0));
    if (!a) tom_rt_oom();
    a->ref = 1;
    a->len = len;
    a->cap = len;
    a->elem_size = elem_size;
    a->retain_elem = retain;
    a->release_elem = release;
    return a;
}

static inline int64_t tom_arr_len(tom_arr a) { return a ? a->len : 0; }

static inline tom_arr tom_arr_retain(tom_arr a) {
    if (a && a->ref != TOM_REF_IMMORTAL) a->ref++;
    return a;
}

static inline void tom_arr_release(tom_arr a) {
    if (!a || a->ref == TOM_REF_IMMORTAL || --a->ref != 0) return;
    if (a->release_elem)
        for (int64_t i = 0; i < a->len; i++)
            a->release_elem(a->data + (size_t)i * a->elem_size);
    free(a);
}

/* Copie à l'écriture : si le tableau est partagé (compteur > 1), le
 * remplace par une copie privée (éléments partagés par retain) et
 * libère la part de l'ancien. Sinon, ne fait rien. */
static inline void tom_arr_detach(tom_arr *slot) {
    tom_arr a = *slot;
    if (!a || a->ref <= 1) return;
    tom_arr n = tom_arr_new(a->cap, a->elem_size, a->retain_elem, a->release_elem);
    n->len = a->len;
    if (a->len > 0) memcpy(n->data, a->data, (size_t)a->len * a->elem_size);
    if (n->retain_elem)
        for (int64_t i = 0; i < n->len; i++)
            n->retain_elem(n->data + (size_t)i * n->elem_size);
    a->ref--;
    *slot = n;
}

/* array_push : rend un NOUVEAU tableau égal à a suivi de l'élément ; a
 * n'est pas modifié (sémantique de valeur). */
static tom_arr tom_arr_push(tom_arr a, const void *elem) {
    int64_t len = a ? a->len : 0;
    size_t es = a ? a->elem_size : 0;
    tom_arr n = tom_arr_new(len + 1, es, a ? a->retain_elem : NULL,
                            a ? a->release_elem : NULL);
    if (len > 0) memcpy(n->data, a->data, (size_t)len * es);
    if (n->retain_elem)
        for (int64_t i = 0; i < len; i++)
            n->retain_elem(n->data + (size_t)i * es);
    if (es > 0) memcpy(n->data + (size_t)len * es, elem, es);
    if (n->retain_elem) n->retain_elem(n->data + (size_t)len * es);
    return n;
}

/* array_push avec transfert de propriété (1.0) : comme tom_arr_push,
 * mais consomme UNE référence de « a » (celle de l'appelant). Si « a »
 * n'a qu'un seul propriétaire (ref == 1), la croissance se fait en
 * place, avec doublement de la capacité : le patron accumulateur
 * « x = array_push(x, e) » devient amorti O(1) au lieu de copier tout
 * le tableau à chaque ajout (et de fuir chaque copie intermédiaire,
 * les temporaires n'étant jamais libérés par le code produit).
 * Sinon, copie comme tom_arr_push, puis libération de la référence
 * transférée. Le résultat possède la référence consommée. */
static tom_arr tom_arr_push_owned(tom_arr a, const void *elem) {
    if (a && a->ref == 1) {
        if (a->len == a->cap) {
            int64_t ncap = a->cap > 0 ? a->cap * 2 : 8;
            tom_arr n = malloc(sizeof(struct tom_arr_hdr) + a->elem_size * (size_t)ncap);
            if (!n) tom_rt_oom();
            *n = *a;
            n->cap = ncap;
            if (a->len > 0) memcpy(n->data, a->data, (size_t)a->len * a->elem_size);
            free(a);
            a = n;
        }
        if (a->elem_size > 0)
            memcpy(a->data + (size_t)a->len * a->elem_size, elem, a->elem_size);
        if (a->retain_elem) a->retain_elem(a->data + (size_t)a->len * a->elem_size);
        a->len++;
        return a;
    }
    tom_arr r = tom_arr_push(a, elem);
    tom_arr_release(a);
    return r;
}

/* Élément vérifié : hors bornes -> TOM-RUN-008, code 101. */
static inline void *tom_arr_at(tom_arr a, int64_t i, int l, int c) {
    int64_t len = a ? a->len : 0;
    if (i < 0 || i >= len)
        tom_rt_fail("TOM-RUN-008", l, c, "indice %" PRId64 " hors bornes (longueur %" PRId64 ")",
                    i, len);
    return a->data + (size_t)i * a->elem_size;
}

/* Erreurs opaques (OD-065). Codes : errno, -1 fin de fichier, -2 ligne non UTF-8. */
typedef struct { int code; } tom_ioerror;
typedef struct { int code; } tom_parseerror;

/* Option et Result produits par le prélude ; tomc génère les autres
 * structures avec la même disposition (some/ok, value, error). */
typedef struct { bool ok; tom_unit value; tom_ioerror error; } tom_res__unit__ioerror;
typedef struct { bool ok; tom_str value; tom_ioerror error; } tom_res__str__ioerror;
typedef struct { bool ok; int64_t value; tom_parseerror error; } tom_res__int__parseerror;
typedef struct { bool ok; double value; tom_parseerror error; } tom_res__float__parseerror;
/* Résultats des primitives 0.5 : mêmes disposition et mangling
 * (res__arr__uint__ioerror, res__str__parseerror) que les types générés. */
typedef struct { bool ok; tom_arr value; tom_ioerror error; } tom_res__arr__uint__ioerror;
typedef struct { bool ok; tom_arr value; tom_ioerror error; } tom_res__arr__str__ioerror;
typedef struct { bool ok; tom_str value; tom_parseerror error; } tom_res__str__parseerror;
typedef struct { bool some; tom_str value; } tom_opt__str;

static const char *tom_rt_file = "<source>";
static int tom_rt_argc;
static char **tom_rt_argv;
static uint64_t tom_rt_rng;

static _Noreturn void tom_rt_fail(const char *code, int line, int col, const char *fmt, ...);

#include <stdarg.h>
static _Noreturn void tom_rt_fail(const char *code, int line, int col, const char *fmt, ...) {
    fflush(stdout);
    fprintf(stderr, "%s:%d:%d: erreur d'exécution[%s]: ", tom_rt_file, line, col, code);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(TOM_RT_EXIT_RUNTIME_ERROR);
}

static _Noreturn void tom_rt_unreachable(int line, int col) {
    tom_rt_fail("TOM-RUN-005", line, col, "fin de fonction atteinte sans return (erreur interne)");
}

/* ---- Int : arithmétique vérifiée (C11 pur, sans extension) ---- */

static inline int64_t tom_add_i64(int64_t a, int64_t b, int l, int c) {
    if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b))
        tom_rt_fail("TOM-RUN-001", l, c, "dépassement de Int dans %" PRId64 " + %" PRId64, a, b);
    return a + b;
}

static inline int64_t tom_sub_i64(int64_t a, int64_t b, int l, int c) {
    if ((b < 0 && a > INT64_MAX + b) || (b > 0 && a < INT64_MIN + b))
        tom_rt_fail("TOM-RUN-001", l, c, "dépassement de Int dans %" PRId64 " - %" PRId64, a, b);
    return a - b;
}

static inline int64_t tom_mul_i64(int64_t a, int64_t b, int l, int c) {
    bool ovf;
    if (a == 0 || b == 0) ovf = false;
    else if (a > 0) ovf = b > 0 ? a > INT64_MAX / b : b < INT64_MIN / a;
    else ovf = b > 0 ? a < INT64_MIN / b : (a != 0 && b < INT64_MAX / a);
    if (ovf)
        tom_rt_fail("TOM-RUN-001", l, c, "dépassement de Int dans %" PRId64 " * %" PRId64, a, b);
    return a * b;
}

static inline int64_t tom_div_i64(int64_t a, int64_t b, int l, int c) {
    if (b == 0) tom_rt_fail("TOM-RUN-002", l, c, "division entière par zéro");
    if (a == INT64_MIN && b == -1)
        tom_rt_fail("TOM-RUN-001", l, c, "dépassement de Int dans %" PRId64 " / -1", a);
    return a / b; /* C11 : troncature vers zéro (OD-002) */
}

static inline int64_t tom_mod_i64(int64_t a, int64_t b, int l, int c) {
    if (b == 0) tom_rt_fail("TOM-RUN-002", l, c, "reste d'une division entière par zéro");
    if (b == -1) return 0; /* évite INT64_MIN % -1, indéfini en C ; le reste vaut 0 */
    return a % b;          /* C11 : signe du dividende (OD-002) */
}

static inline int64_t tom_neg_i64(int64_t a, int l, int c) {
    if (a == INT64_MIN) tom_rt_fail("TOM-RUN-001", l, c, "dépassement de Int dans -(%" PRId64 ")", a);
    return -a;
}

/* ---- UInt ---- */

static inline uint64_t tom_add_u64(uint64_t a, uint64_t b, int l, int c) {
    if (a > UINT64_MAX - b)
        tom_rt_fail("TOM-RUN-001", l, c, "dépassement de UInt dans %" PRIu64 " + %" PRIu64, a, b);
    return a + b;
}

static inline uint64_t tom_sub_u64(uint64_t a, uint64_t b, int l, int c) {
    if (b > a)
        tom_rt_fail("TOM-RUN-001", l, c, "dépassement de UInt dans %" PRIu64 " - %" PRIu64, a, b);
    return a - b;
}

static inline uint64_t tom_mul_u64(uint64_t a, uint64_t b, int l, int c) {
    if (a != 0 && b > UINT64_MAX / a)
        tom_rt_fail("TOM-RUN-001", l, c, "dépassement de UInt dans %" PRIu64 " * %" PRIu64, a, b);
    return a * b;
}

static inline uint64_t tom_div_u64(uint64_t a, uint64_t b, int l, int c) {
    if (b == 0) tom_rt_fail("TOM-RUN-002", l, c, "division entière par zéro");
    return a / b;
}

static inline uint64_t tom_mod_u64(uint64_t a, uint64_t b, int l, int c) {
    if (b == 0) tom_rt_fail("TOM-RUN-002", l, c, "reste d'une division entière par zéro");
    return a % b;
}

/* ---- String ---- */

static inline bool tom_str_eq(tom_str a, tom_str b) {
    if (a == b) return true;
    if (!a || !b) return false;
    return a->len == b->len && (a->len == 0 || memcmp(a->data, b->data, (size_t)a->len) == 0);
}

/* ---- Prélude (OD-058) ---- */

static tom_str tom_b_to_string(int64_t v) {
    char buf[32];
    int n = snprintf(buf, sizeof buf, "%" PRId64, v);
    tom_str s = tom_str_alloc(n);
    memcpy(s->data, buf, (size_t)n);
    return s;
}

static tom_unit tom_b_assert(bool cond, tom_str msg, int l, int c) {
    if (!cond)
        tom_rt_fail("TOM-RUN-003", l, c, "assertion échouée : %.*s", (int)msg->len, msg->data);
    return TOM_UNIT;
}

static tom_res__unit__ioerror tom_b_stdout_write(tom_str s) {
    tom_res__unit__ioerror r = { .ok = true };
    if (s->len > 0 && fwrite(s->data, 1, (size_t)s->len, stdout) != (size_t)s->len) {
        r.ok = false;
        r.error.code = errno;
    }
    return r;
}

static bool tom_rt_utf8_valid(const unsigned char *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        unsigned char c = s[i];
        size_t k;
        uint32_t v, min;
        if (c < 0x80) { i++; continue; }
        if (c >= 0xC2 && c <= 0xDF) { k = 2; v = c & 0x1Fu; min = 0x80; }
        else if (c >= 0xE0 && c <= 0xEF) { k = 3; v = c & 0x0Fu; min = 0x800; }
        else if (c >= 0xF0 && c <= 0xF4) { k = 4; v = c & 0x07u; min = 0x10000; }
        else return false;
        if (i + k > n) return false;
        for (size_t j = 1; j < k; j++) {
            if ((s[i + j] & 0xC0) != 0x80) return false;
            v = (v << 6) | (s[i + j] & 0x3Fu);
        }
        if (v < min || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return false;
        i += k;
    }
    return true;
}

/* Lit une ligne de l'entrée standard, sans sa fin (LF ou CRLF). La sortie
 * standard est vidée d'abord, pour que l'invite soit visible. */
static tom_res__str__ioerror tom_b_stdin_read_line(void) {
    tom_res__str__ioerror r = { .ok = false };
    fflush(stdout);
    size_t cap = 64, n = 0;
    char *buf = malloc(cap); /* pas de GC en 0.1 (OD-010) */
    if (!buf) { r.error.code = ENOMEM; return r; }
    int c;
    bool any = false;
    while ((c = getchar()) != EOF) {
        any = true;
        if (c == '\n') break;
        if (n + 1 >= cap) {
            char *nb = realloc(buf, cap * 2);
            if (!nb) { free(buf); r.error.code = ENOMEM; return r; }
            buf = nb;
            cap *= 2;
        }
        buf[n++] = (char)c;
    }
    if (ferror(stdin)) { free(buf); r.error.code = errno ? errno : EIO; return r; }
    if (!any) { free(buf); r.error.code = -1; return r; } /* fin de fichier */
    if (n > 0 && buf[n - 1] == '\r') n--;
    if (!tom_rt_utf8_valid((const unsigned char *)buf, n)) { free(buf); r.error.code = -2; return r; }
    r.ok = true;
    r.value = tom_str_alloc((int64_t)n);
    if (n > 0) memcpy(r.value->data, buf, n);
    free(buf);
    return r;
}

/* [espaces] [+-] chiffres [espaces] ; hors plage de Int : erreur. */
static tom_res__int__parseerror tom_b_parse_int(tom_str s) {
    tom_res__int__parseerror r = { .ok = false };
    int64_t i = 0, n = s->len;
    while (i < n && (s->data[i] == ' ' || s->data[i] == '\t')) i++;
    while (n > i && (s->data[n - 1] == ' ' || s->data[n - 1] == '\t')) n--;
    bool neg = false;
    if (i < n && (s->data[i] == '+' || s->data[i] == '-')) neg = s->data[i++] == '-';
    if (i >= n) { r.error.code = 1; return r; }
    uint64_t v = 0, limit = neg ? (uint64_t)INT64_MAX + 1u : (uint64_t)INT64_MAX;
    for (; i < n; i++) {
        char c = s->data[i];
        if (c < '0' || c > '9') { r.error.code = 1; return r; }
        unsigned d = (unsigned)(c - '0');
        if (v > (limit - d) / 10) { r.error.code = 2; return r; } /* hors plage */
        v = v * 10 + d;
    }
    r.ok = true;
    r.value = neg ? (v == (uint64_t)INT64_MAX + 1u ? INT64_MIN : -(int64_t)v) : (int64_t)v;
    return r;
}

/* ---- Conversions et chaînes (DR-03, 0.2) ---- */

static inline double tom_b_int_to_float(int64_t v) { return (double)v; }

static inline int64_t tom_b_float_to_int(double v, int l, int c) {
    if (isnan(v))
        tom_rt_fail("TOM-RUN-009", l, c, "float_to_int : NaN n'a pas d'équivalent entier");
    if (isinf(v) || v >= 9223372036854775808.0 || v < -9223372036854775808.0)
        tom_rt_fail("TOM-RUN-009", l, c, "float_to_int : %g hors de la plage de Int", v);
    return (int64_t)v; /* troncature vers zéro, valeur vérifiée dans la plage */
}

static inline uint64_t tom_b_int_to_uint(int64_t v, int l, int c) {
    if (v < 0)
        tom_rt_fail("TOM-RUN-009", l, c, "int_to_uint : %" PRId64 " est négatif", v);
    return (uint64_t)v;
}

/* 1.3 (OD-097, FFI-C-06) : conversion vérifiée Int -> Byte ; hors de
 * [0, 255] : TOM-RUN-012. byte_to_int est totale (extension zéro). */
static inline uint8_t tom_b_int_to_byte(int64_t v, int l, int c) {
    if (v < 0 || v > 255)
        tom_rt_fail("TOM-RUN-012", l, c, "int_to_byte : %" PRId64 " hors de [0, 255]", v);
    return (uint8_t)v;
}

static inline int64_t tom_b_byte_to_int(uint8_t v) { return (int64_t)v; }

static inline int64_t tom_b_uint_to_int(uint64_t v, int l, int c) {
    if (v > (uint64_t)INT64_MAX)
        tom_rt_fail("TOM-RUN-009", l, c, "uint_to_int : %" PRIu64 " dépasse INT64_MAX", v);
    return (int64_t)v;
}

/* Plus courte représentation décimale qui relit la même valeur (DR-03) :
 * on essaie les précisions de 1 à 17 chiffres significatifs, la première
 * qui relit la même valeur gagne. %.17g relit toujours la même valeur. */
static tom_str tom_b_float_to_string(double v) {
    const char *special = NULL;
    if (isnan(v)) special = "nan";
    else if (isinf(v)) special = v > 0 ? "inf" : "-inf";
    if (special) {
        size_t n = strlen(special);
        tom_str s = tom_str_alloc((int64_t)n);
        memcpy(s->data, special, n);
        return s;
    }
    char buf[32];
    for (int prec = 1; prec <= 17; prec++) {
        int n = snprintf(buf, sizeof buf, "%.*g", prec, v);
        double back = strtod(buf, NULL);
        if (back == v && (signbit(back) != 0) == (signbit(v) != 0)) {
            tom_str s = tom_str_alloc(n);
            memcpy(s->data, buf, (size_t)n);
            return s;
        }
    }
    /* Inatteignable : %.17g relit toujours la même valeur. */
    fputs("tom: erreur interne dans float_to_string\n", stderr);
    exit(TOM_RT_EXIT_RUNTIME_ERROR);
}

static tom_str tom_b_uint_to_string(uint64_t v) {
    char buf[32];
    int n = snprintf(buf, sizeof buf, "%" PRIu64, v);
    tom_str s = tom_str_alloc(n);
    memcpy(s->data, buf, (size_t)n);
    return s;
}

static tom_str tom_b_bool_to_string(bool v) {
    const char *txt = v ? "true" : "false";
    size_t n = strlen(txt);
    tom_str s = tom_str_alloc((int64_t)n);
    memcpy(s->data, txt, n);
    return s;
}

static tom_str tom_b_concat(tom_str a, tom_str b) {
    if (a->len > INT64_MAX - b->len) {
        fputs("tom: mémoire insuffisante\n", stderr);
        exit(TOM_RT_EXIT_RUNTIME_ERROR);
    }
    int64_t n = a->len + b->len;
    tom_str s = tom_str_alloc(n);
    if (a->len > 0) memcpy(s->data, a->data, (size_t)a->len);
    if (b->len > 0) memcpy(s->data + a->len, b->data, (size_t)b->len);
    return s;
}

static inline int64_t tom_b_byte_len(tom_str s) { return s ? s->len : 0; }

/* ---- Fichiers, octets et horloge monotone (0.5, [prelude_0_5]) ----
 * Erreurs d'E/S : Result Err, code = errno (ou -2 si le contenu lu
 * n'est pas de l'UTF-8 valide, comme tom_b_stdin_read_line). Les
 * tableaux d'octets sont des Array[UInt] : élément uint64_t, aucun
 * retain/release d'élément (UInt n'a pas de composante à compteur). */

/* Ouvre le fichier désigné par une chaîne TOM : le chemin est recopié
 * dans un tampon terminé par un octet nul (la chaîne peut contenir un
 * octet nul, qui termine alors le chemin vu par le système). */
static FILE *tom_rt_open_file(tom_str path, const char *mode, int *err) {
    if (!path) { *err = EINVAL; return NULL; }
    char *p = malloc((size_t)path->len + 1);
    if (!p) { *err = ENOMEM; return NULL; }
    if (path->len > 0) memcpy(p, path->data, (size_t)path->len);
    p[path->len] = '\0';
    FILE *f = fopen(p, mode);
    if (!f) *err = errno ? errno : EIO;
    free(p);
    return f;
}

/* Recopie un chemin TOM dans un tampon C terminé par un octet nul
 * (même convention que tom_rt_open_file : un octet nul dans la chaîne
 * termine le chemin vu par le système). NULL si le chemin est absent
 * (EINVAL) ou si l'allocation échoue (ENOMEM) ; l'appelant libère. */
static char *tom_rt_path_cstr(tom_str path, int *err) {
    if (!path) { *err = EINVAL; return NULL; }
    char *p = malloc((size_t)path->len + 1);
    if (!p) { *err = ENOMEM; return NULL; }
    if (path->len > 0) memcpy(p, path->data, (size_t)path->len);
    p[path->len] = '\0';
    return p;
}

/* Lit tout le flux jusqu'à la fin ; en cas d'erreur, libère le tampon
 * et rend false avec *err renseigné. */
static bool tom_rt_read_all(FILE *f, unsigned char **out, size_t *out_len, int *err) {
    size_t cap = 4096, n = 0;
    unsigned char *buf = malloc(cap);
    if (!buf) { *err = ENOMEM; return false; }
    for (;;) {
        if (n == cap) {
            if (cap > SIZE_MAX / 2) { free(buf); *err = ENOMEM; return false; }
            unsigned char *nb = realloc(buf, cap * 2);
            if (!nb) { free(buf); *err = ENOMEM; return false; }
            buf = nb;
            cap *= 2;
        }
        size_t got = fread(buf + n, 1, cap - n, f);
        n += got;
        if (got == 0) {
            if (ferror(f)) {
                *err = errno ? errno : EIO;
                free(buf);
                return false;
            }
            break; /* fin de fichier */
        }
    }
    *out = buf;
    *out_len = n;
    return true;
}

/* Écrit n octets dans le fichier (créé ou tronqué) ; succès : Ok(unit). */
static tom_res__unit__ioerror tom_rt_write_all(tom_str path, const unsigned char *buf, size_t n) {
    tom_res__unit__ioerror r = { .ok = false };
    int err = 0;
    FILE *f = tom_rt_open_file(path, "wb", &err);
    if (!f) { r.error.code = err; return r; }
    if (n > 0 && fwrite(buf, 1, n, f) != n) {
        r.error.code = errno ? errno : EIO;
        fclose(f);
        return r;
    }
    if (fclose(f) != 0) { r.error.code = errno ? errno : EIO; return r; }
    r.ok = true;
    r.value = TOM_UNIT;
    return r;
}

static tom_res__arr__uint__ioerror tom_b_read_file(tom_str path) {
    tom_res__arr__uint__ioerror r = { .ok = false };
    int err = 0;
    FILE *f = tom_rt_open_file(path, "rb", &err);
    if (!f) { r.error.code = err; return r; }
    unsigned char *buf = NULL;
    size_t n = 0;
    bool good = tom_rt_read_all(f, &buf, &n, &err);
    fclose(f);
    if (!good) { r.error.code = err; return r; }
    if (n > (size_t)INT64_MAX) { free(buf); r.error.code = EFBIG; return r; }
    tom_arr a = tom_arr_new((int64_t)n, sizeof(uint64_t), NULL, NULL);
    uint64_t *elems = (uint64_t *)a->data;
    for (size_t i = 0; i < n; i++) elems[i] = (uint64_t)buf[i];
    free(buf);
    r.ok = true;
    r.value = a;
    return r;
}

static tom_res__unit__ioerror tom_b_write_file(tom_str path, tom_arr a) {
    int64_t len = tom_arr_len(a);
    if (len == 0) return tom_rt_write_all(path, NULL, 0);
    unsigned char *buf = malloc((size_t)len);
    if (!buf) {
        tom_res__unit__ioerror r = { .ok = false };
        r.error.code = ENOMEM;
        return r;
    }
    const uint64_t *elems = (const uint64_t *)a->data;
    for (int64_t i = 0; i < len; i++)
        buf[i] = (unsigned char)(elems[i] & UINT64_C(0xFF)); /* élément modulo 256 */
    tom_res__unit__ioerror r = tom_rt_write_all(path, buf, (size_t)len);
    free(buf);
    return r;
}

static tom_res__str__ioerror tom_b_read_file_text(tom_str path) {
    tom_res__str__ioerror r = { .ok = false };
    tom_res__arr__uint__ioerror bytes = tom_b_read_file(path);
    if (!bytes.ok) { r.error.code = bytes.error.code; return r; }
    tom_arr a = bytes.value;
    int64_t n = tom_arr_len(a);
    tom_str s = tom_str_alloc(n);
    const uint64_t *elems = (const uint64_t *)a->data;
    for (int64_t i = 0; i < n; i++) s->data[i] = (char)elems[i];
    tom_arr_release(a);
    if (!tom_rt_utf8_valid((const unsigned char *)s->data, (size_t)n)) {
        tom_str_release(s);
        r.error.code = -2; /* contenu non UTF-8 */
        return r;
    }
    r.ok = true;
    r.value = s;
    return r;
}

static tom_res__unit__ioerror tom_b_write_file_text(tom_str path, tom_str s) {
    if (!s) return tom_rt_write_all(path, NULL, 0);
    return tom_rt_write_all(path, (const unsigned char *)s->data, (size_t)s->len);
}

/* ---- Primitives système de fichiers (1.4, [prelude_1_4], OD-098
 * point 7) : existence, nature, listage et création/suppression de
 * répertoires. Couche POSIX élémentaire (stat, opendir/readdir, mkdir,
 * unlink, rmdir) ; les échecs sont des Err(IoError) de code errno, et
 * les interrogations rendent false sur toute erreur. */

static bool tom_b_path_exists(tom_str path) {
    int err = 0;
    char *p = tom_rt_path_cstr(path, &err);
    if (!p) return false;
    struct stat st;
    bool found = stat(p, &st) == 0;
    free(p);
    return found;
}

static bool tom_b_path_is_dir(tom_str path) {
    int err = 0;
    char *p = tom_rt_path_cstr(path, &err);
    if (!p) return false;
    struct stat st;
    bool is_dir = stat(p, &st) == 0 && S_ISDIR(st.st_mode);
    free(p);
    return is_dir;
}

/* Retenue/libération d'un élément String du tableau rendu par
 * tom_b_list_dir (mêmes corps que les aides tom_arr_retain_str /
 * tom_arr_release_str du code produit, définis ici pour que le tableau
 * soit correct même si le programme n'utilise aucun autre
 * Array[String]). */
static void tom_rt_retain_str_elem(void *p) { tom_str_retain(*(tom_str *)p); }
static void tom_rt_release_str_elem(void *p) { tom_str_release(*(tom_str *)p); }

/* Tri par ordre d'octets croissant : strcmp compare les octets comme
 * des « unsigned char » (C11 §7.24.4), ce qui est l'ordre voulu. */
static int tom_rt_cmp_names(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static tom_res__arr__str__ioerror tom_b_list_dir(tom_str path) {
    tom_res__arr__str__ioerror r = { .ok = false };
    int err = 0;
    char *p = tom_rt_path_cstr(path, &err);
    if (!p) { r.error.code = err; return r; }
    DIR *d = opendir(p);
    if (!d) {
        r.error.code = errno ? errno : EIO;
        free(p);
        return r;
    }
    free(p);
    char **names = NULL;
    size_t n = 0, cap = 0;
    int rerr = 0;
    for (;;) {
        errno = 0;
        struct dirent *de = readdir(d);
        if (!de) { rerr = errno; break; } /* errno == 0 : fin du répertoire */
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (n == cap) {
            size_t ncap = cap ? cap * 2 : 16;
            char **nn = realloc(names, ncap * sizeof *nn);
            if (!nn) { rerr = ENOMEM; break; }
            names = nn;
            cap = ncap;
        }
        size_t ln = strlen(de->d_name);
        char *copy = malloc(ln + 1);
        if (!copy) { rerr = ENOMEM; break; }
        memcpy(copy, de->d_name, ln + 1);
        names[n++] = copy;
    }
    closedir(d);
    if (rerr != 0) {
        for (size_t i = 0; i < n; i++) free(names[i]);
        free(names);
        r.error.code = rerr;
        return r;
    }
    if (n > 1) qsort(names, n, sizeof *names, tom_rt_cmp_names);
    tom_arr a = tom_arr_new((int64_t)n, sizeof(tom_str), tom_rt_retain_str_elem,
                            tom_rt_release_str_elem);
    tom_str *elems = (tom_str *)a->data;
    for (size_t i = 0; i < n; i++) {
        size_t ln = strlen(names[i]);
        tom_str s = tom_str_alloc((int64_t)ln);
        if (ln > 0) memcpy(s->data, names[i], ln);
        elems[i] = s; /* la référence neuve est transférée au tableau */
        free(names[i]);
    }
    free(names);
    r.ok = true;
    r.value = a;
    return r;
}

static tom_res__unit__ioerror tom_b_create_dir(tom_str path) {
    tom_res__unit__ioerror r = { .ok = false };
    int err = 0;
    char *p = tom_rt_path_cstr(path, &err);
    if (!p) { r.error.code = err; return r; }
    if (tom_rt_mkdir(p) != 0) {
        r.error.code = errno ? errno : EIO;
        free(p);
        return r;
    }
    free(p);
    r.ok = true;
    r.value = TOM_UNIT;
    return r;
}

static tom_res__unit__ioerror tom_b_remove_file(tom_str path) {
    tom_res__unit__ioerror r = { .ok = false };
    int err = 0;
    char *p = tom_rt_path_cstr(path, &err);
    if (!p) { r.error.code = err; return r; }
    if (unlink(p) != 0) {
        r.error.code = errno ? errno : EIO;
        free(p);
        return r;
    }
    free(p);
    r.ok = true;
    r.value = TOM_UNIT;
    return r;
}

static tom_res__unit__ioerror tom_b_remove_dir(tom_str path) {
    tom_res__unit__ioerror r = { .ok = false };
    int err = 0;
    char *p = tom_rt_path_cstr(path, &err);
    if (!p) { r.error.code = err; return r; }
    if (rmdir(p) != 0) {
        r.error.code = errno ? errno : EIO;
        free(p);
        return r;
    }
    free(p);
    r.ok = true;
    r.value = TOM_UNIT;
    return r;
}

static tom_arr tom_b_string_bytes(tom_str s) {
    int64_t n = s ? s->len : 0;
    tom_arr a = tom_arr_new(n, sizeof(uint64_t), NULL, NULL);
    uint64_t *elems = (uint64_t *)a->data;
    for (int64_t i = 0; i < n; i++) elems[i] = (uint64_t)(unsigned char)s->data[i];
    return a;
}

static tom_res__str__parseerror tom_b_string_from_bytes(tom_arr a) {
    tom_res__str__parseerror r = { .ok = false };
    int64_t n = tom_arr_len(a);
    tom_str s = tom_str_alloc(n);
    if (a) {
        const uint64_t *elems = (const uint64_t *)a->data;
        for (int64_t i = 0; i < n; i++)
            s->data[i] = (char)(elems[i] & UINT64_C(0xFF)); /* élément modulo 256 */
    }
    if (!tom_rt_utf8_valid((const unsigned char *)s->data, (size_t)n)) {
        tom_str_release(s);
        r.error.code = 1; /* format invalide, comme parse_int/parse_float */
        return r;
    }
    r.ok = true;
    r.value = s;
    return r;
}

/* Octet d'indice i : hors bornes -> TOM-RUN-008, comme tom_arr_at. */
static int64_t tom_b_byte_at(tom_str s, int64_t i, int l, int c) {
    int64_t len = s ? s->len : 0;
    if (i < 0 || i >= len)
        tom_rt_fail("TOM-RUN-008", l, c, "indice %" PRId64 " hors bornes (longueur %" PRId64 ")",
                    i, len);
    return (int64_t)(unsigned char)s->data[i];
}

/* Horloge monotone en nanosecondes (origine arbitraire). */
static int64_t tom_b_monotonic_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (int64_t)ts.tv_sec * INT64_C(1000000000) + (int64_t)ts.tv_nsec;
}

/* Horloge temps réel en nanosecondes depuis l'époque Unix (1.5,
 * [prelude_1_5], OD-100 point 2). Le produit tv_sec * 1e9 est calculé
 * en arithmétique non signée puis converti : pour les dates avant
 * l'époque, clock_gettime rend tv_sec négatif avec tv_nsec positif,
 * et le calcul doit rester exact (modulo 2^64, comme l'arithmétique
 * des pointeurs de temps du système). */
static int64_t tom_b_realtime_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return 0;
    return (int64_t)((uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec);
}

/* ---- FFI 1.3, niveau A (OD-097, spec/ffi.md §2 et §5) ----
 * Boîtes des « extern struct » : une allocation = un en-tête à compteur
 * de références (union à alignement maximal, pour que les données qui
 * suivent héritent de l'alignement maximal de la plateforme), suivi des
 * données dans la disposition C de la structure miroir déclarée par le
 * code produit. Le pointeur manipulé par TOM et par C est le pointeur
 * des DONNÉES (en-tête exclu, FFI-E-13).
 * Signature figée (ABI v1, FFI-E-09) :
 *   void *tom_ffi_alloc(int64_t size) — boîte zéro-initialisée de
 *     « size » octets de données, compteur à 1 ; rend le pointeur des
 *     données (jamais NULL : épuisement = TOM-RUN via tom_rt_oom).
 *   void tom_ffi_free(void *ptr) — relâche UNE référence de la boîte
 *     désignée par son pointeur de données ; libère l'allocation quand
 *     le compteur tombe à 0 ; NULL est un no-op. */
typedef union {
    size_t ref;
    max_align_t align;
} tom_ffi_hdr;

/* FFI-B-04 : version majeure de l'ABI FFI. Fonction publique (non
 * « static »), comme tom_ffi_alloc / tom_ffi_retain / tom_ffi_free
 * ci-dessous : en mode bibliothèque partagée (--shared, FFI-G-11),
 * elle doit exister comme symbole résoluble par l'édition de liens
 * ou dlsym, ce qu'un « static inline » ne produirait pas. */
int64_t tom_ffi_abi_version(void) { return 1; }

/* 1.3 niveau B (FFI-E-09) : les trois aides de boîtes sont PUBLIQUES
 * (non « static ») : un code C lié, compilé dans une unité de
 * traduction séparée, doit pouvoir les déclarer et les appeler —
 * c'est par « tom_ffi_free » qu'il libère une boîte reçue en mode
 * « owned ». Le runtime n'est inclus qu'une fois dans le code produit
 * (une seule unité de traduction par programme, aux deux backends :
 * le bitcode du runtime est lié, pas inclus), donc l'unicité des
 * définitions est préservée. */
void *tom_ffi_alloc(int64_t size) {
    if (size < 0) size = 0;
    tom_ffi_hdr *h = calloc(1, sizeof(tom_ffi_hdr) + (size_t)size);
    if (!h) tom_rt_oom();
    h->ref = 1;
    return (void *)(h + 1);
}

static inline tom_ffi_hdr *tom_ffi_hdr_of(void *ptr) { return ((tom_ffi_hdr *)ptr) - 1; }

void *tom_ffi_retain(void *ptr) {
    if (ptr) tom_ffi_hdr_of(ptr)->ref++;
    return ptr;
}

void tom_ffi_free(void *ptr) {
    if (!ptr) return;
    tom_ffi_hdr *h = tom_ffi_hdr_of(ptr);
    if (--h->ref == 0) free(h);
}

/* Données prêtées aux prototypes dérivés (FFI-D-02, FFI-D-03) : pointeur
 * sur les données contiguës et longueur. Un tableau vide a un pointeur
 * valide non NULL (l'allocation de l'en-tête existe) ; une valeur NULL
 * (défensive) rend un pointeur sur une chaîne vide statique. */
static inline void *tom_ffi_arr_data(void *a) {
    return a ? (void *)((tom_arr)a)->data : (void *)"";
}
static inline const char *tom_ffi_str_data(void *s) {
    return s ? ((tom_str)s)->data : "";
}

/* 1.3 niveau C (FFI-G-06) : construction d'une valeur TOM depuis des
 * données C, pour les paramètres Array[T] / String des « export
 * def » — copie dans une allocation TOM fraîche (compteur à 1,
 * détenue par l'enveloppe générée et consommée par la fonction TOM
 * appelée, selon la discipline ordinaire des paramètres). Le code C
 * appelant garde son tampon : aucune référence TOM ne le désigne
 * après l'appel (pour « mut », l'enveloppe recopie les octets dans
 * le tampon C avant de rendre la main). */
static tom_arr tom_ffi_arr_from(const void *data, int64_t len, int64_t elem_size) {
    tom_arr a = tom_arr_new(len, (size_t)elem_size, NULL, NULL);
    if (len > 0 && data) memcpy(a->data, data, (size_t)len * (size_t)elem_size);
    return a;
}

static tom_str tom_ffi_str_from(const char *data, int64_t len) {
    tom_str s = tom_str_alloc(len);
    if (len > 0 && data) memcpy(s->data, data, (size_t)len);
    return s;
}

/* Conversions FFI du prélude (FFI-E-17). cstr_to_string copie jusqu'au
 * premier NUL ; str_as_cstr rend un pointeur emprunté sur les octets de
 * la chaîne TOM (le NUL après le dernier octet est garanti). */
static tom_str tom_b_cstr_to_string(const char *p) {
    size_t n = p ? strlen(p) : 0;
    tom_str s = tom_str_alloc((int64_t)n);
    if (n > 0) memcpy(s->data, p, n);
    return s;
}

static inline const char *tom_b_str_as_cstr(tom_str s) { return s ? s->data : ""; }

/* ---- Opérations bit à bit sur UInt (DR-05, 0.2) ---- */

static inline uint64_t tom_b_bit_and(uint64_t a, uint64_t b) { return a & b; }
static inline uint64_t tom_b_bit_or(uint64_t a, uint64_t b) { return a | b; }
static inline uint64_t tom_b_bit_xor(uint64_t a, uint64_t b) { return a ^ b; }
static inline uint64_t tom_b_bit_not(uint64_t a) { return ~a; }

static inline uint64_t tom_b_shl(uint64_t a, uint64_t b, int l, int c) {
    if (b >= 64)
        tom_rt_fail("TOM-RUN-010", l, c, "shl : décalage %" PRIu64 " supérieur ou égal à 64", b);
    return a << b;
}

static inline uint64_t tom_b_shr(uint64_t a, uint64_t b, int l, int c) {
    if (b >= 64)
        tom_rt_fail("TOM-RUN-010", l, c, "shr : décalage %" PRIu64 " supérieur ou égal à 64", b);
    return a >> b;
}

/* [espaces] [+-]? chiffres [. chiffres] [(e|E) [+-]? chiffres] [espaces].
 * « .5 », « 5. », « nan », « inf » et l'hexadécimal sont rejetés (DR-03).
 * Débordement vers l'infini : Err (code 2, hors plage) ; dépassement
 * inférieur : Ok(0.0), avec le signe. */
static tom_res__float__parseerror tom_b_parse_float(tom_str s) {
    tom_res__float__parseerror r = { .ok = false };
    int64_t i = 0, n = s->len;
    while (i < n && (s->data[i] == ' ' || s->data[i] == '\t')) i++;
    while (n > i && (s->data[n - 1] == ' ' || s->data[n - 1] == '\t')) n--;
    int64_t start = i;
    if (i < n && (s->data[i] == '+' || s->data[i] == '-')) i++;
    int64_t digits = i;
    while (i < n && s->data[i] >= '0' && s->data[i] <= '9') i++;
    if (i == digits) { r.error.code = 1; return r; }
    if (i < n && s->data[i] == '.') {
        i++;
        int64_t frac = i;
        while (i < n && s->data[i] >= '0' && s->data[i] <= '9') i++;
        if (i == frac) { r.error.code = 1; return r; }
    }
    if (i < n && (s->data[i] == 'e' || s->data[i] == 'E')) {
        i++;
        if (i < n && (s->data[i] == '+' || s->data[i] == '-')) i++;
        int64_t exp = i;
        while (i < n && s->data[i] >= '0' && s->data[i] <= '9') i++;
        if (i == exp) { r.error.code = 1; return r; }
    }
    if (i != n) { r.error.code = 1; return r; }
    size_t len = (size_t)(n - start);
    char *buf = malloc(len + 1);
    if (!buf) {
        fputs("tom: mémoire insuffisante\n", stderr);
        exit(TOM_RT_EXIT_RUNTIME_ERROR);
    }
    memcpy(buf, s->data + start, len);
    buf[len] = '\0';
    double v = strtod(buf, NULL);
    free(buf);
    if (isinf(v)) { r.error.code = 2; return r; }
    r.ok = true;
    r.value = v;
    return r;
}

static int64_t tom_b_arg_count(void) { return tom_rt_argc > 1 ? tom_rt_argc - 1 : 0; }

static tom_opt__str tom_b_arg(int64_t i) {
    tom_opt__str r = { .some = false };
    if (i < 0 || i >= tom_b_arg_count()) return r;
    const char *a = tom_rt_argv[i + 1];
    size_t n = strlen(a);
    if (!tom_rt_utf8_valid((const unsigned char *)a, n)) return r; /* argument non UTF-8 */
    r.some = true;
    r.value = tom_str_lit(a, n);
    return r;
}

static inline int64_t tom_b_min(int64_t a, int64_t b) { return a < b ? a : b; }
static inline int64_t tom_b_max(int64_t a, int64_t b) { return a > b ? a : b; }

/* splitmix64 (Steele, Lea, Flood 2014). */
static uint64_t tom_rt_next(void) {
    uint64_t z = (tom_rt_rng += UINT64_C(0x9E3779B97F4A7C15));
    z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
    return z ^ (z >> 31);
}

/* Entier uniforme dans [a, b] : tirage par rejet, sans biais (OD-066). */
static int64_t tom_b_random_int(int64_t a, int64_t b, int l, int c) {
    if (a > b)
        tom_rt_fail("TOM-RUN-006", l, c, "random_int(%" PRId64 ", %" PRId64 ") : borne inférieure "
                    "supérieure à la borne supérieure", a, b);
    uint64_t span = (uint64_t)b - (uint64_t)a; /* arithmétique modulo 2^64, sans débordement */
    uint64_t x;
    if (span == UINT64_MAX) {
        x = tom_rt_next();
    } else {
        uint64_t n = span + 1, threshold = (0 - n) % n;
        do x = tom_rt_next(); while (x < threshold);
        x %= n;
    }
    uint64_t u = (uint64_t)a + x;
    /* conversion sûre de u (mod 2^64) en int64 */
    return u <= (uint64_t)INT64_MAX ? (int64_t)u : -(int64_t)(UINT64_MAX - u) - 1;
}

#ifdef TOM_RT_STACK_GUARD
/* Épuisement de la pile : le signal est traité sur une pile alternative.
 * Seules des fonctions sûres pour un gestionnaire de signal sont appelées
 * (write, _exit) ; la sortie standard non encore vidée peut être perdue. */
static char tom_rt_altstack[1 << 16];
static uintptr_t tom_rt_stack_base;
static uintptr_t tom_rt_stack_limit; /* 0 : limite inconnue ou infinie */

static void tom_rt_write_err(const char *s) {
    size_t n = strlen(s);
    while (n > 0) {
        ssize_t w = write(2, s, n);
        if (w <= 0) return;
        s += w;
        n -= (size_t)w;
    }
}

static void tom_rt_on_fault(int sig, siginfo_t *info, void *ctx) {
    (void)sig;
    (void)ctx;
    uintptr_t a = (uintptr_t)info->si_addr;
    int stack = tom_rt_stack_limit == 0 ||
                (a <= tom_rt_stack_base &&
                 tom_rt_stack_base - a <= tom_rt_stack_limit + (uintptr_t)(1u << 20));
    tom_rt_write_err(tom_rt_file ? tom_rt_file : "programme");
    if (stack)
        tom_rt_write_err(": erreur d'exécution[TOM-RUN-007]: pile d'appels épuisée "
                         "(récursion trop profonde)\n");
    else
        tom_rt_write_err(": erreur d'exécution[TOM-RUN-005]: accès mémoire invalide "
                         "(erreur interne)\n");
    _exit(TOM_RT_EXIT_RUNTIME_ERROR);
}

/* Base de la pile : le tableau argv, placé par le système au sommet de la
 * pile du fil principal (Linux, macOS, BSD). Une variable locale ne convient
 * pas : sous ASan, elle peut résider sur une pile factice. */
static void tom_rt_install_stack_guard(char **argv) {
    tom_rt_stack_base = (uintptr_t)argv;
    struct rlimit rl;
    if (getrlimit(RLIMIT_STACK, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY)
        tom_rt_stack_limit = (uintptr_t)rl.rlim_cur;
    stack_t ss;
    memset(&ss, 0, sizeof ss);
    ss.ss_sp = tom_rt_altstack;
    ss.ss_size = sizeof tom_rt_altstack;
    if (sigaltstack(&ss, NULL) != 0) return;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = tom_rt_on_fault;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
}
#endif

/* Graine : TOM_SEED si défini (entier), sinon horloge (OD-067). */
static void tom_rt_init(int argc, char **argv, const char *file) {
    tom_rt_file = file;
    tom_rt_argc = argc;
    tom_rt_argv = argv;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
#ifdef TOM_RT_STACK_GUARD
    tom_rt_install_stack_guard(argv);
#endif
    const char *seed = getenv("TOM_SEED");
    if (seed && *seed) {
        tom_rt_rng = (uint64_t)strtoull(seed, NULL, 10);
    } else {
        struct timespec ts;
#ifdef _WIN32
        clock_gettime(CLOCK_REALTIME, &ts);
#else
        if (timespec_get(&ts, TIME_UTC) == 0) ts.tv_nsec = 0, ts.tv_sec = time(NULL);
#endif
        tom_rt_rng = (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
        tom_rt_rng ^= (uint64_t)(uintptr_t)&ts; /* variation entre processus simultanés */
    }
}

static inline int64_t tom_b_abs(int64_t v, int l, int c) {
    if (v == INT64_MIN) tom_rt_fail("TOM-RUN-001", l, c, "dépassement de Int dans abs(%" PRId64 ")", v);
    return v < 0 ? -v : v;
}

/* ---- Point d'entrée ---- */

static int tom_rt_exit_code(int64_t v, int l, int c) {
    if (fflush(stdout) != 0) {
        fprintf(stderr, "%s: erreur d'écriture sur la sortie standard\n", tom_rt_file);
        return TOM_RT_EXIT_RUNTIME_ERROR;
    }
    if (v < 0 || v > 255)
        tom_rt_fail("TOM-RUN-004", l, c, "main a rendu %" PRId64 ", hors de 0..255 (OD-040)", v);
    return (int)v;
}

#endif

/* ---- types du programme ---- */
typedef struct { tom_arr plateau; int64_t camp; int64_t roques; int64_t ep; int64_t demi; int64_t plein; } tom_user__candide__position; /* Position */
typedef struct { tom_arr zobrist; tom_arr historique; int64_t echeance_ns; int64_t noeuds_max; } tom_user__candide__contexte; /* Contexte */
typedef struct { int64_t score; int64_t noeuds; tom_arr pv; } tom_user__candide__resultat; /* Resultat */
typedef struct { tom_arr cles; tom_arr coups; tom_arr scores; tom_arr profs; } tom_user__candide__memoire; /* Memoire */

/* ---- retain/release ---- */
static void tom_retain_res__str__ioerror(tom_res__str__ioerror *v);
static void tom_release_res__str__ioerror(tom_res__str__ioerror *v);
static void tom_retain_opt__str(tom_opt__str *v);
static void tom_release_opt__str(tom_opt__str *v);
static void tom_retain_res__arr__uint__ioerror(tom_res__arr__uint__ioerror *v);
static void tom_release_res__arr__uint__ioerror(tom_res__arr__uint__ioerror *v);
static void tom_retain_res__str__parseerror(tom_res__str__parseerror *v);
static void tom_release_res__str__parseerror(tom_res__str__parseerror *v);
static void tom_retain_res__arr__str__ioerror(tom_res__arr__str__ioerror *v);
static void tom_release_res__arr__str__ioerror(tom_res__arr__str__ioerror *v);
static void tom_retain_user__candide__position(tom_user__candide__position *v);
static void tom_release_user__candide__position(tom_user__candide__position *v);
static void tom_retain_user__candide__contexte(tom_user__candide__contexte *v);
static void tom_release_user__candide__contexte(tom_user__candide__contexte *v);
static void tom_retain_user__candide__resultat(tom_user__candide__resultat *v);
static void tom_release_user__candide__resultat(tom_user__candide__resultat *v);
static void tom_retain_user__candide__memoire(tom_user__candide__memoire *v);
static void tom_release_user__candide__memoire(tom_user__candide__memoire *v);
static void tom_arr_retain_str(void *p);
static void tom_arr_release_str(void *p);
static void tom_retain_res__str__ioerror(tom_res__str__ioerror *v) {
    if (!v) return;
    if (v->ok) tom_str_retain(v->value);
}
static void tom_release_res__str__ioerror(tom_res__str__ioerror *v) {
    if (!v) return;
    if (v->ok) tom_str_release(v->value);
}
static void tom_retain_opt__str(tom_opt__str *v) {
    if (!v) return;
    if (v->some) tom_str_retain(v->value);
}
static void tom_release_opt__str(tom_opt__str *v) {
    if (!v) return;
    if (v->some) tom_str_release(v->value);
}
static void tom_retain_res__arr__uint__ioerror(tom_res__arr__uint__ioerror *v) {
    if (!v) return;
    if (v->ok) tom_arr_retain(v->value);
}
static void tom_release_res__arr__uint__ioerror(tom_res__arr__uint__ioerror *v) {
    if (!v) return;
    if (v->ok) tom_arr_release(v->value);
}
static void tom_retain_res__str__parseerror(tom_res__str__parseerror *v) {
    if (!v) return;
    if (v->ok) tom_str_retain(v->value);
}
static void tom_release_res__str__parseerror(tom_res__str__parseerror *v) {
    if (!v) return;
    if (v->ok) tom_str_release(v->value);
}
static void tom_retain_res__arr__str__ioerror(tom_res__arr__str__ioerror *v) {
    if (!v) return;
    if (v->ok) tom_arr_retain(v->value);
}
static void tom_release_res__arr__str__ioerror(tom_res__arr__str__ioerror *v) {
    if (!v) return;
    if (v->ok) tom_arr_release(v->value);
}
static void tom_retain_user__candide__position(tom_user__candide__position *v) {
    if (!v) return;
    tom_arr_retain(v->plateau);
}
static void tom_release_user__candide__position(tom_user__candide__position *v) {
    if (!v) return;
    tom_arr_release(v->plateau);
}
static void tom_retain_user__candide__contexte(tom_user__candide__contexte *v) {
    if (!v) return;
    tom_arr_retain(v->zobrist);
    tom_arr_retain(v->historique);
}
static void tom_release_user__candide__contexte(tom_user__candide__contexte *v) {
    if (!v) return;
    tom_arr_release(v->zobrist);
    tom_arr_release(v->historique);
}
static void tom_retain_user__candide__resultat(tom_user__candide__resultat *v) {
    if (!v) return;
    tom_arr_retain(v->pv);
}
static void tom_release_user__candide__resultat(tom_user__candide__resultat *v) {
    if (!v) return;
    tom_arr_release(v->pv);
}
static void tom_retain_user__candide__memoire(tom_user__candide__memoire *v) {
    if (!v) return;
    tom_arr_retain(v->cles);
    tom_arr_retain(v->coups);
    tom_arr_retain(v->scores);
    tom_arr_retain(v->profs);
}
static void tom_release_user__candide__memoire(tom_user__candide__memoire *v) {
    if (!v) return;
    tom_arr_release(v->cles);
    tom_arr_release(v->coups);
    tom_arr_release(v->scores);
    tom_arr_release(v->profs);
}
static void tom_arr_retain_str(void *p) {
    tom_str_retain((*(tom_str *)p));
}
static void tom_arr_release_str(void *p) {
    tom_str_release((*(tom_str *)p));
}

/* ---- égalité structurelle ---- */
static bool tom_eq__opt__str(tom_opt__str a, tom_opt__str b);
static bool tom_eq__arr__uint(tom_arr a, tom_arr b);
static bool tom_eq__arr__str(tom_arr a, tom_arr b);
static bool tom_eq__arr__int(tom_arr a, tom_arr b);
static bool tom_eq__user__candide__position(tom_user__candide__position a, tom_user__candide__position b);
static bool tom_eq__user__candide__contexte(tom_user__candide__contexte a, tom_user__candide__contexte b);
static bool tom_eq__user__candide__resultat(tom_user__candide__resultat a, tom_user__candide__resultat b);
static bool tom_eq__user__candide__memoire(tom_user__candide__memoire a, tom_user__candide__memoire b);
static bool tom_eq__opt__str(tom_opt__str a, tom_opt__str b) {
    return a.some == b.some && (!a.some || (tom_str_eq(a.value, b.value)));
}
static bool tom_eq__arr__uint(tom_arr a, tom_arr b) {
    if (a->len != b->len) return false;
    for (int64_t i = 0; i < a->len; i++) {
        if (!((((uint64_t *)a->data)[i] == ((uint64_t *)b->data)[i]))) return false;
    }
    return true;
}
static bool tom_eq__arr__str(tom_arr a, tom_arr b) {
    if (a->len != b->len) return false;
    for (int64_t i = 0; i < a->len; i++) {
        if (!(tom_str_eq(((tom_str *)a->data)[i], ((tom_str *)b->data)[i]))) return false;
    }
    return true;
}
static bool tom_eq__arr__int(tom_arr a, tom_arr b) {
    if (a->len != b->len) return false;
    for (int64_t i = 0; i < a->len; i++) {
        if (!((((int64_t *)a->data)[i] == ((int64_t *)b->data)[i]))) return false;
    }
    return true;
}
static bool tom_eq__user__candide__position(tom_user__candide__position a, tom_user__candide__position b) {
    return tom_eq__arr__int(a.plateau, b.plateau) && (a.camp == b.camp) && (a.roques == b.roques) && (a.ep == b.ep) && (a.demi == b.demi) && (a.plein == b.plein);
}
static bool tom_eq__user__candide__contexte(tom_user__candide__contexte a, tom_user__candide__contexte b) {
    return tom_eq__arr__uint(a.zobrist, b.zobrist) && tom_eq__arr__uint(a.historique, b.historique) && (a.echeance_ns == b.echeance_ns) && (a.noeuds_max == b.noeuds_max);
}
static bool tom_eq__user__candide__resultat(tom_user__candide__resultat a, tom_user__candide__resultat b) {
    return (a.score == b.score) && (a.noeuds == b.noeuds) && tom_eq__arr__int(a.pv, b.pv);
}
static bool tom_eq__user__candide__memoire(tom_user__candide__memoire a, tom_user__candide__memoire b) {
    return tom_eq__arr__uint(a.cles, b.cles) && tom_eq__arr__int(a.coups, b.coups) && tom_eq__arr__int(a.scores, b.scores) && tom_eq__arr__int(a.profs, b.profs);
}

/* ---- opérations fonctionnelles ---- */
static tom_unit tom_op_unwrap_or_result__unit__ioerror(tom_res__unit__ioerror v, tom_unit def) {
    return v.ok ? v.value : def;
}
static tom_str tom_op_unwrap_or_result__str__ioerror(tom_res__str__ioerror v, tom_str def) {
    return v.ok ? v.value : def;
}
static int64_t tom_op_unwrap_or_result__int__parseerror(tom_res__int__parseerror v, int64_t def) {
    return v.ok ? v.value : def;
}
static tom_str tom_op_unwrap_or_option__str(tom_opt__str v, tom_str def) {
    return v.some ? v.value : def;
}
static double tom_op_unwrap_or_result__float__parseerror(tom_res__float__parseerror v, double def) {
    return v.ok ? v.value : def;
}
static tom_arr tom_op_unwrap_or_result__arr__uint__ioerror(tom_res__arr__uint__ioerror v, tom_arr def) {
    return v.ok ? v.value : def;
}
static tom_str tom_op_unwrap_or_result__str__parseerror(tom_res__str__parseerror v, tom_str def) {
    return v.ok ? v.value : def;
}
static tom_arr tom_op_unwrap_or_result__arr__str__ioerror(tom_res__arr__str__ioerror v, tom_arr def) {
    return v.ok ? v.value : def;
}

/* ---- programme ---- */

static tom_str tom_u0_m_int_affiche(int64_t v_x_91);
static tom_str tom_u0_m_uint_affiche(uint64_t v_x_92);
static tom_str tom_u0_m_float_affiche(double v_x_93);
static tom_str tom_u0_m_bool_affiche(bool v_x_94);
static tom_str tom_u0_m_str_affiche(tom_str v_x_95);
static tom_str tom_u0_tom_f_repeat(tom_str v_s_97, int64_t v_n_98);
static bool tom_u0_tom_f_is_empty(tom_str v_s_101);
static tom_str tom_u0_tom_f_chaine_un_octet(uint64_t v_b_102);
static tom_str tom_u0_tom_f_repli_octets(tom_arr v_octets_104);
static tom_str tom_u0_tom_f_slice(tom_str v_s_107, int64_t v_debut_108, int64_t v_longueur_109);
static bool tom_u0_tom_f_starts_with(tom_str v_s_117, tom_str v_prefixe_118);
static bool tom_u0_tom_f_est_espace_ascii(int64_t v_b_121);
static tom_str tom_u0_tom_f_trim_ascii(tom_str v_s_122);
static tom_str tom_u0_tom_f_to_upper_ascii(tom_str v_s_126);
static tom_str tom_u0_tom_f_to_lower_ascii(tom_str v_s_132);
static tom_arr tom_u1_tom_f_polyglot_aleatoires(void);
static int64_t tom_u1_tom_f_case_de(int64_t v_colonne_158, int64_t v_rang_159);
static int64_t tom_u1_tom_f_colonne_de(int64_t v_c_160);
static int64_t tom_u1_tom_f_rang_de(int64_t v_c_161);
static int64_t tom_u1_tom_f_type_piece(int64_t v_p_162);
static int64_t tom_u1_tom_f_couleur_piece(int64_t v_p_163);
static int64_t tom_u1_tom_f_signe(int64_t v_couleur_164);
static int64_t tom_u1_tom_f_adversaire(int64_t v_couleur_165);
static int64_t tom_u1_tom_f_fabriquer_piece(int64_t v_couleur_166, int64_t v_t_167);
static int64_t tom_u1_tom_f_valeur_piece(int64_t v_t_168);
static tom_arr tom_u1_tom_f_plateau_vide(void);
static tom_user__candide__position tom_u1_tom_f_position_initiale(void);
static int64_t tom_u1_tom_f_trouver_roi(tom_arr v_b_175, int64_t v_couleur_176);
static tom_arr tom_u1_tom_f_directions_cavalier(void);
static bool tom_u1_tom_f_attaque_par(tom_arr v_b_179, int64_t v_c_180, int64_t v_par_181);
static bool tom_u1_tom_f_en_echec(tom_arr v_b_210, int64_t v_couleur_211);
static int64_t tom_u1_tom_f_coder_coup(int64_t v_dep_213, int64_t v_arr_214, int64_t v_promo_215);
static int64_t tom_u1_tom_f_coup_dep(int64_t v_m_216);
static int64_t tom_u1_tom_f_coup_arr(int64_t v_m_217);
static int64_t tom_u1_tom_f_coup_promo(int64_t v_m_218);
static tom_arr tom_u1_tom_f_ajouter_coup(tom_arr v_coups_219, int64_t v_m_220);
static tom_arr tom_u1_tom_f_generer_pseudo(tom_user__candide__position v_pos_221);
static tom_user__candide__position tom_u1_tom_f_jouer_coup(tom_user__candide__position v_pos_269, int64_t v_m_270);
static tom_arr tom_u1_tom_f_generer_legaux(tom_user__candide__position v_pos_283);
static bool tom_u1_tom_f_est_capture(tom_user__candide__position v_pos_289, int64_t v_m_290);
static int64_t tom_u1_tom_f_perft(tom_user__candide__position v_pos_291, int64_t v_profondeur_292);
static uint64_t tom_u1_tom_f_cle_polyglot(tom_user__candide__position v_pos_297, tom_arr v_table_298);
static int64_t tom_u1_tom_f_octet_be(tom_arr v_data_309, int64_t v_i_310);
static int64_t tom_u1_tom_f_lire_u16(tom_arr v_data_311, int64_t v_i_312);
static uint64_t tom_u1_tom_f_lire_u64(tom_arr v_data_313, int64_t v_i_314);
static int64_t tom_u1_tom_f_coup_du_livre(tom_user__candide__position v_pos_317, tom_arr v_data_318, tom_arr v_table_319);
static int64_t tom_u1_tom_f_decoder_coup_polyglot(int64_t v_brut_335);
static bool tom_u1_tom_f_contient_coup(tom_arr v_coups_340, int64_t v_m_341);
static tom_str tom_u1_tom_f_nom_case(int64_t v_c_344);
static tom_str tom_u1_tom_f_coup_texte(int64_t v_m_350);
static int64_t tom_u1_tom_f_analyser_case(tom_str v_txt_353, int64_t v_i_354);
static int64_t tom_u1_tom_f_analyser_coup_texte(tom_user__candide__position v_pos_359, tom_str v_txt_360);
static int64_t tom_u1_tom_f_lettre_piece(int64_t v_ch_369);
static tom_user__candide__position tom_u1_tom_f_analyser_fen(tom_str v_fen_370);
static tom_arr tom_u1_tom_f_lire_entier_depuis(tom_str v_s_386, int64_t v_debut_387);
static tom_str tom_u1_tom_f_position_texte(tom_user__candide__position v_pos_393);
static int64_t tom_u1_tom_f_phase_jeu(tom_user__candide__position v_pos_400);
static bool tom_u1_tom_f_pion_passe(tom_user__candide__position v_pos_404, int64_t v_c_405, int64_t v_couleur_406);
static bool tom_u1_tom_f_pion_isole(tom_user__candide__position v_pos_414, int64_t v_c_415, int64_t v_couleur_416);
static bool tom_u1_tom_f_colonne_a_pion(tom_user__candide__position v_pos_423, int64_t v_col_424, int64_t v_couleur_425);
static bool tom_u1_tom_f_materiel_insuffisant(tom_user__candide__position v_pos_428);
static int64_t tom_u1_tom_f_evaluer(tom_user__candide__position v_pos_435);
static int64_t tom_u1_tom_f_bonus_finale_pions(tom_user__candide__position v_pos_465);
static tom_arr tom_u1_tom_f_construire_zobrist(void);
static uint64_t tom_u1_tom_f_cle_position(tom_user__candide__position v_pos_492, tom_arr v_table_493);
static bool tom_u1_tom_f_dans_historique(tom_user__candide__contexte v_ctx_499, tom_user__candide__position v_pos_500);
static int64_t tom_u1_tom_f_score_coup_tri(tom_user__candide__position v_pos_504, int64_t v_m_505);
static tom_arr tom_u1_tom_f_trier_coups(tom_user__candide__position v_pos_509, tom_arr v_coups_510);
static int64_t tom_u1_tom_f_evaluer_trait(tom_user__candide__position v_pos_518);
static tom_user__candide__resultat tom_u1_tom_f_quiescence(tom_user__candide__contexte v_ctx_520, tom_user__candide__position v_pos_521, int64_t v_alpha0_522, int64_t v_beta_523, int64_t v_ply_524);
static tom_user__candide__resultat tom_u1_tom_f_negamax(tom_user__candide__contexte v_ctx_539, tom_user__candide__position v_pos_540, int64_t v_profondeur_541, int64_t v_alpha0_542, int64_t v_beta_543, int64_t v_ply_544);
static tom_user__candide__memoire tom_u1_tom_f_memoire_vide(void);
static int64_t tom_u1_tom_f_memoire_chercher(tom_user__candide__memoire v_m_556, uint64_t v_cle_557);
static tom_arr tom_u1_tom_f_ecrire_u32(tom_arr v_data_560, int64_t v_i_561, int64_t v_v0_562);
static tom_arr tom_u1_tom_f_ecrire_u64(tom_arr v_data_565, int64_t v_i_566, uint64_t v_v_567);
static int64_t tom_u1_tom_f_lire_i32(tom_arr v_data_571, int64_t v_i_572);
static tom_user__candide__memoire tom_u1_tom_f_memoire_charger(tom_str v_chemin_574);
static bool tom_u1_tom_f_memoire_sauvegarder(tom_user__candide__memoire v_m_582, tom_str v_chemin_583);
static tom_user__candide__memoire tom_u1_tom_f_memoire_enregistrer(tom_user__candide__memoire v_m0_592, uint64_t v_cle_593, int64_t v_coup_594, int64_t v_score_595, int64_t v_prof_596);
static tom_user__candide__resultat tom_u1_tom_f_recherche_racine(tom_user__candide__contexte v_ctx_602, tom_user__candide__position v_pos_603, int64_t v_profondeur_604, int64_t v_coup_conseil_605);
static tom_arr tom_u1_tom_f_decouper(tom_str v_ligne_620);
static int64_t tom_u1_tom_f_trouver_mot(tom_arr v_mots_625, tom_str v_mot_626);
static int64_t tom_u1_tom_f_entier_apres(tom_arr v_mots_629, tom_str v_mot_630, int64_t v_defaut_631);
static tom_unit tom_u1_tom_f_afficher(tom_str v_s_636);
static tom_str tom_u1_tom_f_chemin_livre_defaut(void);
static tom_arr tom_u1_tom_f_charger_livre(tom_str v_chemin_638);
static tom_str tom_u1_tom_f_score_texte(int64_t v_score_642);
static tom_str tom_u1_tom_f_pv_texte(tom_arr v_pv_643, tom_user__candide__position v_pos0_644);
static int64_t tom_f_main(void);

/* def affiche — std/text.tom:25 */
static tom_str tom_u0_m_int_affiche(int64_t v_x_91) {
    /* 26:9 */
    int64_t t0 = v_x_91;
    tom_str t1 = tom_b_to_string(t0);
    return t1;
    tom_rt_unreachable(25, 5);
}

/* def affiche — std/text.tom:29 */
static tom_str tom_u0_m_uint_affiche(uint64_t v_x_92) {
    /* 30:9 */
    uint64_t t0 = v_x_92;
    tom_str t1 = tom_b_uint_to_string(t0);
    return t1;
    tom_rt_unreachable(29, 5);
}

/* def affiche — std/text.tom:33 */
static tom_str tom_u0_m_float_affiche(double v_x_93) {
    /* 34:9 */
    double t0 = v_x_93;
    tom_str t1 = tom_b_float_to_string(t0);
    return t1;
    tom_rt_unreachable(33, 5);
}

/* def affiche — std/text.tom:37 */
static tom_str tom_u0_m_bool_affiche(bool v_x_94) {
    /* 38:9 */
    bool t0 = v_x_94;
    tom_str t1 = tom_b_bool_to_string(t0);
    return t1;
    tom_rt_unreachable(37, 5);
}

/* def affiche — std/text.tom:41 */
static tom_str tom_u0_m_str_affiche(tom_str v_x_95) {
    /* 42:9 */
    tom_str t0 = v_x_95;
    tom_str_retain(t0);
    tom_str_release(v_x_95);
    return t0;
    tom_str_release(v_x_95);
    tom_rt_unreachable(41, 5);
}

/* def repeat — std/text.tom:47 */
static tom_str tom_u0_tom_f_repeat(tom_str v_s_97, int64_t v_n_98) {
    /* 48:5 */
    tom_str t0 = TOM_STR("", 0);
    tom_str v_r_99 = t0;
    /* 49:5 */
    int64_t t1 = INT64_C(0);
    int64_t v_i_100 = t1;
    /* 50:5 */
    for (;;) {
        int64_t t2 = v_i_100;
        int64_t t3 = v_n_98;
        bool t4 = t2 < t3;
        if (!t4) break;
        /* 51:9 */
        tom_str t5 = v_r_99;
        tom_str_retain(t5);
        tom_str t6 = v_s_97;
        tom_str_retain(t6);
        tom_str t7 = tom_b_concat(t5, t6);
        tom_str_release(t5);
        tom_str_release(t6);
        tom_str_release(v_r_99);
        v_r_99 = t7;
        /* 52:9 */
        int64_t t8 = v_i_100;
        int64_t t9 = INT64_C(1);
        int64_t t10 = (t8 + t9);
        v_i_100 = t10;
    }
    /* 53:5 */
    tom_str t11 = v_r_99;
    tom_str_retain(t11);
    tom_str_release(v_r_99);
    tom_str_release(v_s_97);
    return t11;
    tom_str_release(v_r_99);
    tom_str_release(v_s_97);
    tom_rt_unreachable(47, 1);
}

/* def is_empty — std/text.tom:55 */
static bool tom_u0_tom_f_is_empty(tom_str v_s_101) {
    /* 56:5 */
    tom_str t0 = v_s_101;
    tom_str_retain(t0);
    int64_t t1 = tom_b_byte_len(t0);
    tom_str_release(t0);
    int64_t t2 = INT64_C(0);
    bool t3 = t1 == t2;
    tom_str_release(v_s_101);
    return t3;
    tom_str_release(v_s_101);
    tom_rt_unreachable(55, 1);
}

/* def chaine_un_octet — std/text.tom:58 */
static tom_str tom_u0_tom_f_chaine_un_octet(uint64_t v_b_102) {
    /* 59:5 */
    tom_arr t0 = tom_arr_new((int64_t)1, sizeof(uint64_t), NULL, NULL);
    uint64_t t1 = v_b_102;
    ((uint64_t *)t0->data)[0] = t1;
    tom_res__str__parseerror t2 = tom_b_string_from_bytes(t0);
    tom_arr_release(t0);
    if (t2.ok && 1) {
        tom_str v_t_103;
        v_t_103 = t2.value;
        tom_str_retain(v_t_103);
        (void)v_t_103;
        /* 61:13 */
        tom_str t3 = v_t_103;
        tom_str_retain(t3);
        tom_str_release(v_t_103);
        return t3;
        tom_str_release(v_t_103);
    } else if (!t2.ok && 1) {
        /* 63:13 */
        tom_str t4 = TOM_STR("", 0);
        return t4;
    }    tom_release_res__str__parseerror(&(t2));

    tom_rt_unreachable(58, 1);
}

/* def repli_octets — std/text.tom:65 */
static tom_str tom_u0_tom_f_repli_octets(tom_arr v_octets_104) {
    /* 66:5 */
    tom_str t0 = TOM_STR("", 0);
    tom_str v_r_105 = t0;
    /* 67:5 */
    tom_arr t1 = v_octets_104;
    tom_arr_retain(t1);
    {
        tom_arr t2 = t1;
        int64_t t3 = tom_arr_len(t2);
        int64_t t4 = INT64_C(0);
        for (; t4 < t3; t4++) {
            uint64_t v_b_106 = ((uint64_t *)t2->data)[t4];
            /* 68:9 */
            tom_str t5 = v_r_105;
            tom_str_retain(t5);
            uint64_t t6 = v_b_106;
            tom_str t7 = tom_u0_tom_f_chaine_un_octet(t6);
            tom_str t8 = tom_b_concat(t5, t7);
            tom_str_release(t5);
            tom_str_release(t7);
            tom_str_release(v_r_105);
            v_r_105 = t8;
        }
        tom_arr_release(t2);
    }
    /* 69:5 */
    tom_str t9 = v_r_105;
    tom_str_retain(t9);
    tom_str_release(v_r_105);
    tom_arr_release(v_octets_104);
    return t9;
    tom_str_release(v_r_105);
    tom_arr_release(v_octets_104);
    tom_rt_unreachable(65, 1);
}

/* def slice — std/text.tom:71 */
static tom_str tom_u0_tom_f_slice(tom_str v_s_107, int64_t v_debut_108, int64_t v_longueur_109) {
    /* 72:5 */
    tom_str t0 = v_s_107;
    tom_str_retain(t0);
    int64_t t1 = tom_b_byte_len(t0);
    tom_str_release(t0);
    int64_t v_n_110 = t1;
    /* 73:5 */
    int64_t t2 = v_debut_108;
    int64_t v_d_111 = t2;
    /* 74:5 */
    int64_t t3 = v_d_111;
    int64_t t4 = INT64_C(0);
    bool t5 = t3 < t4;
    if (t5) {
        /* 75:9 */
        int64_t t6 = INT64_C(0);
        v_d_111 = t6;
    }
    /* 76:5 */
    int64_t t7 = v_d_111;
    int64_t t8 = v_n_110;
    bool t9 = t7 > t8;
    if (t9) {
        /* 77:9 */
        int64_t t10 = v_n_110;
        v_d_111 = t10;
    }
    /* 78:5 */
    int64_t t11 = v_d_111;
    int64_t t12 = v_longueur_109;
    int64_t t13 = tom_add_i64(t11, t12, 78, 17);
    int64_t v_f_112 = t13;
    /* 79:5 */
    int64_t t14 = v_f_112;
    int64_t t15 = v_d_111;
    bool t16 = t14 < t15;
    if (t16) {
        /* 80:9 */
        int64_t t17 = v_d_111;
        v_f_112 = t17;
    }
    /* 81:5 */
    int64_t t18 = v_f_112;
    int64_t t19 = v_n_110;
    bool t20 = t18 > t19;
    if (t20) {
        /* 82:9 */
        int64_t t21 = v_n_110;
        v_f_112 = t21;
    }
    /* 83:5 */
    tom_str t22 = v_s_107;
    tom_str_retain(t22);
    tom_arr t23 = tom_b_string_bytes(t22);
    tom_str_release(t22);
    tom_arr v_octets_113 = t23;
    /* 84:5 */
    tom_arr t24 = tom_arr_new(INT64_C(0), sizeof(uint64_t), NULL, NULL);
    tom_arr v_sel_114 = t24;
    /* 85:5 */
    int64_t t25 = v_d_111;
    int64_t v_i_115 = t25;
    /* 86:5 */
    for (;;) {
        int64_t t26 = v_i_115;
        int64_t t27 = v_f_112;
        bool t28 = t26 < t27;
        if (!t28) break;
        /* 87:9 */
        tom_arr t29 = v_octets_113;
        tom_arr_retain(t29);
        int64_t t30 = v_i_115;
        uint64_t t31 = *(uint64_t *)tom_arr_at(t29, t30, 87, 37);
        tom_arr_release(t29);
        v_sel_114 = tom_arr_push_owned(v_sel_114, &t31);
        /* 88:9 */
        int64_t t32 = v_i_115;
        int64_t t33 = INT64_C(1);
        int64_t t34 = (t32 + t33);
        v_i_115 = t34;
    }
    /* 89:5 */
    tom_arr t35 = v_sel_114;
    tom_arr_retain(t35);
    tom_res__str__parseerror t36 = tom_b_string_from_bytes(t35);
    tom_arr_release(t35);
    if (t36.ok && 1) {
        tom_str v_t_116;
        v_t_116 = t36.value;
        tom_str_retain(v_t_116);
        (void)v_t_116;
        /* 91:13 */
        tom_str t37 = v_t_116;
        tom_str_retain(t37);
        tom_str_release(v_t_116);
        tom_arr_release(v_sel_114);
        tom_arr_release(v_octets_113);
        tom_str_release(v_s_107);
        return t37;
        tom_str_release(v_t_116);
    } else if (!t36.ok && 1) {
        /* 93:13 */
        tom_arr t38 = v_sel_114;
        tom_arr_retain(t38);
        tom_str t39 = tom_u0_tom_f_repli_octets(t38);
        tom_arr_release(v_sel_114);
        tom_arr_release(v_octets_113);
        tom_str_release(v_s_107);
        return t39;
    }    tom_release_res__str__parseerror(&(t36));

    tom_arr_release(v_sel_114);
    tom_arr_release(v_octets_113);
    tom_str_release(v_s_107);
    tom_rt_unreachable(71, 1);
}

/* def starts_with — std/text.tom:95 */
static bool tom_u0_tom_f_starts_with(tom_str v_s_117, tom_str v_prefixe_118) {
    /* 96:5 */
    tom_str t0 = v_prefixe_118;
    tom_str_retain(t0);
    int64_t t1 = tom_b_byte_len(t0);
    tom_str_release(t0);
    int64_t v_np_119 = t1;
    /* 97:5 */
    int64_t t2 = v_np_119;
    tom_str t3 = v_s_117;
    tom_str_retain(t3);
    int64_t t4 = tom_b_byte_len(t3);
    tom_str_release(t3);
    bool t5 = t2 > t4;
    if (t5) {
        /* 98:9 */
        bool t6 = false;
        tom_str_release(v_prefixe_118);
        tom_str_release(v_s_117);
        return t6;
    }
    /* 99:5 */
    int64_t t7 = INT64_C(0);
    int64_t v_i_120 = t7;
    /* 100:5 */
    for (;;) {
        int64_t t8 = v_i_120;
        int64_t t9 = v_np_119;
        bool t10 = t8 < t9;
        if (!t10) break;
        /* 101:9 */
        tom_str t11 = v_s_117;
        tom_str_retain(t11);
        int64_t t12 = v_i_120;
        int64_t t13 = tom_b_byte_at(t11, t12, 101, 12);
        tom_str_release(t11);
        tom_str t14 = v_prefixe_118;
        tom_str_retain(t14);
        int64_t t15 = v_i_120;
        int64_t t16 = tom_b_byte_at(t14, t15, 101, 29);
        tom_str_release(t14);
        bool t17 = t13 != t16;
        if (t17) {
            /* 102:13 */
            bool t18 = false;
            tom_str_release(v_prefixe_118);
            tom_str_release(v_s_117);
            return t18;
        }
        /* 103:9 */
        int64_t t19 = v_i_120;
        int64_t t20 = INT64_C(1);
        int64_t t21 = (t19 + t20);
        v_i_120 = t21;
    }
    /* 104:5 */
    bool t22 = true;
    tom_str_release(v_prefixe_118);
    tom_str_release(v_s_117);
    return t22;
    tom_str_release(v_prefixe_118);
    tom_str_release(v_s_117);
    tom_rt_unreachable(95, 1);
}

/* def est_espace_ascii — std/text.tom:106 */
static bool tom_u0_tom_f_est_espace_ascii(int64_t v_b_121) {
    /* 107:5 */
    int64_t t0 = v_b_121;
    int64_t t1 = INT64_C(32);
    bool t2 = t0 == t1;
    bool t3 = t2;
    if (!t3) {
        int64_t t4 = v_b_121;
        int64_t t5 = INT64_C(9);
        bool t6 = t4 == t5;
        t3 = t6;
    }
    bool t7 = t3;
    if (!t7) {
        int64_t t8 = v_b_121;
        int64_t t9 = INT64_C(10);
        bool t10 = t8 == t9;
        t7 = t10;
    }
    bool t11 = t7;
    if (!t11) {
        int64_t t12 = v_b_121;
        int64_t t13 = INT64_C(13);
        bool t14 = t12 == t13;
        t11 = t14;
    }
    return t11;
    tom_rt_unreachable(106, 1);
}

/* def trim_ascii — std/text.tom:109 */
static tom_str tom_u0_tom_f_trim_ascii(tom_str v_s_122) {
    /* 110:5 */
    tom_str t0 = v_s_122;
    tom_str_retain(t0);
    int64_t t1 = tom_b_byte_len(t0);
    tom_str_release(t0);
    int64_t v_n_123 = t1;
    /* 111:5 */
    int64_t t2 = INT64_C(0);
    int64_t v_d_124 = t2;
    /* 112:5 */
    for (;;) {
        int64_t t3 = v_d_124;
        int64_t t4 = v_n_123;
        bool t5 = t3 < t4;
        bool t6 = t5;
        if (t6) {
            tom_str t7 = v_s_122;
            tom_str_retain(t7);
            int64_t t8 = v_d_124;
            int64_t t9 = tom_b_byte_at(t7, t8, 112, 38);
            tom_str_release(t7);
            bool t10 = tom_u0_tom_f_est_espace_ascii(t9);
            t6 = t10;
        }
        if (!t6) break;
        /* 113:9 */
        int64_t t11 = v_d_124;
        int64_t t12 = INT64_C(1);
        int64_t t13 = (t11 + t12);
        v_d_124 = t13;
    }
    /* 114:5 */
    int64_t t14 = v_n_123;
    int64_t v_f_125 = t14;
    /* 115:5 */
    for (;;) {
        int64_t t15 = v_f_125;
        int64_t t16 = v_d_124;
        bool t17 = t15 > t16;
        bool t18 = t17;
        if (t18) {
            tom_str t19 = v_s_122;
            tom_str_retain(t19);
            int64_t t20 = v_f_125;
            int64_t t21 = INT64_C(1);
            int64_t t22 = (t20 - t21);
            int64_t t23 = tom_b_byte_at(t19, t22, 115, 38);
            tom_str_release(t19);
            bool t24 = tom_u0_tom_f_est_espace_ascii(t23);
            t18 = t24;
        }
        if (!t18) break;
        /* 116:9 */
        int64_t t25 = v_f_125;
        int64_t t26 = INT64_C(1);
        int64_t t27 = (t25 - t26);
        v_f_125 = t27;
    }
    /* 117:5 */
    tom_str t28 = v_s_122;
    tom_str_retain(t28);
    int64_t t29 = v_d_124;
    int64_t t30 = v_f_125;
    int64_t t31 = v_d_124;
    int64_t t32 = (t30 - t31);
    tom_str t33 = tom_u0_tom_f_slice(t28, t29, t32);
    tom_str_release(v_s_122);
    return t33;
    tom_str_release(v_s_122);
    tom_rt_unreachable(109, 1);
}

/* def to_upper_ascii — std/text.tom:119 */
static tom_str tom_u0_tom_f_to_upper_ascii(tom_str v_s_126) {
    /* 120:5 */
    tom_str t0 = v_s_126;
    tom_str_retain(t0);
    tom_arr t1 = tom_b_string_bytes(t0);
    tom_str_release(t0);
    tom_arr v_octets_127 = t1;
    /* 121:5 */
    tom_arr t2 = tom_arr_new(INT64_C(0), sizeof(uint64_t), NULL, NULL);
    tom_arr v_r_128 = t2;
    /* 122:5 */
    tom_arr t3 = v_octets_127;
    tom_arr_retain(t3);
    {
        tom_arr t4 = t3;
        int64_t t5 = tom_arr_len(t4);
        int64_t t6 = INT64_C(0);
        for (; t6 < t5; t6++) {
            uint64_t v_b_129 = ((uint64_t *)t4->data)[t6];
            /* 123:9 */
            uint64_t t7 = v_b_129;
            int64_t t8 = tom_b_uint_to_int(t7, 123, 17);
            int64_t v_v_130 = t8;
            /* 124:9 */
            int64_t t9 = v_v_130;
            int64_t t10 = INT64_C(97);
            bool t11 = t9 >= t10;
            bool t12 = t11;
            if (t12) {
                int64_t t13 = v_v_130;
                int64_t t14 = INT64_C(122);
                bool t15 = t13 <= t14;
                t12 = t15;
            }
            if (t12) {
                /* 125:13 */
                int64_t t16 = v_v_130;
                int64_t t17 = INT64_C(32);
                int64_t t18 = (t16 - t17);
                uint64_t t19 = tom_b_int_to_uint(t18, 125, 37);
                v_r_128 = tom_arr_push_owned(v_r_128, &t19);
            } else {
                /* 127:13 */
                uint64_t t20 = v_b_129;
                v_r_128 = tom_arr_push_owned(v_r_128, &t20);
            }
        }
        tom_arr_release(t4);
    }
    /* 128:5 */
    tom_arr t21 = v_r_128;
    tom_arr_retain(t21);
    tom_res__str__parseerror t22 = tom_b_string_from_bytes(t21);
    tom_arr_release(t21);
    if (t22.ok && 1) {
        tom_str v_t_131;
        v_t_131 = t22.value;
        tom_str_retain(v_t_131);
        (void)v_t_131;
        /* 130:13 */
        tom_str t23 = v_t_131;
        tom_str_retain(t23);
        tom_str_release(v_t_131);
        tom_arr_release(v_r_128);
        tom_arr_release(v_octets_127);
        tom_str_release(v_s_126);
        return t23;
        tom_str_release(v_t_131);
    } else if (!t22.ok && 1) {
        /* 132:13 */
        tom_arr t24 = v_r_128;
        tom_arr_retain(t24);
        tom_str t25 = tom_u0_tom_f_repli_octets(t24);
        tom_arr_release(v_r_128);
        tom_arr_release(v_octets_127);
        tom_str_release(v_s_126);
        return t25;
    }    tom_release_res__str__parseerror(&(t22));

    tom_arr_release(v_r_128);
    tom_arr_release(v_octets_127);
    tom_str_release(v_s_126);
    tom_rt_unreachable(119, 1);
}

/* def to_lower_ascii — std/text.tom:134 */
static tom_str tom_u0_tom_f_to_lower_ascii(tom_str v_s_132) {
    /* 135:5 */
    tom_str t0 = v_s_132;
    tom_str_retain(t0);
    tom_arr t1 = tom_b_string_bytes(t0);
    tom_str_release(t0);
    tom_arr v_octets_133 = t1;
    /* 136:5 */
    tom_arr t2 = tom_arr_new(INT64_C(0), sizeof(uint64_t), NULL, NULL);
    tom_arr v_r_134 = t2;
    /* 137:5 */
    tom_arr t3 = v_octets_133;
    tom_arr_retain(t3);
    {
        tom_arr t4 = t3;
        int64_t t5 = tom_arr_len(t4);
        int64_t t6 = INT64_C(0);
        for (; t6 < t5; t6++) {
            uint64_t v_b_135 = ((uint64_t *)t4->data)[t6];
            /* 138:9 */
            uint64_t t7 = v_b_135;
            int64_t t8 = tom_b_uint_to_int(t7, 138, 17);
            int64_t v_v_136 = t8;
            /* 139:9 */
            int64_t t9 = v_v_136;
            int64_t t10 = INT64_C(65);
            bool t11 = t9 >= t10;
            bool t12 = t11;
            if (t12) {
                int64_t t13 = v_v_136;
                int64_t t14 = INT64_C(90);
                bool t15 = t13 <= t14;
                t12 = t15;
            }
            if (t12) {
                /* 140:13 */
                int64_t t16 = v_v_136;
                int64_t t17 = INT64_C(32);
                int64_t t18 = (t16 + t17);
                uint64_t t19 = tom_b_int_to_uint(t18, 140, 37);
                v_r_134 = tom_arr_push_owned(v_r_134, &t19);
            } else {
                /* 142:13 */
                uint64_t t20 = v_b_135;
                v_r_134 = tom_arr_push_owned(v_r_134, &t20);
            }
        }
        tom_arr_release(t4);
    }
    /* 143:5 */
    tom_arr t21 = v_r_134;
    tom_arr_retain(t21);
    tom_res__str__parseerror t22 = tom_b_string_from_bytes(t21);
    tom_arr_release(t21);
    if (t22.ok && 1) {
        tom_str v_t_137;
        v_t_137 = t22.value;
        tom_str_retain(v_t_137);
        (void)v_t_137;
        /* 145:13 */
        tom_str t23 = v_t_137;
        tom_str_retain(t23);
        tom_str_release(v_t_137);
        tom_arr_release(v_r_134);
        tom_arr_release(v_octets_133);
        tom_str_release(v_s_132);
        return t23;
        tom_str_release(v_t_137);
    } else if (!t22.ok && 1) {
        /* 147:13 */
        tom_arr t24 = v_r_134;
        tom_arr_retain(t24);
        tom_str t25 = tom_u0_tom_f_repli_octets(t24);
        tom_arr_release(v_r_134);
        tom_arr_release(v_octets_133);
        tom_str_release(v_s_132);
        return t25;
    }    tom_release_res__str__parseerror(&(t22));

    tom_arr_release(v_r_134);
    tom_arr_release(v_octets_133);
    tom_str_release(v_s_132);
    tom_rt_unreachable(134, 1);
}

/* def polyglot_aleatoires — candide.tom:6 */
static tom_arr tom_u1_tom_f_polyglot_aleatoires(void) {
    /* 7:5 */
    tom_arr t0 = tom_arr_new((int64_t)781, sizeof(uint64_t), NULL, NULL);
    uint64_t t1 = UINT64_C(11329126462075137345);
    ((uint64_t *)t0->data)[0] = t1;
    uint64_t t2 = UINT64_C(3096006490854172103);
    ((uint64_t *)t0->data)[1] = t2;
    uint64_t t3 = UINT64_C(4961560858198160711);
    ((uint64_t *)t0->data)[2] = t3;
    uint64_t t4 = UINT64_C(11247167491742853858);
    ((uint64_t *)t0->data)[3] = t4;
    uint64_t t5 = UINT64_C(8467686926187236489);
    ((uint64_t *)t0->data)[4] = t5;
    uint64_t t6 = UINT64_C(3643601464190828991);
    ((uint64_t *)t0->data)[5] = t6;
    uint64_t t7 = UINT64_C(1133690081497064057);
    ((uint64_t *)t0->data)[6] = t7;
    uint64_t t8 = UINT64_C(16733846313379782858);
    ((uint64_t *)t0->data)[7] = t8;
    uint64_t t9 = UINT64_C(972344712846728208);
    ((uint64_t *)t0->data)[8] = t9;
    uint64_t t10 = UINT64_C(1875810966947487789);
    ((uint64_t *)t0->data)[9] = t10;
    uint64_t t11 = UINT64_C(10810281711139472304);
    ((uint64_t *)t0->data)[10] = t11;
    uint64_t t12 = UINT64_C(14997549008232787669);
    ((uint64_t *)t0->data)[11] = t12;
    uint64_t t13 = UINT64_C(4665150172008230450);
    ((uint64_t *)t0->data)[12] = t13;
    uint64_t t14 = UINT64_C(77499164859392917);
    ((uint64_t *)t0->data)[13] = t14;
    uint64_t t15 = UINT64_C(6752165915987794405);
    ((uint64_t *)t0->data)[14] = t15;
    uint64_t t16 = UINT64_C(2566923340161161676);
    ((uint64_t *)t0->data)[15] = t16;
    uint64_t t17 = UINT64_C(419294011261754017);
    ((uint64_t *)t0->data)[16] = t17;
    uint64_t t18 = UINT64_C(7466832458773678449);
    ((uint64_t *)t0->data)[17] = t18;
    uint64_t t19 = UINT64_C(8379435287740149003);
    ((uint64_t *)t0->data)[18] = t19;
    uint64_t t20 = UINT64_C(9012210492721573360);
    ((uint64_t *)t0->data)[19] = t20;
    uint64_t t21 = UINT64_C(9423624571218474956);
    ((uint64_t *)t0->data)[20] = t21;
    uint64_t t22 = UINT64_C(17519441378370680940);
    ((uint64_t *)t0->data)[21] = t22;
    uint64_t t23 = UINT64_C(3680699783482293222);
    ((uint64_t *)t0->data)[22] = t23;
    uint64_t t24 = UINT64_C(5454859592240567363);
    ((uint64_t *)t0->data)[23] = t24;
    uint64_t t25 = UINT64_C(12278110483549868284);
    ((uint64_t *)t0->data)[24] = t25;
    uint64_t t26 = UINT64_C(10213487357180498955);
    ((uint64_t *)t0->data)[25] = t26;
    uint64_t t27 = UINT64_C(9786892961111839255);
    ((uint64_t *)t0->data)[26] = t27;
    uint64_t t28 = UINT64_C(1870057424550439649);
    ((uint64_t *)t0->data)[27] = t28;
    uint64_t t29 = UINT64_C(13018552956850641599);
    ((uint64_t *)t0->data)[28] = t29;
    uint64_t t30 = UINT64_C(8864492181390654148);
    ((uint64_t *)t0->data)[29] = t30;
    uint64_t t31 = UINT64_C(14503047275519531101);
    ((uint64_t *)t0->data)[30] = t31;
    uint64_t t32 = UINT64_C(2642043227856860416);
    ((uint64_t *)t0->data)[31] = t32;
    uint64_t t33 = UINT64_C(5521189128215049287);
    ((uint64_t *)t0->data)[32] = t33;
    uint64_t t34 = UINT64_C(1488034881489406017);
    ((uint64_t *)t0->data)[33] = t34;
    uint64_t t35 = UINT64_C(12041389016824462739);
    ((uint64_t *)t0->data)[34] = t35;
    uint64_t t36 = UINT64_C(236592455471957263);
    ((uint64_t *)t0->data)[35] = t36;
    uint64_t t37 = UINT64_C(7168370738516443200);
    ((uint64_t *)t0->data)[36] = t37;
    uint64_t t38 = UINT64_C(707553987122498196);
    ((uint64_t *)t0->data)[37] = t38;
    uint64_t t39 = UINT64_C(3852097769995099451);
    ((uint64_t *)t0->data)[38] = t39;
    uint64_t t40 = UINT64_C(8313129892476901923);
    ((uint64_t *)t0->data)[39] = t40;
    uint64_t t41 = UINT64_C(1761594034649645067);
    ((uint64_t *)t0->data)[40] = t41;
    uint64_t t42 = UINT64_C(2291114854896829159);
    ((uint64_t *)t0->data)[41] = t42;
    uint64_t t43 = UINT64_C(15208840396761949525);
    ((uint64_t *)t0->data)[42] = t43;
    uint64_t t44 = UINT64_C(13805854893277020740);
    ((uint64_t *)t0->data)[43] = t44;
    uint64_t t45 = UINT64_C(11490038688513304612);
    ((uint64_t *)t0->data)[44] = t45;
    uint64_t t46 = UINT64_C(5903053950100844597);
    ((uint64_t *)t0->data)[45] = t46;
    uint64_t t47 = UINT64_C(6666107027411611898);
    ((uint64_t *)t0->data)[46] = t47;
    uint64_t t48 = UINT64_C(18228317886339920449);
    ((uint64_t *)t0->data)[47] = t48;
    uint64_t t49 = UINT64_C(3626425922614869470);
    ((uint64_t *)t0->data)[48] = t49;
    uint64_t t50 = UINT64_C(10120929114188361845);
    ((uint64_t *)t0->data)[49] = t50;
    uint64_t t51 = UINT64_C(13383691520091894759);
    ((uint64_t *)t0->data)[50] = t51;
    uint64_t t52 = UINT64_C(9148094160140652064);
    ((uint64_t *)t0->data)[51] = t52;
    uint64_t t53 = UINT64_C(1284939680052264319);
    ((uint64_t *)t0->data)[52] = t53;
    uint64_t t54 = UINT64_C(7307368198934274627);
    ((uint64_t *)t0->data)[53] = t54;
    uint64_t t55 = UINT64_C(5611679697977124792);
    ((uint64_t *)t0->data)[54] = t55;
    uint64_t t56 = UINT64_C(10869036679776403037);
    ((uint64_t *)t0->data)[55] = t56;
    uint64_t t57 = UINT64_C(4819485793530191663);
    ((uint64_t *)t0->data)[56] = t57;
    uint64_t t58 = UINT64_C(7866624006794876513);
    ((uint64_t *)t0->data)[57] = t58;
    uint64_t t59 = UINT64_C(4794093907474700625);
    ((uint64_t *)t0->data)[58] = t59;
    uint64_t t60 = UINT64_C(6849775302623042486);
    ((uint64_t *)t0->data)[59] = t60;
    uint64_t t61 = UINT64_C(4177248038373896072);
    ((uint64_t *)t0->data)[60] = t61;
    uint64_t t62 = UINT64_C(10648116955499083915);
    ((uint64_t *)t0->data)[61] = t62;
    uint64_t t63 = UINT64_C(7195685255425235832);
    ((uint64_t *)t0->data)[62] = t63;
    uint64_t t64 = UINT64_C(17012007340428799350);
    ((uint64_t *)t0->data)[63] = t64;
    uint64_t t65 = UINT64_C(6004979459829542343);
    ((uint64_t *)t0->data)[64] = t65;
    uint64_t t66 = UINT64_C(575228772519342402);
    ((uint64_t *)t0->data)[65] = t66;
    uint64_t t67 = UINT64_C(5806056339682094430);
    ((uint64_t *)t0->data)[66] = t67;
    uint64_t t68 = UINT64_C(8920438500019044156);
    ((uint64_t *)t0->data)[67] = t68;
    uint64_t t69 = UINT64_C(1872523786854905556);
    ((uint64_t *)t0->data)[68] = t69;
    uint64_t t70 = UINT64_C(7168173152291242201);
    ((uint64_t *)t0->data)[69] = t70;
    uint64_t t71 = UINT64_C(9388215746117386743);
    ((uint64_t *)t0->data)[70] = t71;
    uint64_t t72 = UINT64_C(8767779863385330152);
    ((uint64_t *)t0->data)[71] = t72;
    uint64_t t73 = UINT64_C(1489771135892281206);
    ((uint64_t *)t0->data)[72] = t73;
    uint64_t t74 = UINT64_C(17385502867130851733);
    ((uint64_t *)t0->data)[73] = t74;
    uint64_t t75 = UINT64_C(15762364259840250620);
    ((uint64_t *)t0->data)[74] = t75;
    uint64_t t76 = UINT64_C(2649182342564336630);
    ((uint64_t *)t0->data)[75] = t76;
    uint64_t t77 = UINT64_C(13505777571156529898);
    ((uint64_t *)t0->data)[76] = t77;
    uint64_t t78 = UINT64_C(928423270205194457);
    ((uint64_t *)t0->data)[77] = t78;
    uint64_t t79 = UINT64_C(11861585534482611396);
    ((uint64_t *)t0->data)[78] = t79;
    uint64_t t80 = UINT64_C(16833723316851456313);
    ((uint64_t *)t0->data)[79] = t80;
    uint64_t t81 = UINT64_C(2875176145464482879);
    ((uint64_t *)t0->data)[80] = t81;
    uint64_t t82 = UINT64_C(9598842341590061041);
    ((uint64_t *)t0->data)[81] = t82;
    uint64_t t83 = UINT64_C(6103491276194240627);
    ((uint64_t *)t0->data)[82] = t83;
    uint64_t t84 = UINT64_C(8264435384771931435);
    ((uint64_t *)t0->data)[83] = t84;
    uint64_t t85 = UINT64_C(17191732074717978439);
    ((uint64_t *)t0->data)[84] = t85;
    uint64_t t86 = UINT64_C(11134495390804798113);
    ((uint64_t *)t0->data)[85] = t86;
    uint64_t t87 = UINT64_C(8118948727165493749);
    ((uint64_t *)t0->data)[86] = t87;
    uint64_t t88 = UINT64_C(17994305203349779906);
    ((uint64_t *)t0->data)[87] = t88;
    uint64_t t89 = UINT64_C(9778408473133385649);
    ((uint64_t *)t0->data)[88] = t89;
    uint64_t t90 = UINT64_C(11774350857553791160);
    ((uint64_t *)t0->data)[89] = t90;
    uint64_t t91 = UINT64_C(12559012443159756018);
    ((uint64_t *)t0->data)[90] = t91;
    uint64_t t92 = UINT64_C(1810658488341658557);
    ((uint64_t *)t0->data)[91] = t92;
    uint64_t t93 = UINT64_C(9781539968129051369);
    ((uint64_t *)t0->data)[92] = t93;
    uint64_t t94 = UINT64_C(658149708018956377);
    ((uint64_t *)t0->data)[93] = t94;
    uint64_t t95 = UINT64_C(18376927623552767184);
    ((uint64_t *)t0->data)[94] = t95;
    uint64_t t96 = UINT64_C(10225665576382809422);
    ((uint64_t *)t0->data)[95] = t96;
    uint64_t t97 = UINT64_C(11247233359009848457);
    ((uint64_t *)t0->data)[96] = t97;
    uint64_t t98 = UINT64_C(12966474917842991341);
    ((uint64_t *)t0->data)[97] = t98;
    uint64_t t99 = UINT64_C(4111328737826509899);
    ((uint64_t *)t0->data)[98] = t99;
    uint64_t t100 = UINT64_C(6628917895947053289);
    ((uint64_t *)t0->data)[99] = t100;
    uint64_t t101 = UINT64_C(2166287019647928708);
    ((uint64_t *)t0->data)[100] = t101;
    uint64_t t102 = UINT64_C(11129710491401161907);
    ((uint64_t *)t0->data)[101] = t102;
    uint64_t t103 = UINT64_C(5728850993485642500);
    ((uint64_t *)t0->data)[102] = t103;
    uint64_t t104 = UINT64_C(7135057069693417668);
    ((uint64_t *)t0->data)[103] = t104;
    uint64_t t105 = UINT64_C(2409960466139986440);
    ((uint64_t *)t0->data)[104] = t105;
    uint64_t t106 = UINT64_C(6600979542443030540);
    ((uint64_t *)t0->data)[105] = t106;
    uint64_t t107 = UINT64_C(5794634036844991298);
    ((uint64_t *)t0->data)[106] = t107;
    uint64_t t108 = UINT64_C(1765885809474863574);
    ((uint64_t *)t0->data)[107] = t108;
    uint64_t t109 = UINT64_C(7278670237115156036);
    ((uint64_t *)t0->data)[108] = t109;
    uint64_t t110 = UINT64_C(16128398739451409575);
    ((uint64_t *)t0->data)[109] = t110;
    uint64_t t111 = UINT64_C(17262998572099182834);
    ((uint64_t *)t0->data)[110] = t111;
    uint64_t t112 = UINT64_C(8877430296282562796);
    ((uint64_t *)t0->data)[111] = t112;
    uint64_t t113 = UINT64_C(13401997949814268483);
    ((uint64_t *)t0->data)[112] = t113;
    uint64_t t114 = UINT64_C(407550088776850295);
    ((uint64_t *)t0->data)[113] = t114;
    uint64_t t115 = UINT64_C(13080877114316753525);
    ((uint64_t *)t0->data)[114] = t115;
    uint64_t t116 = UINT64_C(5365205568318698487);
    ((uint64_t *)t0->data)[115] = t116;
    uint64_t t117 = UINT64_C(14935709793025404810);
    ((uint64_t *)t0->data)[116] = t117;
    uint64_t t118 = UINT64_C(17669982663530100772);
    ((uint64_t *)t0->data)[117] = t118;
    uint64_t t119 = UINT64_C(4357691132969283455);
    ((uint64_t *)t0->data)[118] = t119;
    uint64_t t120 = UINT64_C(17142609481641189533);
    ((uint64_t *)t0->data)[119] = t120;
    uint64_t t121 = UINT64_C(8763584794241613617);
    ((uint64_t *)t0->data)[120] = t121;
    uint64_t t122 = UINT64_C(9679198277270145676);
    ((uint64_t *)t0->data)[121] = t122;
    uint64_t t123 = UINT64_C(10941274620888120179);
    ((uint64_t *)t0->data)[122] = t123;
    uint64_t t124 = UINT64_C(11693142871022667058);
    ((uint64_t *)t0->data)[123] = t124;
    uint64_t t125 = UINT64_C(306186389089741728);
    ((uint64_t *)t0->data)[124] = t125;
    uint64_t t126 = UINT64_C(10524424786855933342);
    ((uint64_t *)t0->data)[125] = t126;
    uint64_t t127 = UINT64_C(8136607301146677452);
    ((uint64_t *)t0->data)[126] = t127;
    uint64_t t128 = UINT64_C(8332101422058904765);
    ((uint64_t *)t0->data)[127] = t128;
    uint64_t t129 = UINT64_C(6215931344642484877);
    ((uint64_t *)t0->data)[128] = t129;
    uint64_t t130 = UINT64_C(17270261617132277633);
    ((uint64_t *)t0->data)[129] = t130;
    uint64_t t131 = UINT64_C(13484155073233549231);
    ((uint64_t *)t0->data)[130] = t131;
    uint64_t t132 = UINT64_C(5040091220514117480);
    ((uint64_t *)t0->data)[131] = t132;
    uint64_t t133 = UINT64_C(10596830237594186850);
    ((uint64_t *)t0->data)[132] = t133;
    uint64_t t134 = UINT64_C(18403699292185779873);
    ((uint64_t *)t0->data)[133] = t134;
    uint64_t t135 = UINT64_C(12565676100625672816);
    ((uint64_t *)t0->data)[134] = t135;
    uint64_t t136 = UINT64_C(15937214097180383484);
    ((uint64_t *)t0->data)[135] = t136;
    uint64_t t137 = UINT64_C(9145986266726084057);
    ((uint64_t *)t0->data)[136] = t137;
    uint64_t t138 = UINT64_C(2521545561146285852);
    ((uint64_t *)t0->data)[137] = t138;
    uint64_t t139 = UINT64_C(14490332804203256105);
    ((uint64_t *)t0->data)[138] = t139;
    uint64_t t140 = UINT64_C(9262732965782291301);
    ((uint64_t *)t0->data)[139] = t140;
    uint64_t t141 = UINT64_C(16052069408498386422);
    ((uint64_t *)t0->data)[140] = t141;
    uint64_t t142 = UINT64_C(2012514900658959106);
    ((uint64_t *)t0->data)[141] = t142;
    uint64_t t143 = UINT64_C(4851386166840481282);
    ((uint64_t *)t0->data)[142] = t143;
    uint64_t t144 = UINT64_C(12292183054157138810);
    ((uint64_t *)t0->data)[143] = t144;
    uint64_t t145 = UINT64_C(12139508679861857878);
    ((uint64_t *)t0->data)[144] = t145;
    uint64_t t146 = UINT64_C(7319524202191393198);
    ((uint64_t *)t0->data)[145] = t146;
    uint64_t t147 = UINT64_C(16056131139463546102);
    ((uint64_t *)t0->data)[146] = t147;
    uint64_t t148 = UINT64_C(2445601317840807269);
    ((uint64_t *)t0->data)[147] = t148;
    uint64_t t149 = UINT64_C(12976440137245871676);
    ((uint64_t *)t0->data)[148] = t149;
    uint64_t t150 = UINT64_C(10500241373960823632);
    ((uint64_t *)t0->data)[149] = t150;
    uint64_t t151 = UINT64_C(1211454228928495690);
    ((uint64_t *)t0->data)[150] = t151;
    uint64_t t152 = UINT64_C(2931510483461322717);
    ((uint64_t *)t0->data)[151] = t152;
    uint64_t t153 = UINT64_C(14252799396886324310);
    ((uint64_t *)t0->data)[152] = t153;
    uint64_t t154 = UINT64_C(6217490319246239553);
    ((uint64_t *)t0->data)[153] = t154;
    uint64_t t155 = UINT64_C(3253094721785420467);
    ((uint64_t *)t0->data)[154] = t155;
    uint64_t t156 = UINT64_C(11224557480718216148);
    ((uint64_t *)t0->data)[155] = t156;
    uint64_t t157 = UINT64_C(17235000084441506492);
    ((uint64_t *)t0->data)[156] = t157;
    uint64_t t158 = UINT64_C(12619159779355142232);
    ((uint64_t *)t0->data)[157] = t158;
    uint64_t t159 = UINT64_C(5189293263797206570);
    ((uint64_t *)t0->data)[158] = t159;
    uint64_t t160 = UINT64_C(12606612515749494339);
    ((uint64_t *)t0->data)[159] = t160;
    uint64_t t161 = UINT64_C(1850950425290819967);
    ((uint64_t *)t0->data)[160] = t161;
    uint64_t t162 = UINT64_C(5933835573330569280);
    ((uint64_t *)t0->data)[161] = t162;
    uint64_t t163 = UINT64_C(17649737671476307696);
    ((uint64_t *)t0->data)[162] = t163;
    uint64_t t164 = UINT64_C(1240625309976189683);
    ((uint64_t *)t0->data)[163] = t164;
    uint64_t t165 = UINT64_C(13611516503114563861);
    ((uint64_t *)t0->data)[164] = t165;
    uint64_t t166 = UINT64_C(11359244008442730831);
    ((uint64_t *)t0->data)[165] = t166;
    uint64_t t167 = UINT64_C(463713201815588887);
    ((uint64_t *)t0->data)[166] = t167;
    uint64_t t168 = UINT64_C(5603848033623546396);
    ((uint64_t *)t0->data)[167] = t168;
    uint64_t t169 = UINT64_C(5837679654670194627);
    ((uint64_t *)t0->data)[168] = t169;
    uint64_t t170 = UINT64_C(13869467824702862516);
    ((uint64_t *)t0->data)[169] = t170;
    uint64_t t171 = UINT64_C(13001586210446667388);
    ((uint64_t *)t0->data)[170] = t171;
    uint64_t t172 = UINT64_C(12934789215927278727);
    ((uint64_t *)t0->data)[171] = t172;
    uint64_t t173 = UINT64_C(2422944928445377056);
    ((uint64_t *)t0->data)[172] = t173;
    uint64_t t174 = UINT64_C(3310549754053175887);
    ((uint64_t *)t0->data)[173] = t174;
    uint64_t t175 = UINT64_C(8519766042450553085);
    ((uint64_t *)t0->data)[174] = t175;
    uint64_t t176 = UINT64_C(17839818495653611168);
    ((uint64_t *)t0->data)[175] = t176;
    uint64_t t177 = UINT64_C(15503797852889124145);
    ((uint64_t *)t0->data)[176] = t177;
    uint64_t t178 = UINT64_C(16011257830124405835);
    ((uint64_t *)t0->data)[177] = t178;
    uint64_t t179 = UINT64_C(862037678550916899);
    ((uint64_t *)t0->data)[178] = t179;
    uint64_t t180 = UINT64_C(3197637623672940211);
    ((uint64_t *)t0->data)[179] = t180;
    uint64_t t181 = UINT64_C(5210919022407409764);
    ((uint64_t *)t0->data)[180] = t181;
    uint64_t t182 = UINT64_C(14971170165545012763);
    ((uint64_t *)t0->data)[181] = t182;
    uint64_t t183 = UINT64_C(12708212522875260313);
    ((uint64_t *)t0->data)[182] = t183;
    uint64_t t184 = UINT64_C(11160345150269715688);
    ((uint64_t *)t0->data)[183] = t184;
    uint64_t t185 = UINT64_C(11888460494489868490);
    ((uint64_t *)t0->data)[184] = t185;
    uint64_t t186 = UINT64_C(16669255491632516726);
    ((uint64_t *)t0->data)[185] = t186;
    uint64_t t187 = UINT64_C(7618258446600650238);
    ((uint64_t *)t0->data)[186] = t187;
    uint64_t t188 = UINT64_C(17993489941568846998);
    ((uint64_t *)t0->data)[187] = t188;
    uint64_t t189 = UINT64_C(18188493901990876667);
    ((uint64_t *)t0->data)[188] = t189;
    uint64_t t190 = UINT64_C(11270342415364539415);
    ((uint64_t *)t0->data)[189] = t190;
    uint64_t t191 = UINT64_C(10288892439142166224);
    ((uint64_t *)t0->data)[190] = t191;
    uint64_t t192 = UINT64_C(7423022476929853822);
    ((uint64_t *)t0->data)[191] = t192;
    uint64_t t193 = UINT64_C(14215600671451202638);
    ((uint64_t *)t0->data)[192] = t193;
    uint64_t t194 = UINT64_C(8710936142583354014);
    ((uint64_t *)t0->data)[193] = t194;
    uint64_t t195 = UINT64_C(18346051800474256890);
    ((uint64_t *)t0->data)[194] = t195;
    uint64_t t196 = UINT64_C(629718674134230549);
    ((uint64_t *)t0->data)[195] = t196;
    uint64_t t197 = UINT64_C(10598630096540703438);
    ((uint64_t *)t0->data)[196] = t197;
    uint64_t t198 = UINT64_C(10666243034611769205);
    ((uint64_t *)t0->data)[197] = t198;
    uint64_t t199 = UINT64_C(16077181743459442704);
    ((uint64_t *)t0->data)[198] = t199;
    uint64_t t200 = UINT64_C(4303848835390748061);
    ((uint64_t *)t0->data)[199] = t200;
    uint64_t t201 = UINT64_C(15183795910155040575);
    ((uint64_t *)t0->data)[200] = t201;
    uint64_t t202 = UINT64_C(17843919060799288312);
    ((uint64_t *)t0->data)[201] = t202;
    uint64_t t203 = UINT64_C(15561328988693261185);
    ((uint64_t *)t0->data)[202] = t203;
    uint64_t t204 = UINT64_C(15662367820628426663);
    ((uint64_t *)t0->data)[203] = t204;
    uint64_t t205 = UINT64_C(3706272247737428199);
    ((uint64_t *)t0->data)[204] = t205;
    uint64_t t206 = UINT64_C(12051713806767926385);
    ((uint64_t *)t0->data)[205] = t206;
    uint64_t t207 = UINT64_C(11742603550742019509);
    ((uint64_t *)t0->data)[206] = t207;
    uint64_t t208 = UINT64_C(5704473791139820979);
    ((uint64_t *)t0->data)[207] = t208;
    uint64_t t209 = UINT64_C(9787307967224182873);
    ((uint64_t *)t0->data)[208] = t209;
    uint64_t t210 = UINT64_C(1637612482787097121);
    ((uint64_t *)t0->data)[209] = t210;
    uint64_t t211 = UINT64_C(8908762506463270222);
    ((uint64_t *)t0->data)[210] = t211;
    uint64_t t212 = UINT64_C(17556853009980515212);
    ((uint64_t *)t0->data)[211] = t212;
    uint64_t t213 = UINT64_C(4157033003383749538);
    ((uint64_t *)t0->data)[212] = t213;
    uint64_t t214 = UINT64_C(18207866109112763428);
    ((uint64_t *)t0->data)[213] = t214;
    uint64_t t215 = UINT64_C(1800584982121391508);
    ((uint64_t *)t0->data)[214] = t215;
    uint64_t t216 = UINT64_C(5477894166363593411);
    ((uint64_t *)t0->data)[215] = t216;
    uint64_t t217 = UINT64_C(4674885479076762381);
    ((uint64_t *)t0->data)[216] = t217;
    uint64_t t218 = UINT64_C(10160025381792793281);
    ((uint64_t *)t0->data)[217] = t218;
    uint64_t t219 = UINT64_C(7550910419722901151);
    ((uint64_t *)t0->data)[218] = t219;
    uint64_t t220 = UINT64_C(8799727354050345442);
    ((uint64_t *)t0->data)[219] = t220;
    uint64_t t221 = UINT64_C(11321311575067810671);
    ((uint64_t *)t0->data)[220] = t221;
    uint64_t t222 = UINT64_C(4039979115090434978);
    ((uint64_t *)t0->data)[221] = t222;
    uint64_t t223 = UINT64_C(3605513501649795505);
    ((uint64_t *)t0->data)[222] = t223;
    uint64_t t224 = UINT64_C(3876110682321388426);
    ((uint64_t *)t0->data)[223] = t224;
    uint64_t t225 = UINT64_C(12180869515786039217);
    ((uint64_t *)t0->data)[224] = t225;
    uint64_t t226 = UINT64_C(8620494007958685373);
    ((uint64_t *)t0->data)[225] = t226;
    uint64_t t227 = UINT64_C(5854220346205463345);
    ((uint64_t *)t0->data)[226] = t227;
    uint64_t t228 = UINT64_C(4855373848161890066);
    ((uint64_t *)t0->data)[227] = t228;
    uint64_t t229 = UINT64_C(15654983601351599195);
    ((uint64_t *)t0->data)[228] = t229;
    uint64_t t230 = UINT64_C(5949110547793674363);
    ((uint64_t *)t0->data)[229] = t230;
    uint64_t t231 = UINT64_C(5957016279979211145);
    ((uint64_t *)t0->data)[230] = t231;
    uint64_t t232 = UINT64_C(11321480117988196211);
    ((uint64_t *)t0->data)[231] = t232;
    uint64_t t233 = UINT64_C(8228060533160592200);
    ((uint64_t *)t0->data)[232] = t233;
    uint64_t t234 = UINT64_C(2094843038752308887);
    ((uint64_t *)t0->data)[233] = t234;
    uint64_t t235 = UINT64_C(8801329274201873314);
    ((uint64_t *)t0->data)[234] = t235;
    uint64_t t236 = UINT64_C(297395810205168342);
    ((uint64_t *)t0->data)[235] = t236;
    uint64_t t237 = UINT64_C(6489982145962516640);
    ((uint64_t *)t0->data)[236] = t237;
    uint64_t t238 = UINT64_C(925952168551929496);
    ((uint64_t *)t0->data)[237] = t238;
    uint64_t t239 = UINT64_C(6268205602454985292);
    ((uint64_t *)t0->data)[238] = t239;
    uint64_t t240 = UINT64_C(2903841526205938350);
    ((uint64_t *)t0->data)[239] = t240;
    uint64_t t241 = UINT64_C(359914117944187339);
    ((uint64_t *)t0->data)[240] = t241;
    uint64_t t242 = UINT64_C(8371662176944962179);
    ((uint64_t *)t0->data)[241] = t242;
    uint64_t t243 = UINT64_C(11139146693264846140);
    ((uint64_t *)t0->data)[242] = t243;
    uint64_t t244 = UINT64_C(9807576242525944290);
    ((uint64_t *)t0->data)[243] = t244;
    uint64_t t245 = UINT64_C(5795683315677088036);
    ((uint64_t *)t0->data)[244] = t245;
    uint64_t t246 = UINT64_C(12688959799593560697);
    ((uint64_t *)t0->data)[245] = t246;
    uint64_t t247 = UINT64_C(1070089889651807102);
    ((uint64_t *)t0->data)[246] = t247;
    uint64_t t248 = UINT64_C(6778454470502372484);
    ((uint64_t *)t0->data)[247] = t248;
    uint64_t t249 = UINT64_C(17760055623755082862);
    ((uint64_t *)t0->data)[248] = t249;
    uint64_t t250 = UINT64_C(1983224895012736197);
    ((uint64_t *)t0->data)[249] = t250;
    uint64_t t251 = UINT64_C(15760908081339863073);
    ((uint64_t *)t0->data)[250] = t251;
    uint64_t t252 = UINT64_C(942692161281275413);
    ((uint64_t *)t0->data)[251] = t252;
    uint64_t t253 = UINT64_C(12134286529149333529);
    ((uint64_t *)t0->data)[252] = t253;
    uint64_t t254 = UINT64_C(10647676541963177979);
    ((uint64_t *)t0->data)[253] = t254;
    uint64_t t255 = UINT64_C(11090026030168016689);
    ((uint64_t *)t0->data)[254] = t255;
    uint64_t t256 = UINT64_C(5245566602671237210);
    ((uint64_t *)t0->data)[255] = t256;
    uint64_t t257 = UINT64_C(9195060651485531055);
    ((uint64_t *)t0->data)[256] = t257;
    uint64_t t258 = UINT64_C(6368791473535302177);
    ((uint64_t *)t0->data)[257] = t258;
    uint64_t t259 = UINT64_C(3229483537647869491);
    ((uint64_t *)t0->data)[258] = t259;
    uint64_t t260 = UINT64_C(15232282204279634326);
    ((uint64_t *)t0->data)[259] = t260;
    uint64_t t261 = UINT64_C(928484295759785709);
    ((uint64_t *)t0->data)[260] = t261;
    uint64_t t262 = UINT64_C(1909608352012281665);
    ((uint64_t *)t0->data)[261] = t262;
    uint64_t t263 = UINT64_C(10412093924024305118);
    ((uint64_t *)t0->data)[262] = t263;
    uint64_t t264 = UINT64_C(5773445318897257735);
    ((uint64_t *)t0->data)[263] = t264;
    uint64_t t265 = UINT64_C(3990834569972524777);
    ((uint64_t *)t0->data)[264] = t265;
    uint64_t t266 = UINT64_C(10771395766813261646);
    ((uint64_t *)t0->data)[265] = t266;
    uint64_t t267 = UINT64_C(4209783265310087306);
    ((uint64_t *)t0->data)[266] = t267;
    uint64_t t268 = UINT64_C(15318153364378526533);
    ((uint64_t *)t0->data)[267] = t268;
    uint64_t t269 = UINT64_C(616435239304311520);
    ((uint64_t *)t0->data)[268] = t269;
    uint64_t t270 = UINT64_C(17961392050318287288);
    ((uint64_t *)t0->data)[269] = t270;
    uint64_t t271 = UINT64_C(7798983577523272147);
    ((uint64_t *)t0->data)[270] = t271;
    uint64_t t272 = UINT64_C(3913469721920333102);
    ((uint64_t *)t0->data)[271] = t272;
    uint64_t t273 = UINT64_C(15424667983992144418);
    ((uint64_t *)t0->data)[272] = t273;
    uint64_t t274 = UINT64_C(6239239264182308800);
    ((uint64_t *)t0->data)[273] = t274;
    uint64_t t275 = UINT64_C(1654244791516730287);
    ((uint64_t *)t0->data)[274] = t275;
    uint64_t t276 = UINT64_C(17228895932005785491);
    ((uint64_t *)t0->data)[275] = t276;
    uint64_t t277 = UINT64_C(6221161860315361832);
    ((uint64_t *)t0->data)[276] = t277;
    uint64_t t278 = UINT64_C(17056602083001532789);
    ((uint64_t *)t0->data)[277] = t278;
    uint64_t t279 = UINT64_C(13458912522609437003);
    ((uint64_t *)t0->data)[278] = t279;
    uint64_t t280 = UINT64_C(12917665617485216338);
    ((uint64_t *)t0->data)[279] = t280;
    uint64_t t281 = UINT64_C(7337288846716161725);
    ((uint64_t *)t0->data)[280] = t281;
    uint64_t t282 = UINT64_C(13022188282781700578);
    ((uint64_t *)t0->data)[281] = t282;
    uint64_t t283 = UINT64_C(12979943748599740071);
    ((uint64_t *)t0->data)[282] = t283;
    uint64_t t284 = UINT64_C(510457344639386445);
    ((uint64_t *)t0->data)[283] = t284;
    uint64_t t285 = UINT64_C(8796640079689568245);
    ((uint64_t *)t0->data)[284] = t285;
    uint64_t t286 = UINT64_C(13565008864486958290);
    ((uint64_t *)t0->data)[285] = t286;
    uint64_t t287 = UINT64_C(6465331256500611624);
    ((uint64_t *)t0->data)[286] = t287;
    uint64_t t288 = UINT64_C(11031297210088248644);
    ((uint64_t *)t0->data)[287] = t288;
    uint64_t t289 = UINT64_C(8017026739316632057);
    ((uint64_t *)t0->data)[288] = t289;
    uint64_t t290 = UINT64_C(3627975979343775636);
    ((uint64_t *)t0->data)[289] = t290;
    uint64_t t291 = UINT64_C(15052215649796371267);
    ((uint64_t *)t0->data)[290] = t291;
    uint64_t t292 = UINT64_C(6222903725779446311);
    ((uint64_t *)t0->data)[291] = t292;
    uint64_t t293 = UINT64_C(3527832623857636372);
    ((uint64_t *)t0->data)[292] = t293;
    uint64_t t294 = UINT64_C(15597050972685397327);
    ((uint64_t *)t0->data)[293] = t294;
    uint64_t t295 = UINT64_C(8924250025456295612);
    ((uint64_t *)t0->data)[294] = t295;
    uint64_t t296 = UINT64_C(14400806714161458836);
    ((uint64_t *)t0->data)[295] = t296;
    uint64_t t297 = UINT64_C(10699110515857614396);
    ((uint64_t *)t0->data)[296] = t297;
    uint64_t t298 = UINT64_C(14468157413083537247);
    ((uint64_t *)t0->data)[297] = t298;
    uint64_t t299 = UINT64_C(4223238849618215370);
    ((uint64_t *)t0->data)[298] = t299;
    uint64_t t300 = UINT64_C(15681850266533497060);
    ((uint64_t *)t0->data)[299] = t300;
    uint64_t t301 = UINT64_C(1140009269240963018);
    ((uint64_t *)t0->data)[300] = t301;
    uint64_t t302 = UINT64_C(12966521765762216121);
    ((uint64_t *)t0->data)[301] = t302;
    uint64_t t303 = UINT64_C(12695701950206930564);
    ((uint64_t *)t0->data)[302] = t303;
    uint64_t t304 = UINT64_C(3881319844097050799);
    ((uint64_t *)t0->data)[303] = t304;
    uint64_t t305 = UINT64_C(16858671235974049358);
    ((uint64_t *)t0->data)[304] = t305;
    uint64_t t306 = UINT64_C(17004178443650550617);
    ((uint64_t *)t0->data)[305] = t306;
    uint64_t t307 = UINT64_C(10544522896658866816);
    ((uint64_t *)t0->data)[306] = t307;
    uint64_t t308 = UINT64_C(13378871666599081203);
    ((uint64_t *)t0->data)[307] = t308;
    uint64_t t309 = UINT64_C(7580967567056532817);
    ((uint64_t *)t0->data)[308] = t309;
    uint64_t t310 = UINT64_C(14279886347066493375);
    ((uint64_t *)t0->data)[309] = t310;
    uint64_t t311 = UINT64_C(14791316027199525482);
    ((uint64_t *)t0->data)[310] = t311;
    uint64_t t312 = UINT64_C(13540141887354822347);
    ((uint64_t *)t0->data)[311] = t312;
    uint64_t t313 = UINT64_C(15889873206108611120);
    ((uint64_t *)t0->data)[312] = t313;
    uint64_t t314 = UINT64_C(13441296750672675768);
    ((uint64_t *)t0->data)[313] = t314;
    uint64_t t315 = UINT64_C(11798467976251859403);
    ((uint64_t *)t0->data)[314] = t315;
    uint64_t t316 = UINT64_C(16858792058461978657);
    ((uint64_t *)t0->data)[315] = t316;
    uint64_t t317 = UINT64_C(704784010218719535);
    ((uint64_t *)t0->data)[316] = t317;
    uint64_t t318 = UINT64_C(9596982322589424841);
    ((uint64_t *)t0->data)[317] = t318;
    uint64_t t319 = UINT64_C(9297677921824001878);
    ((uint64_t *)t0->data)[318] = t319;
    uint64_t t320 = UINT64_C(687173692492309888);
    ((uint64_t *)t0->data)[319] = t320;
    uint64_t t321 = UINT64_C(2573542046251205823);
    ((uint64_t *)t0->data)[320] = t321;
    uint64_t t322 = UINT64_C(14064986013008197277);
    ((uint64_t *)t0->data)[321] = t322;
    uint64_t t323 = UINT64_C(5122261027125484554);
    ((uint64_t *)t0->data)[322] = t323;
    uint64_t t324 = UINT64_C(12166444546397347981);
    ((uint64_t *)t0->data)[323] = t324;
    uint64_t t325 = UINT64_C(392580029432520891);
    ((uint64_t *)t0->data)[324] = t325;
    uint64_t t326 = UINT64_C(13077660124902070727);
    ((uint64_t *)t0->data)[325] = t326;
    uint64_t t327 = UINT64_C(16778702188287612735);
    ((uint64_t *)t0->data)[326] = t327;
    uint64_t t328 = UINT64_C(3451078315256158032);
    ((uint64_t *)t0->data)[327] = t328;
    uint64_t t329 = UINT64_C(1238907336018749328);
    ((uint64_t *)t0->data)[328] = t329;
    uint64_t t330 = UINT64_C(9205113463181886956);
    ((uint64_t *)t0->data)[329] = t330;
    uint64_t t331 = UINT64_C(1667962162104261376);
    ((uint64_t *)t0->data)[330] = t331;
    uint64_t t332 = UINT64_C(10830753981784044039);
    ((uint64_t *)t0->data)[331] = t332;
    uint64_t t333 = UINT64_C(4479827962372740717);
    ((uint64_t *)t0->data)[332] = t333;
    uint64_t t334 = UINT64_C(13723669708721922220);
    ((uint64_t *)t0->data)[333] = t334;
    uint64_t t335 = UINT64_C(17895945165757891767);
    ((uint64_t *)t0->data)[334] = t335;
    uint64_t t336 = UINT64_C(5275192813757817777);
    ((uint64_t *)t0->data)[335] = t336;
    uint64_t t337 = UINT64_C(2148246364622112874);
    ((uint64_t *)t0->data)[336] = t337;
    uint64_t t338 = UINT64_C(2290795724393258885);
    ((uint64_t *)t0->data)[337] = t338;
    uint64_t t339 = UINT64_C(18193581350273252090);
    ((uint64_t *)t0->data)[338] = t339;
    uint64_t t340 = UINT64_C(1776293542351822525);
    ((uint64_t *)t0->data)[339] = t340;
    uint64_t t341 = UINT64_C(14757011774120772237);
    ((uint64_t *)t0->data)[340] = t341;
    uint64_t t342 = UINT64_C(4313244667902787366);
    ((uint64_t *)t0->data)[341] = t342;
    uint64_t t343 = UINT64_C(12281515972708701602);
    ((uint64_t *)t0->data)[342] = t343;
    uint64_t t344 = UINT64_C(16810874891151093887);
    ((uint64_t *)t0->data)[343] = t344;
    uint64_t t345 = UINT64_C(13231770820477907822);
    ((uint64_t *)t0->data)[344] = t345;
    uint64_t t346 = UINT64_C(15338037979535853741);
    ((uint64_t *)t0->data)[345] = t346;
    uint64_t t347 = UINT64_C(3321611548688927336);
    ((uint64_t *)t0->data)[346] = t347;
    uint64_t t348 = UINT64_C(3305807524324674332);
    ((uint64_t *)t0->data)[347] = t348;
    uint64_t t349 = UINT64_C(13385011844708802686);
    ((uint64_t *)t0->data)[348] = t349;
    uint64_t t350 = UINT64_C(7248312053715383136);
    ((uint64_t *)t0->data)[349] = t350;
    uint64_t t351 = UINT64_C(10692263740491040132);
    ((uint64_t *)t0->data)[350] = t351;
    uint64_t t352 = UINT64_C(15834887971838928217);
    ((uint64_t *)t0->data)[351] = t352;
    uint64_t t353 = UINT64_C(15164530629649278767);
    ((uint64_t *)t0->data)[352] = t353;
    uint64_t t354 = UINT64_C(9112428691881135949);
    ((uint64_t *)t0->data)[353] = t354;
    uint64_t t355 = UINT64_C(7848957776938116907);
    ((uint64_t *)t0->data)[354] = t355;
    uint64_t t356 = UINT64_C(10951816186743012388);
    ((uint64_t *)t0->data)[355] = t356;
    uint64_t t357 = UINT64_C(8896660382367628050);
    ((uint64_t *)t0->data)[356] = t357;
    uint64_t t358 = UINT64_C(9603906275513256852);
    ((uint64_t *)t0->data)[357] = t358;
    uint64_t t359 = UINT64_C(8762207035762213579);
    ((uint64_t *)t0->data)[358] = t359;
    uint64_t t360 = UINT64_C(14987444343672838948);
    ((uint64_t *)t0->data)[359] = t360;
    uint64_t t361 = UINT64_C(9409751230138127831);
    ((uint64_t *)t0->data)[360] = t361;
    uint64_t t362 = UINT64_C(10591026249259463665);
    ((uint64_t *)t0->data)[361] = t362;
    uint64_t t363 = UINT64_C(7197363620976276483);
    ((uint64_t *)t0->data)[362] = t363;
    uint64_t t364 = UINT64_C(14301381657157454364);
    ((uint64_t *)t0->data)[363] = t364;
    uint64_t t365 = UINT64_C(6373588016705149671);
    ((uint64_t *)t0->data)[364] = t365;
    uint64_t t366 = UINT64_C(685071415365890925);
    ((uint64_t *)t0->data)[365] = t366;
    uint64_t t367 = UINT64_C(11485719029193745472);
    ((uint64_t *)t0->data)[366] = t367;
    uint64_t t368 = UINT64_C(11525714121369126191);
    ((uint64_t *)t0->data)[367] = t368;
    uint64_t t369 = UINT64_C(16463451990009075596);
    ((uint64_t *)t0->data)[368] = t369;
    uint64_t t370 = UINT64_C(16713578179004591821);
    ((uint64_t *)t0->data)[369] = t370;
    uint64_t t371 = UINT64_C(6251124536988276734);
    ((uint64_t *)t0->data)[370] = t371;
    uint64_t t372 = UINT64_C(6144308296388004591);
    ((uint64_t *)t0->data)[371] = t372;
    uint64_t t373 = UINT64_C(8880818733894805775);
    ((uint64_t *)t0->data)[372] = t373;
    uint64_t t374 = UINT64_C(1303007271453773655);
    ((uint64_t *)t0->data)[373] = t374;
    uint64_t t375 = UINT64_C(9174156641096830119);
    ((uint64_t *)t0->data)[374] = t375;
    uint64_t t376 = UINT64_C(8824404812019774483);
    ((uint64_t *)t0->data)[375] = t376;
    uint64_t t377 = UINT64_C(4420129794615782201);
    ((uint64_t *)t0->data)[376] = t377;
    uint64_t t378 = UINT64_C(9951556838786075828);
    ((uint64_t *)t0->data)[377] = t378;
    uint64_t t379 = UINT64_C(8883975763174874978);
    ((uint64_t *)t0->data)[378] = t379;
    uint64_t t380 = UINT64_C(10736884308676275715);
    ((uint64_t *)t0->data)[379] = t380;
    uint64_t t381 = UINT64_C(5595889224692918441);
    ((uint64_t *)t0->data)[380] = t381;
    uint64_t t382 = UINT64_C(4306406647446967767);
    ((uint64_t *)t0->data)[381] = t382;
    uint64_t t383 = UINT64_C(6704191827946442961);
    ((uint64_t *)t0->data)[382] = t383;
    uint64_t t384 = UINT64_C(9195534799547011879);
    ((uint64_t *)t0->data)[383] = t384;
    uint64_t t385 = UINT64_C(15724940538984617905);
    ((uint64_t *)t0->data)[384] = t385;
    uint64_t t386 = UINT64_C(15915014237009546277);
    ((uint64_t *)t0->data)[385] = t386;
    uint64_t t387 = UINT64_C(3928039610514994951);
    ((uint64_t *)t0->data)[386] = t387;
    uint64_t t388 = UINT64_C(14873195079178728329);
    ((uint64_t *)t0->data)[387] = t388;
    uint64_t t389 = UINT64_C(12362539403674935092);
    ((uint64_t *)t0->data)[388] = t389;
    uint64_t t390 = UINT64_C(4869881251581666789);
    ((uint64_t *)t0->data)[389] = t390;
    uint64_t t391 = UINT64_C(12986343614603388393);
    ((uint64_t *)t0->data)[390] = t391;
    uint64_t t392 = UINT64_C(1215083005313393810);
    ((uint64_t *)t0->data)[391] = t392;
    uint64_t t393 = UINT64_C(15835354158744478399);
    ((uint64_t *)t0->data)[392] = t393;
    uint64_t t394 = UINT64_C(11186056805483324290);
    ((uint64_t *)t0->data)[393] = t394;
    uint64_t t395 = UINT64_C(13149236123055901828);
    ((uint64_t *)t0->data)[394] = t395;
    uint64_t t396 = UINT64_C(13821214860367539280);
    ((uint64_t *)t0->data)[395] = t396;
    uint64_t t397 = UINT64_C(12182689304549523133);
    ((uint64_t *)t0->data)[396] = t397;
    uint64_t t398 = UINT64_C(2305696533800337221);
    ((uint64_t *)t0->data)[397] = t398;
    uint64_t t399 = UINT64_C(12399248800711438055);
    ((uint64_t *)t0->data)[398] = t399;
    uint64_t t400 = UINT64_C(12612571074767202621);
    ((uint64_t *)t0->data)[399] = t400;
    uint64_t t401 = UINT64_C(1949121388445288260);
    ((uint64_t *)t0->data)[400] = t401;
    uint64_t t402 = UINT64_C(13067734303660960050);
    ((uint64_t *)t0->data)[401] = t402;
    uint64_t t403 = UINT64_C(14085928898807657146);
    ((uint64_t *)t0->data)[402] = t403;
    uint64_t t404 = UINT64_C(14099042149407050217);
    ((uint64_t *)t0->data)[403] = t404;
    uint64_t t405 = UINT64_C(17561987301945706495);
    ((uint64_t *)t0->data)[404] = t405;
    uint64_t t406 = UINT64_C(11512458344154956250);
    ((uint64_t *)t0->data)[405] = t406;
    uint64_t t407 = UINT64_C(7437568954088789707);
    ((uint64_t *)t0->data)[406] = t407;
    uint64_t t408 = UINT64_C(7915171836405846582);
    ((uint64_t *)t0->data)[407] = t408;
    uint64_t t409 = UINT64_C(11752651295154297649);
    ((uint64_t *)t0->data)[408] = t409;
    uint64_t t410 = UINT64_C(520574178807700830);
    ((uint64_t *)t0->data)[409] = t410;
    uint64_t t411 = UINT64_C(9984063241072378277);
    ((uint64_t *)t0->data)[410] = t411;
    uint64_t t412 = UINT64_C(16254155646211095029);
    ((uint64_t *)t0->data)[411] = t412;
    uint64_t t413 = UINT64_C(8412807604418121470);
    ((uint64_t *)t0->data)[412] = t413;
    uint64_t t414 = UINT64_C(5609875541891257226);
    ((uint64_t *)t0->data)[413] = t414;
    uint64_t t415 = UINT64_C(11323858615586018348);
    ((uint64_t *)t0->data)[414] = t415;
    uint64_t t416 = UINT64_C(8376971840073549054);
    ((uint64_t *)t0->data)[415] = t416;
    uint64_t t417 = UINT64_C(1383314287233606303);
    ((uint64_t *)t0->data)[416] = t417;
    uint64_t t418 = UINT64_C(15474222835752021056);
    ((uint64_t *)t0->data)[417] = t418;
    uint64_t t419 = UINT64_C(5204145074798490767);
    ((uint64_t *)t0->data)[418] = t419;
    uint64_t t420 = UINT64_C(2167677454434536938);
    ((uint64_t *)t0->data)[419] = t420;
    uint64_t t421 = UINT64_C(10341418833443722943);
    ((uint64_t *)t0->data)[420] = t421;
    uint64_t t422 = UINT64_C(8271005071015654673);
    ((uint64_t *)t0->data)[421] = t422;
    uint64_t t423 = UINT64_C(15537457915439920220);
    ((uint64_t *)t0->data)[422] = t423;
    uint64_t t424 = UINT64_C(10730891177390075310);
    ((uint64_t *)t0->data)[423] = t424;
    uint64_t t425 = UINT64_C(11511496483171570656);
    ((uint64_t *)t0->data)[424] = t425;
    uint64_t t426 = UINT64_C(16026237624051288806);
    ((uint64_t *)t0->data)[425] = t426;
    uint64_t t427 = UINT64_C(11839117319019400126);
    ((uint64_t *)t0->data)[426] = t427;
    uint64_t t428 = UINT64_C(11321351259605636133);
    ((uint64_t *)t0->data)[427] = t428;
    uint64_t t429 = UINT64_C(5895970210948560438);
    ((uint64_t *)t0->data)[428] = t429;
    uint64_t t430 = UINT64_C(3447475526873961356);
    ((uint64_t *)t0->data)[429] = t430;
    uint64_t t431 = UINT64_C(7334775646005305872);
    ((uint64_t *)t0->data)[430] = t431;
    uint64_t t432 = UINT64_C(15954460007382865005);
    ((uint64_t *)t0->data)[431] = t432;
    uint64_t t433 = UINT64_C(6939292427400212706);
    ((uint64_t *)t0->data)[432] = t433;
    uint64_t t434 = UINT64_C(8334626163711782046);
    ((uint64_t *)t0->data)[433] = t434;
    uint64_t t435 = UINT64_C(1912937584935571784);
    ((uint64_t *)t0->data)[434] = t435;
    uint64_t t436 = UINT64_C(12304971244567641760);
    ((uint64_t *)t0->data)[435] = t436;
    uint64_t t437 = UINT64_C(8524679326357320614);
    ((uint64_t *)t0->data)[436] = t437;
    uint64_t t438 = UINT64_C(2204997376562282123);
    ((uint64_t *)t0->data)[437] = t438;
    uint64_t t439 = UINT64_C(3197166419597805379);
    ((uint64_t *)t0->data)[438] = t439;
    uint64_t t440 = UINT64_C(4220875528993937793);
    ((uint64_t *)t0->data)[439] = t440;
    uint64_t t441 = UINT64_C(2803169229572255230);
    ((uint64_t *)t0->data)[440] = t441;
    uint64_t t442 = UINT64_C(5085503808422584221);
    ((uint64_t *)t0->data)[441] = t442;
    uint64_t t443 = UINT64_C(14444799216525086860);
    ((uint64_t *)t0->data)[442] = t443;
    uint64_t t444 = UINT64_C(4570145336765972565);
    ((uint64_t *)t0->data)[443] = t444;
    uint64_t t445 = UINT64_C(9186432380899140933);
    ((uint64_t *)t0->data)[444] = t445;
    uint64_t t446 = UINT64_C(11239615222781363662);
    ((uint64_t *)t0->data)[445] = t446;
    uint64_t t447 = UINT64_C(9872907954749725788);
    ((uint64_t *)t0->data)[446] = t447;
    uint64_t t448 = UINT64_C(10369691348610460342);
    ((uint64_t *)t0->data)[447] = t448;
    uint64_t t449 = UINT64_C(11573842626212501214);
    ((uint64_t *)t0->data)[448] = t449;
    uint64_t t450 = UINT64_C(18049927275724560211);
    ((uint64_t *)t0->data)[449] = t450;
    uint64_t t451 = UINT64_C(15471783285232223897);
    ((uint64_t *)t0->data)[450] = t451;
    uint64_t t452 = UINT64_C(16134745906572777443);
    ((uint64_t *)t0->data)[451] = t452;
    uint64_t t453 = UINT64_C(13149419803421182712);
    ((uint64_t *)t0->data)[452] = t453;
    uint64_t t454 = UINT64_C(14564139292183438565);
    ((uint64_t *)t0->data)[453] = t454;
    uint64_t t455 = UINT64_C(2088698177441502777);
    ((uint64_t *)t0->data)[454] = t455;
    uint64_t t456 = UINT64_C(15099871677732932330);
    ((uint64_t *)t0->data)[455] = t456;
    uint64_t t457 = UINT64_C(5679318949880730421);
    ((uint64_t *)t0->data)[456] = t457;
    uint64_t t458 = UINT64_C(16491038769688081874);
    ((uint64_t *)t0->data)[457] = t458;
    uint64_t t459 = UINT64_C(1684901764271550206);
    ((uint64_t *)t0->data)[458] = t459;
    uint64_t t460 = UINT64_C(6019498834983443029);
    ((uint64_t *)t0->data)[459] = t460;
    uint64_t t461 = UINT64_C(8308552077872645018);
    ((uint64_t *)t0->data)[460] = t461;
    uint64_t t462 = UINT64_C(2774412133178445207);
    ((uint64_t *)t0->data)[461] = t462;
    uint64_t t463 = UINT64_C(2993471197969887147);
    ((uint64_t *)t0->data)[462] = t463;
    uint64_t t464 = UINT64_C(8756104692490586069);
    ((uint64_t *)t0->data)[463] = t464;
    uint64_t t465 = UINT64_C(7404378077533100169);
    ((uint64_t *)t0->data)[464] = t465;
    uint64_t t466 = UINT64_C(11391825116471223489);
    ((uint64_t *)t0->data)[465] = t466;
    uint64_t t467 = UINT64_C(17128408637045999621);
    ((uint64_t *)t0->data)[466] = t467;
    uint64_t t468 = UINT64_C(5816122712455824169);
    ((uint64_t *)t0->data)[467] = t468;
    uint64_t t469 = UINT64_C(5531291136777113635);
    ((uint64_t *)t0->data)[468] = t469;
    uint64_t t470 = UINT64_C(7400684525794093602);
    ((uint64_t *)t0->data)[469] = t470;
    uint64_t t471 = UINT64_C(2421696223438995901);
    ((uint64_t *)t0->data)[470] = t471;
    uint64_t t472 = UINT64_C(2746718911238191773);
    ((uint64_t *)t0->data)[471] = t472;
    uint64_t t473 = UINT64_C(2297623779240041360);
    ((uint64_t *)t0->data)[472] = t473;
    uint64_t t474 = UINT64_C(15514986454711725499);
    ((uint64_t *)t0->data)[473] = t474;
    uint64_t t475 = UINT64_C(13355177993350187464);
    ((uint64_t *)t0->data)[474] = t475;
    uint64_t t476 = UINT64_C(2151598180055853022);
    ((uint64_t *)t0->data)[475] = t476;
    uint64_t t477 = UINT64_C(14933732441462847914);
    ((uint64_t *)t0->data)[476] = t477;
    uint64_t t478 = UINT64_C(17651243408385815107);
    ((uint64_t *)t0->data)[477] = t478;
    uint64_t t479 = UINT64_C(4086544267540179726);
    ((uint64_t *)t0->data)[478] = t479;
    uint64_t t480 = UINT64_C(3960368502933186560);
    ((uint64_t *)t0->data)[479] = t480;
    uint64_t t481 = UINT64_C(16948614951473504462);
    ((uint64_t *)t0->data)[480] = t481;
    uint64_t t482 = UINT64_C(11262612224635188739);
    ((uint64_t *)t0->data)[481] = t482;
    uint64_t t483 = UINT64_C(12613511070148831882);
    ((uint64_t *)t0->data)[482] = t483;
    uint64_t t484 = UINT64_C(2706199935239343179);
    ((uint64_t *)t0->data)[483] = t484;
    uint64_t t485 = UINT64_C(10054459213633325149);
    ((uint64_t *)t0->data)[484] = t485;
    uint64_t t486 = UINT64_C(17640957734094436437);
    ((uint64_t *)t0->data)[485] = t486;
    uint64_t t487 = UINT64_C(15290986714861486531);
    ((uint64_t *)t0->data)[486] = t487;
    uint64_t t488 = UINT64_C(16616573458614039565);
    ((uint64_t *)t0->data)[487] = t488;
    uint64_t t489 = UINT64_C(2626432152093131908);
    ((uint64_t *)t0->data)[488] = t489;
    uint64_t t490 = UINT64_C(14024745482209308341);
    ((uint64_t *)t0->data)[489] = t490;
    uint64_t t491 = UINT64_C(12344195406125417964);
    ((uint64_t *)t0->data)[490] = t491;
    uint64_t t492 = UINT64_C(7167044992416702836);
    ((uint64_t *)t0->data)[491] = t492;
    uint64_t t493 = UINT64_C(11933989054878784040);
    ((uint64_t *)t0->data)[492] = t493;
    uint64_t t494 = UINT64_C(1255659969011027721);
    ((uint64_t *)t0->data)[493] = t494;
    uint64_t t495 = UINT64_C(3240842176865726111);
    ((uint64_t *)t0->data)[494] = t495;
    uint64_t t496 = UINT64_C(795178308456769763);
    ((uint64_t *)t0->data)[495] = t496;
    uint64_t t497 = UINT64_C(12389083385239203825);
    ((uint64_t *)t0->data)[496] = t497;
    uint64_t t498 = UINT64_C(6408553047871587981);
    ((uint64_t *)t0->data)[497] = t498;
    uint64_t t499 = UINT64_C(14331996049216472800);
    ((uint64_t *)t0->data)[498] = t499;
    uint64_t t500 = UINT64_C(3362936192376505047);
    ((uint64_t *)t0->data)[499] = t500;
    uint64_t t501 = UINT64_C(1486633608756523830);
    ((uint64_t *)t0->data)[500] = t501;
    uint64_t t502 = UINT64_C(8937438391818961808);
    ((uint64_t *)t0->data)[501] = t502;
    uint64_t t503 = UINT64_C(15513702763578092231);
    ((uint64_t *)t0->data)[502] = t503;
    uint64_t t504 = UINT64_C(9242607645174922067);
    ((uint64_t *)t0->data)[503] = t504;
    uint64_t t505 = UINT64_C(16999375738341892551);
    ((uint64_t *)t0->data)[504] = t505;
    uint64_t t506 = UINT64_C(225631029947824688);
    ((uint64_t *)t0->data)[505] = t506;
    uint64_t t507 = UINT64_C(5294122026845313316);
    ((uint64_t *)t0->data)[506] = t507;
    uint64_t t508 = UINT64_C(11666909141406975304);
    ((uint64_t *)t0->data)[507] = t508;
    uint64_t t509 = UINT64_C(6576914768872977647);
    ((uint64_t *)t0->data)[508] = t509;
    uint64_t t510 = UINT64_C(13014342141693467190);
    ((uint64_t *)t0->data)[509] = t510;
    uint64_t t511 = UINT64_C(15296769519938257969);
    ((uint64_t *)t0->data)[510] = t511;
    uint64_t t512 = UINT64_C(1344590668019013826);
    ((uint64_t *)t0->data)[511] = t512;
    uint64_t t513 = UINT64_C(8870296219354404);
    ((uint64_t *)t0->data)[512] = t513;
    uint64_t t514 = UINT64_C(1763076921063072981);
    ((uint64_t *)t0->data)[513] = t514;
    uint64_t t515 = UINT64_C(11710831831040350446);
    ((uint64_t *)t0->data)[514] = t515;
    uint64_t t516 = UINT64_C(11042296215092253456);
    ((uint64_t *)t0->data)[515] = t516;
    uint64_t t517 = UINT64_C(12923501896423220822);
    ((uint64_t *)t0->data)[516] = t517;
    uint64_t t518 = UINT64_C(2679459049130362043);
    ((uint64_t *)t0->data)[517] = t518;
    uint64_t t519 = UINT64_C(15149139477832742400);
    ((uint64_t *)t0->data)[518] = t519;
    uint64_t t520 = UINT64_C(2006921612949215342);
    ((uint64_t *)t0->data)[519] = t520;
    uint64_t t521 = UINT64_C(2441159149980359103);
    ((uint64_t *)t0->data)[520] = t521;
    uint64_t t522 = UINT64_C(4254066403785111886);
    ((uint64_t *)t0->data)[521] = t522;
    uint64_t t523 = UINT64_C(10165995291879048302);
    ((uint64_t *)t0->data)[522] = t523;
    uint64_t t524 = UINT64_C(17968517685540419316);
    ((uint64_t *)t0->data)[523] = t524;
    uint64_t t525 = UINT64_C(4067155115498534723);
    ((uint64_t *)t0->data)[524] = t525;
    uint64_t t526 = UINT64_C(14584673823956990486);
    ((uint64_t *)t0->data)[525] = t526;
    uint64_t t527 = UINT64_C(7262306400971602773);
    ((uint64_t *)t0->data)[526] = t527;
    uint64_t t528 = UINT64_C(2599246507224983677);
    ((uint64_t *)t0->data)[527] = t528;
    uint64_t t529 = UINT64_C(1183331494191622178);
    ((uint64_t *)t0->data)[528] = t529;
    uint64_t t530 = UINT64_C(9203696637336472112);
    ((uint64_t *)t0->data)[529] = t530;
    uint64_t t531 = UINT64_C(8684305384778066392);
    ((uint64_t *)t0->data)[530] = t531;
    uint64_t t532 = UINT64_C(452576500022594089);
    ((uint64_t *)t0->data)[531] = t532;
    uint64_t t533 = UINT64_C(7158260433795827572);
    ((uint64_t *)t0->data)[532] = t533;
    uint64_t t534 = UINT64_C(5749101480176103715);
    ((uint64_t *)t0->data)[533] = t534;
    uint64_t t535 = UINT64_C(2141838636388669305);
    ((uint64_t *)t0->data)[534] = t535;
    uint64_t t536 = UINT64_C(13319697665469568251);
    ((uint64_t *)t0->data)[535] = t536;
    uint64_t t537 = UINT64_C(11739738846189583585);
    ((uint64_t *)t0->data)[536] = t537;
    uint64_t t538 = UINT64_C(15704600611932076809);
    ((uint64_t *)t0->data)[537] = t538;
    uint64_t t539 = UINT64_C(17288566729036156523);
    ((uint64_t *)t0->data)[538] = t539;
    uint64_t t540 = UINT64_C(3345333136360207999);
    ((uint64_t *)t0->data)[539] = t540;
    uint64_t t541 = UINT64_C(12225668941959679643);
    ((uint64_t *)t0->data)[540] = t541;
    uint64_t t542 = UINT64_C(13135848755558586049);
    ((uint64_t *)t0->data)[541] = t542;
    uint64_t t543 = UINT64_C(8127707564878445808);
    ((uint64_t *)t0->data)[542] = t543;
    uint64_t t544 = UINT64_C(11020438739076919854);
    ((uint64_t *)t0->data)[543] = t544;
    uint64_t t545 = UINT64_C(13800233257954351967);
    ((uint64_t *)t0->data)[544] = t545;
    uint64_t t546 = UINT64_C(10719452353263111411);
    ((uint64_t *)t0->data)[545] = t546;
    uint64_t t547 = UINT64_C(4467639418469323241);
    ((uint64_t *)t0->data)[546] = t547;
    uint64_t t548 = UINT64_C(13341252870622785523);
    ((uint64_t *)t0->data)[547] = t548;
    uint64_t t549 = UINT64_C(7043015398453076736);
    ((uint64_t *)t0->data)[548] = t549;
    uint64_t t550 = UINT64_C(13802777531561938248);
    ((uint64_t *)t0->data)[549] = t550;
    uint64_t t551 = UINT64_C(2597087673064131360);
    ((uint64_t *)t0->data)[550] = t551;
    uint64_t t552 = UINT64_C(18196619797102886407);
    ((uint64_t *)t0->data)[551] = t552;
    uint64_t t553 = UINT64_C(17222554220133987378);
    ((uint64_t *)t0->data)[552] = t553;
    uint64_t t554 = UINT64_C(11603572837337492490);
    ((uint64_t *)t0->data)[553] = t554;
    uint64_t t555 = UINT64_C(9373650498706682568);
    ((uint64_t *)t0->data)[554] = t555;
    uint64_t t556 = UINT64_C(15247985213323458255);
    ((uint64_t *)t0->data)[555] = t556;
    uint64_t t557 = UINT64_C(2826050093225892884);
    ((uint64_t *)t0->data)[556] = t557;
    uint64_t t558 = UINT64_C(7047939442312345917);
    ((uint64_t *)t0->data)[557] = t558;
    uint64_t t559 = UINT64_C(1975862676241125979);
    ((uint64_t *)t0->data)[558] = t559;
    uint64_t t560 = UINT64_C(8471065344236531211);
    ((uint64_t *)t0->data)[559] = t560;
    uint64_t t561 = UINT64_C(10781433328192619353);
    ((uint64_t *)t0->data)[560] = t561;
    uint64_t t562 = UINT64_C(12710259184248419661);
    ((uint64_t *)t0->data)[561] = t562;
    uint64_t t563 = UINT64_C(6983092299355911633);
    ((uint64_t *)t0->data)[562] = t563;
    uint64_t t564 = UINT64_C(8891398163252015007);
    ((uint64_t *)t0->data)[563] = t564;
    uint64_t t565 = UINT64_C(18232837537224201402);
    ((uint64_t *)t0->data)[564] = t565;
    uint64_t t566 = UINT64_C(10128874404256367960);
    ((uint64_t *)t0->data)[565] = t566;
    uint64_t t567 = UINT64_C(1184291664448112016);
    ((uint64_t *)t0->data)[566] = t567;
    uint64_t t568 = UINT64_C(8752186474456668498);
    ((uint64_t *)t0->data)[567] = t568;
    uint64_t t569 = UINT64_C(11883874832968622155);
    ((uint64_t *)t0->data)[568] = t569;
    uint64_t t570 = UINT64_C(8304258407043758711);
    ((uint64_t *)t0->data)[569] = t570;
    uint64_t t571 = UINT64_C(13031437632736158055);
    ((uint64_t *)t0->data)[570] = t571;
    uint64_t t572 = UINT64_C(11394657882570178521);
    ((uint64_t *)t0->data)[571] = t572;
    uint64_t t573 = UINT64_C(11346359947151974253);
    ((uint64_t *)t0->data)[572] = t573;
    uint64_t t574 = UINT64_C(15207539437603825135);
    ((uint64_t *)t0->data)[573] = t574;
    uint64_t t575 = UINT64_C(6743071165850287963);
    ((uint64_t *)t0->data)[574] = t575;
    uint64_t t576 = UINT64_C(1895531807983368793);
    ((uint64_t *)t0->data)[575] = t576;
    uint64_t t577 = UINT64_C(8070015023023620019);
    ((uint64_t *)t0->data)[576] = t577;
    uint64_t t578 = UINT64_C(15994912017468668362);
    ((uint64_t *)t0->data)[577] = t578;
    uint64_t t579 = UINT64_C(7264555371116116147);
    ((uint64_t *)t0->data)[578] = t579;
    uint64_t t580 = UINT64_C(638838107884199779);
    ((uint64_t *)t0->data)[579] = t580;
    uint64_t t581 = UINT64_C(612060626599877907);
    ((uint64_t *)t0->data)[580] = t581;
    uint64_t t582 = UINT64_C(16368581545287660539);
    ((uint64_t *)t0->data)[581] = t582;
    uint64_t t583 = UINT64_C(2028126038944990910);
    ((uint64_t *)t0->data)[582] = t583;
    uint64_t t584 = UINT64_C(8217932366665821866);
    ((uint64_t *)t0->data)[583] = t584;
    uint64_t t585 = UINT64_C(12715716898990721499);
    ((uint64_t *)t0->data)[584] = t585;
    uint64_t t586 = UINT64_C(4917760284400488853);
    ((uint64_t *)t0->data)[585] = t586;
    uint64_t t587 = UINT64_C(4689038209317479950);
    ((uint64_t *)t0->data)[586] = t587;
    uint64_t t588 = UINT64_C(15570055495392019914);
    ((uint64_t *)t0->data)[587] = t588;
    uint64_t t589 = UINT64_C(7353589116749496814);
    ((uint64_t *)t0->data)[588] = t589;
    uint64_t t590 = UINT64_C(6461588461223219363);
    ((uint64_t *)t0->data)[589] = t590;
    uint64_t t591 = UINT64_C(16737230234434607639);
    ((uint64_t *)t0->data)[590] = t591;
    uint64_t t592 = UINT64_C(10643751583066909176);
    ((uint64_t *)t0->data)[591] = t592;
    uint64_t t593 = UINT64_C(13889371344374910415);
    ((uint64_t *)t0->data)[592] = t593;
    uint64_t t594 = UINT64_C(14623784806974468748);
    ((uint64_t *)t0->data)[593] = t594;
    uint64_t t595 = UINT64_C(6280119077769544053);
    ((uint64_t *)t0->data)[594] = t595;
    uint64_t t596 = UINT64_C(5795026310427216669);
    ((uint64_t *)t0->data)[595] = t596;
    uint64_t t597 = UINT64_C(15581542564775929183);
    ((uint64_t *)t0->data)[596] = t597;
    uint64_t t598 = UINT64_C(5344020438314994897);
    ((uint64_t *)t0->data)[597] = t598;
    uint64_t t599 = UINT64_C(17090582320435646615);
    ((uint64_t *)t0->data)[598] = t599;
    uint64_t t600 = UINT64_C(13070392342864893666);
    ((uint64_t *)t0->data)[599] = t600;
    uint64_t t601 = UINT64_C(2499216570383001617);
    ((uint64_t *)t0->data)[600] = t601;
    uint64_t t602 = UINT64_C(5973851566933180981);
    ((uint64_t *)t0->data)[601] = t602;
    uint64_t t603 = UINT64_C(11163195574208743088);
    ((uint64_t *)t0->data)[602] = t603;
    uint64_t t604 = UINT64_C(10686881252049739702);
    ((uint64_t *)t0->data)[603] = t604;
    uint64_t t605 = UINT64_C(7802414647854227001);
    ((uint64_t *)t0->data)[604] = t605;
    uint64_t t606 = UINT64_C(7696730671131205892);
    ((uint64_t *)t0->data)[605] = t606;
    uint64_t t607 = UINT64_C(11939552629336260711);
    ((uint64_t *)t0->data)[606] = t607;
    uint64_t t608 = UINT64_C(8954801150602803298);
    ((uint64_t *)t0->data)[607] = t608;
    uint64_t t609 = UINT64_C(5805966293032425995);
    ((uint64_t *)t0->data)[608] = t609;
    uint64_t t610 = UINT64_C(10608482480047230587);
    ((uint64_t *)t0->data)[609] = t610;
    uint64_t t611 = UINT64_C(4997389530575201269);
    ((uint64_t *)t0->data)[610] = t611;
    uint64_t t612 = UINT64_C(7710978612650642680);
    ((uint64_t *)t0->data)[611] = t612;
    uint64_t t613 = UINT64_C(7716832357345836839);
    ((uint64_t *)t0->data)[612] = t613;
    uint64_t t614 = UINT64_C(15123312752564224361);
    ((uint64_t *)t0->data)[613] = t614;
    uint64_t t615 = UINT64_C(16000314919358148208);
    ((uint64_t *)t0->data)[614] = t615;
    uint64_t t616 = UINT64_C(5766400084981923062);
    ((uint64_t *)t0->data)[615] = t616;
    uint64_t t617 = UINT64_C(11245886267645737076);
    ((uint64_t *)t0->data)[616] = t617;
    uint64_t t618 = UINT64_C(8713884558928322285);
    ((uint64_t *)t0->data)[617] = t618;
    uint64_t t619 = UINT64_C(7910921931260759656);
    ((uint64_t *)t0->data)[618] = t619;
    uint64_t t620 = UINT64_C(17192478743862940141);
    ((uint64_t *)t0->data)[619] = t620;
    uint64_t t621 = UINT64_C(3651028258442904531);
    ((uint64_t *)t0->data)[620] = t621;
    uint64_t t622 = UINT64_C(4208705969817343911);
    ((uint64_t *)t0->data)[621] = t622;
    uint64_t t623 = UINT64_C(3568641929344250749);
    ((uint64_t *)t0->data)[622] = t623;
    uint64_t t624 = UINT64_C(7493701010274154640);
    ((uint64_t *)t0->data)[623] = t624;
    uint64_t t625 = UINT64_C(2245920858524015772);
    ((uint64_t *)t0->data)[624] = t625;
    uint64_t t626 = UINT64_C(13159017457951468389);
    ((uint64_t *)t0->data)[625] = t626;
    uint64_t t627 = UINT64_C(12290633441485835508);
    ((uint64_t *)t0->data)[626] = t627;
    uint64_t t628 = UINT64_C(17599068061438200851);
    ((uint64_t *)t0->data)[627] = t628;
    uint64_t t629 = UINT64_C(18107352842948477138);
    ((uint64_t *)t0->data)[628] = t629;
    uint64_t t630 = UINT64_C(3841784002685309084);
    ((uint64_t *)t0->data)[629] = t630;
    uint64_t t631 = UINT64_C(3972025232192455038);
    ((uint64_t *)t0->data)[630] = t631;
    uint64_t t632 = UINT64_C(7780701379940603769);
    ((uint64_t *)t0->data)[631] = t632;
    uint64_t t633 = UINT64_C(14773200954226001784);
    ((uint64_t *)t0->data)[632] = t633;
    uint64_t t634 = UINT64_C(16368109790951669962);
    ((uint64_t *)t0->data)[633] = t634;
    uint64_t t635 = UINT64_C(11498059885876068682);
    ((uint64_t *)t0->data)[634] = t635;
    uint64_t t636 = UINT64_C(331717439817162336);
    ((uint64_t *)t0->data)[635] = t636;
    uint64_t t637 = UINT64_C(18209951341142539931);
    ((uint64_t *)t0->data)[636] = t637;
    uint64_t t638 = UINT64_C(639100052003347099);
    ((uint64_t *)t0->data)[637] = t638;
    uint64_t t639 = UINT64_C(10347169565922244001);
    ((uint64_t *)t0->data)[638] = t639;
    uint64_t t640 = UINT64_C(13093097841025825382);
    ((uint64_t *)t0->data)[639] = t640;
    uint64_t t641 = UINT64_C(2526013881820679475);
    ((uint64_t *)t0->data)[640] = t641;
    uint64_t t642 = UINT64_C(4894708394808468861);
    ((uint64_t *)t0->data)[641] = t642;
    uint64_t t643 = UINT64_C(4217798054095379555);
    ((uint64_t *)t0->data)[642] = t643;
    uint64_t t644 = UINT64_C(2415982786774940751);
    ((uint64_t *)t0->data)[643] = t644;
    uint64_t t645 = UINT64_C(2008219703699744969);
    ((uint64_t *)t0->data)[644] = t645;
    uint64_t t646 = UINT64_C(6034935405124924712);
    ((uint64_t *)t0->data)[645] = t646;
    uint64_t t647 = UINT64_C(16377935039880138091);
    ((uint64_t *)t0->data)[646] = t647;
    uint64_t t648 = UINT64_C(15469949637801139582);
    ((uint64_t *)t0->data)[647] = t648;
    uint64_t t649 = UINT64_C(6813989660423069229);
    ((uint64_t *)t0->data)[648] = t649;
    uint64_t t650 = UINT64_C(3171782229498906237);
    ((uint64_t *)t0->data)[649] = t650;
    uint64_t t651 = UINT64_C(12757488664123869734);
    ((uint64_t *)t0->data)[650] = t651;
    uint64_t t652 = UINT64_C(4587441767303016857);
    ((uint64_t *)t0->data)[651] = t652;
    uint64_t t653 = UINT64_C(1011542511767058351);
    ((uint64_t *)t0->data)[652] = t653;
    uint64_t t654 = UINT64_C(1218420902424652599);
    ((uint64_t *)t0->data)[653] = t654;
    uint64_t t655 = UINT64_C(11452069637570869555);
    ((uint64_t *)t0->data)[654] = t655;
    uint64_t t656 = UINT64_C(15332250653395824223);
    ((uint64_t *)t0->data)[655] = t656;
    uint64_t t657 = UINT64_C(9318912313336593440);
    ((uint64_t *)t0->data)[656] = t657;
    uint64_t t658 = UINT64_C(10499356348280572422);
    ((uint64_t *)t0->data)[657] = t658;
    uint64_t t659 = UINT64_C(17042034373048666488);
    ((uint64_t *)t0->data)[658] = t659;
    uint64_t t660 = UINT64_C(1805505087651779950);
    ((uint64_t *)t0->data)[659] = t660;
    uint64_t t661 = UINT64_C(13083730121955101027);
    ((uint64_t *)t0->data)[660] = t661;
    uint64_t t662 = UINT64_C(9926866826056072641);
    ((uint64_t *)t0->data)[661] = t662;
    uint64_t t663 = UINT64_C(12395083137174176754);
    ((uint64_t *)t0->data)[662] = t663;
    uint64_t t664 = UINT64_C(13014086693993705056);
    ((uint64_t *)t0->data)[663] = t664;
    uint64_t t665 = UINT64_C(18092419734315653769);
    ((uint64_t *)t0->data)[664] = t665;
    uint64_t t666 = UINT64_C(4496402702769466389);
    ((uint64_t *)t0->data)[665] = t666;
    uint64_t t667 = UINT64_C(4275128525646469625);
    ((uint64_t *)t0->data)[666] = t667;
    uint64_t t668 = UINT64_C(16718947186147009622);
    ((uint64_t *)t0->data)[667] = t668;
    uint64_t t669 = UINT64_C(2644524053331857687);
    ((uint64_t *)t0->data)[668] = t669;
    uint64_t t670 = UINT64_C(16665345306739798209);
    ((uint64_t *)t0->data)[669] = t670;
    uint64_t t671 = UINT64_C(756689505943647349);
    ((uint64_t *)t0->data)[670] = t671;
    uint64_t t672 = UINT64_C(6332958748006341455);
    ((uint64_t *)t0->data)[671] = t672;
    uint64_t t673 = UINT64_C(5397518675852254155);
    ((uint64_t *)t0->data)[672] = t673;
    uint64_t t674 = UINT64_C(3282372277507744968);
    ((uint64_t *)t0->data)[673] = t674;
    uint64_t t675 = UINT64_C(15124857616913606283);
    ((uint64_t *)t0->data)[674] = t675;
    uint64_t t676 = UINT64_C(9958173582926173484);
    ((uint64_t *)t0->data)[675] = t676;
    uint64_t t677 = UINT64_C(550475751710050266);
    ((uint64_t *)t0->data)[676] = t677;
    uint64_t t678 = UINT64_C(9535384695938759828);
    ((uint64_t *)t0->data)[677] = t678;
    uint64_t t679 = UINT64_C(11027794851313865315);
    ((uint64_t *)t0->data)[678] = t679;
    uint64_t t680 = UINT64_C(1895999114042080393);
    ((uint64_t *)t0->data)[679] = t680;
    uint64_t t681 = UINT64_C(17795970715748483584);
    ((uint64_t *)t0->data)[680] = t681;
    uint64_t t682 = UINT64_C(3512907883609256988);
    ((uint64_t *)t0->data)[681] = t682;
    uint64_t t683 = UINT64_C(10170876972722661254);
    ((uint64_t *)t0->data)[682] = t683;
    uint64_t t684 = UINT64_C(5100888107877796098);
    ((uint64_t *)t0->data)[683] = t684;
    uint64_t t685 = UINT64_C(14766188770308692257);
    ((uint64_t *)t0->data)[684] = t685;
    uint64_t t686 = UINT64_C(5664728055166256274);
    ((uint64_t *)t0->data)[685] = t686;
    uint64_t t687 = UINT64_C(1867780161745570575);
    ((uint64_t *)t0->data)[686] = t687;
    uint64_t t688 = UINT64_C(5069314540135811628);
    ((uint64_t *)t0->data)[687] = t688;
    uint64_t t689 = UINT64_C(10826357501146152497);
    ((uint64_t *)t0->data)[688] = t689;
    uint64_t t690 = UINT64_C(8428576418859462269);
    ((uint64_t *)t0->data)[689] = t690;
    uint64_t t691 = UINT64_C(6489498281288268568);
    ((uint64_t *)t0->data)[690] = t691;
    uint64_t t692 = UINT64_C(248384571951887537);
    ((uint64_t *)t0->data)[691] = t692;
    uint64_t t693 = UINT64_C(14408891171920865889);
    ((uint64_t *)t0->data)[692] = t693;
    uint64_t t694 = UINT64_C(3830179243734057519);
    ((uint64_t *)t0->data)[693] = t694;
    uint64_t t695 = UINT64_C(10976374785232997173);
    ((uint64_t *)t0->data)[694] = t695;
    uint64_t t696 = UINT64_C(12375273678367885408);
    ((uint64_t *)t0->data)[695] = t696;
    uint64_t t697 = UINT64_C(14917570089431431088);
    ((uint64_t *)t0->data)[696] = t697;
    uint64_t t698 = UINT64_C(5317296011783481118);
    ((uint64_t *)t0->data)[697] = t698;
    uint64_t t699 = UINT64_C(8812437177215009958);
    ((uint64_t *)t0->data)[698] = t699;
    uint64_t t700 = UINT64_C(15702128452263965086);
    ((uint64_t *)t0->data)[699] = t700;
    uint64_t t701 = UINT64_C(1418237564682130775);
    ((uint64_t *)t0->data)[700] = t701;
    uint64_t t702 = UINT64_C(8287918193617750527);
    ((uint64_t *)t0->data)[701] = t702;
    uint64_t t703 = UINT64_C(5641726496814939044);
    ((uint64_t *)t0->data)[702] = t703;
    uint64_t t704 = UINT64_C(18399300296243087930);
    ((uint64_t *)t0->data)[703] = t704;
    uint64_t t705 = UINT64_C(6176181444192939950);
    ((uint64_t *)t0->data)[704] = t705;
    uint64_t t706 = UINT64_C(13286219625023629664);
    ((uint64_t *)t0->data)[705] = t706;
    uint64_t t707 = UINT64_C(14609847597738937780);
    ((uint64_t *)t0->data)[706] = t707;
    uint64_t t708 = UINT64_C(15778618041730427743);
    ((uint64_t *)t0->data)[707] = t708;
    uint64_t t709 = UINT64_C(13113915167160321176);
    ((uint64_t *)t0->data)[708] = t709;
    uint64_t t710 = UINT64_C(3534397173597697283);
    ((uint64_t *)t0->data)[709] = t710;
    uint64_t t711 = UINT64_C(16753315048725296654);
    ((uint64_t *)t0->data)[710] = t711;
    uint64_t t712 = UINT64_C(2378655170733740360);
    ((uint64_t *)t0->data)[711] = t712;
    uint64_t t713 = UINT64_C(17894101054940110861);
    ((uint64_t *)t0->data)[712] = t713;
    uint64_t t714 = UINT64_C(551298419243755034);
    ((uint64_t *)t0->data)[713] = t714;
    uint64_t t715 = UINT64_C(14177640314441820846);
    ((uint64_t *)t0->data)[714] = t715;
    uint64_t t716 = UINT64_C(18011171644070679608);
    ((uint64_t *)t0->data)[715] = t716;
    uint64_t t717 = UINT64_C(1942137629605578202);
    ((uint64_t *)t0->data)[716] = t717;
    uint64_t t718 = UINT64_C(17704970308598820532);
    ((uint64_t *)t0->data)[717] = t718;
    uint64_t t719 = UINT64_C(10820688583425137796);
    ((uint64_t *)t0->data)[718] = t719;
    uint64_t t720 = UINT64_C(319261663834750185);
    ((uint64_t *)t0->data)[719] = t720;
    uint64_t t721 = UINT64_C(17320020179565189708);
    ((uint64_t *)t0->data)[720] = t721;
    uint64_t t722 = UINT64_C(10828766552733203588);
    ((uint64_t *)t0->data)[721] = t722;
    uint64_t t723 = UINT64_C(11254165892366229437);
    ((uint64_t *)t0->data)[722] = t723;
    uint64_t t724 = UINT64_C(5921710089078452638);
    ((uint64_t *)t0->data)[723] = t724;
    uint64_t t725 = UINT64_C(1692791583615940497);
    ((uint64_t *)t0->data)[724] = t725;
    uint64_t t726 = UINT64_C(3154220012138640370);
    ((uint64_t *)t0->data)[725] = t726;
    uint64_t t727 = UINT64_C(2462272376968205830);
    ((uint64_t *)t0->data)[726] = t727;
    uint64_t t728 = UINT64_C(5215882904155809664);
    ((uint64_t *)t0->data)[727] = t728;
    uint64_t t729 = UINT64_C(9063345109742779520);
    ((uint64_t *)t0->data)[728] = t729;
    uint64_t t730 = UINT64_C(10012495044321978752);
    ((uint64_t *)t0->data)[729] = t730;
    uint64_t t731 = UINT64_C(2282028593076952567);
    ((uint64_t *)t0->data)[730] = t731;
    uint64_t t732 = UINT64_C(16490284710305269338);
    ((uint64_t *)t0->data)[731] = t732;
    uint64_t t733 = UINT64_C(11358175869672944140);
    ((uint64_t *)t0->data)[732] = t733;
    uint64_t t734 = UINT64_C(2648366387851958704);
    ((uint64_t *)t0->data)[733] = t734;
    uint64_t t735 = UINT64_C(2535530668932196013);
    ((uint64_t *)t0->data)[734] = t735;
    uint64_t t736 = UINT64_C(15386192992268326902);
    ((uint64_t *)t0->data)[735] = t736;
    uint64_t t737 = UINT64_C(6797681746413993003);
    ((uint64_t *)t0->data)[736] = t737;
    uint64_t t738 = UINT64_C(9131737009282615627);
    ((uint64_t *)t0->data)[737] = t738;
    uint64_t t739 = UINT64_C(744965241806492274);
    ((uint64_t *)t0->data)[738] = t739;
    uint64_t t740 = UINT64_C(15534171479957703942);
    ((uint64_t *)t0->data)[739] = t740;
    uint64_t t741 = UINT64_C(11406512201534848823);
    ((uint64_t *)t0->data)[740] = t741;
    uint64_t t742 = UINT64_C(1724859165393741376);
    ((uint64_t *)t0->data)[741] = t742;
    uint64_t t743 = UINT64_C(2131804225590070214);
    ((uint64_t *)t0->data)[742] = t743;
    uint64_t t744 = UINT64_C(10649852818715990109);
    ((uint64_t *)t0->data)[743] = t744;
    uint64_t t745 = UINT64_C(7348272751505534329);
    ((uint64_t *)t0->data)[744] = t745;
    uint64_t t746 = UINT64_C(15418610264624661717);
    ((uint64_t *)t0->data)[745] = t746;
    uint64_t t747 = UINT64_C(14030296408486517359);
    ((uint64_t *)t0->data)[746] = t747;
    uint64_t t748 = UINT64_C(6426639016335384064);
    ((uint64_t *)t0->data)[747] = t748;
    uint64_t t749 = UINT64_C(14857241317133980380);
    ((uint64_t *)t0->data)[748] = t749;
    uint64_t t750 = UINT64_C(8982836549816060296);
    ((uint64_t *)t0->data)[749] = t750;
    uint64_t t751 = UINT64_C(2847738978322528776);
    ((uint64_t *)t0->data)[750] = t751;
    uint64_t t752 = UINT64_C(14275200949057556108);
    ((uint64_t *)t0->data)[751] = t752;
    uint64_t t753 = UINT64_C(1517491100508351526);
    ((uint64_t *)t0->data)[752] = t753;
    uint64_t t754 = UINT64_C(11487065943069529588);
    ((uint64_t *)t0->data)[753] = t754;
    uint64_t t755 = UINT64_C(7252270709068430025);
    ((uint64_t *)t0->data)[754] = t755;
    uint64_t t756 = UINT64_C(1454069630547688509);
    ((uint64_t *)t0->data)[755] = t756;
    uint64_t t757 = UINT64_C(879136823698237927);
    ((uint64_t *)t0->data)[756] = t757;
    uint64_t t758 = UINT64_C(764541931096396549);
    ((uint64_t *)t0->data)[757] = t758;
    uint64_t t759 = UINT64_C(16628452526739142958);
    ((uint64_t *)t0->data)[758] = t759;
    uint64_t t760 = UINT64_C(8210570252116953863);
    ((uint64_t *)t0->data)[759] = t760;
    uint64_t t761 = UINT64_C(17419012767447246106);
    ((uint64_t *)t0->data)[760] = t761;
    uint64_t t762 = UINT64_C(16656819168530874484);
    ((uint64_t *)t0->data)[761] = t762;
    uint64_t t763 = UINT64_C(10879562253146277412);
    ((uint64_t *)t0->data)[762] = t763;
    uint64_t t764 = UINT64_C(9340840147615694245);
    ((uint64_t *)t0->data)[763] = t764;
    uint64_t t765 = UINT64_C(6892625624787444041);
    ((uint64_t *)t0->data)[764] = t765;
    uint64_t t766 = UINT64_C(6239858431661771035);
    ((uint64_t *)t0->data)[765] = t766;
    uint64_t t767 = UINT64_C(10484131262376733793);
    ((uint64_t *)t0->data)[766] = t767;
    uint64_t t768 = UINT64_C(15135908441777759839);
    ((uint64_t *)t0->data)[767] = t768;
    uint64_t t769 = UINT64_C(3591372000141165328);
    ((uint64_t *)t0->data)[768] = t769;
    uint64_t t770 = UINT64_C(17394508730963952016);
    ((uint64_t *)t0->data)[769] = t770;
    uint64_t t771 = UINT64_C(11925077963498648480);
    ((uint64_t *)t0->data)[770] = t771;
    uint64_t t772 = UINT64_C(2231224496660291273);
    ((uint64_t *)t0->data)[771] = t772;
    uint64_t t773 = UINT64_C(8127998803539291684);
    ((uint64_t *)t0->data)[772] = t773;
    uint64_t t774 = UINT64_C(16292452481085749975);
    ((uint64_t *)t0->data)[773] = t774;
    uint64_t t775 = UINT64_C(16488107566197090);
    ((uint64_t *)t0->data)[774] = t775;
    uint64_t t776 = UINT64_C(2060923303336906913);
    ((uint64_t *)t0->data)[775] = t776;
    uint64_t t777 = UINT64_C(14929791059677233801);
    ((uint64_t *)t0->data)[776] = t777;
    uint64_t t778 = UINT64_C(15052228947759922034);
    ((uint64_t *)t0->data)[777] = t778;
    uint64_t t779 = UINT64_C(8630622898638529667);
    ((uint64_t *)t0->data)[778] = t779;
    uint64_t t780 = UINT64_C(7467898009369859339);
    ((uint64_t *)t0->data)[779] = t780;
    uint64_t t781 = UINT64_C(17930561480947107081);
    ((uint64_t *)t0->data)[780] = t781;
    return t0;
    tom_rt_unreachable(6, 1);
}

/* def case_de — candide.tom:240 */
static int64_t tom_u1_tom_f_case_de(int64_t v_colonne_158, int64_t v_rang_159) {
    /* 241:5 */
    int64_t t0 = v_rang_159;
    int64_t t1 = INT64_C(8);
    int64_t t2 = tom_mul_i64(t0, t1, 241, 12);
    int64_t t3 = v_colonne_158;
    int64_t t4 = tom_add_i64(t2, t3, 241, 12);
    return t4;
    tom_rt_unreachable(240, 1);
}

/* def colonne_de — candide.tom:243 */
static int64_t tom_u1_tom_f_colonne_de(int64_t v_c_160) {
    /* 244:5 */
    int64_t t0 = v_c_160;
    int64_t t1 = INT64_C(8);
    int64_t t2 = (t0 % t1);
    return t2;
    tom_rt_unreachable(243, 1);
}

/* def rang_de — candide.tom:246 */
static int64_t tom_u1_tom_f_rang_de(int64_t v_c_161) {
    /* 247:5 */
    int64_t t0 = v_c_161;
    int64_t t1 = INT64_C(8);
    int64_t t2 = (t0 / t1);
    return t2;
    tom_rt_unreachable(246, 1);
}

/* def type_piece — candide.tom:249 */
static int64_t tom_u1_tom_f_type_piece(int64_t v_p_162) {
    /* 250:5 */
    int64_t t0 = v_p_162;
    int64_t t1 = INT64_C(0);
    bool t2 = t0 < t1;
    if (t2) {
        /* 251:9 */
        int64_t t3 = INT64_C(0);
        int64_t t4 = v_p_162;
        int64_t t5 = tom_sub_i64(t3, t4, 251, 16);
        return t5;
    }
    /* 252:5 */
    int64_t t6 = v_p_162;
    return t6;
    tom_rt_unreachable(249, 1);
}

/* def couleur_piece — candide.tom:254 */
static int64_t tom_u1_tom_f_couleur_piece(int64_t v_p_163) {
    /* 256:5 */
    int64_t t0 = v_p_163;
    int64_t t1 = INT64_C(0);
    bool t2 = t0 > t1;
    if (t2) {
        /* 257:9 */
        int64_t t3 = INT64_C(0);
        return t3;
    }
    /* 258:5 */
    int64_t t4 = v_p_163;
    int64_t t5 = INT64_C(0);
    bool t6 = t4 < t5;
    if (t6) {
        /* 259:9 */
        int64_t t7 = INT64_C(1);
        return t7;
    }
    /* 260:5 */
    int64_t t8 = -INT64_C(1);
    return t8;
    tom_rt_unreachable(254, 1);
}

/* def signe — candide.tom:262 */
static int64_t tom_u1_tom_f_signe(int64_t v_couleur_164) {
    /* 263:5 */
    int64_t t0 = v_couleur_164;
    int64_t t1 = INT64_C(0);
    bool t2 = t0 == t1;
    if (t2) {
        /* 264:9 */
        int64_t t3 = INT64_C(1);
        return t3;
    }
    /* 265:5 */
    int64_t t4 = -INT64_C(1);
    return t4;
    tom_rt_unreachable(262, 1);
}

/* def adversaire — candide.tom:267 */
static int64_t tom_u1_tom_f_adversaire(int64_t v_couleur_165) {
    /* 268:5 */
    int64_t t0 = INT64_C(1);
    int64_t t1 = v_couleur_165;
    int64_t t2 = tom_sub_i64(t0, t1, 268, 12);
    return t2;
    tom_rt_unreachable(267, 1);
}

/* def fabriquer_piece — candide.tom:270 */
static int64_t tom_u1_tom_f_fabriquer_piece(int64_t v_couleur_166, int64_t v_t_167) {
    /* 271:5 */
    int64_t t0 = v_couleur_166;
    int64_t t1 = INT64_C(0);
    bool t2 = t0 == t1;
    if (t2) {
        /* 272:9 */
        int64_t t3 = v_t_167;
        return t3;
    }
    /* 273:5 */
    int64_t t4 = INT64_C(0);
    int64_t t5 = v_t_167;
    int64_t t6 = tom_sub_i64(t4, t5, 273, 12);
    return t6;
    tom_rt_unreachable(270, 1);
}

/* def valeur_piece — candide.tom:280 */
static int64_t tom_u1_tom_f_valeur_piece(int64_t v_t_168) {
    /* 281:5 */
    int64_t t0 = v_t_168;
    int64_t t1 = INT64_C(1);
    bool t2 = t0 == t1;
    if (t2) {
        /* 282:9 */
        int64_t t3 = INT64_C(100);
        return t3;
    }
    /* 283:5 */
    int64_t t4 = v_t_168;
    int64_t t5 = INT64_C(2);
    bool t6 = t4 == t5;
    if (t6) {
        /* 284:9 */
        int64_t t7 = INT64_C(300);
        return t7;
    }
    /* 285:5 */
    int64_t t8 = v_t_168;
    int64_t t9 = INT64_C(3);
    bool t10 = t8 == t9;
    if (t10) {
        /* 286:9 */
        int64_t t11 = INT64_C(315);
        return t11;
    }
    /* 287:5 */
    int64_t t12 = v_t_168;
    int64_t t13 = INT64_C(4);
    bool t14 = t12 == t13;
    if (t14) {
        /* 288:9 */
        int64_t t15 = INT64_C(480);
        return t15;
    }
    /* 289:5 */
    int64_t t16 = v_t_168;
    int64_t t17 = INT64_C(5);
    bool t18 = t16 == t17;
    if (t18) {
        /* 290:9 */
        int64_t t19 = INT64_C(920);
        return t19;
    }
    /* 291:5 */
    int64_t t20 = INT64_C(0);
    return t20;
    tom_rt_unreachable(280, 1);
}

/* def plateau_vide — candide.tom:293 */
static tom_arr tom_u1_tom_f_plateau_vide(void) {
    /* 294:5 */
    tom_arr t0 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
    tom_arr v_b_169 = t0;
    /* 295:5 */
    int64_t t1 = INT64_C(0);
    int64_t v_i_170 = t1;
    /* 296:5 */
    for (;;) {
        int64_t t2 = v_i_170;
        int64_t t3 = INT64_C(64);
        bool t4 = t2 < t3;
        if (!t4) break;
        /* 297:9 */
        int64_t t5 = INT64_C(0);
        v_b_169 = tom_arr_push_owned(v_b_169, &t5);
        /* 298:9 */
        int64_t t6 = v_i_170;
        int64_t t7 = INT64_C(1);
        int64_t t8 = (t6 + t7);
        v_i_170 = t8;
    }
    /* 299:5 */
    tom_arr t9 = v_b_169;
    tom_arr_retain(t9);
    tom_arr_release(v_b_169);
    return t9;
    tom_arr_release(v_b_169);
    tom_rt_unreachable(293, 1);
}

/* def position_initiale — candide.tom:301 */
static tom_user__candide__position tom_u1_tom_f_position_initiale(void) {
    /* 303:5 */
    tom_arr t0 = tom_u1_tom_f_plateau_vide();
    tom_arr v_b_171 = t0;
    /* 304:5 */
    tom_arr t1 = tom_arr_new((int64_t)8, sizeof(int64_t), NULL, NULL);
    int64_t t2 = INT64_C(4);
    ((int64_t *)t1->data)[0] = t2;
    int64_t t3 = INT64_C(2);
    ((int64_t *)t1->data)[1] = t3;
    int64_t t4 = INT64_C(3);
    ((int64_t *)t1->data)[2] = t4;
    int64_t t5 = INT64_C(5);
    ((int64_t *)t1->data)[3] = t5;
    int64_t t6 = INT64_C(6);
    ((int64_t *)t1->data)[4] = t6;
    int64_t t7 = INT64_C(3);
    ((int64_t *)t1->data)[5] = t7;
    int64_t t8 = INT64_C(2);
    ((int64_t *)t1->data)[6] = t8;
    int64_t t9 = INT64_C(4);
    ((int64_t *)t1->data)[7] = t9;
    tom_arr v_dos_blanc_172 = t1;
    /* 305:5 */
    tom_arr t10 = tom_arr_new((int64_t)8, sizeof(int64_t), NULL, NULL);
    int64_t t11 = INT64_C(0);
    int64_t t12 = INT64_C(4);
    int64_t t13 = (t11 - t12);
    ((int64_t *)t10->data)[0] = t13;
    int64_t t14 = INT64_C(0);
    int64_t t15 = INT64_C(2);
    int64_t t16 = (t14 - t15);
    ((int64_t *)t10->data)[1] = t16;
    int64_t t17 = INT64_C(0);
    int64_t t18 = INT64_C(3);
    int64_t t19 = (t17 - t18);
    ((int64_t *)t10->data)[2] = t19;
    int64_t t20 = INT64_C(0);
    int64_t t21 = INT64_C(5);
    int64_t t22 = (t20 - t21);
    ((int64_t *)t10->data)[3] = t22;
    int64_t t23 = INT64_C(0);
    int64_t t24 = INT64_C(6);
    int64_t t25 = (t23 - t24);
    ((int64_t *)t10->data)[4] = t25;
    int64_t t26 = INT64_C(0);
    int64_t t27 = INT64_C(3);
    int64_t t28 = (t26 - t27);
    ((int64_t *)t10->data)[5] = t28;
    int64_t t29 = INT64_C(0);
    int64_t t30 = INT64_C(2);
    int64_t t31 = (t29 - t30);
    ((int64_t *)t10->data)[6] = t31;
    int64_t t32 = INT64_C(0);
    int64_t t33 = INT64_C(4);
    int64_t t34 = (t32 - t33);
    ((int64_t *)t10->data)[7] = t34;
    tom_arr v_dos_noir_173 = t10;
    /* 306:5 */
    int64_t t35 = INT64_C(0);
    int64_t v_c_174 = t35;
    /* 307:5 */
    for (;;) {
        int64_t t36 = v_c_174;
        int64_t t37 = INT64_C(8);
        bool t38 = t36 < t37;
        if (!t38) break;
        /* 308:9 */
        int64_t t39 = v_c_174;
        tom_arr_detach(&(v_b_171));
        int64_t *t40 = (int64_t *)tom_arr_at(v_b_171, t39, 308, 9);
        tom_arr t41 = v_dos_blanc_172;
        tom_arr_retain(t41);
        int64_t t42 = v_c_174;
        int64_t t43 = *(int64_t *)tom_arr_at(t41, t42, 308, 16);
        tom_arr_release(t41);
        (*t40) = t43;
        /* 309:9 */
        int64_t t44 = INT64_C(8);
        int64_t t45 = v_c_174;
        int64_t t46 = (t44 + t45);
        tom_arr_detach(&(v_b_171));
        int64_t *t47 = (int64_t *)tom_arr_at(v_b_171, t46, 309, 9);
        int64_t t48 = INT64_C(1);
        (*t47) = t48;
        /* 310:9 */
        int64_t t49 = INT64_C(48);
        int64_t t50 = v_c_174;
        int64_t t51 = (t49 + t50);
        tom_arr_detach(&(v_b_171));
        int64_t *t52 = (int64_t *)tom_arr_at(v_b_171, t51, 310, 9);
        int64_t t53 = INT64_C(0);
        int64_t t54 = INT64_C(1);
        int64_t t55 = (t53 - t54);
        (*t52) = t55;
        /* 311:9 */
        int64_t t56 = INT64_C(56);
        int64_t t57 = v_c_174;
        int64_t t58 = (t56 + t57);
        tom_arr_detach(&(v_b_171));
        int64_t *t59 = (int64_t *)tom_arr_at(v_b_171, t58, 311, 9);
        tom_arr t60 = v_dos_noir_173;
        tom_arr_retain(t60);
        int64_t t61 = v_c_174;
        int64_t t62 = *(int64_t *)tom_arr_at(t60, t61, 311, 21);
        tom_arr_release(t60);
        (*t59) = t62;
        /* 312:9 */
        int64_t t63 = v_c_174;
        int64_t t64 = INT64_C(1);
        int64_t t65 = (t63 + t64);
        v_c_174 = t65;
    }
    /* 313:5 */
    tom_arr t66 = v_b_171;
    tom_arr_retain(t66);
    int64_t t67 = INT64_C(0);
    int64_t t68 = INT64_C(15);
    int64_t t69 = -INT64_C(1);
    int64_t t70 = INT64_C(0);
    int64_t t71 = INT64_C(1);
    tom_user__candide__position t72 = (tom_user__candide__position){ .plateau = t66, .camp = t67, .roques = t68, .ep = t69, .demi = t70, .plein = t71 };
    tom_retain_user__candide__position(&(t72));
    tom_arr_release(t66);
    tom_arr_release(v_dos_noir_173);
    tom_arr_release(v_dos_blanc_172);
    tom_arr_release(v_b_171);
    return t72;
    tom_arr_release(v_dos_noir_173);
    tom_arr_release(v_dos_blanc_172);
    tom_arr_release(v_b_171);
    tom_rt_unreachable(301, 1);
}

/* def trouver_roi — candide.tom:315 */
static int64_t tom_u1_tom_f_trouver_roi(tom_arr v_b_175, int64_t v_couleur_176) {
    /* 316:5 */
    int64_t t0 = v_couleur_176;
    int64_t t1 = INT64_C(6);
    int64_t t2 = tom_u1_tom_f_fabriquer_piece(t0, t1);
    int64_t v_cible_177 = t2;
    /* 317:5 */
    int64_t t3 = INT64_C(0);
    int64_t v_c_178 = t3;
    /* 318:5 */
    for (;;) {
        int64_t t4 = v_c_178;
        int64_t t5 = INT64_C(64);
        bool t6 = t4 < t5;
        if (!t6) break;
        /* 319:9 */
        tom_arr t7 = v_b_175;
        tom_arr_retain(t7);
        int64_t t8 = v_c_178;
        int64_t t9 = *(int64_t *)tom_arr_at(t7, t8, 319, 12);
        tom_arr_release(t7);
        int64_t t10 = v_cible_177;
        bool t11 = t9 == t10;
        if (t11) {
            /* 320:13 */
            int64_t t12 = v_c_178;
            tom_arr_release(v_b_175);
            return t12;
        }
        /* 321:9 */
        int64_t t13 = v_c_178;
        int64_t t14 = INT64_C(1);
        int64_t t15 = (t13 + t14);
        v_c_178 = t15;
    }
    /* 322:5 */
    int64_t t16 = -INT64_C(1);
    tom_arr_release(v_b_175);
    return t16;
    tom_arr_release(v_b_175);
    tom_rt_unreachable(315, 1);
}

/* def directions_cavalier — candide.tom:328 */
static tom_arr tom_u1_tom_f_directions_cavalier(void) {
    /* 329:5 */
    tom_arr t0 = tom_arr_new((int64_t)8, sizeof(int64_t), NULL, NULL);
    int64_t t1 = INT64_C(17);
    ((int64_t *)t0->data)[0] = t1;
    int64_t t2 = INT64_C(15);
    ((int64_t *)t0->data)[1] = t2;
    int64_t t3 = INT64_C(10);
    ((int64_t *)t0->data)[2] = t3;
    int64_t t4 = INT64_C(6);
    ((int64_t *)t0->data)[3] = t4;
    int64_t t5 = INT64_C(0);
    int64_t t6 = INT64_C(6);
    int64_t t7 = (t5 - t6);
    ((int64_t *)t0->data)[4] = t7;
    int64_t t8 = INT64_C(0);
    int64_t t9 = INT64_C(10);
    int64_t t10 = (t8 - t9);
    ((int64_t *)t0->data)[5] = t10;
    int64_t t11 = INT64_C(0);
    int64_t t12 = INT64_C(15);
    int64_t t13 = (t11 - t12);
    ((int64_t *)t0->data)[6] = t13;
    int64_t t14 = INT64_C(0);
    int64_t t15 = INT64_C(17);
    int64_t t16 = (t14 - t15);
    ((int64_t *)t0->data)[7] = t16;
    return t0;
    tom_rt_unreachable(328, 1);
}

/* def attaque_par — candide.tom:331 */
static bool tom_u1_tom_f_attaque_par(tom_arr v_b_179, int64_t v_c_180, int64_t v_par_181) {
    /* 332:5 */
    int64_t t0 = v_c_180;
    int64_t t1 = tom_u1_tom_f_colonne_de(t0);
    int64_t v_col_182 = t1;
    /* 333:5 */
    int64_t t2 = v_c_180;
    int64_t t3 = tom_u1_tom_f_rang_de(t2);
    int64_t v_rg_183 = t3;
    /* 334:5 */
    int64_t t4 = v_par_181;
    int64_t t5 = tom_u1_tom_f_signe(t4);
    int64_t v_s_184 = t5;
    /* 336:5 */
    int64_t t6 = v_rg_183;
    int64_t t7 = v_s_184;
    int64_t t8 = tom_sub_i64(t6, t7, 336, 14);
    int64_t v_rp_185 = t8;
    /* 337:5 */
    int64_t t9 = v_rp_185;
    int64_t t10 = INT64_C(0);
    bool t11 = t9 >= t10;
    bool t12 = t11;
    if (t12) {
        int64_t t13 = v_rp_185;
        int64_t t14 = INT64_C(8);
        bool t15 = t13 < t14;
        t12 = t15;
    }
    if (t12) {
        /* 338:9 */
        int64_t t16 = -INT64_C(1);
        int64_t v_dc_186 = t16;
        /* 339:9 */
        for (;;) {
            int64_t t17 = v_dc_186;
            int64_t t18 = INT64_C(1);
            bool t19 = t17 <= t18;
            if (!t19) break;
            /* 340:13 */
            int64_t t20 = v_col_182;
            int64_t t21 = v_dc_186;
            int64_t t22 = tom_add_i64(t20, t21, 340, 22);
            int64_t v_cc_187 = t22;
            /* 341:13 */
            int64_t t23 = v_dc_186;
            int64_t t24 = INT64_C(0);
            bool t25 = t23 != t24;
            bool t26 = t25;
            if (t26) {
                int64_t t27 = v_cc_187;
                int64_t t28 = INT64_C(0);
                bool t29 = t27 >= t28;
                t26 = t29;
            }
            bool t30 = t26;
            if (t30) {
                int64_t t31 = v_cc_187;
                int64_t t32 = INT64_C(8);
                bool t33 = t31 < t32;
                t30 = t33;
            }
            if (t30) {
                /* 342:17 */
                tom_arr t34 = v_b_179;
                tom_arr_retain(t34);
                int64_t t35 = v_rp_185;
                int64_t t36 = INT64_C(8);
                int64_t t37 = (t35 * t36);
                int64_t t38 = v_cc_187;
                int64_t t39 = (t37 + t38);
                int64_t t40 = *(int64_t *)tom_arr_at(t34, t39, 342, 20);
                tom_arr_release(t34);
                int64_t t41 = v_s_184;
                int64_t t42 = INT64_C(1);
                int64_t t43 = (t41 * t42);
                bool t44 = t40 == t43;
                if (t44) {
                    /* 343:21 */
                    bool t45 = true;
                    tom_arr_release(v_b_179);
                    return t45;
                }
            }
            /* 344:13 */
            int64_t t46 = v_dc_186;
            int64_t t47 = INT64_C(2);
            int64_t t48 = (t46 + t47);
            v_dc_186 = t48;
        }
    }
    /* 346:5 */
    tom_arr t49 = tom_arr_new((int64_t)8, sizeof(int64_t), NULL, NULL);
    int64_t t50 = INT64_C(17);
    ((int64_t *)t49->data)[0] = t50;
    int64_t t51 = INT64_C(15);
    ((int64_t *)t49->data)[1] = t51;
    int64_t t52 = INT64_C(10);
    ((int64_t *)t49->data)[2] = t52;
    int64_t t53 = INT64_C(6);
    ((int64_t *)t49->data)[3] = t53;
    int64_t t54 = INT64_C(0);
    int64_t t55 = INT64_C(6);
    int64_t t56 = (t54 - t55);
    ((int64_t *)t49->data)[4] = t56;
    int64_t t57 = INT64_C(0);
    int64_t t58 = INT64_C(10);
    int64_t t59 = (t57 - t58);
    ((int64_t *)t49->data)[5] = t59;
    int64_t t60 = INT64_C(0);
    int64_t t61 = INT64_C(15);
    int64_t t62 = (t60 - t61);
    ((int64_t *)t49->data)[6] = t62;
    int64_t t63 = INT64_C(0);
    int64_t t64 = INT64_C(17);
    int64_t t65 = (t63 - t64);
    ((int64_t *)t49->data)[7] = t65;
    tom_arr v_sauts_188 = t49;
    /* 347:5 */
    tom_arr t66 = tom_arr_new((int64_t)8, sizeof(int64_t), NULL, NULL);
    int64_t t67 = INT64_C(1);
    ((int64_t *)t66->data)[0] = t67;
    int64_t t68 = INT64_C(0);
    int64_t t69 = INT64_C(1);
    int64_t t70 = (t68 - t69);
    ((int64_t *)t66->data)[1] = t70;
    int64_t t71 = INT64_C(2);
    ((int64_t *)t66->data)[2] = t71;
    int64_t t72 = INT64_C(0);
    int64_t t73 = INT64_C(2);
    int64_t t74 = (t72 - t73);
    ((int64_t *)t66->data)[3] = t74;
    int64_t t75 = INT64_C(2);
    ((int64_t *)t66->data)[4] = t75;
    int64_t t76 = INT64_C(0);
    int64_t t77 = INT64_C(2);
    int64_t t78 = (t76 - t77);
    ((int64_t *)t66->data)[5] = t78;
    int64_t t79 = INT64_C(1);
    ((int64_t *)t66->data)[6] = t79;
    int64_t t80 = INT64_C(0);
    int64_t t81 = INT64_C(1);
    int64_t t82 = (t80 - t81);
    ((int64_t *)t66->data)[7] = t82;
    tom_arr v_dcol_189 = t66;
    /* 348:5 */
    int64_t t83 = INT64_C(0);
    int64_t v_i_190 = t83;
    /* 349:5 */
    for (;;) {
        int64_t t84 = v_i_190;
        int64_t t85 = INT64_C(8);
        bool t86 = t84 < t85;
        if (!t86) break;
        /* 350:9 */
        int64_t t87 = v_col_182;
        tom_arr t88 = v_dcol_189;
        tom_arr_retain(t88);
        int64_t t89 = v_i_190;
        int64_t t90 = *(int64_t *)tom_arr_at(t88, t89, 350, 24);
        tom_arr_release(t88);
        int64_t t91 = tom_add_i64(t87, t90, 350, 18);
        int64_t v_cc_191 = t91;
        /* 351:9 */
        int64_t t92 = v_c_180;
        tom_arr t93 = v_sauts_188;
        tom_arr_retain(t93);
        int64_t t94 = v_i_190;
        int64_t t95 = *(int64_t *)tom_arr_at(t93, t94, 351, 25);
        tom_arr_release(t93);
        int64_t t96 = tom_add_i64(t92, t95, 351, 21);
        int64_t v_cible_192 = t96;
        /* 352:9 */
        int64_t t97 = v_cible_192;
        int64_t t98 = INT64_C(0);
        bool t99 = t97 >= t98;
        bool t100 = t99;
        if (t100) {
            int64_t t101 = v_cible_192;
            int64_t t102 = INT64_C(64);
            bool t103 = t101 < t102;
            t100 = t103;
        }
        bool t104 = t100;
        if (t104) {
            int64_t t105 = v_cc_191;
            int64_t t106 = INT64_C(0);
            bool t107 = t105 >= t106;
            t104 = t107;
        }
        bool t108 = t104;
        if (t108) {
            int64_t t109 = v_cc_191;
            int64_t t110 = INT64_C(8);
            bool t111 = t109 < t110;
            t108 = t111;
        }
        if (t108) {
            /* 353:13 */
            tom_arr t112 = v_b_179;
            tom_arr_retain(t112);
            int64_t t113 = v_cible_192;
            int64_t t114 = *(int64_t *)tom_arr_at(t112, t113, 353, 16);
            tom_arr_release(t112);
            int64_t t115 = v_s_184;
            int64_t t116 = INT64_C(2);
            int64_t t117 = tom_mul_i64(t115, t116, 353, 28);
            bool t118 = t114 == t117;
            if (t118) {
                /* 354:17 */
                bool t119 = true;
                tom_arr_release(v_dcol_189);
                tom_arr_release(v_sauts_188);
                tom_arr_release(v_b_179);
                return t119;
            }
        }
        /* 355:9 */
        int64_t t120 = v_i_190;
        int64_t t121 = INT64_C(1);
        int64_t t122 = (t120 + t121);
        v_i_190 = t122;
    }
    /* 357:5 */
    int64_t t123 = -INT64_C(1);
    int64_t v_dr_193 = t123;
    /* 358:5 */
    for (;;) {
        int64_t t124 = v_dr_193;
        int64_t t125 = INT64_C(1);
        bool t126 = t124 <= t125;
        if (!t126) break;
        /* 359:9 */
        int64_t t127 = -INT64_C(1);
        int64_t v_dc2_194 = t127;
        /* 360:9 */
        for (;;) {
            int64_t t128 = v_dc2_194;
            int64_t t129 = INT64_C(1);
            bool t130 = t128 <= t129;
            if (!t130) break;
            /* 361:13 */
            int64_t t131 = v_dr_193;
            int64_t t132 = INT64_C(0);
            bool t133 = t131 != t132;
            bool t134 = t133;
            if (!t134) {
                int64_t t135 = v_dc2_194;
                int64_t t136 = INT64_C(0);
                bool t137 = t135 != t136;
                t134 = t137;
            }
            if (t134) {
                /* 362:17 */
                int64_t t138 = v_rg_183;
                int64_t t139 = v_dr_193;
                int64_t t140 = tom_add_i64(t138, t139, 362, 26);
                int64_t v_rr_195 = t140;
                /* 363:17 */
                int64_t t141 = v_col_182;
                int64_t t142 = v_dc2_194;
                int64_t t143 = tom_add_i64(t141, t142, 363, 27);
                int64_t v_cc2_196 = t143;
                /* 364:17 */
                int64_t t144 = v_rr_195;
                int64_t t145 = INT64_C(0);
                bool t146 = t144 >= t145;
                bool t147 = t146;
                if (t147) {
                    int64_t t148 = v_rr_195;
                    int64_t t149 = INT64_C(8);
                    bool t150 = t148 < t149;
                    t147 = t150;
                }
                bool t151 = t147;
                if (t151) {
                    int64_t t152 = v_cc2_196;
                    int64_t t153 = INT64_C(0);
                    bool t154 = t152 >= t153;
                    t151 = t154;
                }
                bool t155 = t151;
                if (t155) {
                    int64_t t156 = v_cc2_196;
                    int64_t t157 = INT64_C(8);
                    bool t158 = t156 < t157;
                    t155 = t158;
                }
                if (t155) {
                    /* 365:21 */
                    tom_arr t159 = v_b_179;
                    tom_arr_retain(t159);
                    int64_t t160 = v_rr_195;
                    int64_t t161 = INT64_C(8);
                    int64_t t162 = (t160 * t161);
                    int64_t t163 = v_cc2_196;
                    int64_t t164 = (t162 + t163);
                    int64_t t165 = *(int64_t *)tom_arr_at(t159, t164, 365, 24);
                    tom_arr_release(t159);
                    int64_t t166 = v_s_184;
                    int64_t t167 = INT64_C(6);
                    int64_t t168 = tom_mul_i64(t166, t167, 365, 43);
                    bool t169 = t165 == t168;
                    if (t169) {
                        /* 366:25 */
                        bool t170 = true;
                        tom_arr_release(v_dcol_189);
                        tom_arr_release(v_sauts_188);
                        tom_arr_release(v_b_179);
                        return t170;
                    }
                }
            }
            /* 367:13 */
            int64_t t171 = v_dc2_194;
            int64_t t172 = INT64_C(1);
            int64_t t173 = (t171 + t172);
            v_dc2_194 = t173;
        }
        /* 368:9 */
        int64_t t174 = v_dr_193;
        int64_t t175 = INT64_C(1);
        int64_t t176 = (t174 + t175);
        v_dr_193 = t176;
    }
    /* 370:5 */
    tom_arr t177 = tom_arr_new((int64_t)4, sizeof(int64_t), NULL, NULL);
    int64_t t178 = INT64_C(1);
    ((int64_t *)t177->data)[0] = t178;
    int64_t t179 = INT64_C(0);
    int64_t t180 = INT64_C(1);
    int64_t t181 = (t179 - t180);
    ((int64_t *)t177->data)[1] = t181;
    int64_t t182 = INT64_C(0);
    ((int64_t *)t177->data)[2] = t182;
    int64_t t183 = INT64_C(0);
    ((int64_t *)t177->data)[3] = t183;
    tom_arr v_dcol_ligne_197 = t177;
    /* 371:5 */
    tom_arr t184 = tom_arr_new((int64_t)4, sizeof(int64_t), NULL, NULL);
    int64_t t185 = INT64_C(0);
    ((int64_t *)t184->data)[0] = t185;
    int64_t t186 = INT64_C(0);
    ((int64_t *)t184->data)[1] = t186;
    int64_t t187 = INT64_C(1);
    ((int64_t *)t184->data)[2] = t187;
    int64_t t188 = INT64_C(0);
    int64_t t189 = INT64_C(1);
    int64_t t190 = (t188 - t189);
    ((int64_t *)t184->data)[3] = t190;
    tom_arr v_drg_ligne_198 = t184;
    /* 372:5 */
    int64_t t191 = INT64_C(0);
    v_i_190 = t191;
    /* 373:5 */
    for (;;) {
        int64_t t192 = v_i_190;
        int64_t t193 = INT64_C(4);
        bool t194 = t192 < t193;
        if (!t194) break;
        /* 374:9 */
        int64_t t195 = v_col_182;
        int64_t v_cc3_199 = t195;
        /* 375:9 */
        int64_t t196 = v_rg_183;
        int64_t v_rr3_200 = t196;
        /* 376:9 */
        bool t197 = false;
        bool v_fini_201 = t197;
        /* 377:9 */
        for (;;) {
            bool t198 = v_fini_201;
            bool t199 = !t198;
            if (!t199) break;
            /* 378:13 */
            int64_t t200 = v_cc3_199;
            tom_arr t201 = v_dcol_ligne_197;
            tom_arr_retain(t201);
            int64_t t202 = v_i_190;
            int64_t t203 = *(int64_t *)tom_arr_at(t201, t202, 378, 25);
            tom_arr_release(t201);
            int64_t t204 = tom_add_i64(t200, t203, 378, 19);
            v_cc3_199 = t204;
            /* 379:13 */
            int64_t t205 = v_rr3_200;
            tom_arr t206 = v_drg_ligne_198;
            tom_arr_retain(t206);
            int64_t t207 = v_i_190;
            int64_t t208 = *(int64_t *)tom_arr_at(t206, t207, 379, 25);
            tom_arr_release(t206);
            int64_t t209 = tom_add_i64(t205, t208, 379, 19);
            v_rr3_200 = t209;
            /* 380:13 */
            int64_t t210 = v_cc3_199;
            int64_t t211 = INT64_C(0);
            bool t212 = t210 < t211;
            bool t213 = t212;
            if (!t213) {
                int64_t t214 = v_cc3_199;
                int64_t t215 = INT64_C(7);
                bool t216 = t214 > t215;
                t213 = t216;
            }
            bool t217 = t213;
            if (!t217) {
                int64_t t218 = v_rr3_200;
                int64_t t219 = INT64_C(0);
                bool t220 = t218 < t219;
                t217 = t220;
            }
            bool t221 = t217;
            if (!t221) {
                int64_t t222 = v_rr3_200;
                int64_t t223 = INT64_C(7);
                bool t224 = t222 > t223;
                t221 = t224;
            }
            if (t221) {
                /* 381:17 */
                break;
            }
            /* 382:13 */
            tom_arr t225 = v_b_179;
            tom_arr_retain(t225);
            int64_t t226 = v_rr3_200;
            int64_t t227 = INT64_C(8);
            int64_t t228 = tom_mul_i64(t226, t227, 382, 23);
            int64_t t229 = v_cc3_199;
            int64_t t230 = tom_add_i64(t228, t229, 382, 23);
            int64_t t231 = *(int64_t *)tom_arr_at(t225, t230, 382, 21);
            tom_arr_release(t225);
            int64_t v_p_202 = t231;
            /* 383:13 */
            int64_t t232 = v_p_202;
            int64_t t233 = INT64_C(0);
            bool t234 = t232 != t233;
            if (t234) {
                /* 384:17 */
                int64_t t235 = v_p_202;
                int64_t t236 = tom_u1_tom_f_couleur_piece(t235);
                int64_t t237 = v_par_181;
                bool t238 = t236 == t237;
                bool t239 = t238;
                if (t239) {
                    int64_t t240 = v_p_202;
                    int64_t t241 = tom_u1_tom_f_type_piece(t240);
                    int64_t t242 = INT64_C(4);
                    bool t243 = t241 == t242;
                    bool t244 = t243;
                    if (!t244) {
                        int64_t t245 = v_p_202;
                        int64_t t246 = tom_u1_tom_f_type_piece(t245);
                        int64_t t247 = INT64_C(5);
                        bool t248 = t246 == t247;
                        t244 = t248;
                    }
                    t239 = t244;
                }
                if (t239) {
                    /* 385:21 */
                    bool t249 = true;
                    tom_arr_release(v_drg_ligne_198);
                    tom_arr_release(v_dcol_ligne_197);
                    tom_arr_release(v_dcol_189);
                    tom_arr_release(v_sauts_188);
                    tom_arr_release(v_b_179);
                    return t249;
                }
                /* 386:17 */
                break;
            }
        }
        /* 387:9 */
        int64_t t250 = v_i_190;
        int64_t t251 = INT64_C(1);
        int64_t t252 = (t250 + t251);
        v_i_190 = t252;
    }
    /* 388:5 */
    tom_arr t253 = tom_arr_new((int64_t)4, sizeof(int64_t), NULL, NULL);
    int64_t t254 = INT64_C(9);
    ((int64_t *)t253->data)[0] = t254;
    int64_t t255 = INT64_C(7);
    ((int64_t *)t253->data)[1] = t255;
    int64_t t256 = INT64_C(0);
    int64_t t257 = INT64_C(7);
    int64_t t258 = (t256 - t257);
    ((int64_t *)t253->data)[2] = t258;
    int64_t t259 = INT64_C(0);
    int64_t t260 = INT64_C(9);
    int64_t t261 = (t259 - t260);
    ((int64_t *)t253->data)[3] = t261;
    tom_arr v_dirs_diag_203 = t253;
    /* 389:5 */
    tom_arr t262 = tom_arr_new((int64_t)4, sizeof(int64_t), NULL, NULL);
    int64_t t263 = INT64_C(1);
    ((int64_t *)t262->data)[0] = t263;
    int64_t t264 = INT64_C(0);
    int64_t t265 = INT64_C(1);
    int64_t t266 = (t264 - t265);
    ((int64_t *)t262->data)[1] = t266;
    int64_t t267 = INT64_C(1);
    ((int64_t *)t262->data)[2] = t267;
    int64_t t268 = INT64_C(0);
    int64_t t269 = INT64_C(1);
    int64_t t270 = (t268 - t269);
    ((int64_t *)t262->data)[3] = t270;
    tom_arr v_dcol_diag_204 = t262;
    /* 390:5 */
    tom_arr t271 = tom_arr_new((int64_t)4, sizeof(int64_t), NULL, NULL);
    int64_t t272 = INT64_C(1);
    ((int64_t *)t271->data)[0] = t272;
    int64_t t273 = INT64_C(1);
    ((int64_t *)t271->data)[1] = t273;
    int64_t t274 = INT64_C(0);
    int64_t t275 = INT64_C(1);
    int64_t t276 = (t274 - t275);
    ((int64_t *)t271->data)[2] = t276;
    int64_t t277 = INT64_C(0);
    int64_t t278 = INT64_C(1);
    int64_t t279 = (t277 - t278);
    ((int64_t *)t271->data)[3] = t279;
    tom_arr v_drg_diag_205 = t271;
    /* 391:5 */
    int64_t t280 = INT64_C(0);
    v_i_190 = t280;
    /* 392:5 */
    for (;;) {
        int64_t t281 = v_i_190;
        int64_t t282 = INT64_C(4);
        bool t283 = t281 < t282;
        if (!t283) break;
        /* 393:9 */
        int64_t t284 = v_col_182;
        int64_t v_cc4_206 = t284;
        /* 394:9 */
        int64_t t285 = v_rg_183;
        int64_t v_rr4_207 = t285;
        /* 395:9 */
        bool t286 = false;
        bool v_fini2_208 = t286;
        /* 396:9 */
        for (;;) {
            bool t287 = v_fini2_208;
            bool t288 = !t287;
            if (!t288) break;
            /* 397:13 */
            int64_t t289 = v_cc4_206;
            tom_arr t290 = v_dcol_diag_204;
            tom_arr_retain(t290);
            int64_t t291 = v_i_190;
            int64_t t292 = *(int64_t *)tom_arr_at(t290, t291, 397, 25);
            tom_arr_release(t290);
            int64_t t293 = tom_add_i64(t289, t292, 397, 19);
            v_cc4_206 = t293;
            /* 398:13 */
            int64_t t294 = v_rr4_207;
            tom_arr t295 = v_drg_diag_205;
            tom_arr_retain(t295);
            int64_t t296 = v_i_190;
            int64_t t297 = *(int64_t *)tom_arr_at(t295, t296, 398, 25);
            tom_arr_release(t295);
            int64_t t298 = tom_add_i64(t294, t297, 398, 19);
            v_rr4_207 = t298;
            /* 399:13 */
            int64_t t299 = v_cc4_206;
            int64_t t300 = INT64_C(0);
            bool t301 = t299 < t300;
            bool t302 = t301;
            if (!t302) {
                int64_t t303 = v_cc4_206;
                int64_t t304 = INT64_C(7);
                bool t305 = t303 > t304;
                t302 = t305;
            }
            bool t306 = t302;
            if (!t306) {
                int64_t t307 = v_rr4_207;
                int64_t t308 = INT64_C(0);
                bool t309 = t307 < t308;
                t306 = t309;
            }
            bool t310 = t306;
            if (!t310) {
                int64_t t311 = v_rr4_207;
                int64_t t312 = INT64_C(7);
                bool t313 = t311 > t312;
                t310 = t313;
            }
            if (t310) {
                /* 400:17 */
                break;
            }
            /* 401:13 */
            tom_arr t314 = v_b_179;
            tom_arr_retain(t314);
            int64_t t315 = v_rr4_207;
            int64_t t316 = INT64_C(8);
            int64_t t317 = tom_mul_i64(t315, t316, 401, 24);
            int64_t t318 = v_cc4_206;
            int64_t t319 = tom_add_i64(t317, t318, 401, 24);
            int64_t t320 = *(int64_t *)tom_arr_at(t314, t319, 401, 22);
            tom_arr_release(t314);
            int64_t v_p2_209 = t320;
            /* 402:13 */
            int64_t t321 = v_p2_209;
            int64_t t322 = INT64_C(0);
            bool t323 = t321 != t322;
            if (t323) {
                /* 403:17 */
                int64_t t324 = v_p2_209;
                int64_t t325 = tom_u1_tom_f_couleur_piece(t324);
                int64_t t326 = v_par_181;
                bool t327 = t325 == t326;
                bool t328 = t327;
                if (t328) {
                    int64_t t329 = v_p2_209;
                    int64_t t330 = tom_u1_tom_f_type_piece(t329);
                    int64_t t331 = INT64_C(3);
                    bool t332 = t330 == t331;
                    bool t333 = t332;
                    if (!t333) {
                        int64_t t334 = v_p2_209;
                        int64_t t335 = tom_u1_tom_f_type_piece(t334);
                        int64_t t336 = INT64_C(5);
                        bool t337 = t335 == t336;
                        t333 = t337;
                    }
                    t328 = t333;
                }
                if (t328) {
                    /* 404:21 */
                    bool t338 = true;
                    tom_arr_release(v_drg_diag_205);
                    tom_arr_release(v_dcol_diag_204);
                    tom_arr_release(v_dirs_diag_203);
                    tom_arr_release(v_drg_ligne_198);
                    tom_arr_release(v_dcol_ligne_197);
                    tom_arr_release(v_dcol_189);
                    tom_arr_release(v_sauts_188);
                    tom_arr_release(v_b_179);
                    return t338;
                }
                /* 405:17 */
                break;
            }
        }
        /* 406:9 */
        int64_t t339 = v_i_190;
        int64_t t340 = INT64_C(1);
        int64_t t341 = (t339 + t340);
        v_i_190 = t341;
    }
    /* 407:5 */
    bool t342 = false;
    tom_arr_release(v_drg_diag_205);
    tom_arr_release(v_dcol_diag_204);
    tom_arr_release(v_dirs_diag_203);
    tom_arr_release(v_drg_ligne_198);
    tom_arr_release(v_dcol_ligne_197);
    tom_arr_release(v_dcol_189);
    tom_arr_release(v_sauts_188);
    tom_arr_release(v_b_179);
    return t342;
    tom_arr_release(v_drg_diag_205);
    tom_arr_release(v_dcol_diag_204);
    tom_arr_release(v_dirs_diag_203);
    tom_arr_release(v_drg_ligne_198);
    tom_arr_release(v_dcol_ligne_197);
    tom_arr_release(v_dcol_189);
    tom_arr_release(v_sauts_188);
    tom_arr_release(v_b_179);
    tom_rt_unreachable(331, 1);
}

/* def en_echec — candide.tom:409 */
static bool tom_u1_tom_f_en_echec(tom_arr v_b_210, int64_t v_couleur_211) {
    /* 410:5 */
    tom_arr t0 = v_b_210;
    tom_arr_retain(t0);
    int64_t t1 = v_couleur_211;
    int64_t t2 = tom_u1_tom_f_trouver_roi(t0, t1);
    int64_t v_roi_212 = t2;
    /* 411:5 */
    int64_t t3 = v_roi_212;
    int64_t t4 = INT64_C(0);
    bool t5 = t3 < t4;
    if (t5) {
        /* 412:9 */
        bool t6 = false;
        tom_arr_release(v_b_210);
        return t6;
    }
    /* 413:5 */
    tom_arr t7 = v_b_210;
    tom_arr_retain(t7);
    int64_t t8 = v_roi_212;
    int64_t t9 = v_couleur_211;
    int64_t t10 = tom_u1_tom_f_adversaire(t9);
    bool t11 = tom_u1_tom_f_attaque_par(t7, t8, t10);
    tom_arr_release(v_b_210);
    return t11;
    tom_arr_release(v_b_210);
    tom_rt_unreachable(409, 1);
}

/* def coder_coup — candide.tom:419 */
static int64_t tom_u1_tom_f_coder_coup(int64_t v_dep_213, int64_t v_arr_214, int64_t v_promo_215) {
    /* 420:5 */
    int64_t t0 = v_dep_213;
    int64_t t1 = INT64_C(64);
    int64_t t2 = v_arr_214;
    int64_t t3 = tom_mul_i64(t1, t2, 420, 18);
    int64_t t4 = tom_add_i64(t0, t3, 420, 12);
    int64_t t5 = INT64_C(4096);
    int64_t t6 = v_promo_215;
    int64_t t7 = tom_mul_i64(t5, t6, 420, 29);
    int64_t t8 = tom_add_i64(t4, t7, 420, 12);
    return t8;
    tom_rt_unreachable(419, 1);
}

/* def coup_dep — candide.tom:422 */
static int64_t tom_u1_tom_f_coup_dep(int64_t v_m_216) {
    /* 423:5 */
    int64_t t0 = v_m_216;
    int64_t t1 = INT64_C(64);
    int64_t t2 = (t0 % t1);
    return t2;
    tom_rt_unreachable(422, 1);
}

/* def coup_arr — candide.tom:425 */
static int64_t tom_u1_tom_f_coup_arr(int64_t v_m_217) {
    /* 426:5 */
    int64_t t0 = v_m_217;
    int64_t t1 = INT64_C(64);
    int64_t t2 = (t0 / t1);
    int64_t t3 = INT64_C(64);
    int64_t t4 = (t2 % t3);
    return t4;
    tom_rt_unreachable(425, 1);
}

/* def coup_promo — candide.tom:428 */
static int64_t tom_u1_tom_f_coup_promo(int64_t v_m_218) {
    /* 429:5 */
    int64_t t0 = v_m_218;
    int64_t t1 = INT64_C(4096);
    int64_t t2 = (t0 / t1);
    return t2;
    tom_rt_unreachable(428, 1);
}

/* def ajouter_coup — candide.tom:431 */
static tom_arr tom_u1_tom_f_ajouter_coup(tom_arr v_coups_219, int64_t v_m_220) {
    /* 432:5 */
    tom_arr t0 = v_coups_219;
    tom_arr_retain(t0);
    int64_t t1 = v_m_220;
    tom_arr t2 = tom_arr_push_owned(t0, &t1);
    tom_arr_release(v_coups_219);
    return t2;
    tom_arr_release(v_coups_219);
    tom_rt_unreachable(431, 1);
}

/* def generer_pseudo — candide.tom:434 */
static tom_arr tom_u1_tom_f_generer_pseudo(tom_user__candide__position v_pos_221) {
    /* 435:5 */
    tom_arr t0 = v_pos_221.plateau;
    tom_arr_retain(t0);
    tom_arr v_b_222 = t0;
    /* 436:5 */
    int64_t t1 = v_pos_221.camp;
    int64_t v_coul_223 = t1;
    /* 437:5 */
    int64_t t2 = v_coul_223;
    int64_t t3 = tom_u1_tom_f_signe(t2);
    int64_t v_s_224 = t3;
    /* 438:5 */
    tom_arr t4 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
    tom_arr v_coups_225 = t4;
    /* 439:5 */
    tom_arr t5 = tom_arr_new((int64_t)4, sizeof(int64_t), NULL, NULL);
    int64_t t6 = INT64_C(1);
    ((int64_t *)t5->data)[0] = t6;
    int64_t t7 = INT64_C(0);
    int64_t t8 = INT64_C(1);
    int64_t t9 = (t7 - t8);
    ((int64_t *)t5->data)[1] = t9;
    int64_t t10 = INT64_C(0);
    ((int64_t *)t5->data)[2] = t10;
    int64_t t11 = INT64_C(0);
    ((int64_t *)t5->data)[3] = t11;
    tom_arr v_dcol_l_226 = t5;
    /* 440:5 */
    tom_arr t12 = tom_arr_new((int64_t)4, sizeof(int64_t), NULL, NULL);
    int64_t t13 = INT64_C(0);
    ((int64_t *)t12->data)[0] = t13;
    int64_t t14 = INT64_C(0);
    ((int64_t *)t12->data)[1] = t14;
    int64_t t15 = INT64_C(1);
    ((int64_t *)t12->data)[2] = t15;
    int64_t t16 = INT64_C(0);
    int64_t t17 = INT64_C(1);
    int64_t t18 = (t16 - t17);
    ((int64_t *)t12->data)[3] = t18;
    tom_arr v_drg_l_227 = t12;
    /* 441:5 */
    tom_arr t19 = tom_arr_new((int64_t)4, sizeof(int64_t), NULL, NULL);
    int64_t t20 = INT64_C(1);
    ((int64_t *)t19->data)[0] = t20;
    int64_t t21 = INT64_C(0);
    int64_t t22 = INT64_C(1);
    int64_t t23 = (t21 - t22);
    ((int64_t *)t19->data)[1] = t23;
    int64_t t24 = INT64_C(1);
    ((int64_t *)t19->data)[2] = t24;
    int64_t t25 = INT64_C(0);
    int64_t t26 = INT64_C(1);
    int64_t t27 = (t25 - t26);
    ((int64_t *)t19->data)[3] = t27;
    tom_arr v_dcol_d_228 = t19;
    /* 442:5 */
    tom_arr t28 = tom_arr_new((int64_t)4, sizeof(int64_t), NULL, NULL);
    int64_t t29 = INT64_C(1);
    ((int64_t *)t28->data)[0] = t29;
    int64_t t30 = INT64_C(1);
    ((int64_t *)t28->data)[1] = t30;
    int64_t t31 = INT64_C(0);
    int64_t t32 = INT64_C(1);
    int64_t t33 = (t31 - t32);
    ((int64_t *)t28->data)[2] = t33;
    int64_t t34 = INT64_C(0);
    int64_t t35 = INT64_C(1);
    int64_t t36 = (t34 - t35);
    ((int64_t *)t28->data)[3] = t36;
    tom_arr v_drg_d_229 = t28;
    /* 443:5 */
    tom_arr t37 = tom_arr_new((int64_t)8, sizeof(int64_t), NULL, NULL);
    int64_t t38 = INT64_C(17);
    ((int64_t *)t37->data)[0] = t38;
    int64_t t39 = INT64_C(15);
    ((int64_t *)t37->data)[1] = t39;
    int64_t t40 = INT64_C(10);
    ((int64_t *)t37->data)[2] = t40;
    int64_t t41 = INT64_C(6);
    ((int64_t *)t37->data)[3] = t41;
    int64_t t42 = INT64_C(0);
    int64_t t43 = INT64_C(6);
    int64_t t44 = (t42 - t43);
    ((int64_t *)t37->data)[4] = t44;
    int64_t t45 = INT64_C(0);
    int64_t t46 = INT64_C(10);
    int64_t t47 = (t45 - t46);
    ((int64_t *)t37->data)[5] = t47;
    int64_t t48 = INT64_C(0);
    int64_t t49 = INT64_C(15);
    int64_t t50 = (t48 - t49);
    ((int64_t *)t37->data)[6] = t50;
    int64_t t51 = INT64_C(0);
    int64_t t52 = INT64_C(17);
    int64_t t53 = (t51 - t52);
    ((int64_t *)t37->data)[7] = t53;
    tom_arr v_sauts_c_230 = t37;
    /* 444:5 */
    tom_arr t54 = tom_arr_new((int64_t)8, sizeof(int64_t), NULL, NULL);
    int64_t t55 = INT64_C(1);
    ((int64_t *)t54->data)[0] = t55;
    int64_t t56 = INT64_C(0);
    int64_t t57 = INT64_C(1);
    int64_t t58 = (t56 - t57);
    ((int64_t *)t54->data)[1] = t58;
    int64_t t59 = INT64_C(2);
    ((int64_t *)t54->data)[2] = t59;
    int64_t t60 = INT64_C(0);
    int64_t t61 = INT64_C(2);
    int64_t t62 = (t60 - t61);
    ((int64_t *)t54->data)[3] = t62;
    int64_t t63 = INT64_C(2);
    ((int64_t *)t54->data)[4] = t63;
    int64_t t64 = INT64_C(0);
    int64_t t65 = INT64_C(2);
    int64_t t66 = (t64 - t65);
    ((int64_t *)t54->data)[5] = t66;
    int64_t t67 = INT64_C(1);
    ((int64_t *)t54->data)[6] = t67;
    int64_t t68 = INT64_C(0);
    int64_t t69 = INT64_C(1);
    int64_t t70 = (t68 - t69);
    ((int64_t *)t54->data)[7] = t70;
    tom_arr v_dcol_c_231 = t54;
    /* 445:5 */
    int64_t t71 = INT64_C(0);
    int64_t v_c_232 = t71;
    /* 446:5 */
    for (;;) {
        int64_t t72 = v_c_232;
        int64_t t73 = INT64_C(64);
        bool t74 = t72 < t73;
        if (!t74) break;
        /* 447:9 */
        tom_arr t75 = v_b_222;
        tom_arr_retain(t75);
        int64_t t76 = v_c_232;
        int64_t t77 = *(int64_t *)tom_arr_at(t75, t76, 447, 17);
        tom_arr_release(t75);
        int64_t v_p_233 = t77;
        /* 448:9 */
        int64_t t78 = v_p_233;
        int64_t t79 = INT64_C(0);
        bool t80 = t78 != t79;
        bool t81 = t80;
        if (t81) {
            int64_t t82 = v_p_233;
            int64_t t83 = tom_u1_tom_f_couleur_piece(t82);
            int64_t t84 = v_coul_223;
            bool t85 = t83 == t84;
            t81 = t85;
        }
        if (t81) {
            /* 449:13 */
            int64_t t86 = v_p_233;
            int64_t t87 = tom_u1_tom_f_type_piece(t86);
            int64_t v_t_234 = t87;
            /* 450:13 */
            int64_t t88 = v_c_232;
            int64_t t89 = tom_u1_tom_f_colonne_de(t88);
            int64_t v_col_235 = t89;
            /* 451:13 */
            int64_t t90 = v_c_232;
            int64_t t91 = tom_u1_tom_f_rang_de(t90);
            int64_t v_rg_236 = t91;
            /* 452:13 */
            int64_t t92 = v_t_234;
            int64_t t93 = INT64_C(1);
            bool t94 = t92 == t93;
            if (t94) {
                /* 455:17 */
                int64_t t95 = v_c_232;
                int64_t t96 = INT64_C(8);
                int64_t t97 = v_s_224;
                int64_t t98 = tom_mul_i64(t96, t97, 455, 33);
                int64_t t99 = tom_add_i64(t95, t98, 455, 29);
                int64_t v_avant_237 = t99;
                /* 456:17 */
                int64_t t100 = INT64_C(0);
                int64_t v_rang_promo_238 = t100;
                /* 457:17 */
                int64_t t101 = INT64_C(6);
                int64_t v_rang_depart_239 = t101;
                /* 458:17 */
                int64_t t102 = v_coul_223;
                int64_t t103 = INT64_C(0);
                bool t104 = t102 == t103;
                if (t104) {
                    /* 459:21 */
                    int64_t t105 = INT64_C(7);
                    v_rang_promo_238 = t105;
                    /* 460:21 */
                    int64_t t106 = INT64_C(1);
                    v_rang_depart_239 = t106;
                }
                /* 461:17 */
                int64_t t107 = v_avant_237;
                int64_t t108 = INT64_C(0);
                bool t109 = t107 >= t108;
                bool t110 = t109;
                if (t110) {
                    int64_t t111 = v_avant_237;
                    int64_t t112 = INT64_C(64);
                    bool t113 = t111 < t112;
                    t110 = t113;
                }
                bool t114 = t110;
                if (t114) {
                    tom_arr t115 = v_b_222;
                    tom_arr_retain(t115);
                    int64_t t116 = v_avant_237;
                    int64_t t117 = *(int64_t *)tom_arr_at(t115, t116, 461, 50);
                    tom_arr_release(t115);
                    int64_t t118 = INT64_C(0);
                    bool t119 = t117 == t118;
                    t114 = t119;
                }
                if (t114) {
                    /* 462:21 */
                    int64_t t120 = v_avant_237;
                    int64_t t121 = tom_u1_tom_f_rang_de(t120);
                    int64_t t122 = v_rang_promo_238;
                    bool t123 = t121 == t122;
                    if (t123) {
                        /* 463:25 */
                        int64_t t124 = INT64_C(5);
                        int64_t v_pr_240 = t124;
                        /* 464:25 */
                        for (;;) {
                            int64_t t125 = v_pr_240;
                            int64_t t126 = INT64_C(2);
                            bool t127 = t125 >= t126;
                            if (!t127) break;
                            /* 465:29 */
                            tom_arr t128 = v_coups_225;
                            tom_arr_retain(t128);
                            int64_t t129 = v_c_232;
                            int64_t t130 = v_avant_237;
                            int64_t t131 = v_pr_240;
                            int64_t t132 = tom_u1_tom_f_coder_coup(t129, t130, t131);
                            tom_arr t133 = tom_u1_tom_f_ajouter_coup(t128, t132);
                            tom_arr_release(v_coups_225);
                            v_coups_225 = t133;
                            /* 466:29 */
                            int64_t t134 = v_pr_240;
                            int64_t t135 = INT64_C(1);
                            int64_t t136 = (t134 - t135);
                            v_pr_240 = t136;
                        }
                    } else {
                        /* 468:25 */
                        tom_arr t137 = v_coups_225;
                        tom_arr_retain(t137);
                        int64_t t138 = v_c_232;
                        int64_t t139 = v_avant_237;
                        int64_t t140 = INT64_C(0);
                        int64_t t141 = tom_u1_tom_f_coder_coup(t138, t139, t140);
                        tom_arr t142 = tom_u1_tom_f_ajouter_coup(t137, t141);
                        tom_arr_release(v_coups_225);
                        v_coups_225 = t142;
                        /* 469:25 */
                        int64_t t143 = v_rg_236;
                        int64_t t144 = v_rang_depart_239;
                        bool t145 = t143 == t144;
                        if (t145) {
                            /* 470:29 */
                            int64_t t146 = v_c_232;
                            int64_t t147 = INT64_C(16);
                            int64_t t148 = v_s_224;
                            int64_t t149 = tom_mul_i64(t147, t148, 470, 46);
                            int64_t t150 = tom_add_i64(t146, t149, 470, 42);
                            int64_t v_avant2_241 = t150;
                            /* 471:29 */
                            tom_arr t151 = v_b_222;
                            tom_arr_retain(t151);
                            int64_t t152 = v_avant2_241;
                            int64_t t153 = *(int64_t *)tom_arr_at(t151, t152, 471, 32);
                            tom_arr_release(t151);
                            int64_t t154 = INT64_C(0);
                            bool t155 = t153 == t154;
                            if (t155) {
                                /* 472:33 */
                                tom_arr t156 = v_coups_225;
                                tom_arr_retain(t156);
                                int64_t t157 = v_c_232;
                                int64_t t158 = v_avant2_241;
                                int64_t t159 = INT64_C(0);
                                int64_t t160 = tom_u1_tom_f_coder_coup(t157, t158, t159);
                                tom_arr t161 = tom_u1_tom_f_ajouter_coup(t156, t160);
                                tom_arr_release(v_coups_225);
                                v_coups_225 = t161;
                            }
                        }
                    }
                }
                /* 473:17 */
                int64_t t162 = -INT64_C(1);
                int64_t v_dc_242 = t162;
                /* 474:17 */
                for (;;) {
                    int64_t t163 = v_dc_242;
                    int64_t t164 = INT64_C(1);
                    bool t165 = t163 <= t164;
                    if (!t165) break;
                    /* 475:21 */
                    int64_t t166 = v_dc_242;
                    int64_t t167 = INT64_C(0);
                    bool t168 = t166 != t167;
                    if (t168) {
                        /* 476:25 */
                        int64_t t169 = v_col_235;
                        int64_t t170 = v_dc_242;
                        int64_t t171 = tom_add_i64(t169, t170, 476, 34);
                        int64_t v_cc_243 = t171;
                        /* 477:25 */
                        int64_t t172 = v_cc_243;
                        int64_t t173 = INT64_C(0);
                        bool t174 = t172 >= t173;
                        bool t175 = t174;
                        if (t175) {
                            int64_t t176 = v_cc_243;
                            int64_t t177 = INT64_C(8);
                            bool t178 = t176 < t177;
                            t175 = t178;
                        }
                        if (t175) {
                            /* 478:29 */
                            int64_t t179 = v_avant_237;
                            int64_t t180 = v_dc_242;
                            int64_t t181 = tom_add_i64(t179, t180, 478, 41);
                            int64_t v_cible_244 = t181;
                            /* 479:29 */
                            int64_t t182 = v_cible_244;
                            int64_t t183 = INT64_C(0);
                            bool t184 = t182 >= t183;
                            bool t185 = t184;
                            if (t185) {
                                int64_t t186 = v_cible_244;
                                int64_t t187 = INT64_C(64);
                                bool t188 = t186 < t187;
                                t185 = t188;
                            }
                            if (t185) {
                                /* 480:33 */
                                tom_arr t189 = v_b_222;
                                tom_arr_retain(t189);
                                int64_t t190 = v_cible_244;
                                int64_t t191 = *(int64_t *)tom_arr_at(t189, t190, 480, 41);
                                tom_arr_release(t189);
                                int64_t v_q_245 = t191;
                                /* 481:33 */
                                int64_t t192 = v_q_245;
                                int64_t t193 = INT64_C(0);
                                bool t194 = t192 != t193;
                                bool t195 = t194;
                                if (t195) {
                                    int64_t t196 = v_q_245;
                                    int64_t t197 = tom_u1_tom_f_couleur_piece(t196);
                                    int64_t t198 = v_coul_223;
                                    int64_t t199 = tom_u1_tom_f_adversaire(t198);
                                    bool t200 = t197 == t199;
                                    t195 = t200;
                                }
                                if (t195) {
                                    /* 482:37 */
                                    int64_t t201 = v_cible_244;
                                    int64_t t202 = tom_u1_tom_f_rang_de(t201);
                                    int64_t t203 = v_rang_promo_238;
                                    bool t204 = t202 == t203;
                                    if (t204) {
                                        /* 483:41 */
                                        int64_t t205 = INT64_C(5);
                                        int64_t v_pr2_246 = t205;
                                        /* 484:41 */
                                        for (;;) {
                                            int64_t t206 = v_pr2_246;
                                            int64_t t207 = INT64_C(2);
                                            bool t208 = t206 >= t207;
                                            if (!t208) break;
                                            /* 485:45 */
                                            tom_arr t209 = v_coups_225;
                                            tom_arr_retain(t209);
                                            int64_t t210 = v_c_232;
                                            int64_t t211 = v_cible_244;
                                            int64_t t212 = v_pr2_246;
                                            int64_t t213 = tom_u1_tom_f_coder_coup(t210, t211, t212);
                                            tom_arr t214 = tom_u1_tom_f_ajouter_coup(t209, t213);
                                            tom_arr_release(v_coups_225);
                                            v_coups_225 = t214;
                                            /* 486:45 */
                                            int64_t t215 = v_pr2_246;
                                            int64_t t216 = INT64_C(1);
                                            int64_t t217 = (t215 - t216);
                                            v_pr2_246 = t217;
                                        }
                                    } else {
                                        /* 488:41 */
                                        tom_arr t218 = v_coups_225;
                                        tom_arr_retain(t218);
                                        int64_t t219 = v_c_232;
                                        int64_t t220 = v_cible_244;
                                        int64_t t221 = INT64_C(0);
                                        int64_t t222 = tom_u1_tom_f_coder_coup(t219, t220, t221);
                                        tom_arr t223 = tom_u1_tom_f_ajouter_coup(t218, t222);
                                        tom_arr_release(v_coups_225);
                                        v_coups_225 = t223;
                                    }
                                }
                                /* 489:33 */
                                int64_t t224 = v_cible_244;
                                int64_t t225 = v_pos_221.ep;
                                bool t226 = t224 == t225;
                                if (t226) {
                                    /* 490:37 */
                                    tom_arr t227 = v_coups_225;
                                    tom_arr_retain(t227);
                                    int64_t t228 = v_c_232;
                                    int64_t t229 = v_cible_244;
                                    int64_t t230 = INT64_C(0);
                                    int64_t t231 = tom_u1_tom_f_coder_coup(t228, t229, t230);
                                    tom_arr t232 = tom_u1_tom_f_ajouter_coup(t227, t231);
                                    tom_arr_release(v_coups_225);
                                    v_coups_225 = t232;
                                }
                            }
                        }
                    }
                    /* 491:21 */
                    int64_t t233 = v_dc_242;
                    int64_t t234 = INT64_C(2);
                    int64_t t235 = (t233 + t234);
                    v_dc_242 = t235;
                }
            }
            /* 492:13 */
            int64_t t236 = v_t_234;
            int64_t t237 = INT64_C(2);
            bool t238 = t236 == t237;
            if (t238) {
                /* 493:17 */
                int64_t t239 = INT64_C(0);
                int64_t v_i_247 = t239;
                /* 494:17 */
                for (;;) {
                    int64_t t240 = v_i_247;
                    int64_t t241 = INT64_C(8);
                    bool t242 = t240 < t241;
                    if (!t242) break;
                    /* 495:21 */
                    int64_t t243 = v_col_235;
                    tom_arr t244 = v_dcol_c_231;
                    tom_arr_retain(t244);
                    int64_t t245 = v_i_247;
                    int64_t t246 = *(int64_t *)tom_arr_at(t244, t245, 495, 36);
                    tom_arr_release(t244);
                    int64_t t247 = tom_add_i64(t243, t246, 495, 30);
                    int64_t v_cc_248 = t247;
                    /* 496:21 */
                    int64_t t248 = v_c_232;
                    tom_arr t249 = v_sauts_c_230;
                    tom_arr_retain(t249);
                    int64_t t250 = v_i_247;
                    int64_t t251 = *(int64_t *)tom_arr_at(t249, t250, 496, 37);
                    tom_arr_release(t249);
                    int64_t t252 = tom_add_i64(t248, t251, 496, 33);
                    int64_t v_cible_249 = t252;
                    /* 497:21 */
                    int64_t t253 = v_cible_249;
                    int64_t t254 = INT64_C(0);
                    bool t255 = t253 >= t254;
                    bool t256 = t255;
                    if (t256) {
                        int64_t t257 = v_cible_249;
                        int64_t t258 = INT64_C(64);
                        bool t259 = t257 < t258;
                        t256 = t259;
                    }
                    bool t260 = t256;
                    if (t260) {
                        int64_t t261 = v_cc_248;
                        int64_t t262 = INT64_C(0);
                        bool t263 = t261 >= t262;
                        t260 = t263;
                    }
                    bool t264 = t260;
                    if (t264) {
                        int64_t t265 = v_cc_248;
                        int64_t t266 = INT64_C(8);
                        bool t267 = t265 < t266;
                        t264 = t267;
                    }
                    if (t264) {
                        /* 498:25 */
                        tom_arr t268 = v_b_222;
                        tom_arr_retain(t268);
                        int64_t t269 = v_cible_249;
                        int64_t t270 = *(int64_t *)tom_arr_at(t268, t269, 498, 33);
                        tom_arr_release(t268);
                        int64_t v_q_250 = t270;
                        /* 499:25 */
                        int64_t t271 = v_q_250;
                        int64_t t272 = INT64_C(0);
                        bool t273 = t271 == t272;
                        bool t274 = t273;
                        if (!t274) {
                            int64_t t275 = v_q_250;
                            int64_t t276 = tom_u1_tom_f_couleur_piece(t275);
                            int64_t t277 = v_coul_223;
                            int64_t t278 = tom_u1_tom_f_adversaire(t277);
                            bool t279 = t276 == t278;
                            t274 = t279;
                        }
                        if (t274) {
                            /* 500:29 */
                            tom_arr t280 = v_coups_225;
                            tom_arr_retain(t280);
                            int64_t t281 = v_c_232;
                            int64_t t282 = v_cible_249;
                            int64_t t283 = INT64_C(0);
                            int64_t t284 = tom_u1_tom_f_coder_coup(t281, t282, t283);
                            tom_arr t285 = tom_u1_tom_f_ajouter_coup(t280, t284);
                            tom_arr_release(v_coups_225);
                            v_coups_225 = t285;
                        }
                    }
                    /* 501:21 */
                    int64_t t286 = v_i_247;
                    int64_t t287 = INT64_C(1);
                    int64_t t288 = (t286 + t287);
                    v_i_247 = t288;
                }
            }
            /* 502:13 */
            int64_t t289 = v_t_234;
            int64_t t290 = INT64_C(3);
            bool t291 = t289 == t290;
            bool t292 = t291;
            if (!t292) {
                int64_t t293 = v_t_234;
                int64_t t294 = INT64_C(5);
                bool t295 = t293 == t294;
                t292 = t295;
            }
            if (t292) {
                /* 503:17 */
                int64_t t296 = INT64_C(0);
                int64_t v_i2_251 = t296;
                /* 504:17 */
                for (;;) {
                    int64_t t297 = v_i2_251;
                    int64_t t298 = INT64_C(4);
                    bool t299 = t297 < t298;
                    if (!t299) break;
                    /* 505:21 */
                    int64_t t300 = v_col_235;
                    int64_t v_cc2_252 = t300;
                    /* 506:21 */
                    int64_t t301 = v_rg_236;
                    int64_t v_rr2_253 = t301;
                    /* 507:21 */
                    bool t302 = true;
                    bool v_boucle_254 = t302;
                    /* 508:21 */
                    for (;;) {
                        bool t303 = v_boucle_254;
                        if (!t303) break;
                        /* 509:25 */
                        int64_t t304 = v_cc2_252;
                        tom_arr t305 = v_dcol_d_228;
                        tom_arr_retain(t305);
                        int64_t t306 = v_i2_251;
                        int64_t t307 = *(int64_t *)tom_arr_at(t305, t306, 509, 37);
                        tom_arr_release(t305);
                        int64_t t308 = tom_add_i64(t304, t307, 509, 31);
                        v_cc2_252 = t308;
                        /* 510:25 */
                        int64_t t309 = v_rr2_253;
                        tom_arr t310 = v_drg_d_229;
                        tom_arr_retain(t310);
                        int64_t t311 = v_i2_251;
                        int64_t t312 = *(int64_t *)tom_arr_at(t310, t311, 510, 37);
                        tom_arr_release(t310);
                        int64_t t313 = tom_add_i64(t309, t312, 510, 31);
                        v_rr2_253 = t313;
                        /* 511:25 */
                        int64_t t314 = v_cc2_252;
                        int64_t t315 = INT64_C(0);
                        bool t316 = t314 < t315;
                        bool t317 = t316;
                        if (!t317) {
                            int64_t t318 = v_cc2_252;
                            int64_t t319 = INT64_C(7);
                            bool t320 = t318 > t319;
                            t317 = t320;
                        }
                        bool t321 = t317;
                        if (!t321) {
                            int64_t t322 = v_rr2_253;
                            int64_t t323 = INT64_C(0);
                            bool t324 = t322 < t323;
                            t321 = t324;
                        }
                        bool t325 = t321;
                        if (!t325) {
                            int64_t t326 = v_rr2_253;
                            int64_t t327 = INT64_C(7);
                            bool t328 = t326 > t327;
                            t325 = t328;
                        }
                        if (t325) {
                            /* 512:29 */
                            break;
                        }
                        /* 513:25 */
                        int64_t t329 = v_rr2_253;
                        int64_t t330 = INT64_C(8);
                        int64_t t331 = tom_mul_i64(t329, t330, 513, 38);
                        int64_t t332 = v_cc2_252;
                        int64_t t333 = tom_add_i64(t331, t332, 513, 38);
                        int64_t v_cible2_255 = t333;
                        /* 514:25 */
                        tom_arr t334 = v_b_222;
                        tom_arr_retain(t334);
                        int64_t t335 = v_cible2_255;
                        int64_t t336 = *(int64_t *)tom_arr_at(t334, t335, 514, 34);
                        tom_arr_release(t334);
                        int64_t v_q2_256 = t336;
                        /* 515:25 */
                        int64_t t337 = v_q2_256;
                        int64_t t338 = INT64_C(0);
                        bool t339 = t337 == t338;
                        if (t339) {
                            /* 516:29 */
                            tom_arr t340 = v_coups_225;
                            tom_arr_retain(t340);
                            int64_t t341 = v_c_232;
                            int64_t t342 = v_cible2_255;
                            int64_t t343 = INT64_C(0);
                            int64_t t344 = tom_u1_tom_f_coder_coup(t341, t342, t343);
                            tom_arr t345 = tom_u1_tom_f_ajouter_coup(t340, t344);
                            tom_arr_release(v_coups_225);
                            v_coups_225 = t345;
                        } else {
                            /* 518:29 */
                            int64_t t346 = v_q2_256;
                            int64_t t347 = tom_u1_tom_f_couleur_piece(t346);
                            int64_t t348 = v_coul_223;
                            int64_t t349 = tom_u1_tom_f_adversaire(t348);
                            bool t350 = t347 == t349;
                            if (t350) {
                                /* 519:33 */
                                tom_arr t351 = v_coups_225;
                                tom_arr_retain(t351);
                                int64_t t352 = v_c_232;
                                int64_t t353 = v_cible2_255;
                                int64_t t354 = INT64_C(0);
                                int64_t t355 = tom_u1_tom_f_coder_coup(t352, t353, t354);
                                tom_arr t356 = tom_u1_tom_f_ajouter_coup(t351, t355);
                                tom_arr_release(v_coups_225);
                                v_coups_225 = t356;
                            }
                            /* 520:29 */
                            break;
                        }
                    }
                    /* 521:21 */
                    int64_t t357 = v_i2_251;
                    int64_t t358 = INT64_C(1);
                    int64_t t359 = (t357 + t358);
                    v_i2_251 = t359;
                }
            }
            /* 522:13 */
            int64_t t360 = v_t_234;
            int64_t t361 = INT64_C(4);
            bool t362 = t360 == t361;
            bool t363 = t362;
            if (!t363) {
                int64_t t364 = v_t_234;
                int64_t t365 = INT64_C(5);
                bool t366 = t364 == t365;
                t363 = t366;
            }
            if (t363) {
                /* 523:17 */
                int64_t t367 = INT64_C(0);
                int64_t v_i3_257 = t367;
                /* 524:17 */
                for (;;) {
                    int64_t t368 = v_i3_257;
                    int64_t t369 = INT64_C(4);
                    bool t370 = t368 < t369;
                    if (!t370) break;
                    /* 525:21 */
                    int64_t t371 = v_col_235;
                    int64_t v_cc3_258 = t371;
                    /* 526:21 */
                    int64_t t372 = v_rg_236;
                    int64_t v_rr3_259 = t372;
                    /* 527:21 */
                    bool t373 = true;
                    bool v_boucle2_260 = t373;
                    /* 528:21 */
                    for (;;) {
                        bool t374 = v_boucle2_260;
                        if (!t374) break;
                        /* 529:25 */
                        int64_t t375 = v_cc3_258;
                        tom_arr t376 = v_dcol_l_226;
                        tom_arr_retain(t376);
                        int64_t t377 = v_i3_257;
                        int64_t t378 = *(int64_t *)tom_arr_at(t376, t377, 529, 37);
                        tom_arr_release(t376);
                        int64_t t379 = tom_add_i64(t375, t378, 529, 31);
                        v_cc3_258 = t379;
                        /* 530:25 */
                        int64_t t380 = v_rr3_259;
                        tom_arr t381 = v_drg_l_227;
                        tom_arr_retain(t381);
                        int64_t t382 = v_i3_257;
                        int64_t t383 = *(int64_t *)tom_arr_at(t381, t382, 530, 37);
                        tom_arr_release(t381);
                        int64_t t384 = tom_add_i64(t380, t383, 530, 31);
                        v_rr3_259 = t384;
                        /* 531:25 */
                        int64_t t385 = v_cc3_258;
                        int64_t t386 = INT64_C(0);
                        bool t387 = t385 < t386;
                        bool t388 = t387;
                        if (!t388) {
                            int64_t t389 = v_cc3_258;
                            int64_t t390 = INT64_C(7);
                            bool t391 = t389 > t390;
                            t388 = t391;
                        }
                        bool t392 = t388;
                        if (!t392) {
                            int64_t t393 = v_rr3_259;
                            int64_t t394 = INT64_C(0);
                            bool t395 = t393 < t394;
                            t392 = t395;
                        }
                        bool t396 = t392;
                        if (!t396) {
                            int64_t t397 = v_rr3_259;
                            int64_t t398 = INT64_C(7);
                            bool t399 = t397 > t398;
                            t396 = t399;
                        }
                        if (t396) {
                            /* 532:29 */
                            break;
                        }
                        /* 533:25 */
                        int64_t t400 = v_rr3_259;
                        int64_t t401 = INT64_C(8);
                        int64_t t402 = tom_mul_i64(t400, t401, 533, 38);
                        int64_t t403 = v_cc3_258;
                        int64_t t404 = tom_add_i64(t402, t403, 533, 38);
                        int64_t v_cible3_261 = t404;
                        /* 534:25 */
                        tom_arr t405 = v_b_222;
                        tom_arr_retain(t405);
                        int64_t t406 = v_cible3_261;
                        int64_t t407 = *(int64_t *)tom_arr_at(t405, t406, 534, 34);
                        tom_arr_release(t405);
                        int64_t v_q3_262 = t407;
                        /* 535:25 */
                        int64_t t408 = v_q3_262;
                        int64_t t409 = INT64_C(0);
                        bool t410 = t408 == t409;
                        if (t410) {
                            /* 536:29 */
                            tom_arr t411 = v_coups_225;
                            tom_arr_retain(t411);
                            int64_t t412 = v_c_232;
                            int64_t t413 = v_cible3_261;
                            int64_t t414 = INT64_C(0);
                            int64_t t415 = tom_u1_tom_f_coder_coup(t412, t413, t414);
                            tom_arr t416 = tom_u1_tom_f_ajouter_coup(t411, t415);
                            tom_arr_release(v_coups_225);
                            v_coups_225 = t416;
                        } else {
                            /* 538:29 */
                            int64_t t417 = v_q3_262;
                            int64_t t418 = tom_u1_tom_f_couleur_piece(t417);
                            int64_t t419 = v_coul_223;
                            int64_t t420 = tom_u1_tom_f_adversaire(t419);
                            bool t421 = t418 == t420;
                            if (t421) {
                                /* 539:33 */
                                tom_arr t422 = v_coups_225;
                                tom_arr_retain(t422);
                                int64_t t423 = v_c_232;
                                int64_t t424 = v_cible3_261;
                                int64_t t425 = INT64_C(0);
                                int64_t t426 = tom_u1_tom_f_coder_coup(t423, t424, t425);
                                tom_arr t427 = tom_u1_tom_f_ajouter_coup(t422, t426);
                                tom_arr_release(v_coups_225);
                                v_coups_225 = t427;
                            }
                            /* 540:29 */
                            break;
                        }
                    }
                    /* 541:21 */
                    int64_t t428 = v_i3_257;
                    int64_t t429 = INT64_C(1);
                    int64_t t430 = (t428 + t429);
                    v_i3_257 = t430;
                }
            }
            /* 542:13 */
            int64_t t431 = v_t_234;
            int64_t t432 = INT64_C(6);
            bool t433 = t431 == t432;
            if (t433) {
                /* 543:17 */
                int64_t t434 = -INT64_C(1);
                int64_t v_dr_263 = t434;
                /* 544:17 */
                for (;;) {
                    int64_t t435 = v_dr_263;
                    int64_t t436 = INT64_C(1);
                    bool t437 = t435 <= t436;
                    if (!t437) break;
                    /* 545:21 */
                    int64_t t438 = -INT64_C(1);
                    int64_t v_dc2_264 = t438;
                    /* 546:21 */
                    for (;;) {
                        int64_t t439 = v_dc2_264;
                        int64_t t440 = INT64_C(1);
                        bool t441 = t439 <= t440;
                        if (!t441) break;
                        /* 547:25 */
                        int64_t t442 = v_dr_263;
                        int64_t t443 = INT64_C(0);
                        bool t444 = t442 != t443;
                        bool t445 = t444;
                        if (!t445) {
                            int64_t t446 = v_dc2_264;
                            int64_t t447 = INT64_C(0);
                            bool t448 = t446 != t447;
                            t445 = t448;
                        }
                        if (t445) {
                            /* 548:29 */
                            int64_t t449 = v_rg_236;
                            int64_t t450 = v_dr_263;
                            int64_t t451 = tom_add_i64(t449, t450, 548, 38);
                            int64_t v_rr_265 = t451;
                            /* 549:29 */
                            int64_t t452 = v_col_235;
                            int64_t t453 = v_dc2_264;
                            int64_t t454 = tom_add_i64(t452, t453, 549, 39);
                            int64_t v_cc4_266 = t454;
                            /* 550:29 */
                            int64_t t455 = v_rr_265;
                            int64_t t456 = INT64_C(0);
                            bool t457 = t455 >= t456;
                            bool t458 = t457;
                            if (t458) {
                                int64_t t459 = v_rr_265;
                                int64_t t460 = INT64_C(8);
                                bool t461 = t459 < t460;
                                t458 = t461;
                            }
                            bool t462 = t458;
                            if (t462) {
                                int64_t t463 = v_cc4_266;
                                int64_t t464 = INT64_C(0);
                                bool t465 = t463 >= t464;
                                t462 = t465;
                            }
                            bool t466 = t462;
                            if (t466) {
                                int64_t t467 = v_cc4_266;
                                int64_t t468 = INT64_C(8);
                                bool t469 = t467 < t468;
                                t466 = t469;
                            }
                            if (t466) {
                                /* 551:33 */
                                int64_t t470 = v_rr_265;
                                int64_t t471 = INT64_C(8);
                                int64_t t472 = (t470 * t471);
                                int64_t t473 = v_cc4_266;
                                int64_t t474 = (t472 + t473);
                                int64_t v_cible4_267 = t474;
                                /* 552:33 */
                                tom_arr t475 = v_b_222;
                                tom_arr_retain(t475);
                                int64_t t476 = v_cible4_267;
                                int64_t t477 = *(int64_t *)tom_arr_at(t475, t476, 552, 42);
                                tom_arr_release(t475);
                                int64_t v_q4_268 = t477;
                                /* 553:33 */
                                int64_t t478 = v_q4_268;
                                int64_t t479 = INT64_C(0);
                                bool t480 = t478 == t479;
                                bool t481 = t480;
                                if (!t481) {
                                    int64_t t482 = v_q4_268;
                                    int64_t t483 = tom_u1_tom_f_couleur_piece(t482);
                                    int64_t t484 = v_coul_223;
                                    int64_t t485 = tom_u1_tom_f_adversaire(t484);
                                    bool t486 = t483 == t485;
                                    t481 = t486;
                                }
                                if (t481) {
                                    /* 554:37 */
                                    tom_arr t487 = v_coups_225;
                                    tom_arr_retain(t487);
                                    int64_t t488 = v_c_232;
                                    int64_t t489 = v_cible4_267;
                                    int64_t t490 = INT64_C(0);
                                    int64_t t491 = tom_u1_tom_f_coder_coup(t488, t489, t490);
                                    tom_arr t492 = tom_u1_tom_f_ajouter_coup(t487, t491);
                                    tom_arr_release(v_coups_225);
                                    v_coups_225 = t492;
                                }
                            }
                        }
                        /* 555:25 */
                        int64_t t493 = v_dc2_264;
                        int64_t t494 = INT64_C(1);
                        int64_t t495 = (t493 + t494);
                        v_dc2_264 = t495;
                    }
                    /* 556:21 */
                    int64_t t496 = v_dr_263;
                    int64_t t497 = INT64_C(1);
                    int64_t t498 = (t496 + t497);
                    v_dr_263 = t498;
                }
                /* 561:17 */
                int64_t t499 = v_coul_223;
                int64_t t500 = INT64_C(0);
                bool t501 = t499 == t500;
                bool t502 = t501;
                if (t502) {
                    int64_t t503 = v_c_232;
                    int64_t t504 = INT64_C(4);
                    bool t505 = t503 == t504;
                    t502 = t505;
                }
                if (t502) {
                    /* 562:21 */
                    int64_t t506 = v_pos_221.roques;
                    int64_t t507 = INT64_C(2);
                    int64_t t508 = (t506 % t507);
                    int64_t t509 = INT64_C(1);
                    bool t510 = t508 == t509;
                    bool t511 = t510;
                    if (t511) {
                        tom_arr t512 = v_b_222;
                        tom_arr_retain(t512);
                        int64_t t513 = INT64_C(5);
                        int64_t t514 = *(int64_t *)tom_arr_at(t512, t513, 562, 50);
                        tom_arr_release(t512);
                        int64_t t515 = INT64_C(0);
                        bool t516 = t514 == t515;
                        t511 = t516;
                    }
                    bool t517 = t511;
                    if (t517) {
                        tom_arr t518 = v_b_222;
                        tom_arr_retain(t518);
                        int64_t t519 = INT64_C(6);
                        int64_t t520 = *(int64_t *)tom_arr_at(t518, t519, 562, 64);
                        tom_arr_release(t518);
                        int64_t t521 = INT64_C(0);
                        bool t522 = t520 == t521;
                        t517 = t522;
                    }
                    bool t523 = t517;
                    if (t523) {
                        tom_arr t524 = v_b_222;
                        tom_arr_retain(t524);
                        int64_t t525 = INT64_C(7);
                        int64_t t526 = *(int64_t *)tom_arr_at(t524, t525, 562, 78);
                        tom_arr_release(t524);
                        int64_t t527 = INT64_C(4);
                        bool t528 = t526 == t527;
                        t523 = t528;
                    }
                    if (t523) {
                        /* 563:25 */
                        tom_arr t529 = v_b_222;
                        tom_arr_retain(t529);
                        int64_t t530 = INT64_C(0);
                        bool t531 = tom_u1_tom_f_en_echec(t529, t530);
                        bool t532 = !t531;
                        bool t533 = t532;
                        if (t533) {
                            tom_arr t534 = v_b_222;
                            tom_arr_retain(t534);
                            int64_t t535 = INT64_C(5);
                            int64_t t536 = INT64_C(1);
                            bool t537 = tom_u1_tom_f_attaque_par(t534, t535, t536);
                            bool t538 = !t537;
                            t533 = t538;
                        }
                        bool t539 = t533;
                        if (t539) {
                            tom_arr t540 = v_b_222;
                            tom_arr_retain(t540);
                            int64_t t541 = INT64_C(6);
                            int64_t t542 = INT64_C(1);
                            bool t543 = tom_u1_tom_f_attaque_par(t540, t541, t542);
                            bool t544 = !t543;
                            t539 = t544;
                        }
                        if (t539) {
                            /* 564:29 */
                            tom_arr t545 = v_coups_225;
                            tom_arr_retain(t545);
                            int64_t t546 = INT64_C(4);
                            int64_t t547 = INT64_C(6);
                            int64_t t548 = INT64_C(0);
                            int64_t t549 = tom_u1_tom_f_coder_coup(t546, t547, t548);
                            tom_arr t550 = tom_u1_tom_f_ajouter_coup(t545, t549);
                            tom_arr_release(v_coups_225);
                            v_coups_225 = t550;
                        }
                    }
                    /* 565:21 */
                    int64_t t551 = v_pos_221.roques;
                    int64_t t552 = INT64_C(2);
                    int64_t t553 = (t551 / t552);
                    int64_t t554 = INT64_C(2);
                    int64_t t555 = (t553 % t554);
                    int64_t t556 = INT64_C(1);
                    bool t557 = t555 == t556;
                    bool t558 = t557;
                    if (t558) {
                        tom_arr t559 = v_b_222;
                        tom_arr_retain(t559);
                        int64_t t560 = INT64_C(3);
                        int64_t t561 = *(int64_t *)tom_arr_at(t559, t560, 565, 56);
                        tom_arr_release(t559);
                        int64_t t562 = INT64_C(0);
                        bool t563 = t561 == t562;
                        t558 = t563;
                    }
                    bool t564 = t558;
                    if (t564) {
                        tom_arr t565 = v_b_222;
                        tom_arr_retain(t565);
                        int64_t t566 = INT64_C(2);
                        int64_t t567 = *(int64_t *)tom_arr_at(t565, t566, 565, 70);
                        tom_arr_release(t565);
                        int64_t t568 = INT64_C(0);
                        bool t569 = t567 == t568;
                        t564 = t569;
                    }
                    bool t570 = t564;
                    if (t570) {
                        tom_arr t571 = v_b_222;
                        tom_arr_retain(t571);
                        int64_t t572 = INT64_C(1);
                        int64_t t573 = *(int64_t *)tom_arr_at(t571, t572, 565, 84);
                        tom_arr_release(t571);
                        int64_t t574 = INT64_C(0);
                        bool t575 = t573 == t574;
                        t570 = t575;
                    }
                    bool t576 = t570;
                    if (t576) {
                        tom_arr t577 = v_b_222;
                        tom_arr_retain(t577);
                        int64_t t578 = INT64_C(0);
                        int64_t t579 = *(int64_t *)tom_arr_at(t577, t578, 565, 98);
                        tom_arr_release(t577);
                        int64_t t580 = INT64_C(4);
                        bool t581 = t579 == t580;
                        t576 = t581;
                    }
                    if (t576) {
                        /* 566:25 */
                        tom_arr t582 = v_b_222;
                        tom_arr_retain(t582);
                        int64_t t583 = INT64_C(0);
                        bool t584 = tom_u1_tom_f_en_echec(t582, t583);
                        bool t585 = !t584;
                        bool t586 = t585;
                        if (t586) {
                            tom_arr t587 = v_b_222;
                            tom_arr_retain(t587);
                            int64_t t588 = INT64_C(3);
                            int64_t t589 = INT64_C(1);
                            bool t590 = tom_u1_tom_f_attaque_par(t587, t588, t589);
                            bool t591 = !t590;
                            t586 = t591;
                        }
                        bool t592 = t586;
                        if (t592) {
                            tom_arr t593 = v_b_222;
                            tom_arr_retain(t593);
                            int64_t t594 = INT64_C(2);
                            int64_t t595 = INT64_C(1);
                            bool t596 = tom_u1_tom_f_attaque_par(t593, t594, t595);
                            bool t597 = !t596;
                            t592 = t597;
                        }
                        if (t592) {
                            /* 567:29 */
                            tom_arr t598 = v_coups_225;
                            tom_arr_retain(t598);
                            int64_t t599 = INT64_C(4);
                            int64_t t600 = INT64_C(2);
                            int64_t t601 = INT64_C(0);
                            int64_t t602 = tom_u1_tom_f_coder_coup(t599, t600, t601);
                            tom_arr t603 = tom_u1_tom_f_ajouter_coup(t598, t602);
                            tom_arr_release(v_coups_225);
                            v_coups_225 = t603;
                        }
                    }
                }
                /* 568:17 */
                int64_t t604 = v_coul_223;
                int64_t t605 = INT64_C(1);
                bool t606 = t604 == t605;
                bool t607 = t606;
                if (t607) {
                    int64_t t608 = v_c_232;
                    int64_t t609 = INT64_C(60);
                    bool t610 = t608 == t609;
                    t607 = t610;
                }
                if (t607) {
                    /* 569:21 */
                    int64_t t611 = v_pos_221.roques;
                    int64_t t612 = INT64_C(4);
                    int64_t t613 = (t611 / t612);
                    int64_t t614 = INT64_C(2);
                    int64_t t615 = (t613 % t614);
                    int64_t t616 = INT64_C(1);
                    bool t617 = t615 == t616;
                    bool t618 = t617;
                    if (t618) {
                        tom_arr t619 = v_b_222;
                        tom_arr_retain(t619);
                        int64_t t620 = INT64_C(61);
                        int64_t t621 = *(int64_t *)tom_arr_at(t619, t620, 569, 56);
                        tom_arr_release(t619);
                        int64_t t622 = INT64_C(0);
                        bool t623 = t621 == t622;
                        t618 = t623;
                    }
                    bool t624 = t618;
                    if (t624) {
                        tom_arr t625 = v_b_222;
                        tom_arr_retain(t625);
                        int64_t t626 = INT64_C(62);
                        int64_t t627 = *(int64_t *)tom_arr_at(t625, t626, 569, 71);
                        tom_arr_release(t625);
                        int64_t t628 = INT64_C(0);
                        bool t629 = t627 == t628;
                        t624 = t629;
                    }
                    bool t630 = t624;
                    if (t630) {
                        tom_arr t631 = v_b_222;
                        tom_arr_retain(t631);
                        int64_t t632 = INT64_C(63);
                        int64_t t633 = *(int64_t *)tom_arr_at(t631, t632, 569, 86);
                        tom_arr_release(t631);
                        int64_t t634 = INT64_C(0);
                        int64_t t635 = INT64_C(4);
                        int64_t t636 = (t634 - t635);
                        bool t637 = t633 == t636;
                        t630 = t637;
                    }
                    if (t630) {
                        /* 570:25 */
                        tom_arr t638 = v_b_222;
                        tom_arr_retain(t638);
                        int64_t t639 = INT64_C(1);
                        bool t640 = tom_u1_tom_f_en_echec(t638, t639);
                        bool t641 = !t640;
                        bool t642 = t641;
                        if (t642) {
                            tom_arr t643 = v_b_222;
                            tom_arr_retain(t643);
                            int64_t t644 = INT64_C(61);
                            int64_t t645 = INT64_C(0);
                            bool t646 = tom_u1_tom_f_attaque_par(t643, t644, t645);
                            bool t647 = !t646;
                            t642 = t647;
                        }
                        bool t648 = t642;
                        if (t648) {
                            tom_arr t649 = v_b_222;
                            tom_arr_retain(t649);
                            int64_t t650 = INT64_C(62);
                            int64_t t651 = INT64_C(0);
                            bool t652 = tom_u1_tom_f_attaque_par(t649, t650, t651);
                            bool t653 = !t652;
                            t648 = t653;
                        }
                        if (t648) {
                            /* 571:29 */
                            tom_arr t654 = v_coups_225;
                            tom_arr_retain(t654);
                            int64_t t655 = INT64_C(60);
                            int64_t t656 = INT64_C(62);
                            int64_t t657 = INT64_C(0);
                            int64_t t658 = tom_u1_tom_f_coder_coup(t655, t656, t657);
                            tom_arr t659 = tom_u1_tom_f_ajouter_coup(t654, t658);
                            tom_arr_release(v_coups_225);
                            v_coups_225 = t659;
                        }
                    }
                    /* 572:21 */
                    int64_t t660 = v_pos_221.roques;
                    int64_t t661 = INT64_C(8);
                    int64_t t662 = (t660 / t661);
                    int64_t t663 = INT64_C(2);
                    int64_t t664 = (t662 % t663);
                    int64_t t665 = INT64_C(1);
                    bool t666 = t664 == t665;
                    bool t667 = t666;
                    if (t667) {
                        tom_arr t668 = v_b_222;
                        tom_arr_retain(t668);
                        int64_t t669 = INT64_C(59);
                        int64_t t670 = *(int64_t *)tom_arr_at(t668, t669, 572, 56);
                        tom_arr_release(t668);
                        int64_t t671 = INT64_C(0);
                        bool t672 = t670 == t671;
                        t667 = t672;
                    }
                    bool t673 = t667;
                    if (t673) {
                        tom_arr t674 = v_b_222;
                        tom_arr_retain(t674);
                        int64_t t675 = INT64_C(58);
                        int64_t t676 = *(int64_t *)tom_arr_at(t674, t675, 572, 71);
                        tom_arr_release(t674);
                        int64_t t677 = INT64_C(0);
                        bool t678 = t676 == t677;
                        t673 = t678;
                    }
                    bool t679 = t673;
                    if (t679) {
                        tom_arr t680 = v_b_222;
                        tom_arr_retain(t680);
                        int64_t t681 = INT64_C(57);
                        int64_t t682 = *(int64_t *)tom_arr_at(t680, t681, 572, 86);
                        tom_arr_release(t680);
                        int64_t t683 = INT64_C(0);
                        bool t684 = t682 == t683;
                        t679 = t684;
                    }
                    bool t685 = t679;
                    if (t685) {
                        tom_arr t686 = v_b_222;
                        tom_arr_retain(t686);
                        int64_t t687 = INT64_C(56);
                        int64_t t688 = *(int64_t *)tom_arr_at(t686, t687, 572, 101);
                        tom_arr_release(t686);
                        int64_t t689 = INT64_C(0);
                        int64_t t690 = INT64_C(4);
                        int64_t t691 = (t689 - t690);
                        bool t692 = t688 == t691;
                        t685 = t692;
                    }
                    if (t685) {
                        /* 573:25 */
                        tom_arr t693 = v_b_222;
                        tom_arr_retain(t693);
                        int64_t t694 = INT64_C(1);
                        bool t695 = tom_u1_tom_f_en_echec(t693, t694);
                        bool t696 = !t695;
                        bool t697 = t696;
                        if (t697) {
                            tom_arr t698 = v_b_222;
                            tom_arr_retain(t698);
                            int64_t t699 = INT64_C(59);
                            int64_t t700 = INT64_C(0);
                            bool t701 = tom_u1_tom_f_attaque_par(t698, t699, t700);
                            bool t702 = !t701;
                            t697 = t702;
                        }
                        bool t703 = t697;
                        if (t703) {
                            tom_arr t704 = v_b_222;
                            tom_arr_retain(t704);
                            int64_t t705 = INT64_C(58);
                            int64_t t706 = INT64_C(0);
                            bool t707 = tom_u1_tom_f_attaque_par(t704, t705, t706);
                            bool t708 = !t707;
                            t703 = t708;
                        }
                        if (t703) {
                            /* 574:29 */
                            tom_arr t709 = v_coups_225;
                            tom_arr_retain(t709);
                            int64_t t710 = INT64_C(60);
                            int64_t t711 = INT64_C(58);
                            int64_t t712 = INT64_C(0);
                            int64_t t713 = tom_u1_tom_f_coder_coup(t710, t711, t712);
                            tom_arr t714 = tom_u1_tom_f_ajouter_coup(t709, t713);
                            tom_arr_release(v_coups_225);
                            v_coups_225 = t714;
                        }
                    }
                }
            }
        }
        /* 575:9 */
        int64_t t715 = v_c_232;
        int64_t t716 = INT64_C(1);
        int64_t t717 = (t715 + t716);
        v_c_232 = t717;
    }
    /* 576:5 */
    tom_arr t718 = v_coups_225;
    tom_arr_retain(t718);
    tom_arr_release(v_dcol_c_231);
    tom_arr_release(v_sauts_c_230);
    tom_arr_release(v_drg_d_229);
    tom_arr_release(v_dcol_d_228);
    tom_arr_release(v_drg_l_227);
    tom_arr_release(v_dcol_l_226);
    tom_arr_release(v_coups_225);
    tom_arr_release(v_b_222);
    tom_release_user__candide__position(&(v_pos_221));
    return t718;
    tom_arr_release(v_dcol_c_231);
    tom_arr_release(v_sauts_c_230);
    tom_arr_release(v_drg_d_229);
    tom_arr_release(v_dcol_d_228);
    tom_arr_release(v_drg_l_227);
    tom_arr_release(v_dcol_l_226);
    tom_arr_release(v_coups_225);
    tom_arr_release(v_b_222);
    tom_release_user__candide__position(&(v_pos_221));
    tom_rt_unreachable(434, 1);
}

/* def jouer_coup — candide.tom:578 */
static tom_user__candide__position tom_u1_tom_f_jouer_coup(tom_user__candide__position v_pos_269, int64_t v_m_270) {
    /* 579:5 */
    tom_arr t0 = v_pos_269.plateau;
    tom_arr_retain(t0);
    tom_arr v_b_271 = t0;
    /* 580:5 */
    int64_t t1 = v_m_270;
    int64_t t2 = tom_u1_tom_f_coup_dep(t1);
    int64_t v_dep_272 = t2;
    /* 581:5 */
    int64_t t3 = v_m_270;
    int64_t t4 = tom_u1_tom_f_coup_arr(t3);
    int64_t v_arr_273 = t4;
    /* 582:5 */
    int64_t t5 = v_m_270;
    int64_t t6 = tom_u1_tom_f_coup_promo(t5);
    int64_t v_promo_274 = t6;
    /* 583:5 */
    tom_arr t7 = v_b_271;
    tom_arr_retain(t7);
    int64_t t8 = v_dep_272;
    int64_t t9 = *(int64_t *)tom_arr_at(t7, t8, 583, 13);
    tom_arr_release(t7);
    int64_t v_p_275 = t9;
    /* 584:5 */
    int64_t t10 = v_p_275;
    int64_t t11 = tom_u1_tom_f_couleur_piece(t10);
    int64_t v_coul_276 = t11;
    /* 585:5 */
    int64_t t12 = v_coul_276;
    int64_t t13 = tom_u1_tom_f_signe(t12);
    int64_t v_s_277 = t13;
    /* 586:5 */
    tom_arr t14 = v_b_271;
    tom_arr_retain(t14);
    int64_t t15 = v_arr_273;
    int64_t t16 = *(int64_t *)tom_arr_at(t14, t15, 586, 19);
    tom_arr_release(t14);
    int64_t v_capture_278 = t16;
    /* 587:5 */
    int64_t t17 = v_pos_269.roques;
    int64_t v_roques_279 = t17;
    /* 588:5 */
    int64_t t18 = -INT64_C(1);
    int64_t v_ep_280 = t18;
    /* 589:5 */
    int64_t t19 = v_pos_269.demi;
    int64_t t20 = INT64_C(1);
    int64_t t21 = tom_add_i64(t19, t20, 589, 20);
    int64_t v_demi_281 = t21;
    /* 590:5 */
    int64_t t22 = v_p_275;
    int64_t t23 = tom_u1_tom_f_type_piece(t22);
    int64_t t24 = INT64_C(1);
    bool t25 = t23 == t24;
    bool t26 = t25;
    if (!t26) {
        int64_t t27 = v_capture_278;
        int64_t t28 = INT64_C(0);
        bool t29 = t27 != t28;
        t26 = t29;
    }
    if (t26) {
        /* 591:9 */
        int64_t t30 = INT64_C(0);
        v_demi_281 = t30;
    }
    /* 593:5 */
    int64_t t31 = v_p_275;
    int64_t t32 = tom_u1_tom_f_type_piece(t31);
    int64_t t33 = INT64_C(1);
    bool t34 = t32 == t33;
    bool t35 = t34;
    if (t35) {
        int64_t t36 = v_arr_273;
        int64_t t37 = v_pos_269.ep;
        bool t38 = t36 == t37;
        t35 = t38;
    }
    bool t39 = t35;
    if (t39) {
        int64_t t40 = v_capture_278;
        int64_t t41 = INT64_C(0);
        bool t42 = t40 == t41;
        t39 = t42;
    }
    bool t43 = t39;
    if (t43) {
        int64_t t44 = v_dep_272;
        int64_t t45 = tom_u1_tom_f_colonne_de(t44);
        int64_t t46 = v_arr_273;
        int64_t t47 = tom_u1_tom_f_colonne_de(t46);
        bool t48 = t45 != t47;
        t43 = t48;
    }
    if (t43) {
        /* 594:9 */
        int64_t t49 = v_arr_273;
        int64_t t50 = INT64_C(8);
        int64_t t51 = v_s_277;
        int64_t t52 = tom_mul_i64(t50, t51, 594, 17);
        int64_t t53 = tom_sub_i64(t49, t52, 594, 11);
        tom_arr_detach(&(v_b_271));
        int64_t *t54 = (int64_t *)tom_arr_at(v_b_271, t53, 594, 9);
        int64_t t55 = INT64_C(0);
        (*t54) = t55;
        /* 595:9 */
        int64_t t56 = INT64_C(0);
        v_demi_281 = t56;
    }
    /* 596:5 */
    int64_t t57 = v_dep_272;
    tom_arr_detach(&(v_b_271));
    int64_t *t58 = (int64_t *)tom_arr_at(v_b_271, t57, 596, 5);
    int64_t t59 = INT64_C(0);
    (*t58) = t59;
    /* 597:5 */
    int64_t t60 = v_promo_274;
    int64_t t61 = INT64_C(0);
    bool t62 = t60 != t61;
    if (t62) {
        /* 598:9 */
        int64_t t63 = v_arr_273;
        tom_arr_detach(&(v_b_271));
        int64_t *t64 = (int64_t *)tom_arr_at(v_b_271, t63, 598, 9);
        int64_t t65 = v_s_277;
        int64_t t66 = v_promo_274;
        int64_t t67 = tom_mul_i64(t65, t66, 598, 18);
        (*t64) = t67;
    } else {
        /* 600:9 */
        int64_t t68 = v_arr_273;
        tom_arr_detach(&(v_b_271));
        int64_t *t69 = (int64_t *)tom_arr_at(v_b_271, t68, 600, 9);
        int64_t t70 = v_p_275;
        (*t69) = t70;
    }
    /* 602:5 */
    int64_t t71 = v_p_275;
    int64_t t72 = tom_u1_tom_f_type_piece(t71);
    int64_t t73 = INT64_C(6);
    bool t74 = t72 == t73;
    bool t75 = t74;
    if (t75) {
        int64_t t76 = v_arr_273;
        int64_t t77 = v_dep_272;
        int64_t t78 = tom_sub_i64(t76, t77, 602, 31);
        int64_t t79 = INT64_C(2);
        bool t80 = t78 == t79;
        t75 = t80;
    }
    if (t75) {
        /* 603:9 */
        int64_t t81 = v_dep_272;
        int64_t t82 = INT64_C(1);
        int64_t t83 = (t81 + t82);
        tom_arr_detach(&(v_b_271));
        int64_t *t84 = (int64_t *)tom_arr_at(v_b_271, t83, 603, 9);
        tom_arr t85 = v_b_271;
        tom_arr_retain(t85);
        int64_t t86 = v_dep_272;
        int64_t t87 = INT64_C(3);
        int64_t t88 = tom_add_i64(t86, t87, 603, 24);
        int64_t t89 = *(int64_t *)tom_arr_at(t85, t88, 603, 22);
        tom_arr_release(t85);
        (*t84) = t89;
        /* 604:9 */
        int64_t t90 = v_dep_272;
        int64_t t91 = INT64_C(3);
        int64_t t92 = tom_add_i64(t90, t91, 604, 11);
        tom_arr_detach(&(v_b_271));
        int64_t *t93 = (int64_t *)tom_arr_at(v_b_271, t92, 604, 9);
        int64_t t94 = INT64_C(0);
        (*t93) = t94;
    }
    /* 605:5 */
    int64_t t95 = v_p_275;
    int64_t t96 = tom_u1_tom_f_type_piece(t95);
    int64_t t97 = INT64_C(6);
    bool t98 = t96 == t97;
    bool t99 = t98;
    if (t99) {
        int64_t t100 = v_dep_272;
        int64_t t101 = v_arr_273;
        int64_t t102 = tom_sub_i64(t100, t101, 605, 31);
        int64_t t103 = INT64_C(2);
        bool t104 = t102 == t103;
        t99 = t104;
    }
    if (t99) {
        /* 606:9 */
        int64_t t105 = v_dep_272;
        int64_t t106 = INT64_C(1);
        int64_t t107 = (t105 - t106);
        tom_arr_detach(&(v_b_271));
        int64_t *t108 = (int64_t *)tom_arr_at(v_b_271, t107, 606, 9);
        tom_arr t109 = v_b_271;
        tom_arr_retain(t109);
        int64_t t110 = v_dep_272;
        int64_t t111 = INT64_C(4);
        int64_t t112 = tom_sub_i64(t110, t111, 606, 24);
        int64_t t113 = *(int64_t *)tom_arr_at(t109, t112, 606, 22);
        tom_arr_release(t109);
        (*t108) = t113;
        /* 607:9 */
        int64_t t114 = v_dep_272;
        int64_t t115 = INT64_C(4);
        int64_t t116 = tom_sub_i64(t114, t115, 607, 11);
        tom_arr_detach(&(v_b_271));
        int64_t *t117 = (int64_t *)tom_arr_at(v_b_271, t116, 607, 9);
        int64_t t118 = INT64_C(0);
        (*t117) = t118;
    }
    /* 609:5 */
    int64_t t119 = v_p_275;
    int64_t t120 = tom_u1_tom_f_type_piece(t119);
    int64_t t121 = INT64_C(6);
    bool t122 = t120 == t121;
    if (t122) {
        /* 610:9 */
        int64_t t123 = v_coul_276;
        int64_t t124 = INT64_C(0);
        bool t125 = t123 == t124;
        if (t125) {
            /* 611:13 */
            int64_t t126 = v_roques_279;
            int64_t t127 = v_roques_279;
            int64_t t128 = INT64_C(2);
            int64_t t129 = (t127 % t128);
            int64_t t130 = tom_sub_i64(t126, t129, 611, 22);
            int64_t t131 = v_roques_279;
            int64_t t132 = INT64_C(2);
            int64_t t133 = (t131 / t132);
            int64_t t134 = INT64_C(2);
            int64_t t135 = (t133 % t134);
            int64_t t136 = INT64_C(2);
            int64_t t137 = (t135 * t136);
            int64_t t138 = tom_sub_i64(t130, t137, 611, 22);
            v_roques_279 = t138;
        } else {
            /* 613:13 */
            int64_t t139 = v_roques_279;
            int64_t t140 = v_roques_279;
            int64_t t141 = INT64_C(4);
            int64_t t142 = (t140 / t141);
            int64_t t143 = INT64_C(2);
            int64_t t144 = (t142 % t143);
            int64_t t145 = INT64_C(4);
            int64_t t146 = (t144 * t145);
            int64_t t147 = tom_sub_i64(t139, t146, 613, 22);
            int64_t t148 = v_roques_279;
            int64_t t149 = INT64_C(8);
            int64_t t150 = (t148 / t149);
            int64_t t151 = INT64_C(2);
            int64_t t152 = (t150 % t151);
            int64_t t153 = INT64_C(8);
            int64_t t154 = (t152 * t153);
            int64_t t155 = tom_sub_i64(t147, t154, 613, 22);
            v_roques_279 = t155;
        }
    }
    /* 614:5 */
    int64_t t156 = v_dep_272;
    int64_t t157 = INT64_C(7);
    bool t158 = t156 == t157;
    bool t159 = t158;
    if (!t159) {
        int64_t t160 = v_arr_273;
        int64_t t161 = INT64_C(7);
        bool t162 = t160 == t161;
        t159 = t162;
    }
    if (t159) {
        /* 615:9 */
        int64_t t163 = v_roques_279;
        int64_t t164 = v_roques_279;
        int64_t t165 = INT64_C(2);
        int64_t t166 = (t164 % t165);
        int64_t t167 = tom_sub_i64(t163, t166, 615, 18);
        v_roques_279 = t167;
    }
    /* 616:5 */
    int64_t t168 = v_dep_272;
    int64_t t169 = INT64_C(0);
    bool t170 = t168 == t169;
    bool t171 = t170;
    if (!t171) {
        int64_t t172 = v_arr_273;
        int64_t t173 = INT64_C(0);
        bool t174 = t172 == t173;
        t171 = t174;
    }
    if (t171) {
        /* 617:9 */
        int64_t t175 = v_roques_279;
        int64_t t176 = v_roques_279;
        int64_t t177 = INT64_C(2);
        int64_t t178 = (t176 / t177);
        int64_t t179 = INT64_C(2);
        int64_t t180 = (t178 % t179);
        int64_t t181 = INT64_C(2);
        int64_t t182 = (t180 * t181);
        int64_t t183 = tom_sub_i64(t175, t182, 617, 18);
        v_roques_279 = t183;
    }
    /* 618:5 */
    int64_t t184 = v_dep_272;
    int64_t t185 = INT64_C(63);
    bool t186 = t184 == t185;
    bool t187 = t186;
    if (!t187) {
        int64_t t188 = v_arr_273;
        int64_t t189 = INT64_C(63);
        bool t190 = t188 == t189;
        t187 = t190;
    }
    if (t187) {
        /* 619:9 */
        int64_t t191 = v_roques_279;
        int64_t t192 = v_roques_279;
        int64_t t193 = INT64_C(4);
        int64_t t194 = (t192 / t193);
        int64_t t195 = INT64_C(2);
        int64_t t196 = (t194 % t195);
        int64_t t197 = INT64_C(4);
        int64_t t198 = (t196 * t197);
        int64_t t199 = tom_sub_i64(t191, t198, 619, 18);
        v_roques_279 = t199;
    }
    /* 620:5 */
    int64_t t200 = v_dep_272;
    int64_t t201 = INT64_C(56);
    bool t202 = t200 == t201;
    bool t203 = t202;
    if (!t203) {
        int64_t t204 = v_arr_273;
        int64_t t205 = INT64_C(56);
        bool t206 = t204 == t205;
        t203 = t206;
    }
    if (t203) {
        /* 621:9 */
        int64_t t207 = v_roques_279;
        int64_t t208 = v_roques_279;
        int64_t t209 = INT64_C(8);
        int64_t t210 = (t208 / t209);
        int64_t t211 = INT64_C(2);
        int64_t t212 = (t210 % t211);
        int64_t t213 = INT64_C(8);
        int64_t t214 = (t212 * t213);
        int64_t t215 = tom_sub_i64(t207, t214, 621, 18);
        v_roques_279 = t215;
    }
    /* 623:5 */
    int64_t t216 = v_p_275;
    int64_t t217 = tom_u1_tom_f_type_piece(t216);
    int64_t t218 = INT64_C(1);
    bool t219 = t217 == t218;
    bool t220 = t219;
    if (t220) {
        int64_t t221 = v_arr_273;
        int64_t t222 = v_dep_272;
        int64_t t223 = tom_sub_i64(t221, t222, 623, 31);
        int64_t t224 = INT64_C(16);
        int64_t t225 = v_s_277;
        int64_t t226 = tom_mul_i64(t224, t225, 623, 46);
        bool t227 = t223 == t226;
        t220 = t227;
    }
    if (t220) {
        /* 624:9 */
        int64_t t228 = v_dep_272;
        int64_t t229 = INT64_C(8);
        int64_t t230 = v_s_277;
        int64_t t231 = (t229 * t230);
        int64_t t232 = tom_add_i64(t228, t231, 624, 14);
        v_ep_280 = t232;
    }
    /* 625:5 */
    int64_t t233 = v_pos_269.plein;
    int64_t v_plein_282 = t233;
    /* 626:5 */
    int64_t t234 = v_coul_276;
    int64_t t235 = INT64_C(1);
    bool t236 = t234 == t235;
    if (t236) {
        /* 627:9 */
        int64_t t237 = v_plein_282;
        int64_t t238 = INT64_C(1);
        int64_t t239 = tom_add_i64(t237, t238, 627, 17);
        v_plein_282 = t239;
    }
    /* 628:5 */
    tom_arr t240 = v_b_271;
    tom_arr_retain(t240);
    int64_t t241 = v_coul_276;
    int64_t t242 = tom_u1_tom_f_adversaire(t241);
    int64_t t243 = v_roques_279;
    int64_t t244 = v_ep_280;
    int64_t t245 = v_demi_281;
    int64_t t246 = v_plein_282;
    tom_user__candide__position t247 = (tom_user__candide__position){ .plateau = t240, .camp = t242, .roques = t243, .ep = t244, .demi = t245, .plein = t246 };
    tom_retain_user__candide__position(&(t247));
    tom_arr_release(t240);
    tom_arr_release(v_b_271);
    tom_release_user__candide__position(&(v_pos_269));
    return t247;
    tom_arr_release(v_b_271);
    tom_release_user__candide__position(&(v_pos_269));
    tom_rt_unreachable(578, 1);
}

/* def generer_legaux — candide.tom:630 */
static tom_arr tom_u1_tom_f_generer_legaux(tom_user__candide__position v_pos_283) {
    /* 634:5 */
    tom_user__candide__position t0 = v_pos_283;
    tom_retain_user__candide__position(&(t0));
    tom_arr t1 = tom_u1_tom_f_generer_pseudo(t0);
    tom_arr v_pseudo_284 = t1;
    /* 635:5 */
    tom_arr t2 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
    tom_arr v_legaux_285 = t2;
    /* 636:5 */
    int64_t t3 = INT64_C(0);
    int64_t v_i_286 = t3;
    /* 637:5 */
    tom_arr t4 = v_pseudo_284;
    tom_arr_retain(t4);
    int64_t t5 = tom_arr_len(t4);
    tom_arr_release(t4);
    int64_t v_n_287 = t5;
    /* 638:5 */
    for (;;) {
        int64_t t6 = v_i_286;
        int64_t t7 = v_n_287;
        bool t8 = t6 < t7;
        if (!t8) break;
        /* 639:9 */
        tom_user__candide__position t9 = v_pos_283;
        tom_retain_user__candide__position(&(t9));
        tom_arr t10 = v_pseudo_284;
        tom_arr_retain(t10);
        int64_t t11 = v_i_286;
        int64_t t12 = *(int64_t *)tom_arr_at(t10, t11, 639, 34);
        tom_arr_release(t10);
        tom_user__candide__position t13 = tom_u1_tom_f_jouer_coup(t9, t12);
        tom_user__candide__position v_np_288 = t13;
        /* 640:9 */
        tom_arr t14 = v_np_288.plateau;
        tom_arr_retain(t14);
        int64_t t15 = v_pos_283.camp;
        bool t16 = tom_u1_tom_f_en_echec(t14, t15);
        bool t17 = !t16;
        if (t17) {
            /* 641:13 */
            tom_arr t18 = v_pseudo_284;
            tom_arr_retain(t18);
            int64_t t19 = v_i_286;
            int64_t t20 = *(int64_t *)tom_arr_at(t18, t19, 641, 46);
            tom_arr_release(t18);
            v_legaux_285 = tom_arr_push_owned(v_legaux_285, &t20);
        }
        /* 642:9 */
        int64_t t21 = v_i_286;
        int64_t t22 = INT64_C(1);
        int64_t t23 = (t21 + t22);
        v_i_286 = t23;
        tom_release_user__candide__position(&(v_np_288));
    }
    /* 643:5 */
    tom_arr t24 = v_legaux_285;
    tom_arr_retain(t24);
    tom_arr_release(v_legaux_285);
    tom_arr_release(v_pseudo_284);
    tom_release_user__candide__position(&(v_pos_283));
    return t24;
    tom_arr_release(v_legaux_285);
    tom_arr_release(v_pseudo_284);
    tom_release_user__candide__position(&(v_pos_283));
    tom_rt_unreachable(630, 1);
}

/* def est_capture — candide.tom:645 */
static bool tom_u1_tom_f_est_capture(tom_user__candide__position v_pos_289, int64_t v_m_290) {
    /* 646:5 */
    tom_arr t0 = v_pos_289.plateau;
    tom_arr_retain(t0);
    int64_t t1 = v_m_290;
    int64_t t2 = tom_u1_tom_f_coup_arr(t1);
    int64_t t3 = *(int64_t *)tom_arr_at(t0, t2, 646, 8);
    tom_arr_release(t0);
    int64_t t4 = INT64_C(0);
    bool t5 = t3 != t4;
    if (t5) {
        /* 647:9 */
        bool t6 = true;
        tom_release_user__candide__position(&(v_pos_289));
        return t6;
    }
    /* 649:5 */
    tom_arr t7 = v_pos_289.plateau;
    tom_arr_retain(t7);
    int64_t t8 = v_m_290;
    int64_t t9 = tom_u1_tom_f_coup_dep(t8);
    int64_t t10 = *(int64_t *)tom_arr_at(t7, t9, 649, 19);
    tom_arr_release(t7);
    int64_t t11 = tom_u1_tom_f_type_piece(t10);
    int64_t t12 = INT64_C(1);
    bool t13 = t11 == t12;
    bool t14 = t13;
    if (t14) {
        int64_t t15 = v_m_290;
        int64_t t16 = tom_u1_tom_f_coup_arr(t15);
        int64_t t17 = v_pos_289.ep;
        bool t18 = t16 == t17;
        t14 = t18;
    }
    bool t19 = t14;
    if (t19) {
        int64_t t20 = v_pos_289.ep;
        int64_t t21 = INT64_C(0);
        bool t22 = t20 >= t21;
        t19 = t22;
    }
    if (t19) {
        /* 650:9 */
        bool t23 = true;
        tom_release_user__candide__position(&(v_pos_289));
        return t23;
    }
    /* 651:5 */
    bool t24 = false;
    tom_release_user__candide__position(&(v_pos_289));
    return t24;
    tom_release_user__candide__position(&(v_pos_289));
    tom_rt_unreachable(645, 1);
}

/* def perft — candide.tom:653 */
static int64_t tom_u1_tom_f_perft(tom_user__candide__position v_pos_291, int64_t v_profondeur_292) {
    /* 654:5 */
    int64_t t0 = v_profondeur_292;
    int64_t t1 = INT64_C(0);
    bool t2 = t0 == t1;
    if (t2) {
        /* 655:9 */
        int64_t t3 = INT64_C(1);
        tom_release_user__candide__position(&(v_pos_291));
        return t3;
    }
    /* 656:5 */
    tom_user__candide__position t4 = v_pos_291;
    tom_retain_user__candide__position(&(t4));
    tom_arr t5 = tom_u1_tom_f_generer_legaux(t4);
    tom_arr v_coups_293 = t5;
    /* 657:5 */
    int64_t t6 = v_profondeur_292;
    int64_t t7 = INT64_C(1);
    bool t8 = t6 == t7;
    if (t8) {
        /* 658:9 */
        tom_arr t9 = v_coups_293;
        tom_arr_retain(t9);
        int64_t t10 = tom_arr_len(t9);
        tom_arr_release(t9);
        tom_arr_release(v_coups_293);
        tom_release_user__candide__position(&(v_pos_291));
        return t10;
    }
    /* 659:5 */
    int64_t t11 = INT64_C(0);
    int64_t v_total_294 = t11;
    /* 660:5 */
    int64_t t12 = INT64_C(0);
    int64_t v_i_295 = t12;
    /* 661:5 */
    tom_arr t13 = v_coups_293;
    tom_arr_retain(t13);
    int64_t t14 = tom_arr_len(t13);
    tom_arr_release(t13);
    int64_t v_n_296 = t14;
    /* 662:5 */
    for (;;) {
        int64_t t15 = v_i_295;
        int64_t t16 = v_n_296;
        bool t17 = t15 < t16;
        if (!t17) break;
        /* 663:9 */
        int64_t t18 = v_total_294;
        tom_user__candide__position t19 = v_pos_291;
        tom_retain_user__candide__position(&(t19));
        tom_arr t20 = v_coups_293;
        tom_arr_retain(t20);
        int64_t t21 = v_i_295;
        int64_t t22 = *(int64_t *)tom_arr_at(t20, t21, 663, 47);
        tom_arr_release(t20);
        tom_user__candide__position t23 = tom_u1_tom_f_jouer_coup(t19, t22);
        int64_t t24 = v_profondeur_292;
        int64_t t25 = INT64_C(1);
        int64_t t26 = tom_sub_i64(t24, t25, 663, 58);
        int64_t t27 = tom_u1_tom_f_perft(t23, t26);
        int64_t t28 = tom_add_i64(t18, t27, 663, 17);
        v_total_294 = t28;
        /* 664:9 */
        int64_t t29 = v_i_295;
        int64_t t30 = INT64_C(1);
        int64_t t31 = (t29 + t30);
        v_i_295 = t31;
    }
    /* 665:5 */
    int64_t t32 = v_total_294;
    tom_arr_release(v_coups_293);
    tom_release_user__candide__position(&(v_pos_291));
    return t32;
    tom_arr_release(v_coups_293);
    tom_release_user__candide__position(&(v_pos_291));
    tom_rt_unreachable(653, 1);
}

/* def cle_polyglot — candide.tom:672 */
static uint64_t tom_u1_tom_f_cle_polyglot(tom_user__candide__position v_pos_297, tom_arr v_table_298) {
    /* 673:5 */
    int64_t t0 = INT64_C(0);
    uint64_t t1 = tom_b_int_to_uint(t0, 673, 17);
    uint64_t v_h_299 = t1;
    /* 674:5 */
    tom_arr t2 = v_pos_297.plateau;
    tom_arr_retain(t2);
    tom_arr v_b_300 = t2;
    /* 675:5 */
    int64_t t3 = INT64_C(0);
    int64_t v_c_301 = t3;
    /* 676:5 */
    for (;;) {
        int64_t t4 = v_c_301;
        int64_t t5 = INT64_C(64);
        bool t6 = t4 < t5;
        if (!t6) break;
        /* 677:9 */
        tom_arr t7 = v_b_300;
        tom_arr_retain(t7);
        int64_t t8 = v_c_301;
        int64_t t9 = *(int64_t *)tom_arr_at(t7, t8, 677, 17);
        tom_arr_release(t7);
        int64_t v_p_302 = t9;
        /* 678:9 */
        int64_t t10 = v_p_302;
        int64_t t11 = INT64_C(0);
        bool t12 = t10 != t11;
        if (t12) {
            /* 681:13 */
            int64_t t13 = INT64_C(64);
            int64_t t14 = v_p_302;
            int64_t t15 = tom_u1_tom_f_type_piece(t14);
            int64_t t16 = INT64_C(1);
            int64_t t17 = tom_sub_i64(t15, t16, 681, 29);
            int64_t t18 = INT64_C(2);
            int64_t t19 = tom_mul_i64(t17, t18, 681, 29);
            int64_t t20 = INT64_C(1);
            int64_t t21 = v_p_302;
            int64_t t22 = tom_u1_tom_f_couleur_piece(t21);
            int64_t t23 = tom_sub_i64(t20, t22, 681, 55);
            int64_t t24 = tom_add_i64(t19, t23, 681, 28);
            int64_t t25 = tom_mul_i64(t13, t24, 681, 23);
            int64_t t26 = v_c_301;
            int64_t t27 = tom_add_i64(t25, t26, 681, 23);
            int64_t v_idx_303 = t27;
            /* 682:13 */
            uint64_t t28 = v_h_299;
            tom_arr t29 = v_table_298;
            tom_arr_retain(t29);
            int64_t t30 = v_idx_303;
            uint64_t t31 = *(uint64_t *)tom_arr_at(t29, t30, 682, 28);
            tom_arr_release(t29);
            uint64_t t32 = tom_b_bit_xor(t28, t31);
            v_h_299 = t32;
        }
        /* 683:9 */
        int64_t t33 = v_c_301;
        int64_t t34 = INT64_C(1);
        int64_t t35 = (t33 + t34);
        v_c_301 = t35;
    }
    /* 684:5 */
    int64_t t36 = v_pos_297.roques;
    int64_t t37 = INT64_C(2);
    int64_t t38 = (t36 % t37);
    int64_t t39 = INT64_C(1);
    bool t40 = t38 == t39;
    if (t40) {
        /* 685:9 */
        uint64_t t41 = v_h_299;
        tom_arr t42 = v_table_298;
        tom_arr_retain(t42);
        int64_t t43 = INT64_C(768);
        uint64_t t44 = *(uint64_t *)tom_arr_at(t42, t43, 685, 24);
        tom_arr_release(t42);
        uint64_t t45 = tom_b_bit_xor(t41, t44);
        v_h_299 = t45;
    }
    /* 686:5 */
    int64_t t46 = v_pos_297.roques;
    int64_t t47 = INT64_C(2);
    int64_t t48 = (t46 / t47);
    int64_t t49 = INT64_C(2);
    int64_t t50 = (t48 % t49);
    int64_t t51 = INT64_C(1);
    bool t52 = t50 == t51;
    if (t52) {
        /* 687:9 */
        uint64_t t53 = v_h_299;
        tom_arr t54 = v_table_298;
        tom_arr_retain(t54);
        int64_t t55 = INT64_C(769);
        uint64_t t56 = *(uint64_t *)tom_arr_at(t54, t55, 687, 24);
        tom_arr_release(t54);
        uint64_t t57 = tom_b_bit_xor(t53, t56);
        v_h_299 = t57;
    }
    /* 688:5 */
    int64_t t58 = v_pos_297.roques;
    int64_t t59 = INT64_C(4);
    int64_t t60 = (t58 / t59);
    int64_t t61 = INT64_C(2);
    int64_t t62 = (t60 % t61);
    int64_t t63 = INT64_C(1);
    bool t64 = t62 == t63;
    if (t64) {
        /* 689:9 */
        uint64_t t65 = v_h_299;
        tom_arr t66 = v_table_298;
        tom_arr_retain(t66);
        int64_t t67 = INT64_C(770);
        uint64_t t68 = *(uint64_t *)tom_arr_at(t66, t67, 689, 24);
        tom_arr_release(t66);
        uint64_t t69 = tom_b_bit_xor(t65, t68);
        v_h_299 = t69;
    }
    /* 690:5 */
    int64_t t70 = v_pos_297.roques;
    int64_t t71 = INT64_C(8);
    int64_t t72 = (t70 / t71);
    int64_t t73 = INT64_C(2);
    int64_t t74 = (t72 % t73);
    int64_t t75 = INT64_C(1);
    bool t76 = t74 == t75;
    if (t76) {
        /* 691:9 */
        uint64_t t77 = v_h_299;
        tom_arr t78 = v_table_298;
        tom_arr_retain(t78);
        int64_t t79 = INT64_C(771);
        uint64_t t80 = *(uint64_t *)tom_arr_at(t78, t79, 691, 24);
        tom_arr_release(t78);
        uint64_t t81 = tom_b_bit_xor(t77, t80);
        v_h_299 = t81;
    }
    /* 692:5 */
    int64_t t82 = v_pos_297.ep;
    int64_t t83 = INT64_C(0);
    bool t84 = t82 >= t83;
    if (t84) {
        /* 695:9 */
        int64_t t85 = v_pos_297.camp;
        int64_t t86 = tom_u1_tom_f_signe(t85);
        int64_t v_s_304 = t86;
        /* 696:9 */
        int64_t t87 = v_pos_297.ep;
        int64_t t88 = INT64_C(8);
        int64_t t89 = v_s_304;
        int64_t t90 = tom_mul_i64(t88, t89, 696, 34);
        int64_t t91 = tom_sub_i64(t87, t90, 696, 25);
        int64_t v_case_pion_305 = t91;
        /* 697:9 */
        bool t92 = false;
        bool v_peut_306 = t92;
        /* 698:9 */
        int64_t t93 = -INT64_C(1);
        int64_t v_dc_307 = t93;
        /* 699:9 */
        for (;;) {
            int64_t t94 = v_dc_307;
            int64_t t95 = INT64_C(1);
            bool t96 = t94 <= t95;
            if (!t96) break;
            /* 700:13 */
            int64_t t97 = v_dc_307;
            int64_t t98 = INT64_C(0);
            bool t99 = t97 != t98;
            if (t99) {
                /* 701:17 */
                int64_t t100 = v_pos_297.ep;
                int64_t t101 = tom_u1_tom_f_colonne_de(t100);
                int64_t t102 = v_dc_307;
                int64_t t103 = tom_add_i64(t101, t102, 701, 26);
                int64_t v_cc_308 = t103;
                /* 702:17 */
                int64_t t104 = v_cc_308;
                int64_t t105 = INT64_C(0);
                bool t106 = t104 >= t105;
                bool t107 = t106;
                if (t107) {
                    int64_t t108 = v_cc_308;
                    int64_t t109 = INT64_C(8);
                    bool t110 = t108 < t109;
                    t107 = t110;
                }
                bool t111 = t107;
                if (t111) {
                    int64_t t112 = v_case_pion_305;
                    int64_t t113 = v_dc_307;
                    int64_t t114 = tom_add_i64(t112, t113, 702, 43);
                    int64_t t115 = INT64_C(0);
                    bool t116 = t114 >= t115;
                    t111 = t116;
                }
                bool t117 = t111;
                if (t117) {
                    int64_t t118 = v_case_pion_305;
                    int64_t t119 = v_dc_307;
                    int64_t t120 = tom_add_i64(t118, t119, 702, 67);
                    int64_t t121 = INT64_C(64);
                    bool t122 = t120 < t121;
                    t117 = t122;
                }
                if (t117) {
                    /* 703:21 */
                    tom_arr t123 = v_b_300;
                    tom_arr_retain(t123);
                    int64_t t124 = v_case_pion_305;
                    int64_t t125 = v_dc_307;
                    int64_t t126 = (t124 + t125);
                    int64_t t127 = *(int64_t *)tom_arr_at(t123, t126, 703, 24);
                    tom_arr_release(t123);
                    int64_t t128 = v_s_304;
                    int64_t t129 = INT64_C(1);
                    int64_t t130 = (t128 * t129);
                    bool t131 = t127 == t130;
                    if (t131) {
                        /* 704:25 */
                        bool t132 = true;
                        v_peut_306 = t132;
                    }
                }
            }
            /* 705:13 */
            int64_t t133 = v_dc_307;
            int64_t t134 = INT64_C(2);
            int64_t t135 = (t133 + t134);
            v_dc_307 = t135;
        }
        /* 706:9 */
        bool t136 = v_peut_306;
        if (t136) {
            /* 707:13 */
            uint64_t t137 = v_h_299;
            tom_arr t138 = v_table_298;
            tom_arr_retain(t138);
            int64_t t139 = INT64_C(772);
            int64_t t140 = v_pos_297.ep;
            int64_t t141 = tom_u1_tom_f_colonne_de(t140);
            int64_t t142 = tom_add_i64(t139, t141, 707, 34);
            uint64_t t143 = *(uint64_t *)tom_arr_at(t138, t142, 707, 28);
            tom_arr_release(t138);
            uint64_t t144 = tom_b_bit_xor(t137, t143);
            v_h_299 = t144;
        }
    }
    /* 708:5 */
    int64_t t145 = v_pos_297.camp;
    int64_t t146 = INT64_C(0);
    bool t147 = t145 == t146;
    if (t147) {
        /* 709:9 */
        uint64_t t148 = v_h_299;
        tom_arr t149 = v_table_298;
        tom_arr_retain(t149);
        int64_t t150 = INT64_C(780);
        uint64_t t151 = *(uint64_t *)tom_arr_at(t149, t150, 709, 24);
        tom_arr_release(t149);
        uint64_t t152 = tom_b_bit_xor(t148, t151);
        v_h_299 = t152;
    }
    /* 710:5 */
    uint64_t t153 = v_h_299;
    tom_arr_release(v_b_300);
    tom_arr_release(v_table_298);
    tom_release_user__candide__position(&(v_pos_297));
    return t153;
    tom_arr_release(v_b_300);
    tom_arr_release(v_table_298);
    tom_release_user__candide__position(&(v_pos_297));
    tom_rt_unreachable(672, 1);
}

/* def octet_be — candide.tom:712 */
static int64_t tom_u1_tom_f_octet_be(tom_arr v_data_309, int64_t v_i_310) {
    /* 713:5 */
    tom_arr t0 = v_data_309;
    tom_arr_retain(t0);
    int64_t t1 = v_i_310;
    uint64_t t2 = *(uint64_t *)tom_arr_at(t0, t1, 713, 24);
    tom_arr_release(t0);
    int64_t t3 = tom_b_uint_to_int(t2, 713, 12);
    tom_arr_release(v_data_309);
    return t3;
    tom_arr_release(v_data_309);
    tom_rt_unreachable(712, 1);
}

/* def lire_u16 — candide.tom:715 */
static int64_t tom_u1_tom_f_lire_u16(tom_arr v_data_311, int64_t v_i_312) {
    /* 716:5 */
    tom_arr t0 = v_data_311;
    tom_arr_retain(t0);
    int64_t t1 = v_i_312;
    int64_t t2 = tom_u1_tom_f_octet_be(t0, t1);
    int64_t t3 = INT64_C(256);
    int64_t t4 = tom_mul_i64(t2, t3, 716, 12);
    tom_arr t5 = v_data_311;
    tom_arr_retain(t5);
    int64_t t6 = v_i_312;
    int64_t t7 = INT64_C(1);
    int64_t t8 = tom_add_i64(t6, t7, 716, 53);
    int64_t t9 = tom_u1_tom_f_octet_be(t5, t8);
    int64_t t10 = tom_add_i64(t4, t9, 716, 12);
    tom_arr_release(v_data_311);
    return t10;
    tom_arr_release(v_data_311);
    tom_rt_unreachable(715, 1);
}

/* def lire_u64 — candide.tom:718 */
static uint64_t tom_u1_tom_f_lire_u64(tom_arr v_data_313, int64_t v_i_314) {
    /* 719:5 */
    int64_t t0 = INT64_C(0);
    uint64_t t1 = tom_b_int_to_uint(t0, 719, 17);
    uint64_t v_v_315 = t1;
    /* 720:5 */
    int64_t t2 = INT64_C(0);
    int64_t v_k_316 = t2;
    /* 721:5 */
    for (;;) {
        int64_t t3 = v_k_316;
        int64_t t4 = INT64_C(8);
        bool t5 = t3 < t4;
        if (!t5) break;
        /* 722:9 */
        uint64_t t6 = v_v_315;
        int64_t t7 = INT64_C(8);
        uint64_t t8 = tom_b_int_to_uint(t7, 722, 27);
        uint64_t t9 = tom_b_shl(t6, t8, 722, 20);
        tom_arr t10 = v_data_313;
        tom_arr_retain(t10);
        int64_t t11 = v_i_314;
        int64_t t12 = v_k_316;
        int64_t t13 = tom_add_i64(t11, t12, 722, 49);
        uint64_t t14 = *(uint64_t *)tom_arr_at(t10, t13, 722, 44);
        tom_arr_release(t10);
        uint64_t t15 = tom_b_bit_or(t9, t14);
        v_v_315 = t15;
        /* 723:9 */
        int64_t t16 = v_k_316;
        int64_t t17 = INT64_C(1);
        int64_t t18 = (t16 + t17);
        v_k_316 = t18;
    }
    /* 724:5 */
    uint64_t t19 = v_v_315;
    tom_arr_release(v_data_313);
    return t19;
    tom_arr_release(v_data_313);
    tom_rt_unreachable(718, 1);
}

/* def coup_du_livre — candide.tom:729 */
static int64_t tom_u1_tom_f_coup_du_livre(tom_user__candide__position v_pos_317, tom_arr v_data_318, tom_arr v_table_319) {
    /* 730:5 */
    tom_arr t0 = v_data_318;
    tom_arr_retain(t0);
    int64_t t1 = tom_arr_len(t0);
    tom_arr_release(t0);
    int64_t t2 = INT64_C(16);
    int64_t t3 = (t1 / t2);
    int64_t v_n_320 = t3;
    /* 731:5 */
    int64_t t4 = v_n_320;
    int64_t t5 = INT64_C(0);
    bool t6 = t4 == t5;
    if (t6) {
        /* 732:9 */
        int64_t t7 = -INT64_C(1);
        tom_arr_release(v_table_319);
        tom_arr_release(v_data_318);
        tom_release_user__candide__position(&(v_pos_317));
        return t7;
    }
    /* 733:5 */
    tom_user__candide__position t8 = v_pos_317;
    tom_retain_user__candide__position(&(t8));
    tom_arr t9 = v_table_319;
    tom_arr_retain(t9);
    uint64_t t10 = tom_u1_tom_f_cle_polyglot(t8, t9);
    uint64_t v_cle_321 = t10;
    /* 734:5 */
    int64_t t11 = INT64_C(0);
    int64_t v_lo_322 = t11;
    /* 735:5 */
    int64_t t12 = v_n_320;
    int64_t t13 = INT64_C(1);
    int64_t t14 = (t12 - t13);
    int64_t v_hi_323 = t14;
    /* 736:5 */
    int64_t t15 = -INT64_C(1);
    int64_t v_trouve_324 = t15;
    /* 737:5 */
    for (;;) {
        int64_t t16 = v_lo_322;
        int64_t t17 = v_hi_323;
        bool t18 = t16 <= t17;
        if (!t18) break;
        /* 738:9 */
        int64_t t19 = v_lo_322;
        int64_t t20 = v_hi_323;
        int64_t t21 = (t19 + t20);
        int64_t t22 = INT64_C(2);
        int64_t t23 = (t21 / t22);
        int64_t v_mid_325 = t23;
        /* 739:9 */
        tom_arr t24 = v_data_318;
        tom_arr_retain(t24);
        int64_t t25 = v_mid_325;
        int64_t t26 = INT64_C(16);
        int64_t t27 = (t25 * t26);
        uint64_t t28 = tom_u1_tom_f_lire_u64(t24, t27);
        uint64_t v_k_326 = t28;
        /* 740:9 */
        uint64_t t29 = v_k_326;
        uint64_t t30 = v_cle_321;
        bool t31 = t29 == t30;
        if (t31) {
            /* 741:13 */
            int64_t t32 = v_mid_325;
            v_trouve_324 = t32;
            /* 742:13 */
            int64_t t33 = v_mid_325;
            int64_t t34 = INT64_C(1);
            int64_t t35 = (t33 - t34);
            v_hi_323 = t35;
        } else {
            uint64_t t36 = v_cle_321;
            uint64_t t37 = v_k_326;
            bool t38 = t36 > t37;
            if (t38) {
                /* 744:13 */
                int64_t t39 = v_mid_325;
                int64_t t40 = INT64_C(1);
                int64_t t41 = (t39 + t40);
                v_lo_322 = t41;
            } else {
                /* 746:13 */
                int64_t t42 = v_mid_325;
                int64_t t43 = INT64_C(1);
                int64_t t44 = (t42 - t43);
                v_hi_323 = t44;
            }
        }
    }
    /* 747:5 */
    int64_t t45 = v_trouve_324;
    int64_t t46 = INT64_C(0);
    bool t47 = t45 < t46;
    if (t47) {
        /* 748:9 */
        int64_t t48 = -INT64_C(1);
        tom_arr_release(v_table_319);
        tom_arr_release(v_data_318);
        tom_release_user__candide__position(&(v_pos_317));
        return t48;
    }
    /* 750:5 */
    tom_user__candide__position t49 = v_pos_317;
    tom_retain_user__candide__position(&(t49));
    tom_arr t50 = tom_u1_tom_f_generer_legaux(t49);
    tom_arr v_legaux_327 = t50;
    /* 751:5 */
    int64_t t51 = -INT64_C(1);
    int64_t v_meilleur_328 = t51;
    /* 752:5 */
    int64_t t52 = -INT64_C(1);
    int64_t v_meilleur_poids_329 = t52;
    /* 753:5 */
    int64_t t53 = v_trouve_324;
    int64_t v_i_330 = t53;
    /* 754:5 */
    bool t54 = true;
    bool v_continuer_331 = t54;
    /* 755:5 */
    for (;;) {
        bool t55 = v_continuer_331;
        if (!t55) break;
        /* 756:9 */
        int64_t t56 = v_i_330;
        int64_t t57 = v_n_320;
        bool t58 = t56 >= t57;
        if (t58) {
            /* 757:13 */
            break;
        }
        /* 758:9 */
        tom_arr t59 = v_data_318;
        tom_arr_retain(t59);
        int64_t t60 = v_i_330;
        int64_t t61 = INT64_C(16);
        int64_t t62 = tom_mul_i64(t60, t61, 758, 27);
        uint64_t t63 = tom_u1_tom_f_lire_u64(t59, t62);
        uint64_t t64 = v_cle_321;
        bool t65 = t63 != t64;
        if (t65) {
            /* 759:13 */
            break;
        }
        /* 760:9 */
        tom_arr t66 = v_data_318;
        tom_arr_retain(t66);
        int64_t t67 = v_i_330;
        int64_t t68 = INT64_C(16);
        int64_t t69 = tom_mul_i64(t67, t68, 760, 35);
        int64_t t70 = INT64_C(8);
        int64_t t71 = tom_add_i64(t69, t70, 760, 35);
        int64_t t72 = tom_u1_tom_f_lire_u16(t66, t71);
        int64_t v_brut_332 = t72;
        /* 761:9 */
        tom_arr t73 = v_data_318;
        tom_arr_retain(t73);
        int64_t t74 = v_i_330;
        int64_t t75 = INT64_C(16);
        int64_t t76 = tom_mul_i64(t74, t75, 761, 36);
        int64_t t77 = INT64_C(10);
        int64_t t78 = tom_add_i64(t76, t77, 761, 36);
        int64_t t79 = tom_u1_tom_f_lire_u16(t73, t78);
        int64_t v_poids_333 = t79;
        /* 762:9 */
        int64_t t80 = v_brut_332;
        int64_t t81 = tom_u1_tom_f_decoder_coup_polyglot(t80);
        int64_t v_m_334 = t81;
        /* 763:9 */
        int64_t t82 = v_m_334;
        int64_t t83 = INT64_C(0);
        bool t84 = t82 >= t83;
        bool t85 = t84;
        if (t85) {
            tom_arr t86 = v_legaux_327;
            tom_arr_retain(t86);
            int64_t t87 = v_m_334;
            bool t88 = tom_u1_tom_f_contient_coup(t86, t87);
            t85 = t88;
        }
        bool t89 = t85;
        if (t89) {
            int64_t t90 = v_poids_333;
            int64_t t91 = v_meilleur_poids_329;
            bool t92 = t90 > t91;
            t89 = t92;
        }
        if (t89) {
            /* 764:13 */
            int64_t t93 = v_poids_333;
            v_meilleur_poids_329 = t93;
            /* 765:13 */
            int64_t t94 = v_m_334;
            v_meilleur_328 = t94;
        }
        /* 766:9 */
        int64_t t95 = v_i_330;
        int64_t t96 = INT64_C(1);
        int64_t t97 = tom_add_i64(t95, t96, 766, 13);
        v_i_330 = t97;
    }
    /* 767:5 */
    int64_t t98 = v_meilleur_328;
    tom_arr_release(v_legaux_327);
    tom_arr_release(v_table_319);
    tom_arr_release(v_data_318);
    tom_release_user__candide__position(&(v_pos_317));
    return t98;
    tom_arr_release(v_legaux_327);
    tom_arr_release(v_table_319);
    tom_arr_release(v_data_318);
    tom_release_user__candide__position(&(v_pos_317));
    tom_rt_unreachable(729, 1);
}

/* def decoder_coup_polyglot — candide.tom:769 */
static int64_t tom_u1_tom_f_decoder_coup_polyglot(int64_t v_brut_335) {
    /* 773:5 */
    int64_t t0 = v_brut_335;
    int64_t t1 = INT64_C(64);
    int64_t t2 = (t0 % t1);
    int64_t v_arr_336 = t2;
    /* 774:5 */
    int64_t t3 = v_brut_335;
    int64_t t4 = INT64_C(64);
    int64_t t5 = (t3 / t4);
    int64_t t6 = INT64_C(64);
    int64_t t7 = (t5 % t6);
    int64_t v_dep_337 = t7;
    /* 775:5 */
    int64_t t8 = v_brut_335;
    int64_t t9 = INT64_C(4096);
    int64_t t10 = (t8 / t9);
    int64_t t11 = INT64_C(8);
    int64_t t12 = (t10 % t11);
    int64_t v_promo_338 = t12;
    /* 776:5 */
    int64_t t13 = INT64_C(0);
    int64_t v_t_339 = t13;
    /* 777:5 */
    int64_t t14 = v_promo_338;
    int64_t t15 = INT64_C(1);
    bool t16 = t14 == t15;
    if (t16) {
        /* 778:9 */
        int64_t t17 = INT64_C(2);
        v_t_339 = t17;
    }
    /* 779:5 */
    int64_t t18 = v_promo_338;
    int64_t t19 = INT64_C(2);
    bool t20 = t18 == t19;
    if (t20) {
        /* 780:9 */
        int64_t t21 = INT64_C(3);
        v_t_339 = t21;
    }
    /* 781:5 */
    int64_t t22 = v_promo_338;
    int64_t t23 = INT64_C(3);
    bool t24 = t22 == t23;
    if (t24) {
        /* 782:9 */
        int64_t t25 = INT64_C(4);
        v_t_339 = t25;
    }
    /* 783:5 */
    int64_t t26 = v_promo_338;
    int64_t t27 = INT64_C(4);
    bool t28 = t26 == t27;
    if (t28) {
        /* 784:9 */
        int64_t t29 = INT64_C(5);
        v_t_339 = t29;
    }
    /* 785:5 */
    int64_t t30 = v_dep_337;
    int64_t t31 = v_arr_336;
    int64_t t32 = v_t_339;
    int64_t t33 = tom_u1_tom_f_coder_coup(t30, t31, t32);
    return t33;
    tom_rt_unreachable(769, 1);
}

/* def contient_coup — candide.tom:787 */
static bool tom_u1_tom_f_contient_coup(tom_arr v_coups_340, int64_t v_m_341) {
    /* 788:5 */
    int64_t t0 = INT64_C(0);
    int64_t v_i_342 = t0;
    /* 789:5 */
    tom_arr t1 = v_coups_340;
    tom_arr_retain(t1);
    int64_t t2 = tom_arr_len(t1);
    tom_arr_release(t1);
    int64_t v_n_343 = t2;
    /* 790:5 */
    for (;;) {
        int64_t t3 = v_i_342;
        int64_t t4 = v_n_343;
        bool t5 = t3 < t4;
        if (!t5) break;
        /* 791:9 */
        tom_arr t6 = v_coups_340;
        tom_arr_retain(t6);
        int64_t t7 = v_i_342;
        int64_t t8 = *(int64_t *)tom_arr_at(t6, t7, 791, 12);
        tom_arr_release(t6);
        int64_t t9 = v_m_341;
        bool t10 = t8 == t9;
        if (t10) {
            /* 792:13 */
            bool t11 = true;
            tom_arr_release(v_coups_340);
            return t11;
        }
        /* 793:9 */
        int64_t t12 = v_i_342;
        int64_t t13 = INT64_C(1);
        int64_t t14 = (t12 + t13);
        v_i_342 = t14;
    }
    /* 794:5 */
    bool t15 = false;
    tom_arr_release(v_coups_340);
    return t15;
    tom_arr_release(v_coups_340);
    tom_rt_unreachable(787, 1);
}

/* def nom_case — candide.tom:797 */
static tom_str tom_u1_tom_f_nom_case(int64_t v_c_344) {
    /* 798:5 */
    tom_str t0 = TOM_STR("abcdefgh", 8);
    tom_str v_cols_345 = t0;
    /* 799:5 */
    tom_str t1 = TOM_STR("12345678", 8);
    tom_str v_rangs_346 = t1;
    /* 800:5 */
    int64_t t2 = v_c_344;
    int64_t t3 = tom_u1_tom_f_colonne_de(t2);
    int64_t v_col_347 = t3;
    /* 801:5 */
    int64_t t4 = v_c_344;
    int64_t t5 = tom_u1_tom_f_rang_de(t4);
    int64_t v_rg_348 = t5;
    /* 802:5 */
    tom_str t6 = v_cols_345;
    tom_str_retain(t6);
    int64_t t7 = v_col_347;
    int64_t t8 = INT64_C(1);
    tom_str t9 = tom_u0_tom_f_slice(t6, t7, t8);
    tom_str v_s_349 = t9;
    /* 803:5 */
    tom_str t10 = v_s_349;
    tom_str_retain(t10);
    tom_str t11 = v_rangs_346;
    tom_str_retain(t11);
    int64_t t12 = v_rg_348;
    int64_t t13 = INT64_C(1);
    tom_str t14 = tom_u0_tom_f_slice(t11, t12, t13);
    tom_str t15 = tom_b_concat(t10, t14);
    tom_str_release(t10);
    tom_str_release(t14);
    tom_str_release(v_s_349);
    v_s_349 = t15;
    /* 804:5 */
    tom_str t16 = v_s_349;
    tom_str_retain(t16);
    tom_str_release(v_s_349);
    tom_str_release(v_rangs_346);
    tom_str_release(v_cols_345);
    return t16;
    tom_str_release(v_s_349);
    tom_str_release(v_rangs_346);
    tom_str_release(v_cols_345);
    tom_rt_unreachable(797, 1);
}

/* def coup_texte — candide.tom:806 */
static tom_str tom_u1_tom_f_coup_texte(int64_t v_m_350) {
    /* 807:5 */
    int64_t t0 = v_m_350;
    int64_t t1 = tom_u1_tom_f_coup_dep(t0);
    tom_str t2 = tom_u1_tom_f_nom_case(t1);
    int64_t t3 = v_m_350;
    int64_t t4 = tom_u1_tom_f_coup_arr(t3);
    tom_str t5 = tom_u1_tom_f_nom_case(t4);
    tom_str t6 = tom_b_concat(t2, t5);
    tom_str_release(t2);
    tom_str_release(t5);
    tom_str v_s_351 = t6;
    /* 808:5 */
    int64_t t7 = v_m_350;
    int64_t t8 = tom_u1_tom_f_coup_promo(t7);
    int64_t v_pr_352 = t8;
    /* 809:5 */
    int64_t t9 = v_pr_352;
    int64_t t10 = INT64_C(0);
    bool t11 = t9 != t10;
    if (t11) {
        /* 810:9 */
        int64_t t12 = v_pr_352;
        int64_t t13 = INT64_C(2);
        bool t14 = t12 == t13;
        if (t14) {
            /* 811:13 */
            tom_str t15 = v_s_351;
            tom_str_retain(t15);
            tom_str t16 = TOM_STR("n", 1);
            tom_str t17 = tom_b_concat(t15, t16);
            tom_str_release(t15);
            tom_str_release(t16);
            tom_str_release(v_s_351);
            v_s_351 = t17;
        }
        /* 812:9 */
        int64_t t18 = v_pr_352;
        int64_t t19 = INT64_C(3);
        bool t20 = t18 == t19;
        if (t20) {
            /* 813:13 */
            tom_str t21 = v_s_351;
            tom_str_retain(t21);
            tom_str t22 = TOM_STR("b", 1);
            tom_str t23 = tom_b_concat(t21, t22);
            tom_str_release(t21);
            tom_str_release(t22);
            tom_str_release(v_s_351);
            v_s_351 = t23;
        }
        /* 814:9 */
        int64_t t24 = v_pr_352;
        int64_t t25 = INT64_C(4);
        bool t26 = t24 == t25;
        if (t26) {
            /* 815:13 */
            tom_str t27 = v_s_351;
            tom_str_retain(t27);
            tom_str t28 = TOM_STR("r", 1);
            tom_str t29 = tom_b_concat(t27, t28);
            tom_str_release(t27);
            tom_str_release(t28);
            tom_str_release(v_s_351);
            v_s_351 = t29;
        }
        /* 816:9 */
        int64_t t30 = v_pr_352;
        int64_t t31 = INT64_C(5);
        bool t32 = t30 == t31;
        if (t32) {
            /* 817:13 */
            tom_str t33 = v_s_351;
            tom_str_retain(t33);
            tom_str t34 = TOM_STR("q", 1);
            tom_str t35 = tom_b_concat(t33, t34);
            tom_str_release(t33);
            tom_str_release(t34);
            tom_str_release(v_s_351);
            v_s_351 = t35;
        }
    }
    /* 818:5 */
    tom_str t36 = v_s_351;
    tom_str_retain(t36);
    tom_str_release(v_s_351);
    return t36;
    tom_str_release(v_s_351);
    tom_rt_unreachable(806, 1);
}

/* def analyser_case — candide.tom:820 */
static int64_t tom_u1_tom_f_analyser_case(tom_str v_txt_353, int64_t v_i_354) {
    /* 821:5 */
    tom_str t0 = v_txt_353;
    tom_str_retain(t0);
    int64_t t1 = v_i_354;
    int64_t t2 = tom_b_byte_at(t0, t1, 821, 14);
    tom_str_release(t0);
    int64_t v_c1_355 = t2;
    /* 822:5 */
    tom_str t3 = v_txt_353;
    tom_str_retain(t3);
    int64_t t4 = v_i_354;
    int64_t t5 = INT64_C(1);
    int64_t t6 = tom_add_i64(t4, t5, 822, 27);
    int64_t t7 = tom_b_byte_at(t3, t6, 822, 14);
    tom_str_release(t3);
    int64_t v_c2_356 = t7;
    /* 823:5 */
    int64_t t8 = v_c1_355;
    int64_t t9 = INT64_C(97);
    int64_t t10 = tom_sub_i64(t8, t9, 823, 15);
    int64_t v_col_357 = t10;
    /* 824:5 */
    int64_t t11 = v_c2_356;
    int64_t t12 = INT64_C(49);
    int64_t t13 = tom_sub_i64(t11, t12, 824, 14);
    int64_t v_rg_358 = t13;
    /* 825:5 */
    int64_t t14 = v_col_357;
    int64_t t15 = INT64_C(0);
    bool t16 = t14 < t15;
    bool t17 = t16;
    if (!t17) {
        int64_t t18 = v_col_357;
        int64_t t19 = INT64_C(7);
        bool t20 = t18 > t19;
        t17 = t20;
    }
    bool t21 = t17;
    if (!t21) {
        int64_t t22 = v_rg_358;
        int64_t t23 = INT64_C(0);
        bool t24 = t22 < t23;
        t21 = t24;
    }
    bool t25 = t21;
    if (!t25) {
        int64_t t26 = v_rg_358;
        int64_t t27 = INT64_C(7);
        bool t28 = t26 > t27;
        t25 = t28;
    }
    if (t25) {
        /* 826:9 */
        int64_t t29 = -INT64_C(1);
        tom_str_release(v_txt_353);
        return t29;
    }
    /* 827:5 */
    int64_t t30 = v_rg_358;
    int64_t t31 = INT64_C(8);
    int64_t t32 = tom_mul_i64(t30, t31, 827, 12);
    int64_t t33 = v_col_357;
    int64_t t34 = tom_add_i64(t32, t33, 827, 12);
    tom_str_release(v_txt_353);
    return t34;
    tom_str_release(v_txt_353);
    tom_rt_unreachable(820, 1);
}

/* def analyser_coup_texte — candide.tom:829 */
static int64_t tom_u1_tom_f_analyser_coup_texte(tom_user__candide__position v_pos_359, tom_str v_txt_360) {
    /* 830:5 */
    tom_str t0 = v_txt_360;
    tom_str_retain(t0);
    int64_t t1 = tom_b_byte_len(t0);
    tom_str_release(t0);
    int64_t t2 = INT64_C(4);
    bool t3 = t1 < t2;
    if (t3) {
        /* 831:9 */
        int64_t t4 = -INT64_C(1);
        tom_str_release(v_txt_360);
        tom_release_user__candide__position(&(v_pos_359));
        return t4;
    }
    /* 832:5 */
    tom_str t5 = v_txt_360;
    tom_str_retain(t5);
    int64_t t6 = INT64_C(0);
    int64_t t7 = tom_u1_tom_f_analyser_case(t5, t6);
    int64_t v_dep_361 = t7;
    /* 833:5 */
    tom_str t8 = v_txt_360;
    tom_str_retain(t8);
    int64_t t9 = INT64_C(2);
    int64_t t10 = tom_u1_tom_f_analyser_case(t8, t9);
    int64_t v_arr_362 = t10;
    /* 834:5 */
    int64_t t11 = v_dep_361;
    int64_t t12 = INT64_C(0);
    bool t13 = t11 < t12;
    bool t14 = t13;
    if (!t14) {
        int64_t t15 = v_arr_362;
        int64_t t16 = INT64_C(0);
        bool t17 = t15 < t16;
        t14 = t17;
    }
    if (t14) {
        /* 835:9 */
        int64_t t18 = -INT64_C(1);
        tom_str_release(v_txt_360);
        tom_release_user__candide__position(&(v_pos_359));
        return t18;
    }
    /* 836:5 */
    int64_t t19 = INT64_C(0);
    int64_t v_promo_363 = t19;
    /* 837:5 */
    tom_str t20 = v_txt_360;
    tom_str_retain(t20);
    int64_t t21 = tom_b_byte_len(t20);
    tom_str_release(t20);
    int64_t t22 = INT64_C(5);
    bool t23 = t21 >= t22;
    if (t23) {
        /* 838:9 */
        tom_str t24 = v_txt_360;
        tom_str_retain(t24);
        int64_t t25 = INT64_C(4);
        int64_t t26 = tom_b_byte_at(t24, t25, 838, 18);
        tom_str_release(t24);
        int64_t v_ch_364 = t26;
        /* 839:9 */
        int64_t t27 = v_ch_364;
        int64_t t28 = INT64_C(110);
        bool t29 = t27 == t28;
        if (t29) {
            /* 840:13 */
            int64_t t30 = INT64_C(2);
            v_promo_363 = t30;
        }
        /* 841:9 */
        int64_t t31 = v_ch_364;
        int64_t t32 = INT64_C(98);
        bool t33 = t31 == t32;
        if (t33) {
            /* 842:13 */
            int64_t t34 = INT64_C(3);
            v_promo_363 = t34;
        }
        /* 843:9 */
        int64_t t35 = v_ch_364;
        int64_t t36 = INT64_C(114);
        bool t37 = t35 == t36;
        if (t37) {
            /* 844:13 */
            int64_t t38 = INT64_C(4);
            v_promo_363 = t38;
        }
        /* 845:9 */
        int64_t t39 = v_ch_364;
        int64_t t40 = INT64_C(113);
        bool t41 = t39 == t40;
        if (t41) {
            /* 846:13 */
            int64_t t42 = INT64_C(5);
            v_promo_363 = t42;
        }
    }
    /* 847:5 */
    tom_user__candide__position t43 = v_pos_359;
    tom_retain_user__candide__position(&(t43));
    tom_arr t44 = tom_u1_tom_f_generer_legaux(t43);
    tom_arr v_legaux_365 = t44;
    /* 848:5 */
    int64_t t45 = INT64_C(0);
    int64_t v_i_366 = t45;
    /* 849:5 */
    tom_arr t46 = v_legaux_365;
    tom_arr_retain(t46);
    int64_t t47 = tom_arr_len(t46);
    tom_arr_release(t46);
    int64_t v_n_367 = t47;
    /* 850:5 */
    for (;;) {
        int64_t t48 = v_i_366;
        int64_t t49 = v_n_367;
        bool t50 = t48 < t49;
        if (!t50) break;
        /* 851:9 */
        tom_arr t51 = v_legaux_365;
        tom_arr_retain(t51);
        int64_t t52 = v_i_366;
        int64_t t53 = *(int64_t *)tom_arr_at(t51, t52, 851, 17);
        tom_arr_release(t51);
        int64_t v_m_368 = t53;
        /* 852:9 */
        int64_t t54 = v_m_368;
        int64_t t55 = tom_u1_tom_f_coup_dep(t54);
        int64_t t56 = v_dep_361;
        bool t57 = t55 == t56;
        bool t58 = t57;
        if (t58) {
            int64_t t59 = v_m_368;
            int64_t t60 = tom_u1_tom_f_coup_arr(t59);
            int64_t t61 = v_arr_362;
            bool t62 = t60 == t61;
            t58 = t62;
        }
        bool t63 = t58;
        if (t63) {
            int64_t t64 = v_m_368;
            int64_t t65 = tom_u1_tom_f_coup_promo(t64);
            int64_t t66 = v_promo_363;
            bool t67 = t65 == t66;
            t63 = t67;
        }
        if (t63) {
            /* 853:13 */
            int64_t t68 = v_m_368;
            tom_arr_release(v_legaux_365);
            tom_str_release(v_txt_360);
            tom_release_user__candide__position(&(v_pos_359));
            return t68;
        }
        /* 854:9 */
        int64_t t69 = v_i_366;
        int64_t t70 = INT64_C(1);
        int64_t t71 = (t69 + t70);
        v_i_366 = t71;
    }
    /* 855:5 */
    int64_t t72 = -INT64_C(1);
    tom_arr_release(v_legaux_365);
    tom_str_release(v_txt_360);
    tom_release_user__candide__position(&(v_pos_359));
    return t72;
    tom_arr_release(v_legaux_365);
    tom_str_release(v_txt_360);
    tom_release_user__candide__position(&(v_pos_359));
    tom_rt_unreachable(829, 1);
}

/* def lettre_piece — candide.tom:857 */
static int64_t tom_u1_tom_f_lettre_piece(int64_t v_ch_369) {
    /* 859:5 */
    int64_t t0 = v_ch_369;
    int64_t t1 = INT64_C(80);
    bool t2 = t0 == t1;
    if (t2) {
        /* 860:9 */
        int64_t t3 = INT64_C(1);
        return t3;
    }
    /* 861:5 */
    int64_t t4 = v_ch_369;
    int64_t t5 = INT64_C(78);
    bool t6 = t4 == t5;
    if (t6) {
        /* 862:9 */
        int64_t t7 = INT64_C(2);
        return t7;
    }
    /* 863:5 */
    int64_t t8 = v_ch_369;
    int64_t t9 = INT64_C(66);
    bool t10 = t8 == t9;
    if (t10) {
        /* 864:9 */
        int64_t t11 = INT64_C(3);
        return t11;
    }
    /* 865:5 */
    int64_t t12 = v_ch_369;
    int64_t t13 = INT64_C(82);
    bool t14 = t12 == t13;
    if (t14) {
        /* 866:9 */
        int64_t t15 = INT64_C(4);
        return t15;
    }
    /* 867:5 */
    int64_t t16 = v_ch_369;
    int64_t t17 = INT64_C(81);
    bool t18 = t16 == t17;
    if (t18) {
        /* 868:9 */
        int64_t t19 = INT64_C(5);
        return t19;
    }
    /* 869:5 */
    int64_t t20 = v_ch_369;
    int64_t t21 = INT64_C(75);
    bool t22 = t20 == t21;
    if (t22) {
        /* 870:9 */
        int64_t t23 = INT64_C(6);
        return t23;
    }
    /* 871:5 */
    int64_t t24 = v_ch_369;
    int64_t t25 = INT64_C(112);
    bool t26 = t24 == t25;
    if (t26) {
        /* 872:9 */
        int64_t t27 = INT64_C(0);
        int64_t t28 = INT64_C(1);
        int64_t t29 = (t27 - t28);
        return t29;
    }
    /* 873:5 */
    int64_t t30 = v_ch_369;
    int64_t t31 = INT64_C(110);
    bool t32 = t30 == t31;
    if (t32) {
        /* 874:9 */
        int64_t t33 = INT64_C(0);
        int64_t t34 = INT64_C(2);
        int64_t t35 = (t33 - t34);
        return t35;
    }
    /* 875:5 */
    int64_t t36 = v_ch_369;
    int64_t t37 = INT64_C(98);
    bool t38 = t36 == t37;
    if (t38) {
        /* 876:9 */
        int64_t t39 = INT64_C(0);
        int64_t t40 = INT64_C(3);
        int64_t t41 = (t39 - t40);
        return t41;
    }
    /* 877:5 */
    int64_t t42 = v_ch_369;
    int64_t t43 = INT64_C(114);
    bool t44 = t42 == t43;
    if (t44) {
        /* 878:9 */
        int64_t t45 = INT64_C(0);
        int64_t t46 = INT64_C(4);
        int64_t t47 = (t45 - t46);
        return t47;
    }
    /* 879:5 */
    int64_t t48 = v_ch_369;
    int64_t t49 = INT64_C(113);
    bool t50 = t48 == t49;
    if (t50) {
        /* 880:9 */
        int64_t t51 = INT64_C(0);
        int64_t t52 = INT64_C(5);
        int64_t t53 = (t51 - t52);
        return t53;
    }
    /* 881:5 */
    int64_t t54 = v_ch_369;
    int64_t t55 = INT64_C(107);
    bool t56 = t54 == t55;
    if (t56) {
        /* 882:9 */
        int64_t t57 = INT64_C(0);
        int64_t t58 = INT64_C(6);
        int64_t t59 = (t57 - t58);
        return t59;
    }
    /* 883:5 */
    int64_t t60 = INT64_C(99);
    return t60;
    tom_rt_unreachable(857, 1);
}

/* def analyser_fen — candide.tom:885 */
static tom_user__candide__position tom_u1_tom_f_analyser_fen(tom_str v_fen_370) {
    /* 886:5 */
    tom_arr t0 = tom_u1_tom_f_plateau_vide();
    tom_arr v_b_371 = t0;
    /* 887:5 */
    int64_t t1 = INT64_C(56);
    int64_t v_c_372 = t1;
    /* 888:5 */
    int64_t t2 = INT64_C(0);
    int64_t v_i_373 = t2;
    /* 889:5 */
    tom_str t3 = v_fen_370;
    tom_str_retain(t3);
    int64_t t4 = tom_b_byte_len(t3);
    tom_str_release(t3);
    int64_t v_n_374 = t4;
    /* 891:5 */
    bool t5 = true;
    bool v_phase_375 = t5;
    /* 892:5 */
    for (;;) {
        bool t6 = v_phase_375;
        if (!t6) break;
        /* 893:9 */
        int64_t t7 = v_i_373;
        int64_t t8 = v_n_374;
        bool t9 = t7 >= t8;
        if (t9) {
            /* 894:13 */
            break;
        }
        /* 895:9 */
        tom_str t10 = v_fen_370;
        tom_str_retain(t10);
        int64_t t11 = v_i_373;
        int64_t t12 = tom_b_byte_at(t10, t11, 895, 18);
        tom_str_release(t10);
        int64_t v_ch_376 = t12;
        /* 896:9 */
        int64_t t13 = v_ch_376;
        int64_t t14 = INT64_C(32);
        bool t15 = t13 == t14;
        if (t15) {
            /* 897:13 */
            int64_t t16 = v_i_373;
            int64_t t17 = INT64_C(1);
            int64_t t18 = tom_add_i64(t16, t17, 897, 17);
            v_i_373 = t18;
            /* 898:13 */
            break;
        }
        /* 899:9 */
        int64_t t19 = v_ch_376;
        int64_t t20 = INT64_C(47);
        bool t21 = t19 == t20;
        if (t21) {
            /* 900:13 */
            int64_t t22 = v_c_372;
            int64_t t23 = INT64_C(16);
            int64_t t24 = tom_sub_i64(t22, t23, 900, 17);
            v_c_372 = t24;
            /* 901:13 */
            int64_t t25 = v_i_373;
            int64_t t26 = INT64_C(1);
            int64_t t27 = tom_add_i64(t25, t26, 901, 17);
            v_i_373 = t27;
        } else {
            int64_t t28 = v_ch_376;
            int64_t t29 = INT64_C(49);
            bool t30 = t28 >= t29;
            bool t31 = t30;
            if (t31) {
                int64_t t32 = v_ch_376;
                int64_t t33 = INT64_C(56);
                bool t34 = t32 <= t33;
                t31 = t34;
            }
            if (t31) {
                /* 903:13 */
                int64_t t35 = v_c_372;
                int64_t t36 = v_ch_376;
                int64_t t37 = INT64_C(48);
                int64_t t38 = (t36 - t37);
                int64_t t39 = tom_add_i64(t35, t38, 903, 17);
                v_c_372 = t39;
                /* 904:13 */
                int64_t t40 = v_i_373;
                int64_t t41 = INT64_C(1);
                int64_t t42 = tom_add_i64(t40, t41, 904, 17);
                v_i_373 = t42;
            } else {
                /* 906:13 */
                int64_t t43 = v_ch_376;
                int64_t t44 = tom_u1_tom_f_lettre_piece(t43);
                int64_t v_p_377 = t44;
                /* 907:13 */
                int64_t t45 = v_p_377;
                int64_t t46 = INT64_C(99);
                bool t47 = t45 != t46;
                bool t48 = t47;
                if (t48) {
                    int64_t t49 = v_c_372;
                    int64_t t50 = INT64_C(0);
                    bool t51 = t49 >= t50;
                    t48 = t51;
                }
                bool t52 = t48;
                if (t52) {
                    int64_t t53 = v_c_372;
                    int64_t t54 = INT64_C(64);
                    bool t55 = t53 < t54;
                    t52 = t55;
                }
                if (t52) {
                    /* 908:17 */
                    int64_t t56 = v_c_372;
                    tom_arr_detach(&(v_b_371));
                    int64_t *t57 = (int64_t *)tom_arr_at(v_b_371, t56, 908, 17);
                    int64_t t58 = v_p_377;
                    (*t57) = t58;
                    /* 909:17 */
                    int64_t t59 = v_c_372;
                    int64_t t60 = INT64_C(1);
                    int64_t t61 = (t59 + t60);
                    v_c_372 = t61;
                }
                /* 910:13 */
                int64_t t62 = v_i_373;
                int64_t t63 = INT64_C(1);
                int64_t t64 = tom_add_i64(t62, t63, 910, 17);
                v_i_373 = t64;
            }
        }
    }
    /* 912:5 */
    int64_t t65 = INT64_C(0);
    int64_t v_camp_378 = t65;
    /* 913:5 */
    int64_t t66 = v_i_373;
    int64_t t67 = v_n_374;
    bool t68 = t66 < t67;
    bool t69 = t68;
    if (t69) {
        tom_str t70 = v_fen_370;
        tom_str_retain(t70);
        int64_t t71 = v_i_373;
        int64_t t72 = tom_b_byte_at(t70, t71, 913, 18);
        tom_str_release(t70);
        int64_t t73 = INT64_C(98);
        bool t74 = t72 == t73;
        t69 = t74;
    }
    if (t69) {
        /* 914:9 */
        int64_t t75 = INT64_C(1);
        v_camp_378 = t75;
    }
    /* 915:5 */
    for (;;) {
        int64_t t76 = v_i_373;
        int64_t t77 = v_n_374;
        bool t78 = t76 < t77;
        bool t79 = t78;
        if (t79) {
            tom_str t80 = v_fen_370;
            tom_str_retain(t80);
            int64_t t81 = v_i_373;
            int64_t t82 = tom_b_byte_at(t80, t81, 915, 21);
            tom_str_release(t80);
            int64_t t83 = INT64_C(32);
            bool t84 = t82 != t83;
            t79 = t84;
        }
        if (!t79) break;
        /* 916:9 */
        int64_t t85 = v_i_373;
        int64_t t86 = INT64_C(1);
        int64_t t87 = (t85 + t86);
        v_i_373 = t87;
    }
    /* 917:5 */
    int64_t t88 = v_i_373;
    int64_t t89 = INT64_C(1);
    int64_t t90 = tom_add_i64(t88, t89, 917, 9);
    v_i_373 = t90;
    /* 919:5 */
    int64_t t91 = INT64_C(0);
    int64_t v_roques_379 = t91;
    /* 920:5 */
    for (;;) {
        int64_t t92 = v_i_373;
        int64_t t93 = v_n_374;
        bool t94 = t92 < t93;
        bool t95 = t94;
        if (t95) {
            tom_str t96 = v_fen_370;
            tom_str_retain(t96);
            int64_t t97 = v_i_373;
            int64_t t98 = tom_b_byte_at(t96, t97, 920, 21);
            tom_str_release(t96);
            int64_t t99 = INT64_C(32);
            bool t100 = t98 != t99;
            t95 = t100;
        }
        if (!t95) break;
        /* 921:9 */
        tom_str t101 = v_fen_370;
        tom_str_retain(t101);
        int64_t t102 = v_i_373;
        int64_t t103 = tom_b_byte_at(t101, t102, 921, 19);
        tom_str_release(t101);
        int64_t v_ch2_380 = t103;
        /* 922:9 */
        int64_t t104 = v_ch2_380;
        int64_t t105 = INT64_C(75);
        bool t106 = t104 == t105;
        if (t106) {
            /* 923:13 */
            int64_t t107 = v_roques_379;
            int64_t t108 = INT64_C(1);
            int64_t t109 = tom_add_i64(t107, t108, 923, 22);
            v_roques_379 = t109;
        }
        /* 924:9 */
        int64_t t110 = v_ch2_380;
        int64_t t111 = INT64_C(81);
        bool t112 = t110 == t111;
        if (t112) {
            /* 925:13 */
            int64_t t113 = v_roques_379;
            int64_t t114 = INT64_C(2);
            int64_t t115 = tom_add_i64(t113, t114, 925, 22);
            v_roques_379 = t115;
        }
        /* 926:9 */
        int64_t t116 = v_ch2_380;
        int64_t t117 = INT64_C(107);
        bool t118 = t116 == t117;
        if (t118) {
            /* 927:13 */
            int64_t t119 = v_roques_379;
            int64_t t120 = INT64_C(4);
            int64_t t121 = tom_add_i64(t119, t120, 927, 22);
            v_roques_379 = t121;
        }
        /* 928:9 */
        int64_t t122 = v_ch2_380;
        int64_t t123 = INT64_C(113);
        bool t124 = t122 == t123;
        if (t124) {
            /* 929:13 */
            int64_t t125 = v_roques_379;
            int64_t t126 = INT64_C(8);
            int64_t t127 = tom_add_i64(t125, t126, 929, 22);
            v_roques_379 = t127;
        }
        /* 930:9 */
        int64_t t128 = v_i_373;
        int64_t t129 = INT64_C(1);
        int64_t t130 = (t128 + t129);
        v_i_373 = t130;
    }
    /* 931:5 */
    int64_t t131 = v_i_373;
    int64_t t132 = INT64_C(1);
    int64_t t133 = tom_add_i64(t131, t132, 931, 9);
    v_i_373 = t133;
    /* 933:5 */
    int64_t t134 = -INT64_C(1);
    int64_t v_ep_381 = t134;
    /* 934:5 */
    int64_t t135 = v_i_373;
    int64_t t136 = INT64_C(1);
    int64_t t137 = tom_add_i64(t135, t136, 934, 8);
    int64_t t138 = v_n_374;
    bool t139 = t137 < t138;
    bool t140 = t139;
    if (t140) {
        tom_str t141 = v_fen_370;
        tom_str_retain(t141);
        int64_t t142 = v_i_373;
        int64_t t143 = tom_b_byte_at(t141, t142, 934, 22);
        tom_str_release(t141);
        int64_t t144 = INT64_C(45);
        bool t145 = t143 != t144;
        t140 = t145;
    }
    if (t140) {
        /* 935:9 */
        tom_str t146 = v_fen_370;
        tom_str_retain(t146);
        int64_t t147 = v_i_373;
        int64_t t148 = tom_u1_tom_f_analyser_case(t146, t147);
        v_ep_381 = t148;
    }
    /* 936:5 */
    for (;;) {
        int64_t t149 = v_i_373;
        int64_t t150 = v_n_374;
        bool t151 = t149 < t150;
        bool t152 = t151;
        if (t152) {
            tom_str t153 = v_fen_370;
            tom_str_retain(t153);
            int64_t t154 = v_i_373;
            int64_t t155 = tom_b_byte_at(t153, t154, 936, 21);
            tom_str_release(t153);
            int64_t t156 = INT64_C(32);
            bool t157 = t155 != t156;
            t152 = t157;
        }
        if (!t152) break;
        /* 937:9 */
        int64_t t158 = v_i_373;
        int64_t t159 = INT64_C(1);
        int64_t t160 = (t158 + t159);
        v_i_373 = t160;
    }
    /* 938:5 */
    int64_t t161 = v_i_373;
    int64_t t162 = INT64_C(1);
    int64_t t163 = tom_add_i64(t161, t162, 938, 9);
    v_i_373 = t163;
    /* 940:5 */
    int64_t t164 = INT64_C(0);
    int64_t v_demi_382 = t164;
    /* 941:5 */
    int64_t t165 = INT64_C(1);
    int64_t v_plein_383 = t165;
    /* 942:5 */
    tom_str t166 = v_fen_370;
    tom_str_retain(t166);
    int64_t t167 = v_i_373;
    tom_arr t168 = tom_u1_tom_f_lire_entier_depuis(t166, t167);
    tom_arr v_r1_384 = t168;
    /* 943:5 */
    tom_arr t169 = v_r1_384;
    tom_arr_retain(t169);
    int64_t t170 = INT64_C(0);
    int64_t t171 = *(int64_t *)tom_arr_at(t169, t170, 943, 12);
    tom_arr_release(t169);
    v_demi_382 = t171;
    /* 944:5 */
    tom_arr t172 = v_r1_384;
    tom_arr_retain(t172);
    int64_t t173 = INT64_C(1);
    int64_t t174 = *(int64_t *)tom_arr_at(t172, t173, 944, 9);
    tom_arr_release(t172);
    v_i_373 = t174;
    /* 945:5 */
    tom_str t175 = v_fen_370;
    tom_str_retain(t175);
    int64_t t176 = v_i_373;
    tom_arr t177 = tom_u1_tom_f_lire_entier_depuis(t175, t176);
    tom_arr v_r2_385 = t177;
    /* 946:5 */
    tom_arr t178 = v_r2_385;
    tom_arr_retain(t178);
    int64_t t179 = INT64_C(2);
    int64_t t180 = *(int64_t *)tom_arr_at(t178, t179, 946, 8);
    tom_arr_release(t178);
    int64_t t181 = INT64_C(1);
    bool t182 = t180 == t181;
    if (t182) {
        /* 947:9 */
        tom_arr t183 = v_r2_385;
        tom_arr_retain(t183);
        int64_t t184 = INT64_C(0);
        int64_t t185 = *(int64_t *)tom_arr_at(t183, t184, 947, 17);
        tom_arr_release(t183);
        v_plein_383 = t185;
    }
    /* 948:5 */
    tom_arr t186 = v_b_371;
    tom_arr_retain(t186);
    int64_t t187 = v_camp_378;
    int64_t t188 = v_roques_379;
    int64_t t189 = v_ep_381;
    int64_t t190 = v_demi_382;
    int64_t t191 = v_plein_383;
    tom_user__candide__position t192 = (tom_user__candide__position){ .plateau = t186, .camp = t187, .roques = t188, .ep = t189, .demi = t190, .plein = t191 };
    tom_retain_user__candide__position(&(t192));
    tom_arr_release(t186);
    tom_arr_release(v_r2_385);
    tom_arr_release(v_r1_384);
    tom_arr_release(v_b_371);
    tom_str_release(v_fen_370);
    return t192;
    tom_arr_release(v_r2_385);
    tom_arr_release(v_r1_384);
    tom_arr_release(v_b_371);
    tom_str_release(v_fen_370);
    tom_rt_unreachable(885, 1);
}

/* def lire_entier_depuis — candide.tom:950 */
static tom_arr tom_u1_tom_f_lire_entier_depuis(tom_str v_s_386, int64_t v_debut_387) {
    /* 952:5 */
    int64_t t0 = v_debut_387;
    int64_t v_i_388 = t0;
    /* 953:5 */
    tom_str t1 = v_s_386;
    tom_str_retain(t1);
    int64_t t2 = tom_b_byte_len(t1);
    tom_str_release(t1);
    int64_t v_n_389 = t2;
    /* 954:5 */
    for (;;) {
        int64_t t3 = v_i_388;
        int64_t t4 = v_n_389;
        bool t5 = t3 < t4;
        bool t6 = t5;
        if (t6) {
            tom_str t7 = v_s_386;
            tom_str_retain(t7);
            int64_t t8 = v_i_388;
            int64_t t9 = tom_b_byte_at(t7, t8, 954, 21);
            tom_str_release(t7);
            int64_t t10 = INT64_C(32);
            bool t11 = t9 == t10;
            t6 = t11;
        }
        if (!t6) break;
        /* 955:9 */
        int64_t t12 = v_i_388;
        int64_t t13 = INT64_C(1);
        int64_t t14 = (t12 + t13);
        v_i_388 = t14;
    }
    /* 956:5 */
    int64_t t15 = INT64_C(0);
    int64_t v_v_390 = t15;
    /* 957:5 */
    int64_t t16 = INT64_C(0);
    int64_t v_ok_391 = t16;
    /* 958:5 */
    for (;;) {
        int64_t t17 = v_i_388;
        int64_t t18 = v_n_389;
        bool t19 = t17 < t18;
        if (!t19) break;
        /* 959:9 */
        tom_str t20 = v_s_386;
        tom_str_retain(t20);
        int64_t t21 = v_i_388;
        int64_t t22 = tom_b_byte_at(t20, t21, 959, 18);
        tom_str_release(t20);
        int64_t v_ch_392 = t22;
        /* 960:9 */
        int64_t t23 = v_ch_392;
        int64_t t24 = INT64_C(48);
        bool t25 = t23 < t24;
        bool t26 = t25;
        if (!t26) {
            int64_t t27 = v_ch_392;
            int64_t t28 = INT64_C(57);
            bool t29 = t27 > t28;
            t26 = t29;
        }
        if (t26) {
            /* 961:13 */
            break;
        }
        /* 962:9 */
        int64_t t30 = v_v_390;
        int64_t t31 = INT64_C(10);
        int64_t t32 = tom_mul_i64(t30, t31, 962, 13);
        int64_t t33 = v_ch_392;
        int64_t t34 = INT64_C(48);
        int64_t t35 = tom_sub_i64(t33, t34, 962, 22);
        int64_t t36 = tom_add_i64(t32, t35, 962, 13);
        v_v_390 = t36;
        /* 963:9 */
        int64_t t37 = INT64_C(1);
        v_ok_391 = t37;
        /* 964:9 */
        int64_t t38 = v_i_388;
        int64_t t39 = INT64_C(1);
        int64_t t40 = (t38 + t39);
        v_i_388 = t40;
    }
    /* 965:5 */
    tom_arr t41 = tom_arr_new((int64_t)3, sizeof(int64_t), NULL, NULL);
    int64_t t42 = v_v_390;
    ((int64_t *)t41->data)[0] = t42;
    int64_t t43 = v_i_388;
    ((int64_t *)t41->data)[1] = t43;
    int64_t t44 = v_ok_391;
    ((int64_t *)t41->data)[2] = t44;
    tom_str_release(v_s_386);
    return t41;
    tom_str_release(v_s_386);
    tom_rt_unreachable(950, 1);
}

/* def position_texte — candide.tom:967 */
static tom_str tom_u1_tom_f_position_texte(tom_user__candide__position v_pos_393) {
    /* 969:5 */
    tom_str t0 = TOM_STR("kqrbnp PNBRQK", 13);
    tom_str v_lettres_394 = t0;
    /* 970:5 */
    tom_str t1 = TOM_STR("", 0);
    tom_str v_s_395 = t1;
    /* 971:5 */
    int64_t t2 = INT64_C(7);
    int64_t v_rg_396 = t2;
    /* 972:5 */
    for (;;) {
        int64_t t3 = v_rg_396;
        int64_t t4 = INT64_C(0);
        bool t5 = t3 >= t4;
        if (!t5) break;
        /* 973:9 */
        int64_t t6 = INT64_C(0);
        int64_t v_col_397 = t6;
        /* 974:9 */
        for (;;) {
            int64_t t7 = v_col_397;
            int64_t t8 = INT64_C(8);
            bool t9 = t7 < t8;
            if (!t9) break;
            /* 975:13 */
            tom_arr t10 = v_pos_393.plateau;
            tom_arr_retain(t10);
            int64_t t11 = v_rg_396;
            int64_t t12 = INT64_C(8);
            int64_t t13 = (t11 * t12);
            int64_t t14 = v_col_397;
            int64_t t15 = (t13 + t14);
            int64_t t16 = *(int64_t *)tom_arr_at(t10, t15, 975, 21);
            tom_arr_release(t10);
            int64_t v_p_398 = t16;
            /* 976:13 */
            int64_t t17 = v_p_398;
            int64_t t18 = INT64_C(6);
            int64_t t19 = tom_add_i64(t17, t18, 976, 23);
            int64_t v_idx_399 = t19;
            /* 977:13 */
            tom_str t20 = v_s_395;
            tom_str_retain(t20);
            tom_str t21 = v_lettres_394;
            tom_str_retain(t21);
            int64_t t22 = v_idx_399;
            int64_t t23 = INT64_C(1);
            tom_str t24 = tom_u0_tom_f_slice(t21, t22, t23);
            tom_str t25 = tom_b_concat(t20, t24);
            tom_str_release(t20);
            tom_str_release(t24);
            tom_str_release(v_s_395);
            v_s_395 = t25;
            /* 978:13 */
            int64_t t26 = v_col_397;
            int64_t t27 = INT64_C(1);
            int64_t t28 = (t26 + t27);
            v_col_397 = t28;
        }
        /* 979:9 */
        tom_str t29 = v_s_395;
        tom_str_retain(t29);
        tom_str t30 = TOM_STR("\012", 1);
        tom_str t31 = tom_b_concat(t29, t30);
        tom_str_release(t29);
        tom_str_release(t30);
        tom_str_release(v_s_395);
        v_s_395 = t31;
        /* 980:9 */
        int64_t t32 = v_rg_396;
        int64_t t33 = INT64_C(1);
        int64_t t34 = (t32 - t33);
        v_rg_396 = t34;
    }
    /* 981:5 */
    tom_str t35 = v_s_395;
    tom_str_retain(t35);
    tom_str_release(v_s_395);
    tom_str_release(v_lettres_394);
    tom_release_user__candide__position(&(v_pos_393));
    return t35;
    tom_str_release(v_s_395);
    tom_str_release(v_lettres_394);
    tom_release_user__candide__position(&(v_pos_393));
    tom_rt_unreachable(967, 1);
}

/* def phase_jeu — candide.tom:986 */
static int64_t tom_u1_tom_f_phase_jeu(tom_user__candide__position v_pos_400) {
    /* 991:5 */
    int64_t t0 = INT64_C(0);
    int64_t v_ph_401 = t0;
    /* 992:5 */
    int64_t t1 = INT64_C(0);
    int64_t v_c_402 = t1;
    /* 993:5 */
    for (;;) {
        int64_t t2 = v_c_402;
        int64_t t3 = INT64_C(64);
        bool t4 = t2 < t3;
        if (!t4) break;
        /* 994:9 */
        tom_arr t5 = v_pos_400.plateau;
        tom_arr_retain(t5);
        int64_t t6 = v_c_402;
        int64_t t7 = *(int64_t *)tom_arr_at(t5, t6, 994, 28);
        tom_arr_release(t5);
        int64_t t8 = tom_u1_tom_f_type_piece(t7);
        int64_t v_t_403 = t8;
        /* 995:9 */
        int64_t t9 = v_t_403;
        int64_t t10 = INT64_C(2);
        bool t11 = t9 == t10;
        bool t12 = t11;
        if (!t12) {
            int64_t t13 = v_t_403;
            int64_t t14 = INT64_C(3);
            bool t15 = t13 == t14;
            t12 = t15;
        }
        if (t12) {
            /* 996:13 */
            int64_t t16 = v_ph_401;
            int64_t t17 = INT64_C(1);
            int64_t t18 = tom_add_i64(t16, t17, 996, 18);
            v_ph_401 = t18;
        }
        /* 997:9 */
        int64_t t19 = v_t_403;
        int64_t t20 = INT64_C(4);
        bool t21 = t19 == t20;
        if (t21) {
            /* 998:13 */
            int64_t t22 = v_ph_401;
            int64_t t23 = INT64_C(2);
            int64_t t24 = tom_add_i64(t22, t23, 998, 18);
            v_ph_401 = t24;
        }
        /* 999:9 */
        int64_t t25 = v_t_403;
        int64_t t26 = INT64_C(5);
        bool t27 = t25 == t26;
        if (t27) {
            /* 1000:13 */
            int64_t t28 = v_ph_401;
            int64_t t29 = INT64_C(4);
            int64_t t30 = tom_add_i64(t28, t29, 1000, 18);
            v_ph_401 = t30;
        }
        /* 1001:9 */
        int64_t t31 = v_c_402;
        int64_t t32 = INT64_C(1);
        int64_t t33 = (t31 + t32);
        v_c_402 = t33;
    }
    /* 1002:5 */
    int64_t t34 = v_ph_401;
    tom_release_user__candide__position(&(v_pos_400));
    return t34;
    tom_release_user__candide__position(&(v_pos_400));
    tom_rt_unreachable(986, 1);
}

/* def pion_passe — candide.tom:1004 */
static bool tom_u1_tom_f_pion_passe(tom_user__candide__position v_pos_404, int64_t v_c_405, int64_t v_couleur_406) {
    /* 1008:5 */
    tom_arr t0 = v_pos_404.plateau;
    tom_arr_retain(t0);
    tom_arr v_b_407 = t0;
    /* 1009:5 */
    int64_t t1 = v_c_405;
    int64_t t2 = tom_u1_tom_f_colonne_de(t1);
    int64_t v_col_408 = t2;
    /* 1010:5 */
    int64_t t3 = v_c_405;
    int64_t t4 = tom_u1_tom_f_rang_de(t3);
    int64_t v_rg_409 = t4;
    /* 1011:5 */
    int64_t t5 = v_couleur_406;
    int64_t t6 = tom_u1_tom_f_signe(t5);
    int64_t v_pas_410 = t6;
    /* 1012:5 */
    int64_t t7 = v_rg_409;
    int64_t t8 = v_pas_410;
    int64_t t9 = tom_add_i64(t7, t8, 1012, 17);
    int64_t v_r_411 = t9;
    /* 1013:5 */
    for (;;) {
        int64_t t10 = v_r_411;
        int64_t t11 = INT64_C(0);
        bool t12 = t10 >= t11;
        bool t13 = t12;
        if (t13) {
            int64_t t14 = v_r_411;
            int64_t t15 = INT64_C(8);
            bool t16 = t14 < t15;
            t13 = t16;
        }
        if (!t13) break;
        /* 1014:9 */
        int64_t t17 = -INT64_C(1);
        int64_t v_dc_412 = t17;
        /* 1015:9 */
        for (;;) {
            int64_t t18 = v_dc_412;
            int64_t t19 = INT64_C(1);
            bool t20 = t18 <= t19;
            if (!t20) break;
            /* 1016:13 */
            int64_t t21 = v_col_408;
            int64_t t22 = v_dc_412;
            int64_t t23 = tom_add_i64(t21, t22, 1016, 22);
            int64_t v_cc_413 = t23;
            /* 1017:13 */
            int64_t t24 = v_cc_413;
            int64_t t25 = INT64_C(0);
            bool t26 = t24 >= t25;
            bool t27 = t26;
            if (t27) {
                int64_t t28 = v_cc_413;
                int64_t t29 = INT64_C(8);
                bool t30 = t28 < t29;
                t27 = t30;
            }
            if (t27) {
                /* 1018:17 */
                tom_arr t31 = v_b_407;
                tom_arr_retain(t31);
                int64_t t32 = v_r_411;
                int64_t t33 = INT64_C(8);
                int64_t t34 = (t32 * t33);
                int64_t t35 = v_cc_413;
                int64_t t36 = (t34 + t35);
                int64_t t37 = *(int64_t *)tom_arr_at(t31, t36, 1018, 20);
                tom_arr_release(t31);
                int64_t t38 = INT64_C(0);
                int64_t t39 = v_couleur_406;
                int64_t t40 = tom_u1_tom_f_signe(t39);
                int64_t t41 = tom_sub_i64(t38, t40, 1018, 37);
                bool t42 = t37 == t41;
                if (t42) {
                    /* 1019:21 */
                    bool t43 = false;
                    tom_arr_release(v_b_407);
                    tom_release_user__candide__position(&(v_pos_404));
                    return t43;
                }
            }
            /* 1020:13 */
            int64_t t44 = v_dc_412;
            int64_t t45 = INT64_C(1);
            int64_t t46 = (t44 + t45);
            v_dc_412 = t46;
        }
        /* 1021:9 */
        int64_t t47 = v_r_411;
        int64_t t48 = v_pas_410;
        int64_t t49 = tom_add_i64(t47, t48, 1021, 13);
        v_r_411 = t49;
    }
    /* 1022:5 */
    bool t50 = true;
    tom_arr_release(v_b_407);
    tom_release_user__candide__position(&(v_pos_404));
    return t50;
    tom_arr_release(v_b_407);
    tom_release_user__candide__position(&(v_pos_404));
    tom_rt_unreachable(1004, 1);
}

/* def pion_isole — candide.tom:1024 */
static bool tom_u1_tom_f_pion_isole(tom_user__candide__position v_pos_414, int64_t v_c_415, int64_t v_couleur_416) {
    /* 1027:5 */
    tom_arr t0 = v_pos_414.plateau;
    tom_arr_retain(t0);
    tom_arr v_b_417 = t0;
    /* 1028:5 */
    int64_t t1 = v_c_415;
    int64_t t2 = tom_u1_tom_f_colonne_de(t1);
    int64_t v_col_418 = t2;
    /* 1029:5 */
    int64_t t3 = v_couleur_416;
    int64_t t4 = tom_u1_tom_f_signe(t3);
    int64_t v_ami_419 = t4;
    /* 1030:5 */
    int64_t t5 = INT64_C(0);
    int64_t v_r_420 = t5;
    /* 1031:5 */
    for (;;) {
        int64_t t6 = v_r_420;
        int64_t t7 = INT64_C(8);
        bool t8 = t6 < t7;
        if (!t8) break;
        /* 1032:9 */
        int64_t t9 = -INT64_C(1);
        int64_t v_dc_421 = t9;
        /* 1033:9 */
        for (;;) {
            int64_t t10 = v_dc_421;
            int64_t t11 = INT64_C(1);
            bool t12 = t10 <= t11;
            if (!t12) break;
            /* 1034:13 */
            int64_t t13 = v_dc_421;
            int64_t t14 = INT64_C(0);
            bool t15 = t13 != t14;
            if (t15) {
                /* 1035:17 */
                int64_t t16 = v_col_418;
                int64_t t17 = v_dc_421;
                int64_t t18 = tom_add_i64(t16, t17, 1035, 26);
                int64_t v_cc_422 = t18;
                /* 1036:17 */
                int64_t t19 = v_cc_422;
                int64_t t20 = INT64_C(0);
                bool t21 = t19 >= t20;
                bool t22 = t21;
                if (t22) {
                    int64_t t23 = v_cc_422;
                    int64_t t24 = INT64_C(8);
                    bool t25 = t23 < t24;
                    t22 = t25;
                }
                bool t26 = t22;
                if (t26) {
                    tom_arr t27 = v_b_417;
                    tom_arr_retain(t27);
                    int64_t t28 = v_r_420;
                    int64_t t29 = INT64_C(8);
                    int64_t t30 = (t28 * t29);
                    int64_t t31 = v_cc_422;
                    int64_t t32 = tom_add_i64(t30, t31, 1036, 45);
                    int64_t t33 = *(int64_t *)tom_arr_at(t27, t32, 1036, 43);
                    tom_arr_release(t27);
                    int64_t t34 = v_ami_419;
                    bool t35 = t33 == t34;
                    t26 = t35;
                }
                if (t26) {
                    /* 1037:21 */
                    bool t36 = false;
                    tom_arr_release(v_b_417);
                    tom_release_user__candide__position(&(v_pos_414));
                    return t36;
                }
            }
            /* 1038:13 */
            int64_t t37 = v_dc_421;
            int64_t t38 = INT64_C(2);
            int64_t t39 = (t37 + t38);
            v_dc_421 = t39;
        }
        /* 1039:9 */
        int64_t t40 = v_r_420;
        int64_t t41 = INT64_C(1);
        int64_t t42 = (t40 + t41);
        v_r_420 = t42;
    }
    /* 1040:5 */
    bool t43 = true;
    tom_arr_release(v_b_417);
    tom_release_user__candide__position(&(v_pos_414));
    return t43;
    tom_arr_release(v_b_417);
    tom_release_user__candide__position(&(v_pos_414));
    tom_rt_unreachable(1024, 1);
}

/* def colonne_a_pion — candide.tom:1042 */
static bool tom_u1_tom_f_colonne_a_pion(tom_user__candide__position v_pos_423, int64_t v_col_424, int64_t v_couleur_425) {
    /* 1043:5 */
    int64_t t0 = v_couleur_425;
    int64_t t1 = tom_u1_tom_f_signe(t0);
    int64_t v_ami_426 = t1;
    /* 1044:5 */
    int64_t t2 = INT64_C(0);
    int64_t v_r_427 = t2;
    /* 1045:5 */
    for (;;) {
        int64_t t3 = v_r_427;
        int64_t t4 = INT64_C(8);
        bool t5 = t3 < t4;
        if (!t5) break;
        /* 1046:9 */
        tom_arr t6 = v_pos_423.plateau;
        tom_arr_retain(t6);
        int64_t t7 = v_r_427;
        int64_t t8 = INT64_C(8);
        int64_t t9 = (t7 * t8);
        int64_t t10 = v_col_424;
        int64_t t11 = tom_add_i64(t9, t10, 1046, 24);
        int64_t t12 = *(int64_t *)tom_arr_at(t6, t11, 1046, 12);
        tom_arr_release(t6);
        int64_t t13 = v_ami_426;
        bool t14 = t12 == t13;
        if (t14) {
            /* 1047:13 */
            bool t15 = true;
            tom_release_user__candide__position(&(v_pos_423));
            return t15;
        }
        /* 1048:9 */
        int64_t t16 = v_r_427;
        int64_t t17 = INT64_C(1);
        int64_t t18 = (t16 + t17);
        v_r_427 = t18;
    }
    /* 1049:5 */
    bool t19 = false;
    tom_release_user__candide__position(&(v_pos_423));
    return t19;
    tom_release_user__candide__position(&(v_pos_423));
    tom_rt_unreachable(1042, 1);
}

/* def materiel_insuffisant — candide.tom:1051 */
static bool tom_u1_tom_f_materiel_insuffisant(tom_user__candide__position v_pos_428) {
    /* 1055:5 */
    int64_t t0 = INT64_C(0);
    int64_t v_mineures_429 = t0;
    /* 1056:5 */
    int64_t t1 = INT64_C(0);
    int64_t v_autres_430 = t1;
    /* 1057:5 */
    int64_t t2 = -INT64_C(1);
    int64_t v_fou_blanc_case_431 = t2;
    /* 1058:5 */
    int64_t t3 = -INT64_C(1);
    int64_t v_fou_noir_case_432 = t3;
    /* 1059:5 */
    int64_t t4 = INT64_C(0);
    int64_t v_c_433 = t4;
    /* 1060:5 */
    for (;;) {
        int64_t t5 = v_c_433;
        int64_t t6 = INT64_C(64);
        bool t7 = t5 < t6;
        if (!t7) break;
        /* 1061:9 */
        tom_arr t8 = v_pos_428.plateau;
        tom_arr_retain(t8);
        int64_t t9 = v_c_433;
        int64_t t10 = *(int64_t *)tom_arr_at(t8, t9, 1061, 28);
        tom_arr_release(t8);
        int64_t t11 = tom_u1_tom_f_type_piece(t10);
        int64_t v_t_434 = t11;
        /* 1062:9 */
        int64_t t12 = v_t_434;
        int64_t t13 = INT64_C(1);
        bool t14 = t12 == t13;
        bool t15 = t14;
        if (!t15) {
            int64_t t16 = v_t_434;
            int64_t t17 = INT64_C(4);
            bool t18 = t16 == t17;
            t15 = t18;
        }
        bool t19 = t15;
        if (!t19) {
            int64_t t20 = v_t_434;
            int64_t t21 = INT64_C(5);
            bool t22 = t20 == t21;
            t19 = t22;
        }
        if (t19) {
            /* 1063:13 */
            int64_t t23 = v_autres_430;
            int64_t t24 = INT64_C(1);
            int64_t t25 = tom_add_i64(t23, t24, 1063, 22);
            v_autres_430 = t25;
        }
        /* 1064:9 */
        int64_t t26 = v_t_434;
        int64_t t27 = INT64_C(2);
        bool t28 = t26 == t27;
        bool t29 = t28;
        if (!t29) {
            int64_t t30 = v_t_434;
            int64_t t31 = INT64_C(3);
            bool t32 = t30 == t31;
            t29 = t32;
        }
        if (t29) {
            /* 1065:13 */
            int64_t t33 = v_mineures_429;
            int64_t t34 = INT64_C(1);
            int64_t t35 = tom_add_i64(t33, t34, 1065, 24);
            v_mineures_429 = t35;
            /* 1066:13 */
            int64_t t36 = v_t_434;
            int64_t t37 = INT64_C(3);
            bool t38 = t36 == t37;
            if (t38) {
                /* 1067:17 */
                tom_arr t39 = v_pos_428.plateau;
                tom_arr_retain(t39);
                int64_t t40 = v_c_433;
                int64_t t41 = *(int64_t *)tom_arr_at(t39, t40, 1067, 34);
                tom_arr_release(t39);
                int64_t t42 = tom_u1_tom_f_couleur_piece(t41);
                int64_t t43 = INT64_C(0);
                bool t44 = t42 == t43;
                if (t44) {
                    /* 1068:21 */
                    int64_t t45 = v_c_433;
                    int64_t t46 = tom_u1_tom_f_colonne_de(t45);
                    int64_t t47 = v_c_433;
                    int64_t t48 = tom_u1_tom_f_rang_de(t47);
                    int64_t t49 = tom_add_i64(t46, t48, 1068, 38);
                    int64_t t50 = INT64_C(2);
                    int64_t t51 = (t49 % t50);
                    v_fou_blanc_case_431 = t51;
                } else {
                    /* 1070:21 */
                    int64_t t52 = v_c_433;
                    int64_t t53 = tom_u1_tom_f_colonne_de(t52);
                    int64_t t54 = v_c_433;
                    int64_t t55 = tom_u1_tom_f_rang_de(t54);
                    int64_t t56 = tom_add_i64(t53, t55, 1070, 37);
                    int64_t t57 = INT64_C(2);
                    int64_t t58 = (t56 % t57);
                    v_fou_noir_case_432 = t58;
                }
            }
        }
        /* 1071:9 */
        int64_t t59 = v_c_433;
        int64_t t60 = INT64_C(1);
        int64_t t61 = (t59 + t60);
        v_c_433 = t61;
    }
    /* 1072:5 */
    int64_t t62 = v_autres_430;
    int64_t t63 = INT64_C(0);
    bool t64 = t62 > t63;
    if (t64) {
        /* 1073:9 */
        bool t65 = false;
        tom_release_user__candide__position(&(v_pos_428));
        return t65;
    }
    /* 1074:5 */
    int64_t t66 = v_mineures_429;
    int64_t t67 = INT64_C(1);
    bool t68 = t66 <= t67;
    if (t68) {
        /* 1075:9 */
        bool t69 = true;
        tom_release_user__candide__position(&(v_pos_428));
        return t69;
    }
    /* 1076:5 */
    int64_t t70 = v_mineures_429;
    int64_t t71 = INT64_C(2);
    bool t72 = t70 == t71;
    bool t73 = t72;
    if (t73) {
        int64_t t74 = v_fou_blanc_case_431;
        int64_t t75 = INT64_C(0);
        bool t76 = t74 >= t75;
        t73 = t76;
    }
    bool t77 = t73;
    if (t77) {
        int64_t t78 = v_fou_noir_case_432;
        int64_t t79 = INT64_C(0);
        bool t80 = t78 >= t79;
        t77 = t80;
    }
    bool t81 = t77;
    if (t81) {
        int64_t t82 = v_fou_blanc_case_431;
        int64_t t83 = v_fou_noir_case_432;
        bool t84 = t82 == t83;
        t81 = t84;
    }
    if (t81) {
        /* 1077:9 */
        bool t85 = true;
        tom_release_user__candide__position(&(v_pos_428));
        return t85;
    }
    /* 1078:5 */
    bool t86 = false;
    tom_release_user__candide__position(&(v_pos_428));
    return t86;
    tom_release_user__candide__position(&(v_pos_428));
    tom_rt_unreachable(1051, 1);
}

/* def evaluer — candide.tom:1080 */
static int64_t tom_u1_tom_f_evaluer(tom_user__candide__position v_pos_435) {
    /* 1081:5 */
    tom_arr t0 = v_pos_435.plateau;
    tom_arr_retain(t0);
    tom_arr v_b_436 = t0;
    /* 1082:5 */
    tom_user__candide__position t1 = v_pos_435;
    tom_retain_user__candide__position(&(t1));
    bool t2 = tom_u1_tom_f_materiel_insuffisant(t1);
    if (t2) {
        /* 1083:9 */
        int64_t t3 = INT64_C(0);
        tom_arr_release(v_b_436);
        tom_release_user__candide__position(&(v_pos_435));
        return t3;
    }
    /* 1084:5 */
    tom_user__candide__position t4 = v_pos_435;
    tom_retain_user__candide__position(&(t4));
    int64_t t5 = tom_u1_tom_f_phase_jeu(t4);
    int64_t v_ph_437 = t5;
    /* 1085:5 */
    int64_t t6 = INT64_C(0);
    int64_t v_score_438 = t6;
    /* 1089:5 */
    int64_t t7 = v_pos_435.camp;
    int64_t t8 = INT64_C(0);
    bool t9 = t7 == t8;
    if (t9) {
        /* 1090:9 */
        int64_t t10 = v_score_438;
        int64_t t11 = INT64_C(20);
        int64_t t12 = (t10 + t11);
        v_score_438 = t12;
    } else {
        /* 1092:9 */
        int64_t t13 = v_score_438;
        int64_t t14 = INT64_C(20);
        int64_t t15 = (t13 - t14);
        v_score_438 = t15;
    }
    /* 1093:5 */
    tom_arr t16 = tom_arr_new((int64_t)2, sizeof(int64_t), NULL, NULL);
    int64_t t17 = INT64_C(0);
    ((int64_t *)t16->data)[0] = t17;
    int64_t t18 = INT64_C(0);
    ((int64_t *)t16->data)[1] = t18;
    tom_arr v_fous_439 = t16;
    /* 1094:5 */
    tom_arr t19 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
    tom_arr v_pions_colonne_440 = t19;
    /* 1095:5 */
    int64_t t20 = INT64_C(0);
    int64_t v_i0_441 = t20;
    /* 1096:5 */
    for (;;) {
        int64_t t21 = v_i0_441;
        int64_t t22 = INT64_C(16);
        bool t23 = t21 < t22;
        if (!t23) break;
        /* 1097:9 */
        int64_t t24 = INT64_C(0);
        v_pions_colonne_440 = tom_arr_push_owned(v_pions_colonne_440, &t24);
        /* 1098:9 */
        int64_t t25 = v_i0_441;
        int64_t t26 = INT64_C(1);
        int64_t t27 = (t25 + t26);
        v_i0_441 = t27;
    }
    /* 1099:5 */
    int64_t t28 = INT64_C(0);
    int64_t v_c_442 = t28;
    /* 1100:5 */
    for (;;) {
        int64_t t29 = v_c_442;
        int64_t t30 = INT64_C(64);
        bool t31 = t29 < t30;
        if (!t31) break;
        /* 1101:9 */
        tom_arr t32 = v_b_436;
        tom_arr_retain(t32);
        int64_t t33 = v_c_442;
        int64_t t34 = *(int64_t *)tom_arr_at(t32, t33, 1101, 17);
        tom_arr_release(t32);
        int64_t v_p_443 = t34;
        /* 1102:9 */
        int64_t t35 = v_p_443;
        int64_t t36 = INT64_C(0);
        bool t37 = t35 != t36;
        if (t37) {
            /* 1103:13 */
            int64_t t38 = v_p_443;
            int64_t t39 = tom_u1_tom_f_couleur_piece(t38);
            int64_t v_coul_444 = t39;
            /* 1104:13 */
            int64_t t40 = v_p_443;
            int64_t t41 = tom_u1_tom_f_type_piece(t40);
            int64_t t42 = INT64_C(1);
            bool t43 = t41 == t42;
            if (t43) {
                /* 1105:17 */
                int64_t t44 = v_coul_444;
                int64_t t45 = INT64_C(8);
                int64_t t46 = tom_mul_i64(t44, t45, 1105, 27);
                int64_t t47 = v_c_442;
                int64_t t48 = tom_u1_tom_f_colonne_de(t47);
                int64_t t49 = tom_add_i64(t46, t48, 1105, 27);
                int64_t v_idx_445 = t49;
                /* 1106:17 */
                int64_t t50 = v_idx_445;
                tom_arr_detach(&(v_pions_colonne_440));
                int64_t *t51 = (int64_t *)tom_arr_at(v_pions_colonne_440, t50, 1106, 17);
                tom_arr t52 = v_pions_colonne_440;
                tom_arr_retain(t52);
                int64_t t53 = v_idx_445;
                int64_t t54 = *(int64_t *)tom_arr_at(t52, t53, 1106, 38);
                tom_arr_release(t52);
                int64_t t55 = INT64_C(1);
                int64_t t56 = tom_add_i64(t54, t55, 1106, 38);
                (*t51) = t56;
            }
        }
        /* 1107:9 */
        int64_t t57 = v_c_442;
        int64_t t58 = INT64_C(1);
        int64_t t59 = (t57 + t58);
        v_c_442 = t59;
    }
    /* 1108:5 */
    int64_t t60 = INT64_C(0);
    v_c_442 = t60;
    /* 1109:5 */
    for (;;) {
        int64_t t61 = v_c_442;
        int64_t t62 = INT64_C(64);
        bool t63 = t61 < t62;
        if (!t63) break;
        /* 1110:9 */
        tom_arr t64 = v_b_436;
        tom_arr_retain(t64);
        int64_t t65 = v_c_442;
        int64_t t66 = *(int64_t *)tom_arr_at(t64, t65, 1110, 17);
        tom_arr_release(t64);
        int64_t v_p_446 = t66;
        /* 1111:9 */
        int64_t t67 = v_p_446;
        int64_t t68 = INT64_C(0);
        bool t69 = t67 != t68;
        if (t69) {
            /* 1112:13 */
            int64_t t70 = v_p_446;
            int64_t t71 = tom_u1_tom_f_type_piece(t70);
            int64_t v_t_447 = t71;
            /* 1113:13 */
            int64_t t72 = v_p_446;
            int64_t t73 = tom_u1_tom_f_couleur_piece(t72);
            int64_t v_coul_448 = t73;
            /* 1114:13 */
            int64_t t74 = v_coul_448;
            int64_t t75 = tom_u1_tom_f_signe(t74);
            int64_t v_s_449 = t75;
            /* 1115:13 */
            int64_t t76 = v_c_442;
            int64_t t77 = tom_u1_tom_f_colonne_de(t76);
            int64_t v_col_450 = t77;
            /* 1116:13 */
            int64_t t78 = v_c_442;
            int64_t t79 = tom_u1_tom_f_rang_de(t78);
            int64_t v_rg_451 = t79;
            /* 1118:13 */
            int64_t t80 = v_rg_451;
            int64_t v_rr_452 = t80;
            /* 1119:13 */
            int64_t t81 = v_coul_448;
            int64_t t82 = INT64_C(1);
            bool t83 = t81 == t82;
            if (t83) {
                /* 1120:17 */
                int64_t t84 = INT64_C(7);
                int64_t t85 = v_rg_451;
                int64_t t86 = tom_sub_i64(t84, t85, 1120, 22);
                v_rr_452 = t86;
            }
            /* 1121:13 */
            int64_t t87 = v_score_438;
            int64_t t88 = v_s_449;
            int64_t t89 = v_t_447;
            int64_t t90 = tom_u1_tom_f_valeur_piece(t89);
            int64_t t91 = tom_mul_i64(t88, t90, 1121, 29);
            int64_t t92 = tom_add_i64(t87, t91, 1121, 21);
            v_score_438 = t92;
            /* 1122:13 */
            int64_t t93 = v_t_447;
            int64_t t94 = INT64_C(3);
            bool t95 = t93 == t94;
            if (t95) {
                /* 1123:17 */
                int64_t t96 = v_coul_448;
                tom_arr_detach(&(v_fous_439));
                int64_t *t97 = (int64_t *)tom_arr_at(v_fous_439, t96, 1123, 17);
                tom_arr t98 = v_fous_439;
                tom_arr_retain(t98);
                int64_t t99 = v_coul_448;
                int64_t t100 = *(int64_t *)tom_arr_at(t98, t99, 1123, 30);
                tom_arr_release(t98);
                int64_t t101 = INT64_C(1);
                int64_t t102 = tom_add_i64(t100, t101, 1123, 30);
                (*t97) = t102;
            }
            /* 1124:13 */
            int64_t t103 = v_t_447;
            int64_t t104 = INT64_C(1);
            bool t105 = t103 == t104;
            if (t105) {
                /* 1128:17 */
                int64_t t106 = v_score_438;
                int64_t t107 = v_s_449;
                int64_t t108 = v_rr_452;
                int64_t t109 = tom_mul_i64(t107, t108, 1128, 33);
                int64_t t110 = INT64_C(2);
                int64_t t111 = tom_mul_i64(t109, t110, 1128, 33);
                int64_t t112 = tom_add_i64(t106, t111, 1128, 25);
                v_score_438 = t112;
                /* 1132:17 */
                tom_user__candide__position t113 = v_pos_435;
                tom_retain_user__candide__position(&(t113));
                int64_t t114 = v_c_442;
                int64_t t115 = v_coul_448;
                bool t116 = tom_u1_tom_f_pion_passe(t113, t114, t115);
                if (t116) {
                    /* 1137:21 */
                    tom_arr t117 = tom_arr_new((int64_t)8, sizeof(int64_t), NULL, NULL);
                    int64_t t118 = INT64_C(0);
                    ((int64_t *)t117->data)[0] = t118;
                    int64_t t119 = INT64_C(5);
                    ((int64_t *)t117->data)[1] = t119;
                    int64_t t120 = INT64_C(10);
                    ((int64_t *)t117->data)[2] = t120;
                    int64_t t121 = INT64_C(15);
                    ((int64_t *)t117->data)[3] = t121;
                    int64_t t122 = INT64_C(25);
                    ((int64_t *)t117->data)[4] = t122;
                    int64_t t123 = INT64_C(50);
                    ((int64_t *)t117->data)[5] = t123;
                    int64_t t124 = INT64_C(90);
                    ((int64_t *)t117->data)[6] = t124;
                    int64_t t125 = INT64_C(0);
                    ((int64_t *)t117->data)[7] = t125;
                    tom_arr v_bonus_passe_453 = t117;
                    /* 1138:21 */
                    int64_t t126 = v_score_438;
                    int64_t t127 = v_s_449;
                    tom_arr t128 = v_bonus_passe_453;
                    tom_arr_retain(t128);
                    int64_t t129 = v_rr_452;
                    int64_t t130 = *(int64_t *)tom_arr_at(t128, t129, 1138, 41);
                    tom_arr_release(t128);
                    int64_t t131 = tom_mul_i64(t127, t130, 1138, 37);
                    int64_t t132 = tom_add_i64(t126, t131, 1138, 29);
                    v_score_438 = t132;
                    tom_arr_release(v_bonus_passe_453);
                } else {
                    /* 1140:21 */
                    tom_user__candide__position t133 = v_pos_435;
                    tom_retain_user__candide__position(&(t133));
                    int64_t t134 = v_c_442;
                    int64_t t135 = v_coul_448;
                    bool t136 = tom_u1_tom_f_pion_isole(t133, t134, t135);
                    if (t136) {
                        /* 1143:25 */
                        int64_t t137 = v_score_438;
                        int64_t t138 = v_s_449;
                        int64_t t139 = INT64_C(14);
                        int64_t t140 = tom_mul_i64(t138, t139, 1143, 41);
                        int64_t t141 = tom_sub_i64(t137, t140, 1143, 33);
                        v_score_438 = t141;
                    }
                }
                /* 1146:17 */
                tom_arr t142 = v_pions_colonne_440;
                tom_arr_retain(t142);
                int64_t t143 = v_coul_448;
                int64_t t144 = INT64_C(8);
                int64_t t145 = tom_mul_i64(t143, t144, 1146, 34);
                int64_t t146 = v_col_450;
                int64_t t147 = tom_add_i64(t145, t146, 1146, 34);
                int64_t t148 = *(int64_t *)tom_arr_at(t142, t147, 1146, 20);
                tom_arr_release(t142);
                int64_t t149 = INT64_C(1);
                bool t150 = t148 > t149;
                if (t150) {
                    /* 1147:21 */
                    int64_t t151 = v_score_438;
                    int64_t t152 = v_s_449;
                    int64_t t153 = INT64_C(10);
                    int64_t t154 = tom_mul_i64(t152, t153, 1147, 37);
                    int64_t t155 = tom_sub_i64(t151, t154, 1147, 29);
                    v_score_438 = t155;
                }
                /* 1150:17 */
                int64_t t156 = v_c_442;
                int64_t t157 = INT64_C(27);
                bool t158 = t156 == t157;
                bool t159 = t158;
                if (!t159) {
                    int64_t t160 = v_c_442;
                    int64_t t161 = INT64_C(28);
                    bool t162 = t160 == t161;
                    t159 = t162;
                }
                bool t163 = t159;
                if (!t163) {
                    int64_t t164 = v_c_442;
                    int64_t t165 = INT64_C(35);
                    bool t166 = t164 == t165;
                    t163 = t166;
                }
                bool t167 = t163;
                if (!t167) {
                    int64_t t168 = v_c_442;
                    int64_t t169 = INT64_C(36);
                    bool t170 = t168 == t169;
                    t167 = t170;
                }
                if (t167) {
                    /* 1151:21 */
                    int64_t t171 = v_score_438;
                    int64_t t172 = v_s_449;
                    int64_t t173 = INT64_C(14);
                    int64_t t174 = tom_mul_i64(t172, t173, 1151, 37);
                    int64_t t175 = tom_add_i64(t171, t174, 1151, 29);
                    v_score_438 = t175;
                }
                /* 1156:17 */
                int64_t t176 = v_col_450;
                int64_t t177 = INT64_C(3);
                bool t178 = t176 == t177;
                bool t179 = t178;
                if (!t179) {
                    int64_t t180 = v_col_450;
                    int64_t t181 = INT64_C(4);
                    bool t182 = t180 == t181;
                    t179 = t182;
                }
                if (t179) {
                    /* 1157:21 */
                    int64_t t183 = v_rr_452;
                    int64_t t184 = INT64_C(3);
                    bool t185 = t183 == t184;
                    if (t185) {
                        /* 1158:25 */
                        int64_t t186 = v_score_438;
                        int64_t t187 = v_s_449;
                        int64_t t188 = INT64_C(10);
                        int64_t t189 = tom_mul_i64(t187, t188, 1158, 41);
                        int64_t t190 = tom_add_i64(t186, t189, 1158, 33);
                        v_score_438 = t190;
                    }
                    /* 1159:21 */
                    int64_t t191 = v_rr_452;
                    int64_t t192 = INT64_C(2);
                    bool t193 = t191 == t192;
                    if (t193) {
                        /* 1160:25 */
                        int64_t t194 = v_score_438;
                        int64_t t195 = v_s_449;
                        int64_t t196 = INT64_C(5);
                        int64_t t197 = tom_mul_i64(t195, t196, 1160, 41);
                        int64_t t198 = tom_add_i64(t194, t197, 1160, 33);
                        v_score_438 = t198;
                    }
                }
            }
            /* 1161:13 */
            int64_t t199 = v_t_447;
            int64_t t200 = INT64_C(2);
            bool t201 = t199 == t200;
            if (t201) {
                /* 1165:17 */
                int64_t t202 = v_col_450;
                int64_t t203 = INT64_C(3);
                int64_t t204 = tom_sub_i64(t202, t203, 1165, 39);
                int64_t t205 = tom_b_abs(t204, 1165, 35);
                int64_t t206 = v_col_450;
                int64_t t207 = INT64_C(4);
                int64_t t208 = tom_sub_i64(t206, t207, 1165, 54);
                int64_t t209 = tom_b_abs(t208, 1165, 50);
                int64_t t210 = tom_add_i64(t205, t209, 1165, 35);
                int64_t v_dist_centre_454 = t210;
                /* 1166:17 */
                int64_t t211 = v_rg_451;
                int64_t t212 = INT64_C(3);
                int64_t t213 = tom_sub_i64(t211, t212, 1166, 37);
                int64_t t214 = tom_b_abs(t213, 1166, 33);
                int64_t t215 = v_rg_451;
                int64_t t216 = INT64_C(4);
                int64_t t217 = tom_sub_i64(t215, t216, 1166, 51);
                int64_t t218 = tom_b_abs(t217, 1166, 47);
                int64_t t219 = tom_add_i64(t214, t218, 1166, 33);
                int64_t v_dist_rang_455 = t219;
                /* 1167:17 */
                int64_t t220 = v_score_438;
                int64_t t221 = v_s_449;
                int64_t t222 = INT64_C(8);
                int64_t t223 = v_dist_centre_454;
                int64_t t224 = (t222 - t223);
                int64_t t225 = v_dist_rang_455;
                int64_t t226 = tom_sub_i64(t224, t225, 1167, 37);
                int64_t t227 = tom_mul_i64(t221, t226, 1167, 33);
                int64_t t228 = INT64_C(2);
                int64_t t229 = tom_mul_i64(t227, t228, 1167, 33);
                int64_t t230 = tom_add_i64(t220, t229, 1167, 25);
                v_score_438 = t230;
                /* 1168:17 */
                int64_t t231 = v_col_450;
                int64_t t232 = INT64_C(0);
                bool t233 = t231 == t232;
                bool t234 = t233;
                if (!t234) {
                    int64_t t235 = v_col_450;
                    int64_t t236 = INT64_C(7);
                    bool t237 = t235 == t236;
                    t234 = t237;
                }
                if (t234) {
                    /* 1169:21 */
                    int64_t t238 = v_score_438;
                    int64_t t239 = v_s_449;
                    int64_t t240 = INT64_C(12);
                    int64_t t241 = tom_mul_i64(t239, t240, 1169, 37);
                    int64_t t242 = tom_sub_i64(t238, t241, 1169, 29);
                    v_score_438 = t242;
                }
            }
            /* 1170:13 */
            int64_t t243 = v_t_447;
            int64_t t244 = INT64_C(3);
            bool t245 = t243 == t244;
            if (t245) {
                /* 1172:17 */
                int64_t t246 = v_score_438;
                int64_t t247 = v_s_449;
                int64_t t248 = v_rr_452;
                int64_t t249 = tom_mul_i64(t247, t248, 1172, 33);
                int64_t t250 = tom_add_i64(t246, t249, 1172, 25);
                v_score_438 = t250;
            }
            /* 1173:13 */
            int64_t t251 = v_t_447;
            int64_t t252 = INT64_C(4);
            bool t253 = t251 == t252;
            if (t253) {
                /* 1178:17 */
                tom_user__candide__position t254 = v_pos_435;
                tom_retain_user__candide__position(&(t254));
                int64_t t255 = v_col_450;
                int64_t t256 = v_coul_448;
                bool t257 = tom_u1_tom_f_colonne_a_pion(t254, t255, t256);
                bool v_ami_col_456 = t257;
                /* 1179:17 */
                tom_user__candide__position t258 = v_pos_435;
                tom_retain_user__candide__position(&(t258));
                int64_t t259 = v_col_450;
                int64_t t260 = v_coul_448;
                int64_t t261 = tom_u1_tom_f_adversaire(t260);
                bool t262 = tom_u1_tom_f_colonne_a_pion(t258, t259, t261);
                bool v_adv_col_457 = t262;
                /* 1180:17 */
                bool t263 = v_ami_col_456;
                bool t264 = !t263;
                bool t265 = t264;
                if (t265) {
                    bool t266 = v_adv_col_457;
                    bool t267 = !t266;
                    t265 = t267;
                }
                if (t265) {
                    /* 1181:21 */
                    int64_t t268 = v_score_438;
                    int64_t t269 = v_s_449;
                    int64_t t270 = INT64_C(16);
                    int64_t t271 = tom_mul_i64(t269, t270, 1181, 37);
                    int64_t t272 = tom_add_i64(t268, t271, 1181, 29);
                    v_score_438 = t272;
                } else {
                    bool t273 = v_ami_col_456;
                    bool t274 = !t273;
                    if (t274) {
                        /* 1183:21 */
                        int64_t t275 = v_score_438;
                        int64_t t276 = v_s_449;
                        int64_t t277 = INT64_C(8);
                        int64_t t278 = tom_mul_i64(t276, t277, 1183, 37);
                        int64_t t279 = tom_add_i64(t275, t278, 1183, 29);
                        v_score_438 = t279;
                    }
                }
                /* 1185:17 */
                int64_t t280 = v_rr_452;
                int64_t t281 = INT64_C(6);
                bool t282 = t280 == t281;
                if (t282) {
                    /* 1186:21 */
                    int64_t t283 = v_score_438;
                    int64_t t284 = v_s_449;
                    int64_t t285 = INT64_C(14);
                    int64_t t286 = tom_mul_i64(t284, t285, 1186, 37);
                    int64_t t287 = tom_add_i64(t283, t286, 1186, 29);
                    v_score_438 = t287;
                }
            }
            /* 1187:13 */
            int64_t t288 = v_t_447;
            int64_t t289 = INT64_C(5);
            bool t290 = t288 == t289;
            if (t290) {
                /* 1190:17 */
                int64_t t291 = v_ph_437;
                int64_t t292 = INT64_C(16);
                bool t293 = t291 > t292;
                bool t294 = t293;
                if (t294) {
                    int64_t t295 = v_rr_452;
                    int64_t t296 = INT64_C(3);
                    bool t297 = t295 < t296;
                    t294 = t297;
                }
                if (t294) {
                    /* 1191:21 */
                    int64_t t298 = v_score_438;
                    int64_t t299 = v_s_449;
                    int64_t t300 = INT64_C(6);
                    int64_t t301 = tom_mul_i64(t299, t300, 1191, 37);
                    int64_t t302 = tom_sub_i64(t298, t301, 1191, 29);
                    v_score_438 = t302;
                }
            }
            /* 1192:13 */
            int64_t t303 = v_t_447;
            int64_t t304 = INT64_C(6);
            bool t305 = t303 == t304;
            if (t305) {
                /* 1197:17 */
                int64_t t306 = v_ph_437;
                int64_t t307 = INT64_C(8);
                bool t308 = t306 > t307;
                if (t308) {
                    /* 1198:21 */
                    int64_t t309 = v_c_442;
                    int64_t t310 = INT64_C(6);
                    bool t311 = t309 == t310;
                    bool t312 = t311;
                    if (!t312) {
                        int64_t t313 = v_c_442;
                        int64_t t314 = INT64_C(2);
                        bool t315 = t313 == t314;
                        t312 = t315;
                    }
                    bool t316 = t312;
                    if (!t316) {
                        int64_t t317 = v_c_442;
                        int64_t t318 = INT64_C(62);
                        bool t319 = t317 == t318;
                        t316 = t319;
                    }
                    bool t320 = t316;
                    if (!t320) {
                        int64_t t321 = v_c_442;
                        int64_t t322 = INT64_C(58);
                        bool t323 = t321 == t322;
                        t320 = t323;
                    }
                    if (t320) {
                        /* 1199:25 */
                        int64_t t324 = v_score_438;
                        int64_t t325 = v_s_449;
                        int64_t t326 = INT64_C(18);
                        int64_t t327 = tom_mul_i64(t325, t326, 1199, 41);
                        int64_t t328 = tom_add_i64(t324, t327, 1199, 33);
                        v_score_438 = t328;
                    }
                    /* 1200:21 */
                    int64_t t329 = INT64_C(0);
                    int64_t v_bouclier_458 = t329;
                    /* 1201:21 */
                    int64_t t330 = v_coul_448;
                    int64_t t331 = tom_u1_tom_f_signe(t330);
                    int64_t v_dir_459 = t331;
                    /* 1202:21 */
                    int64_t t332 = -INT64_C(1);
                    int64_t v_dc_460 = t332;
                    /* 1203:21 */
                    for (;;) {
                        int64_t t333 = v_dc_460;
                        int64_t t334 = INT64_C(1);
                        bool t335 = t333 <= t334;
                        if (!t335) break;
                        /* 1204:25 */
                        int64_t t336 = v_col_450;
                        int64_t t337 = v_dc_460;
                        int64_t t338 = tom_add_i64(t336, t337, 1204, 34);
                        int64_t v_cc_461 = t338;
                        /* 1205:25 */
                        int64_t t339 = v_rg_451;
                        int64_t t340 = v_dir_459;
                        int64_t t341 = tom_add_i64(t339, t340, 1205, 35);
                        int64_t v_rr2_462 = t341;
                        /* 1206:25 */
                        int64_t t342 = v_cc_461;
                        int64_t t343 = INT64_C(0);
                        bool t344 = t342 >= t343;
                        bool t345 = t344;
                        if (t345) {
                            int64_t t346 = v_cc_461;
                            int64_t t347 = INT64_C(8);
                            bool t348 = t346 < t347;
                            t345 = t348;
                        }
                        bool t349 = t345;
                        if (t349) {
                            int64_t t350 = v_rr2_462;
                            int64_t t351 = INT64_C(0);
                            bool t352 = t350 >= t351;
                            t349 = t352;
                        }
                        bool t353 = t349;
                        if (t353) {
                            int64_t t354 = v_rr2_462;
                            int64_t t355 = INT64_C(8);
                            bool t356 = t354 < t355;
                            t353 = t356;
                        }
                        if (t353) {
                            /* 1207:29 */
                            tom_arr t357 = v_b_436;
                            tom_arr_retain(t357);
                            int64_t t358 = v_rr2_462;
                            int64_t t359 = INT64_C(8);
                            int64_t t360 = (t358 * t359);
                            int64_t t361 = v_cc_461;
                            int64_t t362 = (t360 + t361);
                            int64_t t363 = *(int64_t *)tom_arr_at(t357, t362, 1207, 32);
                            tom_arr_release(t357);
                            int64_t t364 = v_s_449;
                            bool t365 = t363 == t364;
                            if (t365) {
                                /* 1208:33 */
                                int64_t t366 = v_bouclier_458;
                                int64_t t367 = INT64_C(1);
                                int64_t t368 = tom_add_i64(t366, t367, 1208, 44);
                                v_bouclier_458 = t368;
                            }
                        }
                        /* 1209:25 */
                        int64_t t369 = v_dc_460;
                        int64_t t370 = INT64_C(1);
                        int64_t t371 = (t369 + t370);
                        v_dc_460 = t371;
                    }
                    /* 1210:21 */
                    int64_t t372 = v_score_438;
                    int64_t t373 = v_s_449;
                    int64_t t374 = v_bouclier_458;
                    int64_t t375 = tom_mul_i64(t373, t374, 1210, 37);
                    int64_t t376 = INT64_C(6);
                    int64_t t377 = tom_mul_i64(t375, t376, 1210, 37);
                    int64_t t378 = tom_add_i64(t372, t377, 1210, 29);
                    v_score_438 = t378;
                } else {
                    /* 1213:21 */
                    int64_t t379 = INT64_C(7);
                    int64_t t380 = v_col_450;
                    int64_t t381 = INT64_C(3);
                    int64_t t382 = tom_sub_i64(t380, t381, 1213, 40);
                    int64_t t383 = tom_b_abs(t382, 1213, 36);
                    int64_t t384 = v_col_450;
                    int64_t t385 = INT64_C(4);
                    int64_t t386 = tom_sub_i64(t384, t385, 1213, 55);
                    int64_t t387 = tom_b_abs(t386, 1213, 51);
                    int64_t t388 = tom_add_i64(t383, t387, 1213, 35);
                    int64_t t389 = tom_sub_i64(t379, t388, 1213, 31);
                    int64_t v_dc2_463 = t389;
                    /* 1214:21 */
                    int64_t t390 = INT64_C(7);
                    int64_t t391 = v_rg_451;
                    int64_t t392 = INT64_C(3);
                    int64_t t393 = tom_sub_i64(t391, t392, 1214, 40);
                    int64_t t394 = tom_b_abs(t393, 1214, 36);
                    int64_t t395 = v_rg_451;
                    int64_t t396 = INT64_C(4);
                    int64_t t397 = tom_sub_i64(t395, t396, 1214, 54);
                    int64_t t398 = tom_b_abs(t397, 1214, 50);
                    int64_t t399 = tom_add_i64(t394, t398, 1214, 35);
                    int64_t t400 = tom_sub_i64(t390, t399, 1214, 31);
                    int64_t v_dr2_464 = t400;
                    /* 1215:21 */
                    int64_t t401 = v_score_438;
                    int64_t t402 = v_s_449;
                    int64_t t403 = v_dc2_463;
                    int64_t t404 = v_dr2_464;
                    int64_t t405 = tom_add_i64(t403, t404, 1215, 41);
                    int64_t t406 = tom_mul_i64(t402, t405, 1215, 37);
                    int64_t t407 = INT64_C(2);
                    int64_t t408 = tom_mul_i64(t406, t407, 1215, 37);
                    int64_t t409 = tom_add_i64(t401, t408, 1215, 29);
                    v_score_438 = t409;
                }
            }
        }
        /* 1216:9 */
        int64_t t410 = v_c_442;
        int64_t t411 = INT64_C(1);
        int64_t t412 = (t410 + t411);
        v_c_442 = t412;
    }
    /* 1220:5 */
    tom_arr t413 = v_fous_439;
    tom_arr_retain(t413);
    int64_t t414 = INT64_C(0);
    int64_t t415 = *(int64_t *)tom_arr_at(t413, t414, 1220, 8);
    tom_arr_release(t413);
    int64_t t416 = INT64_C(2);
    bool t417 = t415 >= t416;
    if (t417) {
        /* 1221:9 */
        int64_t t418 = v_score_438;
        int64_t t419 = INT64_C(25);
        int64_t t420 = tom_add_i64(t418, t419, 1221, 17);
        v_score_438 = t420;
    }
    /* 1222:5 */
    tom_arr t421 = v_fous_439;
    tom_arr_retain(t421);
    int64_t t422 = INT64_C(1);
    int64_t t423 = *(int64_t *)tom_arr_at(t421, t422, 1222, 8);
    tom_arr_release(t421);
    int64_t t424 = INT64_C(2);
    bool t425 = t423 >= t424;
    if (t425) {
        /* 1223:9 */
        int64_t t426 = v_score_438;
        int64_t t427 = INT64_C(25);
        int64_t t428 = tom_sub_i64(t426, t427, 1223, 17);
        v_score_438 = t428;
    }
    /* 1228:5 */
    int64_t t429 = v_ph_437;
    int64_t t430 = INT64_C(14);
    bool t431 = t429 > t430;
    if (t431) {
        /* 1229:9 */
        tom_arr t432 = v_b_436;
        tom_arr_retain(t432);
        int64_t t433 = INT64_C(1);
        int64_t t434 = *(int64_t *)tom_arr_at(t432, t433, 1229, 12);
        tom_arr_release(t432);
        int64_t t435 = INT64_C(2);
        bool t436 = t434 == t435;
        if (t436) {
            /* 1230:13 */
            int64_t t437 = v_score_438;
            int64_t t438 = INT64_C(10);
            int64_t t439 = tom_sub_i64(t437, t438, 1230, 21);
            v_score_438 = t439;
        }
        /* 1231:9 */
        tom_arr t440 = v_b_436;
        tom_arr_retain(t440);
        int64_t t441 = INT64_C(6);
        int64_t t442 = *(int64_t *)tom_arr_at(t440, t441, 1231, 12);
        tom_arr_release(t440);
        int64_t t443 = INT64_C(2);
        bool t444 = t442 == t443;
        if (t444) {
            /* 1232:13 */
            int64_t t445 = v_score_438;
            int64_t t446 = INT64_C(10);
            int64_t t447 = tom_sub_i64(t445, t446, 1232, 21);
            v_score_438 = t447;
        }
        /* 1233:9 */
        tom_arr t448 = v_b_436;
        tom_arr_retain(t448);
        int64_t t449 = INT64_C(2);
        int64_t t450 = *(int64_t *)tom_arr_at(t448, t449, 1233, 12);
        tom_arr_release(t448);
        int64_t t451 = INT64_C(3);
        bool t452 = t450 == t451;
        if (t452) {
            /* 1234:13 */
            int64_t t453 = v_score_438;
            int64_t t454 = INT64_C(10);
            int64_t t455 = tom_sub_i64(t453, t454, 1234, 21);
            v_score_438 = t455;
        }
        /* 1235:9 */
        tom_arr t456 = v_b_436;
        tom_arr_retain(t456);
        int64_t t457 = INT64_C(5);
        int64_t t458 = *(int64_t *)tom_arr_at(t456, t457, 1235, 12);
        tom_arr_release(t456);
        int64_t t459 = INT64_C(3);
        bool t460 = t458 == t459;
        if (t460) {
            /* 1236:13 */
            int64_t t461 = v_score_438;
            int64_t t462 = INT64_C(10);
            int64_t t463 = tom_sub_i64(t461, t462, 1236, 21);
            v_score_438 = t463;
        }
        /* 1237:9 */
        tom_arr t464 = v_b_436;
        tom_arr_retain(t464);
        int64_t t465 = INT64_C(57);
        int64_t t466 = *(int64_t *)tom_arr_at(t464, t465, 1237, 12);
        tom_arr_release(t464);
        int64_t t467 = INT64_C(0);
        int64_t t468 = INT64_C(2);
        int64_t t469 = (t467 - t468);
        bool t470 = t466 == t469;
        if (t470) {
            /* 1238:13 */
            int64_t t471 = v_score_438;
            int64_t t472 = INT64_C(10);
            int64_t t473 = tom_add_i64(t471, t472, 1238, 21);
            v_score_438 = t473;
        }
        /* 1239:9 */
        tom_arr t474 = v_b_436;
        tom_arr_retain(t474);
        int64_t t475 = INT64_C(62);
        int64_t t476 = *(int64_t *)tom_arr_at(t474, t475, 1239, 12);
        tom_arr_release(t474);
        int64_t t477 = INT64_C(0);
        int64_t t478 = INT64_C(2);
        int64_t t479 = (t477 - t478);
        bool t480 = t476 == t479;
        if (t480) {
            /* 1240:13 */
            int64_t t481 = v_score_438;
            int64_t t482 = INT64_C(10);
            int64_t t483 = tom_add_i64(t481, t482, 1240, 21);
            v_score_438 = t483;
        }
        /* 1241:9 */
        tom_arr t484 = v_b_436;
        tom_arr_retain(t484);
        int64_t t485 = INT64_C(58);
        int64_t t486 = *(int64_t *)tom_arr_at(t484, t485, 1241, 12);
        tom_arr_release(t484);
        int64_t t487 = INT64_C(0);
        int64_t t488 = INT64_C(3);
        int64_t t489 = (t487 - t488);
        bool t490 = t486 == t489;
        if (t490) {
            /* 1242:13 */
            int64_t t491 = v_score_438;
            int64_t t492 = INT64_C(10);
            int64_t t493 = tom_add_i64(t491, t492, 1242, 21);
            v_score_438 = t493;
        }
        /* 1243:9 */
        tom_arr t494 = v_b_436;
        tom_arr_retain(t494);
        int64_t t495 = INT64_C(61);
        int64_t t496 = *(int64_t *)tom_arr_at(t494, t495, 1243, 12);
        tom_arr_release(t494);
        int64_t t497 = INT64_C(0);
        int64_t t498 = INT64_C(3);
        int64_t t499 = (t497 - t498);
        bool t500 = t496 == t499;
        if (t500) {
            /* 1244:13 */
            int64_t t501 = v_score_438;
            int64_t t502 = INT64_C(10);
            int64_t t503 = tom_add_i64(t501, t502, 1244, 21);
            v_score_438 = t503;
        }
    }
    /* 1249:5 */
    int64_t t504 = v_ph_437;
    int64_t t505 = INT64_C(0);
    bool t506 = t504 == t505;
    if (t506) {
        /* 1250:9 */
        int64_t t507 = v_score_438;
        tom_user__candide__position t508 = v_pos_435;
        tom_retain_user__candide__position(&(t508));
        int64_t t509 = tom_u1_tom_f_bonus_finale_pions(t508);
        int64_t t510 = tom_add_i64(t507, t509, 1250, 17);
        v_score_438 = t510;
    }
    /* 1251:5 */
    int64_t t511 = v_score_438;
    tom_arr_release(v_pions_colonne_440);
    tom_arr_release(v_fous_439);
    tom_arr_release(v_b_436);
    tom_release_user__candide__position(&(v_pos_435));
    return t511;
    tom_arr_release(v_pions_colonne_440);
    tom_arr_release(v_fous_439);
    tom_arr_release(v_b_436);
    tom_release_user__candide__position(&(v_pos_435));
    tom_rt_unreachable(1080, 1);
}

/* def bonus_finale_pions — candide.tom:1253 */
static int64_t tom_u1_tom_f_bonus_finale_pions(tom_user__candide__position v_pos_465) {
    /* 1254:5 */
    tom_arr t0 = v_pos_465.plateau;
    tom_arr_retain(t0);
    tom_arr v_b_466 = t0;
    /* 1255:5 */
    tom_arr t1 = v_b_466;
    tom_arr_retain(t1);
    int64_t t2 = INT64_C(0);
    int64_t t3 = tom_u1_tom_f_trouver_roi(t1, t2);
    int64_t v_roi_b_467 = t3;
    /* 1256:5 */
    tom_arr t4 = v_b_466;
    tom_arr_retain(t4);
    int64_t t5 = INT64_C(1);
    int64_t t6 = tom_u1_tom_f_trouver_roi(t4, t5);
    int64_t v_roi_n_468 = t6;
    /* 1257:5 */
    int64_t t7 = INT64_C(0);
    int64_t v_bonus_469 = t7;
    /* 1258:5 */
    int64_t t8 = v_roi_b_467;
    int64_t t9 = INT64_C(0);
    bool t10 = t8 < t9;
    bool t11 = t10;
    if (!t11) {
        int64_t t12 = v_roi_n_468;
        int64_t t13 = INT64_C(0);
        bool t14 = t12 < t13;
        t11 = t14;
    }
    if (t11) {
        /* 1259:9 */
        int64_t t15 = INT64_C(0);
        tom_arr_release(v_b_466);
        tom_release_user__candide__position(&(v_pos_465));
        return t15;
    }
    /* 1262:5 */
    int64_t t16 = v_roi_b_467;
    int64_t t17 = tom_u1_tom_f_colonne_de(t16);
    int64_t t18 = v_roi_n_468;
    int64_t t19 = tom_u1_tom_f_colonne_de(t18);
    int64_t t20 = tom_sub_i64(t17, t19, 1262, 18);
    int64_t t21 = tom_b_abs(t20, 1262, 14);
    int64_t v_dc_470 = t21;
    /* 1263:5 */
    int64_t t22 = v_roi_b_467;
    int64_t t23 = tom_u1_tom_f_rang_de(t22);
    int64_t t24 = v_roi_n_468;
    int64_t t25 = tom_u1_tom_f_rang_de(t24);
    int64_t t26 = tom_sub_i64(t23, t25, 1263, 18);
    int64_t t27 = tom_b_abs(t26, 1263, 14);
    int64_t v_dr_471 = t27;
    /* 1264:5 */
    int64_t t28 = v_dc_470;
    int64_t t29 = INT64_C(0);
    bool t30 = t28 == t29;
    bool t31 = t30;
    if (t31) {
        int64_t t32 = v_dr_471;
        int64_t t33 = INT64_C(2);
        bool t34 = t32 == t33;
        t31 = t34;
    }
    bool t35 = t31;
    if (!t35) {
        int64_t t36 = v_dr_471;
        int64_t t37 = INT64_C(0);
        bool t38 = t36 == t37;
        bool t39 = t38;
        if (t39) {
            int64_t t40 = v_dc_470;
            int64_t t41 = INT64_C(2);
            bool t42 = t40 == t41;
            t39 = t42;
        }
        t35 = t39;
    }
    if (t35) {
        /* 1265:9 */
        int64_t t43 = v_pos_465.camp;
        int64_t t44 = INT64_C(0);
        bool t45 = t43 == t44;
        if (t45) {
            /* 1266:13 */
            int64_t t46 = v_bonus_469;
            int64_t t47 = INT64_C(22);
            int64_t t48 = (t46 - t47);
            v_bonus_469 = t48;
        } else {
            /* 1268:13 */
            int64_t t49 = v_bonus_469;
            int64_t t50 = INT64_C(22);
            int64_t t51 = (t49 + t50);
            v_bonus_469 = t51;
        }
    }
    /* 1274:5 */
    int64_t t52 = INT64_C(0);
    int64_t v_c_472 = t52;
    /* 1275:5 */
    for (;;) {
        int64_t t53 = v_c_472;
        int64_t t54 = INT64_C(64);
        bool t55 = t53 < t54;
        if (!t55) break;
        /* 1276:9 */
        tom_arr t56 = v_b_466;
        tom_arr_retain(t56);
        int64_t t57 = v_c_472;
        int64_t t58 = *(int64_t *)tom_arr_at(t56, t57, 1276, 17);
        tom_arr_release(t56);
        int64_t v_p_473 = t58;
        /* 1277:9 */
        int64_t t59 = v_p_473;
        int64_t t60 = tom_u1_tom_f_type_piece(t59);
        int64_t t61 = INT64_C(1);
        bool t62 = t60 == t61;
        bool t63 = t62;
        if (t63) {
            int64_t t64 = v_p_473;
            int64_t t65 = INT64_C(0);
            bool t66 = t64 != t65;
            t63 = t66;
        }
        if (t63) {
            /* 1278:13 */
            int64_t t67 = v_p_473;
            int64_t t68 = tom_u1_tom_f_couleur_piece(t67);
            int64_t v_coul_474 = t68;
            /* 1279:13 */
            int64_t t69 = v_roi_b_467;
            int64_t v_roi_475 = t69;
            /* 1280:13 */
            int64_t t70 = v_roi_n_468;
            int64_t v_roi_adv_476 = t70;
            /* 1281:13 */
            int64_t t71 = v_coul_474;
            int64_t t72 = INT64_C(1);
            bool t73 = t71 == t72;
            if (t73) {
                /* 1282:17 */
                int64_t t74 = v_roi_n_468;
                v_roi_475 = t74;
                /* 1283:17 */
                int64_t t75 = v_roi_b_467;
                v_roi_adv_476 = t75;
            }
            /* 1284:13 */
            int64_t t76 = v_c_472;
            int64_t t77 = tom_u1_tom_f_rang_de(t76);
            int64_t t78 = INT64_C(2);
            int64_t t79 = v_coul_474;
            int64_t t80 = tom_u1_tom_f_signe(t79);
            int64_t t81 = tom_mul_i64(t78, t80, 1284, 43);
            int64_t t82 = tom_add_i64(t77, t81, 1284, 30);
            int64_t v_rang_cible_477 = t82;
            /* 1285:13 */
            int64_t t83 = v_rang_cible_477;
            int64_t t84 = INT64_C(0);
            bool t85 = t83 >= t84;
            bool t86 = t85;
            if (t86) {
                int64_t t87 = v_rang_cible_477;
                int64_t t88 = INT64_C(8);
                bool t89 = t87 < t88;
                t86 = t89;
            }
            if (t86) {
                /* 1286:17 */
                int64_t t90 = INT64_C(99);
                int64_t v_d_ami_478 = t90;
                /* 1287:17 */
                int64_t t91 = INT64_C(99);
                int64_t v_d_adv_479 = t91;
                /* 1288:17 */
                int64_t t92 = -INT64_C(1);
                int64_t v_dc_480 = t92;
                /* 1289:17 */
                for (;;) {
                    int64_t t93 = v_dc_480;
                    int64_t t94 = INT64_C(1);
                    bool t95 = t93 <= t94;
                    if (!t95) break;
                    /* 1290:21 */
                    int64_t t96 = v_c_472;
                    int64_t t97 = tom_u1_tom_f_colonne_de(t96);
                    int64_t t98 = v_dc_480;
                    int64_t t99 = tom_add_i64(t97, t98, 1290, 30);
                    int64_t v_cc_481 = t99;
                    /* 1291:21 */
                    int64_t t100 = v_cc_481;
                    int64_t t101 = INT64_C(0);
                    bool t102 = t100 >= t101;
                    bool t103 = t102;
                    if (t103) {
                        int64_t t104 = v_cc_481;
                        int64_t t105 = INT64_C(8);
                        bool t106 = t104 < t105;
                        t103 = t106;
                    }
                    if (t103) {
                        /* 1292:25 */
                        int64_t t107 = v_rang_cible_477;
                        int64_t t108 = INT64_C(8);
                        int64_t t109 = (t107 * t108);
                        int64_t t110 = v_cc_481;
                        int64_t t111 = (t109 + t110);
                        int64_t v_case_cle_482 = t111;
                        /* 1293:25 */
                        int64_t t112 = v_case_cle_482;
                        int64_t t113 = tom_u1_tom_f_colonne_de(t112);
                        int64_t t114 = v_roi_475;
                        int64_t t115 = tom_u1_tom_f_colonne_de(t114);
                        int64_t t116 = tom_sub_i64(t113, t115, 1293, 38);
                        int64_t t117 = tom_b_abs(t116, 1293, 34);
                        int64_t t118 = v_case_cle_482;
                        int64_t t119 = tom_u1_tom_f_rang_de(t118);
                        int64_t t120 = v_roi_475;
                        int64_t t121 = tom_u1_tom_f_rang_de(t120);
                        int64_t t122 = tom_sub_i64(t119, t121, 1293, 84);
                        int64_t t123 = tom_b_abs(t122, 1293, 80);
                        int64_t t124 = tom_add_i64(t117, t123, 1293, 34);
                        int64_t v_da_483 = t124;
                        /* 1294:25 */
                        int64_t t125 = v_da_483;
                        int64_t t126 = v_d_ami_478;
                        bool t127 = t125 < t126;
                        if (t127) {
                            /* 1295:29 */
                            int64_t t128 = v_da_483;
                            v_d_ami_478 = t128;
                        }
                        /* 1296:25 */
                        int64_t t129 = v_case_cle_482;
                        int64_t t130 = tom_u1_tom_f_colonne_de(t129);
                        int64_t t131 = v_roi_adv_476;
                        int64_t t132 = tom_u1_tom_f_colonne_de(t131);
                        int64_t t133 = tom_sub_i64(t130, t132, 1296, 38);
                        int64_t t134 = tom_b_abs(t133, 1296, 34);
                        int64_t t135 = v_case_cle_482;
                        int64_t t136 = tom_u1_tom_f_rang_de(t135);
                        int64_t t137 = v_roi_adv_476;
                        int64_t t138 = tom_u1_tom_f_rang_de(t137);
                        int64_t t139 = tom_sub_i64(t136, t138, 1296, 88);
                        int64_t t140 = tom_b_abs(t139, 1296, 84);
                        int64_t t141 = tom_add_i64(t134, t140, 1296, 34);
                        int64_t v_dd_484 = t141;
                        /* 1297:25 */
                        int64_t t142 = v_dd_484;
                        int64_t t143 = v_d_adv_479;
                        bool t144 = t142 < t143;
                        if (t144) {
                            /* 1298:29 */
                            int64_t t145 = v_dd_484;
                            v_d_adv_479 = t145;
                        }
                    }
                    /* 1299:21 */
                    int64_t t146 = v_dc_480;
                    int64_t t147 = INT64_C(1);
                    int64_t t148 = (t146 + t147);
                    v_dc_480 = t148;
                }
                /* 1300:17 */
                int64_t t149 = v_coul_474;
                int64_t t150 = INT64_C(0);
                bool t151 = t149 == t150;
                if (t151) {
                    /* 1301:21 */
                    int64_t t152 = v_bonus_469;
                    int64_t t153 = INT64_C(12);
                    int64_t t154 = v_d_ami_478;
                    int64_t t155 = tom_sub_i64(t153, t154, 1301, 37);
                    int64_t t156 = INT64_C(11);
                    int64_t t157 = tom_mul_i64(t155, t156, 1301, 37);
                    int64_t t158 = tom_add_i64(t152, t157, 1301, 29);
                    int64_t t159 = INT64_C(12);
                    int64_t t160 = v_d_adv_479;
                    int64_t t161 = tom_sub_i64(t159, t160, 1301, 57);
                    int64_t t162 = INT64_C(4);
                    int64_t t163 = tom_mul_i64(t161, t162, 1301, 57);
                    int64_t t164 = tom_sub_i64(t158, t163, 1301, 29);
                    v_bonus_469 = t164;
                } else {
                    /* 1303:21 */
                    int64_t t165 = v_bonus_469;
                    int64_t t166 = INT64_C(12);
                    int64_t t167 = v_d_ami_478;
                    int64_t t168 = tom_sub_i64(t166, t167, 1303, 37);
                    int64_t t169 = INT64_C(11);
                    int64_t t170 = tom_mul_i64(t168, t169, 1303, 37);
                    int64_t t171 = tom_sub_i64(t165, t170, 1303, 29);
                    int64_t t172 = INT64_C(12);
                    int64_t t173 = v_d_adv_479;
                    int64_t t174 = tom_sub_i64(t172, t173, 1303, 57);
                    int64_t t175 = INT64_C(4);
                    int64_t t176 = tom_mul_i64(t174, t175, 1303, 57);
                    int64_t t177 = tom_add_i64(t171, t176, 1303, 29);
                    v_bonus_469 = t177;
                }
            }
            /* 1305:13 */
            tom_user__candide__position t178 = v_pos_465;
            tom_retain_user__candide__position(&(t178));
            int64_t t179 = v_c_472;
            int64_t t180 = v_coul_474;
            bool t181 = tom_u1_tom_f_pion_passe(t178, t179, t180);
            if (t181) {
                /* 1306:17 */
                int64_t t182 = v_c_472;
                int64_t t183 = tom_u1_tom_f_colonne_de(t182);
                int64_t t184 = v_roi_475;
                int64_t t185 = tom_u1_tom_f_colonne_de(t184);
                int64_t t186 = tom_sub_i64(t183, t185, 1306, 34);
                int64_t t187 = tom_b_abs(t186, 1306, 30);
                int64_t t188 = v_c_472;
                int64_t t189 = tom_u1_tom_f_rang_de(t188);
                int64_t t190 = v_roi_475;
                int64_t t191 = tom_u1_tom_f_rang_de(t190);
                int64_t t192 = tom_sub_i64(t189, t191, 1306, 73);
                int64_t t193 = tom_b_abs(t192, 1306, 69);
                int64_t t194 = tom_add_i64(t187, t193, 1306, 30);
                int64_t v_d_pion_485 = t194;
                /* 1307:17 */
                int64_t t195 = v_coul_474;
                int64_t t196 = INT64_C(0);
                bool t197 = t195 == t196;
                if (t197) {
                    /* 1308:21 */
                    int64_t t198 = v_bonus_469;
                    int64_t t199 = INT64_C(8);
                    int64_t t200 = v_d_pion_485;
                    int64_t t201 = (t199 - t200);
                    int64_t t202 = INT64_C(3);
                    int64_t t203 = tom_mul_i64(t201, t202, 1308, 37);
                    int64_t t204 = tom_add_i64(t198, t203, 1308, 29);
                    v_bonus_469 = t204;
                } else {
                    /* 1310:21 */
                    int64_t t205 = v_bonus_469;
                    int64_t t206 = INT64_C(8);
                    int64_t t207 = v_d_pion_485;
                    int64_t t208 = (t206 - t207);
                    int64_t t209 = INT64_C(3);
                    int64_t t210 = tom_mul_i64(t208, t209, 1310, 37);
                    int64_t t211 = tom_sub_i64(t205, t210, 1310, 29);
                    v_bonus_469 = t211;
                }
            }
        }
        /* 1311:9 */
        int64_t t212 = v_c_472;
        int64_t t213 = INT64_C(1);
        int64_t t214 = (t212 + t213);
        v_c_472 = t214;
    }
    /* 1312:5 */
    int64_t t215 = v_bonus_469;
    tom_arr_release(v_b_466);
    tom_release_user__candide__position(&(v_pos_465));
    return t215;
    tom_arr_release(v_b_466);
    tom_release_user__candide__position(&(v_pos_465));
    tom_rt_unreachable(1253, 1);
}

/* def construire_zobrist — candide.tom:1331 */
static tom_arr tom_u1_tom_f_construire_zobrist(void) {
    /* 1335:5 */
    tom_arr t0 = tom_arr_new(INT64_C(0), sizeof(uint64_t), NULL, NULL);
    tom_arr v_t_486 = t0;
    /* 1336:5 */
    int64_t t1 = INT64_C(987654321);
    int64_t v_etat_487 = t1;
    /* 1337:5 */
    int64_t t2 = INT64_C(0);
    int64_t v_i_488 = t2;
    /* 1338:5 */
    for (;;) {
        int64_t t3 = v_i_488;
        int64_t t4 = INT64_C(781);
        bool t5 = t3 < t4;
        if (!t5) break;
        /* 1339:9 */
        int64_t t6 = v_etat_487;
        int64_t t7 = INT64_C(1103515245);
        int64_t t8 = tom_mul_i64(t6, t7, 1339, 17);
        int64_t t9 = INT64_C(12345);
        int64_t t10 = tom_add_i64(t8, t9, 1339, 16);
        int64_t t11 = INT64_C(2147483648);
        int64_t t12 = (t10 % t11);
        v_etat_487 = t12;
        /* 1340:9 */
        int64_t t13 = v_etat_487;
        int64_t v_haut_489 = t13;
        /* 1341:9 */
        int64_t t14 = v_etat_487;
        int64_t t15 = INT64_C(1103515245);
        int64_t t16 = (t14 * t15);
        int64_t t17 = INT64_C(12345);
        int64_t t18 = (t16 + t17);
        int64_t t19 = INT64_C(2147483648);
        int64_t t20 = (t18 % t19);
        v_etat_487 = t20;
        /* 1342:9 */
        int64_t t21 = v_etat_487;
        int64_t v_bas_490 = t21;
        /* 1343:9 */
        int64_t t22 = v_haut_489;
        uint64_t t23 = tom_b_int_to_uint(t22, 1343, 17);
        int64_t t24 = INT64_C(4294967296);
        uint64_t t25 = tom_b_int_to_uint(t24, 1343, 37);
        uint64_t t26 = tom_mul_u64(t23, t25, 1343, 17);
        int64_t t27 = v_bas_490;
        uint64_t t28 = tom_b_int_to_uint(t27, 1343, 63);
        uint64_t t29 = tom_add_u64(t26, t28, 1343, 17);
        uint64_t v_v_491 = t29;
        /* 1344:9 */
        uint64_t t30 = v_v_491;
        v_t_486 = tom_arr_push_owned(v_t_486, &t30);
        /* 1345:9 */
        int64_t t31 = v_i_488;
        int64_t t32 = INT64_C(1);
        int64_t t33 = (t31 + t32);
        v_i_488 = t33;
    }
    /* 1346:5 */
    tom_arr t34 = v_t_486;
    tom_arr_retain(t34);
    tom_arr_release(v_t_486);
    return t34;
    tom_arr_release(v_t_486);
    tom_rt_unreachable(1331, 1);
}

/* def cle_position — candide.tom:1348 */
static uint64_t tom_u1_tom_f_cle_position(tom_user__candide__position v_pos_492, tom_arr v_table_493) {
    /* 1350:5 */
    int64_t t0 = INT64_C(0);
    uint64_t t1 = tom_b_int_to_uint(t0, 1350, 17);
    uint64_t v_h_494 = t1;
    /* 1351:5 */
    tom_arr t2 = v_pos_492.plateau;
    tom_arr_retain(t2);
    tom_arr v_b_495 = t2;
    /* 1352:5 */
    int64_t t3 = INT64_C(0);
    int64_t v_c_496 = t3;
    /* 1353:5 */
    for (;;) {
        int64_t t4 = v_c_496;
        int64_t t5 = INT64_C(64);
        bool t6 = t4 < t5;
        if (!t6) break;
        /* 1354:9 */
        tom_arr t7 = v_b_495;
        tom_arr_retain(t7);
        int64_t t8 = v_c_496;
        int64_t t9 = *(int64_t *)tom_arr_at(t7, t8, 1354, 17);
        tom_arr_release(t7);
        int64_t v_p_497 = t9;
        /* 1355:9 */
        int64_t t10 = v_p_497;
        int64_t t11 = INT64_C(0);
        bool t12 = t10 != t11;
        if (t12) {
            /* 1356:13 */
            int64_t t13 = INT64_C(64);
            int64_t t14 = v_p_497;
            int64_t t15 = tom_u1_tom_f_type_piece(t14);
            int64_t t16 = INT64_C(1);
            int64_t t17 = tom_sub_i64(t15, t16, 1356, 29);
            int64_t t18 = INT64_C(2);
            int64_t t19 = tom_mul_i64(t17, t18, 1356, 29);
            int64_t t20 = INT64_C(1);
            int64_t t21 = v_p_497;
            int64_t t22 = tom_u1_tom_f_couleur_piece(t21);
            int64_t t23 = tom_sub_i64(t20, t22, 1356, 55);
            int64_t t24 = tom_add_i64(t19, t23, 1356, 28);
            int64_t t25 = tom_mul_i64(t13, t24, 1356, 23);
            int64_t t26 = v_c_496;
            int64_t t27 = tom_add_i64(t25, t26, 1356, 23);
            int64_t v_idx_498 = t27;
            /* 1357:13 */
            uint64_t t28 = v_h_494;
            tom_arr t29 = v_table_493;
            tom_arr_retain(t29);
            int64_t t30 = v_idx_498;
            uint64_t t31 = *(uint64_t *)tom_arr_at(t29, t30, 1357, 28);
            tom_arr_release(t29);
            uint64_t t32 = tom_b_bit_xor(t28, t31);
            v_h_494 = t32;
        }
        /* 1358:9 */
        int64_t t33 = v_c_496;
        int64_t t34 = INT64_C(1);
        int64_t t35 = (t33 + t34);
        v_c_496 = t35;
    }
    /* 1359:5 */
    int64_t t36 = v_pos_492.roques;
    int64_t t37 = INT64_C(2);
    int64_t t38 = (t36 % t37);
    int64_t t39 = INT64_C(1);
    bool t40 = t38 == t39;
    if (t40) {
        /* 1360:9 */
        uint64_t t41 = v_h_494;
        tom_arr t42 = v_table_493;
        tom_arr_retain(t42);
        int64_t t43 = INT64_C(768);
        uint64_t t44 = *(uint64_t *)tom_arr_at(t42, t43, 1360, 24);
        tom_arr_release(t42);
        uint64_t t45 = tom_b_bit_xor(t41, t44);
        v_h_494 = t45;
    }
    /* 1361:5 */
    int64_t t46 = v_pos_492.roques;
    int64_t t47 = INT64_C(2);
    int64_t t48 = (t46 / t47);
    int64_t t49 = INT64_C(2);
    int64_t t50 = (t48 % t49);
    int64_t t51 = INT64_C(1);
    bool t52 = t50 == t51;
    if (t52) {
        /* 1362:9 */
        uint64_t t53 = v_h_494;
        tom_arr t54 = v_table_493;
        tom_arr_retain(t54);
        int64_t t55 = INT64_C(769);
        uint64_t t56 = *(uint64_t *)tom_arr_at(t54, t55, 1362, 24);
        tom_arr_release(t54);
        uint64_t t57 = tom_b_bit_xor(t53, t56);
        v_h_494 = t57;
    }
    /* 1363:5 */
    int64_t t58 = v_pos_492.roques;
    int64_t t59 = INT64_C(4);
    int64_t t60 = (t58 / t59);
    int64_t t61 = INT64_C(2);
    int64_t t62 = (t60 % t61);
    int64_t t63 = INT64_C(1);
    bool t64 = t62 == t63;
    if (t64) {
        /* 1364:9 */
        uint64_t t65 = v_h_494;
        tom_arr t66 = v_table_493;
        tom_arr_retain(t66);
        int64_t t67 = INT64_C(770);
        uint64_t t68 = *(uint64_t *)tom_arr_at(t66, t67, 1364, 24);
        tom_arr_release(t66);
        uint64_t t69 = tom_b_bit_xor(t65, t68);
        v_h_494 = t69;
    }
    /* 1365:5 */
    int64_t t70 = v_pos_492.roques;
    int64_t t71 = INT64_C(8);
    int64_t t72 = (t70 / t71);
    int64_t t73 = INT64_C(2);
    int64_t t74 = (t72 % t73);
    int64_t t75 = INT64_C(1);
    bool t76 = t74 == t75;
    if (t76) {
        /* 1366:9 */
        uint64_t t77 = v_h_494;
        tom_arr t78 = v_table_493;
        tom_arr_retain(t78);
        int64_t t79 = INT64_C(771);
        uint64_t t80 = *(uint64_t *)tom_arr_at(t78, t79, 1366, 24);
        tom_arr_release(t78);
        uint64_t t81 = tom_b_bit_xor(t77, t80);
        v_h_494 = t81;
    }
    /* 1367:5 */
    int64_t t82 = v_pos_492.ep;
    int64_t t83 = INT64_C(0);
    bool t84 = t82 >= t83;
    if (t84) {
        /* 1368:9 */
        uint64_t t85 = v_h_494;
        tom_arr t86 = v_table_493;
        tom_arr_retain(t86);
        int64_t t87 = INT64_C(772);
        int64_t t88 = v_pos_492.ep;
        int64_t t89 = tom_u1_tom_f_colonne_de(t88);
        int64_t t90 = tom_add_i64(t87, t89, 1368, 30);
        uint64_t t91 = *(uint64_t *)tom_arr_at(t86, t90, 1368, 24);
        tom_arr_release(t86);
        uint64_t t92 = tom_b_bit_xor(t85, t91);
        v_h_494 = t92;
    }
    /* 1369:5 */
    int64_t t93 = v_pos_492.camp;
    int64_t t94 = INT64_C(0);
    bool t95 = t93 == t94;
    if (t95) {
        /* 1370:9 */
        uint64_t t96 = v_h_494;
        tom_arr t97 = v_table_493;
        tom_arr_retain(t97);
        int64_t t98 = INT64_C(780);
        uint64_t t99 = *(uint64_t *)tom_arr_at(t97, t98, 1370, 24);
        tom_arr_release(t97);
        uint64_t t100 = tom_b_bit_xor(t96, t99);
        v_h_494 = t100;
    }
    /* 1371:5 */
    uint64_t t101 = v_h_494;
    tom_arr_release(v_b_495);
    tom_arr_release(v_table_493);
    tom_release_user__candide__position(&(v_pos_492));
    return t101;
    tom_arr_release(v_b_495);
    tom_arr_release(v_table_493);
    tom_release_user__candide__position(&(v_pos_492));
    tom_rt_unreachable(1348, 1);
}

/* def dans_historique — candide.tom:1373 */
static bool tom_u1_tom_f_dans_historique(tom_user__candide__contexte v_ctx_499, tom_user__candide__position v_pos_500) {
    /* 1376:5 */
    tom_user__candide__position t0 = v_pos_500;
    tom_retain_user__candide__position(&(t0));
    tom_arr t1 = v_ctx_499.zobrist;
    tom_arr_retain(t1);
    uint64_t t2 = tom_u1_tom_f_cle_position(t0, t1);
    uint64_t v_cle_501 = t2;
    /* 1377:5 */
    int64_t t3 = INT64_C(0);
    int64_t v_i_502 = t3;
    /* 1378:5 */
    tom_arr t4 = v_ctx_499.historique;
    tom_arr_retain(t4);
    int64_t t5 = tom_arr_len(t4);
    tom_arr_release(t4);
    int64_t v_n_503 = t5;
    /* 1379:5 */
    for (;;) {
        int64_t t6 = v_i_502;
        int64_t t7 = v_n_503;
        bool t8 = t6 < t7;
        if (!t8) break;
        /* 1380:9 */
        tom_arr t9 = v_ctx_499.historique;
        tom_arr_retain(t9);
        int64_t t10 = v_i_502;
        uint64_t t11 = *(uint64_t *)tom_arr_at(t9, t10, 1380, 12);
        tom_arr_release(t9);
        uint64_t t12 = v_cle_501;
        bool t13 = t11 == t12;
        if (t13) {
            /* 1381:13 */
            bool t14 = true;
            tom_release_user__candide__position(&(v_pos_500));
            tom_release_user__candide__contexte(&(v_ctx_499));
            return t14;
        }
        /* 1382:9 */
        int64_t t15 = v_i_502;
        int64_t t16 = INT64_C(1);
        int64_t t17 = (t15 + t16);
        v_i_502 = t17;
    }
    /* 1383:5 */
    bool t18 = false;
    tom_release_user__candide__position(&(v_pos_500));
    tom_release_user__candide__contexte(&(v_ctx_499));
    return t18;
    tom_release_user__candide__position(&(v_pos_500));
    tom_release_user__candide__contexte(&(v_ctx_499));
    tom_rt_unreachable(1373, 1);
}

/* def score_coup_tri — candide.tom:1385 */
static int64_t tom_u1_tom_f_score_coup_tri(tom_user__candide__position v_pos_504, int64_t v_m_505) {
    /* 1390:5 */
    int64_t t0 = INT64_C(0);
    int64_t v_sc_506 = t0;
    /* 1391:5 */
    int64_t t1 = v_m_505;
    int64_t t2 = tom_u1_tom_f_coup_promo(t1);
    int64_t v_pr_507 = t2;
    /* 1392:5 */
    int64_t t3 = v_pr_507;
    int64_t t4 = INT64_C(0);
    bool t5 = t3 != t4;
    if (t5) {
        /* 1393:9 */
        int64_t t6 = v_sc_506;
        int64_t t7 = INT64_C(9000);
        int64_t t8 = (t6 + t7);
        int64_t t9 = v_pr_507;
        int64_t t10 = tom_u1_tom_f_valeur_piece(t9);
        int64_t t11 = tom_add_i64(t8, t10, 1393, 14);
        v_sc_506 = t11;
    }
    /* 1394:5 */
    tom_arr t12 = v_pos_504.plateau;
    tom_arr_retain(t12);
    int64_t t13 = v_m_505;
    int64_t t14 = tom_u1_tom_f_coup_arr(t13);
    int64_t t15 = *(int64_t *)tom_arr_at(t12, t14, 1394, 19);
    tom_arr_release(t12);
    int64_t v_victime_508 = t15;
    /* 1395:5 */
    int64_t t16 = v_victime_508;
    int64_t t17 = INT64_C(0);
    bool t18 = t16 != t17;
    if (t18) {
        /* 1396:9 */
        int64_t t19 = v_sc_506;
        int64_t t20 = INT64_C(10000);
        int64_t t21 = tom_add_i64(t19, t20, 1396, 14);
        int64_t t22 = v_victime_508;
        int64_t t23 = tom_u1_tom_f_type_piece(t22);
        int64_t t24 = tom_u1_tom_f_valeur_piece(t23);
        int64_t t25 = INT64_C(10);
        int64_t t26 = tom_mul_i64(t24, t25, 1396, 27);
        int64_t t27 = tom_add_i64(t21, t26, 1396, 14);
        tom_arr t28 = v_pos_504.plateau;
        tom_arr_retain(t28);
        int64_t t29 = v_m_505;
        int64_t t30 = tom_u1_tom_f_coup_dep(t29);
        int64_t t31 = *(int64_t *)tom_arr_at(t28, t30, 1396, 92);
        tom_arr_release(t28);
        int64_t t32 = tom_u1_tom_f_type_piece(t31);
        int64_t t33 = tom_u1_tom_f_valeur_piece(t32);
        int64_t t34 = tom_sub_i64(t27, t33, 1396, 14);
        v_sc_506 = t34;
    }
    /* 1397:5 */
    tom_arr t35 = v_pos_504.plateau;
    tom_arr_retain(t35);
    int64_t t36 = v_m_505;
    int64_t t37 = tom_u1_tom_f_coup_dep(t36);
    int64_t t38 = *(int64_t *)tom_arr_at(t35, t37, 1397, 19);
    tom_arr_release(t35);
    int64_t t39 = tom_u1_tom_f_type_piece(t38);
    int64_t t40 = INT64_C(1);
    bool t41 = t39 == t40;
    bool t42 = t41;
    if (t42) {
        int64_t t43 = v_m_505;
        int64_t t44 = tom_u1_tom_f_coup_arr(t43);
        int64_t t45 = v_pos_504.ep;
        bool t46 = t44 == t45;
        t42 = t46;
    }
    bool t47 = t42;
    if (t47) {
        int64_t t48 = v_pos_504.ep;
        int64_t t49 = INT64_C(0);
        bool t50 = t48 >= t49;
        t47 = t50;
    }
    if (t47) {
        /* 1398:9 */
        int64_t t51 = v_sc_506;
        int64_t t52 = INT64_C(10000);
        int64_t t53 = tom_add_i64(t51, t52, 1398, 14);
        int64_t t54 = INT64_C(100);
        int64_t t55 = INT64_C(10);
        int64_t t56 = (t54 * t55);
        int64_t t57 = tom_add_i64(t53, t56, 1398, 14);
        int64_t t58 = INT64_C(100);
        int64_t t59 = tom_sub_i64(t57, t58, 1398, 14);
        v_sc_506 = t59;
    }
    /* 1399:5 */
    int64_t t60 = v_sc_506;
    tom_release_user__candide__position(&(v_pos_504));
    return t60;
    tom_release_user__candide__position(&(v_pos_504));
    tom_rt_unreachable(1385, 1);
}

/* def trier_coups — candide.tom:1401 */
static tom_arr tom_u1_tom_f_trier_coups(tom_user__candide__position v_pos_509, tom_arr v_coups_510) {
    /* 1403:5 */
    tom_arr t0 = v_coups_510;
    tom_arr_retain(t0);
    tom_arr v_t_511 = t0;
    /* 1404:5 */
    tom_arr t1 = v_t_511;
    tom_arr_retain(t1);
    int64_t t2 = tom_arr_len(t1);
    tom_arr_release(t1);
    int64_t v_n_512 = t2;
    /* 1405:5 */
    int64_t t3 = INT64_C(1);
    int64_t v_i_513 = t3;
    /* 1406:5 */
    for (;;) {
        int64_t t4 = v_i_513;
        int64_t t5 = v_n_512;
        bool t6 = t4 < t5;
        if (!t6) break;
        /* 1407:9 */
        tom_arr t7 = v_t_511;
        tom_arr_retain(t7);
        int64_t t8 = v_i_513;
        int64_t t9 = *(int64_t *)tom_arr_at(t7, t8, 1407, 17);
        tom_arr_release(t7);
        int64_t v_m_514 = t9;
        /* 1408:9 */
        tom_user__candide__position t10 = v_pos_509;
        tom_retain_user__candide__position(&(t10));
        int64_t t11 = v_m_514;
        int64_t t12 = tom_u1_tom_f_score_coup_tri(t10, t11);
        int64_t v_sc_515 = t12;
        /* 1409:9 */
        int64_t t13 = v_i_513;
        int64_t t14 = INT64_C(1);
        int64_t t15 = (t13 - t14);
        int64_t v_j_516 = t15;
        /* 1410:9 */
        bool t16 = true;
        bool v_descendre_517 = t16;
        /* 1411:9 */
        for (;;) {
            bool t17 = v_descendre_517;
            if (!t17) break;
            /* 1412:13 */
            int64_t t18 = v_j_516;
            int64_t t19 = INT64_C(0);
            bool t20 = t18 < t19;
            if (t20) {
                /* 1413:17 */
                break;
            }
            /* 1414:13 */
            tom_user__candide__position t21 = v_pos_509;
            tom_retain_user__candide__position(&(t21));
            tom_arr t22 = v_t_511;
            tom_arr_retain(t22);
            int64_t t23 = v_j_516;
            int64_t t24 = *(int64_t *)tom_arr_at(t22, t23, 1414, 36);
            tom_arr_release(t22);
            int64_t t25 = tom_u1_tom_f_score_coup_tri(t21, t24);
            int64_t t26 = v_sc_515;
            bool t27 = t25 >= t26;
            if (t27) {
                /* 1415:17 */
                break;
            }
            /* 1416:13 */
            int64_t t28 = v_j_516;
            int64_t t29 = INT64_C(1);
            int64_t t30 = (t28 + t29);
            tom_arr_detach(&(v_t_511));
            int64_t *t31 = (int64_t *)tom_arr_at(v_t_511, t30, 1416, 13);
            tom_arr t32 = v_t_511;
            tom_arr_retain(t32);
            int64_t t33 = v_j_516;
            int64_t t34 = *(int64_t *)tom_arr_at(t32, t33, 1416, 24);
            tom_arr_release(t32);
            (*t31) = t34;
            /* 1417:13 */
            int64_t t35 = v_j_516;
            int64_t t36 = INT64_C(1);
            int64_t t37 = tom_sub_i64(t35, t36, 1417, 17);
            v_j_516 = t37;
        }
        /* 1418:9 */
        int64_t t38 = v_j_516;
        int64_t t39 = INT64_C(1);
        int64_t t40 = (t38 + t39);
        tom_arr_detach(&(v_t_511));
        int64_t *t41 = (int64_t *)tom_arr_at(v_t_511, t40, 1418, 9);
        int64_t t42 = v_m_514;
        (*t41) = t42;
        /* 1419:9 */
        int64_t t43 = v_i_513;
        int64_t t44 = INT64_C(1);
        int64_t t45 = (t43 + t44);
        v_i_513 = t45;
    }
    /* 1420:5 */
    tom_arr t46 = v_t_511;
    tom_arr_retain(t46);
    tom_arr_release(v_t_511);
    tom_arr_release(v_coups_510);
    tom_release_user__candide__position(&(v_pos_509));
    return t46;
    tom_arr_release(v_t_511);
    tom_arr_release(v_coups_510);
    tom_release_user__candide__position(&(v_pos_509));
    tom_rt_unreachable(1401, 1);
}

/* def evaluer_trait — candide.tom:1422 */
static int64_t tom_u1_tom_f_evaluer_trait(tom_user__candide__position v_pos_518) {
    /* 1423:5 */
    tom_user__candide__position t0 = v_pos_518;
    tom_retain_user__candide__position(&(t0));
    int64_t t1 = tom_u1_tom_f_evaluer(t0);
    int64_t v_e_519 = t1;
    /* 1424:5 */
    int64_t t2 = v_pos_518.camp;
    int64_t t3 = INT64_C(0);
    bool t4 = t2 == t3;
    if (t4) {
        /* 1425:9 */
        int64_t t5 = v_e_519;
        tom_release_user__candide__position(&(v_pos_518));
        return t5;
    }
    /* 1426:5 */
    int64_t t6 = INT64_C(0);
    int64_t t7 = v_e_519;
    int64_t t8 = tom_sub_i64(t6, t7, 1426, 12);
    tom_release_user__candide__position(&(v_pos_518));
    return t8;
    tom_release_user__candide__position(&(v_pos_518));
    tom_rt_unreachable(1422, 1);
}

/* def quiescence — candide.tom:1428 */
static tom_user__candide__resultat tom_u1_tom_f_quiescence(tom_user__candide__contexte v_ctx_520, tom_user__candide__position v_pos_521, int64_t v_alpha0_522, int64_t v_beta_523, int64_t v_ply_524) {
    /* 1431:5 */
    int64_t t0 = v_alpha0_522;
    int64_t v_alpha_525 = t0;
    /* 1432:5 */
    tom_user__candide__position t1 = v_pos_521;
    tom_retain_user__candide__position(&(t1));
    int64_t t2 = tom_u1_tom_f_evaluer_trait(t1);
    int64_t v_stand_526 = t2;
    /* 1433:5 */
    int64_t t3 = v_stand_526;
    int64_t t4 = v_beta_523;
    bool t5 = t3 >= t4;
    if (t5) {
        /* 1434:9 */
        int64_t t6 = v_stand_526;
        int64_t t7 = INT64_C(1);
        tom_arr t8 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
        tom_user__candide__resultat t9 = (tom_user__candide__resultat){ .score = t6, .noeuds = t7, .pv = t8 };
        tom_retain_user__candide__resultat(&(t9));
        tom_arr_release(t8);
        tom_release_user__candide__position(&(v_pos_521));
        tom_release_user__candide__contexte(&(v_ctx_520));
        return t9;
    }
    /* 1435:5 */
    int64_t t10 = v_stand_526;
    int64_t t11 = v_alpha_525;
    bool t12 = t10 > t11;
    if (t12) {
        /* 1436:9 */
        int64_t t13 = v_stand_526;
        v_alpha_525 = t13;
    }
    /* 1437:5 */
    tom_user__candide__position t14 = v_pos_521;
    tom_retain_user__candide__position(&(t14));
    tom_arr t15 = tom_u1_tom_f_generer_legaux(t14);
    tom_arr v_tous_527 = t15;
    /* 1438:5 */
    tom_arr t16 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
    tom_arr v_captures_528 = t16;
    /* 1439:5 */
    int64_t t17 = INT64_C(0);
    int64_t v_i_529 = t17;
    /* 1440:5 */
    tom_arr t18 = v_tous_527;
    tom_arr_retain(t18);
    int64_t t19 = tom_arr_len(t18);
    tom_arr_release(t18);
    int64_t v_n_530 = t19;
    /* 1441:5 */
    for (;;) {
        int64_t t20 = v_i_529;
        int64_t t21 = v_n_530;
        bool t22 = t20 < t21;
        if (!t22) break;
        /* 1442:9 */
        tom_user__candide__position t23 = v_pos_521;
        tom_retain_user__candide__position(&(t23));
        tom_arr t24 = v_tous_527;
        tom_arr_retain(t24);
        int64_t t25 = v_i_529;
        int64_t t26 = *(int64_t *)tom_arr_at(t24, t25, 1442, 29);
        tom_arr_release(t24);
        bool t27 = tom_u1_tom_f_est_capture(t23, t26);
        bool t28 = t27;
        if (!t28) {
            tom_arr t29 = v_tous_527;
            tom_arr_retain(t29);
            int64_t t30 = v_i_529;
            int64_t t31 = *(int64_t *)tom_arr_at(t29, t30, 1442, 52);
            tom_arr_release(t29);
            int64_t t32 = tom_u1_tom_f_coup_promo(t31);
            int64_t t33 = INT64_C(0);
            bool t34 = t32 != t33;
            t28 = t34;
        }
        if (t28) {
            /* 1443:13 */
            tom_arr t35 = v_tous_527;
            tom_arr_retain(t35);
            int64_t t36 = v_i_529;
            int64_t t37 = *(int64_t *)tom_arr_at(t35, t36, 1443, 50);
            tom_arr_release(t35);
            v_captures_528 = tom_arr_push_owned(v_captures_528, &t37);
        }
        /* 1444:9 */
        int64_t t38 = v_i_529;
        int64_t t39 = INT64_C(1);
        int64_t t40 = (t38 + t39);
        v_i_529 = t40;
    }
    /* 1445:5 */
    tom_user__candide__position t41 = v_pos_521;
    tom_retain_user__candide__position(&(t41));
    tom_arr t42 = v_captures_528;
    tom_arr_retain(t42);
    tom_arr t43 = tom_u1_tom_f_trier_coups(t41, t42);
    tom_arr_release(v_captures_528);
    v_captures_528 = t43;
    /* 1446:5 */
    int64_t t44 = INT64_C(1);
    int64_t v_noeuds_531 = t44;
    /* 1447:5 */
    tom_arr t45 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
    tom_arr v_pv_532 = t45;
    /* 1448:5 */
    int64_t t46 = INT64_C(0);
    int64_t v_j_533 = t46;
    /* 1449:5 */
    tom_arr t47 = v_captures_528;
    tom_arr_retain(t47);
    int64_t t48 = tom_arr_len(t47);
    tom_arr_release(t47);
    int64_t v_m2_534 = t48;
    /* 1450:5 */
    for (;;) {
        int64_t t49 = v_j_533;
        int64_t t50 = v_m2_534;
        bool t51 = t49 < t50;
        if (!t51) break;
        /* 1451:9 */
        tom_user__candide__position t52 = v_pos_521;
        tom_retain_user__candide__position(&(t52));
        tom_arr t53 = v_captures_528;
        tom_arr_retain(t53);
        int64_t t54 = v_j_533;
        int64_t t55 = *(int64_t *)tom_arr_at(t53, t54, 1451, 34);
        tom_arr_release(t53);
        tom_user__candide__position t56 = tom_u1_tom_f_jouer_coup(t52, t55);
        tom_user__candide__position v_np_535 = t56;
        /* 1452:9 */
        tom_user__candide__contexte t57 = v_ctx_520;
        tom_retain_user__candide__contexte(&(t57));
        tom_user__candide__position t58 = v_np_535;
        tom_retain_user__candide__position(&(t58));
        int64_t t59 = INT64_C(0);
        int64_t t60 = v_beta_523;
        int64_t t61 = tom_sub_i64(t59, t60, 1452, 37);
        int64_t t62 = INT64_C(0);
        int64_t t63 = v_alpha_525;
        int64_t t64 = tom_sub_i64(t62, t63, 1452, 47);
        int64_t t65 = v_ply_524;
        int64_t t66 = INT64_C(1);
        int64_t t67 = tom_add_i64(t65, t66, 1452, 58);
        tom_user__candide__resultat t68 = tom_u1_tom_f_quiescence(t57, t58, t61, t64, t67);
        tom_user__candide__resultat v_r_536 = t68;
        /* 1453:9 */
        int64_t t69 = v_noeuds_531;
        int64_t t70 = v_r_536.noeuds;
        int64_t t71 = tom_add_i64(t69, t70, 1453, 18);
        v_noeuds_531 = t71;
        /* 1454:9 */
        int64_t t72 = INT64_C(0);
        int64_t t73 = v_r_536.score;
        int64_t t74 = tom_sub_i64(t72, t73, 1454, 18);
        int64_t v_sc_537 = t74;
        /* 1455:9 */
        int64_t t75 = v_sc_537;
        int64_t t76 = v_beta_523;
        bool t77 = t75 >= t76;
        if (t77) {
            /* 1456:13 */
            int64_t t78 = v_sc_537;
            int64_t t79 = v_noeuds_531;
            tom_arr t80 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
            tom_arr t81 = v_captures_528;
            tom_arr_retain(t81);
            int64_t t82 = v_j_533;
            int64_t t83 = *(int64_t *)tom_arr_at(t81, t82, 1456, 75);
            tom_arr_release(t81);
            tom_arr t84 = tom_arr_push_owned(t80, &t83);
            tom_user__candide__resultat t85 = (tom_user__candide__resultat){ .score = t78, .noeuds = t79, .pv = t84 };
            tom_retain_user__candide__resultat(&(t85));
            tom_arr_release(t84);
            tom_release_user__candide__resultat(&(v_r_536));
            tom_release_user__candide__position(&(v_np_535));
            tom_arr_release(v_pv_532);
            tom_arr_release(v_captures_528);
            tom_arr_release(v_tous_527);
            tom_release_user__candide__position(&(v_pos_521));
            tom_release_user__candide__contexte(&(v_ctx_520));
            return t85;
        }
        /* 1457:9 */
        int64_t t86 = v_sc_537;
        int64_t t87 = v_alpha_525;
        bool t88 = t86 > t87;
        if (t88) {
            /* 1458:13 */
            int64_t t89 = v_sc_537;
            v_alpha_525 = t89;
            /* 1459:13 */
            tom_arr t90 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
            tom_arr_release(v_pv_532);
            v_pv_532 = t90;
            /* 1460:13 */
            tom_arr t91 = v_captures_528;
            tom_arr_retain(t91);
            int64_t t92 = v_j_533;
            int64_t t93 = *(int64_t *)tom_arr_at(t91, t92, 1460, 38);
            tom_arr_release(t91);
            v_pv_532 = tom_arr_push_owned(v_pv_532, &t93);
            /* 1461:13 */
            int64_t t94 = INT64_C(0);
            int64_t v_k_538 = t94;
            /* 1462:13 */
            for (;;) {
                int64_t t95 = v_k_538;
                tom_arr t96 = v_r_536.pv;
                tom_arr_retain(t96);
                int64_t t97 = tom_arr_len(t96);
                tom_arr_release(t96);
                bool t98 = t95 < t97;
                if (!t98) break;
                /* 1463:17 */
                tom_arr t99 = v_r_536.pv;
                tom_arr_retain(t99);
                int64_t t100 = v_k_538;
                int64_t t101 = *(int64_t *)tom_arr_at(t99, t100, 1463, 42);
                tom_arr_release(t99);
                v_pv_532 = tom_arr_push_owned(v_pv_532, &t101);
                /* 1464:17 */
                int64_t t102 = v_k_538;
                int64_t t103 = INT64_C(1);
                int64_t t104 = tom_add_i64(t102, t103, 1464, 21);
                v_k_538 = t104;
            }
        }
        /* 1465:9 */
        int64_t t105 = v_j_533;
        int64_t t106 = INT64_C(1);
        int64_t t107 = (t105 + t106);
        v_j_533 = t107;
        tom_release_user__candide__resultat(&(v_r_536));
        tom_release_user__candide__position(&(v_np_535));
    }
    /* 1466:5 */
    int64_t t108 = v_alpha_525;
    int64_t t109 = v_noeuds_531;
    tom_arr t110 = v_pv_532;
    tom_arr_retain(t110);
    tom_user__candide__resultat t111 = (tom_user__candide__resultat){ .score = t108, .noeuds = t109, .pv = t110 };
    tom_retain_user__candide__resultat(&(t111));
    tom_arr_release(t110);
    tom_arr_release(v_pv_532);
    tom_arr_release(v_captures_528);
    tom_arr_release(v_tous_527);
    tom_release_user__candide__position(&(v_pos_521));
    tom_release_user__candide__contexte(&(v_ctx_520));
    return t111;
    tom_arr_release(v_pv_532);
    tom_arr_release(v_captures_528);
    tom_arr_release(v_tous_527);
    tom_release_user__candide__position(&(v_pos_521));
    tom_release_user__candide__contexte(&(v_ctx_520));
    tom_rt_unreachable(1428, 1);
}

/* def negamax — candide.tom:1468 */
static tom_user__candide__resultat tom_u1_tom_f_negamax(tom_user__candide__contexte v_ctx_539, tom_user__candide__position v_pos_540, int64_t v_profondeur_541, int64_t v_alpha0_542, int64_t v_beta_543, int64_t v_ply_544) {
    /* 1469:5 */
    int64_t t0 = v_pos_540.demi;
    int64_t t1 = INT64_C(100);
    bool t2 = t0 >= t1;
    if (t2) {
        /* 1471:9 */
        int64_t t3 = INT64_C(0);
        int64_t t4 = INT64_C(1);
        tom_arr t5 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
        tom_user__candide__resultat t6 = (tom_user__candide__resultat){ .score = t3, .noeuds = t4, .pv = t5 };
        tom_retain_user__candide__resultat(&(t6));
        tom_arr_release(t5);
        tom_release_user__candide__position(&(v_pos_540));
        tom_release_user__candide__contexte(&(v_ctx_539));
        return t6;
    }
    /* 1472:5 */
    int64_t t7 = v_ply_544;
    int64_t t8 = INT64_C(0);
    bool t9 = t7 > t8;
    bool t10 = t9;
    if (t10) {
        tom_user__candide__contexte t11 = v_ctx_539;
        tom_retain_user__candide__contexte(&(t11));
        tom_user__candide__position t12 = v_pos_540;
        tom_retain_user__candide__position(&(t12));
        bool t13 = tom_u1_tom_f_dans_historique(t11, t12);
        t10 = t13;
    }
    if (t10) {
        /* 1473:9 */
        int64_t t14 = INT64_C(0);
        int64_t t15 = INT64_C(1);
        tom_arr t16 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
        tom_user__candide__resultat t17 = (tom_user__candide__resultat){ .score = t14, .noeuds = t15, .pv = t16 };
        tom_retain_user__candide__resultat(&(t17));
        tom_arr_release(t16);
        tom_release_user__candide__position(&(v_pos_540));
        tom_release_user__candide__contexte(&(v_ctx_539));
        return t17;
    }
    /* 1474:5 */
    int64_t t18 = v_profondeur_541;
    int64_t t19 = INT64_C(0);
    bool t20 = t18 <= t19;
    if (t20) {
        /* 1475:9 */
        tom_user__candide__contexte t21 = v_ctx_539;
        tom_retain_user__candide__contexte(&(t21));
        tom_user__candide__position t22 = v_pos_540;
        tom_retain_user__candide__position(&(t22));
        int64_t t23 = v_alpha0_542;
        int64_t t24 = v_beta_543;
        int64_t t25 = v_ply_544;
        tom_user__candide__resultat t26 = tom_u1_tom_f_quiescence(t21, t22, t23, t24, t25);
        tom_release_user__candide__position(&(v_pos_540));
        tom_release_user__candide__contexte(&(v_ctx_539));
        return t26;
    }
    /* 1476:5 */
    int64_t t27 = v_alpha0_542;
    int64_t v_alpha_545 = t27;
    /* 1477:5 */
    tom_user__candide__position t28 = v_pos_540;
    tom_retain_user__candide__position(&(t28));
    tom_user__candide__position t29 = v_pos_540;
    tom_retain_user__candide__position(&(t29));
    tom_arr t30 = tom_u1_tom_f_generer_legaux(t29);
    tom_arr t31 = tom_u1_tom_f_trier_coups(t28, t30);
    tom_arr v_coups_546 = t31;
    /* 1478:5 */
    tom_arr t32 = v_coups_546;
    tom_arr_retain(t32);
    int64_t t33 = tom_arr_len(t32);
    tom_arr_release(t32);
    int64_t v_n_547 = t33;
    /* 1479:5 */
    int64_t t34 = v_n_547;
    int64_t t35 = INT64_C(0);
    bool t36 = t34 == t35;
    if (t36) {
        /* 1480:9 */
        tom_arr t37 = v_pos_540.plateau;
        tom_arr_retain(t37);
        int64_t t38 = v_pos_540.camp;
        bool t39 = tom_u1_tom_f_en_echec(t37, t38);
        if (t39) {
            /* 1483:13 */
            int64_t t40 = INT64_C(0);
            int64_t t41 = INT64_C(100000);
            int64_t t42 = (t40 - t41);
            int64_t t43 = v_ply_544;
            int64_t t44 = tom_add_i64(t42, t43, 1483, 29);
            int64_t t45 = INT64_C(1);
            tom_arr t46 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
            tom_user__candide__resultat t47 = (tom_user__candide__resultat){ .score = t44, .noeuds = t45, .pv = t46 };
            tom_retain_user__candide__resultat(&(t47));
            tom_arr_release(t46);
            tom_arr_release(v_coups_546);
            tom_release_user__candide__position(&(v_pos_540));
            tom_release_user__candide__contexte(&(v_ctx_539));
            return t47;
        }
        /* 1485:9 */
        int64_t t48 = INT64_C(0);
        int64_t t49 = INT64_C(1);
        tom_arr t50 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
        tom_user__candide__resultat t51 = (tom_user__candide__resultat){ .score = t48, .noeuds = t49, .pv = t50 };
        tom_retain_user__candide__resultat(&(t51));
        tom_arr_release(t50);
        tom_arr_release(v_coups_546);
        tom_release_user__candide__position(&(v_pos_540));
        tom_release_user__candide__contexte(&(v_ctx_539));
        return t51;
    }
    /* 1486:5 */
    int64_t t52 = INT64_C(1);
    int64_t v_noeuds_548 = t52;
    /* 1487:5 */
    tom_arr t53 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
    tom_arr v_pv_549 = t53;
    /* 1488:5 */
    int64_t t54 = INT64_C(0);
    int64_t v_i_550 = t54;
    /* 1489:5 */
    for (;;) {
        int64_t t55 = v_i_550;
        int64_t t56 = v_n_547;
        bool t57 = t55 < t56;
        if (!t57) break;
        /* 1490:9 */
        tom_user__candide__position t58 = v_pos_540;
        tom_retain_user__candide__position(&(t58));
        tom_arr t59 = v_coups_546;
        tom_arr_retain(t59);
        int64_t t60 = v_i_550;
        int64_t t61 = *(int64_t *)tom_arr_at(t59, t60, 1490, 34);
        tom_arr_release(t59);
        tom_user__candide__position t62 = tom_u1_tom_f_jouer_coup(t58, t61);
        tom_user__candide__position v_np_551 = t62;
        /* 1491:9 */
        tom_user__candide__contexte t63 = v_ctx_539;
        tom_retain_user__candide__contexte(&(t63));
        tom_user__candide__position t64 = v_np_551;
        tom_retain_user__candide__position(&(t64));
        int64_t t65 = v_profondeur_541;
        int64_t t66 = INT64_C(1);
        int64_t t67 = tom_sub_i64(t65, t66, 1491, 34);
        int64_t t68 = INT64_C(0);
        int64_t t69 = v_beta_543;
        int64_t t70 = tom_sub_i64(t68, t69, 1491, 50);
        int64_t t71 = INT64_C(0);
        int64_t t72 = v_alpha_545;
        int64_t t73 = tom_sub_i64(t71, t72, 1491, 60);
        int64_t t74 = v_ply_544;
        int64_t t75 = INT64_C(1);
        int64_t t76 = tom_add_i64(t74, t75, 1491, 71);
        tom_user__candide__resultat t77 = tom_u1_tom_f_negamax(t63, t64, t67, t70, t73, t76);
        tom_user__candide__resultat v_r_552 = t77;
        /* 1492:9 */
        int64_t t78 = v_noeuds_548;
        int64_t t79 = v_r_552.noeuds;
        int64_t t80 = tom_add_i64(t78, t79, 1492, 18);
        v_noeuds_548 = t80;
        /* 1493:9 */
        int64_t t81 = INT64_C(0);
        int64_t t82 = v_r_552.score;
        int64_t t83 = tom_sub_i64(t81, t82, 1493, 18);
        int64_t v_sc_553 = t83;
        /* 1494:9 */
        int64_t t84 = v_sc_553;
        int64_t t85 = v_beta_543;
        bool t86 = t84 >= t85;
        if (t86) {
            /* 1495:13 */
            tom_arr t87 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
            tom_arr v_pv2_554 = t87;
            /* 1496:13 */
            tom_arr t88 = v_coups_546;
            tom_arr_retain(t88);
            int64_t t89 = v_i_550;
            int64_t t90 = *(int64_t *)tom_arr_at(t88, t89, 1496, 40);
            tom_arr_release(t88);
            v_pv2_554 = tom_arr_push_owned(v_pv2_554, &t90);
            /* 1497:13 */
            int64_t t91 = v_sc_553;
            int64_t t92 = v_noeuds_548;
            tom_arr t93 = v_pv2_554;
            tom_arr_retain(t93);
            tom_user__candide__resultat t94 = (tom_user__candide__resultat){ .score = t91, .noeuds = t92, .pv = t93 };
            tom_retain_user__candide__resultat(&(t94));
            tom_arr_release(t93);
            tom_arr_release(v_pv2_554);
            tom_release_user__candide__resultat(&(v_r_552));
            tom_release_user__candide__position(&(v_np_551));
            tom_arr_release(v_pv_549);
            tom_arr_release(v_coups_546);
            tom_release_user__candide__position(&(v_pos_540));
            tom_release_user__candide__contexte(&(v_ctx_539));
            return t94;
            tom_arr_release(v_pv2_554);
        }
        /* 1498:9 */
        int64_t t95 = v_sc_553;
        int64_t t96 = v_alpha_545;
        bool t97 = t95 > t96;
        if (t97) {
            /* 1499:13 */
            int64_t t98 = v_sc_553;
            v_alpha_545 = t98;
            /* 1500:13 */
            tom_arr t99 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
            tom_arr_release(v_pv_549);
            v_pv_549 = t99;
            /* 1501:13 */
            tom_arr t100 = v_coups_546;
            tom_arr_retain(t100);
            int64_t t101 = v_i_550;
            int64_t t102 = *(int64_t *)tom_arr_at(t100, t101, 1501, 38);
            tom_arr_release(t100);
            v_pv_549 = tom_arr_push_owned(v_pv_549, &t102);
            /* 1502:13 */
            int64_t t103 = INT64_C(0);
            int64_t v_k_555 = t103;
            /* 1503:13 */
            for (;;) {
                int64_t t104 = v_k_555;
                tom_arr t105 = v_r_552.pv;
                tom_arr_retain(t105);
                int64_t t106 = tom_arr_len(t105);
                tom_arr_release(t105);
                bool t107 = t104 < t106;
                if (!t107) break;
                /* 1504:17 */
                tom_arr t108 = v_r_552.pv;
                tom_arr_retain(t108);
                int64_t t109 = v_k_555;
                int64_t t110 = *(int64_t *)tom_arr_at(t108, t109, 1504, 42);
                tom_arr_release(t108);
                v_pv_549 = tom_arr_push_owned(v_pv_549, &t110);
                /* 1505:17 */
                int64_t t111 = v_k_555;
                int64_t t112 = INT64_C(1);
                int64_t t113 = tom_add_i64(t111, t112, 1505, 21);
                v_k_555 = t113;
            }
        }
        /* 1506:9 */
        int64_t t114 = v_i_550;
        int64_t t115 = INT64_C(1);
        int64_t t116 = (t114 + t115);
        v_i_550 = t116;
        /* 1507:9 */
        int64_t t117 = v_ply_544;
        int64_t t118 = INT64_C(2);
        bool t119 = t117 <= t118;
        bool t120 = t119;
        if (t120) {
            int64_t t121 = tom_b_monotonic_ns();
            int64_t t122 = v_ctx_539.echeance_ns;
            bool t123 = t121 > t122;
            t120 = t123;
        }
        if (t120) {
            /* 1508:13 */
            int64_t t124 = v_alpha_545;
            int64_t t125 = v_noeuds_548;
            tom_arr t126 = v_pv_549;
            tom_arr_retain(t126);
            tom_user__candide__resultat t127 = (tom_user__candide__resultat){ .score = t124, .noeuds = t125, .pv = t126 };
            tom_retain_user__candide__resultat(&(t127));
            tom_arr_release(t126);
            tom_release_user__candide__resultat(&(v_r_552));
            tom_release_user__candide__position(&(v_np_551));
            tom_arr_release(v_pv_549);
            tom_arr_release(v_coups_546);
            tom_release_user__candide__position(&(v_pos_540));
            tom_release_user__candide__contexte(&(v_ctx_539));
            return t127;
        }
        /* 1509:9 */
        int64_t t128 = v_ctx_539.noeuds_max;
        int64_t t129 = INT64_C(0);
        bool t130 = t128 > t129;
        bool t131 = t130;
        if (t131) {
            int64_t t132 = v_noeuds_548;
            int64_t t133 = v_ctx_539.noeuds_max;
            bool t134 = t132 >= t133;
            t131 = t134;
        }
        if (t131) {
            /* 1510:13 */
            int64_t t135 = v_alpha_545;
            int64_t t136 = v_noeuds_548;
            tom_arr t137 = v_pv_549;
            tom_arr_retain(t137);
            tom_user__candide__resultat t138 = (tom_user__candide__resultat){ .score = t135, .noeuds = t136, .pv = t137 };
            tom_retain_user__candide__resultat(&(t138));
            tom_arr_release(t137);
            tom_release_user__candide__resultat(&(v_r_552));
            tom_release_user__candide__position(&(v_np_551));
            tom_arr_release(v_pv_549);
            tom_arr_release(v_coups_546);
            tom_release_user__candide__position(&(v_pos_540));
            tom_release_user__candide__contexte(&(v_ctx_539));
            return t138;
        }
        tom_release_user__candide__resultat(&(v_r_552));
        tom_release_user__candide__position(&(v_np_551));
    }
    /* 1511:5 */
    int64_t t139 = v_alpha_545;
    int64_t t140 = v_noeuds_548;
    tom_arr t141 = v_pv_549;
    tom_arr_retain(t141);
    tom_user__candide__resultat t142 = (tom_user__candide__resultat){ .score = t139, .noeuds = t140, .pv = t141 };
    tom_retain_user__candide__resultat(&(t142));
    tom_arr_release(t141);
    tom_arr_release(v_pv_549);
    tom_arr_release(v_coups_546);
    tom_release_user__candide__position(&(v_pos_540));
    tom_release_user__candide__contexte(&(v_ctx_539));
    return t142;
    tom_arr_release(v_pv_549);
    tom_arr_release(v_coups_546);
    tom_release_user__candide__position(&(v_pos_540));
    tom_release_user__candide__contexte(&(v_ctx_539));
    tom_rt_unreachable(1468, 1);
}

/* def memoire_vide — candide.tom:1532 */
static tom_user__candide__memoire tom_u1_tom_f_memoire_vide(void) {
    /* 1533:5 */
    tom_arr t0 = tom_arr_new(INT64_C(0), sizeof(uint64_t), NULL, NULL);
    tom_arr t1 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
    tom_arr t2 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
    tom_arr t3 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
    tom_user__candide__memoire t4 = (tom_user__candide__memoire){ .cles = t0, .coups = t1, .scores = t2, .profs = t3 };
    tom_retain_user__candide__memoire(&(t4));
    tom_arr_release(t0);
    tom_arr_release(t1);
    tom_arr_release(t2);
    tom_arr_release(t3);
    return t4;
    tom_rt_unreachable(1532, 1);
}

/* def memoire_chercher — candide.tom:1535 */
static int64_t tom_u1_tom_f_memoire_chercher(tom_user__candide__memoire v_m_556, uint64_t v_cle_557) {
    /* 1536:5 */
    int64_t t0 = INT64_C(0);
    int64_t v_i_558 = t0;
    /* 1537:5 */
    tom_arr t1 = v_m_556.cles;
    tom_arr_retain(t1);
    int64_t t2 = tom_arr_len(t1);
    tom_arr_release(t1);
    int64_t v_n_559 = t2;
    /* 1538:5 */
    for (;;) {
        int64_t t3 = v_i_558;
        int64_t t4 = v_n_559;
        bool t5 = t3 < t4;
        if (!t5) break;
        /* 1539:9 */
        tom_arr t6 = v_m_556.cles;
        tom_arr_retain(t6);
        int64_t t7 = v_i_558;
        uint64_t t8 = *(uint64_t *)tom_arr_at(t6, t7, 1539, 12);
        tom_arr_release(t6);
        uint64_t t9 = v_cle_557;
        bool t10 = t8 == t9;
        if (t10) {
            /* 1540:13 */
            int64_t t11 = v_i_558;
            tom_release_user__candide__memoire(&(v_m_556));
            return t11;
        }
        /* 1541:9 */
        int64_t t12 = v_i_558;
        int64_t t13 = INT64_C(1);
        int64_t t14 = (t12 + t13);
        v_i_558 = t14;
    }
    /* 1542:5 */
    int64_t t15 = -INT64_C(1);
    tom_release_user__candide__memoire(&(v_m_556));
    return t15;
    tom_release_user__candide__memoire(&(v_m_556));
    tom_rt_unreachable(1535, 1);
}

/* def ecrire_u32 — candide.tom:1544 */
static tom_arr tom_u1_tom_f_ecrire_u32(tom_arr v_data_560, int64_t v_i_561, int64_t v_v0_562) {
    /* 1545:5 */
    tom_arr t0 = v_data_560;
    tom_arr_retain(t0);
    tom_arr v_d_563 = t0;
    /* 1546:5 */
    int64_t t1 = v_v0_562;
    int64_t v_v_564 = t1;
    /* 1547:5 */
    int64_t t2 = v_v_564;
    int64_t t3 = INT64_C(0);
    bool t4 = t2 < t3;
    if (t4) {
        /* 1548:9 */
        int64_t t5 = v_v_564;
        int64_t t6 = INT64_C(4294967296);
        int64_t t7 = (t5 + t6);
        v_v_564 = t7;
    }
    /* 1549:5 */
    int64_t t8 = v_i_561;
    tom_arr_detach(&(v_d_563));
    uint64_t *t9 = (uint64_t *)tom_arr_at(v_d_563, t8, 1549, 5);
    int64_t t10 = v_v_564;
    int64_t t11 = INT64_C(16777216);
    int64_t t12 = (t10 / t11);
    int64_t t13 = INT64_C(256);
    int64_t t14 = (t12 % t13);
    uint64_t t15 = tom_b_int_to_uint(t14, 1549, 12);
    (*t9) = t15;
    /* 1550:5 */
    int64_t t16 = v_i_561;
    int64_t t17 = INT64_C(1);
    int64_t t18 = tom_add_i64(t16, t17, 1550, 7);
    tom_arr_detach(&(v_d_563));
    uint64_t *t19 = (uint64_t *)tom_arr_at(v_d_563, t18, 1550, 5);
    int64_t t20 = v_v_564;
    int64_t t21 = INT64_C(65536);
    int64_t t22 = (t20 / t21);
    int64_t t23 = INT64_C(256);
    int64_t t24 = (t22 % t23);
    uint64_t t25 = tom_b_int_to_uint(t24, 1550, 16);
    (*t19) = t25;
    /* 1551:5 */
    int64_t t26 = v_i_561;
    int64_t t27 = INT64_C(2);
    int64_t t28 = tom_add_i64(t26, t27, 1551, 7);
    tom_arr_detach(&(v_d_563));
    uint64_t *t29 = (uint64_t *)tom_arr_at(v_d_563, t28, 1551, 5);
    int64_t t30 = v_v_564;
    int64_t t31 = INT64_C(256);
    int64_t t32 = (t30 / t31);
    int64_t t33 = INT64_C(256);
    int64_t t34 = (t32 % t33);
    uint64_t t35 = tom_b_int_to_uint(t34, 1551, 16);
    (*t29) = t35;
    /* 1552:5 */
    int64_t t36 = v_i_561;
    int64_t t37 = INT64_C(3);
    int64_t t38 = tom_add_i64(t36, t37, 1552, 7);
    tom_arr_detach(&(v_d_563));
    uint64_t *t39 = (uint64_t *)tom_arr_at(v_d_563, t38, 1552, 5);
    int64_t t40 = v_v_564;
    int64_t t41 = INT64_C(256);
    int64_t t42 = (t40 % t41);
    uint64_t t43 = tom_b_int_to_uint(t42, 1552, 16);
    (*t39) = t43;
    /* 1553:5 */
    tom_arr t44 = v_d_563;
    tom_arr_retain(t44);
    tom_arr_release(v_d_563);
    tom_arr_release(v_data_560);
    return t44;
    tom_arr_release(v_d_563);
    tom_arr_release(v_data_560);
    tom_rt_unreachable(1544, 1);
}

/* def ecrire_u64 — candide.tom:1555 */
static tom_arr tom_u1_tom_f_ecrire_u64(tom_arr v_data_565, int64_t v_i_566, uint64_t v_v_567) {
    /* 1556:5 */
    tom_arr t0 = v_data_565;
    tom_arr_retain(t0);
    tom_arr v_d_568 = t0;
    /* 1557:5 */
    uint64_t t1 = v_v_567;
    uint64_t v_reste_569 = t1;
    /* 1558:5 */
    int64_t t2 = INT64_C(7);
    int64_t v_k_570 = t2;
    /* 1559:5 */
    for (;;) {
        int64_t t3 = v_k_570;
        int64_t t4 = INT64_C(0);
        bool t5 = t3 >= t4;
        if (!t5) break;
        /* 1560:9 */
        int64_t t6 = v_i_566;
        int64_t t7 = v_k_570;
        int64_t t8 = tom_add_i64(t6, t7, 1560, 11);
        tom_arr_detach(&(v_d_568));
        uint64_t *t9 = (uint64_t *)tom_arr_at(v_d_568, t8, 1560, 9);
        uint64_t t10 = v_reste_569;
        int64_t t11 = INT64_C(255);
        uint64_t t12 = tom_b_int_to_uint(t11, 1560, 35);
        uint64_t t13 = tom_b_bit_and(t10, t12);
        (*t9) = t13;
        /* 1561:9 */
        uint64_t t14 = v_reste_569;
        int64_t t15 = INT64_C(8);
        uint64_t t16 = tom_b_int_to_uint(t15, 1561, 28);
        uint64_t t17 = tom_b_shr(t14, t16, 1561, 17);
        v_reste_569 = t17;
        /* 1562:9 */
        int64_t t18 = v_k_570;
        int64_t t19 = INT64_C(1);
        int64_t t20 = (t18 - t19);
        v_k_570 = t20;
    }
    /* 1563:5 */
    tom_arr t21 = v_d_568;
    tom_arr_retain(t21);
    tom_arr_release(v_d_568);
    tom_arr_release(v_data_565);
    return t21;
    tom_arr_release(v_d_568);
    tom_arr_release(v_data_565);
    tom_rt_unreachable(1555, 1);
}

/* def lire_i32 — candide.tom:1565 */
static int64_t tom_u1_tom_f_lire_i32(tom_arr v_data_571, int64_t v_i_572) {
    /* 1566:5 */
    tom_arr t0 = v_data_571;
    tom_arr_retain(t0);
    int64_t t1 = v_i_572;
    int64_t t2 = tom_u1_tom_f_lire_u16(t0, t1);
    int64_t t3 = INT64_C(65536);
    int64_t t4 = tom_mul_i64(t2, t3, 1566, 13);
    tom_arr t5 = v_data_571;
    tom_arr_retain(t5);
    int64_t t6 = v_i_572;
    int64_t t7 = INT64_C(2);
    int64_t t8 = tom_add_i64(t6, t7, 1566, 56);
    int64_t t9 = tom_u1_tom_f_lire_u16(t5, t8);
    int64_t t10 = tom_add_i64(t4, t9, 1566, 13);
    int64_t v_v_573 = t10;
    /* 1567:5 */
    int64_t t11 = v_v_573;
    int64_t t12 = INT64_C(2147483648);
    bool t13 = t11 >= t12;
    if (t13) {
        /* 1568:9 */
        int64_t t14 = v_v_573;
        int64_t t15 = INT64_C(4294967296);
        int64_t t16 = (t14 - t15);
        tom_arr_release(v_data_571);
        return t16;
    }
    /* 1569:5 */
    int64_t t17 = v_v_573;
    tom_arr_release(v_data_571);
    return t17;
    tom_arr_release(v_data_571);
    tom_rt_unreachable(1565, 1);
}

/* def memoire_charger — candide.tom:1571 */
static tom_user__candide__memoire tom_u1_tom_f_memoire_charger(tom_str v_chemin_574) {
    /* 1572:5 */
    tom_user__candide__memoire t0 = tom_u1_tom_f_memoire_vide();
    tom_user__candide__memoire v_m_575 = t0;
    /* 1573:5 */
    tom_str t1 = v_chemin_574;
    tom_str_retain(t1);
    tom_res__arr__uint__ioerror t2 = tom_b_read_file(t1);
    tom_str_release(t1);
    if (t2.ok && 1) {
        tom_arr v_data_576;
        v_data_576 = t2.value;
        tom_arr_retain(v_data_576);
        (void)v_data_576;
        /* 1575:13 */
        tom_arr t3 = v_data_576;
        tom_arr_retain(t3);
        int64_t t4 = tom_arr_len(t3);
        tom_arr_release(t3);
        int64_t t5 = INT64_C(32);
        int64_t t6 = (t4 / t5);
        int64_t v_n_577 = t6;
        /* 1576:13 */
        int64_t t7 = INT64_C(0);
        int64_t v_i_578 = t7;
        /* 1577:13 */
        for (;;) {
            int64_t t8 = v_i_578;
            int64_t t9 = v_n_577;
            bool t10 = t8 < t9;
            if (!t10) break;
            /* 1578:17 */
            int64_t t11 = v_i_578;
            int64_t t12 = INT64_C(32);
            int64_t t13 = (t11 * t12);
            int64_t v_base_579 = t13;
            /* 1579:17 */
            tom_arr t14 = v_data_576;
            tom_arr_retain(t14);
            int64_t t15 = v_base_579;
            uint64_t t16 = tom_u1_tom_f_lire_u64(t14, t15);
            v_m_575.cles = tom_arr_push_owned(v_m_575.cles, &t16);
            /* 1580:17 */
            tom_arr t17 = v_data_576;
            tom_arr_retain(t17);
            int64_t t18 = v_base_579;
            int64_t t19 = INT64_C(8);
            int64_t t20 = (t18 + t19);
            int64_t t21 = tom_u1_tom_f_lire_i32(t17, t20);
            v_m_575.coups = tom_arr_push_owned(v_m_575.coups, &t21);
            /* 1581:17 */
            tom_arr t22 = v_data_576;
            tom_arr_retain(t22);
            int64_t t23 = v_base_579;
            int64_t t24 = INT64_C(12);
            int64_t t25 = (t23 + t24);
            int64_t t26 = tom_u1_tom_f_lire_i32(t22, t25);
            v_m_575.scores = tom_arr_push_owned(v_m_575.scores, &t26);
            /* 1582:17 */
            tom_arr t27 = v_data_576;
            tom_arr_retain(t27);
            int64_t t28 = v_base_579;
            int64_t t29 = INT64_C(16);
            int64_t t30 = (t28 + t29);
            int64_t t31 = tom_u1_tom_f_lire_i32(t27, t30);
            v_m_575.profs = tom_arr_push_owned(v_m_575.profs, &t31);
            /* 1583:17 */
            int64_t t32 = v_i_578;
            int64_t t33 = INT64_C(1);
            int64_t t34 = (t32 + t33);
            v_i_578 = t34;
        }
        tom_arr_release(v_data_576);
    } else if (!t2.ok && 1) {
        tom_ioerror v_e_580;
        v_e_580 = t2.error;
        (void)v_e_580;
        /* 1585:13 */
        tom_ioerror t35 = v_e_580;
        tom_ioerror v__e_581 = t35;
    }    tom_release_res__arr__uint__ioerror(&(t2));

    /* 1586:5 */
    tom_user__candide__memoire t36 = v_m_575;
    tom_retain_user__candide__memoire(&(t36));
    tom_release_user__candide__memoire(&(v_m_575));
    tom_str_release(v_chemin_574);
    return t36;
    tom_release_user__candide__memoire(&(v_m_575));
    tom_str_release(v_chemin_574);
    tom_rt_unreachable(1571, 1);
}

/* def memoire_sauvegarder — candide.tom:1588 */
static bool tom_u1_tom_f_memoire_sauvegarder(tom_user__candide__memoire v_m_582, tom_str v_chemin_583) {
    /* 1589:5 */
    tom_arr t0 = v_m_582.cles;
    tom_arr_retain(t0);
    int64_t t1 = tom_arr_len(t0);
    tom_arr_release(t0);
    int64_t v_n_584 = t1;
    /* 1590:5 */
    tom_arr t2 = tom_arr_new(INT64_C(0), sizeof(uint64_t), NULL, NULL);
    tom_arr v_data_585 = t2;
    /* 1591:5 */
    int64_t t3 = INT64_C(0);
    int64_t v_i_586 = t3;
    /* 1592:5 */
    for (;;) {
        int64_t t4 = v_i_586;
        int64_t t5 = v_n_584;
        int64_t t6 = INT64_C(32);
        int64_t t7 = tom_mul_i64(t5, t6, 1592, 15);
        bool t8 = t4 < t7;
        if (!t8) break;
        /* 1593:9 */
        int64_t t9 = INT64_C(0);
        uint64_t t10 = tom_b_int_to_uint(t9, 1593, 39);
        v_data_585 = tom_arr_push_owned(v_data_585, &t10);
        /* 1594:9 */
        int64_t t11 = v_i_586;
        int64_t t12 = INT64_C(1);
        int64_t t13 = tom_add_i64(t11, t12, 1594, 13);
        v_i_586 = t13;
    }
    /* 1595:5 */
    int64_t t14 = INT64_C(0);
    v_i_586 = t14;
    /* 1596:5 */
    for (;;) {
        int64_t t15 = v_i_586;
        int64_t t16 = v_n_584;
        bool t17 = t15 < t16;
        if (!t17) break;
        /* 1597:9 */
        int64_t t18 = v_i_586;
        int64_t t19 = INT64_C(32);
        int64_t t20 = tom_mul_i64(t18, t19, 1597, 20);
        int64_t v_base_587 = t20;
        /* 1598:9 */
        tom_arr t21 = v_data_585;
        tom_arr_retain(t21);
        int64_t t22 = v_base_587;
        tom_arr t23 = v_m_582.cles;
        tom_arr_retain(t23);
        int64_t t24 = v_i_586;
        uint64_t t25 = *(uint64_t *)tom_arr_at(t23, t24, 1598, 39);
        tom_arr_release(t23);
        tom_arr t26 = tom_u1_tom_f_ecrire_u64(t21, t22, t25);
        tom_arr_release(v_data_585);
        v_data_585 = t26;
        /* 1599:9 */
        tom_arr t27 = v_data_585;
        tom_arr_retain(t27);
        int64_t t28 = v_base_587;
        int64_t t29 = INT64_C(8);
        int64_t t30 = tom_add_i64(t28, t29, 1599, 33);
        tom_arr t31 = v_m_582.coups;
        tom_arr_retain(t31);
        int64_t t32 = v_i_586;
        int64_t t33 = *(int64_t *)tom_arr_at(t31, t32, 1599, 43);
        tom_arr_release(t31);
        tom_arr t34 = tom_u1_tom_f_ecrire_u32(t27, t30, t33);
        tom_arr_release(v_data_585);
        v_data_585 = t34;
        /* 1600:9 */
        tom_arr t35 = v_data_585;
        tom_arr_retain(t35);
        int64_t t36 = v_base_587;
        int64_t t37 = INT64_C(12);
        int64_t t38 = tom_add_i64(t36, t37, 1600, 33);
        tom_arr t39 = v_m_582.scores;
        tom_arr_retain(t39);
        int64_t t40 = v_i_586;
        int64_t t41 = *(int64_t *)tom_arr_at(t39, t40, 1600, 44);
        tom_arr_release(t39);
        tom_arr t42 = tom_u1_tom_f_ecrire_u32(t35, t38, t41);
        tom_arr_release(v_data_585);
        v_data_585 = t42;
        /* 1601:9 */
        tom_arr t43 = v_data_585;
        tom_arr_retain(t43);
        int64_t t44 = v_base_587;
        int64_t t45 = INT64_C(16);
        int64_t t46 = tom_add_i64(t44, t45, 1601, 33);
        tom_arr t47 = v_m_582.profs;
        tom_arr_retain(t47);
        int64_t t48 = v_i_586;
        int64_t t49 = *(int64_t *)tom_arr_at(t47, t48, 1601, 44);
        tom_arr_release(t47);
        tom_arr t50 = tom_u1_tom_f_ecrire_u32(t43, t46, t49);
        tom_arr_release(v_data_585);
        v_data_585 = t50;
        /* 1602:9 */
        int64_t t51 = v_i_586;
        int64_t t52 = INT64_C(1);
        int64_t t53 = (t51 + t52);
        v_i_586 = t53;
    }
    /* 1603:5 */
    tom_str t54 = v_chemin_583;
    tom_str_retain(t54);
    tom_arr t55 = v_data_585;
    tom_arr_retain(t55);
    tom_res__unit__ioerror t56 = tom_b_write_file(t54, t55);
    tom_str_release(t54);
    tom_arr_release(t55);
    if (t56.ok && 1) {
        tom_unit v_u_588;
        v_u_588 = t56.value;
        (void)v_u_588;
        /* 1605:13 */
        tom_unit t57 = v_u_588;
        tom_unit v__u_589 = t57;
        /* 1606:13 */
        bool t58 = true;
        tom_arr_release(v_data_585);
        tom_str_release(v_chemin_583);
        tom_release_user__candide__memoire(&(v_m_582));
        return t58;
    } else if (!t56.ok && 1) {
        tom_ioerror v_e_590;
        v_e_590 = t56.error;
        (void)v_e_590;
        /* 1608:13 */
        tom_ioerror t59 = v_e_590;
        tom_ioerror v__e_591 = t59;
        /* 1609:13 */
        bool t60 = false;
        tom_arr_release(v_data_585);
        tom_str_release(v_chemin_583);
        tom_release_user__candide__memoire(&(v_m_582));
        return t60;
    }
    tom_arr_release(v_data_585);
    tom_str_release(v_chemin_583);
    tom_release_user__candide__memoire(&(v_m_582));
    tom_rt_unreachable(1588, 1);
}

/* def memoire_enregistrer — candide.tom:1611 */
static tom_user__candide__memoire tom_u1_tom_f_memoire_enregistrer(tom_user__candide__memoire v_m0_592, uint64_t v_cle_593, int64_t v_coup_594, int64_t v_score_595, int64_t v_prof_596) {
    /* 1612:5 */
    tom_user__candide__memoire t0 = v_m0_592;
    tom_retain_user__candide__memoire(&(t0));
    tom_user__candide__memoire v_m_597 = t0;
    /* 1613:5 */
    tom_user__candide__memoire t1 = v_m_597;
    tom_retain_user__candide__memoire(&(t1));
    uint64_t t2 = v_cle_593;
    int64_t t3 = tom_u1_tom_f_memoire_chercher(t1, t2);
    int64_t v_idx_598 = t3;
    /* 1614:5 */
    int64_t t4 = v_idx_598;
    int64_t t5 = INT64_C(0);
    bool t6 = t4 >= t5;
    if (t6) {
        /* 1615:9 */
        int64_t t7 = v_prof_596;
        tom_arr t8 = v_m_597.profs;
        tom_arr_retain(t8);
        int64_t t9 = v_idx_598;
        int64_t t10 = *(int64_t *)tom_arr_at(t8, t9, 1615, 20);
        tom_arr_release(t8);
        bool t11 = t7 >= t10;
        if (t11) {
            /* 1616:13 */
            int64_t t12 = v_idx_598;
            tom_arr_detach(&(v_m_597.coups));
            int64_t *t13 = (int64_t *)tom_arr_at(v_m_597.coups, t12, 1616, 13);
            int64_t t14 = v_coup_594;
            (*t13) = t14;
            /* 1617:13 */
            int64_t t15 = v_idx_598;
            tom_arr_detach(&(v_m_597.scores));
            int64_t *t16 = (int64_t *)tom_arr_at(v_m_597.scores, t15, 1617, 13);
            int64_t t17 = v_score_595;
            (*t16) = t17;
            /* 1618:13 */
            int64_t t18 = v_idx_598;
            tom_arr_detach(&(v_m_597.profs));
            int64_t *t19 = (int64_t *)tom_arr_at(v_m_597.profs, t18, 1618, 13);
            int64_t t20 = v_prof_596;
            (*t19) = t20;
        }
        /* 1619:9 */
        tom_user__candide__memoire t21 = v_m_597;
        tom_retain_user__candide__memoire(&(t21));
        tom_release_user__candide__memoire(&(v_m_597));
        tom_release_user__candide__memoire(&(v_m0_592));
        return t21;
    }
    /* 1620:5 */
    tom_arr t22 = v_m_597.cles;
    tom_arr_retain(t22);
    int64_t t23 = tom_arr_len(t22);
    tom_arr_release(t22);
    int64_t t24 = INT64_C(32768);
    bool t25 = t23 >= t24;
    if (t25) {
        /* 1622:9 */
        tom_user__candide__memoire t26 = tom_u1_tom_f_memoire_vide();
        tom_user__candide__memoire v_m2_599 = t26;
        /* 1623:9 */
        int64_t t27 = INT64_C(16384);
        int64_t v_i_600 = t27;
        /* 1624:9 */
        tom_arr t28 = v_m_597.cles;
        tom_arr_retain(t28);
        int64_t t29 = tom_arr_len(t28);
        tom_arr_release(t28);
        int64_t v_n_601 = t29;
        /* 1625:9 */
        for (;;) {
            int64_t t30 = v_i_600;
            int64_t t31 = v_n_601;
            bool t32 = t30 < t31;
            if (!t32) break;
            /* 1626:13 */
            tom_arr t33 = v_m_597.cles;
            tom_arr_retain(t33);
            int64_t t34 = v_i_600;
            uint64_t t35 = *(uint64_t *)tom_arr_at(t33, t34, 1626, 49);
            tom_arr_release(t33);
            v_m2_599.cles = tom_arr_push_owned(v_m2_599.cles, &t35);
            /* 1627:13 */
            tom_arr t36 = v_m_597.coups;
            tom_arr_retain(t36);
            int64_t t37 = v_i_600;
            int64_t t38 = *(int64_t *)tom_arr_at(t36, t37, 1627, 50);
            tom_arr_release(t36);
            v_m2_599.coups = tom_arr_push_owned(v_m2_599.coups, &t38);
            /* 1628:13 */
            tom_arr t39 = v_m_597.scores;
            tom_arr_retain(t39);
            int64_t t40 = v_i_600;
            int64_t t41 = *(int64_t *)tom_arr_at(t39, t40, 1628, 52);
            tom_arr_release(t39);
            v_m2_599.scores = tom_arr_push_owned(v_m2_599.scores, &t41);
            /* 1629:13 */
            tom_arr t42 = v_m_597.profs;
            tom_arr_retain(t42);
            int64_t t43 = v_i_600;
            int64_t t44 = *(int64_t *)tom_arr_at(t42, t43, 1629, 50);
            tom_arr_release(t42);
            v_m2_599.profs = tom_arr_push_owned(v_m2_599.profs, &t44);
            /* 1630:13 */
            int64_t t45 = v_i_600;
            int64_t t46 = INT64_C(1);
            int64_t t47 = (t45 + t46);
            v_i_600 = t47;
        }
        /* 1631:9 */
        tom_user__candide__memoire t48 = v_m2_599;
        tom_retain_user__candide__memoire(&(t48));
        tom_release_user__candide__memoire(&(v_m_597));
        v_m_597 = t48;
        tom_release_user__candide__memoire(&(v_m2_599));
    }
    /* 1632:5 */
    uint64_t t49 = v_cle_593;
    v_m_597.cles = tom_arr_push_owned(v_m_597.cles, &t49);
    /* 1633:5 */
    int64_t t50 = v_coup_594;
    v_m_597.coups = tom_arr_push_owned(v_m_597.coups, &t50);
    /* 1634:5 */
    int64_t t51 = v_score_595;
    v_m_597.scores = tom_arr_push_owned(v_m_597.scores, &t51);
    /* 1635:5 */
    int64_t t52 = v_prof_596;
    v_m_597.profs = tom_arr_push_owned(v_m_597.profs, &t52);
    /* 1636:5 */
    tom_user__candide__memoire t53 = v_m_597;
    tom_retain_user__candide__memoire(&(t53));
    tom_release_user__candide__memoire(&(v_m_597));
    tom_release_user__candide__memoire(&(v_m0_592));
    return t53;
    tom_release_user__candide__memoire(&(v_m_597));
    tom_release_user__candide__memoire(&(v_m0_592));
    tom_rt_unreachable(1611, 1);
}

/* def recherche_racine — candide.tom:1639 */
static tom_user__candide__resultat tom_u1_tom_f_recherche_racine(tom_user__candide__contexte v_ctx_602, tom_user__candide__position v_pos_603, int64_t v_profondeur_604, int64_t v_coup_conseil_605) {
    /* 1640:5 */
    tom_user__candide__position t0 = v_pos_603;
    tom_retain_user__candide__position(&(t0));
    tom_arr t1 = tom_u1_tom_f_generer_legaux(t0);
    tom_arr v_coups0_606 = t1;
    /* 1641:5 */
    tom_arr t2 = v_coups0_606;
    tom_arr_retain(t2);
    int64_t t3 = tom_arr_len(t2);
    tom_arr_release(t2);
    int64_t v_n0_607 = t3;
    /* 1642:5 */
    int64_t t4 = v_n0_607;
    int64_t t5 = INT64_C(0);
    bool t6 = t4 == t5;
    if (t6) {
        /* 1643:9 */
        tom_arr t7 = v_pos_603.plateau;
        tom_arr_retain(t7);
        int64_t t8 = v_pos_603.camp;
        bool t9 = tom_u1_tom_f_en_echec(t7, t8);
        if (t9) {
            /* 1644:13 */
            int64_t t10 = INT64_C(0);
            int64_t t11 = INT64_C(100000);
            int64_t t12 = (t10 - t11);
            int64_t t13 = INT64_C(1);
            tom_arr t14 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
            tom_user__candide__resultat t15 = (tom_user__candide__resultat){ .score = t12, .noeuds = t13, .pv = t14 };
            tom_retain_user__candide__resultat(&(t15));
            tom_arr_release(t14);
            tom_arr_release(v_coups0_606);
            tom_release_user__candide__position(&(v_pos_603));
            tom_release_user__candide__contexte(&(v_ctx_602));
            return t15;
        }
        /* 1645:9 */
        int64_t t16 = INT64_C(0);
        int64_t t17 = INT64_C(1);
        tom_arr t18 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
        tom_user__candide__resultat t19 = (tom_user__candide__resultat){ .score = t16, .noeuds = t17, .pv = t18 };
        tom_retain_user__candide__resultat(&(t19));
        tom_arr_release(t18);
        tom_arr_release(v_coups0_606);
        tom_release_user__candide__position(&(v_pos_603));
        tom_release_user__candide__contexte(&(v_ctx_602));
        return t19;
    }
    /* 1646:5 */
    tom_user__candide__position t20 = v_pos_603;
    tom_retain_user__candide__position(&(t20));
    tom_arr t21 = v_coups0_606;
    tom_arr_retain(t21);
    tom_arr t22 = tom_u1_tom_f_trier_coups(t20, t21);
    tom_arr v_coups_608 = t22;
    /* 1648:5 */
    int64_t t23 = v_coup_conseil_605;
    int64_t t24 = INT64_C(0);
    bool t25 = t23 >= t24;
    bool t26 = t25;
    if (t26) {
        tom_arr t27 = v_coups_608;
        tom_arr_retain(t27);
        int64_t t28 = v_coup_conseil_605;
        bool t29 = tom_u1_tom_f_contient_coup(t27, t28);
        t26 = t29;
    }
    if (t26) {
        /* 1649:9 */
        tom_arr t30 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
        tom_arr v_tries_609 = t30;
        /* 1650:9 */
        int64_t t31 = v_coup_conseil_605;
        v_tries_609 = tom_arr_push_owned(v_tries_609, &t31);
        /* 1651:9 */
        int64_t t32 = INT64_C(0);
        int64_t v_a_610 = t32;
        /* 1652:9 */
        for (;;) {
            int64_t t33 = v_a_610;
            int64_t t34 = v_n0_607;
            bool t35 = t33 < t34;
            if (!t35) break;
            /* 1653:13 */
            tom_arr t36 = v_coups_608;
            tom_arr_retain(t36);
            int64_t t37 = v_a_610;
            int64_t t38 = *(int64_t *)tom_arr_at(t36, t37, 1653, 16);
            tom_arr_release(t36);
            int64_t t39 = v_coup_conseil_605;
            bool t40 = t38 != t39;
            if (t40) {
                /* 1654:17 */
                tom_arr t41 = v_coups_608;
                tom_arr_retain(t41);
                int64_t t42 = v_a_610;
                int64_t t43 = *(int64_t *)tom_arr_at(t41, t42, 1654, 48);
                tom_arr_release(t41);
                v_tries_609 = tom_arr_push_owned(v_tries_609, &t43);
            }
            /* 1655:13 */
            int64_t t44 = v_a_610;
            int64_t t45 = INT64_C(1);
            int64_t t46 = (t44 + t45);
            v_a_610 = t46;
        }
        /* 1656:9 */
        tom_arr t47 = v_tries_609;
        tom_arr_retain(t47);
        tom_arr_release(v_coups_608);
        v_coups_608 = t47;
        tom_arr_release(v_tries_609);
    }
    /* 1657:5 */
    int64_t t48 = INT64_C(0);
    int64_t t49 = INT64_C(1000000);
    int64_t t50 = (t48 - t49);
    int64_t v_alpha_611 = t50;
    /* 1658:5 */
    int64_t t51 = INT64_C(1000000);
    int64_t v_beta_612 = t51;
    /* 1659:5 */
    int64_t t52 = INT64_C(0);
    int64_t v_noeuds_613 = t52;
    /* 1660:5 */
    tom_arr t53 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
    tom_arr v_pv_614 = t53;
    /* 1661:5 */
    int64_t t54 = INT64_C(0);
    int64_t v_i_615 = t54;
    /* 1662:5 */
    for (;;) {
        int64_t t55 = v_i_615;
        int64_t t56 = v_n0_607;
        bool t57 = t55 < t56;
        if (!t57) break;
        /* 1663:9 */
        tom_user__candide__position t58 = v_pos_603;
        tom_retain_user__candide__position(&(t58));
        tom_arr t59 = v_coups_608;
        tom_arr_retain(t59);
        int64_t t60 = v_i_615;
        int64_t t61 = *(int64_t *)tom_arr_at(t59, t60, 1663, 34);
        tom_arr_release(t59);
        tom_user__candide__position t62 = tom_u1_tom_f_jouer_coup(t58, t61);
        tom_user__candide__position v_np_616 = t62;
        /* 1664:9 */
        tom_user__candide__contexte t63 = v_ctx_602;
        tom_retain_user__candide__contexte(&(t63));
        tom_user__candide__position t64 = v_np_616;
        tom_retain_user__candide__position(&(t64));
        int64_t t65 = v_profondeur_604;
        int64_t t66 = INT64_C(1);
        int64_t t67 = tom_sub_i64(t65, t66, 1664, 34);
        int64_t t68 = INT64_C(0);
        int64_t t69 = v_beta_612;
        int64_t t70 = (t68 - t69);
        int64_t t71 = INT64_C(0);
        int64_t t72 = v_alpha_611;
        int64_t t73 = (t71 - t72);
        int64_t t74 = INT64_C(1);
        tom_user__candide__resultat t75 = tom_u1_tom_f_negamax(t63, t64, t67, t70, t73, t74);
        tom_user__candide__resultat v_r_617 = t75;
        /* 1665:9 */
        int64_t t76 = v_noeuds_613;
        int64_t t77 = v_r_617.noeuds;
        int64_t t78 = tom_add_i64(t76, t77, 1665, 18);
        v_noeuds_613 = t78;
        /* 1666:9 */
        int64_t t79 = INT64_C(0);
        int64_t t80 = v_r_617.score;
        int64_t t81 = tom_sub_i64(t79, t80, 1666, 18);
        int64_t v_sc_618 = t81;
        /* 1667:9 */
        int64_t t82 = v_sc_618;
        int64_t t83 = v_alpha_611;
        bool t84 = t82 > t83;
        if (t84) {
            /* 1668:13 */
            int64_t t85 = v_sc_618;
            v_alpha_611 = t85;
            /* 1669:13 */
            tom_arr t86 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
            tom_arr_release(v_pv_614);
            v_pv_614 = t86;
            /* 1670:13 */
            tom_arr t87 = v_coups_608;
            tom_arr_retain(t87);
            int64_t t88 = v_i_615;
            int64_t t89 = *(int64_t *)tom_arr_at(t87, t88, 1670, 38);
            tom_arr_release(t87);
            v_pv_614 = tom_arr_push_owned(v_pv_614, &t89);
            /* 1671:13 */
            int64_t t90 = INT64_C(0);
            int64_t v_k_619 = t90;
            /* 1672:13 */
            for (;;) {
                int64_t t91 = v_k_619;
                tom_arr t92 = v_r_617.pv;
                tom_arr_retain(t92);
                int64_t t93 = tom_arr_len(t92);
                tom_arr_release(t92);
                bool t94 = t91 < t93;
                if (!t94) break;
                /* 1673:17 */
                tom_arr t95 = v_r_617.pv;
                tom_arr_retain(t95);
                int64_t t96 = v_k_619;
                int64_t t97 = *(int64_t *)tom_arr_at(t95, t96, 1673, 42);
                tom_arr_release(t95);
                v_pv_614 = tom_arr_push_owned(v_pv_614, &t97);
                /* 1674:17 */
                int64_t t98 = v_k_619;
                int64_t t99 = INT64_C(1);
                int64_t t100 = tom_add_i64(t98, t99, 1674, 21);
                v_k_619 = t100;
            }
        }
        /* 1675:9 */
        int64_t t101 = v_i_615;
        int64_t t102 = INT64_C(1);
        int64_t t103 = (t101 + t102);
        v_i_615 = t103;
        /* 1676:9 */
        int64_t t104 = tom_b_monotonic_ns();
        int64_t t105 = v_ctx_602.echeance_ns;
        bool t106 = t104 > t105;
        if (t106) {
            /* 1677:13 */
            int64_t t107 = v_n0_607;
            v_i_615 = t107;
        }
        tom_release_user__candide__resultat(&(v_r_617));
        tom_release_user__candide__position(&(v_np_616));
    }
    /* 1678:5 */
    int64_t t108 = v_alpha_611;
    int64_t t109 = v_noeuds_613;
    tom_arr t110 = v_pv_614;
    tom_arr_retain(t110);
    tom_user__candide__resultat t111 = (tom_user__candide__resultat){ .score = t108, .noeuds = t109, .pv = t110 };
    tom_retain_user__candide__resultat(&(t111));
    tom_arr_release(t110);
    tom_arr_release(v_pv_614);
    tom_arr_release(v_coups_608);
    tom_arr_release(v_coups0_606);
    tom_release_user__candide__position(&(v_pos_603));
    tom_release_user__candide__contexte(&(v_ctx_602));
    return t111;
    tom_arr_release(v_pv_614);
    tom_arr_release(v_coups_608);
    tom_arr_release(v_coups0_606);
    tom_release_user__candide__position(&(v_pos_603));
    tom_release_user__candide__contexte(&(v_ctx_602));
    tom_rt_unreachable(1639, 1);
}

/* def decouper — candide.tom:1681 */
static tom_arr tom_u1_tom_f_decouper(tom_str v_ligne_620) {
    /* 1682:5 */
    tom_arr t0 = tom_arr_new(INT64_C(0), sizeof(tom_str), tom_arr_retain_str, tom_arr_release_str);
    tom_arr v_mots_621 = t0;
    /* 1683:5 */
    tom_str t1 = v_ligne_620;
    tom_str_retain(t1);
    int64_t t2 = tom_b_byte_len(t1);
    tom_str_release(t1);
    int64_t v_n_622 = t2;
    /* 1684:5 */
    int64_t t3 = INT64_C(0);
    int64_t v_i_623 = t3;
    /* 1685:5 */
    for (;;) {
        int64_t t4 = v_i_623;
        int64_t t5 = v_n_622;
        bool t6 = t4 < t5;
        if (!t6) break;
        /* 1686:9 */
        for (;;) {
            int64_t t7 = v_i_623;
            int64_t t8 = v_n_622;
            bool t9 = t7 < t8;
            bool t10 = t9;
            if (t10) {
                tom_str t11 = v_ligne_620;
                tom_str_retain(t11);
                int64_t t12 = v_i_623;
                int64_t t13 = tom_b_byte_at(t11, t12, 1686, 26);
                tom_str_release(t11);
                int64_t t14 = INT64_C(32);
                bool t15 = t13 == t14;
                bool t16 = t15;
                if (!t16) {
                    tom_str t17 = v_ligne_620;
                    tom_str_retain(t17);
                    int64_t t18 = v_i_623;
                    int64_t t19 = tom_b_byte_at(t17, t18, 1686, 53);
                    tom_str_release(t17);
                    int64_t t20 = INT64_C(9);
                    bool t21 = t19 == t20;
                    t16 = t21;
                }
                t10 = t16;
            }
            if (!t10) break;
            /* 1687:13 */
            int64_t t22 = v_i_623;
            int64_t t23 = INT64_C(1);
            int64_t t24 = (t22 + t23);
            v_i_623 = t24;
        }
        /* 1688:9 */
        int64_t t25 = v_i_623;
        int64_t t26 = v_n_622;
        bool t27 = t25 >= t26;
        if (t27) {
            /* 1689:13 */
            break;
        }
        /* 1690:9 */
        int64_t t28 = v_i_623;
        int64_t v_debut_624 = t28;
        /* 1691:9 */
        for (;;) {
            int64_t t29 = v_i_623;
            int64_t t30 = v_n_622;
            bool t31 = t29 < t30;
            bool t32 = t31;
            if (t32) {
                tom_str t33 = v_ligne_620;
                tom_str_retain(t33);
                int64_t t34 = v_i_623;
                int64_t t35 = tom_b_byte_at(t33, t34, 1691, 25);
                tom_str_release(t33);
                int64_t t36 = INT64_C(32);
                bool t37 = t35 != t36;
                t32 = t37;
            }
            bool t38 = t32;
            if (t38) {
                tom_str t39 = v_ligne_620;
                tom_str_retain(t39);
                int64_t t40 = v_i_623;
                int64_t t41 = tom_b_byte_at(t39, t40, 1691, 53);
                tom_str_release(t39);
                int64_t t42 = INT64_C(9);
                bool t43 = t41 != t42;
                t38 = t43;
            }
            if (!t38) break;
            /* 1692:13 */
            int64_t t44 = v_i_623;
            int64_t t45 = INT64_C(1);
            int64_t t46 = (t44 + t45);
            v_i_623 = t46;
        }
        /* 1693:9 */
        tom_str t47 = v_ligne_620;
        tom_str_retain(t47);
        int64_t t48 = v_debut_624;
        int64_t t49 = v_i_623;
        int64_t t50 = v_debut_624;
        int64_t t51 = (t49 - t50);
        tom_str t52 = tom_u0_tom_f_slice(t47, t48, t51);
        v_mots_621 = tom_arr_push_owned(v_mots_621, &t52);
    }
    /* 1694:5 */
    tom_arr t53 = v_mots_621;
    tom_arr_retain(t53);
    tom_arr_release(v_mots_621);
    tom_str_release(v_ligne_620);
    return t53;
    tom_arr_release(v_mots_621);
    tom_str_release(v_ligne_620);
    tom_rt_unreachable(1681, 1);
}

/* def trouver_mot — candide.tom:1696 */
static int64_t tom_u1_tom_f_trouver_mot(tom_arr v_mots_625, tom_str v_mot_626) {
    /* 1697:5 */
    int64_t t0 = INT64_C(0);
    int64_t v_i_627 = t0;
    /* 1698:5 */
    tom_arr t1 = v_mots_625;
    tom_arr_retain(t1);
    int64_t t2 = tom_arr_len(t1);
    tom_arr_release(t1);
    int64_t v_n_628 = t2;
    /* 1699:5 */
    for (;;) {
        int64_t t3 = v_i_627;
        int64_t t4 = v_n_628;
        bool t5 = t3 < t4;
        if (!t5) break;
        /* 1700:9 */
        tom_arr t6 = v_mots_625;
        tom_arr_retain(t6);
        int64_t t7 = v_i_627;
        tom_str t8 = *(tom_str *)tom_arr_at(t6, t7, 1700, 12);
        tom_str_retain(t8);
        tom_arr_release(t6);
        tom_str t9 = v_mot_626;
        tom_str_retain(t9);
        bool t10 = tom_str_eq(t8, t9);
        tom_str_release(t8);
        tom_str_release(t9);
        if (t10) {
            /* 1701:13 */
            int64_t t11 = v_i_627;
            tom_str_release(v_mot_626);
            tom_arr_release(v_mots_625);
            return t11;
        }
        /* 1702:9 */
        int64_t t12 = v_i_627;
        int64_t t13 = INT64_C(1);
        int64_t t14 = (t12 + t13);
        v_i_627 = t14;
    }
    /* 1703:5 */
    int64_t t15 = -INT64_C(1);
    tom_str_release(v_mot_626);
    tom_arr_release(v_mots_625);
    return t15;
    tom_str_release(v_mot_626);
    tom_arr_release(v_mots_625);
    tom_rt_unreachable(1696, 1);
}

/* def entier_apres — candide.tom:1705 */
static int64_t tom_u1_tom_f_entier_apres(tom_arr v_mots_629, tom_str v_mot_630, int64_t v_defaut_631) {
    /* 1706:5 */
    tom_arr t0 = v_mots_629;
    tom_arr_retain(t0);
    tom_str t1 = v_mot_630;
    tom_str_retain(t1);
    int64_t t2 = tom_u1_tom_f_trouver_mot(t0, t1);
    int64_t v_i_632 = t2;
    /* 1707:5 */
    int64_t t3 = v_i_632;
    int64_t t4 = INT64_C(0);
    bool t5 = t3 < t4;
    bool t6 = t5;
    if (!t6) {
        int64_t t7 = v_i_632;
        int64_t t8 = INT64_C(1);
        int64_t t9 = tom_add_i64(t7, t8, 1707, 17);
        tom_arr t10 = v_mots_629;
        tom_arr_retain(t10);
        int64_t t11 = tom_arr_len(t10);
        tom_arr_release(t10);
        bool t12 = t9 >= t11;
        t6 = t12;
    }
    if (t6) {
        /* 1708:9 */
        int64_t t13 = v_defaut_631;
        tom_str_release(v_mot_630);
        tom_arr_release(v_mots_629);
        return t13;
    }
    /* 1709:5 */
    tom_arr t14 = v_mots_629;
    tom_arr_retain(t14);
    int64_t t15 = v_i_632;
    int64_t t16 = INT64_C(1);
    int64_t t17 = tom_add_i64(t15, t16, 1709, 26);
    tom_str t18 = *(tom_str *)tom_arr_at(t14, t17, 1709, 21);
    tom_str_retain(t18);
    tom_arr_release(t14);
    tom_res__int__parseerror t19 = tom_b_parse_int(t18);
    tom_str_release(t18);
    if (t19.ok && 1) {
        int64_t v_v_633;
        v_v_633 = t19.value;
        (void)v_v_633;
        /* 1711:13 */
        int64_t t20 = v_v_633;
        tom_str_release(v_mot_630);
        tom_arr_release(v_mots_629);
        return t20;
    } else if (!t19.ok && 1) {
        tom_parseerror v_e_634;
        v_e_634 = t19.error;
        (void)v_e_634;
        /* 1713:13 */
        tom_parseerror t21 = v_e_634;
        tom_parseerror v__e_635 = t21;
        /* 1714:13 */
        int64_t t22 = v_defaut_631;
        tom_str_release(v_mot_630);
        tom_arr_release(v_mots_629);
        return t22;
    }
    tom_str_release(v_mot_630);
    tom_arr_release(v_mots_629);
    tom_rt_unreachable(1705, 1);
}

/* def afficher — candide.tom:1716 */
static tom_unit tom_u1_tom_f_afficher(tom_str v_s_636) {
    /* 1717:5 */
    tom_str t0 = v_s_636;
    tom_str_retain(t0);
    tom_str t1 = TOM_STR("\012", 1);
    tom_str t2 = tom_b_concat(t0, t1);
    tom_str_release(t0);
    tom_str_release(t1);
    tom_res__unit__ioerror t3 = tom_b_stdout_write(t2);
    tom_str_release(t2);
    tom_res__unit__ioerror v__r_637 = t3;
    tom_str_release(v_s_636);
    return TOM_UNIT;
}

/* def chemin_livre_defaut — candide.tom:1719 */
static tom_str tom_u1_tom_f_chemin_livre_defaut(void) {
    /* 1720:5 */
    tom_str t0 = TOM_STR("SYBIL_MASTER_book.bin", 21);
    bool t1 = tom_b_path_exists(t0);
    tom_str_release(t0);
    if (t1) {
        /* 1721:9 */
        tom_str t2 = TOM_STR("SYBIL_MASTER_book.bin", 21);
        return t2;
    }
    /* 1722:5 */
    tom_str t3 = TOM_STR("/home/hatch/workspace/user/files/SYBIL_MASTER_book.bin", 54);
    return t3;
    tom_rt_unreachable(1719, 1);
}

/* def charger_livre — candide.tom:1727 */
static tom_arr tom_u1_tom_f_charger_livre(tom_str v_chemin_638) {
    /* 1728:5 */
    tom_str t0 = v_chemin_638;
    tom_str_retain(t0);
    tom_res__arr__uint__ioerror t1 = tom_b_read_file(t0);
    tom_str_release(t0);
    if (t1.ok && 1) {
        tom_arr v_data_639;
        v_data_639 = t1.value;
        tom_arr_retain(v_data_639);
        (void)v_data_639;
        /* 1730:13 */
        tom_arr t2 = v_data_639;
        tom_arr_retain(t2);
        tom_arr_release(v_data_639);
        tom_str_release(v_chemin_638);
        return t2;
        tom_arr_release(v_data_639);
    } else if (!t1.ok && 1) {
        tom_ioerror v_e_640;
        v_e_640 = t1.error;
        (void)v_e_640;
        /* 1732:13 */
        tom_ioerror t3 = v_e_640;
        tom_ioerror v__e_641 = t3;
        /* 1733:13 */
        tom_arr t4 = tom_arr_new(INT64_C(0), sizeof(uint64_t), NULL, NULL);
        tom_str_release(v_chemin_638);
        return t4;
    }    tom_release_res__arr__uint__ioerror(&(t1));

    tom_str_release(v_chemin_638);
    tom_rt_unreachable(1727, 1);
}

/* def score_texte — candide.tom:1735 */
static tom_str tom_u1_tom_f_score_texte(int64_t v_score_642) {
    /* 1736:5 */
    int64_t t0 = v_score_642;
    int64_t t1 = INT64_C(90000);
    bool t2 = t0 > t1;
    if (t2) {
        /* 1737:9 */
        tom_str t3 = TOM_STR("mate ", 5);
        int64_t t4 = INT64_C(100000);
        int64_t t5 = v_score_642;
        int64_t t6 = (t4 - t5);
        int64_t t7 = INT64_C(1);
        int64_t t8 = (t6 + t7);
        int64_t t9 = INT64_C(2);
        int64_t t10 = (t8 / t9);
        tom_str t11 = tom_b_to_string(t10);
        tom_str t12 = tom_b_concat(t3, t11);
        tom_str_release(t3);
        tom_str_release(t11);
        return t12;
    }
    /* 1738:5 */
    int64_t t13 = v_score_642;
    int64_t t14 = INT64_C(0);
    int64_t t15 = INT64_C(90000);
    int64_t t16 = (t14 - t15);
    bool t17 = t13 < t16;
    if (t17) {
        /* 1739:9 */
        tom_str t18 = TOM_STR("mate ", 5);
        int64_t t19 = INT64_C(0);
        int64_t t20 = INT64_C(100000);
        int64_t t21 = v_score_642;
        int64_t t22 = (t20 + t21);
        int64_t t23 = INT64_C(1);
        int64_t t24 = (t22 + t23);
        int64_t t25 = INT64_C(2);
        int64_t t26 = (t24 / t25);
        int64_t t27 = (t19 - t26);
        tom_str t28 = tom_b_to_string(t27);
        tom_str t29 = tom_b_concat(t18, t28);
        tom_str_release(t18);
        tom_str_release(t28);
        return t29;
    }
    /* 1740:5 */
    tom_str t30 = TOM_STR("cp ", 3);
    int64_t t31 = v_score_642;
    tom_str t32 = tom_b_to_string(t31);
    tom_str t33 = tom_b_concat(t30, t32);
    tom_str_release(t30);
    tom_str_release(t32);
    return t33;
    tom_rt_unreachable(1735, 1);
}

/* def pv_texte — candide.tom:1742 */
static tom_str tom_u1_tom_f_pv_texte(tom_arr v_pv_643, tom_user__candide__position v_pos0_644) {
    /* 1743:5 */
    tom_str t0 = TOM_STR("", 0);
    tom_str v_s_645 = t0;
    /* 1744:5 */
    tom_user__candide__position t1 = v_pos0_644;
    tom_retain_user__candide__position(&(t1));
    tom_user__candide__position v_pos_646 = t1;
    /* 1745:5 */
    int64_t t2 = INT64_C(0);
    int64_t v_i_647 = t2;
    /* 1746:5 */
    tom_arr t3 = v_pv_643;
    tom_arr_retain(t3);
    int64_t t4 = tom_arr_len(t3);
    tom_arr_release(t3);
    int64_t v_n_648 = t4;
    /* 1747:5 */
    for (;;) {
        int64_t t5 = v_i_647;
        int64_t t6 = v_n_648;
        bool t7 = t5 < t6;
        if (!t7) break;
        /* 1748:9 */
        int64_t t8 = v_i_647;
        int64_t t9 = INT64_C(0);
        bool t10 = t8 > t9;
        if (t10) {
            /* 1749:13 */
            tom_str t11 = v_s_645;
            tom_str_retain(t11);
            tom_str t12 = TOM_STR(" ", 1);
            tom_str t13 = tom_b_concat(t11, t12);
            tom_str_release(t11);
            tom_str_release(t12);
            tom_str_release(v_s_645);
            v_s_645 = t13;
        }
        /* 1750:9 */
        tom_str t14 = v_s_645;
        tom_str_retain(t14);
        tom_arr t15 = v_pv_643;
        tom_arr_retain(t15);
        int64_t t16 = v_i_647;
        int64_t t17 = *(int64_t *)tom_arr_at(t15, t16, 1750, 34);
        tom_arr_release(t15);
        tom_str t18 = tom_u1_tom_f_coup_texte(t17);
        tom_str t19 = tom_b_concat(t14, t18);
        tom_str_release(t14);
        tom_str_release(t18);
        tom_str_release(v_s_645);
        v_s_645 = t19;
        /* 1751:9 */
        tom_user__candide__position t20 = v_pos_646;
        tom_retain_user__candide__position(&(t20));
        tom_arr t21 = v_pv_643;
        tom_arr_retain(t21);
        int64_t t22 = v_i_647;
        int64_t t23 = *(int64_t *)tom_arr_at(t21, t22, 1751, 31);
        tom_arr_release(t21);
        tom_user__candide__position t24 = tom_u1_tom_f_jouer_coup(t20, t23);
        tom_release_user__candide__position(&(v_pos_646));
        v_pos_646 = t24;
        /* 1752:9 */
        int64_t t25 = v_i_647;
        int64_t t26 = INT64_C(1);
        int64_t t27 = (t25 + t26);
        v_i_647 = t27;
    }
    /* 1753:5 */
    tom_str t28 = v_s_645;
    tom_str_retain(t28);
    tom_release_user__candide__position(&(v_pos_646));
    tom_str_release(v_s_645);
    tom_release_user__candide__position(&(v_pos0_644));
    tom_arr_release(v_pv_643);
    return t28;
    tom_release_user__candide__position(&(v_pos_646));
    tom_str_release(v_s_645);
    tom_release_user__candide__position(&(v_pos0_644));
    tom_arr_release(v_pv_643);
    tom_rt_unreachable(1742, 1);
}

/* def main — candide.tom:1755 */
static int64_t tom_f_main(void) {
    /* 1756:5 */
    tom_str t0 = TOM_STR("Candide 1.0", 11);
    tom_str v_nom_moteur_649 = t0;
    /* 1757:5 */
    int64_t t1 = INT64_C(0);
    int64_t v_memoire_active_650 = t1;
    /* 1758:5 */
    tom_arr t2 = tom_u1_tom_f_polyglot_aleatoires();
    tom_arr v_table_poly_651 = t2;
    /* 1759:5 */
    tom_arr t3 = tom_u1_tom_f_construire_zobrist();
    tom_arr v_zob_652 = t3;
    /* 1760:5 */
    tom_user__candide__position t4 = tom_u1_tom_f_position_initiale();
    tom_user__candide__position v_pos_653 = t4;
    /* 1761:5 */
    tom_arr t5 = tom_arr_new(INT64_C(0), sizeof(uint64_t), NULL, NULL);
    tom_arr v_historique_654 = t5;
    /* 1762:5 */
    tom_str t6 = tom_u1_tom_f_chemin_livre_defaut();
    tom_str v_chemin_livre_655 = t6;
    /* 1763:5 */
    tom_arr t7 = tom_arr_new(INT64_C(0), sizeof(uint64_t), NULL, NULL);
    tom_arr v_livre_656 = t7;
    /* 1764:5 */
    bool t8 = false;
    bool v_livre_charge_657 = t8;
    /* 1765:5 */
    tom_str t9 = TOM_STR("candide_memoire.xp", 18);
    tom_str v_chemin_memoire_658 = t9;
    /* 1766:5 */
    tom_user__candide__memoire t10 = tom_u1_tom_f_memoire_vide();
    tom_user__candide__memoire v_memo_659 = t10;
    /* 1767:5 */
    int64_t t11 = v_memoire_active_650;
    int64_t t12 = INT64_C(1);
    bool t13 = t11 == t12;
    if (t13) {
        /* 1768:9 */
        tom_str t14 = v_chemin_memoire_658;
        tom_str_retain(t14);
        tom_user__candide__memoire t15 = tom_u1_tom_f_memoire_charger(t14);
        tom_release_user__candide__memoire(&(v_memo_659));
        v_memo_659 = t15;
    }
    /* 1769:5 */
    bool t16 = true;
    bool v_boucle_660 = t16;
    /* 1770:5 */
    for (;;) {
        bool t17 = v_boucle_660;
        if (!t17) break;
        /* 1771:9 */
        tom_res__str__ioerror t18 = tom_b_stdin_read_line();
        tom_res__str__ioerror v_ligne_r_661 = t18;
        /* 1772:9 */
        tom_res__str__ioerror t19 = v_ligne_r_661;
        tom_retain_res__str__ioerror(&(t19));
        if (!t19.ok && 1) {
            tom_ioerror v_e_662;
            v_e_662 = t19.error;
            (void)v_e_662;
            /* 1774:17 */
            tom_ioerror t20 = v_e_662;
            tom_ioerror v__e_663 = t20;
            /* 1775:17 */
            int64_t t21 = INT64_C(0);
            tom_release_res__str__ioerror(&(v_ligne_r_661));
            tom_release_user__candide__memoire(&(v_memo_659));
            tom_str_release(v_chemin_memoire_658);
            tom_arr_release(v_livre_656);
            tom_str_release(v_chemin_livre_655);
            tom_arr_release(v_historique_654);
            tom_release_user__candide__position(&(v_pos_653));
            tom_arr_release(v_zob_652);
            tom_arr_release(v_table_poly_651);
            tom_str_release(v_nom_moteur_649);
            return t21;
        } else if (t19.ok && 1) {
            tom_str v_ligne_brute_664;
            v_ligne_brute_664 = t19.value;
            tom_str_retain(v_ligne_brute_664);
            (void)v_ligne_brute_664;
            /* 1777:17 */
            tom_str t22 = v_ligne_brute_664;
            tom_str_retain(t22);
            tom_arr t23 = tom_u1_tom_f_decouper(t22);
            tom_arr v_mots_665 = t23;
            /* 1778:17 */
            tom_arr t24 = v_mots_665;
            tom_arr_retain(t24);
            int64_t t25 = tom_arr_len(t24);
            tom_arr_release(t24);
            int64_t t26 = INT64_C(0);
            bool t27 = t25 == t26;
            if (t27) {
                /* 1779:21 */
                continue;
            }
            /* 1780:17 */
            tom_arr t28 = v_mots_665;
            tom_arr_retain(t28);
            int64_t t29 = INT64_C(0);
            tom_str t30 = *(tom_str *)tom_arr_at(t28, t29, 1780, 27);
            tom_str_retain(t30);
            tom_arr_release(t28);
            tom_str v_cmd_666 = t30;
            /* 1781:17 */
            tom_str t31 = v_cmd_666;
            tom_str_retain(t31);
            tom_str t32 = TOM_STR("quit", 4);
            bool t33 = tom_str_eq(t31, t32);
            tom_str_release(t31);
            tom_str_release(t32);
            if (t33) {
                /* 1782:21 */
                int64_t t34 = INT64_C(0);
                tom_str_release(v_cmd_666);
                tom_arr_release(v_mots_665);
                tom_str_release(v_ligne_brute_664);
                tom_release_res__str__ioerror(&(v_ligne_r_661));
                tom_release_user__candide__memoire(&(v_memo_659));
                tom_str_release(v_chemin_memoire_658);
                tom_arr_release(v_livre_656);
                tom_str_release(v_chemin_livre_655);
                tom_arr_release(v_historique_654);
                tom_release_user__candide__position(&(v_pos_653));
                tom_arr_release(v_zob_652);
                tom_arr_release(v_table_poly_651);
                tom_str_release(v_nom_moteur_649);
                return t34;
            } else {
                tom_str t35 = v_cmd_666;
                tom_str_retain(t35);
                tom_str t36 = TOM_STR("uci", 3);
                bool t37 = tom_str_eq(t35, t36);
                tom_str_release(t35);
                tom_str_release(t36);
                if (t37) {
                    /* 1784:21 */
                    tom_str t38 = TOM_STR("id name ", 8);
                    tom_str t39 = v_nom_moteur_649;
                    tom_str_retain(t39);
                    tom_str t40 = tom_b_concat(t38, t39);
                    tom_str_release(t38);
                    tom_str_release(t39);
                    tom_unit t41 = tom_u1_tom_f_afficher(t40);
                    (void)t41;
                    /* 1785:21 */
                    tom_str t42 = TOM_STR("id author Experience livres seuls (corpus de Thomas)", 52);
                    tom_unit t43 = tom_u1_tom_f_afficher(t42);
                    (void)t43;
                    /* 1786:21 */
                    tom_str t44 = TOM_STR("option name BookPath type string default ", 41);
                    tom_str t45 = v_chemin_livre_655;
                    tom_str_retain(t45);
                    tom_str t46 = tom_b_concat(t44, t45);
                    tom_str_release(t44);
                    tom_str_release(t45);
                    tom_unit t47 = tom_u1_tom_f_afficher(t46);
                    (void)t47;
                    /* 1787:21 */
                    int64_t t48 = v_memoire_active_650;
                    int64_t t49 = INT64_C(1);
                    bool t50 = t48 == t49;
                    if (t50) {
                        /* 1788:25 */
                        tom_str t51 = TOM_STR("option name MemoryPath type string default ", 43);
                        tom_str t52 = v_chemin_memoire_658;
                        tom_str_retain(t52);
                        tom_str t53 = tom_b_concat(t51, t52);
                        tom_str_release(t51);
                        tom_str_release(t52);
                        tom_unit t54 = tom_u1_tom_f_afficher(t53);
                        (void)t54;
                        /* 1789:25 */
                        tom_str t55 = TOM_STR("option name EffacerMemoire type button", 38);
                        tom_unit t56 = tom_u1_tom_f_afficher(t55);
                        (void)t56;
                    }
                    /* 1790:21 */
                    tom_str t57 = TOM_STR("uciok", 5);
                    tom_unit t58 = tom_u1_tom_f_afficher(t57);
                    (void)t58;
                } else {
                    tom_str t59 = v_cmd_666;
                    tom_str_retain(t59);
                    tom_str t60 = TOM_STR("isready", 7);
                    bool t61 = tom_str_eq(t59, t60);
                    tom_str_release(t59);
                    tom_str_release(t60);
                    if (t61) {
                        /* 1792:21 */
                        bool t62 = v_livre_charge_657;
                        bool t63 = !t62;
                        if (t63) {
                            /* 1793:25 */
                            tom_str t64 = v_chemin_livre_655;
                            tom_str_retain(t64);
                            tom_arr t65 = tom_u1_tom_f_charger_livre(t64);
                            tom_arr_release(v_livre_656);
                            v_livre_656 = t65;
                            /* 1794:25 */
                            bool t66 = true;
                            v_livre_charge_657 = t66;
                        }
                        /* 1795:21 */
                        tom_str t67 = TOM_STR("readyok", 7);
                        tom_unit t68 = tom_u1_tom_f_afficher(t67);
                        (void)t68;
                    } else {
                        tom_str t69 = v_cmd_666;
                        tom_str_retain(t69);
                        tom_str t70 = TOM_STR("ucinewgame", 10);
                        bool t71 = tom_str_eq(t69, t70);
                        tom_str_release(t69);
                        tom_str_release(t70);
                        if (t71) {
                            /* 1797:21 */
                            tom_user__candide__position t72 = tom_u1_tom_f_position_initiale();
                            tom_release_user__candide__position(&(v_pos_653));
                            v_pos_653 = t72;
                            /* 1798:21 */
                            tom_arr t73 = tom_arr_new(INT64_C(0), sizeof(uint64_t), NULL, NULL);
                            tom_arr_release(v_historique_654);
                            v_historique_654 = t73;
                        } else {
                            tom_str t74 = v_cmd_666;
                            tom_str_retain(t74);
                            tom_str t75 = TOM_STR("setoption", 9);
                            bool t76 = tom_str_eq(t74, t75);
                            tom_str_release(t74);
                            tom_str_release(t75);
                            if (t76) {
                                /* 1800:21 */
                                tom_arr t77 = v_mots_665;
                                tom_arr_retain(t77);
                                tom_str t78 = TOM_STR("value", 5);
                                int64_t t79 = tom_u1_tom_f_trouver_mot(t77, t78);
                                int64_t v_iv_667 = t79;
                                /* 1801:21 */
                                tom_arr t80 = v_mots_665;
                                tom_arr_retain(t80);
                                tom_str t81 = TOM_STR("BookPath", 8);
                                int64_t t82 = tom_u1_tom_f_trouver_mot(t80, t81);
                                int64_t t83 = INT64_C(0);
                                bool t84 = t82 >= t83;
                                bool t85 = t84;
                                if (t85) {
                                    int64_t t86 = v_iv_667;
                                    int64_t t87 = INT64_C(0);
                                    bool t88 = t86 >= t87;
                                    t85 = t88;
                                }
                                bool t89 = t85;
                                if (t89) {
                                    int64_t t90 = v_iv_667;
                                    int64_t t91 = INT64_C(1);
                                    int64_t t92 = tom_add_i64(t90, t91, 1801, 75);
                                    tom_arr t93 = v_mots_665;
                                    tom_arr_retain(t93);
                                    int64_t t94 = tom_arr_len(t93);
                                    tom_arr_release(t93);
                                    bool t95 = t92 < t94;
                                    t89 = t95;
                                }
                                if (t89) {
                                    /* 1802:25 */
                                    tom_arr t96 = v_mots_665;
                                    tom_arr_retain(t96);
                                    int64_t t97 = v_iv_667;
                                    int64_t t98 = INT64_C(1);
                                    int64_t t99 = tom_add_i64(t97, t98, 1802, 45);
                                    tom_str t100 = *(tom_str *)tom_arr_at(t96, t99, 1802, 40);
                                    tom_str_retain(t100);
                                    tom_arr_release(t96);
                                    tom_str_release(v_chemin_livre_655);
                                    v_chemin_livre_655 = t100;
                                    /* 1803:25 */
                                    tom_str t101 = v_chemin_livre_655;
                                    tom_str_retain(t101);
                                    tom_arr t102 = tom_u1_tom_f_charger_livre(t101);
                                    tom_arr_release(v_livre_656);
                                    v_livre_656 = t102;
                                    /* 1804:25 */
                                    bool t103 = true;
                                    v_livre_charge_657 = t103;
                                }
                                /* 1805:21 */
                                tom_arr t104 = v_mots_665;
                                tom_arr_retain(t104);
                                tom_str t105 = TOM_STR("MemoryPath", 10);
                                int64_t t106 = tom_u1_tom_f_trouver_mot(t104, t105);
                                int64_t t107 = INT64_C(0);
                                bool t108 = t106 >= t107;
                                bool t109 = t108;
                                if (t109) {
                                    int64_t t110 = v_iv_667;
                                    int64_t t111 = INT64_C(0);
                                    bool t112 = t110 >= t111;
                                    t109 = t112;
                                }
                                bool t113 = t109;
                                if (t113) {
                                    int64_t t114 = v_iv_667;
                                    int64_t t115 = INT64_C(1);
                                    int64_t t116 = tom_add_i64(t114, t115, 1805, 77);
                                    tom_arr t117 = v_mots_665;
                                    tom_arr_retain(t117);
                                    int64_t t118 = tom_arr_len(t117);
                                    tom_arr_release(t117);
                                    bool t119 = t116 < t118;
                                    t113 = t119;
                                }
                                if (t113) {
                                    /* 1806:25 */
                                    tom_arr t120 = v_mots_665;
                                    tom_arr_retain(t120);
                                    int64_t t121 = v_iv_667;
                                    int64_t t122 = INT64_C(1);
                                    int64_t t123 = tom_add_i64(t121, t122, 1806, 47);
                                    tom_str t124 = *(tom_str *)tom_arr_at(t120, t123, 1806, 42);
                                    tom_str_retain(t124);
                                    tom_arr_release(t120);
                                    tom_str_release(v_chemin_memoire_658);
                                    v_chemin_memoire_658 = t124;
                                    /* 1807:25 */
                                    int64_t t125 = v_memoire_active_650;
                                    int64_t t126 = INT64_C(1);
                                    bool t127 = t125 == t126;
                                    if (t127) {
                                        /* 1808:29 */
                                        tom_str t128 = v_chemin_memoire_658;
                                        tom_str_retain(t128);
                                        tom_user__candide__memoire t129 = tom_u1_tom_f_memoire_charger(t128);
                                        tom_release_user__candide__memoire(&(v_memo_659));
                                        v_memo_659 = t129;
                                    }
                                }
                                /* 1809:21 */
                                tom_arr t130 = v_mots_665;
                                tom_arr_retain(t130);
                                tom_str t131 = TOM_STR("EffacerMemoire", 14);
                                int64_t t132 = tom_u1_tom_f_trouver_mot(t130, t131);
                                int64_t t133 = INT64_C(0);
                                bool t134 = t132 >= t133;
                                bool t135 = t134;
                                if (t135) {
                                    int64_t t136 = v_memoire_active_650;
                                    int64_t t137 = INT64_C(1);
                                    bool t138 = t136 == t137;
                                    t135 = t138;
                                }
                                if (t135) {
                                    /* 1810:25 */
                                    tom_user__candide__memoire t139 = tom_u1_tom_f_memoire_vide();
                                    tom_release_user__candide__memoire(&(v_memo_659));
                                    v_memo_659 = t139;
                                    /* 1811:25 */
                                    tom_str t140 = v_chemin_memoire_658;
                                    tom_str_retain(t140);
                                    tom_res__unit__ioerror t141 = tom_b_remove_file(t140);
                                    tom_str_release(t140);
                                    tom_res__unit__ioerror v__rm_668 = t141;
                                }
                            } else {
                                tom_str t142 = v_cmd_666;
                                tom_str_retain(t142);
                                tom_str t143 = TOM_STR("position", 8);
                                bool t144 = tom_str_eq(t142, t143);
                                tom_str_release(t142);
                                tom_str_release(t143);
                                if (t144) {
                                    /* 1813:21 */
                                    tom_user__candide__position t145 = tom_u1_tom_f_position_initiale();
                                    tom_user__candide__position v_p_669 = t145;
                                    /* 1814:21 */
                                    int64_t t146 = INT64_C(1);
                                    int64_t v_debut_coups_670 = t146;
                                    /* 1815:21 */
                                    tom_arr t147 = v_mots_665;
                                    tom_arr_retain(t147);
                                    int64_t t148 = tom_arr_len(t147);
                                    tom_arr_release(t147);
                                    int64_t t149 = INT64_C(1);
                                    bool t150 = t148 > t149;
                                    bool t151 = t150;
                                    if (t151) {
                                        tom_arr t152 = v_mots_665;
                                        tom_arr_retain(t152);
                                        int64_t t153 = INT64_C(1);
                                        tom_str t154 = *(tom_str *)tom_arr_at(t152, t153, 1815, 56);
                                        tom_str_retain(t154);
                                        tom_arr_release(t152);
                                        tom_str t155 = TOM_STR("fen", 3);
                                        bool t156 = tom_str_eq(t154, t155);
                                        tom_str_release(t154);
                                        tom_str_release(t155);
                                        t151 = t156;
                                    }
                                    if (t151) {
                                        /* 1816:25 */
                                        tom_str t157 = TOM_STR("", 0);
                                        tom_str v_fen_671 = t157;
                                        /* 1817:25 */
                                        int64_t t158 = INT64_C(2);
                                        int64_t v_j_672 = t158;
                                        /* 1818:25 */
                                        for (;;) {
                                            int64_t t159 = v_j_672;
                                            tom_arr t160 = v_mots_665;
                                            tom_arr_retain(t160);
                                            int64_t t161 = tom_arr_len(t160);
                                            tom_arr_release(t160);
                                            bool t162 = t159 < t161;
                                            bool t163 = t162;
                                            if (t163) {
                                                tom_arr t164 = v_mots_665;
                                                tom_arr_retain(t164);
                                                int64_t t165 = v_j_672;
                                                tom_str t166 = *(tom_str *)tom_arr_at(t164, t165, 1818, 63);
                                                tom_str_retain(t166);
                                                tom_arr_release(t164);
                                                tom_str t167 = TOM_STR("moves", 5);
                                                bool t168 = !tom_str_eq(t166, t167);
                                                tom_str_release(t166);
                                                tom_str_release(t167);
                                                t163 = t168;
                                            }
                                            bool t169 = t163;
                                            if (t169) {
                                                int64_t t170 = v_j_672;
                                                int64_t t171 = INT64_C(8);
                                                bool t172 = t170 < t171;
                                                t169 = t172;
                                            }
                                            if (!t169) break;
                                            /* 1819:29 */
                                            int64_t t173 = v_j_672;
                                            int64_t t174 = INT64_C(2);
                                            bool t175 = t173 > t174;
                                            if (t175) {
                                                /* 1820:33 */
                                                tom_str t176 = v_fen_671;
                                                tom_str_retain(t176);
                                                tom_str t177 = TOM_STR(" ", 1);
                                                tom_str t178 = tom_b_concat(t176, t177);
                                                tom_str_release(t176);
                                                tom_str_release(t177);
                                                tom_str_release(v_fen_671);
                                                v_fen_671 = t178;
                                            }
                                            /* 1821:29 */
                                            tom_str t179 = v_fen_671;
                                            tom_str_retain(t179);
                                            tom_arr t180 = v_mots_665;
                                            tom_arr_retain(t180);
                                            int64_t t181 = v_j_672;
                                            tom_str t182 = *(tom_str *)tom_arr_at(t180, t181, 1821, 47);
                                            tom_str_retain(t182);
                                            tom_arr_release(t180);
                                            tom_str t183 = tom_b_concat(t179, t182);
                                            tom_str_release(t179);
                                            tom_str_release(t182);
                                            tom_str_release(v_fen_671);
                                            v_fen_671 = t183;
                                            /* 1822:29 */
                                            int64_t t184 = v_j_672;
                                            int64_t t185 = INT64_C(1);
                                            int64_t t186 = (t184 + t185);
                                            v_j_672 = t186;
                                        }
                                        /* 1823:25 */
                                        tom_str t187 = v_fen_671;
                                        tom_str_retain(t187);
                                        tom_user__candide__position t188 = tom_u1_tom_f_analyser_fen(t187);
                                        tom_release_user__candide__position(&(v_p_669));
                                        v_p_669 = t188;
                                        /* 1824:25 */
                                        int64_t t189 = v_j_672;
                                        v_debut_coups_670 = t189;
                                        tom_str_release(v_fen_671);
                                    }
                                    /* 1825:21 */
                                    tom_arr t190 = v_mots_665;
                                    tom_arr_retain(t190);
                                    tom_str t191 = TOM_STR("moves", 5);
                                    int64_t t192 = tom_u1_tom_f_trouver_mot(t190, t191);
                                    int64_t v_im_673 = t192;
                                    /* 1826:21 */
                                    tom_arr t193 = tom_arr_new(INT64_C(0), sizeof(uint64_t), NULL, NULL);
                                    tom_arr v_hist_674 = t193;
                                    /* 1827:21 */
                                    int64_t t194 = v_im_673;
                                    int64_t t195 = INT64_C(0);
                                    bool t196 = t194 >= t195;
                                    if (t196) {
                                        /* 1828:25 */
                                        int64_t t197 = v_im_673;
                                        int64_t t198 = INT64_C(1);
                                        int64_t t199 = tom_add_i64(t197, t198, 1828, 38);
                                        int64_t v_j2_675 = t199;
                                        /* 1829:25 */
                                        for (;;) {
                                            int64_t t200 = v_j2_675;
                                            tom_arr t201 = v_mots_665;
                                            tom_arr_retain(t201);
                                            int64_t t202 = tom_arr_len(t201);
                                            tom_arr_release(t201);
                                            bool t203 = t200 < t202;
                                            if (!t203) break;
                                            /* 1830:29 */
                                            tom_user__candide__position t204 = v_p_669;
                                            tom_retain_user__candide__position(&(t204));
                                            tom_arr t205 = v_zob_652;
                                            tom_arr_retain(t205);
                                            uint64_t t206 = tom_u1_tom_f_cle_position(t204, t205);
                                            v_hist_674 = tom_arr_push_owned(v_hist_674, &t206);
                                            /* 1831:29 */
                                            tom_user__candide__position t207 = v_p_669;
                                            tom_retain_user__candide__position(&(t207));
                                            tom_arr t208 = v_mots_665;
                                            tom_arr_retain(t208);
                                            int64_t t209 = v_j2_675;
                                            tom_str t210 = *(tom_str *)tom_arr_at(t208, t209, 1831, 60);
                                            tom_str_retain(t210);
                                            tom_arr_release(t208);
                                            int64_t t211 = tom_u1_tom_f_analyser_coup_texte(t207, t210);
                                            int64_t v_m_676 = t211;
                                            /* 1832:29 */
                                            int64_t t212 = v_m_676;
                                            int64_t t213 = INT64_C(0);
                                            bool t214 = t212 < t213;
                                            if (t214) {
                                                /* 1833:33 */
                                                break;
                                            }
                                            /* 1834:29 */
                                            tom_user__candide__position t215 = v_p_669;
                                            tom_retain_user__candide__position(&(t215));
                                            int64_t t216 = v_m_676;
                                            tom_user__candide__position t217 = tom_u1_tom_f_jouer_coup(t215, t216);
                                            tom_release_user__candide__position(&(v_p_669));
                                            v_p_669 = t217;
                                            /* 1835:29 */
                                            int64_t t218 = v_j2_675;
                                            int64_t t219 = INT64_C(1);
                                            int64_t t220 = tom_add_i64(t218, t219, 1835, 34);
                                            v_j2_675 = t220;
                                        }
                                    } else {
                                        /* 1837:25 */
                                        int64_t t221 = v_debut_coups_670;
                                        int64_t v__dc_677 = t221;
                                    }
                                    /* 1838:21 */
                                    tom_user__candide__position t222 = v_p_669;
                                    tom_retain_user__candide__position(&(t222));
                                    tom_release_user__candide__position(&(v_pos_653));
                                    v_pos_653 = t222;
                                    /* 1839:21 */
                                    tom_arr t223 = v_hist_674;
                                    tom_arr_retain(t223);
                                    tom_arr_release(v_historique_654);
                                    v_historique_654 = t223;
                                    tom_arr_release(v_hist_674);
                                    tom_release_user__candide__position(&(v_p_669));
                                } else {
                                    tom_str t224 = v_cmd_666;
                                    tom_str_retain(t224);
                                    tom_str t225 = TOM_STR("d", 1);
                                    bool t226 = tom_str_eq(t224, t225);
                                    tom_str_release(t224);
                                    tom_str_release(t225);
                                    if (t226) {
                                        /* 1841:21 */
                                        tom_user__candide__position t227 = v_pos_653;
                                        tom_retain_user__candide__position(&(t227));
                                        tom_str t228 = tom_u1_tom_f_position_texte(t227);
                                        tom_unit t229 = tom_u1_tom_f_afficher(t228);
                                        (void)t229;
                                    } else {
                                        tom_str t230 = v_cmd_666;
                                        tom_str_retain(t230);
                                        tom_str t231 = TOM_STR("eval", 4);
                                        bool t232 = tom_str_eq(t230, t231);
                                        tom_str_release(t230);
                                        tom_str_release(t231);
                                        if (t232) {
                                            /* 1843:21 */
                                            tom_str t233 = TOM_STR("eval ", 5);
                                            tom_user__candide__position t234 = v_pos_653;
                                            tom_retain_user__candide__position(&(t234));
                                            int64_t t235 = tom_u1_tom_f_evaluer(t234);
                                            tom_str t236 = tom_b_to_string(t235);
                                            tom_str t237 = tom_b_concat(t233, t236);
                                            tom_str_release(t233);
                                            tom_str_release(t236);
                                            tom_unit t238 = tom_u1_tom_f_afficher(t237);
                                            (void)t238;
                                        } else {
                                            tom_str t239 = v_cmd_666;
                                            tom_str_retain(t239);
                                            tom_str t240 = TOM_STR("perft", 5);
                                            bool t241 = tom_str_eq(t239, t240);
                                            tom_str_release(t239);
                                            tom_str_release(t240);
                                            if (t241) {
                                                /* 1845:21 */
                                                tom_arr t242 = v_mots_665;
                                                tom_arr_retain(t242);
                                                tom_str t243 = TOM_STR("perft", 5);
                                                int64_t t244 = INT64_C(3);
                                                int64_t t245 = tom_u1_tom_f_entier_apres(t242, t243, t244);
                                                int64_t v_prof_678 = t245;
                                                /* 1846:21 */
                                                int64_t t246 = tom_b_monotonic_ns();
                                                int64_t v_t0_679 = t246;
                                                /* 1847:21 */
                                                tom_user__candide__position t247 = v_pos_653;
                                                tom_retain_user__candide__position(&(t247));
                                                int64_t t248 = v_prof_678;
                                                int64_t t249 = tom_u1_tom_f_perft(t247, t248);
                                                int64_t v_total_680 = t249;
                                                /* 1848:21 */
                                                int64_t t250 = tom_b_monotonic_ns();
                                                int64_t v_t1_681 = t250;
                                                /* 1849:21 */
                                                tom_str t251 = TOM_STR("perft ", 6);
                                                int64_t t252 = v_prof_678;
                                                tom_str t253 = tom_b_to_string(t252);
                                                tom_str t254 = TOM_STR(" = ", 3);
                                                int64_t t255 = v_total_680;
                                                tom_str t256 = tom_b_to_string(t255);
                                                tom_str t257 = tom_b_concat(t254, t256);
                                                tom_str_release(t254);
                                                tom_str_release(t256);
                                                tom_str t258 = tom_b_concat(t253, t257);
                                                tom_str_release(t253);
                                                tom_str_release(t257);
                                                tom_str t259 = tom_b_concat(t251, t258);
                                                tom_str_release(t251);
                                                tom_str_release(t258);
                                                tom_unit t260 = tom_u1_tom_f_afficher(t259);
                                                (void)t260;
                                                /* 1850:21 */
                                                tom_str t261 = TOM_STR("temps_ms ", 9);
                                                int64_t t262 = v_t1_681;
                                                int64_t t263 = v_t0_679;
                                                int64_t t264 = tom_sub_i64(t262, t263, 1850, 60);
                                                int64_t t265 = INT64_C(1000000);
                                                int64_t t266 = (t264 / t265);
                                                tom_str t267 = tom_b_to_string(t266);
                                                tom_str t268 = tom_b_concat(t261, t267);
                                                tom_str_release(t261);
                                                tom_str_release(t267);
                                                tom_unit t269 = tom_u1_tom_f_afficher(t268);
                                                (void)t269;
                                            } else {
                                                tom_str t270 = v_cmd_666;
                                                tom_str_retain(t270);
                                                tom_str t271 = TOM_STR("book", 4);
                                                bool t272 = tom_str_eq(t270, t271);
                                                tom_str_release(t270);
                                                tom_str_release(t271);
                                                if (t272) {
                                                    /* 1852:21 */
                                                    bool t273 = v_livre_charge_657;
                                                    bool t274 = !t273;
                                                    if (t274) {
                                                        /* 1853:25 */
                                                        tom_str t275 = v_chemin_livre_655;
                                                        tom_str_retain(t275);
                                                        tom_arr t276 = tom_u1_tom_f_charger_livre(t275);
                                                        tom_arr_release(v_livre_656);
                                                        v_livre_656 = t276;
                                                        /* 1854:25 */
                                                        bool t277 = true;
                                                        v_livre_charge_657 = t277;
                                                    }
                                                    /* 1855:21 */
                                                    tom_user__candide__position t278 = v_pos_653;
                                                    tom_retain_user__candide__position(&(t278));
                                                    tom_arr t279 = v_livre_656;
                                                    tom_arr_retain(t279);
                                                    tom_arr t280 = v_table_poly_651;
                                                    tom_arr_retain(t280);
                                                    int64_t t281 = tom_u1_tom_f_coup_du_livre(t278, t279, t280);
                                                    int64_t v_mb_682 = t281;
                                                    /* 1856:21 */
                                                    int64_t t282 = v_mb_682;
                                                    int64_t t283 = INT64_C(0);
                                                    bool t284 = t282 >= t283;
                                                    if (t284) {
                                                        /* 1857:25 */
                                                        tom_str t285 = TOM_STR("bookmove ", 9);
                                                        int64_t t286 = v_mb_682;
                                                        tom_str t287 = tom_u1_tom_f_coup_texte(t286);
                                                        tom_str t288 = tom_b_concat(t285, t287);
                                                        tom_str_release(t285);
                                                        tom_str_release(t287);
                                                        tom_unit t289 = tom_u1_tom_f_afficher(t288);
                                                        (void)t289;
                                                    } else {
                                                        /* 1859:25 */
                                                        tom_str t290 = TOM_STR("bookmove (aucun)", 16);
                                                        tom_unit t291 = tom_u1_tom_f_afficher(t290);
                                                        (void)t291;
                                                    }
                                                } else {
                                                    tom_str t292 = v_cmd_666;
                                                    tom_str_retain(t292);
                                                    tom_str t293 = TOM_STR("xpinfo", 6);
                                                    bool t294 = tom_str_eq(t292, t293);
                                                    tom_str_release(t292);
                                                    tom_str_release(t293);
                                                    if (t294) {
                                                        /* 1861:21 */
                                                        tom_str t295 = TOM_STR("experience ", 11);
                                                        tom_arr t296 = v_memo_659.cles;
                                                        tom_arr_retain(t296);
                                                        int64_t t297 = tom_arr_len(t296);
                                                        tom_arr_release(t296);
                                                        tom_str t298 = tom_b_to_string(t297);
                                                        tom_str t299 = TOM_STR(" positions", 10);
                                                        tom_str t300 = tom_b_concat(t298, t299);
                                                        tom_str_release(t298);
                                                        tom_str_release(t299);
                                                        tom_str t301 = tom_b_concat(t295, t300);
                                                        tom_str_release(t295);
                                                        tom_str_release(t300);
                                                        tom_unit t302 = tom_u1_tom_f_afficher(t301);
                                                        (void)t302;
                                                    } else {
                                                        tom_str t303 = v_cmd_666;
                                                        tom_str_retain(t303);
                                                        tom_str t304 = TOM_STR("go", 2);
                                                        bool t305 = tom_str_eq(t303, t304);
                                                        tom_str_release(t303);
                                                        tom_str_release(t304);
                                                        if (t305) {
                                                            /* 1863:21 */
                                                            tom_arr t306 = v_mots_665;
                                                            tom_arr_retain(t306);
                                                            tom_str t307 = TOM_STR("perft", 5);
                                                            int64_t t308 = tom_u1_tom_f_trouver_mot(t306, t307);
                                                            int64_t v_ipf_683 = t308;
                                                            /* 1864:21 */
                                                            int64_t t309 = v_ipf_683;
                                                            int64_t t310 = INT64_C(0);
                                                            bool t311 = t309 >= t310;
                                                            if (t311) {
                                                                /* 1865:25 */
                                                                tom_arr t312 = v_mots_665;
                                                                tom_arr_retain(t312);
                                                                tom_str t313 = TOM_STR("perft", 5);
                                                                int64_t t314 = INT64_C(3);
                                                                int64_t t315 = tom_u1_tom_f_entier_apres(t312, t313, t314);
                                                                int64_t v_prof2_684 = t315;
                                                                /* 1866:25 */
                                                                tom_str t316 = TOM_STR("perft ", 6);
                                                                int64_t t317 = v_prof2_684;
                                                                tom_str t318 = tom_b_to_string(t317);
                                                                tom_str t319 = TOM_STR(" = ", 3);
                                                                tom_user__candide__position t320 = v_pos_653;
                                                                tom_retain_user__candide__position(&(t320));
                                                                int64_t t321 = v_prof2_684;
                                                                int64_t t322 = tom_u1_tom_f_perft(t320, t321);
                                                                tom_str t323 = tom_b_to_string(t322);
                                                                tom_str t324 = tom_b_concat(t319, t323);
                                                                tom_str_release(t319);
                                                                tom_str_release(t323);
                                                                tom_str t325 = tom_b_concat(t318, t324);
                                                                tom_str_release(t318);
                                                                tom_str_release(t324);
                                                                tom_str t326 = tom_b_concat(t316, t325);
                                                                tom_str_release(t316);
                                                                tom_str_release(t325);
                                                                tom_unit t327 = tom_u1_tom_f_afficher(t326);
                                                                (void)t327;
                                                                /* 1867:25 */
                                                                continue;
                                                            }
                                                            /* 1868:21 */
                                                            bool t328 = v_livre_charge_657;
                                                            bool t329 = !t328;
                                                            if (t329) {
                                                                /* 1869:25 */
                                                                tom_str t330 = v_chemin_livre_655;
                                                                tom_str_retain(t330);
                                                                tom_arr t331 = tom_u1_tom_f_charger_livre(t330);
                                                                tom_arr_release(v_livre_656);
                                                                v_livre_656 = t331;
                                                                /* 1870:25 */
                                                                bool t332 = true;
                                                                v_livre_charge_657 = t332;
                                                            }
                                                            /* 1872:21 */
                                                            tom_user__candide__position t333 = v_pos_653;
                                                            tom_retain_user__candide__position(&(t333));
                                                            tom_arr t334 = v_livre_656;
                                                            tom_arr_retain(t334);
                                                            tom_arr t335 = v_table_poly_651;
                                                            tom_arr_retain(t335);
                                                            int64_t t336 = tom_u1_tom_f_coup_du_livre(t333, t334, t335);
                                                            int64_t v_mb2_685 = t336;
                                                            /* 1873:21 */
                                                            int64_t t337 = v_mb2_685;
                                                            int64_t t338 = INT64_C(0);
                                                            bool t339 = t337 >= t338;
                                                            if (t339) {
                                                                /* 1874:25 */
                                                                tom_str t340 = TOM_STR("bestmove ", 9);
                                                                int64_t t341 = v_mb2_685;
                                                                tom_str t342 = tom_u1_tom_f_coup_texte(t341);
                                                                tom_str t343 = tom_b_concat(t340, t342);
                                                                tom_str_release(t340);
                                                                tom_str_release(t342);
                                                                tom_unit t344 = tom_u1_tom_f_afficher(t343);
                                                                (void)t344;
                                                                /* 1875:25 */
                                                                continue;
                                                            }
                                                            /* 1876:21 */
                                                            tom_arr t345 = v_mots_665;
                                                            tom_arr_retain(t345);
                                                            tom_str t346 = TOM_STR("depth", 5);
                                                            int64_t t347 = INT64_C(64);
                                                            int64_t t348 = tom_u1_tom_f_entier_apres(t345, t346, t347);
                                                            int64_t v_prof_max_686 = t348;
                                                            /* 1877:21 */
                                                            tom_arr t349 = v_mots_665;
                                                            tom_arr_retain(t349);
                                                            tom_str t350 = TOM_STR("nodes", 5);
                                                            int64_t t351 = INT64_C(0);
                                                            int64_t t352 = tom_u1_tom_f_entier_apres(t349, t350, t351);
                                                            int64_t v_noeuds_max_687 = t352;
                                                            /* 1878:21 */
                                                            tom_arr t353 = v_mots_665;
                                                            tom_arr_retain(t353);
                                                            tom_str t354 = TOM_STR("movetime", 8);
                                                            int64_t t355 = INT64_C(0);
                                                            int64_t t356 = tom_u1_tom_f_entier_apres(t353, t354, t355);
                                                            int64_t v_movetime_688 = t356;
                                                            /* 1879:21 */
                                                            tom_arr t357 = v_mots_665;
                                                            tom_arr_retain(t357);
                                                            tom_str t358 = TOM_STR("infinite", 8);
                                                            int64_t t359 = tom_u1_tom_f_trouver_mot(t357, t358);
                                                            int64_t t360 = INT64_C(0);
                                                            bool t361 = t359 >= t360;
                                                            bool v_infini_689 = t361;
                                                            /* 1880:21 */
                                                            int64_t t362 = INT64_C(1000);
                                                            int64_t v_budget_ms_690 = t362;
                                                            /* 1881:21 */
                                                            int64_t t363 = v_movetime_688;
                                                            int64_t t364 = INT64_C(0);
                                                            bool t365 = t363 > t364;
                                                            if (t365) {
                                                                /* 1882:25 */
                                                                int64_t t366 = v_movetime_688;
                                                                v_budget_ms_690 = t366;
                                                            }
                                                            /* 1883:21 */
                                                            tom_arr t367 = v_mots_665;
                                                            tom_arr_retain(t367);
                                                            tom_str t368 = TOM_STR("wtime", 5);
                                                            int64_t t369 = INT64_C(0);
                                                            int64_t t370 = tom_u1_tom_f_entier_apres(t367, t368, t369);
                                                            int64_t v_mon_temps_691 = t370;
                                                            /* 1884:21 */
                                                            tom_arr t371 = v_mots_665;
                                                            tom_arr_retain(t371);
                                                            tom_str t372 = TOM_STR("btime", 5);
                                                            int64_t t373 = INT64_C(0);
                                                            int64_t t374 = tom_u1_tom_f_entier_apres(t371, t372, t373);
                                                            int64_t v_temps_adv_692 = t374;
                                                            /* 1885:21 */
                                                            tom_arr t375 = v_mots_665;
                                                            tom_arr_retain(t375);
                                                            tom_str t376 = TOM_STR("winc", 4);
                                                            int64_t t377 = INT64_C(0);
                                                            int64_t t378 = tom_u1_tom_f_entier_apres(t375, t376, t377);
                                                            int64_t v_mon_inc_693 = t378;
                                                            /* 1886:21 */
                                                            tom_arr t379 = v_mots_665;
                                                            tom_arr_retain(t379);
                                                            tom_str t380 = TOM_STR("binc", 4);
                                                            int64_t t381 = INT64_C(0);
                                                            int64_t t382 = tom_u1_tom_f_entier_apres(t379, t380, t381);
                                                            int64_t v_inc_adv_694 = t382;
                                                            /* 1887:21 */
                                                            int64_t t383 = v_mon_temps_691;
                                                            int64_t t384 = INT64_C(0);
                                                            bool t385 = t383 > t384;
                                                            bool t386 = t385;
                                                            if (!t386) {
                                                                int64_t t387 = v_temps_adv_692;
                                                                int64_t t388 = INT64_C(0);
                                                                bool t389 = t387 > t388;
                                                                t386 = t389;
                                                            }
                                                            if (t386) {
                                                                /* 1888:25 */
                                                                int64_t t390 = v_mon_temps_691;
                                                                int64_t v_reste_695 = t390;
                                                                /* 1889:25 */
                                                                int64_t t391 = v_mon_inc_693;
                                                                int64_t v_inc_696 = t391;
                                                                /* 1890:25 */
                                                                int64_t t392 = v_pos_653.camp;
                                                                int64_t t393 = INT64_C(1);
                                                                bool t394 = t392 == t393;
                                                                if (t394) {
                                                                    /* 1891:29 */
                                                                    int64_t t395 = v_temps_adv_692;
                                                                    v_reste_695 = t395;
                                                                    /* 1892:29 */
                                                                    int64_t t396 = v_inc_adv_694;
                                                                    v_inc_696 = t396;
                                                                }
                                                                /* 1893:25 */
                                                                int64_t t397 = v_reste_695;
                                                                int64_t t398 = INT64_C(20);
                                                                int64_t t399 = (t397 / t398);
                                                                int64_t t400 = v_inc_696;
                                                                int64_t t401 = INT64_C(2);
                                                                int64_t t402 = (t400 / t401);
                                                                int64_t t403 = (t399 + t402);
                                                                v_budget_ms_690 = t403;
                                                                /* 1894:25 */
                                                                int64_t t404 = v_budget_ms_690;
                                                                int64_t t405 = INT64_C(10);
                                                                bool t406 = t404 < t405;
                                                                if (t406) {
                                                                    /* 1895:29 */
                                                                    int64_t t407 = INT64_C(10);
                                                                    v_budget_ms_690 = t407;
                                                                }
                                                                /* 1896:25 */
                                                                int64_t t408 = v_budget_ms_690;
                                                                int64_t t409 = v_reste_695;
                                                                int64_t t410 = INT64_C(50);
                                                                int64_t t411 = tom_sub_i64(t409, t410, 1896, 40);
                                                                bool t412 = t408 > t411;
                                                                bool t413 = t412;
                                                                if (t413) {
                                                                    int64_t t414 = v_reste_695;
                                                                    int64_t t415 = INT64_C(60);
                                                                    bool t416 = t414 > t415;
                                                                    t413 = t416;
                                                                }
                                                                if (t413) {
                                                                    /* 1897:29 */
                                                                    int64_t t417 = v_reste_695;
                                                                    int64_t t418 = INT64_C(50);
                                                                    int64_t t419 = (t417 - t418);
                                                                    v_budget_ms_690 = t419;
                                                                }
                                                            }
                                                            /* 1898:21 */
                                                            bool t420 = v_infini_689;
                                                            if (t420) {
                                                                /* 1899:25 */
                                                                int64_t t421 = INT64_C(600000);
                                                                v_budget_ms_690 = t421;
                                                            }
                                                            /* 1900:21 */
                                                            int64_t t422 = tom_b_monotonic_ns();
                                                            int64_t t423 = v_budget_ms_690;
                                                            int64_t t424 = INT64_C(1000000);
                                                            int64_t t425 = tom_mul_i64(t423, t424, 1900, 53);
                                                            int64_t t426 = tom_add_i64(t422, t425, 1900, 36);
                                                            int64_t v_echeance_697 = t426;
                                                            /* 1901:21 */
                                                            tom_arr t427 = v_zob_652;
                                                            tom_arr_retain(t427);
                                                            tom_arr t428 = v_historique_654;
                                                            tom_arr_retain(t428);
                                                            int64_t t429 = v_echeance_697;
                                                            int64_t t430 = v_noeuds_max_687;
                                                            tom_user__candide__contexte t431 = (tom_user__candide__contexte){ .zobrist = t427, .historique = t428, .echeance_ns = t429, .noeuds_max = t430 };
                                                            tom_retain_user__candide__contexte(&(t431));
                                                            tom_arr_release(t427);
                                                            tom_arr_release(t428);
                                                            tom_user__candide__contexte v_ctx_698 = t431;
                                                            /* 1903:21 */
                                                            int64_t t432 = -INT64_C(1);
                                                            int64_t v_conseil_699 = t432;
                                                            /* 1904:21 */
                                                            int64_t t433 = v_memoire_active_650;
                                                            int64_t t434 = INT64_C(1);
                                                            bool t435 = t433 == t434;
                                                            if (t435) {
                                                                /* 1905:25 */
                                                                tom_user__candide__memoire t436 = v_memo_659;
                                                                tom_retain_user__candide__memoire(&(t436));
                                                                tom_user__candide__position t437 = v_pos_653;
                                                                tom_retain_user__candide__position(&(t437));
                                                                tom_arr t438 = v_zob_652;
                                                                tom_arr_retain(t438);
                                                                uint64_t t439 = tom_u1_tom_f_cle_position(t437, t438);
                                                                int64_t t440 = tom_u1_tom_f_memoire_chercher(t436, t439);
                                                                int64_t v_idx_700 = t440;
                                                                /* 1906:25 */
                                                                int64_t t441 = v_idx_700;
                                                                int64_t t442 = INT64_C(0);
                                                                bool t443 = t441 >= t442;
                                                                if (t443) {
                                                                    /* 1907:29 */
                                                                    tom_arr t444 = v_memo_659.coups;
                                                                    tom_arr_retain(t444);
                                                                    int64_t t445 = v_idx_700;
                                                                    int64_t t446 = *(int64_t *)tom_arr_at(t444, t445, 1907, 39);
                                                                    tom_arr_release(t444);
                                                                    v_conseil_699 = t446;
                                                                }
                                                            }
                                                            /* 1908:21 */
                                                            int64_t t447 = INT64_C(0);
                                                            int64_t t448 = INT64_C(0);
                                                            tom_arr t449 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
                                                            tom_user__candide__resultat t450 = (tom_user__candide__resultat){ .score = t447, .noeuds = t448, .pv = t449 };
                                                            tom_retain_user__candide__resultat(&(t450));
                                                            tom_arr_release(t449);
                                                            tom_user__candide__resultat v_meilleur_res_701 = t450;
                                                            /* 1909:21 */
                                                            int64_t t451 = INT64_C(1);
                                                            int64_t v_prof_702 = t451;
                                                            /* 1910:21 */
                                                            int64_t t452 = INT64_C(0);
                                                            int64_t v_total_noeuds_703 = t452;
                                                            /* 1911:21 */
                                                            bool t453 = true;
                                                            bool v_approfondir_704 = t453;
                                                            /* 1912:21 */
                                                            for (;;) {
                                                                bool t454 = v_approfondir_704;
                                                                if (!t454) break;
                                                                /* 1913:25 */
                                                                int64_t t455 = v_prof_702;
                                                                int64_t t456 = v_prof_max_686;
                                                                bool t457 = t455 > t456;
                                                                if (t457) {
                                                                    /* 1914:29 */
                                                                    break;
                                                                }
                                                                /* 1915:25 */
                                                                tom_user__candide__contexte t458 = v_ctx_698;
                                                                tom_retain_user__candide__contexte(&(t458));
                                                                tom_user__candide__position t459 = v_pos_653;
                                                                tom_retain_user__candide__position(&(t459));
                                                                int64_t t460 = v_prof_702;
                                                                int64_t t461 = v_conseil_699;
                                                                tom_user__candide__resultat t462 = tom_u1_tom_f_recherche_racine(t458, t459, t460, t461);
                                                                tom_user__candide__resultat v_r_705 = t462;
                                                                /* 1916:25 */
                                                                int64_t t463 = v_total_noeuds_703;
                                                                int64_t t464 = v_r_705.noeuds;
                                                                int64_t t465 = tom_add_i64(t463, t464, 1916, 40);
                                                                v_total_noeuds_703 = t465;
                                                                /* 1917:25 */
                                                                tom_arr t466 = v_r_705.pv;
                                                                tom_arr_retain(t466);
                                                                int64_t t467 = tom_arr_len(t466);
                                                                tom_arr_release(t466);
                                                                int64_t t468 = INT64_C(0);
                                                                bool t469 = t467 > t468;
                                                                if (t469) {
                                                                    /* 1918:29 */
                                                                    tom_user__candide__resultat t470 = v_r_705;
                                                                    tom_retain_user__candide__resultat(&(t470));
                                                                    tom_release_user__candide__resultat(&(v_meilleur_res_701));
                                                                    v_meilleur_res_701 = t470;
                                                                    /* 1919:29 */
                                                                    tom_str t471 = TOM_STR("info depth ", 11);
                                                                    int64_t t472 = v_prof_702;
                                                                    tom_str t473 = tom_b_to_string(t472);
                                                                    tom_str t474 = TOM_STR(" score ", 7);
                                                                    int64_t t475 = v_r_705.score;
                                                                    tom_str t476 = tom_u1_tom_f_score_texte(t475);
                                                                    tom_str t477 = TOM_STR(" nodes ", 7);
                                                                    int64_t t478 = v_total_noeuds_703;
                                                                    tom_str t479 = tom_b_to_string(t478);
                                                                    tom_str t480 = TOM_STR(" pv ", 4);
                                                                    tom_arr t481 = v_r_705.pv;
                                                                    tom_arr_retain(t481);
                                                                    tom_user__candide__position t482 = v_pos_653;
                                                                    tom_retain_user__candide__position(&(t482));
                                                                    tom_str t483 = tom_u1_tom_f_pv_texte(t481, t482);
                                                                    tom_str t484 = tom_b_concat(t480, t483);
                                                                    tom_str_release(t480);
                                                                    tom_str_release(t483);
                                                                    tom_str t485 = tom_b_concat(t479, t484);
                                                                    tom_str_release(t479);
                                                                    tom_str_release(t484);
                                                                    tom_str t486 = tom_b_concat(t477, t485);
                                                                    tom_str_release(t477);
                                                                    tom_str_release(t485);
                                                                    tom_str t487 = tom_b_concat(t476, t486);
                                                                    tom_str_release(t476);
                                                                    tom_str_release(t486);
                                                                    tom_str t488 = tom_b_concat(t474, t487);
                                                                    tom_str_release(t474);
                                                                    tom_str_release(t487);
                                                                    tom_str t489 = tom_b_concat(t473, t488);
                                                                    tom_str_release(t473);
                                                                    tom_str_release(t488);
                                                                    tom_str t490 = tom_b_concat(t471, t489);
                                                                    tom_str_release(t471);
                                                                    tom_str_release(t489);
                                                                    tom_unit t491 = tom_u1_tom_f_afficher(t490);
                                                                    (void)t491;
                                                                }
                                                                /* 1920:25 */
                                                                int64_t t492 = tom_b_monotonic_ns();
                                                                int64_t t493 = v_echeance_697;
                                                                bool t494 = t492 > t493;
                                                                if (t494) {
                                                                    /* 1921:29 */
                                                                    break;
                                                                }
                                                                /* 1922:25 */
                                                                int64_t t495 = v_noeuds_max_687;
                                                                int64_t t496 = INT64_C(0);
                                                                bool t497 = t495 > t496;
                                                                bool t498 = t497;
                                                                if (t498) {
                                                                    int64_t t499 = v_total_noeuds_703;
                                                                    int64_t t500 = v_noeuds_max_687;
                                                                    bool t501 = t499 >= t500;
                                                                    t498 = t501;
                                                                }
                                                                if (t498) {
                                                                    /* 1923:29 */
                                                                    break;
                                                                }
                                                                /* 1924:25 */
                                                                int64_t t502 = v_prof_702;
                                                                int64_t t503 = INT64_C(1);
                                                                int64_t t504 = tom_add_i64(t502, t503, 1924, 32);
                                                                v_prof_702 = t504;
                                                                /* 1925:25 */
                                                                int64_t t505 = v_prof_702;
                                                                int64_t t506 = INT64_C(64);
                                                                bool t507 = t505 > t506;
                                                                if (t507) {
                                                                    /* 1926:29 */
                                                                    break;
                                                                }
                                                                tom_release_user__candide__resultat(&(v_r_705));
                                                            }
                                                            /* 1927:21 */
                                                            tom_arr t508 = v_meilleur_res_701.pv;
                                                            tom_arr_retain(t508);
                                                            int64_t t509 = tom_arr_len(t508);
                                                            tom_arr_release(t508);
                                                            int64_t t510 = INT64_C(0);
                                                            bool t511 = t509 == t510;
                                                            if (t511) {
                                                                /* 1928:25 */
                                                                tom_user__candide__position t512 = v_pos_653;
                                                                tom_retain_user__candide__position(&(t512));
                                                                tom_arr t513 = tom_u1_tom_f_generer_legaux(t512);
                                                                tom_arr v_leg_706 = t513;
                                                                /* 1929:25 */
                                                                tom_arr t514 = v_leg_706;
                                                                tom_arr_retain(t514);
                                                                int64_t t515 = tom_arr_len(t514);
                                                                tom_arr_release(t514);
                                                                int64_t t516 = INT64_C(0);
                                                                bool t517 = t515 == t516;
                                                                if (t517) {
                                                                    /* 1930:29 */
                                                                    tom_str t518 = TOM_STR("bestmove (none)", 15);
                                                                    tom_unit t519 = tom_u1_tom_f_afficher(t518);
                                                                    (void)t519;
                                                                    /* 1931:29 */
                                                                    continue;
                                                                }
                                                                /* 1932:25 */
                                                                int64_t t520 = INT64_C(0);
                                                                int64_t t521 = INT64_C(0);
                                                                tom_arr t522 = tom_arr_new(INT64_C(0), sizeof(int64_t), NULL, NULL);
                                                                tom_arr t523 = v_leg_706;
                                                                tom_arr_retain(t523);
                                                                int64_t t524 = INT64_C(0);
                                                                int64_t t525 = *(int64_t *)tom_arr_at(t523, t524, 1932, 89);
                                                                tom_arr_release(t523);
                                                                tom_arr t526 = tom_arr_push_owned(t522, &t525);
                                                                tom_user__candide__resultat t527 = (tom_user__candide__resultat){ .score = t520, .noeuds = t521, .pv = t526 };
                                                                tom_retain_user__candide__resultat(&(t527));
                                                                tom_arr_release(t526);
                                                                tom_release_user__candide__resultat(&(v_meilleur_res_701));
                                                                v_meilleur_res_701 = t527;
                                                                tom_arr_release(v_leg_706);
                                                            }
                                                            /* 1936:21 */
                                                            int64_t t528 = v_memoire_active_650;
                                                            int64_t t529 = INT64_C(1);
                                                            bool t530 = t528 == t529;
                                                            bool t531 = t530;
                                                            if (t531) {
                                                                int64_t t532 = v_prof_702;
                                                                int64_t t533 = INT64_C(2);
                                                                bool t534 = t532 >= t533;
                                                                t531 = t534;
                                                            }
                                                            if (t531) {
                                                                /* 1937:25 */
                                                                tom_user__candide__position t535 = v_pos_653;
                                                                tom_retain_user__candide__position(&(t535));
                                                                tom_user__candide__position v_p2_707 = t535;
                                                                /* 1938:25 */
                                                                int64_t t536 = INT64_C(0);
                                                                int64_t v_k2_708 = t536;
                                                                /* 1939:25 */
                                                                tom_arr t537 = v_meilleur_res_701.pv;
                                                                tom_arr_retain(t537);
                                                                int64_t t538 = tom_arr_len(t537);
                                                                tom_arr_release(t537);
                                                                int64_t v_npv_709 = t538;
                                                                /* 1940:25 */
                                                                for (;;) {
                                                                    int64_t t539 = v_k2_708;
                                                                    int64_t t540 = v_npv_709;
                                                                    bool t541 = t539 < t540;
                                                                    if (!t541) break;
                                                                    /* 1941:29 */
                                                                    int64_t t542 = v_prof_702;
                                                                    int64_t t543 = v_k2_708;
                                                                    int64_t t544 = (t542 - t543);
                                                                    int64_t v_prof_restante_710 = t544;
                                                                    /* 1942:29 */
                                                                    int64_t t545 = v_prof_restante_710;
                                                                    int64_t t546 = INT64_C(2);
                                                                    bool t547 = t545 >= t546;
                                                                    if (t547) {
                                                                        /* 1943:33 */
                                                                        int64_t t548 = v_meilleur_res_701.score;
                                                                        int64_t v_sc_k_711 = t548;
                                                                        /* 1944:33 */
                                                                        int64_t t549 = v_k2_708;
                                                                        int64_t t550 = INT64_C(2);
                                                                        int64_t t551 = (t549 % t550);
                                                                        int64_t t552 = INT64_C(1);
                                                                        bool t553 = t551 == t552;
                                                                        if (t553) {
                                                                            /* 1945:37 */
                                                                            int64_t t554 = INT64_C(0);
                                                                            int64_t t555 = v_sc_k_711;
                                                                            int64_t t556 = tom_sub_i64(t554, t555, 1945, 44);
                                                                            v_sc_k_711 = t556;
                                                                        }
                                                                        /* 1946:33 */
                                                                        tom_user__candide__memoire t557 = v_memo_659;
                                                                        tom_retain_user__candide__memoire(&(t557));
                                                                        tom_user__candide__position t558 = v_p2_707;
                                                                        tom_retain_user__candide__position(&(t558));
                                                                        tom_arr t559 = v_zob_652;
                                                                        tom_arr_retain(t559);
                                                                        uint64_t t560 = tom_u1_tom_f_cle_position(t558, t559);
                                                                        tom_arr t561 = v_meilleur_res_701.pv;
                                                                        tom_arr_retain(t561);
                                                                        int64_t t562 = v_k2_708;
                                                                        int64_t t563 = *(int64_t *)tom_arr_at(t561, t562, 1946, 89);
                                                                        tom_arr_release(t561);
                                                                        int64_t t564 = v_sc_k_711;
                                                                        int64_t t565 = v_prof_restante_710;
                                                                        tom_user__candide__memoire t566 = tom_u1_tom_f_memoire_enregistrer(t557, t560, t563, t564, t565);
                                                                        tom_release_user__candide__memoire(&(v_memo_659));
                                                                        v_memo_659 = t566;
                                                                    }
                                                                    /* 1947:29 */
                                                                    tom_user__candide__position t567 = v_p2_707;
                                                                    tom_retain_user__candide__position(&(t567));
                                                                    tom_arr t568 = v_meilleur_res_701.pv;
                                                                    tom_arr_retain(t568);
                                                                    int64_t t569 = v_k2_708;
                                                                    int64_t t570 = *(int64_t *)tom_arr_at(t568, t569, 1947, 49);
                                                                    tom_arr_release(t568);
                                                                    tom_user__candide__position t571 = tom_u1_tom_f_jouer_coup(t567, t570);
                                                                    tom_release_user__candide__position(&(v_p2_707));
                                                                    v_p2_707 = t571;
                                                                    /* 1948:29 */
                                                                    int64_t t572 = v_k2_708;
                                                                    int64_t t573 = INT64_C(1);
                                                                    int64_t t574 = (t572 + t573);
                                                                    v_k2_708 = t574;
                                                                }
                                                                /* 1949:25 */
                                                                tom_user__candide__memoire t575 = v_memo_659;
                                                                tom_retain_user__candide__memoire(&(t575));
                                                                tom_str t576 = v_chemin_memoire_658;
                                                                tom_str_retain(t576);
                                                                bool t577 = tom_u1_tom_f_memoire_sauvegarder(t575, t576);
                                                                bool v__sv_712 = t577;
                                                                tom_release_user__candide__position(&(v_p2_707));
                                                            }
                                                            /* 1950:21 */
                                                            tom_str t578 = TOM_STR("bestmove ", 9);
                                                            tom_arr t579 = v_meilleur_res_701.pv;
                                                            tom_arr_retain(t579);
                                                            int64_t t580 = INT64_C(0);
                                                            int64_t t581 = *(int64_t *)tom_arr_at(t579, t580, 1950, 61);
                                                            tom_arr_release(t579);
                                                            tom_str t582 = tom_u1_tom_f_coup_texte(t581);
                                                            tom_str t583 = tom_b_concat(t578, t582);
                                                            tom_str_release(t578);
                                                            tom_str_release(t582);
                                                            tom_unit t584 = tom_u1_tom_f_afficher(t583);
                                                            (void)t584;
                                                            tom_release_user__candide__resultat(&(v_meilleur_res_701));
                                                            tom_release_user__candide__contexte(&(v_ctx_698));
                                                        } else {
                                                            /* 1952:21 */
                                                            tom_str t585 = v_cmd_666;
                                                            tom_str_retain(t585);
                                                            tom_str v__ignore_713 = t585;
                                                            tom_str_release(v__ignore_713);
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            tom_str_release(v_cmd_666);
            tom_arr_release(v_mots_665);
            tom_str_release(v_ligne_brute_664);
        }        tom_release_res__str__ioerror(&(t19));

        tom_release_res__str__ioerror(&(v_ligne_r_661));
    }
    /* 1953:5 */
    int64_t t586 = INT64_C(0);
    tom_release_user__candide__memoire(&(v_memo_659));
    tom_str_release(v_chemin_memoire_658);
    tom_arr_release(v_livre_656);
    tom_str_release(v_chemin_livre_655);
    tom_arr_release(v_historique_654);
    tom_release_user__candide__position(&(v_pos_653));
    tom_arr_release(v_zob_652);
    tom_arr_release(v_table_poly_651);
    tom_str_release(v_nom_moteur_649);
    return t586;
    tom_release_user__candide__memoire(&(v_memo_659));
    tom_str_release(v_chemin_memoire_658);
    tom_arr_release(v_livre_656);
    tom_str_release(v_chemin_livre_655);
    tom_arr_release(v_historique_654);
    tom_release_user__candide__position(&(v_pos_653));
    tom_arr_release(v_zob_652);
    tom_arr_release(v_table_poly_651);
    tom_str_release(v_nom_moteur_649);
    tom_rt_unreachable(1755, 1);
}

int main(int argc, char **argv) {
    tom_rt_init(argc, argv, "candide.tom");
    int64_t r = tom_f_main();
    return tom_rt_exit_code(r, 1755, 1);
}
