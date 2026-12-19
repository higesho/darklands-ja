/* tools/mksig.py が作る（手で直さない）。DOSBox の中の番地を探す型。-1 = 何でもよいバイト */
typedef struct { const char *name; int kind; int at; int len; const short *pat; } dbx_sig;  /* kind 0 = 関数の入口, 1 = 命令の中の番地 */
static const short SIG_CB_HANDLERS[] = {0x14,0x85,-1,-1,-1,-1,0x83,0xc4,0x0c,0xc3,0xc7,0x04};
static const short SIG_CB_ILLEGAL[] = {0x85,-1,-1,-1,-1,-1,-1,-1,-1,0x75,0xed,0x31,0xd2,0x89,0x14,0x85};
static const short SIG_REGS[] = {0x8b,0x1d,-1,-1,-1,-1,0x83,0xc2,0x28,0x89,0x14,0x24};
static const short SIG_SEGPHYS[] = {0x8b,0x35,-1,-1,-1,-1,0xf6,0xc1,0x01,0x89,0x74,0x24};
static const short SIG_TLB[] = {0x89,0x0c,0x85,-1,-1,-1,-1,0x31,0xc9,0x89,0x0c,0x85};
static const short SIG_GFX_START[] = {0x83,0xec,0x1c,0x80,0x3d,-1,-1,-1,-1,0x00,0x89,0x74,0x24,0x14,0x8b,0x74};
static const short SIG_GFX_END[] = {0x83,0xec,0x4c,0x80,0x3d,-1,-1,-1,-1,0x00,0x89,-1,0x24,-1,0x8b,-1};
static const short SIG_CLRCACHE[] = {0x01,0x80,0x3d,-1,-1,-1,-1,0x00,0x89,0x35,-1,-1,-1,-1,0x89,0x1d};
static const short SIG_SRCCACHE[] = {0x01,0xba,-1,-1,-1,-1,0x89,0x4c,0x24,0x0c,0x8b,0x0d};
static const short SIG_LUT[] = {0x66,0x39,0x84,0x1b,-1,-1,-1,-1,0x74,0x13,0xc6,0x05};
enum {S_CB_HANDLERS, S_CB_ILLEGAL, S_REGS, S_SEGPHYS, S_TLB, S_GFX_START, S_GFX_END, S_CLRCACHE, S_SRCCACHE, S_LUT, NSIG};
static const dbx_sig SIGS[NSIG] = {
    {"CB_HANDLERS", 1, 2, 12, SIG_CB_HANDLERS},
    {"CB_ILLEGAL", 1, 5, 16, SIG_CB_ILLEGAL},
    {"REGS", 1, 2, 12, SIG_REGS},
    {"SEGPHYS", 1, 2, 12, SIG_SEGPHYS},
    {"TLB", 1, 3, 12, SIG_TLB},
    {"GFX_START", 0, 0, 16, SIG_GFX_START},
    {"GFX_END", 0, 0, 16, SIG_GFX_END},
    {"CLRCACHE", 1, 3, 16, SIG_CLRCACHE},
    {"SRCCACHE", 1, 2, 12, SIG_SRCCACHE},
    {"LUT", 1, 4, 12, SIG_LUT},
};
