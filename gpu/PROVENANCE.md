# Graphics backend provenance

`render_gl.c`, `render_gl.h` and `settings.h` originate from
[Sifayne/last-raven-recomp](https://github.com/Sifayne/last-raven-recomp),
commit `0529151155e16249bfefe1699584e0e309485f86`, paths `host/`.
The MIT license is preserved in `LICENSE.last-raven`.
The reference checkout is in `third_party/last-raven-recomp`.

Origins adaptations: Windows thread/clock support; scheduler-scoped context
ownership across multiple guest host threads; actual display-buffer selection
and views into existing targets; importing 16-bit CPU-produced buffers;
bounded texture uploads; native target extents; complete-byte pixel/stencil
masks; GPU-written bounds for overlapping targets; synchronization before GE
block transfers. `last-raven-adaptation.patch` compares the pinned source with
the adapted renderer. `bridge.c` is the separate Origins SDL/diagnostic host.
`desktop.c` adds Origins-specific Windows XInput, the SDL event/window thread,
and a nine-channel audio mixer. It is independently written using the public
XInput/SDL APIs; the reference host's mixer design informed the use of separate
channel rings and pre-roll rather than one interleaved output queue.

This probe uses a desktop OpenGL 4.3 context. It is not a Vita GPU backend.
The validated default transforms vertices in the runtime and rasterizes on the
GPU. The backend's model-space GPU transform is available for experiments but
differs visibly in some captured geometry and is not the validated default.

The SDL SDK is the official `SDL2-devel-2.32.10-VC.zip` from
[libsdl-org/SDL release-2.32.10](https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10),
stored in `tools/sdl2`. Its original license files are preserved there.
