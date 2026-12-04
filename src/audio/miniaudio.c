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
#include "extras/stb_vorbis.c"
