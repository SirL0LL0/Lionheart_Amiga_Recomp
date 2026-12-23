/* amiga_ingressi.c - tastiera e joypad del PC verso l'Amiga.
 *
 * Ogni azione (amiga_ingressi.h) ha un tasto e un pulsante/asse del joypad, scelti nella pagina
 * Controller del launcher.  Zool legge il joystick e, sul titolo, lo Spazio (azione Opzioni): i tasti
 * associati arrivano all'Amiga solo come azioni.  Lo stick analogico sinistro vale come joystick digitale. */
#include <string.h>
#include "amiga_ingressi.h"
#include "amiga_hw.h"

/* codifica dei pulsanti del joypad come recomp_launcher.h */
#define PAD_BOTTONE(c)        (1 + (c))
#define PAD_E_BOTTONE(v)      ((v) > 0 && (v) < 100)
#define PAD_E_ASSE(v)         ((v) >= 100 && (v) < 1000)
#define PAD_CODICE_BOTTONE(v) ((v) - 1)
#define PAD_CODICE_ASSE(v)    (((v) - 100) / 2)
#define PAD_ASSE_POSITIVO(v)  (((v) - 100) & 1)

static amiga_associazioni_t s_ass;
static SDL_GameController *s_pad[4];
static int s_tasto_giu[AZ_NUMERO];
static int s_era_giu[AZ_NUMERO];
static int s_aspetta_rilascio[AZ_NUMERO];    /* premuto alla chiusura del menu: non conta finche' non si rilascia */
static int s_resto_x, s_resto_y;
int g_amiga_pad_analogico;
int (*g_amiga_filtro_salto)(int premuto, int su, int *orizzontale);
int g_amiga_salto_pulsante2;
int (*g_amiga_in_gioco)(void);
int g_amiga_azione[AZ_NUMERO];           /* le azioni premute nell'ultimo quadro (CD32: i pulsanti del joypad) */
int g_amiga_nel_menu;
static int s_zona;

/* -32768..32767 -> 0..255 */
static int a_pot(long v) {
    long p = 128 + v / 256;
    return p < 0 ? 0 : p > 255 ? 255 : (int)p;
}

/* codici tastiera Amiga per le azioni che sono tasti: le opzioni del titolo, Spazio */
static const int s_codice_amiga[AZ_NUMERO] = { [AZ_OPZIONI] = 0x40 };

/* i tasti associati non vanno anche alla tastiera Amiga: ci arrivano solo come azioni */
static int tasto_del_gioco(int scancode, int giu) { (void)scancode; (void)giu; return 0; }

void amiga_ingressi_default(amiga_associazioni_t *a) {
    /* frecce (su salta), Ctrl fuoco, Alt salto, Spazio opzioni; joypad: croce, A fuoco, B (il secondo)
     * salto, Select opzioni */
    static const int tasti[AZ_NUMERO] = {
        SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
        SDL_SCANCODE_LCTRL, SDL_SCANCODE_LALT, SDL_SCANCODE_SPACE,
    };
    static const int pad[AZ_NUMERO] = {
        [AZ_SU] = PAD_BOTTONE(SDL_CONTROLLER_BUTTON_DPAD_UP), [AZ_GIU] = PAD_BOTTONE(SDL_CONTROLLER_BUTTON_DPAD_DOWN),
        [AZ_SINISTRA] = PAD_BOTTONE(SDL_CONTROLLER_BUTTON_DPAD_LEFT), [AZ_DESTRA] = PAD_BOTTONE(SDL_CONTROLLER_BUTTON_DPAD_RIGHT),
        [AZ_FUOCO] = PAD_BOTTONE(SDL_CONTROLLER_BUTTON_A),
        [AZ_SALTO] = PAD_BOTTONE(SDL_CONTROLLER_BUTTON_B),
        [AZ_OPZIONI] = PAD_BOTTONE(SDL_CONTROLLER_BUTTON_BACK),
    };
    memcpy(a->tasto, tasti, sizeof tasti);
    memcpy(a->pad, pad, sizeof pad);
}

void amiga_ingressi_imposta(const amiga_associazioni_t *a) { s_ass = *a; }
void amiga_ingressi_zona(int percento) { s_zona = percento; }

/* la levetta oltre la zona morta, riportata su tutta la scala */
static int fuori_zona(int v) {
    int z = s_zona * 32767 / 100, a = v < 0 ? -v : v;
    if (a > 32767) a = 32767;
    if (a <= z) return 0;
    a = (int)((long)(a - z) * 32767 / (32767 - z));
    return v < 0 ? -a : a;
}

static void apri_pad(int indice) {
    if (!SDL_IsGameController(indice)) return;
    for (int i = 0; i < 4; i++)
        if (!s_pad[i]) { s_pad[i] = SDL_GameControllerOpen(indice); return; }
}

int amiga_ingressi_evento(const SDL_Event *ev) {
    switch (ev->type) {
    case SDL_CONTROLLERDEVICEADDED:
        apri_pad(ev->cdevice.which);
        return 1;
    case SDL_CONTROLLERDEVICEREMOVED:
        for (int i = 0; i < 4; i++)
            if (s_pad[i] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(s_pad[i])) == ev->cdevice.which) {
                SDL_GameControllerClose(s_pad[i]);
                s_pad[i] = NULL;
            }
        return 1;
    case SDL_KEYDOWN: case SDL_KEYUP: {
        int usato = 0;
        for (int i = 0; i < AZ_NUMERO; i++)
            if (s_ass.tasto[i] && s_ass.tasto[i] == (int)ev->key.keysym.scancode) {
                s_tasto_giu[i] = ev->type == SDL_KEYDOWN;
                if (!tasto_del_gioco(ev->key.keysym.scancode, ev->type == SDL_KEYDOWN)) usato = 1;
            }
        return usato;
    }
    }
    return 0;
}

int amiga_ingressi_azione(const SDL_Event *ev) {
    if (ev->type == SDL_KEYDOWN) {
        for (int i = 0; i < AZ_NUMERO; i++)
            if (s_ass.tasto[i] && s_ass.tasto[i] == (int)ev->key.keysym.scancode) return i;
    } else if (ev->type == SDL_CONTROLLERBUTTONDOWN) {
        for (int i = 0; i < AZ_NUMERO; i++)
            if (PAD_E_BOTTONE(s_ass.pad[i]) && PAD_CODICE_BOTTONE(s_ass.pad[i]) == ev->cbutton.button) return i;
    } else if (ev->type == SDL_CONTROLLERAXISMOTION && ev->caxis.axis < SDL_CONTROLLER_AXIS_MAX) {
        /* grilletti e levette: conta solo il passaggio oltre la soglia */
        static int verso[SDL_CONTROLLER_AXIS_MAX];
        int ora = ev->caxis.value > 16000 ? 1 : ev->caxis.value < -16000 ? -1 : 0, prima = verso[ev->caxis.axis];
        verso[ev->caxis.axis] = ora;
        if (!ora || ora == prima) return -1;
        for (int i = 0; i < AZ_NUMERO; i++)
            if (PAD_E_ASSE(s_ass.pad[i]) && PAD_CODICE_ASSE(s_ass.pad[i]) == ev->caxis.axis &&
                PAD_ASSE_POSITIVO(s_ass.pad[i]) == (ora > 0)) return i;
    }
    return -1;
}

static int pad_attivo(int v) {
    for (int i = 0; i < 4; i++) {
        if (!s_pad[i]) continue;
        if (PAD_E_BOTTONE(v) && SDL_GameControllerGetButton(s_pad[i], (SDL_GameControllerButton)PAD_CODICE_BOTTONE(v)))
            return 1;
        if (PAD_E_ASSE(v)) {
            int x = SDL_GameControllerGetAxis(s_pad[i], (SDL_GameControllerAxis)PAD_CODICE_ASSE(v));
            if (PAD_ASSE_POSITIVO(v) ? x > 16000 : x < -16000) return 1;
        }
    }
    return 0;
}

/* il menu si e' chiuso: il pulsante (o il tasto) che l'ha chiuso e' ancora giu', e il gioco non deve
 * vederlo (col Salto su A, Zool salterebbe).  I tasti premuti nel menu non sono passati di qui. */
void amiga_ingressi_dopo_menu(void) {
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    for (int i = 0; i < AZ_NUMERO; i++) {
        s_tasto_giu[i] = s_ass.tasto[i] > 0 && s_ass.tasto[i] < SDL_NUM_SCANCODES && k[s_ass.tasto[i]];
        s_aspetta_rilascio[i] = s_tasto_giu[i] || (s_ass.pad[i] && pad_attivo(s_ass.pad[i]));
    }
}

void amiga_ingressi_quadro(amiga_stato_ingressi_t *st, int sensibilita) {
    int giu[AZ_NUMERO];
    for (int i = 0; i < AZ_NUMERO; i++) {
        giu[i] = s_tasto_giu[i] || (s_ass.pad[i] && pad_attivo(s_ass.pad[i]));
        if (s_aspetta_rilascio[i]) {
            if (!giu[i]) s_aspetta_rilascio[i] = 0;
            giu[i] = 0;
        }
        if (s_codice_amiga[i] && giu[i] != s_era_giu[i])
            amiga_hw_tasto((uint8_t)s_codice_amiga[i], !giu[i]);
        s_era_giu[i] = giu[i];
    }
    for (int i = 0; i < AZ_NUMERO; i++) g_amiga_azione[i] = giu[i];
    /* il salto su un pulsante del joypad: il "su" del joypad (croce e levetta) non salta piu'
     * (si corre senza saltare per sbaglio); quello della tastiera resta */
    int su_pad_spento = !g_amiga_salto_pulsante2 && s_ass.pad[AZ_SALTO] != 0 && (!g_amiga_in_gioco || g_amiga_in_gioco());
    if (su_pad_spento) giu[AZ_SU] = s_tasto_giu[AZ_SU];
    int salto = giu[AZ_SALTO], verso = 0;
    if (g_amiga_filtro_salto) salto = g_amiga_filtro_salto(salto, giu[AZ_SU], &verso);
    st->fuoco2 = g_amiga_salto_pulsante2 ? salto : 0;
    if (g_amiga_salto_pulsante2) salto = 0;
    st->su = giu[AZ_SU] || salto; st->giu = giu[AZ_GIU];
    st->sx = giu[AZ_SINISTRA]; st->dx = giu[AZ_DESTRA];
    if (verso == 2) st->sx = 0;                              /* attaccato a destra: la sinistra non stacca */
    else if (verso == -2) st->dx = 0;
    else if (verso) { st->sx = verso < 0; st->dx = verso > 0; }   /* la direzione del salto prevale */
    st->fuoco = giu[AZ_FUOCO];
    st->mouse_sx = st->mouse_dx = 0;
    /* stick sinistro -> puntatore: oltre la zona morta, fino a ~6 pixel per quadro
     * a sensibilita' 100 (risposta quadratica, per la precisione nei menu) */
    st->mdx = st->mdy = 0;
    st->pot_x = st->pot_y = 128;
    for (int i = 0; i < 4; i++) {
        if (!s_pad[i]) continue;
        int ax = fuori_zona(SDL_GameControllerGetAxis(s_pad[i], SDL_CONTROLLER_AXIS_LEFTX));
        int ay = fuori_zona(SDL_GameControllerGetAxis(s_pad[i], SDL_CONTROLLER_AXIS_LEFTY));
        int gas = SDL_GameControllerGetAxis(s_pad[i], SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
        int freno = SDL_GameControllerGetAxis(s_pad[i], SDL_CONTROLLER_AXIS_TRIGGERLEFT);
        st->pot_x = a_pot(ax);
        st->pot_y = a_pot((long)gas - freno - ay);
        if (!g_amiga_pad_analogico) {
            if (ay < -16000 && !su_pad_spento) st->su = 1;
            if (ay > 16000) st->giu = 1;
            if (ax < -16000) st->sx = 1;
            if (ax > 16000) st->dx = 1;
        }
        long vx = 0, vy = 0;
        vx = (long)ax * (ax < 0 ? -ax : ax) / 32767;
        vy = (long)ay * (ay < 0 ? -ay : ay) / 32767;
        /* unita': 1/100 di pixel per punto di sensibilita' */
        s_resto_x += (int)(vx * 6 * sensibilita / 32767);
        s_resto_y += (int)(vy * 6 * sensibilita / 32767);
        st->mdx += s_resto_x / 100; s_resto_x %= 100;
        st->mdy += s_resto_y / 100; s_resto_y %= 100;
        break;                                   /* il primo joypad muove il puntatore */
    }
    if (g_amiga_pad_analogico) {
        if (st->su) st->pot_y = 255;
        if (st->giu) st->pot_y = 0;
        if (st->sx) st->pot_x = 0;
        if (st->dx) st->pot_x = 255;
        /* i pulsanti del joystick analogico il gioco li legge su JOY1DAT (destra e sinistra) */
        st->su = st->giu = st->sx = 0;
        st->dx = st->fuoco;
    }
}
