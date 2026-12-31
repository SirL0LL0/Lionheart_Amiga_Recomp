/* lionheart_musashi.c - l'interprete di riserva (tier-3) descritto dal toolkit
 * (docs/concepts/code-you-cannot-see-ahead-of-time): quando il gioco arriva a
 * codice che il ricompilatore non aveva tradotto, lo eseguiamo un'istruzione
 * per volta con Musashi, cosi' il gioco prosegue, e l'indirizzo finisce da solo in
 * game/funzioni_scoperte.toml: alla build dopo e' C come il resto.
 *
 * Serve a due posti (entrambi in game/lionheart_kit.c):
 *   - dispatch_override: chiamata a una funzione non ricompilata;
 *   - hybrid_jmp_interpret: salto con indice calcolato a runtime.
 *
 * I registri si sincronizzano dai/verso g_cpu (runner), la memoria passa dalle
 * funzioni m68k_read/write del runner: un solo modello di memoria.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m68k.h"
#include "genesis_runtime.h"
#include "amiga_debug.h"
#include "amiga_codice.h"

extern uint64_t g_os_quadri;
int g_lionheart_interprete_puro;            /* niente ritorni al nativo: per le prove */

/* game/funzioni_scoperte.toml: da build/cmake, o accanto all'eseguibile */
static void file_scoperte(char *b, size_t n, int qui) {
    static const char *const su[] = { "../../game/", "../../../game/" };
    for (int i = 0; i < 2 && !qui; i++) {
        snprintf(b, n, "%sfunzioni_scoperte.toml", su[i]);
        FILE *f = fopen(b, "rb");
        if (f) { fclose(f); return; }
    }
    snprintf(b, n, "funzioni_scoperte.toml");
}

int genesis_game_instruction_hook(uint32_t pc);
int lionheart_verboso(void);

void lionheart_scoperta(uint32_t pc, int funzione) {
    static uint8_t visti[0x1000000 / 8];
    if (pc & 1 || pc >= 0x1000000u || visti[pc >> 3] >> (pc & 7) & 1) return;
    visti[pc >> 3] |= (uint8_t)(1u << (pc & 7));
    if (lionheart_verboso()) fprintf(stderr, "[nuovo] %s $%06X, ritorno $%06X\n", funzione ? "funzione" : "salto", pc,
            (uint32_t)m68k_read32(g_cpu.A[7]) & 0xFFFFFFu);
    amiga_esame("[nuovo] %s $%06X", funzione ? "funzione" : "salto", pc);
    if (pc < 0x100000u || pc >= 0x181000u) return;     /* fuori dal programma */
    /* Con gli overlay gli indirizzi scoperti sono spesso dell'overlay, non
     * dell'immagine tradotta: scriverli in funzioni_scoperte.toml farebbe
     * tradurre codice sbagliato.  LIONHEART_SEGNA_SCOPERTE riaccende la raccolta. */
    { static int segna = -1; if (segna < 0) segna = getenv("LIONHEART_SEGNA_SCOPERTE") != NULL; if (!segna) return; }
    char nome[300];
    file_scoperte(nome, sizeof nome, 0);
    FILE *f = fopen(nome, "rb");
    if (!f) { file_scoperte(nome, sizeof nome, 1); f = fopen(nome, "rb"); }
    static char testo[1 << 18];
    size_t n = 0;
    if (f) { n = fread(testo, 1, sizeof testo - 1, f); fclose(f); }
    testo[n] = 0;
    char *fine = strrchr(testo, ']');
    if (!fine) fine = testo + snprintf(testo, sizeof testo, "[functions]\nextra = [\n");
    *fine = 0;
    f = fopen(nome, "wb");
    if (!f) return;
    fprintf(f, "%s%s0x%06X,  # ritorno $%06X, quadro %llu\n]\n", testo, funzione ? "  " : "  # salto: ", pc,
            (uint32_t)m68k_read32(g_cpu.A[7]) & 0xFFFFFFu, (unsigned long long)g_os_quadri);
    fclose(f);
}

/* --- bus di memoria: le funzioni del runner ----------------------------- */
/* Il tempo dentro un pezzo di Musashi: g_cycle_accumulator si aggiorna solo alla fine del pezzo (anche una riga
 * intera), quindi per gli accessi ai chip si aggiungono i cicli gia' corsi.  Senza, chi aspetta il pennello
 * leggendo VHPOSR non vede mai la fine di una riga: il gestore dei boss aspetta $FFD5 (riga 255), alla riga dopo
 * il contatore riparte da 0 e restava fermo un quadro intero. */
static int s_in_corso;                  /* siamo dentro m68k_execute */
static int e_dei_chip(unsigned int a) {
    a &= 0xFFFFFFu;
    if (!s_in_corso || a < 0xBF0000u || a >= 0xE00000u) return 0;
    /* il blitter (DMACONR e $040-$074) resta al tempo del pezzo: la CPU rallentata dal blitter sul bus non e'
     * emulata, e con l'attesa esatta lo zoom delle colonne dell'intro durava 10 s invece dei 14,5 di WinUAE */
    unsigned int r = a & 0x1FEu;
    return !(a >= 0xDFF000u && (r == 0x002u || (r >= 0x040u && r <= 0x074u)));
}
static uint32_t orologio_avanti(void) {
    uint32_t c = (uint32_t)m68k_cycles_run();
    g_cycle_accumulator += c;
    return c;
}
static void orologio_indietro(uint32_t c) {
    /* un evento piu' vicino (interrupt appena chiesto): il pezzo finisce li' */
    int32_t resta = g_vblank_threshold > g_cycle_accumulator ? (int32_t)(g_vblank_threshold - g_cycle_accumulator) : 1;
    g_cycle_accumulator -= c;
    if (resta < m68k_cycles_remaining()) m68k_modify_timeslice(resta - m68k_cycles_remaining());
}
#define LETTURA(n) unsigned int m68k_read_memory_##n(unsigned int a) { \
    if (!e_dei_chip(a)) return m68k_read##n(a); \
    uint32_t c = orologio_avanti(); unsigned int v = m68k_read##n(a); orologio_indietro(c); return v; }
#define SCRITTURA(n) void m68k_write_memory_##n(unsigned int a, unsigned int v) { \
    if (!e_dei_chip(a)) { m68k_write##n(a, v); return; } \
    uint32_t c = orologio_avanti(); m68k_write##n(a, v); orologio_indietro(c); }
LETTURA(8) LETTURA(16) LETTURA(32)
SCRITTURA(8) SCRITTURA(16) SCRITTURA(32)

static int s_pronto = 0;

static void prepara(void) {
    if (!s_pronto) {
        m68k_init();
        m68k_set_cpu_type(M68K_CPU_TYPE_68000);
        s_pronto = 1;
    }
}

/* g_cpu -> registri Musashi */
static void dentro(void) {
    prepara();
    m68k_set_reg(M68K_REG_SR, g_cpu.SR);
    for (int i = 0; i < 8; i++) {
        m68k_set_reg(M68K_REG_D0 + i, g_cpu.D[i]);
        m68k_set_reg(M68K_REG_A0 + i, g_cpu.A[i]);
    }
    m68k_set_reg(M68K_REG_PC, g_cpu.PC);
}

/* registri Musashi -> g_cpu */
static void fuori(void) {
    for (int i = 0; i < 8; i++) {
        g_cpu.D[i] = m68k_get_reg(NULL, M68K_REG_D0 + i);
        g_cpu.A[i] = m68k_get_reg(NULL, M68K_REG_A0 + i);
    }
    g_cpu.SR = (uint16_t) m68k_get_reg(NULL, M68K_REG_SR);
    g_cpu.PC = m68k_get_reg(NULL, M68K_REG_PC);
}

/* Esegui al massimo `budget` cicli da `pc` e torna i registri al chiamante. */
void lionheart_interpreta(uint32_t pc, int budget) {
    prepara();
    g_cpu.PC = pc;
    dentro();
    m68k_execute((unsigned) (budget > 0 ? budget : 20000));
    fuori();
}

#define MAX_INGRESSI 4096
static struct { uint32_t pc; uint64_t volte, istruzioni; } s_ingressi[MAX_INGRESSI];
static int s_n_ingressi;

static int ingresso(uint32_t pc) {
    for (int i = 0; i < s_n_ingressi; i++) if (s_ingressi[i].pc == pc) return i;
    if (s_n_ingressi == MAX_INGRESSI) return MAX_INGRESSI - 1;
    s_ingressi[s_n_ingressi].pc = pc;
    return s_n_ingressi++;
}

void lionheart_stampa_interprete(void) {
    if (!lionheart_verboso()) return;
    uint64_t tot = 0;
    for (int i = 0; i < s_n_ingressi; i++) tot += s_ingressi[i].istruzioni;
    fprintf(stderr, "[interprete] %d ingressi, %llu istruzioni, ultimo PC $%06X\n", s_n_ingressi,
            (unsigned long long)tot, s_pronto ? m68k_get_reg(NULL, M68K_REG_PPC) & 0xFFFFFFu : 0);
    for (int i = 0; i < s_n_ingressi; i++)
        fprintf(stderr, "[interprete] $%06X: %llu volte, %llu istruzioni\n", s_ingressi[i].pc,
                (unsigned long long)s_ingressi[i].volte, (unsigned long long)s_ingressi[i].istruzioni);
}

int lionheart_sistema(uint32_t addr);
int lionheart_e_del_sistema(uint32_t addr);

/* --- gancio di istruzione di Musashi -------------------------------------
 * Si ferma (m68k_end_timeslice) solo alle istruzioni che contano per il
 * passaggio nativo/interprete: chiamate, rts, rte.  Tra una e l'altra Musashi
 * corre da solo: niente sincronizzazione dei registri a ogni istruzione. */
static volatile int s_ferma;
static volatile int s_pila_caricata;     /* l'ultima istruzione era lea <ea>,A7 o movea.l <ea>,A7 */
static volatile int s_voce = -1;         /* per contare le istruzioni dell'ingresso */
static int s_gancio_installato;

/* Gli agganci del gioco (16:9, cielo) che cambiano registri o memoria e poi lasciano proseguire: il C generato li
 * chiama da se', qui vanno chiamati quando la stessa routine gira nell'interprete.  La preparazione dello schermo
 * dei boss ($10333E) non e' tradotta: senza, il buffer del 16:9 restava nella chip RAM sopra il pavimento. */
static int aggancio_di_passaggio(uint32_t pc) {
    switch (pc) {
    case 0x100590u: case 0x100674u: case 0x102C8Au: case 0x10486Eu: case 0x10D3D0u: case 0x110560u: case 0x1106EEu: case 0x110706u: case 0x110738u: case 0x11097Au: case 0x1109C0u: case 0x114E32u: case 0x114E70u: case 0x114F3Cu: case 0x115010u: case 0x115DCCu: case 0x115E50u: return 1;
    }
    return 0;
}

static void gancio_istruzione(unsigned int pc) {
    pc &= 0xFFFFFFu;
    if (pc >= 0x100590u && pc <= 0x115E50u && aggancio_di_passaggio(pc)) {
        M68KState salva = g_cpu;
        for (int i = 0; i < 8; i++) {
            g_cpu.D[i] = m68k_get_reg(NULL, M68K_REG_D0 + i);
            g_cpu.A[i] = m68k_get_reg(NULL, M68K_REG_A0 + i);
        }
        genesis_game_instruction_hook(pc);
        for (int i = 0; i < 8; i++) {
            m68k_set_reg(M68K_REG_D0 + i, g_cpu.D[i]);
            if (i < 7) m68k_set_reg(M68K_REG_A0 + i, g_cpu.A[i]);
        }
        g_cpu = salva;
    }
    uint16_t op = m68k_read16(pc);
    s_pila_caricata = (op & 0xFFC0u) == 0x4FC0u || (op & 0xFFC0u) == 0x2E40u;
    if (s_voce >= 0) s_ingressi[s_voce].istruzioni++;
    if ((op & 0xFFC0u) == 0x4E80u || (op & 0xFF00u) == 0x6100u || op == 0x4E75u || op == 0x4E73u) {
        s_ferma = 1;
        m68k_end_timeslice();
    }
}

/* diagnostica: dove sta l'interprete adesso */
void lionheart_registri_interprete(void) {
    fprintf(stderr, "[interprete] PC %06X", m68k_get_reg(NULL, M68K_REG_PPC));
    for (int i = 0; i < 16; i++) fprintf(stderr, " %c%d=%X", i < 8 ? 'D' : 'A', i & 7, m68k_get_reg(NULL, M68K_REG_D0 + i));
    fprintf(stderr, "\n");
}

/* LIONHEART_TRACCIA_RIT letta una volta: getenv a ogni giro dell'interprete costava piu' del codice */
static int traccia_rit(void) {
    static int t = -2;
    if (t == -2) t = getenv("LIONHEART_TRACCIA_RIT") ? atoi(getenv("LIONHEART_TRACCIA_RIT")) : -1;
    return t;
}

/* c'e' una funzione tradotta a questo indirizzo (la tabella del dispatch), e non e' coperta da un overlay */
static int nativa(uint32_t a) {
    static uint8_t *bit;
    if (!bit) {
        bit = calloc(0x1000000 / 16, 1);
        int n = g_amiga_codice->dispatch_size();
        for (int i = 0; i < n; i++) {
            uint32_t t = g_amiga_codice->table_addr(i) & 0xFFFFFEu;
            bit[t >> 4] |= (uint8_t)(1u << ((t >> 1) & 7));
        }
    }
    a &= 0xFFFFFEu;
    if (!(bit[a >> 4] >> ((a >> 1) & 7) & 1)) return 0;
    return !(g_recomp_indirizzo_bloccato && g_recomp_indirizzo_bloccato(a));
}

void lionheart_interpreta_fino_al_ritorno(uint32_t pc) {
    /* il sistema operativo finto (librerie, gestore del livello 3) non e' codice */
    if (lionheart_sistema(pc)) return;
    int voce = ingresso(pc & 0xFFFFFFu);
    s_ingressi[voce].volte++;
    g_dstat.interpretate++;
    uint32_t sp0 = g_cpu.A[7];
    if (traccia_rit() >= 0) {
        static int n;
        if (n++ < 30) fprintf(stderr, "[entra] interprete a $%06X, A7 $%06X, SR %04X\n", pc & 0xFFFFFFu, sp0, g_cpu.SR);
    }
    g_cpu.PC = pc;
    dentro();
    if (!s_gancio_installato) { m68k_set_instr_hook_callback(gancio_istruzione); s_gancio_installato = 1; }
    int voce_prima = s_voce;
    s_voce = voce;
    for (;;) {
        s_ferma = 0;
        uint32_t budget = g_vblank_threshold > g_cycle_accumulator ? g_vblank_threshold - g_cycle_accumulator : 1;
        if (budget > 400000u) budget = 400000u;
        s_in_corso = 1;
        uint32_t usati = (uint32_t)m68k_execute(budget);
        s_in_corso = 0;
        g_cycle_accumulator += usati;
        fuori();
        if (traccia_rit() >= 0 && g_os_quadri >= (uint64_t)traccia_rit()) {
            static int n;
            if (n++ < 300) fprintf(stderr, "[passo] q%llu PC $%06X A7 $%06X SR %04X ferma %d usati %u\n",
                    (unsigned long long)g_os_quadri, g_cpu.PC & 0xFFFFFFu, g_cpu.A[7], g_cpu.SR, s_ferma, usati);
        }
        if (g_cpu.A[7] > sp0) {
            /* non e' tornato: ha azzerato lo stack e salta altrove */
            uint32_t rit = m68k_read32(sp0) & 0xFFFFFFu;
            if (traccia_rit() >= 0)
                fprintf(stderr, "[rit] pila piu' alta: da $%06X a PC $%06X, A7 $%06X (sp0 $%06X), rit $%06X\n",
                        pc & 0xFFFFFFu, g_cpu.PC & 0xFFFFFFu, g_cpu.A[7], sp0, rit);
            if (s_pila_caricata ||
                ((g_cpu.PC & 0xFFFFFFu) != rit && g_cpu.A[7] != sp0 + 6 && g_cpu.A[7] != sp0 + 4))
                call_by_address(g_cpu.PC & 0xFFFFFFu);
            s_voce = voce_prima;
            return;
        }
        if (s_ferma) {
            uint16_t op = m68k_read16(m68k_get_reg(NULL, M68K_REG_PPC) & 0xFFFFFFu);
            if (op == 0x4E73u) {              /* rte: la fa Musashi con i suoi due stack */
                if (traccia_rit() >= 0)
                    fprintf(stderr, "[rit] rte: torna a PC $%06X A7 $%06X\n",
                            g_cpu.PC & 0xFFFFFFu, g_cpu.A[7]);
                s_voce = voce_prima;
                return;
            }
            if (op == 0x4E75u) {              /* rts: se non e' uscita dalla funzione si continua */
                dentro();
                continue;
            }
            /* una chiamata: al sistema finto (le librerie non sono codice) e alle funzioni tradotte
             * si esce dall'interprete; verso altro codice non tradotto (l'overlay che chiama se'
             * stesso) si resta in Musashi: aprire ogni volta un nuovo ingresso costava moltissimo
             * (Lionheart: il "Continue?" chiama $50170 milioni di volte aspettando il joystick) */
            uint32_t dove_ora = g_cpu.PC & 0xFFFFFFu;
            {   /* il player audio: tick ed effetti fatti da lionheart_spec.c (due stati, canali in piu') */
                int lionheart_effetti_aggancio(uint32_t addr);
                uint32_t pila = g_cpu.A[7], ritorno = m68k_read32(pila);
                if (lionheart_effetti_aggancio(dove_ora)) {
                    g_cpu.A[7] = pila + 4;
                    g_cpu.PC = ritorno;
                    dentro();
                    continue;
                }
            }
            if (lionheart_e_del_sistema(dove_ora) || (!g_lionheart_interprete_puro && nativa(dove_ora))) {
                uint32_t dove = dove_ora;
                uint32_t pila = g_cpu.A[7], ritorno = m68k_read32(pila);
                call_by_address(dove);
                if (g_rte_pending) { s_voce = voce_prima; return; }
                if (g_cpu.A[7] == pila) g_cpu.A[7] += 4;   /* l'rts tradotto lascia il ritorno */
                g_cpu.PC = ritorno;
                dentro();
                continue;
            }
            dentro();
            continue;
        }
        if (g_cycle_accumulator >= g_vblank_threshold) {
            uint32_t qui = g_cpu.PC;
            glue_check_vblank();
            g_cpu.PC = qui;
            dentro();
        }
    }
    s_voce = voce_prima;
}

int lionheart_interpreta_pronto(void) { return s_pronto; }
