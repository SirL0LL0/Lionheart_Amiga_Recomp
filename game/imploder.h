/* imploder.h - decompressore Imploder (imploder.c, BSD 2-Clause) */
#ifndef IMPLODER_H
#define IMPLODER_H
#include <stddef.h>
#include <stdint.h>
/* flusso (letto dalla fine), run_base_offs + run_extra_bits, i primi byte letterali, il primo byte di bit.
 * I byte scritti, 0 = flusso rovinato */
size_t imploder_esplodi(const uint8_t *flusso, size_t n, const uint8_t tabelle[28], uint32_t letterali, uint8_t bit,
                        uint8_t *uscita, size_t spazio);
#endif
