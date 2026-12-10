"""Write two short, clearly distinguishable WAV tracks for the EE186 mixer."""
import argparse
import math
from pathlib import Path
import struct
import wave

RATE = 48000


def write_track(path, left_hz, right_hz, seconds):
    with wave.open(str(path), "wb") as track:
        track.setparams((2, 2, RATE, 0, "NONE", "not compressed"))
        for _ in range(seconds):
            frames = bytearray(RATE * 4)
            for sample in range(RATE):
                left = round(6000 * math.sin(math.tau * left_hz * sample / RATE))
                right = round(6000 * math.sin(math.tau * right_hz * sample / RATE))
                struct.pack_into("<hh", frames, sample * 4, left, right)
            track.writeframes(frames)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="Directory for the two tracks")
    parser.add_argument("--seconds", type=int, default=30)
    args = parser.parse_args()
    if args.seconds < 1:
        parser.error("--seconds must be positive")
    tracks = [("DECKA.WAV", 330, 440), ("DECKB.WAV", 550, 660)]
    paths = [args.directory / name for name, _, _ in tracks]
    if any(path.exists() for path in paths):
        parser.error("choose a directory without DECKA.WAV or DECKB.WAV")
    args.directory.mkdir(parents=True, exist_ok=True)
    for path, (_, left, right) in zip(paths, tracks):
        write_track(path, left, right, args.seconds)
        print(path)


if __name__ == "__main__":
    main()
