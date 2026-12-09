"""Builds the browser flasher site (GitHub Pages) from flasher/index.html and the
parts tools/release/package.py left in --dist: one ESP Web Tools manifest per
board, the firmware beside it (same origin, so the page can fetch it), and the
web UI's own fonts copied into the page.

  python tools/release/site.py --dist dist --version v1.0.0 \
      --release-url https://github.com/waz4/ESPTorrent/releases/tag/v1.0.0 --out _site
"""
import argparse
import html
import json
import re
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BOARDS = {
    'amoled18': 'Waveshare ESP32-S3-Touch-AMOLED-1.8',
    'lcd349': 'Waveshare ESP32-S3-Touch-LCD-3.49',
}
CHIP_FAMILY = {'esp32s3': 'ESP32-S3'}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dist', default='dist')
    ap.add_argument('--version', required=True)
    ap.add_argument('--release-url', required=True)
    ap.add_argument('--out', default='_site')
    a = ap.parse_args()

    dist, out = ROOT / a.dist, ROOT / a.out
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)

    found = []
    for board, title in BOARDS.items():
        listing = dist / board / 'parts.json'
        if not listing.exists():
            continue
        parts = json.loads(listing.read_text())
        dest = out / 'firmware' / board
        dest.mkdir(parents=True)
        for p in parts['parts']:
            shutil.copyfile(dist / board / p['path'], dest / p['path'])
        manifest = {
            'name': f'ESPTorrent for the {title}',
            'version': a.version,
            # Updating keeps the board's settings (Wi-Fi, lock password) in NVS:
            # the parts leave 0x9000-0xe000 alone, and erasing is the user's choice.
            'new_install_prompt_erase': True,
            'builds': [{
                'chipFamily': CHIP_FAMILY[parts['chip']],
                'parts': [{'path': f'firmware/{board}/{p["path"]}', 'offset': p['offset']} for p in parts['parts']],
            }],
        }
        (out / f'manifest-{board}.json').write_text(json.dumps(manifest, indent=2) + '\n')
        found.append(board)
    if not found:
        raise SystemExit(f'no parts.json under {dist}')

    page = (ROOT / 'flasher/index.html').read_text()
    fonts = re.search(r'/\*FONTS\*/.*?/\*END FONTS\*/', (ROOT / 'web/index.html').read_text(), re.S).group(0)
    page, n = re.subn(r'/\*FONTS\*/.*?/\*END FONTS\*/', lambda m: fonts, page, flags=re.S)
    assert n == 1, 'no /*FONTS*/ marks in flasher/index.html'
    page = page.replace('__VERSION__', html.escape(a.version)).replace('__RELEASE_URL__', html.escape(a.release_url))
    (out / 'index.html').write_text(page)
    (out / '.nojekyll').write_text('')
    print(f'{out}: {", ".join(found)}, {a.version}')


if __name__ == '__main__':
    main()
