#!/usr/bin/env bash
# Package the immutable, already published all-in-one release asset.
set -euo pipefail
[[ $# == 5 ]] || { echo "Usage: $0 TAG COMMIT SERIES REVISION OUTPUT_DIRECTORY" >&2; exit 2; }
tag=$1
commit=$2
series=$3
revision=$4
output=$(realpath -m "$5")
recipe=$(cd -- "$(dirname -- "$0")/psi/debian" && pwd)
[[ "$tag" =~ ^([0-9]+\.[0-9]+(\.[0-9]+)?|1\.6_(b|rc)[1-9][0-9]*)$ ]]
case "$series" in
    noble) suffix=ubuntu24.04.1 ;;
    resolute) suffix=ubuntu26.04.1 ;;
    *) exit 2 ;;
esac
[[ "$revision" =~ ^[1-9][0-9]*$ ]]
[[ -z "$commit" || "$commit" =~ ^[0-9a-f]{40}$ ]]
upstream=${tag/_/\~}
version="$upstream-$revision~$suffix"
mkdir -p "$output"
test ! -e "$output/manifest.json"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
asset="psi-$tag-all-in-one.tar.xz"
gh api "repos/psi-im/psi/releases/tags/$tag" | jq -e --arg tag "$tag" '
    .tag_name == $tag and .draft == false and .published_at != null
' >/dev/null
actual=$(git ls-remote https://github.com/psi-im/psi.git "refs/tags/$tag" "refs/tags/$tag^{}" | tail -n1 | cut -f1)
[[ "$actual" =~ ^[0-9a-f]{40}$ ]]
[[ -z "$commit" || "$commit" == "$actual" ]]
gh release download "$tag" -R psi-im/psi -p "$asset" -p SHA256SUMS-source.txt -D "$work"
# Accept exactly the checksum record for the selected release asset.
(cd "$work" && awk -v name="$asset" 'NF == 2 && $2 == name {print}' SHA256SUMS-source.txt > selected.sha256 &&
    test "$(wc -l < selected.sha256)" = 1 && sha256sum -c selected.sha256)
orig="psi_${upstream}.orig.tar.xz"
mv "$work/$asset" "$work/$orig"
# Preserve the published archive byte for byte across Ubuntu series and revisions.
tar -xJf "$work/$orig" -C "$work"
src="$work/psi-$tag-all-in-one"
test "$(cat "$src/.archive-version")" = "$tag"
jq -e --arg version "$tag" --arg sha "$actual" '
    .version == $version and .revisions["."] == $sha
' "$src/SOURCE-MANIFEST.json" >/dev/null
test ! -e "$src/debian"
iris_sha=$(jq -er '.revisions.iris' "$src/SOURCE-MANIFEST.json")
[[ "$iris_sha" =~ ^[0-9a-f]{40}$ ]]
# Match the exact released Iris commit, not the API minimum in Psi's lock.
mapfile -t tags < <(git ls-remote --tags https://github.com/psi-im/iris.git |
    awk -v sha="$iris_sha" '$1 == sha && $2 ~ /^refs\/tags\/v[0-9]+\.[0-9]+\.[0-9]+(\^\{\})?$/ {
        sub(/^refs\/tags\//, "", $2); sub(/\^\{\}$/, "", $2); print $2
    }' | sort -u)
test "${#tags[@]}" = 1
iris_tag=${tags[0]}
gh api "repos/psi-im/iris/releases/tags/$iris_tag" | jq -e '
    .draft == false and .prerelease == false and .published_at != null
' >/dev/null
qca_tag=$(jq -er '.qca.tag' "$src/iris/dependencies.lock.json")
jdns_tag=$(jq -er '.jdns.tag' "$src/iris/dependencies.lock.json")
for dep in "$qca_tag" "$jdns_tag"; do [[ "$dep" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]]; done
cp -a "$recipe" "$src/debian"
sed -i -e "s/@IRIS@/${iris_tag#v}/g" -e "s/@QCA@/${qca_tag#v}/g" \
    -e "s/@JDNS@/${jdns_tag#v}/g" "$src/debian/control"
printf '\n' >> "$src/debian/copyright"
cat "$src/COPYING" >> "$src/debian/copyright"
chmod +x "$src/debian/rules"
cat > "$src/debian/changelog" <<EOF
psi ($version) $series; urgency=medium

  * Package upstream Psi $tag from the published all-in-one archive.

 -- Psi maintainers <rion4ik@gmail.com>  $(date -Ru)
EOF
(cd "$src" && dpkg-buildpackage -S -sa -us -uc -d)
dest="$output/psi"
mkdir "$dest"
cp "$work/$orig" "$work/psi_${version}.dsc" \
    "$work/psi_${version}.debian.tar.xz" "$work/psi_${version}_source.changes" \
    "$work/psi_${version}_source.buildinfo" "$dest/"
dpkg-source -x "$dest/psi_${version}.dsc" "$work/extracted"
test "$(dpkg-parsechangelog -l "$work/extracted/debian/changelog" -S Version)" = "$version"
test "$(dpkg-parsechangelog -l "$work/extracted/debian/changelog" -S Distribution)" = "$series"
test "$(cat "$work/extracted/.archive-version")" = "$tag"
test -x "$work/extracted/debian/rules"
jq -n --arg series "$series" --arg tag "$tag" --arg commit "$actual" \
    --arg upstream "$upstream" --arg version "$version" \
    --arg changes "psi/psi_${version}_source.changes" \
    --arg iris "${iris_tag#v}" --arg qca "${qca_tag#v}" --arg jdns "${jdns_tag#v}" \
    '{series:$series,component:"psi",dependencies:{iris:$iris,qca:$qca,jdns:$jdns},packages:[{component:"psi",source:"psi",tag:$tag,commit:$commit,upstream:$upstream,version:$version,changes:$changes}]}' \
    > "$output/manifest.json"
(cd "$output" && find psi manifest.json -type f -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS.txt)
