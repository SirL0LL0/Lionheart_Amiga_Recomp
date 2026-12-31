/* lionheart_largo.c - il 16:9 vero: 64 pixel di livello in piu' (280x208 -> 344x208).
 *
 * Il motore: mappa a tile 16x16, buffer circolare di PF1 largo $2A byte (21 tile), tre copie in verticale, maschere
 * di 21 bit per i tile da ridisegnare.  In 16:9 la riga e' $32 byte (25 tile): cambiano le costanti della
 * tabella LARGO (immediati letti dalla memoria: game/immediati_lionheart.txt), il buffer sta in $1C0000-$1FF000
 * (sulla chip RAM dell'Amiga non ci starebbe) e la telecamera tiene Valdyn 32 pixel piu' a destra, cosi' si vede
 * di piu' da tutti e due i lati.  Il fetch, i moduli e la copper list restano quelli del gioco: le 64 colonne a
 * destra le legge il disegno della riga (amiga_hw.c, g_amiga_destra).
 * Gli sfondi (PF2) sono larghi 320 pixel piu' lo scorrimento, ma si ripetono: periodo in largo_periodo.
 * Il formato si cambia dove il gioco prepara lo schermo (inizio livello o vita persa, $102C8A). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "genesis_runtime.h"
#include "amiga_hw.h"
#include "lionheart_largo.h"
#include "lionheart_zoom.h"

#define EXTRA     64
#define META      (EXTRA / 2)
#define BUF_FINE  0x1FF000u
#define BUF_DA    0x181000u

/* indirizzo del dato (non dell'istruzione), byte, valore 4:3, valore 16:9 */
static const struct { uint32_t a; uint8_t n; uint32_t stretto, largo; } LARGO[] = {
    /* larghezza della riga del buffer */
    { 0x114E96, 2, 0x2A, 0x32 }, { 0x114EC2, 2, 0x2A0, 0x320 },
    { 0x1150A4, 2, 0x28, 0x30 }, { 0x11587A, 2, 0x28, 0x30 }, { 0x115066, 2, 0x28, 0x30 },   /* BLTDMOD dei tile */
    { 0x1153CA, 2, 0xA8, 0xC8 }, { 0x1153DE, 2, 0x7E, 0x96 }, { 0x11440C, 2, 0x7E, 0x96 },
    { 0x115406, 4, 0x2A, 0x32 }, { 0x115418, 4, 0x2A, 0x32 }, { 0x11542A, 4, 0x2A, 0x32 },
    { 0x11543E, 4, 0x2A, 0x32 }, { 0x115450, 4, 0x2A, 0x32 }, { 0x115462, 4, 0x2A, 0x32 },
    { 0x115474, 4, 0x2A, 0x32 }, { 0x115486, 4, 0x2A, 0x32 }, { 0x115498, 4, 0x2A, 0x32 },
    { 0x114414, 4, 0x2A, 0x32 }, { 0x114420, 4, 0x2A, 0x32 },
    { 0x104932, 4, 0x13B0, 0x1770 },                            /* 6 piani: puntatori dopo le 20 righe del pannello */
    { 0x11654E, 2, 0x56, 0x6E },                                /* il modulo sotto il pelo dell'acqua (dato) */
    /* la riga che entra scorrendo in verticale: 16 passi, quelli a 1 disegnano due tile (16+5 = 21, 16+9 = 25) */
    { 0x115548, 4, 0x00010000, 0x00010100 }, { 0x11554C, 4, 0x01000001, 0x01010001 },
    { 0x115550, 4, 0x00000100, 0x00010100 }, { 0x115554, 4, 0x00010000, 0x01000100 },
    /* oggetti: ritaglio a destra, maschera dei tile coperti, moduli */
    { 0x111C72, 2, 0x13, 0x17 }, { 0x111CAA, 4, 0xFFFFE000, 0xFFFFFE00 },
    { 0x111DAC, 2, 0x12, 0x16 }, { 0x111EC4, 2, 0x13, 0x17 }, { 0x111FB0, 2, 0x12, 0x16 }, { 0x1120E0, 2, 0x12, 0x16 },
    { 0x111E2A, 4, 0x2A, 0x32 }, { 0x112032, 4, 0x2A, 0x32 }, { 0x111EF4, 2, 0x2A, 0x32 }, { 0x112118, 2, 0x28, 0x30 },
    /* maschere "tutto lo schermo": 21 -> 25 colonne */
    { 0x114BF6, 4, 0xFFFFF800, 0xFFFFFF80 }, { 0x114BFC, 4, 0xFFFFF800, 0xFFFFFF80 }, { 0x114C02, 4, 0xFFFFF800, 0xFFFFFF80 },
    { 0x1035D2, 4, 0xFFFFF800, 0xFFFFFF80 }, { 0x1035D8, 4, 0xFFFFF800, 0xFFFFFF80 }, { 0x1035DE, 4, 0xFFFFF800, 0xFFFFFF80 },
    { 0x10DDDC, 4, 0xFFFFF800, 0xFFFFFF80 }, { 0x10DDE6, 4, 0xFFFFF800, 0xFFFFFF80 }, { 0x10DDEC, 4, 0xFFFFF800, 0xFFFFFF80 },
    { 0x103686, 2, 0x15, 0x19 }, { 0x103698, 4, 0x7FFFF000, 0x7FFFFF00 },                   /* il ragno del mondo 2 */
    /* telecamera: la fascia in cui sta Valdyn e il limite destro della mappa */
    { 0x115A52, 2, 0xA6, 0xC6 }, { 0x115A68, 2, 0xA6, 0xC6 }, { 0x115A6E, 2, 0x86, 0xA6 }, { 0x115A82, 2, 0x86, 0xA6 },
    { 0x115A06, 2, 0xD2, 0x112 }, { 0x115A34, 2, 0x28, 0x48 }, { 0x105266, 2, 0x130, 0x170 },
    /* oggetti: quando nascono, quando spariscono, da dove entrano */
    { 0x108F54, 2, 0x150, 0x190 }, { 0x1106BC, 2, 0x160, 0x1A0 },
    /* le due finestre grandi: distanze del 4:3 rispetto a Valdyn (META in meno per lato).  Quella normale ha i margini
     * del gioco (48 oltre la striscia di 16 in cui si nasce) e in piu' sparisci_prima() */
    { 0x110690, 2, 0x200, 0x220 }, { 0x110688, 2, 0xB0, 0x90 }, { 0x110664, 2, 0x3D0, 0x3F0 }, { 0x11065C, 2, 0x280, 0x260 },
    { 0x11092E, 2, 0x30, 0x30 }, { 0x110932, 2, 0x30, 0x30 },
    { 0x10EFF2, 2, 0x130, 0x170 }, { 0x10F3B6, 2, 0x118, 0x158 }, { 0x10FAFC, 2, 0xF0, 0x130 },
};
#define N_LARGO ((int)(sizeof LARGO / sizeof LARGO[0]))

static uint32_t leggi(uint32_t a, int n) { return n == 4 ? m68k_read32(a) : m68k_read16(a); }

/* in vigore adesso: lo dice la memoria, cosi' un savestate porta con se' il suo formato */
int lionheart_largo_attivo(void) { return m68k_read16(0x114E96u) == 0x32; }

static void scrivi_tabella(int largo) {
    static int controllata;                                  /* le costanti sono quelle attese? */
    if (!controllata) {
        controllata = 1;
        for (int i = 0; i < N_LARGO; i++) {
            uint32_t v = leggi(LARGO[i].a, LARGO[i].n);
            if (v != LARGO[i].stretto && v != LARGO[i].largo)
                fprintf(stderr, "[largo] a $%06X c'e' $%X, atteso $%X\n", LARGO[i].a, v, LARGO[i].stretto);
        }
    }
    for (int i = 0; i < N_LARGO; i++) {
        uint32_t v = largo ? LARGO[i].largo : LARGO[i].stretto;
        if (LARGO[i].n == 4) m68k_write32(LARGO[i].a, v); else m68k_write16(LARGO[i].a, (uint16_t)v);
    }
}

/* Molti oggetti, quando nascono, cambiano la mappa sotto di se' (tolgono il tile segnaposto, chiudono una fossa)
 * contando di essere ancora fuori dallo schermo: in 16:9 possono essere gia' in vista, e il buffer resterebbe
 * con il tile vecchio.  Si ricorda la mappa disegnata: le celle cambiate si ridisegnano. */
#define MAPPA_MAX 0x20000u
static uint8_t s_ombra[MAPPA_MAX];

/* il tile della cella (indirizzo nella mappa) nel buffer, a d; il buffer e' un anello di tre copie */
static void disegna_tile(uint32_t cella, uint32_t d) {
    uint8_t *m = g_amiga_mem;
    uint32_t fine = m68k_read32(0x11553Au), giro = m68k_read32(0x11552Eu);
    uint32_t s = m68k_read32(0x117DD2u) + (m68k_read16(cella) & 0x7FFu) * 2u;
    uint32_t passo_s = m68k_read16(0x115878u) + 2u, passo_d = m68k_read16(0x11587Au) + 2u;
    int righe = m68k_read16(0x117DB0u) >> 6;
    if (d >= fine) d -= giro;
    for (int y = 0; y < righe; y++, s += passo_s, d += passo_d)
        if (s + 1 < g_amiga_mem_size && d + 1 < g_amiga_mem_size) { m[d] = m[s]; m[d + 1] = m[s + 1]; }
}

/* Le copie sono tre: due si vedono, la terza entra in uso quando il buffer fa il giro.  Una cella cambiata va
 * rifatta in tutte (come fa il gioco in $11504A), o il tile vecchio ricompare piu' tardi. */
static void segna_cambiati(uint32_t a3) {
    if (a3 != 0x11577Eu && a3 != 0x1157C8u && a3 != 0x115812u) return;
    uint32_t base = m68k_read32(0x117DD6u), mappa = m68k_read32(a3), riga = m68k_read16(0x117DA4u);
    uint32_t dest = m68k_read32(a3 + 4), riga_buf = m68k_read32(0x117DA6u), copia = m68k_read32(0x11552Au);
    /* Solo le celle interne, come fa il gioco con gli oggetti: i puntatori della lista hanno due quadri, e la
     * memoria di una cella di bordo puo' essere gia' passata alla riga o alla colonna che entra dall'altra parte */
    for (uint32_t r = 1; r < 15; r++) for (uint32_t c = 1; c < 24; c++) {
        uint32_t a = mappa + r * riga + c * 2u, o = a - base;
        if (a < base || o + 1 >= MAPPA_MAX || a + 1 >= g_amiga_mem_size) continue;
        if (!memcmp(&s_ombra[o], &g_amiga_mem[a], 2)) continue;
        memcpy(&s_ombra[o], &g_amiga_mem[a], 2);
        for (uint32_t k = 0; k < 3u; k++) disegna_tile(a, dest + r * riga_buf + c * 2u + k * copia);
    }
}

/* LIONHEART_VERIFICA=1: dopo il ripristino la copia dello sfondo deve essere uguale alla mappa; una cella che
 * ha un altro tile intero per 4 giri e' un difetto */
extern uint64_t g_os_quadri;
static void verifica(uint32_t a3) {
    static int si = -1; static long volte; static uint16_t durate[2][MAPPA_MAX / 2];
    uint16_t *dura = durate[a3 == 0x1157C8u];                /* una per copia: puo' essere sbagliata una sola */
    if (si < 0) si = getenv("LIONHEART_VERIFICA") != NULL;
    if (!si) return;
    const uint8_t *m = g_amiga_mem;
    uint32_t mappa = m68k_read32(a3), dest = m68k_read32(a3 + 4), base = m68k_read32(0x117DD6u);
    uint32_t rm = m68k_read16(0x117DA4u), rb = m68k_read32(0x117DA6u), fine = m68k_read32(0x11553Au), giro = m68k_read32(0x11552Eu);
    uint32_t tile = m68k_read32(0x117DD2u), ps = m68k_read16(0x115878u) + 2u, pd = m68k_read16(0x11587Au) + 2u;
    int righe = m68k_read16(0x117DB0u) >> 6;
    for (uint32_t r = 1; r < 14; r++) for (uint32_t c = 1; c < 23; c++) {
        uint32_t a = mappa + r * rm + c * 2u, d = dest + r * rb + c * 2u, o = (a - base) / 2u;
        uint32_t t = tile + (m68k_read16(a) & 0x7FFu) * 2u;
        if (d >= fine) d -= giro;
        int male = 0;
        for (int y = 0; y < righe && !male; y++) male = memcmp(m + d + (uint32_t)y * pd, m + t + (uint32_t)y * ps, 2) != 0;
        if (o >= MAPPA_MAX / 2) continue;
        if (!male) { dura[o] = 0; continue; }
        if (++dura[o] != 4) continue;
        int quale = -1;                                      /* che tile c'e' al suo posto? */
        for (int k = 0; k < 0x800 && quale < 0; k++) {
            int ok = 1;
            for (int y = 0; y < righe && ok; y++) ok = !memcmp(m + d + (uint32_t)y * pd, m + tile + (uint32_t)k * 2u + (uint32_t)y * ps, 2);
            /* o spostato di una linea (le copie distano 16 righe di tile piu' una linea): disegnato nella copia sbagliata */
            int piani = righe / 16, su = 1;
            for (int y = piani; y < righe && su; y++) su = !memcmp(m + d + (uint32_t)(y - piani) * pd, m + tile + (uint32_t)k * 2u + (uint32_t)y * ps, 2);
            if (ok || su) quale = k;
        }
        if (quale < 0 || volte++ >= 400) continue;           /* un oggetto fisso (piattaforme), non un tile */
        fprintf(stderr, "[verifica] q%llu lista $%X cella %u,%u (vista %u,%u) mappa $%X c'e' $%X\n", (unsigned long long)g_os_quadri, a3,
                o % (rm / 2), o / (rm / 2), c, r, m68k_read16(a) & 0x7FFu, (unsigned)quale);
    }
}

/* $11585A in 16:9: ridisegna i tile segnati nelle maschere (25 colonne invece di 21).  A3 = lista */
static void tile_segnati(void) {
    uint32_t a3 = g_cpu.A[3] & 0xFFFFFFu, lista = a3;
    segna_cambiati(a3);
    uint32_t mappa = m68k_read32(a3), dest = m68k_read32(a3 + 4);
    uint32_t riga_mappa = m68k_read16(0x117DA4u), riga_buf = m68k_read32(0x117DA6u);
    a3 += 8;
    for (int r = 0; r < 16; r++, a3 += 4) {
        uint32_t bit = m68k_read32(a3);
        if (bit) m68k_write32(a3, 0);
        for (int c = 0; c < 25 && bit; c++, bit <<= 1) {
            if (bit & 0x80000000u) disegna_tile(mappa + (uint32_t)c * 2u, dest + (uint32_t)c * 2u);
        }
        mappa += riga_mappa;
        dest += riga_buf;
    }
    g_cpu.A[3] = a3;
    verifica(lista);
}

/* $11097A: tutti gli oggetti vivi, prima del disegno; $1109C0: solo quelli non disegnati, il gioco decide se l'oggetto A5 (definizione A1) e' abbastanza lontano da cancellarlo: rinascera' da capo.
 * In 4:3 succede META punti prima, rispetto a Valdyn, e la catapulta della nave volante, scattata a vuoto, si riarma
 * solo cosi' (in 16:9 la mappa finisce prima).  Ma un oggetto nasce solo quando la sua definizione sta nella striscia
 * di 16 punti accanto allo schermo: cancellato li' rinasce subito, e se si cancellasse di nuovo potrebbe mancare
 * quando la striscia entra in vista.  Percio' si anticipa solo per chi e' gia' stato in vista, e con la definizione
 * ad almeno 4 punti dal bordo; il rinato resta fino alla distanza del gioco. */
static void sparisci_prima(int decide) {
    static uint32_t visto[32];                               /* per posto: la definizione gia' stata in vista */
    uint32_t a5 = g_cpu.A[5] & 0xFFFFFFu, def = m68k_read32(a5 + 4u) & 0xFFFFFFu, posto = (a5 - 0x110A3Au) / 0x8Au;
    if (a5 < 0x110A3Au || posto >= 32 || m68k_read16(def + 0x16u) & 0x6100u) return;     /* solo la finestra normale */
    int cam = m68k_read16(0x115512u), bordo = cam + m68k_read16(0x108F54u);
    int vx, vy, vw, vh;
    if (lionheart_zoom_vista(&vx, &vy, &vw, &vh)) {          /* con lo zoom i bordi sono quelli della vista */
        if (vx < cam) cam = vx;
        if (vx + vw > bordo) bordo = vx + vw;
    }
    int sx = m68k_read16(a5 + 0x28u), dx = m68k_read16(a5 + 0x12u);
    int def_sx = m68k_read16(def + 8u), def_dx = m68k_read16(def + 0xCu);
    if (dx >= cam && sx <= bordo) { visto[posto] = def; return; }
    if (!decide || visto[posto] != def) return;
    if (dx < cam - 0x40 + META && def_dx <= cam - 4) g_cpu.D[1] |= 0xFFFFu;              /* cmp $12(a5),d1; bhi */
    else if (sx > bordo + 0x40 - META && def_sx >= bordo + 4) g_cpu.D[0] &= 0xFFFF0000u; /* cmp $28(a5),d0; bcs */
    else return;
    visto[posto] = 0;
}

int lionheart_in_partita(void);
static int s_spostata;                                       /* quanto e' andata a sinistra la telecamera iniziale */

/* gli agganci (game.toml); 1 = la funzione e' fatta */
int lionheart_largo_aggancio(uint32_t pc) {
    int largo = lionheart_largo_attivo();
    switch (pc) {
    case 0x102C8Au:                                          /* il gioco prepara lo schermo: livello nuovo o vita persa */
        memset(s_ombra, 0xFF, sizeof s_ombra);               /* niente e' ancora disegnato: il primo giro rifa' tutto */
        if (largo != (g_amiga_formato_largo != 0)) {
            largo = !largo;
            scrivi_tabella(largo);
            int lim = m68k_read16(0x115D6Au) + (largo ? -EXTRA : EXTRA);
            m68k_write16(0x115D6Au, (uint16_t)(lim < 0 ? 0 : lim));
        }
        return 0;
    case 0x10486Eu:                                          /* pavimento del boss: D1 = telecamera - inizio dell'arena */
        /* In 16:9 la telecamera sta META a sinistra e quando parte lo scontro puo' essere ancora prima dell'arena:
         * il gioco divide per 8 senza segno (lsr) e durante il caricamento il pavimento usciva spostato di 36 righe.
         * Prima della striscia non c'e' niente da leggere: sta gia' dove la telecamera si ferma subito dopo */
        if ((int16_t)g_cpu.D[1] < 0) { g_cpu.D[1] &= 0xFFFF0000u; g_cpu.D[2] &= 0xFFFF0000u; }
        return 0;
    case 0x11097Au: case 0x1109C0u:                          /* oggetti lontani */
        if (largo) sparisci_prima(pc == 0x1109C0u);
        return 0;
    case 0x114E32u: {                                        /* telecamera iniziale: META a sinistra, dentro la mappa */
        s_spostata = 0;
        if (!largo) return 0;
        int x = (int16_t)m68k_read16(0x115512u), lim = m68k_read16(0x115D6Au), n = x - META;
        if (n > lim) n = lim;
        if (n < 0) n = 0;
        s_spostata = x - n;
        m68k_write16(0x115512u, (uint16_t)n); m68k_write16(0x103326u, (uint16_t)n); m68k_write16(0x115D64u, (uint16_t)n);
        return 0;
    }
    case 0x114E70u:                                          /* Valdyn resta dov'era nel livello */
        if (largo) m68k_write16(0x113216u, (uint16_t)(m68k_read16(0x113216u) + s_spostata));
        return 0;
    case 0x114F3Cu:                                          /* la colonna che entra da destra (moveq #$28) */
        if (largo) g_cpu.D[1] = g_cpu.D[2] = 0x30;
        return 0;
    case 0x115010u:                                          /* la fine del buffer */
        if (largo) g_cpu.A[0] = BUF_FINE;
        return 0;
    case 0x11585Au:
        if (!largo) return 0;
        tile_segnati();
        return 1;
    }
    return 0;
}

/* il periodo (byte) dello sfondo che comincia ad a: le colonne oltre il fetch sono uguali a quelle un periodo
 * prima; 0 = si legge di seguito, -1 = a specchio (l'immagine e' larga 320 e non si ripete) */
int lionheart_largo_periodo(uint32_t a) {
    if (a >= BUF_DA && a < 0x200000u) return 0;              /* il buffer del livello */
    uint32_t de2 = m68k_read32(0x117DE2u), de6 = m68k_read32(0x117DE6u), dea = m68k_read32(0x117DEAu);
    if (m68k_read8(0x102845u)) {                             /* mondo 5 */
        uint32_t e02 = m68k_read32(0x117E02u);
        if (a >= e02 && a < e02 + 0x1400u) return 2;
        if (a >= de6) return 32;
        return 8;
    }
    if (a >= dea) return 0;                                  /* il piano in prospettiva: righe da 80 byte */
    if (m68k_read8(0x102843u)) return a >= de6 ? 32 : a >= de2 ? -1 : 0;
    return a >= de2 ? 20 : 0;
}

void lionheart_largo_avvia(void) {
    g_amiga_formato_possibile = 1;
    g_amiga_destra_periodo = lionheart_largo_periodo;
}

/* le vite (sprite 4, 5 e 7 del pannello) stanno al bordo destro: x 240-262 in 4:3, EXTRA piu' in la' in 16:9 */
static void vite_a_destra(int largo) {
    static const uint32_t SPR[3] = { 0x7E9D8u, 0x7EA20u, 0x7EB34u };
    for (int i = 0; i < 3; i++) {
        uint32_t pos = m68k_read16(SPR[i]);
        if (pos >> 8 != 0x31 || m68k_read16(SPR[i] + 2) >> 8 != 0x41) continue;      /* non e' il pannello */
        int h = pos & 0xFF;                                  /* mezzi pixel: 196-207 in 4:3 */
        if (largo && h >= 190 && h < 210) h += EXTRA / 2;
        else if (!largo && h >= 190 + EXTRA / 2 && h < 210 + EXTRA / 2) h -= EXTRA / 2;
        else continue;
        m68k_write16(SPR[i], (uint16_t)(pos & 0xFF00u) | (uint16_t)h);
    }
}

/* i savestate portano con se' le costanti: quelli fatti prima delle distanze qui sopra hanno le vecchie */
static void distanze_nuove(void) {
    if (m68k_read16(0x110690u) == 0x220 && m68k_read16(0x110932u) == 0x30) return;
    for (int i = 0; i < N_LARGO; i++)
        if (LARGO[i].a >= 0x11065Cu && LARGO[i].a <= 0x110932u) m68k_write16(LARGO[i].a, (uint16_t)LARGO[i].largo);
}

/* a ogni quadro: quante colonne in piu', e da quale memoria si riconoscono le righe del livello */
void lionheart_largo_quadro(void) {
    int l = lionheart_largo_attivo();
    g_amiga_destra = l ? EXTRA : 0;
    if (l) distanze_nuove();
    if (lionheart_in_partita()) vite_a_destra(l);
    g_amiga_destra_da = BUF_DA;
    g_amiga_destra_a = 0x200000u;
}
