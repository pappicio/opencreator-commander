import fcntl, json, os, re, subprocess, sys, tempfile, urllib.request

BASE = "/usr/data/opencreator"
ENV = dict(os.environ, GIT_TERMINAL_PROMPT="0",
           PATH="/opt/bin:/opt/sbin:" + os.environ.get("PATH", "/usr/bin:/bin:/usr/sbin:/sbin"))

def done(ok, output, **extra):
    print(json.dumps(dict(ok=ok, output=output, **extra)))
    sys.exit(0)

def run(cmd, timeout):
    # file e non pipe: i servizi avviati non tengono bloccata la risposta
    with tempfile.TemporaryFile() as out:
        p = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=out, stderr=out,
                             env=ENV, cwd="/", start_new_session=True)
        try:
            code = p.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            p.kill()
            code = -1
        out.seek(0)
        return code, out.read().decode("utf-8", "replace")[-20000:]

pid, action, force = sys.argv[1], sys.argv[2], sys.argv[3] == "1"
if action not in ("install", "update", "fix", "remove", "enable", "disable", "restart", "logs"):
    done(False, "Azione non valida")
if not re.match(r"^[A-Za-z0-9][A-Za-z0-9_.-]*$", pid):
    done(False, "ID non valido")
if pid == "opencreator-commander" and action not in ("logs", "update", "fix"):
    done(False, "Commander va gestito da SSH")

if action == "logs":
    code, text = run(["/opt/bin/oc-plugin", "logs", pid], 15)
    done(True, text or "Nessun log")

lock = open("/tmp/commander-plugins.lock", "w")
try:
    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
except OSError:
    done(False, "C'e' gia' un'altra azione in corso")

try:
    url = "http://127.0.0.1:7125/printer/objects/query?print_stats"
    with urllib.request.urlopen(url, timeout=5) as r:
        status = json.load(r)["result"]["status"]["print_stats"]["state"]
except Exception:
    status = None
if status in ("printing", "paused"):
    done(False, "Stampa in corso o in pausa: azione bloccata")
if status is None and not force:
    done(False, "Stato stampa non verificabile", needForce=True)

if pid == "opencreator-commander":
    # selfupdate: sessione separata, sopravvive allo stop di Commander
    cmd = "/opt/bin/oc-plugin update opencreator-commander"
    if action == "fix":
        cmd = "git -C " + BASE + "/plugins/opencreator-commander stash push -u && " + cmd
    cmd = "sleep 3; " + cmd + "; /opt/bin/oc-plugin start opencreator-commander"
    with open("/tmp/commander-selfupdate.log", "w") as out:
        subprocess.Popen(["/bin/sh", "-c", cmd], stdin=subprocess.DEVNULL, stdout=out,
                         stderr=out, env=ENV, cwd="/", start_new_session=True)
    done(True, "Update avviato. La pagina si ricarica tra 60 secondi.\nLog: /tmp/commander-selfupdate.log")

log = ""
if action == "fix":
    code, log = run(["git", "-C", BASE + "/plugins/" + pid, "stash", "push"], 60)
    if code != 0:
        done(False, log)
    action = "update"
code, text = run(["/opt/bin/oc-plugin", action, pid], 900)
done(code == 0, log + text)
