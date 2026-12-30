#!/bin/sh
# usage: scripts/package.sh deb|tar|rpm|arch   (run from the repository root; output in dist/)
set -eu
V=$(sed -n 's/^#define CHESSCOACH_VERSION "\(.*\)"/\1/p' version.hpp)
[ -n "$V" ] || { echo "cannot read the version from version.hpp" >&2; exit 1; }
ARCH=$(uname -m)
TOP=$PWD
ROOT=$TOP/dist/root
rm -rf "$ROOT"
mkdir -p dist

case "${1:-}" in
deb)
	make install DESTDIR="$ROOT" PREFIX=/usr
	DEBARCH=$(dpkg --print-architecture)
	# let dpkg work out the library dependencies of the binaries actually built
	mkdir -p dist/shlibs/debian
	printf 'Source: chesscoach\n\nPackage: chesscoach\nArchitecture: any\n' > dist/shlibs/debian/control
	DEPS=$(cd dist/shlibs && dpkg-shlibdeps -O "$ROOT/usr/bin/chesscoach-gui" "$ROOT/usr/bin/chesscoach" | sed -n 's/^shlibs:Depends=//p')
	[ -n "$DEPS" ] || { echo "dpkg-shlibdeps found no dependencies" >&2; exit 1; }
	mkdir "$ROOT/DEBIAN"
	cat > "$ROOT/DEBIAN/control" <<CTL
Package: chesscoach
Version: $V
Architecture: $DEBARCH
Maintainer: Dacraezy1 <Dacraezy1@users.noreply.github.com>
Section: games
Priority: optional
Depends: $DEPS
Recommends: stockfish
Homepage: https://github.com/Dacraezy1/ChessCoach
Description: Chess coach that explains your mistakes
 Qt 6 application and terminal tool that uses Stockfish to review games,
 explain mistakes and train tactics, openings and endgames.
CTL
	dpkg-deb --root-owner-group --build "$ROOT" "dist/chesscoach_${V}_${DEBARCH}.deb"
	;;
tar)
	make install DESTDIR="$ROOT" PREFIX=/usr
	NAME=chesscoach-$V-linux-$ARCH
	rm -rf "dist/$NAME"
	mv "$ROOT/usr" "dist/$NAME"
	cp README.md CHANGELOG.md LICENSE "dist/$NAME/"
	tar -C dist -czf "dist/$NAME.tar.gz" "$NAME"
	rm -rf "dist/$NAME"
	;;
rpm)
	cat > dist/cc.spec <<SPEC
%global debug_package %{nil}
Name: chesscoach
Version: $V
Release: 1
Summary: Chess coach that explains your mistakes
License: GPL-3.0-only
URL: https://github.com/Dacraezy1/ChessCoach
Recommends: stockfish
%description
Qt 6 chess coach that uses Stockfish to explain mistakes and train.
%install
make -C $TOP install DESTDIR=%{buildroot} PREFIX=/usr
%files
%{_bindir}/chesscoach
%{_bindir}/chesscoach-gui
%{_datadir}/applications/chesscoach.desktop
%{_datadir}/icons/hicolor/scalable/apps/chesscoach.svg
%license %{_datadir}/licenses/chesscoach/LICENSE
SPEC
	rpmbuild -bb --define "_topdir $TOP/dist/rpm" dist/cc.spec
	cp dist/rpm/RPMS/*/*.rpm dist/
	;;
arch)
	# build with packaging/arch/PKGBUILD from a snapshot of this checkout (run as a normal user)
	W=$TOP/dist/arch
	rm -rf "$W"
	mkdir -p "$W/chesscoach-$V"
	tar --exclude=./dist --exclude=./.git --exclude=./tests/bin --exclude=./chesscoach --exclude=./chesscoach-gui -cf - . | tar -C "$W/chesscoach-$V" -xf -
	tar -C "$W" -czf "$W/chesscoach-$V.tar.gz" "chesscoach-$V"
	rm -rf "$W/chesscoach-$V"
	sed "s/^pkgver=.*/pkgver=$V/" packaging/arch/PKGBUILD > "$W/PKGBUILD"
	(cd "$W" && PKGEXT=.pkg.tar.zst makepkg --force ${MAKEPKG_FLAGS:---syncdeps})
	cp "$W"/*.pkg.tar.zst dist/
	;;
*)
	echo "usage: $0 deb|tar|rpm|arch" >&2
	exit 1
	;;
esac
