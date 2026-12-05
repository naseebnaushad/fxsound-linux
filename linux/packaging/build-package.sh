#!/bin/sh
# Build FxSound and package it for the distribution this runs on.
#
#   linux/packaging/build-package.sh deb|rpm|arch OUTDIR
#
# Run it on (or in a container of) the target distribution, with the build
# dependencies from linux/README.md installed: the binaries link against that
# distribution's libraries. JUCE 9.0.6 is taken from JUCE_DIR (default: JUCE
# next to the repository). PKG_RELEASE sets the package release (default 1).
# For arch, run as a normal user (makepkg refuses root).
set -eu
fmt=$1
mkdir -p "$2"; out=$(cd "$2" && pwd)
root=$(cd "$(dirname "$0")/../.." && pwd)
version=$(sed -n 's/.*projectType="guiapp" version="\([^"]*\)".*/\1/p' "$root/fxsound/FxSound.jucer")
release=${PKG_RELEASE:-1}
export JUCE_DIR="${JUCE_DIR:-$root/../JUCE}"
[ -d "$JUCE_DIR/modules" ] || { echo "JUCE not found at $JUCE_DIR (set JUCE_DIR)" >&2; exit 1; }
[ -n "$version" ] || { echo "no version in FxSound.jucer" >&2; exit 1; }
summary="System-wide audio enhancer and equalizer (PipeWire)"
url="https://github.com/naseebnaushad/fxsound-linux"
. /etc/os-release
distro="$ID${VERSION_ID:-}"

if [ "$fmt" = arch ]; then
	work=$(mktemp -d)
	sed -e "s|@VERSION@|$version|" -e "s|@RELEASE@|$release|" -e "s|@ROOT@|$root|" \
		"$root/linux/packaging/arch/PKGBUILD.in" > "$work/PKGBUILD"
	(cd "$work" && PKGDEST="$out" makepkg --cleanbuild --force)
	rm -rf "$work"
	exit 0
fi

# deb and rpm: build, install into a staging root, then wrap it.
cd "$root/linux"
make -j"$(nproc)"
dest=$(mktemp -d)
make install DESTDIR="$dest" PREFIX=/usr
strip --strip-unneeded "$dest/usr/lib/fxsound/FxSound" "$dest/usr/lib/fxsound/fxsound-cli"
install -Dm644 "$root/linux/README.md" "$dest/usr/share/doc/fxsound/README.md"

case $fmt in
deb)
	arch=$(dpkg --print-architecture)
	install -Dm644 "$root/LICENSE" "$dest/usr/share/doc/fxsound/copyright"
	# dpkg-shlibdeps maps the binaries' libraries to this release's packages.
	tmp=$(mktemp -d); mkdir "$tmp/debian"
	printf 'Source: fxsound\n\nPackage: fxsound\nArchitecture: any\n' > "$tmp/debian/control"
	deps=$(cd "$tmp" && dpkg-shlibdeps -O "$dest/usr/lib/fxsound/FxSound" "$dest/usr/lib/fxsound/fxsound-cli" \
		| sed -n 's/^shlibs:Depends=//p')
	rm -rf "$tmp"
	mkdir -p "$dest/DEBIAN"
	cat > "$dest/DEBIAN/control" <<EOF
Package: fxsound
Version: $version-$release~$distro
Architecture: $arch
Maintainer: naseebnaushad <150791316+naseebnaushad@users.noreply.github.com>
Installed-Size: $(du -sk "$dest/usr" | cut -f1)
Depends: $deps, libxi6
Recommends: pipewire, wireplumber
Section: sound
Priority: optional
Homepage: $url
Description: $summary
 FxSound plays all system audio through a virtual PipeWire sink, processes it
 with the FxSound DSP (bass, fidelity, ambience, surround, dynamic boost and a
 graphic equalizer) and sends it to your output device.
EOF
	dpkg-deb --root-owner-group --build "$dest" "$out/fxsound_${version}-${release}~${distro}_${arch}.deb"
	;;
rpm)
	install -Dm644 "$root/LICENSE" "$dest/usr/share/licenses/fxsound/LICENSE"
	top=$(mktemp -d)
	rpmbuild -bb --define "_topdir $top" --define "pkgroot $dest" --define "pkgversion $version" \
		--define "pkgrelease $release" --define "pkgsummary $summary" --define "pkgurl $url" \
		"$root/linux/packaging/rpm/fxsound.spec"
	find "$top/RPMS" -name '*.rpm' -exec cp {} "$out/" \;
	rm -rf "$top"
	;;
*) echo "unknown format: $fmt (deb, rpm or arch)" >&2; exit 2 ;;
esac
rm -rf "$dest"
ls -l "$out"
