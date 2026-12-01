"""Validate actual ARM executable, packaged payload and every movie record."""
from pathlib import Path
import hashlib,json,re,struct,zipfile
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'bringup/vita-game'
def elf_symbols(path):
    data=path.read_bytes()
    assert data[:7]==b'\x7fELF\x01\x01\x01'
    assert struct.unpack_from('<H',data,18)[0]==40,'Not ARM'
    entry,phoff,shoff=struct.unpack_from('<III',data,24)
    phsize,phcount,shsize,shcount=struct.unpack_from('<HHHH',data,42)
    loads=[]
    for i in range(phcount):
        values=struct.unpack_from('<8I',data,phoff+i*phsize)
        if values[0]==1:
            _,offset,address,physical,filesz,memsz,flags,align=values
            assert offset+filesz<=len(data) and memsz>=filesz
            loads.append({'address':address,'file_bytes':filesz,'memory_bytes':memsz,'flags':flags})
    assert any(l['flags']&1 and l['address']<=entry<l['address']+l['memory_bytes'] for l in loads)
    symbols={}
    sections=[struct.unpack_from('<10I',data,shoff+i*shsize) for i in range(shcount)]
    for section in sections:
        if section[1]!=2:continue
        strings=sections[section[6]];names=data[strings[4]:strings[4]+strings[5]]
        for offset in range(section[4],section[4]+section[5],section[9]):
            name,value,size,info,other,index=struct.unpack_from('<IIIBBH',data,offset)
            if not name:continue
            n=names[name:names.find(b'\0',name)].decode('ascii')
            if index:symbols[n]=value
    return loads,symbols
def sfo_fields(data):
    magic,version,keys,values,count=struct.unpack_from('<5I',data)
    assert magic==0x46535000
    fields={}
    for i in range(count):
        keyoff,fmt,length,capacity,offset=struct.unpack_from('<HHIII',data,20+i*16)
        name=data[keys+keyoff:data.index(b'\0',keys+keyoff)].decode()
        raw=data[values+offset:values+offset+length]
        fields[name]=raw.rstrip(b'\0').decode() if fmt==0x204 else int.from_bytes(raw,'little')
    return fields

def validate_process_stack(path, expected_address):
    data=path.read_bytes()
    phoff=struct.unpack_from('<I',data,28)[0]
    phsize,phcount=struct.unpack_from('<HH',data,42)
    segments=[struct.unpack_from('<8I',data,phoff+i*phsize) for i in range(phcount)]
    shoff=struct.unpack_from('<I',data,32)[0]
    shsize,shcount,strings_index=struct.unpack_from('<HHH',data,46)
    sections=[struct.unpack_from('<10I',data,shoff+i*shsize) for i in range(shcount)]
    strings=sections[strings_index];names=data[strings[4]:strings[4]+strings[5]]
    module=next(s for s in sections if names[s[0]:names.find(b'\0',s[0])]==b'.sceModuleInfo.rodata')
    block=data[module[4]:module[4]+module[5]]
    magic=block.index(b'PSP2');process=magic-4
    assert struct.unpack_from('<III',block,process)==(0x34,0x32505350,6)
    stack_address=struct.unpack_from('<I',block,process+24)[0]
    assert stack_address==expected_address,'SCE process parameters lost stack setting'
    segment=next(s for s in segments if s[0]==1 and s[2]<=stack_address<s[2]+s[4])
    size=struct.unpack_from('<I',data,segment[1]+stack_address-segment[2])[0]
    assert size==2*1024*1024,('Wrong main stack',size)
    return size
def main():
    manifest=json.loads((OUT/'build-manifest.json').read_text());vpk=Path(manifest['vpk'])
    assert vpk.stat().st_size==manifest['bytes']
    print('Checking VPK SHA256',flush=True)
    with vpk.open('rb') as f:assert hashlib.file_digest(f,'sha256').hexdigest()==manifest['sha256']
    loads,symbols=elf_symbols(OUT/'sho_native.elf')
    registrations=(ROOT/'bringup/generated/batch-037.c').read_text()
    functions=set(re.findall(r'psp_register\(0x[0-9A-F]+u, (\w+)\)',registrations))
    labels=set(re.findall(r'psp_register_label\(0x[0-9A-F]+u, (\w+)\)',registrations))
    assert len(functions)>9000 and len(labels)>30000
    assert not (functions|labels)-symbols.keys(),list((functions|labels)-symbols.keys())[:10]
    for n in ['main','game_debug_input','game_debug_draw','game_present','debug_frame_entry','__emutls_get_address','sceUserMainThreadStackSize']:
        assert n in symbols,n
    assert 'sho_capture_host_unused_main' not in symbols,'Replay main leaked into full game'
    stack_bytes=validate_process_stack(OUT/'sho_native.velf',symbols['sceUserMainThreadStackSize'])
    print('ARM functions',len(functions),'label entries',len(labels),flush=True)
    with zipfile.ZipFile(vpk) as z:
        members=z.namelist();assert len(members)==len(set(members))
        for entry in manifest['files']:assert z.getinfo(entry['path']).file_size==entry['bytes']
        fields=sfo_fields(z.read('sce_sys/param.sfo'));assert fields['TITLE_ID']=='SHONAT001' and fields['APP_VER']=='00.01'
        assert z.read('eboot.bin')==(OUT/'eboot.bin').read_bytes()
        assert z.read('eboot.bin')[:4]==b'SCE\0'
        assert not any('plugins/' in n or n.endswith('.skprx') for n in members)
        assert len([n for n in members if n.endswith('.mjpg')])==44
        print('Checking ZIP CRCs for all',len(members),'members',flush=True)
        error=z.testzip();assert error is None,error
    movies=json.loads((OUT/'assets-manifest.json').read_text())
    source=(ROOT/'movie_table.h').read_text();counts=[int(n) for n in re.findall(r'\{0x[0-9A-F]+u,(\d+)u,',source)]
    all_frames=0
    for entry in movies:
        if not entry['path'].endswith('.mjpg'):continue
        movie_index=int(Path(entry['path']).stem);count=0
        with Path(entry['source']).open('rb') as f:
            while True:
                header=f.read(4)
                if not header:break
                assert len(header)==4
                size=struct.unpack('<I',header)[0];assert 4<=size<=1024*1024
                assert f.read(2)==b'\xff\xd8';f.seek(size-4,1);assert f.read(2)==b'\xff\xd9';count+=1
        assert count==counts[movie_index],(movie_index,count,counts[movie_index]);all_frames+=count
    print('Movie records',all_frames,'valid',flush=True)
    debug=(OUT/'generated/debug-port.inc').read_text();original=(ROOT/'debug_host.c').read_text()
    assert 'uint32_t args[]={zone,filter};psp_call_guest(0x088D4F20,args,2);' in debug
    assert 'uint32_t args[]={arena};psp_call_guest(0x088F7014,args,1);' in debug
    assert '0x08D8B240' in debug and '0x08D8B230' in debug
    assert 'game_fatal' in (ROOT/'vita_game/host.c').read_text()
    report={'status':'local checks passed; device run pending','sha256':manifest['sha256'],
            'package_bytes':vpk.stat().st_size,'installed_payload_bytes':sum(e['bytes'] for e in manifest['files']),
            'functions':len(functions),'interior_labels':len(labels),'movie_frames':all_frames,'movies':44,'main_stack_bytes':stack_bytes,
            'sfo':fields,'elf_load_segments':loads,'zip_crc':'all members passed','kernel_plugins_bundled':False}
    (OUT/'validation.json').write_text(json.dumps(report,indent=2));print(json.dumps(report,indent=2),flush=True)
if __name__=='__main__':main()
