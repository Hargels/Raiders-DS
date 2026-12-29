# The report relay

Report a problem in Alpine sends the run's log here, and this files it in a private GitHub repository: the log and any pictures the player marked as files under `reports/<year>/<month>/<day>/`, and
an issue with the game, the device, what went wrong and the log's digest. It is one Cloudflare Worker (`worker.js`, no packages), on the free plan.

Why a relay and not the app itself: whatever is in an APK can be read by anyone who downloads it, so a GitHub token in the app would be everyone's token. Here it is a secret of the Worker, it reaches
one repository, and the Worker only ever adds to it. It keeps no addresses.

## Setting it up

1. On GitHub, make a **private** repository for the reports with a README in it (the branch has to exist).
2. GitHub › Settings › Developer settings › Fine-grained tokens: a new token, **Only select repositories** › that repository, with **Contents: Read and write** and **Issues: Read and write**, nothing else.
3. On Cloudflare › Workers & Pages › Create › Worker: give it a name, deploy, then Edit code, paste `worker.js` and deploy again.
4. The Worker › Settings › Variables and Secrets: `GITHUB_TOKEN` as a **Secret** (the token, typed there and nowhere else), `REPO` as text (`owner/name`).
5. Put the Worker's address, one line, in `url.txt` beside this file and build. Without that file Alpine shares the log the old way.

To stop it, set `PAUSED` to `1`: apps keep their reports and send them once it is back. When the token runs out, make a new one and replace the secret; the app needs no change.

## What a report holds

`Report.java` makes it and `worker.js` `check` is the whole of what is accepted. Before anything leaves the device the app takes out the players' names, the folders above the game, a memory card's ID,
mail and network addresses, and any line that looks like a key. Never a save, never a game file. A report goes when the player taps Send, or by itself after a game stopped if they turned that on.

## Reading them

`python3 dm/tools/reports.py` lists the newest and fetches one by its number (it uses `gh`, and the repository's name from `ALPINE_REPORTS_REPO`). `node ci/alpine/report-relay/test.mjs` checks the Worker.
