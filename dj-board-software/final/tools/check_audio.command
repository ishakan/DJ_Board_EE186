#!/usr/bin/env python3
"""Run the first mixer link test on macOS and save the replies."""
import glob
from datetime import datetime
import os
from pathlib import Path
import re
import select
import sys
import termios
import time
import tty

project = Path(__file__).resolve().parents[1]
audio_counters = re.compile(r"RX blocks (\d+), relay errors (\d+)")

def request(fd, command):
    os.write(fd, (command + "\r").encode())
    deadline = time.monotonic() + 5
    data = bytearray()
    while time.monotonic() < deadline:
        ready, _, _ = select.select([fd], [], [], max(0, deadline - time.monotonic()))
        if ready:
            chunk = os.read(fd, 4096)
            if not chunk:
                raise OSError("Serial device disconnected")
            data.extend(chunk)
            if b"\n" in data:
                break
    return data.decode(errors="replace").strip() or "(no reply)"

def play_sd(ask):
    def expect(command, expected):
        reply = ask(command)
        if reply != expected:
            raise RuntimeError(f"Stopped at {command!r}: {reply}")

    playing = set()

    def start(deck):
        # Try to pause during cleanup even if the play reply is lost.
        playing.add(deck)
        expect(f"play {deck}", f"{deck.upper()} OK")

    def pause(deck):
        expect(f"pause {deck}", f"{deck.upper()} OK")
        playing.remove(deck)

    def check(label, seconds):
        print(label, flush=True)
        for _ in range(seconds):
            time.sleep(1)
            for deck in sorted(playing):
                expect(f"status {deck}", f"{deck.upper()} playing")

    try:
        expect("tone 0", "A OK")
        first = audio_counters.fullmatch(ask("audio"))
        for deck in ("a", "b"):
            expect(f"load {deck}", f"{deck.upper()} OK")
            expect(f"gain {deck} 100", f"{deck.upper()} OK")
            expect(f"status {deck}", f"{deck.upper()} paused")
        expect("fade 0", "A OK")
        start("a")
        check("Deck A alone", 5)
        pause("a")
        expect("fade 100", "A OK")
        start("b")
        check("Deck B alone", 5)
        pause("b")
        expect("fade 50", "A OK")
        start("a")
        start("b")
        check("Both decks", 10)
        second = audio_counters.fullmatch(ask("audio"))
        if not (first and second and int(second[1]) > int(first[1]) and first[2] == second[2]):
            raise RuntimeError("Nucleo audio blocks stopped or relay errors increased")
    finally:
        for deck in sorted(playing):
            ask(f"pause {deck}")

def check_links(ask, report):
    def verdict(label, passed):
        report(f"{'PASS' if passed else 'FAIL'}  {label}")
        return passed

    ack = ask("tone 0")
    uart = verdict("Mac USB serial -> Nucleo -> Daisy UART -> Nucleo reply", ack == "A OK")
    source = ask("sourcews")
    source_ok = verdict("Daisy I2S word-select clock toggles", source == "A Daisy PG9 toggled")
    pins = ask("pins")
    clocks = verdict("Nucleo sees I2S bit clock and word select",
                     bool(re.fullmatch(r"Clock activity: BCLK 1, WS 1, DATA [01]; SAI SR 0x[0-9a-fA-F]+", pins)))
    first = ask("audio")
    time.sleep(1)
    second = ask("audio")
    counts = [audio_counters.fullmatch(reply) for reply in (first, second)]
    frames = verdict("Nucleo received more I2S blocks with no new relay errors",
                     all(counts) and int(counts[1][1]) > int(counts[0][1])
                     and counts[1][2] == counts[0][2])
    report("Silent frames can leave DATA steady. The analog jack has no return channel.")
    tracks = True
    for deck in ("a", "b"):
        result = ask(f"load {deck}")
        loaded = result == f"{deck.upper()} OK"
        if "card interface check failed (CMD8)" in result:
            report("PASS  Daisy received the SD card's CMD0 reply over SPI")
            tracks = False
        else:
            tracks &= verdict(f"Daisy read and preloaded deck {deck.upper()} from SD over SPI", loaded)
        if "card interface check failed (CMD8)" in result:
            report("Daisy observed the CMD0 idle response (0x01), then failed the CMD8 interface check.")
            break
        if loaded:
            tracks &= verdict(f"Deck {deck.upper()} is paused",
                              ask(f"status {deck}") == f"{deck.upper()} paused")
    return all((uart, source_ok, clocks, frames, tracks))


def run(log, listen=False, sd=False, links=False):
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if len(ports) != 1:
        raise RuntimeError(f"Expected one Nucleo USB serial port. Found {ports}")
    fd = os.open(ports[0], os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        settings = termios.tcgetattr(fd)
        try:
            tty.setraw(fd)
            config = termios.tcgetattr(fd)
            config[4] = config[5] = termios.B115200
            termios.tcsetattr(fd, termios.TCSANOW, config)
            termios.tcflush(fd, termios.TCIFLUSH)
            def report(message):
                print(message, file=log, flush=True)
                if links:
                    print(message, flush=True)

            def ask(command):
                reply = request(fd, command)
                report(f"{command} -> {reply}")
                return reply
            if links:
                report(f"Connected to {ports[0]} at 115200 baud")
                return check_links(ask, report)
            if sd:
                play_sd(ask)
                print("PASS", file=log)
                return True
            try:
                ack = ask("tone 1")
                if listen and ack == "A OK":
                    print("Tone on for five seconds.", flush=True)
                    time.sleep(5)
                ask("sourcews")
                ask("pins")
                first = ask("audio")
                time.sleep(1)
                second = ask("audio")
            finally:
                off = ask("tone 0")
            counts = [audio_counters.fullmatch(reply) for reply in (first, second)]
            ok = (ack == off == "A OK" and all(counts)
                  and int(counts[1][1]) > int(counts[0][1])
                  and counts[0][2] == counts[1][2] == "0")
            print("PASS" if ok else "Check replies above", file=log)
            return ok
        finally:
            termios.tcsetattr(fd, termios.TCSANOW, settings)
    finally:
        os.close(fd)

if __name__ == "__main__":
    sd = "--sd" in sys.argv[1:]
    links = sys.argv[1:] == ["--links"]
    if "--links" in sys.argv[1:] and not links:
        sys.exit("Run --links by itself for the communication-only check.")
    prefix = "links" if links else "sd-check" if sd else "audio-check"
    path = project / datetime.now().strftime(f"{prefix}-%Y%m%d-%H%M%S-%f.log")
    with path.open("x") as log:
        try:
            passed = run(log, "--listen" in sys.argv[1:], sd, links)
        except (OSError, RuntimeError) as error:
            passed = False
            print(error, file=log)
            if links:
                print(error)
    if links:
        print(f"Log saved to {path}")
    else:
        print(path.read_text())
        print(f"Log saved to {path}")
    sys.exit(0 if passed else 1)
