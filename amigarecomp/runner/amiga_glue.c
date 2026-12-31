/* amiga_glue.c - l'ABI che il C generato da m68k-recomp-core si aspetta,
 * implementata per l'Amiga, e il ciclo principale del runner.
 *
 * Modello del tempo: il codice generato somma i cicli 68000 a
 * g_cycle_accumulator e chiama glue_check_vblank() quando superano
 * g_vblank_threshold (un quadro NTSC). Li' finisce il quadro: copper e
 * bitplane, presentazione SDL, ingressi, 50 Hz; poi si consegnano gli
 * interrupt abilitati con lo stack frame del 68000. L'RTE del gestore toglie
 * SR e PC e mette g_rte_pending: lo consumiamo noi, che siamo il chiamante.
 *
 * Uso: <gioco>.exe [immagine.bin]
 *   AMIGA_QUADRI=n        senza finestra: n quadri, poi salva quadro.bmp ed esce
 *   AMIGA_INGRESSI=...    eventi finti per i test: "f:300" fuoco al quadro 300,
 *                         "k44:500" tasto raw $44 al quadro 500, "m:300" clic
 *                         sinistro, "v12/-3:300" sposta il mouse, "b:300" secondo pulsante del joystick
 *   AMIGA_SCATTA=n[:da]   senza finestra: salva un quadro ogni n (dal quadro da)
 */
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "genesis_runtime.h"
#include "game_spec.h"
#include "amiga_hw.h"
#include "amiga_debug.h"
#include "amiga_paula.h"
#include "amiga_video_gl.h"
#include "amiga_ingressi.h"
#include "amiga_disco.h"
#include "lionheart_dischi.h"
#include "amiga_lingue.h"
#include "amiga_codice.h"     /* le versioni del gioco: CRC e lunghezza delle immagini */
#ifndef AMIGA_IMMAGINE_FILE
#define AMIGA_IMMAGINE_FILE "lionheart_mem.bin"   /* l'immagine accanto all'eseguibile (CMake) */
#endif
#include "amiga_esporta.h"
#include "amiga_console.h"
#include "amiga_menu.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
int g_amiga_inglese;                     /* la lingua dei menu (launcher) */
#include "amiga_stato.h"

/* raccolta dei "codice non ricompilato" del gioco (game/zool_spec.c) */
void lionheart_stampa_miss(void);

#if defined(RECOMP_LAUNCHER)
#include "recomp_launcher.h"
#include "launcher_profile.h"
#endif

M68KState g_cpu;
int (*g_recomp_indirizzo_bloccato)(uint32_t addr);   /* overlay: codice caricato a runtime */
uint64_t  g_native_insn_count;
uint32_t  g_cycle_accumulator;
uint32_t  g_amiga_clock_cpu = 7093790u, g_amiga_righe_quadro = 313u;
int       g_amiga_ntsc;
uint32_t  g_vblank_threshold = 454u * 313u;
uint64_t  g_os_quadri, g_quadri_cpu;           /* quadri; quelli finiti perche' la CPU ha speso i cicli */
uint64_t  g_tempo_attesa_us;                   /* tempo passato ad aspettare il quadro (debug) */
static int s_quadro_saltato;                   /* il gioco aspetta (WaitTOF, Delay) */
static void salva_bmp(const char *nome);
static uint8_t *s_copertura;                   /* --debug: i punti di chiamata raggiunti */
uint32_t  g_amiga_cpu_x = 1;
int       g_amiga_vblank_immagine;           /* dalle impostazioni, per game/zool_spec.c */
int       g_amiga_salta_intro;               /* idem */
static uint32_t s_soglia_quadro = 454u * 313u;          /* la vera fine del quadro */

/* cicli per quadro contro il 68000 a 7,16 MHz: abbastanza perche' anche le scene
 * piu' pesanti della gara stiano in un VBlank (a 60 immagini al secondo) */
#define CPU_A4000 48u

/* la CPU scelta: 0 A500, 1 A4000. Si puo' cambiare anche a gioco avviato:
 * la posizione nel quadro resta la stessa */
static void imposta_cpu(int a4000) {
    uint32_t x = a4000 ? CPU_A4000 : 1u;
    g_cycle_accumulator = g_cycle_accumulator / g_amiga_cpu_x * x;
    g_amiga_cpu_x = x;
    s_soglia_quadro = g_vblank_threshold = AMIGA_CICLI_QUADRO * x;
}



/* Il C generato chiama glue_check_vblank() quando i cicli superano
 * g_vblank_threshold, a ogni blocco.  Di norma e' la fine del quadro, ma un
 * interrupt appena alzato (fine blit, copper) deve arrivare subito: la gara
 * disegna con una coda di blit in cui ogni fine-blit lancia il successivo.
 * Basta abbassare la soglia: glue_check_vblank() la rimette a posto. */
void amiga_interrupt_presto(void) {
    uint32_t t = g_cycle_accumulator + 40u * g_amiga_cpu_x;
    if (t < g_vblank_threshold) g_vblank_threshold = t;
}

/* WaitTOF e simili: il tempo salta alla fine del quadro in corso */
void amiga_glue_salta_al_quadro(void) {
    s_quadro_saltato = 1;
    g_cycle_accumulator = s_soglia_quadro;
    glue_check_vblank();
}
uint32_t  g_audio_cycle_counter;
static int s_rte_pending;
int *g_rte_pending_ptr = &s_rte_pending;

static uint64_t s_quadri;
static long s_quadri_max;
static long s_scatta, s_scatta_da;
static int s_senza_finestra;
#ifdef _WIN32
/* portatili con due GPU: i driver usano quella dedicata (serve anche per G-Sync/FreeSync) */
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
#endif
static int righe_finestra(void);
static char s_ingressi_test[8192];
static SDL_Window *s_win;
static SDL_Renderer *s_ren;
static SDL_Texture *s_tex;
static uint64_t s_prossimo_quadro;   /* contatore ad alta risoluzione */
double g_amiga_fps;                  /* quadri al secondo misurati (debug) */
static int s_scala = 3;
static SDL_AudioDeviceID s_audio;
static FILE *s_wav;                  /* AMIGA_WAV=file: registra l'audio (test) */
static uint32_t s_wav_byte;

static void scarica_audio(void) {
    int16_t *c;
    int n = amiga_hw_audio(&c);
    if (s_wav && n) { fwrite(c, 4, (size_t)n, s_wav); s_wav_byte += (uint32_t)n * 4; }
    if (s_audio && n && SDL_GetQueuedAudioSize(s_audio) < 48000u * 4u / 5u)   /* al massimo ~200 ms in coda */
        SDL_QueueAudio(s_audio, c, (Uint32)n * 4);
}

static void chiudi_wav(void) {
    if (!s_wav) return;
    uint32_t h[11] = { 0x46464952, 36 + s_wav_byte, 0x45564157, 0x20746D66, 16, 0x00020001,
                       48000, 48000 * 4, 0x00100004, 0x61746164, s_wav_byte };
    fseek(s_wav, 0, SEEK_SET);
    fwrite(h, 4, 11, s_wav);
    fclose(s_wav);
    s_wav = NULL;
}
static int s_sensibilita = 100;      /* movimento del mouse, in percento */

/* impostazioni.ini accanto all'eseguibile: cio' che si sceglie nel launcher
 * (o a mano, senza launcher) e vale anche alla partenza successiva */
typedef struct {
    int scala, schermo_intero, filtro, volume, audio;
    int sensibilita_mouse, cattura_mouse, salta_launcher;
    int crt;                         /* modello di schermo: SCHERMO_* (amiga_video_gl.h) */
    int cpu;                         /* sempre 1, la CPU veloce (AMIGA_CPU=0 solo per le prove) */
    int vblank;                      /* VBlank per immagine in gara: 1, 2, 3, 4 o 8 (originale); 0 = secondo la CPU */
    int salta_intro;                 /* comincia dal menu, come partendo dal disco 2 */
    int debug;                       /* come --debug: registro, novita', F11 */
    int intera;                      /* scala intera (pixel perfetti), 1 di partenza */
    int aspetto;                     /* forma del pixel: ASPETTO_* (amiga_video_gl.h), PAL di partenza */
    amiga_associazioni_t ass;        /* tasti e joypad (tasto0..., pad0...) */
    int sorgente;                    /* pagina Controller: 1 tastiera, 2 joypad */
    int zona_morta;                  /* delle levette, in percento */
    int campo;                       /* campo visivo del 3D ridisegnato: CAMPO_* (amiga_video_gl.h) */
    int lingua;                      /* LINGUA_ITALIANO / LINGUA_INGLESE */
    int zoom;                        /* 100, 125, 150: quanto livello si vede (g_amiga_zoom) */
    int formato;                     /* 0 = 4:3, 1 = schermo largo (16:9), 2 = adattivo (16:9 se il monitor e' largo) */
    int vsync;                       /* VSYNC_ACCESO, VSYNC_SPENTO, VSYNC_ADATTIVO (come il launcher) */
    char disco[512];                 /* il floppy scelto (uno dei quattro IPF), "" = nessuno */
} impostazioni_t;

static impostazioni_t s_imp;
static int s_gl;                     /* presentazione OpenGL attiva */
static void copia_sdl(void);
static void adatta_finestra(void);
static int formato_effettivo(void);
static int finestra_larga(void);

#define VERSIONE_TASTI 6                /* 6: le azioni di Zool con Opzioni (amiga_ingressi.h) */

static void leggi_impostazioni(impostazioni_t *s) {
    /* scala 3, in finestra, niente filtro lineare, volume 80, audio, mouse
     * 100%, mouse catturato, launcher, schermo nitido (pixel perfetti) */
    *s = (impostazioni_t){ 3, 0, 0, 80, 1, 100, 1, 0, SCHERMO_NITIDO };
    amiga_ingressi_default(&s->ass);
    s->sorgente = 1;
    s->zona_morta = 18;
    s->cpu = 1;
    s->intera = 1;
    s->aspetto = ASPETTO_PAL;
    s->vsync = 1;
    s->lingua = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_ITALIAN ? LINGUA_ITALIANO : LINGUA_INGLESE;
    char perc[1100];
    amiga_percorso(perc, sizeof perc, "config", "impostazioni.ini");
    FILE *f = fopen(perc, "r");
    if (!f) f = fopen("impostazioni.ini", "r");      /* dove stava prima */
    if (!f) return;
    char riga[600]; int v, n;
    amiga_associazioni_t ass = s->ass;
    int versione_tasti = 0;             /* senza: le azioni di prima, che ora sono altre */
    while (fgets(riga, sizeof riga, f)) {
        char *uguale = strchr(riga, '=');
        if (!uguale) continue;
        *uguale = 0;
        const char *k = riga, *val = uguale + 1;
        if (!strcmp(k, "disco")) {                  /* un percorso: fino a fine riga */
            snprintf(s->disco, sizeof s->disco, "%s", val);
            s->disco[strcspn(s->disco, "\r\n")] = 0;
            continue;
        }
        v = atoi(val);
        if (!strcmp(k, "versione_tasti")) { versione_tasti = v; continue; }
        if (sscanf(k, "tasto%d", &n) == 1 && n >= 0 && n < AZ_NUMERO) { ass.tasto[n] = v; continue; }
        if (sscanf(k, "pad%d", &n) == 1 && n >= 0 && n < AZ_NUMERO) { ass.pad[n] = v; continue; }
        if (!strcmp(k, "scala")) s->scala = v;
        else if (!strcmp(k, "schermo_intero")) s->schermo_intero = v;
        else if (!strcmp(k, "filtro")) s->filtro = v;
        else if (!strcmp(k, "volume")) s->volume = v;
        else if (!strcmp(k, "audio")) s->audio = v;
        else if (!strcmp(k, "sensibilita_mouse")) s->sensibilita_mouse = v;
        else if (!strcmp(k, "cattura_mouse")) s->cattura_mouse = v;
        else if (!strcmp(k, "salta_launcher")) s->salta_launcher = v;
        else if (!strcmp(k, "schermo")) s->crt = v >= 0 && v < AMIGA_SCHERMI ? v : 0;
        else if (!strcmp(k, "crt")) {               /* versioni fino alla 1.2: 3 era CRT Aperture, 4 Scanline */
            static const int vecchi[] = { SCHERMO_NITIDO, SCHERMO_1084S, SCHERMO_EASYMODE,
                                          SCHERMO_EASYMODE, SCHERMO_SCANLINE };
            s->crt = v >= 0 && v < 5 ? vecchi[v] : SCHERMO_NITIDO;
        }
        else if (!strcmp(k, "aspetto")) s->aspetto = v >= 0 && v < AMIGA_ASPETTI ? v : ASPETTO_PAL;
        else if (!strcmp(k, "aspetto_pal")) s->aspetto = v ? ASPETTO_PAL : ASPETTO_QUADRATI;   /* fino alla 1.4 */
        else if (!strcmp(k, "vblank_per_immagine")) s->vblank = v;
        else if (!strcmp(k, "salta_intro")) s->salta_intro = v ? 1 : 0;
        else if (!strcmp(k, "debug")) s->debug = v ? 1 : 0;
        else if (!strcmp(k, "scala_intera")) s->intera = v ? 1 : 0;
        else if (!strcmp(k, "sorgente")) s->sorgente = v == 2 ? 2 : 1;
        else if (!strcmp(k, "zona_morta")) s->zona_morta = v >= 0 && v <= 100 ? v : 18;
        else if (!strcmp(k, "campo")) s->campo = v >= 0 && v < AMIGA_CAMPI ? v : CAMPO_4_3;
        else if (!strcmp(k, "zoom")) s->zoom = v == 125 || v == 150 ? v : 100;
        else if (!strcmp(k, "formato_16_9")) s->formato = v >= 0 && v <= 2 ? v : 0;
        else if (!strcmp(k, "vsync")) s->vsync = v >= 1 && v <= 3 ? v : 1;
        else if (!strcmp(k, "lingua")) s->lingua = v == LINGUA_INGLESE ? LINGUA_INGLESE : LINGUA_ITALIANO;
    }
    fclose(f);
    if (versione_tasti == VERSIONE_TASTI) s->ass = ass;
    if (s->scala < 1) s->scala = 1;
    if (s->sensibilita_mouse < 25 || s->sensibilita_mouse > 400) s->sensibilita_mouse = 100;
}

/* PAL e NTSC vogliono dire "la forma del video della versione avviata" (amiga_imposta_ntsc): nel file resta PAL */
static void scrivi_impostazioni(const impostazioni_t *s) {
    char perc[1100];
    amiga_percorso(perc, sizeof perc, "config", "impostazioni.ini");
    FILE *f = fopen(perc, "w");
    if (!f) return;
    fprintf(f, "scala=%d\nschermo_intero=%d\nfiltro=%d\nvolume=%d\naudio=%d\n"
               "sensibilita_mouse=%d\ncattura_mouse=%d\nsalta_launcher=%d\nschermo=%d\nvblank_per_immagine=%d\n",
            s->scala, s->schermo_intero, s->filtro, s->volume, s->audio,
            s->sensibilita_mouse, s->cattura_mouse, s->salta_launcher, s->crt, s->vblank);
    fprintf(f, "scala_intera=%d\naspetto=%d\nsalta_intro=%d\ndebug=%d\n", s->intera,
            s->aspetto == ASPETTO_NTSC ? ASPETTO_PAL : s->aspetto, s->salta_intro, s->debug);
    fprintf(f, "sorgente=%d\nlingua=%d\ndisco=%s\n", s->sorgente, s->lingua, s->disco);
    fprintf(f, "versione_tasti=%d\nzona_morta=%d\ncampo=%d\nformato_16_9=%d\nzoom=%d\nvsync=%d\n", VERSIONE_TASTI, s->zona_morta,
            s->campo, s->formato, s->zoom, s->vsync);
    for (int i = 0; i < AZ_NUMERO; i++)
        fprintf(f, "tasto%d=%d\npad%d=%d\n", i, s->ass.tasto[i], i, s->ass.pad[i]);
    fclose(f);
}

/* ------------------------------------------------------------ memoria */

uint8_t m68k_read8(uint32_t a) {
    a &= 0xFFFFFFu;
    return a < g_amiga_mem_size ? g_amiga_mem[a] : amiga_hw_read8(a);
}
uint16_t m68k_read16(uint32_t a) {
    a &= 0xFFFFFFu;
    if (a + 1 < g_amiga_mem_size) return (uint16_t)(g_amiga_mem[a] << 8 | g_amiga_mem[a + 1]);
    return amiga_hw_read16(a);
}
uint32_t m68k_read32(uint32_t a) {
    return (uint32_t)m68k_read16(a) << 16 | m68k_read16(a + 2);
}
void m68k_write8(uint32_t a, uint8_t v) {
    a &= 0xFFFFFFu;
    if (a < g_amiga_mem_size) {
        if (amiga_debug_osservato(a)) amiga_debug_scrittura(a, 1, g_amiga_mem[a], v);
        if (g_amiga_osserva_scrittura && g_amiga_osserva_scrittura(a, 0)) return;
        g_amiga_mem[a] = v;
        if (g_amiga_marchi) g_amiga_marchi[a] = g_amiga_marchio_ora;
    } else amiga_hw_write8(a, v);
}
void m68k_write16(uint32_t a, uint16_t v) {
    a &= 0xFFFFFFu;
    if (a + 1 < g_amiga_mem_size) {
        if (amiga_debug_osservato(a) || amiga_debug_osservato(a + 1))
            amiga_debug_scrittura(a, 2, (uint32_t)(g_amiga_mem[a] << 8 | g_amiga_mem[a + 1]), v);
        if (g_amiga_osserva_scrittura && g_amiga_osserva_scrittura(a, 0)) return;
        g_amiga_mem[a] = (uint8_t)(v >> 8); g_amiga_mem[a + 1] = (uint8_t)v;
        if (g_amiga_marchi) g_amiga_marchi[a] = g_amiga_marchi[a + 1] = g_amiga_marchio_ora;
    }
    else amiga_hw_write16(a, v);
}
void m68k_write32(uint32_t a, uint32_t v) {
    m68k_write16(a, (uint16_t)(v >> 16));
    m68k_write16(a + 2, (uint16_t)v);
}

/* ------------------------------------------------------------ pila e salti */

/* profilo campionato (AMIGA_PROFILO_DA=quadro): conta gli indirizzi di ritorno
 * delle chiamate, cioe' chi chiama cosa, e li stampa alla fine del test */
static uint32_t *s_profilo;
static uint64_t s_profilo_da = ~0ull;
/* dove si trova il codice generato a ogni fine quadro (diagnostica) */
static void *s_dove[4096];
static int s_n_dove;

/* traccia (AMIGA_TRACCIA=indirizzo di ritorno esadecimale): registri a ogni
 * chiamata che tornera' li', nel file traccia.txt */
static uint32_t s_traccia_rit = 0xFFFFFFFFu;
static FILE *s_traccia;
static int s_traccia_tutte;
static uint64_t s_traccia_da, s_traccia_a;

uint32_t g_amiga_ultimo_ritorno;

void recomp_push_return(uint32_t ret_addr) {
    g_amiga_ultimo_ritorno = ret_addr & 0xFFFFFFu;
    amiga_debug_chiamata(ret_addr & 0xFFFFFFu, g_cpu.A[7]);
    g_dstat.chiamate++;
    if (s_copertura && (ret_addr & 0xFFFFFFu) < 0x400000u) {
        uint32_t k = (ret_addr & 0xFFFFFFu) >> 1;
        s_copertura[k >> 3] |= (uint8_t)(1u << (k & 7));
    }
    /* AMIGA_TRACCIA=tutte:DA:A  ogni chiamata fra i quadri DA e A */
    if (s_traccia_tutte && s_traccia && s_quadri >= s_traccia_da && s_quadri <= s_traccia_a)
        fprintf(s_traccia, "q%llu rit=%06X A7=%06X\n", (unsigned long long)s_quadri,
                ret_addr & 0xFFFFFFu, g_cpu.A[7]);
    if ((ret_addr & 0xFFFFFFu) == s_traccia_rit && s_traccia)
        fprintf(s_traccia, "q%llu D0=%08X D4=%08X D5=%08X D6=%08X A0=%06X A3=%06X A7=%06X\n",
                (unsigned long long)s_quadri, g_cpu.D[0], g_cpu.D[4], g_cpu.D[5], g_cpu.D[6],
                g_cpu.A[0], g_cpu.A[3], g_cpu.A[7]);
    if (s_profilo && s_quadri >= s_profilo_da && (ret_addr & 0xFFFFFFu) < 0x200000u)
        s_profilo[(ret_addr & 0x1FFFFFu) >> 1]++;
    g_cpu.A[7] -= 4;
    m68k_write32(g_cpu.A[7], ret_addr & 0xFFFFFFu);
}

uint32_t recomp_resolve_ram_trampoline(uint32_t addr) { return addr & 0xFFFFFFu; }

/* Sull'Amiga tutto il codice sta in RAM ed e' stato tradotto: un salto a
 * codice non tradotto e' un errore di scoperta, non un caso da interpretare. */
int recomp_dispatch_ram_stub(uint32_t addr) { (void)addr; return 0; }

/* siti game_hook di game.toml: il C generato chiama questa prima dell'istruzione */
int genesis_game_instruction_hook(uint32_t pc) {
    return g_game_spec.instruction_hook ? g_game_spec.instruction_hook(pc) : 0;
}

void genesis_log_dispatch_miss(uint32_t addr) {
    char perc[1100];
    amiga_percorso(perc, sizeof perc, "logs", "dispatch_misses.toml");
    FILE *f = fopen(perc, "w");
    if (f) {
        fprintf(f, "# salto a codice non tradotto (quadro %llu)\n[functions]\nextra = [0x%06X]\n",
                (unsigned long long)s_quadri, addr & 0xFFFFFFu);
        fclose(f);
    }
    fprintf(stderr, "[DISPATCH MISS] $%06X al quadro %llu: vedi dispatch_misses.toml\n",
            addr & 0xFFFFFFu, (unsigned long long)s_quadri);
    exit(2);
}

/* ------------------------------------------------------------ eccezioni */

void (*g_amiga_esegui)(uint32_t pc);   /* se c'e', i gestori di eccezione li esegue lui (l'interprete) */

static void eccezione(uint32_t vettore, int livello) {
    m68k_write32(g_cpu.A[7] -= 4, g_cpu.PC);
    m68k_write16(g_cpu.A[7] -= 2, g_cpu.SR);
    g_cpu.SR |= SR_S;
    if (livello > 0) g_cpu.SR = (uint16_t)((g_cpu.SR & ~0x0700u) | ((unsigned)livello << 8));
    int *split = g_amiga_codice ? g_amiga_codice->split_sp_popped : NULL;
    int split_prima = split ? *split : 0, rte_prima = s_rte_pending;
    if (split) *split = 0;
    if (g_amiga_esegui) g_amiga_esegui(m68k_read32(vettore));   /* prove: tutto con l'interprete */
    else call_by_address(m68k_read32(vettore));
    s_rte_pending = 0;               /* l'RTE del gestore torna qui */
    if (split) {
        static int log = -1;
        if (log < 0) log = getenv("AMIGA_LOG_SPLIT") != NULL;
        if (log && (*split || split_prima || rte_prima))
            fprintf(stderr, "[split] q%llu gestore livello %d: resta %d (prima %d, rte %d)\n",
                    (unsigned long long)s_quadri, livello, *split, split_prima, rte_prima);
        *split = split_prima;
    }
}

void m68k_trap_vector(uint8_t vec) {
    eccezione((uint32_t)vec * 4u, 0);
    /* il gestore del trap e' finito con rte: il flusso C si e' srotolato e il PC
     * di ripresa e' in g_cpu.PC.  Riprendo da li' (Lionheart usa trap #0 come
     * chiamata per entrare in supervisore e poi continua). */
    uint32_t dove = g_cpu.PC & 0xFFFFFFu;
    g_rte_pending = 0;
    if (dove) call_by_address(dove);
}

uint64_t g_amiga_irq[8];             /* interrupt consegnati per livello (debug) */

static void consegna_interrupt(void) {
    /* come il 68000: finito un gestore (RTE), se c'e' ancora un livello
     * pendente sopra la maschera parte subito. Consegnarne uno solo per volta
     * faceva morire di fame la tastiera (livello 2): il VBlank (livello 3)
     * arrivava insieme a lei a ogni quadro, vinceva sempre e non azzera il
     * bit PORTS. Il limite evita cicli se un gestore non pulisce INTREQ. */
    for (int giri = 0; giri < 8; giri++) {
        int l = amiga_hw_livello_interrupt();
        if (l <= (int)((g_cpu.SR >> 8) & 7)) break;
        g_amiga_irq[l]++;
        if (!m68k_read32(0x60u + (uint32_t)l * 4u)) {
            static int volte;
            if (volte++ < 10) fprintf(stderr, "[irq] q%llu livello %d senza gestore (vettore $%02X = 0), PC $%06X\n",
                                      (unsigned long long)s_quadri, l, 0x60u + (unsigned)l * 4u, g_cpu.PC & 0xFFFFFFu);
        }
        eccezione(0x60u + (uint32_t)l * 4u, l);
    }
}

/* ------------------------------------------------------------ quadro */

static int codice_amiga(SDL_Keycode k) {
    static const char r1[] = "1234567890", rq[] = "qwertyuiop", ra[] = "asdfghjkl", rz[] = "zxcvbnm";
    const char *p;
    if (k < 128 && k > 0) {
        if ((p = strchr(r1, (int)k)) != NULL) return 0x01 + (int)(p - r1);
        if ((p = strchr(rq, (int)k)) != NULL) return 0x10 + (int)(p - rq);
        if ((p = strchr(ra, (int)k)) != NULL) return 0x20 + (int)(p - ra);
        if ((p = strchr(rz, (int)k)) != NULL) return 0x31 + (int)(p - rz);
    }
    switch (k) {
    case SDLK_COMMA: return 0x38; case SDLK_PERIOD: return 0x39; case SDLK_MINUS: return 0x0B;
    case SDLK_EQUALS: return 0x0C; case SDLK_UP: return 0x4C; case SDLK_DOWN: return 0x4D;
    case SDLK_RIGHT: return 0x4E; case SDLK_LEFT: return 0x4F; case SDLK_LCTRL: case SDLK_RCTRL: return 0x63;
    case SDLK_LALT: return 0x64; case SDLK_KP_7: return 0x3D; case SDLK_KP_0: return 0x0F;
    case SDLK_PLUS: case SDLK_KP_PLUS: return 0x0C; case SDLK_KP_MINUS: return 0x0B;
    case SDLK_SPACE: return 0x40; case SDLK_BACKSPACE: return 0x41; case SDLK_RETURN: return 0x44;
    case SDLK_ESCAPE: return 0x45; case SDLK_DELETE: return 0x46;
    case SDLK_F1: return 0x50; case SDLK_F2: return 0x51; case SDLK_F3: return 0x52;
    case SDLK_F4: return 0x53; case SDLK_F5: return 0x54; case SDLK_F6: return 0x55;
    case SDLK_F7: return 0x56; case SDLK_F8: return 0x57; case SDLK_F9: return 0x58; case SDLK_F10: return 0x59;
    }
    return -1;
}

static void ingressi_sdl(void) {
    static int mouse_sx, mouse_dx, resto_x, resto_y;
    /* un clic deve durare almeno qualche quadro: se pressione e rilascio
     * arrivano fra due letture, il gioco vedrebbe solo il tasto su */
    static int tieni_sx, tieni_dx;
    int mdx = 0, mdy = 0;
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) { amiga_esame("[uscita] richiesta di chiusura"); exit(0); }
        if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_F11 && (ev.key.keysym.mod & KMOD_SHIFT) && !ev.key.repeat) {
            { char p[1100]; amiga_percorso(p, sizeof p, "logs", "debug_quadro.bmp"); salva_bmp(p); }
            amiga_esame("[dump] Shift+F11: debug_quadro.bmp, debug_dump.txt, debug_memoria.bin");
        }
        if (amiga_debug_evento(&ev)) continue;              /* F11, finestra di debug */
        if (ev.type == SDL_KEYDOWN && !ev.key.repeat) amiga_debug_evento_gioco("tasto", SDL_GetKeyName(ev.key.keysym.sym));
        if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_CLOSE) exit(0);
        /* Esc, Pausa/Interr o Start/Guide del joypad: menu in gioco (F1-F10 e Ins sono del gioco) */
        if ((ev.type == SDL_KEYDOWN && (ev.key.keysym.sym == SDLK_PAUSE || ev.key.keysym.sym == SDLK_ESCAPE) &&
             !ev.key.repeat) ||
            (ev.type == SDL_CONTROLLERBUTTONDOWN && (ev.cbutton.button == SDL_CONTROLLER_BUTTON_START ||
                                                    ev.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE))) {
            amiga_menu_apri();
            continue;
        }
        /* F5 salva lo stato, F9 lo carica (lo slot si sceglie nel menu) */
        if ((ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) &&
            (ev.key.keysym.sym == SDLK_F5 || ev.key.keysym.sym == SDLK_F9)) {
            if (ev.type == SDL_KEYDOWN && !ev.key.repeat)
                amiga_stato_chiedi(ev.key.keysym.sym == SDLK_F5 ? AMIGA_STATO_SALVA : AMIGA_STATO_CARICA);
            continue;
        }
        /* tasti e joypad associati nel launcher (joystick, clic, Spazio...) */
        if (amiga_ingressi_evento(&ev)) continue;
        if (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) {
            /* gli altri tasti vanno alla tastiera Amiga */
            if (!ev.key.repeat) {
                int c = codice_amiga(ev.key.keysym.sym);
                if (c >= 0) amiga_hw_tasto((uint8_t)c, ev.type == SDL_KEYUP);
            }
        }
        if (ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEBUTTONUP) {
            /* mouse libero: il clic che lo riprende serve solo a catturarlo e non
             * arriva al gioco (ne' la pressione ne' il rilascio), altrimenti
             * sceglierebbe l'opzione sotto il puntatore */
            static uint8_t ingoiato[8];
            int giu_ = ev.type == SDL_MOUSEBUTTONDOWN, b = ev.button.button & 7;
            if (ev.button.button == SDL_BUTTON_MIDDLE) {   /* centrale: sgancia / riaggancia */
                if (giu_) SDL_SetRelativeMouseMode(SDL_GetRelativeMouseMode() ? SDL_FALSE : SDL_TRUE);
                continue;
            }
            if (giu_ && !SDL_GetRelativeMouseMode()) {
                SDL_SetRelativeMouseMode(SDL_TRUE);
                ingoiato[b] = 1;
                continue;
            }
            if (!giu_ && ingoiato[b]) { ingoiato[b] = 0; continue; }
            if (ev.button.button == SDL_BUTTON_LEFT) { mouse_sx = giu_; if (giu_) tieni_sx = 4; }
            if (ev.button.button == SDL_BUTTON_RIGHT) { mouse_dx = giu_; if (giu_) tieni_dx = 4; }
        }
        if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            SDL_SetRelativeMouseMode(SDL_FALSE);            /* Alt+Tab: il mouse torna a Windows */
            mouse_sx = mouse_dx = 0;                        /* niente tasti rimasti giu' */
        }
        /* mouse catturato: il movimento in pixel della finestra diventa movimento
         * in pixel Amiga (diviso per la scala), il resto si porta avanti */
        if (ev.type == SDL_MOUSEMOTION && SDL_GetRelativeMouseMode()) {
            int div = s_scala * 100;                  /* sensibilita' in percento */
            resto_x += ev.motion.xrel * s_sensibilita; resto_y += ev.motion.yrel * s_sensibilita;
            mdx += resto_x / div; resto_x %= div;
            mdy += resto_y / div; resto_y %= div;
        }
        if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_F12 && !ev.key.repeat) {
            if (ev.key.keysym.mod & KMOD_SHIFT) {          /* Shift+F12: il modello di schermo dopo */
                if (s_gl) {
                    s_imp.crt = (amiga_video_gl_modo_attuale() + 1) % AMIGA_SCHERMI;
                    amiga_video_gl_modo(s_imp.crt);
                    adatta_finestra();
                    scrivi_impostazioni(&s_imp);
                }
            } else SDL_SetRelativeMouseMode(SDL_FALSE);   /* F12 libera il mouse */
        }
    }
    amiga_stato_ingressi_t st;
    amiga_ingressi_quadro(&st, s_sensibilita);
    amiga_hw_joystick(st.su, st.giu, st.sx, st.dx, st.fuoco);
    amiga_hw_pulsante2(st.fuoco2);
    amiga_hw_pot(st.pot_x, st.pot_y);
    amiga_hw_mouse(mdx + st.mdx, mdy + st.mdy, mouse_sx || tieni_sx > 0 || st.mouse_sx,
                   mouse_dx || tieni_dx > 0 || st.mouse_dx);
    if (tieni_sx > 0) tieni_sx--;
    if (tieni_dx > 0) tieni_dx--;
}

static void ingressi_test(void) {
    const char *p = s_ingressi_test;
    int fuoco = 0, sinistro = 0, mdx = 0, mdy = 0, direzioni = 0, tasti_veri = 0, pulsante2 = 0;
    long q = (long)s_quadri;
    while (*p) {
        char tipo = *p++;
        int codice = 0, dx = 0, dy = 0;
        if (tipo == 'k') codice = (int)strtol(p, (char **)&p, 16);
        if (tipo == 'j') {                     /* j<direzioni>:quadro  joystick digitale, da li' in poi: 1 su, 2 giu', 4 sx, 8 dx */
            int d = (int)strtol(p, (char **)&p, 10);
            long da = *p == ':' ? strtol(p + 1, (char **)&p, 10) : 0;
            if (q >= da) direzioni = d;
            if (*p == ',') p++;
            continue;
        }
        if (tipo == 'S') {                     /* S<scancode>:quadro/durata  un tasto del PC, col percorso vero */
            int c = (int)strtol(p, (char **)&p, 10);
            long da = *p == ':' ? strtol(p + 1, (char **)&p, 10) : 0;
            long per = *p == '/' ? strtol(p + 1, (char **)&p, 10) : 3;
            if (q == da || q == da + per) {
                SDL_Event ev;
                memset(&ev, 0, sizeof ev);
                ev.type = q == da ? SDL_KEYDOWN : SDL_KEYUP;
                ev.key.keysym.scancode = (SDL_Scancode)c;
                ev.key.keysym.sym = c == SDL_SCANCODE_SPACE ? SDLK_SPACE : c >= SDL_SCANCODE_A && c <= SDL_SCANCODE_Z ? 'a' + c - SDL_SCANCODE_A : 0;
                if (!amiga_ingressi_evento(&ev)) {
                    int amiga = codice_amiga(ev.key.keysym.sym);
                    if (amiga >= 0) amiga_hw_tasto((uint8_t)amiga, ev.type == SDL_KEYUP);
                }
            }
            tasti_veri = 1;
            if (*p == ',') p++;
            continue;
        }
        if (tipo == 'W' || tipo == 'R') {      /* W:quadro / R:quadro  salva / carica lo stato (slot del menu) */
            long da = *p == ':' ? strtol(p + 1, (char **)&p, 10) : 0;
            if (q == da) amiga_stato_chiedi(tipo == 'W' ? AMIGA_STATO_SALVA : AMIGA_STATO_CARICA);
            if (*p == ',') p++;
            continue;
        }
        if (tipo == 'p') {                     /* p<x>/<y>:quadro  il joystick analogico */
            int x = (int)strtol(p, (char **)&p, 10), y = 128;
            if (*p == '/') y = (int)strtol(p + 1, (char **)&p, 10);
            long da = *p == ':' ? strtol(p + 1, (char **)&p, 10) : 0;
            if (q >= da) amiga_hw_pot(x, y);
            if (*p == ',') p++;
            continue;
        }
        if (tipo == 'v') {                     /* v<dx>/<dy>:quadro  muove il mouse */
            dx = (int)strtol(p, (char **)&p, 10);
            if (*p == '/') dy = (int)strtol(p + 1, (char **)&p, 10);
        }
        long quando = 0;
        if (*p == ':') quando = strtol(p + 1, (char **)&p, 10);
        if (tipo == 'v' && q == quando) { mdx += dx; mdy += dy; }
        if (tipo == 'f' && q >= quando && q < quando + 5) fuoco = 1;
        if (tipo == 'm' && q >= quando && q < quando + 5) sinistro = 1;   /* clic sinistro */
        if (tipo == 'b' && q >= quando && q < quando + 5) pulsante2 = 1;  /* secondo pulsante del joystick */
        if (tipo == 'M' && q >= quando) sinistro = 1;                     /* tenuto da li' in poi */
        if (tipo == 'k' && q == quando) amiga_hw_tasto((uint8_t)codice, 0);
        if (tipo == 'k' && q == quando + 3) amiga_hw_tasto((uint8_t)codice, 1);
        while (*p == ',') p++;
    }
    if (tasti_veri) {
        amiga_stato_ingressi_t st;
        amiga_ingressi_quadro(&st, 100);
        direzioni |= st.su | st.giu << 1 | st.sx << 2 | st.dx << 3;
        fuoco |= st.fuoco;
        pulsante2 |= st.fuoco2;
    }
    amiga_hw_joystick(direzioni & 1, direzioni >> 1 & 1, direzioni >> 2 & 1, direzioni >> 3 & 1 || (fuoco && g_amiga_pad_analogico), fuoco);
    amiga_hw_pulsante2(pulsante2);
    amiga_hw_mouse(mdx, mdy, sinistro, 0);
}

static void ciclo_menu(void);

static void salva_bmp(const char *nome) {
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom((void *)amiga_hw_framebuffer(), AMIGA_LARGHEZZA,
                                                        AMIGA_ALTEZZA, 32, AMIGA_LARGHEZZA * 4,
                                                        SDL_PIXELFORMAT_ARGB8888);
    SDL_SaveBMP(s, nome);
    SDL_FreeSurface(s);
    if (amiga_hw_framebuffer_alto()) {           /* hires/interlacciato: anche a risoluzione doppia */
        char alto[300];
        snprintf(alto, sizeof alto, "%.*s_alto.bmp", (int)(strlen(nome) > 4 ? strlen(nome) - 4 : strlen(nome)), nome);
        s = SDL_CreateRGBSurfaceWithFormatFrom((void *)amiga_hw_framebuffer_alto(), AMIGA_LARGHEZZA * 2, AMIGA_ALTEZZA * 2, 32,
                                               AMIGA_LARGHEZZA * 8, SDL_PIXELFORMAT_ARGB8888);
        SDL_SaveBMP(s, alto);
        SDL_FreeSurface(s);
    }
}

/* ------------------------------------------------------------ vsync */

#define VSYNC_ACCESO   1
#define VSYNC_SPENTO   2
#define VSYNC_ADATTIVO 3
static int s_monitor_50;             /* passo del vsync: il monitor va a un multiplo di 50 Hz (+-1 Hz per
                                      * multiplo): 1 = 50 Hz, 2 = 100 Hz... (OpenGL); 0 = altro */

static int vsync_attivo(void) { return (s_gl || s_ren) && s_imp.vsync != VSYNC_SPENTO; }

/* la frequenza del monitor dove sta la finestra (cambia se la si sposta) */
static void misura_monitor(void) {
    SDL_DisplayMode m;
    int d = s_win ? SDL_GetWindowDisplayIndex(s_win) : -1;
    int k = 0;
    if (d >= 0 && SDL_GetCurrentDisplayMode(d, &m) == 0 && m.refresh_rate > 0) {
        int hz = g_amiga_ntsc ? 60 : 50;                  /* i quadri al secondo del gioco */
        k = (m.refresh_rate + hz / 2) / hz;
        if (k < 1 || abs(m.refresh_rate - hz * k) > k || (k > 1 && !s_gl)) k = 0;
    }
    if (k != s_monitor_50) {
        s_monitor_50 = k;
        if (s_gl && s_imp.vsync != VSYNC_SPENTO)
            SDL_GL_SetSwapInterval(k > 1 ? k : s_imp.vsync == VSYNC_ADATTIVO ? -1 : 1);
    }
}

static void applica_vsync(void) {
    s_monitor_50 = -1;                           /* misura_monitor rimette l'intervallo */
    if (s_gl) {
        int v = s_imp.vsync == VSYNC_SPENTO ? 0 : s_imp.vsync == VSYNC_ADATTIVO ? -1 : 1;
        if (SDL_GL_SetSwapInterval(v) != 0 && v < 0) SDL_GL_SetSwapInterval(1);   /* adattivo non c'e' */
    } else if (s_ren) {
        SDL_RenderSetVSync(s_ren, s_imp.vsync != VSYNC_SPENTO);
    }
    misura_monitor();
}

static void fine_quadro(void) {
    s_quadri++;
    g_os_quadri = s_quadri;
    if (!s_quadro_saltato) g_quadri_cpu++;
    s_quadro_saltato = 0;
    if (g_game_spec.on_frame_post) g_game_spec.on_frame_post(s_quadri);
    if (getenv("AMIGA_LOG_RIGHE") && (uint64_t)atoll(getenv("AMIGA_LOG_RIGHE")) == s_quadri)   /* prove: righe mostrate */
        fprintf(stderr, "[righe] q%llu visibili %d x %d, finestra %d righe, pixel %.4f\n", (unsigned long long)s_quadri,
                amiga_hw_larghezza_visibile(), amiga_hw_altezza_visibile(), righe_finestra(), amiga_video_gl_par(s_imp.aspetto));
    /* formato adattivo: la finestra puo' passare su un altro monitor (ogni mezzo secondo) */
    if (s_imp.formato == 2 && s_quadri % 25 == 0) g_amiga_formato_largo = formato_effettivo();
    {   /* il gioco ha cambiato la larghezza (formato 4:3 / 16:9): la finestra la segue */
        static int largo_prima;
        int l = g_amiga_largo + (finestra_larga() ? 1 : 0);
        if (l != largo_prima) { largo_prima = l; adatta_finestra(); }
    }
    {   /* AMIGA_DUMP=da:a: la memoria di ogni quadro in dump/q<n>.bin (confronti fra due esecuzioni) */
        static long da = -2, fino, passo = 1;   /* AMIGA_DUMP=da:a[:passo] */
        if (da == -2) {
            const char *e = getenv("AMIGA_DUMP"); char *f = NULL;
            da = e ? strtol(e, &f, 10) : -1;
            fino = f && *f == ':' ? strtol(f + 1, &f, 10) : da;
            if (f && *f == ':') passo = strtol(f + 1, NULL, 10);
            if (passo < 1) passo = 1;
        }
        if (da >= 0 && (long)s_quadri >= da && (long)s_quadri <= fino && ((long)s_quadri - da) % passo == 0) {
            char nome[64]; snprintf(nome, sizeof nome, "dump/q%06ld.bin", (long)s_quadri);
            FILE *m = fopen(nome, "wb"); if (m) { fwrite(g_amiga_mem, 1, g_amiga_mem_size, m); fclose(m); }
        }
    }
    amiga_debug_quadro(s_quadri);
    if (g_amiga_prima_del_disegno) g_amiga_prima_del_disegno();
    amiga_hw_fine_quadro();
    if (g_amiga_dopo_il_disegno) g_amiga_dopo_il_disegno();
    scarica_audio();
    if (s_senza_finestra) ingressi_test();
    /* AMIGA_LOG_QUADRI: ogni secondo quanti quadri veri ha disegnato il gioco */
    if (s_quadri % 60 == 0 && getenv("AMIGA_LOG_QUADRI")) {
        static uint64_t prima;
        /* AMIGA_LOG_MEM=indirizzo,indirizzo...: variabili del gioco accanto */
        const char *mem = getenv("AMIGA_LOG_MEM");
        fprintf(stderr, "[gioco] quadro %llu: %llu immagini al secondo, mem", (unsigned long long)s_quadri,
                (unsigned long long)(g_amiga_cambi_schermo - prima));
        while (mem && *mem) {
            char *fine;
            fprintf(stderr, " %08X", (uint32_t)m68k_read32(strtoul(mem, &fine, 16)));
            mem = *fine ? fine + 1 : fine;
        }
        fprintf(stderr, "\n");
        prima = g_amiga_cambi_schermo;
    }
    /* AMIGA_SCATTA=n: un quadro ogni n, per seguire il gioco nelle prove */
    if (s_scatta && s_quadri >= (uint64_t)s_scatta_da && s_quadri % (uint64_t)s_scatta == 0) {
        char nome[64];
        snprintf(nome, sizeof nome, "scatto_%06llu.bmp", (unsigned long long)s_quadri);
        salva_bmp(nome);
    }
    if (s_senza_finestra) {
        if ((long)s_quadri >= s_quadri_max) {
        if (getenv("AMIGA_QUADRI")) lionheart_stampa_miss();   /* raccolta dei miss */
            chiudi_wav();
            salva_bmp("quadro.bmp");
            FILE *m = fopen("memoria_fine.bin", "wb");     /* stato per confronti */
            if (m) { fwrite(g_amiga_mem, 1, g_amiga_mem_size, m); fclose(m); }
            printf("quadri %llu, salvati quadro.bmp e memoria_fine.bin\n", (unsigned long long)s_quadri);
            printf("interrupt consegnati: liv2 %llu  liv3 %llu  liv4 %llu\n", (unsigned long long)g_amiga_irq[2], (unsigned long long)g_amiga_irq[3], (unsigned long long)g_amiga_irq[4]);
            printf("INTENA %04X  INTREQ %04X  SR %04X\n", m68k_read16(0xDFF01C), m68k_read16(0xDFF01E), g_cpu.SR);
            printf("fermo a PC $%06X A7=$%06X D0=$%08X\n", g_cpu.PC & 0xFFFFFFu, g_cpu.A[7] & 0xFFFFFFu, g_cpu.D[0]);
            printf("istruzioni %llu, letture VHPOSR %llu\n", (unsigned long long)g_native_insn_count,
                   (unsigned long long)g_amiga_letture_vhpos);
            if (s_profilo) {
                FILE *fd = fopen("dove.txt", "w");
                if (fd) {
                    for (int i = 0; i < s_n_dove; i++) fprintf(fd, "%lld\n", (long long)((char *)s_dove[i] - (char *)(void *)recomp_push_return));
                    fclose(fd);
                }
                for (int k = 0; k < 15; k++) {
                    uint32_t mi = 0, mv = 0;
                    for (uint32_t i = 0; i < 0x100000u; i++) if (s_profilo[i] > mv) { mv = s_profilo[i]; mi = i; }
                    if (!mv) break;
                    printf("  ritorno $%06X  %u chiamate\n", mi << 1, mv);
                    s_profilo[mi] = 0;
                }
            }
            exit(0);
        }
        return;
    }
    if (s_gl && g_amiga_prepara_scena) g_amiga_prepara_scena();   /* il 3D a risoluzione piena */
    amiga_menu_disegna_avviso((uint32_t *)amiga_hw_framebuffer(), AMIGA_LARGHEZZA, amiga_hw_altezza_visibile());
    if (s_gl && amiga_hw_framebuffer_alto()) amiga_video_gl_presenta_alto(amiga_hw_framebuffer_alto());
    else if (s_gl) amiga_video_gl_presenta(amiga_hw_framebuffer());
    else {
    SDL_UpdateTexture(s_tex, NULL, amiga_hw_framebuffer(), AMIGA_LARGHEZZA * 4);
    SDL_RenderClear(s_ren);
    copia_sdl();
    SDL_RenderPresent(s_ren);
    }
    /* AMIGA_FOTO_GL=quadro: la finestra fotografata in foto_gl.bmp (e il quadro Amiga in
     * foto_gl_amiga.bmp), poi si esce: le prove della presentazione, con AMIGA_FINESTRA_NASCOSTA */
    if (s_gl && getenv("AMIGA_FOTO_GL") && (long)s_quadri == atol(getenv("AMIGA_FOTO_GL"))) {
        amiga_video_gl_foto("foto_gl.bmp");
        salva_bmp("foto_gl_amiga.bmp");
        fprintf(stderr, "[video] foto_gl.bmp al quadro %llu\n", (unsigned long long)s_quadri);
        exit(0);
    }
    ingressi_sdl();
    if (s_ingressi_test[0]) ingressi_test();       /* dopo: ingressi_sdl azzera il mouse */
    /* AMIGA_FOTO_MENU=quadro: apre il menu, lo fotografa in foto_menu.bmp ed esce */
    if (s_gl && getenv("AMIGA_FOTO_MENU") && (long)s_quadri == atol(getenv("AMIGA_FOTO_MENU"))) amiga_menu_apri();
    if (amiga_menu_aperto()) ciclo_menu();
    /* 50 Hz PAL veri (un quadro = AMIGA_CICLI_QUADRO cicli), con un passo fisso che non si azzera.
     * Col vsync (vsync_attivo) lo scambio dell'immagine aspetta il monitor: niente tearing.  Se il
     * monitor va a 50 Hz (s_monitor_50) il ritmo lo da' il vsync da solo e qui non si aspetta: vsync
     * e pausa insieme facevano durare molti quadri il doppio (F1GP, 60 Hz su 60 Hz).  A 60, 120,
     * 144 Hz o col refresh variabile la pausa resta: il vsync aspetta meno di un quadro. */
    if (s_quadri % 50 == 0) misura_monitor();      /* la finestra puo' passare a un altro monitor */
    if (s_monitor_50 && vsync_attivo()) { s_prossimo_quadro = 0; return; }
    uint64_t freq = SDL_GetPerformanceFrequency();
    uint64_t periodo = freq * AMIGA_CICLI_QUADRO / AMIGA_CLOCK_CPU;
    uint64_t ora = SDL_GetPerformanceCounter();
    if (!s_prossimo_quadro || ora > s_prossimo_quadro + 5 * periodo) s_prossimo_quadro = ora;  /* ripartenza */
    s_prossimo_quadro += periodo;
    if (s_prossimo_quadro > ora) {
        uint64_t ms = (s_prossimo_quadro - ora) * 1000 / freq;
        if (ms > 1) SDL_Delay((Uint32)(ms - 1));
        while (SDL_GetPerformanceCounter() < s_prossimo_quadro) { }   /* l'ultimo millisecondo */
        g_tempo_attesa_us += (SDL_GetPerformanceCounter() - ora) * 1000000u / freq;   /* il carico, per il debug */
    }
    static uint64_t t0; static int n;
    if (!t0) t0 = ora;
    if (++n == 60) {
        g_amiga_fps = 60.0 * (double)freq / (double)(ora - t0); t0 = ora; n = 0;
        if (getenv("AMIGA_LOG_FPS")) fprintf(stderr, "[fps] quadro %llu: %.1f\n", (unsigned long long)s_quadri, g_amiga_fps);
    }
}

/* righe della finestra: 256 in PAL; in NTSC quelle fino alla fine del quadro (dalla riga $2C: 218) */
static int righe_finestra(void) { return g_amiga_ntsc ? (int)AMIGA_RIGHE_QUADRO - 0x2C : AMIGA_ALTEZZA_GIOCO; }

/* 16:9 disegnato dal gioco (g_amiga_destra, Lionheart): la finestra e' 16:9, le schermate 4:3 stanno al centro */
static int finestra_larga(void) { return g_amiga_formato_possibile && g_amiga_formato_largo && !g_amiga_riga_larga; }

/* larghezza della finestra per la forma del pixel (ASPETTO_*); alta
 * righe_finestra() * scala; col 3D ridisegnato anche per il campo visivo */
static int larghezza_finestra(int aspetto, int scala) {
    if (finestra_larga()) return (int)(righe_finestra() * scala * 16.0 / 9.0 + 0.5);
    double largo = s_imp.crt == SCHERMO_3D ? amiga_video_gl_campo(s_imp.campo) / (4.0 / 3.0) : 1.0;
    return (int)((AMIGA_LARGHEZZA_GIOCO + 2 * g_amiga_largo) * amiga_video_gl_par(aspetto) * scala * largo + 0.5);
}

/* cambiato il modello: in finestra, la finestra prende le sue proporzioni */
static void adatta_finestra(void) {
    if (!s_win || (SDL_GetWindowFlags(s_win) & SDL_WINDOW_FULLSCREEN)) return;
    SDL_SetWindowSize(s_win, larghezza_finestra(s_imp.aspetto, s_scala), righe_finestra() * s_scala);
}

/* renderer SDL (senza OpenGL): le righe usate, scala intera */
static void copia_sdl(void) {
    int righe = amiga_hw_altezza_visibile();
    SDL_Rect r = { 0, 0, amiga_hw_larghezza_visibile(), righe };
    SDL_RenderSetLogicalSize(s_ren, (int)((finestra_larga() ? r.w : AMIGA_LARGHEZZA_GIOCO + 2 * g_amiga_largo) * amiga_video_gl_par(s_imp.aspetto) + 0.5), righe);
    SDL_RenderCopy(s_ren, s_tex, &r, NULL);
}

/* ------------------------------------------------------------ menu in gioco */

static void v_schermo(char *b, size_t n) {
    snprintf(b, n, TT("Schermo: %s  < >", "Screen: %s  < >"), amiga_video_gl_nome(s_imp.crt));
}
static void a_schermo(int verso) {
    s_imp.crt = (s_imp.crt + (verso < 0 ? AMIGA_SCHERMI - 1 : 1)) % AMIGA_SCHERMI;
    amiga_video_gl_modo(s_imp.crt);
    adatta_finestra();
    scrivi_impostazioni(&s_imp);
}
static int ok_schermo(void) { return s_gl; }
static void v_campo(char *b, size_t n) { snprintf(b, n, TT("Campo visivo: %s  < >", "Field of view: %s  < >"), amiga_video_gl_nome_campo(s_imp.campo)); }
static void a_campo(int verso) {
    s_imp.campo = (s_imp.campo + (verso < 0 ? AMIGA_CAMPI - 1 : 1)) % AMIGA_CAMPI;
    g_amiga_campo = amiga_video_gl_campo(s_imp.campo);
    adatta_finestra();
    scrivi_impostazioni(&s_imp);
}
static int ok_campo(void) { return s_gl && s_imp.crt == SCHERMO_3D; }
/* formato 4:3 / 16:9: lo applica il gioco (g_amiga_formato_largo), anche mentre si gioca; la
 * finestra si adatta quando cambia g_amiga_largo (fine_quadro) */
int g_amiga_formato_largo, g_amiga_formato_possibile;
/* adattivo: 16:9 se lo schermo su cui sta la finestra e' piu' largo di 3:2 (un monitor 16:9, 16:10,
 * 21:9), altrimenti 4:3.  Si guarda il monitor e non la finestra, che la sua forma la prende dal formato */
static int monitor_largo(void) {
    SDL_DisplayMode dm;
    int d = s_win ? SDL_GetWindowDisplayIndex(s_win) : 0;
    if (d < 0) d = 0;
    if (SDL_GetDesktopDisplayMode(d, &dm) != 0 || dm.h <= 0) return 1;
    return dm.w * 2 >= dm.h * 3;
}
static int formato_effettivo(void) { return s_imp.formato == 2 ? monitor_largo() : s_imp.formato; }
static void v_formato(char *b, size_t n) {
    if (s_imp.formato == 2)
        snprintf(b, n, TT("Formato: adattivo (%s)  < >", "Format: adaptive (%s)  < >"), monitor_largo() ? "16:9" : "4:3");
    else snprintf(b, n, TT("Formato: %s  < >", "Format: %s  < >"), s_imp.formato ? TT("16:9 (largo)", "16:9 (wide)") : TT("4:3 (originale)", "4:3 (original)"));
}
static void a_formato(int verso) {
    s_imp.formato = (s_imp.formato + (verso < 0 ? 2 : 1)) % 3;     /* 4:3 -> 16:9 -> adattivo */
    g_amiga_formato_largo = formato_effettivo();
    scrivi_impostazioni(&s_imp);
}
static int ok_formato(void) { return g_amiga_formato_possibile; }
int g_amiga_zoom = 100, g_amiga_zoom_possibile;
static void v_zoom(char *b, size_t n) {
    if (s_imp.zoom <= 100) snprintf(b, n, "Zoom: %s  < >", TT("no", "off"));
    else snprintf(b, n, "Zoom: %s  < >", s_imp.zoom == 125 ? "1.25x" : "1.5x");
}
static void a_zoom(int verso) {
    int k = s_imp.zoom == 150 ? 2 : s_imp.zoom == 125 ? 1 : 0;
    s_imp.zoom = 100 + 25 * ((k + (verso < 0 ? 2 : 1)) % 3);
    g_amiga_zoom = s_imp.zoom;
    scrivi_impostazioni(&s_imp);
}
static int ok_zoom(void) { return g_amiga_zoom_possibile; }
/* il gioco puo' preparare l'immagine di un quadro e rimettere la memoria dopo averla disegnata */
void (*g_amiga_prima_del_disegno)(void);
void (*g_amiga_dopo_il_disegno)(void);
static void v_vsync(char *b, size_t n) {
    const char *const nomi[] = { "", TT("si'", "on"), TT("no", "off"), TT("adattivo", "adaptive") };
    snprintf(b, n, "Vsync: %s%s  < >", nomi[s_imp.vsync], s_monitor_50 && s_imp.vsync != VSYNC_SPENTO ? TT(" (al ritmo del monitor)", " (monitor rate)") : "");
}
static void a_vsync(int verso) {
    s_imp.vsync = (s_imp.vsync - 1 + (verso < 0 ? 2 : 1)) % 3 + 1;
    applica_vsync();
    s_prossimo_quadro = 0;
    scrivi_impostazioni(&s_imp);
}
static void v_intero(char *b, size_t n) { snprintf(b, n, TT("Schermo intero: %s", "Fullscreen: %s"), s_imp.schermo_intero ? TT("si'", "on") : TT("no", "off")); }
static void a_intero(int verso) {
    (void)verso;
    s_imp.schermo_intero = !s_imp.schermo_intero;
    SDL_SetWindowFullscreen(s_win, s_imp.schermo_intero ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    scrivi_impostazioni(&s_imp);
}
/* grandezza della finestra: x1 fino alla piu' grande che sta nello schermo (area utile del desktop) */
static int scala_massima(void) {
    SDL_Rect area;
    int d = s_win ? SDL_GetWindowDisplayIndex(s_win) : 0, m = 1;
    if (SDL_GetDisplayUsableBounds(d < 0 ? 0 : d, &area) != 0) return 8;
    while (m < 16 && larghezza_finestra(s_imp.aspetto, m + 1) <= area.w && righe_finestra() * (m + 1) <= area.h) m++;
    return m;
}
static void v_finestra(char *b, size_t n) {
    snprintf(b, n, TT("Finestra: x%d (%dx%d)  < >", "Window: x%d (%dx%d)  < >"), s_scala, larghezza_finestra(s_imp.aspetto, s_scala), righe_finestra() * s_scala);
}
static void a_finestra(int verso) {
    int m = scala_massima();
    s_scala += verso < 0 ? -1 : 1;
    if (s_scala < 1) s_scala = m;
    if (s_scala > m) s_scala = 1;
    s_imp.scala = s_scala;
    adatta_finestra();
    if (s_win) SDL_SetWindowPosition(s_win, SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetWindowDisplayIndex(s_win)),
                                     SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetWindowDisplayIndex(s_win)));
    scrivi_impostazioni(&s_imp);
}
static int ok_finestra(void) { return !s_imp.schermo_intero; }
static void v_volume(char *b, size_t n) { snprintf(b, n, "Volume: %d%%  < >", s_imp.audio ? s_imp.volume : 0); }
static void a_volume(int verso) {
    if (verso == 0) s_imp.audio = !s_imp.audio;
    else {
        s_imp.audio = 1;
        s_imp.volume += verso * 5;
        if (s_imp.volume < 0) s_imp.volume = 0;
        if (s_imp.volume > 100) s_imp.volume = 100;
    }
    amiga_paula_volume(s_imp.audio ? s_imp.volume : 0);
    scrivi_impostazioni(&s_imp);
}
static void v_intera(char *b, size_t n) { snprintf(b, n, TT("Scala intera: %s", "Integer scale: %s"), s_imp.intera ? TT("si'", "on") : TT("no", "off")); }
static void a_intera(int verso) {
    (void)verso;
    s_imp.intera = !s_imp.intera;
    if (s_gl) amiga_video_gl_scala_intera(s_imp.intera);
    else if (s_ren) SDL_RenderSetIntegerScale(s_ren, s_imp.intera ? SDL_TRUE : SDL_FALSE);
    scrivi_impostazioni(&s_imp);
}
static void v_pal(char *b, size_t n) {
    const char *const nomi[AMIGA_ASPETTI] = { "PAL (4:3)", "NTSC (4:3)", TT("quadrati", "square") };
    snprintf(b, n, "Pixel: %s  < >", nomi[s_imp.aspetto]);
}
static void a_pal(int verso) {
    s_imp.aspetto = (s_imp.aspetto + (verso < 0 ? AMIGA_ASPETTI - 1 : 1)) % AMIGA_ASPETTI;
    if (s_gl) amiga_video_gl_aspetto(s_imp.aspetto);
    adatta_finestra();
    scrivi_impostazioni(&s_imp);
}
/* NTSC (il CD32 americano): clock, righe e quadri al secondo; si sceglie prima di far partire il gioco.  La forma
 * del pixel segue il video della versione (NTSC: le ~200 righe riempiono il 4:3), salvo i pixel quadrati; il menu
 * la cambia solo per questa partita (nelle impostazioni resta PAL) */
void amiga_imposta_ntsc(int ntsc) {
    g_amiga_ntsc = ntsc;
    g_amiga_clock_cpu = ntsc ? 7159090u : 7093790u;
    g_amiga_righe_quadro = ntsc ? 262u : 313u;
    s_soglia_quadro = g_vblank_threshold = AMIGA_CICLI_QUADRO * g_amiga_cpu_x;
    int forma = ntsc ? ASPETTO_NTSC : ASPETTO_PAL;
    if (s_imp.aspetto != ASPETTO_QUADRATI && s_imp.aspetto != forma) {
        s_imp.aspetto = forma;
        if (s_gl) amiga_video_gl_aspetto(s_imp.aspetto);
    }
    adatta_finestra();                                   /* anche le righe: in NTSC meno */
}

/* savestate: si fanno al prossimo punto sicuro del gioco, a menu chiuso */
static void v_salva_stato(char *b, size_t n) { snprintf(b, n, TT("Salva stato (F5)  slot %d  < >", "Save state (F5)  slot %d  < >"), g_amiga_stato_slot); }
static void v_carica_stato(char *b, size_t n) { snprintf(b, n, TT("Carica stato (F9)  slot %d  < >", "Load state (F9)  slot %d  < >"), g_amiga_stato_slot); }
static void cambia_slot(int verso) {
    g_amiga_stato_slot += verso;
    if (g_amiga_stato_slot < 1) g_amiga_stato_slot = AMIGA_STATO_SLOT;
    if (g_amiga_stato_slot > AMIGA_STATO_SLOT) g_amiga_stato_slot = 1;
}
static void a_salva_stato(int verso) {
    if (verso) { cambia_slot(verso); return; }
    amiga_stato_chiedi(AMIGA_STATO_SALVA);
    if (amiga_stato_in_attesa()) amiga_menu_chiudi();
}
static void a_carica_stato(int verso) {
    if (verso) { cambia_slot(verso); return; }
    amiga_stato_chiedi(AMIGA_STATO_CARICA);
    if (amiga_stato_in_attesa()) amiga_menu_chiudi();
}
static void v_riprendi(char *b, size_t n) { snprintf(b, n, TT("Torna al gioco", "Back to the game")); }
static void a_riprendi(int verso) { (void)verso; amiga_menu_chiudi(); }
static void v_esci(char *b, size_t n) { snprintf(b, n, TT("Esci", "Quit")); }
static void a_esci(int verso) { if (verso == 0) exit(0); }

static const amiga_voce_menu_t s_voci_runner[] = {
    { v_schermo, a_schermo, ok_schermo },
    { v_formato, a_formato, ok_formato },
    { v_zoom, a_zoom, ok_zoom },
    { v_vsync, a_vsync, NULL },
    { v_intero, a_intero, NULL },
    { v_finestra, a_finestra, ok_finestra },
    { v_intera, a_intera, NULL },
    { v_pal, a_pal, NULL },
    { v_volume, a_volume, NULL },
    { v_salva_stato, a_salva_stato, NULL },
    { v_carica_stato, a_carica_stato, NULL },
    { v_riprendi, a_riprendi, NULL },
    { v_esci, a_esci, NULL },
};

/* il gioco e' fermo dentro fine_quadro finche' il menu e' aperto: si
 * ridisegna l'ultimo quadro con il menu sopra, l'audio si svuota */
static int s_nel_menu;

/* Il menu si disegna sopra la finestra e non nei punti del gioco: il quadro cambia misura (intro, livelli, zoom) e con
 * lui il menu usciva enorme e tagliato, o minuscolo.  Punti interi, circa 230-340 righe nell'altezza della finestra */
static void menu_sulla_finestra(void) {
    static uint32_t menu[1024 * 512];
    int w, h;
    amiga_video_gl_finestra(&w, &h);
    int grande = h / 230, stretto = w / 320;                 /* 320 colonne: le voci piu' lunghe */
    if (stretto < grande) grande = stretto;
    if (grande < 1) grande = 1;
    while (w / grande > 1024 || h / grande > 512) grande++;
    int ml = w / grande, ma = h / grande;
    if (ml < 1 || ma < 1) return;
    memset(menu, 0, (size_t)ml * (size_t)ma * sizeof menu[0]);
    amiga_menu_disegna(menu, ml, ma);
    for (int i = 0; i < ml * ma; i++) if (menu[i] == 0xFF000000u) menu[i] = 0xC0000000u;    /* il gioco in penombra */
    amiga_video_gl_sopra(menu, ml, ma);
    if (amiga_hw_framebuffer_alto()) amiga_video_gl_presenta_alto(amiga_hw_framebuffer_alto());
    else amiga_video_gl_presenta(amiga_hw_framebuffer());
    amiga_video_gl_sopra(NULL, 0, 0);
}
static void ciclo_menu(void) {
    if (s_nel_menu) return;                     /* un'azione del menu che fa girare il gioco */
    s_nel_menu = 1;
    static uint32_t copia[AMIGA_LARGHEZZA * AMIGA_ALTEZZA];
    while (amiga_menu_aperto()) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) exit(0);
            if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_CLOSE) exit(0);
            amiga_ingressi_evento(&ev);         /* joypad collegati/scollegati */
            amiga_menu_evento(&ev);
        }
        if (s_gl) {
            menu_sulla_finestra();
            if (getenv("AMIGA_FOTO_MENU")) { amiga_video_gl_foto("foto_menu.bmp"); exit(0); }
        } else {
            memcpy(copia, amiga_hw_framebuffer(), sizeof copia);
            amiga_menu_disegna(copia, AMIGA_LARGHEZZA, amiga_hw_altezza_visibile());   /* al centro di cio' che si vede */
            SDL_UpdateTexture(s_tex, NULL, copia, AMIGA_LARGHEZZA * 4);
            SDL_RenderClear(s_ren);
            copia_sdl();
            SDL_RenderPresent(s_ren);
        }
        SDL_Delay(16);
    }
    s_prossimo_quadro = 0;                      /* il ritmo riparte da adesso */
    amiga_ingressi_dopo_menu();                 /* il pulsante che ha chiuso il menu non arriva al gioco */
    s_nel_menu = 0;
}

void glue_check_vblank(void) {
    if (s_profilo && s_quadri >= s_profilo_da && s_n_dove < 4096)
        s_dove[s_n_dove++] = __builtin_return_address(0);
    while (g_cycle_accumulator >= s_soglia_quadro) {
        g_cycle_accumulator -= s_soglia_quadro;
        fine_quadro();
    }
    amiga_hw_eventi();                          /* i timer dei CIA fino a qui */
    consegna_interrupt();
    g_vblank_threshold = s_soglia_quadro;
    /* il prossimo timer dei CIA scade prima della fine del quadro: si torna qui in quel punto */
    uint64_t ev = amiga_hw_eventi();
    if (ev != UINT64_MAX && (uint64_t)g_cycle_accumulator + ev < g_vblank_threshold)
        g_vblank_threshold = g_cycle_accumulator + (uint32_t)(ev ? ev : 1);
    if (amiga_hw_livello_interrupt()) amiga_interrupt_presto();   /* ancora in attesa: fra poco si riprova */
}

/* savestate: i contatori del tempo e del codice tradotto */
void amiga_glue_stato_dati(amiga_stato_t *s) {
    AMIGA_STATO_VAR(s, g_cycle_accumulator);
    AMIGA_STATO_VAR(s, g_vblank_threshold);
    AMIGA_STATO_VAR(s, s_soglia_quadro);
    AMIGA_STATO_VAR(s, g_audio_cycle_counter);
    AMIGA_STATO_VAR(s, s_quadro_saltato);
    AMIGA_STATO_VAR(s, s_rte_pending);
    amiga_stato_blocco(s, g_amiga_codice->split_sp_popped, sizeof *g_amiga_codice->split_sp_popped);
    if (s->carica) s_prossimo_quadro = 0;       /* il ritmo riparte da adesso */
}

void glue_yield_for_interrupt_poll(void) {
    if (g_cycle_accumulator >= g_vblank_threshold) glue_check_vblank();
}

/* ------------------------------------------------------------ avvio */

/* il gioco in memoria: dai quattro floppy originali dell'utente oppure, per le prove,
 * da un'immagine gia' pronta (lionheart_mem.bin accanto all'eseguibile).
 * 1 = fatto; 0 = errore spiegato in err */
static int carica_gioco(const char *file, int lingua, char *err, size_t ne) {
    int inglese = lingua == LINGUA_INGLESE;
    size_t l_nome = strlen(file);
    if (l_nome < 4 || _stricmp(file + l_nome - 4, ".bin")) {       /* un disco: tutti e quattro in memoria */
        const amiga_codice_t *c = g_amiga_codici[0];
        uint8_t *m = calloc(1, c->lunghezza + 16);
        if (!m || !lionheart_dischi_carica(file, inglese, m, c->lunghezza, c->crc_immagine, err, ne)) { free(m); return 0; }
        amiga_codice_per_crc(c->crc_immagine);
        g_amiga_mem = m;
        g_amiga_mem_size = (uint32_t)c->lunghezza;
        return 1;
    }
    FILE *f = fopen(file, "rb");
    if (!f) { snprintf(err, ne, "Non trovo %s.", file); return 0; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc(n > 0 ? (size_t)n : 1);
    int letto = n > 0 && fread(d, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (!letto) { free(d); snprintf(err, ne, "Non riesco a leggere %s.", file); return 0; }
    uint32_t crc = amiga_crc32(d, (size_t)n);
    if (!amiga_codice_per_crc(crc) || n != (long)g_amiga_codice->lunghezza) {
        free(d);
        snprintf(err, ne, "%s non e' l'immagine di questo eseguibile (CRC %08X, %ld byte).\n"
                 "Rigenerala con tools/lionheart_immagine.py.", file, crc, n);
        return 0;
    }
    g_amiga_mem = calloc(1, (size_t)n + 16);
    g_amiga_mem_size = (uint32_t)n;
    memcpy(g_amiga_mem, d, (size_t)n);
    free(d);
    return 1;
}

#if defined(RECOMP_LAUNCHER)
/* il pulsante del launcher: il launcher rimette le sue predefinite in memoria
 * (GameInfo.tool_restores_defaults) */
static int ripristina_impostazioni(const char *file, char *msg, size_t n) {
    (void)file;
    char perc[1100];
    amiga_percorso(perc, sizeof perc, "config", "impostazioni.ini");
    remove(perc);
    remove("impostazioni.ini");
    snprintf(msg, n, "%s", "All settings restored to their defaults.");
    return 1;
}
#endif

/* un crash o un errore: quadro, memoria e stato per capire dopo */
static void salva_emergenza(const char *perche) {
    fprintf(stderr, "[errore] %s: PC=$%06X A7=$%06X quadro %llu\n", perche, g_cpu.PC & 0xFFFFFFu, g_cpu.A[7] & 0xFFFFFFu,
            (unsigned long long)s_quadri);
    amiga_esame("[errore] %s, A7=$%06X (errore_quadro.bmp, errore_memoria.bin)", perche, g_cpu.A[7] & 0xFFFFFFu);
    char p[1100];
    amiga_percorso(p, sizeof p, "logs", "errore_quadro.bmp");
    if (amiga_hw_framebuffer()) salva_bmp(p);
    if (g_amiga_mem) {
        amiga_percorso(p, sizeof p, "logs", "errore_memoria.bin");
        FILE *m = fopen(p, "wb");
        if (m) { fwrite(g_amiga_mem, 1, g_amiga_mem_size, m); fclose(m); }
    }
    amiga_percorso(p, sizeof p, "logs", "errore_dump.txt");
    amiga_debug_dump(p);
    fflush(stderr);
}

/* --foto-filtri immagine.bmp larghezza altezza: l'immagine (un quadro.bmp delle prove) presentata
 * con ogni modello di schermo in una finestra nascosta, foto_filtro_<n>.bmp per ciascuno */
static int foto_filtri(const char *bmp, int w, int h) {
    SDL_Init(SDL_INIT_VIDEO);
    SDL_Surface *img = SDL_LoadBMP(bmp);
    if (!img) { fprintf(stderr, "non leggo %s\n", bmp); return 1; }
    SDL_Surface *argb = SDL_ConvertSurfaceFormat(img, SDL_PIXELFORMAT_ARGB8888, 0);
    static uint32_t quadro[AMIGA_LARGHEZZA * AMIGA_ALTEZZA];
    for (int y = 0; y < AMIGA_ALTEZZA && y < argb->h; y++)
        memcpy(quadro + y * AMIGA_LARGHEZZA, (uint8_t *)argb->pixels + y * argb->pitch,
               (size_t)(argb->w < AMIGA_LARGHEZZA ? argb->w : AMIGA_LARGHEZZA) * 4);
    SDL_Window *win = SDL_CreateWindow("filtri", 0, 0, w, h, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!win || !amiga_video_gl_init(win, SCHERMO_NITIDO)) { fprintf(stderr, "OpenGL non disponibile\n"); return 1; }
    amiga_video_gl_aspetto(ASPETTO_NTSC);
    amiga_video_gl_scala_intera(0);
    for (int m = 0; m < AMIGA_SCHERMI; m++) {
        char nome[64];
        amiga_video_gl_modo(m);
        amiga_video_gl_presenta_area(quadro, 320, 200);
        snprintf(nome, sizeof nome, "foto_filtro_%d.bmp", m);
        printf("%s: %s %s\n", nome, amiga_video_gl_nome(m), amiga_video_gl_foto(nome) ? "fatta" : "NON fatta");
    }
    return 0;
}

int main(int argc, char **argv) {
    for (int i = 1; i + 3 < argc; i++)
        if (!strcmp(argv[i], "--foto-filtri")) return foto_filtri(argv[i + 1], atoi(argv[i + 2]), atoi(argv[i + 3]));
    void amiga_crash_init(void (*al_crash)(const char *));     /* amiga_crash.c */
    amiga_crash_init(salva_emergenza);
    impostazioni_t imp;
    leggi_impostazioni(&imp);
    /* --esporta-amiga [disco [cartella]]: senza finestra, per le prove */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--esporta-amiga")) continue;
        const char *d = i + 1 < argc ? argv[i + 1] : imp.disco;
        const char *c = i + 2 < argc ? argv[i + 2] : "Amiga ITA";
        char m[1200];
        int ok = amiga_esporta(d, c, m, sizeof m);
        printf("%s\n", m);
        return ok ? 0 : 1;
    }
    /* senza argomenti: il floppy scelto l'ultima volta, l'immagine di sviluppo accanto
     * all'eseguibile, se c'e' (le prove senza launcher), altrimenti nessun file */
    FILE *sviluppo = fopen(AMIGA_IMMAGINE_FILE, "rb");
    if (sviluppo) fclose(sviluppo);
    const char *file = argc > 1 && argv[1][0] != '-' ? argv[1]
                     : sviluppo && getenv("AMIGA_QUADRI") ? AMIGA_IMMAGINE_FILE : imp.disco;
    if (getenv("AMIGA_LINGUA")) imp.lingua = !strcmp(getenv("AMIGA_LINGUA"), "en") ? LINGUA_INGLESE : LINGUA_ITALIANO;
    const char *q = getenv("AMIGA_QUADRI");
    if (g_game_spec.on_post_reset) g_game_spec.on_post_reset();   /* preferenze del gioco (mods) */
#if defined(RECOMP_LAUNCHER)
    /* launcher recomp-ui (profilo "amiga"): scelta del file e impostazioni.
     * Saltato nei test senza finestra, con --senza-launcher, o se nel launcher
     * si e' scelto "Skip launcher on boot" (--launcher lo riapre). */
    static char scelto[512];
    int salta = q != NULL || imp.salta_launcher;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--senza-launcher")) salta = 1;
        if (!strcmp(argv[i], "--launcher")) salta = 0;
    }
    if (!salta) {
        RecompLauncherCSettings io;
        memset(&io, 0, sizeof io);
        io.window_scale = imp.scala; io.fullscreen = imp.schermo_intero;
        io.linear_filter = imp.filtro; io.enable_audio = imp.audio; io.audio_freq = 48000;
        io.volume = imp.volume; io.skip_launcher = imp.salta_launcher;
        io.pointer_sensitivity = imp.sensibilita_mouse; io.pointer_capture = imp.cattura_mouse;
        io.screen_kind = imp.crt;
        /* tasti e joypad: valori attuali e predefiniti (per "Restore defaults") */
        static RecompLauncherCSettings predef;
        amiga_associazioni_t def;
        amiga_ingressi_default(&def);
        io.player_src[0] = imp.sorgente;
        io.deadzone[0] = imp.zona_morta;
        io.integer_scale = imp.intera;
        io.aspect_index = imp.aspetto;
        io.widescreen = imp.formato == 1;            /* 16:9, se il gioco lo sa fare */
        io.adaptive_view = imp.formato == 2;         /* adattivo: secondo il monitor */
        io.vsync = imp.vsync;
        predef = io;
        predef.player_src[0] = 1;
        predef.deadzone[0] = 18;
        predef.screen_kind = 0;
        predef.linear_filter = 0;
        predef.integer_scale = 1;
        predef.aspect_index = 0;                     /* PAL */
        predef.widescreen = 0;
        predef.adaptive_view = 0;
        predef.vsync = VSYNC_ACCESO;
        for (int i = 0; i < AZ_NUMERO; i++) {
            io.player_key_bind[0][i] = imp.ass.tasto[i];
            io.player_pad_bind[0][i] = imp.ass.pad[i];
            predef.player_key_bind[0][i] = def.tasto[i];
            predef.player_pad_bind[0][i] = def.pad[i];
        }
        RecompLauncherCGameInfo gi;
        memset(&gi, 0, sizeof gi);
        launcher_profile_apply("amiga", &gi);
        gi.default_settings = &predef;
        /* Le versioni del gioco: il menu "Version" del launcher (il suo elenco dei dischi, GameInfo.discs), una voce per
         * uscita supportata (ECS, AGA, CD32), con il suo disco 1 o .cue cercato per CRC; "Gioca" avvia quel file e il
         * runner riconosce la versione dal CRC.  Le cartelle: quella del disco scelto l'ultima volta (e la sua cartella
         * madre), o una di quelle solite, con le sottocartelle (originals/<uscita>/). */
        char base[3][512];                       /* accanto all'eseguibile, non nella cartella di lavoro */
        const char *cartelle[] = { base[0], base[1], base[2] };
        {
            char *p = SDL_GetBasePath();
            snprintf(base[0], sizeof base[0], "%soriginals\\", p ? p : "");
            snprintf(base[1], sizeof base[1], "%s", p ? p : "");
            snprintf(base[2], sizeof base[2], "%s..\\..\\originals\\", p ? p : "");
            if (p) SDL_free(p);
        }
        char cartella_scelta[512], madre[512];
        snprintf(cartella_scelta, sizeof cartella_scelta, "%s", imp.disco);
        char *barra = strrchr(cartella_scelta, '/'), *barra2 = strrchr(cartella_scelta, '\\');
        if (barra2 && (!barra || barra2 > barra)) barra = barra2;
        if (barra) barra[1] = 0; else cartella_scelta[0] = 0;
        snprintf(madre, sizeof madre, "%s", cartella_scelta);
        if (madre[0]) {
            madre[strlen(madre) - 1] = 0;
            char *b = strrchr(madre, '/'), *b2 = strrchr(madre, '\\');
            if (b2 && (!b || b2 > b)) b = b2;
            if (b) b[1] = 0; else madre[0] = 0;
        }
        static const struct { const char *nome, *etichetta, *file; uint32_t crc; } versioni[] = {
            { "lionheart", "A500 - 4 disks (IPF)", "Lionheart_AmigaDisk1.ipf", 0x1376CFEBu },
        };
        static RecompLauncherCDisc roster[8];
        static char dischi[8][512];
        int n_versioni = 0;
        uint32_t crc_prima = 0;
        if (imp.disco[0]) {
            FILE *f = fopen(imp.disco, "rb");
            if (f) {
                static uint8_t buf[1 << 16];
                uint32_t c = 0xFFFFFFFFu;
                size_t n;
                while ((n = fread(buf, 1, sizeof buf, f)) > 0)
                    for (size_t i = 0; i < n; i++) { c ^= buf[i]; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); }
                fclose(f);
                crc_prima = ~c;
            }
        }
        io.disc_index = 1;
        for (unsigned v = 0; v < sizeof versioni / sizeof versioni[0] && n_versioni < 8; v++) {
            int compilata = 0;
            for (int c = 0; g_amiga_codici[c]; c++) if (!strcmp(versioni[v].nome, g_amiga_codici[c]->nome)) compilata = 1;
            if (!compilata) continue;
            dischi[n_versioni][0] = 0;
            if (cartella_scelta[0]) amiga_disco_cerca_crc(cartella_scelta, versioni[v].crc, dischi[n_versioni]);
            if (!dischi[n_versioni][0] && madre[0]) amiga_disco_cerca_crc(madre, versioni[v].crc, dischi[n_versioni]);
            for (int i = 0; i < 3 && !dischi[n_versioni][0]; i++)
                amiga_disco_cerca_crc(cartelle[i], versioni[v].crc, dischi[n_versioni]);
            roster[n_versioni].number = n_versioni + 1;
            roster[n_versioni].label = versioni[v].etichetta;
            roster[n_versioni].path = dischi[n_versioni][0] ? dischi[n_versioni] : versioni[v].file;
            if (crc_prima == versioni[v].crc) io.disc_index = n_versioni + 1;
            n_versioni++;
        }
        gi.discs = roster;
        gi.num_discs = n_versioni;
        gi.disc_selection_label = "Version";
        gi.disc_browse_no_number = 1;
        /* i CRC accettati: tutti i dischi conosciuti (IPF delle tre uscite SPS, i .cue dei due CD) */
        static uint32_t altri_crc[16];
        int n_crc = 0;
        for (uint32_t c, i = 1; (c = amiga_disco_crc((int)i)) != 0 && n_crc < 16; i++) altri_crc[n_crc++] = c;
        gi.expected_crc = amiga_disco_crc(0);
        gi.has_expected_crc = 1;
        gi.accepted_crcs = altri_crc;
        gi.num_accepted_crcs = n_crc;
        gi.rom_noun = "Disk";
        static const char *const schemi[] = { "*.ipf" };
        gi.rom_patterns = schemi;
        gi.num_rom_patterns = 1;
        gi.rom_filter_desc = "The four original Lionheart disks (.ipf)";
        gi.widescreen_supported = 1;                 /* 16:9 vero: game/lionheart_largo.c */
        gi.adaptive_view_supported = 0;
        gi.has_vsync = 1;
        file = roster[io.disc_index - 1].path;
        gi.region = "PAL";
        static const char *const lingue[] = { "Italiano", "English" };
        gi.language_labels = lingue;
        gi.num_languages = 2;
        io.language_index = imp.lingua;
        gi.name = g_game_spec.display_name ? g_game_spec.display_name : "Amiga";
        gi.mods = g_game_spec.mods ? g_game_spec.mods(NULL) : NULL;
        gi.tool_label = "Reset all settings";
        gi.tool_note = "Deletes impostazioni.ini and puts back this launcher's settings.";
        gi.tool_run = ripristina_impostazioni;
        gi.tool_restores_defaults = 1;
        /* le opzioni del gioco: valori in impostazioni.ini (vedi leggi_impostazioni) */
        static const char *const si_no[] = { "Off", "On" };
        static const RecompLauncherCHostOption opzioni[] = {
            { "Debug (log and F11)", si_no, 2 },
        };
        gi.host_options_title = "Lionheart";
        gi.host_options = opzioni;
        gi.num_host_options = 1;
        io.host_option[0] = imp.debug;
        predef.host_option[0] = 0;
        /* i testi del launcher nella lingua scelta */
        static const char *const codici[] = { "it", "en" };
        gi.ui_languages = codici;
        static const char *const testi_it[] = {
            "Debug (log and F11)", "Debug (registro e F11)",
            "Off", "Spento",
            "On", "Acceso",
            "Reset all settings", "Ripristina tutte le impostazioni",
            "Deletes impostazioni.ini and puts back this launcher's settings.",
            "Cancella impostazioni.ini e rimette le impostazioni di questo launcher.",
            "All settings restored to their defaults.", "Tutte le impostazioni sono tornate come all'inizio.",
            "The four original Lionheart disks (.ipf)", "I quattro dischi originali di Lionheart (.ipf)",
            "Version", "Versione",
            "Input source", "Comandi da modificare",
            "Smooth pixels", "Pixel morbidi",
            "Keyboard and gamepad always work together: pick the controls here. "
            "Second button (jump) is the joystick's second button: choose \"Joystick: 2 Buttons\" in the game's "
            "Options, then it jumps (by default Alt and the gamepad's B button). With 1 button, jump is joystick up. "
            "The left stick works as the joystick too.",
            "Tastiera e joypad funzionano sempre insieme: i comandi si scelgono qui. "
            "Secondo pulsante (salto) e' il secondo pulsante del joystick: scegli \"Joystick: 2 Buttons\" nelle "
            "Options del gioco, e salta (di partenza Alt e il pulsante B del joypad). Con 1 pulsante il salto e' il "
            "joystick in su. Lo stick sinistro vale anche come joystick.",
            "Disk", "Disco",
            "Lionheart - Thalion Software (1992), from your own four floppy images.\n"
            "PC port by static recompilation: SirL0LL0, with Claude.\n"
            "The game's files are not included: they are read from your own disk images.",
            "Lionheart - Thalion Software (1992), dalle tue immagini dei quattro floppy.\n"
            "Versione per PC per ricompilazione statica: SirL0LL0, con Claude.\n"
            "I file del gioco non sono inclusi: si leggono dalle tue immagini dei dischi.",
            NULL,
        };
        gi.host_text_lang = "it";
        gi.host_text = testi_it;
        gi.credits_text =
            "Lionheart - Thalion Software (1992), from your own four floppy images.\n"
            "PC port by static recompilation: SirL0LL0, with Claude.\n"
            "The game's files are not included: they are read from your own disk images.";
        /* forma del pixel: PAL o NTSC (come su un monitor 4:3) o quadrata */
        static const char *const aspetti[AMIGA_ASPETTI] = { "PAL (4:3)", "NTSC (4:3)", "Square pixels" };
        gi.aspect_labels = aspetti;
        gi.num_aspect_labels = AMIGA_ASPETTI;
        static char cache[1100];               /* l'ultimo disco scelto: in config/, non accanto all'eseguibile */
        amiga_percorso(cache, sizeof cache, "config", "rom.cfg");
        gi.rom_cache_path = cache;
        int rc = recomp_launcher_run_window(gi.name, &io, &gi, ".", file, scelto, sizeof scelto);
        if (rc != 0) return 0;
        if (scelto[0]) file = scelto;
        if (file != imp.disco) snprintf(imp.disco, sizeof imp.disco, "%s", file);
        file = imp.disco;
        imp.lingua = io.language_index == LINGUA_INGLESE ? LINGUA_INGLESE : LINGUA_ITALIANO;
        imp.scala = io.window_scale > 0 ? io.window_scale : 3;
        imp.schermo_intero = io.fullscreen;
        imp.filtro = io.linear_filter;
        imp.volume = io.volume;
        imp.audio = io.enable_audio;
        imp.salta_launcher = io.skip_launcher;
        imp.sensibilita_mouse = io.pointer_sensitivity > 0 ? io.pointer_sensitivity : 100;
        imp.cattura_mouse = io.pointer_capture;
        imp.crt = io.screen_kind >= 0 && io.screen_kind < AMIGA_SCHERMI ? io.screen_kind : 0;
        imp.debug = io.host_option[0] ? 1 : 0;
        imp.formato = io.adaptive_view ? 2 : io.widescreen ? 1 : 0;
        imp.vsync = io.vsync >= 1 && io.vsync <= 3 ? io.vsync : VSYNC_ACCESO;
        imp.intera = io.integer_scale ? 1 : 0;
        imp.aspetto = io.aspect_index >= 0 && io.aspect_index < AMIGA_ASPETTI ? io.aspect_index : ASPETTO_PAL;
        imp.sorgente = io.player_src[0] == 2 ? 2 : 1;
        imp.zona_morta = io.deadzone[0];
        for (int i = 0; i < AZ_NUMERO; i++) {
            imp.ass.tasto[i] = io.player_key_bind[0][i];
            imp.ass.pad[i] = io.player_pad_bind[0][i];
        }
        scrivi_impostazioni(&imp);
        if (getenv("AMIGA_SOLO_LAUNCHER")) return 0;   /* prove: le scelte sono su disco */
    }
#endif
    /* --debug o l'opzione del launcher: F1GP_debug.log (ingressi, errori, chiusure) e le
     * novita' in esame/ (amiga_debug.c), nella cartella di lavoro */
    int debug = imp.debug || getenv("AMIGA_DEBUG") != NULL;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--debug")) debug = 1;
    amiga_console_prepara(debug);                   /* la shell solo in debug */
    if (debug && !q) {
        char p[1100];
        amiga_percorso(p, sizeof p, "logs", "Lionheart_debug.log");
        if (freopen(p, "w", stderr)) setvbuf(stderr, NULL, _IOFBF, 1 << 16);
        fprintf(stderr, "[debug] registro di %s\n", g_game_spec.display_name);
    }
    g_amiga_inglese = imp.lingua == LINGUA_INGLESE;
    g_amiga_salta_intro = imp.salta_intro || getenv("ZOOL_SALTA_INTRO");
    if (imp.aspetto == ASPETTO_NTSC) imp.aspetto = ASPETTO_PAL;   /* si parte PAL: amiga_imposta_ntsc la cambia */
    s_imp = imp;
    if (getenv("AMIGA_FORMATO")) {                                   /* per le prove: 0, 1, 2 */
        int f = atoi(getenv("AMIGA_FORMATO"));
        s_imp.formato = f >= 0 && f <= 2 ? f : 1;
    }
    g_amiga_formato_largo = formato_effettivo();
    if (getenv("AMIGA_ZOOM")) s_imp.zoom = atoi(getenv("AMIGA_ZOOM"));      /* per le prove: 100, 125, 150 */
    if (s_imp.zoom != 125 && s_imp.zoom != 150) s_imp.zoom = 100;
    g_amiga_zoom = s_imp.zoom;
    /* Zool e' un gioco A1200: sempre la CPU veloce (niente voce nel menu ne' chiave in impostazioni.ini);
     * AMIGA_CPU=0 solo per le prove */
    imp.cpu = s_imp.cpu = 1;
    if (getenv("AMIGA_CPU")) imp.cpu = s_imp.cpu = atoi(getenv("AMIGA_CPU")) ? 1 : 0;   /* per le prove */
    imposta_cpu(imp.cpu);
    g_amiga_vblank_immagine = imp.vblank;
    int scala = imp.scala, schermo_intero = imp.schermo_intero, lineare = imp.filtro;
    s_sensibilita = imp.sensibilita_mouse;
    {
        char m[700];
        if (!carica_gioco(file, imp.lingua, m, sizeof m)) {
            fprintf(stderr, "%s\n", m);
            if (!q) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,
                                             g_game_spec.display_name, m, NULL);
            return 1;
        }
    }

    s_senza_finestra = q != NULL;
    s_quadri_max = q ? atol(q) : 0;
    if (getenv("AMIGA_SCATTA")) {
        const char *sc = getenv("AMIGA_SCATTA");
        s_scatta = atol(sc);
        if (strchr(sc, ':')) s_scatta_da = atol(strchr(sc, ':') + 1);
    }
    if (getenv("AMIGA_TRACCIA")) {
        const char *t = getenv("AMIGA_TRACCIA");
        if (!strncmp(t, "tutte:", 6)) {
            char *fine;
            s_traccia_tutte = 1;
            s_traccia_da = strtoull(t + 6, &fine, 10);
            s_traccia_a = *fine == ':' ? strtoull(fine + 1, NULL, 10) : s_traccia_da;
        } else
            s_traccia_rit = (uint32_t)strtoul(t, NULL, 16);
        s_traccia = fopen("traccia.txt", "w");
    }
    if (getenv("AMIGA_PROFILO_DA")) {
        s_profilo = calloc(0x100000u, sizeof *s_profilo);
        s_profilo_da = (uint64_t)atoll(getenv("AMIGA_PROFILO_DA"));
    }
    if (getenv("AMIGA_INGRESSI")) snprintf(s_ingressi_test, sizeof s_ingressi_test, "%s", getenv("AMIGA_INGRESSI"));

    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");   /* il primo clic arriva al gioco */
    if (getenv("AMIGA_FINESTRA_NASCOSTA")) imp.audio = 0;       /* le prove nascoste stanno zitte */
    SDL_Init(s_senza_finestra ? 0 : SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | (imp.audio ? SDL_INIT_AUDIO : 0));
    amiga_ingressi_imposta(&imp.ass);
    amiga_ingressi_zona(imp.zona_morta);
    g_amiga_campo = amiga_video_gl_campo(imp.campo);
    amiga_menu_registra(1, s_voci_runner, (int)(sizeof s_voci_runner / sizeof s_voci_runner[0]));
    amiga_hw_init();
    amiga_paula_volume(imp.audio ? imp.volume : 0);
    if (!s_senza_finestra && imp.audio) {
        SDL_AudioSpec voglio = { 0 }, ho;
        voglio.freq = 48000; voglio.format = AUDIO_S16SYS; voglio.channels = 2; voglio.samples = 1024;
        s_audio = SDL_OpenAudioDevice(NULL, 0, &voglio, &ho, 0);
        if (s_audio) SDL_PauseAudioDevice(s_audio, 0);
    }
    if (getenv("AMIGA_WAV")) {
        s_wav = fopen(getenv("AMIGA_WAV"), "wb");
        if (s_wav) fseek(s_wav, 44, SEEK_SET);
    }
    if (!s_senza_finestra) {
        const char *titolo = g_game_spec.display_name ? g_game_spec.display_name : "Amiga";
        /* 4 campioni per pixel: i bordi delle facce del 3D a risoluzione piena; se la scheda non li
         * da' si riprova senza */
        Uint32 bandiere = SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL | (schermo_intero ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) |
                          (getenv("AMIGA_FINESTRA_NASCOSTA") ? SDL_WINDOW_HIDDEN : 0);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
        for (int campioni = 8; campioni >= 4 && !s_win; campioni /= 2) {   /* l'antialias del 3D ridisegnato */
            SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, campioni);
            s_win = SDL_CreateWindow(titolo, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                     larghezza_finestra(imp.aspetto, scala), AMIGA_ALTEZZA_GIOCO * scala, bandiere);
        }
        if (!s_win) {
            SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
            SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);
            s_win = SDL_CreateWindow(titolo, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                     larghezza_finestra(imp.aspetto, scala), AMIGA_ALTEZZA_GIOCO * scala, bandiere);
        }
        if (lineare) SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        s_scala = scala;
        if (!getenv("AMIGA_FINESTRA_NASCOSTA")) SDL_RaiseWindow(s_win);   /* dopo il launcher la finestra puo' nascere senza focus */
        if (imp.cattura_mouse && !getenv("AMIGA_FINESTRA_NASCOSTA"))   /* le prove nascoste non prendono il mouse */
            SDL_SetRelativeMouseMode(SDL_TRUE);      /* gioco a mouse: puntatore catturato */
        if (getenv("AMIGA_SCHERMO")) imp.crt = atoi(getenv("AMIGA_SCHERMO"));   /* le prove */
        s_gl = amiga_video_gl_init(s_win, imp.crt);  /* filtro CRT; senza OpenGL, renderer SDL */
        if (s_gl) {
            amiga_video_gl_filtro(lineare);
            amiga_video_gl_scala_intera(imp.intera);
            amiga_video_gl_aspetto(imp.aspetto);
        }
        if (!s_gl) {
            s_ren = SDL_CreateRenderer(s_win, -1, SDL_RENDERER_ACCELERATED);
            SDL_RenderSetIntegerScale(s_ren, imp.intera ? SDL_TRUE : SDL_FALSE);   /* pixel perfetti anche qui */
            s_tex = SDL_CreateTexture(s_ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                      AMIGA_LARGHEZZA, AMIGA_ALTEZZA);
        }
        applica_vsync();
    }
    amiga_debug_init(debug || s_senza_finestra, debug && !s_senza_finestra);
    if ((debug && !s_senza_finestra) || getenv("AMIGA_DEBUG_FOTO")) {   /* la copertura delle partite giocate */
        s_copertura = calloc(1, 0x400000 / 16);
        amiga_debug_copertura(s_copertura, 0x400000 / 16);
    }

    g_cpu.A[7] = m68k_read32(0);                      /* SSP dalla tabella dei vettori */
    g_cpu.SR = 0;                                     /* il gioco parte da AmigaDOS: utente */
    if (g_game_spec.call_entry_point) g_game_spec.call_entry_point();
    else call_by_address(m68k_read32(4));
    fprintf(stderr, "il gioco e' tornato dal punto di ingresso\n");
    return 1;
}
