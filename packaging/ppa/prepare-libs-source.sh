#!/usr/bin/env bash
# Prepare unsigned, reproducible upstream tarballs and Debian source uploads.
# Keep the signing key and Launchpad credentials outside this process.
set -euo pipefail
if [[ $# != 5 ]]; then
    echo "Usage: $0 IRIS_TAG IRIS_COMMIT SERIES DEBIAN_REVISION OUTPUT_DIRECTORY" >&2
    exit 2
fi
iris_tag=$1
iris_commit=$2
series=$3
revision=$4
output=$(realpath -m "$5")
[[ "$iris_tag" =~ ^v1\.[0-9]+\.[0-9]+$ ]]
[[ "$iris_commit" =~ ^[0-9a-f]{40}$ ]]
[[ "$series" == noble || "$series" == resolute ]]
[[ "$revision" =~ ^[0-9][a-zA-Z0-9.+~]*$ ]]
mkdir -p "$output"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

checkout() {
    local component=$1 tag=$2 commit=$3
    [[ "$tag" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ && "$commit" =~ ^[0-9a-f]{40}$ ]]
    git clone --quiet --depth 1 --branch "$tag" "https://github.com/psi-im/$component.git" "$work/$component"
    test "$(git -C "$work/$component" rev-parse HEAD)" = "$commit"
    test "$(git -C "$work/$component" rev-parse "refs/tags/$tag^{commit}")" = "$commit"
}

checkout iris "$iris_tag" "$iris_commit"
lock="$work/iris/dependencies.lock.json"
for component in jdns qca; do
    tag=$(jq -er --arg name "$component" '.[$name].tag' "$lock")
    commit=$(jq -er --arg name "$component" '.[$name].commit' "$lock")
    checkout "$component" "$tag" "$commit"
done

for component in jdns qca iris; do
    case "$component" in
        jdns) package=libjdns ;;
        qca) package=qca3 ;;
        iris) package=iris ;;
    esac
    tag=$(git -C "$work/$component" describe --exact-match --tags --match 'v[0-9]*')
    version=${tag#v}
    dest="$output/$component"
    mkdir "$dest"
    (cd "$work/$component" && debian/prepare-source "$tag" "$series" "$revision" "$dest")
    dsc="$dest/${package}_${version}-${revision}.dsc"
    changes="$dest/${package}_${version}-${revision}_source.changes"
    test -s "$dsc"
    test -s "$changes"
    test -s "$dest/${package}_${version}.orig.tar.gz"
    extracted="$work/extracted-$component"
    dpkg-source -x "$dsc" "$extracted"
    test "$(dpkg-parsechangelog -l "$extracted/debian/changelog" -S Source)" = "$package"
    test "$(dpkg-parsechangelog -l "$extracted/debian/changelog" -S Version)" = "$version-$revision"
    test "$(dpkg-parsechangelog -l "$extracted/debian/changelog" -S Distribution)" = "$series"
    test -x "$extracted/debian/rules"
    test ! -e "$extracted/.git"
done
(cd "$output" && find jdns qca iris -type f -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS.txt)
printf 'Unsigned source packages prepared in %s\n' "$output"
