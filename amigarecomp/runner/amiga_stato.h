/* amiga_stato.h — savestate: memoria, CPU, chip custom, CIA, Paula e lo stato del gioco.
 *
 * In una ricompilazione statica lo stack del C fa parte dello stato: si salva e si carica solo in un
 * punto del codice del gioco in cui lo stack nativo e' sempre lo stesso (per Zool l'attesa del VBlank
 * del ciclo di gioco, $6DB0).  Il runner registra la richiesta (menu, F5/F9), il gioco chiama
 * amiga_stato_esegui() in quel punto.  Un file si carica solo se A7 e' quello del salvataggio. */
#ifndef AMIGA_STATO_H
#define AMIGA_STATO_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *p;
    size_t n, cap;
    int carica;      /* 0 = si salva in p, 1 = si legge da p */
    int errore;      /* lettura oltre la fine */
} amiga_stato_t;

/* un blocco di dati: copiato in p salvando, letto da p caricando */
void amiga_stato_blocco(amiga_stato_t *s, void *dati, size_t n);
#define AMIGA_STATO_VAR(s, v) amiga_stato_blocco((s), &(v), sizeof(v))

/* le parti del runner */
void amiga_hw_stato_dati(amiga_stato_t *s);
void amiga_cia_stato_dati(amiga_stato_t *s);
void amiga_paula_stato_dati(amiga_stato_t *s);
void amiga_glue_stato_dati(amiga_stato_t *s);
/* la parte del gioco (variabili dei suoi agganci); dopo il caricamento s->carica = 1 */
extern void (*g_amiga_stato_gioco)(amiga_stato_t *s);

enum { AMIGA_STATO_NIENTE, AMIGA_STATO_SALVA, AMIGA_STATO_CARICA };
#define AMIGA_STATO_SLOT 9
extern int g_amiga_stato_slot;          /* 1..AMIGA_STATO_SLOT */

/* richiesta dal runner: si fa al prossimo punto sicuro del gioco */
void amiga_stato_chiedi(int cosa);
int  amiga_stato_in_attesa(void);
/* dal gioco, nel punto sicuro: fa la richiesta in attesa */
void amiga_stato_esegui(void);
/* il gioco ha un punto sicuro adesso (in partita): altrimenti la richiesta si rifiuta subito */
extern int (*g_amiga_stato_possibile)(void);
/* dopo un caricamento riuscito (NULL = niente): il gioco rimette cio' che non sta nello stato */
extern void (*g_amiga_stato_caricato)(void);

#endif
