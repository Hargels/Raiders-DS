// Alpine's report relay: takes a problem report from the app (android ReportSend.java, Report.java) and files it in a private GitHub repository: the log (and the pictures
// the player marked) as files, and one issue that says what happened. It runs as a Cloudflare Worker. The GitHub token lives here as a secret and never in the app, and it
// can only reach that one repository. It only ever adds: nothing can be read, changed or deleted through it, and it keeps no addresses.
//
// Settings (README.md beside this file): GITHUB_TOKEN (secret), REPO ("owner/name"), BRANCH (optional, "main"), PAUSED ("1" stops it: the app keeps its reports and retries).

export const LIMITS = { body: 7_500_000, gz: 5_500_000, digest: 60_000, picture: 320_000, pictures: 4, perHour: 12, allPerHour: 240 };
const KINDS = { stopped: "Stopped", slow: "Slow or stutters", picture: "Picture looks wrong", sound: "Sound", controls: "Controls", other: "Something else" };
const ID = /^[2-9A-HJKMNP-TV-Z]{4}-[2-9A-HJKMNP-TV-Z]{4}$/, TITLE = /^[0-9A-F]{16}$/, LOG = /^[0-9A-F]{16}-\d{8}-\d{6}\.log$/, APP = /^2\.\d{1,3}\.\d{1,5}$/, B64 = /^[A-Za-z0-9+/]+={0,2}$/;

const answer = (code, o) => new Response(JSON.stringify(o), { status: code, headers: { "content-type": "application/json", "cache-control": "no-store" } });

// A count per address for the hour, in this instance's memory only: enough to stop one device that repeats itself; the repository's own limits stand behind it
const seen = new Map();
let hour = 0, all = 0;
export function allowed(who, now) {
  const h = Math.floor(now / 3_600_000);
  if (h !== hour) { hour = h; all = 0; seen.clear(); }
  const n = (seen.get(who) || 0) + 1;
  seen.set(who, n);
  return n <= LIMITS.perHour && ++all <= LIMITS.allPerHour;
}

const text = (v, max) => (typeof v === "string" ? v : "").slice(0, max);
// One line of plain text for the issue: no line breaks, no Markdown that links, mentions or embeds
export const plain = (v, max) => text(v, max).replace(/[\r\n\t]+/g, " ").replace(/@/g, "@\u200b").replace(/#(?=\d)/g, "#\u200b").replace(/[<>`|\[\]()*_~\\]/g, (c) => "\\" + c).trim();
const fence = (v) => v.replace(/```/g, "'''");
const whole = (v, min, max) => (Number.isInteger(v) && v >= min && v <= max ? v : null);

/** The report as it will be filed, or null when it is not one the app makes */
export function check(r) {
  if (!r || r.v !== 1 || !ID.test(r.id) || !APP.test(r.app) || !(r.title === "" || TITLE.test(r.title)) || !Object.hasOwn(KINDS, r.what)) return null;
  if (!LOG.test(r.log) || typeof r.gz !== "string" || !r.gz.startsWith("H4sI") || r.gz.length > LIMITS.gz || !B64.test(r.gz.slice(-64)) || !B64.test(r.gz.slice(0, 64))) return null;
  const pictures = (Array.isArray(r.pictures) ? r.pictures : []).filter((p) => typeof p === "string" && p.startsWith("/9j/") && p.length <= LIMITS.picture).slice(0, LIMITS.pictures);
  return {
    id: r.id, app: r.app, title: r.title, what: r.what, log: r.log, gz: r.gz, pictures, auto: r.auto === true,
    game: plain(r.game, 80) || "Alpine", note: text(r.note, 2000), from: plain(r.from, 80), model: plain(r.model, 60), chip: plain(r.chip, 40), driver: plain(r.driver, 80),
    build: plain(r.build, 120), end: plain(r.end, 300), digest: text(r.digest, LIMITS.digest),
    android: whole(r.android, 26, 99), ram: whole(r.ram, 1, 64), played: whole(r.played, 0, 10_000_000), bytes: whole(r.bytes, 0, 4_000_000_000),
  };
}

export function issue(r, dir, repo, branch) {
  const link = (f) => `https://github.com/${repo}/blob/${branch}/${dir}/${f}`;
  const facts = [["Build", r.app], ["Device", [r.model, r.chip, r.ram && `${r.ram} GB`, r.android && `Android API ${r.android}`].filter(Boolean).join(", ")], ["Driver", r.driver],
    ["Played", r.played === null ? "" : r.played < 90 ? `${r.played} s` : `${Math.round(r.played / 60)} min`], ["Ended", r.end], ["From", r.from], ["Log", `[${r.log}.gz](${link(`${r.id}.log.gz`)})`]];
  let b = facts.filter((f) => f[1]).map((f) => `**${f[0]}:** ${f[1]}`).join("  \n");
  if (r.auto) b += "\n\nSent by itself after the game stopped.";
  if (r.note.trim()) b += "\n\n" + r.note.replace(/@/g, "@\u200b").split("\n").map((l) => "> " + l).join("\n");
  r.pictures.forEach((_, i) => { b += `\n\n[Marked moment ${i + 1}](${link(`${r.id}-${i + 1}.jpg`)})`; });
  if (r.digest.trim()) b += "\n\n<details><summary>Digest</summary>\n\n```\n" + fence(r.digest) + "\n```\n</details>";
  return { title: `${r.game}: ${KINDS[r.what].toLowerCase()} (${r.id})`, body: b, labels: [KINDS[r.what], r.game.replace(/\\/g, "").slice(0, 48), r.app] };
}

async function github(env, method, path, body) {
  return fetch(`https://api.github.com/repos/${env.REPO}/${path}`, {
    method, body: JSON.stringify(body),
    headers: { authorization: `Bearer ${env.GITHUB_TOKEN}`, accept: "application/vnd.github+json", "x-github-api-version": "2022-11-28", "content-type": "application/json", "user-agent": "alpine-report-relay" },
  });
}

/** Adds one file; "there" when it is there already (the same report sent again), else whether it worked. Two reports at once make GitHub refuse one (409): tried again */
async function put(env, branch, path, content, message) {
  for (let k = 0; k < 4; k++) {
    const r = await github(env, "PUT", `contents/${path}`, { message, content, branch });
    if (r.status === 201) return "new";
    if (r.status === 422) return "there";
    if (r.status !== 409) { console.log("github", r.status, path); return ""; }
    await new Promise((f) => setTimeout(f, 300 * (k + 1)));
  }
  return "";
}

export default {
  async fetch(req, env) {
    if (req.method !== "POST") return answer(200, { service: "alpine reports" });
    if (env.PAUSED === "1" || !env.GITHUB_TOKEN || !env.REPO) return answer(503, { ok: false, error: "paused" });
    const size = Number(req.headers.get("content-length") || 0);
    if (!size || size > LIMITS.body) return answer(413, { ok: false, error: "size" });
    if (!allowed(req.headers.get("cf-connecting-ip") || "?", Date.now())) return answer(429, { ok: false, error: "later" });
    let r;
    try { r = check(await req.json()); } catch { r = null; }
    if (!r) return answer(400, { ok: false, error: "not a report" });
    const branch = env.BRANCH || "main", d = new Date().toISOString().slice(0, 10).replaceAll("-", "/"), dir = `reports/${d}`, say = `${r.game.replace(/\\/g, "")}: ${r.what} (${r.id})`;
    const log = await put(env, branch, `${dir}/${r.id}.log.gz`, r.gz, say);
    if (!log) return answer(502, { ok: false, error: "github" });
    if (log === "there") return answer(200, { ok: true, id: r.id });
    for (let i = 0; i < r.pictures.length; i++) await put(env, branch, `${dir}/${r.id}-${i + 1}.jpg`, r.pictures[i], `${say}: picture ${i + 1}`);
    const made = await github(env, "POST", "issues", issue(r, dir, env.REPO, branch));
    if (made.status !== 201) console.log("github issue", made.status);   // the log is filed: that is what counts
    return answer(200, { ok: true, id: r.id });
  },
};
