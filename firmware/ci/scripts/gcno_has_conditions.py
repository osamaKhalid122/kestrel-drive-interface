#!/usr/bin/env python3
"""Kestrel Drive Interface (KDI-1) - WP8: tell whether a .gcno was built with -fcondition-coverage.

Walks the GCC 14 notes-file record stream and reports whether any GCOV_TAG_CONDS
(0x01470000, gcc/gcov-io.h) record is present. GCC emits that record for every
function when -fcondition-coverage is on, even when the function has no conditions,
so its presence proves the flag independently of the gcov text output.

Layout read by gcc 14.2 gcov.cc (read_graph_file):
    magic, version, stamp, checksum, cwd string (int32 length + bytes, unpadded),
    support_unexecuted_blocks, then records (tag, length, payload).
Record lengths are in bytes. GCOV_TAG_FUNCTION is followed by its announce fields
(ident, lineno_checksum, cfg_checksum, name, artificial, source, 4 line/column
words); its length is not used to skip. Every other record is skipped by length.
A malformed or truncated file is an error, never "flag present".

Exit: 0 tag present, 1 tag absent, 2 unreadable or malformed.
"""
import struct
import sys

GCOV_NOTE_MAGIC = 0x67636E6F  # "gcno"
GCOV_TAG_FUNCTION = 0x01000000
GCOV_TAG_CONDS = 0x01470000


def _read_string(data, pos, endian):
    if pos + 4 > len(data):
        raise ValueError("truncated string length")
    n = struct.unpack_from(endian + "I", data, pos)[0]
    pos += 4
    if pos + n > len(data):
        raise ValueError("truncated string")
    return pos + n


def has_conds(path):
    with open(path, "rb") as fh:
        data = fh.read()
    if len(data) < 16:
        raise ValueError("short gcno")
    if struct.unpack_from("<I", data, 0)[0] == GCOV_NOTE_MAGIC:
        endian = "<"
    elif struct.unpack_from(">I", data, 0)[0] == GCOV_NOTE_MAGIC:
        endian = ">"
    else:
        raise ValueError("bad gcno magic")
    pos = 16  # magic, version, stamp, checksum
    pos = _read_string(data, pos, endian)  # cwd
    pos += 4  # support_unexecuted_blocks
    found = False
    while pos + 8 <= len(data):
        tag, length = struct.unpack_from(endian + "II", data, pos)
        if tag == 0:
            break
        if tag == GCOV_TAG_CONDS:
            found = True
        if tag == GCOV_TAG_FUNCTION:
            pos += 8 + 12
            pos = _read_string(data, pos, endian)
            pos += 4
            pos = _read_string(data, pos, endian)
            pos += 16
            if pos > len(data):
                raise ValueError("truncated function record")
        else:
            pos += 8 + length
            if pos > len(data):
                raise ValueError("record overruns file")
    return found


def main(argv):
    if len(argv) != 2:
        print("usage: gcno_has_conditions.py <file.gcno>", file=sys.stderr)
        return 2
    try:
        return 0 if has_conds(argv[1]) else 1
    except (OSError, ValueError, struct.error) as exc:
        print("ERROR: %s" % exc, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
