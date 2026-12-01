"""Package converted retail assets for the ordinary game's IntroRoad owner."""
from pathlib import Path
import hashlib,json

def prepare(root,out):
    base=root/'bringup/vita-game'
    world=base/'native-world-assets/IntroRoad-1-0'
    wm=base/'native-world-assets/IntroRoad-materials'
    actor=base/'native-actor-assets/Travis-1-0'
    am=base/'native-actor-assets/Travis-materials'
    w=json.loads((world/'manifest.json').read_text());m=json.loads((wm/'manifest.json').read_text())
    a=json.loads((actor/'manifest.json').read_text());t=json.loads((am/'manifest.json').read_text())
    payload=[];textures=[];materials=[];meshes=[]
    def asset(folder,row,group):
        p=folder/row['file'];assert hashlib.sha256(p.read_bytes()).hexdigest()==row['sha256'],p
        target='native-intro/'+group+'/'+row['file'];payload.append((p,target));return target
    for rows,folder,group in [(m,wm,'world-textures'),(t,am,'actor-textures')]:
        for texture in rows['textures']:
            material=next(x for x in rows['materials'] if x['texture_id']==texture['id'])
            textures.append((asset(folder,texture,group),texture['id'],texture['width'],texture['height'],int(material['linear']),int(material['repeat'])))
        for i,material in enumerate(rows['materials']):
            ident=i+3 if folder==wm else material['id']
            materials.append((ident,material))
    for i,row in enumerate(w['meshes']):meshes.append((asset(world,row,'world-meshes'),i+1,row['material_slot']+3,row['resource_id'],row['split_order']))
    for i,row in enumerate(a['meshes']):
        binding=t['bindings'][i]
        meshes.append((asset(actor,row,'actor-meshes'),binding['mesh_id'],binding['material_id'],row['resource_id'],row['split_order']))
    actors=[(g,len(w['meshes'])+g['part_first']) for g in a['geometries']]
    for segment in (1,3):
        folder=base/f'native-actor-assets/AlessaRoad-{segment}-0'
        material_folder=base/f'native-actor-assets/AlessaRoad-{segment}-materials'
        extra=json.loads((folder/'manifest.json').read_text());extra_materials=json.loads((material_folder/'manifest.json').read_text())
        assert extra_materials['actor_manifest_sha256']==hashlib.sha256((folder/'manifest.json').read_bytes()).hexdigest()
        first=len(meshes)
        for texture in extra_materials['textures']:
            material=next(x for x in extra_materials['materials'] if x['texture_id']==texture['id'])
            textures.append((asset(material_folder,texture,f'alessa-{segment}-textures'),texture['id'],texture['width'],texture['height'],int(material['linear']),int(material['repeat'])))
        materials.extend((row['id'],row) for row in extra_materials['materials'])
        for row,binding in zip(extra['meshes'],extra_materials['bindings']):
            meshes.append((asset(folder,row,f'alessa-{segment}-meshes'),binding['mesh_id'],binding['material_id'],row['resource_id'],row['split_order']))
        actors.extend((g,first+g['part_first']) for g in extra['geometries'])
    f=lambda x:repr(float(x))+'f'
    text='#ifndef SHO_NATIVE_INTRO_ASSETS_H\n#define SHO_NATIVE_INTRO_ASSETS_H\n'
    text+='typedef struct {const char *file;unsigned id,width,height,linear,repeat;} intro_texture;\n'
    text+='static const intro_texture intro_textures[]={\n'+',\n'.join('{'+json.dumps(x[0])+','+','.join(map(str,x[1:]))+'}' for x in textures)+'\n};\n'
    text+='typedef struct {unsigned id;native_material_source value;} intro_material;\n'
    text+='static const intro_material intro_materials[]={\n'+',\n'.join('{'+str(i)+',{{'+','.join(map(f,x['colour']))+'},'+f(x.get('alpha_cutoff',0))+',SCE_GXM_CULL_NONE,'+str(x['texture_id'])+',1}}' for i,x in materials)+'\n};\n'
    text+='typedef struct {const char *file;unsigned id,material,resource,split;} intro_mesh;\n'
    text+='static const intro_mesh intro_meshes[]={\n'+',\n'.join('{'+json.dumps(x[0])+','+','.join(map(str,x[1:]))+'}' for x in meshes)+'\n};\n'
    text+=f'#define INTRO_WORLD_MESHES {len(w["meshes"])}u\n'
    text+='typedef struct {unsigned resource,first,count,bones,materials;const char *names[16];float bind[128][16];unsigned flags,vertices,triangles;float sphere[4];unsigned colours[16];} intro_actor;\n'
    def matrix(mat):
        # Decoder stores the four padded RwMatrix rows, already column order.
        flat=[v for row in mat for v in row] if isinstance(mat[0],list) else mat
        assert len(flat)==16
        flat=list(flat);flat[3]=flat[7]=flat[11]=0;flat[15]=1
        return '{'+','.join(map(f,flat))+'}'
    def actor_row(g,first):
        assert len(g['materials'])<=16
        names=','.join(json.dumps(x['textures'][0]) if x['textures'] else 'NULL' for x in g['materials'])
        colours=','.join(str(sum(c<<(8*i) for i,c in enumerate(x['colour'])))+'u' for x in g['materials'])
        return '{'+','.join(map(str,[g['resource_id'],first,g['part_count'],g['bone_count'],len(g['materials'])]))+',{'+names+'},{'+','.join(matrix(v) for v in g['inverse_bind_matrices'])+'},'+','.join(str(g.get(k,0)) for k in ['source_flags','source_vertices','source_triangles'])+',{'+','.join(map(f,g.get('source_sphere',[0]*4)))+'},{'+colours+'}}'
    text+='static const intro_actor intro_actors[]={\n'+',\n'.join(actor_row(g,first) for g,first in actors)+'\n};\n#endif\n'
    (out/'generated/native_intro_assets.h').write_text(text,encoding='utf-8')
    return payload
