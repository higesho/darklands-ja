/* ------------------------------------------------ DOSBox の中身（番地は型で探す。tools/mksig.py → sigs.h）
 * dl_jp.c から #include する */
#include "sigs.h"
static uint32_t g_addr[NSIG];
#define A_CB_HANDLERS (g_addr[S_CB_HANDLERS])
#define A_CB_ILLEGAL (g_addr[S_CB_ILLEGAL])
#define A_REGS (g_addr[S_REGS])
#define A_SEGPHYS (g_addr[S_SEGPHYS])
#define A_TLB_READ (g_addr[S_TLB])
#define A_TLB_WRITE (g_addr[S_TLB] + 0x400000u)
#define A_TLB_RH (g_addr[S_TLB] + 0x800000u)
#define A_TLB_WH (g_addr[S_TLB] + 0xc00000u)
#define A_GSTART (g_addr[S_GFX_START])
#define A_GEND (g_addr[S_GFX_END])
#define A_CLRCACHE (g_addr[S_CLRCACHE])          /* render.scale.clearCache */
#define A_SIZE (A_CLRCACHE - 0x10u)              /* render.scale.size */
#define A_INMODE (A_CLRCACHE - 0x0cu)            /* render.scale.inMode（0 = 8 ビット） */
#define A_OUTMODE (A_CLRCACHE - 0x08u)           /* render.scale.outMode（3 = 32 ビット） */
#define A_OP (A_CLRCACHE - 0x04u)                /* render.scale.op */
#define A_CACHEPITCH (A_CLRCACHE + 0x20u)        /* render.scale.cachePitch */
#define A_SRCCACHE (g_addr[S_SRCCACHE])          /* scalerSourceCache */
#define A_LUT (g_addr[S_LUT])                    /* render.pal.lut.b32 */

static int sig_match(const uint8_t *p, const dbx_sig *s)
{
    int k;
    for (k = 0; k < s->len; k++) if (s->pat[k] >= 0 && p[k] != (uint8_t)s->pat[k]) return 0;
    return 1;
}
/* 実行できる節を探して、各型がちょうど 1 か所に当たれば番地を決める */
static int find_dosbox(void)
{
    uint8_t *base = (uint8_t*)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    IMAGE_SECTION_HEADER *sh = IMAGE_FIRST_SECTION(nh);
    int i, j, hits[NSIG] = {0};
    uint32_t val[NSIG] = {0};
    for (i = 0; i < nh->FileHeader.NumberOfSections; i++, sh++) {
        uint8_t *p = base + sh->VirtualAddress;
        uint32_t len = sh->Misc.VirtualSize, k;
        if (!(sh->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        for (k = 0; k + 64 <= len; k++)
            for (j = 0; j < NSIG; j++) {
                const dbx_sig *s = &SIGS[j];
                if (s->pat[0] >= 0 && p[k] != (uint8_t)s->pat[0]) continue;
                if (!sig_match(p + k, s)) continue;
                hits[j]++;
                val[j] = s->kind == 0 ? (uint32_t)(uintptr_t)(p + k) : *(const uint32_t*)(p + k + s->at);
            }
    }
    for (j = 0; j < NSIG; j++) {
        if (hits[j] != 1) { dbg("sig %s: %d hits\n", SIGS[j].name, hits[j]); return 0; }
        g_addr[j] = val[j];
        dbg("sig %s = %08x\n", SIGS[j].name, val[j]);
    }
    return 1;
}

typedef uint32_t (__cdecl *ph_rb)(void *self, uint32_t a);
typedef void (__cdecl *ph_wb)(void *self, uint32_t a, uint32_t v);
static __inline uint8_t rb(uint32_t a)
{
    uint8_t *p = ((uint8_t**)A_TLB_READ)[a >> 12];
    void *h;
    if (p) return p[a];
    h = ((void**)A_TLB_RH)[a >> 12];
    return (uint8_t)((ph_rb)((*(void***)h)[2]))(h, a);
}
static __inline void wb(uint32_t a, uint8_t v)
{
    uint8_t *p = ((uint8_t**)A_TLB_WRITE)[a >> 12];
    void *h;
    if (p) { p[a] = v; return; }
    h = ((void**)A_TLB_WH)[a >> 12];
    ((ph_wb)((*(void***)h)[5]))(h, a, v);
}
static __inline uint16_t rw(uint32_t a) { return (uint16_t)(rb(a) | (rb(a + 1) << 8)); }
static __inline void ww(uint32_t a, uint16_t v) { wb(a, (uint8_t)v); wb(a + 1, (uint8_t)(v >> 8)); }
#define REG32(i) (((uint32_t*)A_REGS)[i])
#define R_AX ((uint16_t)REG32(0))
#define R_CX ((uint16_t)REG32(1))
#define R_DX ((uint16_t)REG32(2))
#define R_BX ((uint16_t)REG32(3))
#define R_SP ((uint16_t)REG32(4))
#define R_BP ((uint16_t)REG32(5))
#define R_SI ((uint16_t)REG32(6))
#define R_DI ((uint16_t)REG32(7))
#define R_IP ((uint16_t)REG32(8))
#define SET16(i, v) (*(uint16_t*)&REG32(i) = (uint16_t)(v))
#define PHYS_ES (((uint32_t*)A_SEGPHYS)[0])
#define PHYS_CS (((uint32_t*)A_SEGPHYS)[1])
#define PHYS_SS (((uint32_t*)A_SEGPHYS)[2])
#define PHYS_DS (((uint32_t*)A_SEGPHYS)[3])
static void push16(uint16_t v) { SET16(4, R_SP - 2); ww(PHYS_SS + R_SP, v); }
static uint16_t pop16(void) { uint16_t v = rw(PHYS_SS + R_SP); SET16(4, R_SP + 2); return v; }
