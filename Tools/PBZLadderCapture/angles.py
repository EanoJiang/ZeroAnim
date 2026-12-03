"""Summarize observed camera angles for complete ladder ability intervals."""
import csv
import json
import math
from pathlib import Path


def _yaw(transform):
    q=(transform or {}).get("rotation_xyzw")
    if not q or any(v is None for v in q):return None
    x,y,z,w=q
    return math.degrees(math.atan2(2*(w*z+x*y),1-2*(y*y+z*z)))


def _relative(yaw,reference):
    if yaw is None or reference is None:return None
    return round((yaw-reference+180)%360-180,3)


def export_angles(folder,intervals):
    shots=[]
    for first,last,ability in intervals:
        shots.append(dict(first=first,last=last,ability=ability,samples=[],clips=[]))
    with (folder/"frames.jsonl").open(encoding="utf-8") as f:
        for line in f:
            row=json.loads(line)
            for shot in shots:
                if not shot["first"]<=row["game_frame"]<=shot["last"]:continue
                loc=(row.get("capsule") or {}).get("position_cm")
                cam=row.get("camera") or {};rot=cam.get("rotation_deg") or {}
                ladder=row.get("ladder") or {};yaw=rot.get("yaw")
                clip=(row.get("active_montage") or {}).get("asset")
                if clip and (not shot["clips"] or shot["clips"][-1]!=clip):shot["clips"].append(clip)
                shot["samples"].append((row["game_time_s"],loc,yaw,rot.get("pitch"),cam.get("fov_deg"),
                                        _relative(yaw,_yaw(row.get("actor_world"))),_relative(yaw,_yaw(ladder.get("volume_world"))),
                                        ladder.get("volume")))
    keys="route direction first_frame last_frame duration_game_s capsule_dz_cm entry_view_yaw_world_deg entry_view_pitch_deg entry_view_minus_pawn_deg entry_view_minus_ladder_x_deg camera_turn_travel_deg fov_min_deg fov_max_deg volume observed_montages".split()
    with (folder/"export"/"angles.csv").open("w",encoding="utf-8-sig",newline="") as file:
        w=csv.DictWriter(file,fieldnames=keys);w.writeheader()
        for i,shot in enumerate(shots,1):
            s=shot["samples"]
            if not s:continue
            heights=[v[1][2] for v in s if v[1] and v[1][2] is not None]
            dz=round(heights[-1]-heights[0],3) if len(heights)>1 else None
            yaws=[v[2] for v in s if v[2] is not None];fovs=[v[4] for v in s if v[4] is not None]
            entry=next((v for v in s if v[2] is not None),s[0])
            w.writerow(dict(route=i,direction=("up" if dz>30 else "down" if dz < -30 else "indeterminate") if dz is not None else "unknown",
                            first_frame=shot["first"],last_frame=shot["last"],duration_game_s=s[-1][0]-s[0][0] if s[-1][0] is not None and s[0][0] is not None else None,capsule_dz_cm=dz,
                            entry_view_yaw_world_deg=entry[2],entry_view_pitch_deg=entry[3],entry_view_minus_pawn_deg=entry[5],entry_view_minus_ladder_x_deg=entry[6],
                            camera_turn_travel_deg=round(sum(abs(_relative(b,a)) for a,b in zip(yaws,yaws[1:])),2) if len(yaws)>1 else None,
                            fov_min_deg=min(fovs,default=None),fov_max_deg=max(fovs,default=None),
                            volume=next((v[-1] for v in s if v[-1]),None),observed_montages=" | ".join(shot["clips"])))
