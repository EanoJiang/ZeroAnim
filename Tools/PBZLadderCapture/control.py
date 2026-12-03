"""Control a loaded PBZ ladder observer. Default action only reads status."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import time
import uuid
from datetime import datetime, timezone

PROJECT = Path(__file__).resolve().parents[2]
INSTALL = Path("E:/SteamLibrary/steamapps")
BUILD = re.search(r'"buildid"\s+"(\d+)"', (INSTALL/"appmanifest_4115450.acf").read_text()).group(1)
BASE = PROJECT/"Saved/PBZLadderCapture"/("build-"+BUILD)


def atomic(path, value):
    tmp = path.with_name(path.name+"."+uuid.uuid4().hex+".tmp")
    tmp.write_text(value, encoding="utf-8")
    os.replace(tmp, path)


def status(base):
    p = base/"control/status.json"
    for _ in range(5):
        try:
            s = json.loads(p.read_text(encoding="utf-8"))
            break
        except (FileNotFoundError, json.JSONDecodeError, PermissionError):
            time.sleep(.1)
    else:
        return {"state": "no_observer", "live": False}
    s["live"] = 0 <= time.time()-s["heartbeat"] < 6
    return s


def wait(base, session, ident, field):
    until = time.monotonic()+12
    while time.monotonic()<until:
        s = status(base)
        if s.get("session") != session or not s["live"]:
            raise RuntimeError("Observer heartbeat lost or session changed")
        if s["state"]=="error":
            raise RuntimeError(str(s.get("error")))
        if s.get("id")==ident and s["state"]==field:
            if field=="finished" or (s["frames"] and (base/"runs"/ident/"frames.jsonl").stat().st_size):
                return s
        time.sleep(.15)
    raise RuntimeError(f"No confirmed {field} acknowledgment for {ident}")


def probe(base):
    s=status(base)
    if not s["live"] or s["state"]=="active":
        raise RuntimeError("A live idle observer is required")
    atomic(base/"control/probe.request",s["session"])
    for _ in range(24):
        time.sleep(.25)
        current=status(base)
        if current.get("animation") or not current["live"] or current.get("error"):
            return current
    return current


def start(base):
    s=status(base)
    if not s["live"] or s["state"] not in ("ready","finished") or not s.get("animation"):
        raise RuntimeError("Load a playable save and wait for a ready local animation instance")
    ident=datetime.now().strftime("%Y%m%d-%H%M%S-")+uuid.uuid4().hex[:8]
    folder=base/"runs"/ident
    folder.mkdir()
    info=json.loads((base/"build.json").read_text(encoding="utf-8"))
    info.update(capture_id=ident,started_utc=datetime.now(timezone.utc).isoformat(),observer_session=s["session"],
                local_pawn=s["pawn"],visible_mesh_candidate=s["mesh"],
                phase="engine_tick_pre; pose is the last cached component-space evaluation",
                units="Unreal centimeters, seconds, rotation XYZW or degrees as labeled",
                limitations=["Slot local weight is not a per-instance or per-bone contribution.",
                             "Reflected instance arrays may be unavailable in the shipping build.",
                             "Final bone positions do not prove contact; Warp targets and asset deltas do not prove a solver's input/output.",
                             "Input snapshots cannot establish buffer consumption. Asset notify and marker definitions are not callback events."])
    table=PROJECT/"文档/SoulLadder"/f"PBZ-{info['steam_build']}.json"
    if table.is_file():
        raw=table.read_bytes()
        (folder/"static-reference.json").write_bytes(raw)
        info["static_reference_sha256"]=hashlib.sha256(raw).hexdigest()
    atomic(folder/"manifest.json", json.dumps(info,ensure_ascii=False,indent=2))
    atomic(folder/"intent",s["session"])
    command=s["session"]+" "+ident
    atomic(base/"control/start.request",command)
    try:
        return wait(base,s["session"],ident,"active")
    except Exception:
        # Revoke an unacknowledged start, including a late first sample.
        atomic(folder/"intent","revoked")
        atomic(base/"control/stop.request",command)
        raise


def stop(base):
    s=status(base)
    if not s["live"] or s["state"]!="active":
        raise RuntimeError("No live active capture")
    atomic(base/"control/stop.request",s["session"]+" "+s["id"])
    return wait(base,s["session"],s["id"],"finished")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action",choices=["status","probe","start","stop"],default="status",nargs="?")
    args=parser.parse_args()
    print(json.dumps({"status":status,"probe":probe,"start":start,"stop":stop}[args.action](BASE),ensure_ascii=False,indent=2))



