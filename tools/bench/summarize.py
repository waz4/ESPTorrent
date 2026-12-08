# summarize.py download.csv NAME [FROM TO]: speed and peers for one torrent from poll.sh's log,
# while downloading, optionally between two unix times.
import csv, statistics as st, sys
name = sys.argv[2]; a = int(sys.argv[3]) if len(sys.argv) > 3 else 0; b = int(sys.argv[4]) if len(sys.argv) > 4 else 1 << 62
rows = [r for r in csv.reader(open(sys.argv[1])) if len(r) == 8 and r[1].startswith(name[:12])]
p = [(int(r[0]), int(r[3]), int(r[5]), int(r[6])) for r in rows if r[2] == "downloading" and int(r[3]) > 0 and a <= int(r[0]) < b]
if not p: sys.exit("no rows")
sp = [x[1] / 1024 for x in p]; dt = p[-1][0] - p[0][0]
print(f"{len(p)} samples over {dt} s: median {st.median(sp):.0f} KB/s (min {min(sp):.0f}, max {max(sp):.0f}), "
      f"by bytes {(p[-1][3] - p[0][3]) / max(dt, 1) / 1024:.0f} KB/s, median peers {st.median([x[2] for x in p]):g}")
