/* amiga_floppy.c - il drive dei floppy e il controller del disco visti dal runner.
 *
 * Lionheart non usa trackdisk per i suoi dati: guida il drive con CIA-B
 * ($BFD100: /MTR /SEL /SIDE /DIR /STEP), mette il buffer in DSKPT, il sync in
 * DSKSYNC, e fa partire il DMA con DSKLEN ($24, bit 15 = parte, bit 14 = DMA,
 * 14 bit di lunghezza in parole).  Poi polla INTREQ bit 1 (DSKBLK).
 *
 * Qui il trasferimento e' immediato: quando parte il DMA si prende la traccia
 * dall'ADF del disco nel drive (tools/mfm.py: settori AmigaDOS codificati MFM,
 * con i sync), la si copia nel buffer e si alza DSKBLK.  La posizione della
 * testina (cilindro, lato) viene dai segnali /STEP /DIR /SIDE del CIA-B.
 *
 * I 4 ADF si leggono all'occorrenza da LIONHEART_ADF (di partenza build/floppy).
 */
#include "amiga_floppy.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "amiga_hw.h"
#include "genesis_runtime.h"

#define SETTORI 11
#define SETTORE 512
#define TRACCIA_BYTE (SETTORI * SETTORE)

static uint16_t *s_intreq;
static uint8_t *s_adf[5];
static uint32_t s_adf_lung[5];
static int s_disco = 1;
static int s_cilindro, s_lato;
static uint8_t s_cia_b = 0xFF;
static int s_motore_acceso;

static int s_dsklen_armato;
static uint32_t s_dskpt;              /* DSKPTH<<16 | DSKPTL: indirizzo del buffer */
static uint16_t s_dsklen;
static uint16_t s_dsksync;
static uint16_t s_adkcon;

/* ---------------------------------------------------------------- l'ADF */
static uint8_t *adf(int n) {
    if (n < 1 || n > 4) return NULL;
    if (s_adf[n]) return s_adf[n];
    uint8_t *lionheart_disco_adf(int n, uint32_t *lung);         /* i floppy letti in memoria */
    if ((s_adf[n] = lionheart_disco_adf(n, &s_adf_lung[n])) != NULL) return s_adf[n];
    static const char *const cartelle[] = { NULL, "build/floppy", "../build/floppy", "../../build/floppy", "../../../build/floppy" };
    char percorso[700] = "";
    FILE *f = NULL;
    for (int i = 0; i < 5 && !f; i++) {
        const char *c = i == 0 ? getenv("LIONHEART_ADF") : cartelle[i];
        if (!c) continue;
        snprintf(percorso, sizeof percorso, "%s/Lionheart_AmigaDisk%d.adf", c, n);
        f = fopen(percorso, "rb");
    }
    if (!f) { fprintf(stderr, "[floppy] non trovo Lionheart_AmigaDisk%d.adf\n", n); return NULL; }
    fseek(f, 0, SEEK_END);
    s_adf_lung[n] = (uint32_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    s_adf[n] = malloc(s_adf_lung[n]);
    if (fread(s_adf[n], 1, s_adf_lung[n], f) != s_adf_lung[n]) { fclose(f); return NULL; }
    fclose(f);
    fprintf(stderr, "[floppy] disco %d: %s, %u byte\n", n, percorso, s_adf_lung[n]);
    return s_adf[n];
}

/* ---------------------------------------------------------------- MFM
 * Una traccia ADF (11 settori da 512 byte) diventa il flusso MFM del drive:
 * sync $4489 $4489, intestazione (info, etichetta, somma), sync, dati
 * (odd/even) e somma, con i gap $AAAA.  Come tools/mfm.py. */
static void mfm_bit(uint8_t *out, uint32_t *n, int b, int *precedente) {
    int clock = (*precedente || b) ? 0 : 1;
    out[*n >> 3] |= (uint8_t)(clock << (7 - (*n & 7))); (*n)++;
    out[*n >> 3] |= (uint8_t)(b << (7 - (*n & 7))); (*n)++;
    *precedente = b;
}

static uint32_t codifica_blocco(const uint8_t *dati, int n, uint8_t *out, uint32_t pos) {
    int precedente = 0;
    uint32_t bit = pos * 8;
    memset(out + pos, 0, (uint32_t)n * 2);
    for (int i = 0; i < n; i++)
        for (int k = 7; k >= 0; k -= 2)
            mfm_bit(out, &bit, (dati[i] >> k) & 1, &precedente);
    for (int i = 0; i < n; i++)
        for (int k = 6; k >= 0; k -= 2)
            mfm_bit(out, &bit, (dati[i] >> k) & 1, &precedente);
    return pos + (uint32_t)n * 2;
}

static uint32_t somma_dati(const uint8_t *d, int n) {
    uint32_t s = 0;
    for (int i = 0; i + 3 < n; i += 4)
        s ^= (uint32_t)d[i] << 24 | (uint32_t)d[i + 1] << 16 | (uint32_t)d[i + 2] << 8 | d[i + 3];
    return s & 0x55555555u;
}

static uint32_t scrivi_settore(uint8_t *out, uint32_t pos, int numero, int traccia, const uint8_t *dati) {
    static const uint8_t sync[4] = { 0x44, 0x89, 0x44, 0x89 };
    uint8_t testa[24], corpo[SETTORE + 4];
    testa[0] = 0xFF; testa[1] = (uint8_t)traccia; testa[2] = (uint8_t)numero; testa[3] = (uint8_t)(SETTORI - numero);
    memset(testa + 4, 0, 16);
    uint32_t s = somma_dati(testa, 20);
    testa[20] = (uint8_t)(s >> 24); testa[21] = (uint8_t)(s >> 16); testa[22] = (uint8_t)(s >> 8); testa[23] = (uint8_t)s;
    memcpy(corpo, dati, SETTORE);
    s = somma_dati(dati, SETTORE);
    corpo[SETTORE] = (uint8_t)(s >> 24); corpo[SETTORE + 1] = (uint8_t)(s >> 16);
    corpo[SETTORE + 2] = (uint8_t)(s >> 8); corpo[SETTORE + 3] = (uint8_t)s;
    for (int i = 0; i < 4; i++) out[pos++] = 0xAA;
    memcpy(out + pos, sync, 4); pos += 4;
    pos = codifica_blocco(testa, 24, out, pos);
    for (int i = 0; i < 4; i++) out[pos++] = 0xAA;
    memcpy(out + pos, sync, 4); pos += 4;
    pos = codifica_blocco(corpo, SETTORE + 4, out, pos);
    for (int i = 0; i < 20; i++) out[pos++] = 0xAA;
    return pos;
}

/* la traccia n dell'ADF, in MFM (ritorna la lunghezza) */
static uint32_t traccia_mfm(int disco, int n, uint8_t *out, uint32_t cap) {
    uint8_t *d = adf(disco);
    if (!d || n < 0 || (uint32_t)(n + 1) * TRACCIA_BYTE > s_adf_lung[disco]) return 0;
    uint32_t pos = 0;
    memset(out, 0xAA, cap < 96 ? cap : 96);
    pos = 96;
    for (int s = 0; s < SETTORI && pos + 1200 < cap; s++)
        pos = scrivi_settore(out, pos, s, n, d + (n * SETTORI + s) * SETTORE);
    return pos;
}

/* ---------------------------------------------------------------- registro */
void amiga_floppy_init(uint16_t *intreq) {
    s_intreq = intreq;
    s_cia_b = 0xFF;
}

void amiga_floppy_disco(int n) { if (n >= 1 && n <= 4) s_disco = n; }

void amiga_floppy_cia_b(uint8_t v) {
    uint8_t prima = s_cia_b;
    if (getenv("LIONHEART_LOG_DISCO")) {
        static int volte;
        if (volte++ < 4000)
            fprintf(stderr, "[floppy] CIA-B PRB scrive %02X (era %02X), cilindro %d lato %d\n", v, prima, s_cilindro, s_lato);
    }
    s_cia_b = v;
    s_motore_acceso = !(v & 0x80);
    /* /STEP (bit 0) che va a 0: un passo; /DIR (bit 1) = 1 verso la traccia 0 */
    if (!(v & 1) && (prima & 1) && !(v & 8)) {
        if (v & 2) { if (s_cilindro > 0) s_cilindro--; }
        else s_cilindro++;
        if (s_cilindro > 83) s_cilindro = 83;
        if (getenv("LIONHEART_LOG_DISCO"))
            fprintf(stderr, "[floppy] passo: cilindro %d, lato %d (PRB %02X)\n", s_cilindro, s_lato, v);
    }
    s_lato = (v & 4) ? 0 : 1;
}

uint8_t amiga_floppy_stato(void) {
    /* attivi bassi: /CHNG 0 = disco cambiato? qui il disco c'e' sempre (1 = nessun cambio),
     * /WPRO 1 = non protetto, /TK0 0 = testina sulla 0, /RDY 0 = pronto */
    uint8_t v = 0x04 | 0x08 | 0x20;              /* bit2 alto, /WPRO alto, /RDY alto */
    if (s_cilindro == 0) v &= (uint8_t)~0x10;    /* /TK0 = 0 sulla traccia 0 */
    v &= (uint8_t)~0x20;                         /* pronto */
    return v;
}

int amiga_floppy_scrivi(uint32_t off, uint16_t v) {
    switch (off) {
    case 0x020: case 0x022:                       /* DSKPT */
        if (off == 0x020) s_dskpt = (s_dskpt & 0xFFFFu) | (uint32_t)v << 16;
        else s_dskpt = (s_dskpt & 0xFFFF0000u) | v;
        return 1;
    case 0x024:                                  /* DSKLEN: il trasferimento parte alla SECONDA scrittura */
        if (getenv("LIONHEART_LOG_DISCO"))
            fprintf(stderr, "[floppy] DSKLEN %04X (pt $%06X, cilindro %d, lato %d)\n", v, s_dskpt, s_cilindro, s_lato);
        if (v & 0x8000) {
            int lung = v & 0x3FFF;
            if (!s_dsklen_armato) { s_dsklen_armato = 1; s_dsklen = v; return 1; }
            s_dsklen_armato = 0;
            if (!(v & 0x4000)) {                  /* bit 15 = parte, bit 14 = scrittura: qui lettura */
                static uint8_t mfm[0x4000];
                int traccia = s_cilindro * 2 + s_lato;
                uint32_t n = traccia_mfm(s_disco, traccia, mfm, sizeof mfm);
                if (n) {
                    uint32_t a = s_dskpt;
                    for (int i = 0; i < lung; i++) {
                        uint32_t q = i * 2;
                        while (q >= n) q -= n;    /* il disco gira */
                        m68k_write8(a + 0, mfm[q]);
                        m68k_write8(a + 1, mfm[q + 1]);
                        a += 2;
                    }
                    if (getenv("LIONHEART_LOG_DISCO"))
                        fprintf(stderr, "[floppy] legge %d parole dalla traccia %d (disco %d) a $%06X\n",
                                lung, traccia, s_disco, s_dskpt);
                } else {
                    uint32_t a = s_dskpt;
                    for (int i = 0; i < lung; i++) { m68k_write8(a, 0); m68k_write8(a + 1, 0); a += 2; }
                }
                if (s_intreq) *s_intreq |= 0x0002;    /* DSKBLK */
            }
            s_dsklen = 0;                        /* finito subito */
        } else {
            s_dsklen = v;
        }
        return 1;
    case 0x07E: s_dsksync = v; return 1;          /* DSKSYNC */
    case 0x09E:                                  /* ADKCON */
        s_adkcon = (v & 0x8000) ? (uint16_t)(s_adkcon | (v & 0x7FFF)) : (uint16_t)(s_adkcon & ~v);
        return 1;
    case 0x026: return 1;                         /* DSKDATR */
    }
    return 0;
}

int amiga_floppy_leggi(uint32_t off, uint16_t *v) {
    switch (off) {
    case 0x020: *v = 0; return 1;                 /* DSKPT */
    case 0x022: *v = 0; return 1;
    case 0x024: *v = s_dsklen; return 1;          /* DSKLEN (bit 15 = occupato) */
    case 0x07E: *v = s_dsksync; return 1;
    case 0x09E: *v = s_adkcon; return 1;
    case 0x026: *v = 0; return 1;                 /* DSKDATR */
    }
    return 0;
}
