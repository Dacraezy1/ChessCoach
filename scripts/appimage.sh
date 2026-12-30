#!/bin/sh
# Build the x86_64 AppImage (run from the repository root; needs wget and Qt 6 with qmake).
set -eu
V=$(sed -n 's/^#define CHESSCOACH_VERSION "\(.*\)"/\1/p' version.hpp)
T=$PWD/dist/tools
rm -rf dist/AppDir
mkdir -p "$T"
get() { [ -x "$T/$2" ] || { wget -q -O "$T/$2" "$1/$2" && chmod +x "$T/$2"; }; }
get https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1 linuxdeploy-x86_64.AppImage
get https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/1-alpha-20250213-1 linuxdeploy-plugin-qt-x86_64.AppImage
make install DESTDIR="$PWD/dist/AppDir" PREFIX=/usr
export APPIMAGE_EXTRACT_AND_RUN=1
export QMAKE="${QMAKE:-/usr/lib/qt6/bin/qmake}"
export LDAI_OUTPUT="dist/ChessCoach-$V-x86_64.AppImage"
export PATH="$T:$PATH"
"$T/linuxdeploy-x86_64.AppImage" --appdir dist/AppDir \
	-e dist/AppDir/usr/bin/chesscoach-gui -e dist/AppDir/usr/bin/chesscoach \
	-d dist/AppDir/usr/share/applications/chesscoach.desktop \
	-i dist/AppDir/usr/share/icons/hicolor/scalable/apps/chesscoach.svg \
	--plugin qt --output appimage
rm -rf dist/AppDir
