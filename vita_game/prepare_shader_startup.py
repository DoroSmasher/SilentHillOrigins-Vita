"""Prepare native shader variants before entering guest execution.

Private generated integration; preserve the compiler/cache policy and every
variant. The lazy call remains an idempotent fallback, not the normal boot.
"""
def replace(code,old,new):
    assert code.count(old)==1,old
    return code.replace(old,new)

def executor(code):
    code=replace(code,'#define NGX_WARM_FILE "ux0:data/sho_native/ngx_variants.txt"\nstatic int ngx_warming;',
                 '#define NGX_WARM_FILE "ux0:data/sho_native/ngx_variants.txt"')
    code=replace(code,'static SceGxmProgram *ngx_compile_ex(const char *name, const char *src, int fragment, int allow);',
                 'static int ngx_warming;static unsigned ngx_startup_compiles;\nstatic SceGxmProgram *ngx_compile_ex(const char *name, const char *src, int fragment, int allow);')
    code=replace(code,'    sho_compile_lock(1);\n    compiler_input', '''    if(ngx_warming){
        char status[96];snprintf(status,sizeof status,"PREPARING SHADERS %u",++ngx_startup_compiles);
        loading_status(status);
        fprintf(stderr,"SHADER STARTUP begin=%u name=%s\\n",ngx_startup_compiles,name);fflush(stderr);
    }
    sho_compile_lock(1);
    compiler_input''')
    code=replace(code,'    sho_shc_store(key, p);', '''    sho_shc_store(key, p);
    if(ngx_warming){fprintf(stderr,"SHADER STARTUP done=%u name=%s\\n",ngx_startup_compiles,name);fflush(stderr);}''')
    return code

def renderer(root,out,code):
    gen=out/'generated';p=gen/'fog-scope-ngx.inc'
    p.write_text(executor(p.read_text()),encoding='utf8')
    code=replace(code,'void game_renderer_init(void){',
                 'static void ngx_init(void);\nvoid game_renderer_init(void){')
    return replace(code,' copy148_selftest();boot212("copy148");d216_init();', ''' copy148_selftest();boot212("copy148");d216_init();
 /* No guest scheduler token exists yet. Missing variants may compile slowly;
  * keep the startup screen visible and publish progress before each compile. */
 end_scene();sceGxmFinish(ctx);loading_status("PREPARING NATIVE SHADERS");
 ngx_init();boot212("native_shader_preparation");fflush(stderr);''')
