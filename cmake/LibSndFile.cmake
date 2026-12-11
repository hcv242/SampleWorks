# LibSndFile.cmake -- old-school audio formats (all platforms).
#
# Builds libsndfile 1.2.2 (LGPL-2.1-or-later) from pinned upstream source as a
# STATIC library with no external codecs (FLAC/Ogg/MP3 are read by JUCE):
# it reads Creative VOC, Sun/NeXT AU, Amiga IFF/8SVX, Sound Designer II, CAF,
# Wave64, RF64, AVR, Psion WVE, PARIS, MIDI Sample Dump, XI, IRCAM, NIST,
# HTK, Matlab, PVF, compressed AIFC and headerless Dialogic VOX ADPCM, used by
# Source/Audio/LegacyAudioFormat.cpp. Static like SoundTouch/LAME, so a
# universal macOS build needs no extra dylib.
#
# Usage: include() it, then sampleworks_use_sndfile(<target>) for each target.
# -DSAMPLEWORKS_LEGACY_FORMATS=OFF builds without it (the formats are then
# simply not offered).

include_guard(GLOBAL)
include(FetchContent)

option(SAMPLEWORKS_LEGACY_FORMATS "Read old-school audio formats through libsndfile" ON)

function(_sampleworks_fetch_sndfile)
    # Normal variables, scoped to this function: they configure libsndfile
    # only (its options honour them, policy CMP0077) and do not leak into
    # SampleWorks's own BUILD_TESTING etc.
    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_PROGRAMS OFF)
    set(BUILD_EXAMPLES OFF)
    set(BUILD_TESTING OFF)
    set(BUILD_REGTEST OFF)
    set(ENABLE_EXTERNAL_LIBS OFF)
    set(ENABLE_MPEG OFF)
    set(ENABLE_CPACK OFF)
    set(ENABLE_PACKAGE_CONFIG OFF)
    set(INSTALL_PKGCONFIG_MODULE OFF)
    set(INSTALL_MANPAGES OFF)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    # libsndfile says cmake_minimum_required(3.1..3.18); CMake >= 4 rejects
    # anything below 3.5 unless told to treat it as 3.5.
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
    # It looks for Ogg/FLAC/Opus/LAME even with external libs off; skip that.
    set(CMAKE_DISABLE_FIND_PACKAGE_Ogg TRUE)
    set(CMAKE_DISABLE_FIND_PACKAGE_Vorbis TRUE)
    set(CMAKE_DISABLE_FIND_PACKAGE_FLAC TRUE)
    set(CMAKE_DISABLE_FIND_PACKAGE_Opus TRUE)
    set(CMAKE_DISABLE_FIND_PACKAGE_mp3lame TRUE)
    set(CMAKE_DISABLE_FIND_PACKAGE_mpg123 TRUE)
    set(CMAKE_DISABLE_FIND_PACKAGE_Speex TRUE)
    set(CMAKE_DISABLE_FIND_PACKAGE_SQLite3 TRUE)
    set(CMAKE_DISABLE_FIND_PACKAGE_ALSA TRUE)
    set(CMAKE_DISABLE_FIND_PACKAGE_Sndio TRUE)

    FetchContent_Declare(libsndfile_src
        GIT_REPOSITORY https://github.com/libsndfile/libsndfile.git
        GIT_TAG 1.2.2
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(libsndfile_src)
endfunction()

if(SAMPLEWORKS_LEGACY_FORMATS)
    _sampleworks_fetch_sndfile()
    message(STATUS "Old-school formats (libsndfile 1.2.2): ENABLED")
else()
    message(STATUS "Old-school formats (libsndfile): DISABLED")
endif()

function(sampleworks_use_sndfile target scope)
    target_sources(${target} PRIVATE
        ${CMAKE_SOURCE_DIR}/Source/Audio/LegacyAudioFormat.cpp
        ${CMAKE_SOURCE_DIR}/Source/Audio/LegacyAudioFormat.h)
    if(SAMPLEWORKS_LEGACY_FORMATS AND TARGET sndfile)
        target_link_libraries(${target} ${scope} sndfile)
        target_compile_definitions(${target} ${scope} SAMPLEWORKS_HAVE_SNDFILE=1)
    endif()
endfunction()
