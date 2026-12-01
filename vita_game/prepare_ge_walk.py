"""Burst the original side-effect-free GE handlers over the current read span.

Handler bodies are extracted unchanged from the existing switch. Event, draw,
callback, target and logging handlers remain on that switch. No decoded-list
cache and no lifetime beyond the existing list-pointer borrow is introduced.
"""
import re

def handlers(source):
    start=source.index('static void run_list_body(ge_queue *q) {')
    begin=source.index('        switch (cmd) {',start)
    end=source.index('        if (g_prof_on > 0) { g_prof_op[cmd]',begin)
    switch=source[begin:end]
    matches=list(re.finditer(r'^        (?:case\s|default:)',switch,re.M))
    result=[];pending=[]
    for i,m in enumerate(matches):
        text=switch[m.start():matches[i+1].start() if i+1<len(matches) else len(switch)]
        if text.lstrip().startswith('default:'):break
        names=[];at=0
        while (label:=re.match(r'\s*case\s+([^:]+):',text[at:])):
            names.append(label[1].strip());at+=label.end()
        body=text[at:];clean=re.sub(r'/\*.*?\*/|//[^\n]*','',body,flags=re.S).strip()
        pending+=names
        if not clean:continue
        names,pending=pending,[]
        calls=set(re.findall(r'\b(\w+)\s*\(',clean))-{'if','for','while','switch','int','float','int8_t','uint32_t'}
        queue_refs=set(re.findall(r'q->(\w+)',clean))
        globals_used=set(re.findall(r'\bg_\w+\b',clean))
        pure=(calls<={'ge_float','ge_colour3'} and queue_refs<={'base','origin'}
              and globals_used<={'g_ge','g_tl','g_bone16_ok'}
              and not re.search(r'\b(?:return|goto|g_imm)\b',clean)
              and clean.count('break;')==1 and clean.endswith('break;'))
        result.append(dict(names=names,body=body[:body.rfind('break;')+6],pure=pure))
    assert result and not pending
    return result

def opcode_values(source):
    values={name:int(value,0) for name,value in re.findall(r'^#define\s+(GE_\w+)\s+(0x[0-9A-Fa-f]+|[0-9]+)\b',source,re.M)}
    def number(expression):
        expanded=re.sub(r'\bGE_\w+\b',lambda m:str(values[m[0]]),expression)
        assert re.fullmatch(r'[0-9 +*()-]+',expanded),expression
        n=eval(expanded,{'__builtins__':{}},{})
        assert 0<=n<256
        return n
    return number

def describe(source):
    number=opcode_values(source);rows={}
    for group in handlers(source):
        for name in group['names']:
            if 'MATRIX' in name:kind='matrix_upload'
            elif name in ('GE_PRIM','GE_BEZIER','GE_SPLINE','GE_IMM_AP'):kind='draw'
            elif name in ('GE_JUMP','GE_CALL','GE_RET','GE_BJUMP'):kind='control'
            elif name=='GE_BBOX':kind='bbox'
            elif name in ('GE_SIGNAL','GE_FINISH','GE_END'):kind='event'
            elif group['pure']:kind='register'
            else:kind='state_side_effect'
            value=number(name);assert value not in rows
            rows[value]=dict(name=name,kind=kind,fast=group['pure'])
    return rows

def prepare(source,word_hook='',span_hook=''):
    groups=[g for g in handlers(source) if g['pure']]
    assert len(groups)>80
    cases='\n'.join(''.join(' case '+n+':\n' for n in g['names'])+g['body'].rsplit('break;',1)[0]+' return;\n' for g in groups)
    flags=''.join(' ['+n+']=1,\n' for g in groups for n in g['names'])
    helper='''static const unsigned char sho_ge_register_words[256]={
'''+flags+'''};
static inline __attribute__((always_inline)) void sho_ge_apply_register(ge_queue *q,unsigned cmd,uint32_t arg){
 switch(cmd){
'''+cases+''' default: return;
 }
}
'''
    start=source.index('static void run_list_body(ge_queue *q) {')
    source=source[:start]+helper+source[start:]
    anchor='        uint32_t arg  = word & 0x00FFFFFF;'
    assert source.count(anchor)==1
    fast='''
        /* No admitted handler can enqueue an event, call the guest, redirect
         * the list or change its stall. The checked event capacity is stable
         * over this burst. Stop before ANY other opcode, borrow boundary,
         * exact stall address or budget exhaustion; its full path is intact. */
        if(g_prof_on<=0&&sho_ge_register_words[cmd]){
'''+('            unsigned burst=0;\n' if span_hook else '')+'''
            for(;;){
                q->list+=4;g_ge.commands++;g_ge_t+=GE_COMMAND_UNITS;
                sho_ge_apply_register(q,cmd,arg);
'''+('                burst++;\n' if span_hook else '')+'''
                if(!budget||!lp||q->list!=lp_addr||lp_addr+4>lp_end||
                   (q->stall&&q->list==q->stall))break;
                uint32_t next;memcpy(&next,lp,4);
                unsigned next_cmd=next>>24;
                if(!sho_ge_register_words[next_cmd])break;
                word=next;cmd=next_cmd;arg=word&0x00ffffffu;
'''+('                '+word_hook+'\n' if word_hook else '')+'''
                lp+=4;lp_addr+=4;budget--;
            }
'''+('            '+span_hook+';\n' if span_hook else '')+'''
            continue;
        }
'''
    return source.replace(anchor,anchor+'\n'+('        '+word_hook+'\n' if word_hook else '')+fast)


def prepare_matrix_uploads(source,word_hook='',enabled_expression='1'):
    """Decode one homogeneous matrix upload with one dispatch per run.

    Preserve the existing per-word handler, including logging, counters and
    cursor saturation. No cache, skipped state, new borrow or callback change.
    Applied after prepare(), so it wins over the generic register burst.
    """
    names={'GE_WORLDMATRIXDATA','GE_VIEWMATRIXDATA','GE_PROJMATRIXDATA',
           'GE_BONEMATRIXDATA','GE_TGENMATRIXDATA'}
    groups=[g for g in handlers(source) if set(g['names'])&names]
    assert len(groups)==5 and all(len(g['names'])==1 for g in groups)
    branches=[]
    for group in groups:
        name=group['names'][0]
        assert name in names
        body=group['body'].rsplit('break;',1)[0]
        assert not re.search(r'\b(?:return|goto|psp_dispatch|psp_call_guest)\b',body)
        branches.append('''        if(g_prof_on<=0&&cmd=='''+name+'''&&('''+enabled_expression+''')){
'''+('            '+word_hook+'\n' if word_hook else '')+'''
            for(;;){
                q->list+=4;g_ge.commands++;g_ge_t+=GE_COMMAND_UNITS;
'''+body+'''
                if(!budget||!lp||q->list!=lp_addr||lp_addr+4>lp_end||
                   (q->stall&&q->list==q->stall))break;
                uint32_t next;memcpy(&next,lp,4);
                if((next>>24)!='''+name+''')break;
                arg=next&0x00ffffffu;
'''+('                '+word_hook+'\n' if word_hook else '')+'''
                lp+=4;lp_addr+=4;budget--;
            }
            continue;
        }
''')
    anchor='        uint32_t arg  = word & 0x00FFFFFF;'
    assert source.count(anchor)==1
    return source.replace(anchor,anchor+'\n'+''.join(branches))
