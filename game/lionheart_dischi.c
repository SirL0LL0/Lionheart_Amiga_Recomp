/* lionheart_dischi.c - i quattro floppy originali (IPF) dentro il programma.
 *
 * Tutto in memoria: dal disco scelto
 * si cercano gli altri nella stessa cartella (dal CRC32), si decodificano le tracce AmigaDOS (IPF -> ADF),
 * si leggono i file e dall'eseguibile "Lionheart" (Imploder) si costruisce l'immagine della memoria.
 * L'immagine deve avere il CRC di quella da cui nasce il C generato.  Niente si scrive sul disco del PC. */
#include "lionheart_dischi.h"
#include "amiga_disco.h"
#include "imploder.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define BLOCCO    512u
#define N_BLOCCHI 1760u                 /* 80 cilindri, 2 lati, 11 settori */
#define LUNG_ADF  (BLOCCO * N_BLOCCHI)
#define BASE      0x100000u             /* dove sta il programma (CLAUDE.md, "Mappa di memoria") */
#define PILA      0x3E0000u
#define MAX_VOCI  256

typedef struct { char nome[32]; uint8_t *dati; uint32_t lung; } voce_t;
static voce_t s_voci[MAX_VOCI];
static int s_n_voci;
static uint8_t *s_adf[5];

static uint32_t be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static void metti32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static uint8_t *leggi_tutto(const char *percorso, size_t *n) {
    FILE *f = fopen(percorso, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = l > 0 ? malloc((size_t)l) : NULL;
    if (d && fread(d, 1, (size_t)l, f) != (size_t)l) { free(d); d = NULL; }
    fclose(f);
    if (d) *n = (size_t)l;
    return d;
}

/* ------------------------------------------------------------ i dischi conosciuti */

/* CRC32 (polinomio di zlib) dei file: immagini e dischi */
uint32_t amiga_crc32(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

/* i 4 IPF originali (SPS), riconosciuti dal CRC32 dell'intero file */
static const uint32_t s_crc_dischi[4] = { 0x1376CFEBu, 0x0FAA47CBu, 0xC10BDC56u, 0x13C799A3u };

uint32_t amiga_disco_crc(int indice) { return indice >= 0 && indice < 4 ? s_crc_dischi[indice] : 0; }
int amiga_disco_tipo(uint32_t crc) {
    for (int i = 0; i < 4; i++) if (s_crc_dischi[i] == crc) return i + 1;
    return 0;
}
const char *amiga_disco_versione(uint32_t crc) { return amiga_disco_tipo(crc) ? "lionheart" : NULL; }

static uint32_t crc_file(const char *percorso) {
    size_t n;
    uint8_t *d = leggi_tutto(percorso, &n);
    uint32_t c = d ? amiga_crc32(d, n) : 0;
    free(d);
    return c;
}
const char *amiga_disco_versione_file(const char *percorso) { return amiga_disco_versione(crc_file(percorso)); }

/* il file .ipf con quel CRC nella cartella (con la barra finale, o ""), poi nelle sue sottocartelle */
static int cerca(const char *cartella, uint32_t crc, char percorso[512], int sotto) {
    char schema[600];
    WIN32_FIND_DATAA d;
    snprintf(schema, sizeof schema, "%s*.ipf", cartella);
    HANDLE h = FindFirstFileA(schema, &d);
    int trovato = 0;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((size_t)snprintf(percorso, 512, "%s%s", cartella, d.cFileName) < 512) trovato = crc_file(percorso) == crc;
        } while (!trovato && FindNextFileA(h, &d));
        FindClose(h);
    }
    if (trovato || !sotto) return trovato;
    snprintf(schema, sizeof schema, "%s*", cartella);
    h = FindFirstFileA(schema, &d);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        char c[600];
        if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || d.cFileName[0] == '.') continue;
        snprintf(c, sizeof c, "%s%s\\", cartella, d.cFileName);
        trovato = cerca(c, crc, percorso, 0);
    } while (!trovato && FindNextFileA(h, &d));
    FindClose(h);
    return trovato;
}
int amiga_disco_cerca_crc(const char *cartella, uint32_t crc, char percorso[512]) {
    return cerca(cartella, crc, percorso, 1);
}

/* ------------------------------------------------------------ IPF -> ADF */

typedef struct { uint8_t *b; size_t n, cap; } mfm_t;

static void metti(mfm_t *m, uint8_t v) {
    if (m->n == m->cap) {
        size_t cap = m->cap ? m->cap * 2 : 32768;
        uint8_t *b = realloc(m->b, cap);
        if (!b) return;
        m->b = b; m->cap = cap;
    }
    m->b[m->n++] = v;
}

/* un settore: sync $4489 $4489, info, etichetta, somme, dati (bit dispari, poi pari) */
static uint8_t dp(const uint8_t *q, size_t n, size_t i) {
    return (uint8_t)((q[i] & 0x55) << 1 | (q[n + i] & 0x55));
}
static uint32_t dp32(const uint8_t *q) {
    uint8_t t[4];
    for (int i = 0; i < 4; i++) t[i] = dp(q, 4, (size_t)i);
    return be32(t);
}
static uint32_t somma(const uint8_t *q, size_t n) {
    uint32_t s = 0;
    for (size_t i = 0; i < n; i += 4) s ^= be32(q + i);
    return s & 0x55555555u;
}
static int settori(const mfm_t *m, uint32_t traccia, uint8_t *adf) {
    static const uint8_t sync[4] = { 0x44, 0x89, 0x44, 0x89 };
    int buoni = 0;
    for (size_t i = 0; i + 4 + 1080 <= m->n; i++) {
        if (memcmp(m->b + i, sync, 4)) continue;
        const uint8_t *q = m->b + i + 4;
        uint32_t info = dp32(q);
        uint32_t s = info >> 8 & 0xFF;
        if (info >> 24 != 0xFF || (info >> 16 & 0xFF) != traccia || s >= 11) continue;
        if (somma(q, 40) != dp32(q + 40) || somma(q + 56, 1024) != dp32(q + 48)) continue;
        for (size_t k = 0; k < BLOCCO; k++) adf[(traccia * 11 + s) * BLOCCO + k] = dp(q + 56, 512, k);
        buoni++;
        i += 4 + 1080 - 1;
    }
    return buoni;
}

/* i blocchi di una traccia IPF: elementi sync/raw (gia' celle MFM) e data/gap (byte da codificare; i bit di
 * clock restano a zero, la decodifica li maschera) */
static int blocchi(const uint8_t *corpo, size_t n, uint32_t quanti, uint32_t traccia, uint8_t *adf) {
    int buoni = 0;
    for (uint32_t b = 0; b < quanti && (size_t)(b + 1) * 32 <= n; b++) {
        const uint8_t *d = corpo + b * 32;
        uint32_t flag = be32(d + 20);
        size_t p = be32(d + 28);
        mfm_t m = { 0 };
        while (p < n && corpo[p]) {
            int tipo = corpo[p] & 0x1F, nb = corpo[p] >> 5;
            size_t conta = 0;
            p++;
            for (int i = 0; i < nb && p < n; i++) conta = conta << 8 | corpo[p++];
            if (flag & 4) conta = (conta + 7) / 8;             /* lunghezza in bit */
            if (conta > n - p) break;
            for (size_t i = 0; i < conta; i++) {
                uint8_t v = corpo[p + i];
                if (tipo == 1 || tipo == 4) { metti(&m, v); continue; }
                uint16_t c = 0;
                for (int k = 0; k < 8; k++) if (v >> k & 1) c |= (uint16_t)(1u << (k * 2));
                metti(&m, (uint8_t)(c >> 8));
                metti(&m, (uint8_t)c);
            }
            p += conta;
        }
        buoni += settori(&m, traccia, adf);
        free(m.b);
    }
    return buoni;
}

static uint8_t *adf_da_ipf(const uint8_t *d, size_t n) {
    if (n < 12 || memcmp(d, "CAPS", 4)) return NULL;
    static uint32_t cil[2048], lato[2048], quanti[2048];
    memset(quanti, 0, sizeof quanti);
    uint8_t *adf = calloc(1, LUNG_ADF);
    int buoni = 0;
    for (size_t p = 0; adf && p + 12 <= n;) {
        uint32_t lung = be32(d + p + 4);
        if (!memcmp(d + p, "IMGE", 4) && p + 12 + 56 <= n) {
            uint32_t k = be32(d + p + 12 + 52);
            if (k < 2048) { cil[k] = be32(d + p + 12); lato[k] = be32(d + p + 16); quanti[k] = be32(d + p + 12 + 40); }
        } else if (!memcmp(d + p, "DATA", 4) && p + 28 <= n) {
            uint32_t dim = be32(d + p + 12), k = be32(d + p + 24);
            if (dim > n - p - 28) break;
            if (k < 2048 && cil[k] < 80 && lato[k] < 2)
                buoni += blocchi(d + p + 28, dim, quanti[k], cil[k] * 2 + lato[k], adf);
            p += 28 + (size_t)dim;
            continue;
        }
        if (lung < 12) break;
        p += lung;
    }
    if (buoni < (int)N_BLOCCHI) { free(adf); return NULL; }     /* tutti gli 11 x 160 settori, con le somme giuste */
    return adf;
}

/* ------------------------------------------------------------ i file AmigaDOS */

static uint32_t l32(const uint8_t *adf, uint32_t blocco, uint32_t off) {
    return blocco < N_BLOCCHI ? be32(adf + blocco * BLOCCO + off) : 0;
}

static uint8_t *leggi_file(const uint8_t *adf, uint32_t testa, int ffs, uint32_t *lung) {
    uint32_t dim = l32(adf, testa, BLOCCO - 188), fatti = 0;
    if (!dim || dim > LUNG_ADF) return NULL;
    uint8_t *out = malloc(dim);
    int giri = 0;
    for (uint32_t ext = testa; out && ext && fatti < dim && giri++ < 100; ext = l32(adf, ext, BLOCCO - 8)) {
        uint32_t n = l32(adf, ext, 8);
        for (uint32_t k = 0; k < n && k < 72 && fatti < dim; k++) {
            uint32_t b = l32(adf, ext, BLOCCO - 204 - k * 4);
            if (!b || b >= N_BLOCCHI) break;
            uint32_t utili = ffs ? BLOCCO : l32(adf, b, 12);
            if (utili > (ffs ? BLOCCO : 488u)) break;
            if (utili > dim - fatti) utili = dim - fatti;
            memcpy(out + fatti, adf + b * BLOCCO + (ffs ? 0 : 24), utili);
            fatti += utili;
        }
    }
    if (!out || fatti < dim) { free(out); return NULL; }
    *lung = dim;
    return out;
}

/* i file della cartella principale; di un nome gia' visto vale il primo (il "Lionheart" del disco 4 e' un
 * file di 16 byte, il programma e' quello del disco 1) */
static int leggi_volume(const uint8_t *adf) {
    if (memcmp(adf, "DOS", 3) || l32(adf, 880, 0) != 2) return 0;
    for (uint32_t k = 0; k < 72; k++) {
        int giri = 0;
        for (uint32_t v = l32(adf, 880, 24 + k * 4); v && v < N_BLOCCHI && giri++ < 1000; v = l32(adf, v, BLOCCO - 16)) {
            if (l32(adf, v, BLOCCO - 4) != 0xFFFFFFFDu) continue;            /* non e' un file */
            const uint8_t *b = adf + v * BLOCCO + BLOCCO - 80;
            char nome[32];
            uint32_t l = b[0] < 31 ? b[0] : 30, lung;
            memcpy(nome, b + 1, l);
            nome[l] = 0;
            uint8_t *dati = leggi_file(adf, v, adf[3] & 1, &lung);
            if (!dati) continue;                                             /* vuoto */
            int i = 0;
            while (i < s_n_voci && _stricmp(s_voci[i].nome, nome)) i++;
            if (i == MAX_VOCI) { free(dati); return 0; }
            if (i < s_n_voci) { free(dati); continue; }
            s_n_voci++;
            memcpy(s_voci[i].nome, nome, sizeof nome);
            s_voci[i].dati = dati;
            s_voci[i].lung = lung;
        }
    }
    return 1;
}

const uint8_t *lionheart_disco_file(const char *nome, uint32_t *lung) {
    for (int i = 0; i < s_n_voci; i++)
        if (!_stricmp(s_voci[i].nome, nome)) { *lung = s_voci[i].lung; return s_voci[i].dati; }
    return NULL;
}

uint8_t *lionheart_disco_adf(int n, uint32_t *lung) {
    if (n < 1 || n > 4 || !s_adf[n]) return NULL;
    *lung = LUNG_ADF;
    return s_adf[n];
}

/* ------------------------------------------------------------ l'eseguibile -> l'immagine */

#define MAX_HUNK 16

/* il file "Lionheart" (eseguibile compresso con Imploder): i blocchi BSS dicono le grandezze degli hunk originali
 * (l'ultimo e' lo spazio del decompressore), l'ultimo CODE e' il decompressore, con i parametri del flusso, e
 * l'ultimo DATA e' il flusso */
typedef struct {
    uint32_t grandezza[MAX_HUNK + 1];
    int hunk;
    const uint8_t *codice, *flusso;
    size_t n_codice, n_flusso;
} pacco_t;

static int leggi_pacco(const uint8_t *e, size_t n, pacco_t *k) {
    memset(k, 0, sizeof *k);
    if (n < 24 || be32(e) != 0x3F3 || be32(e + 4) != 0) return 0;     /* HUNK_HEADER senza librerie */
    size_t p = 20 + (size_t)be32(e + 8) * 4;
    while (p + 8 <= n) {
        uint32_t tipo = be32(e + p), quanti = be32(e + p + 4);
        if (tipo == 0x3F2) { p += 4; continue; }                      /* HUNK_END */
        p += 8;
        size_t byte = (size_t)quanti * 4;
        switch (tipo) {
        case 0x3E9: case 0x3EA:                                       /* HUNK_CODE, HUNK_DATA */
            if (byte > n - p) return 0;
            if (tipo == 0x3E9) { k->codice = e + p; k->n_codice = byte; }
            else { k->flusso = e + p; k->n_flusso = byte; }
            p += byte;
            break;
        case 0x3EB:                                                   /* HUNK_BSS */
            if (k->hunk > MAX_HUNK) return 0;
            k->grandezza[k->hunk++] = (uint32_t)byte;
            break;
        case 0x3EC:                                                   /* HUNK_RELOC32 */
            while (quanti) {
                p += 4 + (size_t)quanti * 4;
                if (p + 4 > n) return 0;
                quanti = be32(e + p);
                p += 4;
            }
            break;
        default: return 0;
        }
    }
    k->hunk--;
    return k->hunk > 0 && k->n_codice > 0x1E8 && k->flusso;
}

typedef struct { const uint8_t *d; size_t n, p; int rotto; } long_t;
static uint32_t prossimo(long_t *l) {
    if (l->p + 4 > l->n) { l->rotto = 1; return 0; }
    l->p += 4;
    return be32(l->d + l->p - 4);
}
static uint32_t davanti(const long_t *l) { return l->p + 4 <= l->n ? be32(l->d + l->p) : 0; }

/* mette gli hunk uno dopo l'altro da BASE e applica le rilocazioni, come AmigaDOS.  Nel flusso ogni hunk comincia
 * con un long: i due bit alti sono 0 per il codice (il resto: quanti long), 2 o 3 per dati o BSS (segue quanti long
 * di dati, 0 = BSS); le rilocazioni hanno 1, e gli offset sono differenze dal precedente */
static int costruisci(const uint8_t *e, size_t n, uint8_t *mem, size_t lung_mem) {
    pacco_t k;
    if (!leggi_pacco(e, n, &k)) return 0;
    uint32_t dove[MAX_HUNK + 1];
    dove[0] = BASE;
    for (int i = 0; i < k.hunk; i++) dove[i + 1] = dove[i] + ((k.grandezza[i] + 3) & ~3u);
    if (dove[k.hunk] > lung_mem) return 0;

    uint32_t n_flusso = be32(k.codice + 8);
    size_t spazio = dove[k.hunk] - BASE + 0x100000u;
    uint8_t *aperto = n_flusso <= k.n_flusso ? malloc(spazio) : NULL;
    if (!aperto) return 0;
    uint32_t primi = (uint32_t)k.codice[0x1E6] << 8 | k.codice[0x1E7];
    long_t l = { aperto, imploder_esplodi(k.flusso, n_flusso, k.codice + 0x188, primi, k.codice[0x1E8], aperto, spazio), 0, 0 };

    memset(mem, 0, lung_mem);
    for (int i = 0; i < k.hunk && !l.rotto; i++) {
        uint32_t testa = prossimo(&l);
        if (testa >> 30 == 1) { l.rotto = 1; break; }
        uint32_t byte = 4 * ((testa >> 30 ? prossimo(&l) : testa) & 0x3FFFFFFFu);
        if ((byte && byte != k.grandezza[i]) || byte > l.n - l.p) { l.rotto = 1; break; }
        memcpy(mem + dove[i], aperto + l.p, byte);
        l.p += byte;
        while (davanti(&l) >> 30 == 1 && !l.rotto) {
            prossimo(&l);
            for (uint32_t quanti; (quanti = prossimo(&l)) != 0 && !l.rotto;) {
                uint32_t verso = prossimo(&l), off = 0;
                if (verso >= (uint32_t)k.hunk) { l.rotto = 1; break; }
                for (; quanti && !l.rotto; quanti--) {
                    off += prossimo(&l);
                    if (off > k.grandezza[i] - 4) { l.rotto = 1; break; }
                    uint8_t *w = mem + dove[i] + off;
                    metti32(w, be32(w) + dove[verso]);
                }
            }
        }
        if (davanti(&l) == 0x3F2) l.p += 4;
    }
    free(aperto);
    if (l.rotto) return 0;
    metti32(mem, PILA);                       /* i vettori: la pila e l'ingresso */
    metti32(mem + 4, BASE);
    return 1;
}

/* ------------------------------------------------------------ dal launcher */

int lionheart_dischi_carica(const char *file, int inglese, uint8_t *mem, size_t lung, uint32_t crc, char *err, size_t ne) {
    char cartella[600];
    snprintf(cartella, sizeof cartella, "%s", file);
    char *b1 = strrchr(cartella, '/'), *b2 = strrchr(cartella, '\\'), *b = b1 > b2 ? b1 : b2;
    if (b) b[1] = 0; else cartella[0] = 0;
    for (int i = 0; i < s_n_voci; i++) free(s_voci[i].dati);
    s_n_voci = 0;
    for (int n = 1; n <= 4; n++) {
        char p[512];
        if (!amiga_disco_cerca_crc(cartella, amiga_disco_crc(n - 1), p)) {
            snprintf(err, ne, inglese
                     ? "Disk %d of Lionheart was not found.\n\nThe four original disks (IPF, SPS release: see the README for "
                       "the checksums) must be together in one folder: choose disk 1 in the launcher.\n\nFolder: %s"
                     : "Non trovo il disco %d di Lionheart.\n\nI quattro dischi originali (IPF, versione SPS: i codici di "
                       "controllo sono nel README) devono stare insieme in una cartella: nel launcher scegli il disco 1."
                       "\n\nCartella: %s", n, cartella[0] ? cartella : ".");
            return 0;
        }
        size_t l;
        uint8_t *d = leggi_tutto(p, &l);
        free(s_adf[n]);
        s_adf[n] = d ? adf_da_ipf(d, l) : NULL;
        free(d);
        if (!s_adf[n] || !leggi_volume(s_adf[n])) {
            snprintf(err, ne, inglese ? "Cannot read disk %d: %s" : "Non riesco a leggere il disco %d: %s", n, p);
            return 0;
        }
    }
    uint32_t l;
    const uint8_t *e = lionheart_disco_file("Lionheart", &l);
    if (!e || !costruisci(e, l, mem, lung) || amiga_crc32(mem, lung) != crc) {
        snprintf(err, ne, "%s", inglese ? "The game program on disk 1 is not the one this port was made from."
                                        : "Il programma sul disco 1 non e' quello da cui nasce questo port.");
        return 0;
    }
    return 1;
}
