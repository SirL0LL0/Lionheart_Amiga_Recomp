#ifndef LIONHEART_CIELO_H
#define LIONHEART_CIELO_H
void lionheart_cielo_avvia(void);
void lionheart_cielo_aggancio(void);
uint32_t lionheart_cielo_indice(int i);
/* in volo: i colori delle nuvole alla riga i della loro tabella (0-31 sopra la mappa); non fa niente altrove */
void lionheart_nuvole_colori(int i, uint32_t *tavolozza);
#endif
