/* lionheart_debug.c - cosa osserva la modalita' debug in Lionheart (da riempire
 * con le variabili del gioco man mano che si trovano). */
#include "amiga_debug.h"

static const debug_var_t s_var[] = {
    { 0x100000, DV_HEX16, "ingresso del gioco" },
};

static const debug_aggancio_t s_agganci[] = {
    { 0, 0 },
};

const debug_gioco_t g_debug_gioco = {
    .var        = s_var,
    .n_var      = sizeof s_var / sizeof s_var[0],
    .agganci    = s_agganci,
    .n_agganci  = 0,
    .annotazioni = "lionheart_annotations.csv",
};
