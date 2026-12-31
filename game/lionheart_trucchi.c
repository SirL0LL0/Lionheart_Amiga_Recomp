/* lionheart_trucchi.c - i trucchi, nel menu in gioco (Esc), sotto le voci del runner.
 *
 * Le variabili del gioco (base $100000), trovate confrontando la memoria e leggendo il codice:
 *   $1173AE word  energia (cuori pieni), $1173B0 word cuori massimi (fino a 8)
 *   $117202 word  vite           $1171F2 word  thalion (a 100: un cuore massimo in piu', $106166)
 *   $100E44 word  "Continue" rimasti
 *   $110396 word  spada, 1-4 (danno e palette: $114A5A)
 *   $109250 word  quadri di invulnerabilita' dopo un colpo (lampeggia quando i 2 bit bassi sono 0)
 *   $104D26 byte  volo libero: il gioco salta l'aggiornamento di Valdyn ($1121C6)
 *   $117E1E       tabella dei 14 livelli ($1E byte l'uno); $117E1A il livello in corso
 * Il salto di livello fa le scritture dell'uscita vera ($1123A4).  Il gioco non ha un tempo limite.
 * Tutto si applica nel punto sicuro del ciclo del livello ($10044E).
 * Le scelte stanno in config/trucchi.ini accanto all'eseguibile. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "genesis_runtime.h"
#include "amiga_menu.h"
#include "amiga_hw.h"
#include "lionheart_trucchi.h"

#define ENERGIA      0x1173AEu
#define CUORI        0x1173B0u
#define VITE         0x117202u
#define THALION      0x1171F2u
#define CONTINUA     0x100E44u
#define SPADA        0x110396u
#define INVULN       0x109250u
#define VOLO         0x104D26u
#define GIOC_X       0x113216u
#define GIOC_Y       0x11321Au
#define LIVELLI      0x117E1Eu
#define LIVELLO      0x117E1Au
#define N_LIVELLI    14
#define CUORI_MAX    8

extern uint64_t g_os_quadri;

static int s_energia, s_invuln, s_vite, s_continua;       /* salvati in trucchi.ini */
static int s_volo;                                         /* solo per questa partita */
static int s_volo_acceso;
static int s_corsa;                                        /* solo per le prove */
static int s_scelto;                                       /* livello scelto nel menu */
static int s_chiedi_livello = -1, s_chiedi_thalion, s_chiedi_cuori, s_chiedi_spada;

static void leggi(void) {
    char p[1100], r[128];
    amiga_percorso(p, sizeof p, "config", "trucchi.ini");
    FILE *f = fopen(p, "r");
    if (!f) return;
    while (fgets(r, sizeof r, f)) {
        int v;
        if (sscanf(r, "energia=%d", &v) == 1) s_energia = v != 0;
        else if (sscanf(r, "invulnerabile=%d", &v) == 1) s_invuln = v != 0;
        else if (sscanf(r, "vite=%d", &v) == 1) s_vite = v != 0;
        else if (sscanf(r, "continua=%d", &v) == 1) s_continua = v != 0;
    }
    fclose(f);
}

static void scrivi(void) {
    char p[1100];
    amiga_percorso(p, sizeof p, "config", "trucchi.ini");
    FILE *f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "energia=%d\ninvulnerabile=%d\nvite=%d\ncontinua=%d\n", s_energia, s_invuln, s_vite, s_continua);
    fclose(f);
}

/* LIONHEART_TRUCCHI="nome:quadro,...": le voci del menu a quei quadri, per le prove senza finestra
 * (energia, invuln, vite, continua, volo, corsa: lo scorrimento automatico a 8 punti per giro, zoom: il valore dopo, thalion, cuori, spada, livelloN con N da 0) */
static void prove(void) {
    static const char *e; static int letto;
    if (!letto) { e = getenv("LIONHEART_TRUCCHI"); letto = 1; }
    for (const char *c = e; c && *c; ) {
        char nome[32]; long q; int n = 0;
        if (sscanf(c, "%31[^:]:%ld%n", nome, &q, &n) < 2) break;
        static uint8_t fatto[512]; int k = (int)((c - e) % 512);
        if (g_os_quadri >= (uint64_t)q && !fatto[k]) {
            fatto[k] = 1;
            if (!strcmp(nome, "energia")) s_energia = 1;
            else if (!strcmp(nome, "invuln")) s_invuln = 1;
            else if (!strcmp(nome, "vite")) s_vite = 1;
            else if (!strcmp(nome, "continua")) s_continua = 1;
            else if (!strcmp(nome, "volo")) s_volo = !s_volo;
            else if (!strcmp(nome, "zoom")) g_amiga_zoom = g_amiga_zoom >= 150 ? 100 : g_amiga_zoom + 25;
            else if (!strcmp(nome, "corsa")) s_corsa = !s_corsa;
            else if (!strcmp(nome, "thalion")) s_chiedi_thalion += 25;
            else if (!strcmp(nome, "cuori")) s_chiedi_cuori++;
            else if (!strcmp(nome, "spada")) s_chiedi_spada++;
            else if (!strncmp(nome, "livello", 7)) s_chiedi_livello = atoi(nome + 7);
            fprintf(stderr, "[trucchi] q%llu %s\n", (unsigned long long)g_os_quadri, nome);
        }
        c += n;
        if (*c == ',') c++;
    }
}

/* a ogni giro del ciclo del livello; esegui() chiama una routine del gioco */
void lionheart_trucchi_ciclo(void (*esegui)(uint32_t)) {
    prove();
    if (s_corsa && m68k_read32(0x115D74u)) m68k_write32(0x115D74u, 0x80000u);
    if (m68k_read8(0x102845u)) s_volo = 0;                 /* la cavalcata: vedi volo_possibile */
    int cuori = 0, vite = 0, thalion = 0;                  /* cosa ridisegnare nel pannello */
    if (s_chiedi_cuori) {
        int m = m68k_read16(CUORI) + s_chiedi_cuori;
        s_chiedi_cuori = 0;
        if (m > CUORI_MAX) m = CUORI_MAX;
        m68k_write16(CUORI, (uint16_t)m); m68k_write16(ENERGIA, (uint16_t)m);
        cuori = 1;
    }
    if (s_chiedi_thalion) {                                /* come una moneta: a 100 un cuore massimo in piu' */
        int t = m68k_read16(THALION) + s_chiedi_thalion;
        s_chiedi_thalion = 0;
        while (t >= 100) {
            t -= 100;
            if (m68k_read16(CUORI) < CUORI_MAX) m68k_write16(CUORI, (uint16_t)(m68k_read16(CUORI) + 1));
            cuori = 1;
        }
        m68k_write16(THALION, (uint16_t)t);
        thalion = 1;
    }
    /* a zero cuori Valdyn sta gia' morendo: si lascia finire */
    if (s_energia && m68k_read16(ENERGIA) && m68k_read16(ENERGIA) < m68k_read16(CUORI)) {
        m68k_write16(ENERGIA, m68k_read16(CUORI));
        cuori = 1;
    }
    if (s_vite && m68k_read16(VITE) < 9) { m68k_write16(VITE, 9); vite = 1; }
    if (s_continua && m68k_read16(CONTINUA) < 6) m68k_write16(CONTINUA, 6);
    if (s_invuln && m68k_read16(INVULN) < 2) m68k_write16(INVULN, 2);
    int spada = s_chiedi_spada != 0;
    if (spada) {
        m68k_write16(SPADA, (uint16_t)((m68k_read16(SPADA) - 1 + s_chiedi_spada) % 4 + 1));
        s_chiedi_spada = 0;
    }
    if (cuori || vite || thalion || spada) {
        uint32_t d[8], a[8]; uint16_t sr = g_cpu.SR;
        memcpy(d, g_cpu.D, sizeof d); memcpy(a, g_cpu.A, sizeof a);
        if (cuori) esegui(0x117370u);
        if (vite) esegui(0x1171F4u);
        if (thalion) esegui(0x1171E4u);
        if (spada) esegui(0x114A5Au);
        memcpy(g_cpu.D, d, sizeof d); memcpy(g_cpu.A, a, sizeof a); g_cpu.SR = sr;
    }
    if (s_volo) {
        m68k_write8(VOLO, 0xFF);
        s_volo_acceso = 1;
        uint16_t j = m68k_read16(0xDFF00Cu);               /* JOY1DAT */
        int dx = ((j >> 1) & 1) - ((j >> 9) & 1), dy = ((j ^ (j >> 1)) & 1) - (((j >> 8) ^ (j >> 9)) & 1);
        int x = (int16_t)m68k_read16(GIOC_X) + dx * 6, y = (int16_t)m68k_read16(GIOC_Y) + dy * 6;
        if (x >= 0) m68k_write16(GIOC_X, (uint16_t)x);
        if (y >= 0) m68k_write16(GIOC_Y, (uint16_t)y);
    } else if (s_volo_acceso) {
        m68k_write8(VOLO, 0);
        s_volo_acceso = 0;
    }
    if (s_chiedi_livello >= 0 && s_chiedi_livello < N_LIVELLI) {   /* come l'uscita vera, $1123A4 */
        m68k_write32(LIVELLO, LIVELLI + (uint32_t)s_chiedi_livello * 0x1Eu);
        m68k_write8(0x102FCAu, 0xFF);
        m68k_write8(0x10283Eu, 0xFF);
    }
    s_chiedi_livello = -1;
}

/* ------------------------------------------------------------ menu in gioco */

extern int lionheart_in_partita(void);
static const char *si_no(int v) { return v ? TT("si'", "on") : TT("no", "off"); }

static void v_titolo(char *b, size_t n) { snprintf(b, n, TT("- Trucchi -", "- Cheats -")); }
static void v_energia(char *b, size_t n) { snprintf(b, n, TT("Energia infinita: %s", "Infinite energy: %s"), si_no(s_energia)); }
static void a_energia(int v) { (void)v; s_energia = !s_energia; scrivi(); }
static void v_invuln(char *b, size_t n) { snprintf(b, n, TT("Invulnerabile: %s", "Invulnerable: %s"), si_no(s_invuln)); }
static void a_invuln(int v) { (void)v; s_invuln = !s_invuln; scrivi(); }
static void v_vite(char *b, size_t n) { snprintf(b, n, TT("Vite infinite: %s", "Infinite lives: %s"), si_no(s_vite)); }
static void a_vite(int v) { (void)v; s_vite = !s_vite; scrivi(); }
static void v_continua(char *b, size_t n) { snprintf(b, n, TT("Continue infiniti: %s", "Infinite continues: %s"), si_no(s_continua)); }
static void a_continua(int v) { (void)v; s_continua = !s_continua; scrivi(); }
/* nella cavalcata (5-1) la mappa e' alta quanto lo schermo: volando se ne esce */
static int volo_possibile(void) { return lionheart_in_partita() && !m68k_read8(0x102845u); }
static void v_volo(char *b, size_t n) { snprintf(b, n, TT("Volo libero: %s", "Free flight: %s"), si_no(s_volo)); }
static void a_volo(int v) { (void)v; s_volo = !s_volo; }
static void v_thalion(char *b, size_t n) {
    if (lionheart_in_partita()) snprintf(b, n, "+25 thalion (%d)", m68k_read16(THALION) + s_chiedi_thalion);
    else snprintf(b, n, "+25 thalion");
}
static void a_thalion(int v) { if (v == 0) s_chiedi_thalion += 25; }
static void v_cuori(char *b, size_t n) {
    int m = m68k_read16(CUORI) + s_chiedi_cuori;
    if (lionheart_in_partita()) snprintf(b, n, TT("+1 cuore massimo (%d di %d)", "+1 maximum heart (%d of %d)"), m > CUORI_MAX ? CUORI_MAX : m, CUORI_MAX);
    else snprintf(b, n, TT("+1 cuore massimo", "+1 maximum heart"));
}
static void a_cuori(int v) { if (v == 0) s_chiedi_cuori++; }
static void v_spada(char *b, size_t n) {
    if (lionheart_in_partita()) snprintf(b, n, TT("Spada: %d di 4  < >", "Sword: %d of 4  < >"), (m68k_read16(SPADA) - 1 + s_chiedi_spada) % 4 + 1);
    else snprintf(b, n, TT("Spada", "Sword"));
}
static void a_spada(int v) { s_chiedi_spada = (s_chiedi_spada + (v < 0 ? 3 : 1)) % 4; }
static void v_livello(char *b, size_t n) {
    uint32_t a = LIVELLI + (uint32_t)s_scelto * 0x1Eu;
    snprintf(b, n, TT("Vai al livello: %d di %d (%d-%d)  < >", "Go to level: %d of %d (%d-%d)  < >"), s_scelto + 1, N_LIVELLI, m68k_read8(a), m68k_read8(a + 1));
}
static void a_livello(int v) {
    if (v) s_scelto = (s_scelto + (v < 0 ? N_LIVELLI - 1 : 1)) % N_LIVELLI;
    else { s_chiedi_livello = s_scelto; amiga_menu_chiudi(); }
}

static const amiga_voce_menu_t s_voci[] = {
    { v_titolo, NULL, NULL },
    { v_energia, a_energia, NULL },
    { v_invuln, a_invuln, NULL },
    { v_vite, a_vite, NULL },
    { v_continua, a_continua, NULL },
    { v_thalion, a_thalion, lionheart_in_partita },
    { v_cuori, a_cuori, lionheart_in_partita },
    { v_spada, a_spada, lionheart_in_partita },
    { v_volo, a_volo, volo_possibile },
    { v_livello, a_livello, lionheart_in_partita },
};

void lionheart_trucchi_avvia(void) {
    leggi();
    amiga_menu_registra(2, s_voci, (int)(sizeof s_voci / sizeof s_voci[0]));
}
