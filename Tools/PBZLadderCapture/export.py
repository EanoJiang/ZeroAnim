"""Export one closed PBZ ladder run. JSONL remains the authoritative data."""
import argparse
import csv
import hashlib
import json
from collections import Counter, defaultdict
from contextlib import ExitStack
from pathlib import Path


def rows(path):
    with path.open(encoding="utf-8") as f:
        for i,line in enumerate(f,1):
            try:
                yield json.loads(line)
            except ValueError as error:
                raise ValueError(f"{path.name}:{i}: invalid JSON") from error


def export(folder):
    result=json.loads((folder/"result.json").read_text(encoding="utf-8"))
    if result["state"]!="finished":
        raise ValueError("Expected a flushed, finished session")
    manifest=json.loads((folder/"manifest.json").read_text(encoding="utf-8"))
    ident=manifest["capture_id"]
    tables=folder/"export"
    tables.mkdir(exist_ok=True)
    events=defaultdict(list)
    asset_defs={}
    by_object={}
    routes=[]
    seen=Counter()
    for row in rows(folder/"assets.jsonl"):
        if row.get("type")=="montage_definition":
            asset_defs[row["asset"]]=row
    with ExitStack() as stack:
        def writer(name,fields):
            f=stack.enter_context((tables/name).open("w",encoding="utf-8-sig",newline=""))
            w=csv.DictWriter(f,fieldnames=fields)
            w.writeheader()
            return w
        ev=writer("events.csv","frame time_s sequence scope phase symbol object arguments".split())
        count=0
        for e in rows(folder/"events.jsonl"):
            if e["id"]!=ident or e["event_sequence"]!=count+1:
                raise ValueError("Wrong session or discontinuous event sequence")
            count+=1
            ev.writerow(dict(frame=e["game_frame"],time_s=e["game_time_s"],sequence=count,scope=e["scope"],
                             phase=e["sample_phase"],symbol=e["symbol"],object=e["object"],
                             arguments=json.dumps(e["arguments"],ensure_ascii=False)))
            events[e["game_frame"]].append(count)
            if e["scope"]=="ability":
                key=e["object"]
                if e["symbol"].endswith(":K2_ActivateAbility"):
                    by_object[key]=e["game_frame"]
                if e["symbol"].endswith(":K2_OnEndAbility") and key in by_object:
                    routes.append((by_object.pop(key),e["game_frame"],key))
        columns="frame time_s dt_s pawn mesh animation montage section position_s play_rate slot_weights capsule_xyz camera_xyz camera_rotation fov montage_position_rate event_sequences".split()
        frames=writer("frames.csv",columns)
        route=writer("routes.csv",["route","ability"]+columns)
        inst=writer("instances.csv","frame time_s instance_id asset position_s rate weight desired_weight".split())
        prev=None;gaps=[];rewinds=[];duplicates=0; samples=0;ladder_frames=0;position_samples=0
        for f in rows(folder/"frames.jsonl"):
            if f["id"]!=ident:raise ValueError("Wrong frame session")
            t=f["game_time_s"];frame=f["game_frame"]
            m=f.get("active_montage") or {};cap=f.get("capsule") or {};cam=f.get("camera") or {}
            dt=None;speed=None
            if prev:
                pf,pt,pm,pa,pw=prev
                if frame==pf:duplicates+=1
                if frame>pf+1:gaps.append([pf+1,frame-1])
                if frame<pf or (t is not None and pt is not None and t<pt):rewinds.append(frame)
                if pt is not None and t is not None:dt=t-pt
                if (frame==pf+1 and dt and dt>0 and pa==f.get("anim_instance") and pw==f.get("world")
                    and m.get("asset") and m["asset"]==pm.get("asset") and m.get("section")==pm.get("section")
                    and isinstance(m.get("position_s"),(float,int)) and isinstance(pm.get("position_s"),(float,int))):
                    delta=m["position_s"]-pm["position_s"]
                    if 0<=delta<=dt*max(1,abs(m.get("play_rate") or 1))*2+.01:speed=delta/dt
            prev=(frame,t,m,f.get("anim_instance"),f.get("world"))
            def cell(v):return "" if v is None else json.dumps(v,ensure_ascii=False)
            item=dict(frame=frame,time_s=t,dt_s=dt,pawn=f.get("pawn"),mesh=f.get("mesh"),animation=f.get("anim_instance"),
                      montage=m.get("asset"),section=m.get("section"),position_s=m.get("position_s"),play_rate=m.get("play_rate"),
                      slot_weights=cell(f.get("slot_local_weights")),capsule_xyz=cell(cap.get("position_cm")),camera_xyz=cell(cam.get("position_cm")),
                      camera_rotation=cell(cam.get("rotation_deg")),fov=cam.get("fov_deg"),montage_position_rate=speed,
                      event_sequences=cell(events.get(frame,[])))
            frames.writerow(item);samples+=1
            for i,(first,last,ability) in enumerate(routes,1):
                if first<=frame<=last:route.writerow(dict(item,route=i,ability=ability))
            asset=(m.get("asset")or "").lower()
            if any(s in asset for s in ["climbladder/","climb_ladder/","hun_ladder_"]):ladder_frames+=1
            if cap.get("position_cm") is not None:position_samples+=1
            for k in ("camera","warp","movement_root","reflected_instances","bones_world"):
                if f.get(k) is not None:seen[k]+=1
            for obj in f.get("reflected_instances") or []:
                inst.writerow(dict(obj,frame=frame,time_s=t))
        pose_rows=0
        for f in rows(folder/"pose.jsonl"):
            if f["id"]!=ident:raise ValueError("Wrong pose session")
            pose_rows+=1
            if any(v is not None for v in f["transforms"]):seen["pose_with_readable_transforms"]+=1
    if (samples,count,pose_rows)!=(result["frames"],result["events"],result["pose_frames"]):
        raise ValueError("Flushed row counts do not match the recorder")
    summary=dict(capture_id=ident,frames=samples,events=count,pose_frames=pose_rows,observed_montage_definitions=len(asset_defs),
                 ladder_montage_frames=ladder_frames,observed_complete_ability_intervals=routes,unclosed_ability_starts=by_object,
                 frames_with_nonnull_field=dict(seen),frames_with_capsule_position=position_samples,missing_frame_ranges=gaps,
                 duplicate_frames=duplicates,clock_or_frame_rewinds=rewinds,raw_sha256={})
    for p in sorted(folder.glob("*.json*")):
        with p.open("rb") as f:summary["raw_sha256"][p.name]=hashlib.file_digest(f,"sha256").hexdigest()
    (tables/"summary.json").write_text(json.dumps(summary,indent=2,ensure_ascii=False),encoding="utf-8")
    from angles import export_angles
    export_angles(folder,routes)
    return summary


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument("run",type=Path)
    print(json.dumps(export(parser.parse_args().run),indent=2,ensure_ascii=False))


