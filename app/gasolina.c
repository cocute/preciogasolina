/*
 * Precio Gasolina - Gasolineras más baratas alrededor del coche
 * Windows CE 6 / 7 (Win32 nativo, ARM). También compila para Windows de PC.
 *
 * Posición: GPS de la radio (GPS Intermediate Driver de Windows CE o tramas NMEA
 * leídas de un puerto COM, que se busca solo), la última posición guardada o la
 * posición fija de PrecioGasolina.ini.
 *
 * Datos: Worker de Cloudflare (worker/gasolineras.js), que lee los precios oficiales
 * del Ministerio y responde texto plano (campos separados por tabuladores).
 *
 * Configuración: "PrecioGasolina.ini" junto al .exe (ver el propio fichero).
 * Estado (último combustible, radio y posición): "ultima.txt" junto al .exe.
 *
 * Compilando con -DPREVIEW (Linux + cairo) genera capturas PNG con el mismo
 * código de dibujo:  ./preview 800 480 salida.png lista datos.txt [desp]
 *                    ./preview 800 480 salida.png detalle datos.txt [fila]
 *                    ./preview 800 480 salida.png gps | error
 *
 * Igual que EstacionCE y Resultados CE: solo primitivas GDI que existen en
 * Windows CE (nada de Arc/Pie/GradientFill/MoveToEx) y nada de swprintf.
 */

#include <string.h>
#include <stdlib.h>
#include <math.h>

#ifdef PREVIEW
#include <wchar.h>
#include <stdio.h>
#include <cairo/cairo.h>
typedef wchar_t WCHAR;
typedef unsigned long COLORREF;
#define RGB(r,g,b) ((COLORREF)(((r)&255)|(((g)&255)<<8)|(((b)&255)<<16)))
#define GetRValue(c) ((int)((c)&255))
#define GetGValue(c) ((int)(((c)>>8)&255))
#define GetBValue(c) ((int)(((c)>>16)&255))
#else
#include <windows.h>
#include <wininet.h>
#endif

#define PI 3.14159265358979

/* ======================= colores ======================= */

#define C_FONDO     RGB(12, 17, 26)
#define C_FILA1     RGB(23, 30, 42)
#define C_FILA2     RGB(18, 24, 34)
#define C_PULSADO   RGB(46, 60, 82)
#define C_LINEA     RGB(34, 43, 58)
#define C_BARRA     RGB(8, 11, 17)
#define C_BOTON     RGB(30, 39, 54)
#define C_BLANCO    RGB(245, 248, 255)
#define C_GRIS      RGB(150, 163, 182)
#define C_GRIS2     RGB(92, 105, 124)
#define C_VERDE     RGB(46, 204, 113)
#define C_AMARILLO  RGB(245, 196, 40)
#define C_NARANJA   RGB(245, 140, 40)
#define C_ROJO      RGB(235, 72, 60)
#define C_AZUL      RGB(60, 150, 240)
#define C_G95       RGB(40, 190, 95)     /* manguera verde: gasolina */
#define C_DIESEL    RGB(250, 185, 30)    /* diésel (en el surtidor es negra; aquí ámbar para que se vea) */

static const int RADIOS[5] = { 5, 10, 20, 30, 50 };

/* ======================= texto UTF-8 y documentos ======================= */

static int utf8a16(const char *s, int n, WCHAR *d, int max)
{
    int i = 0, k = 0;
    while (i < n && k < max - 1) {
        unsigned c = (unsigned char)s[i];
        if (c < 0x80) { d[k++] = (WCHAR)c; i++; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < n) { d[k++] = (WCHAR)(((c & 31) << 6) | (s[i+1] & 63)); i += 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < n) { d[k++] = (WCHAR)(((c & 15) << 12) | ((s[i+1] & 63) << 6) | (s[i+2] & 63)); i += 3; }
        else if ((c & 0xF8) == 0xF0 && i + 3 < n) { d[k++] = (WCHAR)'?'; i += 4; }
        else i++;
    }
    d[k] = 0;
    return k;
}

#define MAXCAMPOS 16
typedef struct { int n; WCHAR *c[MAXCAMPOS]; } LIN;
typedef struct { WCHAR *buf; int nl; LIN *l; } DOC;

static void doc_free(DOC *d)
{
    if (!d) return;
    free(d->buf); free(d->l); free(d);
}

static DOC *doc_parse(const char *s, int n)
{
    DOC *d = (DOC *)malloc(sizeof(DOC));
    int len, i, lineas = 1;
    WCHAR *p;
    if (!d) return NULL;
    d->buf = (WCHAR *)malloc((n + 2) * sizeof(WCHAR));
    if (!d->buf) { free(d); return NULL; }
    len = utf8a16(s, n, d->buf, n + 1);
    for (i = 0; i < len; i++) if (d->buf[i] == L'\n') lineas++;
    d->l = (LIN *)malloc(lineas * sizeof(LIN));
    if (!d->l) { free(d->buf); free(d); return NULL; }
    d->nl = 0;
    p = d->buf;
    while (*p) {
        WCHAR *fin = p;
        LIN *l;
        while (*fin && *fin != L'\n') fin++;
        if (*fin) *fin++ = 0;
        if (fin > p + 1 && fin[-2] == L'\r') fin[-2] = 0;
        if (*p) {
            l = &d->l[d->nl++];
            l->n = 0;
            l->c[l->n++] = p;
            while (*p) {
                if (*p == L'\t') { *p = 0; if (l->n < MAXCAMPOS) l->c[l->n++] = p + 1; }
                p++;
            }
        }
        p = fin;
    }
    return d;
}

static const WCHAR *F(const LIN *l, int i) { return (l && i < l->n) ? l->c[i] : L""; }
static int es(const LIN *l, const WCHAR *t) { return wcscmp(F(l, 0), t) == 0; }

/* número con signo y decimales ("-0.58360" -> -0.5836); acepta punto o coma */
static double wnum(const WCHAR *s)
{
    double v = 0, div = 0;
    int neg = 0;
    while (*s == L' ') s++;
    if (*s == L'-') { neg = 1; s++; } else if (*s == L'+') s++;
    for (; *s; s++) {
        if (*s >= L'0' && *s <= L'9') { v = v * 10 + (*s - L'0'); if (div) div *= 10; }
        else if ((*s == L'.' || *s == L',') && !div) div = 1;
        else break;
    }
    if (div > 1) v /= div;
    return neg ? -v : v;
}

static void catInt(WCHAR *d, int v)
{
    WCHAR t[16]; int i = 0, neg = v < 0;
    if (neg) v = -v;
    do { t[i++] = (WCHAR)(L'0' + v % 10); v /= 10; } while (v);
    if (neg) t[i++] = L'-';
    d += wcslen(d);
    while (i) *d++ = t[--i];
    *d = 0;
}

/* número con "dec" decimales; sep = carácter decimal (',' en pantalla, '.' en la URL) */
static void catDec(WCHAR *d, double v, int dec, WCHAR sep)
{
    long m = 1, e, f;
    int i;
    for (i = 0; i < dec; i++) m *= 10;
    if (v < 0) { wcscat(d, L"-"); v = -v; }
    e = (long)(v * m + 0.5);
    f = e % m; e /= m;
    catInt(d, (int)e);
    if (dec > 0) {
        WCHAR t[12];
        d += wcslen(d);
        *d++ = sep;
        for (i = dec - 1; i >= 0; i--) { t[i] = (WCHAR)(L'0' + f % 10); f /= 10; }
        t[dec] = 0;
        wcscpy(d, t);
    }
}

/* "1,459 €" */
static void catPrecio(WCHAR *d, double p) { catDec(d, p, 3, L','); }

/* distancia: "850 m", "3,2 km", "27 km" */
static void catKm(WCHAR *d, double km)
{
    if (km < 1) { catInt(d, (int)(km * 100 + 0.5) * 10); wcscat(d, L" m"); }
    else if (km < 10) { catDec(d, km, 1, L','); wcscat(d, L" km"); }
    else { catInt(d, (int)(km + 0.5)); wcscat(d, L" km"); }
}

static void mayus(WCHAR *s)
{
    for (; *s; s++) {
        if (*s >= L'a' && *s <= L'z') *s -= 32;
        else if (*s >= 0xE0 && *s <= 0xFE && *s != 0xF7) *s -= 32;
    }
}

/* "CALLE MAYOR DE LA VILLA, 12" -> "Calle Mayor de la Villa, 12" (el Ministerio lo da en mayúsculas) */
static void capitaliza(WCHAR *s)
{
    static const WCHAR *enlace[] = { L"de", L"del", L"la", L"las", L"los", L"el", L"y", L"en", L"a" };
    WCHAR *ini = s, *p;
    int primera = 1;
    for (p = s; ; p++) {
        WCHAR c = *p;
        int letra = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= 0xC0 && c <= 0xFE && c != 0xD7 && c != 0xF7);
        if (letra) {
            if (p == ini) { if (c >= L'a' && c <= L'z') *p -= 32; else if (c >= 0xE0 && c <= 0xFE) *p -= 32; }
            else { if (c >= L'A' && c <= L'Z') *p += 32; else if (c >= 0xC0 && c <= 0xDE) *p += 32; }
            continue;
        }
        /* fin de palabra: las de enlace van en minúscula (salvo la primera o "A-23") */
        if (p > ini && !primera && c != L'-' && c != L'.') {
            unsigned k, n = (unsigned)(p - ini);
            for (k = 0; k < sizeof(enlace) / sizeof(enlace[0]); k++)
                if (wcslen(enlace[k]) == n && (*ini == enlace[k][0] - 32) && !wcsncmp(ini + 1, enlace[k] + 1, n - 1)) *ini += 32;
        }
        if (p > ini) primera = 0;
        if (!c) break;
        ini = p + 1;
        if (c >= L'0' && c <= L'9') ini = p + 2;   /* "4ª" no lleva mayúscula detrás de un número */
    }
}

/* ======================= geografía ======================= */

static double rad(double g) { return g * PI / 180; }

static double distanciaKm(double la1, double lo1, double la2, double lo2)
{
    double a = sin(rad(la2 - la1) / 2), b = sin(rad(lo2 - lo1) / 2);
    a = a * a + cos(rad(la1)) * cos(rad(la2)) * b * b;
    if (a > 1) a = 1;
    return 12742 * asin(sqrt(a));
}

/* rumbo en grados (0 = norte, 90 = este) */
static double rumbo(double la1, double lo1, double la2, double lo2)
{
    double y = sin(rad(lo2 - lo1)) * cos(rad(la2));
    double x = cos(rad(la1)) * sin(rad(la2)) - sin(rad(la1)) * cos(rad(la2)) * cos(rad(lo2 - lo1));
    double r = atan2(y, x) * 180 / PI;
    return r < 0 ? r + 360 : r;
}

static const WCHAR *PUNTO_CORTO[8] = { L"N", L"NE", L"E", L"SE", L"S", L"SO", L"O", L"NO" };
static const WCHAR *PUNTO_LARGO[8] = { L"al norte", L"al noreste", L"al este", L"al sureste",
                                       L"al sur", L"al suroeste", L"al oeste", L"al noroeste" };
static int octante(double r) { return ((int)((r + 22.5) / 45)) % 8; }

/* ======================= capa de dibujo ======================= */

#ifdef PREVIEW
static cairo_t *cr;
static void col(COLORREF c)
{ cairo_set_source_rgb(cr, GetRValue(c)/255.0, GetGValue(c)/255.0, GetBValue(c)/255.0); }
static void d_rect(int x, int y, int w, int h, COLORREF c)
{ if (w <= 0 || h <= 0) return; cairo_new_path(cr); col(c); cairo_rectangle(cr, x, y, w, h); cairo_fill(cr); }
static void d_rrect(int x, int y, int w, int h, int r, COLORREF c)
{
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r < 1) { d_rect(x, y, w, h, c); return; }
    cairo_new_path(cr); col(c); cairo_new_sub_path(cr);
    cairo_arc(cr, x+w-r, y+r, r, -PI/2, 0);   cairo_arc(cr, x+w-r, y+h-r, r, 0, PI/2);
    cairo_arc(cr, x+r, y+h-r, r, PI/2, PI);   cairo_arc(cr, x+r, y+r, r, PI, 3*PI/2);
    cairo_close_path(cr); cairo_fill(cr);
}
static void d_ellipse(int x, int y, int w, int h, COLORREF c)
{
    if (w <= 0 || h <= 0) return;
    cairo_new_path(cr); col(c); cairo_save(cr); cairo_translate(cr, x + w/2.0, y + h/2.0);
    cairo_scale(cr, w/2.0, h/2.0); cairo_arc(cr, 0, 0, 1, 0, 2*PI); cairo_restore(cr); cairo_fill(cr);
}
static void d_ring(int cx, int cy, int r, int t, COLORREF c)
{ cairo_new_path(cr); col(c); cairo_set_line_width(cr, t); cairo_arc(cr, cx, cy, r, 0, 2*PI); cairo_stroke(cr); }
static void d_poly(const int *px, const int *py, int n, COLORREF c)
{
    int i; cairo_new_path(cr); col(c); cairo_move_to(cr, px[0], py[0]);
    for (i = 1; i < n; i++) cairo_line_to(cr, px[i], py[i]);
    cairo_close_path(cr); cairo_fill(cr);
}
static void d_line(int x1, int y1, int x2, int y2, int t, COLORREF c)
{
    cairo_new_path(cr);
    col(c); cairo_set_line_width(cr, t); cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_move_to(cr, x1, y1); cairo_line_to(cr, x2, y2); cairo_stroke(cr);
}
static void w2u(const WCHAR *w, char *o, int max)
{
    char *fin = o + max - 4;
    while (*w && o < fin) { unsigned c = (unsigned)*w++;
        if (c < 0x80) *o++ = (char)c;
        else if (c < 0x800) { *o++ = (char)(0xC0|(c>>6)); *o++ = (char)(0x80|(c&63)); }
        else { *o++ = (char)(0xE0|(c>>12)); *o++ = (char)(0x80|((c>>6)&63)); *o++ = (char)(0x80|(c&63)); } }
    *o = 0;
}
static void fuente(int alto, int negrita)
{
    cairo_select_font_face(cr, "DejaVu Sans", CAIRO_FONT_SLANT_NORMAL,
                           negrita ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, alto);
}
static int d_medir(const WCHAR *s, int alto, int negrita)
{
    char u[1024]; cairo_text_extents_t e;
    w2u(s, u, sizeof(u)); fuente(alto, negrita);
    cairo_text_extents(cr, u, &e);
    return (int)(e.x_advance + 0.5);
}
static void d_text1(int x, int y, int w, int h, const WCHAR *s, int alto, int negrita, COLORREF c, int al)
{
    char u[1024]; cairo_text_extents_t e; cairo_font_extents_t fe; double tx;
    w2u(s, u, sizeof(u)); fuente(alto, negrita);
    cairo_text_extents(cr, u, &e); cairo_font_extents(cr, &fe);
    tx = al == 0 ? x : al == 1 ? x + (w - e.x_advance)/2 : x + w - e.x_advance;
    col(c); cairo_move_to(cr, tx, y + h/2.0 + (fe.ascent - fe.descent)/2);
    cairo_show_text(cr, u);
}
#else
static HDC g_dc;
static void d_rect(int x, int y, int w, int h, COLORREF c)
{
    RECT r; HBRUSH b;
    if (w <= 0 || h <= 0) return;
    b = CreateSolidBrush(c);
    r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
    FillRect(g_dc, &r, b); DeleteObject(b);
}
static void selFill(COLORREF c, HBRUSH *b, HGDIOBJ *ob, HGDIOBJ *op)
{
    *b = CreateSolidBrush(c);
    *ob = SelectObject(g_dc, *b);
    *op = SelectObject(g_dc, GetStockObject(NULL_PEN));
}
static void unselFill(HBRUSH b, HGDIOBJ ob, HGDIOBJ op)
{ SelectObject(g_dc, ob); SelectObject(g_dc, op); DeleteObject(b); }
static void d_rrect(int x, int y, int w, int h, int r, COLORREF c)
{
    HBRUSH b; HGDIOBJ ob, op;
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r < 1) { d_rect(x, y, w, h, c); return; }
    selFill(c, &b, &ob, &op); RoundRect(g_dc, x, y, x+w+1, y+h+1, 2*r, 2*r); unselFill(b, ob, op);
}
static void d_ellipse(int x, int y, int w, int h, COLORREF c)
{
    HBRUSH b; HGDIOBJ ob, op;
    if (w <= 0 || h <= 0) return;
    selFill(c, &b, &ob, &op); Ellipse(g_dc, x, y, x+w+1, y+h+1); unselFill(b, ob, op);
}
static void d_poly(const int *px, const int *py, int n, COLORREF c)
{
    POINT p[64]; int i; HBRUSH b; HGDIOBJ ob, op;
    for (i = 0; i < n && i < 64; i++) { p[i].x = px[i]; p[i].y = py[i]; }
    selFill(c, &b, &ob, &op); Polygon(g_dc, p, i); unselFill(b, ob, op);
}
static void d_ring(int cx, int cy, int r, int t, COLORREF c)
{
    HPEN p = CreatePen(PS_SOLID, t, c);
    HGDIOBJ op = SelectObject(g_dc, p), ob = SelectObject(g_dc, GetStockObject(NULL_BRUSH));
    Ellipse(g_dc, cx - r, cy - r, cx + r, cy + r);
    SelectObject(g_dc, op); SelectObject(g_dc, ob); DeleteObject(p);
}
static void d_line(int x1, int y1, int x2, int y2, int t, COLORREF c)
{
    POINT p[2]; HPEN pen = CreatePen(PS_SOLID, t, c); HGDIOBJ op = SelectObject(g_dc, pen);
    p[0].x = x1; p[0].y = y1; p[1].x = x2; p[1].y = y2;
    Polyline(g_dc, p, 2);
    SelectObject(g_dc, op); DeleteObject(pen);
}
/* cache de fuentes: crear una fuente en cada texto es lento en la radio */
static struct { int alto, negrita; HFONT f; } g_fuentes[24];
static int g_nfuentes = 0;
static HFONT fuente(int alto, int negrita)
{
    int i;
    LOGFONTW lf;
    for (i = 0; i < g_nfuentes; i++)
        if (g_fuentes[i].alto == alto && g_fuentes[i].negrita == negrita) return g_fuentes[i].f;
    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = -alto; lf.lfWeight = negrita ? FW_BOLD : FW_NORMAL;
    lf.lfQuality = ANTIALIASED_QUALITY; wcscpy(lf.lfFaceName, L"Tahoma");
    if (g_nfuentes == 24) { DeleteObject(g_fuentes[0].f); memmove(g_fuentes, g_fuentes + 1, sizeof(g_fuentes[0]) * 23); g_nfuentes--; }
    g_fuentes[g_nfuentes].alto = alto; g_fuentes[g_nfuentes].negrita = negrita;
    g_fuentes[g_nfuentes].f = CreateFontIndirectW(&lf);
    return g_fuentes[g_nfuentes++].f;
}
static int d_medir(const WCHAR *s, int alto, int negrita)
{
    SIZE sz; HGDIOBJ of = SelectObject(g_dc, fuente(alto, negrita));
    sz.cx = 0;
    GetTextExtentPoint32W(g_dc, s, (int)wcslen(s), &sz);
    SelectObject(g_dc, of);
    return sz.cx;
}
static void d_text1(int x, int y, int w, int h, const WCHAR *s, int alto, int negrita, COLORREF c, int al)
{
    RECT r; HGDIOBJ of = SelectObject(g_dc, fuente(alto, negrita));
    r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
    SetTextColor(g_dc, c); SetBkMode(g_dc, TRANSPARENT);
    DrawTextW(g_dc, s, -1, &r, (al == 0 ? DT_LEFT : al == 1 ? DT_CENTER : DT_RIGHT) |
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    SelectObject(g_dc, of);
}
#endif

/* texto en una línea; si no cabe se recorta con "..."  (al: 0 izq, 1 centro, 2 dcha) */
static void d_text(int x, int y, int w, int h, const WCHAR *s, int alto, int negrita, COLORREF c, int al)
{
    WCHAR t[200];
    int n = (int)wcslen(s), lo, hi;
    if (w <= 0 || !*s) return;
    if (n > 190) n = 190;
    wcsncpy(t, s, n); t[n] = 0;
    if (d_medir(t, alto, negrita) > w) {
        lo = 0; hi = n;
        while (lo < hi) {
            int m = (lo + hi + 1) / 2;
            wcsncpy(t, s, m); t[m] = 0; wcscat(t, L"...");
            if (d_medir(t, alto, negrita) <= w) lo = m; else hi = m - 1;
        }
        while (lo > 0 && s[lo - 1] == L' ') lo--;
        wcsncpy(t, s, lo); t[lo] = 0; wcscat(t, L"...");
        if (lo == 0) return;
    }
    d_text1(x, y, w, h, t, alto, negrita, c, al);
}

static COLORREF mezcla(COLORREF a, COLORREF b, int t /*0..255*/)
{
    return RGB(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t / 255,
               GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t / 255,
               GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t / 255);
}

static void d_grad(int x, int y, int w, int h, COLORREF c1, COLORREF c2)
{
    int i, paso = 3;
    for (i = 0; i < h; i += paso)
        d_rect(x, y + i, w, (i + paso > h) ? h - i : paso, mezcla(c1, c2, i * 255 / (h ? h : 1)));
}

/* color del precio: verde (el más barato) -> amarillo -> rojo (el más caro) */
static COLORREF colorPrecio(double p, double pmin, double pmax)
{
    int t;
    if (pmax - pmin < 0.0005) return C_VERDE;
    t = (int)((p - pmin) * 510 / (pmax - pmin));
    if (t < 0) t = 0;
    if (t > 510) t = 510;
    return t <= 255 ? mezcla(C_VERDE, C_AMARILLO, t) : mezcla(C_AMARILLO, C_ROJO, t - 255);
}

/* ======================= iconos (dibujados por código) ======================= */

/* surtidor de gasolina con su manguera */
static void ico_surtidor(int x, int y, int s, COLORREF c, COLORREF fondo)
{
    int w = s * 58 / 100;
    d_rrect(x + s * 6 / 100, y + s * 4 / 100, w, s * 84 / 100, s / 10, c);               /* cuerpo */
    d_rrect(x + s * 14 / 100, y + s * 13 / 100, w - s * 16 / 100, s * 24 / 100, s / 20, fondo);  /* pantalla */
    d_rect(x, y + s * 86 / 100, s * 70 / 100, s * 12 / 100, c);                          /* base */
    /* manguera y boquerel */
    d_line(x + s * 64 / 100, y + s * 30 / 100, x + s * 82 / 100, y + s * 40 / 100, s / 12 + 1, c);
    d_line(x + s * 82 / 100, y + s * 40 / 100, x + s * 82 / 100, y + s * 72 / 100, s / 12 + 1, c);
    d_line(x + s * 82 / 100, y + s * 72 / 100, x + s * 92 / 100, y + s * 72 / 100, s / 12 + 1, c);
    d_line(x + s * 92 / 100, y + s * 72 / 100, x + s * 92 / 100, y + s * 26 / 100, s / 12 + 1, c);
    d_rrect(x + s * 86 / 100, y + s * 14 / 100, s * 12 / 100, s * 16 / 100, s / 30, c);
}

/* gota de combustible */
static void ico_gota(int cx, int cy, int s, COLORREF c)
{
    int px[3], py[3], r = s * 32 / 100;
    d_ellipse(cx - r, cy + s / 2 - 2 * r, 2 * r, 2 * r, c);
    px[0] = cx; py[0] = cy - s / 2;
    px[1] = cx - r * 96 / 100; py[1] = cy + s / 2 - r * 13 / 10;
    px[2] = cx + r * 96 / 100; py[2] = cy + s / 2 - r * 13 / 10;
    d_poly(px, py, 3, c);
    d_ellipse(cx - r / 2, cy + s / 2 - r * 13 / 10, r / 2, r * 2 / 3, mezcla(c, C_BLANCO, 150));
}

/* chincheta de mapa */
static void ico_pin(int cx, int cy, int s, COLORREF c, COLORREF fondo)
{
    int px[3], py[3], r = s * 34 / 100;
    d_ellipse(cx - r, cy - s / 2, 2 * r, 2 * r, c);
    px[0] = cx - r * 85 / 100; py[0] = cy - s / 2 + r * 13 / 10;
    px[1] = cx + r * 85 / 100; py[1] = py[0];
    px[2] = cx; py[2] = cy + s / 2;
    d_poly(px, py, 3, c);
    d_ellipse(cx - r * 4 / 10, cy - s / 2 + r * 6 / 10, r * 8 / 10, r * 8 / 10, fondo);
}

/* flecha que apunta hacia un rumbo (0 = arriba/norte) */
static void ico_flecha(int cx, int cy, int r, double grados, COLORREF c)
{
    double a = rad(grados), sa = sin(a), ca = cos(a);
    int px[4], py[4], i;
    static const double X[4] = { 0, 0.62, 0, -0.62 }, Y[4] = { -1, 0.8, 0.42, 0.8 };
    for (i = 0; i < 4; i++) {
        double x = X[i] * r, y = Y[i] * r;
        px[i] = cx + (int)(x * ca - y * sa);
        py[i] = cy + (int)(x * sa + y * ca);
    }
    d_poly(px, py, 4, c);
}

/* brújula: círculo con la "N" arriba y flecha al rumbo */
static void ico_brujula(int cx, int cy, int r, double grados, COLORREF c)
{
    int i;
    d_ellipse(cx - r, cy - r, 2 * r, 2 * r, RGB(28, 37, 52));
    d_ring(cx, cy, r, r / 14 + 1, C_LINEA);
    for (i = 0; i < 8; i++) {
        double a = i * PI / 4;
        int l = i % 2 ? r / 10 : r / 6;
        d_line(cx + (int)(sin(a) * (r - l - r / 10)), cy - (int)(cos(a) * (r - l - r / 10)),
               cx + (int)(sin(a) * (r - r / 10)), cy - (int)(cos(a) * (r - r / 10)), r / 20 + 1, C_GRIS2);
    }
    d_text1(cx - r, cy - r + r / 6, 2 * r, r * 30 / 100, L"N", r * 26 / 100, 1, C_ROJO, 1);
    ico_flecha(cx, cy + r / 10, r * 55 / 100, grados, c);
}

/* arco hecho con segmentos (Windows CE no tiene Arc) */
static void d_arco(int cx, int cy, int r, int g1, int g2, int t, COLORREF c)
{
    int g;
    for (g = g1; g < g2; g += 15) {
        int h = g + 15 > g2 ? g2 : g + 15;
        d_line(cx + (int)(cos(rad(g)) * r), cy + (int)(sin(rad(g)) * r),
               cx + (int)(cos(rad(h)) * r), cy + (int)(sin(rad(h)) * r), t, c);
    }
}

/* rectángulo girado "ang" grados alrededor de (cx, cy) */
static void d_rectGirado(int cx, int cy, int w, int h, double ang, COLORREF c)
{
    static const int X[4] = { -1, 1, 1, -1 }, Y[4] = { -1, -1, 1, 1 };
    double a = rad(ang), sa = sin(a), ca = cos(a);
    int px[4], py[4], i;
    for (i = 0; i < 4; i++) {
        double x = X[i] * w / 2.0, y = Y[i] * h / 2.0;
        px[i] = cx + (int)(x * ca - y * sa); py[i] = cy + (int)(x * sa + y * ca);
    }
    d_poly(px, py, 4, c);
}

/* satélite (estado del GPS): cuerpo, dos paneles solares y ondas de señal */
static void ico_satelite(int cx, int cy, int s, COLORREF c)
{
    int d = s * 30 / 100;
    COLORREF panel = mezcla(c, RGB(0, 0, 0), 60);
    cx -= s / 12; cy += s / 12;
    d_line(cx - d, cy + d, cx + d, cy - d, s / 14 + 1, c);                     /* brazos */
    d_rectGirado(cx - d, cy + d, s * 22 / 100, s * 40 / 100, -45, panel);
    d_rectGirado(cx + d, cy - d, s * 22 / 100, s * 40 / 100, -45, panel);
    d_rectGirado(cx, cy, s * 26 / 100, s * 26 / 100, -45, c);                  /* cuerpo */
    d_arco(cx, cy, s * 46 / 100, 200, 250, s / 14 + 1, c);                     /* señal */
    d_arco(cx, cy, s * 62 / 100, 195, 255, s / 14 + 1, c);
}

/* fuente de datos: cilindro (base de datos) */
static void ico_datos(int cx, int cy, int s, COLORREF c, COLORREF fondo)
{
    int w = s * 80 / 100, e = s * 26 / 100, x = cx - w / 2, y = cy - s / 2, i;
    d_rect(x, y + e / 2, w, s - e, c);
    d_ellipse(x, y + s - e, w, e, c);
    for (i = 1; i <= 2; i++) {
        int yy = y + e / 2 + i * (s - e) / 3;
        d_ellipse(x, yy - e / 2, w, e, fondo);
        d_ellipse(x, yy - e / 2 - s / 14 - 1, w, e, c);
    }
    d_ellipse(x, y, w, e, mezcla(c, C_BLANCO, 90));
}

/* diana (radio de búsqueda) */
static void ico_diana(int cx, int cy, int r, COLORREF c)
{
    d_ring(cx, cy, r, r / 5 + 1, c);
    d_ring(cx, cy, r * 55 / 100, r / 5 + 1, c);
    d_ellipse(cx - r / 5, cy - r / 5, 2 * (r / 5), 2 * (r / 5), c);
}

static void ico_reloj(int cx, int cy, int r, COLORREF c)
{
    d_ring(cx, cy, r, r / 5 + 1, c);
    d_line(cx, cy, cx, cy - r * 6 / 10, r / 5 + 1, c);
    d_line(cx, cy, cx + r * 45 / 100, cy + r / 6, r / 5 + 1, c);
}

static void ico_refrescar(int cx, int cy, int r, int t, COLORREF c)
{
    int i, px[3], py[3];
    double a = 0;
    for (i = 0; i < 9; i++) {
        double a1 = (40 + i * 32) * PI / 180, a2 = (40 + (i + 1) * 32) * PI / 180;
        if (i == 8) a2 = 320 * PI / 180;
        d_line(cx + (int)(cos(a1) * r), cy + (int)(sin(a1) * r), cx + (int)(cos(a2) * r), cy + (int)(sin(a2) * r), t, c);
        a = a2;
    }
    px[0] = cx + (int)(cos(a) * (r - t * 1.6)); py[0] = cy + (int)(sin(a) * (r - t * 1.6));
    px[1] = cx + (int)(cos(a) * (r + t * 1.6)); py[1] = cy + (int)(sin(a) * (r + t * 1.6));
    px[2] = cx + (int)(cos(a + 0.55) * r);      py[2] = cy + (int)(sin(a + 0.55) * r);
    d_poly(px, py, 3, c);
}

static void ico_triangulo(int cx, int cy, int s, int dir, COLORREF c) /* dir: 0 izq 1 der 2 arriba 3 abajo */
{
    int px[3], py[3];
    switch (dir) {
    case 0: px[0] = cx - s / 2; py[0] = cy; px[1] = cx + s / 3; py[1] = cy - s / 2; px[2] = cx + s / 3; py[2] = cy + s / 2; break;
    case 1: px[0] = cx + s / 2; py[0] = cy; px[1] = cx - s / 3; py[1] = cy - s / 2; px[2] = cx - s / 3; py[2] = cy + s / 2; break;
    case 2: px[0] = cx; py[0] = cy - s / 3; px[1] = cx - s / 2; py[1] = cy + s / 3; px[2] = cx + s / 2; py[2] = cy + s / 3; break;
    default: px[0] = cx; py[0] = cy + s / 3; px[1] = cx - s / 2; py[1] = cy - s / 3; px[2] = cx + s / 2; py[2] = cy - s / 3; break;
    }
    d_poly(px, py, 3, c);
}

static void ico_sinred(int x, int y, int s, COLORREF c)
{
    int i;
    for (i = 0; i < 4; i++) d_rect(x + i * s / 4, y + s - (i + 1) * s / 4, s / 6 + 1, (i + 1) * s / 4, mezcla(c, C_FONDO, 120));
    d_line(x, y, x + s, y + s, s / 8 + 1, c);
}

/* estrella de 5 puntas */
static void ico_estrella(int cx, int cy, int r, COLORREF c)
{
    int px[10], py[10], i;
    for (i = 0; i < 10; i++) {
        double a = -PI / 2 + i * PI / 5, rr = i % 2 ? r * 0.45 : r;
        px[i] = cx + (int)(cos(a) * rr); py[i] = cy + (int)(sin(a) * rr);
    }
    d_poly(px, py, 10, c);
}

/* moneda de euro */
static void ico_euro(int cx, int cy, int r)
{
    d_ellipse(cx - r, cy - r, 2 * r, 2 * r, RGB(214, 160, 40));
    d_ellipse(cx - r * 8 / 10, cy - r * 8 / 10, r * 16 / 10, r * 16 / 10, RGB(245, 200, 70));
    d_text1(cx - r, cy - r, 2 * r, 2 * r, L"\x20AC", r * 12 / 10, 1, RGB(140, 95, 10), 1);
}

/* ======================= marcas (logo con iniciales y color) ======================= */

typedef struct { const WCHAR *clave, *ini; COLORREF fondo, letra; } MARCA;
static const MARCA MARCAS[] = {
    { L"REPSOL", L"R", RGB(255, 112, 0), RGB(255, 255, 255) },
    { L"CEPSA", L"C", RGB(220, 30, 40), RGB(255, 255, 255) },
    { L"MOEVE", L"M", RGB(0, 170, 140), RGB(255, 255, 255) },
    { L"BP", L"bp", RGB(0, 150, 60), RGB(250, 225, 0) },
    { L"SHELL", L"S", RGB(250, 205, 10), RGB(220, 30, 30) },
    { L"GALP", L"G", RGB(240, 90, 30), RGB(255, 255, 255) },
    { L"PETRONOR", L"P", RGB(200, 20, 40), RGB(255, 255, 255) },
    { L"CAMPSA", L"C", RGB(200, 25, 30), RGB(255, 210, 0) },
    { L"AVIA", L"A", RGB(220, 20, 30), RGB(255, 255, 255) },
    { L"BALLENOIL", L"B", RGB(0, 105, 180), RGB(255, 255, 255) },
    { L"PLENOIL", L"P", RGB(130, 190, 30), RGB(255, 255, 255) },
    { L"PETROPRIX", L"P", RGB(250, 190, 0), RGB(30, 30, 30) },
    { L"CARREFOUR", L"C", RGB(0, 80, 160), RGB(255, 255, 255) },
    { L"ALCAMPO", L"A", RGB(230, 30, 40), RGB(255, 255, 255) },
    { L"EROSKI", L"E", RGB(225, 20, 30), RGB(255, 255, 255) },
    { L"BONAREA", L"b", RGB(0, 120, 60), RGB(255, 255, 255) },
    { L"BON\x00C0REA", L"b", RGB(0, 120, 60), RGB(255, 255, 255) },
    { L"PLENERGY", L"P", RGB(0, 150, 200), RGB(255, 255, 255) },
    { L"DISA", L"D", RGB(0, 80, 160), RGB(255, 210, 0) },
    { L"MEROIL", L"M", RGB(0, 70, 140), RGB(255, 255, 255) },
    { L"PETROCAT", L"P", RGB(0, 110, 70), RGB(255, 255, 255) },
    { L"ESCLATOIL", L"E", RGB(240, 120, 0), RGB(255, 255, 255) },
    { L"VALCARCE", L"V", RGB(0, 100, 170), RGB(255, 255, 255) },
    { L"Q8", L"Q8", RGB(0, 60, 130), RGB(250, 200, 0) },
    { L"TAMOIL", L"T", RGB(230, 120, 20), RGB(255, 255, 255) },
    { L"COOP", L"Co", RGB(70, 140, 60), RGB(255, 255, 255) },
};

static int contiene(const WCHAR *s, const WCHAR *t)
{
    int n = (int)wcslen(t);
    for (; *s; s++) if (!wcsncmp(s, t, n)) return 1;
    return 0;
}

static void ico_marca(int x, int y, int s, const WCHAR *rotulo)
{
    WCHAR m[80], ini[4];
    const MARCA *mc = NULL;
    unsigned i, h = 0;
    COLORREF fondo, letra = C_BLANCO;
    wcsncpy(m, rotulo, 79); m[79] = 0; mayus(m);
    for (i = 0; i < sizeof(MARCAS) / sizeof(MARCAS[0]); i++)
        if (contiene(m, MARCAS[i].clave)) { mc = &MARCAS[i]; break; }
    if (mc) { fondo = mc->fondo; letra = mc->letra; wcscpy(ini, mc->ini); }
    else {
        /* sin marca conocida: color según el nombre e inicial de la primera palabra "útil" */
        static const WCHAR *saltar[] = { L"E.S.", L"ES", L"E.S", L"EESS", L"ESTACION", L"ESTACI\x00D3N", L"DE", L"SERVICIO",
                                         L"SERVICIOS", L"GASOLINERA", L"AREA", L"\x00C1REA", L"LA", L"EL", L"LOS", L"LAS", L"S.L.", L"SL" };
        WCHAR *p = m, *pal;
        COLORREF pal8[8] = { RGB(90, 110, 200), RGB(150, 80, 190), RGB(30, 150, 170), RGB(190, 90, 60),
                             RGB(80, 140, 90), RGB(180, 60, 110), RGB(110, 110, 130), RGB(60, 120, 190) };
        for (i = 0; m[i]; i++) h = h * 31 + m[i];
        fondo = pal8[h % 8];
        ini[0] = L'?'; ini[1] = 0;
        while (*p) {
            unsigned k, salta = 0, n;
            while (*p == L' ' || *p == L'-' || *p == L'"' || *p == L'(') p++;
            pal = p;
            while (*p && *p != L' ' && *p != L'-') p++;
            n = (unsigned)(p - pal);
            if (!n) break;
            for (k = 0; k < sizeof(saltar) / sizeof(saltar[0]); k++)
                if (wcslen(saltar[k]) == n && !wcsncmp(pal, saltar[k], n)) salta = 1;
            if (!salta) { ini[0] = pal[0]; break; }
        }
    }
    d_rrect(x, y, s, s, s / 4, fondo);
    d_rrect(x, y + s * 62 / 100, s, s * 38 / 100, s / 4, mezcla(fondo, RGB(0, 0, 0), 40));
    d_rect(x, y + s * 62 / 100, s, s / 6, mezcla(fondo, RGB(0, 0, 0), 40));
    d_text1(x, y, s, s, ini, wcslen(ini) > 1 ? s * 42 / 100 : s * 56 / 100, 1, letra, 1);
}

/* ======================= estado de la aplicación ======================= */

static int g_W = 800, g_H = 480;
static int g_esc = 100;                 /* escala en % respecto a 800x480 */
#define S(v) ((v) * g_esc / 100)

static int   g_diesel = 0;              /* 0 gasolina 95, 1 diésel */
static int   g_radio = 1;               /* índice en RADIOS */
static int   g_deposito = 62;           /* litros (Tucson 2015: 62 L) */
static int   g_fuente = 0;              /* 0 auto, 1 Ministerio, 2 preciosgasolina.es */
static const WCHAR *FUENTE_BOTON[3] = { L"Auto", L"Ministerio", L"Gasolina hoy" };

static DOC  *g_doc = NULL;              /* respuesta del Worker */
static int   g_cargando = 0;
static WCHAR g_error[160];
static int   g_desp = 0, g_total = 0, g_pulsada = -1;
static int   g_detalle = -1, g_despLista = 0;   /* gasolinera abierta (índice en g_gas) */

/* posición */
enum { GPS_BUSCANDO, GPS_SIN_SENAL, GPS_OK, GPS_NO_HAY, GPS_DESACTIVADO };
static int    g_gpsEstado = GPS_BUSCANDO, g_gpsSat = 0;
static WCHAR  g_gpsFuente[40];                  /* "COM2 4800", "GPS de Windows"... */
static int    g_tienePos = 0, g_origenPos = 0;  /* 0 GPS, 1 última guardada, 2 fija del .ini */
static double g_lat = 0, g_lon = 0;             /* posición actual */
static int    g_buscado = 0;                    /* ya se ha pedido la lista alguna vez */
static double g_bLat = 0, g_bLon = 0;           /* posición de la última búsqueda */

/* gasolineras (apuntan a líneas de g_doc) */
typedef struct { LIN *l; double precio, otro, lat, lon, km, rumbo; } GAS;
#define MAXGAS 300
static GAS   g_gas[MAXGAS];
static int   g_ngas = 0;
static double g_pmin = 0, g_pmax = 0, g_pmedia = 0;

static int altoCab1(void) { return S(62); }
static int altoCab2(void) { return S(46); }
static int altoPie(void)  { return S(30); }
static int altoLista(void) { return g_H - altoCab1() - altoCab2() - altoPie(); }
static int altoFila(void)
{
    int h = altoLista() / 5;
    return h < S(60) ? S(60) : h;
}
static COLORREF colorTipo(void) { return g_diesel ? C_DIESEL : C_G95; }
static const WCHAR *nombreTipo(int d) { return d ? L"Di\x00E9sel" : L"Gasolina 95"; }

static const LIN *cabecera(void)
{
    if (g_doc && g_doc->nl > 0 && es(&g_doc->l[0], L"D")) return &g_doc->l[0];
    return NULL;
}

/* distancias y rumbos desde la posición actual */
static void recalculaDistancias(void)
{
    int i;
    double la = g_tienePos ? g_lat : g_bLat, lo = g_tienePos ? g_lon : g_bLon;
    for (i = 0; i < g_ngas; i++) {
        g_gas[i].km = distanciaKm(la, lo, g_gas[i].lat, g_gas[i].lon);
        g_gas[i].rumbo = rumbo(la, lo, g_gas[i].lat, g_gas[i].lon);
    }
}

static void construyeLista(void)
{
    int i;
    double suma = 0;
    g_ngas = 0;
    if (!g_doc) return;
    for (i = 0; i < g_doc->nl && g_ngas < MAXGAS; i++) {
        LIN *l = &g_doc->l[i];
        GAS *g;
        if (!es(l, L"G")) continue;
        g = &g_gas[g_ngas++];
        g->l = l;
        g->precio = wnum(F(l, 1));
        g->otro = wnum(F(l, 2));
        g->lat = wnum(F(l, 3));
        g->lon = wnum(F(l, 4));
        g->km = wnum(F(l, 10));
        g->rumbo = 0;
        capitaliza(l->c[6]);
        capitaliza(l->c[7]);
        suma += g->precio;
    }
    if (g_ngas) {
        g_pmin = g_gas[0].precio; g_pmax = g_gas[0].precio;
        for (i = 1; i < g_ngas; i++) {
            if (g_gas[i].precio < g_pmin) g_pmin = g_gas[i].precio;
            if (g_gas[i].precio > g_pmax) g_pmax = g_gas[i].precio;
        }
        g_pmedia = suma / g_ngas;
    }
    recalculaDistancias();
}

static void calculaTotal(void)
{
    int max;
    g_total = g_detalle >= 0 ? 0 : g_ngas * altoFila();
    max = g_total - altoLista();
    if (g_desp > max) g_desp = max;
    if (g_desp < 0) g_desp = 0;
}

/* ======================= pintado ======================= */

enum { B_G95 = 1, B_DIESEL, B_RADIO0 = 10, B_ACT = 20, B_SALIR, B_VOLVER, B_SUBIR, B_BAJAR, B_FUENTE };
typedef struct { int x, y, w, h, id; } BOTON;
static BOTON g_bot[32];
static int g_nbot = 0, g_botPulsado = 0;

static void boton(int x, int y, int w, int h, int id)
{
    if (g_nbot < 32) { g_bot[g_nbot].x = x; g_bot[g_nbot].y = y; g_bot[g_nbot].w = w; g_bot[g_nbot].h = h; g_bot[g_nbot].id = id; g_nbot++; }
}
static COLORREF fondoBoton(int id, COLORREF c) { return g_botPulsado == id ? C_PULSADO : c; }

/* medalla con el puesto: oro, plata, bronce, y gris para el resto */
static void pintaPuesto(int cx, int cy, int r, int n)
{
    WCHAR s[8];
    COLORREF c = n == 1 ? RGB(240, 190, 40) : n == 2 ? RGB(185, 195, 210) : n == 3 ? RGB(205, 125, 70) : RGB(44, 55, 74);
    s[0] = 0; catInt(s, n);
    if (n <= 3) {
        int px[3], py[3];
        /* cintas */
        px[0] = cx - r * 7 / 10; py[0] = cy - r * 3 / 2; px[1] = cx - r / 5; py[1] = cy - r * 3 / 2; px[2] = cx + r / 6; py[2] = cy;
        d_poly(px, py, 3, RGB(200, 50, 60));
        px[0] = cx + r * 7 / 10; px[1] = cx + r / 5; px[2] = cx - r / 6;
        d_poly(px, py, 3, RGB(40, 100, 200));
        d_ellipse(cx - r, cy - r, 2 * r, 2 * r, mezcla(c, RGB(0, 0, 0), 60));
        d_ellipse(cx - r + 2, cy - r + 2, 2 * r - 4, 2 * r - 4, c);
    } else d_ellipse(cx - r, cy - r, 2 * r, 2 * r, c);
    d_text1(cx - r, cy - r, 2 * r, 2 * r, s, n < 100 ? r * 9 / 10 : r * 7 / 10, 1, n <= 3 ? RGB(40, 30, 10) : C_GRIS, 1);
}

static void pintaGasolinera(GAS *g, int idx, int y, int w, int h, int pulsada)
{
    LIN *l = g->l;
    WCHAR s[200];
    int m = S(8), x, wp = S(150), wd = S(112), cy = y + h / 2;
    COLORREF cp = colorPrecio(g->precio, g_pmin, g_pmax);
    (void)pulsada;
    /* franja de color del precio a la izquierda */
    d_rect(0, y, S(4), h, cp);
    pintaPuesto(S(28), cy + S(2), S(15), idx + 1);
    x = S(52);
    ico_marca(x, cy - S(22), S(44), F(l, 5));
    x += S(56);
    /* nombre + dirección */
    {
        int wn = w - x - wp - wd - m;
        wcsncpy(s, F(l, 5), 190); s[190] = 0;
        d_text(x, y + h * 12 / 100, wn, h * 40 / 100, s, S(19), 1, C_BLANCO, 0);
        wcsncpy(s, F(l, 6), 120); s[120] = 0;
        if (F(l, 7)[0]) { wcscat(s, L" \x00B7 "); wcsncat(s, F(l, 7), 60); }
        d_text(x, y + h * 52 / 100, wn, h * 36 / 100, s, S(14), 0, C_GRIS, 0);
        if (!wcscmp(F(l, 12), L"R")) {
            int tw = d_medir(L"SOCIOS", S(11), 1) + S(10);
            d_rrect(x + wn - tw, y + S(4), tw, S(16), S(4), RGB(120, 60, 150));
            d_text1(x + wn - tw, y + S(4), tw, S(16), L"SOCIOS", S(11), 1, C_BLANCO, 1);
        }
    }
    /* distancia con flecha de dirección */
    x = w - wp - wd;
    d_rrect(x, y + h * 18 / 100, wd - S(10), h * 64 / 100, S(10), RGB(28, 38, 54));
    ico_flecha(x + S(20), cy, S(12), g->rumbo, C_AZUL);
    s[0] = 0; catKm(s, g->km);
    d_text(x + S(34), y + h * 18 / 100, wd - S(46), h * 36 / 100, s, S(16), 1, C_BLANCO, 0);
    d_text(x + S(34), y + h * 48 / 100, wd - S(46), h * 30 / 100, PUNTO_CORTO[octante(g->rumbo)], S(12), 0, C_GRIS, 0);
    /* precio */
    x = w - wp;
    s[0] = 0; catPrecio(s, g->precio);
    {
        int tp = S(30), tw = d_medir(s, tp, 1), te = d_medir(L"\x20AC", S(17), 1);
        int x0 = x + wp - m - te - S(3) - tw;
        d_text1(x0, y + h * 6 / 100, tw + S(2), h * 56 / 100, s, tp, 1, cp, 0);
        d_text1(x0 + tw + S(3), y + h * 12 / 100, te + S(2), h * 50 / 100, L"\x20AC", S(17), 1, cp, 0);
    }
    if (idx == 0 || g->precio - g_pmin < 0.0005) {
        int tw = d_medir(L"LA M\x00C1S BARATA", S(11), 1) + S(26);
        d_rrect(x + wp - m - tw, y + h * 64 / 100, tw, S(20), S(10), mezcla(C_VERDE, C_FONDO, 150));
        ico_estrella(x + wp - m - tw + S(11), y + h * 64 / 100 + S(10), S(7), C_VERDE);
        d_text1(x + wp - m - tw + S(20), y + h * 64 / 100, tw - S(22), S(20), L"LA M\x00C1S BARATA", S(11), 1, C_VERDE, 0);
    } else {
        wcscpy(s, L"+"); catPrecio(s, g->precio - g_pmin); wcscat(s, L" \x20AC/L");
        d_text(x, y + h * 62 / 100, wp - m, h * 30 / 100, s, S(13), 0, mezcla(cp, C_GRIS, 120), 2);
    }
    d_rect(S(4), y + h - 1, w - S(4), 1, C_LINEA);
}

static int anchoBarraDesp(void) { return S(56); }

static void pintaBarraDesp(int x, int y, int w, int h)
{
    int max = g_total - h, cx = x + w / 2;
    d_rect(x, y, w, h, C_BARRA);
    d_rrect(x + S(5), y + S(6), w - S(10), h / 2 - S(9), S(8), fondoBoton(B_SUBIR, C_BOTON));
    d_rrect(x + S(5), y + h / 2 + S(3), w - S(10), h / 2 - S(9), S(8), fondoBoton(B_BAJAR, C_BOTON));
    ico_triangulo(cx, y + h / 4, S(24), 2, g_desp > 0 ? C_BLANCO : C_GRIS2);
    ico_triangulo(cx, y + h * 3 / 4, S(24), 3, g_desp < max ? C_BLANCO : C_GRIS2);
    boton(x, y, w, h / 2, B_SUBIR);
    boton(x, y + h / 2, w, h - h / 2, B_BAJAR);
    if (max > 0) {
        int alto = h * h / g_total, pos;
        if (alto < S(30)) alto = S(30);
        pos = (int)((long)(h - alto) * g_desp / max);
        d_rrect(x + 1, y + pos, S(4), alto, S(2), colorTipo());
    }
}

/* fila 1: logo, selector de combustible, actualizar y salir */
static void pintaCabecera1(int W, int h)
{
    int m = S(6), alto = h - 2 * m, x, i, cerrar = alto, act = S(64), sw, sx;
    d_grad(0, 0, W, h, RGB(24, 32, 46), RGB(14, 19, 28));
    /* logo */
    d_rrect(m, m, alto, alto, S(10), colorTipo());
    ico_surtidor(m + alto * 22 / 100, m + alto * 18 / 100, alto * 64 / 100, RGB(255, 255, 255), colorTipo());
    d_text(m + alto + S(10), m - S(1), S(200), alto * 58 / 100, L"Gasolineras", S(21), 1, C_BLANCO, 0);
    d_text(m + alto + S(10), m + alto * 52 / 100, S(200), alto * 44 / 100, L"m\x00E1s baratas cerca de ti", S(13), 0, C_GRIS, 0);
    /* salir */
    x = W - cerrar - m;
    d_rrect(x, m, cerrar, alto, S(10), fondoBoton(B_SALIR, RGB(170, 45, 45)));
    d_line(x + cerrar * 32 / 100, m + alto * 32 / 100, x + cerrar * 68 / 100, m + alto * 68 / 100, S(5), C_BLANCO);
    d_line(x + cerrar * 68 / 100, m + alto * 32 / 100, x + cerrar * 32 / 100, m + alto * 68 / 100, S(5), C_BLANCO);
    boton(x - m / 2, 0, cerrar + m + m / 2, h, B_SALIR);
    /* actualizar */
    x -= act + m;
    d_rrect(x, m, act, alto, S(10), fondoBoton(B_ACT, C_BOTON));
    ico_refrescar(x + act / 2, m + alto / 2, S(14), S(4), g_cargando ? colorTipo() : C_BLANCO);
    boton(x, 0, act, h, B_ACT);
    /* selector gasolina / diésel (segmentado) */
    sw = S(410); sx = x - m * 2 - sw;
    d_rrect(sx, m, sw, alto, S(12), C_BARRA);
    for (i = 0; i < 2; i++) {
        int bx = sx + S(4) + i * (sw - S(8)) / 2, bw = (sw - S(8)) / 2, sel = i == g_diesel, id = i ? B_DIESEL : B_G95;
        COLORREF c = i ? C_DIESEL : C_G95;
        if (sel) d_rrect(bx, m + S(4), bw, alto - S(8), S(10), fondoBoton(id, mezcla(C_BOTON, c, 120)));
        else if (g_botPulsado == id) d_rrect(bx, m + S(4), bw, alto - S(8), S(10), C_PULSADO);
        ico_gota(bx + S(24), m + alto / 2, S(24), sel ? c : mezcla(c, C_FONDO, 110));
        d_text(bx + S(42), m, bw - S(46), alto, nombreTipo(i), S(17), 1, sel ? C_BLANCO : C_GRIS, 0);
        boton(bx, 0, bw, h, id);
    }
}

/* fila 2: radio de búsqueda y resumen */
static void pintaCabecera2(int W, int y, int h)
{
    int m = S(5), x = S(10), i, cw = S(70);
    WCHAR s[80];
    d_rect(0, y, W, h, RGB(17, 23, 33));
    d_rect(0, y + h - 1, W, 1, C_LINEA);
    ico_diana(x + S(12), y + h / 2, S(11), C_GRIS);
    d_text(x + S(30), y, S(60), h, L"Radio", S(15), 1, C_GRIS, 0);
    x += S(84);
    for (i = 0; i < 5; i++) {
        int sel = i == g_radio, id = B_RADIO0 + i;
        s[0] = 0; catInt(s, RADIOS[i]); wcscat(s, L" km");
        d_rrect(x, y + m, cw - S(6), h - 2 * m, (h - 2 * m) / 2,
                fondoBoton(id, sel ? colorTipo() : C_BOTON));
        d_text1(x, y + m, cw - S(6), h - 2 * m, s, S(16), 1, sel ? RGB(15, 20, 28) : C_BLANCO, 1);
        boton(x, y, cw, h, id);
        x += cw;
    }
    /* fuente de datos (se cambia pulsando) */
    {
        int fw = S(150);
        x += S(6);
        d_rrect(x, y + m, fw, h - 2 * m, S(10), fondoBoton(B_FUENTE, C_BOTON));
        ico_datos(x + S(18), y + h / 2, S(18), C_AZUL, C_BOTON);
        d_text(x + S(32), y + m, fw - S(36), (h - 2 * m) * 45 / 100 + S(2), L"Fuente", S(11), 0, C_GRIS, 0);
        d_text(x + S(32), y + m + (h - 2 * m) * 40 / 100, fw - S(36), (h - 2 * m) * 60 / 100, FUENTE_BOTON[g_fuente], S(14), 1, C_BLANCO, 0);
        boton(x, y, fw, h, B_FUENTE);
    }
    /* resumen a la derecha */
    if (g_ngas && g_detalle < 0) {
        const LIN *d = cabecera();
        int tot = d ? (int)wnum(F(d, 6)) : g_ngas, tw;
        WCHAR t[60];
        s[0] = 0; catInt(s, tot);
        if (d && F(d, 8)[0] == L'p' && tot >= 50) wcscat(s, L" m\x00E1s baratas");
        else wcscat(s, tot == 1 ? L" gasolinera" : L" gasolineras");
        wcscpy(t, L"media "); catPrecio(t, g_pmedia); wcscat(t, L" \x20AC");
        tw = d_medir(s, S(15), 1);
        i = d_medir(t, S(13), 0);
        if (i > tw) tw = i;
        d_text(W - S(12) - tw, y + S(2), tw, h / 2, s, S(15), 1, C_BLANCO, 2);
        d_text(W - S(12) - tw, y + h / 2 - S(2), tw, h / 2, t, S(13), 0, C_GRIS, 2);
        if (W - S(12) - tw - S(30) > x + S(160))
            ico_surtidor(W - S(12) - tw - S(30), y + h / 2 - S(11), S(22), colorTipo(), RGB(17, 23, 33));
    }
}

static void pintaPie(int W, int y, int h)
{
    WCHAR s[200];
    int x = S(10), isz = S(16), i;
    const LIN *d = cabecera();
    COLORREF cg;
    d_rect(0, y, W, h, C_BARRA);
    d_rect(0, y, W, 1, C_LINEA);
    if (g_cargando) {
        ico_refrescar(x + isz / 2, y + h / 2, isz / 2, S(2), C_GRIS);
        d_text(x + isz + S(8), y, W / 2, h, L"Buscando gasolineras...", S(13), 0, C_GRIS, 0);
        x = W / 2;
    } else if (g_error[0]) {
        ico_sinred(x, y + (h - isz) / 2, isz, C_ROJO);
        wcscpy(s, L"Sin conexi\x00F3n: "); wcscat(s, g_error);
        d_text(x + isz + S(8), y, W / 2 - isz, h, s, S(13), 0, RGB(255, 130, 120), 0);
        x = W / 2 + S(10);
    }
    /* estado del GPS */
    cg = g_gpsEstado == GPS_OK ? C_VERDE : g_gpsEstado == GPS_SIN_SENAL ? C_AMARILLO : C_GRIS2;
    ico_satelite(x + isz / 2, y + h / 2, isz, cg);
    switch (g_gpsEstado) {
    case GPS_OK:
        wcscpy(s, L"GPS ");
        if (g_gpsSat > 0) { catInt(s, g_gpsSat); wcscat(s, L" sat. "); }
        break;
    case GPS_SIN_SENAL:  wcscpy(s, L"GPS sin se\x00F1" L"al "); break;
    case GPS_BUSCANDO:   wcscpy(s, L"Buscando GPS... "); break;
    case GPS_DESACTIVADO: wcscpy(s, L"GPS desactivado "); break;
    default:             wcscpy(s, L"No se encuentra el GPS "); break;
    }
    if (g_gpsFuente[0] && (g_gpsEstado == GPS_OK || g_gpsEstado == GPS_SIN_SENAL)) { wcscat(s, L"("); wcscat(s, g_gpsFuente); wcscat(s, L") "); }
    if (g_tienePos) {
        if (g_origenPos == 1 && g_gpsEstado != GPS_OK) wcscat(s, L"\x00B7 \x00FAltima posici\x00F3n ");
        else if (g_origenPos == 2) wcscat(s, L"\x00B7 posici\x00F3n fija ");
        catDec(s, fabs(g_lat), 4, L','); wcscat(s, g_lat >= 0 ? L" N  " : L" S  ");
        catDec(s, fabs(g_lon), 4, L','); wcscat(s, g_lon >= 0 ? L" E" : L" O");
    }
    i = W - x - isz - S(20);
    if (d && F(d, 5)[0]) {
        WCHAR t[80];
        int tw;
        /* preciosgasolina.es pide citarla (licencia CC BY 4.0) */
        wcscpy(t, F(d, 8)[0] == L'p' ? L"preciosgasolina.es (datos del Ministerio): " : L"Precios del Ministerio: ");
        wcsncat(t, F(d, 5), 16);
        tw = d_medir(t, S(12), 0);
        if (tw > W - x - S(300)) {   /* no cabe: solo la fecha */
            wcscpy(t, F(d, 8)[0] == L'p' ? L"preciosgasolina.es " : L"Ministerio ");
            wcsncat(t, F(d, 5), 16);
            tw = d_medir(t, S(12), 0);
        }
        if (tw < W - x - S(260)) {
            ico_reloj(W - S(14) - tw - S(10), y + h / 2, S(6), C_GRIS2);
            d_text(W - S(10) - tw, y, tw, h, t, S(12), 0, C_GRIS2, 0);
            i -= tw + S(30);
        }
    }
    d_text(x + isz + S(8), y, i, h, s, S(13), 0, cg == C_GRIS2 ? C_GRIS : cg, 0);
}

/* tarjeta de precio en el detalle */
static void tarjetaPrecio(int x, int y, int w, int h, int diesel, double p, int sel)
{
    WCHAR s[40];
    COLORREF c = diesel ? C_DIESEL : C_G95;
    d_rrect(x, y, w, h, S(14), sel ? mezcla(C_FILA1, c, 50) : C_FILA1);
    if (sel) d_rrect(x, y, S(6), h, S(3), c);
    ico_gota(x + S(30), y + S(28), S(26), c);
    d_text(x + S(50), y + S(8), w - S(60), S(40), nombreTipo(diesel), S(17), 1, sel ? C_BLANCO : C_GRIS, 0);
    if (p > 0) {
        int tw;
        s[0] = 0; catPrecio(s, p);
        tw = d_medir(s, S(40), 1);
        d_text1(x + S(18), y + S(48), tw + S(4), h - S(56), s, S(40), 1, C_BLANCO, 0);
        d_text1(x + S(24) + tw, y + S(54), S(60), h - S(56), L"\x20AC/L", S(17), 1, C_GRIS, 0);
    } else d_text(x + S(18), y + S(48), w - S(30), h - S(56), L"Sin precio", S(20), 1, C_GRIS2, 0);
}

static void pintaDetalle(int x0, int y0, int w, int h)
{
    GAS *g = &g_gas[g_detalle];
    LIN *l = g->l;
    WCHAR s[200];
    int m = S(14), x, y, cw, bh = S(52), ml = S(150);
    d_rect(x0, y0, w, h, C_FONDO);
    /* volver */
    d_rrect(x0 + m, y0 + m, ml, bh, S(10), fondoBoton(B_VOLVER, C_BOTON));
    ico_triangulo(x0 + m + S(26), y0 + m + bh / 2, S(22), 0, C_BLANCO);
    d_text(x0 + m + S(46), y0 + m, ml - S(50), bh, L"VOLVER", S(17), 1, C_BLANCO, 0);
    boton(x0, y0, ml + 2 * m, bh + 2 * m, B_VOLVER);
    /* logo, nombre y dirección */
    x = x0 + m + ml + S(18);
    ico_marca(x, y0 + m - S(2), S(56), F(l, 5));
    x += S(70);
    wcsncpy(s, F(l, 5), 190); s[190] = 0;
    d_text(x, y0 + m - S(4), w - x - S(170), S(34), s, S(24), 1, C_BLANCO, 0);
    wcsncpy(s, F(l, 6), 120); s[120] = 0;
    if (F(l, 7)[0]) { wcscat(s, L", "); wcsncat(s, F(l, 7), 60); }
    d_text(x, y0 + m + S(28), w - x - S(170), S(26), s, S(15), 0, C_GRIS, 0);
    /* puesto */
    {
        int pw = S(150), px = x0 + w - m - pw;
        d_rrect(px, y0 + m, pw, bh, S(10), C_FILA1);
        pintaPuesto(px + S(28), y0 + m + bh / 2 + S(2), S(15), g_detalle + 1);
        wcscpy(s, L"de "); catInt(s, g_ngas);
        d_text(px + S(52), y0 + m + S(2), pw - S(56), bh / 2, L"Puesto", S(13), 0, C_GRIS, 0);
        d_text(px + S(52), y0 + m + bh / 2 - S(2), pw - S(56), bh / 2, s, S(16), 1, C_BLANCO, 0);
    }
    /* tarjetas de precio */
    y = y0 + m + bh + S(14);
    cw = (w - 3 * m) / 2 - S(90);
    tarjetaPrecio(x0 + m, y, cw, S(110), 0, g_diesel ? g->otro : g->precio, !g_diesel);
    tarjetaPrecio(x0 + 2 * m + cw, y, cw, S(110), 1, g_diesel ? g->precio : g->otro, g_diesel);
    /* brújula con distancia */
    {
        int bx = x0 + 3 * m + 2 * cw, bw = x0 + w - m - bx, r = S(38);
        d_rrect(bx, y, bw, S(110), S(14), C_FILA1);
        ico_brujula(bx + bw / 2, y + S(8) + r, r, g->rumbo, C_AZUL);
        s[0] = 0; catKm(s, g->km); wcscat(s, L" "); wcscat(s, PUNTO_LARGO[octante(g->rumbo)]);
        d_text(bx + S(4), y + S(86), bw - S(8), S(20), s, S(13), 1, C_BLANCO, 1);
    }
    /* datos: depósito, diferencia, horario */
    y += S(110) + S(12);
    {
        int fh = S(36), fx = x0 + m, fw = w - 2 * m, k;
        double dif = (g->precio - g_pmin) * g_deposito;
        for (k = 0; k < 3; k++) d_rrect(fx, y + k * (fh + S(6)), fw, fh, S(10), k % 2 ? C_FILA2 : C_FILA1);
        /* depósito */
        ico_euro(fx + S(20), y + fh / 2, S(11));
        wcscpy(s, L"Llenar el dep\x00F3sito ("); catInt(s, g_deposito); wcscat(s, L" L): ");
        catDec(s, g->precio * g_deposito, 2, L','); wcscat(s, L" \x20AC");
        if (dif >= 0.005) { wcscat(s, L"   \x00B7   "); catDec(s, dif, 2, L','); wcscat(s, L" \x20AC m\x00E1s que en la m\x00E1s barata"); }
        else if (g_ngas > 1) {
            double dm = (g_pmedia - g->precio) * g_deposito;
            if (dm >= 0.005) { wcscat(s, L"   \x00B7   ahorras "); catDec(s, dm, 2, L','); wcscat(s, L" \x20AC frente a la media"); }
        }
        d_text(fx + S(40), y, fw - S(50), fh, s, S(15), 1, dif >= 0.005 ? C_BLANCO : C_VERDE, 0);
        y += fh + S(6);
        /* horario */
        ico_reloj(fx + S(20), y + fh / 2, S(10), C_GRIS);
        wcscpy(s, L"Horario: "); wcsncat(s, F(l, 8)[0] ? F(l, 8) : L"no indicado", 150);
        d_text(fx + S(40), y, fw - S(50), fh, s, S(15), 0, C_BLANCO, 0);
        y += fh + S(6);
        /* coordenadas y margen */
        ico_pin(fx + S(20), y + fh / 2, S(20), C_ROJO, C_FILA1);
        wcscpy(s, L"Coordenadas: "); catDec(s, g->lat, 5, L','); wcscat(s, L", "); catDec(s, g->lon, 5, L',');
        if (!wcscmp(F(l, 11), L"D")) wcscat(s, L"   \x00B7   margen derecho de la carretera");
        else if (!wcscmp(F(l, 11), L"I")) wcscat(s, L"   \x00B7   margen izquierdo de la carretera");
        if (!wcscmp(F(l, 12), L"R")) wcscat(s, L"   \x00B7   venta solo a socios");
        d_text(fx + S(40), y, fw - S(50), fh, s, S(14), 0, C_GRIS, 0);
    }
}

/* pantalla vacía con un icono grande y dos líneas de texto */
static void pintaAviso(int w, int y0, int hl)
{
    const WCHAR *t1 = L"", *t2 = L"";
    WCHAR b1[120], b2[160];
    int cy = y0 + hl * 34 / 100, r = S(34);
    if (!g_tienePos) {
        t1 = g_gpsEstado == GPS_NO_HAY || g_gpsEstado == GPS_DESACTIVADO ? L"No se encuentra el GPS" : L"Esperando la posici\x00F3n del GPS...";
        t2 = g_gpsEstado == GPS_SIN_SENAL ? L"El GPS funciona pero a\x00FAn no tiene se\x00F1" L"al de los sat\x00E9lites"
           : g_gpsEstado == GPS_NO_HAY ? L"Cierra el navegador o pon el puerto del GPS (o una posici\x00F3n fija) en PrecioGasolina.ini"
           : L"Buscando el receptor GPS de la radio";
        ico_satelite(w / 2, cy, r * 2, g_gpsEstado == GPS_SIN_SENAL ? C_AMARILLO : C_GRIS);
    } else if (g_cargando) {
        t1 = L"Buscando gasolineras..."; t2 = L"Consultando los precios oficiales (Ministerio / preciosgasolina.es)";
        ico_surtidor(w / 2 - r, cy - r, 2 * r, colorTipo(), C_FONDO);
    } else if (g_error[0]) {
        t1 = L"No se pudieron descargar los precios"; t2 = g_error;
        ico_sinred(w / 2 - r, cy - r, 2 * r, C_ROJO);
    } else if (g_buscado) {
        wcscpy(b1, L"No hay gasolineras con "); wcscat(b1, nombreTipo(g_diesel));
        wcscat(b1, L" a menos de "); catInt(b1, RADIOS[g_radio]); wcscat(b1, L" km");
        wcscpy(b2, g_radio < 4 ? L"Prueba con un radio de b\x00FAsqueda mayor" : L"Prueba con el otro combustible");
        t1 = b1; t2 = b2;
        ico_pin(w / 2, cy, 2 * r, C_GRIS, C_FONDO);
    }
    d_text(S(10), cy + r + S(16), w - S(20), S(32), t1, S(19), 1, C_BLANCO, 1);
    d_text(S(10), cy + r + S(48), w - S(20), S(28), t2, S(14), 0, C_GRIS, 1);
}

static void pinta(int W, int H)
{
    int h1 = altoCab1(), h2 = altoCab2(), hp = altoPie(), y0 = h1 + h2, hl = H - y0 - hp;
    int ab = anchoBarraDesp(), wl = W - ab, y, i, hf = altoFila();
    g_nbot = 0;
    d_rect(0, 0, W, H, C_FONDO);
    if (g_detalle >= 0 && g_detalle < g_ngas) {
        pintaDetalle(0, y0, W, hl);
    } else {
        y = y0 - g_desp;
        for (i = 0; i < g_ngas; i++) {
            if (y + hf > y0 && y < y0 + hl) {
                d_rect(0, y, wl, hf, i == g_pulsada ? C_PULSADO : (i % 2 == 0 ? C_FILA1 : C_FILA2));
                pintaGasolinera(&g_gas[i], i, y, wl, hf, i == g_pulsada);
            }
            y += hf;
        }
        if (!g_ngas) pintaAviso(wl, y0, hl);
        pintaBarraDesp(wl, y0, ab, hl);
    }
    pintaCabecera2(W, h1, h2);
    pintaCabecera1(W, h1);
    pintaPie(W, H - hp, hp);
}

/* ======================= PREVIEW (Linux) ======================= */
#ifdef PREVIEW
static DOC *leeFichero(const char *ruta)
{
    FILE *f = fopen(ruta, "rb");
    static char buf[400000];
    int n;
    if (!f) { fprintf(stderr, "No puedo abrir %s\n", ruta); exit(1); }
    n = (int)fread(buf, 1, sizeof(buf), f);
    fclose(f);
    return doc_parse(buf, n);
}

int main(int argc, char **argv)
{
    int W = argc > 1 ? atoi(argv[1]) : 800, H = argc > 2 ? atoi(argv[2]) : 480, i;
    const char *modo = argc > 4 ? argv[4] : "gps";
    cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H);
    cr = cairo_create(sf);
    g_W = W; g_H = H;
    g_esc = W * 100 / 800 < H * 100 / 480 ? W * 100 / 800 : H * 100 / 480;
    if (!strcmp(modo, "lista") || !strcmp(modo, "detalle")) {
        const LIN *d;
        g_doc = leeFichero(argv[5]);
        d = cabecera();
        if (d) {
            g_diesel = !wcscmp(F(d, 1), L"diesel");
            for (i = 0; i < 5; i++) if (RADIOS[i] == (int)wnum(F(d, 2))) g_radio = i;
            g_lat = g_bLat = wnum(F(d, 3)); g_lon = g_bLon = wnum(F(d, 4));
            g_tienePos = 1; g_buscado = 1;
            if (F(d, 8)[0] == L'p') g_fuente = argc > 7 ? atoi(argv[7]) : 0;
            g_gpsEstado = GPS_OK; g_gpsSat = 9; wcscpy(g_gpsFuente, L"COM2 4800");
        } else if (g_doc && g_doc->nl && es(&g_doc->l[0], L"X")) {
            wcsncpy(g_error, F(&g_doc->l[0], 1), 150);
            g_tienePos = 1; g_lat = 42.0438; g_lon = -0.5836;
        }
        construyeLista();
        if (!strcmp(modo, "detalle")) g_detalle = argc > 6 ? atoi(argv[6]) : 0;
        else g_desp = argc > 6 ? atoi(argv[6]) : 0;
        if (g_detalle >= g_ngas) g_detalle = g_ngas - 1;
    }
    else if (!strcmp(modo, "gps")) g_gpsEstado = GPS_SIN_SENAL, wcscpy(g_gpsFuente, L"COM2 4800");
    else if (!strcmp(modo, "error")) {
        wcscpy(g_error, L"no se pudo conectar con el servidor");
        g_tienePos = 1; g_lat = 42.0438; g_lon = -0.5836; g_gpsEstado = GPS_OK; g_gpsSat = 7; wcscpy(g_gpsFuente, L"COM2 4800");
    }
    calculaTotal();
    pinta(W, H);
    cairo_surface_write_to_png(sf, argc > 3 ? argv[3] : "captura.png");
    return 0;
}
#else

/* ======================= configuración y estado guardado ======================= */

#define SERVIDOR_DEFECTO L"http://preciogasolina.cocute.workers.dev"
#define ID_TIMER   1
#define TAM_BUF    (256 * 1024)
#define WM_DATOS   (WM_APP + 1)
#define WM_GPS     (WM_APP + 2)

static HWND  g_hwnd;
static WCHAR g_servidor[300];
static WCHAR g_carpeta[MAX_PATH];        /* carpeta del .exe, con la barra final */
static LONG  g_peticion = 0;
static int   g_segundos = 0, g_segGuardar = 0, g_restringidas = 0;
static int   g_hayFija = 0;
static double g_fijaLat, g_fijaLon;
static int   g_gpsModo = 0;              /* 0 auto, 1 puerto fijo, 2 desactivado */
static int   g_gpsPuerto = 0, g_gpsBaud = 0;   /* puerto fijo (o el último que funcionó) */
static int   g_apiUsar = 1, g_apiIndice = 285569;   /* api5020.dll (radios LG LAN5020) */
static char  g_apiClave[80] = "012asd@%h";

/* posición compartida con el hilo del GPS */
static CRITICAL_SECTION g_cs;
static double g_gLat, g_gLon;
static int    g_gFix = 0, g_gSat = 0, g_gEstado = GPS_BUSCANDO;
static WCHAR  g_gFuente[40];
static volatile LONG g_gpsAviso = 0;

/* lee "lat,lon" */
static int leePos(const char *v, double *la, double *lo)
{
    WCHAR w[80], *c;
    utf8a16(v, (int)strlen(v), w, 79);
    for (c = w; *c && *c != L',' && *c != L';' && *c != L' '; c++) ;
    if (!*c) return 0;
    /* "42.0438,-0.5836": la coma separa; los decimales van con punto */
    *c++ = 0;
    while (*c == L' ' || *c == L',') c++;
    *la = wnum(w); *lo = wnum(c);
    return (*la != 0 || *lo != 0) && fabs(*la) <= 90 && fabs(*lo) <= 180;
}

/* "COM2:4800", "COM3", "no", "auto" */
static void leeGps(const char *v)
{
    if (!strncmp(v, "no", 2) || !strncmp(v, "NO", 2)) { g_gpsModo = 2; return; }
    if (!strncmp(v, "COM", 3) || !strncmp(v, "com", 3)) {
        const char *p = v + 3;
        g_gpsPuerto = atoi(p);
        while (*p >= '0' && *p <= '9') p++;
        while (*p == ':' || *p == ' ' || *p == ',') p++;
        g_gpsBaud = atoi(p);
        if (g_gpsPuerto > 0) g_gpsModo = 1;
    }
}

/* recorre un fichero "clave=valor" llamando a fn por cada línea */
static void leeIni(const WCHAR *nombre, void (*fn)(char *clave, char *valor))
{
    WCHAR ruta[MAX_PATH];
    HANDLE f;
    static char txt[4096];
    DWORD n = 0;
    char *p;
    wcscpy(ruta, g_carpeta); wcscat(ruta, nombre);
    f = CreateFileW(ruta, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    if (ReadFile(f, txt, sizeof(txt) - 1, &n, NULL)) {
        txt[n] = 0;
        p = txt;
        while (*p) {
            char *fin = p, *v, *e;
            while (*fin && *fin != '\n') fin++;
            if (*fin) *fin++ = 0;
            while (*p == ' ' || *p == '\t') p++;
            v = strchr(p, '=');
            if (*p != '#' && *p != ';' && v) {
                *v++ = 0;
                for (e = p + strlen(p); e > p && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
                while (*v == ' ' || *v == '\t') v++;
                for (e = v + strlen(v); e > v && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
                fn(p, v);
            }
            p = fin;
        }
    }
    CloseHandle(f);
}

static void claveConfig(char *k, char *v)
{
    if (!strcmp(k, "servidor")) {
        char *e;
        for (e = v + strlen(v); e > v && e[-1] == '/'; ) *--e = 0;
        if (!strncmp(v, "http", 4)) utf8a16(v, (int)strlen(v), g_servidor, 290);
    }
    else if (!strcmp(k, "gps")) leeGps(v);
    else if (!strcmp(k, "api5020")) g_apiUsar = atoi(v);
    else if (!strcmp(k, "api5020_clave")) { strncpy(g_apiClave, v, 79); g_apiClave[79] = 0; }
    else if (!strcmp(k, "api5020_indice")) g_apiIndice = atoi(v);
    else if (!strcmp(k, "posicion")) g_hayFija = leePos(v, &g_fijaLat, &g_fijaLon);
    else if (!strcmp(k, "deposito")) { int d = atoi(v); if (d >= 10 && d <= 200) g_deposito = d; }
    else if (!strcmp(k, "restringidas")) g_restringidas = (*v == 's' || *v == 'S' || *v == '1');
    else if (!strcmp(k, "combustible")) g_diesel = (*v == 'd' || *v == 'D' || *v == 'g' || *v == 'G');
    else if (!strcmp(k, "fuente")) g_fuente = (*v == 'm' || *v == 'M') ? 1 : (*v == 'p' || *v == 'P' || *v == 'g' || *v == 'G') ? 2 : 0;
    else if (!strcmp(k, "radio")) { int i, r = atoi(v); for (i = 0; i < 5; i++) if (RADIOS[i] == r) g_radio = i; }
}

static int g_ultPuerto = 0, g_ultBaud = 0;
static void claveUltima(char *k, char *v)
{
    if (!strcmp(k, "combustible")) g_diesel = !strcmp(v, "diesel");
    else if (!strcmp(k, "fuente")) g_fuente = !strcmp(v, "ministerio") ? 1 : !strcmp(v, "preciosgasolina") ? 2 : 0;
    else if (!strcmp(k, "radio")) { int i, r = atoi(v); for (i = 0; i < 5; i++) if (RADIOS[i] == r) g_radio = i; }
    else if (!strcmp(k, "posicion")) {
        double la, lo;
        if (leePos(v, &la, &lo)) { g_lat = la; g_lon = lo; g_tienePos = 1; g_origenPos = 1; }
    }
    else if (!strcmp(k, "gps")) {
        const char *p = v;
        if (!strncmp(p, "COM", 3)) {
            g_ultPuerto = atoi(p + 3);
            while (*p && *p != ':') p++;
            if (*p) g_ultBaud = atoi(p + 1);
        }
    }
}

#ifdef CLAVE_RADIO
#include "clave_radio.h"   /* la genera el workflow con los secretos de GitHub */
static void claveInterna(void)
{
    int i, n = (int)sizeof(CLAVE_X);
    if (n > 79) n = 79;
    for (i = 0; i < n; i++) g_apiClave[i] = (char)(CLAVE_X[i] ^ ((CLAVE_SEM + 37 * i) & 0xFF));
    g_apiClave[n] = 0;
    g_apiIndice = CLAVE_INDICE;
}
#endif

static void leeConfig(void)
{
#ifdef CLAVE_RADIO
    claveInterna();   /* el .ini puede cambiarla con api5020_clave / api5020_indice */
#endif
    WCHAR *barra;
    wcscpy(g_servidor, SERVIDOR_DEFECTO);
    GetModuleFileNameW(NULL, g_carpeta, MAX_PATH);
    barra = wcsrchr(g_carpeta, L'\\');
    if (barra) barra[1] = 0; else g_carpeta[0] = 0;
    leeIni(L"PrecioGasolina.ini", claveConfig);
    leeIni(L"ultima.txt", claveUltima);
    if (!g_tienePos && g_hayFija) { g_lat = g_fijaLat; g_lon = g_fijaLon; g_tienePos = 1; g_origenPos = 2; }
    if (g_gpsModo == 2) g_gpsEstado = GPS_DESACTIVADO;
}

static void catA(char *d, const WCHAR *s) { d += strlen(d); while (*s) *d++ = (char)(*s < 128 ? *s : '?'), s++; *d = 0; }

static void guardaEstado(void)
{
    WCHAR ruta[MAX_PATH], w[200];
    char txt[400];
    HANDLE f;
    DWORD n;
    strcpy(txt, "# Lo escribe PrecioGasolina.exe (ultimo combustible, radio y posicion). Se puede borrar.\r\n");
    strcat(txt, "combustible="); strcat(txt, g_diesel ? "diesel" : "95"); strcat(txt, "\r\n");
    w[0] = 0; catInt(w, RADIOS[g_radio]); strcat(txt, "radio="); catA(txt, w); strcat(txt, "\r\n");
    strcat(txt, "fuente="); strcat(txt, g_fuente == 1 ? "ministerio" : g_fuente == 2 ? "preciosgasolina" : "auto"); strcat(txt, "\r\n");
    if (g_tienePos && g_origenPos != 2) {
        w[0] = 0; catDec(w, g_lat, 5, L'.'); wcscat(w, L","); catDec(w, g_lon, 5, L'.');
        strcat(txt, "posicion="); catA(txt, w); strcat(txt, "\r\n");
    }
    if (g_ultPuerto > 0) {
        w[0] = 0; wcscat(w, L"COM"); catInt(w, g_ultPuerto); wcscat(w, L":"); catInt(w, g_ultBaud);
        strcat(txt, "gps="); catA(txt, w); strcat(txt, "\r\n");
    }
    wcscpy(ruta, g_carpeta); wcscat(ruta, L"ultima.txt");
    f = CreateFileW(ruta, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    WriteFile(f, txt, (DWORD)strlen(txt), &n, NULL);
    CloseHandle(f);
}

/* ======================= GPS ======================= */

static void gpsPublica(int estado, int fix, double la, double lo, int sat, const WCHAR *fuente)
{
    EnterCriticalSection(&g_cs);
    g_gEstado = estado;
    if (fix) { g_gLat = la; g_gLon = lo; g_gFix = 1; } else if (estado != GPS_OK) g_gFix = 0;
    if (sat >= 0) g_gSat = sat;
    if (fuente) { wcsncpy(g_gFuente, fuente, 39); g_gFuente[39] = 0; }
    LeaveCriticalSection(&g_cs);
    if (InterlockedExchange((LONG *)&g_gpsAviso, 1) == 0) PostMessageW(g_hwnd, WM_GPS, 0, 0);
}

/* "4203.628" + "N" -> 42.0605 */
static double nmeaGrados(const char *v, const char *h)
{
    double x = atof(v);
    int g = (int)(x / 100);
    double r = g + (x - g * 100) / 60;
    if (*h == 'S' || *h == 'W') r = -r;
    return r;
}

/* procesa una frase NMEA; devuelve 1 si era válida (aunque no tenga posición) */
static int nmea(char *s, double *la, double *lo, int *fix, int *sat)
{
    char *c[20], *p;
    int n = 0, suma = 0;
    if (s[0] != '$') return 0;
    /* comprobación */
    for (p = s + 1; *p && *p != '*'; p++) suma ^= (unsigned char)*p;
    if (*p == '*') {
        int v = (int)strtol(p + 1, NULL, 16);
        if (v != suma) return 0;
        *p = 0;
    } else return 0;
    for (p = s, c[n++] = p; *p && n < 20; p++) if (*p == ',') { *p = 0; c[n++] = p + 1; }
    if (strlen(c[0]) != 6) return 0;
    if (!strcmp(c[0] + 3, "RMC") && n >= 7) {
        if (c[2][0] == 'A' && c[3][0] && c[5][0]) { *la = nmeaGrados(c[3], c[4]); *lo = nmeaGrados(c[5], c[6]); *fix = 1; }
        else *fix = 0;
        return 1;
    }
    if (!strcmp(c[0] + 3, "GGA") && n >= 8) {
        *sat = atoi(c[7]);
        if (atoi(c[6]) > 0 && c[2][0] && c[4][0]) { *la = nmeaGrados(c[2], c[3]); *lo = nmeaGrados(c[4], c[5]); *fix = 1; }
        else *fix = 0;
        return 1;
    }
    return c[0][1] == 'G' || c[0][1] == 'B';   /* otras frases ($GPGSV...) también cuentan como GPS */
}

static HANDLE abrePuerto(int n, int baud)
{
    WCHAR nombre[20];
    HANDLE h;
    DCB dcb;
    COMMTIMEOUTS to;
#ifdef UNDER_CE
    wcscpy(nombre, L"COM"); catInt(nombre, n); wcscat(nombre, L":");
#else
    wcscpy(nombre, L"\\\\.\\COM"); catInt(nombre, n);
#endif
    h = CreateFileW(nombre, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) h = CreateFileW(nombre, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return h;
    memset(&dcb, 0, sizeof(dcb));
    dcb.DCBlength = sizeof(dcb);
    GetCommState(h, &dcb);
    dcb.BaudRate = baud; dcb.ByteSize = 8; dcb.Parity = NOPARITY; dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE; dcb.fParity = FALSE; dcb.fOutxCtsFlow = FALSE; dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE; dcb.fRtsControl = RTS_CONTROL_ENABLE;
    dcb.fOutX = FALSE; dcb.fInX = FALSE;
    SetCommState(h, &dcb);
    memset(&to, 0, sizeof(to));
    to.ReadIntervalTimeout = 50; to.ReadTotalTimeoutConstant = 300;
    SetCommTimeouts(h, &to);
    return h;
}

/* lee del puerto. Si "probar", sale en cuanto ve NMEA válido (1) o tras "ms" sin verlo (0).
   Si no, se queda leyendo y publicando la posición hasta que el puerto falla. */
static int leePuerto(HANDLE h, int probar, int ms, const WCHAR *fuente)
{
    char buf[256], lin[120];
    int nl = 0, validas = 0, fix = 0, sat = -1, ultimoFix = 0;
    DWORD t0 = GetTickCount(), tVisto = GetTickCount(), tPub = 0;
    double la = 0, lo = 0;
    for (;;) {
        DWORD n = 0, i;
        if (!ReadFile(h, buf, sizeof(buf), &n, NULL)) return validas > 0 && !probar ? 2 : 0;
        for (i = 0; i < n; i++) {
            char ch = buf[i];
            if (ch == '$') nl = 0;
            if (ch == '\r' || ch == '\n') {
                lin[nl] = 0;
                if (nl > 6) {
                    int f2 = -1;
                    if (nmea(lin, &la, &lo, &f2, &sat)) {
                        validas++; tVisto = GetTickCount();
                        if (probar && validas >= 2) return 1;
                        if (f2 >= 0) fix = f2;
                        if (!probar && f2 >= 0 && (GetTickCount() - tPub > 900 || fix != ultimoFix)) {
                            gpsPublica(fix ? GPS_OK : GPS_SIN_SENAL, fix, la, lo, sat, fuente);
                            tPub = GetTickCount(); ultimoFix = fix;
                        }
                    }
                }
                nl = 0;
            } else if (nl < (int)sizeof(lin) - 1) lin[nl++] = ch;
            else nl = 0;
        }
        if (probar && GetTickCount() - t0 > (DWORD)ms) return 0;
        if (!probar && GetTickCount() - tVisto > 15000) return 2;   /* dejó de hablar */
        if (!n) Sleep(20);
    }
}

#ifdef UNDER_CE
/* GPS Intermediate Driver (gpsapi.dll): lo usan los navegadores en muchas radios.
   Estructura GPS_POSITION (versión 1, 344 bytes); se lee por desplazamientos. */
typedef HANDLE (WINAPI *T_GPSOpen)(HANDLE, HANDLE, const WCHAR *, DWORD);
typedef DWORD (WINAPI *T_GPSGet)(HANDLE, void *, DWORD, DWORD);
typedef DWORD (WINAPI *T_GPSClose)(HANDLE);

static int gpsIntermedio(void)
{
    static HMODULE m = NULL;
    T_GPSOpen abre; T_GPSGet lee; T_GPSClose cierra;
    HANDLE h;
    double pos[48];
    unsigned char *b = (unsigned char *)pos;
    int validas = 0, fallos = 0;
    if (!m) m = LoadLibraryW(L"gpsapi.dll");
    if (!m) return 0;
    abre = (T_GPSOpen)GetProcAddressW(m, L"GPSOpenDevice");
    lee = (T_GPSGet)GetProcAddressW(m, L"GPSGetPosition");
    cierra = (T_GPSClose)GetProcAddressW(m, L"GPSCloseDevice");
    if (!abre || !lee || !cierra) return 0;
    h = abre(NULL, NULL, NULL, 0);
    if (!h) return 0;
    for (;;) {
        DWORD r, val = 0, v;
        int ok = 0;
        memset(pos, 0, sizeof(pos));
        v = 1; memcpy(b, &v, 4);          /* dwVersion */
        v = 344; memcpy(b + 4, &v, 4);    /* dwSize */
        r = lee(h, b, 5000, 0);
        memcpy(&val, b + 8, 4);
        if (r == 0 && (val & 6) == 6) {   /* GPS_VALID_LATITUDE | GPS_VALID_LONGITUDE */
            double la, lo;
            DWORD sat = 0;
            memcpy(&la, b + 32, 8); memcpy(&lo, b + 40, 8);
            if (val & 0x200) memcpy(&sat, b + 96, 4);   /* GPS_VALID_SATELLITE_COUNT */
            if (fabs(la) <= 90 && fabs(lo) <= 180 && (la != 0 || lo != 0)) {
                ok = 1; validas++; fallos = 0;
                gpsPublica(GPS_OK, 1, la, lo, sat <= 40 ? (int)sat : -1, L"GPS de Windows");
            }
        }
        if (!ok) {
            fallos++;
            if (validas) gpsPublica(GPS_SIN_SENAL, 0, 0, 0, -1, L"GPS de Windows");
            if (!validas && fallos >= 6) break;   /* ~6 s sin datos: probamos los puertos COM */
            if (validas && fallos >= 120) break;  /* 2 minutos sin posición: volvemos a buscar */
        }
        Sleep(1000);
    }
    cierra(h);
    return validas > 0;
}
#endif

/* ============ api5020.dll: radios LG LAN5020 de Hyundai/Kia ============
   Librería de JKD (JKDAPI5020), la misma que usa Guiñote CE. En estas radios el GPS
   lo controla el navegador de fábrica (LgeNavi): Navi_EnableGPS arranca lo necesario
   y Navi_GetLocation da la posición. No se usa la clase C++/MFC: se carga la DLL,
   se leen los nombres de su tabla de exportaciones y se buscan con GetProcAddress.
   Todo lo que pasa se apunta en PrecioGasolina-api5020.txt. */
typedef int (*APIFN0)(void);
typedef int (*APIREG)(const WCHAR *, int);
typedef int (*APILOC)(double *, double *);
static HMODULE g_api = NULL;
static char g_apiLog[6000];
static char *g_apiNom = NULL;        /* nombres exportados, separados por \0 */
static int g_apiNNom = 0;

static void apiLog(const char *a, int n)
{
    WCHAR w[16];
    if (strlen(g_apiLog) > sizeof(g_apiLog) - 200) return;
    strcat(g_apiLog, a);
    if (n != -99999) { w[0] = 0; catInt(w, n); catA(g_apiLog, w); }
}
static void apiGuarda(void)
{
    WCHAR r[MAX_PATH];
    HANDLE f;
    DWORD n;
    wcscpy(r, g_carpeta); wcscat(r, L"PrecioGasolina-api5020.txt");
    f = CreateFileW(r, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    WriteFile(f, g_apiLog, (DWORD)strlen(g_apiLog), &n, NULL);
    CloseHandle(f);
}

static unsigned rd32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }
/* posición en el archivo de una dirección virtual (RVA) de la DLL */
static unsigned rvaArchivo(const unsigned char *b, unsigned sec, unsigned nsec, unsigned rva)
{
    unsigned j;
    for (j = 0; j < nsec; j++) {
        const unsigned char *s = b + sec + 40 * j;
        unsigned va = rd32(s + 12), sz = rd32(s + 8) > rd32(s + 16) ? rd32(s + 8) : rd32(s + 16);
        if (rva >= va && rva < va + sz) return rva - va + rd32(s + 20);
    }
    return 0xFFFFFFFF;
}
/* lee la tabla de exportaciones del archivo de la DLL (formato PE) */
static void apiExportaciones(const WCHAR *r)
{
    HANDLE f = CreateFileW(r, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD tam, n = 0;
    unsigned char *b;
    unsigned pe, nsec, opt, sec, exp, ex = 0, nn, an, i, k, tot = 0;
    if (f == INVALID_HANDLE_VALUE) return;
    tam = GetFileSize(f, NULL);
    if (tam == 0xFFFFFFFF || tam > 8 * 1024 * 1024 || tam < 512) { CloseHandle(f); return; }
    b = (unsigned char *)malloc(tam);
    if (b && !ReadFile(f, b, tam, &n, NULL)) n = 0;
    CloseHandle(f);
    if (!b || n != tam) { free(b); return; }
    pe = rd32(b + 0x3C);
    if (pe + 0x80 > tam || memcmp(b + pe, "PE\0\0", 4)) { free(b); return; }
    nsec = b[pe + 6] | (b[pe + 7] << 8);
    opt = pe + 24;
    sec = opt + (b[pe + 20] | (b[pe + 21] << 8));
    if (sec + 40 * nsec > tam) { free(b); return; }
    exp = rd32(b + opt + 96);
    if (exp) ex = rvaArchivo(b, sec, nsec, exp);
    if (!exp || ex == 0xFFFFFFFF || ex + 40 > tam) { free(b); return; }
    nn = rd32(b + ex + 24);
    an = rvaArchivo(b, sec, nsec, rd32(b + ex + 32));
    if (an == 0xFFFFFFFF || nn > 2000 || an + 4 * nn > tam) { free(b); return; }
    for (i = 0; i < nn; i++) {
        unsigned o = rvaArchivo(b, sec, nsec, rd32(b + an + 4 * i));
        if (o < tam) tot += (unsigned)strlen((char *)b + o) + 1;
    }
    g_apiNom = (char *)malloc(tot + 1);
    if (g_apiNom)
        for (i = 0, k = 0; i < nn; i++) {
            unsigned o = rvaArchivo(b, sec, nsec, rd32(b + an + 4 * i));
            if (o < tam) { strcpy(g_apiNom + k, (char *)b + o); k += (unsigned)strlen((char *)b + o) + 1; g_apiNNom++; }
        }
    free(b);
}
/* busca una función por su nombre, tal cual o decorado por C++ (?Nombre@@...) */
static FARPROC apiFn(const char *nombre, int *esCString)
{
    const char *real = nombre, *q;
    int i, l = (int)strlen(nombre);
    WCHAR w[200];
    if (esCString) *esCString = 0;
    for (i = 0, q = g_apiNom; q && i < g_apiNNom; i++, q += strlen(q) + 1) {
        const char *s = strstr(q, nombre);
        if (s && (s == q || s[-1] == '?' || s[-1] == '_') && (s[l] == 0 || s[l] == '@')) { real = q; break; }
    }
    if (esCString && (strstr(real, "CString") || strstr(real, "ATL@@"))) *esCString = 1;
#ifdef UNDER_CE
    utf8a16(real, (int)strlen(real), w, 199);
    return GetProcAddressW(g_api, w);
#else
    (void)w;
    return GetProcAddress(g_api, real);
#endif
}
static int apiLlama0(const char *nombre)
{
    APIFN0 f = (APIFN0)apiFn(nombre, NULL);
    int r;
    apiLog(nombre, -99999);
    if (!f) { apiLog(": no est\xC3\xA1 en la librer\xC3\xAD" "a\r\n", -99999); apiGuarda(); return -9999; }
    apiGuarda();                                    /* por si se cuelga aquí */
    r = f();
    apiLog(" -> ", r); apiLog("\r\n", -99999); apiGuarda();
    return r;
}

/* carga y registra la librería; devuelve la función Navi_GetLocation o NULL */
static APILOC apiArranca(void)
{
    static const WCHAR *fijas[] = { L"api5020.dll", L"\\SDMemory\\api5020.dll", L"\\SDMemory\\Apps\\Common\\api5020.dll",
        L"\\SDMemory\\Apps\\JKDLauncher\\api5020.dll", L"\\MD\\api5020.dll", L"\\MMCMemory\\Storage card\\System\\api5020.dll" };
    WCHAR r[MAX_PATH + 40];
    int i, cs = 0;
    APILOC loc;
    g_apiLog[0] = 0;
    apiLog("Precio Gasolina - api5020.dll (GPS de la radio)\r\n", -99999);
    /* copia propia junto al exe, con otro nombre para que Windows CE no nos dé la que ya
       tenga cargada otro programa (como recomienda JKD); luego api5020.dll junto al exe */
    wcscpy(r, g_carpeta); wcscat(r, L"api5020_gasolina.dll");
    g_api = LoadLibraryW(r);
    if (!g_api) { wcscpy(r, g_carpeta); wcscat(r, L"api5020.dll"); g_api = LoadLibraryW(r); }
    for (i = 0; !g_api && i < 6; i++) g_api = LoadLibraryW(fijas[i]);
    if (!g_api) { apiLog("No se encuentra api5020.dll (c\xC3\xB3piala junto a PrecioGasolina.exe como api5020_gasolina.dll)\r\n", -99999); apiGuarda(); return NULL; }
    r[0] = 0; GetModuleFileNameW(g_api, r, MAX_PATH);
    {
        char t[MAX_PATH + 10];
        for (i = 0; r[i] && i < MAX_PATH; i++) t[i] = r[i] < 128 ? (char)r[i] : '?';
        t[i] = 0;
        apiLog("Cargada: ", -99999); apiLog(t, -99999); apiLog("\r\n", -99999);
    }
    apiExportaciones(r);
    apiLog("Funciones exportadas: ", g_apiNNom); apiLog("\r\n", -99999);
    apiGuarda();
    apiLlama0("API_Version");
    apiLlama0("API_Devel");
    {
        APIREG f = (APIREG)apiFn("API_Register", &cs);
        {   /* en el registro solo el principio de la clave */
            char c[8];
            strncpy(c, g_apiClave, 4); c[4] = 0;
            apiLog("API_Register(\"", -99999); apiLog(c, -99999); apiLog("...\", ", g_apiIndice);
        } apiLog(")", -99999);
        if (!f) apiLog(": no est\xC3\xA1 en la librer\xC3\xAD" "a\r\n", -99999);
        else if (cs) apiLog(": pide un CString de MFC, no se llama\r\n", -99999);
        else {
            WCHAR k[80];
            int res;
            utf8a16(g_apiClave, (int)strlen(g_apiClave), k, 79);
            apiGuarda();
            res = f(k, g_apiIndice);
            apiLog(" -> ", res); apiLog("\r\n", -99999);
        }
        apiGuarda();
    }
    loc = (APILOC)apiFn("Navi_GetLocation", NULL);
    if (!loc) { apiLog("Navi_GetLocation: no est\xC3\xA1 en la librer\xC3\xAD" "a\r\n", -99999); apiGuarda(); return NULL; }
    if (apiLlama0("Navi_IsGPSEnabled") <= 0) apiLlama0("Navi_EnableGPS");
    return loc;
}

/* lee la posición de la radio mientras dé datos. Devuelve 1 si llegó a dar alguna */
static int gpsRadio(void)
{
    static APILOC loc = NULL;
    static int probada = 0;
    int validas = 0, fallos = 0, apuntadas = 0;
    if (!probada) { probada = 1; loc = apiArranca(); }
    if (!loc) return 0;
    for (;;) {
        double la = 0, lo = 0;
        int r, ok;
        if (apuntadas < 3) { apiLog("Navi_GetLocation", -99999); apiGuarda(); }
        r = loc(&la, &lo);
        ok = r != 0 && la == la && lo == lo && fabs(la) <= 90 && fabs(lo) <= 180 && (fabs(la) > 0.01 || fabs(lo) > 0.01);
        if (apuntadas < 3) {
            WCHAR w[60];
            w[0] = 0; catDec(w, la, 5, L'.'); wcscat(w, L", "); catDec(w, lo, 5, L'.');
            apiLog(" -> ", r); apiLog(" (", -99999); catA(g_apiLog, w); apiLog(")\r\n", -99999); apiGuarda();
            apuntadas++;
        }
        if (ok) {
            validas++; fallos = 0;
            gpsPublica(GPS_OK, 1, la, lo, -1, L"GPS de la radio");
        } else {
            fallos++;
            if (validas) gpsPublica(GPS_SIN_SENAL, 0, 0, 0, -1, L"GPS de la radio");
            if (!validas && fallos >= 20) break;   /* 20 s sin posición: probamos lo demás */
            if (validas && fallos >= 120) break;   /* 2 minutos sin posición: volvemos a buscar */
        }
        Sleep(1000);
    }
    return validas > 0;
}

/* abre un puerto y mira si habla NMEA; si sí, se queda leyendo la posición.
   Devuelve -1 si el puerto no existe, 0 si no es un GPS, 1 si lo era */
static int pruebaPuerto(int puerto, int baud)
{
    WCHAR fuente[40];
    HANDLE h = abrePuerto(puerto, baud);
    int r = 0;
    if (h == INVALID_HANDLE_VALUE) return -1;
    fuente[0] = 0; wcscat(fuente, L"COM"); catInt(fuente, puerto); wcscat(fuente, L" "); catInt(fuente, baud);
    if (leePuerto(h, 1, 1500, fuente)) {
        r = 1;
        g_ultPuerto = puerto; g_ultBaud = baud;
        gpsPublica(GPS_SIN_SENAL, 0, 0, 0, -1, fuente);
        leePuerto(h, 0, 0, fuente);       /* se queda aquí mientras el GPS hable */
    }
    CloseHandle(h);
    return r;
}

static DWORD WINAPI hiloGps(LPVOID p)
{
    static const int BAUDS[6] = { 4800, 9600, 38400, 115200, 19200, 57600 };
#ifdef UNDER_CE
    const int maxPuerto = 9;
#else
    const int maxPuerto = 20;
#endif
    (void)p;
    for (;;) {
        int puerto, k, hallado = 0;
        if (g_gpsModo == 2) { gpsPublica(GPS_DESACTIVADO, 0, 0, 0, -1, NULL); return 0; }
        gpsPublica(GPS_BUSCANDO, 0, 0, 0, -1, NULL);
        if (g_gpsModo == 0 && g_apiUsar && gpsRadio()) continue;   /* radios LG LAN5020 (api5020.dll) */
#ifdef UNDER_CE
        if (g_gpsModo == 0 && gpsIntermedio()) continue;
#endif
        if (g_gpsModo == 1) {                  /* puerto puesto en el .ini */
            if (g_gpsBaud > 0) hallado = pruebaPuerto(g_gpsPuerto, g_gpsBaud) > 0;
            else for (k = 0; k < 6 && !hallado; k++) if (pruebaPuerto(g_gpsPuerto, BAUDS[k]) != 0) hallado = 1;
        } else {
            if (g_ultPuerto > 0 && g_ultBaud > 0) hallado = pruebaPuerto(g_ultPuerto, g_ultBaud) > 0;
            for (puerto = 1; puerto <= maxPuerto && !hallado; puerto++)
                for (k = 0; k < 6 && !hallado; k++) {
                    int r = pruebaPuerto(puerto, BAUDS[k]);
                    if (r < 0) break;           /* ese puerto no existe (o lo usa otro programa) */
                    if (r > 0) hallado = 1;
                }
        }
        if (!hallado) {
            gpsPublica(GPS_NO_HAY, 0, 0, 0, 0, L"");
            Sleep(30000);                       /* vuelve a buscar dentro de un rato */
        } else Sleep(1000);
    }
}

/* ======================= red ======================= */

typedef struct { LONG id; WCHAR url[400]; } PETICION;

static int descarga(const WCHAR *url, char *buf, int max)
{
    HINTERNET hNet, hUrl;
    DWORD leidos, total = 0;
    hNet = InternetOpenW(L"PrecioGasolina/1.0", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!hNet) return -1;
    hUrl = InternetOpenUrlW(hNet, url, NULL, 0,
        INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_PRAGMA_NOCACHE, 0);
    if (!hUrl) { InternetCloseHandle(hNet); return -1; }
    while (total < (DWORD)max - 1 &&
           InternetReadFile(hUrl, buf + total, max - 1 - total, &leidos) && leidos > 0)
        total += leidos;
    buf[total] = 0;
    InternetCloseHandle(hUrl);
    InternetCloseHandle(hNet);
    return (int)total;
}

static DWORD WINAPI hiloDescarga(LPVOID p)
{
    PETICION *pe = (PETICION *)p;
    char *buf = (char *)malloc(TAM_BUF);
    DOC *d = NULL;
    int n = -1;
    if (buf) {
        n = descarga(pe->url, buf, TAM_BUF);
        if (n <= 0) {   /* si falla con http prueba https y al revés */
            WCHAR otra[400];
            if (!wcsncmp(pe->url, L"http://", 7)) { wcscpy(otra, L"https://"); wcscat(otra, pe->url + 7); }
            else if (!wcsncmp(pe->url, L"https://", 8)) { wcscpy(otra, L"http://"); wcscat(otra, pe->url + 8); }
            else otra[0] = 0;
            if (otra[0]) n = descarga(otra, buf, TAM_BUF);
        }
        if (n > 0) d = doc_parse(buf, n);
        free(buf);
    }
    PostMessageW(g_hwnd, WM_DATOS, (WPARAM)pe, (LPARAM)d);
    return 0;
}

static void pide(void)
{
    PETICION *pe;
    HANDLE h;
    if (!g_tienePos) return;
    pe = (PETICION *)malloc(sizeof(PETICION));
    if (!pe) return;
    memset(pe, 0, sizeof(*pe));
    pe->id = InterlockedIncrement(&g_peticion);
    wcscpy(pe->url, g_servidor);
    wcscat(pe->url, L"/gasolineras?lat="); catDec(pe->url, g_lat, 5, L'.');
    wcscat(pe->url, L"&lon="); catDec(pe->url, g_lon, 5, L'.');
    wcscat(pe->url, L"&km="); catInt(pe->url, RADIOS[g_radio]);
    wcscat(pe->url, g_diesel ? L"&tipo=diesel" : L"&tipo=95");
    if (g_restringidas) wcscat(pe->url, L"&restringidas=1");
    wcscat(pe->url, g_fuente == 1 ? L"&fuente=ministerio" : g_fuente == 2 ? L"&fuente=preciosgasolina" : L"&fuente=auto");
    g_bLat = g_lat; g_bLon = g_lon;
    g_cargando = 1;
    g_segundos = 0;
    h = CreateThread(NULL, 0, hiloDescarga, pe, 0, NULL);
    if (h) CloseHandle(h); else { free(pe); g_cargando = 0; }
    InvalidateRect(g_hwnd, NULL, FALSE);
}

static void recibe(PETICION *pe, DOC *d)
{
    if (pe->id != g_peticion) { doc_free(d); free(pe); return; }   /* respuesta vieja */
    g_cargando = 0;
    g_segundos = 0;
    if (!d || d->nl == 0 || !es(&d->l[0], L"D")) {
        if (d && d->nl > 0 && es(&d->l[0], L"X")) { wcsncpy(g_error, F(&d->l[0], 1), 150); g_error[150] = 0; }
        else wcscpy(g_error, d ? L"respuesta no v\x00E1lida del servidor" : L"no se pudo conectar con el servidor");
        doc_free(d);
    } else {
        /* si estaba abierta una gasolinera, se sigue mostrando tras actualizar */
        double dla = 0, dlo = 0;
        int i, abierta = g_detalle >= 0 && g_detalle < g_ngas;
        if (abierta) { dla = g_gas[g_detalle].lat; dlo = g_gas[g_detalle].lon; }
        g_error[0] = 0;
        g_detalle = -1;
        doc_free(g_doc); g_doc = d;
        g_buscado = 1;
        construyeLista();
        if (abierta)
            for (i = 0; i < g_ngas; i++)
                if (fabs(g_gas[i].lat - dla) < 0.00002 && fabs(g_gas[i].lon - dlo) < 0.00002) { g_detalle = i; break; }
        calculaTotal();
    }
    free(pe);
    InvalidateRect(g_hwnd, NULL, FALSE);
}

/* llega una posición nueva del hilo del GPS */
static void recibeGps(void)
{
    int fix, cambia = 0;
    double la, lo;
    InterlockedExchange((LONG *)&g_gpsAviso, 0);
    EnterCriticalSection(&g_cs);
    g_gpsEstado = g_gEstado; g_gpsSat = g_gSat; wcscpy(g_gpsFuente, g_gFuente);
    fix = g_gFix; la = g_gLat; lo = g_gLon;
    LeaveCriticalSection(&g_cs);
    if (fix && g_gpsEstado == GPS_OK) {
        g_lat = la; g_lon = lo; g_tienePos = 1; g_origenPos = 0;
        recalculaDistancias();
        if (!g_buscado) cambia = 1;
        else {
            /* si nos hemos movido bastante respecto a la última búsqueda, buscamos otra vez */
            double umbral = RADIOS[g_radio] / 5.0;
            if (umbral < 1) umbral = 1;
            if (distanciaKm(g_bLat, g_bLon, la, lo) > umbral) cambia = 1;
        }
        if (cambia && !g_cargando) pide();
    }
    InvalidateRect(g_hwnd, NULL, FALSE);
}

/* ======================= acciones ======================= */

static void nuevaBusqueda(void)
{
    g_detalle = -1;
    g_desp = 0;
    doc_free(g_doc); g_doc = NULL;
    g_ngas = 0; g_buscado = 0;
    calculaTotal();
    guardaEstado();
    pide();
}

static void mover(int dy) { g_desp += dy; calculaTotal(); InvalidateRect(g_hwnd, NULL, FALSE); }

static void accion(int id)
{
    if (id >= B_RADIO0 && id < B_RADIO0 + 5) { if (g_radio != id - B_RADIO0) { g_radio = id - B_RADIO0; nuevaBusqueda(); } }
    else switch (id) {
    case B_G95: if (g_diesel) { g_diesel = 0; nuevaBusqueda(); } break;
    case B_DIESEL: if (!g_diesel) { g_diesel = 1; nuevaBusqueda(); } break;
    case B_ACT: pide(); break;
    case B_FUENTE: g_fuente = (g_fuente + 1) % 3; nuevaBusqueda(); break;
    case B_SALIR: DestroyWindow(g_hwnd); return;
    case B_VOLVER: g_detalle = -1; calculaTotal(); g_desp = g_despLista; calculaTotal(); break;
    case B_SUBIR: mover(-altoLista() * 3 / 4); break;
    case B_BAJAR: mover(altoLista() * 3 / 4); break;
    }
    InvalidateRect(g_hwnd, NULL, FALSE);
}

static int filaEn(int y)
{
    int y0 = altoCab1() + altoCab2(), i;
    if (g_detalle >= 0 || y < y0 || y >= y0 + altoLista()) return -1;
    i = (y - y0 + g_desp) / altoFila();
    return i >= 0 && i < g_ngas ? i : -1;
}

static int botonEn(int x, int y)
{
    int i;
    for (i = g_nbot - 1; i >= 0; i--)
        if (x >= g_bot[i].x && x < g_bot[i].x + g_bot[i].w && y >= g_bot[i].y && y < g_bot[i].y + g_bot[i].h) return g_bot[i].id;
    return 0;
}

/* ======================= ventana ======================= */

static int g_x0, g_y0, g_desp0, g_arrastre, g_apretado;
static HBITMAP g_bmp = NULL;
static int g_bmpW = 0, g_bmpH = 0;

static void tamano(int w, int h)
{
    if (w <= 0 || h <= 0) return;
    g_W = w; g_H = h;
    g_esc = w * 100 / 800 < h * 100 / 480 ? w * 100 / 800 : h * 100 / 480;
    if (g_esc < 50) g_esc = 50;
    calculaTotal();
}

static LRESULT CALLBACK WndProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        SetTimer(hw, ID_TIMER, 1000, NULL);
        return 0;
    case WM_SIZE:
        tamano(LOWORD(lp), HIWORD(lp));
        InvalidateRect(hw, NULL, FALSE);
        return 0;
    case WM_TIMER:
        if (++g_segGuardar >= 120) { g_segGuardar = 0; if (g_origenPos == 0 && g_tienePos) guardaEstado(); }
        if (g_cargando) return 0;
        g_segundos++;
        /* reintenta si hubo error; refresca los precios cada 15 minutos */
        if ((g_error[0] && g_segundos >= 30) || g_segundos >= 900 || (!g_buscado && !g_error[0] && g_tienePos && g_segundos >= 5)) pide();
        return 0;
    case WM_DATOS:
        recibe((PETICION *)wp, (DOC *)lp);
        return 0;
    case WM_GPS:
        recibeGps();
        return 0;
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        SetCapture(hw);
        g_apretado = 1; g_arrastre = 0;
        g_x0 = x; g_y0 = y; g_desp0 = g_desp;
        g_botPulsado = botonEn(x, y);
        g_pulsada = g_botPulsado ? -1 : filaEn(y);
        InvalidateRect(hw, NULL, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE: {
        int y = (short)HIWORD(lp), dy = y - g_y0;
        if (!g_apretado || g_botPulsado) return 0;
        if (!g_arrastre && abs(dy) > S(12)) { g_arrastre = 1; g_pulsada = -1; }
        if (g_arrastre) { g_desp = g_desp0 - dy; calculaTotal(); InvalidateRect(hw, NULL, FALSE); }
        return 0;
    }
    case WM_LBUTTONUP: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp), b = g_botPulsado, f = g_pulsada;
        ReleaseCapture();
        if (!g_apretado) return 0;
        g_apretado = 0; g_botPulsado = 0; g_pulsada = -1;
        if (!g_arrastre) {
            if (b && botonEn(x, y) == b) accion(b);
            else if (f >= 0 && filaEn(y) == f) { g_despLista = g_desp; g_detalle = f; calculaTotal(); }
        }
        InvalidateRect(hw, NULL, FALSE);
        return 0;
    }
    case WM_KEYDOWN:
        switch (wp) {
        case VK_ESCAPE: case VK_BACK: if (g_detalle >= 0) accion(B_VOLVER); else DestroyWindow(hw); break;
        case VK_UP: mover(-altoFila()); break;
        case VK_DOWN: mover(altoFila()); break;
        case VK_PRIOR: mover(-altoLista() * 3 / 4); break;
        case VK_NEXT: mover(altoLista() * 3 / 4); break;
        case VK_LEFT: if (g_radio > 0) accion(B_RADIO0 + g_radio - 1); break;
        case VK_RIGHT: if (g_radio < 4) accion(B_RADIO0 + g_radio + 1); break;
        case VK_SPACE: accion(g_diesel ? B_G95 : B_DIESEL); break;
        case VK_F5: accion(B_ACT); break;
        }
        InvalidateRect(hw, NULL, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        RECT rc;
        HDC dc = BeginPaint(hw, &ps), mem;
        HGDIOBJ old;
        GetClientRect(hw, &rc);
        if (rc.right != g_W || rc.bottom != g_H) tamano(rc.right, rc.bottom);
        mem = CreateCompatibleDC(dc);          /* doble buffer: sin parpadeo */
        if (!g_bmp || g_bmpW != rc.right || g_bmpH != rc.bottom) {
            if (g_bmp) DeleteObject(g_bmp);
            g_bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
            g_bmpW = rc.right; g_bmpH = rc.bottom;
        }
        old = SelectObject(mem, g_bmp);
        g_dc = mem;
        pinta(rc.right, rc.bottom);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteDC(mem);
        EndPaint(hw, &ps);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(hw, ID_TIMER);
        guardaEstado();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hw, msg, wp, lp);
}

#ifdef UNDER_CE
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmd, int show)
#else
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmd, int show)
#endif
{
    WNDCLASSW wc;
    MSG msg;
    HWND prev;
    HANDLE h;
    int W = GetSystemMetrics(SM_CXSCREEN), H = GetSystemMetrics(SM_CYSCREEN);
    (void)hPrev; (void)cmd;
    prev = FindWindowW(L"PrecioGasolina", NULL);
    if (prev) { SetForegroundWindow(prev); return 0; }
    InitializeCriticalSection(&g_cs);
    leeConfig();
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));   /* icono de app/gasolina.rc */
    wc.lpszClassName = L"PrecioGasolina";
    RegisterClassW(&wc);
#ifndef UNDER_CE
    /* en el PC: ventana del tamaño de una radio de 7" para probar */
    {
        RECT r; r.left = 0; r.top = 0; r.right = 800; r.bottom = 480;
        (void)W; (void)H;
        AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
        g_hwnd = CreateWindowExW(0, L"PrecioGasolina", L"Precio Gasolina",
                                 WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE,
                                 CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                                 NULL, NULL, hInst, NULL);
    }
#else
    g_hwnd = CreateWindowExW(WS_EX_TOPMOST, L"PrecioGasolina", L"Precio Gasolina", WS_POPUP | WS_VISIBLE,
                             0, 0, W, H, NULL, NULL, hInst, NULL);
#endif
    if (!g_hwnd) return 1;
    ShowWindow(g_hwnd, show);
    UpdateWindow(g_hwnd);
    h = CreateThread(NULL, 0, hiloGps, NULL, 0, NULL);
    if (h) CloseHandle(h);
    if (g_tienePos) pide();
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
#endif
