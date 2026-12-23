/* salti_calcolati.h - i `jmp base(pc,dn.w)` a passo fisso che il generatore non
 * riconosce da solo: ogni voce dice la base e il passo, e le 16 destinazioni
 * diventano uno `switch` dentro la stessa funzione C.  CMake inserisce le chiamate
 * in una copia di code_generator.c (vedi amigarecomp/recompiler/CMakeLists.txt).
 * In Zool per ora nessuno (era il rasterizzatore di F1GP).
 */
#ifndef SALTI_CALCOLATI_H
#define SALTI_CALCOLATI_H

#include <stdint.h>
#include <stdio.h>
#include "m68k_decoder.h"

#define SALTI_CALCOLATI_DESTINAZIONI 16

static uint32_t salto_calcolato_passo(uint32_t base) {
    static const struct { uint32_t base, passo; } salti[] = {
        { 0xFFFFFFFFu, 0 },        /* nessuno */
    };
    for (unsigned i = 0; i < sizeof salti / sizeof salti[0]; i++)
        if (salti[i].base == base) return salti[i].passo;
    return 0;
}

/* Immediati riscritti dal gioco (codice automodificante): per le istruzioni che leggono un
 * operando sorgente `#imm` (divu, mulu, adda, movea, move...) a questi indirizzi il C
 * generato legge l'immediato dalla memoria a ogni esecuzione, invece della costante.
 * L'elenco e' della versione del gioco: il file nella variabile d'ambiente AMIGARECOMP_IMMEDIATI
 * (un indirizzo esadecimale per riga, il resto della riga e # sono commenti; CMake lo passa,
 * per Zool game/immediati_<versione>.txt).  Senza la variabile, nessun immediato variabile. */
#include <stdlib.h>
#include <ctype.h>

static int immediato_variabile(uint32_t pc) {
    static uint32_t siti[512];
    static int n = -1;
    if (n < 0) {
        n = 0;
        const char *nome = getenv("AMIGARECOMP_IMMEDIATI");
        FILE *f = nome ? fopen(nome, "r") : NULL;
        if (nome && !f) { fprintf(stderr, "AMIGARECOMP_IMMEDIATI: non apro %s\n", nome); exit(1); }
        char riga[256];
        while (f && fgets(riga, sizeof riga, f)) {
            char *c = riga;
            while (*c == ' ' || *c == '\t') c++;
            if (!isxdigit((unsigned char)*c)) continue;
            if (n < (int)(sizeof siti / sizeof siti[0])) siti[n++] = (uint32_t)strtoul(c, NULL, 16);
        }
        if (f) { fclose(f); fprintf(stderr, "AMIGARECOMP_IMMEDIATI: %d immediati variabili da %s\n", n, nome); }
    }
    for (int i = 0; i < n; i++)
        if (siti[i] == pc) return 1;
    return 0;
}

/* L'immediato di addi/subi/cmpi (sempre la prima parola di estensione) come espressione C:
 * la costante, o la lettura dalla memoria per i siti di immediato_variabile */
static const char *immediato_c(uint32_t pc, M68KSize sz, uint32_t imm) {
    static char b[64];
    if (!immediato_variabile(pc)) snprintf(b, sizeof b, "0x%Xu", imm);
    else if (sz == M68K_SIZE_L) snprintf(b, sizeof b, "m68k_read32(0x%08Xu)", pc + 2);
    else if (sz == M68K_SIZE_B) snprintf(b, sizeof b, "(m68k_read16(0x%08Xu) & 0xFFu)", pc + 2);
    else snprintf(b, sizeof b, "m68k_read16(0x%08Xu)", pc + 2);
    return b;
}

#endif
