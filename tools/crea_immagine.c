/* crea_immagine.c - dai floppy originali all'immagine della memoria per il ricompilatore (CMake):
 *     crea_immagine <Lionheart_AmigaDisk1.ipf> <lionheart_mem.bin>
 * Lo stesso codice con cui il programma legge i dischi all'avvio. */
#include "lionheart_dischi.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    char err[1200] = "usage: crea_immagine <disk 1 .ipf> <output>";
    uint8_t *mem = calloc(1, LIONHEART_IMMAGINE_LUNG);
    if (argc != 3 || !mem ||
        !lionheart_dischi_carica(argv[1], 1, mem, LIONHEART_IMMAGINE_LUNG, LIONHEART_IMMAGINE_CRC, err, sizeof err)) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    FILE *f = fopen(argv[2], "wb");
    int ok = f && fwrite(mem, 1, LIONHEART_IMMAGINE_LUNG, f) == LIONHEART_IMMAGINE_LUNG;
    if (f && fclose(f)) ok = 0;
    if (!ok) fprintf(stderr, "cannot write %s\n", argv[2]);
    return ok ? 0 : 1;
}
