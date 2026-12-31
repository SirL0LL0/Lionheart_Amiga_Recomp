/* lionheart_zoom.c - lo zoom: piu' livello attorno al quadro del gioco (1.25x, 1.5x), in 4:3 e in 16:9.
 *
 * Il gioco disegna come sempre il suo quadro (280 o 344 per 208).  Finito il disegno, qui si compone una vista piu'
 * grande: al suo posto il quadro del gioco, com'e', e attorno il resto del livello, rifatto dagli stessi dati:
 *   - i tile, dalla mappa;
 *   - gli oggetti, dalla lista che il gioco ha appena disegnato (aggancio $11097A), con le stesse immagini;
 *   - lo sfondo (PF2), il cielo e la luna: ricalcolati come fa il gioco ($10447A nuvole, montagne e pavimento,
 *     $103D5E il livello in sella), ma per una telecamera al centro della vista.  Vicino ai bordi della mappa la
 *     vista sta ferma mentre la telecamera del gioco si muove: con quella lo sfondo scivolava sotto il primo piano;
 *   - i colori di ogni riga, dalle tabelle del copper; sott'acqua quelli della lista $2000.
 * La vista non esce dalla mappa.  I nemici nascono ai bordi della vista (aggancio $1106EE).  Quando parte uno
 * scontro con un boss la vista si chiude dolcemente sul quadro del gioco, e poi si riapre. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "genesis_runtime.h"
#include "amiga_hw.h"
#include "amiga_stato.h"
#include "amiga_menu.h"
#include "lionheart_largo.h"
#include "lionheart_cielo.h"
#include "lionheart_zoom.h"
#include "lionheart_mine.h"

#define ALTEZZA   208
#define N_OGG     96                                         /* i 32 del gioco e le mine lontane */
#define N_FOTO    4
#define PASSI     50                                         /* quadri per chiudere o riaprire la vista */
#define PASSO_LIM 4                                          /* i limiti della telecamera che cambiano: punti per quadro */

extern uint64_t g_os_quadri;
int lionheart_in_partita(void);

typedef struct { uint32_t img, posto, def; int x, y, fondo; uint8_t bianco, pieno; } ogg_t;
typedef struct {                                             /* cio' che si vede quando il gioco mostra il puntatore pt */
    uint32_t pt, serie;
    uint8_t fase;                                            /* $102FC8: lo stesso livello con un'altra mappa */
    int fine, camx, camy, h, su;                             /* su: righe in piu' di camy oltre la telecamera (in volo) */
    ogg_t ogg[N_OGG];
    int n;
    int corsa;                                               /* in sella: il contatore che muove lo sfondo e la cavalcatura */
    int cav_x, cav_y, cav_posa;                              /* la cavalcatura: x sullo schermo, riga sotto i piedi, 0-13 */
    int vx, vy;                                              /* Valdyn, in punti del mondo */
    int16_t onde[24];                                        /* lo spostamento dell'onda sott'acqua, ogni 8 righe */
} foto_t;
static foto_t s_foto[N_FOTO];
static ogg_t s_ogg[N_OGG];
static int s_n_ogg;
static uint32_t s_serie;

static int s_vx, s_vy, s_vw, s_vh;                           /* la vista, in punti del mondo; s_vw 0 = spenta */
static int s_cx, s_cy, s_ccx, s_ccy;                         /* lo sfondo: il suo quadro nella vista, la sua telecamera */
static int s_gx, s_gy, s_gw;                                 /* il quadro del gioco */
static float s_chiuso;                                       /* 0 = vista aperta, 1 = chiusa sul quadro del gioco */
static int s_lim[4], s_lim_ok;
static uint64_t s_ultimo;
static int s_da_capo;

void lionheart_zoom_ricomincia(void) { s_da_capo = 1; }

static int prova(void) { static int p = -1; if (p < 0) p = getenv("LIONHEART_ZOOM_PROVA") ? atoi(getenv("LIONHEART_ZOOM_PROVA")) : 0; return p; }
static int s16(uint32_t a) { return (int16_t)m68k_read16(a); }
static uint32_t rgb12(uint16_t v) { return 0xFF000000u | (uint32_t)(v >> 8 & 15) * 0x110000u | (uint32_t)(v >> 4 & 15) * 0x1100u | (uint32_t)(v & 15) * 0x11u; }
static uint32_t mezza(uint32_t c) { return 0xFF000000u | (c >> 1 & 0x7F7F7Fu); }

int lionheart_zoom_vista(int *x, int *y, int *w, int *h) {
    if (g_amiga_zoom <= 100 || !s_vw || s_ultimo + 25 <= g_os_quadri) return 0;
    *x = s_vx; *y = s_vy; *w = s_vw; *h = s_vh;
    return 1;
}

/* ------------------------------------------------------------ agganci */
/* L'onda sott'acqua: 24 valori a $11496A, uno ogni 8 righe dal pelo in giu', che a ogni giro risalgono di un posto; in
 * fondo entra il prossimo di una sinusoide ($114876).  Con l'acqua fuori dal suo quadro il gioco la ferma ($114398): si
 * continua qui, sulle sue stesse variabili, cosi' quando riprende non salta */
static void onda_avanti(void) {
    static int prima = -1;
    int fase = m68k_read16(0x1149A6u);
    if (!m68k_read8(0x102842u) || m68k_read8(0x102843u) || m68k_read8(0x102FCBu)) { prima = -1; return; }
    if (fase == prima) {
        for (uint32_t i = 0; i < 23; i++) m68k_write16(0x11496Au + i * 2u, m68k_read16(0x11496Cu + i * 2u));
        fase += m68k_read16(0x1149ACu);
        if (fase >= 0x200) { fase -= 0x200; m68k_write16(0x1149ACu, (uint16_t)(7 + (g_os_quadri & 1))); }
        int d = s16(0x1149A8u), meta = s16(0x1149AAu);
        m68k_write16(0x1149A6u, (uint16_t)fase);
        m68k_write16(0x114998u, (uint16_t)(((d ? s16(0x1177C2u + (uint32_t)(fase & 0x1FF) * 2u) / d : 0) + 3) * 2));
        d += d < meta ? 8 : -8;
        if (d - meta < 8 && meta - d < 8) m68k_write16(0x1149AAu, (uint16_t)(((g_os_quadri * 1103u + 12345u) & 0xFFFu) + 0x1001u));
        m68k_write16(0x1149A8u, (uint16_t)d);
    }
    prima = fase;
}

/* $115DCC: il gioco ha appena scelto cosa mostrare: gli oggetti raccolti sono quelli di quel buffer */
static int sommersa(const amiga_riga_t *r);
static void mina_lontana(uint32_t def, int x, int y, uint32_t img) {
    for (int i = 0; i < s_n_ogg; i++) if (s_ogg[i].def == def) return;       /* tolta in questo giro */
    if (s_n_ogg < N_OGG) s_ogg[s_n_ogg++] = (ogg_t){ .img = img, .def = def, .x = x, .y = y, .fondo = -1, .pieno = m68k_read16(def + 0x16u) >> 12 & 1 };
}

static void nuova_foto(void) {
    if (s_vw) lionheart_mine_lontane(s_vx - 64, s_vx + s_vw + 64, mina_lontana);
    foto_t *f = &s_foto[++s_serie % N_FOTO];
    f->serie = s_serie;
    /* il puntatore e' quello scritto nella copper list: in sella e in volo ha in piu' $113250 righe */
    f->pt = ((uint32_t)m68k_read16(0x7C126u) << 16 | m68k_read16(0x7C12Au)) & 0xFFFFFEu;
    f->fine = m68k_read16(0x7C106u) & 15;
    f->camx = m68k_read16(0x103326u); f->camy = m68k_read16(0x103328u);
    f->su = m68k_read8(0x102845u) || m68k_read8(0x117CC2u) == 6 ? s16(0x113250u) : 0;
    f->vx = m68k_read16(0x113216u); f->vy = m68k_read16(0x11321Au);
    f->camy += f->su;
    f->h = s16(0x104476u);
    f->fase = m68k_read8(0x102FC8u);
    f->cav_x = s16(0x1043B2u);
    f->corsa = (m68k_read16(0x104426u) + 3) & 0xFFFF;        /* $103D5E lo porta avanti di 3 a giro, dopo la foto */
    f->cav_posa = (f->corsa >> 3) % 14;
    f->cav_y = m68k_read16(0x117CD2u) * 16 - m68k_read16(0x103328u) - 0x40;
    memcpy(f->ogg, s_ogg, sizeof s_ogg);
    f->n = s_n_ogg;
    s_n_ogg = 0;
    onda_avanti();
    for (uint32_t i = 0; i < 24; i++) f->onde[i] = (int16_t)(s16(0x11496Au + i * 2u) / 2);
}

static void oggetto(void) {                                  /* $11097A: A5 sta per essere disegnato */
    uint32_t a = g_cpu.A[5] & 0xFFFFFFu, o = m68k_read32(a + 0x1Au) & 0xFFFFFFu;
    if (s_n_ogg >= N_OGG || !o) return;
    ogg_t *g = &s_ogg[s_n_ogg++];
    g->img = m68k_read32(o + 0x30u + (uint32_t)m68k_read16(a + 0x1Eu) * 4u) & 0xFFFFFFu;
    g->def = m68k_read32(a + 4u); g->posto = lionheart_mina(g->def) ? 0 : a;      /* una mina e' la stessa anche prima di nascere */
    g->x = s16(a + 0x20u); g->y = s16(a + 0x22u); g->fondo = s16(a + 0x30u);
    g->bianco = m68k_read8(a + 0x43u) & 1;
    g->pieno = m68k_read16((m68k_read32(a + 4u) & 0xFFFFFFu) + 0x16u) >> 12 & 1;
}

static uint32_t parola(int v) { return (uint32_t)(v < 0 ? 0 : v > 0xFFFF ? 0xFFFF : v); }
static void in_d(int r, int v) { g_cpu.D[r] = (g_cpu.D[r] & 0xFFFF0000u) | parola(v); }

/* $1106EE: le finestre in cui gli oggetti nascono e spariscono.  D0, D1, D3, D4 = destra, sinistra, sotto, sopra di
 * quella esterna (si nasce tra questa e l'interna, $110A22: sinistra, destra, sopra, sotto).  Si allargano di quanto
 * la vista esce dal quadro; quando la vista cresce l'interna resta indietro, o si salterebbe chi sta nel mezzo */
static void finestre(void) {
    static int prima[4];
    int e[4] = { 0, 0, 0, 0 };                               /* sinistra, destra, sopra, sotto */
    if (s_vw && s_ultimo + 25 > g_os_quadri) {
        e[0] = s_gx - s_vx; e[1] = s_vx + s_vw - s_gx - s_gw;
        e[2] = s_gy - s_vy; e[3] = s_vy + s_vh - s_gy - ALTEZZA;
        for (int i = 0; i < 4; i++) if (e[i] < 0) e[i] = 0;
    }
    int tutto_y = (g_cpu.D[3] & 0xFFFF) == 0x4000;           /* il livello in volo: tutte le altezze */
    if (e[0] | e[1] | e[2] | e[3] | prima[0] | prima[1] | prima[2] | prima[3]) {
        int i0 = m68k_read16(0x110A22u), i1 = m68k_read16(0x110A24u), i2 = m68k_read16(0x110A26u), i3 = m68k_read16(0x110A28u);
        int n[4];
        for (int i = 0; i < 4; i++) n[i] = e[i] < prima[i] ? e[i] : prima[i];
        if (i0 != 0xFFFF) {                                  /* primo giro: nasce tutto */
            m68k_write16(0x110A22u, (uint16_t)parola(i0 - n[0])); m68k_write16(0x110A24u, (uint16_t)parola(i1 + n[1]));
            if (!tutto_y) { m68k_write16(0x110A26u, (uint16_t)parola(i2 - n[2])); m68k_write16(0x110A28u, (uint16_t)parola(i3 + n[3])); }
        }
        in_d(0, (int)(g_cpu.D[0] & 0xFFFF) + e[1]); in_d(1, (int)(g_cpu.D[1] & 0xFFFF) - e[0]);
        if (!tutto_y) { in_d(3, (int)(g_cpu.D[3] & 0xFFFF) + e[3]); in_d(4, (int)(g_cpu.D[4] & 0xFFFF) - e[2]); }
        /* le due finestre grandi per sparire si allargano altrettanto: il margine tra dove si sparisce e dove si rinasce
         * deve restare quello del gioco, o chi si e' spostato sparisce mentre la sua partenza e' ancora dentro e non
         * rinasce piu' (la pietra da spingere nella lava) */
        for (uint32_t w = 0x110A12u; w <= 0x110A1Au; w += 8) {
            m68k_write16(w, (uint16_t)parola(m68k_read16(w) + e[1])); m68k_write16(w + 2, (uint16_t)parola(m68k_read16(w + 2) - e[0]));
            m68k_write16(w + 4, (uint16_t)parola(m68k_read16(w + 4) + e[3])); m68k_write16(w + 6, (uint16_t)parola(m68k_read16(w + 6) - e[2]));
        }
    }
    memcpy(prima, e, sizeof prima);
}

/* Un oggetto appena nato puo' non avere ancora un'immagine ($1A a zero, figura -1 o 0): il gioco la disegna lo stesso,
 * con l'indirizzo delle parti letto da $30 + figura * 4, e quel che trova dipende da dove sta la telecamera (con lo
 * zoom, che fa nascere gli oggetti prima, sporcava il programma o la copper list).  Li' si mette un elenco vuoto, a $5C:
 * sono vettori che il 68000 non usa */
static void senza_immagine(void) {
    uint32_t a = g_cpu.A[5] & 0xFFFFFFu, img = m68k_read32(a + 0x1Au);
    /* un'immagine impossibile (indirizzo fuori dalla memoria, altezza senza senso): si toglie, o il gioco segna -1 caselle
     * da ridisegnare e salta nel mezzo di un'istruzione ($1105CC) */
    if (img && (img >= g_amiga_mem_size - 0x40u || img & 1u || s16(img + 8u) < 0 || s16(img + 8u) > 64)) {
        static int volte;
        if (volte++ < 10) fprintf(stderr, "[lionheart] q%llu oggetto con immagine $%08X non valida: tipo $%06X gestore $%06X, tolta\n",
                                  (unsigned long long)g_os_quadri, img, m68k_read32((m68k_read32(a + 4u) & 0xFFFFFEu) + 4u), m68k_read32(a + 8u));
        m68k_write32(a + 0x1Au, 0); m68k_write16(a + 0x1Eu, 0);
        img = 0;
    }
    int figura = s16(a + 0x1Eu);
    if (img || figura < -1 || figura > 10) return;
    m68k_write32((uint32_t)(0x30 + figura * 4), 0x5Cu);
    m68k_write16(0x5Cu, 0xFFFFu);
}

/* $100674: passa alla posa seguente dello script d'animazione di A0 (dopo il prossimo zero), senza guardare se c'e'.
 * Il nemico che salta ($10758E), ferito ma non ucciso mentre salta, sta gia' sull'ultima (la mette $110324) e il salto
 * va avanti: lo script finiva nei dati dopo, con figure e immagini a caso, e il gioco si bloccava.  E' cosi' anche
 * sull'Amiga.  Lo script ($46) e' lungo $52 byte: se la posa seguente non c'e' si resta su quella di adesso */
static void pose_finite(void) {
    uint32_t a = g_cpu.A[0] & 0xFFFFFFu, inizio = m68k_read32(a + 0x46u), p = m68k_read32(a + 0x4Au);
    uint32_t fine = inizio + m68k_read16(a + 0x52u), q = p;
    if (inizio >= g_amiga_mem_size || p < inizio || p >= fine || fine >= g_amiga_mem_size) return;
    while (q < fine && m68k_read8(q)) q += 2;
    if (q + 2 < fine) return;                                /* c'e' */
    while (p > inizio && m68k_read8(p - 2)) p -= 2;          /* l'inizio di questa; il gioco riparte dallo zero prima */
    if (p > inizio) m68k_write32(a + 0x4Au, p - 2);
}

/* Il livello in volo: il gioco aspetta apposta due quadri per giro ($100438) e tutto si muove a 25 al secondo.  Qui, nel
 * primo dei due, si mostra la scena a meta' strada tra il giro di prima e quello nuovo (oggetti, drago, telecamera,
 * Valdyn): 50 al secondo alla stessa velocita' */
static int s_fluido = 1;
static int in_volo(void) { return s_fluido && m68k_read8(0x117CC2u) == 6 && lionheart_in_partita(); }

void lionheart_zoom_aggancio(uint32_t pc) {
    if (pc == 0x100674u) { pose_finite(); return; }
    if (pc == 0x11097Au) senza_immagine();
    g_amiga_scena = in_volo();
    if (g_amiga_zoom <= 100 && !s_vw && !g_amiga_scena) { s_n_ogg = 0; if (pc != 0x1106EEu) return; }
    if (pc == 0x115DCCu) nuova_foto();
    else if (pc == 0x11097Au) oggetto();
    else if (pc == 0x1106EEu) finestre();
}

/* ------------------------------------------------------------ i piani del livello (PF1) */
#define LATO 16                                              /* punti in piu' per lato, per l'onda sott'acqua */
static uint8_t s_tela[AMIGA_ALTEZZA][AMIGA_LARGHEZZA];       /* indice del colore di tile e oggetti, 0 = trasparente */

/* Il boss del primo mondo ($103332) si carica sopra la mappa e i disegni dei tile, e sposta il pavimento in una
 * striscia a parte: mentre la vista si chiude valgono quelli di prima, copiati a ogni quadro finche' ci sono */
#define TILE_MAX   0x40000u
#define MAPPA_MAX  0x20000u
static uint8_t s_tile[TILE_MAX], s_mappa[MAPPA_MAX];
static uint32_t s_rm, s_passo;
static int s_colonne, s_righe, s_copia;

static void copia(uint8_t *d, uint32_t da, uint32_t n) {
    memset(d, 0, n);
    if (da < g_amiga_mem_size) memcpy(d, g_amiga_mem + da, g_amiga_mem_size - da < n ? g_amiga_mem_size - da : n);
}

/* In sella la mappa della nave e' gia' in memoria con i suoi disegni ($1030D8 li mette al posto dei primi quando la
 * telecamera arriva in fondo): la sua colonna 0 e' la 533 di quella di prima ($10315E).  La vista larga ci arriva prima:
 * la prua entra dal bordo invece di comparire gia' dentro */
#define NAVE_DA   533
#define NAVE_RIGA 448u
static uint8_t s_tile2[0x10000u], s_mappa2[NAVE_RIGA * 103u];
static const uint16_t NAVE_COLORI[8] = { 0, 0xBBB, 0x863, 0x987, 0x431, 0x211, 0x454, 0xB31 };   /* COLOR01-07 dopo il cambio */
#define DI_NAVE   64                                         /* nella tela: un punto con questi colori */
static uint32_t s_passo2;                                    /* 0 = non c'e' */
static void copia_nave(void) {
    uint32_t t = m68k_read32(0x103260u), n = m68k_read32(0x103264u), a = m68k_read32(0x103254u);
    s_passo2 = 0;
    if (!m68k_read8(0x102845u) || m68k_read8(0x102FC8u) || !a || !t || !n || n > sizeof s_tile2 || s_colonne != 560) return;
    copia(s_tile2, t, n); copia(s_mappa2, a, sizeof s_mappa2);
    s_passo2 = n / 48u;                                      /* 3 piani per 16 righe */
}

static void copia_livello(void) {
    copia(s_tile, m68k_read32(0x117DD2u), TILE_MAX);
    copia(s_mappa, m68k_read32(0x117DD6u), MAPPA_MAX);
    s_rm = m68k_read16(0x117DA4u); s_passo = m68k_read16(0x115878u) + 2u;
    s_colonne = m68k_read16(0x117CD0u); s_righe = m68k_read16(0x117CD2u);
    /* in sella, prima della nave, la mappa comincia alla riga 83: sopra, dove la telecamera non arriva, ci sono altri dati */
    if (m68k_read8(0x102845u) && !m68k_read8(0x102FC8u)) memset(s_mappa, 0, 83u * s_rm < MAPPA_MAX ? 83u * s_rm : MAPPA_MAX);
    copia_nave();
    s_copia = 1;
}

/* Il boss in volo: la sua mappa si vede qualche colonna piu' in la' di quel che dice la telecamera.  Quante lo dicono i
 * puntatori alla mappa delle due liste ($11577E, $1157C8), che con la telecamera ferma sono uguali.  -99 = non si sa */
static int s_sposta_col;
static void colonna_del_boss(int boss_in_volo, int camx) {
    static int prima, ferma;
    if (!boss_in_volo) { s_sposta_col = 0; ferma = 0; return; }
    if (!ferma) s_sposta_col = -99;
    ferma = camx >> 4 != prima >> 4 || !ferma ? 1 : ferma < 6 ? ferma + 1 : 6;
    prima = camx;
    uint32_t a = m68k_read32(0x11577Eu), b = m68k_read32(0x1157C8u), base = m68k_read32(0x117DD6u);
    if (ferma == 6 && a == b && a >= base && s_rm) s_sposta_col = (int)((a - base) % s_rm / 2u) - (camx >> 4);
}

static void disegna_tile(int piani) {
    const uint8_t *m;
    uint32_t passo = s_passo;
    int in_sella = m68k_read8(0x102845u) != 0;
    if (!s_copia || piani < 1 || piani > 6) return;
    for (int j = 0; j < s_vh; j++) {
        int wy = s_vy + j, r = wy >> 4;
        memset(s_tela[j], 0, (size_t)s_vw);
        if (wy < 0 || r >= s_righe) continue;
        for (int c = s_vx >> 4; c <= (s_vx + s_vw - 1) >> 4; c++) {
            int cm = in_sella && c >= s_colonne ? s_colonne - 1 : s_sposta_col > -99 ? c + s_sposta_col : c;      /* in sella la strada continua */
            if (cm < 0 || cm >= s_colonne) continue;
            uint32_t k0 = (uint32_t)r * s_rm + (uint32_t)cm * 2u, ps = passo, t = 0;
            m = s_tile;
            if (s_passo2 && piani == 3 && c >= NAVE_DA && r < 103) {
                uint32_t k2 = (uint32_t)r * NAVE_RIGA + (uint32_t)(c - NAVE_DA) * 2u;
                t = ((uint32_t)s_mappa2[k2] << 8 | s_mappa2[k2 + 1]) & 0x7FFu;
                if (t) { m = s_tile2; ps = s_passo2; }
            }
            if (!t) {
                if (k0 + 1 >= MAPPA_MAX) continue;
                t = ((uint32_t)s_mappa[k0] << 8 | s_mappa[k0 + 1]) & 0x7FFu;
            }
            uint32_t a = t * 2u + (uint32_t)((wy & 15) * piani) * ps;
            if (a + 5 * ps + 1 >= (m == s_tile2 ? sizeof s_tile2 : TILE_MAX)) continue;
            uint32_t w[6];
            for (int p = 0; p < piani; p++) w[p] = (uint32_t)m[a + (uint32_t)p * ps] << 8 | m[a + (uint32_t)p * ps + 1];
            for (int k = 0; k < 16; k++) {
                int x = c * 16 + k - s_vx, v = 0;
                if (x < 0 || x >= s_vw) continue;
                for (int p = 0; p < piani; p++) v |= (int)(w[p] >> (15 - k) & 1u) << p;
                s_tela[j][x] = (uint8_t)(v && m == s_tile2 ? v + DI_NAVE : v);
            }
        }
    }
}

static void disegna_oggetto(const ogg_t *g, int piani) {
    static const uint8_t BIANCO[6] = { 0x0A, 0x0A, 0xFA, 0x0A, 0x0A, 0x0A };     /* $111E3C: $FA = piano acceso */
    const uint8_t *m = g_amiga_mem;
    uint32_t a = g->img;
    int bianco = 0;
    for (int p = 0; p < piani; p++) if (BIANCO[piani - 1 - p] == 0xFA) bianco |= 1 << p;
    for (int parti = 0; parti < 64 && a < g_amiga_mem_size - 14u && s16(a) >= 0; parti++) {
        int px = s16(a), py = s16(a + 2), w = s16(a + 4), h = s16(a + 6), rb = m68k_read16(a + 8);
        uint32_t dati = a + 12u;
        a = dati + (uint32_t)(int32_t)s16(a + 10);
        if (w <= 0 || w > 40 || h <= 0 || h > 400) return;
        uint32_t riga = (uint32_t)(2 * rb * piani);
        if (rb > 128 || dati + riga * (uint32_t)h >= g_amiga_mem_size) return;
        int x0 = g->x + px * 16 - s_vx, y0 = g->y + py - s_vy;
        if (x0 >= s_vw || x0 + w * 16 <= 0) continue;
        for (int y = 0; y < h; y++) {
            int j = y0 + y;
            if (j < 0 || j >= s_vh || (g->fondo >= 0 && j + s_vy >= g->fondo)) continue;
            uint32_t d = dati + (uint32_t)y * riga;
            for (int x = 0; x < w * 16; x++) {
                int i = x0 + x, b = x >> 3, s = 7 - (x & 7), v = 0, masc = 0;
                if (i < 0 || i >= s_vw) continue;
                for (int p = 0; p < piani; p++) {
                    masc |= (m[d + (uint32_t)(2 * rb * p + b)] >> s & 1) << p;
                    v |= (m[d + (uint32_t)(2 * rb * p + rb + b)] >> s & 1) << p;
                }
                if (g->bianco) { if (masc) s_tela[j][i] = (uint8_t)bianco; }
                else if (g->pieno) s_tela[j][i] = (uint8_t)v;
                else s_tela[j][i] = (uint8_t)((s_tela[j][i] & ~masc) | (v & masc));
            }
        }
    }
}

/* ------------------------------------------------------------ lo sfondo (PF2) */
typedef struct { uint32_t pt, passo; int piani, scroll, pav; } sfondo_t;  /* pav: riga del pavimento, o -1 */

static void riga_nota(sfondo_t *s, uint32_t base, int x, uint32_t passo, int piani) {
    s->pt = base + (uint32_t)((x >> 4) << 1); s->scroll = ~x & 15; s->passo = passo; s->piani = piani; s->pav = -1;
}

static int s_corsa_foto;                                     /* foto_t.corsa del quadro che si compone */

/* lo sfondo alla riga l dello schermo (anche fuori dal quadro) come lo prepara il gioco */
static void sfondo_riga(sfondo_t *s, int l, int h, int camx) {
    memset(s, 0, sizeof *s); s->pav = -1;
    if (!m68k_read8(0x102841u)) return;
    uint32_t de2 = m68k_read32(0x117DE2u), de6 = m68k_read32(0x117DE6u), dea = m68k_read32(0x117DEAu);
    if (m68k_read8(0x102845u)) {                             /* in sella */
        int x = s_corsa_foto, d = h + 0x40;
        if (l >= h + 0x80) { riga_nota(s, de6 + (uint32_t)(l - h - 0x80) * 0x120u, x >> 1 & 0xFF, 0x60, 3); return; }
        if (l >= d) { riga_nota(s, de6 - 0x60u, 0, 0, 2); return; }        /* una riga sola, ripetuta: tinta unita */
        uint32_t base = de6;
        for (uint32_t t = 0x103D3Eu; m68k_read16(t) != 0xFFFF && t < 0x103D48u; t += 2) {
            base -= m68k_read16(t);
            d -= m68k_read16(t + 0xCu);
            if (l >= d) { riga_nota(s, base + (uint32_t)(l - d) * 0x60u, x * m68k_read16(t + 0x16u) / 100 & 0x3F, 0x30, 2); return; }
        }
        riga_nota(s, de6 - 0xC0u, 0, 0, 2);
        return;
    }
    if (l >= h + 0x40) {                                     /* il pavimento in prospettiva */
        int r = l - h - 0x40; if (r > 95) r = 191 - r; if (r < 0) r = 0;      /* finisce a 96 righe: oltre, a specchio */
        uint32_t d0 = (uint32_t)m68k_read16(0x1196CEu + (uint32_t)r * 2u) * (uint32_t)(camx >> 1 & 0x7F) >> 6 & 0xFFFCu;
        s->pt = dea + (uint32_t)r * 0xA0u + (uint32_t)(int32_t)s16(0x1191CEu + d0);
        s->scroll = m68k_read16(0x1191D0u + d0) >> 4 & 15; s->passo = 0x50; s->piani = 2; s->pav = r;
        return;
    }
    if (m68k_read8(0x102843u)) {                             /* mondo 4 */
        if (l >= h + 0x33) riga_nota(s, de6 + 0x1CB0u + (uint32_t)(l - h - 0x33) * 0x90u, camx >> 2 & 0xFF, 0x48, 2);
        else if (l >= h) riga_nota(s, de6 + (uint32_t)(l - h) * 0x90u, camx >> 3 & 0xFF, 0x48, 2);
        else if (0x80 - h + l >= 0) { riga_nota(s, de2 + (uint32_t)(0x80 - h + l) * 0x50u, 0, 0x28, 2); s->scroll = 0; }
        return;
    }
    if (l >= h) { riga_nota(s, de6 + (uint32_t)(l - h) * 0xB4u, (camx >> 2) % 0xA0, 0x3C, 3); return; }
    int d = h;
    for (uint32_t i = 0; i < 6; i++) {                       /* le nuvole, dall'orizzonte in su */
        d -= m68k_read16(0x104428u + i * 2u);
        if (l >= d) { riga_nota(s, de2 + m68k_read16(0x104434u + i * 2u) + (uint32_t)(l - d) * 0x78u, s16(0x104440u + i * 4u), 0x3C, 2); return; }
    }
}

/* il colore (0 = trasparente) del punto x, contato dal primo letto dal fetch */
static int sfondo_punto(const sfondo_t *s, int i, int periodo) {
    if (s->pav >= 0) {
        if (i < 16 || i >= 320) {                            /* la prima parola non si vede mai e a volte non e' disegno */
            int p = m68k_read16(0x1196CEu + (uint32_t)s->pav * 2u), n = i - 16, k = n * 2 / p;  /* si ripete ogni p/2 */
            if (n < 0) k--;
            n -= k * p / 2;
            if (n < 0) n += p / 2;
            i = n + 16;
        }
    } else if (i < 0 || i >= 320) {
        int p = periodo > 0 ? periodo * 8 : 640;
        i %= p; if (i < 0) i += p;
        if (periodo < 0 && i >= 320) i = 639 - i;
    }
    int v = 0;
    uint32_t a = s->pt + (uint32_t)(i >> 3);
    if (a + 3 * s->passo >= g_amiga_mem_size) return 0;
    for (int p = 0; p < s->piani; p++) v |= (g_amiga_mem[a + (uint32_t)p * s->passo] >> (7 - (i & 7)) & 1) << p;
    return v;
}

/* ------------------------------------------------------------ i colori delle righe */
/* le MOVE di colore del gioco, una per riga: valgono finche' un'altra non cambia lo stesso registro */
static void colori_tabella(uint32_t base, int riga, uint32_t *tav) {
    riga += 32;                                              /* le prime 32 preparano i registri prima dello schermo */
    for (int i = riga > 31 ? riga - 31 : 0; i <= riga; i++) {
        uint32_t v = m68k_read32(base + (uint32_t)i * 4u), r = v >> 16;
        if (r >= 0x182u && r <= 0x19Eu) tav[(r - 0x180u) / 2u] = rgb12((uint16_t)v);
    }
}

static void colori_riga(int l, int camy, int su, int h, uint32_t *tav) {
    if (m68k_read8(0x102840u) || m68k_read8(0x102844u)) return;       /* grotte dei ragni e ultimo mondo: colori fissi */
    if (!m68k_read8(0x102845u) && camy + l >= -32) colori_tabella(m68k_read32(0x117DBEu), camy + l, tav);
    lionheart_nuvole_colori(camy + l + 32, tav);
    uint32_t c;
    if (m68k_read8(0x102841u)) {
        colori_tabella(m68k_read32(0x117DC2u), 160 - h + l, tav);
        c = lionheart_cielo_indice(160 - h + l);
    } else {                                                 /* il cielo segue la telecamera: oltre l'ultima riga usata non c'e' */
        int d = m68k_read8(0x117CC2u) == 6 ? 1 : 2, i = ((camy - su) >> d) + l, fine = (m68k_read16(0x115D6Eu) >> d) + ALTEZZA - 1;
        c = lionheart_cielo_indice(i > fine ? fine : i);
    }
    if (c) tav[0] = c;
}

/* la riga r del quadro e' sott'acqua? lo dicono i suoi colori */
static int sommersa(const amiga_riga_t *r) {
    if (!m68k_read8(0x102842u)) return 0;
    for (uint32_t a = 0x2000u; a < 0x2010u; a += 4) {
        uint32_t c = m68k_read16(a);
        if (c < 0x182u || c > 0x19Eu || r->tavolozza[(c - 0x180u) / 2u] != rgb12(m68k_read16(a + 2))) return 0;
    }
    return 1;
}

static void colori_acqua(uint32_t *tav) {                    /* la lista del copper sotto il pelo dell'acqua */
    for (uint32_t a = 0x2000u; a < 0x2080u; a += 4) {
        uint32_t r = m68k_read16(a);
        if (r >= 0x180u && r <= 0x19Eu && !(r & 1)) tav[(r - 0x180u) / 2u] = rgb12(m68k_read16(a + 2));
        if (r == 0x180u) break;                              /* il fondo e' l'ultimo, dopo una WAIT */
    }
}

/* ------------------------------------------------------------ la vista */
static int a_passi(int v, int meta) { return v < meta - PASSO_LIM ? v + PASSO_LIM : v > meta + PASSO_LIM ? v - PASSO_LIM : meta; }
static int entro(int v, int a, int b) { return v > b ? (b < a ? a : b) : v < a ? a : v; }

/* sulla nave volante ($102845) il segnale resta acceso dallo scontro sotto lo scafo fino in fondo, ponte compreso, e la
 * mappa e' una sola: li' la vista resta aperta */
static int boss(void) { return m68k_read8(0x102FCBu) || (m68k_read8(0x102FC8u) && !m68k_read8(0x102845u)); }

/* Il bordo dell'acqua: sprite 0 e 1 ripetuti ogni 32 punti, 16 righe, 7 disegni gia' pronti per 16 posizioni ($11453A).
 * Il colore (1-3) del punto x di quella riga.  Appena il bordo esce dal suo quadro il gioco smette di muoverlo
 * ($114398): da li' in poi il disegno lo fa avanzare onde() */
static int s_onda;
static void onde(int visibile) {
    static int gioco = -1, prima;
    int g = m68k_read16(0x1145FCu);
    if (g != gioco) gioco = s_onda = g;
    else if (visibile && !prima && (s_onda += m68k_read8(0x102843u) ? 1 : 2) >= 0x1C) s_onda = 0;
    prima = visibile;
}
static int erba(int riga, int x, int camx) {
    uint32_t d4 = (uint32_t)(~camx & 31) >> 1, a = d4 ? 0x15D360u + d4 * 0x380u : 0x17BE44u;
    a += (uint32_t)(s_onda & 0x1C) * 32u + (uint32_t)riga * 4u + (x & 16 ? 0x40u : 0u);
    int b = 15 - (x & 15);
    return (m68k_read16(a) >> b & 1) | (m68k_read16(a + 2) >> b & 1) << 1;
}

/* la riga dell'orizzonte per una telecamera a camy ($103CAC) */
static int orizzonte(int camy) {
    int d = s_righe * 16 - camy, h;
    if (m68k_read8(0x102845u)) h = (d - 0xE0) * 100 / 120 - 0x70;
    else if (m68k_read8(0x117CC3u) == 1) h = (d >> 2) - 14;
    else h = (d >> 3) + 19;
    return h > 0x80 ? 0x80 : h;
}

/* La luna: sprite 6 e 7 non attaccati (colori 29-31) nelle righe 18-49, fermi sullo schermo e dietro a tutto.  I suoi
 * colori sono quelli del cielo di altre righe (lionheart_cielo.c).  Gli altri sprite (Valdyn, la scia della spada, il
 * bordo dell'acqua) stanno con il primo piano */
static int della_luna(int l, uint8_t m) { return l >= 18 && l < 50 && (m == 7 || m == 8); }
static uint32_t luna(int l, int x, int h) {
    if (l < 18 || l >= 50 || x < 0 || x >= s_gw) return 0;
    int k = amiga_hw_sprite_interi()[l * AMIGA_LARGHEZZA + x];
    const amiga_riga_t *r = k >= 29 ? amiga_hw_riga(l) : NULL;
    if (!r) return 0;
    uint32_t b = 0x7C2D4u + (uint32_t)l * 0x24u;
    if (m68k_read8(0x102841u))
        for (int n = 0; n < 3; n++)
            if (m68k_read16(b + 8u + (uint32_t)n * 4u) == 0x180u + (uint32_t)k * 2u) return lionheart_cielo_indice(160 - h + l + (n == 0 ? 21 : n == 1 ? 14 : 4));
    return r->tavolozza[k & 31];
}

/* In sella il gioco disegna la cavalcatura con due file di sprite, la testa (24 righe) e il corpo, e non carica quella che
 * comincia sotto il suo quadro ($104040, $1040EA).  Con lo zoom li' sotto si vede ancora: il punto si legge dalle stesse
 * tabelle ($1043B4 il corpo e la sua altezza, $1043EC la testa) */
static uint32_t cavalcatura(const foto_t *f, int x, int l, const uint32_t *tav) {
    uint32_t i = (uint32_t)f->cav_posa * 2u, a;
    int h = m68k_read16(0x1043D0u + i), riga = l - (f->cav_y - h), passo;
    if (riga >= h || riga < -24) return 0;
    if (riga >= 0) { x -= f->cav_x + 0x81; a = m68k_read16(0x1043B4u + i); passo = h * 4; if (x >= 64) return 0; }
    else { riga += 24; x -= f->cav_x + 0x9F; a = m68k_read16(0x1043ECu + i); passo = 0x60; if (x >= 32) return 0; }
    if (x < 0) return 0;
    a += (m68k_read32(0x117E06u) & 0xFFFFFFu) + (uint32_t)(x / 16 * 2 * passo + riga * 4);
    int b = 15 - (x & 15), c = 0;
    for (uint32_t k = 0; k < 4; k++) c |= (m68k_read16(a + (k & 1) * 2u + (k >> 1) * (uint32_t)passo) >> b & 1) << k;
    /* i quattro colori che il gioco cambia per lei ($116A1E) */
    return !c ? 0 : c == 1 ? rgb12(0x8B8) : c == 2 ? rgb12(0x676) : c == 3 ? rgb12(0x343) : c == 11 ? rgb12(0xADA) : tav[16 + c];
}

/* arriva la nave: la mappa e' gia' la sua, la telecamera ancora in fondo a quella di prima */
static int cambio_mappa(int camx) { return m68k_read8(0x102845u) && m68k_read8(0x102FC8u) && camx > 4000; }

static void calcola_vista(int nuovo, int margine) {
    int lim[4] = { m68k_read16(0x115D68u) + margine, m68k_read16(0x115D6Au) + margine + s_gw,
                   m68k_read16(0x115D6Cu) + 16, m68k_read16(0x115D6Eu) + 16 + ALTEZZA };
    if (nuovo || !s_lim_ok) memcpy(s_lim, lim, sizeof lim);
    for (int i = 0; i < 4; i++) s_lim[i] = a_passi(s_lim[i], lim[i]);
    s_lim_ok = 1;
    /* il quadro del gioco sta sempre dentro */
    int a = s_lim[0] < s_gx ? s_lim[0] : s_gx, b = s_lim[1] > s_gx + s_gw ? s_lim[1] : s_gx + s_gw;
    int c = s_lim[2] < s_gy ? s_lim[2] : s_gy, d = s_lim[3] > s_gy + ALTEZZA ? s_lim[3] : s_gy + ALTEZZA;
    int strada = 0;
    if (m68k_read8(0x102845u)) {                             /* in sella la strada e' uno sfondo: la vista non ci va sotto */
        strada = m68k_read16(0x115D6Eu) + 16 + 144;     /* la sua prima riga */
        if (d > strada) d = strada > s_gy + ALTEZZA ? strada : s_gy + ALTEZZA;
        /* quando arriva la nave il gioco passa alla sua mappa, dalla fine di una all'inizio dell'altra: fermandosi a quei
         * due bordi la vista scattava di 100 punti.  Oltre non c'e' primo piano, solo lo sfondo che continua */
        if (m68k_read8(0x102FC8u) && !cambio_mappa(s_gx)) a = s_gx - AMIGA_LARGHEZZA; else b = s_gx + s_gw + AMIGA_LARGHEZZA;
    }
    float t = s_chiuso, z = 1.0f + (float)(g_amiga_zoom - 100) / 100.0f * (1.0f - t * t * (3.0f - 2.0f * t));
    if (z * (float)s_gw > (float)(b - a)) z = (float)(b - a) / (float)s_gw;
    if (z * ALTEZZA > (float)(d - c)) z = (float)(d - c) / ALTEZZA;
    s_vw = (int)(z * (float)s_gw + 0.5f) & ~1; s_vh = (int)(z * ALTEZZA + 0.5f) & ~1;
    if (s_vw < s_gw) s_vw = s_gw;
    if (s_vh < ALTEZZA) s_vh = ALTEZZA;
    s_vx = entro(s_gx - (s_vw - s_gw) / 2, a, b - s_vw);
    s_vy = entro(s_gy - (s_vh - ALTEZZA) / 2, c, d - s_vh);
    /* in sella la vista si stacca dalla strada piano: se no, salendo con la piattaforma, partiva di colpo */
    int m = (s_vh - ALTEZZA) / 2, e = s_gy - m - (strada - s_vh);
    if (strada && m && e > -m && e < m) { int y = s_gy - m - (e + m) * (e + m) / (4 * m); if (y < s_vy && y >= c) s_vy = y; }
    /* lo sfondo si calcola per una telecamera al centro della vista: se la vista e' ferma sta fermo.  In sella scorre da
     * solo: di lato non segue la telecamera nemmeno quando la vista si ferma al bordo e il quadro del gioco no; in
     * verticale la strada fa parte del quadro, e si corregge solo in cima alla mappa, dove la vista non sale */
    s_cx = (s_vw - s_gw) / 2; s_cy = (s_vh - ALTEZZA) / 2;
    if (m68k_read8(0x102845u)) { if (s_vy > c || s_gy - s_vy >= s_cy) s_cy = s_gy - s_vy; }
    s_ccx = s_vx + s_cx - margine; s_ccy = s_vy + s_cy - 16;
}

/* ------------------------------------------------------------ prova: quanto la scena rifatta e' uguale al quadro */
static void confronta(const foto_t *f, int piani) {
    static int volte; if (volte++ % prova()) return;
    const uint8_t *st = amiga_hw_strato();
    const uint32_t *so = amiga_hw_sotto();
    int male1 = 0, male2 = 0, malep[32] = { 0 }, malec = 0, n = 0, n2 = 0, primo2 = -1, rx0 = 999, rx1 = -1, ry0 = 999, ry1 = -1;
    for (int l = 0; l < ALTEZZA; l++) {
        const amiga_riga_t *r = amiga_hw_riga(l);
        if (!r) continue;
        int sott = sommersa(r);
        uint32_t tav[32]; memcpy(tav, r->tavolozza, sizeof tav);
        colori_riga(l, f->camy, f->su, f->h, tav);
        for (int k = 1; k < 32; k++) malep[k] += tav[k] != r->tavolozza[k];
        int dc = 0; for (int k = 0; k < 24; k += 8) { int q = (int)(tav[0] >> k & 255) - (int)(r->tavolozza[0] >> k & 255); if (q > 17 || q < -17) dc = 1; }
        malec += dc;
        sfondo_t s; sfondo_riga(&s, l, f->h, f->camx);
        int j = l + s_gy - s_vy, m2 = 0;
        for (int x = 0; x < s_gw; x++) {
            int c = s_tela[j][x + s_gx - s_vx + LATO], dbl = r->con0 >> 10 & 1;
            uint32_t vero = so[l * AMIGA_LARGHEZZA + x], mio = c >= 32 ? mezza(r->tavolozza[c - 32]) : r->tavolozza[c];
            n++;
            if (c ? vero != mio : st[l * AMIGA_LARGHEZZA + x] == 1) {
                if (sott) continue;                          /* l'onda sott'acqua sposta le righe */
                male1++; if (x < rx0) rx0 = x; if (x > rx1) rx1 = x; if (l < ry0) ry0 = l; if (l > ry1) ry1 = l;
            }
            else if (!c && dbl) {
                int v = s.piani ? sfondo_punto(&s, x - r->primo - s.scroll, lionheart_largo_periodo(s.pt)) : 0;
                n2++;
                if ((st[l * AMIGA_LARGHEZZA + x] == 2) != (v != 0) || (v && r->tavolozza[8 + v] != vero)) m2++;
            }
        }
        male2 += m2; if (m2 > 8 && primo2 < 0) primo2 = l;
    }
    fprintf(stderr, "[prova] q%llu cam %d,%d H %d piani %d ogg %d vista %d,%d %dx%d: PF1 %d/%d PF2 %d/%d (riga %d) V %d,%d corsa %d cielo %d colori", (unsigned long long)g_os_quadri, f->camx, f->camy, f->h, piani, f->n,
            s_vx, s_vy, s_vw, s_vh, male1, n, male2, n2, primo2, m68k_read16(0x113216u), m68k_read16(0x11321Au), f->corsa, malec);
    for (int k = 1; k < 16; k++) fprintf(stderr, " %d", malep[k]);
    if (male1) fprintf(stderr, " resti x %d-%d y %d-%d", s_gx + rx0, s_gx + rx1, s_gy + ry0, s_gy + ry1);
    fprintf(stderr, "\n");
}

/* ------------------------------------------------------------ il quadro a meta' strada (in volo) */
#define DRAGO       0x10E98Eu                                /* coda, corpo e ali */
#define DRAGO_TESTA 0x102FA8u
#define SALTO 48                                             /* di piu' in un giro: e' un altro oggetto */
static int media(int a, int b) { return (a + b) >> 1; }
static const ogg_t *stesso(const foto_t *p, const ogg_t *a) {
    for (int k = 0; p && k < p->n; k++) if (p->ogg[k].posto == a->posto && p->ogg[k].def == a->def) return &p->ogg[k];
    return NULL;
}
/* il pezzo piu' a destra del corpo, la sella: ha un'immagine sola */
static const ogg_t *sella(const foto_t *p) {
    const ogg_t *s = NULL;
    for (int k = 0; k < p->n; k++) if (p->ogg[k].def == DRAGO && (!s || p->ogg[k].x > s->x)) s = &p->ogg[k];
    return s;
}
/* da b ad a in un giro, z il giro prima: quanto togliere ad a per metterlo a meta' strada.  Un'immagine nuova puo' avere un
 * altro punto d'appoggio, e la posizione salta senza che l'oggetto si muova: allora vale la velocita' di prima */
static int mezzo_passo(int a, int b, int z, int altra) {
    int d = a - b;
    if (altra && abs(d - (b - z)) > 4) d = b - z;
    return d - (d >> 1);
}
static void meta_strada(foto_t *m, const foto_t *p, const foto_t *f) {
    const foto_t *pp = &s_foto[(f->serie - 2) % N_FOTO];
    if (pp->serie != f->serie - 2) pp = NULL;
    *m = *f;
    m->camx = media(p->camx, f->camx); m->camy = media(p->camy, f->camy);
    if (abs(f->vx - p->vx) < SALTO && abs(f->vy - p->vy) < SALTO) { m->vx = media(p->vx, f->vx); m->vy = media(p->vy, f->vy); }
    int dx = f->vx - m->vx, dy = f->vy - m->vy;              /* il drago va con la sella: nei salti Valdyn si stacca */
    const ogg_t *s1 = sella(f), *s0 = sella(p);
    if (s1 && s0 && s1->img == s0->img && abs(s1->x - s0->x) < SALTO && abs(s1->y - s0->y) < SALTO) {
        dx = s1->x - media(s1->x, s0->x); dy = s1->y - media(s1->y, s0->y);
    }
    m->n = 0;
    for (int i = 0; i < f->n; i++) {
        const ogg_t *a = &f->ogg[i], *b = stesso(p, a), *z = stesso(pp, a);
        if (!b && a->def != DRAGO && a->def != DRAGO_TESTA) continue;      /* appena nato: si vede dal quadro dopo */
        ogg_t *o = &m->ogg[m->n++];
        *o = *a;
        /* il drago e' fatto di pezzi che a ogni posa cambiano punto d'appoggio: si sposta tutto intero */
        if (a->def == DRAGO || a->def == DRAGO_TESTA) { o->x -= dx; o->y -= dy; continue; }
        if (abs(a->x - b->x) < SALTO && abs(a->y - b->y) < SALTO) {
            int altra = z && a->img != b->img && abs(b->x - z->x) < SALTO && abs(b->y - z->y) < SALTO;
            o->x -= mezzo_passo(a->x, b->x, altra ? z->x : 0, altra); o->y -= mezzo_passo(a->y, b->y, altra ? z->y : 0, altra);
        }
    }
}

/* ------------------------------------------------------------ la composizione */
static int s_prove[6];
static void componi(void) {
    static uint32_t q[AMIGA_LARGHEZZA * AMIGA_ALTEZZA];
    int largo = lionheart_largo_attivo();
    int volo = in_volo();
    if ((g_amiga_zoom <= 100 && !volo) || !lionheart_in_partita()) { s_vw = 0; s_lim_ok = 0; s_chiuso = 0; return; }
    /* la prima riga del livello: con 6 piani (le grotte dei ragni) le prime 20 sono una fascia nera col pannello */
    int l0 = 0;
    while (l0 < 24 && amiga_hw_riga(l0) && (amiga_hw_riga(l0)->con0 >> 12 & 7) == 1) l0++;
    if (l0 == 24) l0 = 0;
    const amiga_riga_t *r0 = amiga_hw_riga(l0), *r1 = amiga_hw_riga(l0 + 1);
    int passo = r0 && r1 ? (int)(r1->pt[0] - r0->pt[0]) : 0;
    uint32_t pt0 = r0 ? (r0->pt[0] - (uint32_t)(l0 * passo)) & 0xFFFFFEu : 0;
    int gw = largo ? 344 : 280, nuovo;
    const foto_t *f = NULL;
    for (uint32_t k = 0; r0 && k < N_FOTO && k < s_serie; k++) {
        const foto_t *g = &s_foto[(s_serie - k) % N_FOTO];
        if (g->serie == s_serie - k && g->pt == pt0 && g->fine == (r0->con1 & 15)) { f = g; break; }
    }
    if (!f && prova() && g_os_quadri % 200 == 0 && r0) fprintf(stderr, "[prova] q%llu niente foto: l0 %d con0 %04X pt %06X pt0 %06X passo %X con1 %04X foto %06X %d serie %u\n", (unsigned long long)g_os_quadri, l0, r0->con0, r0->pt[0], pt0, passo, r0->con1, s_foto[s_serie % N_FOTO].pt, s_foto[s_serie % N_FOTO].fine, s_serie);
    if (!f) {                                                /* schermo spento o altra schermata: la misura non salta */
        if (g_amiga_zoom > 100 && s_vw && r0 && !(r0->con0 >> 12 & 7) && s_ultimo + 100 > g_os_quadri) amiga_hw_vista(s_vw, s_vh);
        return;
    }
    nuovo = s_da_capo || s_ultimo + 100 < g_os_quadri;       /* dopo un savestate o una pausa lunga la vista e' gia' a posto */
    s_da_capo = 0;
    int c0 = r0->con0, piani_tot = c0 >> 12 & 7, dbl = c0 >> 10 & 1, piani = dbl ? 3 : piani_tot;
    /* in volo: il quadro a meta' strada, la prima volta che si vede un giro nuovo */
    static foto_t meta;
    static uint32_t mostrata;
    int volo_boss = m68k_read8(0x117CC2u) == 6 && m68k_read8(0x102FC8u);
    int mezzo = 0, dsx = 0, dsy = 0;                         /* dsx, dsy: quanto lo sprite di Valdyn e' avanti */
    if (volo) {
        const foto_t *p = &s_foto[(f->serie - 1) % N_FOTO];
        if (f->serie == mostrata + 1 && !nuovo && !(volo_boss && s_sposta_col == -99) && p->serie == mostrata && abs(f->camx - p->camx) < SALTO && abs(f->camy - p->camy) < SALTO) {
            meta_strada(&meta, p, f);
            dsx = f->vx - f->camx - (meta.vx - meta.camx); dsy = f->vy - f->camy - (meta.vy - meta.camy);
            mezzo = 1;
        }
        mostrata = f->serie;
        if (mezzo) f = &meta;
    }
    s_gw = gw; s_gx = f->camx + 1 - r0->primo;          /* il fetch: 24 punti con PF2, 20 senza */ s_gy = f->camy + 16;
    if (nuovo) s_chiuso = boss() ? 1.0f : 0.0f;
    else if (boss()) s_chiuso = s_chiuso + 1.0f / PASSI > 1 ? 1 : s_chiuso + 1.0f / PASSI;
    else s_chiuso = s_chiuso - 1.0f / PASSI < 0 ? 0 : s_chiuso - 1.0f / PASSI;
    calcola_vista(nuovo, 1 - r0->primo);
    s_corsa_foto = f->corsa;
    s_ultimo = g_os_quadri;
    if (s_vw == s_gw && s_vh == ALTEZZA && !prova() && !mezzo && !volo_boss) return;

    /* la mappa di adesso puo' essere gia' quella dopo (la nave), con lo schermo ancora su quella di prima */
    if (!s_copia || (!m68k_read8(0x102FCBu) && f->fase == m68k_read8(0x102FC8u) && !cambio_mappa(f->camx))) copia_livello();
    colonna_del_boss(volo_boss, m68k_read16(0x103326u));
    s_vx -= LATO; s_vw += 2 * LATO;
    disegna_tile(piani);
    for (int i = 0; i < f->n; i++) disegna_oggetto(&f->ogg[i], piani);
    s_vx += LATO; s_vw -= 2 * LATO;
    if (prova() && !mezzo) confronta(f, piani);
    /* l'altezza dell'acqua ($114602) che si vede e' quella del quadro prima: la lista del copper si prepara in anticipo.
     * Il boss del primo mondo toglie l'acqua: resta quella di prima */
    static int pelo, pelo_dopo;
    int col_bordo = m68k_read16(0x1145FEu) == 0xFFFFu;        /* un quadro col bordo e uno senza */
    if (!m68k_read8(0x102FCBu)) {
        int p = m68k_read8(0x102842u) ? s16(0x114602u) : 0x7FFF;
        pelo = nuovo || (pelo_dopo == 0x7FFF) != (p == 0x7FFF) ? p : pelo_dopo;
        pelo_dopo = p;
    }
    int acqua0 = pelo == 0x7FFF ? pelo : pelo - f->camy;     /* il pelo; la prima riga sommersa e' quella dopo se non c'e' il bordo */
    int acqua = acqua0 == 0x7FFF ? acqua0 : acqua0 + !col_bordo;
    /* il bordo dell'acqua fuori dal quadro: un quadro si' e uno no, come fa il gioco ($1145FE) */
    onde(col_bordo);
    int bordo0 = m68k_read8(0x102842u) && !m68k_read8(0x102FCBu) && col_bordo ? acqua0 - 8 : 0x7FFF;
    uint32_t col_erba[4] = { 0 };
    for (uint32_t k = 0x328Cu; k < 0x3300u; k += 4) {
        uint32_t c = m68k_read16(k);
        if ((c == 0x1A2u || c == 0x1A4u || c == 0x1A6u) && !col_erba[(c - 0x1A0u) / 2u]) col_erba[(c - 0x1A0u) / 2u] = rgb12(m68k_read16(k + 2));
    }
    int primo = r0->primo, wy0 = s_gy - s_vy, wx0 = s_gx - s_vx;
    int ch = f->h + orizzonte(s_ccy) - orizzonte(f->camy);
    int in_sella = m68k_read8(0x102845u) != 0, diw = m68k_read16(0x7C11Eu) & 0xFF, cambio = cambio_mappa(f->camx);
    if (prova() && in_sella) {                               /* la cavalcatura calcolata contro gli sprite veri */
        /* la posa del quadro contro le vicine: vince quella giusta */
        int male[3] = { 0 }, n = 0; uint8_t m;
        for (int k = 0; k < 3; k++) {
            foto_t g = *f; g.cav_posa = (f->cav_posa + 13 + k) % 14;
            for (int l = 60; l < ALTEZZA; l++) for (int x = -40; x < 100; x++) {
                const amiga_riga_t *q = amiga_hw_riga(l);
                uint32_t c = cavalcatura(&g, x + diw, l, q ? q->tavolozza : r0->tavolozza), v = amiga_hw_sprite_oltre(x, l, &m);
                if (c) { n += k == 1; male[k] += v != c; }
            }
        }
        fprintf(stderr, "[cavalcatura] q%llu punti %d diversi %d (posa prima %d, dopo %d) posa %d cav %d,%d adesso %d\n", (unsigned long long)g_os_quadri,
                n, male[1], male[0], male[2], f->cav_posa, f->cav_x, f->cav_y, (m68k_read16(0x104426u) >> 3) % 14);
    }
    int rifai = cambio || !in_sella || s_cx != wx0 || s_cy != wy0;       /* anche dentro il quadro del gioco lo sfondo e' il nostro */
    int sposta = 0;                                          /* le nuvole vere, un giro avanti o indietro */
    if (dbl && !rifai) {
        sfondo_t t; sfondo_riga(&t, l0, f->h, f->camx);
        sposta = (int)((r0->pt[1] & ~1u) - t.pt) * 8 - (r0->con1 >> 4 & 15) + t.scroll;
        if (!t.piani || sposta > 8 || sposta < -8) sposta = 0;
    }
    uint32_t *fb = amiga_hw_quadro_scrivibile();
    const uint8_t *masc = amiga_hw_maschera_sprite();
    const uint32_t *sotto = amiga_hw_sotto();
    for (int j = 0; j < s_vh; j++) {
        int l = j - wy0, dentro = l >= l0 && l < ALTEZZA;
        const amiga_riga_t *r = dentro ? amiga_hw_riga(l) : NULL;
        if (r && (r->con0 >> 12 & 7) < 3) r = NULL;          /* riga spenta (in fondo alle grotte) */
        /* l'ultima riga, quando il pelo ci arriva: il gioco ci lascia il nero di fondo, e nel suo quadro non si nota */
        if (r && l == ALTEZZA - 1 && r->tavolozza[0] == 0xFF000000u) {
            uint32_t t[32]; memcpy(t, r->tavolozza, sizeof t);
            if (l < acqua) colori_riga(l, f->camy, f->su, f->h, t); else colori_acqua(t);
            if (t[0] != 0xFF000000u) r = NULL;
        }
        uint32_t tav[32], *out = &q[j * AMIGA_LARGHEZZA];
        sfondo_t s;
        int onda = 0, davanti = 0, pf1_suo = 0;
        sfondo_t p1 = { 0 };
        int lc = j - s_cy, sotto_acqua = r ? sommersa(r) : l >= acqua;
        const uint8_t *ms = masc + (r ? l : 0) * AMIGA_LARGHEZZA, *st = amiga_hw_strato() + (r ? l : 0) * AMIGA_LARGHEZZA;
        const uint32_t *so = sotto + (r ? l : 0) * AMIGA_LARGHEZZA;
        int striscia = m68k_read8(0x102FCBu);                /* i tile sono gli stessi della striscia del pavimento */
        if (r) {
            memcpy(tav, r->tavolozza, sizeof tav);
            int passo_ok = (int)(r->pt[0] - pt0) - l * passo;
            if (striscia) onda = 0;
            else if (passo_ok > 16 || passo_ok < -16) {      /* PF1 non e' il livello: uno sfondo anche lui (in sella) */
                pf1_suo = 1;
                p1.pt = r->pt[0] & ~1u; p1.passo = r->pt[2] - r->pt[0]; p1.piani = 3; p1.scroll = r->con1 & 15; p1.pav = -1;
            } else onda = passo_ok * 8 - (r->con1 & 15) + (r0->con1 & 15);
            memset(&s, 0, sizeof s); s.pav = -1;
            int n = r->con0 >> 12 & 7;
            /* nei quadri col bordo dell'acqua il gioco spegne lo sfondo nelle 8 righe prima del pelo: qui resta */
            int prima_del_pelo = piani_tot > 3 && l < acqua && l >= acqua - 12 && !sotto_acqua;
            if (rifai && dbl && !(pf1_suo && in_sella) && ((r->con0 & 0x400 && n > 3) || striscia || prima_del_pelo)) {
                sfondo_riga(&s, lc, ch, s_ccx);
                if (sotto_acqua && n > 3) {                  /* l'onda che il gioco da' a questa riga */
                    sfondo_t t; sfondo_riga(&t, l, f->h, f->camx);
                    int d = (int)((r->pt[1] & ~1u) - t.pt) * 8 - (r->con1 >> 4 & 15) + t.scroll;
                    if (t.piani && d > -40 && d < 40) s.scroll -= d;
                }
            } else if (r->con0 & 0x400 && n > 3) {
                sfondo_t t; sfondo_riga(&t, l, f->h, f->camx);
                s.pt = r->pt[1] & ~1u; s.passo = r->pt[3] - r->pt[1]; s.piani = n / 2; s.scroll = r->con1 >> 4 & 15;
                s.pav = t.pav;
            }
            if (rifai && !(in_sella && !cambio && s_cy == wy0)) {      /* alla stessa altezza i colori sono quelli veri */
                uint32_t t2[32]; memcpy(t2, tav, sizeof t2);
                if (!sotto_acqua) colori_riga(lc, s_ccy, f->su, ch, t2); else if (striscia) colori_acqua(t2);
                tav[0] = t2[0];
                if (dbl) memcpy(tav + 8, t2 + 8, 8 * sizeof tav[0]);
            }
            davanti = r->con2 >> 6 & 1;
        } else {
            const amiga_riga_t *v = amiga_hw_riga(l < l0 ? l0 : ALTEZZA - 1);
            memcpy(tav, v ? v->tavolozza : r0->tavolozza, sizeof tav);
            if (l < acqua) colori_riga(lc, s_ccy, f->su, ch, tav);
            else colori_acqua(tav);
            /* l'onda prosegue sotto il quadro: blocchi di 8 righe, che nei quadri col bordo cominciano una riga prima */
            if (m68k_read8(0x102842u) && !m68k_read8(0x102843u)) {
                int k = l - acqua0 - 1 - !col_bordo;
                if (k >= 0) onda = -f->onde[k / 8 < 23 ? k / 8 : 23];
            }
            sfondo_riga(&s, lc, ch, s_ccx);
            if (l < l0) s.scroll -= sposta;
        }
        int periodo = s.piani ? lionheart_largo_periodo(s.pt) : 0, per1 = pf1_suo ? lionheart_largo_periodo(p1.pt) : 0;
        for (int i = 0; i < s_vw; i++) {
            int x = i - wx0, dentro_x = r && x >= 0 && x < s_gw;
            if (dentro_x && !rifai) { memcpy(out + i, fb + l * AMIGA_LARGHEZZA, (size_t)s_gw * 4u); i += s_gw - 1; continue; }
            /* Valdyn e la cavalcatura fuori dal quadro del gioco, a lato e sotto: gli sprite li' sono tagliati */
            if (mezzo) {                                     /* Valdyn, a meta' strada anche lui */
                uint8_t m; uint32_t cs = l + dsy >= 18 ? amiga_hw_sprite_oltre(x + dsx, l + dsy, &m) : 0;
                if (cs) { out[i] = cs; continue; }
            } else if (l >= 18 && (x < 0 || x >= s_gw || l >= ALTEZZA)) {
                uint8_t m; uint32_t cs = amiga_hw_sprite_oltre(x, l, &m);
                if (cs && !della_luna(l, m)) { out[i] = cs; continue; }
                if (l >= ALTEZZA && in_sella && (cs = cavalcatura(f, x + diw, l, tav)) != 0) { out[i] = cs; continue; }
            }
            /* gli sprite del quadro: Valdyn e il bordo dell'acqua; la luna va con lo sfondo, il pannello agli angoli */
            if (!mezzo && dentro_x && l >= 18 && ms[x] && !della_luna(l, ms[x])) { out[i] = fb[l * AMIGA_LARGHEZZA + x]; continue; }
            /* negli ultimi 16 punti ai lati il gioco disegna in ritardo chi entra: li' vale la scena rifatta */
            int suo = !mezzo && dentro_x && !davanti && (pf1_suo ? !in_sella || s_cx == wx0 : (!cambio && x >= 16 && x < s_gw - 16));
            if (suo && st[x] == 1) { out[i] = so[x]; continue; }
            int k = i + onda, c, v = 0;
            if (suo) c = 0;
            else c = pf1_suo ? sfondo_punto(&p1, (in_sella ? i - s_cx : x) - r->primo - p1.scroll, per1) : s_tela[j][k < -LATO ? 0 : k >= s_vw + LATO ? s_vw + 2 * LATO - 1 : k + LATO];
            if (dbl && s.piani && (!c || davanti)) v = sfondo_punto(&s, i - s_cx - primo - s.scroll, periodo);
            if (v) c = 8 + v;
            if (!c) {
                uint32_t m = sotto_acqua ? 0 : luna(lc, i - s_cx, ch);
                if (m) { out[i] = m; continue; }
                if (dentro_x && sotto_acqua && st[x] == 0) { out[i] = so[x]; continue; }
            }
            out[i] = c > DI_NAVE ? rgb12(NAVE_COLORI[c & 7]) : c >= 32 ? mezza(tav[c - 32]) : tav[c];
        }
        if (prova() && !mezzo && r && rifai && l >= 18 && s_cx == wx0 && s_cy == wy0) for (int x = 0; x < s_gw; x++) {
            s_prove[0]++; if (out[x + wx0] != fb[l * AMIGA_LARGHEZZA + x]) { s_prove[1 + (st[x] < 3 ? st[x] : 0)]++; if (sotto_acqua) s_prove[4]++; if (amiga_hw_sprite_interi()[l * AMIGA_LARGHEZZA + x]) s_prove[5]++; }
        }
        if (!r && l >= bordo0 && l < bordo0 + 16) for (int i = 0; i < s_vw; i++) {
            int c = erba(l - bordo0, i - wx0 - primo - 16 + (f->camx & 1), f->camx);
            if (c) out[i] = col_erba[c];
        }
        if (r && r->bordo_passo > 0) {                       /* il bordo dell'acqua (sprite ripetuti) prosegue */
            const uint8_t *m = masc + l * AMIGA_LARGHEZZA;
            for (int k = 0; k < r->bordo_passo; k++) for (int x = k; x < s_gw; x += r->bordo_passo) if ((m[x] & 0xF0) == 16) {
                for (int i = (wx0 + k) % r->bordo_passo; i < s_vw; i += r->bordo_passo)
                    if (i < wx0 || i >= wx0 + s_gw) out[i] = fb[l * AMIGA_LARGHEZZA + x];
                break;
            }
        }
    }
    if (prova() && s_prove[0]) { static int n; if (n++ % prova() == 0) fprintf(stderr, "[rifatto] q%llu punti %d male: cielo %d PF1 %d PF2 %d, in acqua %d, luna %d\n", (unsigned long long)g_os_quadri, s_prove[0], s_prove[1], s_prove[2], s_prove[3], s_prove[4], s_prove[5]); memset(s_prove, 0, sizeof s_prove); }
    /* il pannello (sprite, le prime 18 righe) va agli angoli della vista */
    if (!rifai) for (int l = 0; l < 18; l++) for (int x = 0; x < s_gw; x++)
        if (l >= l0 && masc[l * AMIGA_LARGHEZZA + x]) q[(l + wy0) * AMIGA_LARGHEZZA + x + wx0] = sotto[l * AMIGA_LARGHEZZA + x];
    for (int l = 0; l < 18; l++) for (int x = 0; x < s_gw; x++)
        if (masc[l * AMIGA_LARGHEZZA + x]) q[l * AMIGA_LARGHEZZA + (x < s_gw / 2 ? x : x + s_vw - s_gw)] = fb[l * AMIGA_LARGHEZZA + x];
    for (int j = 0; j < s_vh; j++) memcpy(fb + j * AMIGA_LARGHEZZA, q + j * AMIGA_LARGHEZZA, (size_t)s_vw * 4u);
    if (g_amiga_zoom > 100) amiga_hw_vista(s_vw, s_vh);
}

static void v_volo(char *b, size_t n) { snprintf(b, n, TT("Volo sul drago: %s", "Dragon flight: %s"), s_fluido ? "50 fps" : TT("25 fps (originale)", "25 fps (original)")); }
static void a_volo(int verso) {
    (void)verso;
    s_fluido = !s_fluido;
    char p[1100];
    amiga_percorso(p, sizeof p, "config", "volo.ini");
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "fluido=%d\n", s_fluido); fclose(f); }
}
static const amiga_voce_menu_t s_voci[] = { { v_volo, a_volo, NULL } };

void lionheart_zoom_avvia(void) {
    char p[1100];
    amiga_percorso(p, sizeof p, "config", "volo.ini");
    FILE *f = fopen(p, "r");
    if (f) { if (fscanf(f, "fluido=%d", &s_fluido) != 1) s_fluido = 1; fclose(f); }
    if (getenv("LIONHEART_VOLO")) s_fluido = atoi(getenv("LIONHEART_VOLO"));    /* prove: 0 = originale */
    amiga_menu_registra(0, s_voci, 1);
    g_amiga_zoom_possibile = 1;
    g_amiga_stato_caricato = lionheart_zoom_ricomincia;
    g_amiga_dopo_il_disegno = componi;
}
