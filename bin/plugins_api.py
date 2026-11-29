import json, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

BASE = "/usr/data/opencreator"
ENV = dict(os.environ, GIT_TERMINAL_PROMPT="0",
           PATH="/opt/bin:/opt/sbin:" + os.environ.get("PATH", "/usr/bin:/bin"))
CHECK = "--check" in sys.argv

def run(cmd, timeout=20):
    try:
        return subprocess.check_output(cmd, env=ENV, stderr=subprocess.DEVNULL,
                                       timeout=timeout).decode().strip()
    except Exception:
        return ""

def load(path):
    try:
        with open(path) as f:
            return json.load(f)
    except Exception:
        return {}

def clean(url):
    return re.sub(r"//[^/@]+@", "//", url)

def norm(url):
    url = clean(url).lower().rstrip("/")
    return url[:-4] if url.endswith(".git") else url

cat = {p["id"]: p for p in load(BASE + "/plugin-manager/catalog.json").get("plugins", [])}
state = {}
for line in run(["/opt/bin/oc-plugin", "list"]).splitlines():
    w = line.split()
    if len(w) > 2:
        state[w[0]] = "BROKEN" if w[1] == "BROKEN" else w[2]

def info(name):
    d = BASE + "/plugins/" + name
    m = load(d + "/opencreator-plugin.json")
    pid = m.get("id", name)
    c = cat.get(pid, {})
    git = ["git", "--no-optional-locks", "-C", d]
    repo = os.path.isdir(d + "/.git")
    url = run(git + ["remote", "get-url", "origin"]) if repo else ""
    head = run(git + ["rev-parse", "HEAD"]) if repo else ""
    update = None
    if CHECK:
        update = "unknown"
        branch = run(git + ["rev-parse", "--abbrev-ref", "HEAD"]) if url else ""
        out = run(git + ["ls-remote", "origin", "refs/heads/" + branch]) if branch else ""
        if out and head:
            remote = out.split()[0]
            if remote == head:
                update = "ok"
            elif remote in run(git + ["rev-list", "HEAD"]).split():
                update = "ahead"
            else:
                update = "update"
    return {"id": pid, "name": m.get("name") or c.get("name") or pid,
            "version": m.get("version", "?"), "description": m.get("description") or c.get("description", ""),
            "installed": True, "state": state.get(pid, "?"), "catalog": pid in cat,
            "url": clean(url), "commit": head[:7], "update": update,
            "otherOrigin": bool(c and url and norm(url) != norm(c.get("url", ""))),
            "dirty": bool(repo and run(git + ["status", "--porcelain", "--untracked-files=no"]))}

names = [n for n in sorted(os.listdir(BASE + "/plugins"))
         if not n.startswith(".") and os.path.isdir(BASE + "/plugins/" + n)]
with ThreadPoolExecutor(4) as pool:
    plugins = list(pool.map(info, names))
found = {p["id"] for p in plugins}
for pid, c in sorted(cat.items()):
    if pid not in found:
        plugins.append({"id": pid, "name": c.get("name", pid), "description": c.get("description", ""),
                        "installed": False, "catalog": True, "url": clean(c.get("url", ""))})
print(json.dumps({"checked": CHECK, "catalogOk": bool(cat), "plugins": plugins}))
