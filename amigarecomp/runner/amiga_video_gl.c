/* amiga_video_gl.c - presentazione in OpenGL: pixel netti o filtri CRT.
 *
 * Modelli di schermo, scelti a runtime con amiga_video_gl_modo():
 *   nitido     pixel netti; col filtro lineare (amiga_video_gl_filtro)
 *              ammorbiditi
 *   1084S      il monitor dell'Amiga: pixel ricostruiti in orizzontale
 *              (Lanczos), fascio gaussiano che si allarga sui colori chiari,
 *              maschera a fessure (slot mask) dei fosfori, un po' di alone,
 *              leggera curvatura e vignettatura
 *   Easymode   CRT piatto alla maniera di crt-easymode: Lanczos, fascio
 *              gaussiano, maschera a punti leggera, piu' luce
 *   Scanline   pixel netti con le righe vuote fra una riga e l'altra
 *   morbido    pixel netti ingranditi del multiplo intero e poi ammorbiditi
 *              solo sul bordo fra un pixel e l'altro (sharp-bilinear)
 *   xBR        xBR-lv2 di Hyllian (MIT): riconosce i bordi e li arrotonda
 *   FSR        AMD FidelityFX Super Resolution 1 (MIT): EASU ingrandisce
 *              seguendo i bordi, RCAS ridà nitidezza; due passaggi, il primo
 *              in una texture grande quanto l'uscita
 *   3D         il 3D a risoluzione piena: sfondo e facce del motore disegnati qui con 4
 *              campioni per pixel (amiga_scena_3d_t, game/f1gp_3d.c), sopra i pixel del gioco
 *              che non sono 3D (cruscotto, auto); il resto con xBR
 * xBR ed FSR vengono dai sorgenti GLSL di libretro/glsl-shaders (licenza MIT,
 * avvisi qui sotto), adattati a GLSL 1.20 e alle nostre uniform.
 * Si mostrano solo le righe che il gioco usa (la finestra video,
 * amiga_hw_altezza_visibile: 200 su 256 per Rock Star), il piu' grandi
 * possibile, con la forma del pixel scelta (amiga_video_gl_aspetto): PAL o
 * NTSC, cioe' come su un monitor 4:3 (AMIGA_PAR, AMIGA_PAR_NTSC: in NTSC le
 * 218 righe del quadro riempiono lo schermo), o quadrata. Con la scala intera
 * (predefinita) il fattore verticale e' intero, cosi' pixel e scanline
 * restano tutti uguali; senza, l'immagine riempie la finestra.
 * OpenGL 2.1 / GLSL 1.20: le funzioni degli shader si caricano con
 * SDL_GL_GetProcAddress, cosi' basta opengl32 senza altre librerie.
 * Se qualcosa non va, amiga_video_gl_init() restituisce 0 e il runner usa il
 * renderer SDL normale.
 */
#include "amiga_video_gl.h"
#include "amiga_menu.h"
#include "amiga_hw.h"
#include <SDL_opengl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static PFNGLCREATESHADERPROC          p_CreateShader;
static PFNGLSHADERSOURCEPROC          p_ShaderSource;
static PFNGLCOMPILESHADERPROC         p_CompileShader;
static PFNGLGETSHADERIVPROC           p_GetShaderiv;
static PFNGLGETSHADERINFOLOGPROC      p_GetShaderInfoLog;
static PFNGLCREATEPROGRAMPROC         p_CreateProgram;
static PFNGLATTACHSHADERPROC          p_AttachShader;
static PFNGLBINDATTRIBLOCATIONPROC    p_BindAttribLocation;
static PFNGLLINKPROGRAMPROC           p_LinkProgram;
static PFNGLGETPROGRAMIVPROC          p_GetProgramiv;
static PFNGLUSEPROGRAMPROC            p_UseProgram;
static PFNGLGETUNIFORMLOCATIONPROC    p_GetUniformLocation;
static PFNGLUNIFORM1IPROC             p_Uniform1i;
static PFNGLUNIFORM2FPROC             p_Uniform2f;
static PFNGLVERTEXATTRIBPOINTERPROC   p_VertexAttribPointer;
static PFNGLENABLEVERTEXATTRIBARRAYPROC p_EnableVertexAttribArray;
static PFNGLUNIFORM1FPROC             p_Uniform1f;
static PFNGLGENFRAMEBUFFERSPROC       p_GenFramebuffers;
static PFNGLBINDFRAMEBUFFERPROC       p_BindFramebuffer;
static PFNGLFRAMEBUFFERTEXTURE2DPROC  p_FramebufferTexture2D;
static PFNGLCHECKFRAMEBUFFERSTATUSPROC p_CheckFramebufferStatus;

static SDL_Window *s_win;
static SDL_GLContext s_ctx;
static GLuint s_tex, s_prog, s_prog_menu, s_tex_menu;
static const uint32_t *s_sopra_px;
static int s_sopra_w, s_sopra_h;
static GLint u_modo, u_src, u_out;
/* gli ingranditori: un programma ciascuno; FSR scrive prima in s_fbo */
static GLuint s_prog_morbido, s_prog_xbr, s_prog_easu, s_prog_rcas;
static GLuint s_fbo, s_tex_fbo;
static int s_fbo_w, s_fbo_h;
static int s_ultimo_w, s_ultimo_h;
/* il 3D a risoluzione piena */
static GLuint s_prog_tinta, s_prog_sopra, s_tex_sopra, s_prog_specchio, s_tex_specchio, s_prog_striscia, s_tex_striscia;
static const amiga_scena_3d_t *s_scena;
void (*g_amiga_prepara_scena)(void);
void amiga_video_gl_scena(const amiga_scena_3d_t *s) { s_scena = s; }
double g_amiga_campo = 4.0 / 3.0;
double amiga_video_gl_campo(int campo) {
    static const double r[AMIGA_CAMPI] = { 4.0 / 3.0, 16.0 / 10.0, 16.0 / 9.0, 64.0 / 27.0, 32.0 / 9.0 };
    return campo >= 0 && campo < AMIGA_CAMPI ? r[campo] : r[0];
}
const char *amiga_video_gl_nome_campo(int campo) {
    static const char *const n[AMIGA_CAMPI] = { "4:3", "16:10", "16:9", "21:9", "32:9" };
    return campo >= 0 && campo < AMIGA_CAMPI ? n[campo] : n[0];
}
static int s_modo, s_lineare;
static int s_righe = AMIGA_ALTEZZA;          /* righe della texture */
static int s_colonne = AMIGA_LARGHEZZA;
static int s_intera = 1, s_aspetto = ASPETTO_PAL;

void amiga_video_gl_scala_intera(int si) { s_intera = si != 0; }
void amiga_video_gl_aspetto(int aspetto) { s_aspetto = aspetto >= 0 && aspetto < AMIGA_ASPETTI ? aspetto : ASPETTO_PAL; }
double amiga_video_gl_par(int aspetto) {
    return aspetto == ASPETTO_QUADRATI ? 1.0 : aspetto == ASPETTO_NTSC ? AMIGA_PAR_NTSC : AMIGA_PAR;
}

const char *amiga_video_gl_nome(int modo) {
    const char *const nomi[AMIGA_SCHERMI] = { TT("nitido", "sharp"), "Commodore 1084S", "CRT Easymode",
                                                     "Scanline", TT("pixel morbidi", "smooth pixels"), "xBR", "AMD FSR 1",
                                                     TT("3D a risoluzione piena", "full resolution 3D") };
    return modo >= 0 && modo < AMIGA_SCHERMI ? nomi[modo] : nomi[0];
}

static const char *VS =
    "#version 120\n"
    "attribute vec2 pos;\n"
    "varying vec2 uv;\n"
    "void main() { uv = vec2(pos.x * 0.5 + 0.5, 0.5 - pos.y * 0.5); gl_Position = vec4(pos, 0.0, 1.0); }\n";

static const char *FS =
    "#version 120\n"
    "uniform sampler2D tex;\n"
    "uniform int modo;\n"
    "uniform vec2 src;\n"       /* 320 x righe usate */
    "uniform vec2 dst;\n"       /* pixel del rettangolo d'uscita */
    "varying vec2 uv;\n"
    "vec3 lin(vec3 c) { return pow(c, vec3(2.4)); }\n"
    /* una riga (centro yc, in texel) ricostruita in x con Lanczos a 4 punti */
    "float lanczos(float x) {\n"
    "    x = abs(x);\n"
    "    if (x < 0.0001) return 1.0;\n"
    "    if (x >= 2.0) return 0.0;\n"
    "    float p = 3.14159265 * x;\n"
    "    return 2.0 * sin(p) * sin(p * 0.5) / (p * p);\n"
    "}\n"
    "vec3 riga_lanczos(float yc, float x) {\n"
    "    yc = clamp(yc, 0.5, src.y - 0.5);\n"
    "    float xc = floor(x - 0.5) + 0.5, f = x - xc;\n"
    "    vec3 s = vec3(0.0); float w = 0.0;\n"
    "    for (int k = -1; k <= 2; k++) {\n"
    "        float wk = lanczos(f - float(k));\n"
    "        s += wk * lin(texture2D(tex, vec2(xc + float(k), yc) / src).rgb);\n"
    "        w += wk;\n"
    "    }\n"
    "    return max(s / w, vec3(0.0));\n"
    "}\n"
    "float fascio(float d, vec3 c, float stretto, float largo) {\n"   /* gaussiana, piu' larga sul chiaro */
    "    float l = max(max(c.r, c.g), c.b);\n"
    "    float s = mix(stretto, largo, l);\n"
    "    return exp(-0.5 * d * d / (s * s));\n"
    "}\n"
    "vec3 maschera(float forza) {\n"                                 /* 3 pixel: R, G, B */
    "    float m = mod(floor(gl_FragCoord.x), 3.0);\n"
    "    vec3 k = vec3(1.0 - forza);\n"
    "    if (m < 1.0) k.r = 1.0; else if (m < 2.0) k.g = 1.0; else k.b = 1.0;\n"
    "    return k;\n"
    "}\n"
    "vec3 fessure(float forza) {\n"                                  /* slot mask: triadi RGB sfalsate */
    "    float t = floor(gl_FragCoord.x / 3.0);\n"
    "    float r = mod(floor(gl_FragCoord.y) + mod(t, 2.0) * 2.0, 4.0);\n"
    "    return maschera(forza) * (r < 1.0 ? 0.80 : 1.0);\n"
    "}\n"
    "vec3 crt(vec2 p, float stretto, float largo) {\n"               /* le due righe vicine, col fascio */
    "    float y0 = floor(p.y - 0.5) + 0.5, fy = p.y - y0;\n"
    "    vec3 a = riga_lanczos(y0, p.x), b = riga_lanczos(y0 + 1.0, p.x);\n"
    "    return a * fascio(fy, a, stretto, largo) + b * fascio(1.0 - fy, b, stretto, largo);\n"
    "}\n"
    "void main() {\n"
    "    if (modo == 0) { gl_FragColor = texture2D(tex, uv); return; }\n"
    "    if (modo == 3) {\n"                                       /* pixel netti, righe vuote in mezzo */
    "        vec2 p = uv * src;\n"
    "        vec3 c = texture2D(tex, (floor(p) + 0.5) / src).rgb;\n"
    "        float w = 1.0 - 0.6 * smoothstep(0.55, 0.9, fract(p.y));\n"
    "        gl_FragColor = vec4(c * w * 1.12, 1.0);\n"
    "        return;\n"
    "    }\n"
    "    if (modo == 2) {\n"                                       /* Easymode */
    "        vec3 col = crt(uv * src, 0.27, 0.40) * maschera(0.30) * 1.40;\n"
    "        gl_FragColor = vec4(pow(col, vec3(1.0 / 2.2)), 1.0);\n"
    "        return;\n"
    "    }\n"
    /* Commodore 1084S */
    "    vec2 c = uv * 2.0 - 1.0;\n"                         /* curvatura leggera del tubo */
    "    c *= 1.0 + 0.018 * dot(c.yx, c.yx);\n"
    "    vec2 u = c * 0.5 + 0.5;\n"
    "    if (u.x < 0.0 || u.x > 1.0 || u.y < 0.0 || u.y > 1.0) { gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0); return; }\n"
    "    vec2 p = u * src;\n"
    "    vec3 col = crt(p, 0.30, 0.44);\n"
    "    vec3 alone = crt(p + vec2(1.5, 0.0), 0.5, 0.6) + crt(p - vec2(1.5, 0.0), 0.5, 0.6)\n"
    "               + crt(p + vec2(0.0, 1.0), 0.5, 0.6) + crt(p - vec2(0.0, 1.0), 0.5, 0.6);\n"
    "    col = col + alone * 0.035;\n"
    "    col *= fessure(0.35) * 1.45;\n"
    "    vec2 bordo = smoothstep(vec2(0.0), vec2(0.012, 0.016), u) * smoothstep(vec2(0.0), vec2(0.012, 0.016), 1.0 - u);\n"
    "    col *= bordo.x * bordo.y;\n"                         /* angoli arrotondati dal vetro */
    "    col *= 1.0 - 0.12 * pow(length(c * vec2(0.8, 1.0)), 3.0);\n"   /* vignettatura */
    "    gl_FragColor = vec4(pow(col, vec3(1.0 / 2.2)), 1.0);\n"
    "}\n";


/* il vertex shader degli ingranditori: uv come sopra (riga 0 in alto) o diritto (le texture
 * disegnate da noi, con la riga 0 in basso), e i vicini per xBR */
static const char *VS2 =
    "#version 120\n"
    "attribute vec2 pos;\n"
    "uniform vec2 src;\n"
    "uniform float diritto;\n"
    "varying vec2 uv;\n"
    "varying vec4 t1, t2, t3, t4, t5, t6, t7;\n"
    "void main() {\n"
    "    uv = vec2(pos.x * 0.5 + 0.5, diritto > 0.5 ? pos.y * 0.5 + 0.5 : 0.5 - pos.y * 0.5);\n"
    "    gl_Position = vec4(pos, 0.0, 1.0);\n"
    "    float dx = 1.0 / src.x, dy = 1.0 / src.y;\n"
    "    vec2 tc = uv * 1.00000001;\n"
    "    t1 = tc.xxxy + vec4(-dx, 0.0, dx, -2.0 * dy);\n"
    "    t2 = tc.xxxy + vec4(-dx, 0.0, dx, -dy);\n"
    "    t3 = tc.xxxy + vec4(-dx, 0.0, dx, 0.0);\n"
    "    t4 = tc.xxxy + vec4(-dx, 0.0, dx, dy);\n"
    "    t5 = tc.xxxy + vec4(-dx, 0.0, dx, 2.0 * dy);\n"
    "    t6 = tc.xyyy + vec4(-2.0 * dx, -dy, 0.0, dy);\n"
    "    t7 = tc.xyyy + vec4(2.0 * dx, -dy, 0.0, dy);\n"
    "}\n";

/* pixel netti ingranditi del multiplo intero, ammorbiditi solo sul bordo fra due pixel */
static const char *FS_MORBIDO =
    "#version 120\n"
    "uniform sampler2D tex;\n"
    "uniform vec2 src, dst;\n"
    "varying vec2 uv;\n"
    "void main() {\n"
    "    vec2 t = uv * src, fl = floor(t), fr = t - fl;\n"
    "    vec2 k = max(floor(dst / src), vec2(1.0));\n"
    "    vec2 r = 0.5 - 0.5 / k, c = fr - 0.5;\n"
    "    vec2 f = (c - clamp(c, -r, r)) * k + 0.5;\n"
    "    gl_FragColor = vec4(texture2D(tex, (fl + f) / src).rgb, 1.0);\n"
    "}\n";

/*
   Hyllian's xBR-lv2 Shader

   Copyright (C) 2011-2016 Hyllian - sergiogdb@gmail.com

   Permission is hereby granted, free of charge, to any person obtaining a copy
   of this software and associated documentation files (the "Software"), to deal
   in the Software without restriction, including without limitation the rights
   to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
   copies of the Software, and to permit persons to whom the Software is
   furnished to do so, subject to the following conditions:

   The above copyright notice and this permission notice shall be included in
   all copies or substantial portions of the Software.

   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
   IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
   FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
   AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
   LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
   OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
   THE SOFTWARE.

   Incorporates some of the ideas from SABR shader. Thanks to Joshua Street.

   Da libretro/glsl-shaders xbr/shaders/xbr-lv2.glsl: angoli CORNER_C con SMOOTH_TIPS, valori
   predefiniti dei parametri, small_details spento; la scala (larghezza del bordo sfumato) e'
   quella vera dell'uscita invece di 3.
*/
static const char *FS_XBR =
    "#version 120\n"
    "uniform sampler2D tex;\n"
    "uniform vec2 src, dst;\n"
    "varying vec2 uv;\n"
    "varying vec4 t1, t2, t3, t4, t5, t6, t7;\n"
    "const vec3 rgbw = vec3(14.352, 28.176, 5.472);\n"
    "const vec4 Ao = vec4(1.0, -1.0, -1.0, 1.0);\n"
    "const vec4 Bo = vec4(1.0, 1.0, -1.0, -1.0);\n"
    "const vec4 Co = vec4(1.5, 0.5, -0.5, 0.5);\n"
    "const vec4 Ax = vec4(1.0, -1.0, -1.0, 1.0);\n"
    "const vec4 Bx = vec4(0.5, 2.0, -0.5, -2.0);\n"
    "const vec4 Cx = vec4(1.0, 1.0, -0.5, 0.0);\n"
    "const vec4 Ay = vec4(1.0, -1.0, -1.0, 1.0);\n"
    "const vec4 By = vec4(2.0, 0.5, -2.0, -0.5);\n"
    "const vec4 Cy = vec4(2.0, 0.0, -1.0, 0.5);\n"
    "const vec4 Ci = vec4(0.25);\n"
    "vec4 df(vec4 A, vec4 B) { return abs(A - B); }\n"
    "vec4 diff(vec4 A, vec4 B) { return vec4(notEqual(A, B)); }\n"
    "vec4 eq(vec4 A, vec4 B) { return step(df(A, B), vec4(15.0)); }\n"
    "vec4 neq(vec4 A, vec4 B) { return vec4(1.0) - eq(A, B); }\n"
    "vec4 wd(vec4 a, vec4 b, vec4 c, vec4 d, vec4 e, vec4 f, vec4 g, vec4 h) {\n"
    "    return df(a, b) + df(a, c) + df(d, e) + df(d, f) + 4.0 * df(g, h);\n"
    "}\n"
    "float c_df(vec3 c1, vec3 c2) { vec3 d = abs(c1 - c2); return d.r + d.g + d.b; }\n"
    "void main() {\n"
    "    float scala = max(dst.y / src.y, 1.0);\n"
    "    vec4 delta = vec4(1.0 / scala);\n"
    "    vec4 delta_l = vec4(0.5 / scala, 1.0 / scala, 0.5 / scala, 1.0 / scala);\n"
    "    vec4 delta_u = delta_l.yxwz;\n"
    "    vec2 fp = fract(uv * src);\n"
    "    vec3 A1 = texture2D(tex, t1.xw).xyz, B1 = texture2D(tex, t1.yw).xyz, C1 = texture2D(tex, t1.zw).xyz;\n"
    "    vec3 A = texture2D(tex, t2.xw).xyz, B = texture2D(tex, t2.yw).xyz, C = texture2D(tex, t2.zw).xyz;\n"
    "    vec3 D = texture2D(tex, t3.xw).xyz, E = texture2D(tex, t3.yw).xyz, F = texture2D(tex, t3.zw).xyz;\n"
    "    vec3 G = texture2D(tex, t4.xw).xyz, H = texture2D(tex, t4.yw).xyz, I = texture2D(tex, t4.zw).xyz;\n"
    "    vec3 G5 = texture2D(tex, t5.xw).xyz, H5 = texture2D(tex, t5.yw).xyz, I5 = texture2D(tex, t5.zw).xyz;\n"
    "    vec3 A0 = texture2D(tex, t6.xy).xyz, D0 = texture2D(tex, t6.xz).xyz, G0 = texture2D(tex, t6.xw).xyz;\n"
    "    vec3 C4 = texture2D(tex, t7.xy).xyz, F4 = texture2D(tex, t7.xz).xyz, I4 = texture2D(tex, t7.xw).xyz;\n"
    "    vec4 b = vec4(dot(B, rgbw), dot(D, rgbw), dot(H, rgbw), dot(F, rgbw));\n"
    "    vec4 c = vec4(dot(C, rgbw), dot(A, rgbw), dot(G, rgbw), dot(I, rgbw));\n"
    "    vec4 d = b.yzwx, e = vec4(dot(E, rgbw)), f = b.wxyz, g = c.zwxy, h = b.zwxy, i = c.wxyz;\n"
    "    vec4 i4 = vec4(dot(I4, rgbw), dot(C1, rgbw), dot(A0, rgbw), dot(G5, rgbw));\n"
    "    vec4 i5 = vec4(dot(I5, rgbw), dot(C4, rgbw), dot(A1, rgbw), dot(G0, rgbw));\n"
    "    vec4 h5 = vec4(dot(H5, rgbw), dot(F4, rgbw), dot(B1, rgbw), dot(D0, rgbw));\n"
    "    vec4 f4 = h5.yzwx;\n"
    "    vec4 fx = Ao * fp.y + Bo * fp.x, fx_l = Ax * fp.y + Bx * fp.x, fx_u = Ay * fp.y + By * fp.x;\n"
    "    vec4 irlv0 = diff(e, f) * diff(e, h);\n"
    "    vec4 irlv1 = irlv0 * (neq(f, b) * neq(f, c) + neq(h, d) * neq(h, g) + eq(e, i) * (neq(f, f4) * neq(f, i4) + neq(h, h5) * neq(h, i5)) + eq(e, g) + eq(e, c));\n"
    "    vec4 irlv2l = diff(e, g) * diff(d, g), irlv2u = diff(e, c) * diff(b, c);\n"
    "    vec4 fx45i = clamp((fx + delta - Co - Ci) / (2.0 * delta), 0.0, 1.0);\n"
    "    vec4 fx45 = clamp((fx + delta - Co) / (2.0 * delta), 0.0, 1.0);\n"
    "    vec4 fx30 = clamp((fx_l + delta_l - Cx) / (2.0 * delta_l), 0.0, 1.0);\n"
    "    vec4 fx60 = clamp((fx_u + delta_u - Cy) / (2.0 * delta_u), 0.0, 1.0);\n"
    "    vec4 wd1 = wd(e, c, g, i, h5, f4, h, f), wd2 = wd(h, d, i5, f, i4, b, e, i);\n"
    "    vec4 edri = step(wd1, wd2) * irlv0;\n"
    "    vec4 edr = step(wd1 + vec4(0.1), wd2) * step(vec4(0.5), irlv1);\n"
    "    vec4 edr_l = step(2.0 * df(f, g), df(h, c)) * irlv2l * edr;\n"
    "    vec4 edr_u = step(2.0 * df(h, c), df(f, g)) * irlv2u * edr;\n"
    "    fx45 = edr * fx45; fx30 = edr_l * fx30; fx60 = edr_u * fx60; fx45i = edri * fx45i;\n"
    "    vec4 px = step(df(e, f), df(e, h));\n"
    "    vec4 maximos = max(max(fx30, fx60), max(fx45, fx45i));\n"
    "    vec3 res1 = E;\n"
    "    res1 = mix(res1, mix(H, F, px.x), maximos.x);\n"
    "    res1 = mix(res1, mix(B, D, px.z), maximos.z);\n"
    "    vec3 res2 = E;\n"
    "    res2 = mix(res2, mix(F, B, px.y), maximos.y);\n"
    "    res2 = mix(res2, mix(D, H, px.w), maximos.w);\n"
    "    gl_FragColor = vec4(mix(res1, res2, step(c_df(E, res1), c_df(E, res2))), 1.0);\n"
    "}\n";

/*
   AMD FidelityFX Super Resolution 1: EASU (Edge Adaptive Spatial Upsampling) e RCAS
   (Robust Contrast Adaptive Sharpening).  Copyright (c) 2021 Advanced Micro Devices, Inc.,
   licenza MIT; da libretro/glsl-shaders fsr/shaders/fsr-pass0.glsl e fsr-pass1.glsl,
   "Ported from https://www.shadertoy.com/view/stXSWB, MIT license".  Uguali agli originali
   a parte le uniform (src = immagine, dst = uscita) e GLSL 1.20.  Nitidezza RCAS 0.2 come la'.
*/
static const char *FS_EASU =
    "#version 120\n"
    "uniform sampler2D tex;\n"
    "uniform vec2 src, dst;\n"
    "varying vec2 uv;\n"
    "vec3 FsrEasuCF(vec2 p) { return texture2D(tex, p).rgb; }\n"
    "void FsrEasuTapF(inout vec3 aC, inout float aW, vec2 off, vec2 dir, vec2 len, float lob, float clp, vec3 c) {\n"
    "    vec2 v = vec2(dot(off, dir), dot(off, vec2(-dir.y, dir.x)));\n"
    "    v *= len;\n"
    "    float d2 = min(dot(v, v), clp);\n"
    "    float wB = 0.4 * d2 - 1.0;\n"
    "    float wA = lob * d2 - 1.0;\n"
    "    wB *= wB;\n"
    "    wA *= wA;\n"
    "    wB = 1.5625 * wB - 0.5625;\n"
    "    float w = wB * wA;\n"
    "    aC += c * w;\n"
    "    aW += w;\n"
    "}\n"
    "void FsrEasuSetF(inout vec2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE) {\n"
    "    float lenX = max(abs(lD - lC), abs(lC - lB));\n"
    "    float dirX = lD - lB;\n"
    "    dir.x += dirX * w;\n"
    "    lenX = clamp(abs(dirX) / lenX, 0.0, 1.0);\n"
    "    lenX *= lenX;\n"
    "    len += lenX * w;\n"
    "    float lenY = max(abs(lE - lC), abs(lC - lA));\n"
    "    float dirY = lE - lA;\n"
    "    dir.y += dirY * w;\n"
    "    lenY = clamp(abs(dirY) / lenY, 0.0, 1.0);\n"
    "    lenY *= lenY;\n"
    "    len += lenY * w;\n"
    "}\n"
    "void main() {\n"
    "    vec2 ip = uv * dst;\n"
    "    vec4 con0 = vec4(src.x / dst.x, src.y / dst.y, 0.5 * src.x / dst.x - 0.5, 0.5 * src.y / dst.y - 0.5);\n"
    "    vec4 con1 = vec4(1.0, 1.0, 1.0, -1.0) / src.xyxy;\n"
    "    vec4 con2 = vec4(-1.0, 2.0, 1.0, 2.0) / src.xyxy;\n"
    "    vec4 con3 = vec4(0.0, 4.0, 0.0, 0.0) / src.xyxy;\n"
    "    vec2 pp = ip * con0.xy + con0.zw;\n"
    "    vec2 fp = floor(pp);\n"
    "    pp -= fp;\n"
    "    vec2 p0 = fp * con1.xy + con1.zw;\n"
    "    vec2 p1 = p0 + con2.xy;\n"
    "    vec2 p2 = p0 + con2.zw;\n"
    "    vec2 p3 = p0 + con3.xy;\n"
    "    vec4 off = vec4(-0.5, 0.5, -0.5, 0.5) * con1.xxyy;\n"
    "    vec3 bC = FsrEasuCF(p0 + off.xw); float bL = bC.g + 0.5 * (bC.r + bC.b);\n"
    "    vec3 cC = FsrEasuCF(p0 + off.yw); float cL = cC.g + 0.5 * (cC.r + cC.b);\n"
    "    vec3 iC = FsrEasuCF(p1 + off.xw); float iL = iC.g + 0.5 * (iC.r + iC.b);\n"
    "    vec3 jC = FsrEasuCF(p1 + off.yw); float jL = jC.g + 0.5 * (jC.r + jC.b);\n"
    "    vec3 fC = FsrEasuCF(p1 + off.yz); float fL = fC.g + 0.5 * (fC.r + fC.b);\n"
    "    vec3 eC = FsrEasuCF(p1 + off.xz); float eL = eC.g + 0.5 * (eC.r + eC.b);\n"
    "    vec3 kC = FsrEasuCF(p2 + off.xw); float kL = kC.g + 0.5 * (kC.r + kC.b);\n"
    "    vec3 lC = FsrEasuCF(p2 + off.yw); float lL = lC.g + 0.5 * (lC.r + lC.b);\n"
    "    vec3 hC = FsrEasuCF(p2 + off.yz); float hL = hC.g + 0.5 * (hC.r + hC.b);\n"
    "    vec3 gC = FsrEasuCF(p2 + off.xz); float gL = gC.g + 0.5 * (gC.r + gC.b);\n"
    "    vec3 oC = FsrEasuCF(p3 + off.yz); float oL = oC.g + 0.5 * (oC.r + oC.b);\n"
    "    vec3 nC = FsrEasuCF(p3 + off.xz); float nL = nC.g + 0.5 * (nC.r + nC.b);\n"
    "    vec2 dir = vec2(0.0);\n"
    "    float len = 0.0;\n"
    "    FsrEasuSetF(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);\n"
    "    FsrEasuSetF(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);\n"
    "    FsrEasuSetF(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);\n"
    "    FsrEasuSetF(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);\n"
    "    vec2 dir2 = dir * dir;\n"
    "    float dirR = dir2.x + dir2.y;\n"
    "    bool zro = dirR < (1.0 / 32768.0);\n"
    "    dirR = inversesqrt(dirR);\n"
    "    dirR = zro ? 1.0 : dirR;\n"
    "    dir.x = zro ? 1.0 : dir.x;\n"
    "    dir *= vec2(dirR);\n"
    "    len = len * 0.5;\n"
    "    len *= len;\n"
    "    float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));\n"
    "    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);\n"
    "    float lob = 0.5 - 0.29 * len;\n"
    "    float clp = 1.0 / lob;\n"
    "    vec3 min4 = min(min(fC, gC), min(jC, kC));\n"
    "    vec3 max4 = max(max(fC, gC), max(jC, kC));\n"
    "    vec3 aC = vec3(0.0);\n"
    "    float aW = 0.0;\n"
    "    FsrEasuTapF(aC, aW, vec2(0.0, -1.0) - pp, dir, len2, lob, clp, bC);\n"
    "    FsrEasuTapF(aC, aW, vec2(1.0, -1.0) - pp, dir, len2, lob, clp, cC);\n"
    "    FsrEasuTapF(aC, aW, vec2(-1.0, 1.0) - pp, dir, len2, lob, clp, iC);\n"
    "    FsrEasuTapF(aC, aW, vec2(0.0, 1.0) - pp, dir, len2, lob, clp, jC);\n"
    "    FsrEasuTapF(aC, aW, vec2(0.0, 0.0) - pp, dir, len2, lob, clp, fC);\n"
    "    FsrEasuTapF(aC, aW, vec2(-1.0, 0.0) - pp, dir, len2, lob, clp, eC);\n"
    "    FsrEasuTapF(aC, aW, vec2(1.0, 1.0) - pp, dir, len2, lob, clp, kC);\n"
    "    FsrEasuTapF(aC, aW, vec2(2.0, 1.0) - pp, dir, len2, lob, clp, lC);\n"
    "    FsrEasuTapF(aC, aW, vec2(2.0, 0.0) - pp, dir, len2, lob, clp, hC);\n"
    "    FsrEasuTapF(aC, aW, vec2(1.0, 0.0) - pp, dir, len2, lob, clp, gC);\n"
    "    FsrEasuTapF(aC, aW, vec2(1.0, 2.0) - pp, dir, len2, lob, clp, oC);\n"
    "    FsrEasuTapF(aC, aW, vec2(0.0, 2.0) - pp, dir, len2, lob, clp, nC);\n"
    "    gl_FragColor = vec4(min(max4, max(min4, aC / aW)), 1.0);\n"
    "}\n";

/* le facce: punti in pixel del quadro, una tinta */
static const char *VS_MENU =
    "#version 120\n"
    "attribute vec2 pos; varying vec2 uv;\n"
    "void main() { uv = vec2(pos.x * 0.5 + 0.5, 0.5 - pos.y * 0.5); gl_Position = vec4(pos, 0.0, 1.0); }\n";
static const char *FS_MENU =
    "#version 120\n"
    "uniform sampler2D tex; varying vec2 uv;\n"
    "void main() { gl_FragColor = texture2D(tex, uv); }\n";
static const char *VS_TINTA =
    "#version 120\n"
    "attribute vec2 pos;\n"
    "uniform vec2 src;\n"
    "uniform float alto;\n"
    "void main() { gl_Position = vec4(pos.x / src.x * 2.0 - 1.0, 1.0 - (pos.y + alto) / src.y * 2.0, 0.0, 1.0); }\n";
/* negli specchietti: la tinta solo dove la loro maschera (bilineare, soglia 0.5) e' accesa */
static const char *VS_SPECCHIO =
    "#version 120\n"
    "attribute vec2 pos;\n"
    "uniform vec2 src;\n"
    "uniform float alto;\n"
    "varying vec2 q;\n"
    "void main() { q = pos; gl_Position = vec4(pos.x / src.x * 2.0 - 1.0, 1.0 - (pos.y + alto) / src.y * 2.0, 0.0, 1.0); }\n";
static const char *FS_SPECCHIO =
    "#version 120\n"
    "uniform sampler2D maschera;\n"
    "uniform vec2 finestra;\n"
    "uniform float margine;\n"
    "uniform vec3 colore;\n"
    "varying vec2 q;\n"
    "void main() {\n"
    "    if (texture2D(maschera, vec2(q.x - margine, q.y) / finestra).r < 0.5) discard;\n"
    "    gl_FragColor = vec4(colore, 1.0);\n"
    "}\n";
/* la striscia dell'orizzonte: il panorama che si ripete, coi pixel netti */
static const char *FS_STRISCIA =
    "#version 120\n"
    "uniform sampler2D tex;\n"
    "uniform vec2 dim, inizio;\n"     /* larghezza e altezza del panorama; colonna a x 0, riga della finestra */
    "uniform float margine;\n"
    "varying vec2 q;\n"
    "void main() {\n"
    "    vec2 t = vec2((q.x - margine + inizio.x) / dim.x, (q.y - inizio.y) / dim.y);\n"
    "    gl_FragColor = vec4(texture2D(tex, t).rgb, 1.0);\n"
    "}\n";
static const char *FS_TINTA =
    "#version 120\n"
    "uniform vec3 colore;\n"
    "void main() { gl_FragColor = vec4(colore, 1.0); }\n";
/* sopra il 3D: i pixel del gioco dove la maschera e' 1.  Il bordo della maschera e' la soglia a 0.5
 * della maschera bilineare (niente scalini di un pixel del gioco), e il colore e' quello del pixel sopra
 * piu' vicino fra i quattro intorno */
static const char *FS_SOPRA =
    "#version 120\n"
    "uniform sampler2D tex, maschera;\n"
    "uniform vec2 src, finestra;\n"
    "uniform float alto;\n"
    "varying vec2 uv;\n"
    "void main() {\n"
    "    vec2 p = uv * src - vec2(0.0, alto);\n"
    "    if (p.x >= finestra.x || p.y < 0.0 || p.y >= finestra.y) discard;\n"
    "    if (texture2D(maschera, p / finestra).r < 0.5) discard;\n"
    "    vec2 b = floor(p - 0.5) + 0.5, scelto = floor(p) + 0.5;\n"
    "    float d = 9.0;\n"
    "    for (int i = 0; i < 4; i++) {\n"
    "        vec2 c = b + vec2(float(i - (i / 2) * 2), float(i / 2));\n"
    "        float e = dot(c - p, c - p);\n"
    "        if (texture2D(maschera, c / finestra).r > 0.5 && e < d) { d = e; scelto = c; }\n"
    "    }\n"
    "    gl_FragColor = vec4(texture2D(tex, (scelto + vec2(0.0, alto)) / src).rgb, 1.0);\n"
    "}\n";

static const char *FS_RCAS =
    "#version 120\n"
    "uniform sampler2D tex;\n"
    "uniform vec2 dst;\n"
    "varying vec2 uv;\n"
    "vec3 carica(vec2 p) { return texture2D(tex, p / dst).rgb; }\n"
    "void main() {\n"
    "    float con = exp2(-0.2);\n"
    "    vec2 sp = uv * dst;\n"
    "    vec3 b = carica(sp + vec2(0.0, -1.0));\n"
    "    vec3 d = carica(sp + vec2(-1.0, 0.0));\n"
    "    vec3 e = carica(sp);\n"
    "    vec3 f = carica(sp + vec2(1.0, 0.0));\n"
    "    vec3 h = carica(sp + vec2(0.0, 1.0));\n"
    "    vec3 mn4 = min(b, min(f, h));\n"
    "    vec3 mx4 = max(b, max(f, h));\n"
    "    vec2 peakC = vec2(1.0, -4.0);\n"
    "    vec3 hitMin = mn4 / (4.0 * mx4);\n"
    "    vec3 hitMax = (peakC.x - mx4) / (4.0 * mn4 + peakC.y);\n"
    "    vec3 lobeRGB = max(-hitMin, hitMax);\n"
    "    float lobe = max(-(0.25 - 1.0 / 16.0), min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * con;\n"
    "    gl_FragColor = vec4((lobe * (b + d + h + f) + e) / (4.0 * lobe + 1.0), 1.0);\n"
    "}\n";

static GLuint compila(GLenum tipo, const char *sorgente) {
    GLuint s = p_CreateShader(tipo);
    p_ShaderSource(s, 1, &sorgente, NULL);
    p_CompileShader(s);
    GLint ok = 0;
    p_GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        p_GetShaderInfoLog(s, sizeof log, NULL, log);
        fprintf(stderr, "[video] shader non compilato: %s\n", log);
        return 0;
    }
    return s;
}

#define CARICA(v, nome) if (!(v = (void *)SDL_GL_GetProcAddress(nome))) return 0

/* un programma da due shader: 0 se non si compila (quel modello allora mostra i pixel netti) */
static GLuint programma(const char *vs_testo, const char *fs_testo) {
    GLuint vs = compila(GL_VERTEX_SHADER, vs_testo), fs = compila(GL_FRAGMENT_SHADER, fs_testo);
    if (!vs || !fs) return 0;
    GLuint p = p_CreateProgram();
    p_AttachShader(p, vs);
    p_AttachShader(p, fs);
    p_BindAttribLocation(p, 0, "pos");
    p_LinkProgram(p);
    GLint ok = 0;
    p_GetProgramiv(p, GL_LINK_STATUS, &ok);
    return ok ? p : 0;
}

int amiga_video_gl_init(SDL_Window *win, int modo) {
    s_win = win;
    s_ctx = SDL_GL_CreateContext(win);
    if (!s_ctx) return 0;
    SDL_GL_SetSwapInterval(0);                    /* il ritmo lo da' il runner, 50 Hz */
    CARICA(p_CreateShader, "glCreateShader");
    CARICA(p_ShaderSource, "glShaderSource");
    CARICA(p_CompileShader, "glCompileShader");
    CARICA(p_GetShaderiv, "glGetShaderiv");
    CARICA(p_GetShaderInfoLog, "glGetShaderInfoLog");
    CARICA(p_CreateProgram, "glCreateProgram");
    CARICA(p_AttachShader, "glAttachShader");
    CARICA(p_BindAttribLocation, "glBindAttribLocation");
    CARICA(p_LinkProgram, "glLinkProgram");
    CARICA(p_GetProgramiv, "glGetProgramiv");
    CARICA(p_UseProgram, "glUseProgram");
    CARICA(p_GetUniformLocation, "glGetUniformLocation");
    CARICA(p_Uniform1i, "glUniform1i");
    CARICA(p_Uniform2f, "glUniform2f");
    CARICA(p_VertexAttribPointer, "glVertexAttribPointer");
    CARICA(p_EnableVertexAttribArray, "glEnableVertexAttribArray");
    CARICA(p_Uniform1f, "glUniform1f");
    /* FSR scrive il primo passaggio in una texture: senza framebuffer object resta spento */
    p_GenFramebuffers = (void *)SDL_GL_GetProcAddress("glGenFramebuffers");
    p_BindFramebuffer = (void *)SDL_GL_GetProcAddress("glBindFramebuffer");
    p_FramebufferTexture2D = (void *)SDL_GL_GetProcAddress("glFramebufferTexture2D");
    p_CheckFramebufferStatus = (void *)SDL_GL_GetProcAddress("glCheckFramebufferStatus");

    GLuint vs = compila(GL_VERTEX_SHADER, VS), fs = compila(GL_FRAGMENT_SHADER, FS);
    if (!vs || !fs) return 0;
    s_prog = p_CreateProgram();
    p_AttachShader(s_prog, vs);
    p_AttachShader(s_prog, fs);
    p_BindAttribLocation(s_prog, 0, "pos");
    p_LinkProgram(s_prog);
    GLint ok = 0;
    p_GetProgramiv(s_prog, GL_LINK_STATUS, &ok);
    if (!ok) return 0;
    u_modo = p_GetUniformLocation(s_prog, "modo");
    u_src = p_GetUniformLocation(s_prog, "src");
    u_out = p_GetUniformLocation(s_prog, "dst");
    s_prog_menu = programma(VS_MENU, FS_MENU);
    s_prog_morbido = programma(VS2, FS_MORBIDO);
    s_prog_xbr = programma(VS2, FS_XBR);
    s_prog_tinta = programma(VS_TINTA, FS_TINTA);
    s_prog_sopra = programma(VS2, FS_SOPRA);
    s_prog_specchio = programma(VS_SPECCHIO, FS_SPECCHIO);
    s_prog_striscia = programma(VS_SPECCHIO, FS_STRISCIA);
    if (p_GenFramebuffers && p_BindFramebuffer && p_FramebufferTexture2D && p_CheckFramebufferStatus) {
        s_prog_easu = programma(VS2, FS_EASU);
        s_prog_rcas = programma(VS2, FS_RCAS);
    }

    glGenTextures(1, &s_tex);
    glBindTexture(GL_TEXTURE_2D, s_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, AMIGA_LARGHEZZA, AMIGA_ALTEZZA, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
    amiga_video_gl_modo(modo);
    return 1;
}

/* i CRT campionano fra un texel e l'altro (lineare); il nitido solo se si
 * vuole il filtro lineare */
static void filtro_texture(void) {
    glBindTexture(GL_TEXTURE_2D, s_tex);
    /* xBR legge i texel interi, come i pixel netti */
    GLint f = ((s_modo != SCHERMO_NITIDO && s_modo != SCHERMO_XBR && s_modo != SCHERMO_3D) || s_lineare) ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
}

void amiga_video_gl_modo(int modo) {
    s_modo = modo >= 0 && modo < AMIGA_SCHERMI ? modo : SCHERMO_NITIDO;
    filtro_texture();
}

void amiga_video_gl_filtro(int lineare) {
    s_lineare = lineare != 0;
    filtro_texture();
}

int amiga_video_gl_modo_attuale(void) { return s_modo; }

/* il rettangolo d'uscita per righe x 320 pixel in una finestra w x h */
void amiga_video_gl_rettangolo(int modo, int righe, int intera, int aspetto, int w, int h, int *vw, int *vh) {
    double par = amiga_video_gl_par(aspetto);                   /* larghezza di un pixel / altezza */
    int pal = aspetto != ASPETTO_QUADRATI;                      /* pixel non quadrati */
    (void)modo;
    int colonne = amiga_hw_larghezza_visibile();
    double rapporto = colonne * par / righe;
    int k = intera ? h / righe : 0;                             /* fattore intero in verticale */
    if (!pal && w / colonne < k) k = w / colonne;
    while (k >= 1 && (int)(righe * k * rapporto + 0.5) > w) k--;
    if (k >= 1) {
        *vh = righe * k;
        *vw = !pal ? colonne * k : (int)(*vh * rapporto + 0.5);
    } else {                                    /* senza scala intera, o finestra piu' piccola */
        *vw = w; *vh = (int)(w / rapporto);
        if (*vh > h) { *vh = h; *vw = (int)(h * rapporto); }
    }
}

/* disegna il rettangolo con il programma p; src e dst nelle sue uniform */
static void disegna(GLuint p, float sw, float sh, float dw, float dh, int diritto) {
    p_UseProgram(p);
    p_Uniform2f(p_GetUniformLocation(p, "src"), sw, sh);
    p_Uniform2f(p_GetUniformLocation(p, "dst"), dw, dh);
    GLint u = p_GetUniformLocation(p, "diritto");
    if (u >= 0) p_Uniform1f(u, diritto ? 1.0f : 0.0f);
    static const float quad[8] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    p_EnableVertexAttribArray(0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

/* FSR: EASU nella texture s_tex_fbo grande quanto l'uscita, poi RCAS sullo schermo */
static int fsr(int colonne, int righe, int x, int y, int vw, int vh) {
    if (!s_prog_easu || !s_prog_rcas) return 0;
    if (!s_fbo) {
        p_GenFramebuffers(1, &s_fbo);
        glGenTextures(1, &s_tex_fbo);
    }
    glBindTexture(GL_TEXTURE_2D, s_tex_fbo);
    if (vw != s_fbo_w || vh != s_fbo_h) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, vw, vh, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        p_BindFramebuffer(GL_FRAMEBUFFER, s_fbo);
        p_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_tex_fbo, 0);
        int ok = p_CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        p_BindFramebuffer(GL_FRAMEBUFFER, 0);
        if (!ok) { s_prog_easu = 0; return 0; }
        s_fbo_w = vw; s_fbo_h = vh;
    }
    p_BindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glViewport(0, 0, vw, vh);
    glBindTexture(GL_TEXTURE_2D, s_tex);
    disegna(s_prog_easu, (float)colonne, (float)righe, (float)vw, (float)vh, 0);
    p_BindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(x, y, vw, vh);
    glBindTexture(GL_TEXTURE_2D, s_tex_fbo);
    disegna(s_prog_rcas, (float)vw, (float)vh, (float)vw, (float)vh, 1);
    return 1;
}

static void colore(GLuint p, uint32_t rgb) {
    GLint u = p_GetUniformLocation(p, "colore");
    GLfloat c[3] = { (rgb >> 16 & 255) / 255.0f, (rgb >> 8 & 255) / 255.0f, (rgb & 255) / 255.0f };
    static PFNGLUNIFORM3FPROC u3;
    if (!u3) u3 = (PFNGLUNIFORM3FPROC)SDL_GL_GetProcAddress("glUniform3f");
    if (u3) u3(u, c[0], c[1], c[2]);
}

/* una maschera di byte (0 o 1) in una texture bilineare a un canale */
static void carica_maschera(GLuint *tex, const uint8_t *m, int w, int h) {
    if (!*tex) {
        glGenTextures(1, tex);
        glBindTexture(GL_TEXTURE_2D, *tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    static uint8_t b[512 * 256];
    for (int i = 0; i < w * h && i < (int)sizeof b; i++) b[i] = m[i] ? 255 : 0;
    glBindTexture(GL_TEXTURE_2D, *tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, w, h, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, b);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

/* il 3D a risoluzione piena sopra il quadro gia' disegnato con xBR: sfondo, facce, specchietti, poi i
 * pixel del gioco che stanno sopra il 3D.  0 se non c'e' scena */
static int disegna_3d(int colonne, int righe, const int *largo, const int *centro) {
    const amiga_scena_3d_t *s = s_scena;
    if (!s || !s_prog_tinta || !s_prog_sopra) return 0;
    float L = (float)s->larghezza, A = (float)s->altezza, o = s->oriz < 0 ? 0 : s->oriz > A ? A : s->oriz;
    float LW = L + 2 * s->margine;
    glViewport(largo[0], largo[1], largo[2], largo[3]);
    p_UseProgram(s_prog_tinta);
    p_Uniform2f(p_GetUniformLocation(s_prog_tinta, "src"), (float)colonne + 2 * s->margine, (float)righe);
    p_Uniform1f(p_GetUniformLocation(s_prog_tinta, "alto"), s->alto);
    p_EnableVertexAttribArray(0);
    float cielo[8] = { 0, 0, LW, 0, 0, o, LW, o }, terra[8] = { 0, o, LW, o, 0, A, LW, A };
    colore(s_prog_tinta, s->cielo);
    p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, cielo);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    colore(s_prog_tinta, s->terra);
    p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, terra);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    static PFNGLACTIVETEXTUREPROC attiva;
    if (!attiva) attiva = (PFNGLACTIVETEXTUREPROC)SDL_GL_GetProcAddress("glActiveTexture");
    if (s->striscia && s_prog_striscia && attiva) {      /* l'orizzonte, su tutta la larghezza */
        if (!s_tex_striscia) {
            glGenTextures(1, &s_tex_striscia);
            glBindTexture(GL_TEXTURE_2D, s_tex_striscia);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        attiva(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, s_tex_striscia);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s->striscia_l, s->striscia_a, 0, GL_BGRA, GL_UNSIGNED_BYTE, s->striscia);
        p_UseProgram(s_prog_striscia);
        p_Uniform2f(p_GetUniformLocation(s_prog_striscia, "src"), (float)colonne + 2 * s->margine, (float)righe);
        p_Uniform1f(p_GetUniformLocation(s_prog_striscia, "alto"), s->alto);
        p_Uniform1i(p_GetUniformLocation(s_prog_striscia, "tex"), 0);
        p_Uniform2f(p_GetUniformLocation(s_prog_striscia, "dim"), (float)s->striscia_l, (float)s->striscia_a);
        p_Uniform2f(p_GetUniformLocation(s_prog_striscia, "inizio"), s->striscia_x, s->striscia_y);
        p_Uniform1f(p_GetUniformLocation(s_prog_striscia, "margine"), s->margine);
        float y0 = s->striscia_y, y1 = s->striscia_y + (float)s->striscia_a;
        float q[8] = { 0, y0, LW, y0, 0, y1, LW, y1 };
        p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, q);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        p_UseProgram(s_prog_tinta);
    }
    const float *xy = s->xy;
    int vista = s->n - (s->specchio && s_prog_specchio ? s->n_specchi : 0);
    for (int i = 0; i < vista; i++) {
        colore(s_prog_tinta, s->rgb[i]);
        p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, xy);
        glDrawArrays(GL_TRIANGLE_FAN, 0, s->conta[i]);
        xy += 2 * s->conta[i];
    }
    if (!attiva) return 1;
    if (vista < s->n) {                         /* gli specchietti, ritagliati dalla loro maschera */
        carica_maschera(&s_tex_specchio, s->specchio, s->larghezza, s->altezza);
        p_UseProgram(s_prog_specchio);
        p_Uniform2f(p_GetUniformLocation(s_prog_specchio, "src"), (float)colonne + 2 * s->margine, (float)righe);
        p_Uniform2f(p_GetUniformLocation(s_prog_specchio, "finestra"), L, A);
        p_Uniform1f(p_GetUniformLocation(s_prog_specchio, "margine"), s->margine);
        p_Uniform1f(p_GetUniformLocation(s_prog_specchio, "alto"), s->alto);
        p_Uniform1i(p_GetUniformLocation(s_prog_specchio, "maschera"), 1);
        attiva(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, s_tex_specchio);
        attiva(GL_TEXTURE0);
        for (int i = vista; i < s->n; i++) {
            colore(s_prog_specchio, s->rgb[i]);
            p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, xy);
            glDrawArrays(GL_TRIANGLE_FAN, 0, s->conta[i]);
            xy += 2 * s->conta[i];
        }
    }
    /* sopra: la maschera in una texture, poi i pixel del gioco */
    carica_maschera(&s_tex_sopra, s->sopra, s->larghezza, s->altezza);
    glViewport(centro[0], centro[1], centro[2], centro[3]);
    p_UseProgram(s_prog_sopra);
    p_Uniform1i(p_GetUniformLocation(s_prog_sopra, "tex"), 0);
    p_Uniform1i(p_GetUniformLocation(s_prog_sopra, "maschera"), 1);
    p_Uniform2f(p_GetUniformLocation(s_prog_sopra, "finestra"), L, A);
    p_Uniform1f(p_GetUniformLocation(s_prog_sopra, "alto"), s->alto);
    attiva(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_tex_sopra);
    attiva(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_tex);
    disegna(s_prog_sopra, (float)colonne, (float)righe, (float)colonne, (float)righe, 0);
    return 1;
}

void amiga_video_gl_sopra(const uint32_t *pixel, int w, int h) { s_sopra_px = s_prog_menu ? pixel : NULL; s_sopra_w = w; s_sopra_h = h; }
void amiga_video_gl_finestra(int *w, int *h) { SDL_GL_GetDrawableSize(s_win, w, h); }

static void disegna_sopra(int w, int h) {
    if (!s_sopra_px) return;
    if (!s_tex_menu) glGenTextures(1, &s_tex_menu);
    glBindTexture(GL_TEXTURE_2D, s_tex_menu);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s_sopra_w, s_sopra_h, 0, GL_BGRA, GL_UNSIGNED_BYTE, s_sopra_px);
    glViewport(0, 0, w, h);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    disegna(s_prog_menu, (float)s_sopra_w, (float)s_sopra_h, (float)w, (float)h, 0);
    glDisable(GL_BLEND);
}

static int s_scala = 1;                       /* 2: la texture e' il quadro a risoluzione doppia */

void amiga_video_gl_presenta(const uint32_t *pixel) {
    amiga_video_gl_presenta_area(pixel, amiga_hw_larghezza_visibile(), amiga_hw_altezza_visibile());
}

/* il quadro hires/interlacciato (amiga_hw_framebuffer_alto): stessa area e forma, il doppio dei punti */
void amiga_video_gl_presenta_alto(const uint32_t *pixel) {
    s_scala = 2;
    amiga_video_gl_presenta_area(pixel, amiga_hw_larghezza_visibile() * 2, amiga_hw_altezza_visibile() * 2);
    s_scala = 1;
}

void amiga_video_gl_presenta_area(const uint32_t *pixel, int colonne, int righe) {
    int w, h, vw, vh;
    SDL_GL_GetDrawableSize(s_win, &w, &h);
    amiga_video_gl_rettangolo(s_modo, righe / s_scala, s_intera, s_aspetto, w, h, &vw, &vh);
    glViewport(0, 0, w, h);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    /* il campo largo: il quadro del gioco al centro di un rettangolo piu' largo, le facce su tutto */
    float margine = s_modo == SCHERMO_3D && s_scena ? s_scena->margine : 0;
    int vwl = vw;
    if (margine > 0) {
        vwl = (int)(vw * (colonne + 2 * margine) / colonne + 0.5);
        if (vwl > w) { vh = (int)((double)vh * w / vwl); vw = (int)((double)vw * w / vwl); vwl = w; }
    }
    int largo[4] = { (w - vwl) / 2, (h - vh) / 2, vwl, vh };
    int centro[4] = { largo[0] + (vwl - vw) / 2, (h - vh) / 2, vw, vh };
    glViewport(centro[0], centro[1], vw, vh);

    glBindTexture(GL_TEXTURE_2D, s_tex);
    if (righe != s_righe || colonne != s_colonne) {    /* la texture e' grande quanto la finestra video */
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, colonne, righe, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
        s_righe = righe;
        s_colonne = colonne;
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, AMIGA_LARGHEZZA * s_scala);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, colonne, righe, GL_BGRA, GL_UNSIGNED_BYTE, pixel);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    int fatto = 0;
    if (s_modo == SCHERMO_FSR) fatto = fsr(colonne, righe, (w - vw) / 2, (h - vh) / 2, vw, vh);
    else if ((s_modo == SCHERMO_XBR || s_modo == SCHERMO_3D) && s_prog_xbr) {
        disegna(s_prog_xbr, (float)colonne, (float)righe, (float)vw, (float)vh, 0);
        fatto = 1;
        if (s_modo == SCHERMO_3D) disegna_3d(colonne, righe, largo, centro);
    }
    else if (s_modo == SCHERMO_MORBIDO && s_prog_morbido) { disegna(s_prog_morbido, (float)colonne, (float)righe, (float)vw, (float)vh, 0); fatto = 1; }
    if (!fatto) {
        p_UseProgram(s_prog);
        p_Uniform1i(u_modo, s_modo < SCHERMO_MORBIDO ? s_modo : SCHERMO_NITIDO);
        p_Uniform2f(u_src, (float)colonne, (float)righe);
        p_Uniform2f(u_out, (float)vw, (float)vh);
        static const float quad[8] = { -1, -1, 1, -1, -1, 1, 1, 1 };
        p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
        p_EnableVertexAttribArray(0);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    disegna_sopra(w, h);
    s_ultimo_w = w; s_ultimo_h = h;
    SDL_GL_SwapWindow(s_win);
}

/* l'ultimo quadro, dal buffer posteriore appena scambiato non si puo': si rilegge il davanti */
int amiga_video_gl_foto(const char *file) {
    int w = s_ultimo_w, h = s_ultimo_h;
    if (w <= 0 || h <= 0) return 0;
    uint8_t *px = malloc((size_t)w * h * 4);
    if (!px) return 0;
    glReadBuffer(GL_FRONT);
    glReadPixels(0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, px);
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    for (int y = 0; s && y < h; y++)                    /* OpenGL ha la riga 0 in basso */
        memcpy((uint8_t *)s->pixels + (size_t)y * s->pitch, px + (size_t)(h - 1 - y) * w * 4, (size_t)w * 4);
    int ok = s && SDL_SaveBMP(s, file) == 0;
    if (s) SDL_FreeSurface(s);
    free(px);
    return ok;
}
