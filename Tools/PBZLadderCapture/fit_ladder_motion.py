"""Build the ZeroAnim ladder's transition curves from the November 30 PBZ take.

Usage: python fit_ladder_motion.py <capture folder> <output.json>
Requires numpy. Curves are sampled in original Montage seconds. Entry position and
view are re-anchored by the actor at runtime. Loop motion remains asset-driven.
"""
import argparse
import csv
import json
import math
from pathlib import Path

import numpy as np


# Development takes only. Keep other captured trips available for verification.
PHASES = [
    ("Start_BottomFront", 1, "AM_Hun_Climb_Start_01", .3949, 1.02),
    ("Start_BottomBack_Left", 6, "Hun_Ladder_StartUp_Turn_L_IdleStart_Montage", .14, 1.3),
    ("Start_BottomBack_Right", 8, "Hun_Ladder_StartUp_Turn_R_IdleStart_Montage", .034, 1.27),
    ("Start_BottomBack_Right_Run", 2, "Hun_Ladder_StartUp_Turn_R_RunStart_Montage", .432, 1.7),
    ("Start_Top", 5, "Hun_Ladder_StartClimb_2_Top_Montage", 0, 1.7),
    ("Start_Top_02", 3, "Hun_Ladder_StartClimb_2_Montage", 0, 1.7),
    ("End_Up_1", 1, "AM_Hun_Climb_R_Top", 0, 2.9021),
    ("End_Down_1", 3, "AM_Hun_Climb_R_JumpOut", .6272, 1.9127),
]
REFACE = {"Start_Top": 9, "Start_Top_02": 7}


def sample_routes(folder):
    manifest = json.loads((folder / "manifest.json").read_text(encoding="utf8"))
    if manifest["capture_id"] != "20261130-111217-cc12a843":
        raise ValueError("These take numbers belong to capture 20261130-111217-cc12a843")
    with (folder / "export/angles.csv").open(encoding="utf-8-sig") as stream:
        ranges = [(int(r["route"]), int(r["first_frame"]), int(r["last_frame"])) for r in csv.DictReader(stream)]
    routes = {n: [] for n, _, _ in ranges}
    with (folder / "frames.jsonl").open(encoding="utf8") as stream:
        for line in stream:
            row = json.loads(line)
            for number, first, last in ranges:
                if first <= row["game_frame"] <= last:
                    routes[number].append(row)
                    break
    return routes


def yaw(transform):
    x, y, z, w = transform["rotation_xyzw"]
    return math.degrees(math.atan2(2*(w*z+x*y), 1-2*(y*y+z*z)))


def name(row):
    montage = row.get("active_montage") or {}
    return montage.get("asset", "").split(".")[-1]


def sample_keys(rows, clip, start, end, entry):
    volume = next(r["ladder"]["volume_world"] for r in rows if r["ladder"].get("volume_world"))
    origin = volume["translation_cm"]
    heading = yaw(volume)
    a = math.radians(heading)
    active = [i for i,r in enumerate(rows) if name(r)==clip]
    first, last = active[0], active[-1]
    points = [(start, rows[0] if entry else rows[first])]
    for i in active:
        cursor = rows[i]["active_montage"]["position_s"]
        if points[-1][0]+.0001 < cursor < end:
            points.append((cursor, rows[i]))
    if entry:
        next_phase = next(r for r in rows[last+1:] if name(r))
        last_cursor = rows[last]["active_montage"]["position_s"]
        last_time = rows[last]["game_time_s"]
        span = next_phase["game_time_s"]-last_time
        # Public active query drops out during the tail of some mounts.
        # Only the time coordinate is interpolated: the capsule and camera still have samples.
        for r in rows[last+1:]:
            if r["game_frame"] >= next_phase["game_frame"]:
                break
            cursor = last_cursor+(end-last_cursor)*(r["game_time_s"]-last_time)/span
            if points[-1][0] < cursor < end:
                points.append((cursor,r))
        points.append((end,next_phase))
    else:
        points.append((end,rows[-1]))

    channels = []
    for _, r in points:
        capsule = np.array(r["capsule"]["position_cm"])
        x,y,z = capsule-origin
        cam = r["camera"]
        view = cam["control_rotation_deg"]
        pitch = (view["pitch"]+180)%360-180
        vy,vp = map(math.radians,(cam["rotation_deg"]["yaw"],cam["rotation_deg"]["pitch"]))
        forward = np.array([math.cos(vy)*math.cos(vp),math.sin(vy)*math.cos(vp),math.sin(vp)])
        right = np.array([-math.sin(vy),math.cos(vy),0])
        delta = cam["position_cm"]-capsule
        channels.append([x*math.cos(a)+y*math.sin(a),y*math.cos(a)-x*math.sin(a),z-87.5,
                         (yaw(r["actor_world"])-heading+180)%360-180,(view["yaw"]-heading+180)%360-180,pitch,
                         np.dot(delta,forward),np.dot(delta,right),np.dot(delta,np.cross(forward,right))])
    channels = np.array(channels)
    for axis in (3,4):
        channels[:,axis] = np.degrees(np.unwrap(np.radians(channels[:,axis])))
    times = [t for t,_ in points]
    return [[round(float(t),6), *[round(float(np.interp(t,times,col)),3) for col in channels.T]]
            for t in np.linspace(start,end,max(2,math.ceil((end-start)*30)+1))]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture",type=Path)
    parser.add_argument("output",type=Path)
    args = parser.parse_args()
    routes = sample_routes(args.capture)
    tracks = {}
    for phase,take,clip,start,end in PHASES:
        tracks[phase] = dict(start=start, keys=sample_keys(routes[take],clip,start,end,phase.startswith("Start")), sample=take)
        if phase in REFACE:
            tracks[phase]["reface"] = sample_keys(routes[REFACE[phase]],clip,start,end,True)
    args.output.write_text(json.dumps(tracks),encoding="utf8")


if __name__ == "__main__":
    main()

