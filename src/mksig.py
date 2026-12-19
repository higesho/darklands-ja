# DOSBox の中の番地を「検索式」で見つけるための型（シグネチャ）を作る。
#   python -I tools/mksig.py <dosbox.exe> [他の dosbox.exe ...]  -> src/sigs.h
# 元にする版は Steam Darklands 付属の DOSBox 0.74（md5 33294e0a…、Steam MOO と同じ）。番地は MOO1 パッチで確かめたもの。
# 各番地について、それを参照している命令の前後のバイト列を取り、番地・他の絶対番地・rel32 を伏せ字にして、
# .text の中で 1 か所にだけ当たるものを選ぶ。DLL は同じ型で探し、当たった所の決まった位置から番地を読む。
import sys, os, struct, pefile

KNOWN = {   # 名前: 番地（Steam 0.74）
    'CB_HANDLERS': 0x74b440, 'CB_ILLEGAL': 0x416050, 'REGS': 0x74b1c0, 'SEGPHYS': 0x74b100, 'TLB': 0x74b6b0,
    'GFX_START': 0x516f60, 'GFX_END': 0x517430, 'CLRCACHE': 0x1ee1c74, 'SRCCACHE': 0x1eebef0, 'LUT': 0x1ee20a8,
}
KNOWN2 = {  # GOG DOSBox 0.74-2.1（md5 2318a446）。型がこちらでも同じ番地に当たることを確かめる
    'CB_HANDLERS': 0x75b460, 'CB_ILLEGAL': 0x415e30, 'REGS': 0x75b1e0, 'SEGPHYS': 0x75b110, 'TLB': 0x75b6d0,
    'GFX_START': 0x51fee0, 'GFX_END': 0x520390, 'CLRCACHE': 0x1ef16c4, 'SRCCACHE': 0x1efb9a0, 'LUT': 0x1ef1af8,
}
KNOWN3 = {  # DOSBox 0.74-3（md5 90c338ef、公式版。GOG の新しめの作品や D-Fend Reloaded に入っている）
    'CB_HANDLERS': 0x74d460, 'CB_ILLEGAL': 0x415e40, 'REGS': 0x74d1e0, 'SEGPHYS': 0x74d110, 'TLB': 0x74d6d0,
    'GFX_START': 0x518790, 'GFX_END': 0x518c40, 'CLRCACHE': 0x1ee36b4, 'SRCCACHE': 0x1eed980, 'LUT': 0x1ee3ae8,
}
FUNCS = {'GFX_START', 'GFX_END'}     # 関数そのもの（入口のバイト列で探す。版で違うバイトは伏せる）

def load(p):
    pe = pefile.PE(p, fast_load=True)
    for s in pe.sections:
        if s.Name.rstrip(b'\0') == b'.text':
            return pe.OPTIONAL_HEADER.ImageBase + s.VirtualAddress, s.get_data()[:s.Misc_VirtualSize]
    raise SystemExit('no .text')

def mask_bytes(b, keep_off):
    # b: bytes, 返す: 伏せ字のリスト（None = 何でもよい）。keep_off の 4 バイト（目的の番地）も伏せる
    m = list(b)
    i = 0
    while i + 4 <= len(b):
        v = struct.unpack_from('<I', b, i)[0]
        if 0x400000 <= v < 0x3000000:
            for k in range(4): m[i + k] = None
            i += 4; continue
        i += 1
    for k in range(len(b) - 4):
        if b[k] in (0xe8, 0xe9):
            for j in range(1, 5): m[k + j] = None
    if keep_off is not None:
        for k in range(4): m[keep_off + k] = None
    return m

def find_all(text, pat):
    # pat: list of int|None。最初の確かなバイトで当たりを取ってから比べる
    first = next(i for i, v in enumerate(pat) if v is not None)
    res = []
    start = 0
    n = len(pat)
    key = pat[first]
    while True:
        i = text.find(bytes([key]), start)
        if i < 0: break
        s = i - first
        if s >= 0 and s + n <= len(text):
            ok = True
            for k, v in enumerate(pat):
                if v is not None and text[s + k] != v: ok = False; break
            if ok: res.append(s)
        start = i + 1
    return res

def make(text, base, name, addr, others=()):
    def good(pat, at, kind):
        if resolve(text, base, pat, at, kind) != addr: return False
        return all(resolve(t, b, pat, at, kind) == a for t, b, a in others)
    tgt = struct.pack('<I', addr)
    cands = []
    if name in FUNCS:
        off = addr - base
        for L in (16, 20, 24, 32, 48, 64):
            pat = mask_bytes(text[off:off + L], None)
            for t, b, a in others:
                o = a - b
                pat = [None if v is None or t[o + k] != v else v for k, v in enumerate(pat)]
            if good(pat, 0, 'func'):
                return pat, 0, 'func'
        raise SystemExit('no unique sig for ' + name)
    i = 0
    while True:
        i = text.find(tgt, i)
        if i < 0: break
        cands.append(i); i += 1
    for L in (8, 12, 16, 20, 24, 32, 40):
        for c in cands:
            for pre in sorted(set(range(2, L - 3))):
                s = c - pre
                if s < 0: continue
                pat = mask_bytes(text[s:s + L + 4], pre)
                if sum(v is not None for v in pat) < 6: continue
                if good(pat, pre, 'ref'):
                    return pat, pre, 'ref'
    raise SystemExit('no unique sig for ' + name)

def resolve(text, base, pat, at, kind):
    hits = find_all(text, pat)
    if len(hits) != 1: return None
    if kind == 'func': return base + hits[0]
    return struct.unpack_from('<I', text, hits[0] + at)[0]

def main():
    ref = sys.argv[1]
    base, text = load(ref)
    sigs = []
    gog = os.environ['GOG_DOSBOX']        # GOG 版の DOSBox.exe（0.74-2.1）
    gb, gt = load(gog)
    d3 = os.environ['DOSBOX_0743']      # DOSBox 0.74-3 の DOSBox.exe
    b3, t3 = load(d3)
    for name, addr in KNOWN.items():
        pat, at, kind = make(text, base, name, addr, [(gt, gb, KNOWN2[name]), (t3, b3, KNOWN3[name])])
        assert resolve(text, base, pat, at, kind) == addr
        sigs.append((name, pat, at, kind))
        print('%-12s %s len %d' % (name, kind, len(pat)))
    for other in sys.argv[2:]:
        b2, t2 = load(other)
        print(os.path.basename(os.path.dirname(other)), {n: (hex(resolve(t2, b2, p, a, k)) if resolve(t2, b2, p, a, k) else None) for n, p, a, k in sigs})
    out = os.path.join(os.path.dirname(__file__), '..', 'src', 'sigs.h')
    with open(out, 'w', encoding='utf-8', newline='\r\n') as f:
        f.write('/* tools/mksig.py が作る（手で直さない）。DOSBox の中の番地を探す型。-1 = 何でもよいバイト */\n')
        f.write('typedef struct { const char *name; int kind; int at; int len; const short *pat; } dbx_sig;  /* kind 0 = 関数の入口, 1 = 命令の中の番地 */\n')
        for name, pat, at, kind in sigs:
            f.write('static const short SIG_%s[] = {%s};\n' % (name, ','.join('-1' if v is None else '0x%02x' % v for v in pat)))
        f.write('enum {%s, NSIG};\n' % ', '.join('S_' + n for n, *_ in sigs))
        f.write('static const dbx_sig SIGS[NSIG] = {\n')
        for name, pat, at, kind in sigs:
            f.write('    {"%s", %d, %d, %d, SIG_%s},\n' % (name, 0 if kind == 'func' else 1, at, len(pat), name))
        f.write('};\n')
    print('wrote', out)

main()
