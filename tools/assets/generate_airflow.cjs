const fs=require('fs'),path=require('path'),{Resvg}=require('@resvg/resvg-js');
const root=path.resolve(__dirname,'../..');let declarations='#pragma once\n#include <lvgl.h>\n';
for(let p=0;p<6;p++){
 const pt=d=>`${66+240*Math.cos(d*Math.PI/180)} ${38+240*Math.sin(d*Math.PI/180)}`;
 const angles=p?[8,24,40,56,72].slice(p-1,p).flatMap(a=>[a-7,a,a+7]):[6,74];
 const wedge=p?'':`<path d="M66 38 L${pt(6)} L${pt(74)} Z" fill="white" fill-opacity="0.16"/>`;
 const svg=`<svg xmlns="http://www.w3.org/2000/svg" width="328" height="110">${wedge}<path d="${angles.map(a=>`M66 38 L${pt(a)}`).join(' ')}" fill="none" stroke="white" stroke-width="3" stroke-linecap="round"/></svg>`;
 const rgba=new Resvg(svg).render().pixels,bytes=Array.from({length:328*110},(_,i)=>rgba[i*4+3]);
 fs.writeFileSync(path.join(root,`src/ui/icons/airflow_${p}.c`),`#include <lvgl.h>\nstatic const uint8_t pixels[]={${bytes}};\nconst lv_image_dsc_t airflow_${p}={.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_A8,.w=328,.h=110,.stride=328},.data_size=sizeof(pixels),.data=pixels};\n`);
 declarations+=`LV_IMAGE_DECLARE(airflow_${p});\n`;
}
fs.writeFileSync(path.join(root,'src/ui/icons/airflow.h'),declarations);
