"""Recover every original Lua AI chunk and build a deduplicated, indexed runtime pack.

Original bytecode is executed by Lua 5.0; unluac output is audit material only.
No proprietary scripts are checked into source control. Requires an unpacked local DSR.
"""
from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import zlib

HEADER = struct.Struct('<4s7I')
RECORD = struct.Struct('<32s64s4I')
MAGIC = b'DSAI'
VERSION = 1


def _fixed(value: str, size: int) -> bytes:
    data = value.encode('ascii')
    if not data or len(data) >= size or '/' in value or '\\' in value or '..' in value:
        raise ValueError(f'invalid AI identifier: {value!r}')
    return data.ljust(size, b'\0')


def check_chunk(data: bytes) -> None:
    # Original DSR is little endian, Lua 5.0, int32, size_t64, instruction32,
    # opcode6/A8/B9/C9, double64. Reject unknown formats rather than converting them.
    if len(data) < 22 or data[:14] != bytes.fromhex('1b4c756150010408040608090908'):
        raise ValueError('unsupported original Lua chunk header')


def pack(records: list[dict], chunks: dict[str, bytes]) -> bytes:
    if not records or len(records) > 1024:
        raise ValueError('invalid AI record count')
    start = HEADER.size + len(records) * RECORD.size
    payload = bytearray()
    offsets = {}
    for digest, chunk in sorted(chunks.items()):
        check_chunk(chunk)
        if hashlib.sha256(chunk).hexdigest() != digest or len(chunk) > 1 << 20:
            raise ValueError('invalid chunk identity/size')
        offsets[digest] = start + len(payload)
        payload.extend(chunk)
    directory = bytearray()
    seen = set()
    for r in records:  # source binder order is significant
        key = (r['archive'], r['entry_id'])
        if key in seen:
            raise ValueError('duplicate archive entry identifier')
        seen.add(key)
        b = chunks[r['sha256']]
        directory.extend(RECORD.pack(_fixed(r['archive'], 32), _fixed(r['name'], 64),
                                     r['entry_id'], offsets[r['sha256']], len(b), zlib.crc32(b)))
    return HEADER.pack(MAGIC, VERSION, HEADER.size, RECORD.size, len(records),
                       start + len(payload), zlib.crc32(directory), zlib.crc32(payload)) + directory + payload


def recover(game: Path, output: Path, classes: Path | None = None) -> dict:
    from soulstruct.containers import Binder
    archives, records, chunks, metadata = [], [], {}, []
    for source in sorted((game / 'script').rglob('*.luabnd.dcx')):
        rel = source.relative_to(game).as_posix()
        archive = source.name.removesuffix('.luabnd.dcx')
        if source.parent.name == 'merge':
            archive = 'merge-' + archive
        archives.append({'file': rel, 'sha256': hashlib.sha256(source.read_bytes()).hexdigest()})
        for entry in Binder.from_path(source).entries:
            b = bytes(entry.data)
            digest = hashlib.sha256(b).hexdigest()
            name = entry.path.replace('\\', '/').rsplit('/', 1)[-1]
            r = dict(archive=archive, source=rel, entry_id=entry.entry_id, name=name,
                     original_path=entry.path, sha256=digest, bytes=len(b))
            if name.endswith('.lua'):
                check_chunk(b)
                records.append(r)
                chunks[digest] = b
            else:
                metadata.append(r)
                dest = output / 'metadata' / (digest + '.bin')
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(b)
    if not records:
        raise ValueError('no original AI archives found')
    output.mkdir(parents=True, exist_ok=True)
    (output / 'chunks').mkdir(exist_ok=True)
    for digest, b in chunks.items():
        (output / 'chunks' / (digest + '.luac')).write_bytes(b)
    statuses = {}
    if classes:
        if not (classes / 'unluac/Main.class').is_file():
            raise ValueError('unluac classes missing')

        def decompile(digest):
            path = output / 'chunks' / (digest + '.luac')
            result = subprocess.run(['java', '-Xmx128m', '-cp', str(classes), 'unluac.Main', str(path)],
                                    capture_output=True, timeout=60, check=False)
            status = dict(returncode=result.returncode, status='failed')
            if result.returncode == 0:
                path.with_suffix('.lua').write_bytes(result.stdout)
                status.update(status='decompiled', source_sha256=hashlib.sha256(result.stdout).hexdigest())
            else:
                path.with_suffix('.stderr').write_bytes(result.stderr)
            return digest, status

        with ThreadPoolExecutor(max_workers=4) as pool:
            statuses = dict(pool.map(decompile, sorted(chunks)))
        for r in records:
            p = output / 'chunks' / (r['sha256'] + '.lua')
            if p.is_file() and statuses[r['sha256']]['status'] == 'decompiled':
                target = output / 'by-archive' / r['archive'] / f"{r['entry_id']:05d}-{r['name']}"
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(p.read_bytes())
                # Static native-call inventory is an audit aid, not proof of runtime coverage.
                import re
                r['native_methods'] = sorted(set(re.findall(r'\b(?:ai|goal):([A-Za-z_]\w*)\(', p.read_text())))
    binary = pack(records, chunks)
    (output / 'original.dai').write_bytes(binary)
    manifest = dict(format='DSAI/1', archives=archives, records=records, metadata=metadata,
                    chunks=statuses, pack_sha256=hashlib.sha256(binary).hexdigest(),
                    summary=dict(archives=len(archives), records=len(records), unique_chunks=len(chunks),
                                 decompiled=sum(s['status'] == 'decompiled' for s in statuses.values()),
                                 failed=sum(s['status'] != 'decompiled' for s in statuses.values())))
    (output / 'manifest.json').write_text(json.dumps(manifest, indent=2, sort_keys=True) + '\n')
    return manifest


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--unluac-classes', type=Path)
    args = p.parse_args()
    result = recover(args.game.resolve(), args.out.resolve(),
                     args.unluac_classes.resolve() if args.unluac_classes else None)
    print(json.dumps(result['summary'], sort_keys=True))
    if result['summary']['failed']:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
