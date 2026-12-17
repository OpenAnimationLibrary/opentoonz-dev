"""Experiment with exact holds outside the OpenToonz exporter.

Run python tools/gif_exact_holds.py with Pillow installed and FFmpeg on PATH.
All images, manifests and GIFs live in a private temporary directory.
"""
from pathlib import Path
import subprocess
import tempfile

from PIL import Image, ImageDraw, ImageSequence

FPS = 24
SIZE = (160, 90)
FILTER = (
    "scale=160:90:flags=lanczos,format=rgba,split[x][y];"
    "[x]palettegen=max_colors=32:stats_mode=diff:reserve_transparent=1[p];"
    "[y][p]paletteuse=dither=bayer:bayer_scale=5:diff_mode=rectangle[out]"
)


def tick(frame):
    """Round absolute boundaries to centiseconds, including the end."""
    return (frame * 100 + FPS // 2) // FPS


def consolidate(folder, count):
    # Compare complete consecutive rendered frames in playback order.
    previous = None
    starts = []
    for i in range(count):
        with Image.open(folder / f"f{i:04}.png") as image:
            pixels = image.size, image.convert("RGBA").tobytes()
        if pixels != previous:
            starts.append(i)
            previous = pixels

    # Only generated filenames enter this manifest. The concat input needs
    # -safe 0 for its per-file time base. Never accept an external manifest.
    with (folder / "holds.txt").open("w", encoding="ascii") as output:
        for first, end in zip(starts, starts[1:] + [count]):
            delay = tick(end) - tick(first)
            if not 1 <= delay <= 65535:
                raise ValueError("Hold outside the GIF delay range")
            print(f"file f{first:04}.png", file=output)
            print("option framerate 100", file=output)
            print(f"duration {delay / 100:.2f}", file=output)
    return delay  # The muxer needs the last exposure explicitly.


def encode(folder, mode, last=None):
    source = ["-r", str(FPS), "-i", "f%04d.png"]
    options = []
    prefix = ""
    if mode == "exact":
        source = ["-f", "concat", "-safe", "0", "-i", "holds.txt"]
        options = ["-final_delay", str(last)]
    elif mode == "mpdecimate":
        prefix = "mpdecimate=hi=0:lo=0:frac=0,"
    if mode != "full":
        options += ["-fps_mode", "vfr", "-enc_time_base", "1:100"]
    target = folder / (mode + ".gif")
    subprocess.run(
        ["ffmpeg", "-v", "error", "-filter_complex_threads", "1", *source,
         "-filter_complex", "[0:v]" + prefix + FILTER, "-map", "[out]",
         "-gifflags", "+offsetting+transdiff", *options, target.name],
        cwd=folder, check=True,
    )
    return target


def decoded(path):
    with Image.open(path) as gif:
        for frame in ImageSequence.Iterator(gif):
            yield frame.convert("RGBA"), frame.info["duration"]


def visible(image):
    # Ignore hidden RGB under transparent pixels when checking GIF playback.
    return image.convert("RGBa").tobytes()


def experiment(folder, case, runs, transparent):
    count = 0
    expected = []
    for j, length in enumerate(runs):
        image = Image.new("RGBA", SIZE, (0, 0, 0, 0) if transparent else "white")
        if case == "accent":
            if j == 1:
                image.putpixel((159, 89), (0, 0, 0, 255))
        else:
            x = 10 + j % 12 * 5
            ImageDraw.Draw(image).rectangle((x, 20, x + 8, 60), fill="black")
        expected.append((visible(image), 10 * (tick(count + length) - tick(count))))
        for _ in range(length):
            image.save(folder / f"f{count:04}.png")
            count += 1

    full = encode(folder, "full")
    exact = encode(folder, "exact", consolidate(folder, count))
    actual = [(visible(image), ms) for image, ms in decoded(exact)]
    if actual != expected:
        raise AssertionError(f"{case}: decoded pixels or exposure durations differ")
    print(case, "alpha" if transparent else "opaque", count, len(actual),
          sum(ms for _, ms in actual), full.stat().st_size, exact.stat().st_size)
    if case == "accent":
        # Diagnostic only. Different FFmpeg builds may behave differently.
        result = encode(folder, "mpdecimate")
        print("  mpdecimate retained accent:",
              any(visible(image) == expected[1][0] for image, _ in decoded(result)))


if __name__ == "__main__":
    cases = {
        "twos": [2] * 120,
        "threes": [3] * 80,
        "mixed": [2, 3, 1, 6, 12] * 10,
        "hold": [240],
        "accent": [1, 1, 22],
        "partial": [2, 3, 1, 6, 13],
        "single": [1],
    }
    print("case background input_frames stored_frames ms full_bytes exact_bytes")
    for transparent in (False, True):
        for case, runs in cases.items():
            with tempfile.TemporaryDirectory() as directory:
                experiment(Path(directory), case, runs, transparent)
