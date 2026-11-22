"""Checks generated RLE row boundaries and the uploaded asset mapping."""
from pathlib import Path
import re
root=Path(__file__).resolve().parents[1]
s=(root/'pico/apps/lockina/final_art.c').read_text()
arrays={name:[int(x) for x in re.findall(r'\d+',body)] for name,body in re.findall(r'static const \w+ (\w+)\[\] = \{(.*?)\};',s,re.S)}
for name in [k[:-5] for k in arrays if k.endswith('_rows')]:
 rows=arrays[name+'_rows'];data=arrays[name+'_data'];palette=arrays[name+'_palette']
 assert len(rows)==241 and rows[0]==0 and rows[-1]==len(data)
 for y in range(240):
  values=data[rows[y]:rows[y+1]]
  assert len(values)%2==0 and sum(values[0::2])==240
  assert all(0<n<=240 for n in values[0::2])
  assert all(i<len(palette) for i in values[1::2])
 print('PASS',name)
print('All 240 rows of every compressed asset checked.')
