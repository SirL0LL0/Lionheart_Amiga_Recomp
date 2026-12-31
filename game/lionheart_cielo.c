/* lionheart_cielo.c - la sfumatura del cielo a 24 bit.
 *
 * Il gioco cambia COLOR00 a ogni riga con il copper.  I colori vengono da una tabella ($117DBA) con DUE colonne di
 * parole per riga: a ogni giro ne usa una diversa ($116004), e le righe vicine oscillano tra due valori: cosi'
 * l'Amiga simulava i colori intermedi, ma sfarfalla.  Qui la tabella diventa una sfumatura continua: media delle due
 * colonne, poi lisciata restando entro TOLLERANZA dal colore originale; gli stacchi netti (l'orizzonte) restano.
 * Il copper chiede il colore a 24 bit per l'indirizzo della sua MOVE (g_amiga_colore_24): si risponde solo se la
 * parola scritta e' una delle due della tabella, quindi acqua, lampi e dissolvenze restano quelli del gioco.
 * Nel livello in volo anche le nuvole: i loro dieci colori cambiano a gradini, uno per riga, dalla tabella $117DBE (32 voci
 * prima dello schermo, poi una per riga), e facevano fasce di dieci righe.  Diventano dieci sfumature continue.
 * Anche i tre colori della luna (sprite 6-7, righe 18-49) vengono dalla tabella, 22, 32 e 39 righe piu' sotto. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "genesis_runtime.h"
#include "amiga_hw.h"
#include "amiga_menu.h"
#include "lionheart_cielo.h"

#define RIGHE_MAX  4096
#define TOLLERANZA 0.6f                                      /* in gradini da 4 bit */
#define STACCO     1.6f
#define GIRI       1500
#define BLOCCHI    0x7C2D4u                                  /* un blocco di copper di $24 byte per riga */
#define N_BLOCCHI  208u

static int s_acceso = 1;
static uint32_t s_base, s_fine_tab, s_riga;                              /* tabella in uso, sua riga in cima allo schermo */
static int s_righe;                                          /* righe pronte (0 = nessuna) */
static uint16_t s_copia[RIGHE_MAX][2];
static uint32_t s_fine[RIGHE_MAX];

/* La fine della tabella: il blocco caricato subito dopo ($1025C6-$102618).  Il gioco scrive $117DC2 solo con $102841
 * acceso e $117DBE solo con $102845 spento: negli altri casi ci resta il valore del livello prima (il livello in sella
 * sfumava 314 righe su 496, e lo schermo comincia dalla 272) */
static uint32_t fine_tabella(void) {
    return m68k_read32(m68k_read8(0x102841u) ? 0x117DC2u : m68k_read8(0x102845u) ? 0x117DC6u : 0x117DBEu);
}

/* liscia n righe di v (gradini da 4 bit) in u: entro TOLLERANZA dall'originale, senza passare gli stacchi */
static float s_w[RIGHE_MAX][3];
static void liscia(float (*v)[3], float (*u)[3], const uint8_t *taglio, int n) {
    for (int g = 0; g < GIRI; g++) {
        for (int i = 0; i < n; i++) {
            const float *p = taglio[i] ? u[i] : u[i - 1], *q = taglio[i + 1] ? u[i] : u[i + 1];
            for (int k = 0; k < 3; k++) {
                float x = (p[k] + q[k] + 2.0f * u[i][k]) * 0.25f, a = v[i][k] - TOLLERANZA, b = v[i][k] + TOLLERANZA;
                s_w[i][k] = x < a ? a : x > b ? b : x;
            }
        }
        memcpy(u, s_w, (size_t)n * sizeof u[0]);
    }
}
static uint32_t rgb24(const float *u) {
    uint32_t c = 0xFF;
    for (int k = 0; k < 3; k++) {
        float x = u[k] * 17.0f + 0.5f;
        c = c << 8 | (uint32_t)(x < 0 ? 0 : x > 255 ? 255 : x);
    }
    return c;
}

static void prepara(uint32_t base) {
    static float v[RIGHE_MAX][3], u[RIGHE_MAX][3];
    static uint8_t taglio[RIGHE_MAX + 1];                    /* taglio[i]: stacco tra la riga i-1 e la i */
    uint32_t fine = fine_tabella();
    int n = fine > base && fine - base < RIGHE_MAX * 4u ? (int)((fine - base) / 4u) : RIGHE_MAX;
    if (base + (uint32_t)n * 4u > g_amiga_mem_size) { s_righe = 0; return; }
    for (int i = 0; i < n; i++) {
        for (int c = 0; c < 2; c++) s_copia[i][c] = m68k_read16(base + (uint32_t)i * 4u + (uint32_t)c * 2u);
        for (int k = 0; k < 3; k++)
            u[i][k] = v[i][k] = ((s_copia[i][0] >> (8 - 4 * k) & 15) + (s_copia[i][1] >> (8 - 4 * k) & 15)) * 0.5f;
        taglio[i] = i == 0;
        for (int k = 0; k < 3 && i; k++) if (v[i][k] - v[i - 1][k] > STACCO || v[i - 1][k] - v[i][k] > STACCO) taglio[i] = 1;
    }
    taglio[n] = 1;
    liscia(v, u, taglio, n);
    for (int i = 0; i < n; i++) s_fine[i] = rgb24(u[i]);
    s_base = base;
    s_fine_tab = fine;
    s_righe = n;
}

/* ------------------------------------------------------------ le nuvole del livello in volo */
#define NUVOLE_MAX 1024
static uint32_t s_nuv_base, s_nuv_tab[NUVOLE_MAX];           /* la tabella com'era quando si e' preparata */
static int s_nuv_n, s_nuv_riga = -1;                              /* righe (0 = niente); la voce della prima riga dello schermo */
static uint16_t s_nuv_reg;                                   /* i registri che la tabella cambia */
static uint16_t s_nuv_12[NUVOLE_MAX][16];
static uint32_t s_nuv_24[NUVOLE_MAX][16];

static void prepara_nuvole(uint32_t base) {
    static float v[NUVOLE_MAX][3], u[NUVOLE_MAX][3];
    static uint8_t taglio[NUVOLE_MAX + 1];
    int n = 0;
    s_nuv_base = base; s_nuv_reg = 0;
    for (; n < NUVOLE_MAX && base + (uint32_t)n * 4u + 3u < g_amiga_mem_size; n++) {
        uint32_t w = m68k_read32(base + (uint32_t)n * 4u), r = w >> 16;
        if (r != 0xAEu && (r < 0x182u || r > 0x19Eu || (r & 1))) break;      /* $AE = nessun cambio */
        s_nuv_tab[n] = w;
        if (r != 0xAEu) s_nuv_reg |= (uint16_t)(1u << (r - 0x180u) / 2u);
    }
    s_nuv_n = n;
    taglio[0] = taglio[n] = 1;
    for (int k = 1; k < 16; k++) {
        if (!(s_nuv_reg >> k & 1)) continue;
        int da = 0; uint16_t c = 0;
        while (s_nuv_tab[da] >> 16 != 0x180u + (uint32_t)k * 2u) da++;
        c = (uint16_t)s_nuv_tab[da];                         /* prima della prima voce: quel colore */
        for (int i = 0; i < n; i++) {
            if (s_nuv_tab[i] >> 16 == 0x180u + (uint32_t)k * 2u) c = (uint16_t)s_nuv_tab[i];
            s_nuv_12[i][k] = c;
            for (int j = 0; j < 3; j++) u[i][j] = v[i][j] = (float)(c >> (8 - 4 * j) & 15);
        }
        liscia(v, u, taglio, n);
        for (int i = 0; i < n; i++) s_nuv_24[i][k] = rgb24(u[i]);
    }
}

/* A3 = la voce che va in cima alla lista: 32 righe prima dello schermo */
static void nuvole(void) {
    uint32_t base = m68k_read32(0x117DBEu), a = g_cpu.A[3] & 0xFFFFFFu;
    if (!s_acceso || m68k_read8(0x117CC2u) != 6 || m68k_read8(0x102FC8u) || a < base || base & 1) { s_nuv_riga = -1; return; }
    int buona = s_nuv_n && base == s_nuv_base;
    for (int i = 0; buona && i < s_nuv_n; i++) buona = m68k_read32(base + (uint32_t)i * 4u) == s_nuv_tab[i];
    if (!buona) prepara_nuvole(base);
    s_nuv_riga = (int)((a - base) / 4u) + 32;
    if (s_nuv_riga >= s_nuv_n) s_nuv_riga = -1;
}

void lionheart_nuvole_colori(int i, uint32_t *tav) {
    if (s_nuv_riga < 0 || !s_nuv_n || !s_acceso || m68k_read8(0x117CC2u) != 6) return;
    if (i >= s_nuv_n) i = s_nuv_n - 1;
    if (i < 0) i = 0;
    for (int k = 1; k < 16; k++) if (s_nuv_reg >> k & 1) tav[k] = s_nuv_24[i][k];
}

/* solo se nel registro c'e' il colore della tabella: lampi e dissolvenze restano quelli del gioco */
static void colori_riga_24(int y, const uint16_t *amiga, uint32_t *tav) {
    if (s_nuv_riga < 0 || !s_nuv_n || !s_acceso || m68k_read8(0x117CC2u) != 6) return;
    int i = s_nuv_riga + y;
    if (i < 1 || i + 1 >= s_nuv_n) return;
    for (int k = 1; k < 16; k++) {
        if (!(s_nuv_reg >> k & 1)) continue;
        uint16_t v = amiga[k] & 0xFFFu;
        /* anche il valore di poco prima: in fondo una voce della lista serve ad altro e il cambio salta */
        for (int j = i + 1; j >= 0 && j > i - 22; j--) if (v == s_nuv_12[j][k]) { tav[k] = s_nuv_24[i][k]; break; }
    }
}

/* aggancio $115E50: il gioco copia i colori del quadro; A0 = la parola della prima riga */
void lionheart_cielo_aggancio(void) {
    nuvole();
    uint32_t base = m68k_read32(0x117DBAu), a = g_cpu.A[0] & 0xFFFFFFu;
    if (a < base) { s_righe = 0; return; }
    s_riga = (a - base) / 4u;
    if (!s_acceso) { s_righe = 0; return; }
    int buona = s_righe && base == s_base && s_fine_tab == fine_tabella();
    for (uint32_t i = s_riga; buona && i < s_riga + N_BLOCCHI + 40u && i < (uint32_t)s_righe; i++)
        buona = s_copia[i][0] == m68k_read16(base + i * 4u) && s_copia[i][1] == m68k_read16(base + i * 4u + 2u);
    if (!buona) prepara(base);
}

/* il colore a 24 bit della parola che il copper legge ad a (0 = quello del gioco) */
static uint32_t colore_24(uint32_t a, uint16_t v) {
    if (!s_acceso || !s_righe || a < BLOCCHI || a >= BLOCCHI + N_BLOCCHI * 0x24u) return 0;
    /* le schermate del racconto (DIWSTOP $20C1, 240 righe) riusano la lista del livello senza ripulirla: due tratti
     * colorati in fondo.  Nei livelli la finestra finisce alla riga 256 o prima ($00xx, $F0xx) */
    uint32_t fondo = amiga_hw_registro(0x90) >> 8;
    if (fondo > 0 && fondo < 0x80) return 0;
    uint32_t k = (a - BLOCCHI) / 0x24u, r;
    if ((a - BLOCCHI) % 0x24u == 2 && s_nuv_riga >= 0) {     /* la voce delle nuvole di questa riga */
        uint32_t reg = m68k_read16(a - 2u); int i = s_nuv_riga + (int)k;
        if (reg >= 0x182u && reg <= 0x19Eu && i < s_nuv_n && s_nuv_12[i][(reg - 0x180u) / 2u] == v) return s_nuv_24[i][(reg - 0x180u) / 2u];
        return 0;
    }
    int luna = k >= 18 && k < 50;
    switch ((a - BLOCCHI) % 0x24u) {
    case 0x1A: r = k; break;
    case 0x12: if (!luna) return 0; r = k - 18 + 22; break;
    case 0x0E: if (!luna) return 0; r = k - 18 + 32; break;
    case 0x0A: if (!luna) return 0; r = k - 18 + 39; break;
    default: return 0;
    }
    r += s_riga;
    if (r >= (uint32_t)s_righe || (s_copia[r][0] != v && s_copia[r][1] != v)) return 0;
    return s_fine[r];
}

/* il colore del cielo all'indice i della tabella, anche oltre quelli che il gioco usa (per lo zoom) */
uint32_t lionheart_cielo_indice(int i) {
    uint32_t base = m68k_read32(0x117DBAu);
    int n = (int)((fine_tabella() - base) / 4u);
    if (i >= n) i = n - 1;
    if (i < 0) i = 0;
    while (i > 0 && !m68k_read32(base + (uint32_t)i * 4u)) i--;      /* righe mai mostrate: nere */
    if (s_acceso && s_righe) return s_fine[i < s_righe ? i : s_righe - 1];
    uint16_t v = m68k_read16(base + (uint32_t)i * 4u + (m68k_read16(0x116004u) ? 2u : 0u));
    return 0xFF000000u | (uint32_t)(v >> 8 & 15) * 0x110000u | (uint32_t)(v >> 4 & 15) * 0x1100u | (uint32_t)(v & 15) * 0x11u;
}

static void v_cielo(char *b, size_t n) { snprintf(b, n, TT("Cielo: %s", "Sky: %s"), s_acceso ? TT("sfumato a 24 bit", "24-bit gradient") : TT("originale (alternato)", "original (flicker)")); }
static void a_cielo(int verso) {
    (void)verso;
    s_acceso = !s_acceso;
    char p[1100];
    amiga_percorso(p, sizeof p, "config", "cielo.ini");
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "cielo_24bit=%d\n", s_acceso); fclose(f); }
}
static const amiga_voce_menu_t s_voci[] = { { v_cielo, a_cielo, NULL } };

void lionheart_cielo_avvia(void) {
    char p[1100];
    amiga_percorso(p, sizeof p, "config", "cielo.ini");
    FILE *f = fopen(p, "r");
    if (f) { if (fscanf(f, "cielo_24bit=%d", &s_acceso) != 1) s_acceso = 1; fclose(f); }
    if (getenv("LIONHEART_CIELO")) s_acceso = atoi(getenv("LIONHEART_CIELO"));    /* prove: 0 = originale */
    g_amiga_colore_24 = colore_24;
    g_amiga_colori_riga = colori_riga_24;
    amiga_menu_registra(0, s_voci, 1);
}
