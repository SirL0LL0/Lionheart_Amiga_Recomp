/* imploder.c - decompressore Imploder.
 *
 * Porting in C di explode_68000.s di hitchhikr/imploder (https://github.com/hitchhikr/imploder),
 * licenza BSD 2-Clause:
 *
 * Copyright (C) 2026 Franck Charlet. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without modification, are permitted provided
 * that the following conditions are met:
 * - Redistributions of source code must retain the above copyright notice, this list of conditions and the
 *   following disclaimer.
 * - Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the
 *   following disclaimer in the documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED
 * WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
 * PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE
 * OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
 * DAMAGE.
 *
 * Differenze: i parametri arrivano dal chiamante, i limiti si controllano, e l'uscita va in avanti (negli
 * eseguibili Imploder) invece che all'indietro (nei file "IMP!"): le stringhe si copiano da indirizzi piu' bassi. */
#include "imploder.h"

typedef struct {
    const uint8_t *a3;          /* il flusso si legge all'indietro: -(a3) */
    size_t restano;
    uint8_t d3;                 /* i bit, col segnaposto in fondo */
    int finito;
} lettore_t;

static uint8_t byte_prima(lettore_t *l) {
    if (!l->restano) { l->finito = 1; return 0; }
    l->restano--;
    return *--l->a3;
}

/* EXPL_READ_BITS */
static unsigned leggi_bit(lettore_t *l) {
    unsigned x = l->d3 >> 7;
    l->d3 = (uint8_t)(l->d3 + l->d3);
    if (l->d3 == 0) {
        uint8_t nuovo = byte_prima(l);
        l->d3 = (uint8_t)(nuovo + nuovo + x);
        x = nuovo >> 7;
    }
    return x;
}

size_t imploder_esplodi(const uint8_t *flusso, size_t n, const uint8_t tabelle[28], uint32_t letterali, uint8_t bit,
                        uint8_t *uscita, size_t spazio) {
    static const uint8_t token_base[4] = { 6, 10, 10, 18 };
    static const uint8_t token_extra_bits[12] = { 1, 1, 1, 1, 2, 3, 3, 4, 4, 5, 7, 14 };
    const uint8_t *run_base_offs = tabelle, *run_extra_bits = tabelle + 16;
    lettore_t l = { flusso + n, n, bit, 0 };
    size_t scritti = 0;

    for (;;) {
        for (; letterali; letterali--) {                       /* copy_literals */
            if (scritti == spazio || !l.restano) return 0;
            uscita[scritti++] = byte_prima(&l);
        }
        if (!l.restano) return scritti;

        /* la lunghezza della stringa (d4) e la sua classe (d0) */
        unsigned uni = 0, lunghezza, classe;
        while (uni < 5 && leggi_bit(&l)) uni++;
        if (uni < 4) lunghezza = 2 + uni;
        else if (uni == 4) {
            lunghezza = 0;
            for (int i = 0; i < 3; i++) lunghezza = lunghezza * 2 + leggi_bit(&l);
            lunghezza += 6;
        } else {
            lunghezza = byte_prima(&l);
            if (!lunghezza) lunghezza = 256;                   /* subq.b / bne */
        }
        classe = uni < 3 ? uni : 3;

        /* quanti byte copiare prima della prossima stringa (token_run_len) */
        unsigned gruppo = leggi_bit(&l) ? 1 + leggi_bit(&l) : 0;
        for (int i = token_extra_bits[gruppo * 4 + classe]; i; i--) letterali = letterali * 2 + leggi_bit(&l);
        letterali += gruppo == 2 ? token_base[classe] : gruppo * 2;

        /* la distanza (a2, d5) */
        gruppo = leggi_bit(&l) ? 1 + leggi_bit(&l) : 0;
        unsigned extra = run_extra_bits[gruppo * 4 + classe];
        size_t distanza = 0;
        if (extra & 0x80) { distanza = byte_prima(&l); extra &= 0x7F; }        /* 8 bit in un byte intero */
        for (; extra; extra--) distanza = distanza * 2 + leggi_bit(&l);
        distanza++;
        if (gruppo) {
            const uint8_t *b = run_base_offs + ((gruppo - 1) * 4 + classe) * 2;
            distanza += (size_t)b[0] << 8 | b[1];
        }
        if (l.finito || distanza > scritti || lunghezza > spazio - scritti) return 0;
        for (; lunghezza; lunghezza--, scritti++) uscita[scritti] = uscita[scritti - distanza];
    }
}
