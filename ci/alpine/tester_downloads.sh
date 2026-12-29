#!/usr/bin/env bash
# The tester releases' download counts (GitHub counts each download of a release file; no names), as a Markdown table on stdout.
# Usage: ci/alpine/tester_downloads.sh <owner/name of the tester repository>. Needs gh (GH_TOKEN may be any token: the repository is public).
# Each tester's app downloads the APK once per update it takes, so compare the APK column with how many testers you shared the build with.
set -euo pipefail
repo=${1:?usage: tester_downloads.sh <owner/name>}
gh api "repos/$repo/releases?per_page=100" --jq '
  "| Release | Published | APK downloads | Bundle downloads |",
  "| --- | --- | ---: | ---: |",
  (.[] | "| \(.tag_name) | \(.published_at[0:10]) | \([.assets[] | select(.name | endswith(".apk")) | .download_count] | add // 0) | \([.assets[] | select(.name | endswith(".zip")) | .download_count] | add // 0) |"),
  "",
  "All releases: \([.[].assets[] | select(.name | endswith(".apk")) | .download_count] | add // 0) APK downloads, \([.[].assets[] | select(.name | endswith(".zip")) | .download_count] | add // 0) bundle downloads."'
