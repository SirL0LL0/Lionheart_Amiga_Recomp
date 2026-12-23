/* lionheart_kit.c - cio' che il runner di m68k-recomp-core si aspetta e che
 * Lionheart non ha: niente traduzione, niente esportazione.  I dischi sono in
 * lionheart_dischi.c.
 */
#include "amiga_lingue.h"
#include "amiga_esporta.h"
#include "amiga_disco.h"
#include "amiga_debug.h"
#include <stdio.h>
#include <string.h>

#include "amiga_codice.h"     /* la versione del gioco: CRC e lunghezza dell'immagine */

void lionheart_scoperta(uint32_t pc, int funzione);
void lionheart_interpreta_fino_al_ritorno(uint32_t pc);
void lionheart_stampa_interprete(void);

/* la raccolta dei "codice non ricompilato" (dispatch miss) */
void lionheart_stampa_miss(void) {
    lionheart_stampa_interprete();
}

void m68k_illegal_trap(uint32_t pc, uint16_t opcode) {
    fprintf(stderr, "[lionheart] istruzione illegale a $%06X (opcode $%04X)\n", pc, opcode);
    amiga_esame("[errore] istruzione illegale a $%06X (opcode $%04X)", pc, opcode);
}

size_t amiga_lingue_lung_base(void) { return g_amiga_codice->lunghezza; }
uint32_t amiga_lingue_crc_base(void) { return g_amiga_codice->crc_immagine; }
int amiga_lingue_crc_valido(uint32_t crc) { return crc == g_amiga_codice->crc_immagine; }

int amiga_lingue_immagine(const uint8_t *base, int lingua, uint8_t *chip, size_t n_chip,
                          char *errore, size_t n_errore) {
    (void)lingua;
    if (n_chip != g_amiga_codice->lunghezza) {
        snprintf(errore, n_errore, "immagine di %u byte, attese %u", (unsigned)n_chip,
                 (unsigned)g_amiga_codice->lunghezza);
        return 0;
    }
    memcpy(chip, base, n_chip);
    return 1;
}

int amiga_esporta(const char *disco, const char *cartella, char *msg, size_t n_msg) {
    (void)disco; (void)cartella;
    snprintf(msg, n_msg, "esportazione Amiga non prevista");
    return 0;
}

/* la finestra di debug chiede la memoria libera dell'AllocMem di AmigaOS */
uint32_t lionheart_memoria_libera(void);
uint32_t amiga_librerie_libera(void) { return lionheart_memoria_libera(); }

/* Salti con indice calcolato a runtime: li esegue Musashi (lionheart_musashi.c) */
void hybrid_jmp_interpret(uint32_t target_pc) {
    lionheart_scoperta(target_pc & 0xFFFFFFu, 0);
    lionheart_interpreta_fino_al_ritorno(target_pc);
}

void hybrid_call_interpret(uint32_t target_pc) {
    lionheart_scoperta(target_pc & 0xFFFFFFu, 1);
    lionheart_interpreta_fino_al_ritorno(target_pc);
}
