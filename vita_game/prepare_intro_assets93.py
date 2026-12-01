"""Read-only conversion of IntroRoad PSP-native buffers into an immutable sidecar.

No DragonFF attribute normalization is used: retain the exact source bytes.
Only the independently checked 0x1ff / stride-36 float layout is eligible.
"""
from pathlib import Path
import hashlib, json, math, struct, sys
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'research'))
import inspect_origins_assets as a
from audit_rw_geometry import inspect

def beam250(fragment):
    """Claude 250: SHO_BEAM_ONLY program mode for the separate flashlight pass.
    The same code computes albedo, beam, shadows and fog factor; the program
    returns only the light term albedo*tint*beam*fog for ONE+ONE blending at
    depth EQUAL. lerp(fog,c+L,f) = lerp(fog,c,f)+L*f, so pass 1 (ZERO_BEAM)
    plus this pass reproduce the single-pass result except where c+L > 1."""
    def once(old,new):
        nonlocal fragment
        assert fragment.count(old)==1,old[:70]
        fragment=fragment.replace(old,new)
    once('#ifndef SHO_FIXED_ALPHA\n#define SHO_FIXED_ALPHA 0\n#endif\n',
         '#ifndef SHO_FIXED_ALPHA\n#define SHO_FIXED_ALPHA 0\n#endif\n#ifndef SHO_BEAM_ONLY\n#define SHO_BEAM_ONLY 0\n#endif\n')
    once(' float4 c=color;\n',' float4 c=color;\n float3 beamOut=float3(0,0,0); /* Claude 250: beam-only output */\n')
    once('  SHO_RGB albedo=SHO_RGB(c.rgb);\n  if(SHO_USE_BASE)c.rgb*=saturate(color.rgb);\n',
         '  SHO_RGB albedo=SHO_RGB(c.rgb);\n  if(SHO_USE_BASE)c.rgb*=saturate(color.rgb);\n'
         '#if SHO_BEAM_ONLY\n#if SHO_LIGHT_SCALED\n  beamOut=float3(albedo)*u[19].rgb*beam;\n#else\n'
         '  beamOut=float3(albedo)*float3(0.90,0.88,0.80)*beam*u[4].x;\n#endif\n#endif\n')
    once('   float fogFactor=saturate((u[5].y+ez/ew)*u[5].z);\n',
         '   float fogFactor=saturate((u[5].y+ez/ew)*u[5].z);\n#if SHO_BEAM_ONLY\n   beamOut*=fogFactor;\n#endif\n')
    once('  } else if(SHO_USE_LEGACY_FOG){\n',
         '  } else if(SHO_USE_LEGACY_FOG){\n#if SHO_BEAM_ONLY\n   beamOut*=saturate(uvfog.w);\n#endif\n')
    once(' return saturate(c);\n',
         '#if SHO_BEAM_ONLY\n return float4(saturate(beamOut),0);\n#else\n return saturate(c);\n#endif\n')
    return fragment

def prepare(out):
    # Separate homogeneous program: the exact mixed/model W=1 shader stays intact.
    shader=(ROOT/'vita_game/model_v.cg').read_text(encoding='utf8')
    # Claude 248: carry the VL_* light-configuration macros (they precede litMul).
    vl_at=shader.index('/* Claude 248: GE light configuration')
    vl248=shader[vl_at:shader.index('#endif\n',vl_at)+len('#endif\n')]
    shader=shader[shader.index('float3 litMul('):]
    start=shader.index(' if(aMeta.w < -0.5){');end=shader.index(' float4 m=float4(aPosition,1);',start)
    shader=shader[:start]+shader[end:]
    # Claude 167: 40 light rows (model_light.h); the replacement must happen.
    old_uniforms='uniform float4 modelU[12],uniform float4 geLight[40],'
    assert shader.count(old_uniforms)==1
    shader=shader.replace(old_uniforms,old_uniforms+'uniform float4 residentU[2],')
    old=' position=float4(xy.x/modelU[7].x*2-1,1-xy.y/modelU[7].y*2,z*2-1,1);'
    assert shader.count(old)==1
    shader=shader.replace(old,''' float px=c.x*modelU[5].x+c.w*modelU[5].z;
 float py=c.y*modelU[5].y+c.w*modelU[5].w;
 float dz=(c.z*modelU[6].x+c.w*modelU[6].y)/65535;
 if(residentU[1].x>0.5&&c.w>0)dz=clamp(dz,0,c.w);
 position=float4(px/modelU[7].x*2-c.w,c.w-py/modelU[7].y*2,dz*2-c.w,c.w);''')
    shader=shader.replace('float3 uvq=float3(aUV,1);',
        'float2 assetUV=aUV*residentU[0].xy+residentU[0].zw;float3 uvq=float3(assetUV,1);')
    shader=shader.replace('float4(aUV/max(modelU[11].zw','float4(assetUV/max(modelU[11].zw')
    shader=shader.replace('uvfog=float4(uvq*inv,fog);screen=float4(xy,z,1);',
        'uvfog=float4(uvq,fog);screen=float4(px,py,dz,c.w);')
    shader=shader.replace(' float inv=1/c.w;\n','').replace(' float2 xy=c.xy*inv*modelU[5].xy+modelU[5].zw;\n','')
    shader=shader.replace(' float z=clamp(floor(c.z*inv*modelU[6].x+modelU[6].y),0,65535)/65535;\n','')
    shader='/* Asset93: homogeneous GXM clipping, immutable native float36 streams.\n * Color/legacy fog use hardware perspective interpolation in this experiment. */\n'+vl248+shader
    (ROOT/'vita_game/resident_v93.cg').write_text(shader,encoding='utf8')
    fragment=(ROOT/'bringup/vita-gxm/releases/00.24/sources/vita_gxm/replay_f.cg').read_text(encoding='utf8')
    needle='float4 main(float4 screen : TEXCOORD1,uniform float4 u[19]) : COLOR0 {\n'
    assert fragment.count(needle)==1
    fragment=fragment.replace(needle,needle+' screen/=screen.w; /* Asset93 homogeneous screen varying. */\n')
    needle='''#if SHO_LIGHT_TABLE || SHO_LIGHT_SCALED
 uniform float4 u[20]) : COLOR0 {
#else
 uniform float4 u[19]) : COLOR0 {
#endif
'''
    assert fragment.count(needle)==1
    fragment=fragment.replace(needle,needle+''' /* Light transforms are applied to homogeneous screen in the vertex shader.
  * Normalize their result by the SAME interpolated screen W. Projective light
  * XYZ/W cancels this scale, but distance attenuation uses lightH.w itself;
  * leaving it homogeneous incorrectly ties brightness to camera clip W.
  * Eye Z/W already cancels the common scale and does not need another divide. */
 float invScreenW=1/screen.w;
 screen*=invScreenW;
''')
    needle='float4 h=lightH;'
    assert fragment.count(needle)==1
    fragment=fragment.replace(needle,'float4 h=lightH*invScreenW;')
    fragment=beam250(fragment)
    (ROOT/'vita_game/resident_f93.cg').write_text(fragment,encoding='utf8')
    with a.ISO.open('rb') as f:
        iso=next(x for x in a.iso_files(f) if x['path'].endswith('/SH.ARC'))
        f.seek(iso['offset']);archive=f.read(iso['size'])
    entry=next(x for x in a.arc_entries(archive) if x['name']=='IntroRoad')
    resource=a.payload(archive,entry)
    arrays=[];seen={};source=[]
    for si,s in enumerate(a.resource(resource)):
        if s['type']!='rwID_WORLD':continue
        for item in s['items']:
            world=resource[item['offset']:item['offset']+item['size']]
            for node in inspect(world):
                if node['id']!=0x510:continue
                assert a.u32(world,node['offset']+24)==10
                raw=world[node['offset']+28:node['offset']+12+node['size']]
                _,_,splits=struct.unpack_from('<I2H',raw)
                for split in range(splits):
                    pos=8+splits*32+16+split*64
                    fmt,mapn,num,vo,io=struct.unpack_from('<3I2i',raw,pos+16)
                    _,stride,mo,_=struct.unpack_from('<i3I',raw,pos+48)
                    assert fmt==0x1ff and stride==36 and mapn==0
                    assert 3<=num<=65535 and 0<=vo<=len(raw) and vo+stride*num<=len(raw)
                    data=raw[vo:vo+stride*num]
                    # UV(2 floats), RGBA(4 bytes), normal(3 floats), position(3 floats).
                    assert all(math.isfinite(x) for off in range(0,len(data),36)
                        for x in (*struct.unpack_from('<2f',data,off),*struct.unpack_from('<6f',data,off+12)))
                    digest=hashlib.sha256(data).hexdigest()
                    if digest not in seen:seen[digest]=len(arrays);arrays.append(data)
                    source.append(dict(segment=si,split=split,asset=seen[digest],vertices=num,sha256=digest))
    body=b''.join(arrays);offset=0;records=[]
    for data in arrays:
        records.append(struct.pack('<4I',offset,len(data)//36,36,0x1ff));offset+=len(data)
    blob=b'SHORES93'+struct.pack('<2I',len(arrays),len(body))+b''.join(records)+body
    out.mkdir(parents=True,exist_ok=True)
    path=out/'intro_world93.bin';path.write_bytes(blob)
    ram=ROOT/'bringup/gameplay-ram.bin'
    matches=[]
    if ram.exists():
        snapshot=ram.read_bytes()
        for i,data in enumerate(arrays):
            p=snapshot.find(data);matches.append(dict(asset=i,address=hex(0x08000000+p) if p>=0 else None))
    manifest=dict(version=93,container='IntroRoad',source_sha256=hashlib.sha256(resource).hexdigest(),
        sidecar_sha256=hashlib.sha256(blob).hexdigest(),sidecar_bytes=len(blob),gpu_bytes=len(body),
        source_arrays=len(source),unique_arrays=len(arrays),vertices=sum(len(x)//36 for x in arrays),
        layout='UV:f32x2 RGBA:u8x4 normal:f32x3 position:f32x3; stride36 vtype0x1ff',
        original_packed_bytes=True,source=source,snapshot_matches=matches)
    (out/'intro-assets93.json').write_text(json.dumps(manifest,indent=2),encoding='utf8')
    print('INTRO93',len(source),'arrays',len(arrays),'unique',len(blob),'bytes',
        sum(x['address'] is not None for x in matches),'snapshot matches',flush=True)
    return path

if __name__=='__main__':prepare(ROOT/'bringup/vita-game')
