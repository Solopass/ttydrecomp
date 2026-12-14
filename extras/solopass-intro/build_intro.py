"""Build the `00 Solopass Intro` mod from local game/mod assets (no copyrighted files stored in Git).

Usage:
    python build_intro.py --is-logo <path/to/IS_Logo.bfres.zst> --opening <path/to/vanilla/opening.webm> \
        --intro-mp4 <path/to/SOLOPASSGAMELOGO1080p.mp4> --out-dir <path/to/TTYDRecomp/mods/00 Solopass Intro>
"""
import argparse
import os
import shutil
import struct
import subprocess


def patch_is_logo_bfres(src_zst: str, dst_zst: str) -> None:
    tmp_in = dst_zst + ".in.bfres"
    tmp_out = dst_zst + ".out.bfres"
    subprocess.run(["zstd", "-d", src_zst, "-o", tmp_in, "-f"], check=True)
    data = bytearray(open(tmp_in, "rb").read())

    patches_f16 = {
        0x2078: -960.0, 0x207A: -540.0,
        0x2080:  960.0, 0x2082: -540.0,
        0x2088: -960.0, 0x208A:  540.0,
        0x2090:  960.0, 0x2092:  540.0,
    }
    for off, val in patches_f16.items():
        old = struct.unpack("<e", data[off : off + 2])[0]
        if abs(old) not in (562.0, 254.0):
            raise ValueError(f"Unexpected vertex value {old} at {hex(off)}")
        data[off : off + 2] = struct.pack("<e", val)

    for off in (0x95C, 0x974):
        data[off : off + 4] = struct.pack("<f", 960.0)
    for off in (0x960, 0x978):
        data[off : off + 4] = struct.pack("<f", 540.0)

    open(tmp_out, "wb").write(data)
    subprocess.run(["zstd", "-f", "-19", tmp_out, "-o", dst_zst], check=True)
    os.remove(tmp_in)
    os.remove(tmp_out)


def build_opening_webm(intro_mp4: str, vanilla_webm: str, dst_webm: str) -> None:
    fc = (
        "[0:v]scale=1600:900:force_original_aspect_ratio=decrease,"
        "pad=1600:900:(ow-iw)/2:(oh-ih)/2,fps=30,format=yuv420p,setsar=1[v0];"
        "[1:v]scale=1600:900,fps=30,format=yuv420p,setsar=1[v1];"
        "[0:a]aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo[a0];"
        "[1:a]aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo[a1];"
        "[v0][a0][v1][a1]concat=n=2:v=1:a=1[v][a]"
    )
    subprocess.run(
        [
            "ffmpeg", "-y", "-i", intro_mp4, "-i", vanilla_webm,
            "-filter_complex", fc, "-map", "[v]", "-map", "[a]",
            "-c:v", "libvpx-vp9", "-crf", "30", "-b:v", "0",
            "-deadline", "good", "-cpu-used", "4", "-row-mt", "1",
            "-c:a", "libvorbis", "-q:a", "5", dst_webm,
        ],
        check=True,
    )


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--is-logo", required=True)
    ap.add_argument("--opening", required=True)
    ap.add_argument("--intro-mp4", required=True)
    ap.add_argument("--out-dir", required=True)
    args = ap.parse_args()

    os.makedirs(os.path.join(args.out_dir, "romfs", "ui", "demo"), exist_ok=True)
    os.makedirs(os.path.join(args.out_dir, "romfs", "movie"), exist_ok=True)

    here = os.path.dirname(os.path.abspath(__file__))
    shutil.copy2(
        os.path.join(here, "tex_840x200_5703f8e71142efb3.png"),
        os.path.join(args.out_dir, "tex_840x200_5703f8e71142efb3.png"),
    )
    patch_is_logo_bfres(
        args.is_logo,
        os.path.join(args.out_dir, "romfs", "ui", "demo", "IS_Logo.bfres.zst"),
    )
    build_opening_webm(
        args.intro_mp4,
        args.opening,
        os.path.join(args.out_dir, "romfs", "movie", "opening.webm"),
    )


if __name__ == "__main__":
    main()
