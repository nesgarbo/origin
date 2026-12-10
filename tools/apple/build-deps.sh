#!/bin/bash
# The libraries the iOS and tvOS builds use, for each slice: tools/apple/build-deps.sh [slice|ios|tvos|all] (default:
# ios, the two iOS slices).
#   device       an iPhone or iPad (arm64, iOS 15 or later)
#   simulator    Xcode's iOS simulator on an Apple Silicon Mac (arm64)
#   tvos         an Apple TV (arm64, tvOS 15 or later)
#   tvsimulator  Xcode's Apple TV simulator
# Per slice, in $IB/<slice>:
#   lib/libSDL2.a          SDL's own source (the release tarball), built with its Xcode project for that SDK
#   lib/libssl.a libcrypto.a libcurl.a, include/   OpenSSL 3.5 and curl, static (the Mac's system curl has no iOS twin)
#   Frameworks/libmpv.dylib   libmpv with its FFmpeg, libass and the rest linked into one dynamic library, loaded at run
#                          time by src/platform/apple/video_apple.c from the app's Frameworks folder. The source is MPVKit
#                          (github.com/mpvkit/MPVKit, the LGPL set: mpv 0.41.0, FFmpeg n9.0.2), the same one the macOS build
#                          uses (tools/apple/mpvkit.sh, which says what is in it and links it)
#   include/mpv/           mpv's headers, from MPVKit's Libmpv (for building only)
# Sources are pinned and checked. Needs Xcode with the iOS SDK (and the simulator SDK for that slice).
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/../paths.sh"
unset CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH OBJC_INCLUDE_PATH CPPFLAGS CFLAGS CXXFLAGS LDFLAGS LIBRARY_PATH   # (Homebrew's, not the iOS SDK's)
SRC="$IB/src"; mkdir -p "$SRC"
source "$(dirname "${BASH_SOURCE[0]}")/mpvkit.sh"
SDL_V=2.32.10; OSSL_V=3.5.9; CURL_V=8.11.0; MINOS=15.0
fetch() { # url sha256 file
  [ -f "$SRC/$3" ] || curl -fsSL --retry 5 --retry-all-errors --retry-delay 10 -o "$SRC/$3" "$1"
  echo "$2  $SRC/$3" | shasum -a 256 -c - >/dev/null || { echo "checksum mismatch: $3"; shasum -a 256 "$SRC/$3"; exit 1; }
}
fetch https://github.com/libsdl-org/SDL/releases/download/release-$SDL_V/SDL2-$SDL_V.tar.gz 5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165 sdl.tgz
fetch https://github.com/openssl/openssl/releases/download/openssl-$OSSL_V/openssl-$OSSL_V.tar.gz 603f5602e2eef00d77fbd429d34dcd5822bb301757a1bc9cdb24c670f1eb859a openssl.tgz
fetch https://curl.se/download/curl-$CURL_V.tar.xz db59cf0d671ca6e7f5c2c5ec177084a33a79e04c97e71cf183a5cdea235054eb curl.txz

build_slice() {
  local slice="$1" sdk target configure_os sdltarget deploy mkslice
  case "$slice" in
    device)      sdk=iphoneos;         target="arm64-apple-ios$MINOS";                sdltarget="Static Library-iOS";  deploy=IPHONEOS_DEPLOYMENT_TARGET; mkslice=ios-arm64;;
    simulator)   sdk=iphonesimulator;  target="arm64-apple-ios$MINOS-simulator";      sdltarget="Static Library-iOS";  deploy=IPHONEOS_DEPLOYMENT_TARGET; mkslice=ios-arm64_x86_64-simulator;;
    tvos)        sdk=appletvos;        target="arm64-apple-tvos$MINOS";               sdltarget="Static Library-tvOS"; deploy=TVOS_DEPLOYMENT_TARGET; mkslice=tvos-arm64_arm64e;;
    tvsimulator) sdk=appletvsimulator; target="arm64-apple-tvos$MINOS-simulator";     sdltarget="Static Library-tvOS"; deploy=TVOS_DEPLOYMENT_TARGET; mkslice=tvos-arm64_x86_64-simulator;;
    *) echo "unknown slice $slice (device, simulator, tvos or tvsimulator)"; exit 1;;
  esac
  configure_os=darwin64-arm64-cc
  local O="$IB/$slice" W="$IB/work/$slice" SYSROOT plat=ios; SYSROOT="$(xcrun --sdk $sdk --show-sdk-path)"
  case "$slice" in tv*) plat=tvos;; esac
  mkdir -p "$O/lib" "$O/include/mpv" "$O/Frameworks" "$W"

  # (linked again when the pinned list changes, not at every run)
  local stamp; stamp="$(mpvkit_list $plat | shasum -a 256 | cut -c1-16)"
  if [ ! -f "$O/Frameworks/libmpv.dylib" ] || [ "$(cat "$O/Frameworks/.mpvkit" 2>/dev/null)" != "$stamp" ]; then echo "== libmpv $slice"
    mpvkit_fetch $plat
    rm -f "$O/Frameworks"/*.dylib "$O/Frameworks/.mpvkit"
    mpvkit_link $plat "$O/Frameworks/libmpv.dylib" "$W" "$O/include" "$mkslice" $sdk "$target"
    echo "$stamp" > "$O/Frameworks/.mpvkit"
  fi

  if [ ! -f "$O/lib/libSDL2.a" ]; then echo "== SDL $slice"
    rm -rf "$W/sdl"; mkdir -p "$W/sdl"; tar -xzf "$SRC/sdl.tgz" -C "$W/sdl" --strip-components 1
    # (UIKit's scene life cycle, which an app linked against the iOS 26 or later SDK must use and SDL 2.32 does not: the
    # same change SDL3 3.4 has, in the files of SDL 2)
    patch -s -p1 -d "$W/sdl" < "$ROOT/tools/apple/sdl-uiscene.patch"
    # (the project compiles SDL_shaders_metal.metal, which needs Xcode's separate Metal Toolchain download; the shaders
    # are also kept precompiled in SDL_shaders_metal_ios.h, which the renderer uses, and the app draws with GL ES only)
    grep -v 'SDL_shaders_metal.metal in Sources' "$W/sdl/Xcode/SDL/SDL.xcodeproj/project.pbxproj" > "$W/sdl/pbx" &&
      mv "$W/sdl/pbx" "$W/sdl/Xcode/SDL/SDL.xcodeproj/project.pbxproj"
    xcodebuild -project "$W/sdl/Xcode/SDL/SDL.xcodeproj" -target "$sdltarget" -configuration Release -sdk $sdk \
      ARCHS=arm64 ONLY_ACTIVE_ARCH=NO $deploy=$MINOS SYMROOT="$W/sdl/out" CODE_SIGNING_ALLOWED=NO \
      build > "$W/sdl.log" 2>&1 || { tail -30 "$W/sdl.log"; echo "SDL did not build (all of it: $W/sdl.log)"; exit 1; }
    cp "$W/sdl/out/Release-$sdk/libSDL2.a" "$O/lib/"
    mkdir -p "$O/include/SDL2"; cp "$W/sdl/include"/*.h "$O/include/SDL2/"
  fi

  if [ ! -f "$O/lib/libssl.a" ]; then echo "== OpenSSL $slice"
    rm -rf "$W/openssl"; mkdir -p "$W/openssl"; tar -xzf "$SRC/openssl.tgz" -C "$W/openssl" --strip-components 1
    # (the generic arm64 target with this slice's own -target: OpenSSL's iossimulator one builds for x86_64 or for iOS itself)
    (cd "$W/openssl" && CC="$(xcrun -f clang) -target $target -isysroot $SYSROOT" ./Configure $configure_os no-shared no-tests no-docs no-apps no-dso no-engine \
       --prefix="$O" --libdir=lib && make -j"$JOBS" build_libs && make install_dev) > "$W/openssl.log" 2>&1 ||
      { tail -30 "$W/openssl.log"; echo "OpenSSL did not build (all of it: $W/openssl.log)"; exit 1; }
  fi

  if [ ! -f "$O/lib/libcurl.a" ]; then echo "== curl $slice"
    rm -rf "$W/curl"; mkdir -p "$W/curl"; tar -xJf "$SRC/curl.txz" -C "$W/curl" --strip-components 1
    (cd "$W/curl" && PKG_CONFIG_PATH="" PKG_CONFIG_LIBDIR="$O/lib/pkgconfig" CC="$(xcrun -f clang) -target $target -isysroot $SYSROOT" CFLAGS="-O2" \
       ./configure --host=arm64-apple-darwin --prefix="$O" --disable-shared --enable-static --with-openssl="$O" \
       --without-libpsl --without-libidn2 --without-nghttp2 --without-brotli --without-zstd --without-libssh2 \
       --disable-ldap --disable-ldaps --disable-manual --disable-docs --disable-ntlm --disable-rtsp \
       --disable-dict --disable-telnet --disable-tftp --disable-pop3 --disable-imap --disable-smtp --disable-gopher \
       --disable-mqtt --disable-smb --disable-ftp --disable-file --with-ca-bundle=/dev/null --with-ca-path=/dev/null &&
       make -j"$JOBS" && make install) > "$W/curl.log" 2>&1 ||
      { tail -30 "$W/curl.log"; echo "curl did not build (all of it: $W/curl.log)"; exit 1; }
  fi
  echo "deps in $O: SDL $SDL_V, libmpv 0.41.0 (MPVKit $MPVKIT_V), OpenSSL $OSSL_V, curl $CURL_V, $(ls "$O/Frameworks" | wc -l | tr -d ' ') dylib"
}

case "${1:-ios}" in
  ios) build_slice device; build_slice simulator;;
  tvos) build_slice tvos; build_slice tvsimulator;;
  all) build_slice device; build_slice simulator; build_slice tvos; build_slice tvsimulator;;
  *) build_slice "$1";;
esac
