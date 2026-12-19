#!/usr/bin/env bash
set -euo pipefail

# Only called after the shared all-in-one build and installed-app smoke test.
: "${VERSION:?}" "${TAG_REF:?}" "${GITHUB_SHA:?}" "${GITHUB_REPOSITORY:?}" "${RUNNER_TEMP:?}"
cmake "-DPSI_RELEASE_VERSION=$VERSION" -P cmake/modules/psi-release-version.cmake
[[ "$GITHUB_REF" == refs/heads/master ]]
cd "$1"

archive="psi-$VERSION-win10-x64.zip"
installer="psi-$VERSION-win10-x64-setup.exe"
legacy_archive="psi-$VERSION-win10-x64-basic.zip"
legacy_installer="psi-$VERSION-win10-x64-basic-setup.exe"
assets=("$archive" "$installer" SHA256SUMS.txt)
for file in "$archive" "$installer"; do test -s "$file"; done

# Never publish an artifact from a different source revision or version.
python3 - "$archive" "$VERSION" "$GITHUB_SHA" <<'PY'
import sys
import zipfile

archive, version, revision = sys.argv[1:]
with zipfile.ZipFile(archive) as package:
    prefix = f"Psi/versions/{version}/Psi/bin/"
    all_names = set(package.namelist())
    if not {"Psi/PsiLauncher.exe", "Psi/current.version"} <= all_names:
        raise SystemExit("Missing Windows launcher/pointer")
    if package.read("Psi/current.version").decode("ascii").strip() != version:
        raise SystemExit("Incorrect Windows install identity")
    names = {name[len(prefix):]: name for name in all_names if name.startswith(prefix)}
    for required in ("BUILD-INFO.txt", "psi.exe", "PsiUpdater.exe", "Qt6Core.dll",
                     "PLUGINS-MANIFEST.json", "PSIMEDIA-SOURCE.json",
                     "gstreamer-runtime.txt"):
        if required not in names:
            raise SystemExit(f"Missing package member: {required}")
    info = package.read(names["BUILD-INFO.txt"]).decode("utf-8-sig").splitlines()
    for required in (f"Psi version: {version}", f"Psi revision: {revision}",
                     "Chat rendering: Native"):
        if required not in info:
            raise SystemExit(f"Incorrect package provenance: {required}")
PY
sha256sum "$archive" "$installer" > SHA256SUMS.txt
sha256sum --check SHA256SUMS.txt

check_tag() {
    test "$(gh api "repos/$GITHUB_REPOSITORY/git/ref/tags/$VERSION" --jq '.object.sha')" = "$TAG_REF"
}
release_json() {
    gh api "repos/$GITHUB_REPOSITORY/releases/tags/$VERSION" > "$1"
    jq -e '.draft == false' "$1" >/dev/null
}
asset_digest() {
    jq -r --arg name "$1" '.assets[] | select(.name == $name) | .digest // "unknown"' "$2"
}
local_digest() {
    printf 'sha256:%s\n' "$(sha256sum "$1" | cut -d' ' -f1)"
}
other_assets() {
    jq -S --arg zip "$archive" --arg exe "$installer" --arg oldzip "$legacy_archive" --arg oldexe "$legacy_installer" '
        [.assets[] | select(.name != $zip and .name != $exe and .name != $oldzip and
            .name != $oldexe and .name != "SHA256SUMS.txt") | {id,name,digest}] | sort_by(.name)' "$1"
}

before="$RUNNER_TEMP/windows-release-before.json"
after="$RUNNER_TEMP/windows-release-after.json"
check_tag
release_json "$before"

# Preflight every change before uploading anything. A legacy filename is
# also an existing Windows asset and requires explicit replacement consent.
for file in "${assets[@]}"; do
    old=$(asset_digest "$file" "$before")
    [[ -z "$old" || "$old" == "$(local_digest "$file")" ]] && continue
    [[ "$REPLACE" == true ]]
done
for file in "$legacy_archive" "$legacy_installer"; do
    [[ -z "$(asset_digest "$file" "$before")" || "$REPLACE" == true ]]
done

# Upload new names first; remove obsolete aliases only after all new assets
# and their Windows checksum file have been verified.
for file in "${assets[@]}"; do
    old=$(asset_digest "$file" "$before")
    [[ "$old" == "$(local_digest "$file")" ]] && continue
    if [[ -n "$old" ]]; then
        gh release upload "$VERSION" "$file" -R "$GITHUB_REPOSITORY" --clobber
    else
        gh release upload "$VERSION" "$file" -R "$GITHUB_REPOSITORY"
    fi
done
release_json "$after"
for file in "${assets[@]}"; do
    test "$(asset_digest "$file" "$after")" = "$(local_digest "$file")"
done
for file in "$legacy_archive" "$legacy_installer"; do
    if [[ -n "$(asset_digest "$file" "$after")" ]]; then
        [[ "$REPLACE" == true ]]
        gh release delete-asset "$VERSION" "$file" -R "$GITHUB_REPOSITORY" --yes
    fi
done
release_json "$after"
for file in "${assets[@]}"; do
    test "$(asset_digest "$file" "$after")" = "$(local_digest "$file")"
done
for file in "$legacy_archive" "$legacy_installer"; do
    test -z "$(asset_digest "$file" "$after")"
done
diff -u <(other_assets "$before") <(other_assets "$after")
check_tag
echo "Windows package source: $GITHUB_SHA; unchanged release tag ref: $TAG_REF"
