/* amiga_stato.c — savestate (vedi amiga_stato.h).  File saves/stato_<slot>.sav accanto all'eseguibile. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "genesis_runtime.h"
#include "amiga_hw.h"
#include "amiga_menu.h"
#include "amiga_stato.h"
#include "amiga_codice.h"
#include <SDL.h>
#include <direct.h>

#define FIRMA    "AMIGASTA"
#define VERSIONE 1u

void (*g_amiga_stato_gioco)(amiga_stato_t *s);
int (*g_amiga_stato_possibile)(void);
void (*g_amiga_stato_caricato)(void);
int g_amiga_stato_slot = 1;
static int s_richiesta;

void amiga_stato_blocco(amiga_stato_t *s, void *dati, size_t n) {
    if (s->carica) {
        if (s->n + n > s->cap) { s->errore = 1; return; }
        memcpy(dati, s->p + s->n, n);
    } else {
        if (s->n + n > s->cap) {
            size_t c = s->cap ? s->cap : 1u << 20;
            while (c < s->n + n) c *= 2;
            uint8_t *p = realloc(s->p, c);
            if (!p) { s->errore = 1; return; }
            s->p = p; s->cap = c;
        }
        memcpy(s->p + s->n, dati, n);
    }
    s->n += n;
}

/* tutte le parti, nello stesso ordine salvando e caricando */
static void tutto(amiga_stato_t *s) {
    amiga_stato_blocco(s, g_amiga_mem, g_amiga_mem_size);
    AMIGA_STATO_VAR(s, g_cpu);
    amiga_glue_stato_dati(s);
    amiga_hw_stato_dati(s);
    amiga_cia_stato_dati(s);
    amiga_paula_stato_dati(s);
    if (g_amiga_stato_gioco) g_amiga_stato_gioco(s);
}

typedef struct {
    char firma[8];
    uint32_t versione, mem, a7, dati;
} testa_t;

/* un file del port: in una sottocartella accanto all'eseguibile (portatile), che si crea se manca */
void amiga_percorso(char *b, size_t n, const char *sotto, const char *file) {
    static char base[1024];
    if (!base[0]) {
        char *p = SDL_GetBasePath();
        snprintf(base, sizeof base, "%s", p ? p : ".\\");
        if (p) SDL_free(p);
    }
    snprintf(b, n, "%s%s\\", base, sotto);
    _mkdir(b);
    snprintf(b, n, "%s%s\\%s", base, sotto, file);
}

/* stato_<slot>.sav; le versioni aggiunte dopo (amiga_codice.h: ecs, cd32us) col nome nel file, perche' uno stato
 * dell'una non si carichi nell'altra (stessa memoria e stessa pila: il CD32 europeo e l'americano) */
static void nome_file(char *b, size_t n) {
    char cartella[1100];                       /* saves/ accanto all'eseguibile, non nella cartella di lavoro */
    amiga_percorso(cartella, sizeof cartella, "saves", "");
    const char *v = g_amiga_codice ? g_amiga_codice->nome : "";
    if (!strcmp(v, "ecs") || !strcmp(v, "cd32us")) snprintf(b, n, "%sstato_%s_%d.sav", cartella, v, g_amiga_stato_slot);
    else snprintf(b, n, "%sstato_%d.sav", cartella, g_amiga_stato_slot);
}

static void avviso(const char *fmt, int slot) {
    char t[64];
    snprintf(t, sizeof t, fmt, slot);
    amiga_menu_avviso(t);
    fprintf(stderr, "[stato] %s\n", t);
}

static void salva(void) {
    amiga_stato_t s = { 0 };
    tutto(&s);
    char nome[1100];
    nome_file(nome, sizeof nome);
    testa_t t = { FIRMA, VERSIONE, g_amiga_mem_size, g_cpu.A[7], (uint32_t)s.n };
    memcpy(t.firma, FIRMA, 8);
    FILE *f = s.errore ? NULL : fopen(nome, "wb");
    int ok = f && fwrite(&t, sizeof t, 1, f) == 1 && fwrite(s.p, 1, s.n, f) == s.n;
    if (f && fclose(f) != 0) ok = 0;
    free(s.p);
    avviso(ok ? TT("Stato %d salvato", "State %d saved") : TT("Stato %d: non riesco a scriverlo", "State %d: cannot write it"), g_amiga_stato_slot);
}

static void carica(void) {
    char nome[1100];
    nome_file(nome, sizeof nome);
    FILE *f = fopen(nome, "rb");
    if (!f) { avviso(TT("Stato %d: vuoto", "State %d: empty"), g_amiga_stato_slot); return; }
    testa_t t;
    amiga_stato_t s = { 0 };
    int ok = fread(&t, sizeof t, 1, f) == 1 && !memcmp(t.firma, FIRMA, 8) && t.versione == VERSIONE &&
             t.mem == g_amiga_mem_size;
    if (ok) {
        s.p = malloc(t.dati ? t.dati : 1);
        s.cap = t.dati;
        ok = s.p && fread(s.p, 1, t.dati, f) == t.dati;
    }
    fclose(f);
    /* la stessa grandezza di un salvataggio fatto adesso (stesso eseguibile, stesse parti) */
    if (ok) {
        amiga_stato_t prova = { 0 };
        tutto(&prova);
        ok = !prova.errore && prova.n == t.dati;
        free(prova.p);
    }
    if (!ok) { free(s.p); avviso(TT("Stato %d: file di un'altra versione", "State %d: made by another version"), g_amiga_stato_slot); return; }
    if (t.a7 != g_cpu.A[7]) { free(s.p); avviso(TT("Stato %d: non si carica in questo punto", "State %d: cannot be loaded here"), g_amiga_stato_slot); return; }
    s.carica = 1;
    tutto(&s);
    free(s.p);
    if (g_amiga_stato_caricato) g_amiga_stato_caricato();
    avviso(TT("Stato %d caricato", "State %d loaded"), g_amiga_stato_slot);
}

void amiga_stato_chiedi(int cosa) {
    if (g_amiga_stato_possibile && !g_amiga_stato_possibile()) {
        amiga_menu_avviso(TT("Stati: solo durante la partita", "Save states: only while playing"));
        return;
    }
    s_richiesta = cosa;
}

int amiga_stato_in_attesa(void) { return s_richiesta != AMIGA_STATO_NIENTE; }

void amiga_stato_esegui(void) {
    int r = s_richiesta;
    s_richiesta = AMIGA_STATO_NIENTE;
    if (r == AMIGA_STATO_SALVA) salva();
    else if (r == AMIGA_STATO_CARICA) carica();
}
