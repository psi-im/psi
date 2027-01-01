#!/usr/bin/env bash
set -euo pipefail
package=$1
[[ "$package" == psi || "$package" == psi-plus ]]
(cd ppa-source && sha256sum -c SHA256SUMS.txt)
add_archive() {
    local archive=$1
    sudo add-apt-repository -y --no-update "ppa:psi-plus/$archive"
    # Resolute runners select amd64v3 for the Ubuntu archive. The PPA
    # publishes baseline amd64; restrict only its source to that index.
    mapfile -t sources < <(grep -Fl "ppa.launchpadcontent.net/psi-plus/$archive/ubuntu" /etc/apt/sources.list.d/*.sources)
    test "${#sources[@]}" = 1
    sudo sed -i '/^Architectures:/d' "${sources[0]}"
    sudo sed -i "1iArchitectures: $(dpkg --print-architecture)" "${sources[0]}"
}
add_archive libs
if [[ "$package" == psi-plus ]]; then add_archive ppa; fi
sudo apt-get -o Acquire::Retries=3 update
apt-cache policy libpqomemo-dev libiris-qt6-dev libqca3-qt6-dev libqjdns-qt6-dev
dsc="$(realpath ppa-source/"$package"/*.dsc)"
sudo apt-get build-dep -y "$dsc"
mkdir -p deb-build
dpkg-source -x "$dsc" deb-build/source
(cd deb-build/source && DEB_BUILD_OPTIONS=parallel=4 dpkg-buildpackage -b -us -uc)
sudo apt-get install -y xvfb xauth
deb="$(find deb-build -maxdepth 1 -name "${package}_*.deb" -type f)"
test -f "$deb"
if [[ "$package" == psi-plus ]]; then
    sudo apt-get install -y psi
    test -x /usr/bin/psi
fi
sudo apt-get install -y --no-remove "./$deb"
if [[ "$package" == psi-plus ]]; then
    test -x /usr/bin/psi
    iris=OFF
    if [[ -f deb-build/source/debian/bundled-iris ]]; then iris=ON; fi
    grep -Fx "BUNDLED_IRIS:BOOL=$iris" "$(find deb-build/source -maxdepth 2 -name CMakeCache.txt -print -quit)"
    if [[ -f deb-build/source/debian/enable-pqomemo ]]; then
        grep -Fx 'IRIS_ENABLE_PQOMEMO:BOOL=ON' "$(find deb-build/source -maxdepth 2 -name CMakeCache.txt -print -quit)"
    fi
    test -f /usr/share/applications/psi-plus.desktop
    test -f /usr/share/applications/psi.desktop
fi
test -x /usr/bin/"$package"
if [[ -f deb-build/source/src/psipqomemo.cpp ]]; then
    ldd "/usr/bin/$package" | tee linked-libraries
    grep -E 'libpqomemo[.]so[.]0 => /' linked-libraries
    grep -aFq 'PQ-OMEMO devices' "/usr/bin/$package"
fi
plugin_dir="/usr/lib/$(dpkg-architecture -qDEB_HOST_MULTIARCH)/$package/plugins"
test -s "$plugin_dir/libmediaplugin.so"
test -s "$plugin_dir/libotrplugin.so"
test -s "$plugin_dir/libopenpgpplugin.so"
# Verify that the host was built to search the installed directory
# and that no package-owned files remain at the old flat path.
grep -Fx "#define PSI_LIBDIR \"${plugin_dir%/plugins}\"" \
  "$(find deb-build/source -name psi_config.h -print -quit)"
dpkg-query -L "$package" > installed-files.txt
if grep -E "^/usr/lib/${package//+/[+]}/plugins(/|$)" installed-files.txt; then
  echo "Unexpected non-multiarch Psi plugin installation" >&2
  exit 1
fi
test -n "$(find /usr/share/"$package"/translations -name '*.qm' -print -quit)"
home="$(mktemp -d)"
env HOME="$home" XDG_CONFIG_HOME="$home/config" XDG_DATA_HOME="$home/data" \
  XDG_CACHE_HOME="$home/cache" QT_QPA_PLATFORM=xcb \
  xvfb-run -a timeout 30s /usr/bin/"$package" --version 2>&1 | tee version.txt
tag="$(jq -er '.packages[0].tag' ppa-source/manifest.json)"
grep -F "$tag" version.txt
touch ppa-source/preflight.ok
