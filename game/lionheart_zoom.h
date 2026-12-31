/* lionheart_zoom.h - piu' livello attorno al quadro del gioco (game/lionheart_zoom.c) */
#ifndef LIONHEART_ZOOM_H
#define LIONHEART_ZOOM_H
#include <stdint.h>
/* dopo un savestate */
void lionheart_zoom_ricomincia(void);
void lionheart_zoom_avvia(void);
void lionheart_zoom_aggancio(uint32_t pc);
int  lionheart_zoom_vista(int *x, int *y, int *w, int *h);   /* la vista in punti del mondo; 0 = zoom spento */
#endif
