/* amiga_codice.c — la versione scelta e le funzioni del codice generato usate dal runner
 * (vedi amiga_codice.h). */
#include <string.h>
#include "amiga_codice.h"

const amiga_codice_t *g_amiga_codice;

static const amiga_codice_t *attiva(void) {
    if (!g_amiga_codice) g_amiga_codice = g_amiga_codici[0];
    return g_amiga_codice;
}

int amiga_codice_per_nome(const char *nome) {
    for (int i = 0; g_amiga_codici[i]; i++)
        if (!strcmp(g_amiga_codici[i]->nome, nome)) { g_amiga_codice = g_amiga_codici[i]; return 1; }
    return 0;
}

int amiga_codice_per_crc(uint32_t crc) {
    for (int i = 0; g_amiga_codici[i]; i++)
        if (g_amiga_codici[i]->crc_immagine == crc) { g_amiga_codice = g_amiga_codici[i]; return 1; }
    return 0;
}

/* il runner (e l'interprete) chiamano queste: vanno alla versione scelta */
void call_by_address(uint32_t addr) { attiva()->call_by_address(addr); }
int game_dispatch_table_size(void) { return attiva()->dispatch_size(); }
uint32_t amiga_dispatch_table_addr(int i) { return attiva()->table_addr(i); }
void amiga_tail_frame_set(void *frame) { attiva()->tail_frame_set(frame); }
