"""Doto at its heaviest, with a point and a colon that read as ones.

Doto draws its figures on a grid of dots, 100 units apart in an em of 1000,
five wide and seven tall; each dot is a 90 unit square, 5 units in from its
cell. Its own point is a cross of five dots, which beside figures reads as a
plus ("1.1" as "1+1"), and its colon is two of them. Here the point is a two by
two block on the baseline and the colon two such blocks, each four cells wide
rather than six, as a LED matrix would show them.
"""
from pathlib import Path

from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

TTF = Path(__file__).resolve().parents[2] / 'assets/fonts/doto/Doto-variable.ttf'
CHARS = '0123456789.:-%/ '


def dots(cells):
    pen = TTGlyphPen(None)
    for cx, cy in cells:
        x, y = cx * 100 + 5, cy * 100 + 5
        pen.moveTo((x, y))
        pen.lineTo((x, y + 90))
        pen.lineTo((x + 90, y + 90))
        pen.lineTo((x + 90, y))
        pen.closePath()
    return pen.glyph()


def load():
    font = instantiateVariableFont(TTFont(TTF), {'wght': 900, 'ROND': 0})
    cmap = font.getBestCmap()
    block = lambda row: [(1, row), (2, row), (1, row + 1), (2, row + 1)]
    for ch, cells in (('.', block(0)), (':', block(1) + block(4))):
        name = cmap[ord(ch)]
        font['glyf'][name] = dots(cells)
        font['hmtx'][name] = (400, 105)
    return font
