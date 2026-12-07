#!/bin/sh
#
# Cross-build Chocolate Doom for SPARC Solaris 9 (sun4m).
#
#   ./build.sh prepare    fetch the sources, apply the patches
#   ./build.sh all        prepare, then build SDL, SDL_mixer, SDL_net
#                         and the game
#
# Needs on PATH: sparc-sun-solaris2.9-gcc and friends (see README.md),
# and SYSROOT pointing at the copy of the Sun's /usr they were built
# against.  Everything is built under ./work; the result is
# work/build/doom/src/chocolate-doom.
#
set -e

HERE=$(cd "$(dirname "$0")" && pwd)
W=$HERE/work
HOST=sparc-sun-solaris2.9
SDL_COMMIT=5e4a697ce85f31fd59579ccac7b7c416d454760e
JOBS=${JOBS:-4}

prepare()
{
    mkdir -p "$W/dl" "$W/src"
    cd "$W/dl"

    [ -f chocolate-doom-2.2.1.tar.gz ] || curl -fLO \
        https://github.com/chocolate-doom/chocolate-doom/releases/download/chocolate-doom-2.2.1/chocolate-doom-2.2.1.tar.gz
    [ -f SDL_mixer-1.2.12.tar.gz ] || curl -fLO \
        https://www.libsdl.org/projects/SDL_mixer/release/SDL_mixer-1.2.12.tar.gz
    [ -f SDL_net-1.2.8.tar.gz ] || curl -fLO \
        https://www.libsdl.org/projects/SDL_net/release/SDL_net-1.2.8.tar.gz

    cd "$W/src"

    if [ ! -d chocolate-doom-2.2.1 ]
    then
        tar xzf ../dl/chocolate-doom-2.2.1.tar.gz
        (cd chocolate-doom-2.2.1 &&
            patch -p1 < "$HERE/patches/chocolate-doom-2.2.1.patch")
    fi

    # Our own files are copied every time, so that editing them under
    # src/ and re-running is enough.

    cp "$HERE"/src/*.h chocolate-doom-2.2.1/src/

    if [ ! -d SDL_mixer-1.2.12 ]
    then
        tar xzf ../dl/SDL_mixer-1.2.12.tar.gz
        (cd SDL_mixer-1.2.12 &&
            patch -p1 < "$HERE/patches/SDL_mixer-1.2.12.patch")
    fi

    [ -d SDL_net-1.2.8 ] || tar xzf ../dl/SDL_net-1.2.8.tar.gz

    if [ ! -d SDL-1.2 ]
    then
        git clone https://github.com/libsdl-org/SDL-1.2.git
        (cd SDL-1.2 && git checkout -q $SDL_COMMIT &&
            patch -p1 < "$HERE/patches/SDL-1.2.patch")
    fi
}

build()
{
    : "${SYSROOT:?set SYSROOT to the copy of the Sun's /usr tree}"
    T=$W/target
    X=$SYSROOT/usr/openwin

    mkdir -p "$W/build/sdl" "$W/build/mixer" "$W/build/net" "$W/build/doom"

    cd "$W/build/sdl"
    [ -f Makefile ] || "$W/src/SDL-1.2/configure" --host=$HOST \
        --prefix="$T" --disable-shared --enable-static \
        --x-includes="$X/include" --x-libraries="$X/lib" \
        --disable-x11-shared --disable-video-x11-xv \
        --disable-video-x11-xme --disable-video-x11-vm \
        --disable-video-x11-xinerama --disable-video-x11-xrandr \
        --disable-dga --disable-video-opengl --disable-cdrom \
        --disable-esd --disable-arts --disable-nas --disable-pulseaudio \
        --disable-alsa --disable-oss --disable-diskaudio --disable-rpath \
        CFLAGS=-O2
    make -j$JOBS && make install

    cd "$W/build/mixer"
    [ -f Makefile ] || "$W/src/SDL_mixer-1.2.12/configure" --host=$HOST \
        --prefix="$T" --with-sdl-prefix="$T" --disable-shared \
        --enable-static --disable-sdltest --disable-music-mod \
        --disable-music-midi --disable-music-ogg --disable-music-flac \
        --disable-music-mp3 --disable-music-cmd \
        --disable-music-fluidsynth --disable-music-timidity-midi \
        --disable-music-native-midi
    make -j$JOBS && make install

    cd "$W/build/net"
    [ -f Makefile ] || "$W/src/SDL_net-1.2.8/configure" --host=$HOST \
        --prefix="$T" --with-sdl-prefix="$T" --disable-shared \
        --enable-static --disable-sdltest --disable-gui
    make -j$JOBS && make install

    cd "$W/build/doom"
    [ -f Makefile ] || PATH=$T/bin:$PATH \
        "$W/src/chocolate-doom-2.2.1/configure" --host=$HOST \
        --prefix=/opt/chocolate-doom --with-sdl-prefix="$T" \
        --disable-sdltest CFLAGS="-O3 -funroll-loops" \
        LDFLAGS="-L$T/lib -L$X/lib -R/usr/openwin/lib" \
        LIBS="-lSDL_mixer -lSDL_net -lSDL -lX11 -lXext -lpthread -lrt -lm -ldl -lsocket -lnsl"
    PATH=$T/bin:$PATH make -j$JOBS CPPFLAGS="-I$X/include \
        -I$W/src/chocolate-doom-2.2.1/src \
        -I$SYSROOT/usr/platform/sun4m/include"

    echo
    echo "Built: $W/build/doom/src/chocolate-doom"
}

case "$1" in
    prepare) prepare ;;
    all)     prepare; build ;;
    *)       echo "usage: $0 prepare | all" >&2; exit 2 ;;
esac
