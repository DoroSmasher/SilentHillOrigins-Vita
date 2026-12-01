"""P28 (Claude, 2026-10-30): native read of a cutscene stream channel, 0888CCAC.

A cutscene (IGC) streams its channels -- the music/voice at3 and the
characters' animation and camera data -- through one demux buffer (089EF590:
+4 first packet, +8 bytes in the buffer; channel k at +k*0x24: +0x1C open,
+0x24 packet id, +0x28 bytes read, +0x2C position in the current packet).
Each read takes the demux semaphore (0888C1E0), walks every packet from the
start of the buffer, copies its channel's bytes, and marks a finished packet
free (id 0xFFFF). In the MIPS body that walk is 12% of the guest's time in
the Kauffman cutscene (P27, guest 59 ms a frame against 26 before it).
Same steps here in C; the semaphore stays the game's own call."""

OLD = 'void psp_func_0888CCAC(void) { psp_body_0888CCAC(0x0888CCACu); }'
NEW = r'''
#include <string.h>
uint64_t sho_igcread_calls, sho_igcread_bytes;
void psp_func_0888CCAC(void) {   /* P28: see prepare_igcread.py */
    PSP_ENTER(0x0888CCACu);
    const int32_t ch = (int32_t)r_a0; uint32_t dst = r_a1; int32_t want = (int32_t)r_a2;
    const uint32_t ra = r_ra;
    uint32_t d = psp_read32(0x089EF590u);
    if (!d) { r_v0 = (uint32_t)-9000; return; }
    if (ch <= 0 || ch >= 5 || !psp_read8(d + (uint32_t)ch * 0x24u + 0x1Cu)) { r_v0 = (uint32_t)-0x2329; return; }
    const uint32_t o = (uint32_t)ch * 0x24u, id = psp_read32(d + o + 0x24u);
    r_a0 = d; r_a1 = 1; r_ra = 0x0888CD28u; psp_func_0888C1E0();   /* the demux semaphore */
    d = psp_read32(0x089EF590u);
    int32_t left = (int32_t)psp_read32(d + 8u), got = 0;
    uint32_t pk = psp_read32(d + 4u);
    while (left > 4 && want > 0) {
        const uint32_t pid = psp_read16(pk), len = psp_read16(pk + 2u);
        const int32_t size = (int32_t)len + 4;
        if (size <= left && pid == id) {
            uint32_t pos = psp_read32(d + o + 0x2Cu);
            int32_t n = (int32_t)len - (int32_t)pos; if (n > want) n = want;
            if (n > 0) {
                const uint8_t *s = (const uint8_t *)psp_mem_read_ptr(pk + pos + 4u, (uint32_t)n);
                uint8_t *t = (uint8_t *)psp_mem_ptr(dst, (uint32_t)n);
                if (s && t) { memcpy(t, s, (size_t)n); psp_mem_mark_write(dst, (uint32_t)n); }
                else for (int32_t i = 0; i < n; i++) psp_write8(dst + (uint32_t)i, psp_read8(pk + pos + 4u + (uint32_t)i));
            }
            got += n; dst += (uint32_t)n; want -= n; pos += (uint32_t)n;
            psp_write32(d + o + 0x2Cu, pos);
            if (pos == len) { psp_write32(d + o + 0x2Cu, 0); psp_write16(pk, 0xFFFFu); }
        }
        left -= size; pk += (uint32_t)size;
    }
    r_a0 = d; r_a1 = 0; r_ra = 0x0888CD9Cu; psp_func_0888C1E0();
    d = psp_read32(0x089EF590u);
    psp_write32(d + o + 0x28u, psp_read32(d + o + 0x28u) + (uint32_t)got);
    sho_igcread_calls++; sho_igcread_bytes += (uint32_t)got;
    r_ra = ra; r_v0 = (uint32_t)got;
}
'''


def prepare(source):
    if OLD not in source:
        return source
    assert source.count(OLD) == 1
    return source.replace(OLD, NEW)
