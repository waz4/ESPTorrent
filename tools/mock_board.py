"""A stand-in for the board: serves web/index.html and a made-up /api, for checking the page."""
import http.server, json, sys, time, urllib.parse, math
PAGE = sys.argv[1]
GB = 1 << 30; MB = 1 << 20
T0 = time.time()
L = [
 dict(gid='a'*16, name='Sintel (2010) 4K', state='downloading', total=int(3.9*GB), done=int(2.4*GB), uploaded=120*MB, down=int(1.8*MB), up=96*1024, peers=12, files=9, picked=4, error=0, finished=0, ratio=1.0, choosing=False, checking=False, no_seed=False),
 dict(gid='b'*16, name='archlinux-2026.11.01-x86_64', state='metadata', total=0, done=0, uploaded=0, down=0, up=0, peers=3, files=0, picked=0, error=0, finished=0, ratio=1.0, choosing=False, checking=False, no_seed=False),
 dict(gid='c'*16, name='ubuntu-24.04.1-desktop-amd64.iso', state='seeding', total=int(5.8*GB), done=int(5.8*GB), uploaded=int(3.7*GB), down=0, up=310*1024, peers=7, files=1, picked=1, error=0, finished=1794000000, ratio=1.0, choosing=False, checking=False, no_seed=False),
 dict(gid='d'*16, name='Big Buck Bunny (2008) 1080p', state='paused', total=690*MB, done=214*MB, uploaded=0, down=0, up=0, peers=0, files=3, picked=3, error=0, finished=0, ratio=1.0, choosing=False, checking=False, no_seed=False),
 dict(gid='e'*16, name='Tears of Steel', state='done', total=int(1.2*GB), done=int(1.2*GB), uploaded=int(1.3*GB), down=0, up=0, peers=0, files=2, picked=2, error=0, finished=1794000000, ratio=1.0, choosing=False, checking=False, no_seed=False),
 dict(gid='f'*16, name='Cosmos Laundromat - First Cycle', state='paused', total=int(2.1*GB), done=0, uploaded=0, down=0, up=0, peers=0, files=6, picked=6, error=0, finished=0, ratio=1.0, choosing=True, checking=False, no_seed=False),
 dict(gid='0'*16, name='Elephants Dream', state='error', total=800*MB, done=96*MB, uploaded=0, down=0, up=0, peers=0, files=1, picked=1, error=9, finished=0, ratio=1.0, choosing=False, checking=False, no_seed=False),
]
LOCK = [False]
TS = dict(on=False, state='off', ip='', name='esptorrent', key=False, peers=0, dropped_in=0, dropped_out=0, bound=0, refused=0, login='')
SET = dict(down=3, up=1, night=False, seed=2, running=1, brightness=60, sleep=1)
AUTO = dict(watch=True, dir='watch', rss=True, every=1, busy=False,
  feeds=[dict(url='https://example.org/feed.xml', inc='bunny|sintel', exc='720p', note='14:02 · 20 items, 2 match, 1 added')],
  log=['14:01 sintel.torrent: added', '14:02 Big Buck Bunny 1080p: added'])
FILES = [dict(i=1, path='Sintel.2010.4K.mkv', len=int(3.6*GB), done=int(2.3*GB), sel=True)] + \
  [dict(i=2+k, path='Subtitles/sintel_%s.srt' % l, len=40*1024, done=40*1024 if k < 2 else 0, sel=k < 3) for k, l in enumerate(['en','pt','es','fr','de','it'])] + \
  [dict(i=8, path='Extras/Making of.mp4', len=300*MB, done=0, sel=False), dict(i=9, path='Extras/poster.png', len=10*MB, done=0, sel=False)]
class H(http.server.BaseHTTPRequestHandler):
    def js(self, o, code=200):
        b = json.dumps(o).encode(); self.send_response(code); self.send_header('Content-Type', 'application/json'); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
    def do(self):
        u = urllib.parse.urlparse(self.path); q = urllib.parse.parse_qs(u.query)
        n = int(self.headers.get('Content-Length') or 0); form = urllib.parse.parse_qs(self.rfile.read(n).decode('latin1')) if n else {}
        if not u.path.startswith('/api/'):
            b = open(PAGE, 'rb').read(); self.send_response(200); self.send_header('Content-Type', 'text/html; charset=utf-8'); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b); return
        p = u.path[5:]
        if p == 'state':
            t = time.time() - T0; a = L[0]
            if a['state'] == 'downloading':
                a['down'] = int((1.6 + 0.9 * math.sin(t / 5)) * MB); a['done'] = min(a['total'], a['done'] + a['down'])
            down = sum(x['down'] for x in L if x['state'] == 'downloading'); up = sum(x['up'] for x in L)
            running = sum(1 for x in L if x['state'] in ('downloading', 'waiting', 'metadata'))
            paused = sum(1 for x in L if x['state'] == 'paused' and not x['choosing'])
            return self.js(dict(down=down, up=up, sd=True, ram=False, sd_total=64*GB, sd_free=int(21.4*GB), seq=int(t), list=L, settings=SET, locked=LOCK[0],
                                running=running, paused=paused, ssid='Home Wi-Fi', ip='192.168.1.42'))
        if p == 'files': return self.js(dict(files=FILES))
        if p == 'browse':
            path = q.get('path', [''])[0]
            return self.js(dict(items=[dict(name='Sintel (2010) 4K', dir=True, partial=True), dict(name='Tears of Steel', dir=True, partial=False), dict(name='ubuntu-24.04.1-desktop-amd64.iso', dir=False, size=int(5.8*GB), partial=False)] if not path else [dict(name='tears_of_steel_1080p.mkv', dir=False, size=int(1.2*GB), partial=False), dict(name='readme.txt', dir=False, size=2048, partial=False)]))
        if p == 'act':
            g = form['gid'][0]; d = form['do'][0]
            for x in L:
                if x['gid'] == g:
                    if d == 'pause': x['state'] = 'paused'; x['down'] = 0
                    elif d == 'resume': x['state'] = 'downloading' if x['done'] < x['total'] else 'seeding'
                    elif d in ('remove', 'delete'): L.remove(x)
                    elif d == 'retry': x['state'] = 'downloading'
            return self.js({})
        if p == 'all':  # pause or resume every download (seeding ones keep seeding)
            d = form['do'][0]
            for x in L:
                if d == 'pause' and x['state'] in ('downloading', 'waiting', 'metadata'): x['state'] = 'paused'; x['down'] = 0
                elif d == 'resume' and x['state'] == 'paused' and not x['choosing']: x['state'] = 'downloading'
            return self.js({})
        if p == 'select':
            for x in L:
                if x['gid'] == form['gid'][0]: x['choosing'] = False; x['state'] = 'downloading'
            return self.js({})
        if p == 'settings':
            for k, v in form.items(): SET[k] = bool(int(v[0])) if k == 'night' else int(v[0])
            return self.js({})
        if p == 'autoadd':
            for k in ('watch', 'rss'):
                if k in form: AUTO[k] = form[k][0] == '1'
            if 'dir' in form: AUTO['dir'] = form['dir'][0]
            if 'every' in form: AUTO['every'] = int(form['every'][0])
            if 'feeds' in form:
                AUTO['feeds'] = [dict(url=(l.split('\t') + ['', ''])[0], inc=(l.split('\t') + ['', ''])[1], exc=(l.split('\t') + ['', ''])[2], note='') for l in form['feeds'][0].split('\n') if l.strip()]
            if 'now' in form: AUTO['log'].append(time.strftime('%H:%M') + ' Checked')
            return self.js(AUTO)
        if p == 'lock':
            if form['on'][0] == '0' and form.get('password', [''])[0] != 'test': return self.js(dict(error='The password is wrong.'), 403)
            LOCK[0] = form['on'][0] == '1'; return self.js({})
        if p == 'tailnet':
            if form:
                if form.get('on', [''])[0] == '0': TS.update(on=False, state='off', ip='')
                else:
                    if form.get('password', [''])[0] != 'test': return self.js(dict(error='The password is wrong.'), 403)
                    if 'key' in form: TS['key'] = True
                    if 'name' in form: TS['name'] = form['name'][0]
                    TS.update(on=True, state='connected', ip='100.101.102.103', peers=3)
            return self.js(TS)
        if p == 'magnet':
            L.insert(0, dict(gid='%016x' % int(time.time()), name='New magnet', state='metadata', total=0, done=0, uploaded=0, down=0, up=0, peers=1, files=0, picked=0, error=0, finished=0, ratio=1.0, choosing=False, checking=False, no_seed=False)); return self.js({})
        return self.js({})
    do_GET = do_POST = do
    def log_message(self, *a): pass
http.server.ThreadingHTTPServer(('127.0.0.1', 8378), H).serve_forever()
