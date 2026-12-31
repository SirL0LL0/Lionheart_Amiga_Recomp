/* amiga_hw.h - l'hardware Amiga (OCS) visto dal runner.
 *
 * Il runner non conosce il gioco: memoria, chip custom, CIA e video sono
 * quelli dell'A500. Cio' che e' del gioco arriva da g_game_spec.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* PAL di partenza; NTSC (amiga_imposta_ntsc, il CD32 americano): 7.159.090 Hz, 262 righe, 60 quadri al secondo */
extern uint32_t g_amiga_clock_cpu, g_amiga_righe_quadro;
extern int g_amiga_ntsc;
void amiga_imposta_ntsc(int ntsc);
#define AMIGA_CLOCK_CPU     g_amiga_clock_cpu    /* 68000 dell'Amiga: 7.093.790 Hz PAL */
#define AMIGA_CICLI_RIGA    454u                 /* riga: 227 cicli colore */
#define AMIGA_RIGHE_QUADRO  g_amiga_righe_quadro /* PAL 313 (50 Hz, quadro lungo), NTSC 262 */
#define AMIGA_CICLI_QUADRO  (AMIGA_CICLI_RIGA * AMIGA_RIGHE_QUADRO)
#define AMIGA_LARGHEZZA     640                  /* il framebuffer: overscan, schermo largo e zoom */
#define AMIGA_ALTEZZA       384
#define AMIGA_LARGHEZZA_GIOCO 320                /* colonne usate di solito (per la finestra) */
#define AMIGA_ALTEZZA_GIOCO 256                  /* righe usate di solito (PAL) */
#define AMIGA_PAR           (4.0 / 3.0 * 256.0 / 320.0)   /* forma del pixel lowres PAL su un 4:3 */
#define AMIGA_PAR_NTSC      (4.0 / 3.0 * 218.0 / 320.0)   /* e NTSC: le righe fino alla fine del quadro (dalla $2C: 218) riempiono il 4:3 */

extern uint8_t *g_amiga_mem;          /* immagine della chip RAM (e oltre) */
extern uint32_t g_amiga_mem_size;
extern uint64_t g_amiga_letture_vhpos;

/* velocita' della CPU rispetto al 68000 a 7,16 MHz (1 = A500, 48 = A4000):
 * il C generato conta cicli 68000, e in un quadro la CPU ne fa
 * AMIGA_CICLI_QUADRO * g_amiga_cpu_x (g_vblank_threshold); pennello, audio e
 * tempo dei chip custom restano quelli veri (cicli / g_amiga_cpu_x) */
extern uint32_t g_amiga_cpu_x;

/* in amiga_glue.c: consegna presto gli interrupt in attesa; salta a fine quadro */
void amiga_interrupt_presto(void);
void amiga_glue_salta_al_quadro(void);

void     amiga_hw_init(void);
/* i timer dei CIA portati a adesso (alzano i loro interrupt); i cicli CPU al prossimo, UINT64_MAX nessuno */
uint64_t amiga_hw_eventi(void);
/* schermo largo (amiga_hw.c): pixel in piu' per lato, righe larghe, PF2 a giro */
/* percorso di un file del port: <cartella dell'eseguibile>/<sotto>/<file> (amiga_stato.c) */
void amiga_percorso(char *b, size_t n, const char *sotto, const char *file);
extern int g_amiga_largo;
extern int (*g_amiga_riga_larga)(int riga);
/* il gioco sa il colore a 24 bit (0xFFrrggbb) della parola di colore v che il copper legge ad a; 0 = quello OCS */
extern uint32_t (*g_amiga_colore_24)(uint32_t a, uint16_t v);
/* i colori della riga y (0 = la prima del quadro) prima di disegnarla: il gioco puo' ritoccarli (NULL = niente) */
extern void (*g_amiga_colori_riga)(int y, const uint16_t *amiga, uint32_t *tavolozza);
/* il gioco ricompone il quadro anche a zoom 100 (servono righe, strati e sprite) */
extern int g_amiga_scena;
/* dove comincia lo sprite n sotto il pannello (dalla riga 18); 0 = non c'e' */
int amiga_hw_sprite_dove(int n, int *x, int *y);
extern int g_amiga_pf2_riga, g_amiga_pf2_periodo;
/* formato scelto (menu, impostazioni.ini, AMIGA_FORMATO=1): 1 = 16:9.  Il gioco lo legge e
 * mette g_amiga_formato_possibile = 1 se lo sa fare (amiga_glue.c) */
extern int g_amiga_formato_largo, g_amiga_formato_possibile;
/* il gioco disegna davvero piu' livello a destra (Lionheart): colonne in piu' oltre la finestra, sui quadri in cui i
 * piani leggono fra _da e _a.  g_amiga_destra_periodo(a): lo sfondo che comincia ad a si ripete ogni n byte
 * (0 = si legge di seguito, -1 = a specchio) */
extern int g_amiga_destra;
extern uint32_t g_amiga_destra_da, g_amiga_destra_a;
extern int (*g_amiga_destra_periodo)(uint32_t a);
/* Zoom (percento, 100 = spento): il gioco disegna come sempre; dopo (g_amiga_dopo_il_disegno) compone una vista piu'
 * grande attorno al suo quadro, con i registri di ogni riga, e ne dice la misura con amiga_hw_vista.
 * g_amiga_zoom_possibile lo accende il gioco che lo sa fare (voce del menu in amiga_glue.c) */
extern int g_amiga_zoom, g_amiga_zoom_possibile;
typedef struct {
    int valida, riga;                            /* disegnata; riga del pennello */
    uint32_t pt[6], tavolozza[32];               /* puntatori all'inizio; colori a meta' della riga */
    uint16_t con0, con1, con2;
    int primo;                                   /* colonna del primo pixel letto */
    int bordo_passo;                             /* sprite manuali ripetuti (bordo dell'acqua): ogni quanti punti */
} amiga_riga_t;
const amiga_riga_t *amiga_hw_riga(int y);        /* NULL se non c'e' (o con lo zoom spento) */
const uint32_t *amiga_hw_sotto(void);            /* il quadro senza gli sprite */
/* gli sprite del DMA anche fuori dalla finestra: il colore del punto x (da -AMIGA_OLTRE), y (0 = prima riga; anche sotto
 * l'ultima), 0 = niente.  canale: come amiga_hw_maschera_sprite */
#define AMIGA_OLTRE 64
uint32_t amiga_hw_sprite_oltre(int x, int y, uint8_t *canale);
const uint8_t *amiga_hw_sprite_interi(void);     /* registro colore (17-31) degli sprite non attaccati, anche dove un piano li copre */
const uint8_t *amiga_hw_strato(void);            /* 0 sfondo, 1 PF1 (o piani), 2 PF2 */
const uint8_t *amiga_hw_maschera_sprite(void);   /* 0, 1-8 canale DMA, 16+canale manuale: solo i punti che si vedono */
uint32_t *amiga_hw_quadro_scrivibile(void);
void     amiga_hw_vista(int colonne, int righe); /* misura visibile di questo quadro */
/* intorno al disegno di ogni quadro (amiga_glue.c): il gioco prepara un'immagine diversa (oggetti a
 * meta' strada) e dopo rimette la memoria */
extern void (*g_amiga_prima_del_disegno)(void);
extern void (*g_amiga_dopo_il_disegno)(void);
/* la prossima scrittura del registro custom off (CPU o copper) prende il valore v */
void     amiga_hw_sostituisci_scrittura(uint32_t off, uint16_t v);
extern int g_amiga_ritmo_pal;                 /* 1 = un VBlank su 6 non arriva: 50 Hz per chi li conta */
uint16_t amiga_hw_colore(int i);              /* COLORxx in questo momento, $0RGB */
/* I marchi di scrittura (il 3D a risoluzione piena, game/f1gp_3d.c): se g_amiga_marchi c'e', ogni
 * byte di memoria scritto dal processore o dal blitter prende g_amiga_marchio_ora, e quando si
 * ricompone il quadro si legge anche il marchio di ogni pixel (il piu' recente dei suoi bitplane). */
extern uint32_t *g_amiga_marchi, g_amiga_marchio_ora;
/* diagnostica: se c'e', ogni scrittura in memoria del processore (blitter = 0) o del blitter (1);
 * se torna 1 la scrittura non si fa */
extern int (*g_amiga_osserva_scrittura)(uint32_t a, int blitter);
extern uint32_t g_amiga_ultimo_ritorno;
extern void (*g_amiga_osserva_blit)(void);  /* se c'e', a ogni BLTSIZE prima del blit */
uint16_t amiga_hw_registro(uint32_t off);   /* un registro custom com'e' ora ($DFF000 + off) */     /* l'indirizzo di ritorno dell'ultima chiamata */
const uint32_t *amiga_hw_marchi_quadro(void);
int      amiga_hw_riga_di(uint32_t a);          /* la riga mostrata che comincia a quell'indirizzo, -1 */  /* AMIGA_LARGHEZZA per riga, NULL se spenti */
void     amiga_hw_pot(int x, int y);           /* joystick analogico: POT1DAT, 0-255 */
int      amiga_hw_audio(int16_t **campioni);   /* campioni stereo a 48 kHz del quadro, poi azzera */

/* registri e periferiche */
uint8_t  amiga_hw_read8(uint32_t addr);
uint16_t amiga_hw_read16(uint32_t addr);
void     amiga_hw_write8(uint32_t addr, uint8_t val);
void     amiga_hw_write16(uint32_t addr, uint16_t val);

/* interrupt in attesa e abilitati: livello 1-7, 0 = nessuno */
int      amiga_hw_livello_interrupt(void);

/* fine quadro: copper + bitplane nel framebuffer, tastiera, VBlank */
void     amiga_hw_fine_quadro(void);
const uint32_t *amiga_hw_framebuffer(void);
const uint32_t *amiga_hw_framebuffer_alto(void);   /* 2x (AMIGA_LARGHEZZA*2 per riga) o NULL */
extern uint64_t g_amiga_cambi_schermo;     /* i quadri veri del gioco */
/* righe usate dal gioco, dall'alto del framebuffer: la finestra video
 * (DIWSTOP - DIWSTRT); sotto e' sempre nero */
int      amiga_hw_altezza_visibile(void);
int      amiga_hw_larghezza_visibile(void);      /* idem per le colonne */

/* ingressi dall'host */
void     amiga_hw_tasto(uint8_t codice_raw, int rilasciato);
void     amiga_hw_joystick(int su, int giu, int sx, int dx, int fuoco);
void     amiga_hw_pulsante2(int premuto);      /* secondo pulsante del joystick (POTGOR DATRY) */
void     amiga_hw_mouse(int dx, int dy, int sinistro, int destro);   /* porta 0 */
