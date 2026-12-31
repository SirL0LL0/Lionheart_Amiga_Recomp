#ifndef LIONHEART_LARGO_H
#define LIONHEART_LARGO_H
#include <stdint.h>
int  lionheart_largo_attivo(void);
int  lionheart_largo_aggancio(uint32_t pc);
void lionheart_largo_avvia(void);
void lionheart_largo_quadro(void);
int  lionheart_largo_periodo(uint32_t a);          /* ogni quanti byte si ripete lo sfondo ad a */
#endif
