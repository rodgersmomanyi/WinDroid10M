#!/usr/bin/env python3
"""movie.py OUT.mp4: a film for movie.c, 1920 x 1080, 30 pictures at 25 a second, each tenth one to begin at. The pictures hold
nothing that can be decoded: in the test the session's host only pretends to (POCKETNT_VIDEO, src/nt/video.cpp)."""
import struct
import sys

WIDTH, HEIGHT = 1920, 1080  # as SPS says
COUNT, STEP, SCALE = 30, 40, 1000  # pictures; how long each is to be seen, in parts of a second
SPS = bytes.fromhex("6742c028d900780227e5c044000003000400000300c83c60c920")
PPS = bytes.fromhex("68cb83cb20")


def box(name, *parts):
    data = b"".join(parts)
    return struct.pack(">I4s", len(data) + 8, name) + data


def full(name, *parts, flags=0):
    return box(name, struct.pack(">I", flags), *parts)


def words(*v):
    return struct.pack(f">{len(v)}I", *v)


samples = [struct.pack(">IBB", 200, 0x65 if n % 10 == 0 else 0x41, n) + bytes([0x55]) * 198 for n in range(COUNT)]
matrix = words(0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000)
avcc = box(b"avcC", bytes([1]) + SPS[1:4] + bytes([0xFF, 0xE1]), struct.pack(">H", len(SPS)), SPS, bytes([1]), struct.pack(">H", len(PPS)), PPS)
entry = box(b"avc1", bytes(6), struct.pack(">H", 1), bytes(16), struct.pack(">HHIIIH", WIDTH, HEIGHT, 0x480000, 0x480000, 0, 1), bytes(32), struct.pack(">Hh", 24, -1), avcc)
head = box(b"ftyp", b"isom", words(0x200), b"isomavc1mp41")
table = box(b"stbl", full(b"stsd", words(1), entry), full(b"stts", words(1, COUNT, STEP)), full(b"stss", words(3, 1, 11, 21)),
            full(b"stsc", words(1, 1, COUNT, 1)), full(b"stsz", words(0, COUNT, *map(len, samples))), full(b"stco", words(1, len(head) + 8)))
media = box(b"minf", full(b"vmhd", bytes(8), flags=1), box(b"dinf", full(b"dref", words(1), full(b"url ", flags=1))), table)
track = box(b"trak", full(b"tkhd", words(0, 0, 1, 0, COUNT * STEP, 0, 0, 0, 0), matrix, words(WIDTH << 16, HEIGHT << 16), flags=3),
            box(b"mdia", full(b"mdhd", words(0, 0, SCALE, COUNT * STEP), struct.pack(">HH", 0x55C4, 0)), full(b"hdlr", words(0), b"vide", bytes(12), b"\0"), media))
movie = box(b"moov", full(b"mvhd", words(0, 0, 1000, COUNT * STEP, 0x10000, 0x01000000, 0, 0), matrix, bytes(24), words(2)), track)
with open(sys.argv[1], "wb") as f:
    f.write(head + box(b"mdat", *samples) + movie)
