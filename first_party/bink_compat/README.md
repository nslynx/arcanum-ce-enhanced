# Bink Compat

Wrapper for `binkw32.dll` on Windows.

The header stuff is courtesy of [Jedi Outcast](https://github.com/ioquake/jedi-outcast) (specifically [bink.h](https://github.com/ioquake/jedi-outcast/blob/master/code/win32/bink.h)).

On non-Windows hosts, an optional native backend is built when pkg-config finds
libavformat, libavcodec, libavutil, libswscale and libswresample. It decodes Bink
video and audio through FFmpeg, presents BGRA frames to the existing TIG movie
loop and supplies PCM S16 audio through the existing SDL_mixer callbacks. Without
these libraries the previous no-video fallback remains available.
