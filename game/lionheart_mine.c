/* lionheart_mine.c - le mine del volo sul drago con la vista piu' larga dello schermo dell'Amiga.
 *
 * Il gioco ha 32 posti per gli oggetti, e gli spari del drago ne vogliono uno ciascuno.  In 16:9 e con lo zoom le mine
 * nascevano prima e sparivano dopo: dove sono fitte prendevano tutti i posti e il drago smetteva di sparare.  Una mina
 * sta ferma, dondola e scoppia vicino a Valdyn: qui prende un posto solo nella finestra del 4:3 (che copre anche il
 * quadro in 16:9), e quelle piu' in la' si disegnano soltanto (game/lionheart_zoom.c), con lo stesso dondolio.
 * Gli altri nemici, quando restano pochi posti, aspettano: nascono appena se ne libera uno, o al piu' tardi dove nascono
 * in 4:3. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "genesis_runtime.h"
#include "amiga_hw.h"
#include "lionheart_largo.h"
#include "lionheart_mine.h"

extern uint64_t g_os_quadri;

#define TIPO_MINA  0x11E3ACu
#define GESTORE    0x10FF9Au
#define SCRIPT     0x11E3FEu                                 /* l'animazione: 24 parole */
#define OGGETTI    0x110A3Au
#define OGGETTO    0x8Au
#define IN_USO     0x110A36u
#define DRAGO      0x102FA8u
#define SPARO      0x10EAFAu

static uint32_t s_giro, s_testa;

static int attive(void) { return m68k_read8(0x117CC2u) == 6 && (g_amiga_zoom > 100 || lionheart_largo_attivo()); }
static int e_mina(uint32_t def) { return def < 0x3FFFE0u && m68k_read32(def + 4u) == TIPO_MINA; }
int lionheart_mina(uint32_t def) { return attive() && e_mina(def & 0xFFFFFFu); }

/* la fase dipende solo dalla definizione e dal giro: una mina che nasce continua il dondolio di quando era disegnata */
static uint32_t fase(uint32_t def) { return s_giro + def / 26u * 37u; }
static int dondolio(uint32_t def) { return (int16_t)m68k_read16(0x1177C2u + (fase(def) * 8u & 0x1FFu) * 2u) * 16 >> 16; }
static uint32_t passo(uint32_t def) { return fase(def) % 24u; }

static uint32_t immagine(void) {                             /* la numero $18 della lista del livello */
    uint32_t a = m68k_read32(0x117DC6u);
    for (int i = 1; i < 0x18 && a && a < 0x7FFF0u; i++) a = m68k_read32(a);
    return a < 0x7FFF0u ? a : 0;
}

void lionheart_mine_lontane(int sx, int dx, void (*fai)(uint32_t def, int x, int y, uint32_t immagine)) {
    if (!attive() || !s_testa) return;
    uint32_t img = immagine(), testa[2] = { s_testa, m68k_read32(m68k_read32(0x110A2Cu) & 0xFFFFFFu) & 0xFFFFFFu };
    if (!img) return;
    for (int l = 0; l < (testa[0] == testa[1] ? 1 : 2); l++) {
        uint32_t d = testa[l];
        for (int n = 0; n < 1000 && d && d < 0x3FFFE0u && !(d & 1u); n++, d = m68k_read32(d) & 0xFFFFFFu) {
            int x = m68k_read16(d + 8u);
            if (x > dx) break;
            if (x < sx || !e_mina(d) || m68k_read16(d + 0x16u) & 0x8400u) continue;      /* viva, distrutta o spenta */
            fai(d, x, m68k_read16(d + 0xAu) + dondolio(d), m68k_read32(img + 0x30u + (m68k_read16(SCRIPT + passo(d) * 2u) & 0xFFu) * 4u) & 0xFFFFFFu);
        }
    }
}

/* prove: LIONHEART_POSTI=1 conta i posti occupati e gli spari del drago mancati */
static void conta(void) {
    static int acceso = -1, prima = -1, massimo;
    static unsigned spari, mancati;
    if (acceso < 0) acceso = getenv("LIONHEART_POSTI") != NULL;
    if (!acceso || m68k_read8(0x117CC2u) != 6) return;
    uint32_t vivi = m68k_read32(IN_USO), drago = 0;
    int n = 0, nuovi = 0;
    for (uint32_t i = 0; i < 32; i++) {
        uint32_t a = OGGETTI + i * OGGETTO;
        if (!(vivi >> (m68k_read8(a + 3u) & 31u) & 1u)) continue;
        n++;
        if (m68k_read32(a + 4u) == DRAGO) drago = a;
    }
    if (n > massimo) massimo = n;
    if (!drago) return;
    int attesa = (int16_t)m68k_read16(drago + 0x54u);
    if (attesa == 0x14 && prima != 0x14) {
        for (uint32_t i = 0; i < 32; i++) {
            uint32_t a = OGGETTI + i * OGGETTO;
            if (vivi >> (m68k_read8(a + 3u) & 31u) & 1u && m68k_read32(a + 4u) == SPARO && m68k_read16(a + 0x28u) < m68k_read16(drago + 0x28u) + 100) nuovi++;
        }
        spari++;
        if (!nuovi) mancati++;
        fprintf(stderr, "[posti] q%llu telecamera %d posti %d (massimo %d) spari %u mancati %u%s\n", (unsigned long long)g_os_quadri,
                m68k_read16(0x115512u), n, massimo, spari, mancati, nuovi ? "" : " <- mancato");
    }
    prima = attesa;
}

/* i nemici in attesa di un posto */
#define LIBERI     6                                         /* i posti da lasciare agli spari */
#define N_ATTESA   32
static uint32_t s_attesa[N_ATTESA];
static int in_attesa(uint32_t def, int azione) {             /* 1 = aggiungi, -1 = togli, 0 = c'e'? */
    int libero = -1;
    for (int i = 0; i < N_ATTESA; i++) {
        if (s_attesa[i] == def) { if (azione < 0) s_attesa[i] = 0; return 1; }
        if (!s_attesa[i]) libero = i;
    }
    if (azione > 0 && libero >= 0) { s_attesa[libero] = def; return 1; }
    return 0;
}
static int pochi_posti(void) {                               /* D5 = i posti occupati */
    int n = 0;
    for (uint32_t v = g_cpu.D[5]; v; v &= v - 1) n++;
    return n > 32 - LIBERI;
}
static uint16_t basso(int r) { return (uint16_t)g_cpu.D[r]; }

/* $110738: A1 e' nella finestra; D0, D1, D3, D4 = quella interna: il gioco la fa nascere se sta fuori da questa */
static void nasce(uint32_t d, int cam) {
    if (e_mina(d)) { g_cpu.D[0] |= 0xFFFFu; return; }        /* anche se non e' appena entrata */
    int aspettava = in_attesa(d, 0);
    if (!aspettava && basso(0) <= m68k_read16(d + 0xCu) && basso(1) >= m68k_read16(d + 8u) &&
        basso(3) <= m68k_read16(d + 0xEu) && basso(4) >= m68k_read16(d + 0xAu)) return;
    if (m68k_read16(d + 8u) > cam + 0x160 && pochi_posti() && in_attesa(d, 1)) {
        g_cpu.D[0] &= 0xFFFF0000u; g_cpu.D[1] |= 0xFFFFu; g_cpu.D[3] &= 0xFFFF0000u; g_cpu.D[4] |= 0xFFFFu;    /* non adesso */
    } else if (aspettava) { in_attesa(d, -1); g_cpu.D[0] |= 0xFFFFu; }
}

void lionheart_mine_aggancio(uint32_t pc) {
    if (pc != 0x1106EEu && pc != 0x110706u && pc != 0x110738u && pc != 0x11097Au && pc != 0x1109C0u) return;
    static int cam_prima;
    int cam = m68k_read16(0x115512u);
    if (pc == 0x1106EEu) {
        s_giro++; s_testa = g_cpu.A[1] & 0xFFFFFFu; conta();
        if (abs(cam - cam_prima) > 32 || !attive()) memset(s_attesa, 0, sizeof s_attesa);      /* un altro punto del livello */
        cam_prima = cam;
        return;
    }
    if (!attive()) return;
    if (pc == 0x110706u) {                                   /* ogni definizione A1: fuori dalla finestra (D1) si salta */
        uint32_t d = g_cpu.A[1] & 0xFFFFFFu;
        uint32_t sx = m68k_read16(0x110A0Cu);
        if (e_mina(d) && (m68k_read16(d + 8u) > cam + 0x160 || m68k_read16(d + 0xCu) + 16 < cam)) sx = 0xFFFFu;
        g_cpu.D[1] = (g_cpu.D[1] & 0xFFFF0000u) | sx;
    } else if (pc == 0x110738u) {                            /* ... dentro */
        nasce(g_cpu.A[1] & 0xFFFFFFu, cam);
    } else if (pc == 0x1109C0u) {                            /* fuori dallo schermo: libera il posto */
        if (!e_mina(g_cpu.A[1] & 0xFFFFFFu)) return;
        g_cpu.D[0] = (g_cpu.D[0] & 0xFFFF0000u) | (uint32_t)(cam + 0x180);
        g_cpu.D[1] = (g_cpu.D[1] & 0xFFFF0000u) | (uint32_t)(cam > 0x10 ? cam - 0x10 : 0);
    } else {                                                 /* $11097A: sta per essere disegnata */
        uint32_t a = g_cpu.A[5] & 0xFFFFFFu, d = m68k_read32(a + 4u) & 0xFFFFFFu;
        if (!e_mina(d) || m68k_read32(a + 8u) != GESTORE || m68k_read32(a + 0x46u) != SCRIPT || m68k_read8(a + 2u) & 1u) return;
        int y = dondolio(d);
        m68k_write16(a + 0x54u, (uint16_t)(fase(d) * 8u)); m68k_write16(a + 0x56u, (uint16_t)y);
        m68k_write16(a + 0x22u, (uint16_t)(m68k_read16(d + 0xAu) + y));
        m68k_write32(a + 0x4Au, SCRIPT + passo(d) * 2u);
        m68k_write16(a + 0x1Eu, (uint16_t)(m68k_read16(SCRIPT + passo(d) * 2u) & 0xFFu));
    }
}
