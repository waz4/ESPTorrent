"""Generate Inter at the sizes/weights used by the approved mockups."""
from pathlib import Path
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont
import subprocess, re
ROOT=Path(__file__).resolve().parents[2]
# Size: weights actually used (large fonts use only their required glyphs).
SIZES={12:[400,500,600,700],13:[400,500,600],14:[400,500,600],15:[500,600],16:[400],17:[600],22:[600],30:[600],34:[600],52:[600],80:[600],96:[300]}
header=['#pragma once','#include <lvgl.h>']
for size,weights in SIZES.items():
 for weight in weights:
  name=f'inter_{size}_{weight}'
  font=instantiateVariableFont(TTFont(ROOT/'assets/fonts/Inter-variable.ttf'),{'wght':weight,'opsz':max(14,min(32,size))},inplace=True)
  # Apply the tnum feature to cmap, since LVGL has no OpenType shaping engine.
  table=font['GSUB'].table
  for record in table.FeatureList.FeatureRecord:
   if record.FeatureTag=='tnum':
    for idx in record.Feature.LookupListIndex:
     for sub in table.LookupList.Lookup[idx].SubTable:
      mapping=getattr(sub,'mapping',{})
      for cmap in font['cmap'].tables:
       if cmap.isUnicode():
        for cp,glyph in list(cmap.cmap.items()):
         if glyph in mapping: cmap.cmap[cp]=mapping[glyph]
  cmap=font.getBestCmap()
  assert len({font['hmtx'][cmap[ord(d)]][0] for d in '0123456789'})==1, 'Non-tabular digits'
  path=ROOT/f'tools/assets/{name}.ttf';font.save(path)
  args=[str(ROOT/'tools/assets/node_modules/.bin/lv_font_conv'),'--font',str(path),'--size',str(size),'--bpp','4','--format','lvgl','--no-compress','--lv-font-name',name,'-o',str(ROOT/f'src/ui/fonts/{name}.c')]
  if size>=52: args+=['--symbols','0123456789-.:° min hOff']
  else: args+=['--range','0x20-0x7e','--symbols','°·—']
  subprocess.run(args,check=True)
  if size >= 52:
   # Match the mockups' line-height:1 even when the subset has no descenders.
   baseline=round(size*(0.5-(font['hhea'].ascent+font['hhea'].descent)/(2*font['head'].unitsPerEm)))
   output=ROOT/f'src/ui/fonts/{name}.c'
   content=output.read_text()
   content=re.sub(r'\.line_height = \d+', f'.line_height = {size}', content)
   content=re.sub(r'\.base_line = \d+', f'.base_line = {baseline}', content)
   output.write_text(content)
  path.unlink()
  header.append(f'LV_FONT_DECLARE({name});')
(ROOT/'src/ui/fonts/fonts.h').write_text('\n'.join(header)+'\n')
