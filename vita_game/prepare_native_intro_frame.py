"""Route actual game zone-render entry08880834; other zones use original body.
The scene profile must arm a complete native_game_frame_owner at bootstrap.
"""


def prepare(source):
    entry='void psp_func_08880834(void) { psp_body_08880834(0x08880834u); }'
    if 'NATIVE_INTRO_FRAME_ENTRY' in source:raise ValueError('Intro frame entry already migrated')
    if 'static void psp_body_08880834(' not in source:
        return metadata(source)
    if source.count(entry)!=1:raise ValueError('Unknown zone-render entry shape')
    replacement='''void psp_func_08880834(void) {
    int native_rc=native_intro_game_render(r_a0,r_a1);
    if(native_rc<0){game_fatal("native IntroRoad frame",(uint32_t)native_rc);return;}
    if(native_rc>0)return;
    psp_body_08880834(0x08880834u);
}'''
    return '#define NATIVE_INTRO_FRAME_ENTRY 1\n#include "native_intro_game.h"\n#include "game.h"\n'+source.replace(entry,replacement)

def metadata(source):
    if 'NATIVE_INTRO_OBJECT_EVENTS' in source:raise ValueError('Intro metadata already applied')
    changed=False
    for address,call in [('0895B2EC','set'),('0895B3BC','atomic_destroy'),('0895C17C','geometry_destroy')]:
        start=source.find('static void psp_body_'+address+'(')
        if start<0:continue
        finish=source.index('void psp_func_'+address+'(',start);body=source[start:finish]
        if call=='set':
            anchor='    psp_write32(r_s0 + 24, r_s2);'
            if body.count(anchor)!=1:raise ValueError('Geometry store changed')
            body=body.replace(anchor,anchor+'\n    native_intro_atomic_set(r_s0,r_s2);')
        else:
            anchor='    PSP_ENTER(0x'+address+'u);'
            if body.count(anchor)!=1:raise ValueError('Destructor changed')
            body=body.replace(anchor,anchor+'\n    if(_entry==0x'+address+'u)native_intro_'+call+'(r_a0);')
        source=source[:start]+body+source[finish:];changed=True
    return '#define NATIVE_INTRO_OBJECT_EVENTS 1\n#include "native_intro_game.h"\n'+source if changed else source
