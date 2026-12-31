/* lionheart_catapulte.c - le catapulte della nave volante si riarmano appena sono fuori dallo schermo.
 *
 * Nel gioco una catapulta scattata a vuoto torna carica solo se l'oggetto viene cancellato, molto oltre il bordo.  La
 * terza (definizione $139340) sta tra due muri: da li' la distanza non si raggiunge, in 4:3 come in 16:9, e senza il
 * masso non si sale.  Qui, quando non si vede piu', si rifa' la sua preparazione ($10C676): il gestore $10C6A8 rimette
 * il masso al giro dopo.
 *
 * Con lo zoom si vede cosi' tanto che non esce quasi mai: vale la distanza da Valdyn, quella a cui usciva dallo schermo
 * originale, anche se la catapulta si vede ancora.
 *
 * Appena fuori dal quadro il gioco non disegna piu' un oggetto e non lo cancella, ma la sua prima colonna puo' essere
 * ancora in memoria: riarmando in quel momento, al ritorno restava un pezzo del braccio di prima.  Le caselle che
 * occupava si ridisegnano appena rientrano (ripulisci). */
#include <string.h>
#include "genesis_runtime.h"
#include "amiga_hw.h"
#include "lionheart_largo.h"
#include "lionheart_zoom.h"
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
#define LONTANO_X  148                                       /* mezzo schermo originale e il margine */
#define LONTANO_Y  112
#define ATTESA_LONTANO 50

/* le caselle da ridisegnare, una volta per ognuno dei due quadri */
static int s_col, s_riga, s_colonne, s_righe;
static uint8_t s_fatte[2][8][8];

static void da_ripulire(int sx, int su, int dx, int giu) {
    s_col = sx / 16 - 1; s_riga = su / 16 - 1;
    s_colonne = dx / 16 + 2 - s_col; s_righe = giu / 16 + 2 - s_riga;
    if (s_colonne > 8) s_colonne = 8;
    if (s_righe > 8) s_righe = 8;
    memset(s_fatte, 0, sizeof s_fatte);
}

static void ripulisci(void) {
    static const uint32_t LISTA[2] = { 0x11577Eu, 0x1157C8u };
    uint32_t base = m68k_read32(0x117DD6u), passo = m68k_read16(0x117DA4u);
    int ultima = lionheart_largo_attivo() ? 23 : 19, restano = 0, segnate = 0;     /* mai le caselle di bordo */
    if (!s_colonne || !passo) return;
    for (int k = 0; k < 2; k++) {
        uint32_t o = m68k_read32(LISTA[k]) - base;
        int c0 = (int)(o % passo / 2u), r0 = (int)(o / passo);
        for (int y = 0; y < s_righe; y++) for (int x = 0; x < s_colonne; x++) {
            int c = s_col + x - c0, r = s_riga + y - r0;
            if (s_fatte[k][y][x]) continue;
            if (c < 1 || c > ultima || r < 1 || r > 14) { restano = 1; continue; }
            uint32_t a = LISTA[k] + 8u + (uint32_t)r * 4u;
            m68k_write32(a, m68k_read32(a) | 0x80000000u >> c);
            s_fatte[k][y][x] = 1; segnate = 1;
        }
    }
    if (segnate) m68k_write16(0x110A30u, 2);                 /* e gli oggetti sopra, anche fermi, si rifanno */
    if (!restano) s_colonne = 0;
}

void lionheart_catapulte_ciclo(void (*esegui)(uint32_t)) {
    static uint8_t fuori[N_OGGETTI], lontano[N_OGGETTI];
    ripulisci();
    uint32_t in_uso = m68k_read32(IN_USO), pronta = 0;
    int cx = m68k_read16(0x115512u), cy = m68k_read16(0x115514u), largo = lionheart_largo_attivo() ? 344 : 280, alto = ALTEZZA, vx, vy, vw, vh, zoom = 0;
    int gx = m68k_read16(0x113216u), gy = m68k_read16(0x11321Au);
    if (lionheart_zoom_vista(&vx, &vy, &vw, &vh)) {           /* con lo zoom si vede di piu' */
        zoom = 1;
        if (vx < cx) { largo += cx - vx; cx = vx; }
        if (vy < cy) { alto += cy - vy; cy = vy; }
        if (vx + vw > cx + largo) largo = vx + vw - cx;
        if (vy + vh > cy + alto) alto = vy + vh - cy;
    }
    for (uint32_t i = 0; i < N_OGGETTI; i++) {
        uint32_t a = OGGETTI + i * OGGETTO, gestore = m68k_read32(a + 8);
        int vivo = in_uso >> (m68k_read8(a + 3) & 31) & 1, scattato = m68k_read8(a + 2) & 1;
        if (vivo && gestore == MASSO && scattato) return;    /* Valdyn puo' esserci sopra */
        if (!vivo || gestore != SCATTA || !scattato || m68k_read32(m68k_read32(a + 4) + 4) != TIPO) { fuori[i] = lontano[i] = 0; continue; }
        int sx = m68k_read16(a + 0x28), dx = m68k_read16(a + 0x12), su = m68k_read16(a + 0x2C), giu = m68k_read16(a + 0x14);
        int via = dx < cx - MARGINE || sx > cx + largo + MARGINE || giu < cy - MARGINE || su > cy + alto + MARGINE;
        fuori[i] = (uint8_t)(!via ? 0 : fuori[i] < ATTESA ? fuori[i] + 1 : ATTESA);
        int via2 = zoom && (dx < gx - LONTANO_X || sx > gx + LONTANO_X || giu < gy - LONTANO_Y || su > gy + LONTANO_Y);
        lontano[i] = (uint8_t)(!via2 ? 0 : lontano[i] < ATTESA_LONTANO ? lontano[i] + 1 : ATTESA_LONTANO);
        if (fuori[i] == ATTESA || lontano[i] == ATTESA_LONTANO) { pronta = a; fuori[i] = lontano[i] = 0; }
    }
    if (!pronta) return;
    da_ripulire(m68k_read16(pronta + 0x28u), m68k_read16(pronta + 0x2Cu), m68k_read16(pronta + 0x12u), m68k_read16(pronta + 0x14u));
    uint32_t d[8], a[8]; uint16_t sr = g_cpu.SR;
    memcpy(d, g_cpu.D, sizeof d); memcpy(a, g_cpu.A, sizeof a);
    g_cpu.A[0] = pronta;
    g_cpu.A[1] = m68k_read32(pronta + 4);
    g_cpu.A[2] = m68k_read32(g_cpu.A[1] + 4);
    esegui(PREPARA);
    memcpy(g_cpu.D, d, sizeof d); memcpy(g_cpu.A, a, sizeof a); g_cpu.SR = sr;
}
