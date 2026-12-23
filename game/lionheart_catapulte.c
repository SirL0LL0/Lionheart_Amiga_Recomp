/* lionheart_catapulte.c - le catapulte della nave volante si riarmano appena sono fuori dallo schermo.
 *
 * Nel gioco una catapulta scattata a vuoto torna carica solo se l'oggetto viene cancellato, molto oltre il bordo.  La
 * terza (definizione $139340) sta tra due muri: da li' la distanza non si raggiunge, in 4:3 come in 16:9, e senza il
 * masso non si sale.  Qui, quando non si vede piu', si rifa' la sua preparazione ($10C676): il gestore $10C6A8 rimette
 * il masso al giro dopo. */
#include <string.h>
#include "genesis_runtime.h"
#include "amiga_hw.h"
#include "lionheart_largo.h"
#include "lionheart_catapulte.h"

#define OGGETTI    0x110A3Au
#define OGGETTO    0x8Au
#define N_OGGETTI  32u
#define IN_USO     0x110A36u                                 /* un bit per oggetto, il numero sta a $3 */
#define TIPO       0x11DFD0u
#define PREPARA    0x10C676u
#define SCATTA     0x10C6B4u                                 /* gestore: carica, o scattata col bit 0 di $2 */
#define MASSO      0x10C7AEu                                 /* gestore del masso: in volo col bit 0 di $2 */
#define ALTEZZA    208
#define MARGINE    8
#define ATTESA     10                                        /* giri fuori dallo schermo */

void lionheart_catapulte_ciclo(void (*esegui)(uint32_t)) {
    static uint8_t fuori[N_OGGETTI];
    uint32_t in_uso = m68k_read32(IN_USO), pronta = 0;
    int cx = m68k_read16(0x115512u), cy = m68k_read16(0x115514u), largo = lionheart_largo_attivo() ? 344 : 280;
    for (uint32_t i = 0; i < N_OGGETTI; i++) {
        uint32_t a = OGGETTI + i * OGGETTO, gestore = m68k_read32(a + 8);
        int vivo = in_uso >> (m68k_read8(a + 3) & 31) & 1, scattato = m68k_read8(a + 2) & 1;
        if (vivo && gestore == MASSO && scattato) return;    /* Valdyn puo' esserci sopra */
        if (!vivo || gestore != SCATTA || !scattato || m68k_read32(m68k_read32(a + 4) + 4) != TIPO) { fuori[i] = 0; continue; }
        int sx = m68k_read16(a + 0x28), dx = m68k_read16(a + 0x12), su = m68k_read16(a + 0x2C), giu = m68k_read16(a + 0x14);
        int via = dx < cx - MARGINE || sx > cx + largo + MARGINE || giu < cy - MARGINE || su > cy + ALTEZZA + MARGINE;
        fuori[i] = (uint8_t)(!via ? 0 : fuori[i] < ATTESA ? fuori[i] + 1 : ATTESA);
        if (fuori[i] == ATTESA) { pronta = a; fuori[i] = 0; }
    }
    if (!pronta) return;
    uint32_t d[8], a[8]; uint16_t sr = g_cpu.SR;
    memcpy(d, g_cpu.D, sizeof d); memcpy(a, g_cpu.A, sizeof a);
    g_cpu.A[0] = pronta;
    g_cpu.A[1] = m68k_read32(pronta + 4);
    g_cpu.A[2] = m68k_read32(g_cpu.A[1] + 4);
    esegui(PREPARA);
    memcpy(g_cpu.D, d, sizeof d); memcpy(g_cpu.A, a, sizeof a); g_cpu.SR = sr;
}
