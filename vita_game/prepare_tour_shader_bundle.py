"""Use the validated union of old programs and collected native GXP cache."""
import hashlib,json
def renderer(root,out,code):
    source=root/'vita_game/shader_bundle_tour.inc'
    receipt=json.loads(source.with_suffix('.json').read_text())
    assert receipt['original_programs_preserved']
    assert hashlib.sha256(source.read_bytes()).hexdigest()==receipt['output_sha256']
    gen=out/'generated';(gen/'tour-shader-bundle.inc').write_bytes(source.read_bytes())
    p=gen/'fog-scope-ngx.inc';text=p.read_text()
    old='#include "shader_bundle.inc"';assert text.count(old)==1
    p.write_text(text.replace(old,'#include "tour-shader-bundle.inc"'),encoding='utf8')
    return code
