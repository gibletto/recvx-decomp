"""Copies game headers and listed sources, replacing 'unsigned long' (64-bit on PS2) with u_long.
Usage: headers.py DECOMP OUT names..."""
import os, re, sys
d, out, names = sys.argv[1], sys.argv[2], sys.argv[3:]
P = 'ps2/veronica/prog/'
rx = re.compile(r'\bunsigned long\b(?! long)')
def put(path, s):
    if os.path.exists(path) and open(path, encoding='latin-1', newline='').read() == s: return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, 'w', encoding='latin-1', newline='').write(s)
os.makedirs(out + '/a/b/c', exist_ok=True)
for f in os.listdir(d + '/include/' + P):
    if f.endswith('.h'): put(out + '/' + P + f, rx.sub('u_long', open(d + '/include/' + P + f, encoding='latin-1', newline='').read()))
# Zero-initialize variables listed in zero.txt (read uninitialized on some paths)
zero = {}
for l in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'zero.txt')):
    if l.strip() and l[0] != '#': f, fn, v = l.split(); zero.setdefault(f, []).append((fn, v))
bad = []
def start_at_zero(s, f):
    for fn, v in zero.get(f, []):
        done = 0; was = re.compile(r'\b%s(?:\[[^\]]*\])* = \{0\}' % v)
        for m in re.finditer(r'^\w[^\n;]*\b%s\s*\([^;{]*\)[^\n;{]*\s*\{' % fn, s, re.M):
            end = re.search(r'^\}', s[m.end():], re.M); body = s[m.end():m.end() + end.start()]
            if was.search(body): done = 1; break       # a patched file from the last time
            n = 0
            for d in re.finditer(r'(?m)^[ \t]+(?!return\b|goto\b|else\b|case\b)(?:[A-Za-z_]\w*[ \t*]+)+[^;=()\n]*(?:=[^;\n]*)?;', body):
                k = re.search(r'\b%s\b(?:\[[^\]]*\])*(?=[ \t]*[;,])' % v, d[0])     # a declaration, and the name in its list
                if k: n = 1; at = d.start() + k.end(); b = body[:at] + ' = {0}' + body[at:]; break
            if n: s = s[:m.end()] + b + s[m.end() + end.start():]; done = 1; break
        if not done: bad.append('zero.txt: no %s in %s of %s' % (v, fn, f))
    return s
for f in sorted(set(names) | set(zero)):
    src = out + '/' + f; made = os.path.exists(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../patch', f))
    s = open(src if made else d + '/src/' + P + f, encoding='latin-1', newline='').read()
    if not made: s = '#line 1 "%s"\n' % (d + '/src/' + P + f) + s
    put(src, start_at_zero(rx.sub('u_long', s) if f in names else s, f))
if bad: sys.exit('\n'.join(bad))
# Katana headers include each other in mixed case. Generate forwarding headers for case-sensitive file systems.
kat = d + '/include/recvx-decomp-katana/KATANA/Include'
real = {f.lower(): f for f in os.listdir(kat)}
os.makedirs(out + '/case', exist_ok=True)
for folder in (kat, d + '/include/' + P, d + '/src/' + P):
    for f in sorted(os.listdir(folder)):
        if not f.lower().endswith(('.h', '.c')): continue
        for n in re.findall(r'(?m)^[ \t]*#[ \t]*include[ \t]*["<]([^">/\\]+)[">]', open(folder + '/' + f, encoding='latin-1').read()):
            r = real.get(n.lower())
            if r and r != n and n not in os.listdir(folder): put(out + '/case/' + n, '#include "%s"\n' % (os.path.abspath(kat).replace('\\', '/') + '/' + r))
