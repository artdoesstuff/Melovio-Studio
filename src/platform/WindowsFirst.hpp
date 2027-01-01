#pragma once

// CMake includes this before everything else on Windows. Windows' headers define `near`, `far`, `small` and `SING` as macros,
// and Wauvio uses them as names. Including those headers here once, and taking the words back, keeps both working.
#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef _USE_MATH_DEFINES
#    define _USE_MATH_DEFINES
#  endif
#  include <math.h>
#  include <windows.h>
#  include <mmsystem.h>
#  undef near
#  undef far
#  undef small
#  undef SING
// Headers of Windows that come later still write these, which stood for the words above.
#  undef NEAR
#  undef FAR
#  define NEAR
#  define FAR
#endif
