"""Exact replay payload shared by build, validation and transactional updater."""
from pathlib import Path


def replay_payload(root: Path) -> dict[str, bytes]:
    import os
    if os.environ.get('SHO_BUILDER') == '1':   # the player's builder: the same verified bytes, kept with our sources
        return {n: (root / 'builder/release_shaders' / n).read_bytes() for n in ('replay_v.cg', 'replay_f.cg')}
    result = {}
    for name in ('replay_v.cg', 'replay_f.cg'):
        source = (root / 'bringup/vita-gxm/releases/00.24/sources/vita_gxm' / name).read_bytes()
        assert source == (root / 'bringup/vita-game/release-00.01' / name).read_bytes(), 'Verified shader source drift'
        if name == 'replay_f.cg':
            anchor = b' c.rgb=saturate(c.rgb)*u[18].rgb;\r\n#endif\r\n'
            assert source.count(anchor) == 1, 'replay_f.cg FIXB anchor'
            source = source.replace(anchor, anchor + b' if(u[16].w>0.5)c.a=u[16].z;   /* Claude 130: FIXB */\r\n')
        result[name] = source
    return result
