/*
 * Darklands 日本語化パッチ（実行時部分）
 * DOSBox に winmm.dll の代理として読み込まれる。ゲームのファイルは書き換えない。
 * DOSBox の中の番地は型（sigs.h）で探す。ゲームのコードの差し込み先も、ファイルの中身を型で探して決める。
 *
 * DOSBox がファイルを開くとき（fopen）に、次のファイルは手を入れた写し（%LOCALAPPDATA%\Darklands_JP）を渡す:
 *  - MGRAPHIC.EXE（文字を描く部品）: 描画ループ・1 文字の幅・右端の切り詰めに DOSBox のコールバック（FE 38 nn 00）を置く
 *  - DARKLAND.EXE: 文字列を同じ場所に日本語で書き、折り返しの「切れる所か」「行に含めるか」の判定にコールバックを置く
 *  - MSGFILES: カードの本文を日本語にする（カードの頭のバイトは元のファイルのものを使う）
 *  - そのほかのデータ（DARKLAND.LOC など）: 決まった位置に書く
 * 日本語の字（2 バイト: 1 バイト目 0xB0-0xFE, 2 バイト目 0x80-0xAF（0x8C を除く））は、コールバックが美咲 7x7 で描き、
 * DOSBox が 2 倍以上に拡大した画面に東雲 12 ドットで描き直す（hires.inc）。
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <stdarg.h>
#include "resource.h"

void proxy_init(void);
#ifdef DL_TEST
void testio_init(void);
#endif

static char g_dir[MAX_PATH];
#ifndef DL_TEST
#define dbg(...) ((void)0)
#else
static FILE *g_log;
static int g_logon;
static void dbg(const char *fmt, ...)
{
    va_list ap;
    if (!g_logon) return;
    if (!g_log) {
        char p[MAX_PATH];
        wsprintfA(p, "%s\\log.txt", g_dir);
        g_log = fopen(p, "a");
        if (!g_log) return;
    }
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fflush(g_log);
}
#endif

#include "dbx.inc"

/* ------------------------------------------------------- パッチデータ
 * 'DLJ1', u32 節の数, 節 {u8 種類, u32 長さ, 中身}
 *  'G' 字形: u32 件数, {u16 符号, u8 禁則（1 行頭に置かない, 2 行末に置かない）, u8 0, u8 美咲[8], u16 東雲12[12]}
 *  'P' 書き換え: 名前[16], u32 元の大きさ, u32 件数, {u32 位置, u32 長さ, u32 元の CRC, 中身[長さ]}
 *      位置で元の CRC が合わなければ、同じ長さ・同じ CRC の所をファイルの中から探す（版が違っても文字列が同じなら当たる）
 *  'M' MSGFILES: u32 .MSG の数, {名前[12], u32 カード数, {u16 長さ（0xFFFF = 元のまま）, 本文}}
 */
typedef struct { uint8_t m[8]; uint16_t s[12]; uint8_t kin; } glyph_t;
static glyph_t *g_gl;
static int g_ngl;
static uint16_t *g_code2g;          /* 符号 → 字形の番号 + 1 */
static const uint8_t *g_blob;
static uint32_t g_blob_len, g_blob_crc;
#define MAXP 64
static const uint8_t *g_psec[MAXP];
static int g_npsec;
static const uint8_t *g_msec, *g_ssec, *g_isec;
static int g_enabled;
static CRITICAL_SECTION g_cs;
#define IS_LEAD(c) ((c) >= 0xb0 && (c) <= 0xfe)
#define IS_TRAIL(c) ((c) >= 0x80 && (c) <= 0xaf && (c) != 0x8c)
#define JPW 7
#define ASCW 4                       /* 英字の送り（拡大前。2 倍で 8 ドットの枠に東雲 6x12） */
#define HALF_KIN 4
/* 英字も東雲 12 で描き直すために自前で描く字か（first = 字体の先頭字。0x1F は ä の字体だけ） */
static __inline int is_half(uint8_t c, uint8_t first)
{
    if (c >= 0x20 && c <= 0x7e) return g_code2g && g_code2g[c];
    return c == 0x1f && first == 0x1f && g_code2g && g_code2g[c];
}

static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xffffffffu, k;
    while (n--) { c ^= *p++; for (k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1))); }
    return ~c;
}
static int load_blob(HMODULE self)
{
    HRSRC r = FindResourceA(self, MAKEINTRESOURCEA(IDR_PATCH), (LPCSTR)RT_RCDATA);
    const uint8_t *p, *end;
    uint32_t ns, i;
    if (!r) return 0;
    g_blob = (const uint8_t*)LockResource(LoadResource(self, r));
    g_blob_len = SizeofResource(self, r);
    if (!g_blob || g_blob_len < 8 || memcmp(g_blob, "DLJ1", 4)) return 0;
    g_blob_crc = crc32(g_blob, g_blob_len) ^ 0x1u;    /* 末尾の数 = DLL のコードの版（写しを作り直させたいときに変える） */
    ns = *(const uint32_t*)(g_blob + 4);
    p = g_blob + 8; end = g_blob + g_blob_len;
    g_code2g = (uint16_t*)calloc(65536, 2);
    for (i = 0; i < ns && p + 5 <= end; i++) {
        uint8_t t = p[0];
        uint32_t len = *(const uint32_t*)(p + 1), k;
        const uint8_t *d = p + 5;
        if (t == 'G') {
            uint32_t n = *(const uint32_t*)d;
            const uint8_t *q = d + 4;
            g_gl = (glyph_t*)calloc(n + 1, sizeof(glyph_t));
            for (k = 0; k < n; k++, q += 36) {
                uint16_t c = *(const uint16_t*)q;
                memcpy(g_gl[k].m, q + 4, 8);
                memcpy(g_gl[k].s, q + 12, 24);
                g_gl[k].kin = q[2];
                g_code2g[c] = (uint16_t)(k + 1);
            }
            g_ngl = (int)n;
        } else if (t == 'P' && g_npsec < MAXP) g_psec[g_npsec++] = d;
        else if (t == 'M') g_msec = d;
        else if (t == 'S') g_ssec = d;
        else if (t == 'I') g_isec = d;
        p = d + len;
    }
    return g_ngl > 0;
}
static int glyph_of(uint8_t a, uint8_t b)
{
    int g = g_code2g[(a << 8) | b];
    return g ? g - 1 : (g_code2g[0xb080] ? g_code2g[0xb080] - 1 : -1);    /* 無い字は表の先頭（□） */
}

#include "hires.inc"

/* ------------------------------------------------------------ コールバック（MGRAPHIC） */
static uint16_t g_mg_draw, g_mg_wret, g_mg_clip_abort;   /* MGRAPHIC の中の位置（段の中の IP） */
static uint16_t g_dx_brk, g_dx_inc;                      /* DARKLAND.EXE の折り返しの差し込み先 */
static uint16_t seg_ds(void) { return (uint16_t)((const uint32_t*)(uintptr_t)(A_SEGPHYS - 32))[3]; }

/* 描画ループの頭（mov ax,ss:[si]; inc si の代わり）。部品の変数は DS（部品のデータ）にある:
 *  [60C] 字の色, [60D] 地の色, [60E] 1 = 地も塗る, [618] 今の x, [621] 左の切り捨て, es:di 描く所（幅 320） */
#ifdef DL_TEST
/* 描いた文字列のうち英字が 3 つ続くものを drawn.txt に（同じものは 1 回） */
static uint32_t g_dr_last = 0xffffffffu;
static uint32_t g_dr_seen[4096];
static void drawn_log(uint32_t ss, uint16_t si)
{
    char s[256];
    int n = 0, run = 0, eng = 0;
    uint32_t h = 2166136261u, k;
    if (ss + si > g_dr_last && ss + si <= g_dr_last + 2) { g_dr_last = ss + si; return; }
    g_dr_last = ss + si;
    while (n < 255) {
        uint8_t c = rb(ss + (uint16_t)(si + n));
        if (!c) break;
        s[n++] = (char)c;
        h = (h ^ c) * 16777619u;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) { if (++run >= 3) eng = 1; } else run = 0;
    }
    s[n] = 0;
    if (!eng) return;
    for (k = h % 4096; g_dr_seen[k]; k = (k + 1) % 4096) if (g_dr_seen[k] == (h | 1)) return;
    g_dr_seen[k] = h | 1;
    {
        char p[MAX_PATH];
        FILE *f;
        wsprintfA(p, "%s\\drawn.txt", g_dir);
        if ((f = fopen(p, "ab")) != NULL) { fwrite(s, 1, n, f); fputc('\n', f); fclose(f); }
    }
}
#endif
static uint32_t __cdecl cb_draw(void)
{
    uint32_t ss = PHYS_SS, ds = PHYS_DS, es = PHYS_ES;
    uint16_t si = R_SI, di = R_DI;
    uint8_t c = rb(ss + si), t = rb(ss + (uint16_t)(si + 1));
#ifdef DL_TEST
    drawn_log(ss, si);
#endif
    int half = !(IS_LEAD(c) && IS_TRAIL(t)) && is_half(c, rb(ds + 0x61f));
    if ((IS_LEAD(c) && IS_TRAIL(t)) || half) {
        int g = half ? g_code2g[c] - 1 : glyph_of(c, t), r, x, h = 7, W = half ? ASCW : JPW;
        uint8_t fg = rb(ds + 0x60c), bg = rb(ds + 0x60d), opaque = rb(ds + 0x60e) == 1;
        uint8_t op = rb(PHYS_CS + (uint16_t)(g_mg_draw + 0x7c));   /* 部品が書き換える描き方（mov / xor / and / or） */
        if (g >= 0) {
            const uint8_t *m = g_gl[g].m;
            for (r = 0; r < h; r++) {
                uint32_t row = es + (uint16_t)(di + r * 320);
                for (x = 0; x < W; x++) {
                    if (m[r] & (0x80 >> x)) {
                        uint8_t v = fg;
                        if (!opaque) {
                            uint8_t d = rb(row + x);
                            switch (op) {
                            case 0x30: v = d ^ fg; break;
                            case 0x20: v = d & fg; break;
                            case 0x08: v = d | fg; break;
                            case 0x00: v = (uint8_t)(d + fg); break;
                            case 0x28: v = (uint8_t)(d - fg); break;
                            }
                        }
                        wb(row + x, v);
                    } else if (opaque) wb(row + x, bg);
                }
            }
            if ((es >= 0xa0000 && es < 0xb0000) || (es >= 0xe0000 && es < 0xf0000)) rec_add(di % 320, di / 320, (uint32_t)g);
        }
        SET16(7, di + W);
        ww(ds + 0x618, (uint16_t)(rw(ds + 0x618) + W));
        wb(ds + 0x621, 0);
        SET16(6, si + (half ? 1 : 2));
        SET16(8, g_mg_draw);          /* ループの頭へ（もう一度このコールバック） */
        return 0;
    }
    /* 元の処理: mov ax,ss:[si]; inc si */
    *(uint16_t*)&REG32(0) = (uint16_t)(c | (t << 8));
    SET16(6, si + 1);
    SET16(8, g_mg_draw + 4);
    return 0;
}
/* 1 文字の幅（関数の入口。far call の直後: [sp+4] 字体, [sp+6] 字）。日本語の 1 バイト目は JPW、そのほかは元の処理 */
static uint32_t __cdecl cb_width(void)
{
    uint16_t sp = R_SP, fn = (uint16_t)(R_IP - 4);
    uint8_t c = rb(PHYS_SS + (uint16_t)(sp + 6)), font = rb(PHYS_SS + (uint16_t)(sp + 4));
    if (IS_LEAD(c) || is_half(c, font ? 0x1f : 0)) {
        SET16(0, IS_LEAD(c) ? JPW : ASCW);
        SET16(8, g_mg_wret);          /* retf */
        return 0;
    }
    push16(R_BP);
    SET16(5, R_SP);
    push16(seg_ds());
    SET16(8, fn + 4);
    return 0;
}
/* 右端の切り詰め（near の下請け。bx 文字列（SS）, [bp+6] 右端, [618] 今の x）。元の処理を日本語の字を数えて行う:
 * 入らない字の所で文字列を一時的に切る（[625] 元の字, [626] 位置。描いたあと戻される） */
static uint32_t __cdecl cb_rclip(void)
{
    uint32_t ss = PHYS_SS, ds = PHYS_DS;
    uint16_t bp = R_BP, si = R_BX;
    int cx = (int16_t)rw(ss + (uint16_t)(bp + 6)), x = (int16_t)rw(ds + 0x618);
    uint8_t first = rb(ds + 0x61f), last = rb(ds + 0x620), fixed = rb(ds + 0x61c), sp_ = rb(ds + 0x61d);
    uint16_t wt = rw(ds + 0x614);
    if (cx < 0 || cx - x < 0) {      /* 描かない: pop ax; jmp（元の処理の所へ） */
        SET16(8, g_mg_clip_abort);
        return 0;
    }
    cx = cx - x + 1;
    for (;;) {
        uint8_t c = rb(ss + si);
        int w;
        if (!c) break;
        if (IS_LEAD(c) && IS_TRAIL(rb(ss + (uint16_t)(si + 1)))) {
            if (cx - JPW < 0) {      /* この字は入らない: ここで切る */
                wb(ds + 0x622, 0);
                wb(ds + 0x625, c);
                ww(ds + 0x626, si);
                wb(ss + si, 0);
                break;
            }
            cx -= JPW; si += 2;
            continue;
        }
        if (is_half(c, first)) w = ASCW;
        else if ((c & 0x80) || c > last || c < first) { si++; continue; }
        else w = fixed ? fixed : rb(ds + (uint16_t)(wt + c - first)) + sp_;
        cx -= w;
        if (cx > 0) { si++; continue; }
        wb(ds + 0x622, (uint8_t)(-cx));
        si++;
        wb(ds + 0x625, rb(ss + si));
        ww(ds + 0x626, si);
        wb(ss + si, 0);
        break;
    }
    SET16(8, pop16());              /* ret */
    return 0;
}

/* ------------------------------------------------------------ コールバック（本体の折り返し）
 * bx = 今見ている字（DS）。日本語の字の 2 バイト目、または英字の後ろに日本語が続く所で切れるようにする（禁則を見る） */
static int jp_kin(uint32_t a)       /* a の字（1 バイト目）の禁則 */
{
    uint8_t c = rb(a), t = rb(a + 1);
    int g;
    if (!IS_LEAD(c) || !IS_TRAIL(t)) return 0;
    g = glyph_of(c, t);
    return g >= 0 ? g_gl[g].kin : 0;
}
static int jp_breakable(uint32_t ds, uint16_t bx)
{
    uint32_t a = ds + bx;
    uint8_t c = rb(a), p = rb(a - 1), n = rb(a + 1);
    if (IS_TRAIL(c) && IS_LEAD(p)) {                       /* 日本語の字の終わり */
        if (jp_kin(a - 1) & 2) return 0;                    /* 行末に置かない字（「 など） */
        if (IS_LEAD(n)) return !(jp_kin(a + 1) & 1);        /* 次が行頭に置かない字（。、」 など）なら切らない */
        if (n == '.' || n == ',' || n == '!' || n == '?' || n == ')' || n == ':' || n == ';' || n == '"' || n == '\'') return 0;
        return 1;
    }
    if (c > 0x20 && c < 0x7f && IS_LEAD(n) && IS_TRAIL(rb(a + 2)))   /* 英字・数字の後ろに日本語 */
        return !(jp_kin(a + 1) & 1) && c != '"' && c != '(' && c != '\'';
    return 0;
}
/* cmp byte [bx],20h / jne +3 / jmp 切る所 の代わり */
static uint32_t __cdecl cb_brk(void)
{
    uint32_t ds = PHYS_DS;
    uint16_t bx = R_BX;
    uint8_t c = rb(ds + bx);
    SET16(8, (c == 0x20 || jp_breakable(ds, bx)) ? g_dx_brk + 5 : g_dx_brk + 8);
    return 0;
}
/* cmp byte [bx],2Dh / jne +3 / inc word [bp-0Ch] の代わり（切った字を行に含める） */
static uint32_t __cdecl cb_inc(void)
{
    uint32_t ds = PHYS_DS;
    uint16_t bx = R_BX;
    uint8_t c = rb(ds + bx);
    SET16(8, (c == 0x2d || jp_breakable(ds, bx)) ? g_dx_inc + 5 : g_dx_inc + 8);
    return 0;
}

#define NCB 5
static int g_cb_base = -1;
enum { CB_DRAW, CB_WIDTH, CB_RCLIP, CB_BRK, CB_INC };
/* 空いているコールバックの番号を 5 つ続けて取る（写しを作る前に決める） */
static int pick_callbacks(void)
{
    uint32_t *tab = (uint32_t*)A_CB_HANDLERS;
    int b, i;
    if (g_cb_base >= 0) return 1;
    for (b = 0x60; b + NCB <= 0x100; b++) {
        for (i = 0; i < NCB; i++) if (tab[b + i] != A_CB_ILLEGAL) break;
        if (i == NCB) break;
    }
    if (b + NCB > 0x100) { dbg("no free callback slots\n"); return 0; }
    g_cb_base = b;
    return 1;
}
static int install_callbacks(void)
{
    uint32_t *tab = (uint32_t*)A_CB_HANDLERS;
    static const void *fn[NCB] = {cb_draw, cb_width, cb_rclip, cb_brk, cb_inc};
    int i;
    if (!pick_callbacks()) return 0;
    for (i = 0; i < NCB; i++) tab[g_cb_base + i] = (uint32_t)(uintptr_t)fn[i];
    return 1;
}
static void put_cb(uint8_t *p, int k) { p[0] = 0xfe; p[1] = 0x38; p[2] = (uint8_t)(g_cb_base + k); p[3] = 0; }

/* ------------------------------------------------------------ 型で探す */
static int find_pat(const uint8_t *b, uint32_t n, const short *pat, int len, uint32_t from, uint32_t to)
{
    uint32_t k;
    int j, hit = -1, cnt = 0;
    if (to > n) to = n;
    for (k = from; k + len <= to; k++) {
        for (j = 0; j < len; j++) if (pat[j] >= 0 && b[k + j] != (uint8_t)pat[j]) break;
        if (j == len) { hit = (int)k; cnt++; }
    }
    return cnt == 1 ? hit : -1;
}
#define PAT(...) static const short __VA_ARGS__
/* MGRAPHIC.EXE: 本体（ヘッダの後ろが段の 0 番地）。成功で 1 */
static int patch_mgraphic(uint8_t *b, uint32_t n)
{
    PAT(P_DRAW[]) = {0x36,0x8b,0x04,0x46,0x0a,0xc0,0x74,-1,0x78,-1,0x3a,0x06,0x20,0x06,0x77,-1,0x2a,0x06,0x1f,0x06,0x72,-1,0x56,0x57};
    PAT(P_WIDTH[]) = {0x55,0x8b,0xec,0x1e,0x2e,0x8e,0x1e,-1,-1,0x33,0xc0,0x8a,0x4e,0x08,0x0a,0xc9,0x78};
    PAT(P_RCLIP[]) = {0x8b,0x4e,0x06,0x0b,0xc9,0x78,-1,0x2b,0x0e,0x18,0x06,0x7c,-1,0x41,0x32,0xe4,0x8b,0xf3,0x4e,0x46,0x36,0x8a,0x04};
    PAT(P_RCLIP_END[]) = {0xc3,0x58,0xeb};
    PAT(P_RETF[]) = {0x1f,0x5d,0xcb};
    uint32_t hdr;
    int a, w, c, e, r;
    if (n < 0x400 || b[0] != 'M' || b[1] != 'Z' || !pick_callbacks()) return 0;
    hdr = (uint32_t)(*(const uint16_t*)(b + 8)) * 16;
    a = find_pat(b, n, P_DRAW, sizeof P_DRAW / 2, hdr, n);
    w = find_pat(b, n, P_WIDTH, sizeof P_WIDTH / 2, hdr, n);
    c = find_pat(b, n, P_RCLIP, sizeof P_RCLIP / 2, hdr, n);
    if (a < 0 || w < 0 || c < 0) { dbg("mgraphic: pattern not found %d %d %d\n", a, w, c); return 0; }
    if (b[a + 0x7b] != 0x26 || b[a + 0x7c] != 0x88 || b[a + 0x7d] != 0x15) { dbg("mgraphic: raster op not found\n"); return 0; }
    e = find_pat(b, n, P_RCLIP_END, 3, (uint32_t)c, (uint32_t)c + 0x80);
    r = find_pat(b, n, P_RETF, 3, (uint32_t)w, (uint32_t)w + 0x60);
    if (e < 0 || r < 0) { dbg("mgraphic: end not found %d %d\n", e, r); return 0; }
    g_mg_draw = (uint16_t)(a - hdr);
    g_mg_wret = (uint16_t)(r + 2 - hdr);
    g_mg_clip_abort = (uint16_t)(e + 1 - hdr);
    put_cb(b + a, CB_DRAW);
    put_cb(b + w, CB_WIDTH);
    put_cb(b + c, CB_RCLIP);
    dbg("mgraphic: draw %04x width %04x/%04x rclip %04x abort %04x\n", g_mg_draw, (unsigned)(w - hdr), g_mg_wret, (unsigned)(c - hdr), g_mg_clip_abort);
    return 1;
}
/* DARKLAND.EXE: 折り返しの 2 か所（段の中の位置は、関数の入口が段の 0x134 にあることから出す） */
static int patch_darkland_code(uint8_t *b, uint32_t n)
{
    PAT(P_BRK[]) = {0x80,0x3f,0x20,0x75,0x03,0xe9,-1,-1,0x80,0x3f,0x00,0x75,0x03,0xe9,-1,-1,0x80,0x3f,0x0a,0x75,0x03,0xe9,-1,-1,0x80,0x3f,0x2d,0x75,0x03,0xe9};
    PAT(P_INC[]) = {0x80,0x3f,0x2d,0x75,0x03,0xff,0x46,0xf4,0x80,0x3f,0x00,0x75,0x04,0xc6,0x46,0xea,0x00};
    PAT(P_FN[]) = {0xc8,0xbe,0x00,0x00,0x57,0x56,0x2a,0xc0,0x88,0x46,0xfc,0x88,0x46,0xdc};
    int k, i, f;
    uint32_t hdr, seg0;
    if (n < 0x400 || b[0] != 'M' || b[1] != 'Z' || !pick_callbacks()) return 0;
    hdr = (uint32_t)(*(const uint16_t*)(b + 8)) * 16;
    k = find_pat(b, n, P_BRK, sizeof P_BRK / 2, hdr, n);
    i = find_pat(b, n, P_INC, sizeof P_INC / 2, hdr, n);
    f = find_pat(b, n, P_FN, sizeof P_FN / 2, hdr, n);
    if (k < 0 || i < 0 || f < 0 || i < f || k < f || k - f > 0x800 || i - f > 0x800) { dbg("darkland: wrap pattern not found %d %d %d\n", k, i, f); return 0; }
    /* 入口の前の far 関数（段の 0x0f0）が call 0x134 で呼んでいる（e8 03 00）ことで、段の 0 番地を確かめる */
    seg0 = (uint32_t)f - 0x134;
    if (b[seg0 + 0x12e] != 0xe8 || *(const uint16_t*)(b + seg0 + 0x12f) != 0x0003) { dbg("darkland: wrap seg check failed\n"); return 0; }
    g_dx_brk = (uint16_t)(k - seg0);
    g_dx_inc = (uint16_t)(i - seg0);
    put_cb(b + k, CB_BRK);
    put_cb(b + i, CB_INC);
    dbg("darkland: wrap brk %04x inc %04x\n", g_dx_brk, g_dx_inc);
    return 1;
}

/* ------------------------------------------------------------ 'P' 節（文字列などの書き換え） */
static void apply_psec(const uint8_t *x, uint8_t *b, uint32_t n)
{
    uint32_t cnt = *(const uint32_t*)(x + 20), i, moved = 0, miss = 0;
    const uint8_t *p = x + 24;
    for (i = 0; i < cnt; i++) {
        uint32_t off = *(const uint32_t*)p, len = *(const uint32_t*)(p + 4), crc = *(const uint32_t*)(p + 8), k, found = 0xffffffffu;
        const uint8_t *nw = p + 12;
        p += 12 + len;
        if (off + len <= n && crc32(b + off, len) == crc) { memcpy(b + off, nw, len); continue; }
        /* 位置が違う（別の版）: 同じ長さ・同じ CRC の所を探す */
        if (len >= 4 && len <= 512)
            for (k = 0; k + len <= n; k++) if (crc32(b + k, len) == crc) { found = k; break; }
        if (found != 0xffffffffu) { memcpy(b + found, nw, len); moved++; }
        else miss++;
    }
    dbg("%s: %u patches, %u moved, %u missing\n", (const char*)x, cnt, moved, miss);
    (void)moved; (void)miss;
}

/* ------------------------------------------------------------ MSGFILES を作る */
static uint8_t *build_msgfiles(const uint8_t *b, uint32_t n, uint32_t *outn)
{
    const uint8_t *m = g_msec;
    uint16_t nf = *(const uint16_t*)b;
    uint32_t nmsg = *(const uint32_t*)m, i, total, pos;
    const uint8_t **mp;
    uint8_t *o, **nb;
    uint32_t *nsz;
    if ((uint32_t)nf * 24 + 2 > n) return NULL;
    mp = (const uint8_t**)calloc(nf, sizeof(void*));
    nsz = (uint32_t*)calloc(nf, 4);
    nb = (uint8_t**)calloc(nf, sizeof(void*));
    {   /* 日本語の節を名前で引く */
        const uint8_t *q = m + 4;
        for (i = 0; i < nmsg; i++) {
            uint32_t nc = *(const uint32_t*)(q + 12), k, j;
            for (j = 0; j < nf; j++) if (!memcmp(b + 2 + j * 24, q, 12)) { mp[j] = q; break; }
            q += 16;
            for (k = 0; k < nc; k++) { uint16_t l = *(const uint16_t*)q; q += 2 + (l == 0xffff ? 0 : l); }
        }
    }
    total = 2 + nf * 24;
    for (i = 0; i < nf; i++) {
        const uint8_t *e = b + 2 + i * 24;
        uint32_t sz = *(const uint32_t*)(e + 16), off = *(const uint32_t*)(e + 20);
        const uint8_t *src = b + off, *q;
        uint32_t nc, k, sp = 1, op = 1;
        uint8_t *dst;
        if (off + sz > n || !sz) { nb[i] = (uint8_t*)malloc(1); nsz[i] = 0; continue; }
        if (!mp[i]) { nb[i] = (uint8_t*)malloc(sz); memcpy(nb[i], src, sz); nsz[i] = sz; total += sz; continue; }
        q = mp[i];
        nc = *(const uint32_t*)(q + 12);
        q += 16;
        dst = (uint8_t*)malloc(sz * 3 + 65536);
        dst[0] = src[0];
        for (k = 0; k < src[0] && sp + 5 <= sz; k++) {
            /* カード: 頭 5 バイト + 本文 NUL */
            uint32_t e2 = sp + 5;
            uint16_t l;
            while (e2 < sz && src[e2]) e2++;
            memcpy(dst + op, src + sp, 5);
            op += 5;
            l = k < nc ? *(const uint16_t*)q : 0xffff;
            if (k < nc) q += 2;
            if (l == 0xffff) { memcpy(dst + op, src + sp + 5, e2 - (sp + 5)); op += e2 - (sp + 5); }
            else { memcpy(dst + op, q, l); op += l; q += l; }
            dst[op++] = 0;
            sp = e2 + 1;
        }
        if (sp < sz) { memcpy(dst + op, src + sp, sz - sp); op += sz - sp; }
        nb[i] = dst; nsz[i] = op; total += op;
    }
    o = (uint8_t*)malloc(total);
    memcpy(o, b, 2 + nf * 24);
    pos = 2 + nf * 24;
    for (i = 0; i < nf; i++) {
        uint8_t *e = o + 2 + i * 24;
        *(uint32_t*)(e + 16) = nsz[i];
        *(uint32_t*)(e + 20) = pos;
        memcpy(o + pos, nb[i], nsz[i]);
        pos += nsz[i];
        free(nb[i]);
    }
    free(nb); free(nsz); free(mp);
    *outn = total;
    return o;
}

/* ------------------------------------------------------------ ファイルを作る */
typedef FILE *(__cdecl *fopen_t)(const char *, const char *);
static fopen_t real_fopen;
static uint8_t *read_all(const char *path, uint32_t *len)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD n, got;
    uint8_t *b;
    if (h == INVALID_HANDLE_VALUE) return NULL;
    n = GetFileSize(h, NULL);
    b = (uint8_t*)malloc(n ? n : 1);
    if (!ReadFile(h, b, n, &got, NULL) || got != n) { CloseHandle(h); free(b); return NULL; }
    CloseHandle(h);
    *len = n;
    return b;
}
static int write_all(const char *path, const uint8_t *b, uint32_t n)
{
    char tmp[MAX_PATH];
    HANDLE h;
    DWORD w;
    wsprintfA(tmp, "%s.tmp", path);
    h = CreateFileA(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (!WriteFile(h, b, n, &w, NULL) || w != n) { CloseHandle(h); return 0; }
    CloseHandle(h);
    DeleteFileA(path);
    return MoveFileA(tmp, path);
}
static const char *base_name(const char *p)
{
    const char *b = p, *q;
    for (q = p; *q; q++) if (*q == '\\' || *q == '/' || *q == ':') b = q + 1;
    return b;
}
static const uint8_t *psec_for(const char *bn)
{
    int i;
    for (i = 0; i < g_npsec; i++) if (!_stricmp(bn, (const char*)g_psec[i])) return g_psec[i];
    return NULL;
}
static int handled_name(const char *bn)
{
    return !_stricmp(bn, "MGRAPHIC.EXE") || !_stricmp(bn, "DARKLAND.EXE") || (!_stricmp(bn, "MSGFILES") && g_msec) || psec_for(bn) != NULL;
}
/* 写しの中身を作る（b は使い切る。作れないときは NULL） */
static uint8_t *make_copy(const char *bn, uint8_t *b, uint32_t n, uint32_t *outn)
{
    const uint8_t *ps = psec_for(bn);
    *outn = n;
    if (!_stricmp(bn, "MGRAPHIC.EXE")) { if (patch_mgraphic(b, n)) return b; free(b); return NULL; }
    if (!_stricmp(bn, "DARKLAND.EXE")) {
        if (!patch_darkland_code(b, n)) { free(b); return NULL; }
        if (ps) apply_psec(ps, b, n);
        return b;
    }
    if (!_stricmp(bn, "MSGFILES")) {
        uint8_t *o = build_msgfiles(b, n, outn);
        free(b);
        return o;
    }
    if (ps) { apply_psec(ps, b, n); return b; }
    free(b);
    return NULL;
}
/* 写しの名前は「パッチの CRC_元の大きさ_元の名前」。コードの差し込み先（段の中の位置）は写しを作るときに決まるので、
 * 写しが既にあるときも元のファイルから型を探し直す */
static const char *patched_path(const char *orig_path, char *buf)
{
    const char *bn = base_name(orig_path);
    uint32_t n, on;
    uint8_t *b, *o;
    b = read_all(orig_path, &n);
    if (!b) return NULL;
    wsprintfA(buf, "%s\\%08X_%u_%s", g_dir, g_blob_crc, n, bn);
    if (GetFileAttributesA(buf) != INVALID_FILE_ATTRIBUTES) {
        int ok = 1;
        if (!_stricmp(bn, "MGRAPHIC.EXE")) ok = patch_mgraphic(b, n);
        if (!_stricmp(bn, "DARKLAND.EXE")) ok = patch_darkland_code(b, n);
        free(b);
        return ok ? buf : NULL;
    }
    {   /* 前の版のパッチで作った写しは消す */
        char pat[MAX_PATH], old[MAX_PATH], cur[16];
        WIN32_FIND_DATAA fd;
        HANDLE fh;
        wsprintfA(pat, "%s\\????????_*_%s", g_dir, bn);
        wsprintfA(cur, "%08X_", g_blob_crc);
        fh = FindFirstFileA(pat, &fd);
        if (fh != INVALID_HANDLE_VALUE) {
            do {
                if (_strnicmp(fd.cFileName, cur, 9)) { wsprintfA(old, "%s\\%s", g_dir, fd.cFileName); DeleteFileA(old); }
            } while (FindNextFileA(fh, &fd));
            FindClose(fh);
        }
    }
    o = make_copy(bn, b, n, &on);
    if (!o) return NULL;
    if (!write_all(buf, o, on)) { free(o); return NULL; }
    free(o);
    dbg("built %s\n", buf);
    return buf;
}

/* ------------------------------------------------------------ DOSBox の設定ファイル
 * 12 ドット表示は拡大後の画面が 200 x 倍率（2 / 3 倍）行のときに働く。縦横比の補正（aspect=true）は、出力が overlay / opengl
 * のとき（表示のときに伸ばすので拡大後は 400 行のまま）だけそのまま。ほかの出力では DOSBox が拡大のときに行を足すので false にした写しを渡す。
 * 拡大なし（scaler=none）は normal2x にする。元のファイルはそのまま */
static char g_cf_output[16] = "surface";
static int g_cf_aspect;
static void lower_word(const char *s, char *d, int n)
{
    int i = 0;
    while (*s == ' ' || *s == '\t') s++;
    while (*s && *s != ' ' && *s != '\t' && *s != '\r' && *s != '\n' && *s != '#' && i < n - 1) d[i++] = (char)tolower((unsigned char)*s++);
    d[i] = 0;
}
static const char *conf_path(const char *orig, char *buf)
{
    uint32_t n, i;
    uint8_t *b = read_all(orig, &n);
    char *o, sect[32] = "", key[32], val[32];
    uint32_t on = 0;
    int changed = 0, asp_line = -1, ln_start;
    if (!b) return NULL;
    o = (char*)malloc(n * 2 + 256);
    for (i = 0; i < n;) {
        uint32_t e = i, k;
        const char *line = (const char*)b + i, *eq;
        char tmp[512];
        while (e < n && b[e] != '\n') e++;
        k = e - i < sizeof tmp - 1 ? e - i : sizeof tmp - 1;
        memcpy(tmp, line, k); tmp[k] = 0;
        ln_start = (int)on;
        lower_word(tmp, key, sizeof key);
        if (key[0] == '[') { char *q = strchr(key, ']'); if (q) *q = 0; lstrcpynA(sect, key + 1, sizeof sect); }
        eq = strchr(tmp, '=');
        if (eq && key[0] != '#' && key[0] != '[') {
            char *q = strchr(key, '=');
            if (q) *q = 0;
            lower_word(eq + 1, val, sizeof val);
            if (!strcmp(sect, "sdl") && !strcmp(key, "output")) lstrcpynA(g_cf_output, val, sizeof g_cf_output);
            if (!strcmp(sect, "render") && !strcmp(key, "aspect")) { g_cf_aspect = !strcmp(val, "true"); asp_line = ln_start; }
            if (!strcmp(sect, "render") && !strcmp(key, "scaler") && !strcmp(val, "none")) {
                on += (uint32_t)wsprintfA(o + on, "scaler=normal2x\r\n");
                changed = 1;
                i = e < n ? e + 1 : e;
                continue;
            }
        }
        memcpy(o + on, line, (e < n ? e + 1 : e) - i);
        on += (e < n ? e + 1 : e) - i;
        i = e < n ? e + 1 : e;
    }
    if (g_cf_aspect && !(!strcmp(g_cf_output, "overlay") || !strncmp(g_cf_output, "opengl", 6))) {
        if (asp_line >= 0) {
            char *p = o + asp_line, *q = p;
            uint32_t len;
            while (q < o + on && *q != '\n') q++;
            if (q < o + on) q++;
            len = (uint32_t)(o + on - q);
            memmove(p + 14, q, len);
            memcpy(p, "aspect=false\r\n", 14);
            on = (uint32_t)(p + 14 + len - o);
        } else on += (uint32_t)wsprintfA(o + on, "\r\n[render]\r\naspect=false\r\n");
        g_cf_aspect = 0;
        changed = 1;
    }
    free(b);
    if (!changed) { free(o); return NULL; }
    wsprintfA(buf, "%s\\conf_%08X.conf", g_dir, crc32((const uint8_t*)orig, lstrlenA(orig)));
    if (!write_all(buf, (const uint8_t*)o, on)) { free(o); return NULL; }
    free(o);
    dbg("conf %s -> %s\n", orig, buf);
    return buf;
}

static FILE *__cdecl hook_fopen(const char *name, const char *mode)
{
    char buf[MAX_PATH];
    const char *pp;
    FILE *f;
    int ln = name ? lstrlenA(name) : 0;
    if (g_hires && ln > 5 && !_stricmp(name + ln - 5, ".conf") && mode && mode[0] == 'r' && !strchr(mode, '+')) {
        pp = conf_path(name, buf);
        if (pp && (f = real_fopen(pp, mode)) != NULL) return f;
        return real_fopen(name, mode);
    }
#ifdef DL_TEST
    if (name && g_logon > 1) dbg("fopen %s (%s)\n", name, mode ? mode : "");
#endif
    if (!name || !g_enabled || (mode && (strchr(mode, 'w') || strchr(mode, 'a')))) return real_fopen(name, mode);
    if (g_hires) sub_start(base_name(name));
    if (!handled_name(base_name(name))) return real_fopen(name, mode);
    EnterCriticalSection(&g_cs);
    pp = patched_path(name, buf);
    if (pp && !install_callbacks()) pp = NULL;
    LeaveCriticalSection(&g_cs);
    if (pp) {
        f = real_fopen(pp, (mode && strchr(mode, '+')) ? "rb" : mode);
        if (f) { dbg("redirect %s -> %s (%s)\n", name, pp, mode); return f; }
    }
    return real_fopen(name, mode);
}
static int hook_iat(void)
{
    uint8_t *base = (uint8_t*)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER *dh = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS*)(base + dh->e_lfanew);
    IMAGE_DATA_DIRECTORY *dd = &nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *id = (IMAGE_IMPORT_DESCRIPTOR*)(base + dd->VirtualAddress);
    int done = 0;
    for (; id->Name; id++) {
        const char *dll = (const char*)(base + id->Name);
        IMAGE_THUNK_DATA *ot, *ft;
        if (_stricmp(dll, "msvcrt.dll")) continue;
        ot = (IMAGE_THUNK_DATA*)(base + (id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk));
        ft = (IMAGE_THUNK_DATA*)(base + id->FirstThunk);
        for (; ot->u1.AddressOfData; ot++, ft++) {
            IMAGE_IMPORT_BY_NAME *ibn;
            DWORD old;
            if (ot->u1.Ordinal & IMAGE_ORDINAL_FLAG) continue;
            ibn = (IMAGE_IMPORT_BY_NAME*)(base + ot->u1.AddressOfData);
            if (strcmp((const char*)ibn->Name, "fopen")) continue;
            VirtualProtect(&ft->u1.Function, 4, PAGE_READWRITE, &old);
            ft->u1.Function = (DWORD)(uintptr_t)hook_fopen;
            VirtualProtect(&ft->u1.Function, 4, old, &old);
            done = 1;
        }
    }
    return done;
}

#ifdef DL_TEST
#include "testdbg.inc"
#endif

static void init(HMODULE self)
{
    char la[MAX_PATH];
#ifdef DL_TEST
    char v[8];
#endif
    HMODULE crt;
    InitializeCriticalSection(&g_cs);
    if (!GetEnvironmentVariableA("LOCALAPPDATA", la, MAX_PATH)) return;
    wsprintfA(g_dir, "%s\\Darklands_JP", la);
    CreateDirectoryA(g_dir, NULL);
#ifdef DL_TEST
    g_logon = GetEnvironmentVariableA("DL_LOG", v, sizeof v) > 0 ? (v[0] == '2' ? 2 : 1) : 0;
    g_nohi = GetEnvironmentVariableA("DL_NOHI", v, sizeof v) > 0;
#endif
    if (!find_dosbox()) { dbg("unknown DOSBox build\n"); return; }
    crt = GetModuleHandleA("msvcrt.dll");
    if (!crt) return;
    real_fopen = (fopen_t)GetProcAddress(crt, "fopen");
    if (!real_fopen) return;
    if (!load_blob(self)) { dbg("no patch data\n"); return; }
    if (!hook_iat()) { dbg("fopen import not found\n"); return; }
#ifdef DL_TEST
    testdbg_init();
    if (GetEnvironmentVariableA("DL_NOJP", v, sizeof v) > 0) return;
#endif
    g_enabled = 1;
    hires_init();
    dbg("Darklands JP active, blob %08X, %d glyphs\n", g_blob_crc, g_ngl);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)r;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        proxy_init();
        init(h);
#ifdef DL_TEST
        testio_init();
#endif
    }
    return TRUE;
}
