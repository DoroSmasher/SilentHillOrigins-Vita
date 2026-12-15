"""Builder option: models from the PS2 version -> one pack, ps2pack.bin (replaces travis.bin).

    python builder/make_ps2_pack.py --psp-iso <PSP USA ULUS10285 .iso> --ps2-iso <PS2 Europe SLES-55147 or USA SLUS-21731 .iso>
                                    --work <folder> --out <ps2pack.bin> [--groups travis,monsters,cutscene]
                                    [--only <package>[,..]] [--no-cutscenes]
--groups (default all three): travis = PS2 Travis and weapons (his costumes, Travis with Alessa, the weapons),
monsters = the enemies, cutscene = the cutscene characters (Lisa, Dahlia, Alessa, Kaufman, Dr Grady, young Travis:
ps2_pack/igc.py; ps2_pack/batch.py GROUPS). A model not in the pack stays the game's PSP model.

The Vita reads ux0:data/sho_native/ps2/ps2pack.bin (vrw_own.c); a model it does not find there: the game's PSP model.
Supported PS2 images: Europe SLES-55147 and USA SLUS-21731. Standard library only (no numpy, no Pillow): the archives
are read in place from both images, nothing of the game is written except the pack and the report under --work.
Models: ps2_pack/batch.py. Per model: ps2_pack/model.py (mesh, skin, bone ids to the PSP skeleton), ps2tex.py
(textures, paletted), anim.py (the extra bones' animations), pack.py (the format)."""
from pathlib import Path
import argparse, json, pickle, sys, time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / 'ps2_pack'))
import isoread, rwmisc, model, anim, pack, batch, igc   # noqa: E402

TRAVIS_FINGER_IDS = set(range(36, 46))
TRAVIS_PART_ROOT = 12


def fail(msg):
    print('ERROR: ' + msg, flush=True)
    raise SystemExit(1)


def cutscenes(psp_sh, ps2_iso, cache):
    """the cutscene finger tracks of Travis's skeleton (one set for every costume), cached in --work"""
    if cache.is_file(): return pickle.load(open(cache, 'rb'))
    t0 = time.time()
    durs = anim.psp_cutscene_durations((n, psp_sh.get(n)) for n in psp_sh.names)
    igc = isoread.Archive(ps2_iso, 'IGC.ARC')
    streams = {n: igc.get(n) for n in igc.names}
    r = {'durs': durs, 'streams': {n: anim.igc_records(d) for n, d in streams.items()}}
    pickle.dump(r, open(cache, 'wb'))
    print('cutscenes read in %.0f s' % (time.time() - t0), flush=True)
    return r


def igc_levels(psp_sh, ps2_sh, cache):
    """the cutscenes' casts (both versions) and the PS2 face animations with their owners (igc.scan_levels over every
    SH.ARC entry), cached in --work"""
    if cache.is_file(): return pickle.load(open(cache, 'rb'))
    t0 = time.time()
    r = {side: igc.scan_levels((n, A.get(n)) for n in A.names) for side, A in (('psp', psp_sh), ('ps2', ps2_sh))}
    pickle.dump(r, open(cache, 'wb'))
    print('cutscene casts and faces read in %.0f s' % (time.time() - t0), flush=True)
    return r


def igc_face(G, cs, keys, notes):
    """the PS2 face animation of the character (any of its package names) in the cutscene cs: the one the game's data
    gives it (igc.face_owners), None when there is none"""
    found = {}
    for k in keys: found.update(G['ps2']['faces'].get((cs, k), {}))
    if len(found) > 1: notes.append('%s: %d face animations, the first taken' % (cs, len(found)))
    return found[sorted(found)[0]] if found else None


def psp_texture_users(psp_sh, cache):
    """cam6: who draws a texture name in the PSP game: {(name, skin bones (0 rigid)): {package}} and per package its
    clumps' signatures {(frozenset names, bones)}; every SH.ARC entry's clumps (rwmisc.clump_texture_users), cached"""
    if cache.is_file(): return pickle.load(open(cache, 'rb'))
    t0 = time.time(); uses = {}; sig = {}
    for n in psp_sh.names:
        d = psp_sh.get(n)
        if b'\x10\x00\x00\x00' not in d: continue
        for names, us in rwmisc.clump_texture_users(d):
            for nm, b in us: uses.setdefault((nm, b), set()).add(n)
            bones = max((b for _, b in us), default=0)
            sig.setdefault(n, set()).add((frozenset(names), bones))
    r = {'uses': uses, 'sig': sig}
    pickle.dump(r, open(cache, 'wb'))
    print('PSP texture users read in %.0f s' % (time.time() - t0), flush=True)
    return r


def decisive_names(m, U):
    """cam6: the claims that tell this model apart when a mesh is drawn: no other PSP clump with the same skin size
    (rigid: no skin) draws the name, except a clump that is this model itself (its packages, or the same texture set
    and skin size placed in another package: IGC.Nurse, TravisMirror, a gun lying in a level). -> (decisive, {shared
    name: [other packages]})"""
    keys = set(m['keys']); claims = {c.lower() for c in m['claims']}; parts = {c.lower() for c in m['parts']}
    b = 0 if m['rigid'] else m['psp_bones']; dec = []; shared = {}
    for n in sorted(claims - parts):
        other = sorted(p for p in U['uses'].get((n, b), ()) if p not in keys and (frozenset(claims), b) not in U['sig'].get(p, ()))
        if other: shared[n] = other
        else: dec.append(n)
    return dec, shared


def cutscene_anims(C, finger_nodes):
    """igc_fingers.py on the cached records"""
    out = []; notes = []
    for sname, recs in sorted(C['streams'].items()):
        name = sname.split('.')[0]
        if name not in C['durs']: continue
        durs = C['durs'][name]
        if len(durs) != 1: notes.append('several durations ' + name); continue
        gd = next(iter(durs))
        tr = [x for x in recs if x[0] < 53]
        if not tr: continue
        dur = max(x[1] for x in tr)
        tracks = []
        for f in finger_nodes:
            ks = {}
            for node, t, q, p in tr:
                if node == f: ks[round(t, 5)] = (t, q, p)
            tracks.append([ks[k] for k in sorted(ks)])
        if any(not t for t in tracks): notes.append('missing finger keys ' + name); continue
        if abs(dur - gd) > 0.1: notes.append('different length ' + name); continue
        out.append({'name': name, 'game_dur': gd, 'dur': dur, 'tracks': tracks})
    return out, notes


def convert(entry, psp_sh, ps2_sh, C, rep, G=None):
    name = entry['package']; kind = entry['kind']
    d1 = psp_sh.get(name); d2 = ps2_sh.get(name)
    rigid = kind == 'rigid'
    c1 = rwmisc.main_clump(d1, skinned=not rigid); c2 = rwmisc.main_clump(d2, skinned=not rigid)
    if not c1 or not c2: raise model.Fail('no model clump')
    rep['psp_clump'] = hex(c1['at']); rep['ps2_clump'] = hex(c2['at'])
    M = model.convert_rigid(d2, c2, d1, c1, rep) if rigid else model.convert_skinned(d2, c2, d1, c1, rep)
    # the PSP meshes this model replaces: every texture of the PSP clump's materials
    claims = sorted({m['tex'] for g in c1['clump']['geoms'] for m in g['mats'] if m['tex']})
    rep['claims'] = claims
    # a skinned model's rigid PSP parts (geometries without a skin: a costume's torch): their names hide those meshes
    parts = sorted({m['tex'] for g in c1['clump']['geoms'] if not g.get('skin') for m in g['mats'] if m['tex']}) if not rigid else []
    rep['part_claims'] = parts
    env = rwmisc.env_map_textures(d2, c2['at'])   # cam5: their alpha is a reflection mask: opaque
    rep['env_map_textures'] = sorted(env)
    tex, missing = model.ps2_textures_for(d2, M['mat_textures'], env)
    if missing: raise model.Fail('PS2 textures not in the package: %s' % missing)
    rep['textures'] = [(n, t['w'], t['h'], t['depth'], t['psm'], bool(cut)) for n, (t, cut) in tex.items()]
    anims = []; part_root = 0
    if not rigid and M['extra']:
        anims = anim.package_anims(d2, d1, M, rep)
        roots = rep.get('part_roots', [])
        part_root = roots[0] if roots else 0
        if kind == 'travis' and {rwmisc.skeleton(d2, c2['at'])[e['node']][0] for e in M['extra']} == TRAVIS_FINGER_IDS and C:
            ca, notes = cutscene_anims(C, [e['node'] for e in M['extra']])
            base = len(anims)
            for k, c in enumerate(ca):
                anims.append({'psp_nfr': 86, 'psp_dur': c['game_dur'], 'dur': c['dur'], 'ps2': 1000 + base + k, 'layer': anim.LAYER_CUTSCENE, 'tracks': c['tracks']})
            rep['cutscenes'] = len(ca); rep['cutscene_notes'] = notes
    if kind == 'igc':   # the cutscene characters (ps2_pack/igc.py): the game's palette as it is, the PS2 binds
        inv2_ = [rwmisc.m43(m) for m in [x for x in rwmisc.inverse_binds(d2, c2['at'], True) if x][0]]
        igc.h2_binds(M, inv2_)
        ov = igc.arm_overrides(M, inv2_, rep)   # arms (2026-12-01): the arms from the PS2 cutscene
        M['extra'] = ov + M['extra']; M['n_override'] = len(ov)
        keys = [name] + entry.get('aliases', []); fnotes = []
        if C and G:
            anims += igc.character_anims(M, M['n1'], M['n2'], G['psp']['casts'], G['ps2']['casts'],
                                         lambda cs: C['streams'].get(cs + '.IGCStream', []),
                                         lambda cs, ks: igc_face(G, cs, ks, fnotes), keys, rep)
            rep['cutscene_notes'] = rep.get('cutscene_notes', []) + fnotes
        for a in anims: a.setdefault('weights', [])   # version 7: the face's weight tracks
    rep['bind_pose_move'] = model.bind_pose_check(M, d2, c2)
    if not rigid:   # the PS2 vertices against the PSP geometries' bounding spheres: at the PS2 bind pose, and put on the PSP's
        sph = model.psp_spheres(d1, c1)
        rep['outside_psp_spheres'] = (model.outside([v[0] for v in M['verts']], sph), model.outside(M.get('moved', []), sph))
        rep['psp_sphere_r'] = max((s[3] for s in sph), default=None)
    blob, st = pack.write_model(M, tex, anims, part_root, player=entry['kind'] == 'travis' or 'TravisWithAlessa' in name,
                                face_first=kind == 'igc')
    rep.update(st)
    psp_bones = 0 if rigid else M['nbones']
    return {'keys': [name] + entry.get('aliases', []), 'rigid': rigid, 'psp_bones': psp_bones, 'claims': claims, 'parts': parts,
            'player': entry['kind'] == 'travis' or 'TravisWithAlessa' in name,
            'blob': blob, 'gpu_bytes': st['gpu_bytes']}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--psp-iso', required=True); ap.add_argument('--ps2-iso', required=True)
    ap.add_argument('--work', required=True); ap.add_argument('--out', required=True)
    ap.add_argument('--only', default=''); ap.add_argument('--no-cutscenes', action='store_true')
    ap.add_argument('--groups', default=','.join(batch.GROUPS), help='which models: ' + ', '.join(
        '%s = %s' % kv for kv in batch.GROUPS.items()))
    a = ap.parse_args()
    groups = [g for g in a.groups.split(',') if g]
    if not groups or any(g not in batch.GROUPS for g in groups):
        fail('--groups: one or more of %s' % ', '.join(batch.GROUPS))
    W = Path(a.work).resolve(); W.mkdir(parents=True, exist_ok=True)
    if not isoread.ps2_disc_ok(a.ps2_iso):
        fail('the PS2 image must be Silent Hill Origins, Europe (SLES-55147) or USA (SLUS-21731).')
    psp_sh = isoread.Archive(a.psp_iso, '/PSP_GAME/USRDIR/SH.ARC'); ps2_sh = isoread.Archive(a.ps2_iso, 'SH.ARC')
    todo = [e for e in batch.BATCH1 if batch.group(e) in groups and (not a.only or e['package'] in a.only.split(','))]
    if not todo: fail('no model in the groups %s' % ','.join(groups))
    print('groups:', ', '.join(batch.GROUPS[g] for g in groups), flush=True)
    C = None; G = None
    if not a.no_cutscenes and any(e['kind'] in ('travis', 'igc') for e in todo):
        C = cutscenes(psp_sh, a.ps2_iso, W / 'cutscenes.pkl')
    if not a.no_cutscenes and any(e['kind'] == 'igc' for e in todo):
        G = igc_levels(psp_sh, ps2_sh, W / 'igc_levels.pkl')
    models = []; report = {}
    for e in todo:
        rep = {'kind': e['kind']}; report[e['package']] = rep; t0 = time.time()
        try:
            m = convert(e, psp_sh, ps2_sh, C, rep, G); models.append(m); rep['ok'] = True
        except (model.Fail, ValueError, KeyError, IndexError, AssertionError) as x:
            rep['ok'] = False; rep['why'] = '%s: %s' % (type(x).__name__, x)
        rep['seconds'] = round(time.time() - t0, 1)
        print('%-45s %s' % (e['package'], 'ok %d bytes' % len(m['blob']) if rep['ok'] else 'FAILED ' + rep['why']), flush=True)
    if not models: fail('no model converted')
    U = psp_texture_users(psp_sh, W / 'psp_texture_users.pkl')
    for m in models:
        m['decisive'], shared = decisive_names(m, U)
        r = report[m['keys'][0]]; r['decisive'] = m['decisive']; r['shared'] = shared
        if not m['decisive']: print('WARNING %s: no texture name of its own: drawn only through a shared name next to itself' % m['keys'][0], flush=True)
    data = pack.write_pack(models)
    Path(a.out).parent.mkdir(parents=True, exist_ok=True)
    Path(a.out).write_bytes(data)
    (W / 'ps2pack_report.json').write_text(json.dumps(report, indent=1, default=str), encoding='utf-8')
    print('ps2pack.bin', len(data), 'bytes,', len(models), 'models of', len(todo), flush=True)


if __name__ == '__main__':
    main()
