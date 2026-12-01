"""RenderWare 3.7 clump reader for the PS2 / PSP Origins packages (offline converter, step 1).
PS2 native geometry: DMA chain + VIF unpacks, decoded after librw (src/ps2/ps2.cpp, ps2skin.cpp)."""
import struct

V_STAMP = 0x1C020065

def chunks(b, o, end):
    while o + 12 <= end:
        t, s, v = struct.unpack_from('<III', b, o)
        yield t, o + 12, s
        o += 12 + s

def find(b, o, end, t):
    return [(p, s) for tt, p, s in chunks(b, o, end) if tt == t]

def one(b, o, end, t):
    r = find(b, o, end, t)
    return r[0] if r else (None, 0)

# ---- VIF / DMA ----
def vif_unpack_fmt(cmd):
    vn = (cmd >> 26) & 3; vl = (cmd >> 24) & 3
    comps = vn + 1; bits = (32, 16, 8, 5)[vl]
    return comps, bits

def decode_unpack(data, comps, bits, num, signed):
    out = []
    if bits == 32:
        for k in range(num):
            out.append(struct.unpack_from('<%df' % comps, data, k * comps * 4))
    elif bits == 16:
        f = '<%d%s' % (comps, 'h' if signed else 'H')
        for k in range(num): out.append(struct.unpack_from(f, data, k * comps * 2))
    elif bits == 8:
        f = '<%d%s' % (comps, 'b' if signed else 'B')
        for k in range(num): out.append(struct.unpack_from(f, data, k * comps))
    else:
        raise ValueError('V4_5 not handled')
    return out

def vif_stream(words, pos, n, cb, ctx):
    """run VIF codes in words[pos:pos+n] (32-bit words); cb(kind, addr, comps, bits, num, rawbytes, flags)"""
    end = pos + n
    raw = ctx['raw']
    while pos < end:
        code = words[pos]; cmd = (code >> 24) & 0x7F; pos += 1
        if cmd & 0x60 == 0x60:   # UNPACK
            comps = ((cmd >> 2) & 3) + 1; bits = (32, 16, 8, 5)[cmd & 3]
            num = (code >> 16) & 0xFF or 256
            addr = code & 0x3FF; usn = (code >> 14) & 1; flg = (code >> 15) & 1
            nbytes = ((comps * bits * num + 31) // 32) * 4
            data = raw[pos * 4: pos * 4 + nbytes]
            cb('unpack', addr, comps, bits, num, data, usn)
            pos += nbytes // 4
        elif cmd in (0x50, 0x51):   # DIRECT / DIRECTHL
            q = code & 0xFFFF or 65536; pos += q * 4
        elif cmd == 0x20: pos += 1   # STMASK
        elif cmd in (0x30, 0x31): pos += 4   # STROW / STCOL
        elif cmd == 0x4A: pos += ((code >> 16) & 0xFF or 256) * 2   # MPG
        else: cb('code', cmd, code, 0, 0, b'', 0)
    return pos

def native_mesh(raw):
    """one mesh's DMA chain -> batches: list of {addr: (comps, bits, num, data, unsigned)} in order"""
    words = struct.unpack('<%dI' % (len(raw) // 4), raw[: len(raw) // 4 * 4])
    ctx = {'raw': raw}
    batches = [[]]
    def cb(kind, a, b_, c, d, e, f):
        if kind == 'unpack': batches[-1].append((a, b_, c, d, e, f))
        elif kind == 'code' and a in (0x14, 0x15, 0x17):   # MSCAL / MSCALF / MSCNT: a batch ends
            batches.append([])
    t = 0
    while t < len(words):
        tag = words[t]; qwc = tag & 0xFFFF; id_ = (tag >> 28) & 7
        if id_ == 1:   # cnt: VIF codes in tag words 2,3 then qwc qwords
            vif_stream(words, t + 2, 2 + qwc * 4, cb, ctx); t += 4 + qwc * 4
        elif id_ == 3:   # ref: data at tag[1] qwords from the start, VIF codes in tag words 2,3 apply to it
            addr = words[t + 1]
            sub = list(words[t + 2:t + 4]) + list(words[addr * 4: addr * 4 + qwc * 4])
            sraw = raw[(t + 2) * 4:(t + 4) * 4] + raw[addr * 16: addr * 16 + qwc * 16]
            vif_stream(sub, 0, len(sub), cb, {'raw': sraw}); t += 4
        elif id_ == 6:   # ret: its qwc qwords follow it, then the chain ends
            vif_stream(words, t + 2, 2 + qwc * 4, cb, ctx); break
        else:
            raise ValueError('DMA tag %08x at %d' % (tag, t))
    return [x for x in batches if x]

# ---- clump ----
def read_skin(b, p, s, native):
    t0, s0, v0 = struct.unpack_from('<III', b, p)
    if t0 == 1 and (v0 >> 16) == 0x1C02 and s0 <= s - 12: sp, ss = p + 12, s0
    else: sp, ss = p, s
    o = sp
    if native:
        plat = struct.unpack_from('<I', b, o)[0]; o += 4
    nb, nused, maxw, _ = b[o:o + 4]; o += 4
    used = list(b[o:o + nused]); o += nused
    if not native:
        nv = None
        return {'nbones': nb, 'used': used, 'maxw': maxw, 'at': o}
    inv = [struct.unpack_from('<16f', b, o + 64 * k) for k in range(nb)]; o += 64 * nb
    return {'nbones': nb, 'used': used, 'maxw': maxw, 'inv': inv}

def read_geometry(b, p, s):
    sp, ss = one(b, p, p + s, 0x01)
    fmt, ntri, nvert, nmorph = struct.unpack_from('<Iiii', b, sp)
    g = {'fmt': fmt, 'ntri': ntri, 'nvert': nvert, 'native': bool(fmt & 0x01000000), 'ntex': (fmt >> 16) & 0xFF or (2 if fmt & 0x80 else 1 if fmt & 4 else 0)}
    g['flags'] = fmt & 0xFF
    o = sp + 16
    if not g['native']:
        if g['flags'] & 8: g['prelit'] = [b[o + 4 * k:o + 4 * k + 4] for k in range(nvert)]; o += 4 * nvert
        g['uv'] = []
        for t in range(g['ntex']):
            g['uv'].append([struct.unpack_from('<2f', b, o + 8 * k) for k in range(nvert)]); o += 8 * nvert
        g['tris'] = [struct.unpack_from('<4H', b, o + 8 * k) for k in range(ntri)]; o += 8 * ntri
        # morph target 0
        sph = struct.unpack_from('<4f', b, o); hv, hn = struct.unpack_from('<ii', b, o + 16); o += 24
        g['pos'] = [struct.unpack_from('<3f', b, o + 12 * k) for k in range(nvert)] if hv else []; o += 12 * nvert if hv else 0
        g['nrm'] = [struct.unpack_from('<3f', b, o + 12 * k) for k in range(nvert)] if hn else []; o += 12 * nvert if hn else 0
    ml, mls = one(b, p, p + s, 0x08)
    mats = []
    for mp, ms in find(b, ml, ml + mls, 0x07):
        tp, ts = one(b, mp, mp + ms, 0x06)
        names = [b[q:q + n].split(b'\0')[0].decode() for q, n in find(b, tp, tp + ts, 0x02)] if tp else []
        msp, _ = one(b, mp, mp + ms, 0x01)
        col = tuple(b[msp + 4:msp + 8])
        mats.append({'tex': names[0] if names else None, 'col': col})
    mlsp, _ = one(b, ml, ml + mls, 0x01)
    nmat = struct.unpack_from('<i', b, mlsp)[0]
    idx = struct.unpack_from('<%di' % nmat, b, mlsp + 4)
    allm = []; j = 0
    for i in idx:
        if i < 0: allm.append(mats[j]); j += 1
        else: allm.append(allm[i])
    g['mats'] = allm
    ep, es = one(b, p, p + s, 0x03)
    bm, bms = one(b, ep, ep + es, 0x50E)
    flags, nmesh, nidx = struct.unpack_from('<III', b, bm)
    g['strip'] = flags == 1
    has_idx = 12 + 8 * nmesh + 4 * nidx <= bms
    meshes = []; o = bm + 12
    for k in range(nmesh):
        ni, mi = struct.unpack_from('<II', b, o); o += 8
        m = {'nidx': ni, 'mat': mi}
        if has_idx:
            m['idx'] = struct.unpack_from('<%dI' % ni, b, o); o += 4 * ni
        meshes.append(m)
    g['meshes'] = meshes
    nd, nds = one(b, ep, ep + es, 0x510)
    if nd is not None:
        q = nd; sp2, ss2 = one(b, nd, nd + nds, 0x01)
        q = sp2 + 4
        g['nplat'] = struct.unpack_from('<I', b, sp2)[0]
        for m in (meshes if g['nplat'] == 4 else []):
            size, noref = struct.unpack_from('<II', b, q); q += 8
            m['raw'] = b[q:q + size] + bytes(-size % 16); q += size
    sk, sks = one(b, ep, ep + es, 0x116)
    if sk is not None: g['skin'] = read_skin(b, sk, sks, g['native'])
    g['ext'] = [(hex(t), s_) for t, _, s_ in chunks(b, ep, ep + es)]
    return g

def read_clump(b, off):
    t, s, v = struct.unpack_from('<III', b, off)
    p, end = off + 12, off + 12 + s
    fl, fls = one(b, p, end, 0x0E)
    fsp, _ = one(b, fl, fl + fls, 0x01)
    nf = struct.unpack_from('<i', b, fsp)[0]
    frames = []
    for k in range(nf):
        rot = struct.unpack_from('<9f', b, fsp + 4 + 56 * k); pos = struct.unpack_from('<3f', b, fsp + 4 + 56 * k + 36)
        parent, = struct.unpack_from('<i', b, fsp + 4 + 56 * k + 48)
        frames.append({'rot': rot, 'pos': pos, 'parent': parent})
    gl, gls = one(b, p, end, 0x1A)
    geoms = [read_geometry(b, gp, gs) for gp, gs in find(b, gl, gl + gls, 0x0F)]
    atoms = []
    for ap, as_ in find(b, p, end, 0x14):
        asp, _ = one(b, ap, ap + as_, 0x01)
        fi, gi, f1, f2 = struct.unpack_from('<iiii', b, asp)
        atoms.append({'frame': fi, 'geom': gi, 'flags': f1})
    return {'frames': frames, 'geoms': geoms, 'atoms': atoms}
