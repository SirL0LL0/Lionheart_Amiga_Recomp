/* lionheart_spec.c - cio' che il runner Amiga deve sapere di Lionheart.
 *
 * L'immagine (tools/lionheart_immagine.py) e' l'eseguibile originale
 * ricostruito dal Imploder: 7 hunk (CODE, BSS, 5 DATA) da $10000.  In testa i
 * vettori per il ricompilatore: SSP $3E0000, PC $10000.
 *
 * Lionheart e' un programma AmigaDOS: le chiamate al sistema vanno alle
 * librerie finte di game/lionheart_sistema.c attraverso dispatch_override.
 * Il caricatore del disco del gioco (che parla col drive via CIA-B e DSKLEN) e'
 * agganciato e servito dai file dei dischi (HLE, come fa WHDLoad):
 * LIONHEART_DISCO_ORIGINALE lascia il codice vero.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include "genesis_runtime.h"
#include "game_spec.h"
#include "amiga_debug.h"
#include "amiga_hw.h"
#include "lionheart_trucchi.h"
#include "lionheart_largo.h"
#include "lionheart_cielo.h"
#include "lionheart_zoom.h"
#include "lionheart_catapulte.h"
#include "lionheart_catene.h"
#include "lionheart_mine.h"
#include "amiga_paula.h"
#include "amiga_ingressi.h"
#include "amiga_stato.h"

void lionheart_interpreta_fino_al_ritorno(uint32_t pc);
void lionheart_stampa_interprete(void);
void lionheart_scoperta(uint32_t pc, int funzione);
int  lionheart_sistema(uint32_t addr);
void lionheart_avvia(void);
void lionheart_quadro(void);
uint32_t lionheart_file_apri(const char *nome);
int lionheart_verboso(void);
int      lionheart_file_mio(uint32_t handle);
uint32_t lionheart_file_leggi(uint32_t handle, uint32_t buffer, uint32_t quanti);
void     lionheart_file_chiudi(uint32_t handle);

extern uint64_t g_os_quadri;

#define INGRESSO 0x100000u
#define PILA     0x3E0000u

/* Indirizzi assoluti dentro il programma (base $100000; erano a base $10000).
 * $2000 invece e' chip RAM fissa: l'area degli overlay, sotto il programma. */
#define P_FLAG_DISCO 0x10283Du      /* $1283D: percorso disco (trackdisk) o libreria */
#define P_NOME_DISCO 0x102A8Cu      /* "Lionheart Disk N:x_x.xxx" */
#define P_NOME_FILE  0x102A9Du
#define P_NOME_CIFRA 0x102A9Fu

/* LIONHEART_OSSERVA=da:a  (LIONHEART_OSSERVA_DOPO=quadro): scritture della CPU
 * nell'intervallo, con l'indirizzo di ritorno dell'ultima chiamata */
extern int (*g_amiga_osserva_scrittura)(uint32_t a, int blitter);
extern uint32_t g_amiga_ultimo_ritorno;
extern uint32_t g_amiga_cpu_x;
static uint32_t s_osserva_da = ~0u, s_osserva_a;
static uint64_t s_osserva_dopo;
static long s_osserva_volte;
static int osserva_scrittura(uint32_t a, int blitter) {
    if (a < s_osserva_da || a >= s_osserva_a || g_os_quadri < s_osserva_dopo) return 0;
    if (getenv("LIONHEART_OSSERVA_ESCI")) { extern void lionheart_registri_interprete(void); lionheart_registri_interprete(); exit(0); }   /* la pila del C la stampa il runner */
    if (s_osserva_volte++ < 4000)
        fprintf(stderr, "[osserva] q%llu riga %u %s scrive $%06X = %04X (rit $%06X)\n", (unsigned long long)g_os_quadri,
                (unsigned)(g_cycle_accumulator / g_amiga_cpu_x / 454u), blitter ? "blitter" : "CPU",
                a, m68k_read16(a & ~1u), g_amiga_ultimo_ritorno);
    return 0;
}

static void osserva_prepara(void) {
    const char *e = getenv("LIONHEART_OSSERVA");
    if (!e) return;
    char *fine;
    s_osserva_da = (uint32_t)strtoul(e, &fine, 16);
    s_osserva_a = *fine == ':' ? (uint32_t)strtoul(fine + 1, NULL, 16) : s_osserva_da + 2;
    if (getenv("LIONHEART_OSSERVA_DOPO")) s_osserva_dopo = (uint64_t)atoll(getenv("LIONHEART_OSSERVA_DOPO"));
    g_amiga_osserva_scrittura = osserva_scrittura;
}

/* ------------------------------------------------------------ overlay
 * Lionheart e' a overlay: il caricatore legge x_?.INT/EXT sopra il proprio
 * codice e poi il decrunch Imploder ($27522) li decompone sul posto, all'indietro,
 * fino a riscrivere anche il proprio codice: le ultime istruzioni del decrunch
 * eseguono i byte dell'overlay (l'overlay si porta dietro il seguito, e' fatto
 * apposta).  Per questo dal decrunch in poi esegue l'interprete sulla memoria
 * vera: la CPU vera legge le istruzioni mentre la memoria cambia e cosi' fa
 * anche Musashi, mentre il C generato eseguirebbe il programma vecchio.
 *
 * Le funzioni native che l'overlay ha coperto restano bloccate (non si
 * eseguono dal C: e' codice diverso) finche' non diventano C nella build dopo. */
#define OVERLAY_DA 0x100000u
#define OVERLAY_A  0x181000u
static uint8_t s_bloccato[(OVERLAY_A - OVERLAY_DA) / 32];           /* un bit per long */

static jmp_buf s_uscita_nativa;                                     /* per lasciare il nativo al decrunch */
static volatile uint32_t s_riprendi;
static volatile int s_uscita_pronta;

int game_dispatch_table_size(void);
uint32_t amiga_dispatch_table_addr(int i);

static int gia_bloccato(uint32_t x) {
    if (x < OVERLAY_DA || x >= OVERLAY_A) return 0;
    uint32_t k = (x - OVERLAY_DA) >> 2;
    return (s_bloccato[k >> 3] >> (k & 7)) & 1;
}

static void segna(uint32_t x) {
    if (x < OVERLAY_DA || x >= OVERLAY_A) return;
    uint32_t k = (x - OVERLAY_DA) >> 2;
    s_bloccato[k >> 3] |= (uint8_t)(1u << (k & 7));
}

static int overlay_bloccato(uint32_t addr) { return gia_bloccato(addr); }

/* blocca tutte le funzioni native che toccano [$da, $a): la regione non e'
 * piu' il programma tradotto.  Ritorna quante funzioni ha bloccato. */
static int overlay_caricato(uint32_t buffer, uint32_t quanti) {
    uint32_t da = buffer < OVERLAY_DA ? OVERLAY_DA : buffer;
    uint32_t a = buffer + quanti > OVERLAY_A ? OVERLAY_A : buffer + quanti;
    int n = game_dispatch_table_size(), bloccate = 0;
    for (int i = 0; i < n; i++) {
        uint32_t inizio = amiga_dispatch_table_addr(i);
        uint32_t fine = i + 1 < n ? amiga_dispatch_table_addr(i + 1) : inizio + 0x10000u;
        if (fine <= da || inizio >= a) continue;
        for (uint32_t k = inizio; k < fine; k += 4) segna(k);
        bloccate++;
    }
    if (bloccate) g_recomp_indirizzo_bloccato = overlay_bloccato;
    if (lionheart_verboso()) fprintf(stderr, "[overlay] $%06X-$%06X: %d funzioni bloccate\n", da, a, bloccate);
    return bloccate;
}

/* L'overlay ha preso il posto del programma: da qui la memoria vera la esegue
 * l'interprete, e la catena nativa si abbandona (longjmp in avvia_gioco). */
void amiga_tail_frame_set(void *frame);
static void passa_all_interprete(uint32_t pc) {
    if (lionheart_verboso()) fprintf(stderr, "[overlay] da $%06X esegue l'interprete\n", pc);
    s_riprendi = pc;
    if (s_uscita_pronta) {
        amiga_tail_frame_set(0);       /* la catena nativa la abbandoniamo qui */
        longjmp(s_uscita_nativa, 1);
    }
}

/* Il ritorno dell'operazione corrente sta dentro la regione appena scritta?
 * Allora il "ritorno" esegue i byte nuovi: il seguito lo deve fare l'interprete
 * sulla memoria vera (per le letture e i decrunch che si sovrascrivono). */
static int ritorno_compreso(uint32_t buffer, uint32_t quanti) {
    uint32_t rit = m68k_read32(g_cpu.A[7]) & 0xFFFFFFu;
    return rit >= buffer && rit < buffer + quanti;
}

/* agganci (game.toml, kind = "game_hook") */
static uint64_t s_ultimo_ciclo = (uint64_t)-100;   /* l'ultimo quadro passato dal ciclo del livello */
/* i savestate solo in partita: il ciclo del livello e' passato da poco */
static int stato_possibile(void) { return g_os_quadri - s_ultimo_ciclo < 10; }
int lionheart_in_partita(void) { return stato_possibile(); }

/* ------------------------------------------------------------ effetti sonori su canali in piu'
 * Sull'Amiga gli effetti di Lionheart prendono un canale alla musica: il gestore del VBlank, dopo il tick del
 * player ($116C62 -> $1197B2 -> $119AD0), fa partire l'effetto chiesto ($116C8C) con $116EC0 dentro lo stato
 * del player, e la musica perde quella voce finche' l'effetto dura.  Qui il player ha due stati: quello della
 * musica (la memoria vera) e quello degli effetti (una copia).  Il tick gira due volte, l'avvio dell'effetto
 * solo sulla copia, e le scritture audio della copia vanno sui canali 4-7 di Paula (g_amiga_paula_banco). */
#include "amiga_paula.h"
#define SFX_A_DA 0x07E314u            /* blocchi dei canali, tabelle e variabili del player */
#define SFX_A_A  0x07E8D0u
#define SFX_B_DA 0x11AA12u            /* variabili del player nel programma */
#define SFX_B_A  0x11AA80u
#define SFX_TAB_DA 0x07E654u          /* puntatori ai dati della musica e degli strumenti: dalla musica */
#define SFX_TAB_A  0x07E870u
static uint8_t s_sfx_a[SFX_A_A - SFX_A_DA], s_sfx_b[SFX_B_A - SFX_B_DA];
static int s_sfx_pronto, s_sfx_annidato;
static int s_scambiato;                /* in memoria c'e' lo stato degli effetti */

/* Paula legge i blocchi canale (forme d'onda sintetizzate): i canali 4-7 dallo stato degli effetti, gli altri
 * da quello della musica, ovunque si trovino in quel momento */
static int paula_leggi(int canale, uint32_t a) {
    if (!s_sfx_pronto || a < SFX_A_DA || a >= SFX_A_A) return -1;
    int effetti = canale >= 4;
    if (effetti == s_scambiato) return g_amiga_mem[a];       /* quello giusto e' in memoria */
    return s_sfx_a[a - SFX_A_DA];
}

static void scambia_mondo(void) {
    s_scambiato = !s_scambiato;
    for (uint32_t i = 0; i < sizeof s_sfx_a; i++) {
        uint8_t t = g_amiga_mem[SFX_A_DA + i]; g_amiga_mem[SFX_A_DA + i] = s_sfx_a[i]; s_sfx_a[i] = t;
    }
    for (uint32_t i = 0; i < sizeof s_sfx_b; i++) {
        uint8_t t = g_amiga_mem[SFX_B_DA + i]; g_amiga_mem[SFX_B_DA + i] = s_sfx_b[i]; s_sfx_b[i] = t;
    }
}

/* esegue una funzione del gioco da qui (il suo rts toglie un ritorno finto) */
static void esegui(uint32_t addr) {
    g_cpu.A[7] -= 4;
    m68k_write32(g_cpu.A[7], 0);
    uint32_t posto = g_cpu.A[7];
    call_by_address(addr);
    if (g_cpu.A[7] == posto) g_cpu.A[7] += 4;
}

static void nel_mondo_effetti(uint32_t addr) {
    /* il volume generale ($11AA76, dissolvenze) e' uno solo, come sull'Amiga: dalla musica */
    s_sfx_b[0x11AA76u - SFX_B_DA] = g_amiga_mem[0x11AA76u];
    s_sfx_b[0x11AA77u - SFX_B_DA] = g_amiga_mem[0x11AA77u];
    scambia_mondo();
    g_amiga_paula_banco = 4;
    esegui(addr);
    g_amiga_paula_banco = 0;
    scambia_mondo();
}

/* Si carica un file: la musica e gli strumenti in memoria stanno per cambiare.  Un effetto ancora in corso userebbe
 * puntatori vecchi, e le forme d'onda che il player ritocca ($11A6BE) finirebbero ovunque: cambiando livello con un
 * suono in corso si rovinavano la copper list e lo schermo.  Gli effetti si fermano; il prossimo rifa' la copia */
void lionheart_effetti_ferma(void) {
    if (!s_sfx_pronto || s_sfx_annidato) return;
    s_sfx_pronto = 0;
    g_amiga_paula_banco = 4;
    m68k_write16(0xDFF096u, 0x000Fu);
    g_amiga_paula_banco = 0;
}

#include "amiga_stato.h"
static void stato_gioco(amiga_stato_t *st) {        /* savestate: lo stato degli effetti */
    amiga_stato_blocco(st, s_sfx_a, sizeof s_sfx_a);
    amiga_stato_blocco(st, s_sfx_b, sizeof s_sfx_b);
    AMIGA_STATO_VAR(st, s_sfx_pronto);
}

static int effetti_separati(void) {
    static int s = -1;
    if (s < 0) s = getenv("LIONHEART_EFFETTI_ORIGINALI") == NULL;     /* per confronto: come sull'Amiga */
    return s;
}

/* Una chiamata del gioco al tick del player o all'avvio di un effetto: la fa qui (1) o la lascia (0).  Il
 * player non e' tradotto: si arriva qui dal dispatch (al_miss) e dall'interprete (lionheart_musashi.c).  Il
 * ritorno lo toglie chi chiama, come per le librerie finte. */
int lionheart_effetti_aggancio(uint32_t addr) {
    addr &= 0xFFFFFFu;
    if ((addr != 0x1197B2u && addr != 0x116EC0u) || s_sfx_annidato || !effetti_separati()) return 0;
    s_sfx_annidato = 1;
    uint32_t salva_d[8], salva_a[7];
    memcpy(salva_d, g_cpu.D, sizeof salva_d);
    memcpy(salva_a, g_cpu.A, sizeof salva_a);
    if (addr == 0x1197B2u) {                       /* il tick: musica, poi effetti */
        esegui(0x119AD0u);
        if (s_sfx_pronto) nel_mondo_effetti(0x119AD0u);
    } else {                                       /* l'avvio di un effetto: solo nello stato degli effetti */
        if (!s_sfx_pronto) {                       /* la prima volta: una copia della musica, ferma e muta ($119A38) */
            memcpy(s_sfx_a, g_amiga_mem + SFX_A_DA, sizeof s_sfx_a);
            memcpy(s_sfx_b, g_amiga_mem + SFX_B_DA, sizeof s_sfx_b);
            nel_mondo_effetti(0x119A38u);
            s_sfx_pronto = 1;
        }
        /* i dati di musica e strumenti cambiano con il livello: dalla memoria vera */
        memcpy(s_sfx_a + (SFX_TAB_DA - SFX_A_DA), g_amiga_mem + SFX_TAB_DA, SFX_TAB_A - SFX_TAB_DA);
        /* Sull'Amiga l'effetto parte sopra lo stato della musica in quel canale: alcuni danno solo la nota e
         * usano lo strumento della musica ($8A), la nota precedente fa da partenza agli scivolamenti.  Il blocco
         * del canale (D1 = $116C90, $CE byte da $7E314) si copia dalla musica prima di avviarlo. */
        {
            uint32_t canale = m68k_read32(0x116C90u) & 3u;
            uint32_t blocco = 0x7E314u + canale * 0xCEu;
            memcpy(s_sfx_a + (blocco - SFX_A_DA), g_amiga_mem + blocco, 0xCE);
        }
        nel_mondo_effetti(0x116EC0u);
    }
    memcpy(g_cpu.D, salva_d, sizeof salva_d);
    memcpy(g_cpu.A, salva_a, sizeof salva_a);
    s_sfx_annidato = 0;
    return 1;
}

/* L'ultimo boss ($10D3D0): a ogni colpo la stanza prende una di sei tavolozze ($10D426, $20 byte l'una), 0-5 secondo
 * l'energia rimasta (da 269, una ogni 53 punti).  Con 1-4 punti il conto da' 6: il gioco copiava come colori le
 * istruzioni che seguono la tabella, e la stanza restava azzurra fino al finale.  Con danno 7 (269 = 38 * 7 + 3) capita
 * sempre, al penultimo colpo; e' cosi' anche sull'Amiga.  Vale l'ultima tavolozza; un salvataggio gia' rovinato si
 * ripara (il colore 11 no: e' la parete che pulsa) */
#define TAVOLOZZE  0x10D426u
#define COLORI     0x7C154u                                  /* nella copper list: registro e valore, da COLOR00 */
static void tavolozza_persa(void) {
    if (m68k_read16(COLORI) != 0x180u) return;
    for (uint32_t k = 0; k < 16; k++) if (k != 11 && m68k_read16(COLORI + 2u + k * 4u) != m68k_read16(TAVOLOZZE + 6u * 32u + k * 2u)) return;
    for (uint32_t k = 0; k < 16; k++) if (k != 11) m68k_write16(COLORI + 2u + k * 4u, m68k_read16(TAVOLOZZE + 5u * 32u + k * 2u));
}

static int prima_istruzione(uint32_t pc) {
    if (pc == 0x10D3D0u) { if ((int16_t)g_cpu.D[2] > 5) g_cpu.D[2] = 5; return 0; }
    lionheart_mine_aggancio(pc);                             /* prima dello zoom, che prende nota di cosa si disegna */
    lionheart_zoom_aggancio(pc);
    if (lionheart_largo_aggancio(pc)) return 1;
    lionheart_catene_aggancio(pc);
    if (pc == 0x115E50u) { lionheart_cielo_aggancio(); return 0; }
    /* il ciclo del livello, dopo l'attesa del quadro: qui la pila del C e' sempre uguale, i savestate
     * del menu (F5/F9) si fanno qui */
    if (pc == 0x10044Eu) {
        s_ultimo_ciclo = g_os_quadri;
        lionheart_trucchi_ciclo(esegui);
        lionheart_catapulte_ciclo(esegui);
        tavolozza_persa();
        if (amiga_stato_in_attesa()) amiga_stato_esegui();
        return 0;
    }
    /* codice automodificante: il NOP di $104EE4 diventa RTS ($105102) */
    if (pc == 0x104EE4u) return m68k_read16(0x104EE4u) == 0x4E75u;
    { static int originale = -1; if (originale < 0) originale = getenv("LIONHEART_DISCO_ORIGINALE") != NULL; if (originale) return 0; }
    if (pc == 0x1028ACu) {
        { static int volte; if (volte++ < 20 && lionheart_verboso()) fprintf(stderr, "[128AC] q%llu $1283D=%02X A6=$%06X A5=$%06X\n",
              (unsigned long long)g_os_quadri, m68k_read8(P_FLAG_DISCO), g_cpu.A[6] & 0xFFFFFFu, g_cpu.A[5] & 0xFFFFFFu); }
        if (getenv("LIONHEART_FORZA_A5")) m68k_write8(P_FLAG_DISCO, 0xFF);   /* prova */
    }
    if (pc == 0x11B18Eu) {
        { static int volte; if (volte++ < 4 && lionheart_verboso()) fprintf(stderr, "[2B18E] q%llu A6=$%06X A5=$%06X D1=$%08X D3=$%08X\n",
              (unsigned long long)g_os_quadri, g_cpu.A[6] & 0xFFFFFFu, g_cpu.A[5] & 0xFFFFFFu, g_cpu.D[1], g_cpu.D[3]); }

    }
    if (pc == 0x11AD08u) {                       /* apri file: il nome sta in $12A9D (D1 = "Lionheart Disk N:...") */

        char nome[160];
        uint32_t a = P_NOME_FILE;
        int i = 0, buono = 1;
        for (; i < (int)sizeof nome - 1; i++) {
            nome[i] = (char)m68k_read8(a + (uint32_t)i);
            if (!nome[i]) break;
            if (nome[i] < 0x20 || nome[i] > 0x7E) { buono = 0; break; }
        }
        nome[i] = 0;
        { static int volte; if (volte++ < 10 && lionheart_verboso()) {
            fprintf(stderr, "[hle disco] q%llu a $2AD08: \"%s\"%s  hex:", (unsigned long long)g_os_quadri, nome, buono ? "" : " (non buono)");
            for (int k = 0; k < 24; k++) fprintf(stderr, " %02X", m68k_read8(P_NOME_DISCO + (uint32_t)k));
            fprintf(stderr, "\n"); } }
        static char ultimo[160];
        if (!buono || !nome[0]) {
            /* il nome e' stato sovrascritto dalla lettura dell'overlay: la cifra del file
             * e' riscritta a $12A9F, l'estensione la prendo dall'ultimo nome valido */
            char cifra = (char)m68k_read8(P_NOME_CIFRA);
            const char *punto = strchr(ultimo, '.');
            if (m68k_read8(P_NOME_FILE) == 'x' && cifra >= '0' && cifra <= '9' && punto) {
                snprintf(nome, sizeof nome, "x_%c%s", cifra, punto);
                buono = 1;
            } else if (ultimo[0]) { memcpy(nome, ultimo, sizeof nome); buono = 1; }
        } else {
            memcpy(ultimo, nome, sizeof ultimo);
        }
        if (!buono || !nome[0]) return 0;         /* non e' un nome: lascia il codice vero */
        g_cpu.D[0] = lionheart_file_apri(nome);
        if (lionheart_verboso()) fprintf(stderr, "[hle disco] apri \"%s\" = %u\n", nome, g_cpu.D[0]);
        return 1;
    }
    if (pc == 0x102BD2u) {                        /* leggi: D1 handle, D2 buffer, D3 quanti */
        if (!lionheart_file_mio(g_cpu.D[1])) return 0;
        if (lionheart_verboso()) fprintf(stderr, "[hle disco] leggi handle %u, buffer $%06X, max %u\n",
                g_cpu.D[1], g_cpu.D[2] & 0xFFFFFFu, g_cpu.D[3]);
        g_cpu.D[0] = lionheart_file_leggi(g_cpu.D[1], g_cpu.D[2], g_cpu.D[3]);
        /* se la lettura ha coperto il proprio ritorno, il seguito e' codice
         * nuovo (l'overlay si carica sopra il caricatore): lo esegue l'interprete */
        if (g_cpu.D[0] && ritorno_compreso(g_cpu.D[2] & 0xFFFFFFu, g_cpu.D[0])) {
            uint32_t rit = m68k_read32(g_cpu.A[7]) & 0xFFFFFFu;
            g_cpu.A[7] += 4;
            g_cpu.PC = rit;
            passa_all_interprete(rit);
        }
        return 1;
    }
    if (pc == 0x100590u) {                        /* "Quit" confermato nel menu: il gioco rimetterebbe a posto l'Amiga e
                                                   * tornerebbe ad AmigaDOS, che qui non c'e'; si chiude come la finestra */
        fprintf(stderr, "[lionheart] Quit dal menu\n");
        exit(0);
    }
    if (pc == 0x102BEAu) {                        /* chiudi: D1 handle */
        if (!lionheart_file_mio(g_cpu.D[1])) return 0;
        lionheart_file_chiudi(g_cpu.D[1]);
        g_cpu.D[0] = 0;
        return 1;
    }
    /* $117522: ingresso del decrunch Imploder (A0 = flusso "IMP!").  Il gioco
     * carica x_?.INT/EXT sopra se' e li decompone sul posto: quando il
     * decrunch copre il proprio ritorno si sta riscrivendo anche il seguito
     * del caricatore, e da li' la memoria vera la segue l'interprete (i
     * decrunch di soli dati restano nativi). */
    if (pc == 0x117522u) {
        uint32_t base = g_cpu.A[0] & 0xFFFFFFu;
        if (m68k_read32(base) == 0x494D5021u) {              /* IMP! */
            uint32_t dim = m68k_read32(base + 4);
            if (lionheart_verboso()) fprintf(stderr, "[overlay] decrunch a $%06X: $%06X byte\n", base, dim);
            if (ritorno_compreso(base, dim)) {
                overlay_caricato(base + 12, dim - 12);
                passa_all_interprete(0x117522u);
                return 1;
            }
        }
    }
    return 0;
}

/* un salto a un indirizzo che il ricompilatore non conosce: se e' una funzione del
 * sistema finto la fa lionheart_sistema, altrimenti la esegue l'interprete (che la
 * aggiunge a game/funzioni_scoperte.toml per la build dopo). */
static int al_miss(uint32_t addr) {
    if (lionheart_effetti_aggancio(addr)) return 1;
    if (lionheart_sistema(addr)) return 1;
    lionheart_scoperta(addr & 0xFFFFFFu, 1);
    lionheart_interpreta_fino_al_ritorno(addr);
    return 1;
}

static void dopo_il_quadro(uint64_t quadro) {
    lionheart_quadro();
    lionheart_largo_quadro();
    /* LIONHEART_PROVA_EFFETTI=quadro: dal quadro dato chiede al gioco un effetto ogni 50 quadri (la richiesta
     * del gioco, $116CA2 con D2 = numero), per confrontare gli effetti con LIONHEART_EFFETTI_ORIGINALI=1 */
    static long da = -2;
    if (da == -2) da = getenv("LIONHEART_PROVA_EFFETTI") ? atol(getenv("LIONHEART_PROVA_EFFETTI")) : -1;
    if (da >= 0 && (long)quadro >= da && ((long)quadro - da) % 50 == 0 && ((long)quadro - da) / 50 < 40 && !s_sfx_annidato) {
        uint32_t d[8], a[8];
        memcpy(d, g_cpu.D, sizeof d); memcpy(a, g_cpu.A, sizeof a);
        g_cpu.D[2] = (uint32_t)(((long)quadro - da) / 50);
        fprintf(stderr, "[prova effetti] q%llu effetto %u\n", (unsigned long long)quadro, g_cpu.D[2]);
        esegui(0x116CA2u);
        memcpy(g_cpu.D, d, sizeof d); memcpy(g_cpu.A, a, sizeof a);
    }
}

static void avvia_gioco(void) {
    g_amiga_paula_leggi = paula_leggi;
    g_amiga_stato_gioco = stato_gioco;
    {   /* il secondo pulsante del joystick: l'azione Salto (Alt, B del joypad) con "2 Buttons" nelle opzioni */
        extern int g_amiga_salto_pulsante2;
        g_amiga_salto_pulsante2 = 1;
    }
    g_amiga_stato_possibile = stato_possibile;
    lionheart_trucchi_avvia();
    lionheart_largo_avvia();
    lionheart_cielo_avvia();
    lionheart_zoom_avvia();
    lionheart_avvia();                       /* il sistema finto: basi, ExecBase, vettori */
    osserva_prepara();                       /* LIONHEART_OSSERVA */
    g_cpu.A[7] = PILA;
    g_cpu.SR = 0x2700;                        /* un programma AmigaDOS parte in supervisore */
    /* LIONHEART_INTERPRETA=1: tutto il gioco con Musashi (stesso hardware) */
    if (getenv("LIONHEART_INTERPRETA")) {
        extern int g_lionheart_interprete_puro;
        extern void (*g_amiga_esegui)(uint32_t pc);
        g_lionheart_interprete_puro = 1;
        g_amiga_esegui = lionheart_interpreta_fino_al_ritorno;
        g_cpu.A[7] -= 4;
        m68k_write32(g_cpu.A[7], 0);
        lionheart_interpreta_fino_al_ritorno(INGRESSO);
        fprintf(stderr, "[lionheart] il gioco e' tornato da $%06X\n", INGRESSO);
        return;
    }
    s_uscita_pronta = 1;
    if (setjmp(s_uscita_nativa) == 0) {
        call_by_address(INGRESSO);
        fprintf(stderr, "[lionheart] il gioco e' tornato da $%06X\n", INGRESSO);
        return;
    }
    /* un overlay ha preso il posto del programma: da qui la memoria vera la
     * esegue l'interprete (i gestori di eccezione compresi) */
    {
        extern void (*g_amiga_esegui)(uint32_t pc);
        g_amiga_esegui = lionheart_interpreta_fino_al_ritorno;
    }
    uint32_t pc = s_riprendi;
    for (;;) {
        lionheart_interpreta_fino_al_ritorno(pc);
        pc = g_cpu.PC & 0xFFFFFFu;
        if (!pc) break;
        if (overlay_bloccato(pc)) continue;   /* ancora dentro l'overlay */
        call_by_address(pc);                 /* codice nativo valido */
        pc = g_cpu.PC & 0xFFFFFFu;
        if (!pc) break;
    }
    fprintf(stderr, "[lionheart] fermo a PC $%06X\n", g_cpu.PC & 0xFFFFFFu);
}

const GameSpec g_game_spec = {
    .display_name      = "Lionheart",
    .short_name        = "Lionheart",
    .call_entry_point  = avvia_gioco,
    .instruction_hook  = prima_istruzione,
    .dispatch_override = al_miss,
    .on_frame_post     = dopo_il_quadro,
};
