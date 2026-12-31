/* lionheart_sistema.c - il sistema operativo finto di Lionheart.
 *
 * Lionheart e' un programma AmigaDOS: l'eseguibile apre dos.library, carica i
 * file dai quattro dischi con dos e usa exec/graphics/intuition.  Come nel
 * CD32 di Zool, le librerie finto hanno una base in memoria bassa e la tabella
 * dei salti (sotto la base) tutta ILLEGAL: `jsr -LVO(A6)` finisce in un
 * indirizzo senza codice tradotto, il runner chiama dispatch_override
 * (game/lionheart_spec.c -> lionheart_sistema) e qui la funzione si fa in C.
 *
 * Convenzione: la funzione C non tocca la pila.  Il codice generato, dopo la
 * chiamata, toglie da solo l'indirizzo di ritorno (amiga_glue.c: "normal JSR pop").
 *
 * I file dei dischi si servono dalla memoria (lionheart_dischi.c) o, nelle prove, dalla
 * cartella LIONHEART_DISCHI.  Le chiamate sconosciute si scrivono su stderr con i registri.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "genesis_runtime.h"
#include "amiga_hw.h"
#include "amiga_codice.h"
#include "lionheart_dischi.h"

/* dove stanno le cose in memoria (dentro l'immagine da 2 MB) */
#define S_VETTORI   0x000000u
/* il gioco usa $2000-$80000 come area di lavoro (ci legge i file dal disco):
 * le librerie finte stanno in alto, sopra la pila */
#define S_EXEC      0x3F1000u
#define S_DOS       0x3F2000u
#define S_GFX       0x3F3000u
#define S_INTUI     0x3F4000u
#define S_AUDIO     0x3F5000u
#define S_TASK      0x3F6000u
#define S_PROCESS   0x3F6200u
#define S_MEMLIST   0x3F6400u
#define S_PORT      0x3F6600u
#define S_CONSOLE   0x3F6800u
#define S_INT3      0x3F7000u     /* gestore finto del livello 3 */
#define S_INTX      0x3F7100u     /* gestori finti degli altri livelli: S_INTX + livello * 2 */
#define S_HEAP      0x200000u
#define S_HEAP_FINE 0x3E0000u
#define S_TABELLA   0x800u
/* il programma ricompilato: immagine caricata a base $100000 (528272 byte) */
#define S_GIOCO_DA  0x100000u
#define S_GIOCO_A   0x181000u

static int s_log = -1;

/* LIONHEART_LOG_OS=1: la diagnostica su stderr (chiamate, overlay, disco, interprete).  Senza, il gioco
 * tace: le "chiamate sconosciute" sono solo il codice degli overlay che passa all'interprete. */
int lionheart_verboso(void) {
    if (s_log < 0) s_log = getenv("LIONHEART_LOG_OS") != NULL;
    return s_log;
}
static uint32_t s_heap = S_HEAP;

uint32_t lionheart_memoria_libera(void) { return S_HEAP_FINE - s_heap; }

static void registra(const char *lib, uint32_t lvo, const char *cosa) {
    if (s_log < 0) s_log = getenv("LIONHEART_LOG_OS") != NULL;
    if (s_log || !cosa)
        fprintf(stderr, "[lionheart os] %s -$%X %s  D0=%08X D1=%08X D2=%08X A0=%06X A1=%06X A7=%06X rit $%06X\n", lib, lvo,
                cosa ? cosa : "SCONOSCIUTA", g_cpu.D[0], g_cpu.D[1], g_cpu.D[2], g_cpu.A[0] & 0xFFFFFFu,
                g_cpu.A[1] & 0xFFFFFFu, g_cpu.A[7] & 0xFFFFFFu, (uint32_t)m68k_read32(g_cpu.A[7]) & 0xFFFFFFu);
}

static void leggi_stringa(uint32_t a, char *b, size_t n) {
    size_t i = 0;
    for (; i + 1 < n; i++) { b[i] = (char)m68k_read8(a + (uint32_t)i); if (!b[i]) break; }
    b[i] = 0;
}

/* il chiamante vuole sempre D0 e i flag di tst.l D0 */
static void risultato(uint32_t v) {
    g_cpu.D[0] = v;
    g_cpu.SR &= ~0x0Fu;
    if (!v) g_cpu.SR |= 4u;
    if (v >> 31) g_cpu.SR |= 8u;
}

/* ------------------------------------------------------------ memoria (AllocMem) */

typedef struct blocco { uint32_t indirizzo, lunghezza; int libero; struct blocco *prossimo; } blocco_t;
static blocco_t *s_blocchi;

static void heap_prepara(void) {
    if (s_blocchi) return;
    s_blocchi = calloc(1, sizeof *s_blocchi);
    s_blocchi->indirizzo = S_HEAP;
    s_blocchi->lunghezza = S_HEAP_FINE - S_HEAP;
    s_blocchi->libero = 1;
}

static uint32_t heap_alloca(uint32_t quanti) {
    heap_prepara();
    quanti = (quanti + 7u) & ~7u;
    for (blocco_t *b = s_blocchi; b; b = b->prossimo) {
        if (!b->libero || b->lunghezza < quanti) continue;
        if (b->lunghezza > quanti) {
            blocco_t *n = calloc(1, sizeof *n);
            n->indirizzo = b->indirizzo + quanti;
            n->lunghezza = b->lunghezza - quanti;
            n->libero = 1;
            n->prossimo = b->prossimo;
            b->prossimo = n;
            b->lunghezza = quanti;
        }
        b->libero = 0;
        return b->indirizzo;
    }
    fprintf(stderr, "[lionheart os] AllocMem(%u): memoria finita\n", quanti);
    return 0;
}

static void heap_libera(uint32_t a) {
    heap_prepara();
    for (blocco_t *b = s_blocchi; b; b = b->prossimo)
        if (b->indirizzo == a && !b->libero) { b->libero = 1; break; }
    /* unisce i blocchi liberi vicini */
    for (blocco_t *b = s_blocchi; b; b = b->prossimo)
        while (b->prossimo && b->libero && b->prossimo->libero && b->indirizzo + b->lunghezza == b->prossimo->indirizzo) {
            blocco_t *v = b->prossimo;
            b->lunghezza += v->lunghezza;
            b->prossimo = v->prossimo;
            free(v);
        }
}

static uint32_t heap_liberi(void) {
    heap_prepara();
    uint32_t n = 0;
    for (blocco_t *b = s_blocchi; b; b = b->prossimo)
        if (b->libero) n += b->lunghezza;
    return n;
}

/* ------------------------------------------------------------ i file dei dischi */

#define MAX_FILE 24
typedef struct { int usato; char nome[32]; uint32_t posizione; const uint8_t *d; uint32_t lung; } file_t;
static file_t s_file[MAX_FILE];

/* dai floppy letti in memoria (lionheart_dischi.c); nelle prove, senza dischi, dalla cartella LIONHEART_DISCHI
 * (tools/floppy.py), una volta per file */
static const uint8_t *apri_file(const char *nome, uint32_t *lunghezza) {
    const char *duepunti = strchr(nome, ':');
    if (duepunti) nome = duepunti + 1;          /* "Lionheart Disk 1:x_1.INT" -> "x_1.INT" */
    const uint8_t *d = lionheart_disco_file(nome, lunghezza);
    if (d) return d;
    static struct { char nome[32]; uint8_t *d; uint32_t lung; } letti[256];
    static int n_letti;
    const char *cartella = getenv("LIONHEART_DISCHI");
    if (!cartella || !nome[0]) return NULL;
    for (int i = 0; i < n_letti; i++)
        if (!strcmp(letti[i].nome, nome)) { *lunghezza = letti[i].lung; return letti[i].d; }
    char percorso[700];
    snprintf(percorso, sizeof percorso, "%s/%s", cartella, nome);
    FILE *f = n_letti < 256 ? fopen(percorso, "rb") : NULL;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(l > 0 ? (size_t)l : 1);
    *lunghezza = (uint32_t)fread(b, 1, l > 0 ? (size_t)l : 0, f);
    fclose(f);
    snprintf(letti[n_letti].nome, sizeof letti[0].nome, "%s", nome);
    letti[n_letti].d = b;
    letti[n_letti++].lung = *lunghezza;
    return b;
}

static uint32_t file_nuovo(const char *nome) {
    uint32_t lung;
    const uint8_t *d = apri_file(nome, &lung);
    for (int i = 0; d && i < MAX_FILE; i++)
        if (!s_file[i].usato) {
            snprintf(s_file[i].nome, sizeof s_file[i].nome, "%s", nome);
            s_file[i].usato = 1;
            s_file[i].posizione = 0;
            s_file[i].d = d;
            s_file[i].lung = lung;
            return (uint32_t)(i + 1);
        }
    return 0;
}

void lionheart_effetti_ferma(void);                          /* lionheart_spec.c */
static uint32_t file_leggi(uint32_t h, uint32_t buffer, uint32_t quanti) {
    lionheart_effetti_ferma();
    if (h < 1 || h > MAX_FILE || !s_file[h - 1].usato) return 0;
    file_t *f = &s_file[h - 1];
    uint32_t restano = f->posizione < f->lung ? f->lung - f->posizione : 0;
    if (quanti > restano) quanti = restano;
    for (uint32_t i = 0; i < quanti; i++) m68k_write8(buffer + i, f->d[f->posizione + i]);
    f->posizione += quanti;
    return quanti;
}

/* ------------------------------------------------------------ trackdisk.device
 * Le letture a basso livello dei floppy (trackdisk.device): si servono dagli ADF
 * in memoria (lionheart_dischi.c).  Di partenza il disco 1. */
#define S_TRACK 0x005800u
#define CMD_READ  2
#define CMD_WRITE 3
static int s_disco = 1;               /* il disco nel drive */

static void esegui_io(uint32_t io, int sincrono) {
    (void)sincrono;
    uint16_t comando = m68k_read16(io + 0x1Cu);
    uint32_t dati = m68k_read32(io + 0x28u), lung = m68k_read32(io + 0x24u), off = m68k_read32(io + 0x2Cu);
    uint32_t fatti = 0;
    uint8_t errore = 0;
    if (comando == CMD_READ && m68k_read32(io + 0x14u) == S_TRACK) {
        uint32_t lung_adf = 0;
        uint8_t *d = lionheart_disco_adf(s_disco, &lung_adf);
        if (!d || off + lung > lung_adf) errore = 0xFF;   /* oltre il disco */
        else {
            for (uint32_t i = 0; i < lung; i++) m68k_write8(dati + i, d[off + i]);
            fatti = lung;
        }
    }
    m68k_write32(io + 0x20u, fatti);                       /* io_Actual */
    m68k_write8(io + 0x1Fu, errore);                       /* io_Error */
    if (s_log < 0) s_log = getenv("LIONHEART_LOG_OS") != NULL;
    if (s_log) fprintf(stderr, "[lionheart os] IO comando %u off %u len %u data $%06X -> %u%s\n", comando, off, lung,
                       dati, fatti, errore ? " ERRORE" : "");
}

/* il caricatore del disco del gioco servito da qui (agganci in lionheart_spec.c) */
uint32_t lionheart_file_apri(const char *nome) { return file_nuovo(nome); }

int lionheart_file_mio(uint32_t h) {
    return h >= 1 && h <= MAX_FILE && s_file[h - 1].usato;
}

uint32_t lionheart_file_leggi(uint32_t h, uint32_t buffer, uint32_t quanti) { return file_leggi(h, buffer, quanti); }

void lionheart_file_chiudi(uint32_t h) {
    if (h >= 1 && h <= MAX_FILE && s_file[h - 1].usato) {
        s_file[h - 1].usato = 0;
    }
}

/* ------------------------------------------------------------ exec */

static int s_segnali = 16;

static void exec(uint32_t lvo) {
    char nome[64];
    switch (lvo) {
    case 0x78: case 0x7E: case 0x84: case 0x8A:                 /* Disable/Enable/Forbid/Permit */
        registra("exec", lvo, "Disable/Enable/Forbid/Permit"); risultato(0); return;
    case 0x1E: {                                               /* Supervisor(A5 funzione): la esegue in supervisore,
                                                                * la funzione finisce con rte (KS 1.3) */
        uint32_t funzione = g_cpu.A[5] & 0xFFFFFFu;
        uint32_t ritorno = (uint32_t)m68k_read32(g_cpu.A[7]) & 0xFFFFFFu;
        registra("exec", lvo, "Supervisor");
        if (funzione < S_GIOCO_DA || funzione >= S_GIOCO_A) { risultato(g_cpu.D[0]); return; }
        g_cpu.A[7] -= 4; m68k_write32(g_cpu.A[7], ritorno);      /* l'rte ci torna */
        g_cpu.A[7] -= 2; m68k_write16(g_cpu.A[7], g_cpu.SR);
        g_cpu.SR |= 0x2000u;
        call_by_address(funzione);
        /* l'rte della funzione lascia il PC di ripresa e non torna qui col flusso C:
         * lo si riprende (e cosi' i trap del gioco che seguono). */
        while (g_rte_pending) {
            g_rte_pending = 0;
            uint32_t dove = g_cpu.PC & 0xFFFFFFu;
            if (dove < S_GIOCO_DA || dove >= S_GIOCO_A) break;
            call_by_address(dove);
        }
        return;
    }
    case 0xC6: {                                               /* AllocMem(D0 byte, D1 requisiti) */
        uint32_t a = heap_alloca(g_cpu.D[0]);
        if (a && (g_cpu.D[1] & 0x10000u)) memset(g_amiga_mem + a, 0, (g_cpu.D[0] + 7u) & ~7u);
        registra("exec", lvo, "AllocMem");
        risultato(a);
        return;
    }
    case 0xD2:                                                 /* FreeMem(A1, D0) */
        heap_libera(g_cpu.A[1]);
        registra("exec", lvo, "FreeMem");
        risultato(0);
        return;
    case 0xD8:                                                 /* AvailMem(D1) */
        risultato(heap_liberi());
        return;
    case 0x126:                                                /* FindTask(A1) */
        risultato(g_cpu.A[1] ? 0 : S_TASK);
        registra("exec", lvo, "FindTask");
        return;
    case 0x12C: registra("exec", lvo, "SetTaskPri"); risultato(0); return;
    case 0x132: case 0x138: {                                   /* SetSignal(D0, D1) */
        uint32_t vecchio = 0;
        registra("exec", lvo, "SetSignal");
        risultato(vecchio);
        return;
    }
    case 0x13E: registra("exec", lvo, "Wait"); risultato(0); return;
    case 0x144: registra("exec", lvo, "Signal"); risultato(0); return;
    case 0x14A: {                                              /* AllocSignal(D0) */
        int s = s_segnali++;
        registra("exec", lvo, "AllocSignal");
        risultato(s < 31 ? (uint32_t)s : 0xFFFFFFFFu);
        return;
    }
    case 0x150: registra("exec", lvo, "FreeSignal"); risultato(0); return;
    case 0x156: registra("exec", lvo, "AllocPort"); risultato(S_PORT); return;
    case 0x15C: registra("exec", lvo, "FreePort"); risultato(0); return;
    case 0x162: registra("exec", lvo, "WaitPort"); risultato(S_PORT); return;
    case 0x168: registra("exec", lvo, "GetMsg"); risultato(0); return;
    case 0x16E: registra("exec", lvo, "PutMsg"); risultato(0); return;
    case 0x174: registra("exec", lvo, "ReplyMsg"); risultato(0); return;
    case 0x17A: registra("exec", lvo, "FindPort"); risultato(strcmp((char *)&nome, "") ? 0 : 0); return;
    case 0x180: registra("exec", lvo, "AddPort"); risultato(0); return;
    case 0x186: registra("exec", lvo, "RemPort"); risultato(0); return;
    case 0x228: case 0x198: {                                   /* OpenLibrary(A1 nome) / OldOpenLibrary */
        leggi_stringa(g_cpu.A[1], nome, sizeof nome);
        if (lionheart_verboso()) fprintf(stderr, "[lionheart os] OpenLibrary(\"%s\")\n", nome);
        uint32_t b = !strcmp(nome, "dos.library") ? S_DOS : !strcmp(nome, "graphics.library") ? S_GFX
                   : !strcmp(nome, "intuition.library") ? S_INTUI : !strcmp(nome, "exec.library") ? S_EXEC
                   : !strcmp(nome, "audio.device") ? S_AUDIO : 0;
        if (!b) fprintf(stderr, "[lionheart os] OpenLibrary(\"%s\"): non c'e'\n", nome);
        registra("exec", lvo, "OpenLibrary");
        risultato(b);
        return;
    }
    case 0x19E:                                                /* CloseLibrary */
        registra("exec", lvo, "CloseLibrary"); risultato(0); return;
    case 0x1A4:                                                /* AddDevice */
    case 0x1AA:                                                /* RemDevice */
        registra("exec", lvo, "AddDevice/RemDevice"); risultato(0); return;
    case 0x1B0: registra("exec", lvo, "AddDevice"); risultato(0); return;
    case 0x1B6: registra("exec", lvo, "RemDevice"); risultato(0); return;
    case 0x1BC: {                                              /* OpenDevice(A0 nome, D0 unita', A1 io, D1) */
        leggi_stringa(g_cpu.A[0], nome, sizeof nome);
        uint32_t io = g_cpu.A[1];
        int track = !strcmp(nome, "trackdisk.device") && g_cpu.D[0] == 0;
        if (s_log < 0) s_log = getenv("LIONHEART_LOG_OS") != NULL;
        if (s_log || !track) fprintf(stderr, "[lionheart os] OpenDevice(\"%s\", unita' %u)\n", nome, g_cpu.D[0]);
        if (track) {
            m68k_write32(io + 0x14u, S_TRACK);                  /* io_Device */
            m68k_write32(io + 0x18u, 1);                        /* io_Unit */
        }
        m68k_write8(io + 0x1Fu, track ? 0 : 0xFF);              /* io_Error */
        risultato(track ? 0 : 0xFFFFFFFFu);
        return;
    }
    case 0x1C2: registra("exec", lvo, "CloseDevice"); risultato(0); return;
    case 0x1C8:                                                /* DoIO(A1 io) */
    case 0x1CE:                                                /* SendIO(A1 io): qui finisce subito */
        esegui_io(g_cpu.A[1], lvo == 0x1C8);
        risultato(0);
        return;
    case 0x1D4: risultato(g_cpu.A[1]); return;                  /* CheckIO: finito */
    case 0x1DA: risultato(0); return;                           /* WaitIO */
    case 0x1E0: risultato(0); return;                           /* AbortIO */
    }
    registra("exec", lvo, NULL);
    risultato(0);
}

/* ------------------------------------------------------------ dos */

static uint32_t s_lock = 0x7800;      /* FileLock finti (BPTR) */
static int s_lasciato;               /* etichetta per il compilatore */

static void dos(uint32_t lvo) {
    char nome[128];
    switch (lvo) {
    case 0x1E: {                                               /* Open(D1 nome, D2 modo) */
        leggi_stringa(g_cpu.D[1], nome, sizeof nome);
        uint32_t h = file_nuovo(nome);
        registra("dos", lvo, "Open");
        if (s_log > 0) fprintf(stderr, "[lionheart os] Open(\"%s\") = %u\n", nome, h);
        if (!h) fprintf(stderr, "[lionheart os] Open(\"%s\"): non trovato\n", nome);
        risultato((uint32_t)h);
        return;
    }
    case 0x24: {                                               /* Close(D1) */
        uint32_t h = g_cpu.D[1];
        if (h >= 1 && h <= MAX_FILE && s_file[h - 1].usato) {
            s_file[h - 1].usato = 0;
        }
        registra("dos", lvo, "Close");
        risultato(0);
        return;
    }
    case 0x2A: {                                               /* Read(D1, D2 buf, D3 byte) */
        uint32_t h = g_cpu.D[1], b = g_cpu.D[2], n = g_cpu.D[3];
        uint32_t letti = file_leggi(h, b, n);
        if (s_log > 0) fprintf(stderr, "[lionheart os] Read(%u, $%06X, %u) -> %u\n", h, b, n, letti);
        risultato(letti);
        return;
    }
    case 0x30: {                                               /* Write(D1, D2, D3) */
        registra("dos", lvo, "Write");
        risultato(g_cpu.D[3]);
        return;
    }
    case 0x36: {                                               /* Input */
        risultato(0);
        return;
    }
    case 0x3C: {                                               /* Output */
        risultato(0);
        return;
    }
    case 0x42: {                                               /* Seek(D1, D2 pos, D3 modo) */
        uint32_t h = g_cpu.D[1];
        if (h < 1 || h > MAX_FILE || !s_file[h - 1].usato) { risultato(0xFFFFFFFFu); return; }
        int32_t d = (int32_t)g_cpu.D[2], modo = (int32_t)g_cpu.D[3];
        file_t *f = &s_file[h - 1];
        uint32_t prima = f->posizione;
        int64_t nuova = (int64_t)d + (modo < 0 ? 0 : modo > 0 ? f->lung : prima);
        if (nuova < 0 || nuova > f->lung) { risultato(0xFFFFFFFFu); return; }
        f->posizione = (uint32_t)nuova;
        risultato(prima);
        return;
    }
    case 0x48:                                                 /* Delete */
        registra("dos", lvo, "Delete"); risultato(0); return;
    case 0x4E:                                                 /* Rename */
        registra("dos", lvo, "Rename"); risultato(0); return;
    case 0x54: {                                               /* Lock(D1 nome, D2 modo) */
        leggi_stringa(g_cpu.D[1], nome, sizeof nome);
        uint32_t lun;
        int c = apri_file(nome, &lun) != NULL;
        registra("dos", lvo, "Lock");
        if (!c) { fprintf(stderr, "[lionheart os] Lock(\"%s\"): non trovato\n", nome); risultato(0); return; }
        risultato(s_lock >> 2);
        s_lock += 0x20;
        return;
    }
    case 0x5A:                                                 /* UnLock(D1) */
        registra("dos", lvo, "UnLock"); risultato(1); return;
    case 0x60:                                                 /* DupLock */
        registra("dos", lvo, "DupLock"); risultato(g_cpu.D[1]); return;
    case 0x66: {                                               /* Examine(D1, D2 fib) */
        uint32_t fib = g_cpu.D[2];
        registra("dos", lvo, "Examine");
        if (fib) {
            m68k_write32(fib + 0x04u, 0xFFFFFFFDu);             /* fib_DirEntryType: file */
            m68k_write32(fib + 0x7Cu, 0);                       /* fib_Size */
        }
        risultato(1);
        return;
    }
    case 0x6C:                                                 /* ExNext */
        registra("dos", lvo, "ExNext"); risultato(0); return;
    case 0x78:                                                 /* CreateDir */
    case 0x84:                                                 /* CurrentDir */
        registra("dos", lvo, "CreateDir/CurrentDir"); risultato(0); return;
    case 0x8A:                                                 /* IoErr */
        registra("dos", lvo, "IoErr"); risultato(0); return;
    case 0x96:                                                 /* CreateProc */
        registra("dos", lvo, "CreateProc"); risultato(0); return;
    case 0x9C: {                                               /* Exit(D0) */
        fprintf(stderr, "[lionheart os] Exit(%d): il gioco finisce\n", (int)g_cpu.D[0]);
        exit(0);
        return;
    }
    case 0xA2: registra("dos", lvo, "LoadSeg"); risultato(0); return;
    case 0xA8: registra("dos", lvo, "UnLoadSeg"); risultato(0); return;
    case 0xAE: registra("dos", lvo, "GetPacket"); risultato(0); return;
    case 0xBA: registra("dos", lvo, "DateStamp"); risultato(0); return;
    case 0xC6:                                                 /* Delay(D1) */
        registra("dos", lvo, "Delay");
        amiga_glue_salta_al_quadro();
        risultato(0);
        return;
    }
    registra("dos", lvo, NULL);
    risultato(0);
}

/* ------------------------------------------------------------ graphics */

static void grafica(uint32_t lvo) {
    switch (lvo) {
    case 0x10E:                                                /* WaitTOF */
        registra("graphics", lvo, "WaitTOF");
        amiga_glue_salta_al_quadro();
        risultato(0);
        return;
    case 0xDE: case 0xE4: case 0x1C8: case 0x1CE:                /* LoadView/WaitBlit/Own/DisownBlitter */
        registra("graphics", lvo, "LoadView/WaitBlit/Own/DisownBlitter");
        risultato(0);
        return;
    }
    registra("graphics", lvo, NULL);
    risultato(0);
}

/* ------------------------------------------------------------ intuition */

static void intuition(uint32_t lvo) {
    registra("intuition", lvo, NULL);
    risultato(0);
}

/* ------------------------------------------------------------ audio.device */

static void audio(uint32_t lvo) {
    registra("audio.device", lvo, NULL);
    risultato(0);
}

/* ------------------------------------------------------------ il livello 3
 * Se il gioco si serve di AddIntServer (INTB_VERTB) i nodi sono una lista; il vettore
 * del livello 3 (0x6C) punta a S_INT3, che qui chiama i gestori e fa l'RTE. */
#define MAX_SERVER 8
static struct { uint32_t codice, dati; int verticale; } s_server[MAX_SERVER];
static int s_n_server;

static void gestore_int3(void) {
    uint16_t req = m68k_read16(0xDFF01Eu);
    static uint32_t salva_d[8], salva_a[8];
    memcpy(salva_d, g_cpu.D, sizeof salva_d);
    memcpy(salva_a, g_cpu.A, sizeof salva_a);
    if (req & 0x20) {
        for (int i = 0; i < s_n_server; i++) {
            if (!s_server[i].verticale) continue;
            g_cpu.A[1] = s_server[i].dati;
            g_cpu.A[7] -= 4;
            m68k_write32(g_cpu.A[7], 0);
            uint32_t slot = g_cpu.A[7];
            call_by_address(s_server[i].codice);
            if (g_cpu.A[7] == slot) g_cpu.A[7] += 4;
        }
    }
    m68k_write16(0xDFF09Cu, req & 0x70);
    memcpy(g_cpu.D, salva_d, sizeof salva_d);
    memcpy(g_cpu.A, salva_a, sizeof salva_a);
    g_cpu.SR = m68k_read16(g_cpu.A[7]); g_cpu.A[7] += 2;
    g_cpu.PC = m68k_read32(g_cpu.A[7]); g_cpu.A[7] += 4;
    g_rte_pending = 1;
}

/* gli altri livelli (1, 2, 4, 5, 6): come i gestori di Exec senza server, spengono la
 * richiesta e fanno l'RTE.  Servono perche' il gioco, per caricare i file con il DOS,
 * rimette il vettore del livello 2 che aveva salvato all'avvio ($1028AC): senza
 * Exec vera era 0, e il primo interrupt della tastiera saltava a $000000. */
static void gestore_altro(int livello) {
    static const uint16_t bit[8] = { 0, 0x0007, 0x0008, 0x0070, 0x0780, 0x1800, 0x2000, 0 };
    if (livello == 2) (void)m68k_read8(0xBFED01u);         /* ICR della CIA-A: letto si azzera */
    if (livello == 6) (void)m68k_read8(0xBFDD00u);         /* ICR della CIA-B */
    m68k_write16(0xDFF09Cu, bit[livello]);
    g_cpu.SR = m68k_read16(g_cpu.A[7]); g_cpu.A[7] += 2;
    g_cpu.PC = m68k_read32(g_cpu.A[7]); g_cpu.A[7] += 4;
    g_rte_pending = 1;
}

static int livello_altro(uint32_t addr) {
    if (addr < S_INTX || addr >= S_INTX + 16u || (addr & 1)) return 0;
    int l = (int)(addr - S_INTX) / 2;
    return l >= 1 && l <= 6 && l != 3 ? l : 0;
}

/* ------------------------------------------------------------ smistamento */

/* e' un indirizzo delle librerie finte (senza eseguirlo) */
int lionheart_e_del_sistema(uint32_t addr) {
    addr &= 0xFFFFFFu;
    if (addr == S_INT3 || livello_altro(addr)) return 1;
    static const uint32_t basi[] = { S_EXEC, S_DOS, S_GFX, S_INTUI, S_AUDIO };
    for (int i = 0; i < 5; i++)
        if (addr < basi[i] && addr >= basi[i] - S_TABELLA) return 1;
    return 0;
}

int lionheart_sistema(uint32_t addr) {
    addr &= 0xFFFFFFu;
    if (addr == S_INT3) { gestore_int3(); return 1; }
    if (livello_altro(addr)) { gestore_altro(livello_altro(addr)); return 1; }
    static const struct { uint32_t base; const char *nome; } basi[] = {
        { S_EXEC, "exec" }, { S_DOS, "dos" }, { S_GFX, "graphics" },
        { S_INTUI, "intuition" }, { S_AUDIO, "audio.device" },
    };
    for (unsigned i = 0; i < sizeof basi / sizeof basi[0]; i++) {
        if (addr >= basi[i].base || addr < basi[i].base - S_TABELLA) continue;
        uint32_t lvo = basi[i].base - addr;
        switch (i) {
        case 0: exec(lvo); break;
        case 1: dos(lvo); break;
        case 2: grafica(lvo); break;
        case 3: intuition(lvo); break;
        case 4: audio(lvo); break;
        }
        return 1;
    }
    if (lionheart_verboso()) fprintf(stderr, "[lionheart os] chiamata a $%06X sconosciuta (A6=$%06X, ritorno $%06X)\n", addr, g_cpu.A[6],
            (uint32_t)m68k_read32(g_cpu.A[7]) & 0xFFFFFFu);
    return 0;
}

/* ------------------------------------------------------------ avvio */

/* una volta per quadro: per ora niente (in seguito stato, trucchi, 16:9) */
void lionheart_quadro(void) {
}

void lionheart_avvia(void) {
    /* le tabelle dei salti: ILLEGAL sotto ogni base */
    for (uint32_t a = S_EXEC; a <= S_AUDIO; a += 0x1000)
        for (uint32_t k = a - S_TABELLA; k < a; k += 2) m68k_write16(k, 0x4AFC);

    /* ExecBase: versione, ThisTask, MemList vuota, AttnFlags 68010|68020, 50 Hz */
    m68k_write32(4, S_EXEC);
    m68k_write16(S_EXEC + 0x14u, 40);
    m68k_write32(S_EXEC + 0x114u, S_TASK);
    m68k_write32(S_EXEC + 0x142u, S_MEMLIST + 4);
    m68k_write32(S_EXEC + 0x146u, S_MEMLIST);
    m68k_write16(S_EXEC + 0x128u, 0x0000);   /* AttnFlags: 68000 */
    m68k_write8(S_EXEC + 0x212u, 50);
    m68k_write8(S_EXEC + 0x213u, 50);

    /* MemList con un MemHeader di chip RAM (il gioco la cammina cercando MEMF_CHIP) */
    m68k_write32(S_EXEC + 0x142u, S_MEMLIST);
    m68k_write32(S_EXEC + 0x146u, S_MEMLIST);
    {
        uint32_t nodo = S_MEMLIST + 0x20;
        m68k_write32(S_MEMLIST + 0x00u, nodo);          /* lh_Head -> nodo */
        m68k_write32(S_MEMLIST + 0x04u, 0);             /* lh_Tail */
        m68k_write32(S_MEMLIST + 0x08u, nodo);          /* lh_TailPred */
        m68k_write32(nodo + 0x00u, S_MEMLIST + 0x04u);  /* ln_Succ = &lh_Tail (fine lista) */
        m68k_write32(nodo + 0x04u, S_MEMLIST);          /* ln_Pred = &lh_Head */
        m68k_write8(nodo + 0x08u, 10);                  /* ln_Type = NT_MEMORY */
        m68k_write8(nodo + 0x09u, 0);                   /* ln_Pri */
        m68k_write32(nodo + 0x0Au, nodo + 0x30u);       /* ln_Name */
        const char *nome = "chip memory";
        for (int i = 0; i < 12; i++) m68k_write8(nodo + 0x30u + (uint32_t)i, (uint8_t)nome[i]);
        m68k_write16(nodo + 0x0Eu, 0x0002);             /* mh_Attributes = MEMF_CHIP */
        m68k_write32(nodo + 0x10u, 0);                  /* mh_First */
        m68k_write32(nodo + 0x14u, S_HEAP);             /* mh_Lower */
        m68k_write32(nodo + 0x18u, S_HEAP_FINE);        /* mh_Upper */
        m68k_write32(nodo + 0x1Cu, S_HEAP_FINE - S_HEAP);  /* mh_Free */
    }

    /* le basi delle librerie */
    static const uint32_t basi[] = { S_DOS, S_GFX, S_INTUI, S_AUDIO };
    for (int i = 0; i < 4; i++) m68k_write16(basi[i] + 0x14u, 40);

    /* il livello 3 del sistema */
    m68k_write32(0x6Cu, S_INT3);
    for (int l = 1; l <= 6; l++)
        if (l != 3) m68k_write32(0x60u + (uint32_t)l * 4u, S_INTX + (uint32_t)l * 2u);
    m68k_write16(0xDFF09Au, 0xC020);                       /* VBlank acceso */
    if (lionheart_verboso()) fprintf(stderr, "[lionheart] sistema finto pronto (ExecBase $%06X)\n", S_EXEC);
}
