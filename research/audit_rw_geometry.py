"""Inspect validated embedded RW geometry, materials and PSP textures."""
import collections, json, struct
import inspect_origins_assets as a

CONTAINERS = {0x3, 0x6, 0x7, 0x8, 0x9, 0xA, 0xB, 0xE, 0xF, 0x10, 0x1A, 0x24}

def inspect(data):
    found = []
    def walk(start, end, chain):
        for c in a.chunks(data, start, end):
            p, q = c['offset']+12, c['offset']+12+c['size']
            chain2 = chain+[c['id']]
            r = dict(**c, chain=[hex(x) for x in chain2])
            if c['id'] == 0x510:
                r['prefix'] = data[p:min(q,p+64)].hex()
            if c['id'] == 1 and chain and chain[-1] == 0xF:
                flags, tris, verts, morphs = struct.unpack_from('<4I', data, p)
                r['geometry'] = dict(flags=hex(flags), triangles=tris, vertices=verts,
                                     morphs=morphs, native=bool(flags & 0x1000000))
            if c['id'] == 1 and chain and chain[-1] == 0xB:
                r['world'] = dict(words=struct.unpack_from('<'+str(c['size']//4)+'I',data,p))
            if c['id'] == 0xA01:
                r['material_extension'] = data[p:q].hex()
            if c['id'] == 2:
                r['string'] = data[p:q].split(b'\0')[0].decode('latin1')
            found.append(r)
            if c['id'] in CONTAINERS and c['size']:
                walk(p, q, chain2)
    walk(0,len(data),[])
    return found

def textures(data):
    """Offsets mirror Consolgames TextureDictionaryParserPSP::fetch."""
    root = list(a.chunks(data))
    assert len(root)==1 and root[0]['id']==0x16
    children = list(a.chunks(data,12,len(data)))
    st = children[0]
    assert st['id']==1 and st['size']==4
    count, device = struct.unpack_from('<2H',data,st['offset']+12)
    native = [c for c in children if c['id']==0x15]
    assert len(native)==count
    result=[]
    for c in native:
        pos=c['offset']
        st_size=a.u32(data,pos+0x10)
        # Origins differs from the SHSM codec by 12 bytes here; this was
        # verified against DragonFF NativePSPTexture and the retail lengths.
        w,h,bpp,mips,fmt,pal=struct.unpack_from('<2H4B',data,pos+0x1c)
        name=data[pos+0x84:pos+0xc4].split(b'\0')[0].decode('latin1')
        palbytes={4:64,8:1024}.get(bpp,0)
        expected=w*h*bpp//8
        available=st_size-palbytes-0xac
        mip_bytes=sum(max(1,w>>level)*max(1,h>>level)*bpp//8 for level in range(mips))
        result.append(dict(offset=pos, bytes=c['size'], name=name,width=w,height=h,bpp=bpp,
                           mips=mips,format=fmt,palette_format=pal,device=device,
                           raster_offset=pos+0xc4+palbytes,raster_bytes=expected,
                           payload_raster_bytes=available,exact_raster_size=available==mip_bytes,
                           fake=w==h==1))
    return result

def main():
    geometry, texs, errors=[],[],[]
    with a.ISO.open('rb') as f:
        iso=next(x for x in a.iso_files(f) if x['path'].endswith('/SH.ARC'))
        f.seek(iso['offset']);arc=f.read(iso['size'])
    for e in a.arc_entries(arc):
        data=a.payload(arc,e)
        if data[:4] == b'\x16\0\0\0':
            try:
                texs.append(dict(container=e['name'],textures=textures(data)))
            except Exception as err:
                errors.append(dict(name=e['name'],stage='texture',error=repr(err)))
        if data[:4] not in (b'\x1c\x07\0\0',b'\x16\x07\0\0'):
            continue
        for si, s in enumerate(a.resource(data)):
            for ii, it in enumerate(s['items']):
                item=data[it['offset']:it['offset']+it['size']]
                if s['type']=='rwID_TEXDICTIONARY':
                    try:
                        texs.append(dict(container=e['name'],segment=si,item=ii,textures=textures(item)))
                    except Exception as err:
                        errors.append(dict(name=e['name'],stage='texture',error=repr(err)))
                if s['type'] not in ('rwID_WORLD','rwID_CLUMP','rwID_RWS'):
                    continue
                try:
                    nodes=inspect(item)
                    geometry.append(dict(container=e['name'],segment=si,item=ii,type=s['type'],target=s['target'],nodes=nodes))
                    if e['name'] in ('IntroRoad','DH_1_Exterior','HO_B_Hallway2','TH_1_EastCorridor','CPlayerBehaviour.Travis'):
                        (a.OUT/f"embedded-{e['name']}-{si}-{ii}.rw").write_bytes(item)
                except Exception as err:
                    errors.append(dict(name=e['name'],segment=si,type=s['type'],stage='geometry',error=repr(err)))
    nodes=[n for g in geometry for n in g['nodes']]
    flattex=[t for entry in texs for t in entry['textures']]
    stats=dict(geometry_items=len(geometry), geometry_types=dict(collections.Counter(g['type'] for g in geometry)),
               native_plugins=sum(n['id']==0x510 for n in nodes),
               geometry_flags=dict(collections.Counter(n['geometry']['flags'] for n in nodes if 'geometry' in n)),
               world_structs=sum('world' in n for n in nodes),
               skin_plugins=sum(n['id']==0x116 for n in nodes),
               material_extensions=sum(n['id']==0xA01 for n in nodes),
               texture_dicts=len(texs),textures=len(flattex),
               texture_bpp=dict(collections.Counter(t['bpp'] for t in flattex)),
               texture_devices=dict(collections.Counter(t['device'] for t in flattex)),
               texture_size_mismatch=sum(not t['exact_raster_size'] and not t['fake'] for t in flattex),
               errors=errors)
    result=dict(stats=stats, geometry=geometry,textures=texs)
    (a.OUT/'rw-audit.json').write_text(json.dumps(result,indent=2),encoding='utf8')
    print(json.dumps({**stats,'errors_count':len(errors),'errors':errors[:3]},indent=2))
    for name in ('IntroRoad','DH_1_Exterior','HO_B_Hallway2','TH_1_EastCorridor','CPlayerBehaviour.Travis'):
        gs=[g for g in geometry if g['container']==name]
        print(name,'items',len(gs),'native',sum(n['id']==0x510 for g in gs for n in g['nodes']))
        for g in gs[:2]:
            print('detail',g['type'],[(n['prefix']) for n in g['nodes'] if n['id']==0x510][:2])

if __name__=='__main__':
    main()
