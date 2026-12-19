/* テスト用の仕組み（build.bat test のときだけ dl_jp.c から #include する） */
/* テスト用: 読み出しの見張り。trace.req（"開始 終了 秒" 16 進の線形番地）があれば、その範囲のページの読み出しを
 * 自前のページハンドラに通し、読んだ命令の CS:IP（実番地）と読んだ番地の最小・最大を数えて trace.txt に書く */
#define TMAX 4096
typedef struct { uint32_t cs, ip, n, lo, hi; } tr_t;
static tr_t g_tr[TMAX];
static int g_ntr;
static uint8_t *g_membase;
static uint32_t g_tlo, g_thi;
static void tr_note(uint32_t a)
{
    uint32_t cs = PHYS_CS, ip = R_IP;
    int i;
    if (a < g_tlo || a >= g_thi) return;
    for (i = 0; i < g_ntr; i++) if (g_tr[i].cs == cs && g_tr[i].ip == ip) break;
    if (i == g_ntr) { if (g_ntr >= TMAX) return; g_ntr++; g_tr[i].cs = cs; g_tr[i].ip = ip; g_tr[i].n = 0; g_tr[i].lo = a; g_tr[i].hi = a; }
    g_tr[i].n++;
    if (a < g_tr[i].lo) g_tr[i].lo = a;
    if (a > g_tr[i].hi) g_tr[i].hi = a;
}
static uint32_t __cdecl fh_rb(void *s, uint32_t a) { (void)s; tr_note(a); return g_membase[a]; }
static uint32_t __cdecl fh_rw(void *s, uint32_t a) { (void)s; tr_note(a); return g_membase[a] | (g_membase[a + 1] << 8); }
static uint32_t __cdecl fh_rd(void *s, uint32_t a) { (void)s; tr_note(a); return *(uint32_t*)(g_membase + a); }
static void __cdecl fh_wb(void *s, uint32_t a, uint32_t v) { (void)s; g_membase[a] = (uint8_t)v; }
static void __cdecl fh_ww(void *s, uint32_t a, uint32_t v) { (void)s; *(uint16_t*)(g_membase + a) = (uint16_t)v; }
static void __cdecl fh_wd(void *s, uint32_t a, uint32_t v) { (void)s; *(uint32_t*)(g_membase + a) = v; }
static uint32_t __cdecl fh_zero(void *s) { (void)s; return 0; }
static void *g_fvt[16];
static void *g_fobj[1] = {g_fvt};
static void trace_run(uint32_t lo, uint32_t hi, int secs)
{
    uint8_t **tr = (uint8_t**)A_TLB_READ;
    void **rh = (void**)A_TLB_RH;
    uint32_t pg, t;
    int i;
    FILE *f;
    char ob[MAX_PATH];
    for (i = 0; i < 16; i++) g_fvt[i] = (void*)fh_zero;
    g_fvt[2] = (void*)fh_rb; g_fvt[3] = (void*)fh_rw; g_fvt[4] = (void*)fh_rd;
    g_fvt[5] = (void*)fh_wb; g_fvt[6] = (void*)fh_ww; g_fvt[7] = (void*)fh_wd;
    g_membase = NULL;
    for (pg = 0; pg < 0xa0 && !g_membase; pg++) if (tr[pg]) g_membase = tr[pg];
    if (!g_membase) return;
    g_ntr = 0; g_tlo = lo; g_thi = hi;
    for (t = 0; t < (uint32_t)secs * 20; t++) {
        for (pg = lo >> 12; pg <= (hi - 1) >> 12; pg++) { tr[pg] = NULL; rh[pg] = g_fobj; }
        Sleep(50);
    }
    for (pg = lo >> 12; pg <= (hi - 1) >> 12; pg++) tr[pg] = g_membase;
    wsprintfA(ob, "%s\\trace.txt", g_dir);
    if ((f = fopen(ob, "w")) != NULL) {
        for (i = 0; i < g_ntr; i++) fprintf(f, "%05x %04x n %u lo %05x hi %05x\n", g_tr[i].cs, g_tr[i].ip, g_tr[i].n, g_tr[i].lo, g_tr[i].hi);
        fclose(f);
    }
}
/* テスト用: 関数の入口（55 8B EC + 1 バイトの push）にコールバックを置き、呼び出し元（far の戻り先）と引数を数える。
 * hook.req: "線形番地" を 1 行ずつ（最大 8 個）。hooks.txt に書き出すのは hookdump.req があるとき */
#define HMAX 8
#define HCALL 2048
static uint32_t g_hk_at[HMAX];
static int g_nhk;
typedef struct { uint32_t at; uint16_t rcs, rip, a[4]; uint32_t n; } hc_t;
static hc_t g_hc[HCALL];
static int g_nhc;
static uint32_t __cdecl cb_hook(void)
{
    uint32_t ip = PHYS_CS + (uint16_t)(R_IP - 4), ss = PHYS_SS;
    uint16_t sp = R_SP, rip = rw(ss + sp), rcs = rw(ss + (uint16_t)(sp + 2)), a[4];
    uint8_t pb;
    int i, k;
    for (k = 0; k < 4; k++) a[k] = rw(ss + (uint16_t)(sp + 4 + 2 * k));
    for (i = 0; i < g_nhc; i++) if (g_hc[i].at == ip && g_hc[i].rcs == rcs && g_hc[i].rip == rip) break;
    if (i == g_nhc && g_nhc < HCALL) { g_nhc++; g_hc[i].at = ip; g_hc[i].rcs = rcs; g_hc[i].rip = rip; g_hc[i].n = 0; memcpy(g_hc[i].a, a, 8); }
    if (i < g_nhc) g_hc[i].n++;
    /* 元の命令: push bp / mov bp,sp / push r */
    push16(R_BP);
    SET16(5, R_SP);
    pb = rb(ip + 3);
    {
        const uint32_t *sv = (const uint32_t*)(uintptr_t)(A_SEGPHYS - 32);   /* Segs.val[]（0.74 は 32 ビット） */
        uint16_t v = 0;
        (void)0;
        if (pb >= 0x50 && pb <= 0x57) v = (uint16_t)REG32(pb - 0x50);
        else if (pb == 0x06) v = (uint16_t)sv[0];
        else if (pb == 0x0e) v = (uint16_t)sv[1];
        else if (pb == 0x16) v = (uint16_t)sv[2];
        else if (pb == 0x1e) v = (uint16_t)sv[3];
        push16(v);
    }
    return 0;
}
#define CB_HOOK 0xf0
static void hook_install(uint32_t at)
{
    uint32_t *tab = (uint32_t*)A_CB_HANDLERS;
    if (tab[CB_HOOK] != A_CB_ILLEGAL && tab[CB_HOOK] != (uint32_t)(uintptr_t)cb_hook) { dbg("cb slot busy\n"); return; }
    tab[CB_HOOK] = (uint32_t)(uintptr_t)cb_hook;
    if (rb(at) != 0x55 || rb(at + 1) != 0x8b || rb(at + 2) != 0xec) { dbg("hook %05x: not a prologue\n", at); return; }
    wb(at, 0xfe); wb(at + 1, 0x38); wb(at + 2, CB_HOOK); wb(at + 3, 0);
    dbg("hook at %05x\n", at);
}
static void hook_dump(void)
{
    char ob[MAX_PATH];
    FILE *f;
    int i;
    wsprintfA(ob, "%s\\hooks.txt", g_dir);
    if ((f = fopen(ob, "w")) == NULL) return;
    for (i = 0; i < g_nhc; i++)
        fprintf(f, "%05x from %04x:%04x n %u args %04x %04x %04x %04x\n", g_hc[i].at, g_hc[i].rcs, g_hc[i].rip, g_hc[i].n, g_hc[i].a[0], g_hc[i].a[1], g_hc[i].a[2], g_hc[i].a[3]);
    fclose(f);
}
/* テスト用: g_dir\mem.req があれば、DOS のメモリ 1MB とレジスタを mem.bin / mem.txt に書く */
static DWORD WINAPI dump_thread(LPVOID p)
{
    char rq[MAX_PATH], ob[MAX_PATH];
    (void)p;
    wsprintfA(rq, "%s\\mem.req", g_dir);
    for (;;) {
        char tq[MAX_PATH];
        FILE *tf;
        Sleep(100);
        wsprintfA(tq, "%s\\trace.req", g_dir);
        if ((tf = fopen(tq, "r")) != NULL) {
            unsigned lo = 0, hi = 0; int secs = 5;
            fscanf(tf, "%x %x %d", &lo, &hi, &secs);
            fclose(tf);
            DeleteFileA(tq);
            trace_run(lo, hi, secs);
        }
        wsprintfA(tq, "%s\\hook.req", g_dir);
        if ((tf = fopen(tq, "r")) != NULL) {
            unsigned a;
            while (fscanf(tf, "%x", &a) == 1) hook_install(a);
            fclose(tf);
            DeleteFileA(tq);
        }
        wsprintfA(tq, "%s\\hookdump.req", g_dir);
        if (GetFileAttributesA(tq) != INVALID_FILE_ATTRIBUTES) { hook_dump(); DeleteFileA(tq); }
        if (GetFileAttributesA(rq) == INVALID_FILE_ATTRIBUTES) continue;
        {
            FILE *f;
            uint8_t *buf = (uint8_t*)malloc(0x110000);
            uint32_t a;
            for (a = 0; a < 0x110000; a++) {
                uint8_t *q = ((uint8_t**)A_TLB_READ)[a >> 12];
                buf[a] = q ? q[a] : 0;
            }
            wsprintfA(ob, "%s\\mem.bin", g_dir);
            if ((f = fopen(ob, "wb")) != NULL) { fwrite(buf, 1, 0x110000, f); fclose(f); }
            free(buf);
            wsprintfA(ob, "%s\\mem.txt", g_dir);
            if ((f = fopen(ob, "w")) != NULL) {
                fprintf(f, "cs %05x ip %04x ds %05x ss %05x es %05x sp %04x\n", PHYS_CS, R_IP, PHYS_DS, PHYS_SS, PHYS_ES, R_SP);
                {   const uint32_t *sv = (const uint32_t*)(uintptr_t)(A_SEGPHYS - 48); int k;
                    fprintf(f, "segs-48..+48:");
                    for (k = 0; k < 28; k++) fprintf(f, " %x", sv[k]);
                    fprintf(f, "\n");
                }
                {   /* VGA の頁（A0）の読み書きの処理の表（版で並びが違わないかを見る） */
                    void *h = ((void**)A_TLB_RH)[0xa0]; uint32_t *vt = h ? *(uint32_t**)h : NULL; int k;
                    fprintf(f, "rh a0 %p vt", h);
                    for (k = 0; vt && k < 10; k++) fprintf(f, " %08x", vt[k]);
                    h = ((void**)A_TLB_WH)[0xa0]; vt = h ? *(uint32_t**)h : NULL;
                    fprintf(f, "\nwh a0 %p vt", h);
                    for (k = 0; vt && k < 10; k++) fprintf(f, " %08x", vt[k]);
                    fprintf(f, "\n");
                }
                fclose(f);
            }
        }
        DeleteFileA(rq);
    }
}

static void testdbg_init(void)
{
    CreateThread(NULL, 0, dump_thread, NULL, 0, NULL);
}
