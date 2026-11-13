const fs=require('fs'),path=require('path');
const {Resvg}=require('@resvg/resvg-js');
const root=path.resolve(__dirname,'../..');
const read=n=>fs.readFileSync(path.join(root,'design',n+'.dc.html'),'utf8');
const main=read('Main'),more=read('More'),icons={};
for(const [id,name] of Object.entries({cool:'snowflake',heat:'sun',dry:'droplet',fan:'fan',auto:'refresh_ccw'})) {
 const m=main.match(new RegExp(id+": \\{[^\\n]+?icon: '([^']+)'"));
 if(!m)throw Error(id);icons[name]=m[1];
}
for(const [id,name] of Object.entries({eco:'leaf',sleep:'moon',turbo:'zap',light:'lightbulb',clean:'sparkle'})){
 const m=more.match(new RegExp("id: '"+id+"'[^\\n]+?icon: '([^']+)'"));
 if(!m)throw Error(id);icons[name]=m[1];
}
const paths=html=>[...html.matchAll(/<path d="([^"]+)"/g)].map(m=>m[1]);
for(const [name,start] of Object.entries({wifi:'M5 12.55',power:'M12 2v10',minus:'M5 12h14',plus:'M5 12h14M12',wind:'M17.7',layout_grid:'M4 3h5'})){
 icons[name]=paths(main).find(p=>name==='minus'?p==='M5 12h14':p.startsWith(start));
}
icons.chevron_left=paths(read('Settings')).find(p=>p.startsWith('m15'));
icons.chevron_right=paths(read('Settings')).find(p=>p.startsWith('m9'));
icons.check=paths(read('Mode')).find(p=>p.startsWith('M20 6'));
icons.clock=paths(more).find(p=>p.startsWith('M2 12'));
icons.sliders_vertical=paths(more).find(p=>p.startsWith('M4 21'));
let h='#pragma once\n#include <lvgl.h>\n';
for(const [name,d] of Object.entries(icons)){
 if(!d)throw Error('Missing '+name);
 const stroke=name==='check'?2.6:['minus','plus'].includes(name)?2.4:['power','chevron_left','chevron_right'].includes(name)?2.2:2;
 const svg=`<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="white" stroke-width="${stroke}" stroke-linecap="round" stroke-linejoin="round"><path d="${d}"/></svg>`;
 fs.writeFileSync(path.join(root,'assets/icons',name+'.svg'),svg);
 for(const size of [18,20,22,24,28]){
  const raster=new Resvg(svg,{fitTo:{mode:'width',value:size}}).render();
  const rgba=raster.pixels;
  const bytes=Array.from({length:size*size},(_,i)=>rgba[i*4+3]);
  if(!bytes.some(a=>a>0)||!bytes.some(a=>a===0))throw Error('Invalid alpha mask: '+name);
  const symbol=`icon_${name}_${size}`;
  const c=`// Generated from approved mockup paths. Lucide ISC licence: assets/icons/LICENSE.\n#include <lvgl.h>\nstatic const uint8_t pixels[] = {${bytes.join(',')}};\nconst lv_image_dsc_t ${symbol} = { .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .flags = 0, .w = ${size}, .h = ${size}, .stride = ${size} }, .data_size = sizeof(pixels), .data = pixels };\n`;
  fs.writeFileSync(path.join(root,'src/ui/icons',symbol+'.c'),c);
  h+=`LV_IMAGE_DECLARE(${symbol});\n`;
 }
}
fs.writeFileSync(path.join(root,'src/ui/icons/icons.h'),h);
