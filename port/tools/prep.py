#!/usr/bin/env python3
"""Applies a patch file to a copy of a decompiled source file.

Usage: prep.py source.c patchfile out.c

Patch file sections:
  @@func NAME        replace the definition of NAME
  @@drop NAME ...    remove these functions
  @@asm FUNC N       replace the Nth asm statement in FUNC (from 1)
  @@sub [COUNT]      OLD, a line '==>', NEW; OLD must occur COUNT times (default 1)
  @@re COUNT         same with a regular expression
  @@top              insert after the includes
Fails if a section doesn't match exactly.
"""
import re, sys

def die(m):
    sys.exit("prep: " + m)

def skip(s, i):
    """i at a quote or comment start: the index after it, else i."""
    if s.startswith('//', i):
        j = s.find('\n', i); return len(s) if j < 0 else j
    if s.startswith('/*', i):
        j = s.find('*/', i + 2); return len(s) if j < 0 else j + 2
    if s[i] in '"\'':
        q = s[i]; j = i + 1
        while j < len(s) and s[j] != q:
            j += 2 if s[j] == '\\' else 1
        return j + 1
    return i

def match(s, i, a, b):
    """i at the opening a: the index after its closing b."""
    n = 0
    while i < len(s):
        j = skip(s, i)
        if j != i:
            i = j; continue
        if s[i] == a: n += 1
        elif s[i] == b:
            n -= 1
            if n == 0: return i + 1
        i += 1
    die("unbalanced " + a)

def find(s, name):
    r = [m for m in re.finditer(r'(?m)^[A-Za-z_][^\n;{}=]*?\b' + re.escape(name) + r'\s*\(', s)]
    out = []
    for m in r:
        e = match(s, m.end() - 1, '(', ')')
        k = e
        while True:
            while k < len(s) and s[k].isspace(): k += 1
            j = skip(s, k) if k < len(s) and s[k] == '/' else k
            if j == k: break
            k = j
        if k < len(s) and s[k] == '{':
            out.append((m.start(), match(s, k, '{', '}')))
    if len(out) != 1: die("%s: %d definitions" % (name, len(out)))
    return out[0]

def main():
    src, pat, dst = sys.argv[1:4]
    s = open(src, encoding='latin-1', newline='').read().replace('\r\n', '\n')
    p = open(pat, encoding='latin-1').read().replace('\r\n', '\n')
    done = {}   # asm statements already replaced in a function: sections go in order, all of them from the first
    for sec in re.split(r'(?m)^@@', p)[1:]:
        head, _, body = sec.partition('\n')
        w = head.split()
        if w[0] == 'func':
            a, b = find(s, w[1]); s = s[:a] + body.rstrip('\n') + s[b:]
        elif w[0] == 'drop':
            for n in w[1:]:
                a, b = find(s, n); s = s[:a] + s[b:]
        elif w[0] == 'asm':
            a, b = find(s, w[1]); n = int(w[2]); i = a; k = done.get(w[1], 0); done[w[1]] = n
            m = None
            while i < b:
                j = skip(s, i)
                if j != i: i = j; continue
                m = re.match(r'asm\s+volatile\s*', s[i:b])
                if m and not (s[i-1].isalnum() or s[i-1] == '_'):
                    o = i + m.end()
                    e = match(s, o, s[o], ')' if s[o] == '(' else '}')
                    k += 1
                    if k == n:
                        while e < b and s[e] in ' \t\n': e += 1
                        if s[e] == ';': e += 1
                        break
                    i = e; continue
                i += 1
            else: die("%s: asm %d not found" % (w[1], n))
            s = s[:i] + '{\n' + body.rstrip('\n') + '\n}' + s[e:]
        elif w[0] == 'sub':
            want = int(w[1]) if len(w) > 1 else 1
            old, sep, new = body.partition('\n==>\n')
            if not sep: die("sub without ==>")
            new = new.rstrip('\n')
            if s.count(old) != want: die("%s: %d of %r" % (src, s.count(old), old[:60]))
            s = s.replace(old, new)
        elif w[0] == 're':
            old, sep, new = body.partition('\n==>\n')
            if not sep: die("re without ==>")
            s, n = re.subn(old, new.rstrip('\n'), s)
            if n != int(w[1]): die("%s: %d of /%s/" % (src, n, old[:60]))
        elif w[0] == 'top':
            m = list(re.finditer(r'(?m)^#include[^\n]*\n', s))
            i = m[-1].end() if m else 0
            s = s[:i] + body + s[i:]
        else: die("unknown section " + w[0])
    s = '#line 1 "%s"\n' % dst.replace('\\', '/') + s
    try:
        if open(dst, encoding='latin-1', newline='').read() == s: return
    except OSError: pass
    open(dst, 'w', encoding='latin-1', newline='\n').write(s)
main()
