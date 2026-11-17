"""Puts the web page's two fonts into torrent/web/index.html itself, between
its /*FONTS*/ and /*END FONTS*/ marks, so the page needs nothing but the board.

Doto at its heaviest (doto.py), only the characters the figures use; JetBrains Mono at
500 and 700, ASCII and the few signs the labels use. Both as WOFF2 in base64.

  pip install fonttools brotli
  python torrent/tools/embed_web_fonts.py
"""
import base64
import io
import re
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

import doto as doto_font

ROOT = Path(__file__).resolve().parents[2]
PAGE = ROOT / 'torrent/web/index.html'


def woff2(font, text):
    options = subset.Options()
    options.flavor = 'woff2'
    options.layout_features = []
    options.name_IDs = []
    options.notdef_outline = True
    s = subset.Subsetter(options)
    s.populate(text=text)
    s.subset(font)
    out = io.BytesIO()
    font.flavor = 'woff2'
    font.save(out)
    return base64.b64encode(out.getvalue()).decode()


doto = woff2(doto_font.load(), doto_font.CHARS)
MONO_TEXT = ''.join(chr(c) for c in range(0x20, 0x7f)) + '·↓↑…—–↵'
mono = {w: woff2(instantiateVariableFont(TTFont(ROOT / 'assets/fonts/jetbrains-mono/JetBrainsMono-variable.ttf'),
                                         {'wght': w}), MONO_TEXT) for w in (500, 700)}
css = ('/*FONTS*/\n'
       f'@font-face{{font-family:"Doto";font-weight:900;src:url(data:font/woff2;base64,{doto}) format("woff2")}}\n'
       + ''.join(f'@font-face{{font-family:"JBM";font-weight:{w};src:url(data:font/woff2;base64,{d}) format("woff2")}}\n'
                 for w, d in mono.items())
       + '/*END FONTS*/')
page = PAGE.read_text()
page, n = re.subn(r'/\*FONTS\*/.*?/\*END FONTS\*/', lambda m: css, page, flags=re.S)
assert n == 1, 'no /*FONTS*/ marks in the page'
PAGE.write_text(page)
print(f'Doto {len(doto) // 1024} KB, JetBrains Mono {sum(map(len, mono.values())) // 1024} KB, page {len(page) // 1024} KB')
