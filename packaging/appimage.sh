#!/bin/bash
# Build an AppImage of Trojita from an already compiled tree
#
# Usage: packaging/appimage.sh <build-directory> <directory-with-linuxdeploy> <output.AppImage>
#
# The build has to be configured with -DCMAKE_INSTALL_PREFIX=/usr. The second argument is a directory with executable
# linuxdeploy-x86_64.AppImage and linuxdeploy-plugin-qt-x86_64.AppImage, see https://github.com/linuxdeploy .
# The result only works on systems whose glibc is at least as new as the one on the build machine, so build on something old.
# Libraries in non-standard locations are found via LD_LIBRARY_PATH.

set -eu

if [ $# -ne 3 ]; then
    sed -n '2,10s/^# \?//p' "$0" >&2
    exit 1
fi

BUILD=$(realpath "$1")
TOOLS=$(realpath "$2")
OUTPUT=$(realpath -m "$3")

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
APPDIR=$WORK/AppDir
DESTDIR=$APPDIR cmake --install "$BUILD" > /dev/null

# The compiled-in absolute paths do not work within an AppImage, but Trojita also looks next to its own binary
find "$APPDIR/usr" -name 'trojita_plugin_*.so' -exec mv -t "$APPDIR/usr/bin" {} +
# There are no subdirectories for various architectures in there
find "$APPDIR/usr/lib/" -mindepth 2 -name 'libtrojita_plugins.so*' -exec mv -t "$APPDIR/usr/lib" {} +
if [ -d "$APPDIR/usr/share/trojita/locale" ]; then
    mv "$APPDIR/usr/share/trojita/locale" "$APPDIR/usr/bin/locale"
fi

export QMAKE=${QMAKE:-$(command -v qmake6)}
QT_PLUGINS=$("$QMAKE" -query QT_INSTALL_PLUGINS)

# These are loaded at runtime, so linuxdeploy doesn't know about them
EXTRA_ARGS=()
for plugin in "$APPDIR"/usr/bin/trojita_plugin_*.so; do
    [ -e "$plugin" ] && EXTRA_ARGS+=(--deploy-deps-only "$plugin")
done
for speller in hunspell aspell; do
    # KF6_PLUGINS can point to a Sonnet which is not installed along with Qt
    plugin=${KF6_PLUGINS:-$QT_PLUGINS/kf6}/sonnet/sonnet_$speller.so
    if [ -e "$plugin" ]; then
        install -D -t "$APPDIR/usr/plugins/kf6/sonnet" "$plugin"
        EXTRA_ARGS+=(--deploy-deps-only "$APPDIR/usr/plugins/kf6/sonnet")
    fi
done
for lib in libssl.so.3 libcrypto.so.3; do
    path=$(ldconfig -p | awk -v lib=$lib '$1 == lib { print $NF; exit }')
    [ -n "$path" ] && EXTRA_ARGS+=(--library "$path")
done
# linuxdeploy relies on this one being available everywhere, but that one might be too old for our GpgME
path=$(ldd "$APPDIR/usr/bin/trojita" | awk '$1 == "libgpg-error.so.0" { print $3 }')
[ -n "$path" ] && EXTRA_ARGS+=(--library "$path")
# Their names differ among Qt versions
EXTRA_PLATFORM_PLUGINS=$(cd "$QT_PLUGINS/platforms" && ls | grep '^libqwayland' | paste -sd ';')
if [ -n "$EXTRA_PLATFORM_PLUGINS" ]; then
    export EXTRA_PLATFORM_PLUGINS
    for dir in wayland-shell-integration wayland-decoration-client wayland-graphics-integration-client; do
        if [ -d "$QT_PLUGINS/$dir" ]; then
            mkdir -p "$APPDIR/usr/plugins"
            cp -r "$QT_PLUGINS/$dir" "$APPDIR/usr/plugins/"
            EXTRA_ARGS+=(--deploy-deps-only "$APPDIR/usr/plugins/$dir")
        fi
    done
fi

export APPIMAGE_EXTRACT_AND_RUN=1  # no need for FUSE
export NO_STRIP=1                  # the bundled strip is too old for current toolchains
export LDAI_OUTPUT=$OUTPUT OUTPUT
export PATH=$TOOLS:$PATH
export LD_LIBRARY_PATH=$APPDIR/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}  # for libtrojita_plugins.so
cd "$WORK"
"$TOOLS/linuxdeploy-x86_64.AppImage" --appdir "$APPDIR" --plugin qt "${EXTRA_ARGS[@]}" \
    --desktop-file "$APPDIR/usr/share/applications/org.kde.trojita.desktop" --output appimage
