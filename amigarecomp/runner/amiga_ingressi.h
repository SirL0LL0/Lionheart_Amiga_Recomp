/* amiga_ingressi.h - tastiera e joypad del PC verso joystick, mouse e tasti
 * dell'Amiga, secondo le associazioni scelte nel launcher. */
#ifndef AMIGA_INGRESSI_H
#define AMIGA_INGRESSI_H

#include <SDL.h>

/* stesso ordine dei pulsanti del launcher (game/zool_profilo.h).  Zool ha il joystick a un
 * pulsante: il salto e' "su"; AZ_SALTO lo da' anche a un pulsante (il secondo del joypad).
 * AZ_OPZIONI e' lo Spazio dell'Amiga: sul titolo apre le opzioni del gioco ("press space for options"). */
enum {
    AZ_SU, AZ_GIU, AZ_SINISTRA, AZ_DESTRA, AZ_FUOCO, AZ_SALTO, AZ_OPZIONI,
    AZ_NUMERO
};

typedef struct {
    int tasto[AZ_NUMERO];    /* scancode SDL, 0 = nessuno */
    int pad[AZ_NUMERO];      /* codifica RECOMP_LAUNCHER_PAD_*, 0 = nessuno */
} amiga_associazioni_t;

typedef struct {
    int su, giu, sx, dx, fuoco;     /* joystick in porta 2 */
    int fuoco2;                     /* il secondo pulsante (con g_amiga_salto_pulsante2) */
    int mouse_sx, mouse_dx;         /* pulsanti tenuti giu' da tasti o pad */
    int mdx, mdy;                   /* movimento del puntatore dallo stick, in pixel Amiga */
    int pot_x, pot_y;               /* joystick analogico, 0-255, 128 al centro */
} amiga_stato_ingressi_t;

void amiga_ingressi_default(amiga_associazioni_t *a);
void amiga_ingressi_imposta(const amiga_associazioni_t *a);
/* la zona morta delle levette, in percento */
void amiga_ingressi_zona(int percento);
/* 1 se l'evento e' stato usato (tasto associato, joypad): non va oltre */
int  amiga_ingressi_evento(const SDL_Event *ev);
/* l'azione (AZ_*) associata a cio' che l'evento ha appena premuto, tasto o joypad; -1 = nessuna.
 * Per il menu di pausa, che si comanda con gli stessi tasti del gioco */
int  amiga_ingressi_azione(const SDL_Event *ev);
/* stato del quadro; i tasti Amiga associati (Spazio, Invio...) vengono
 * inviati alla tastiera emulata quando cambiano */
void amiga_ingressi_quadro(amiga_stato_ingressi_t *st, int sensibilita);
/* il gioco usa il joystick analogico: la levetta non vale anche come joystick digitale */
extern int g_amiga_pad_analogico;
/* il gioco filtra il pulsante del salto (AZ_SALTO): riceve se e' premuto, ritorna se tenere il "su" e in
 * *orizzontale una direzione da aggiungere (-1 sinistra, +1 destra, 0 nessuna: salto da una parete) */
/* il gioco filtra il pulsante del salto (premuto, su = freccia su della tastiera); *orizzontale: +-1 impone
 * quella direzione, +-2 vieta la direzione opposta (2: parete a destra, niente sinistra; -2: niente destra) */
extern int (*g_amiga_filtro_salto)(int premuto, int su, int *orizzontale);
/* il gioco dice se si sta giocando: solo li' il "su" del joypad e' spento quando il Salto ha un pulsante
 * (nei menu del gioco il su serve); NULL = sempre */
extern int (*g_amiga_in_gioco)(void);
/* il gioco legge il secondo pulsante del joystick (Lionheart: opzione "2 Buttons"): l'azione Salto e' quel
 * pulsante e non il "su", e il su del joypad resta su (con un pulsante solo il salto e' il su) */
extern int g_amiga_salto_pulsante2;
/* c'e' un menu aperto: Spazio serve anche per scrivere */
extern int g_amiga_nel_menu;
/* alla chiusura del menu: cio' che e' ancora premuto non conta finche' non si rilascia */
void amiga_ingressi_dopo_menu(void);
/* le azioni premute nell'ultimo quadro (indici AZ_*): per i giochi che leggono un joypad a piu' pulsanti */
extern int g_amiga_azione[];

#endif
