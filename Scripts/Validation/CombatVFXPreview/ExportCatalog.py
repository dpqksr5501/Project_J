"""Encode the two complete PIE presentations and update the offline chapter player."""
import argparse
import html
import json
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

import imageio_ffmpeg as ff

MEDIA = Path(__file__).resolve().parents[3] / "Docs/Combat/Authoring/Media"
CLASSES = {"allgreat": ("대검", "All-Greatsword.mp4"), "allspell": ("스펠블레이드", "All-Spellblade.mp4")}


def labels():
    table = (MEDIA / "Skill-Coverage.html").read_text(encoding="utf8")
    for row in re.findall(r"<tr>(.*?)</tr>", table, re.S):
        cells = [html.unescape(re.sub("<[^>]+>", "", c)) for c in re.findall(r"<td>(.*?)</td>", row, re.S)]
        if cells:
            who, tag, name, entry, key, style = cells[:6]
            yield tag, (who, name, entry if key == "—" else key, style)


def read_take(folder, case):
    report = json.loads((folder / "report.json").read_text(encoding="utf8"))
    if not (report["passed"] and report["mode"] == "presentation" and report["preview"] == case and report["fps"] == 30):
        raise ValueError(folder)
    return {tag: (folder / "reel", shot) for tag, shot in report["attacks"].items()}


def encode(case, directory, retakes, temp):
    who, filename = CLASSES[case]
    names = {tag: row for tag, row in labels() if row[0] == who}
    shots = read_take(directory, case)
    for folder in retakes:
        shots.update(read_take(folder, case))
    if names.keys() != shots.keys():
        raise ValueError(names.keys() ^ shots.keys())
    frames, chapters, filters = [], [], []
    metadata = [";FFMETADATA1"]
    for i, (tag, (_, name, key, style)) in enumerate(names.items(), 1):
        reel, shot = shots[tag]
        heading = shot.get("heading", [])
        if len(heading) != 4 or not all(abs(yaw) < 2 for yaw in heading[:3]):
            raise ValueError(f"Missing or misaligned player camera at {tag}: {heading}")
        if shot["peak"] <= 0 or shot["frames"] <= 0:
            raise ValueError("No playback for " + tag)
        start = len(frames)
        for j in range(shot["frames"]):
            path = reel / f"{tag}_{j:04}.png"
            if not path.is_file():
                raise FileNotFoundError(path)
            frames.append(path)
        end = len(frames)
        chapters.append(dict(id=tag, name=name, key=key, style=style, start=start, end=end, clip=shot["montage"]))
        title = f"{tag}   {name}"
        metadata.extend(["[CHAPTER]", "TIMEBASE=1/30", f"START={start}", f"END={end}", f"title={title}"])
        lines = [(title, 21, 20, 16, "white"), (f"{who}    ·    {key}    /    {style}", 15, 21, 46, "0x97e3eb"),
                 (f"{i:03}  /  {len(shots)}", 19, "w-tw-20", 26, "0xcee5ee")]
        for text, size, x, y, color in lines:
            if any(c in text for c in "':\\\n"):
                raise ValueError("Unsupported caption character in " + text)
            filters.append(f"drawtext=fontfile='C\\:/Windows/Fonts/malgunbd.ttf':expansion=none:text='{text}':"
                           f"fontsize={size}:x={x}:y={y}:fontcolor={color}:enable='between(n,{start},{end-1})'")
    script = temp / "labels.txt"
    script.write_text("scale=1280:-2:flags=lanczos,pad=iw:ih+76:0:76:0x081321," + ",".join(filters), encoding="utf8")
    tags = temp / "chapters.txt"
    tags.write_text("\n".join(metadata) + "\n", encoding="utf8")
    dest = temp / filename
    times = ",".join(str(c["start"] / 30) for c in chapters)
    cmd = [ff.get_ffmpeg_exe(), "-loglevel", "error", "-y", "-f", "image2pipe", "-framerate", "30",
           "-threads", "3", "-c:v", "png", "-i", "pipe:0", "-f", "ffmetadata", "-i", str(tags), "-map", "0:v", "-map_chapters",
           "1", "-/filter:v", str(script), "-c:v", "libx264", "-threads", "4", "-preset", "fast", "-crf", "21",
           "-force_key_frames", times, "-pix_fmt", "yuv420p", "-movflags", "+faststart", "-an", str(dest)]
    with subprocess.Popen(cmd, stdin=subprocess.PIPE,
                          creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)) as proc:
        for frame in frames:
            proc.stdin.write(frame.read_bytes())
        proc.stdin.close()
        if proc.wait():
            raise RuntimeError("Encoding failed")
    count, duration = ff.count_frames_and_secs(str(dest))
    if count != len(frames) or abs(duration - count / 30) > .06:
        raise ValueError((count, duration, len(frames)))
    print(filename, len(chapters), count, duration, dest.stat().st_size)
    return dict(src=filename, chapters=chapters)


def linked_rows(table, library):
    """Only make a skill clickable when the offline player has that chapter."""
    ids = {c["id"] for film in library for c in film["chapters"]}
    def link(match):
        prefix, tag = match.groups()
        cell = f'<a href="Skills.html#{tag}">{tag}</a>' if tag in ids else tag
        return prefix + cell + "</td>"
    return re.sub(r'(<tr><td>[^<]+</td><td>)(?:<a [^>]+>)?([\w-]+)(?:</a>)?</td>', link, table)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("case", choices=CLASSES)
    parser.add_argument("directory", type=Path)
    parser.add_argument("retakes", type=Path, nargs="*")
    args = parser.parse_args()
    player = MEDIA / "Skills.html"
    page = player.read_text(encoding="utf8")
    head, rest = page.split('<script id="library" type="application/json">')
    data, tail = rest.split("</script>", 1)
    library = json.loads(data)
    with TemporaryDirectory(dir=args.directory) as tmp:
        item = encode(args.case, args.directory, args.retakes, Path(tmp))
        library[list(CLASSES).index(args.case)] = item
        table = MEDIA / "Skill-Coverage.html"
        updated = linked_rows(table.read_text(encoding="utf8"), library)
        encoded = json.dumps(library, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")
        (Path(tmp) / item["src"]).replace(MEDIA / item["src"])
        player.write_text(head + '<script id="library" type="application/json">' + encoded + "</script>" + tail, encoding="utf8")
        table.write_text(updated, encoding="utf8")


if __name__ == "__main__":
    main()
