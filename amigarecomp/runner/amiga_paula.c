/* amiga_paula.c - l'audio dell'Amiga: Paula, 4 canali DMA di campioni a 8 bit.
 *
 * Per canale: AUDxLC (puntatore), AUDxLEN (lunghezza in parole), AUDxPER
 * (periodo in cicli del clock audio, 3.546.895 Hz PAL), AUDxVOL (0-64).
 * Quando il DMA del canale si accende, Paula copia LC e LEN nei contatori
 * interni e legge il campione byte per byte al ritmo del periodo; finita la
 * lunghezza ricarica LC/LEN (cosi' si fanno i loop) e alza l'interrupt del
 * canale (INTREQ bit 7+x). Canali 0 e 3 a sinistra, 1 e 2 a destra.
 *
 * Il tempo e' quello del gioco: a ogni scrittura su un registro audio si
 * generano prima i campioni fino al ciclo corrente, poi si applica la
 * scrittura; a fine quadro si completa il quadro. Uscita a 48 kHz stereo.
 */
#include "amiga_paula.h"
#include "amiga_hw.h"
#include <string.h>
/* AMIGA_AUDIO_LOG=file: ogni avvio di nota (diagnostica); AMIGA_AUDIO_LOG_REG=1 anche le scritture */
#include <stdio.h>
#include <stdlib.h>
static FILE *s_log;
static int s_log_pronto;

#define CLOCK_AUDIO   (g_amiga_ntsc ? 3579545.0 : 3546895.0)   /* PAL, NTSC */
#define CLOCK_CPU     ((double)AMIGA_CLOCK_CPU)

typedef struct {
    uint32_t lc, ptr;        /* registro e contatore interno */
    uint16_t len, resto;     /* parole: registro e rimaste */
    uint16_t per, vol;
    int dma;                 /* DMA acceso */
    double fase;             /* frazione di campione gia' passata */
    int byte;                /* 0/1: quale byte della parola corrente */
    int8_t campione;
    uint32_t inizio;         /* l'inizio del blocco in corso (diagnostica) */
} canale_t;

/* 8 canali: 0-3 sono Paula, 4-7 un banco in piu' per gli effetti sonori del gioco (g_amiga_paula_banco = 4
 * mentre il gioco li suona: Lionheart, game/lionheart_spec.c), mixati con gli stessi lati */
static canale_t s_c[8];
int g_amiga_paula_banco;
static uint64_t s_cicli_fatti;          /* tempo del gioco gia' trasformato in audio */
static double s_resto_campioni;
static int16_t s_buf[48000 * 2];        /* fino a un secondo di stereo */
static int s_n;                          /* campioni stereo pronti */
static int s_volume = 100;               /* percento */
static uint16_t *s_intreq;

void amiga_paula_init(uint16_t *intreq) { s_intreq = intreq; memset(s_c, 0, sizeof s_c); }
void amiga_paula_volume(int percento) { s_volume = percento; }

/* il gioco puo' dare a un canale una memoria sua (Lionheart: le forme d'onda sintetizzate nei blocchi canale del
 * player, diverse per musica ed effetti): -1 = memoria normale */
int (*g_amiga_paula_leggi)(int canale, uint32_t a);
static int s_canale_letto;
static int8_t leggi(uint32_t a) {
    if (g_amiga_paula_leggi) { int v = g_amiga_paula_leggi(s_canale_letto, a); if (v >= 0) return (int8_t)v; }
    return a < g_amiga_mem_size ? (int8_t)g_amiga_mem[a] : 0;
}

static void avvia(canale_t *c) {
    s_canale_letto = (int)(c - s_c);
    c->ptr = c->lc & 0x1FFFFE;
    c->inizio = c->ptr;
    c->resto = c->len ? c->len : 0xFFFF;
    c->byte = 0;
    c->fase = 0;
    c->campione = leggi(c->ptr);
}

/* passa al byte successivo; a fine blocco ricarica e chiede l'interrupt */
static void prossimo(canale_t *c, int n) {
    s_canale_letto = n;
    if (c->byte == 0) { c->byte = 1; c->campione = leggi(c->ptr + 1); return; }
    c->byte = 0;
    c->ptr += 2;
    if (--c->resto == 0) {
        if (s_log && (c->lc & 0x1FFFFE) != c->inizio)   /* un campione nuovo senza riaccendere il DMA */
            fprintf(s_log, "%llu %d %06X %u %u %u ricarica\n", (unsigned long long)s_cicli_fatti, n, c->lc & 0x1FFFFE, c->len, c->per, c->vol);
        c->inizio = c->lc & 0x1FFFFE;
        c->ptr = c->lc & 0x1FFFFE;
        c->resto = c->len ? c->len : 0xFFFF;
        if (s_intreq && n < 4) *s_intreq |= (uint16_t)(0x0080 << n);
    }
    c->campione = leggi(c->ptr);
}

static void genera(int quanti) {
    for (int k = 0; k < quanti && s_n < 48000; k++) {
        int sx = 0, dx = 0;
        for (int n = 0; n < 8; n++) {
            canale_t *c = &s_c[n];
            if (!c->dma || c->per < 64) continue;
            int v = c->campione * (c->vol > 64 ? 64 : c->vol);      /* -8192..8128 */
            if ((n & 3) == 0 || (n & 3) == 3) sx += v; else dx += v;
            c->fase += CLOCK_AUDIO / c->per / 48000.0;
            while (c->fase >= 1.0) { c->fase -= 1.0; prossimo(c, n); }
        }
        sx = sx * 2 * s_volume / 100; dx = dx * 2 * s_volume / 100;
        s_buf[s_n * 2]     = (int16_t)(sx > 32767 ? 32767 : sx < -32768 ? -32768 : sx);
        s_buf[s_n * 2 + 1] = (int16_t)(dx > 32767 ? 32767 : dx < -32768 ? -32768 : dx);
        s_n++;
    }
}

void amiga_paula_avanza(uint64_t cicli) {
    if (cicli <= s_cicli_fatti) return;
    double campioni = (double)(cicli - s_cicli_fatti) * 48000.0 / CLOCK_CPU + s_resto_campioni;
    int n = (int)campioni;
    s_resto_campioni = campioni - n;
    s_cicli_fatti = cicli;
    genera(n);
}

void amiga_paula_registro(uint32_t off, uint16_t v) {
    int n = (int)((off - 0xA0) >> 4);
    if (n < 0 || n > 3) return;
    n += g_amiga_paula_banco;
    canale_t *c = &s_c[n];
    if (s_log && getenv("AMIGA_AUDIO_LOG_REG"))             /* anche ogni scrittura sui registri */
        fprintf(s_log, "%llu w %d %X=%04X\n", (unsigned long long)s_cicli_fatti, n, off & 0x0F, v);
    switch (off & 0x0F) {
    case 0x0: c->lc = (c->lc & 0x0000FFFF) | (uint32_t)v << 16; break;
    case 0x2: c->lc = (c->lc & 0xFFFF0000) | (v & 0xFFFE); break;
    case 0x4: c->len = v; break;
    case 0x6: c->per = v; break;
    case 0x8: c->vol = v & 0x7F; break;
    }
}


static void dmacon_banco(int base, uint16_t prima, uint16_t dopo);
void amiga_paula_dmacon(uint16_t prima, uint16_t dopo) { dmacon_banco(0, prima, dopo); }
void amiga_paula_dmacon_banco(int base, uint16_t prima, uint16_t dopo) { dmacon_banco(base, prima, dopo); }

static void dmacon_banco(int base, uint16_t prima, uint16_t dopo) {
    if (!s_log_pronto) { s_log_pronto = 1; if (getenv("AMIGA_AUDIO_LOG")) s_log = fopen(getenv("AMIGA_AUDIO_LOG"), "w"); }
    if (!(dopo & 0x0200)) dopo = 0;                   /* senza DMAEN tutto fermo */
    if (!(prima & 0x0200)) prima = 0;
    for (int k = 0; k < 4; k++) {
        int n = base + k;
        int era = (prima >> k) & 1, ora = (dopo >> k) & 1;
        if (ora && !era) {
            s_c[n].dma = 1; avvia(&s_c[n]);
            if (s_log) fprintf(s_log, "%llu %d %06X %u %u %u\n", (unsigned long long)s_cicli_fatti, n,
                               s_c[n].lc, s_c[n].len, s_c[n].per, s_c[n].vol);
        }
        else if (!ora && era) {
            s_c[n].dma = 0;
            if (s_log && getenv("AMIGA_AUDIO_LOG_REG")) fprintf(s_log, "%llu off %d\n", (unsigned long long)s_cicli_fatti, n);
        }
    }
}

void (*g_amiga_audio_extra)(int16_t *buf, int n, int volume);

int amiga_paula_prendi(int16_t **campioni) {
    *campioni = s_buf;
    int n = s_n;
    if (g_amiga_audio_extra && n) g_amiga_audio_extra(s_buf, n, s_volume);
    s_n = 0;
    return n;
}

/* per la finestra di debug */
void amiga_paula_stato(int n, uint32_t *lc, uint16_t *len, uint16_t *per, uint16_t *vol) {
    *lc = s_c[n].lc; *len = s_c[n].len; *per = s_c[n].per; *vol = s_c[n].vol;
}
int amiga_paula_acceso(int n) { return s_c[n].dma; }

/* ------------------------------------------------------------ savestate */
#include "amiga_stato.h"
void amiga_paula_stato_dati(amiga_stato_t *s) {
    AMIGA_STATO_VAR(s, s_c);
    AMIGA_STATO_VAR(s, s_cicli_fatti);
    AMIGA_STATO_VAR(s, s_resto_campioni);
    if (s->carica) s_n = 0;                  /* l'audio gia' pronto e' del momento lasciato */
}
