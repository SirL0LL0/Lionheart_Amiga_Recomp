/* lionheart_catene.c - le piattaforme appese a una catena (niente resti e niente salti di posizione) e le pietre da
 * spingere (non si perdono).
 *
 * Una piattaforma ($109BDA) e' un perno con i suoi pezzi (anelli e tavola) in fila a $32.  Alcune sono collegate ($10
 * della definizione, un anello di due o quattro) perche' oscillino a tempo: quando ne nasce una, il gioco fa ripartire
 * anche le altre ($1108A0).  Succede se ci si allontana quanto basta a cancellarne una sola e poi si torna, con l'altra
 * gia' in vista: la tavola saltava alla partenza, e del vecchio disegno si cancellava solo il perno.  E' cosi' anche
 * sull'Amiga; con lo zoom si vede di piu'.
 *
 * Una pietra ($10BF18) si spinge con la spada e fa da ponte sulla lava.  Un oggetto lontano sparisce, e rinasce quando la
 * sua partenza entra dal bordo dello schermo: se la pietra spostata spariva con la partenza ancora dentro non tornava, e
 * non si andava piu' avanti.
 *
 * Il boss del livello della lava ($10B85C) quando nasce toglie il fondale e cambia la musica: con la finestra piu' larga del
 * 16:9 e dello zoom nasceva mentre Valdyn era ancora sul pendio, lontano.  Per lui vale la finestra dell'originale. */
#include "genesis_runtime.h"
#include "lionheart_largo.h"
#include "lionheart_catene.h"

#define OGGETTI    0x110A3Au
#define OGGETTO    0x8Au
#define N_OGGETTI  32u
#define IN_USO     0x110A36u

/* segna da ridisegnare le caselle dove l'oggetto e' disegnato, come $1053D6 */
static void cancella_disegno(uint32_t a) {
    static const uint32_t LISTA[2] = { 0x11578Au, 0x1157D4u };          /* una per buffer */
    for (uint32_t k = 0; k < 2; k++) {
        uint32_t r = a + 0x72u + k * 0xCu, colonne = m68k_read32(r) >> 1, riga = m68k_read16(r + 4u), alto = m68k_read16(r + 6u);
        for (uint32_t i = riga; i < riga + alto && i < 16u; i++)
            m68k_write32(LISTA[k] + i * 4u, m68k_read32(LISTA[k] + i * 4u) | colonne);
    }
}

/* $110560: il gioco libera i posti dei pezzi (D0 = il primo) senza cancellarne il disegno */
static void pezzi_tolti(void) {
    uint32_t a = g_cpu.D[0] & 0xFFFFFFu;
    for (uint32_t n = 0; n < N_OGGETTI && a >= OGGETTI && a < OGGETTI + N_OGGETTI * OGGETTO; n++, a = m68k_read32(a + 0x32u) & 0xFFFFFFu)
        cancella_disegno(a);
}

static int fuori(uint32_t a) {                                          /* il confronto di $1109C0 */
    return (g_cpu.D[0] & 0xFFFFu) < m68k_read16(a + 0x28u) || (g_cpu.D[1] & 0xFFFFu) > m68k_read16(a + 0x12u) ||
           (g_cpu.D[3] & 0xFFFFu) < m68k_read16(a + 0x2Cu) || (g_cpu.D[4] & 0xFFFFu) > m68k_read16(a + 0x14u);
}

/* $1109C0: A5 (definizione A1) sta per essere cancellato se e' fuori dalla finestra D0-D4.  Le collegate restano finche'
 * una e' ancora dentro: spariscono e rinascono tutte insieme */
static void collegate(void) {
    uint32_t a5 = g_cpu.A[5] & 0xFFFFFFu, def = g_cpu.A[1] & 0xFFFFFFu, vivi = m68k_read32(IN_USO);
    if (!m68k_read32(def + 0x10u) || !fuori(a5)) return;
    uint32_t d = m68k_read32(def + 0x10u) & 0xFFFFFFu;
    for (int n = 0; n < 8 && d && d != def; n++, d = m68k_read32(d + 0x10u) & 0xFFFFFFu)
        for (uint32_t i = 0; i < N_OGGETTI; i++) {
            uint32_t a = OGGETTI + i * OGGETTO;
            if ((m68k_read32(a + 4u) & 0xFFFFFFu) != d || !(vivi >> (m68k_read8(a + 3u) & 31u) & 1u) || fuori(a)) continue;
            g_cpu.D[0] |= 0xFFFFu; g_cpu.D[1] &= 0xFFFF0000u;            /* dentro: resta */
            g_cpu.D[3] |= 0xFFFFu; g_cpu.D[4] &= 0xFFFF0000u;
            return;
        }
}

#define PIETRA     0x10BF18u                                 /* il gestore */
#define TIPO_PIETRA 0x3Bu                                    /* $C del tipo: la funzione di nascita, $10BEEC */

/* la partenza della definizione e' nella finestra dove si nasce ($110A0A: destra, sinistra, sotto, sopra)? */
static int partenza_dentro(uint32_t def) {
    return m68k_read16(0x110A0Au) >= m68k_read16(def + 8u) && m68k_read16(0x110A0Cu) <= m68k_read16(def + 0xCu) &&
           m68k_read16(0x110A0Eu) >= m68k_read16(def + 0xAu) && m68k_read16(0x110A10u) <= m68k_read16(def + 0xEu);
}

/* $1109C0: la pietra resta finche' la sua partenza e' vicina */
static void pietra_resta(void) {
    if (m68k_read32((g_cpu.A[5] & 0xFFFFFFu) + 8u) != PIETRA || !partenza_dentro(g_cpu.A[1] & 0xFFFFFFu)) return;
    g_cpu.D[0] |= 0xFFFFu; g_cpu.D[1] &= 0xFFFF0000u;
    g_cpu.D[3] |= 0xFFFFu; g_cpu.D[4] &= 0xFFFF0000u;
}

/* Alcune piattaforme sono spente finche' non le accende un oggetto invisibile, che lo fa una volta sola, appena entra in
 * scena e con la piattaforma ancora fuori dallo schermo ($106A3C).  Nel pozzo con l'acqua che sale ($11F3D8 accende
 * $11F3B4, 128 righe piu' su) bastava salire un attimo e ricadere: la piattaforma spariva perche' lontana, l'altro
 * restava, gia' usato, e risalendo non c'era piu' modo di proseguire.  Succede anche in 4:3 senza zoom.  Ora la
 * piattaforma resta finche' c'e' chi l'ha accesa; una gia' persa in un salvataggio si riaccende */
#define COMANDO    0x106A3Cu                                 /* il gestore; $54 = quante volte ancora */
#define PERNO      0x109A88u                                 /* la nascita di una piattaforma appesa */
#define SUBITO     0x0002u                                   /* bit di $16 del comando: accende anche dentro lo schermo */
static uint32_t nascita(uint32_t def) {
    uint32_t tipo = m68k_read32(def + 4u);
    if (tipo >= 0x3FFFE0u || tipo & 1u) return 0;
    uint32_t p = 0x109254u + m68k_read16(tipo + 0xCu) * 2u;
    return p + (uint32_t)(int32_t)(int16_t)m68k_read16(p);
}
/* il comando vivo, gia' usato, della piattaforma def (0: di una qualsiasi, a partire dal posto *i) */
static uint32_t comando_usato(uint32_t def, uint32_t *i) {
    uint32_t vivi = m68k_read32(IN_USO);
    for (; *i < N_OGGETTI; ++*i) {
        uint32_t a = OGGETTI + *i * OGGETTO;
        if (!(vivi >> (m68k_read8(a + 3u) & 31u) & 1u) || m68k_read32(a + 8u) != COMANDO || (int16_t)m68k_read16(a + 0x54u) > 0) continue;
        uint32_t d = m68k_read32(a + 4u) & 0x3FFFFEu, b = m68k_read32(d + 0x10u);
        if (m68k_read16(d + 0x18u) == 1 && b && b < 0x3FFFE0u && !(b & 1u) && (!def || b == def) && nascita(b) == PERNO) return a;
    }
    return 0;
}
static int viva(uint32_t def) {                              /* il bit $8000 della definizione qui non vale: chi e' acceso cosi' non lo mette */
    uint32_t vivi = m68k_read32(IN_USO);
    for (uint32_t a = OGGETTI; a < OGGETTI + N_OGGETTI * OGGETTO; a += OGGETTO)
        if (vivi >> (m68k_read8(a + 3u) & 31u) & 1u && m68k_read32(a + 4u) == def) return 1;
    return 0;
}
static void accesa_resta(void) {                             /* $1109C0 */
    uint32_t i = 0;
    if (!comando_usato(g_cpu.A[1] & 0xFFFFFFu, &i)) return;
    g_cpu.D[0] |= 0xFFFFu; g_cpu.D[1] &= 0xFFFF0000u;
    g_cpu.D[3] |= 0xFFFFu; g_cpu.D[4] &= 0xFFFF0000u;
}
static void accesa_persa(void) {                             /* $1106EE, a ogni giro */
    static uint32_t forzato;                                 /* il comando con SUBITO messo da qui */
    if (forzato) { m68k_write16(forzato + 0x16u, m68k_read16(forzato + 0x16u) & (uint16_t)~SUBITO); forzato = 0; }
    uint32_t i = 0, a = comando_usato(0, &i);
    for (; a; i++, a = comando_usato(0, &i)) {
        uint32_t d = m68k_read32(a + 4u) & 0x3FFFFEu;
        if (viva(m68k_read32(d + 0x10u))) continue;
        m68k_write16(a + 0x54u, 1); m68k_write16(a + 0x56u, 1);
        if (!(m68k_read16(d + 0x16u) & SUBITO)) { m68k_write16(d + 0x16u, m68k_read16(d + 0x16u) | SUBITO); forzato = d; }
        return;
    }
}

#define TIPO_BOSS  0x3Au                                     /* $10B85C */
#define SPENTA     0x0400u                                   /* bit di $16 della definizione: non nasce ($110706) */

/* il boss nasce solo nella finestra del 4:3 senza zoom; 1 = ci e' appena entrato, e deve nascere adesso */
static int boss_a_suo_tempo(uint32_t d) {
    int cx = m68k_read16(0x115512u) + (lionheart_largo_attivo() ? 32 : 0), cy = m68k_read16(0x110A2Au), stato = m68k_read16(d + 0x16u);
    if (stato & 0x8000) return 0;                            /* gia' nato */
    int dentro = m68k_read16(d + 8u) <= cx + 0x160 && m68k_read16(d + 0xCu) >= cx - 0x10 &&
                 m68k_read16(d + 0xAu) <= cy + 0xF0 && m68k_read16(d + 0xEu) >= cy - 0x10;
    m68k_write16(d + 0x16u, (uint16_t)(dentro ? stato & ~SPENTA : stato | SPENTA));
    return dentro && (stato & SPENTA);
}

/* $1106EE: D0, D1, D3, D4 = destra, sinistra, sotto e sopra della finestra dove si nasce; A1 = la prima lista di
 * definizioni, [[$110A2C]] la seconda.  Una pietra persa (salvataggi di prima, o Valdyn portato qui di colpo) con la
 * partenza gia' dentro non rinascerebbe: come all'inizio del livello, per questo giro nasce tutto ($110A22 = $FFFF) */
static void nascite(void) {
    uint32_t testa[2] = { g_cpu.A[1] & 0xFFFFFFu, m68k_read32(m68k_read32(0x110A2Cu) & 0xFFFFFFu) & 0xFFFFFFu };
    int tutti = m68k_read16(0x110A22u) == 0xFFFFu;           /* primo giro del livello: nasce gia' tutto */
    for (int l = 0; l < 2; l++) {
        uint32_t d = testa[l];
        for (int n = 0; n < 1000 && d && d < 0x3FFFE0u && !(d & 1u); n++, d = m68k_read32(d) & 0xFFFFFFu) {
            if (m68k_read16(d + 8u) > (g_cpu.D[0] & 0xFFFFu)) break;
            uint32_t tipo = m68k_read32(d + 4u);
            int quale = tipo < 0x3FFFE0u ? m68k_read16(tipo + 0xCu) : 0;
            if (quale == TIPO_BOSS && boss_a_suo_tempo(d)) { m68k_write16(0x110A22u, 0xFFFFu); return; }
            if (quale != TIPO_PIETRA || m68k_read16(d + 0x16u) & 0x8400u) continue;     /* nata, o spenta */
            if (tutti || m68k_read16(d + 0xCu) < (g_cpu.D[1] & 0xFFFFu) || m68k_read16(d + 0xAu) > (g_cpu.D[3] & 0xFFFFu) || m68k_read16(d + 0xEu) < (g_cpu.D[4] & 0xFFFFu)) continue;
            /* sta per nascere da sola, dal bordo ($110A22: sinistra, destra, sopra, sotto di prima)? */
            if (m68k_read16(d + 0xCu) < m68k_read16(0x110A22u) || m68k_read16(d + 8u) > m68k_read16(0x110A24u) ||
                m68k_read16(d + 0xEu) < m68k_read16(0x110A26u) || m68k_read16(d + 0xAu) > m68k_read16(0x110A28u)) continue;
            m68k_write16(0x110A22u, 0xFFFFu);
            return;
        }
    }
}

void lionheart_catene_aggancio(uint32_t pc) {
    if (pc == 0x110560u) pezzi_tolti();
    else if (pc == 0x1106EEu) { accesa_persa(); nascite(); }
    else if (pc == 0x1109C0u) { collegate(); pietra_resta(); accesa_resta(); }
}
