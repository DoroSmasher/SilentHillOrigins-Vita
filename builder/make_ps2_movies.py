#!/usr/bin/env python3
"""make_ps2_movies.py - PS2 story movies -> HD streams for the SH Origins Vita port (movies_hd).

The Vita port (vita_game/movie_avc.c, hd1..hd5) plays ux0:data/sho_native/movies_hd/<NAME>.h264 in place of the
picture of the PSP movie <NAME>.PMF: one H.264 access unit (AU, split at the access unit delimiter) for every picture
the PMF gives, in display order. Sound, subtitles and timing stay the PSP movie's. So every file made here has:
  * exactly as many pictures as the PMF has video AUs, picture i = the PS2 picture shown at the same moment;
  * 960 x 544, H.264 Main, level 3.1, no B pictures, an AUD before every picture, every AU < 256 KiB (AU_SLOT).

Sources: the player's own discs (PS2 Europe or USA, PSP USA). The PS2 'W' movies (16:9, anamorphic, with bars)
scaled to the full 960 x 544 frame give the PSP's framing (bars 20/272 on PSP = 40/544). PS2 Europe is 25 fps, PSP 29.97:
picture i of the PMF shows PS2 picture round(i * 25 * 1001/30000 + d(i)); d(i) per movie is in MOVIES below
(measured offline with content matching, cut timing and brightness changes; see ANALYSIS in MANIFEST).
PS2 USA is 29.97 fps too: its table is USA below.
Those anchors hold only for the exact discs they were measured on, so the sources are checked by sha256.

Only the standard library and ffmpeg/ffprobe (a build with libx264) are needed.

  python make_ps2_movies.py --ps2-iso PS2.iso --psp-iso PSP.iso --out OUTDIR [--plan] [--only SCENE01 ...]
         [--with-menu] [--all-languages] [--crf 18] [--threads 8] [--ffmpeg DIR] [--keep-work] [--force]

Output: OUTDIR/ux0/data/sho_native/movies_hd/<NAME>.h264 and OUTDIR/MANIFEST.txt.
"""
import argparse, hashlib, json, os, shutil, struct, subprocess, sys, time

R = 25.0 * 1001.0 / 30000.0          # PS2 pictures per PSP picture (25 fps vs 30000/1001 fps)
W, H = 960, 544
FRAME = W * H * 3 // 2               # yuv420p
AU_SLOT = 256 * 1024                 # movie_avc.c: one AU must fit
BELOW_NORMAL = 0x00004000            # Windows BELOW_NORMAL_PRIORITY_CLASS

# x264 settings of the accepted SCENE01 file (its SEI: Main, cabac, ref=1, bframes=0, keyint=30, keyint_min=3,
# me=hex, subme=8, trellis=2, 8x8dct=0, weightp=0, rc_lookahead=30, crf=18) plus aud=1 (the Vita splits AUs at AUDs)
X264 = "ref=1:bframes=0:keyint=30:min-keyint=3:me=hex:subme=8:trellis=2:8x8dct=0:weightp=0:rc-lookahead=30:aud=1"

# name: (PS2 path on the PS2 disc, PSP path on the PSP disc, group, PS2 sha256, PMF sha256,
#        anchors [(psp picture, ps2 picture as float)] - linear between anchors, slope R after the last)
P2 = "MOVIES/"
P1 = "PSP_GAME/USRDIR/MOVIES/"
SCENE01_ANCH = [(0, 0.0), (4362, 3638.635), (4363, 3641.4692), (4540, 3789.1167), (4541, 3788.9508), (4845, 4042.5375)]
MOVIES = {
    "SCENE01":    (P2 + "S/SCN01W.PSS",  P1 + "SCENE01.PMF", "story",
                   "7a4345e4fe5623d0dee235894787c92c79d5fb4d58862124f4a9de9df36bbe65",
                   "3a3ddd161677d72e396c05fcd457552b9c8fbc93feb789c9e94da255eaa75b01", SCENE01_ANCH),
    "SCENE01FRE": (P2 + "S/SCN01WF.PSS", P1 + "SCENE01FRE.PMF", "story",
                   "b92eb4c8677017f8ca9fda6612d40432a8f764b0d5ab52db4319fb3eb9121f44",
                   "77b5a8dd4ec433ea8513f962c5b693c2a88668f093e24480399a3f7e34f92e79", SCENE01_ANCH),
    "SCENE01GER": (P2 + "S/SCN01WG.PSS", P1 + "SCENE01GER.PMF", "story",
                   "c6e1739210d496314538ac0387dc6ca7011072b1230c966637bed583c9e69695",
                   "13bf11ad2fd033b044977b19fe313108bbef5e010773c50aa43519e37ed92122", SCENE01_ANCH),
    "SCENE01ITA": (P2 + "S/SCN01WI.PSS", P1 + "SCENE01ITA.PMF", "story",
                   "a1f2d3d2984b6a7880980c810c9bd0b16aa9eaa9767059426835686264cf9c38",
                   "baa8fd47d2ad64d4eada9c3655cb39b425353976e85dc268c71f0a024d826b4a", SCENE01_ANCH),
    "SCENE01SPA": (P2 + "S/SCN01WS.PSS", P1 + "SCENE01SPA.PMF", "story",
                   "d5facc002aed8eb51c806d199e971e2d8277dc0caef40e23977ff069e48bef84",
                   "1d449158a793d3e0fdee1a5455e28d06aae9b2b78550bc816909223f7d0ce72d", SCENE01_ANCH),
    "SCENE18":    (P2 + "S/SCN18W.PSS",  P1 + "SCENE18.PMF", "story",
                   "13c0ad1abdfe8e22cc96dd6629dc06cd052666512ceb95d617aeb3861be1ce49",
                   "270408c2155cc4888f436554c7a1be714d9690da25fef0c954ef74dbc211b059",
                   [(0, 1.0), (169, 141.9742), (170, 141.8083), (868, 724.0567), (869, 723.8908), (1119, 932.4325)]),
    "SCENE19":    (P2 + "S/SCN19W.PSS",  P1 + "SCENE19.PMF", "story",
                   "937c6a9785f3a973297f8387115045db0d5b39346721d40f5c32d5a3ab8bca35",
                   "97e69e35f738666fd3eb5f7bb4c98aadee6c733fe0481f1f82f497c8ef88c9c0",
                   [(0, 1.0), (342, 286.285), (343, 286.1192), (527, 439.6058), (528, 441.44), (549, 458.9575),
                    (550, 458.7917), (883, 736.5692), (884, 738.4033), (1557, 1299.7975), (1558, 1304.6317),
                    (1675, 1402.2292), (1676, 1399.0633), (2710, 2261.5917)]),
    "SCENE20":    (P2 + "S/SCN20W.PSS",  P1 + "SCENE20.PMF", "story",
                   "471a909ed35c8ef55176afde7f558ec7bdf0e4c8c388211a41365f3dac389123",
                   "e73c5076b68767dc65556ab32cd49b2e1a43db662e9f7235f0e8388652020acc",
                   [(0, 0.0), (361, 301.1342), (1436, 1193.8633), (1776, 1477.48), (1777, 1477.3142), (2317, 1927.7642)]),
    "SCENE21A":   (P2 + "E/ENDGW.PSS",   P1 + "SCENE21A.PMF", "story",
                   "a65f74b23077fb07558c736b227c37e5f0f1ae62fe8b15755fc3a251b72ab35e",
                   "0554e238a2b3b125aa48ec08043b3143755cb8de5ffb1705f1ad50887f1d24b1",
                   [(0, 0.0), (799, 666.4992), (800, 668.3333), (1482, 1237.235), (1483, 1237.0692), (2148, 1791.79),
                    (2149, 1788.6242), (3595, 2994.8292)]),
    "SCENE21B":   (P2 + "E/ENDBW.PSS",   P1 + "SCENE21B.PMF", "story",
                   "bc2e71d58ca7f9f00a64f43a6f026f2bd4e9f95e4d1bf2119f29728536a4bbd0",
                   "91f5221be2a1067781a58f72732ccac1da977e4383619fe76f0f513d9294e6e8",
                   [(0, 0.0), (598, 498.8317), (599, 498.6658), (1820, 1517.1833), (1821, 1517.0175), (2434, 2028.3617)]),
    "UFO_END":    (P2 + "E/ENDUW.PSS",   P1 + "UFO_END.PMF", "story",
                   "d157d19b8d408de26b69e5e1c9aeea89e9de07c5c0e7d726936bc9de115fcb85",
                   "85400e6618efc9809c5a261a4e43253b3fdace2390aee21adc1471b496892f40",
                   [(0, 1.0), (1649, 1376.5408)]),
    "BGMOVIE":    (P2 + "M/MENUW.PSS",   P1 + "BGMOVIE.PMF", "menu",
                   "c3cb80d6504be141121c0d7cae792f6c35d42e5ec3890cfc30b9248e51137730",
                   "b311a863df2bb262736d0e2acc97ccfd0a58dcc26f143566f91f558018835668",
                   [(0, 0.0), (1255, 1046.8792)]),
}
# The PS2 USA disc (SLUS-21731): the same paths, 29.97 pictures a second as on the PSP, most movies picture for picture.
# name: (PS2 sha256, anchors). SCENE19, 20 and 21A have shots of another length, SCENE21B two pictures fewer.
SAME = [(0, 0.0)]
USA = {
    "SCENE01":    ("fd85d0986b0f110947ab7e80e0d8c678460893096ed4c014dc71dc8f37d8d6c8", SAME),
    "SCENE01FRE": ("ae357d467934f1670e6ebafe5bdae283d4933ab4e651407e25caf8673ecdfd04", SAME),
    "SCENE01GER": ("9a06072d39641a2d576f1be8cd175a70b874d94453846693ec0284e772f30bbf", SAME),
    "SCENE01ITA": ("48b41f7b0992bca7bd2f9b4e8e3d3355d8ef389c2f5a89b15780f2c9ab431126", SAME),
    "SCENE01SPA": ("8451f8721cfede75746e586c69ef355af809d9341f7c06bf02987834002d263b", SAME),
    "SCENE18":    ("527895f1c856387aed2b12a873c5022ca956b4f1a218541fa6e0d3e0e8210ef2", SAME),
    "SCENE19":    ("c07e16fa0cfd188eeb48e2be743df945420402a440f53f20f8e84eca8d438b9f", [(0, 0.0), (2180, 2180.0), (2230, 2227.0)]),
    "SCENE20":    ("0acf3b044e8fee0180b40eb21671844713cf4053ac6eece0ef93cf7e0f0a9ebf", [(0, 1.0), (850, 851.0), (1400, 1395.0)]),
    "SCENE21A":   ("eacad532c9df96f4b226fa730d7f0289aafd6898a9cb423a109e22bc9b7537c7", [(0, 0.0), (2240, 2240.0), (2352, 2344.0)]),
    "SCENE21B":   ("f5a8352bdc4704b5de79b7efee659bd807bef076112c174ff42484aa4f048a64", [(0, 0.0), (999, 999.0), (1000, 999.0), (1999, 1998.0), (2000, 1998.0)]),
    "UFO_END":    ("3af4a58d49ed6a61def64bcebec03fbd80f4449cfcd11dac66d51559209cfb4d", SAME),
    "BGMOVIE":    ("4c816643a577dc4e06f232e30eca474ae6697f23671a3070869e29365f7b4ba2", SAME),
}
# what SYSTEM.CNF names: (the disc, its pictures a second / the PSP's)
DISCS = {b"SLES_551.47": ("Europe", R), b"SLUS_217.31": ("USA", 1.0)}


def ps2_disc(iso):
    """(the disc's name, pictures per PSP picture, {movie: spec as in MOVIES})"""
    e = iso.find("SYSTEM.CNF")
    iso.f.seek(e[1] * 2048); cnf = iso.f.read(e[2])
    for mark, (disc, rate) in DISCS.items():
        if mark in cnf:
            if disc == "Europe": return disc, rate, MOVIES
            return disc, rate, {n: s[:3] + (USA[n][0], s[4], USA[n][1]) for n, s in MOVIES.items()}
    raise SystemExit(f"{iso.path}: not Silent Hill Origins for PS2, Europe (SLES-55147) or USA (SLUS-21731)")


NOT_MADE = """PSP movies without an HD file (kept as on the PSP):
  CREDITSGOOD/BAD/UFO, BACK - the PS2 CRD*/BACK* pictures are laid out differently (picture band in the middle,
      PSP: picture on top, black below); not the same picture.
  GOMOVIE*                 - PS2 GOMOV* is a different 'game over' animation.
  SHO_GD/SHO_BAD/SHO_UFO   - PS2 STAT* is a different, shorter edit (12/12/10 s vs 24 s, other transitions).
  SCENE01JAP, BGMOVIEJAP   - no Japanese movies on the PS2 discs.
  KONAMI, CLIMAX, LEGAL, WARN*, RECC*, ENDMOVIE, ICON1 - logos / notices (PS2 LOGO* combines them differently).
  BGMOVIE                  - made only with --with-menu (menu loop; logo smaller on PS2)."""


# ---------------------------------------------------------------- ISO 9660
class Iso:
    def __init__(self, path):
        self.path = path
        self.f = open(path, "rb")
        self.f.seek(16 * 2048)
        pvd = self.f.read(2048)
        if pvd[1:6] != b"CD001":
            raise SystemExit(f"{path}: not an ISO 9660 image")
        self.root = self._rec(pvd[156:156 + 34])

    def _rec(self, r):
        lba, size = struct.unpack_from("<I", r, 2)[0], struct.unpack_from("<I", r, 10)[0]
        name = r[33:33 + r[32]].decode("ascii", "replace").split(";")[0]
        return name, lba, size, bool(r[25] & 2)

    def _list(self, lba, size):
        self.f.seek(lba * 2048)
        data = self.f.read(size)
        out, o = [], 0
        while o < len(data):
            n = data[o]
            if n == 0:
                o = (o // 2048 + 1) * 2048
                continue
            e = self._rec(data[o:o + n])
            if e[0] not in ("\x00", "\x01"):
                out.append(e)
            o += n
        return out

    def find(self, path):
        cur = self.root
        for part in path.strip("/").split("/"):
            for e in self._list(cur[1], cur[2]):
                if e[0].upper() == part.upper():
                    cur = e
                    break
            else:
                return None
        return cur

    def extract(self, path, dst):
        e = self.find(path)
        if not e or e[3]:
            raise SystemExit(f"{self.path}: {path} not found")
        h = hashlib.sha256()
        self.f.seek(e[1] * 2048)
        left = e[2]
        with open(dst, "wb") as o:
            while left:
                b = self.f.read(min(left, 1 << 20))
                if not b:
                    raise SystemExit(f"{self.path}: {path} cut short")
                h.update(b); o.write(b); left -= len(b)
        return h.hexdigest(), e[2]


# ---------------------------------------------------------------- helpers
def find_tool(name, given):
    cands = []
    if given:
        cands += [os.path.join(given, name + ".exe"), os.path.join(given, "bin", name + ".exe"), os.path.join(given, name)]
    p = shutil.which(name)
    if p:
        cands.append(p)
    for c in cands:
        if c and os.path.isfile(c):
            return c
    raise SystemExit(f"{name} not found (give --ffmpeg DIR)")


def popen(cmd, **kw):
    if os.name == "nt":
        kw["creationflags"] = kw.get("creationflags", 0) | BELOW_NORMAL
    return subprocess.Popen(cmd, **kw)


def run(cmd):
    p = popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    out, err = p.communicate()
    if p.returncode:
        raise SystemExit(f"failed: {' '.join(cmd)}\n{err.decode(errors='replace')[-2000:]}")
    return out.decode(errors="replace")


def video_packets(ffprobe, path):
    out = run([ffprobe, "-v", "error", "-select_streams", "v:0", "-count_packets",
               "-show_entries", "stream=nb_read_packets,width,height,codec_name", "-of", "json", path])
    return json.loads(out)["streams"][0]


def build_map(anchors, n, n_src, rate):
    """PSP picture i -> PS2 picture: linear between anchors, slope rate after the last, never going back"""
    m, k, last = [], 0, -1
    for i in range(n):
        while k + 1 < len(anchors) and anchors[k + 1][0] <= i:
            k += 1
        i0, j0 = anchors[k]
        if k + 1 < len(anchors) and i >= i0:
            i1, j1 = anchors[k + 1]
            j = j0 + (j1 - j0) * (i - i0) / (i1 - i0)
        else:
            j = j0 + (i - i0) * rate
        j = min(max(int(j + 0.5), 0), n_src - 1)
        j = max(j, last)
        m.append(j); last = j
    return m


def scan_annexb(path):
    """AUD count, max AU size, NAL types seen (Annex B)"""
    data = open(path, "rb").read()
    auds, starts, types, i = 0, [], set(), 0
    while True:
        i = data.find(b"\x00\x00\x01", i)
        if i < 0 or i + 3 >= len(data):
            break
        t = data[i + 3] & 31
        types.add(t)
        if t == 9:
            auds += 1
            starts.append(i - 1 if i > 0 and data[i - 1] == 0 else i)
        i += 3
    starts.append(len(data))
    sizes = [starts[k + 1] - starts[k] for k in range(len(starts) - 1)]
    return auds, max(sizes) if sizes else 0, sorted(types), data[:starts[0]] == b""


def luma_track(ffmpeg, path, threads):
    """mean luma of the picture area (bars cut) per picture, 16 x 9 grey"""
    p = popen([ffmpeg, "-v", "error", "-threads", str(threads), "-i", path, "-map", "0:v:0", "-fps_mode", "passthrough",
               "-vf", "scale=16:9:flags=area", "-f", "rawvideo", "-pix_fmt", "gray", "-"], stdout=subprocess.PIPE)
    raw = p.stdout.read(); p.wait()
    return [sum(raw[k + 16:k + 128]) / 112.0 for k in range(0, len(raw) - 143, 144)]


def flash_sync(a, b, maxs=6):
    """correlation of picture-to-picture brightness changes of a and b at shifts -maxs..maxs (b shifted)"""
    da = [a[i + 1] - a[i] for i in range(len(a) - 1)]
    db = [b[i + 1] - b[i] for i in range(len(b) - 1)]
    res = {}
    for s in range(-maxs, maxs + 1):
        x, y = [], []
        for i in range(len(da)):
            j = i + s
            if 0 <= j < len(db):
                x.append(da[i]); y.append(db[j])
        n = len(x)
        mx, my = sum(x) / n, sum(y) / n
        sxy = sum((p - mx) * (q - my) for p, q in zip(x, y))
        sxx = sum((p - mx) ** 2 for p in x); syy = sum((q - my) ** 2 for q in y)
        res[s] = sxy / ((sxx * syy) ** 0.5 + 1e-9)
    return res


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


# ---------------------------------------------------------------- one movie
def make_movie(name, spec, rate, a, isos, ff, fp, work, dst_dir, log):
    ps2_path, psp_path, group, sha_ps2, sha_psp, anchors = spec
    t0 = time.time()
    src2 = os.path.join(work, name + "_ps2.pss")
    src1 = os.path.join(work, name + "_psp.pmf")
    h2, size2 = isos[0].extract(ps2_path, src2)
    h1, size1 = isos[1].extract(psp_path, src1)
    for what, h, want in (("PS2 " + ps2_path, h2, sha_ps2), ("PSP " + psp_path, h1, sha_psp)):
        if h != want:
            msg = f"{name}: {what} sha256 {h} differs from the measured disc ({want}): the timing table does not fit"
            if not a.force:
                raise SystemExit(msg + " (use --force to make it anyway)")
            log.append("WARNING " + msg)
    i1 = video_packets(fp, src1); i2 = video_packets(fp, src2)
    n_psp, n_ps2 = int(i1["nb_read_packets"]), int(i2["nb_read_packets"])
    fmap = build_map(anchors, n_psp, n_ps2, rate)
    out = os.path.join(dst_dir, name + ".h264")
    tmp = out + ".part"
    dec = [ff, "-v", "error", "-threads", "2", "-i", src2, "-map", "0:v:0", "-fps_mode", "passthrough",
           "-vf", f"scale={W}:{H}:flags=bicubic,setsar=1,format=yuv420p", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-"]
    enc = [ff, "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{W}x{H}", "-r", "30000/1001",
           "-i", "-", "-c:v", "libx264", "-threads", str(max(1, a.threads - 2)), "-preset", "slow",
           "-profile:v", "main", "-level", "3.1", "-crf", str(a.crf), "-x264-params", X264,
           "-pix_fmt", "yuv420p", "-f", "h264", tmp]
    print(f"[{name}] PS2 {n_ps2} pictures -> {n_psp} pictures (PSP), encoding ...", flush=True)
    pd = popen(dec, stdout=subprocess.PIPE)
    pe = popen(enc, stdin=subprocess.PIPE)
    cur, frame, written = -1, None, 0
    try:
        for j in fmap:
            while cur < j:
                b = pd.stdout.read(FRAME)
                if len(b) < FRAME:          # source ended early: keep the last picture
                    break
                frame, cur = b, cur + 1
            pe.stdin.write(frame); written += 1
    finally:
        pe.stdin.close()
        while pd.stdout.read(FRAME):        # the PS2 pictures after the last one used: read and dropped
            pass
        pd.stdout.close(); pd.wait(); pe.wait()
    if pe.returncode:
        raise SystemExit(f"{name}: encoder failed")
    decoded_used = cur + 1
    os.replace(tmp, out)
    # checks
    info = video_packets(fp, out)
    auds, max_au, nal_types, starts_aud = scan_annexb(out)
    prof = json.loads(run([fp, "-v", "error", "-select_streams", "v:0", "-show_entries",
                           "stream=profile,level,has_b_frames,width,height,pix_fmt", "-of", "json", out]))["streams"][0]
    ok = (int(info["nb_read_packets"]) == n_psp and auds == n_psp and max_au < AU_SLOT and starts_aud
          and prof.get("profile") == "Main" and int(prof.get("has_b_frames", 1)) == 0
          and int(prof["width"]) == W and int(prof["height"]) == H)
    sync = flash_sync(luma_track(ff, src1, 2), luma_track(ff, out, 2))
    best = max(sync, key=lambda s: sync[s])
    res = dict(name=name, group=group, ps2=ps2_path, psp=psp_path, ps2_sha256=h2, psp_sha256=h1,
               ps2_pictures=n_ps2, psp_pictures=n_psp, written=written, ps2_used_upto=decoded_used,
               out_pictures=int(info["nb_read_packets"]), auds=auds, max_au=max_au, nal_types=nal_types,
               profile=f"{prof.get('profile')} L{prof.get('level')} has_b={prof.get('has_b_frames')}",
               size=os.path.getsize(out), sha256=sha256(out), anchors=anchors, ok=ok,
               sync_best_shift=best, sync_at0=round(sync[0], 3), sync_best=round(sync[best], 3),
               map_samples=[(i, fmap[i]) for i in sorted({0, n_psp // 4, n_psp // 2, 3 * n_psp // 4, n_psp - 1})],
               decode_cmd=" ".join(dec), encode_cmd=" ".join(enc), seconds=round(time.time() - t0, 1))
    if not a.keep_work:
        for f in (src1, src2):
            os.remove(f)
    print(f"[{name}] {'OK' if ok else 'CHECK FAILED'} {res['out_pictures']} pictures, {res['size'] / 1e6:.1f} MB, "
          f"max AU {max_au} B, flash sync best shift {best} (r={res['sync_best']}, at 0: {res['sync_at0']}), "
          f"{res['seconds']} s", flush=True)
    return res


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ps2-iso", required=True)
    ap.add_argument("--psp-iso", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--only", nargs="*", help="movie names (PSP names, e.g. SCENE01)")
    ap.add_argument("--with-menu", action="store_true", help="also the menu loop BGMOVIE")
    ap.add_argument("--all-languages", action="store_true",
                    help="also SCENE01FRE/GER/ITA/SPA (only their title cards differ; the Vita plays SCENE01 for them)")
    ap.add_argument("--crf", type=float, default=18.0)
    ap.add_argument("--threads", type=int, default=8, help="ffmpeg threads in all (decoder 2 + encoder the rest)")
    ap.add_argument("--ffmpeg", help="folder with ffmpeg.exe / ffprobe.exe")
    ap.add_argument("--plan", action="store_true", help="print the plan only")
    ap.add_argument("--keep-work", action="store_true")
    ap.add_argument("--force", action="store_true", help="make movies even if a source differs from the measured disc")
    a = ap.parse_args()

    names = [n for n, s in MOVIES.items() if s[2] == "story" or (a.with_menu and s[2] == "menu")]
    if not a.all_languages:   # only English: a language version differs only in a few title cards (saves ~261 MB)
        names = [n for n in names if not (n.startswith("SCENE01") and n[7:] in ("FRE", "GER", "ITA", "SPA"))]
    if a.only:
        bad = [n for n in a.only if n not in MOVIES]
        if bad:
            raise SystemExit(f"unknown: {bad}; known: {list(MOVIES)}")
        names = a.only
    ff, fp = find_tool("ffmpeg", a.ffmpeg), find_tool("ffprobe", a.ffmpeg)
    dst_dir = os.path.join(a.out, "ux0", "data", "sho_native", "movies_hd")
    work = os.path.join(a.out, "_work")

    isos = (Iso(a.ps2_iso), Iso(a.psp_iso))
    disc, rate, movies = ps2_disc(isos[0])
    print("PLAN")
    print(f"  PS2 disc : {a.ps2_iso} ({disc})\n  PSP disc : {a.psp_iso}\n  ffmpeg   : {ff}\n  output   : {dst_dir}")
    print(f"  encoder  : libx264 Main L3.1 crf {a.crf} preset slow {X264}, 960x544, 30000/1001, "
          f"BelowNormal, {a.threads} threads, one movie at a time")
    for n in names:
        s = movies[n]
        print(f"  {n:11s} <- PS2 {s[0]:22s} (PSP {s[1].split('/')[-1]}, {len(s[5])} timing anchors)")
    print(NOT_MADE)
    if a.plan:
        return
    os.makedirs(dst_dir, exist_ok=True); os.makedirs(work, exist_ok=True)
    results, log = [], []
    for n in names:
        results.append(make_movie(n, movies[n], rate, a, isos, ff, fp, work, dst_dir, log))
    if not a.keep_work:
        shutil.rmtree(work, ignore_errors=True)
    total = sum(r["size"] for r in results)
    ver = run([ff, "-version"]).splitlines()[0]
    with open(os.path.join(a.out, "MANIFEST.txt"), "w", encoding="utf-8") as m:
        m.write("SH Origins Vita port - PS2 movies in HD (movies_hd)\n")
        m.write(f"made {time.strftime('%Y-%m-%d %H:%M:%S')} by make_ps2_movies.py\n{ver}\n")
        m.write(f"PS2 disc: {os.path.basename(a.ps2_iso)} ({disc})\nPSP disc: {os.path.basename(a.psp_iso)}\n")
        m.write(f"crf {a.crf}; total {total} bytes ({total / 1e6:.1f} MB) in {len(results)} files\n")
        m.write("copy ux0/data/sho_native/movies_hd/*.h264 to the Vita's ux0:data/sho_native/movies_hd/\n\n")
        for l in log:
            m.write(l + "\n")
        for r in results:
            m.write(f"== {r['name']}.h264  [{'OK' if r['ok'] else 'CHECK FAILED'}]\n")
            m.write(f"  source PS2 {r['ps2']} sha256 {r['ps2_sha256']} ({r['ps2_pictures']} pictures)\n")
            m.write(f"  timing PSP {r['psp']} sha256 {r['psp_sha256']} ({r['psp_pictures']} video AUs, 30000/1001)\n")
            m.write(f"  output {r['out_pictures']} pictures, {r['auds']} AUDs, max AU {r['max_au']} B (< {AU_SLOT}), "
                    f"{r['profile']}, NAL types {r['nal_types']}\n")
            m.write(f"  size {r['size']} B, sha256 {r['sha256']}\n")
            m.write(f"  map anchors (PSP picture, PS2 picture): {r['anchors']}\n")
            m.write(f"  map samples (PSP picture -> PS2 picture): {r['map_samples']}; PS2 pictures read {r['ps2_used_upto']}\n")
            m.write(f"  sync check (brightness changes PSP vs HD): best shift {r['sync_best_shift']} pictures "
                    f"r={r['sync_best']}, r at 0 = {r['sync_at0']}\n")
            m.write(f"  decode: {r['decode_cmd']}\n  encode: {r['encode_cmd']}\n  python repeats/drops pictures "
                    f"per the map between the two (raw yuv420p pipe)\n\n")
        m.write(NOT_MADE + "\n")
    print(f"done: {len(results)} files, {total / 1e6:.1f} MB; MANIFEST.txt in {a.out}")
    if not all(r["ok"] for r in results):
        sys.exit(1)


if __name__ == "__main__":
    main()
