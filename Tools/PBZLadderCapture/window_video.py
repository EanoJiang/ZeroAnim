"""Record only the PBZ game window for the active capture, until the same run stops."""
import json
from pathlib import Path
import subprocess
import sys
import time

from control import BASE, atomic, status


def main():
    s=status(BASE)
    if not s["live"] or s["state"]!="active":
        raise SystemExit("No live active capture")
    folder=BASE/"runs"/s["id"]
    metadata={"capture_id":s["id"],"window":"Phantom Blade Zero","audio":False,
              "start_request_unix_s":time.time(),"frames_at_video_request":s["frames"]}
    cmd=["ffmpeg","-hide_banner","-loglevel","warning","-progress",str(folder/"video-progress.txt"),
         "-filter_complex","gfxcapture=window_exe=^PBZ.exe$:window_title=^Phantom Blade Zero:width=1280:height=-2:max_framerate=30:capture_cursor=0:output_fmt=8bit,hwdownload,format=bgra,format=yuv420p[v]",
         "-map","[v]","-an","-fps_mode","vfr","-enc_time_base","1:1000","-c:v","libx264","-threads","3","-preset","ultrafast","-crf","18","-n",str(folder/"game-window.mkv")]
    with (folder/"video.log").open("ab") as log:
        p=subprocess.Popen(cmd,stdin=subprocess.PIPE,stdout=subprocess.DEVNULL,stderr=log,creationflags=subprocess.CREATE_NO_WINDOW)
        metadata["encoder_pid"]=p.pid
        atomic(folder/"video.json",json.dumps(metadata))
        try:
            while p.poll() is None:
                time.sleep(.4)
                now=status(BASE)
                if now.get("id")!=s["id"] or now["state"]!="active" or not now["live"]:
                    break
        finally:
            if p.poll() is None:
                p.stdin.write(b"q\n");p.stdin.flush()
            metadata.update(encoder_exit=p.wait(timeout=20),finished_unix_s=time.time())
            atomic(folder/"video.json",json.dumps(metadata,indent=2))
    return p.returncode


if __name__=="__main__":
    sys.exit(main())

