"""Assemble the checked browser frames into silent clips and verify their decode."""

import json
import shutil
import subprocess
from pathlib import Path

from release import OUT, archive, digest, load, record

SIZE = {"desktop": (1920, 1080), "portrait": (1080, 1350)}
LENGTH = {"main": 40, "loop": 15}


def ffmpeg(*arguments):
    subprocess.run(("ffmpeg", "-hide_banner", "-loglevel", "error", "-xerror", *arguments), check=True)


def timestamp(seconds):
    milliseconds = round(seconds * 1000)
    whole, remainder = divmod(milliseconds, 1000)
    minutes, seconds = divmod(whole, 60)
    return f"00:{minutes:02d}:{seconds:02d}.{remainder:03d}"


def captions(cues, text):
    current = 0
    lines = ["WEBVTT", ""]
    for key, duration in cues:
        lines.extend([f"{timestamp(current)} --> {timestamp(current + duration)}", text[key], ""])
        current += duration
    return "\n".join(lines) + "\n"


def encode(mode, size, cues, media):
    directory = OUT / "frames" / size
    concat = [f"file '{key}.png'\nduration {duration}\n" for key, duration in cues]
    concat.append(f"file '{cues[-1][0]}.png'\n")
    schedule = directory / f"{mode}.ffconcat"
    schedule.write_text("".join(concat), encoding="utf-8")
    output = media / f"{mode}-{size}.mp4"
    ffmpeg("-y", "-f", "concat", "-safe", "1", "-i", str(schedule), "-t", str(LENGTH[mode]),
           "-vf", "fps=30,format=yuv420p", "-c:v", "libx264", "-threads", "2", "-preset", "medium",
           "-crf", "19", "-an", "-movflags", "+faststart", str(output))
    return output


def inspect(output, mode, size, cues):
    raw = subprocess.check_output(("ffprobe", "-v", "error", "-of", "json", "-show_streams", "-show_format", str(output)))
    probe = json.loads(raw)
    stream, = probe["streams"]
    duration = float(probe["format"]["duration"])
    width, height = SIZE[size]
    assert (stream["width"], stream["height"], stream["codec_name"], stream["codec_type"]) == (width, height, "h264", "video")
    assert stream["avg_frame_rate"] == "30/1" and int(stream["nb_frames"]) == LENGTH[mode] * 30
    assert abs(duration - LENGTH[mode]) < .035
    ffmpeg("-i", str(output), "-f", "null", "-")
    evidence = OUT / "frame-review"
    evidence.mkdir(exist_ok=True)
    elapsed = 0
    for key, seconds in cues:
        second = elapsed + seconds / 2
        ffmpeg("-y", "-ss", str(second), "-i", str(output), "-frames:v", "1",
               str(evidence / f"{mode}-{size}-{key}.png"))
        elapsed += seconds
    return {"width": width, "height": height, "seconds": duration, "video_frames": int(stream["nb_frames"]),
            "codec": stream["codec_name"], "audio_streams": 0, "sha256": digest(output), "bytes": output.stat().st_size}


def main():
    storyboard = load("web/tests/storyboard.json")
    source = load(OUT / "capture.json")
    assert {row["name"]: (row["width"], row["height"]) for row in source["frames"]} == SIZE
    media = OUT / "media"
    media.mkdir(exist_ok=True)
    files = []
    clips = {}
    for mode, duration in LENGTH.items():
        cues = storyboard[mode]
        assert round(sum(seconds for _, seconds in cues), 2) == duration
        subtitle = media / f"{mode}.vtt"
        subtitle.write_text(captions(cues, storyboard["captions"]), encoding="utf-8")
        files.append(subtitle.name)
        for size in SIZE:
            video = encode(mode, size, cues, media)
            clips[video.name] = inspect(video, mode, size, cues)
            files.append(video.name)
    for size in SIZE:
        poster = media / f"poster-{size}.png"
        shutil.copyfile(OUT / "frames" / size / "first.png", poster)
        files.append(poster.name)
    shutil.copyfile("docs/walkthrough.md", media / "transcript.md")
    files.append("transcript.md")
    archive(OUT / "rank241-media.zip", media, files)
    record(OUT / "media-manifest.json", {"browser": source, "clips": clips,
           "zip_sha256": digest(OUT / "rank241-media.zip"), "files": {name: digest(media / name) for name in files}})
    print("Decoded and verified four silent H.264 clips and packaged both captions, posters and transcript.")


if __name__ == "__main__":
    main()
