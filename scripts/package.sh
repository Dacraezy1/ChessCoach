#!/bin/sh
# usage: scripts/package.sh deb|tar|rpm   (output in dist/)
set -e
V=${VERSION:-2.3.0}
ROOT=$PWD/dist/root
rm -rf "$ROOT"; mkdir -p dist
if [ "$1" = rpm ]; then
	cat > dist/cc.spec <<SPEC
%global debug_package %{nil}
Name: chesscoach
Version: $V
Release: 1
Summary: Chess coach that explains your mistakes
License: GPL-3.0-only
Recommends: stockfish
%description
Qt6 chess coach using Stockfish.
%install
make -C $PWD install DESTDIR=%{buildroot} PREFIX=/usr
%files
/usr/*
SPEC
	rpmbuild -bb $RPMFLAGS --define "_topdir $PWD/dist/rpm" dist/cc.spec
	cp dist/rpm/RPMS/*/*.rpm dist/
	exit
fi
make install DESTDIR="$ROOT" PREFIX=/usr
if [ "$1" = deb ]; then
	mkdir "$ROOT/DEBIAN"
	cat > "$ROOT/DEBIAN/control" <<CTL
Package: chesscoach
Version: $V
Architecture: amd64
Maintainer: Dacraezy1
Depends: libc6, libstdc++6, libqt6widgets6, libqt6network6
Recommends: stockfish
Description: Chess coach that explains your mistakes
CTL
	dpkg-deb --root-owner-group --build "$ROOT" "dist/chesscoach_${V}_amd64.deb"
else
	tar -C "$ROOT" -czf "dist/chesscoach-$V-linux-x86_64.tar.gz" usr
	tar -C "$ROOT" --zstd -cf "dist/chesscoach-$V-linux-x86_64.tar.zst" usr
fi
