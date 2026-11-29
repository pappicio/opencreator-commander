import json, os, subprocess

BASE = "/usr/data/opencreator"
PDIR = BASE + "/plugins"

def run(cmd):
    try:
        return subprocess.check_output(cmd, stderr=subprocess.DEVNULL).decode().strip()
    except Exception:
        return ""

def norm(url):
    url = url.strip().lower().rstrip("/")
    return url[:-4] if url.endswith(".git") else url

try:
    with open(BASE + "/plugin-manager/catalog.json") as f:
        cat = {p["id"]: p for p in json.load(f)["plugins"]}
except Exception as e:
    raise SystemExit("Catalogo non leggibile: %s" % e)

state = {}
for line in run(["/opt/bin/oc-plugin", "list"]).splitlines():
    w = line.split()
    if len(w) > 1:
        state[w[0]] = w[1] if w[1] == "BROKEN" else (w[2] if len(w) > 2 else "?")

inside, outside, found = [], [], set()
for name in sorted(os.listdir(PDIR)):
    d = os.path.join(PDIR, name)
    if name.startswith(".") or not os.path.isdir(d):
        continue
    try:
        with open(d + "/opencreator-plugin.json") as f:
            m = json.load(f)
    except Exception:
        m = {}
    pid = m.get("id", name)
    found.add(pid)
    url = run(["git", "-C", d, "remote", "get-url", "origin"]) if os.path.isdir(d + "/.git") else ""
    row = "  %-28s %-8s %s" % (pid, m.get("version", "?"), state.get(pid, "?"))
    if pid in cat:
        if url and norm(url) != norm(cat[pid].get("url", "")):
            row += "\n      origine diversa dal catalogo: " + url
        inside.append(row)
    else:
        outside.append(row + "\n      " + (url or "solo locale (nessun remote git rilevato)"))

avail = ["  %-28s %s" % (i, p.get("name", "")) for i, p in sorted(cat.items()) if i not in found]

for title, rows in (("Installati, nel catalogo", inside),
                    ("Installati, fuori catalogo", outside),
                    ("Disponibili, non installati", avail)):
    print("\n== %s (%d) ==" % (title, len(rows)))
    print("\n".join(rows) or "  nessuno")
