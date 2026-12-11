#include "bink_compat.h"

#include <stddef.h>

#ifndef _WIN32
#ifdef BINK_WITH_FFMPEG
#include "bink_ffmpeg.h"
#endif
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN 1
#include <windows.h>
#endif

typedef void(BINKCALL* BINKCLOSE)(HBINK);
typedef int(BINKCALL* BINKCOPYTOBUFFER)(HBINK, void*, int, unsigned, unsigned, unsigned, unsigned);
typedef int(BINKCALL* BINKDDSURFACETYPE)(void*);
typedef int(BINKCALL* BINKDOFRAME)(HBINK);
typedef void(BINKCALL* BINKNEXTFRAME)(HBINK);
typedef HBINK(BINKCALL* BINKOPEN)(const char*, unsigned);
typedef BINKSNDOPEN(BINKCALL* BINKOPENMILES)(void*);
typedef int(BINKCALL* BINKSETSOUNDSYSTEM)(BINKSNDSYSOPEN, void*);
typedef void(BINKCALL* BINKSETSOUNDTRACK)(unsigned);
typedef int(BINKCALL* BINKWAIT)(HBINK);

#ifdef _WIN32
static HMODULE binkw32;
#endif

static BINKCLOSE _BinkClose;
static BINKCOPYTOBUFFER _BinkCopyToBuffer;
static BINKDDSURFACETYPE _BinkDDSurfaceType;
static BINKDOFRAME _BinkDoFrame;
static BINKNEXTFRAME _BinkNextFrame;
static BINKOPEN _BinkOpen;
static BINKOPENMILES _BinkOpenMiles;
static BINKSETSOUNDSYSTEM _BinkSetSoundSystem;
static BINKSETSOUNDTRACK _BinkSetSoundTrack;
static BINKWAIT _BinkWait;
static BINKSNDSYSOPEN bink_sound_system_open;
static void* bink_sound_param;

#ifndef _WIN32
#ifdef BINK_WITH_FFMPEG
BINKSNDOPEN bink_compat_sound_open(void)
{
    if (bink_sound_system_open == NULL) {
        return NULL;
    }
    return bink_sound_system_open(bink_sound_param);
}
#endif
#endif

void BINKCALL BinkClose(HBINK bnk)
{
    if (_BinkClose != NULL) {
        _BinkClose(bnk);
    }
#ifndef _WIN32
#ifdef BINK_WITH_FFMPEG
    else {
        bink_ffmpeg_close(bnk);
    }
#endif
#endif
}

int BINKCALL BinkCopyToBuffer(HBINK bnk, void* dest, int destpitch, unsigned destheight, unsigned destx, unsigned desty, unsigned flags)
{
    if (_BinkCopyToBuffer != NULL) {
        return _BinkCopyToBuffer(bnk, dest, destpitch, destheight, destx, desty, flags);
    } else {
#ifndef _WIN32
#ifdef BINK_WITH_FFMPEG
        return bink_ffmpeg_copy_to_buffer(bnk, dest, destpitch, destheight, destx, desty);
#else
        return -1;
#endif
#else
        return -1;
#endif
    }
}

int BINKCALL BinkDDSurfaceType(void* lpDDS)
{
    if (_BinkDDSurfaceType != NULL) {
        return _BinkDDSurfaceType(lpDDS);
    } else {
        return -1;
    }
}

int BINKCALL BinkDoFrame(HBINK bnk)
{
    if (_BinkDoFrame != NULL) {
        return _BinkDoFrame(bnk);
    } else {
#ifndef _WIN32
#ifdef BINK_WITH_FFMPEG
        return bink_ffmpeg_do_frame(bnk);
#else
        return -1;
#endif
#else
        return -1;
#endif
    }
}

void BINKCALL BinkNextFrame(HBINK bnk)
{
    if (_BinkNextFrame != NULL) {
        _BinkNextFrame(bnk);
    }
#ifndef _WIN32
#ifdef BINK_WITH_FFMPEG
    else {
        bink_ffmpeg_next_frame(bnk);
    }
#endif
#endif
}

HBINK BINKCALL BinkOpen(const char* name, unsigned flags)
{
    if (_BinkOpen != NULL) {
        return _BinkOpen(name, flags);
    } else {
#ifndef _WIN32
#ifdef BINK_WITH_FFMPEG
        return bink_ffmpeg_open(name, flags);
#else
        return NULL;
#endif
#else
        return NULL;
#endif
    }
}

BINKSNDOPEN BINKCALL BinkOpenMiles(void* param)
{
    if (_BinkOpenMiles != NULL) {
        return _BinkOpenMiles(param);
    } else {
        return NULL;
    }
}

int BINKCALL BinkSetSoundSystem(BINKSNDSYSOPEN open, void* param)
{
    bink_sound_system_open = open;
    bink_sound_param = param;
    if (_BinkSetSoundSystem != NULL) {
        return _BinkSetSoundSystem(open, param);
    } else {
        return -1;
    }
}

void BINKCALL BinkSetSoundTrack(unsigned track)
{
    if (_BinkSetSoundTrack != NULL) {
        _BinkSetSoundTrack(track);
    }
#ifndef _WIN32
#ifdef BINK_WITH_FFMPEG
    bink_ffmpeg_set_sound_track(track);
#endif
#endif
}

int BINKCALL BinkWait(HBINK bnk)
{
    if (_BinkWait != NULL) {
        return _BinkWait(bnk);
    } else {
#ifndef _WIN32
#ifdef BINK_WITH_FFMPEG
        return bink_ffmpeg_wait(bnk);
#else
        return -1;
#endif
#else
        return -1;
#endif
    }
}

bool bink_compat_init(void)
{
#ifdef _WIN32
    binkw32 = LoadLibraryA("binkw32.dll");
    if (binkw32 == NULL) {
        return false;
    }

    _BinkClose = (BINKCLOSE)GetProcAddress(binkw32, "_BinkClose@4");
    _BinkCopyToBuffer = (BINKCOPYTOBUFFER)GetProcAddress(binkw32, "_BinkCopyToBuffer@28");
    _BinkDDSurfaceType = (BINKDDSURFACETYPE)GetProcAddress(binkw32, "_BinkDDSurfaceType@4");
    _BinkDoFrame = (BINKDOFRAME)GetProcAddress(binkw32, "_BinkDoFrame@4");
    _BinkNextFrame = (BINKNEXTFRAME)GetProcAddress(binkw32, "_BinkNextFrame@4");
    _BinkOpen = (BINKOPEN)GetProcAddress(binkw32, "_BinkOpen@8");
    _BinkOpenMiles = (BINKOPENMILES)GetProcAddress(binkw32, "_BinkOpenMiles@4");
    _BinkSetSoundSystem = (BINKSETSOUNDSYSTEM)GetProcAddress(binkw32, "_BinkSetSoundSystem@8");
    _BinkSetSoundTrack = (BINKSETSOUNDTRACK)GetProcAddress(binkw32, "_BinkSetSoundTrack@4");
    _BinkWait = (BINKWAIT)GetProcAddress(binkw32, "_BinkWait@4");

    if (_BinkClose == NULL
        || _BinkCopyToBuffer == NULL
        || _BinkDDSurfaceType == NULL
        || _BinkDoFrame == NULL
        || _BinkNextFrame == NULL
        || _BinkOpen == NULL
        || _BinkOpenMiles == NULL
        || _BinkSetSoundSystem == NULL
        || _BinkSetSoundTrack == NULL
        || _BinkWait == NULL) {
        bink_compat_exit();
        return false;
    }
#endif

    return true;
}

void bink_compat_exit(void)
{
#ifdef _WIN32
    if (binkw32 != NULL) {
        FreeLibrary(binkw32);
        binkw32 = NULL;

        _BinkClose = NULL;
        _BinkCopyToBuffer = NULL;
        _BinkDDSurfaceType = NULL;
        _BinkDoFrame = NULL;
        _BinkNextFrame = NULL;
        _BinkOpen = NULL;
        _BinkOpenMiles = NULL;
        _BinkSetSoundSystem = NULL;
        _BinkSetSoundTrack = NULL;
        _BinkWait = NULL;
    }
#endif
}
