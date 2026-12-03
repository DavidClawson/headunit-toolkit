"""sunxi_update.py — build and inspect Allwinner sunxi-sprite USB-update images.

This is the format the stock JOY-W022 updater (/mod/update.mod, Allwinner
sunxi-sprite "mod_update") consumes from a FAT32 stick as Update/LTTF133.img.
Everything here was reverse-engineered read-only from stock/LTTF133.img and
verified byte-for-byte against it (see tools/webflash/README.md).

The point of this module is to let us author an update image containing ONLY
our own bytes — no vendor firmware — that drops our boot pieces into the unused
NOR gaps, so the web app can ship a clean, inspectable package.

Verified facts (all reproduce stock values exactly):
  * IMAGEWTY v0x0403 container, plaintext file headers (see headunit/imagewty.py).
  * DLINFO ("download map"): item 12345678 / 1234567890DLINFO, 16 KiB.
      header: u32 crc32 ; u32 version(0x200) ; char magic[8]="softw411" ;
              u32 count ; (pad to 0x20) ; then `count` 0x48-byte entries:
        +0x00 char name[16]        label (matches an MBR partition name)
        +0x10 u32  addr_hi, addr_lo    start sector (512 B sectors, LOGICAL)
        +0x18 u32  len_hi,  len_lo     length in sectors
        +0x20 char dl_file[16]     IMAGEWTY sub_type to write here
        +0x30 char vf_file[16]     IMAGEWTY sub_type holding the verify word
        +0x40 u32  encrypt, verify
      crc32 (standard zlib) is taken over bytes[4:].
  * sunxi MBR: item 12345678 / 1234567890___MBR, 16 KiB.
      header: u32 crc32 ; u32 version ; char magic[8]="softw411" ;
              u32 copy ; u32 index ; u32 part_count ; (pad to 0x20) ;
              then part_count 0x80-byte entries:
        +0x00 u32 addr_hi, addr_lo ; +0x08 u32 len_hi, len_lo ;
        +0x10 char classname[16] ; +0x20 char name[16] ; +0x30 u32 user_type ...
      crc32 over bytes[4:].
  * V-checksum (the 4-byte V* items): little-endian u32 WORD sum of the paired
    item's data, mod 2^32. (Not a byte sum.)
  * Logical->physical NOR mapping on this unit: phys = (sector << 9) + 0xC000,
    where 0xC000 is the boot0 reserve. So:
        bootA   sectors 0x0020..0x0920  -> phys 0x010000..0x130000
        ROOTFS  sectors 0x0920..0x6ea0  -> phys 0x130000..0xf20000
        UDISK   sectors 0x78a0..end     -> phys 0xf20000..end
  * Version gate (soft, MIoctrl cmd 5): if item 1234567890___VER equals the
    ASCII string "force_update", the check is bypassed. The flash routine does
    not re-check. So every image we build carries version.fex="force_update".
  * Integrity checks are the above only: IMAGEWTY magic, DLINFO CRC, MBR CRC,
    GPT signature, and the additive V word-sums. There is NO signature, hash,
    or encryption anywhere in the on-device path.
"""
from __future__ import annotations

import struct
import zlib
from dataclasses import dataclass, field

SECTOR = 512
RESERVE = 0xC000           # boot0 region; logical sector 0 -> this phys offset
MAP_SIZE = 0x4000          # DLINFO and MBR are both 16 KiB items
IMAGEWTY_MAGIC = b"IMAGEWTY"
SOFTW = b"softw411"


def crc32(data: bytes) -> int:
    """The CRC the updater checks over a map's bytes[4:] (standard zlib CRC-32)."""
    return zlib.crc32(data) & 0xFFFFFFFF


def word_sum32(data: bytes) -> int:
    """The additive checksum stored in a V* item: LE u32 word sum, mod 2^32.

    A trailing partial word (if len % 4) is zero-padded, matching the updater.
    """
    n = len(data) // 4
    s = sum(struct.unpack_from(f"<{n}I", data)) if n else 0
    rem = len(data) - n * 4
    if rem:
        s += struct.unpack("<I", data[n * 4:] + b"\0" * (4 - rem))[0]
    return s & 0xFFFFFFFF


def sector_for(phys_off: int) -> int:
    """Logical start sector that lands a write at this physical NOR offset."""
    if phys_off < RESERVE:
        raise ValueError(f"{phys_off:#x} is inside the {RESERVE:#x} boot0 reserve")
    if (phys_off - RESERVE) % SECTOR:
        raise ValueError(f"{phys_off:#x} is not sector-aligned above the reserve")
    return (phys_off - RESERVE) // SECTOR


def _fixed(s: str | bytes, n: int) -> bytes:
    b = s.encode("latin1") if isinstance(s, str) else s
    if len(b) > n:
        raise ValueError(f"{s!r} longer than {n} bytes")
    return b + b"\0" * (n - len(b))


# ---- DLINFO -----------------------------------------------------------------

@dataclass
class DlEntry:
    name: str            # label, matches an MBR partition name
    start_sector: int    # logical
    len_sectors: int
    dl_file: str         # IMAGEWTY sub_type to write
    vf_file: str = ""    # IMAGEWTY sub_type with the verify word (or "")
    encrypt: int = 0
    verify: int = 1

    def pack(self) -> bytes:
        return (
            _fixed(self.name, 16)
            + struct.pack("<4I", 0, self.start_sector, 0, self.len_sectors)
            + _fixed(self.dl_file, 16)
            + _fixed(self.vf_file, 16)
            + struct.pack("<2I", self.encrypt, self.verify)
        )


def build_dlinfo(entries: list[DlEntry], version: int = 0x200) -> bytes:
    body = struct.pack("<I", version) + SOFTW + struct.pack("<I", len(entries))
    body += b"\0" * (0x20 - 4 - len(body))     # pad header to 0x20 (crc word added below)
    for e in entries:
        body += e.pack()
    body = body.ljust(MAP_SIZE - 4, b"\0")
    return struct.pack("<I", crc32(body)) + body


def parse_dlinfo(blob: bytes) -> list[DlEntry]:
    count = struct.unpack_from("<I", blob, 0x10)[0]
    out = []
    for i in range(count):
        b = 0x20 + i * 0x48
        name = blob[b:b + 16].split(b"\0")[0].decode("latin1")
        _, start, _, length = struct.unpack_from("<4I", blob, b + 0x10)
        dl = blob[b + 0x20:b + 0x30].split(b"\0")[0].decode("latin1")
        vf = blob[b + 0x30:b + 0x40].split(b"\0")[0].decode("latin1")
        enc, ver = struct.unpack_from("<2I", blob, b + 0x40)
        out.append(DlEntry(name, start, length, dl, vf, enc, ver))
    return out


# ---- MBR --------------------------------------------------------------------

@dataclass
class MbrPart:
    name: str
    start_sector: int
    len_sectors: int          # 0 = to end of device
    classname: str = "DISK"
    user_type: int = 0x8000
    # Trailing per-partition flag area (entry bytes 0x34..0x80: keydata, ro,
    # verify/erase flags, ...). Preserved verbatim so a parsed MBR round-trips
    # byte-for-byte; defaults to zeros for a freshly authored partition.
    tail: bytes = b""

    def pack(self) -> bytes:
        rec = struct.pack("<4I", 0, self.start_sector, 0, self.len_sectors)
        rec += _fixed(self.classname, 16) + _fixed(self.name, 16)
        rec += struct.pack("<I", self.user_type)
        rec += self.tail
        return rec.ljust(0x80, b"\0")


def build_mbr(parts: list[MbrPart], version: int = 0x200,
              copy: int = 1, index: int = 0) -> bytes:
    body = (struct.pack("<I", version) + SOFTW
            + struct.pack("<3I", copy, index, len(parts)))
    body = body.ljust(0x20 - 4, b"\0")
    for p in parts:
        body += p.pack()
    body = body.ljust(MAP_SIZE - 4, b"\0")
    return struct.pack("<I", crc32(body)) + body


def parse_mbr(blob: bytes) -> list[MbrPart]:
    count = struct.unpack_from("<I", blob, 0x18)[0]
    out = []
    for i in range(count):
        b = 0x20 + i * 0x80
        _, start, _, length = struct.unpack_from("<4I", blob, b)
        cls = blob[b + 0x10:b + 0x20].split(b"\0")[0].decode("latin1")
        name = blob[b + 0x20:b + 0x30].split(b"\0")[0].decode("latin1")
        ut = struct.unpack_from("<I", blob, b + 0x30)[0]
        tail = bytes(blob[b + 0x34:b + 0x80]).rstrip(b"\0")
        out.append(MbrPart(name, start, length, cls, ut, tail))
    return out


# ---- IMAGEWTY container ------------------------------------------------------

@dataclass
class Item:
    main_type: str
    sub_type: str
    name: str
    data: bytes


def build_imagewty(items: list[Item], header_version: int = 0x0403) -> bytes:
    ENTRY = 0x400
    table_start = 0x400
    data_start = table_start + len(items) * ENTRY
    out = bytearray()
    # 0x60-byte header
    hdr = bytearray(0x400)
    hdr[0:8] = IMAGEWTY_MAGIC
    struct.pack_into("<I", hdr, 0x08, header_version)
    struct.pack_into("<I", hdr, 0x0C, 0x60)          # header_size
    struct.pack_into("<I", hdr, 0x10, 0x100)         # pid-ish fields left 0 elsewhere
    struct.pack_into("<I", hdr, 0x20, ENTRY)         # file_header_size
    struct.pack_into("<I", hdr, 0x3C, len(items))    # num_files
    out += hdr

    off = data_start
    table = bytearray()
    blobs = bytearray()
    for it in items:
        stored = (len(it.data) + 0x1FF) & ~0x1FF
        e = bytearray(ENTRY)
        struct.pack_into("<I", e, 0x00, 0x100)                  # filename_len
        struct.pack_into("<I", e, 0x04, ENTRY)                  # entry_size
        e[0x08:0x10] = _fixed(it.main_type, 8)
        e[0x10:0x20] = _fixed(it.sub_type, 16)
        e[0x24:0x124] = _fixed(it.name, 0x100)
        struct.pack_into("<I", e, 0x124, stored)
        struct.pack_into("<I", e, 0x12C, len(it.data))
        struct.pack_into("<I", e, 0x134, off)
        table += e
        blobs += it.data + b"\0" * (stored - len(it.data))
        off += stored
    out += table + blobs
    return bytes(out)
