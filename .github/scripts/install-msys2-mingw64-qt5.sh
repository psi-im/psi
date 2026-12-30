#!/usr/bin/env bash
# Restore legacy MinGW packages removed from MSYS2's sync database.
# Keep the legacy Windows 7 CI profile working without migrating it to UCRT64.
set -euo pipefail

package_dir="$(mktemp -d)"
trap 'rm -rf "$package_dir"' EXIT

if [[ $MSYSTEM == MINGW32 ]]; then
  base_url="https://repo.msys2.org/mingw/mingw32"
  mapfile -t packages < <(awk '{print $2}' .github/scripts/mingw32-qt5.sha256)
  cp .github/scripts/mingw32-qt5.sha256 "$package_dir/SHA256SUMS"
  # These dependencies were resolved from the live repository in run
  # 52600036732. Restore them with the same mandatory signature checks.
  # The sqlite package provides sqlite3.
  packages+=(
    "mingw-w64-i686-expat-2.11.0-1-any.pkg.tar.zst"
    "mingw-w64-i686-libffi-3.8.3-1-any.pkg.tar.zst"
    "mingw-w64-i686-libsystre-1.0.2-3-any.pkg.tar.zst"
    "mingw-w64-i686-libtre-0.9.0-2-any.pkg.tar.zst"
    "mingw-w64-i686-mpdecimal-4.0.1-3-any.pkg.tar.zst"
    "mingw-w64-i686-ncurses-6.6-5-any.pkg.tar.zst"
    "mingw-w64-i686-pcre2-10.50-2-any.pkg.tar.zst"
    "mingw-w64-i686-python-packaging-26.4-2-any.pkg.tar.zst"
    "mingw-w64-i686-sqlite-3.55.0-1-any.pkg.tar.zst"
    "mingw-w64-i686-tcl-8.6.18-1-any.pkg.tar.zst"
    "mingw-w64-i686-tk-8.6.18-1-any.pkg.tar.zst"
    "mingw-w64-i686-wineditline-2.208-1-any.pkg.tar.zst"
    "mingw-w64-i686-xz-5.8.5-1-any.pkg.tar.zst"
  )
else
  base_url="https://repo.msys2.org/mingw/mingw64"
  packages=(
    # Qt 5 base dependencies removed from the MINGW64 sync database.
    "mingw-w64-x86_64-dbus-1.16.6-1-any.pkg.tar.zst"
    "mingw-w64-x86_64-double-conversion-3.4.0-1-any.pkg.tar.zst"
    "mingw-w64-x86_64-md4c-0.6.0-1-any.pkg.tar.zst"
    # Restore the Qt font and image libraries together. FreeType and
    # HarfBuzz depend on each other in the last working MINGW64 package set.
    "mingw-w64-x86_64-fontconfig-2.18.4-1-any.pkg.tar.zst"
    "mingw-w64-x86_64-freetype-2.15.0-1-any.pkg.tar.zst"
    "mingw-w64-x86_64-glib2-2.90.3-2-any.pkg.tar.zst"
    "mingw-w64-x86_64-graphite2-1.3.15-1-any.pkg.tar.zst"
    "mingw-w64-x86_64-harfbuzz-15.2.0-3-any.pkg.tar.zst"
    "mingw-w64-x86_64-icu-79.1-1-any.pkg.tar.zst"
    "mingw-w64-x86_64-libjpeg-turbo-3.2.2-1-any.pkg.tar.zst"
    "mingw-w64-x86_64-libpng-1.6.59-2-any.pkg.tar.zst"
    "mingw-w64-x86_64-qt5-base-5.15.19+kde+r96-4-any.pkg.tar.zst"
    "mingw-w64-x86_64-libomemo-c-0.5.1-1-any.pkg.tar.zst"
    # The last MINGW64 protobuf-c build and its matching protobuf/Abseil ABI.
    "mingw-w64-x86_64-protobuf-c-1.5.2-11-any.pkg.tar.zst"
    "mingw-w64-x86_64-protobuf-36.2-2-any.pkg.tar.zst"
    "mingw-w64-x86_64-abseil-cpp-20260817.0-1-any.pkg.tar.zst"
    "mingw-w64-x86_64-qt5-multimedia-5.15.19-1-any.pkg.tar.zst"
    "mingw-w64-x86_64-qt5-tools-5.15.19-2-any.pkg.tar.zst"
    "mingw-w64-x86_64-qt5-winextras-5.15.19-1-any.pkg.tar.zst"
    "mingw-w64-x86_64-qt5-svg-5.15.19+kde+r5-1-any.pkg.tar.zst"
    "mingw-w64-x86_64-usrsctp-0.9.5.0-3-any.pkg.tar.zst"
    "mingw-w64-x86_64-hunspell-1.7.6-1-any.pkg.tar.zst"
    "mingw-w64-x86_64-minizip-1.4-3-any.pkg.tar.zst"
  )
  # An image can restore additional signed packages in the same transaction.
  packages+=("$@")
  cat > "$package_dir/SHA256SUMS" <<'SHA256'
18b8ea0a316d9efe2dcfe15b13c51275b743d97a3b8a293085fdfe0d7129cc6b  mingw-w64-x86_64-minizip-1.4-3-any.pkg.tar.zst
18141c05175522df437224cdf56df0673161426931a66779c2cf6506731427c4  mingw-w64-x86_64-qt5-multimedia-5.15.19-1-any.pkg.tar.zst
a96e2a38efe9ecba3ef9164b21bfc758c9b7dc0db7de061002f61398e0d00b95  mingw-w64-x86_64-qt5-tools-5.15.19-2-any.pkg.tar.zst
55c62783072575ffbbdedc40573c12de2b1317a1583d4f3c4672ef4dcd3b70f8  mingw-w64-x86_64-qt5-winextras-5.15.19-1-any.pkg.tar.zst
7e7859ddd92ce65ad38c8ea2ab2917d33a211ce2cff43207f7cadc15c99a2d3e  mingw-w64-x86_64-qt5-svg-5.15.19+kde+r5-1-any.pkg.tar.zst
SHA256
fi
local_paths=()
downloads=()
for package in "${packages[@]}"; do
  # Restore each archive and its detached signature in a single curl invocation.
  for file in "$package" "$package.sig"; do
    downloads+=("$base_url/$file" --output "$package_dir/$file")
  done
  local_paths+=("$package_dir/$package")
done
curl --parallel --parallel-max 4 --fail-early --fail --location --show-error --silent --retry 3 "${downloads[@]}"

(
  cd "$package_dir"
  sha256sum --check SHA256SUMS
)
# The default LocalFileSigLevel can allow unsigned packages. Enforce a
# trusted signature for every restored archive without modifying system
# pacman.conf or using pacman-key (which requires elevated permissions).
awk '
  /^\[options\]/ {
    print
    print "LocalFileSigLevel = Required TrustedOnly"
    in_options = 1
    next
  }
  /^\[/ { in_options = 0 }
  in_options && /^[[:space:]]*#?[[:space:]]*LocalFileSigLevel[[:space:]]*=/ { next }
  { print }
' /etc/pacman.conf > "$package_dir/pacman.conf"
pacman --config "$package_dir/pacman.conf" --noconfirm -U --needed "${local_paths[@]}"

if [[ $MSYSTEM == MINGW32 ]]; then
  (cd "$package_dir" && sha256sum *.pkg.tar.zst)
fi

# pacman --noconfirm can skip packages whose dependencies are missing.
# Require all requested archives to be installed with their exact versions.
for archive in "${local_paths[@]}"; do
  read -r name version < <(pacman -Qp "$archive")
  test "$(pacman -Q "$name")" = "$name $version"
done

if [[ $MSYSTEM == MINGW32 ]]; then
  # ICU 76 uses the pre-GCC 16 std::call_once TLS exports. Check the Qt
  # loader and host tools before building either QCA or the application.
  [[ $(gcc -dumpmachine) == i686-w64-mingw32 ]]
  qmake -query QT_VERSION
  cmake --version
  ccache --version
  ninja --version
  printf "int main() { return 0; }\n" | g++ -x c++ - -o "$package_dir/check.exe"
  "$package_dir/check.exe"
  python -c "import zlib"
fi
