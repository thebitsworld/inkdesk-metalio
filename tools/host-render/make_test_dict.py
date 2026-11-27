#!/usr/bin/env python3
"""Write two small StarDict dictionaries for test_dict.sh:
<out>/plain/test.{ifo,idx,dict}   sametypesequence=h (HTML)
<out>/dz/test.{ifo,idx,dict.dz}   no sametypesequence (typed fields), dictzip
with tiny chunks so entries cross chunk boundaries.
    python3 make_test_dict.py <out>
"""
import functools
import os
import struct
import sys
import zlib

WORDS = {
    "a": "<b>a</b> mạo từ: một",
    "Book": "<i>(danh từ riêng)</i> Book",
    "book": "<b>book</b> /bʊk/<br>danh từ: quyển sách<br>động từ: đặt chỗ &amp; giữ",
    "run": "<p>chạy</p><p>điều hành</p>",
    "study": "học, nghiên cứu",
    "stop": "dừng lại",
    "make": "làm, chế tạo",
    "happy": "vui vẻ, hạnh phúc",
    "don't": "đừng (viết tắt của do not)",
    "zebra": "ngựa vằn &#7889;",  # &#7889; = ố
}
# Fillers so the index has many sample blocks.
for i in range(500):
    WORDS[f"filler{i:04d}"] = f"filler word number {i}"


def star_key(w):
    return (w.lower(), w.encode())


def stardict_order(words):
    return sorted(words, key=functools.cmp_to_key(
        lambda a, b: ((a.lower() > b.lower()) - (a.lower() < b.lower())) or ((a.encode() > b.encode()) - (a.encode() < b.encode()))))


def write(out, name, typed, dictzip):
    os.makedirs(out, exist_ok=True)
    data = bytearray()
    idx = bytearray()
    for w in stardict_order(WORDS):
        body = WORDS[w].encode()
        entry = (b"h" + body + b"\0" if typed else body)
        idx += w.encode() + b"\0" + struct.pack(">II", len(data), len(entry))
        data += entry
    with open(os.path.join(out, name + ".idx"), "wb") as f:
        f.write(idx)
    with open(os.path.join(out, name + ".ifo"), "w") as f:
        f.write("StarDict's dict ifo file\nversion=2.4.2\n")
        f.write(f"wordcount={len(WORDS)}\nidxfilesize={len(idx)}\nbookname=Thử {name}\n")
        if not typed:
            f.write("sametypesequence=h\n")
    if not dictzip:
        with open(os.path.join(out, name + ".dict"), "wb") as f:
            f.write(data)
        return
    chunk = 997  # small, odd: entries cross chunk boundaries
    comp = zlib.compressobj(9, zlib.DEFLATED, -15)
    chunks = []
    for i in range(0, len(data), chunk):
        part = comp.compress(bytes(data[i:i + chunk]))
        part += comp.flush(zlib.Z_FULL_FLUSH) if i + chunk < len(data) else comp.flush(zlib.Z_FINISH)
        chunks.append(part)
    ra = struct.pack("<HHH", 1, chunk, len(chunks)) + b"".join(struct.pack("<H", len(c)) for c in chunks)
    extra = b"RA" + struct.pack("<H", len(ra)) + ra
    header = b"\x1f\x8b\x08\x04" + b"\0\0\0\0" + b"\x02\x03" + struct.pack("<H", len(extra)) + extra
    trailer = struct.pack("<II", zlib.crc32(bytes(data)) & 0xFFFFFFFF, len(data) & 0xFFFFFFFF)
    with open(os.path.join(out, name + ".dict.dz"), "wb") as f:
        f.write(header + b"".join(chunks) + trailer)


if __name__ == "__main__":
    out = sys.argv[1]
    write(os.path.join(out, "plain"), "plain", typed=False, dictzip=False)
    write(os.path.join(out, "dz"), "dz", typed=True, dictzip=True)
