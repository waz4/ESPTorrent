import re,sys
on=set(sys.argv[2].split(','))
txt=open(sys.argv[1]).read().replace('\\\n',' ')
stack=[True];srcs=[];cur=None
for line in txt.split('\n'):
    s=line.strip()
    m=re.match(r'^if\s+(!?)(\w+)',s)
    if m:
        v=(m.group(2) in on)!=(m.group(1)=='!'); stack.append(v and stack[-1]); continue
    if s.startswith('else'):
        top=stack.pop(); parent=stack[-1]; stack.append(parent and not top if parent else False); continue
    if s.startswith('endif'): stack.pop(); continue
    if not stack[-1]: continue
    m=re.match(r'^(SRCS|libaria2_la_SOURCES|aria2c_SOURCES)\s*\+?=\s*(.*)',s)
    if m: srcs+= [f for f in m.group(2).split() if f.endswith(('.cc','.c'))]
print('\n'.join(sorted(set(srcs))))
