/* lionheart_mine.h - le mine del volo sul drago (game/lionheart_mine.c) */
#ifndef LIONHEART_MINE_H
#define LIONHEART_MINE_H
#include <stdint.h>
void lionheart_mine_aggancio(uint32_t pc);
int lionheart_mina(uint32_t def);                            /* la definizione e' una mina, e le mine sono gestite qui? */
/* le mine non nate tra due x del mondo: chiama fai() per ognuna */
void lionheart_mine_lontane(int sx, int dx, void (*fai)(uint32_t def, int x, int y, uint32_t immagine));
#endif
