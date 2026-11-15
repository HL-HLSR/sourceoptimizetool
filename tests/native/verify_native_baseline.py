"""Offline assertions against the user's own exact engine; no engine source."""
import argparse
import hashlib
import json
import struct
from pathlib import Path

KNOWN = "8b926f2832555354ea40a73aa607762605323b119c27453e80ed1b865920de46"


def verify(path: Path):
    data = path.read_bytes()
    actual = hashlib.sha256(data).hexdigest()
    assert actual == KNOWN, "unsupported engine SHA-256"
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[:2] == b"MZ" and data[pe:pe+4] == b"PE\0\0"
    machine, count = struct.unpack_from("<HH", data, pe+4)
    opt_size = struct.unpack_from("<H", data, pe+20)[0]
    assert machine == 0x14C and struct.unpack_from("<H", data, pe+24)[0] == 0x10B
    base = struct.unpack_from("<I", data, pe+24+28)[0]
    sections = []
    for i in range(count):
        at = pe + 24 + opt_size + i*40
        size, rva, raw_size, raw = struct.unpack_from("<IIII", data, at+8)
        flags = struct.unpack_from("<I", data, at+36)[0]
        sections.append((rva, size, raw, raw_size, flags))

    def read(rva, size):
        for start, virtual_size, raw, raw_size, flags in sections:
            if start <= rva and rva-start+size <= raw_size:
                return data[raw+rva-start:raw+rva-start+size]
        raise AssertionError(f"unbacked RVA {rva:#x}")

    sites = {
        0x1B1950: b"\x55\x8b\xec\x8b\x0d" + struct.pack("<I", base+0x611978),
        0xF13D0: b"\x55\x8b\xec\xa1" + struct.pack("<I", base+0x588E84),
        0xB960F: b"\x03\x05" + struct.pack("<I", base+0x6125F8) + b"\xa3" + struct.pack("<I", base+0x587478),
    }
    results = {}
    for rva, expected in sites.items():
        got = read(rva, len(expected))
        assert got == expected, f"authored exact context changed {rva:#x}"
        results[f"{rva:#x}"] = got.hex()
    for ret, target in [(0x1B444E, 0x1B1950), (0xF1947, 0xF13D0), (0xF195D, 0xF13D0), (0xF1982, 0xF13D0)]:
        call = read(ret-5, 5)
        assert call[0] == 0xE8 and ret + struct.unpack_from("<i", call, 1)[0] == target
        results[f"caller-return-{ret:#x}"] = f"{target:#x}"
    for address, size in [(0x611978, 0xC90), (0x485480, 0x100000), (0x587478, 4), (0x3BB000, 1024), (0x588450, 1024)]:
        assert any(rva <= address and address-rva+size <= virtual_size and flags & 0x80000000 for rva, virtual_size, raw, raw_size, flags in sections)
    return {"passed": True, "source": str(path), "sha256": actual, "image_base": f"{base:#x}", "contexts": results,
            "source_provenance": "prior authored probes plus exact owned PE bytes; no engine source read"}


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("engine", type=Path)
    p.add_argument("--output", type=Path)
    args = p.parse_args()
    result = verify(args.engine)
    # Verify that unsupported builds fail before any offset is used.
    import tempfile
    with tempfile.TemporaryDirectory() as folder:
        wrong = Path(folder)/"wrong.dll"
        wrong.write_bytes(b"unsupported build")
        try:
            verify(wrong)
        except AssertionError:
            result["unsupported_build_rejected"] = True
        else:
            raise AssertionError("unsupported build accepted")
    text = json.dumps(result, indent=2)
    if args.output:
        args.output.write_text(text+"\n", encoding="utf-8")
    print(text)
