"""Packs one built PlatformIO environment for a release: the four images the
board's flash takes (bootloader, partition table, boot_app0, app), each at the
offset PlatformIO itself flashes it to, and the same four merged into one image
that goes at 0x0.

The offsets come from `pio project metadata` (what `pio run -t upload` uses),
not from this file, and are checked against the partition table the build
produced: the app must sit at the first app partition and boot_app0 on otadata.

  pio run -e torrent
  python tools/release/package.py --env torrent --board amoled18 --version v1.0.0 --out dist

Writes, in --out:
  esptorrent-<board>-<version>.bin                 merged image, flash at 0x0
  esptorrent-<board>-<version>-parts.zip           the four parts and flash_args
  <board>/{bootloader,partitions,boot_app0,firmware}.bin and <board>/parts.json
"""
import argparse
import json
import shutil
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ESPTOOL = Path.home() / '.platformio/packages/tool-esptool/esptool'


def metadata(env):
    out = subprocess.run(['pio', 'project', 'metadata', '-e', env, '--json-output'],
                         cwd=ROOT, check=True, capture_output=True, text=True).stdout
    return json.loads(out)[env]


def partition_table(path):
    """(name, type, subtype, offset, size) of each entry in a built partitions.bin."""
    data = Path(path).read_bytes()
    rows = []
    for i in range(0, len(data), 32):
        magic, ptype, subtype, offset, size = struct.unpack_from('<HBBII', data, i)
        if magic != 0x50AA:  # 0xEBEB is the MD5 entry, 0xFFFF the end
            break
        name = data[i + 12:i + 28].split(b'\0')[0].decode()
        rows.append((name, ptype, subtype, offset, size))
    return rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--env', required=True)
    ap.add_argument('--board', required=True, help='short name used in file names, e.g. amoled18')
    ap.add_argument('--version', required=True)
    ap.add_argument('--chip', default='esp32s3')
    ap.add_argument('--out', default='dist')
    a = ap.parse_args()

    meta = metadata(a.env)
    extra = meta['extra']
    app = Path(meta['prog_path']).with_suffix('.bin')
    app_offset = int(extra['application_offset'], 16)
    # The offset is a hex string, or a plain 0 from an ESP-IDF build (torrent_fast).
    images = {Path(img['path']).name: (int(str(img['offset']), 0), Path(img['path'])) for img in extra['flash_images']}
    # Arduino's otadata image is boot_app0.bin (boot app0); ESP-IDF's is
    # ota_data_initial.bin, blank, which boots app0 too. Both ship as boot_app0.
    if 'ota_data_initial.bin' in images and 'boot_app0.bin' not in images:
        images['boot_app0.bin'] = images.pop('ota_data_initial.bin')
    parts = [('bootloader', *images['bootloader.bin']),
             ('partitions', *images['partitions.bin']),
             ('boot_app0', *images['boot_app0.bin']),
             ('firmware', app_offset, app)]
    if len(images) != 3:
        sys.exit(f'unexpected extra flash images: {sorted(images)}')
    # `pio project metadata` wipes .pio/build when the project's checksum moved
    # since the last build: it covers the source files under lib/, and a library
    # that fetches its sources during the build (lib/microlink) moves it on a
    # fresh clone. Build again then; the offsets above don't change.
    if not all(src.is_file() for _, _, src in parts):
        print('build output gone after `pio project metadata`: building again', flush=True)
        subprocess.run(['pio', 'run', '-e', a.env], cwd=ROOT, check=True)

    table = partition_table(images['partitions.bin'][1])
    first_app = next(off for _, t, _, off, _ in table if t == 0)
    otadata = next(off for _, t, s, off, _ in table if t == 1 and s == 0)
    app_size = next(size for _, t, _, off, size in table if t == 0 and off == first_app)
    for name, t, s, off, size in table:
        print(f'  {name:<9} type {t} subtype {s:#04x} at {off:#08x}, {size:#08x} bytes')
    if app_offset != first_app:
        sys.exit(f'app offset {app_offset:#x} is not the first app partition {first_app:#x}')
    if images['boot_app0.bin'][0] != otadata:
        sys.exit(f'boot_app0 offset {images["boot_app0.bin"][0]:#x} is not otadata {otadata:#x}')
    if app.stat().st_size > app_size:
        sys.exit(f'{app} is {app.stat().st_size} bytes, the app partition {app_size}')

    out = ROOT / a.out
    board_dir = out / a.board
    board_dir.mkdir(parents=True, exist_ok=True)
    listing = []
    for name, offset, src in parts:
        shutil.copyfile(src, board_dir / f'{name}.bin')
        listing.append({'name': name, 'offset': offset, 'path': f'{name}.bin'})
        print(f'{offset:#08x}  {name:<10} {src}')
    (board_dir / 'parts.json').write_text(json.dumps({'version': a.version, 'chip': a.chip, 'parts': listing}, indent=2) + '\n')

    stem = f'esptorrent-{a.board}-{a.version}'
    merged = out / f'{stem}.bin'
    # Headers stay as the build wrote them (flash mode, frequency and size from
    # platformio.ini), as `pio run -t upload` leaves them; the gaps are 0xFF.
    cmd = [str(ESPTOOL) if ESPTOOL.exists() else 'esptool', '--chip', a.chip, 'merge-bin', '-o', str(merged)]
    for name, offset, _ in parts:
        cmd += [hex(offset), str(board_dir / f'{name}.bin')]
    subprocess.run(cmd, check=True)

    flash_args = ' '.join(f'{p["offset"]:#x} {p["path"]}' for p in listing)
    with zipfile.ZipFile(out / f'{stem}-parts.zip', 'w', zipfile.ZIP_DEFLATED) as z:
        for p in listing:
            z.write(board_dir / p['path'], f'{stem}/{p["path"]}')
        z.writestr(f'{stem}/flash_args', flash_args + '\n')
        z.writestr(f'{stem}/README.txt',
                   f'ESPTorrent {a.version} for {a.board} ({a.chip}).\n\n'
                   f'  esptool --chip {a.chip} write-flash {flash_args}\n\n'
                   f'or the merged image in one go:\n\n'
                   f'  esptool --chip {a.chip} write-flash 0x0 {stem}.bin\n')
    print(f'{merged}: {merged.stat().st_size} bytes')


if __name__ == '__main__':
    main()
