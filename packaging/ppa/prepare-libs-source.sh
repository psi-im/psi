#!/usr/bin/env bash
# Prepare only released sources; no signing credentials are available here.
set -euo pipefail
if [[ $# != 6 ]]; then
    echo "Usage: $0 COMPONENT TAG COMMIT SERIES REVISION OUTPUT_DIRECTORY" >&2
    exit 2
fi
component=$1
tag=$2
commit=$3
series=$4
revision=$5
output=$(realpath -m "$6")
[[ "$component" == jdns || "$component" == qca || "$component" == iris ]]
[[ "$series" == noble || "$series" == resolute ]]
[[ "$revision" =~ ^[1-9][0-9]*~ubuntu(24|26)\.04\.1$ ]]
[[ -z "$commit" || "$commit" =~ ^[0-9a-f]{40}$ ]]
mkdir -p "$output"
test ! -e "$output/manifest.json"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

checkout() {
    local name=$1 ref=$2 expected=$3 major=3
    [[ "$name" == iris ]] && major=1
    if [[ -z "$ref" ]]; then
        ref=$(gh api "repos/psi-im/$name/releases/latest" --jq .tag_name)
    fi
    [[ "$ref" =~ ^v${major}\.[0-9]+\.[0-9]+$ ]]
    [[ -z "$expected" || "$expected" =~ ^[0-9a-f]{40}$ ]]
    gh api "repos/psi-im/$name/releases/tags/$ref" | jq -e --arg ref "$ref" '
        .tag_name == $ref and .draft == false and .prerelease == false and .published_at != null
    ' >/dev/null
    git clone --quiet --depth 1 --branch "$ref" "https://github.com/psi-im/$name.git" "$work/$name"
    local actual
    actual=$(git -C "$work/$name" rev-parse "refs/tags/$ref^{commit}")
    test "$(git -C "$work/$name" rev-parse HEAD)" = "$actual"
    if [[ -n "$expected" ]]; then
        test "$actual" = "$expected"
    fi
    printf '%s\n' "$ref" > "$work/$name.tag"
    printf '%s\n' "$actual" > "$work/$name.commit"
}

checkout "$component" "$tag" "$commit"
components=("$component")
if [[ "$component" == iris ]]; then
    lock="$work/iris/dependencies.lock.json"
    for name in jdns qca; do
        ref=$(jq -er --arg name "$name" '.[$name].tag' "$lock")
        sha=$(jq -er --arg name "$name" '.[$name].commit' "$lock")
        [[ "$sha" =~ ^[0-9a-f]{40}$ && -n "$ref" ]]
        checkout "$name" "$ref" "$sha"
    done
    components=(jdns qca iris)
fi

manifest='[]'
for name in "${components[@]}"; do
    case "$name" in
        jdns) package=libjdns ;;
        qca) package=qca3 ;;
        iris) package=iris ;;
    esac
    ref=$(cat "$work/$name.tag")
    sha=$(cat "$work/$name.commit")
    upstream=${ref#v}
    package_revision=$revision
    if [[ "$name" != "$component" ]]; then
        package_revision="1~${revision#*~}"
    fi
    version="$upstream-$package_revision"
    dest="$output/$name"
    mkdir "$dest"
    (cd "$work/$name" && debian/prepare-source "$ref" "$series" "$package_revision" "$dest")
    dsc="$dest/${package}_${version}.dsc"
    changes="$dest/${package}_${version}_source.changes"
    test -s "$dsc"
    test -s "$changes"
    test -s "$dest/${package}_${upstream}.orig.tar.gz"
    extracted="$work/extracted-$name"
    dpkg-source -x "$dsc" "$extracted"
    test "$(dpkg-parsechangelog -l "$extracted/debian/changelog" -S Source)" = "$package"
    test "$(dpkg-parsechangelog -l "$extracted/debian/changelog" -S Version)" = "$version"
    test "$(dpkg-parsechangelog -l "$extracted/debian/changelog" -S Distribution)" = "$series"
    test -x "$extracted/debian/rules"
    test ! -e "$extracted/.git"
    manifest=$(jq -c --arg name "$name" --arg source "$package" --arg tag "$ref" \
        --arg commit "$sha" --arg upstream "$upstream" --arg version "$version" \
        --arg changes "$name/$(basename "$changes")" \
        '. + [{component:$name,source:$source,tag:$tag,commit:$commit,upstream:$upstream,version:$version,changes:$changes}]' <<< "$manifest")
done
jq -n --arg series "$series" --arg component "$component" --argjson packages "$manifest" \
    '{series:$series,component:$component,packages:$packages}' > "$output/manifest.json"
(cd "$output" && find "${components[@]}" manifest.json -type f -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS.txt)
printf 'Unsigned source packages prepared in %s\n' "$output"
