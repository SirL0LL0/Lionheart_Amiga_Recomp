/* amiga_codice.h — piu' versioni dello stesso gioco in un eseguibile.
 *
 * Il C generato da ogni immagine (AGA, ECS, CD32...) sta in una libreria a se', con tutti i suoi
 * simboli rinominati con il prefisso della versione (CMake, tools/rinomina_simboli.cmake): cosi'
 * le funzioni func_XXXXXX di versioni diverse convivono.  Ogni libreria contiene anche
 * amiga_codice_versione.c, che descrive il suo codice in una amiga_codice_t (rinominata
 * <versione>_amiga_codice).  Il runner sceglie la versione quando carica il gioco; le funzioni
 * del codice generato che usa (call_by_address...) passano dalla versione scelta. */
#ifndef AMIGA_CODICE_H
#define AMIGA_CODICE_H
#include <stdint.h>

typedef struct {
    const char *nome;                    /* "aga", "ecs", "cd32" */
    void (*call_by_address)(uint32_t addr);
    int (*dispatch_size)(void);
    uint32_t (*table_addr)(int i);       /* l'indirizzo della voce i della tabella del dispatch */
    int *split_sp_popped;
    void (*tail_frame_set)(void *frame); /* azzera la catena dei tail call nativi */
    uint32_t crc_immagine;               /* l'immagine da cui nasce il C (immagine_crc.h) */
    uint32_t lunghezza;
} amiga_codice_t;

/* tutte le versioni compilate (CMake: codici_versioni.c), finite da NULL */
extern const amiga_codice_t *const g_amiga_codici[];
/* la versione scelta (di partenza la prima) */
extern const amiga_codice_t *g_amiga_codice;

/* sceglie per nome o per CRC dell'immagine: 1 = trovata */
int amiga_codice_per_nome(const char *nome);
int amiga_codice_per_crc(uint32_t crc_immagine);

#endif
