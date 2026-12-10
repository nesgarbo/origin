#!/bin/bash
# libmpv for macOS, iOS and tvOS, from MPVKit (github.com/mpvkit/MPVKit): sourced by tools/macos/build-deps.sh and
# tools/apple/build-deps.sh. MPVKit ships static libraries (xcframeworks, one slice per platform); mpvkit_link links the
# ones of one platform into a single libmpv.dylib, so the app carries one library instead of a dozen.
# Release 1.1.0-n9.0.2, the LGPL set (not "-GPL"): mpv 0.41.0 built with -Dgpl=false, FFmpeg n9.0.2 without --enable-gpl.
# The archives (about 330 MB) are cached in MPVKIT_SRC, one copy for the three platforms: each zip holds every slice.

MPVKIT_SRC="${MPVKIT_SRC:-$IB/src}"; mkdir -p "$MPVKIT_SRC"
MPVKIT_V=1.1.0-n9.0.2
# name, repository of github.com/mpvkit, release, SHA-256 of the zip. Libmpv last; the rest in link order. This is MPVKit's
# Package.swift at its tag 1.1.0-n9.0.2 without the GPL targets (Libsmbclient and the -GPL builds); Libluajit, which
# only the macOS build of mpv needs, is MPVKIT_LIBS_MACOS.
MPVKIT_LIBS="
  Libavcodec           MPVKit             1.1.0-n9.0.2   d516e904490c711c2875dd238d7d8d9f4f46e335829cb8ee7e0e1623e952e372
  Libavdevice          MPVKit             1.1.0-n9.0.2   f29bde9d8f788337996f8b2759645a6e22e9056e4bc1e3494458193405f50a5d
  Libavformat          MPVKit             1.1.0-n9.0.2   0a840424d7a2d971687d6e96d995e21420cce1b27dae74687ff4f5f31dc36e73
  Libavfilter          MPVKit             1.1.0-n9.0.2   e764dc3b3d36abb26d6d0ae2f0c6a1de0b80a453f3ca4bf2bb6596c0f6464b19
  Libavutil            MPVKit             1.1.0-n9.0.2   0ca518d2a3eab22763310d8bcdc977494ddb3daf3dc3b73a2ed84c5eefc13f75
  Libswresample        MPVKit             1.1.0-n9.0.2   49edabb3c2e7fb97e6458f2e6a2fea66ab567b55258141e598fecfcd29cd9eeb
  Libswscale           MPVKit             1.1.0-n9.0.2   5aebc8107219d518d8e89f0af97365ff9758f91b3096a7d5c1a16e092745de39
  Libplacebo           libplacebo-build   7.360.1        2fa3d54cb81f302d6f11c7b2f509af30944381c3b11ee9d35096eb4637a6e2dd
  Libass               libass-build       0.17.5         3f4c576d2818ceb4544aa2a20e1f55846511c5e706fd19adc3ea9fd842270498
  Libfreetype          libass-build       0.17.5         496ca62488530e14b1e4624d20ee2b237c0bd675cd70c19da578a5768302d02d
  Libfribidi          libass-build       0.17.5         bc15e097b892f2f90424e4a27ba287070cc2f98a74a4da10e6d2481d15cf5ff9
  Libharfbuzz          libass-build       0.17.5         aa8e0b9ca0387dac74e3e93c86e34d11982bb013b28022d0e6966a8427a35b2e
  Libunibreak          libass-build       0.17.5         940d9833cf4477d0a260d9f2b4066125bc0ff7bbc111ac3c90e774765b77a559
  Libdav1d             libdav1d-build     1.5.3          d1a32ae6a1f0193e9f05c44c9176844af7f6d2a58cb33843f6f1b8dfd9224083
  Libuavs3d            libuavs3d-build    1.2.1-fix      bd5256081486d16c51c868d755bf70266c424b54c895269580de44ec6707f789
  Libdovi              libdovi-build      3.3.2          e693e239808350868e79c5448ef9f02e2716bc822dd8632a41a368a1eae5ca7d
  lcms2                lcms2-build        2.17.0         dc0dce0606f6ab6841a8ec5a6bd4448e2f3ef00661a050460f806c9393dc6982
  Libshaderc_combined  libshaderc-build   2025.5.0       758047b615708575b580eb960a2d083f760a29dc462d6eaa360416c946ce433b
  Libuchardet          libuchardet-build  0.0.8          ea4f548a230a755e059144657cc9e2ff563c1cdeae03974c38f8b6e1a40303fb
  Libbluray            libbluray-build    1.4.0          bc037d34e2b0b5ab7f202fb371f5fb298136cc66fdf406c2172185d06f53f18d
  gnutls               gnutls-build       3.8.11         3dbec5809339189bf9679e218c6cff387ebf8fb72745927835afc2678f5c9f4d
  hogweed              gnutls-build       3.8.11         25727c9fa67287fa0a4f4722f88bb8be669b23cd7e837e2d00870eb8a25d3f27
  nettle               gnutls-build       3.8.11         0fdf3ebf8bd7b8bc8eee837cf27261cb4c52ae520b6576a2f468656aa1691e02
  gmp                  gnutls-build       3.8.11         ad33c7a08f4cdcb9924c8f0e6d9a054dad33d7794b97667bf8b6fb2b236ae585
  Libssl               openssl-build      3.3.5          ff5ffd43d015d7285fd37e4a3145b25cbd8d2842740bd629a711c299a20e226a
  Libcrypto            openssl-build      3.3.5          593283be2a90f7fd66f6e6ed331b2f099cf403e0926fe3b4ac09a7062b793965
  MoltenVK             moltenvk-build     1.4.2          aee189c54ad7c62bf734a3dc51eb4cfad5685d1d63b0ec519ecd1b437c332418
  Libmpv               MPVKit             1.1.0-n9.0.2   1d8651bebfe467bd5408751647de692cdacb1d19ba825e11785d770bc88c3225
"
MPVKIT_LIBS_MACOS="
  Libluajit            libluajit-build    2.1.0-fix      3a171ef1627fb88260893dc452f989bd93dd8510814771ba3aff7753470d3f3e
"
mpvkit_list() { # the archives of one platform (macos, ios or tvos); Libmpv last
  printf '%s\n' "$MPVKIT_LIBS" | grep -v '^ *Libmpv '
  [ "$1" = macos ] && printf '%s\n' "$MPVKIT_LIBS_MACOS"
  printf '%s\n' "$MPVKIT_LIBS" | grep '^ *Libmpv '
  return 0
}
mpvkit_fetch() { # platform
  local n r t s f
  while read -r n r t s; do
    [ -n "$n" ] || continue
    f="$MPVKIT_SRC/mpvkit-$n.zip"
    [ -f "$f" ] || curl -fsSL --retry 5 --retry-all-errors --retry-delay 10 -o "$f" "https://github.com/mpvkit/$r/releases/download/$t/$n.xcframework.zip"
    echo "$s  $f" | shasum -a 256 -c - >/dev/null || { echo "checksum mismatch: mpvkit-$n.zip"; shasum -a 256 "$f"; exit 1; }
  done < <(mpvkit_list "$1")
  return 0
}
# One libmpv.dylib, from those archives: mpv's own objects all in (its video and audio outputs are found through tables),
# the others as far as they are used, only mpv's client API exported (so the app's own OpenSSL and the like never meet
# these), the system's libraries and frameworks left to the system. mpv's headers (client API 2.5) go to the folder
# $include/mpv.
#   mpvkit_link platform output-dylib work-folder include-folder xcframework-slice sdk clang-target
#   platform: macos, ios or tvos. Slice: macos-arm64_x86_64, ios-arm64, ios-arm64_x86_64-simulator, tvos-arm64_arm64e or
#   tvos-arm64_x86_64-simulator (the fat ones are linked as their arm64 part)
mpvkit_link() {
  local plat="$1" out="$2" W="$3" inc="$4" S="$5" sdk="$6" target="$7" n r t s f libs=() mpvlib fw
  rm -rf "$W/mpvkit"; mkdir -p "$W/mpvkit" "$inc/mpv"
  while read -r n r t s; do
    [ -n "$n" ] || continue
    unzip -q -d "$W/mpvkit/$n" "$MPVKIT_SRC/mpvkit-$n.zip"
    f="$W/mpvkit/$n/$n.xcframework/$S"
    if [ "$n" = MoltenVK ]; then f="$f/libMoltenVK.a"; else f="$f/$n.framework/$n"; fi
    [ -f "$f" ] || { echo "no $f in mpvkit-$n.zip"; exit 1; }
    if [ "$n" = Libmpv ]; then
      mpvlib="$f"; cp "$W/mpvkit/$n/$n.xcframework/$S/$n.framework/Headers/mpv"/{client,render,render_gl}.h "$inc/mpv/"
    else libs+=("$f"); fi
  done < <(mpvkit_list "$plat")
  case "$plat" in
    macos) # (mpv's macOS build has a Swift part: the system's Swift runtime, and the small compatibility libraries, which go in)
      fw="-framework AppKit -framework OpenGL -framework IOKit -L$(dirname "$(xcrun --find swiftc)")/../lib/swift/macosx -L$(xcrun --sdk $sdk --show-sdk-path)/usr/lib/swift -Wl,-rpath,/usr/lib/swift";;
    *)     fw="-framework UIKit -framework OpenGLES";;
  esac
  printf '_mpv_*\n' > "$W/mpvkit/exports.txt"
  xcrun --sdk $sdk clang -dynamiclib -arch arm64 -target "$target" -install_name @rpath/libmpv.dylib -o "$out" \
    -Wl,-force_load,"$mpvlib" "${libs[@]}" -Wl,-exported_symbols_list,"$W/mpvkit/exports.txt" -Wl,-dead_strip \
    -framework AudioToolbox -framework AVFoundation -framework CoreAudio -framework CoreVideo -framework CoreFoundation \
    -framework CoreMedia -framework Metal -framework VideoToolbox -framework QuartzCore $fw \
    -framework Foundation -framework IOSurface -framework Security -framework CoreGraphics -framework CoreText \
    -lc++ -lz -lbz2 -liconv -lexpat -lresolv -lxml2 > "$W/mpvkit-link.log" 2>&1 ||
    { tail -30 "$W/mpvkit-link.log"; echo "libmpv did not link (all of it: $W/mpvkit-link.log)"; exit 1; }
  rm -rf "$W/mpvkit"
}
