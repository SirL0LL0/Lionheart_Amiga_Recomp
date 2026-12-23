/* amiga_paula.h - audio Paula (4 canali DMA) per il runner. */
#pragma once
#include <stdint.h>

void amiga_paula_init(uint16_t *intreq);                 /* dove alzare gli interrupt audio */
void amiga_paula_volume(int percento);
void amiga_paula_avanza(uint64_t cicli_cpu);             /* genera fino a questo istante */
void amiga_paula_registro(uint32_t offset, uint16_t v);  /* AUDx* ($0A0-$0DA) */
void amiga_paula_dmacon(uint16_t prima, uint16_t dopo);
int  amiga_paula_prendi(int16_t **campioni);             /* campioni stereo pronti, poi azzera */
/* il gioco aggiunge audio suo (musica) ai campioni del quadro: n stereo a 48 kHz, volume in percento */
extern void (*g_amiga_audio_extra)(int16_t *buf, int n, int volume);
/* il banco dei canali in uso per le scritture AUDx (0: Paula, 4: i 4 canali in piu' per gli effetti) */
extern int g_amiga_paula_banco;
void amiga_paula_dmacon_banco(int base, uint16_t prima, uint16_t dopo);
/* memoria propria di un canale (0-7) per l'indirizzo a: il byte, o -1 per la memoria normale */
extern int (*g_amiga_paula_leggi)(int canale, uint32_t a);
