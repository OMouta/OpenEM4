// miniaudio with its Vorbis decoder, stb_vorbis, which it ships in extras: the music is Ogg Vorbis.
// WAV and MPEG audio (Layers I to III) are its own. FLAC and encoding are left out; the platform
// backends are those miniaudio chooses for the system.
#define MA_NO_FLAC
#define MA_NO_ENCODING
#define STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#undef STB_VORBIS_HEADER_ONLY
// miniaudio opens Vorbis without its allocation callbacks, so stb_vorbis's own malloc, realloc and
// free go to formats.cpp's, as miniaudio's do. The C library's headers are read first, as their
// declarations would otherwise take the names.
#include <stdlib.h>
#if defined(_MSC_VER) || defined(__MINGW32__)
#include <malloc.h>
#endif
void* openem4_vorbis_allocate(size_t size);
void* openem4_vorbis_reallocate(void* memory, size_t size);
void openem4_vorbis_release(void* memory);
#define malloc(size) openem4_vorbis_allocate(size)
#define realloc(memory, size) openem4_vorbis_reallocate(memory, size)
#define free(memory) openem4_vorbis_release(memory)
#include "extras/stb_vorbis.c"
