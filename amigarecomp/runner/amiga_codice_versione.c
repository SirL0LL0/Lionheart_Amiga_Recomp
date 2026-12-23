/* amiga_codice_versione.c — compilato dentro la libreria di ogni versione, insieme al suo C generato
 * (vedi amiga_codice.h): dopo il rinomino dei simboli diventa <versione>_amiga_codice.
 * AMIGA_CODICE_NOME lo definisce CMake. */
#include "genesis_runtime.h"
#include "immagine_crc.h"
#include "amiga_codice.h"

int game_dispatch_table_size(void);
uint32_t game_dispatch_table_addr(int i);

const amiga_codice_t amiga_codice = {
    AMIGA_CODICE_NOME,
    call_by_address,
    game_dispatch_table_size,
    game_dispatch_table_addr,
    &g_split_sp_popped,
    recomp_tail_frame_set,
    AMIGA_IMAGE_CRC32,
    AMIGA_IMAGE_LUNGHEZZA,
};
