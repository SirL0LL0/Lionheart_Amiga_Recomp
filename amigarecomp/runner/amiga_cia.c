/* amiga_cia.c - i due 8520 (CIA-A e CIA-B): timer A e B, ICR, TOD, porte e SDR.
 *
 * I timer contano l'E-clock (CPU / 10, 709.379 Hz in PAL).  Il tempo e' quello dei
 * chip (amiga_hw: cicli CPU dall'avvio, divisi per la velocita' della CPU scelta):
 * ogni accesso porta il CIA all'istante attuale, e amiga_cia_prossimo() dice fra
 * quanti cicli scade il prossimo timer, cosi' il glue consegna l'interrupt in quel
 * punto del quadro e non alla fine.
 *
 * Interrupt: CIA-A -> INTREQ bit 3 (PORTS, livello 2), CIA-B -> bit 13 (EXTER,
 * livello 6), quando un evento abilitato nella maschera dell'ICR diventa vero.
 * Leggere l'ICR lo azzera.  Il TOD del CIA-A conta i quadri, quello del CIA-B le righe.
 */
#include "amiga_cia.h"
#include <string.h>

typedef struct {
    uint8_t pra, prb, ddra, ddrb, sdr;
    uint8_t cra, crb, icr_mask, icr_dati;
    uint16_t latch_a, latch_b;
    int32_t ta, tb;                  /* contatori, 1..latch */
    uint64_t ultimo;                 /* E-clock dell'ultimo aggiornamento */
} cia_t;

static cia_t s_cia[2];
static uint16_t *s_intreq;
static void (*s_presto)(void);

void amiga_cia_init(uint16_t *intreq, void (*interrupt_presto)(void)) {
    memset(s_cia, 0, sizeof s_cia);
    for (int i = 0; i < 2; i++) {
        s_cia[i].latch_a = s_cia[i].latch_b = 0xFFFF;
        s_cia[i].ta = s_cia[i].tb = 0xFFFF;
        s_cia[i].pra = s_cia[i].prb = 0xFF;
    }
    s_intreq = intreq;
    s_presto = interrupt_presto;
}

static void segnala(int n, uint8_t bit) {
    cia_t *c = &s_cia[n];
    uint8_t prima = c->icr_dati & c->icr_mask & 0x1F;
    c->icr_dati |= bit;
    if ((c->icr_dati & c->icr_mask & 0x1F) && !prima) {
        *s_intreq |= n ? 0x2000 : 0x0008;
        if (s_presto) s_presto();
    }
}

/* n tick a un timer con contatore *t e latch l: quante volte scade.
 * one_shot: dopo la prima si ferma (lo dice il chiamante azzerando START) */
static uint32_t conta(int32_t *t, uint16_t latch, uint64_t n, int one_shot) {
    uint32_t periodo = latch ? latch : 1;
    if (n < (uint64_t)*t) { *t -= (int32_t)n; return 0; }
    uint64_t resto = n - (uint64_t)*t;
    if (one_shot) { *t = (int32_t)periodo; return 1; }
    uint32_t volte = 1 + (uint32_t)(resto / periodo);
    *t = (int32_t)(periodo - (uint32_t)(resto % periodo));
    return volte;
}

static void avanza(int n, uint64_t ora_cpu) {
    cia_t *c = &s_cia[n];
    uint64_t ora = ora_cpu / 10u;
    if (ora <= c->ultimo) return;
    uint64_t tick = ora - c->ultimo;
    c->ultimo = ora;
    uint32_t sotto_a = 0;
    if (c->cra & 1) {
        sotto_a = conta(&c->ta, c->latch_a, tick, c->cra & 8);
        if (sotto_a) {
            if (c->cra & 8) c->cra &= (uint8_t)~1;
            segnala(n, 0x01);
        }
    }
    if (c->crb & 1) {
        uint32_t volte = 0;
        int modo = (c->crb >> 5) & 3;
        if (modo == 0) volte = conta(&c->tb, c->latch_b, tick, c->crb & 8);
        else if (modo == 2 || modo == 3) volte = sotto_a ? conta(&c->tb, c->latch_b, sotto_a, c->crb & 8) : 0;
        if (volte) {
            if (c->crb & 8) c->crb &= (uint8_t)~1;
            segnala(n, 0x02);
        }
    }
}

void amiga_cia_avanza(uint64_t ora_cpu) { avanza(0, ora_cpu); avanza(1, ora_cpu); }

uint64_t amiga_cia_prossimo(uint64_t ora_cpu) {
    uint64_t meglio = UINT64_MAX;
    for (int n = 0; n < 2; n++) {
        cia_t *c = &s_cia[n];
        uint64_t resto = 10u - ora_cpu % 10u;
        if (c->cra & 1) { uint64_t t = (uint64_t)(c->ta - 1) * 10u + resto; if (t < meglio) meglio = t; }
        if ((c->crb & 1) && !((c->crb >> 5) & 3)) { uint64_t t = (uint64_t)(c->tb - 1) * 10u + resto; if (t < meglio) meglio = t; }
    }
    return meglio;
}

uint8_t amiga_cia_leggi(int n, int reg, uint64_t ora_cpu, uint32_t tod) {
    avanza(n, ora_cpu);
    cia_t *c = &s_cia[n];
    switch (reg & 15) {
    case 0x0: return c->pra;
    case 0x1: return c->prb;
    case 0x2: return c->ddra;
    case 0x3: return c->ddrb;
    case 0x4: return (uint8_t)c->ta;
    case 0x5: return (uint8_t)(c->ta >> 8);
    case 0x6: return (uint8_t)c->tb;
    case 0x7: return (uint8_t)(c->tb >> 8);
    case 0x8: return (uint8_t)tod;
    case 0x9: return (uint8_t)(tod >> 8);
    case 0xA: return (uint8_t)(tod >> 16);
    case 0xC: return c->sdr;
    case 0xD: { uint8_t r = c->icr_dati; if (r & c->icr_mask & 0x1F) r |= 0x80; c->icr_dati = 0; return r; }
    case 0xE: return c->cra;
    case 0xF: return c->crb;
    }
    return 0xFF;
}

void amiga_cia_scrivi(int n, int reg, uint8_t v, uint64_t ora_cpu) {
    avanza(n, ora_cpu);
    cia_t *c = &s_cia[n];
    switch (reg & 15) {
    case 0x0: c->pra = v; break;
    case 0x1: c->prb = v; break;
    case 0x2: c->ddra = v; break;
    case 0x3: c->ddrb = v; break;
    case 0x4: c->latch_a = (uint16_t)((c->latch_a & 0xFF00) | v); break;
    case 0x5:
        c->latch_a = (uint16_t)((c->latch_a & 0x00FF) | v << 8);
        if (!(c->cra & 1)) c->ta = c->latch_a ? c->latch_a : 1;
        if (c->cra & 8) { c->ta = c->latch_a ? c->latch_a : 1; c->cra |= 1; }   /* one-shot: parte */
        break;
    case 0x6: c->latch_b = (uint16_t)((c->latch_b & 0xFF00) | v); break;
    case 0x7:
        c->latch_b = (uint16_t)((c->latch_b & 0x00FF) | v << 8);
        if (!(c->crb & 1)) c->tb = c->latch_b ? c->latch_b : 1;
        if (c->crb & 8) { c->tb = c->latch_b ? c->latch_b : 1; c->crb |= 1; }
        break;
    case 0xC: c->sdr = v; break;
    case 0xD:
        if (v & 0x80) c->icr_mask |= v & 0x1F; else c->icr_mask &= (uint8_t)~v;
        if (c->icr_dati & c->icr_mask & 0x1F) { *s_intreq |= n ? 0x2000 : 0x0008; if (s_presto) s_presto(); }
        break;
    case 0xE:
        if (v & 0x10) c->ta = c->latch_a ? c->latch_a : 1;       /* LOAD */
        c->cra = v & (uint8_t)~0x10;
        break;
    case 0xF:
        if (v & 0x10) c->tb = c->latch_b ? c->latch_b : 1;
        c->crb = v & (uint8_t)~0x10;
        break;
    }
}

/* la tastiera: un codice nel registro seriale del CIA-A, con l'evento SP (bit 3) */
void amiga_cia_seriale(uint8_t v) { s_cia[0].sdr = v; segnala(0, 0x08); }
int amiga_cia_seriale_abilitata(void) { return (s_cia[0].icr_mask & 0x08) != 0; }
uint8_t amiga_cia_porta_a(int n) { return s_cia[n].pra; }

void amiga_cia_stato(int n, uint8_t *icr_mask, uint8_t *icr_dati, uint8_t *cra, uint8_t *crb,
                     uint16_t *ta, uint16_t *tb) {
    cia_t *c = &s_cia[n];
    *icr_mask = c->icr_mask; *icr_dati = c->icr_dati; *cra = c->cra; *crb = c->crb;
    *ta = (uint16_t)c->ta; *tb = (uint16_t)c->tb;
}

/* ------------------------------------------------------------ savestate */
#include "amiga_stato.h"
void amiga_cia_stato_dati(amiga_stato_t *s) { AMIGA_STATO_VAR(s, s_cia); }
