"""Fable sk2: BuildSkinMatrixPalette (08951530) memo (palette_memo.inc).

The generated wrapper becomes: written from the memo when every input byte
equals a recorded call, otherwise the original body. The .inc text is pasted
into the batch, so a change to it rebuilds the batch (batch cache keys hash
the source text, not vita_game headers). shadow=True (desktop proof) runs the
original on every would-be hit and compares all of its effects."""
from pathlib import Path
WRAPPER = 'void psp_func_08951530(void) { psp_body_08951530(0x08951530u); }'
def prepare(source, shadow=False):
    if WRAPPER not in source:
        return source
    assert source.count(WRAPPER) == 1
    memo = (Path(__file__).resolve().parent / 'palette_memo.inc').read_text(encoding='utf-8')
    head = '#define SHO_PALETTE_MEMO_SHADOW 1\n' if shadow else ''
    body = head + memo + '\nvoid psp_func_08951530(void) { if (pm_enter()) return; psp_body_08951530(0x08951530u); pm_leave(); }'
    return source.replace(WRAPPER, body, 1)
