/* amiga_cia.h - i due 8520 (n = 0 CIA-A, 1 CIA-B).  ora_cpu: cicli CPU dei chip dall'avvio. */
#pragma once
#include <stdint.h>

void     amiga_cia_init(uint16_t *intreq, void (*interrupt_presto)(void));
void     amiga_cia_avanza(uint64_t ora_cpu);
uint64_t amiga_cia_prossimo(uint64_t ora_cpu);   /* cicli CPU al prossimo timer, UINT64_MAX = nessuno */
uint8_t  amiga_cia_leggi(int n, int reg, uint64_t ora_cpu, uint32_t tod);
void     amiga_cia_scrivi(int n, int reg, uint8_t v, uint64_t ora_cpu);
void     amiga_cia_seriale(uint8_t v);           /* un codice tastiera */
int      amiga_cia_seriale_abilitata(void);
uint8_t  amiga_cia_porta_a(int n);
void     amiga_cia_stato(int n, uint8_t *icr_mask, uint8_t *icr_dati, uint8_t *cra, uint8_t *crb,
                         uint16_t *ta, uint16_t *tb);
