/* amiga_video_gl.h - presentazione OpenGL: pixel netti o filtri CRT. */
#pragma once
#include <stdint.h>
#include <SDL.h>

/* modelli di schermo, nell'ordine del launcher (game/f1gp_profilo.h): i CRT e poi gli
 * ingranditori, pixel morbidi (sharp-bilinear), xBR-lv2 (Hyllian) e AMD FSR 1 (EASU + RCAS) */
enum { SCHERMO_NITIDO, SCHERMO_1084S, SCHERMO_EASYMODE, SCHERMO_SCANLINE,
       SCHERMO_MORBIDO, SCHERMO_XBR, SCHERMO_FSR, SCHERMO_3D, AMIGA_SCHERMI };

/* Il 3D a risoluzione piena (SCHERMO_3D): la finestra 3D del gioco, dalla riga alto del quadro, larga e
 * alta come dice; lo sfondo (cielo sopra l'orizzonte, terra sotto), le facce (poligoni convessi
 * in pixel del quadro, nell'ordine di disegno, conta[i] punti xy ciascuno) e, sopra, i pixel del
 * gioco dove sopra[] e' 1.  Il resto del quadro passa da xBR. */
typedef struct {
    int larghezza, altezza;
    float oriz;
    float margine;                     /* campo largo: le facce vanno da -margine a larghezza+margine */
    float alto;                        /* la riga del quadro dove comincia la finestra 3D */
    uint32_t cielo, terra;             /* 0xRRGGBB */
    const uint8_t *sopra;              /* larghezza*altezza */
    int n;
    const uint16_t *conta;
    const uint32_t *rgb;
    const float *xy;
    int n_specchi;                     /* gli ultimi n_specchi poligoni: solo dove specchio[] e' 1 */
    /* la striscia dell'orizzonte: un panorama che si ripete (0xRRGGBB, striscia_l x striscia_a), dalla
     * riga striscia_y della finestra; la colonna 0 del quadro del gioco mostra il suo pixel striscia_x */
    const uint32_t *striscia;
    int striscia_l, striscia_a;
    float striscia_x, striscia_y;
    const uint8_t *specchio;           /* larghezza*altezza */
} amiga_scena_3d_t;
void amiga_video_gl_scena(const amiga_scena_3d_t *s);
/* il campo visivo chiesto per il 3D ridisegnato: larghezza / altezza dello schermo, 4:3 = normale */
extern double g_amiga_campo;
enum { CAMPO_4_3, CAMPO_16_10, CAMPO_16_9, CAMPO_21_9, CAMPO_32_9, AMIGA_CAMPI };
double amiga_video_gl_campo(int campo);          /* CAMPO_* -> rapporto */
const char *amiga_video_gl_nome_campo(int campo);  /* NULL: niente 3D da ridisegnare */
/* chiamata prima di ogni presentazione, se c'e' (il gioco prepara la scena) */
extern void (*g_amiga_prepara_scena)(void);
const char *amiga_video_gl_nome(int modo);

int  amiga_video_gl_init(SDL_Window *win, int modo);   /* 0 = non disponibile: usare SDL_Renderer */
void amiga_video_gl_modo(int modo);                    /* SCHERMO_* */
int  amiga_video_gl_modo_attuale(void);
void amiga_video_gl_filtro(int lineare);               /* pixel netti ammorbiditi (filtro lineare) */
void amiga_video_gl_scala_intera(int si);              /* 1 pixel perfetti, 0 il piu' grande possibile */
/* forma del pixel, nell'ordine del launcher: PAL o NTSC (come su un monitor
 * 4:3 di quello standard) o quadrata */
enum { ASPETTO_PAL, ASPETTO_NTSC, ASPETTO_QUADRATI, AMIGA_ASPETTI };
double amiga_video_gl_par(int aspetto);                /* larghezza di un pixel / altezza */
void amiga_video_gl_aspetto(int aspetto);              /* ASPETTO_* */
void amiga_video_gl_presenta(const uint32_t *pixel);   /* quadro 320x256 ARGB */
/* come presenta, con l'area dell'immagine data (le prove: --foto-filtri) */
void amiga_video_gl_presenta_area(const uint32_t *pixel, int colonne, int righe);
/* un disegno ARGB w x h (il menu) sopra tutta la finestra, a pixel netti, ad ogni presentazione; NULL = niente */
void amiga_video_gl_sopra(const uint32_t *pixel, int w, int h);
void amiga_video_gl_finestra(int *w, int *h);          /* in pixel */
void amiga_video_gl_presenta_alto(const uint32_t *pixel);   /* quadro 2x (hires/interlacciato) */
/* la finestra in un BMP (ultimo quadro presentato) */
int  amiga_video_gl_foto(const char *file);
/* dove va il quadro (righe x 320) in una finestra w x h con la forma del
 * pixel ASPETTO_*; con intera il fattore verticale e' intero (il piu'
 * grande possibile), senza riempie la finestra */
void amiga_video_gl_rettangolo(int modo, int righe, int intera, int aspetto, int w, int h, int *vw, int *vh);
