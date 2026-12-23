/* amiga_disco.h - dai floppy originali (IPF) alla memoria del gioco (Zool: game/zool_dischi.c). */
#ifndef AMIGA_DISCO_H
#define AMIGA_DISCO_H

#include <stddef.h>
#include <stdint.h>

#define AMIGA_DISCHI 2

uint32_t amiga_crc32(const uint8_t *p, size_t n);

/* dal CRC32 dell'intero file: il numero del floppy (1-2), 0 sconosciuto */
int amiga_disco_tipo(uint32_t crc_file);
/* dal CRC32 dell'intero file: la versione del gioco ("aga", "ecs"...), NULL se non e' un disco */
const char *amiga_disco_versione(uint32_t crc_file);
/* la versione di un file (NULL se non e' un disco conosciuto o non si legge) */
const char *amiga_disco_versione_file(const char *percorso);
/* il file con quel CRC32 nella cartella o in una sua sottocartella (originals/<uscita>/...): 1 = trovato */
int amiga_disco_cerca_crc(const char *cartella, uint32_t crc, char percorso[512]);

/* come amiga_disco_cerca, ma solo i dischi di quella versione */
int amiga_disco_cerca_versione(const char *cartella, const char *versione, char percorsi[AMIGA_DISCHI][512]);
/* i CRC conosciuti, dall'indice 0 (il disco 1); 0 dopo l'ultimo */
uint32_t amiga_disco_crc(int indice);

/* i floppy originali in una cartella (con la barra finale, o ""), riconosciuti dal CRC:
 * riempie i posti ancora vuoti e ritorna quanti ne ha trovati */
int amiga_disco_cerca(const char *cartella, char percorsi[AMIGA_DISCHI][512]);

/* da un floppy e il suo fratello nella stessa cartella: legge le tracce, costruisce l'immagine
 * (lung byte) e ne verifica il CRC. 1 = fatto; 0 = errore, spiegato in errore. */
int amiga_disco_base(const char *file, uint8_t *base, size_t lung, uint32_t crc_atteso,
                     char *errore, size_t n_errore);

#endif
