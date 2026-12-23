/* amiga_floppy.h - il drive e il controller del disco (Lionheart usa il disco
 * in modo diretto: CIA-B per il drive, DSKSYNC/DSKPT/DSKLEN per la lettura). */
#pragma once
#include <stdint.h>

void amiga_floppy_init(uint16_t *intreq);
/* scrittura su CIA-B PRB ($BFD100): /MTR /SEL /SIDE /DIR /STEP */
void amiga_floppy_cia_b(uint8_t v);
/* stato per CIA-A PRA ($BFE001), bit attivi bassi: /CHNG /WPRO /TK0 /RDY */
uint8_t amiga_floppy_stato(void);
/* registri custom $DFF000: 1 = gestito dal floppy */
int amiga_floppy_scrivi(uint32_t off, uint16_t v);
int amiga_floppy_leggi(uint32_t off, uint16_t *v);
/* il disco nel drive (1-4) */
void amiga_floppy_disco(int n);
