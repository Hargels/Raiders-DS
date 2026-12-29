#!/usr/bin/env bash
# The complete source of one build, for its public release: Alpine's APK is GPL-3.0-or-later as a whole (android/NOTICE.md), so every published
# APK carries the source it was built from. Writes <outdir>/Alpine-<ver>-source.tar.gz from the thor-build tag's tree: files only, no commit
# history, every file under one folder Alpine-<ver>-source/.
#
# Usage: ci/alpine/source_archive.sh <thor-build tag> <version, e.g. 2.0.590> <outdir>
# Needs GH_TOKEN (read access to this repository) and GITHUB_REPOSITORY, as in a workflow.
set -euo pipefail
tag=$1; ver=$2; out=$3
[ -n "${GH_TOKEN:-}" ] && [ -n "${GITHUB_REPOSITORY:-}" ] || { echo "::error::GH_TOKEN and GITHUB_REPOSITORY are needed"; exit 1; }
mkdir -p "$out"
src=$(mktemp -d)
trap 'rm -rf "$src"' EXIT
git -C "$src" init -q
git -C "$src" -c http.extraheader="AUTHORIZATION: basic $(printf 'x-access-token:%s' "$GH_TOKEN" | base64 -w0)" \
    fetch -q --depth 1 "https://github.com/$GITHUB_REPOSITORY" "+refs/tags/$tag:refs/tags/$tag"
name="Alpine-$ver-source"
git -C "$src" archive --format=tar --prefix="$name/" "refs/tags/$tag" | gzip -6 > "$out/$name.tar.gz"
echo "$out/$name.tar.gz: $(du -h "$out/$name.tar.gz" | cut -f1), from $tag ($(git -C "$src" rev-parse "refs/tags/$tag^{commit}"))"
