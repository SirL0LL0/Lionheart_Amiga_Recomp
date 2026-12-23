/* lionheart_dischi.h - i quattro floppy originali (IPF) letti in memoria */
#ifndef LIONHEART_DISCHI_H
#define LIONHEART_DISCHI_H
#include <stddef.h>
#include <stdint.h>

/* l'immagine della memoria costruita dai dischi SPS */
#define LIONHEART_IMMAGINE_LUNG 0x400000u
#define LIONHEART_IMMAGINE_CRC  0x8D034E93u

/* dal percorso di uno dei dischi: legge tutti e quattro e costruisce l'immagine della memoria (`lung` byte, con
 * quel CRC32).  1 = fatto; 0 = errore, spiegato in err */
int lionheart_dischi_carica(const char *file, int inglese, uint8_t *mem, size_t lung, uint32_t crc, char *err, size_t ne);
/* un file dei dischi (senza il nome del volume), NULL se non c'e' o se i dischi non sono stati letti */
const uint8_t *lionheart_disco_file(const char *nome, uint32_t *lung);
/* l'ADF del disco n (1-4), NULL se i dischi non sono stati letti */
uint8_t *lionheart_disco_adf(int n, uint32_t *lung);
#endif
