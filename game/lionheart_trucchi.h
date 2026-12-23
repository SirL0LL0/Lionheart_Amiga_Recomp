#ifndef LIONHEART_TRUCCHI_H
#define LIONHEART_TRUCCHI_H
#include <stdint.h>
void lionheart_trucchi_avvia(void);
void lionheart_trucchi_ciclo(void (*esegui)(uint32_t));   /* dal punto sicuro del ciclo del livello */
#endif
