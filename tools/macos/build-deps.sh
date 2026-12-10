#!/bin/bash
# The libraries the macOS build uses, prebuilt for macOS 12 and later (Homebrew's are built for the Mac they are
# installed on, so an app carrying them would not open on an older macOS):
#   SDL2.framework: SDL's own release (universal; the app is linked against it and carries it in Contents/Frameworks)
#   libmpv.dylib: libmpv with its FFmpeg, libass and the rest linked into one dynamic library, loaded at run time by
#   video_apple.c. The source is MPVKit (github.com/mpvkit/MPVKit, the LGPL set: mpv 0.41.0, FFmpeg n9.0.2), the same one
#   the iOS and tvOS builds use (tools/apple/mpvkit.sh, which says what is in it and links it)
#   mpv's headers, from MPVKit's Libmpv, for building only
#   OpenSSL 3.5 (static, for macOS 12), which tools/build-engine.sh mac links into the torrent engine
# Output: $MB/{Frameworks,include/mpv,openssl}. Sources are pinned and checked.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/../paths.sh"
SRC="$MB/src"; O="$MB"; mkdir -p "$SRC" "$O/Frameworks" "$O/include/mpv"
source "$(dirname "${BASH_SOURCE[0]}")/../apple/mpvkit.sh"   # (its archives are kept in $MPVKIT_SRC, with the iOS and tvOS ones)
fetch() { # url sha256 file
  [ -f "$SRC/$3" ] || curl -fsSL --retry 5 --retry-all-errors --retry-delay 10 -o "$SRC/$3" "$1"
  echo "$2  $SRC/$3" | shasum -a 256 -c - >/dev/null || { echo "checksum mismatch: $3"; shasum -a 256 "$SRC/$3"; exit 1; }
}
SDL_V=2.32.10; OSSL_V=3.5.9; MINOS=12.0
fetch https://github.com/libsdl-org/SDL/releases/download/release-$SDL_V/SDL2-$SDL_V.dmg 4a7ac31640d70214e848f994be8a12849c0f97918a7e6c2e27a40036166d1a7f sdl2.dmg
fetch https://github.com/openssl/openssl/releases/download/openssl-$OSSL_V/openssl-$OSSL_V.tar.gz 603f5602e2eef00d77fbd429d34dcd5822bb301757a1bc9cdb24c670f1eb859a openssl.tgz

M="$SRC/mnt"; mkdir -p "$M"
hdiutil attach -nobrowse -readonly -mountpoint "$M" "$SRC/sdl2.dmg" >/dev/null
rm -rf "$O/Frameworks/SDL2.framework"; cp -R "$M/SDL2.framework" "$O/Frameworks/"
hdiutil detach "$M" >/dev/null
# (linked again when the pinned list changes, not at every run; media-kit's loose dylibs, which an older run left, go)
stamp="$(mpvkit_list macos | shasum -a 256 | cut -c1-16)"
if [ ! -f "$O/Frameworks/libmpv.dylib" ] || [ "$(cat "$O/Frameworks/.mpvkit" 2>/dev/null)" != "$stamp" ]; then echo "== libmpv macOS"
  mpvkit_fetch macos
  rm -f "$O"/Frameworks/*.dylib "$O/Frameworks/.mpvkit"
  mpvkit_link macos "$O/Frameworks/libmpv.dylib" "$SRC/work" "$O/include" macos-arm64_x86_64 macosx "arm64-apple-macos$MINOS"
  echo "$stamp" > "$O/Frameworks/.mpvkit"
fi
if [ ! -f "$O/openssl/lib/libssl.a" ]; then   # (a few minutes; kept once built)
  rm -rf "$SRC/openssl"; mkdir -p "$SRC/openssl"; tar -xzf "$SRC/openssl.tgz" -C "$SRC/openssl" --strip-components 1
  (cd "$SRC/openssl" && ./Configure darwin64-arm64-cc no-shared no-tests no-docs -mmacosx-version-min=$MINOS \
     --prefix="$O/openssl" --libdir=lib && make -j"$JOBS" && make install_sw) > "$SRC/openssl.log" 2>&1 ||
    { tail -30 "$SRC/openssl.log"; echo "OpenSSL did not build (all of it: $SRC/openssl.log)"; exit 1; }
fi
echo "deps in $O: SDL $SDL_V, libmpv 0.41.0 (MPVKit $MPVKIT_V), OpenSSL $OSSL_V, $(ls "$O/Frameworks" | wc -l | tr -d ' ') items, $(du -sh "$O/Frameworks" | cut -f1)"
