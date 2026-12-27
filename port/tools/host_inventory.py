#!/usr/bin/env python3
"""OG-287: the host-method inventory (port/host_inventory.json, port/HOST_INVENTORY.md).

Successor of the OG-184 scripts (port/build/reviews/OG-184: parse_hosts.py, impls.py,
build_inventory.py, classify.py, final.py, verify.py), in one reproducible file. Standard library
only. Run from the repository root:

    python -I port/tools/host_inventory.py              # regenerate both files
    python -I port/tools/host_inventory.py --check      # exit 1 when either file or an evidence row is stale
    python -I port/tools/host_inventory.py --hash NAME  # hashes for port/host_inventory_evidence.tsv
    python -I port/tools/host_inventory.py --port port \\
        --functions games/gangstar-wch/config/functions.tsv --queue port/WORK_QUEUE.json \\
        --json port/host_inventory.json --md port/HOST_INVENTORY.md

functions.tsv comes from the games/gangstar-wch submodule (read only). Every count in the output
is computed here; nothing is typed by hand. HOST_INVENTORY.md is regenerated in place: only the
sections delimited by `<!-- BEGIN GENERATED: name -->` / `<!-- END GENERATED: name -->` markers,
the `### Kxx` cluster headings and each cluster's method table (its own markers) are rewritten; every
other line (hand-written prose, per-cluster status notes) is kept verbatim. The first run over the
unmarked OG-184 document locates those sections by their headings and inserts the markers.
The last column of each cluster method table, "Notes", is hand-written: it is carried verbatim from the
current document by `Interface::method` (from an OG-184-format table, the hand-edited "Native owner" /
"Prod impl" cells become the note). A note whose method is gone is listed under "Hand notes without a
host method" instead of being dropped.

Rules (details in HOST_INVENTORY.md "How the inventory was computed" and the generated
"Generator rules" section):
* Interface: a class in port/*.h with a pure virtual (`virtual ... = 0;`, or a `... override = 0;`
  redeclaration).
* Implementation: a class in port/ or port/tests/ whose transitive bases include the interface
  (nested `struct A::B final : I` included; test override macros `#define M(x) x override {...}`
  expanded). Each production body is classified (throw / mixed / real / empty / ...), and a
  one-statement body that forwards to a same-file-family class method is followed one hop. This decides the role
  and the open-method "backing" only; the status follows every hop (below).
* Role: an interface is a *host* when OG-184 classified it so (the frozen 71-interface baseline
  below), or when the port's library classes (production code outside world_host_* / world_session*,
  the application files and the fallbacks) do not implement it natively (the OG-184 75% rule).
  Everything else is a *seam*.
* Status (every method, OG-656): the one on the production path `session`. It comes from every throw of the body and
  of the bodies it forwards to (any number of hops), each put in one class: guard, unported, undecided, or the mark
  of a row in port/host_inventory_evidence.tsv. Only a guard rule or an evidence row takes a method out of partial /
  strict. The city_* sources are not part of the program since OG-746: their bodies are on no path.
* Cluster (every host method): the OG-184 assignment for the baseline interfaces; for newer
  interfaces an explicit entry, else the first `Kxx` named in the interface's doc comment, else the
  cluster that reserves the declaring header.
* Acceptance gate: host methods of the interfaces RetailWorldSession reaches (named in
  world_session.h/.cpp or in the world_host_*.h headers it includes, transitively, plus their
  bases) whose session status is strict, noop or unbound; owner = the WORK_QUEUE.json task that names the
  strict stop's address, else the interface / method, else the strict stop's file, else the
  cluster's own task.
"""
import argparse
import bisect
import glob
import hashlib
import json
import os
import re
import sys
from collections import Counter, OrderedDict, defaultdict

# =================================================================== C++ scanning


def strip(text):
    """Blank out comments and string/char literals, preserving offsets and newlines."""
    out = list(text)
    i, n = 0, len(text)
    comments = []
    while i < n:
        c = text[i]
        if text.startswith('//', i):
            j = text.find('\n', i)
            j = n if j < 0 else j
            comments.append((i, j, text[i + 2:j]))
            for k in range(i, j):
                out[k] = ' '
            i = j
        elif text.startswith('/*', i):
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            comments.append((i, j, text[i + 2:j - 2]))
            for k in range(i, j):
                if out[k] != '\n':
                    out[k] = ' '
            i = j
        elif c == '"' or (c == "'" and not (i > 0 and (text[i - 1].isalnum()))):
            if c == '"' and i > 0 and text[i - 1] == 'R':
                m = re.match(r'"([^(]*)\(', text[i:])
                end = text.find(')' + m.group(1) + '"', i)
                j = end + len(m.group(1)) + 2
            else:
                j = i + 1
                while j < n and text[j] != c and text[j] != '\n':
                    if text[j] == '\\':
                        j += 1
                    j += 1
                j += 1
            for k in range(i + 1, min(j - 1, n)):
                if out[k] != '\n':
                    out[k] = ' '
            i = j
        else:
            i += 1
    return ''.join(out), comments


def match_brace(s, i):
    d = 0
    for j in range(i, len(s)):
        if s[j] == '{':
            d += 1
        elif s[j] == '}':
            d -= 1
            if d == 0:
                return j
    return len(s) - 1


def match_paren(s, i):
    d = 0
    for j in range(i, len(s)):
        if s[j] == '(':
            d += 1
        elif s[j] == ')':
            d -= 1
            if d == 0:
                return j
    return len(s) - 1


# `struct A::B final : I {` (nested definitions out of their enclosing class) included.
CLASS_RE = re.compile(r'\b(class|struct)\s+((?:\w+::)*\w+)\s*(final\s*)?(:\s*([^{;()]*?))?\s*\{')


def classes_in(s):
    res = []
    for m in CLASS_RE.finditer(s):
        name = m.group(2).split('::')[-1]
        ob = m.end() - 1
        cb = match_brace(s, ob)
        bases = []
        if m.group(5):
            for b in m.group(5).split(','):
                b = re.sub(r'\b(public|private|protected|virtual)\b', '', b).strip()
                targs = re.search(r'<(.*)>', b)
                b = re.sub(r'<.*', '', b).strip()
                # a port mixin template over its argument (`RetailWorldCharacterCombatForward<RetailNpcCombatHost>`,
                # `template <class Base> class ... : public Base`): the argument is a base too
                if targs and b.split('::')[-1].startswith('Retail'):
                    bases += [a for a in re.findall(r'\b(Retail\w+)\b', targs.group(1)) if a != name]
                b = b.split('::')[-1]
                if re.fullmatch(r'\w+', b or ''):
                    bases.append(b)
        res.append(dict(name=name, start=m.start(), open=ob, close=cb, bases=bases))
    return res


def innermost(classes, pos):
    best = None
    for c in classes:
        if c['open'] < pos < c['close']:
            if best is None or c['open'] > best['open']:
                best = c
    return best


class LineIndex:
    def __init__(self, text):
        self.starts = [0] + [m.end() for m in re.finditer('\n', text)]

    def __call__(self, pos):
        lo, hi = 0, len(self.starts)
        while lo + 1 < hi:
            mid = (lo + hi) // 2
            if self.starts[mid] <= pos:
                lo = mid
            else:
                hi = mid
        return lo + 1


PV_RE = re.compile(r'\bvirtual\s+([^;{}]*?)\)\s*((?:const|noexcept|&|\s)*)\s*=\s*0\s*;', re.S)
PV2_RE = re.compile(r'(?m)^[ \t]*((?!virtual\b)[A-Za-z_][^;{}]*?)\)\s*((?:const|noexcept|&|\s)*)\boverride\s*=\s*0\s*;')


def comment_above(raw_lines, line):
    above = []
    k = line - 2
    while k >= 0:
        t = raw_lines[k].strip()
        if t.startswith('//'):
            above.insert(0, t[2:].strip())
            k -= 1
        else:
            break
    return above


MACRO_RE = re.compile(r'^\s*#define\s+(\w+)\((\w+|\.\.\.)\)\s+(\w+)\s+override\s*(\{.*\})\s*$')


def find_macros(files):
    """Override-generating macros: `#define M(x) x override { body }` (OG158_UNREACHED, OG115_NO, ...)."""
    macros = {}
    for path in files:
        for line in open(path, encoding='utf-8', errors='replace'):
            m = MACRO_RE.match(line)
            if m and (m.group(3) == m.group(2) or (m.group(2) == '...' and m.group(3) == '__VA_ARGS__')):
                macros[m.group(1)] = m.group(4)
    return macros


def macro_texts(files):
    """{name: [text of each definition]} of the function-like macros."""
    out = defaultdict(list)
    for path in files:
        text = open(path, encoding='utf-8', errors='replace').read()
        for m in re.finditer(r'(?m)^[ \t]*#[ \t]*define[ \t]+(\w+)\([^)\n]*\)((?:.*\\\r?\n)*.*)$', text):
            out[m.group(1)].append(strip(re.sub(r'\\\r?\n', '\n', m.group(2)))[0])
    return out


def expand_macros(text, macros):
    if not macros:
        return text
    out = []
    for line in text.split('\n'):
        st = line.strip()
        if st.startswith('#define'):
            out.append('')
            continue
        for mac, body in macros.items():
            if st.startswith(mac + '('):
                i = line.index(mac + '(') + len(mac)
                j = match_paren(line, i)
                line = line[:line.index(mac)] + line[i + 1:j] + ' override ' + body + line[j + 1:]
                break
        out.append(line)
    return '\n'.join(out)


METHOD_RE = re.compile(r'(~?\w+)\s*\(')


def scan_class_methods(s, raw, c, line_of):
    """{name: [ {line, body, params, override} ]}: every member function declared / defined in the
    class body (nested class bodies skipped)."""
    bs = s[c['open'] + 1:c['close']]
    off = c['open'] + 1
    methods = {}
    i = 0
    while i < len(bs):
        ch = bs[i]
        if ch == '{':
            i = match_brace(bs, i) + 1
            continue
        if (ch.isalpha() or ch in '_~') and (i == 0 or not (bs[i - 1].isalnum() or bs[i - 1] == '_')):
            m = METHOD_RE.match(bs, i)
            if m and m.group(1) not in ('if', 'for', 'while', 'switch', 'return', 'sizeof', 'decltype',
                                        'alignas', 'static_assert', 'noexcept', 'operator'):
                p = m.end() - 1
                q = match_paren(bs, p)
                k = q + 1
                while k < len(bs) and bs[k] not in '{;':
                    if bs[k] == '(':
                        k = match_paren(bs, k)
                    k += 1
                tail = bs[q + 1:k]
                ovr = bool(re.search(r'\b(override|final)\b', tail))  # `void f() final;` overrides too
                if k < len(bs) and not re.search(r'=\s*0\s*$', tail.strip()):
                    name = m.group(1)
                    if bs[k] == '{':
                        e = match_brace(bs, k)
                        methods.setdefault(name, []).append(dict(line=line_of(off + i), body=raw[off + k:off + e + 1],
                                                                 override=ovr))
                        i = e + 1
                    else:
                        methods.setdefault(name, []).append(dict(line=line_of(off + i), body=None, override=ovr))
                        i = k + 1
                    continue
                i = m.end()
                continue
            while i < len(bs) and (bs[i].isalnum() or bs[i] == '_'):
                i += 1
            continue
        i += 1
    return methods


# =================================================================== function index (OG-656)

NOT_FUNCTION = {'if', 'for', 'while', 'switch', 'catch', 'return', 'sizeof', 'decltype', 'alignas', 'static_assert',
                'noexcept', 'throw', 'new', 'delete', 'constexpr', 'defined', 'requires'}
FUNC_NAME = re.compile(r'((?:\w+(?:<[^<>]*>)?::)*)(~?\w+|operator\s*[^\s(]+)\s*\(')
SEG_RE = re.compile(r'[{};]')


def brace_pairs(s):
    pairs, stack = {}, []
    for m in re.finditer(r'[{}]', s):
        if m.group() == '{':
            stack.append(m.start())
        elif stack:
            pairs[stack.pop()] = m.start()
    return pairs


def functions_in(rel, raw, s, comments, classes, line_of):
    """Every function body of a production file, local-class members included:
    dict(file, line, name, cls, qual, params, open, close, noreturn, virtual, s, code). `qual` is the
    qualified name with every enclosing class (`CitySniperState::Host::attack`); `code` is the body's text
    without comments, `s` the same span with the literals blanked too (equal offsets)."""
    out = []
    pairs = brace_pairs(s)
    cls_at = {c['open']: c for c in classes}
    code = list(raw)
    for a, b, _ in comments:
        for k in range(a, min(b, len(code))):
            if code[k] != '\n':
                code[k] = ' '
    code = ''.join(code)

    def class_scope(c):  # `struct A::B final : I {`: the written qualification
        m = re.match(r'(?:class|struct)\s+((?:\w+::)*\w+)', s[c['start']:c['open']])
        return m.group(1).split('::') if m else [c['name']]

    def walk(a, b, scope):
        i = seg = a
        while i < b:
            m = SEG_RE.search(s, i, b)
            if not m:
                return
            p = m.start()
            if m.group() != '{':
                seg = i = p + 1
                continue
            e = pairs.get(p, b)
            head = s[seg:p]
            if head.count('(') > head.count(')'):  # `f(T x = {})`, a braced argument of an initializer
                i = e + 1
                continue
            if p in cls_at:
                walk(p + 1, e, scope + class_scope(cls_at[p]))
            elif re.search(r'\b(namespace|extern)\b[^()]*$', head):
                walk(p + 1, e, scope)
            elif not re.search(r'\benum\b', head):
                name = None
                for q in FUNC_NAME.finditer(head):
                    line_start = head.rfind('\n', 0, q.start()) + 1
                    if q.group(2) in NOT_FUNCTION or head[line_start:q.start()].lstrip().startswith('#'):
                        continue
                    name = q
                    break
                if name:
                    ob, e = body_after_initializers(s, p, e, b, head, pairs)
                    close_par = match_paren(s, seg + name.end() - 1)
                    quals = [re.sub(r'<.*', '', x) for x in name.group(1).split('::') if x]
                    full = scope + quals
                    out.append(dict(
                        file=rel, line=line_of(seg + name.start(2)), name=name.group(2),
                        cls=full[-1] if full else '', scope=full, qual='::'.join(full + [name.group(2)]),
                        params=s[seg + name.end():close_par], open=ob, close=e, open_line=line_of(ob),
                        noreturn='[[noreturn]]' in head[:name.start()],
                        ret=head[max(0, name.start() - 160):name.start()],
                        inline_member=None if not full else not quals,  # None: a free function
                        virtual=bool(re.search(r'\bvirtual\b', head[:name.start()])
                                     or re.search(r'\b(override|final)\b', s[close_par:ob])),
                        s=s[ob:e + 1], code=code[ob:e + 1]))
                    for co, c in cls_at.items():
                        if ob < co < e and innermost([x for x in classes if ob < x['open'] < e and x is not c],
                                                     c['start']) is None:
                            walk(co + 1, c['close'], full + [name.group(2)] + class_scope(c))
            seg = i = e + 1
    walk(0, len(s), [])
    return out


def body_after_initializers(s, p, e, limit, head, pairs):
    """A constructor's `: a{x}, b(y), c{z} { body }`: skip the member braces to the body."""
    if not re.search(r'\)\s*(?:noexcept\s*)?:(?!:)', head):
        return p, e
    while re.search(r'[\w>]\s*$', s[max(0, p - 40):p]):
        k = e + 1
        m = re.compile(r'\s*([,{])').match(s, k, limit)
        if not m:
            break
        if m.group(1) == '{':
            p = m.end() - 1
        else:
            m = re.compile(r'[{;]').search(s, m.end(), limit)
            if not m or m.group() == ';':
                break
            p = m.start()
        e = pairs.get(p, limit)
    return p, e




# =================================================================== parse port/

def parse_port(port):
    ifaces = {}
    headers = sorted(glob.glob(os.path.join(port, '*.h')))
    for path in [h for h in headers if not os.path.basename(h).startswith('city_')]:  # OG-746: not in the program
        fname = os.path.basename(path)
        raw = open(path, encoding='utf-8', errors='replace').read()
        s, comments = strip(raw)
        line_of = LineIndex(s)
        raw_lines = raw.split('\n')
        cls = classes_in(s)
        found = [(m, False) for m in PV_RE.finditer(s)] + [(m, True) for m in PV2_RE.finditer(s)]
        found.sort(key=lambda x: x[0].start())
        cline = {(c['name'], c['start']): line_of(c['start']) for c in cls}
        for m, redecl in found:
            c = innermost(cls, m.start())
            if c is None:
                continue
            decl = m.group(1) + ')'
            dm = re.match(r'(.*?)\b(operator\s*\S+?|~?\w+)\s*\(', decl, re.S)
            name = dm.group(2)
            ret = re.sub(r'\s+', ' ', dm.group(1)).strip()
            pstart = dm.end() - 1
            params = re.sub(r'\s+', ' ', decl[pstart + 1:match_paren(decl, pstart)]).strip()
            startline = line_of(m.start())
            endline = line_of(m.end())
            trailing = [t.strip() for (a, b, t) in comments if startline <= line_of(a) <= endline]
            above = comment_above(raw_lines, startline)
            key = c['name']
            if key not in ifaces:
                cl = cline[(c['name'], c['start'])]
                ifaces[key] = dict(name=key, file=fname, line=cl, bases=c['bases'],
                                   doc=' '.join(comment_above(raw_lines, cl)), methods=[])
            ifaces[key]['methods'].append(dict(method=name, ret=ret, params=params, const=('const' in m.group(2)),
                                               line=startline, comment=' '.join(trailing), redeclared=redecl,
                                               above=' '.join(above)))
    prod_files = sorted(glob.glob(os.path.join(port, '*.cpp')) + headers)
    test_files = sorted(glob.glob(os.path.join(port, 'tests', '*.cpp')) + glob.glob(os.path.join(port, 'tests', '*.h')))
    macros = find_macros(prod_files + test_files)
    impls, outdefs, classdefs, includes, texts = [], [], defaultdict(list), {}, {}
    prod_set, functions, class_text = set(prod_files), [], defaultdict(list)
    for path in prod_files + test_files:
        rel = os.path.relpath(path, port).replace('\\', '/')
        raw = expand_macros(open(path, encoding='utf-8', errors='replace').read(), macros)
        s, comments = strip(raw)
        texts[rel] = s
        includes[rel] = re.findall(r'(?m)^\s*#\s*include\s+"([^"]+)"', raw)
        line_of = LineIndex(s)
        cls = classes_in(s)
        if path in prod_set:
            functions += functions_in(rel, raw, s, comments, cls, line_of)
            for c in cls:
                tm = re.search(r'\btemplate\s*<([^{};]*)>\s*$', s[max(0, c['start'] - 300):c['start']])
                class_text[c['name']].append(dict(
                    file=rel, bases=c['bases'], text=s[c['open'] + 1:c['close']],
                    params=re.findall(r'\b(?:class|typename)\s+(\w+)', tm.group(1)) if tm else []))
        for c in cls:
            ms = scan_class_methods(s, raw, c, line_of)
            classdefs[c['name']].append(dict(file=rel, methods=ms))
            if not c['bases']:
                continue
            outer = innermost([x for x in cls if x is not c], c['start'])
            impls.append(dict(cls=c['name'], file=rel, line=line_of(c['start']), bases=c['bases'],
                              outer=outer['name'] if outer else None,
                              methods={k: [e for e in v if e['override']] for k, v in ms.items()
                                       if any(e['override'] for e in v)}))
        for m in re.finditer(r'\b(\w+)::(~?\w+)\s*\(', s):
            cname, mname = m.group(1), m.group(2)
            p = m.end() - 1
            q = match_paren(s, p)
            k = q + 1
            while k < len(s) and s[k] not in '{;=':
                if s[k] == '(':
                    k = match_paren(s, k)
                k += 1
            if k < len(s) and s[k] == '{' and re.fullmatch(r'[\s\w&:<>*,\[\]]*', s[q + 1:k]):
                e = match_brace(s, k)
                outdefs.append(dict(cls=cname, method=mname, file=rel, line=line_of(m.start()), body=raw[k:e + 1]))
    return dict(ifaces=ifaces, impls=impls, outdefs=outdefs, classdefs=classdefs, includes=includes,
                texts=texts, macros=sorted(macros), functions=functions, class_text=class_text,
                macro_texts=macro_texts(prod_files))


# =================================================================== body classification

def noreturn_helpers(port):
    names = {'unbound', 'unboundFps', 'notDriven', 'unreachable', 'none', 'unported', 'notOwned',
             'nullDereference', 'refuse'}
    for path in glob.glob(os.path.join(port, '*.cpp')) + glob.glob(os.path.join(port, '*.h')):
        t = open(path, encoding='utf-8', errors='replace').read()
        for m in re.finditer(r'\[\[noreturn\]\]([^;{(]*?)\b(\w+)\s*\(', t):
            names.add(m.group(2))
    return names


# A body whose only statements discard a name (`(void)x;`, `static_cast<void>(o.a.b);`, `return;`) does
# nothing: it is classified `empty`, like `{}`.
_DISCARD = r'[\w.\->\[\]]+'
VOID_ONLY = re.compile(r'^(?:\s*(?:\(void\)\s*' + _DISCARD + r'|static_cast<void>\(\s*' + _DISCARD
                       + r'\s*\)|return)\s*;)+\s*$')


# OG-765: what a body can hold and still do nothing. `does_nothing` takes these away; what is left must have an effect.
_NEUTRAL_CALL = re.compile(r'(?<![.>\w])(?:static_assert|assert|_ASSERTE|sizeof|alignof|noexcept|decltype|UNREFERENCED_PARAMETER'
                           r'|UNREFERENCED_LOCAL_VARIABLE|__noop|__assume)\s*\(')
_NOT_A_CALL = {'if', 'for', 'while', 'switch', 'catch', 'return', 'void', 'int', 'bool', 'float', 'double', 'char', 'unsigned',
               'static_cast', 'const_cast', 'reinterpret_cast', 'dynamic_cast', 'and', 'or', 'not', 'else', 'do', 'case'}
_FALSE = r'(?:false|0|nullptr|NULL|!\s*true|!\s*1)'
_DEAD = re.compile(r'\bif\s*(?:constexpr\s*)?\(\s*' + _FALSE + r'\s*(?:&&[^()]*)?\)|\bwhile\s*\(\s*' + _FALSE
                   + r'\s*\)|\bfor\s*\([^;()]*;\s*' + _FALSE + r'\s*;[^()]*\)')
_DECLARED = re.compile(r'(?:^|[;{}(])\s*(?:\[\[[^\]]*\]\]\s*)?(?:(?:const|static|constexpr|auto|unsigned|volatile)\s+)*'
                       r'(?:auto|[\w:]+(?:<[^;(){}]*>)?)(?:\s+const)?\s*[&*\s]\s*[&*]*\s*(\w+)\s*(?==(?!=)|;|\{)')


def statement_end(s, i):
    """The offset after the statement that begins at `i`."""
    while i < len(s) and s[i].isspace():
        i += 1
    if i < len(s) and s[i] == '{':
        return match_brace(s, i) + 1
    m = re.match(r'(?:if|for|while|switch)\b[^(;]*\(', s[i:])
    if m:
        end = statement_end(s, match_paren(s, i + m.end() - 1) + 1)
        if s[i:].startswith('if'):
            e = re.match(r'\s*else\b', s[end:])
            if e:
                return statement_end(s, end + e.end())
        return end
    depth = 0
    for j in range(i, len(s)):
        depth += s[j] in '({['
        depth -= s[j] in ')}]'
        if s[j] == ';' and depth <= 0:
            return j + 1
    return len(s)


def does_nothing(code, silent=lambda name: False):
    """True when a body (its text without comments and with blanked literals, braces included) has no effect: no call, no
    store outside its own variables, no throw and no returned value. `silent(name)` says that every function of that name
    has none either. A body that only returns a constant is not one: whether the constant is right is a question of fact."""
    s = code.strip()
    s = s[1:-1] if s.startswith('{') else s
    out, off = [], []  # `#if 0` parts and the other preprocessor lines
    for line in s.split('\n'):
        d = re.match(r'\s*#\s*(\w+)\s*(.*)', line)
        if not d:
            out.append('' if any(off) else line)
        elif d.group(1) in ('if', 'ifdef', 'ifndef'):
            off.append(d.group(1) == 'if' and bool(re.fullmatch(_FALSE, d.group(2).strip())))
        elif d.group(1) in ('else', 'elif') and off:
            off[-1] = False
        elif d.group(1) == 'endif' and off:
            off.pop()
    s = '\n'.join(out)
    while True:  # statements that never run
        m = _DEAD.search(s)
        if not m:
            break
        end = statement_end(s, m.end())
        e = re.match(r'\s*else\b', s[end:]) if s[m.start():].startswith('if') else None
        s = s[:m.start()] + ';' + s[end + (e.end() if e else 0):]
    depth = 0
    for m in re.finditer(r'[{}]|\breturn\b[^;]*;', s):
        if m.group() in '{}':
            depth += 1 if m.group() == '{' else -1
        elif depth == 0 and not re.search(r'(?:\)|\belse|\bdo|:)\s*$', s[:m.start()]):  # what follows never runs
            s = s[:m.end()]
            break
    for m in list(re.finditer(r'\b(?:struct|class|union|enum)\b[^;(){}]*\{', s))[::-1]:  # a local type
        s = s[:m.start()] + s[match_brace(s, m.end() - 1) + 1:]
    for m in list(re.finditer(r'\bauto\s+(\w+)\s*=\s*\[', s))[::-1]:  # a lambda that nobody uses
        end = statement_end(s, m.start())
        rest = re.sub(r'(?:\(void\)\s*|static_cast<void>\s*\(\s*)' + m.group(1) + r'\b', '', s[:m.start()] + s[end:])
        if not re.search(r'\b' + m.group(1) + r'\b', rest):
            s = s[:m.start()] + ';' + s[end:]
    s = re.sub(r'\[[&=\w\s,*]*\]\s*(?:\(\s*\)\s*)?\{\s*\}\s*(?:\(\s*\))?', ' ', s)  # an empty lambda, called or not
    while True:
        m = _NEUTRAL_CALL.search(s)
        if not m:
            break
        s = s[:m.start()] + ' 0 ' + s[match_paren(s, m.end() - 1) + 1:]
    s = re.sub(r'\bstd\s*::\s*ignore\s*=(?!=)', ' ', s)
    s = re.sub(r'\(\s*void\s*\)|\bstatic_cast\s*<\s*void\s*>|\bvoid\s*(?=\()', ' void_ ', s)
    s = re.sub(r'\bstd\s*::\s*c(?:err|out|log)\b[^;]*;', lambda m: '' if '(' not in m.group() else m.group(), s)
    if re.search(r'\b(?:throw|new|delete|co_await|co_yield|asm|__asm)\b|\+\+|--', s):
        return False
    if re.search(r'\breturn\b(?!\s*(?:;|void_))', s):
        return False
    for m in re.finditer(r'(\w+)\s*(?:<[^;(){}]*>)?\s*\(', s):
        if m.group(1) not in _NOT_A_CALL and m.group(1) != 'void_' and not silent(m.group(1)):
            return False
    if re.search(r'[)\]]\s*\(', re.sub(r'\b(?:if|for|while|switch|catch)\b[^;{}]*', '', s)):  # (*f)(x), table[i](x)
        return False
    own = {m.group(1) for m in _DECLARED.finditer(s)}
    for m in re.finditer(r'(?<![=!<>])(?:<<|>>|[-+*/%&|^])?=(?!=)', s):  # a store outside the body's own variables
        left = re.split(r'[;{}]', s[:m.start()])[-1]
        name = re.search(r'(\w+)\s*$', left)
        if not name or name.group(1) not in own or re.search(r'(?:\.|->)\s*\w+\s*$', left):
            return False
    return not re.search(r'(?<!<)<<(?!<)', s)  # a stream


def documented(port, at, body, cache={}):
    """The comment of an empty body: inside the braces, on its definition line, or the `//` lines directly above
    it; '' when there is none."""
    if '//' in (body or '') or '/*' in (body or ''):
        return body
    rel, line = at.rsplit(':', 1)
    if rel not in cache:
        cache[rel] = open(os.path.join(port, rel), encoding='utf-8', errors='replace').read().split('\n')
    lines, i = cache[rel], int(line) - 1
    if '//' in lines[i] or '/*' in lines[i]:
        return lines[i][min(k for k in (lines[i].find('//'), lines[i].find('/*')) if k >= 0):]
    above = []
    while i > 0 and lines[i - 1].strip().startswith(('//', '/*', '*')) \
            and not re.match(r'//\s*-{2,}', lines[i - 1].strip()):  # not a section rule
        i -= 1
        above.insert(0, lines[i].strip())
    return ' '.join(above)


class Classifier:
    def __init__(self, helpers):
        h = '|'.join(sorted(re.escape(x) for x in helpers))
        # a [[noreturn]] helper counts as a free call only (`x.pushInGameMenu()` is a member call)
        # ... and as a member call only for the longer (method) names, e.g. RetailApplicationStates::
        # pushCarRentalMenu (`[[noreturn]]`: GSCarRentalMenu is unported)
        m = '|'.join(sorted(re.escape(x) for x in helpers if len(x) > 8))
        self.THROW = re.compile(r'\bthrow\b|(?<![.>\w])(?:' + h + r')\s*\(|(?:\.|->)\s*(?:' + m + r')\s*\(')

    def kind(self, body):
        if body is None:
            return 'declared'
        b = re.sub(r'//[^\n]*', '', body)
        if 'TEARDOWN(' in b:
            return 'teardown'
        if re.search(r'\b(unreached|notReached|unexpected)\s*\(', b):
            return 'notReached'
        if re.search(r'\bo\.frontier\b|\bfrontier\s*\.', b):
            return 'frontier'
        if re.search(r'\bneed\s*\(', b):
            return 'hook'
        one = b.replace('\n', ' ')
        if self.THROW.search(b) and not re.search(r'\breturn\b|;\s*\w[^;]*;', one):
            return 'throw'
        if self.THROW.search(b):
            return 'mixed'
        inner = b.strip()[1:-1].strip()
        if inner == '' or VOID_ONLY.match(inner):
            return 'empty'
        if re.search(r'\b(trace|tr|log|rec|record|calls|out)\s*(\.|->)\s*\w+\s*\(|\b(e|ext|line|note|log|record)\s*\(', b):
            return 'recorded'
        return 'real'


def forward_call(body):
    """(method, receiver) of the member call a one-statement body forwards to
    (`return o.part.name(...);` -> ('name', 'part'); `o.sound().name()` -> ('name', 'sound')), else None."""
    b = re.sub(r'//[^\n]*', '', body or '').strip()
    if not b.startswith('{'):
        return None
    inner = b[1:-1].strip()
    if inner.count(';') != 1 or not inner.endswith(';'):
        return None
    best = None
    for m in re.finditer(r'(?:\.|->)\s*(~?\w+)\s*\(', inner):
        depth = inner[:m.start()].count('(') - inner[:m.start()].count(')')
        if depth == 0:
            r = re.search(r'(\w+)\s*(?:\(\s*\))?\s*$', inner[:m.start()])
            best = (m.group(1), r.group(1) if r else None)
    return best


HEX_RE = re.compile(r'0x0*([0-9a-fA-F]{5,8})\b')
TEXT_LO, TEXT_HI = 0x1c4970, 0x1c4970 + 2344728


def first_address(text):
    for m in HEX_RE.finditer(text or ''):
        a = int(m.group(1), 16)
        if TEXT_LO <= a < TEXT_HI:
            return '0x%x' % a
    return None


def message_of(body):
    m = re.search(r'"((?:[^"\\]|\\.)*)"', body or '')
    return m.group(1)[:200] if m else None


# =================================================================== throw analysis (OG-656)
#
# Every throw of a production body is put in one class, by a rule that this file checks:
#   unported   the text (the statement's literals plus the helper's name and literals) says that the behaviour is
#              not ported (GAP_TEXT). Only an evidence row makes it a `gap` (play reaches it) or clears it
#   guard      the original would fault there too (FAULT_TEXT), or the throw is controlled by a condition that tests
#              for an absent / wrong object (guard_condition) and the text names such a fault (GUARD_TEXT), or a
#              condition controls it and the text names a step that ran twice or out of order (ORDER_TEXT)
#   undecided  everything else, an unevidenced "unreachable" claim (CLAIM_TEXT) included
# GAP_TEXT wins over the claim, the claim over the guard rules. A throw that no condition controls is never a guard.

GAP_TEXT = re.compile(
    r"\bunported\b|\bunimplemented\b|\bnot (?:yet )?(?:ported|implemented|modell?ed|composed|routed|supported)\b|"
    r"\bno native\b|\bnot (?:live scene nodes|held) natively\b|\bnot reproduced\b|\bno city Vulkan\b|\bomits\b|"
    r"\b(?:does|do) not port\b|\bonly .{1,80}\b(?:is|are) ported\b|\bthe port (?:has no|no longer has)\b|"
    r"\b(?:has|have) no CityRender\b|; no CityRender\b|\bno (?:other )?production (?!player pose)|\bTODO\b|\bstub\b|"
    r"\bnot (?:handled|drawn)\b|\bdraws no\b", re.I)
CLAIM_TEXT = re.compile(
    r"\bun ?reach(?:able|ed)\b|\bnot reached\b|\b(?:never|not|is not) called\b|\bno caller\b|\bnot made\b|"
    r"\bdoes not reach\b|\bnever (?:runs|reaches)\b", re.I)
FAULT_TEXT = re.compile(
    r"\boriginal (?:NULL|null|out-of-bounds|faults?|aborts?|dereferences?|reads? (?:past|NULL))|\bNULL dereference|"
    r"\b(?:of|on|through|reads|writes|dereferences) (?:a |the |its )?NULL\b|\bis NULL\b|\bNULL call\b|"
    r"\bnever written\b|\buninitiali[sz]ed\b|\bleaves (?:it )?unwritten\b|\bdangl|\bfreed memory\b|"
    r"\boriginal (?:would )?(?:writes? (?:past|outside)|reads? \S*\[-1\]|integer division by zero|leaks)|"
    r"\b(?:expired|destroyed)\b", re.I)
ORDER_TEXT = re.compile(
    r"\b(?:ran|runs|created|attached|allocated|bound|deleted) (?:twice|out of order)\b|\ba second\b|"
    r"\bis already\b|\bwhile (?:this|a|the) \w+(?:'s)? .*\bis (?:on|live)\b", re.I)
GUARD_TEXT = re.compile(
    r"\bNULL\b|\bnull\b|\b(?:is|are|was|were|has|have|does|did|do) not\b|\bnot (?:a|an|the|bound|one|in|on|yet|from|run|"
    r"written|loaded|created|registered|owned)\b|\bis no\b|\b(?:has|have|with|there is|takes) no\b|\bno \w+ (?:is )?bound|"
    r"\bwithout\b|\bmissing\b|\babsent\b|\bbefore\b|\bafter\b|\boutside\b|\bunbound\b|\bunknown\b|\binvalid\b|"
    r"\bnegative\b|\bout of range\b|\bout-of-bounds\b|\bneeds\b|\brequires?\b|\bno \w+", re.I)
# retail_mission.cpp: `need(m().actorMove, "...")(...)` throws when the std::function is empty
HOOK_HOST = 'RetailMissionScriptHost'
HOOK_NEED = re.compile(r'\bneed\(\s*[mt]\(\)\.(\w+)\s*,')
# CityRender's City*Host classes do not throw for a callee without a backend: they count it and go on
COUNTED = re.compile(r'\+\+[\w.>-]*\bmissionUnboundCalls\s*\[')
CONTROL_WORDS = ('if', 'while', 'for', 'switch', 'catch')


def norm_hash(code):
    """Hash of a body without comments and white space: a reformat keeps it, a changed token does not."""
    return hashlib.sha1(re.sub(r'\s+', '', code).encode('utf-8')).hexdigest()[:12]


def back_paren(s, i):
    """Offset of the `(` that the `)` at i closes."""
    d = 0
    for j in range(i, -1, -1):
        if s[j] == ')':
            d += 1
        elif s[j] == '(':
            d -= 1
            if d == 0:
                return j
    return 0


def control_of(s, pos, braces=None):
    """What controls the statement at `pos` of a body (`s`, literals blanked, s[0] == '{'):
    ('if', condition), ('else', condition of its if), ('ternary', condition), ('switch', ''), ('lambda', ''),
    ('after-return', '') = top level behind an earlier return, or ('always', '')."""
    if braces is None:
        braces = [m.start() for m in re.finditer(r'[{}]', s)]
    i = pos
    while True:
        j = i - 1
        while j >= 0 and s[j].isspace():
            j -= 1
        if j < 0:
            return 'always', ''
        ch = s[j]
        if ch in '?:' and s[j - 1:j + 1] != '::':
            begin = stmt_begin(s, j)
            stmt = s[begin:j]
            if '?' in stmt or ch == '?':
                return 'ternary', re.sub(r'^\s*return\b', '', stmt.split('?')[0])
            return 'switch', ''  # `case X:` / `default:`
        if ch == ')':
            o = back_paren(s, j)
            w = re.search(r'(\w+)\s*$', s[max(0, o - 60):o])
            if w and w.group(1) in CONTROL_WORDS:
                return (w.group(1) if w.group(1) in ('if', 'switch') else 'if'), s[o + 1:j]
            return 'always' if i == pos else 'lambda', ''
        tail = s[max(0, j - 40):j + 1]
        if re.search(r'\belse$', tail):
            return 'else', else_condition(s, j - 3)
        if ch in ';}':  # after other statements: the enclosing block decides
            d = 0
            k = -1
            for b in range(bisect.bisect_right(braces, j) - 1, -1, -1):
                if s[braces[b]] == '}':
                    d += 1
                elif d == 0:
                    k = braces[b]
                    break
                else:
                    d -= 1
            if k <= 0:
                early = re.search(r'\breturn\b', s[:pos])
                return ('after-return' if early else 'always'), ''
            i = k
            continue
        if ch == '{':
            if j == 0:
                return 'always', ''
            i = j
            continue
        if ch == ']' or re.search(r'\bmutable$', tail):
            return 'lambda', ''
        w = re.search(r'(\w+)$', tail)
        if w and w.group(1) in ('return', 'do', 'try'):
            i = j + 1 - len(w.group(1))
            continue
        return 'expression', ''


def stmt_begin(s, j):
    while j > 0 and s[j - 1] not in ';{}':
        j -= 1
    return j


def else_condition(s, at):
    """The condition of the `if` whose `else` starts at `at`."""
    j = at - 1
    while j >= 0 and s[j].isspace():
        j -= 1
    if j >= 0 and s[j] == '}':
        d = 0
        while j >= 0:
            d += {'}': 1, '{': -1}.get(s[j], 0)
            if d == 0:
                break
            j -= 1
        j -= 1
        while j >= 0 and s[j].isspace():
            j -= 1
        if j >= 0 and s[j] == ')':
            return s[back_paren(s, j) + 1:j]
    k = [m for m in re.finditer(r'\bif\s*\(', s[:at])]
    if k:
        o = k[-1].end() - 1
        return s[o + 1:match_paren(s, o)]
    return ''


def split_top(cond, op):
    out, d, last, i = [], 0, 0, 0
    while i < len(cond):
        if cond[i] in '([{':
            d += 1
        elif cond[i] in ')]}':
            d -= 1
        elif d == 0 and cond.startswith(op, i):
            out.append(cond[last:i])
            i += len(op)
            last = i
            continue
        i += 1
    out.append(cond[last:])
    return out


ABSENT = re.compile(r'^!\s*[\w:*(][\w:.\->()\[\]<>*&,\s+]*$|(?:==\s*(?:nullptr|NULL)\b)|^\s*nullptr\s*==|\.empty\(\s*\)\s*$|'
                    r'(?:==|<=|<)\s*0\s*$|==\s*-1\s*$|\bhas_value\s*\(\s*\)\s*==\s*false')
RANGE = re.compile(r'[<>]=?|\bsize\s*\(|==\s*\w+\.end\s*\(|\bcontains\s*\(')
WRONG_TYPE = re.compile(r'\b(?:kind|type|category|cls|metatype)\w*(?:\(\s*\))?\s*!=|!=\s*(?:\w+::)*(?:Kind|Type)::|dynamic_cast')


def guard_condition(control, cond):
    """'absent' / 'range' / 'type' when the condition under which the throw runs is a test for a missing
    object, an index outside its table or an object of another kind, else None. For `a || b` every part must
    be such a test, for `a && b` one part; an `else` / the false arm of `?:` runs when the condition is false."""
    c = cond.strip()
    if control in ('else', 'ternary'):
        # `x ? *x : throw`, `if (auto *p = f()) ... else throw`: the condition is the object's presence
        return 'absent' if re.fullmatch(r'(?:[\w:<>*&\s]+=\s*)?[*!]?[\w:.\->()\[\]<>*&,\s]+(?:!=\s*nullptr)?', c) and c else None
    if control != 'if':
        return None
    kinds = []
    for part in split_top(c, '||'):
        found = None
        for sub in split_top(part, '&&'):
            sub = sub.strip()
            while sub.startswith('(') and match_paren(sub, 0) == len(sub) - 1:
                sub = sub[1:-1].strip()
            if ABSENT.search(sub):
                found = found or 'absent'
            elif WRONG_TYPE.search(sub):
                found = found or 'type'
            elif RANGE.search(sub):
                found = found or 'range'
        if not found:
            return None
        kinds.append(found)
    return kinds[0]


# `T &x;`, `T *x()`, `std::unique_ptr<T> x`, `std::function<T &()> x`
DECL_BEFORE = re.compile(r'([\w:]+)(?:\s|const\b|[&*])*(?:\([^()]*\))?\s*>*(?:\s|const\b|[&*])*$')
DECL_AFTER = re.compile(r'\s*[;(=,{)]')
# Members of standard containers, strings and smart pointers: a body that only calls one does its own work.
STD_MEMBERS = {'size', 'empty', 'data', 'begin', 'end', 'front', 'back', 'push_back', 'emplace_back', 'pop_back', 'at',
               'count', 'c_str', 'get', 'lock', 'clear', 'insert', 'emplace', 'erase', 'assign', 'resize', 'reserve', 'str',
               'has_value', 'value', 'value_or', 'contains', 'fill', 'release', 'swap'}


class ThrowIndex:
    """The throws of every production function, its forward target and the evidence marks on it."""

    def __init__(self, P):
        self.P = P
        self.fns = P['functions']
        self.by_file_name = defaultdict(list)
        self.by_cls_name = defaultdict(list)
        self.free = defaultdict(list)
        for f in self.fns:
            f['sites'] = None
            f['mark'] = {}
            self.by_file_name[(f['file'], f['name'])].append(f)
            self.by_cls_name[(f['cls'], f['name'])].append(f)
            if not f['cls']:
                self.free[f['name']].append(f)
        self.helpers = defaultdict(list)  # name -> throwing helper functions
        self.unresolved = set()
        self._overridden = None  # session_overrides
        self.rest = {}  # file -> its evidence row for the rest of its throws (REST)
        self._hooks = None
        self._members, self._targs, self.aliases = {}, {}, {}
        for rel, s in P['texts'].items():
            if not rel.startswith('tests/'):
                self.aliases.update(re.findall(r'\busing\s+(\w+)\s*=\s*(\w+)\s*[;<]', s))
        for f in self.fns:
            body = f['s'][1:-1].strip()
            only_throw = re.match(r'throw\b(?!\s*;)', body) and body.count(';') == 1
            # a plain function whose one statement throws needs no attribute; an out-of-line member may be a
            # virtual one (the definition does not say), so it needs it
            if f['noreturn'] and not f['virtual'] or (only_throw and not f['virtual'] and f['inline_member'] is not False):
                self.helpers[f['name']].append(f)
        # `[[noreturn]] void f(...);` declared in a class or header, defined out of line without the attribute
        for rel, s in P['texts'].items():
            if rel.startswith('tests/'):
                continue
            for m in re.finditer(r'\[\[noreturn\]\]([^;{(]*?)\b(\w+)\s*\([^;{]*;', s):
                for f in self.fns:
                    if f['name'] == m.group(2) and f not in self.helpers[f['name']] \
                            and os.path.splitext(f['file'])[0] == os.path.splitext(rel)[0]:
                        self.helpers[f['name']].append(f)
        names = '|'.join(sorted(re.escape(n) for n in self.helpers if self.helpers[n]))
        self.counting = {(f['file'], f['cls'], f['name']) for f in self.fns
                         if f['cls'] and re.fullmatch(r'\{\s*\+\+[\w.]*missionUnboundCalls\[\w+\];\s*\}', f['s'])}
        self.site_re = re.compile(r'\bthrow\b(?!\s*;)' + (r'|(?<![\w~])(?:' + names + r')\s*\(' if names else ''))
        self.nested = defaultdict(list)
        by_file = defaultdict(list)
        for f in self.fns:
            by_file[f['file']].append(f)
        for fs in by_file.values():
            fs.sort(key=lambda f: (f['open'], -f['close']))
            stack = []
            for f in fs:
                while stack and stack[-1]['close'] < f['open']:
                    stack.pop()
                if stack:
                    self.nested[id(stack[-1])].append(f)
                stack.append(f)
        self.called_helpers = set()
        for f in self.fns:
            f['sites'] = self._sites(f) + self._counted_sites(f)

    def helper_at(self, f, name, before):
        """The throwing helper that a call `name(` in f means: one of the same class or file scope, or one
        that a header declares. A member call `x.stop(` means a helper only when its class has that member."""
        cands = self.helpers.get(name) or []
        member = re.search(r'(?:\.|->)\s*$', before)
        same = [h for h in cands if h['file'] == f['file'] or
                (h['file'].endswith('.h') and h['file'] in self.P['includes'].get(f['file'], [])) or
                os.path.splitext(h['file'])[0] == os.path.splitext(f['file'])[0]]
        if member:
            same = [h for h in same if h['cls']]
            if [g for g in self.by_file_name[(f['file'], name)] if g not in cands]:
                return None
            return same[0] if same else None
        scoped = [h for h in same if h['cls'] and h['cls'] in f['scope'] + f['qual'].split('::')]
        if scoped:
            return max(scoped, key=lambda h: len(h['scope']))
        if [g for g in self.by_cls_name.get((f['cls'], name), []) if g not in cands]:
            return None  # the class's own function of that name hides the helper
        free = [h for h in same if not h['cls']]
        return free[0] if free else None

    def _sites(self, f):
        s, out = f['s'], []
        if f['cls'] != HOOK_HOST and not self.site_re.search(s):
            return out
        braces = [m.start() for m in re.finditer(r'[{}]', s)]
        inner = [(g['open'] - f['open'], g['close'] - f['open']) for g in self.nested.get(id(f), [])]
        for m in self.site_re.finditer(s):
            p = m.start()
            if any(a <= p <= b for a, b in inner):
                continue
            helper = None
            if not m.group().startswith('throw'):
                helper = self.helper_at(f, re.match(r'\w+', m.group()).group(), s[max(0, p - 80):p])
                if helper is None or helper is f:
                    continue
                self.called_helpers.add(id(helper))
                recv = re.search(r'[\w:]+\s*(?:\.|->|::)\s*$', s[:p])
                p = recv.start() if recv else p
            q, d = m.start(), 0
            while q < len(s):
                if s[q] in '([{':
                    d += 1
                elif s[q] in ')]}':
                    d -= 1
                    if d < 0:
                        break
                elif s[q] == ';' and d == 0:
                    break
                q += 1
            text = literals(f['code'][m.start():q])
            control, cond = control_of(s, p, braces)
            cls, rule = self.classify(text, helper, control, cond)
            out.append(dict(line=f['open_line'] + s.count('\n', 0, m.start()), text=text, control=control,
                            condition=re.sub(r'\s+', ' ', cond).strip(), helper=helper['name'] if helper else None,
                            cls=cls, rule=rule, pos=p, end=q))
        if f['cls'] == HOOK_HOST:
            for m in HOOK_NEED.finditer(s):
                bound = m.group(1) in self.bound_hooks()
                out.append(dict(line=f['open_line'] + s.count('\n', 0, m.start()), text=literals(
                    f['code'][m.start():match_paren(s, m.start() + s[m.start():].index('(')) + 1]),
                    control='hook', condition='!' + m.group(1), helper='need', pos=m.start(), end=m.end(),
                    cls='undecided' if bound else 'unported',
                    rule='script hook bound for some executions only' if bound else 'script hook that nothing binds'))
        return out

    def _counted_sites(self, f):
        """The places where a body counts a call that has no backend and goes on (COUNTED, or a call of a counting
        `unbound`): behaviour that is missing without a throw."""
        s, out = f['s'], []
        if (f['file'], f['cls'], f['name']) in self.counting:
            return out
        at = [(m.start(), 'missionUnboundCalls') for m in COUNTED.finditer(s)]
        for name in {n for file, cls, n in self.counting if file == f['file'] and cls in f['scope'] + [f['cls']]}:
            at += [(m.start(), name) for m in re.finditer(r'(?<![\w.>])' + name + r'\s*\(', s)]
        inner = [(g['open'] - f['open'], g['close'] - f['open']) for g in self.nested.get(id(f), [])]
        for p, name in sorted(at):
            if any(a <= p <= b for a, b in inner):
                continue
            end = s.find(';', p)
            control, cond = control_of(s, p)
            out.append(dict(line=f['open_line'] + s.count('\n', 0, p), text=literals(f['code'][p:end]), control=control,
                            condition=re.sub(r'\s+', ' ', cond).strip(), helper=name, cls='unported',
                            rule='counts a call without a backend and goes on', pos=p, end=end))
        return out

    def called_gaps(self, f, path):
        """The `unported` sites (or the `gap` mark) of the functions of the same class or file that a body calls
        without forwarding to them, one call deep. The other classes of such a throw are only counted by file."""
        out = []
        for name in set(re.findall(r'(?<![\w.>:~])(\w+)\s*\(', f['s'])):
            own = [g for g in self.by_cls_name.get((f['cls'], name), []) if f['cls']
                   and os.path.splitext(g['file'])[0] == os.path.splitext(f['file'])[0]]
            for g in own or [g for g in self.free.get(name, []) if g['file'] == f['file']]:
                if g is f or g in self.helpers.get(name, []) or path not in g['paths']:
                    continue
                m = path_mark(g, path)
                if m and m['mark'] == 'gap':
                    out.append(dict(line=g['open_line'], text=m['reason'], cls='gap', fn=g))
                elif not m:
                    out += [dict(line=t['line'], text=t['text'], cls='unported', fn=g)
                            for t in g['sites'] if t['cls'] == 'unported']
        return [dict(t, control='callee', condition='', helper=None, pos=0, end=0, file=t['fn']['file'],
                     rule='in ' + t['fn']['qual'] + ', which the body calls') for t in out]

    def bound_hooks(self):
        """The RetailMissionHooks / RetailTravelHooks members that production code assigns."""
        if self._hooks is None:
            self._hooks = set()
            for rel, s in self.P['texts'].items():
                if rel.startswith(CITY_FILES):
                    self._hooks |= set(re.findall(r'[.>](\w+)\s*=(?!=)', s))
        return self._hooks

    @staticmethod
    def classify(text, helper, control, cond):
        full = text
        if helper:
            full += ' ' + helper['name'] + ' ' + literals(helper['code'])
        words = re.sub(r'(?<=[a-z])(?=[A-Z])', ' ', full)  # `meleeUnported` -> `melee Unported`
        if GAP_TEXT.search(full) or GAP_TEXT.search(words):
            return 'unported', 'text says not ported'
        if CLAIM_TEXT.search(full) or CLAIM_TEXT.search(words):
            return 'undecided', 'says unreachable, no evidence row'
        if control == 'always':
            return 'undecided', 'no condition controls the throw'
        if FAULT_TEXT.search(full):
            return 'guard', 'original fault'
        if ORDER_TEXT.search(full) and control in ('if', 'else'):
            return 'guard', 'order test'
        kind = guard_condition(control, cond)
        if kind and GUARD_TEXT.search(words):
            return 'guard', kind + ' test'
        if not full.strip():
            return 'undecided', 'no text'
        return 'undecided', ('text names no fault' if kind else 'condition is not an absence, range or type test')

    # ------------------------------------------------------------ forwarding

    def core(self, f):
        """The body without its leading `if (...) throw ...;` guards."""
        s = f['s']
        body = s[1:-1]
        for t in sorted(f['sites'], key=lambda x: -x['pos']):
            if t['control'] != 'if':
                return None
            head = s[:t['pos']]
            k = head.rstrip()
            if not k.endswith(')'):
                return None
            o = back_paren(k, len(k) - 1)
            a = re.search(r'\bif\s*(?:constexpr\s*)?$', k[:o])
            if not a:
                return None
            s = s[:a.start()] + ' ' * (t['end'] + 1 - a.start()) + s[t['end'] + 1:]
            body = s[1:-1]
        return body.strip()

    def forward(self, f):
        """The functions (or `('iface', name)`) that a body which only forwards hands its work to; [] when the
        body does work of its own, None when it forwards to something that cannot be resolved."""
        if 'fwd' in f:
            return f['fwd']
        f['fwd'] = self._forward(f)
        return f['fwd']

    def _forward(self, f):
        inner = self.core(f)
        if not inner or inner.count(';') != 1 or not inner.endswith(';') or '{' in inner:
            return []
        expr = re.sub(r'^return\b', '', inner[:-1]).strip()
        while re.match(r'(?:static_cast|dynamic_cast|const_cast)<[^()]*>\(', expr) and expr.endswith(')'):
            expr = expr[expr.index('(') + 1:-1].strip()
        expr = expr.lstrip('*& ')
        if '?' in expr or re.match(r'(?:if|for|while|switch|do|throw)\b', expr):
            return []
        calls = []
        for m in re.finditer(r'(\.|->|::)?\s*(~?\w+)\s*\(', expr):
            if expr[:m.start()].count('(') == expr[:m.start()].count(')'):
                calls.append(m)
        if not calls or not expr.endswith(')') or match_paren(expr, calls[-1].end() - 1) != len(expr) - 1:
            return []
        m = calls[-1]
        name = m.group(2)
        nargs = arg_count(expr[m.end():-1])
        f['fwd_name'] = name
        if m.group(1) in ('.', '->'):
            t = self.type_of(f, expr[:m.start()])
            if t is None and re.fullmatch(r'\w+(?:\(\s*\))?', expr[:m.start()].strip()):
                t = declared_type(self.P, f['file'], re.match(r'\w+', expr).group())
            if not t:
                return [] if name in STD_MEMBERS else None
            seen, todo = set(), [t]
            while todo:  # the class itself, then its bases
                c = todo.pop(0)
                if c in seen:
                    continue
                seen.add(c)
                if c in self.P['ifaces'] and any(x['method'] == name for x in self.P['ifaces'][c]['methods']):
                    return [('iface', c, name)]
                fns = [g for g in self.by_cls_name.get((c, name), []) if g is not f]
                if fns:
                    return self.overloads(fns, f, nargs)
                todo += [b for rec in self.P['class_text'].get(c, []) for b in rec['bases']]
            return [] if name in STD_MEMBERS else None
        if re.fullmatch(r'[\w:<>\s]*', expr[:m.start()] + (m.group(1) or '')) is None:
            return []
        q = re.search(r'(\w+)\s*::\s*$', expr[:m.start(2)])
        if q:
            fns = self.by_cls_name.get((q.group(1), name), [])
        else:
            fns = [g for g in self.by_cls_name.get((f['cls'], name), []) if f['cls'] and g['file'] == f['file']]
            local = [g for g in self.free.get(name, []) if g['file'] == f['file']]
            fns = fns or local or self.free.get(name, [])
        return self.overloads([g for g in fns if g is not f], f, nargs) or None

    def type_of(self, f, expr):
        """The class of `a.b().c`, `(*a).b`, `this` in f: a parameter or a member of the enclosing classes, then
        member by member. None unless every step has one declared type."""
        steps, d, cur = [], 0, ''
        e = expr.strip()
        i = 0
        while i < len(e):
            if e[i] in '([':
                d += 1
            elif e[i] in ')]':
                d -= 1
            if d == 0 and (e[i] == '.' or e.startswith('->', i)):
                steps.append(cur)
                cur = ''
                i += 1 if e[i] == '.' else 2
                continue
            cur += e[i]
            i += 1
        steps.append(cur)
        here = None
        for n, step in enumerate(steps):
            m = re.match(r'\s*(?:(\w+)\s*::\s*)?(\w+)\s*(\(.*\)|\[.*\])?\s*$', step, re.S)
            if not m:
                return None
            word = m.group(2)
            if n == 0 and m.group(1):
                here = self.class_member(m.group(1), word, f['file'])
            elif n == 0:
                if word == 'this':
                    here = f['cls']
                    continue
                here = self.member_type(word, f['params'] + ')', f['cls'], f['file'])
                for c in ([] if here else reversed(f['scope'])):
                    here = self.class_member(c, word, f['file'])
                    if here:
                        break
                if not here and m.group(3):  # a free function of the file
                    ret = {self.port_class(r.group(1)) for g in self.free.get(word, []) if g['file'] == f['file']
                           for r in [DECL_BEFORE.search(g['ret'])] if r}
                    here = ret.pop() if len(ret) == 1 else None
            else:
                here = self.class_member(here, word, f['file'])
            if not here:
                return None
        return here

    def class_member(self, cls, word, file, seen=()):
        key = (cls, word, file)
        if key not in self._members:
            recs = self.P['class_text'].get(cls, [])
            stem = os.path.splitext(file)[0]
            recs = [r for r in recs if os.path.splitext(r['file'])[0] == stem] or recs
            types = {self.member_type(word, r['text'], cls, r['file']) for r in recs} - {None}
            if not types and cls not in seen:
                types = {self.class_member(b, word, file, seen + (cls,)) for r in recs for b in r['bases']} - {None}
            self._members[key] = types.pop() if len(types) == 1 else None
        return self._members[key]

    def member_type(self, word, text, cls, file):
        found = set()
        i = text.find(word)
        while i >= 0:
            j = i + len(word)
            if (i == 0 or not (text[i - 1].isalnum() or text[i - 1] in '_.')) and DECL_AFTER.match(text, j):
                m = DECL_BEFORE.search(text[max(0, i - 160):i])
                if m:
                    t = self.port_class(m.group(1), cls)
                    if t:
                        found.add(t)
            i = text.find(word, j)
        return found.pop() if len(found) == 1 else None

    def port_class(self, name, cls=''):
        t = name.split('::')[-1]
        t = self.template_argument(cls, t) or self.aliases.get(t, t)
        return t if t in self.P['classdefs'] or t in self.P['ifaces'] or t in self.P['class_text'] else None

    def template_argument(self, cls, name):
        """The class that production code instantiates template class `cls` with for parameter `name`."""
        for r in self.P['class_text'].get(cls, []):
            if name in r['params']:
                key = (cls, r['params'].index(name))
                if key not in self._targs:
                    got = set()
                    for rel, s in self.P['texts'].items():
                        if not rel.startswith('tests/') and cls in s:
                            for m in re.finditer(r'\b' + cls + r'\s*<([^<>;{}]*)>', s):
                                args = [a.strip() for a in m.group(1).split(',')]
                                if key[1] < len(args):
                                    got.add(args[key[1]])
                    self._targs[key] = got.pop() if len(got) == 1 else None
                return self._targs[key]
        return None

    def overloads(self, fns, f, nargs):
        near = [g for g in fns if os.path.splitext(g['file'])[0] == os.path.splitext(f['file'])[0]]
        fns = near or fns
        fit = [g for g in fns if arg_count(g['params']) == nargs]
        return fit or fns

    def unresolved_site(self, g, path):
        """An undecided site for a body that forwards to a function the tool cannot find by type, when some production
        body of that name on the path may throw for more than a guard; None when none does, whichever it is."""
        name = g['fwd_name']
        if self._overridden is None:
            self._overridden = session_overrides(self.P)

        def replaced(h):  # OG-760: a virtual function that only throws and that every session class overrides
            return path == 'session' and h['cls'] and h['sites'] and all(s['control'] == 'always' for s in h['sites']) \
                and self._overridden(h['cls'], name)
        bad = sorted({h['qual'] for h in self.fns if h['name'] == name and h is not g and path in h['paths'] and not replaced(h)
                      and not (path_mark(h, path) or {}).get('mark') in ('guard', 'noop', 'unreachable', 'not-applicable', 'forwards')
                      and (path_mark(h, path) or any(s['cls'] in UNFINISHED for s in h['sites']))})
        if not bad:
            return None
        return dict(line=g['open_line'], text='', control='callee', condition='', helper=None, cls='undecided', pos=0, end=0,
                    rule=f"forwards to a `{name}` of unknown type, and {', '.join(bad[:3])}{' ...' if bad[3:] else ''} "
                         'can throw')

    def chain(self, f, path, impl_functions):
        """[f, the functions it forwards to, ...] to the end, over host interfaces as well, for a
        production path; the names of the hops; whether some hop could not be resolved."""
        out, via, seen, todo, lost = [], [], set(), [f], False
        while todo:
            g = todo.pop(0)
            if id(g) in seen:
                continue
            seen.add(id(g))
            out.append(g)
            m = path_mark(g, path)
            if m and m['mark'] in ('unreachable', 'not-applicable'):
                continue  # nothing runs this body, so it forwards nothing; another mark speaks for its own body only
            nxt = self.forward(g)
            if nxt is None and m and m['mark'] == 'forwards':  # read by hand: only the target it names, with its throws
                nxt = [t for t in m['targets'] if t['name'] == g['fwd_name']]
            if nxt is None:
                lost = True
                self.unresolved.add(id(g))
                continue
            for h in nxt:
                if isinstance(h, tuple):
                    via.append(h[1] + '::' + h[2])
                    todo += [x for x in impl_functions(h[1], h[2]) if path in x['paths'] and x is not g]
                else:
                    via.append(h['qual'])
                    todo.append(h)
        return out, via, lost


def literals(code):
    """The text of the string literals of a statement, adjacent ones joined."""
    return ''.join(re.findall(r'"((?:[^"\\\n]|\\.)*)"', re.sub(r'"\s*\n?\s*"', '', code))
                   if '"' in code else []) if code.count('"') == 2 else \
        ' '.join(re.findall(r'"((?:[^"\\\n]|\\.)*)"', re.sub(r'(?<!\\)"\s*"', '', code)))


def arg_count(params):
    p = params.strip()
    if p in ('', 'void'):
        return 0
    d = n = 0
    for ch in re.sub(r'->|>=|<=', '  ', p):
        if ch in '([{<':
            d += 1
        elif ch in ')]}>':
            d -= 1
        elif ch == ',' and d <= 0:
            n += 1
    return n + 1


def declared_type(P, rel, recv):
    """receiver_type over the implementer's file, then its .h/.cpp pair and their direct includes."""
    stem = os.path.splitext(rel)[0]
    fam = {rel, stem + '.h', stem + '.cpp'}
    for x in list(fam):
        for inc in P['includes'].get(x, []):
            fam.add(inc)
            fam.add(os.path.splitext(inc)[0] + '.cpp')
    return receiver_type(P, {rel}, recv) or receiver_type(P, fam, recv)


# ------------------------------------------------------------------- production paths

# OG-746: the program has one game. `city_*` sources are out of its link and wait for their removal.
PATHS = ('session',)
CITY_FILES = ('city_',)
SESSION_FILES = ('world_host_', 'world_session', 'application_world', 'session_frame_renderer')
# Library classes that only the former city game built. assign_paths() exits when a session source names one.
CITY_ONLY = {('retail_mission.cpp', 'CheckpointScriptManager'), ('retail_mission.cpp', 'CheckpointScriptWorld'),
             ('retail_mission.cpp', 'RetailMissionScriptHost'), ('retail_mission_car_explosion.cpp', 'Host'),
             ('world_static_batches.cpp', 'CityVisibilityHost')}


def assign_paths(P):
    """f['paths'] = the production paths that can run a function's body: none for a city_* body and for the classes in
    CITY_ONLY, the session for every other."""
    session = [s for f, s in P['texts'].items() if f.startswith(SESSION_FILES)]
    session_named = set(re.findall(r'\b\w+', '\n'.join(session)))
    for file, cls in CITY_ONLY:
        if len(cls) > 4 and cls in session_named:
            sys.exit(f'CITY_ONLY: a session source names {file} {cls}')
    for f in P['functions']:
        city = f['file'].startswith(CITY_FILES) or any(f['file'] == a and b in f['scope'] for a, b in CITY_ONLY)
        f['paths'] = () if city else PATHS


def path_mark(f, path):
    return f['mark'].get(path)


# ------------------------------------------------------------------- evidence

# `forwards` is for a body that hands its work to a function whose type the tool cannot find: its anchors name that
# function, whose throws then count, and its own throws, if any, are checks.
MARKS = ('guard', 'noop', 'unreachable', 'not-applicable', 'deviation', 'gap', 'forwards')
EVIDENCE_COLUMNS = ['mark', 'path', 'file', 'function', 'hash', 'evidence', 'anchors', 'reason']
# OG-760: a `guard` row whose function is `*` settles the `undecided` session throws of one file that lie outside the
# host methods and that no other row or rule settles. Its hash is rest_hash over exactly those throws, so a new, a
# changed or a removed one makes the row stale. It never settles a throw whose text says "not ported".
REST = '*'


def rest_hash(sites):
    """The hash of a file's list of (function, throw): independent of their order, lines and white space."""
    lines = sorted('|'.join((f['qual'], s['control'], re.sub(r'\s+', '', s['condition']), re.sub(r'\s+', '', s['text'])))
                   for f, s in sites)
    return hashlib.sha1('\n'.join(lines).encode('utf-8')).hexdigest()[:12]


def load_evidence_rows(path):
    if not os.path.exists(path):
        return []
    rows = []
    for n, line in enumerate(open(path, encoding='utf-8').read().split('\n'), 1):
        if not line.strip() or line.startswith('#'):
            continue
        cells = line.split('\t')
        if cells == EVIDENCE_COLUMNS:
            continue
        rows.append(dict(zip(EVIDENCE_COLUMNS, cells), row=n, cells=len(cells)))
    return rows


def apply_evidence(T, rows):
    """Put the marks on the functions; returns the errors. A row is an error when its function is gone, when
    no body of that name has the recorded hash, when an anchor changed, or when it cites no ticket."""
    errors, used = [], {}

    def find(file, qual, digest, what):
        fns = [f for f in T.by_file_name.get((file, qual.split('::')[-1]), []) if f['qual'] == qual]
        if not fns:
            return None, f'{what} {file} {qual} does not exist any more'
        hit = [f for f in fns if norm_hash(f['code']) == digest]
        if not hit:
            return None, (f'{what} {file} {qual} changed (recorded {digest}, now '
                          + ' / '.join(norm_hash(f['code']) for f in fns) + ')')
        if len(hit) > 1:
            return None, f'{what} {file} {qual} names {len(hit)} equal bodies'
        return hit[0], None

    for r in rows:
        where = f"evidence row {r['row']}: "
        if r['cells'] != len(EVIDENCE_COLUMNS):
            errors.append(where + f"{r['cells']} cells, expected {len(EVIDENCE_COLUMNS)}")
            continue
        if r['mark'] not in MARKS or r['path'] not in PATHS:
            errors.append(where + f"unknown mark or path: {r['mark']} {r['path']}")
            continue
        if not re.search(r'\bOG-\d+\b', r['evidence']) or not r['reason'].strip():
            errors.append(where + 'no ticket or audit reference (OG-nnn), or no reason')
            continue
        if r['function'] == REST:  # settled in session_throws, once the host methods' bodies are known
            if (r['mark'], r['path'], r['anchors']) != ('guard', 'session', ''):
                errors.append(where + f"a row for the rest of a file ({REST}) is a guard row of the session path without anchors")
            elif r['file'] in T.rest:
                errors.append(where + f"{r['file']} already has a row for the rest of its throws (row {T.rest[r['file']]['row']})")
            else:
                T.rest[r['file']] = r
            continue
        f, err = find(r['file'], r['function'], r['hash'], 'the marked body')
        if err:
            errors.append(where + err + '; read the body, decide whether the mark still holds, then write the '
                          f"new hash into {r['file']}'s row of host_inventory_evidence.tsv or delete the row")
            continue
        r['targets'] = []
        for a in filter(None, r['anchors'].split(';')):
            m = re.fullmatch(r'\s*(\S+) (\S+)=(\w+)\s*', a)
            target, err = find(*m.groups(), 'the anchor') if m else (None, f'malformed anchor {a!r}')
            if err:
                errors.append(where + err + '; the row rests on that body, so check the mark again, then update the hash in its anchors cell')
            else:
                r['targets'].append(target)
        if r['mark'] == 'forwards' and (T.forward(f) is not None or not r['targets']):
            errors.append(where + f"{r['function']} " + ('forwards to nothing that needs a row' if r['targets'] else
                          'has a forwards mark without an anchor'))
            continue
        p = r['path']
        if p not in f['paths']:
            errors.append(where + f"{r['function']} is not a body of the {p} path")
        elif p in f['mark']:
            errors.append(where + f"{r['function']} already has a mark ({p}, row {f['mark'][p]['row']})")
        else:
            f['mark'][p] = r
    return errors


# =================================================================== implementations

APP_FILES = ('city_view.cpp', 'city_assets.cpp')
FALLBACK = {('retail_mission.h', 'NativeHost'), ('retail_events.cpp', 'IndexCreators'),
            ('retail_radio.cpp', 'NoVehicleHost')}
HOST_FILES = ('world_host_', 'world_session', 'application_world')
NATIVE_KINDS = ('real', 'empty', 'recorded')
# OG-183: library classes that serve only the CityRender start (Continue's ScriptManager::loadGame over the Windows
# checkpoint, retailCheckpointLoadGame in retail_mission.cpp). They are counted with the CityRender application
# bodies, never as the session's routing.
# CityVisibilityHost is the scene host of the city's CityStaticBatches::update; it goes with CityRender (OG-746).
CITY_LIB = {('retail_mission.cpp', 'CheckpointScriptManager'), ('retail_mission.cpp', 'CheckpointScriptWorld'),
            ('world_static_batches.cpp', 'CityVisibilityHost')}

def _city(e):
    return _file(e) in APP_FILES or (_file(e), e['cls']) in CITY_LIB


def resolve_impls(P, clf):
    ifaces, impls, outdefs = P['ifaces'], P['impls'], P['outdefs']
    hdr_bases = {k: v['bases'] for k, v in ifaces.items()}
    by_file = defaultdict(dict)
    for r in impls:
        by_file[r['file']].setdefault(r['cls'], r)
    od_index = defaultdict(list)
    for o in outdefs:
        od_index[(o['cls'], o['method'])].append(o)

    def resolve(file, name):
        if name in by_file[file]:
            return by_file[file][name]
        for f, m in by_file.items():
            if not f.startswith('tests/') and name in m:
                return m[name]
        return None

    def all_bases(rec, seen=None):
        seen = seen if seen is not None else set()
        out = []
        for b in rec['bases']:
            if b in seen:
                continue
            seen.add(b)
            out.append(b)
            r = resolve(rec['file'], b)
            if r is not None and r is not rec:
                out += all_bases(r, seen)
            stack = list(hdr_bases.get(b, []))
            while stack:
                hb = stack.pop()
                if hb not in seen:
                    seen.add(hb)
                    out.append(hb)
                    stack += hdr_bases.get(hb, [])
        return out

    def chain(rec, seen=None):
        seen = seen if seen is not None else set()
        if id(rec) in seen:
            return []
        seen.add(id(rec))
        out = [rec]
        for b in rec['bases']:
            r = resolve(rec['file'], b)
            # an abstract base that itself implements other interfaces' methods counts
            # (RetailWorldNpcHost : RetailAiBoundNpcHost, whose retail_ai.cpp bodies answer RetailNpcHost)
            if r is not None and r is not rec:
                out += chain(r, seen)
        return out

    result = defaultdict(lambda: defaultdict(list))
    for r in impls:
        prod = not r['file'].startswith('tests/')
        for ib in all_bases(r):
            if ib not in ifaces:
                continue
            for m in ifaces[ib]['methods']:
                name = m['method']
                for c in chain(r):
                    if name in c['methods']:
                        ents = c['methods'][name]
                        bodies = [e['body'] for e in ents]
                        line = ents[0]['line']
                        where = c
                        if all(b is None for b in bodies):
                            ods = od_index.get((c['cls'], name), [])
                            stem = os.path.splitext(c['file'])[0]  # two files may each have an `Impl`
                            ods = [o for o in ods if os.path.splitext(o['file'])[0] == stem] or ods
                            if ods:
                                bodies = [ods[0]['body']]
                                line = ods[0]['line']
                                where = dict(c, file=ods[0]['file'])
                        kinds = sorted({clf.kind(b) for b in bodies})
                        kind = '/'.join(kinds)
                        result[ib][name].append(dict(file=where['file'], cls=c['cls'], via=r['cls'], line=line,
                                                     kind=kind, prod=prod, body=bodies[0]))
                        break
    return result


def receiver_type(P, fam, recv):
    """The declared class / interface of a receiver member or accessor (`RetailX &recv;`,
    `RetailX &recv()`, `std::unique_ptr<RetailX> recv`) in the file family; None unless unique."""
    cache = P.setdefault('_recv_cache', {})
    ck = (tuple(sorted(fam)), recv)
    if ck in cache:
        return cache[ck]
    occ = re.compile(r'\b' + re.escape(recv) + r'\b')
    before = re.compile(r'\b(\w+)\s*>?\s*(?:const\s*)?[&*]*\s*(?:const\s*)?$')
    after = re.compile(r'\s*(?:\(\s*\))?\s*(?:const\s*)?[;{=,)]')
    known = set(P['classdefs']) | set(P['ifaces'])
    types, accessors = set(), set()
    for f in fam:
        t = P['texts'].get(f, '')
        if recv not in t:
            continue
        for m in occ.finditer(t):
            if not after.match(t, m.end()):
                continue
            b = before.search(t[max(0, m.start() - 120):m.start()])
            if b and b.group(1) in known:
                types.add(b.group(1))
                if re.match(r'\s*\(\s*\)', t[m.end():]):
                    accessors.add(b.group(1))
    # `RetailX &recv()` wins over a same-named parameter (`Frontier(RetailWorldSession &session)`)
    if len(types) > 1 and len(accessors) == 1:
        types = accessors
    cache[ck] = types.pop() if len(types) == 1 else None
    return cache[ck]


def follow_forward(P, clf, ent):
    """One hop: a one-statement production body `recv.N(...)` / `o.recv().N(...)` whose receiver's
    declared type (found in the implementer's file family: its .h/.cpp pair and their direct
    includes) is a port class defining N (its body is classified) or a host interface (the method's
    status is then propagated from that interface method). Returns (kind, [via], body) for a throwing
    target, (kind, [via], body, file:line) for an empty one, ('iface', [via], None), or None."""
    fc = forward_call(ent['body'])
    if not fc or not fc[1]:
        return None
    name, recv = fc
    f = ent['file']
    stem = os.path.splitext(f)[0]
    fam = {f, stem + '.h', stem + '.cpp'}
    for x in list(fam):
        for inc in P['includes'].get(x, []):
            fam.add(inc)
            fam.add(os.path.splitext(inc)[0] + '.cpp')
    t = receiver_type(P, {f}, recv) or receiver_type(P, fam, recv)  # the implementer's own file first
    if not t or t == ent['cls']:
        return None
    if t in P['ifaces']:
        if any(m['method'] == name for m in P['ifaces'][t]['methods']):
            return 'iface', [t + '::' + name], None
        return None
    defs = []
    for rec in P['classdefs'].get(t, []):
        if rec['file'].startswith('tests/'):
            continue
        for e in rec['methods'].get(name, []):
            body, at = e['body'], f"{rec['file']}:{e['line']}"
            if body is None:
                ods = [o for o in P['od_by'].get((t, name), []) if not o['file'].startswith('tests/')]
                body, at = (ods[0]['body'], f"{ods[0]['file']}:{ods[0]['line']}") if ods else (None, None)
            if body is not None:
                defs.append((body, at))
    if not defs:
        return None
    kinds = {clf.kind(b) for b, _ in defs}
    if kinds == {'throw'}:
        return 'throw', [t + '::' + name], defs[0][0]
    if kinds <= {'throw', 'mixed'}:
        return 'mixed', [t + '::' + name], defs[0][0]
    if kinds == {'empty'}:  # a forward into a body that does nothing is itself a no-op
        return 'empty', [t + '::' + name], defs[0][0], defs[0][1]
    return None


# =================================================================== functions.tsv, callees

def load_functions(path):
    addr2name, name2addr = {}, defaultdict(list)
    for line in open(path, encoding='utf-8'):
        if line.startswith('#') or line.startswith('address'):
            continue
        f = line.rstrip('\n').split('\t')
        if len(f) < 8:
            continue
        a = int(f[0], 16)
        dem = f[7]
        addr2name[a] = dem
        addr2name.setdefault(a & ~1, dem)
        base = re.sub(r'\(.*', '', dem)
        name2addr[base].append(a)
        parts = base.split('::')
        if len(parts) >= 2:
            name2addr['::'.join(parts[-2:])].append(a)
    return addr2name, name2addr


NAME_RE = re.compile(r'\b((?:[A-Z]\w*::)+~?[A-Za-z_]\w*)')


def callees(text, addr2name, name2addr):
    out = []
    for m in re.finditer(r'((?:[A-Za-z_]\w*::)+~?[A-Za-z_]\w*?)(?:\([^)]*\))?\s*(?:at\s+)?0x0*([0-9a-fA-F]{5,8})\b', text):
        out.append((m.group(1), int(m.group(2), 16)))
    taken = {a for _, a in out}
    for m in HEX_RE.finditer(text):
        a = int(m.group(1), 16)
        if a not in taken and TEXT_LO <= a < TEXT_HI:
            out.append((None, a))
            taken.add(a)
    named = {n for n, _ in out if n}
    for m in NAME_RE.finditer(text):
        n = m.group(1)
        if n.startswith('std::') or n.startswith('Retail') or n in named:
            continue
        if re.match(r'\w+::0x', text[m.start():m.end() + 3]):
            continue
        out.append((n, None))
        named.add(n)
    res = []
    for n, a in out:
        rec = dict(name=n, addr=None, symbol=None, verified=False)
        if a is not None:
            if TEXT_LO <= a < TEXT_HI:
                rec['addr'] = '0x%x' % a
                s = addr2name.get(a) or addr2name.get(a | 1)
                if s:
                    rec['symbol'] = s
                    rec['verified'] = (n is None) or (n.split('::')[-1] in s)
            else:
                continue
        elif n:
            cands = name2addr.get(n) or name2addr.get('::'.join(n.split('::')[-2:]))
            if cands:
                cands = sorted(set(cands))
                rec['addr'] = '0x%x' % cands[0] if len(cands) == 1 else None
                rec['candidates'] = ['0x%x' % c for c in cands[:6]]
                rec['symbol'] = addr2name[cands[0]] if len(cands) == 1 else None
                rec['verified'] = len(cands) == 1
        if rec['name'] is None and rec['symbol']:
            rec['name'] = re.sub(r'\(.*', '', rec['symbol'])
        res.append(rec)
    return res


SKIP_LINE = re.compile(r'\b(unbound|notOwned|unported|unboundFps|refuse|nullDereference|need)\s*\(|\bthrow\b|'
                       r'no (native )?owner|not ported|unported|endpoint')


class CitationIndex:
    """Production lines citing an original address / Class::name, outside host declarations and
    outside throw / unbound / "not ported" sites (OG-184 build_inventory.owner_hits, indexed)."""

    def __init__(self, port, ifaces):
        decl = defaultdict(set)
        for v in ifaces.values():
            for m in v['methods']:
                lo = m['line'] - (8 if m['above'] else 0)
                decl[v['file']].update(range(lo, m['line'] + 4))
        self.code = {}
        self.by_addr = defaultdict(list)
        self.by_name = defaultdict(list)
        for p in sorted(glob.glob(os.path.join(port, '*.cpp')) + glob.glob(os.path.join(port, '*.h'))):
            f = os.path.basename(p)
            lines = open(p, encoding='utf-8', errors='replace').read().split('\n')
            self.code[f] = lines
            for i, t in enumerate(lines, 1):
                if i in decl.get(f, ()) or SKIP_LINE.search(t):
                    continue
                for m in HEX_RE.finditer(t):
                    self.by_addr[int(m.group(1), 16)].append((f, i, t))
                for m in re.finditer(r'((?:\w+::)+~?\w+)\b', t):
                    full = m.group(1)
                    parts = full.split('::')
                    for k in range(len(parts) - 1):
                        self.by_name['::'.join(parts[k:])].append((f, i, t))

    def hits(self, cal, method):
        if cal.get('addr'):
            a = int(cal['addr'], 16)
            cand = self.by_addr.get(a, []) + self.by_addr.get(a ^ 1, [])
        elif cal.get('name') and '::' in cal['name']:
            cand = self.by_name.get(cal['name'], [])
        else:
            return []
        out, seen = [], set()
        pat = re.compile(r'[.>]\s*' + re.escape(method) + r'\s*\(') if method else None
        for f, i, t in sorted(cand):
            if (f, i) in seen:
                continue
            seen.add((f, i))
            if pat and pat.search(t):
                continue
            out.append(f'{f}:{i}')
        return out

    def symbol_at(self, hit):
        f, l = hit.rsplit(':', 1)
        l = int(l)
        lines = self.code[f]
        member = None
        for k in range(l - 1, min(l + 6, len(lines))):
            t = re.sub(r'//.*', '', lines[k]).strip()
            if not t:
                continue
            mm = re.search(r'(?:(\w+)::)?(~?[A-Za-z_]\w*)\s*\(', t)
            if mm and mm.group(2) not in ('if', 'for', 'while', 'switch', 'return', 'sizeof', 'static_cast',
                                           'reinterpret_cast', 'const_cast', 'throw', 'catch'):
                member = (mm.group(1) + '::' if mm.group(1) else '') + mm.group(2)
                break
        cls = None
        for k in range(l - 1, -1, -1):
            mm = re.match(r'\s*(?:class|struct)\s+(\w+)[^;]*$', lines[k])
            if mm and not lines[k].rstrip().endswith(';'):
                cls = mm.group(1)
                break
            if re.match(r'^\S.*\)\s*(const)?\s*\{?\s*$', lines[k]) and '::' in lines[k]:
                break
        sym = member or '?'
        if cls and '::' not in sym and f.endswith('.h'):
            sym = cls + '::' + sym
        return f'{hit} {sym}'


# =================================================================== OG-184 classification rules

# Methods the production step-9 switchPlayerContext0 reaches through the real
# RetailPlayerObject::switchContext 0x301a75, which the original-execution rig does not run.
PRODUCTION_LOAD = {('RetailPlayerObjectHost', m) for m in (
    'freezeRunningScripts', 'unlockFrozenScripts', 'resetWantedLevel', 'constructContextScene',
    'bindContextAnimation', 'setContextMaterialFiltering', 'setContextCulling', 'bindBodyUserData',
    'hudSwitchWeapon', 'hudShowCash', 'updateContextSky', 'setMap', 'retroEffect')}
PRODUCTION_LOAD |= {('RetailPlayerHost', m) for (_, m) in list(PRODUCTION_LOAD)}
NOT_LOAD_IFACES = {'RetailRocketObjectHost', 'RetailExplosionHost', 'RetailWeaponHost', 'RetailSpawnPointHost'}
NOT_LOAD = {('RetailSessionBoundary', 'decodePreloadSound')}
SEAM_EXTRA = {'RetailAnimationPoseEvaluator', 'RetailScenePoolFactory'}
# The 71 interfaces OG-184 (9e371f9) classified as host. They stay tracked as hosts after their
# implementation lands (otherwise the 75% rule would turn every finished host into a seam).
OG184_HOSTS = {
    'CarSoundCallbacks', 'RetailAiBoundNpcHost', 'RetailAiCombatSfxHost', 'RetailAiDetectHost',
    'RetailAiNpcBindingHost', 'RetailAiVehicleBindingHost', 'RetailAiWorld', 'RetailBulletTraceHost',
    'RetailCameraHost', 'RetailCharacterCombatHost', 'RetailCharacterHost', 'RetailCharacterPhysics',
    'RetailCharacterVehicle', 'RetailCombatSeatVehicle', 'RetailContactHost', 'RetailControlHost',
    'RetailDirectPlayerHost', 'RetailDriveWellHost', 'RetailExplosionHost', 'RetailLevelObjectFactory',
    'RetailLevelObjectHighlightHost', 'RetailLevelObjectKindsHost', 'RetailLevelObjectLock',
    'RetailLevelObjectTargetHost', 'RetailLoadingHost', 'RetailMenuHost', 'RetailMenuMapHost',
    'RetailMissionHost', 'RetailMissionManagerHost', 'RetailNpcCombatBindingHost', 'RetailNpcCombatHost',
    'RetailNpcHost', 'RetailNpcPathHost', 'RetailNpcRandomPosition', 'RetailNpcVehicle',
    'RetailPlayerHost', 'RetailPlayerObjectHost', 'RetailPlayerObserver', 'RetailPlayerShop',
    'RetailPlayerTargetCamera', 'RetailPlayerTargetHost', 'RetailPlayerTargetLock',
    'RetailPlayerWeaponHost', 'RetailPreferencesSource', 'RetailPreferencesTarget', 'RetailRenderFXHost',
    'RetailReviveHost', 'RetailRewardHost', 'RetailRocketHost', 'RetailRocketObjectHost', 'RetailSaveSource',
    'RetailScenePoolTimer', 'RetailScriptGameManager', 'RetailScriptGameWorld', 'RetailScriptHost',
    'RetailScriptManagerHost', 'RetailSessionBoundary', 'RetailSideMissionHost', 'RetailSoundSlotHost', 'RetailSpawnPointActor',
    'RetailSpawnPointHost', 'RetailVehicleHost', 'RetailVehiclePhysicAttributes', 'RetailVehicleRadioHost',
    'RetailVisibilityHost', 'RetailWantedHost', 'RetailWeaponHost', 'RetailWeaponHud',
    'RetailWeaponManagerHost', 'RetailWorldLoadHost', 'RetailWorldVehicles'}


def _file(e):
    return e['at'].split(':')[0]


def base_kind(k):
    return k.replace('(out-of-class)', '')


def backing(x, library_only=False):
    prod = x['production']
    if library_only:
        prod = [e for e in prod if not _file(e).startswith(HOST_FILES)]
    lib = [e for e in prod if not _city(e) and (_file(e), e['cls']) not in FALLBACK]
    app = [e for e in prod if _city(e)]
    fb = [e for e in prod if (_file(e), e['cls']) in FALLBACK]
    lk = {k for e in lib for k in base_kind(e['kind']).split('/')}
    ak = {k for e in app for k in base_kind(e['kind']).split('/')}
    if lk & set(NATIVE_KINDS):
        return 'native'
    if any(e['cls'] == 'RetailSessionHost' and 'mixed' in e['kind'] for e in lib):
        return 'native'
    if 'mixed' in lk:
        return 'partial'
    if 'hook' in lk:
        return 'hook'
    if 'frontier' in lk:
        return 'frontier'
    if lk:
        return 'throws'  # every library body throws (an application duplicate does not route it)
    if ak & (set(NATIVE_KINDS) | {'mixed'}):
        return 'app'
    if fb:
        return 'fallback'
    if ak:
        return 'app'
    return 'none'


def role_of(records):
    """host: an OG-184 host, or an interface the port's library classes (outside world_host_* /
    world_session* / application_world*) do not implement natively (>= 75% native, or all native / partial)."""
    c = {}
    for x in records:
        c.setdefault(x['interface'], Counter())[backing(x, library_only=True)] += 1
    out = {}
    for k, v in c.items():
        n = sum(v.values())
        nat = v['native']
        seam = (nat + v['partial'] == n and nat > 0) or nat >= 0.75 * n or k in SEAM_EXTRA
        out[k] = 'host' if (k in OG184_HOSTS or not seam) else 'seam'
    return out


def owner_of(x):
    for c in x['callees']:
        n = c.get('name') or ''
        if '::' in n:
            parts = n.split('::')
            if parts[0] == 'irr':
                parts = parts[2:] if len(parts) > 2 else parts
            return parts[0] if len(parts) > 1 else n
    m = re.search(r'\b(PlayerTest|Character|NPC|Vehicle|CHudManager|HudManager|SoundManager|CameraManager|'
                  r'WeaponManager|AchievementManager|ScriptManager|MenuManager|MiniMap|Map|GS3DStuff|'
                  r'ISceneNode|IVideoDriver|CColladaDatabase|PhysicAttributes|Box2DUserInfo|b2Body|b2World|'
                  r'EventManager|Ev\w+|LevelObject|GameObjectManager|Lock|WantedLevelManager|WantedMeter|'
                  r'CControlManager|TouchScreenBase|Application|SaveGame|CSound|Weapon|Rocket|Explosion|'
                  r'SpawnPoint|Item|Shop|Checkpoint|Path|Mission|Script|AIManager|CarSounds|Trail\w*|'
                  r'BulletTraceManager|SceneNodeManager|CGameFactory|CCarFactory|RenderFX|gameswf|'
                  r'Widgets|Menus|vt\+0x[0-9a-f]+)\b', x['comment'] + ' ' + x.get('section', ''))
    return m.group(1) if m else '?'


def load_evidence(x):
    w = set(x['world_load_rig'])
    if (x['interface'], x['method']) in PRODUCTION_LOAD:
        return 'production switchContext (rig marks unreached)'
    if x['interface'] in NOT_LOAD_IFACES or (x['interface'], x['method']) in NOT_LOAD:
        return None
    if 'recorded' in w:
        return 'rig records an original endpoint line'
    if w & {'real', 'empty', 'mixed'}:
        return 'rig implements it for the load (no unreached marker)'
    return None


def phase(x):
    w = set(x['world_load_rig'])
    if (x['interface'], x['method']) in PRODUCTION_LOAD:
        return 'load'
    if x['interface'] in NOT_LOAD_IFACES or (x['interface'], x['method']) in NOT_LOAD:
        return 'teardown' if 'teardown' in w else 'frame'
    if w & {'real', 'recorded', 'empty', 'mixed'}:
        return 'load'
    if 'teardown' in w:
        return 'teardown'
    return 'frame'


OWNER_ALIAS = {'HudManager': 'CHudManager', 'Gauge': 'CHudManager', 'AnimatedButton': 'CHudManager',
               'Ammo': 'CHudManager', 'WantedMeter': 'CHudManager', 'Cash': 'CHudManager',
               'CSound': 'SoundManager', 'CStaticSoundsPool': 'SoundManager', 'CarSounds': 'SoundManager',
               'Map': 'MiniMap', 'Player': 'PlayerTest', 'ControlManager': 'CControlManager',
               'FPSCamera': 'CameraManager', 'Script': 'ScriptManager', 'Race': 'ScriptManager',
               'Revive': 'Mission', 'IMissionCondition': 'Mission', 'Randomizer': 'Application',
               'ITimelineController': 'ISceneNode', 'IReferenceCounted': 'ISceneNode',
               'CustomBillboardSceneNode': 'ISceneNode', 'IVideoDriver': 'ISceneNode',
               'StringManager': 'MenuManager', 'Menus': 'MenuManager', 'Widgets': 'MenuManager',
               'MenuWidget': 'MenuManager', 'MenuState': 'MenuManager', 'TouchScreenBase': 'MenuManager',
               'StateMachine': 'MenuManager', 'GSLoading': 'MenuManager', 'Message': 'MenuManager',
               'GSBlockingTutorial* StateMachine': 'MenuManager', 'GSFade* StateMachine': 'MenuManager',
               'GSSideMissionMenu* StateMachine': 'MenuManager', 'RenderFX': 'RenderFX', 'gameswf': 'RenderFX',
               'SavePrimaryInterface': 'SaveGame', 'EvPlayer': 'EventManager', 'EvNPC': 'EventManager',
               'EvVehicle': 'EventManager', 'EvNPCVehicle': 'EventManager', 'EvLevelObject': 'EventManager',
               'EvScript': 'EventManager', 'Event': 'EventManager', 'GOM': 'GameObjectManager',
               'GameObject': 'GameObjectManager', 'Box2DUserInfo': 'b2World', 'b2Body': 'b2World',
               'b2Fixture': 'b2World', 'b2Contact': 'b2World', 'PhysicsBodyData': 'b2World',
               'CameraTouchControl': 'CameraManager', 'CVehicleCamera': 'CameraManager',
               'CFollowCamera': 'CameraManager', 'BulletTraceManager': 'GS3DStuff', 'Trail': 'GS3DStuff',
               'TrailManager': 'GS3DStuff', 'SceneNodeManager': 'GS3DStuff', 'CustomSkyBoxSceneNode': 'GS3DStuff',
               'CGameFactory': 'GS3DStuff', 'CCarFactory': 'GS3DStuff', 'CColladaDatabase': 'ISceneNode',
               'AnimatedObject': 'AnimObject', 'Rocket': 'Rocket', 'TextureCache': 'ISceneNode'}

NATIVE_OWNER = {
    'PlayerTest': 'retail_player_object.h RetailPlayerObject (+ retail_player.h RetailPlayer)',
    'Character': 'retail_character.h RetailCharacter / RetailCharacterCombat',
    'NPC': 'retail_npc.h RetailNpc', 'Vehicle': 'retail_vehicle.h RetailVehicle',
    'LevelObject': 'retail_level_object.h RetailLevelObject',
    'GameObjectManager': 'retail_game_object_manager.h RetailGameObjectManager',
    'WantedLevelManager': 'retail_wanted.h RetailWantedLevelManager (session RetailWantedState)',
    'ScriptManager': 'retail_script_vm.h RetailScriptExecution / retail_session.h RetailSessionHost',
    'Mission': 'retail_mission_lifecycle.h RetailMission / RetailRevive / RetailReward',
    'CameraManager': 'retail_camera.h RetailCameraManager', 'CControlManager': 'retail_controls.h RetailControlManager',
    'WeaponManager': 'retail_weapon_manager.h RetailWeaponManager',
    'Weapon': 'retail_weapon_manager.h RetailWeaponState / RetailWeaponObject', 'AIManager': 'retail_ai.h RetailAiManager',
    'PhysicAttributes': 'retail_actor_physics.h / retail_height.h (RetailPhysicAttributes paths)',
    'EventManager': 'retail_events.h RetailEventManager',
    'CHudManager': 'retail_hud.h RetailHud (+ RetailHudWantedMeter, RetailHudAmmo)',
    'MiniMap': 'retail_minimap.h RetailMiniMap / RetailMapState', 'SoundManager': 'retail_audio.h RetailAudio',
    'AchievementManager': 'retail_achievements.h RetailAchievementState', 'SaveGame': 'retail_save.h RetailSaveGame',
    'MenuManager': 'retail_menu.h RetailMenu* / menu_runtime.cpp MenuRuntime',
    'RenderFX': 'menu_runtime.cpp / gameswf_ext (RenderFX)', 'Explosion': 'retail_weapon_effects.h RetailExplosion',
    'Rocket': 'retail_weapon_effects.h RetailRocket', 'Item': 'retail_level_object_kinds.h RetailItem',
    'Shop': 'retail_level_object_kinds.h RetailShopObject', 'Checkpoint': 'retail_level_object_kinds.h RetailCheckpointObject',
    'Path': 'retail_level_object_kinds.h RetailPath', 'SpawnPoint': 'retail_spawn_point.h RetailSpawnPointSystem',
    'AnimObject': 'retail_hud.h RetailAnimObject',
    'GS3DStuff': 'retail_world_load.h / retail_actor_scene.h (partial: no texture-layer filtering, culling)',
    'ISceneNode': 'retail_actor_scene.h / retail_actor_graph.h (partial scene-graph model)',
    'Application': 'none (application statics)', 'Lock': 'retail_lock.h RetailLockInstance',
    'b2World': 'Box2D (third party)',
}


def owner(x):
    o = owner_of(x)
    if o.startswith('vt+'):
        return '(virtual ' + o + ')'
    return OWNER_ALIAS.get(o, o)


# =================================================================== clusters

CL = OrderedDict()


def cl(cid, title, files, deps, note='', progress=''):
    CL[cid] = dict(id=cid, title=title, resources=files, dependencies=deps, note=note, progress=progress)


cl('K01', 'World-load frontier: steps 0-6, 9, 10 bindings and GSLoading', [
    'port/world_session.h', 'port/world_session.cpp (new RetailWorldSession: owners, RetailWorldLoadHost frontier, RetailLoadingHost)'],
   [], 'Bind-only for most: WORLD_LOAD.md "Remaining host methods" table A. Owns the production CGameFactory/CCarFactory '
       '(RetailLevelObjectFactory) and the RetailScenePoolTimer (device clock).')
cl('K02', 'Session boundary: sky / glow / trail / fog / bullet renderer statements', [
    'port/world_host_boundary.h', 'port/world_host_boundary.cpp (OG-191: production)'], ['K01'],
   'RetailSessionBoundary + RetailBulletTraceHost.')
cl('K03', 'Lock and targeting (Lock singleton, LevelObject target / highlight hosts)', [
    'port/retail_lock.h', 'port/retail_lock.cpp (new: Lock 0x2fd079 ctor billboard, getInstance, setTarget)',
    'port/world_host_targets.h', 'port/world_host_targets.cpp'], ['K01'],
   'Load-critical: PlayerTest ctor _SetTarget(0,false) reaches Lock::getInstance / setTarget at step 9.')
cl('K04', 'Player context switch (step 9 switchContext) and Player construction', [
    'port/world_host_player.h', 'port/world_host_player_context.cpp'], ['K01', 'K03'],
   'Production switchPlayerContext0 runs the real RetailPlayerObject::switchContext; the rig does not.')
cl('K05', 'Player object frame host (PlayerTest update callees, observer, shop, direct controller)', [
    'port/world_host_player_frame.h',
    'port/world_host_player_frame.cpp (OG-203: production, composed by RetailWorldSession into RetailWorldPlayerHost)'],
   ['K04'],
   progress='OG-203: done; OG-603: moveTo runs RetailPlayer::moveTo over the K05 door reads')
cl('K06', 'Player host: vehicle enter/exit/doors (RetailPlayerHost, vehicle side)', [
    'port/world_host_player_vehicle.h', 'port/world_host_player_vehicle.cpp'], ['K04', 'K09'],
   '')
cl('K07', 'Player host: script / camera / animation / collision side (RetailPlayerHost rest)', [
    'port/world_host_player_script.h', 'port/world_host_player_script.cpp'], ['K04'], progress='OG-205: done')
cl('K08', 'Vehicle scene, material and timeline operations (load + teardown)', [
    'port/world_host_vehicle_scene.h', 'port/world_host_vehicle_scene.cpp'], ['K01'],
   'VehicleHost scene callees: texture/rootRecord/sceneOperations/gameFactory are the load-reached ones.')
cl('K09', 'Vehicle physics, lights, damage, doors (Vehicle-owned callees + PhysicAttributes)', [
    'port/world_host_vehicle_physics.h', 'port/world_host_vehicle_physics.cpp',
    'port/world_host_world_vehicles.cpp (RetailWorldVehicles over the GOM list; OG-196: answered by K45\'s RetailWorldEligibleVehicles)'],
   ['K08'], progress='OG-197; K20, K21, K45 dependencies')
cl('K10', 'Vehicle player / mission / event callees (PlayerTest stats, ScriptManager, EventManager, Explosion)', [
    'port/world_host_vehicle_world.h', 'port/world_host_vehicle_world.cpp'], ['K08', 'K13'],
   progress='OG-198: done; K15, K21 dependencies')
cl('K11', 'HUD manager callees (CHudManager, WantedMeter, gauges, weapon HUD) across world hosts', [
    'port/world_host_hud.h', 'port/world_host_hud.cpp'], ['K01'],
   'Binds the native RetailHud (retail_hud.h).')
cl('K12', 'SoundManager / CSound / CarSounds / radio callees across world hosts', [
    'port/world_host_sound.h', 'port/world_host_sound.cpp'], ['K01'],
   'Binds RetailAudio (retail_audio.h).', progress='OG-199: done')
cl('K13', 'AchievementManager and PlayerTest stats callees across world hosts', [
    'port/world_host_achievements.h', 'port/world_host_achievements.cpp'], ['K01'],
   'Binds RetailAchievementState.')
cl('K14', 'WeaponManager / Weapon object hosts', ['port/world_host_weapon.h', 'port/world_host_weapon.cpp'],
   ['K01', 'K11'], progress="OG-210: done; K03, K05, K13 dependencies; K12 the session's, OG-199")
cl('K15', 'Explosion host', ['port/world_host_explosion.h', 'port/world_host_explosion.cpp'], ['K08', 'K03'],
   progress='OG-211: done')
cl('K16', 'Rocket projectile and Rocket level-object hosts', ['port/world_host_rocket.h', 'port/world_host_rocket.cpp'],
   ['K14', 'K15'])
cl('K17', 'NPC / Character host (NpcHost, AiBoundNpcHost, CharacterHost, NPC path)', [
    'port/world_host_npc.h', 'port/world_host_npc.cpp'], ['K01'])
cl('K18', 'Character combat host (RetailCharacterCombatHost)', ['port/world_host_npc_combat.h', 'port/world_host_npc_combat.cpp'],
   ['K17'], progress='OG-206: done')
cl('K19', 'NPC combat bindings (RetailNpcCombatHost, RetailNpcCombatBindingHost)',
   ['port/world_host_npc_combat_binding.h', 'port/world_host_npc_combat_binding.cpp'], ['K18'], progress='OG-207: done')
cl('K20', 'NPC / combat vehicle seats (RetailNpcVehicle, RetailCharacterVehicle, RetailCombatSeatVehicle)',
   ['port/world_host_npc_vehicle.h', 'port/world_host_npc_vehicle.cpp'], ['K17', 'K09'])
cl('K21', 'AI hosts (AiWorld, AiDetectHost, AiCombatSfxHost, AI binding hosts)', [
    'port/world_host_ai.h', 'port/world_host_ai.cpp'], ['K17'], progress='OG-209: done; K04, K10, K12, K20, K45 dependencies')
cl('K22', 'Spawn points (RetailSpawnPointHost, RetailSpawnPointActor)', ['port/world_host_spawn.h', 'port/world_host_spawn.cpp'],
   ['K17', 'K09'], 'Replaces city_view CitySpawnScheduler.', progress='OG-201: done; K20, K21 dependencies')
cl('K23', 'Contacts and visibility (Box2D user data, RetailContactHost, RetailVisibilityHost)', [
    'port/world_host_contacts.h', 'port/world_host_contacts.cpp', 'port/world_host_visibility.h',
    'port/world_host_visibility.cpp (OG-200: production, composed by RetailWorldSession)'], ['K01'],
   'world_static_batches CityVisibilityHost is the duplicate implementation.', progress='OG-200: done; K15 / K18 / K20 parts, collision bodies strict')
cl('K24', 'Camera host: vehicle / FPS / touch / listener / shake callees', [
    'port/world_host_camera.h', 'port/world_host_camera.cpp (OG-202: production, composed by RetailWorldSession into RetailPlayerCameraHost)'],
   ['K09', 'K12'], 'RetailPlayerCameraHost throws these; city_view CityCameraHost answers them over the approximate playback.',
   progress='OG-202: done; K11 CHudManager::sniping dependency')
cl('K25', 'Control host A: on-foot / combat / weapon callees', ['port/world_host_controls.h', 'port/world_host_controls_foot.cpp'],
   ['K04', 'K14'])
cl('K26', 'Control host B: driving / vehicle / radio callees', ['port/world_host_controls_drive.h', 'port/world_host_controls_drive.cpp'],
   ['K25', 'K09', 'K11'], progress='OG-214: done; K04, K12, K20 dependencies')
cl('K27', 'Level-object kinds host (Item / Checkpoint / Shop / Path callees)', [
    'port/world_host_kinds.h', 'port/world_host_kinds.cpp'], ['K01', 'K11'],
   'Load-reached: wantedLevel, minimap, setupItemSceneNode.', progress='OG-195: done; K13, K20 / K38 / K42 dependencies')
cl('K28', 'Script game world (ScriptManager::loadGame / resetGame callees) and script game manager', [
    'port/world_host_script_game.h', 'port/world_host_script_game.cpp'], ['K04', 'K13'],
   'Load-reached by loadScript -> loadGame(!continuing) at step 11.')
cl('K29', 'ScriptManager host (RetailScriptManagerHost)', ['port/world_host_script_manager.h', 'port/world_host_script_manager.cpp'],
   ['K28'])
cl('K30', 'Mission host (Mission::idle / update callees)', ['port/world_host_mission.h', 'port/world_host_mission.cpp'],
   ['K28', 'K11'], '',
   progress="OG-217: done; K13, K31 / K33 / K41 dependencies; K12 the session's, OG-199")
cl('K31', 'Revive / reward / mission manager hosts', ['port/world_host_mission_flow.h', 'port/world_host_mission_flow.cpp'],
   ['K30'], '')
cl('K32', 'Wanted level and drive-well condition hosts', ['port/world_host_wanted.h', 'port/world_host_wanted.cpp'],
   ['K11', 'K09'], 'retail_mission.h NativeHost fallback: consolidation.',
   progress='OG-219: done; K13, K38 / K42, K34 dependencies')
cl('K33', 'Script VM host S1: level objects, GOM, items, shops, paths',
   ['port/world_host_script_objects.h', 'port/world_host_script_objects.cpp'],
   ['K28'], 'RetailMissionScriptHost answers via RetailMissionHooks/RetailTravelHooks, which only tests bind.')
cl('K34', 'Script VM host S2: vehicles', ['port/world_host_script_vehicles.h', 'port/world_host_script_vehicles.cpp'], ['K33', 'K09'])
cl('K35', 'Script VM host S3: NPCs, characters, AI', ['port/world_host_script_npcs.h', 'port/world_host_script_npcs.cpp'],
   ['K33', 'K17', 'K21'])
cl('K36', 'Script VM host S4: player, controls, camera', ['port/world_host_script_player.h', 'port/world_host_script_player.cpp'],
   ['K33', 'K04'])
cl('K37', 'Script VM host S5: ScriptManager / mission / race / events / wanted', [
    'port/world_host_script_flow.h', 'port/world_host_script_flow.cpp'], ['K33', 'K29'])
cl('K38', 'Script VM host S6: menus, HUD, sound, tutorials', ['port/world_host_script_ui.h', 'port/world_host_script_ui.cpp'],
   ['K33', 'K11', 'K12'])
cl('K39', 'Side missions A: world callees (characters, NPCs, GOM, vehicles, checkpoints)', [
    'port/world_host_side_mission.h', 'port/world_host_side_mission_world.cpp'], ['K17', 'K09'])
cl('K40', 'Side missions B: UI / achievements / script callees', ['port/world_host_side_mission_ui.cpp'],
   ['K39', 'K11', 'K13'])
cl('K41', 'SaveGame source and preferences', ['port/world_host_save.h', 'port/world_host_save.cpp'], ['K13', 'K14'])
cl('K44', 'Control host C: camera / HUD / menu / tutorial / sound callees',
   ['port/world_host_controls_ui.h', 'port/world_host_controls_ui.cpp'], ['K25', 'K11', 'K12', 'K24'],
   progress='OG-215: done')
cl('K45', 'Vehicle PhysicAttributes and the GS3DStuff vehicle step (RetailVehiclePhysicAttributes, RetailWorldVehicles)',
   ['port/world_host_vehicle_attributes.h', 'port/world_host_vehicle_attributes.cpp (OG-196: production, composed by RetailWorldSession)'],
   ['K01'], 'Heights / jump surfaces come from the native RetailHeightController (retail_height.h) and the jump tables.',
   progress='OG-196: done')
cl('K42', 'Menu host (MenuManager over menu_runtime)', ['port/menu_runtime.cpp (RetailMenuHost methods)'], [],
   'Front-end: not reached by GS3DStuff::load or GS3DStuff::update.')
cl('K43', 'Menu map and RenderFX hosts', ['port/menu_runtime_map.cpp', 'port/menu_runtime_renderfx.cpp'], ['K42'],
   'Front-end.')

ORDER = [('A (world load)', ['K01', 'K03', 'K11', 'K13', 'K04', 'K02', 'K28', 'K08', 'K17', 'K27']),
         ('B (frame services)', ['K45', 'K09', 'K10', 'K12', 'K23', 'K22', 'K24']),
         ('C (actors)', ['K05', 'K06', 'K07', 'K18', 'K19', 'K20', 'K21', 'K14', 'K15', 'K16', 'K25', 'K26', 'K44']),
         ('D (scripts, missions, save)', ['K29', 'K30', 'K31', 'K32', 'K33', 'K34', 'K35', 'K36', 'K37', 'K38',
                                          'K39', 'K40', 'K41']),
         ('E (front-end)', ['K42', 'K43'])]

SCRIPT_SPLIT = {
    'K33': {'LevelObject', 'GameObjectManager', 'Item', 'Shop', 'Path', 'Lock', 'Checkpoint', '?'},
    'K34': {'Vehicle', 'PhysicAttributes'},
    'K35': {'NPC', 'Character', 'AIManager'},
    'K36': {'PlayerTest', 'CControlManager', 'CameraManager', 'ISceneNode', 'Application', 'WeaponManager'},
    'K37': {'ScriptManager', 'Mission', 'EventManager', 'WantedLevelManager', 'AchievementManager'},
    'K38': {'MenuManager', 'CHudManager', 'SoundManager', 'AnimObject'},
}
SIDE_WORLD = {'Character', 'NPC', 'GameObjectManager', 'LevelObject', 'Vehicle', 'PhysicAttributes', 'Checkpoint',
              'AIManager', 'PlayerTest', '(virtual vt+0x40)'}
CONTROL_FOOT = {'PlayerTest', 'Character', 'Weapon', 'WeaponManager'}
VEH_SCENE = {'GS3DStuff', 'ISceneNode', '(virtual vt+0x44)'}
VEH_WORLD = {'PlayerTest', 'AchievementManager', 'ScriptManager', 'EventManager', 'Explosion', 'LevelObject',
             'Application'}
PLAYERHOST_VEHICLE = {'Vehicle', 'LevelObject', 'PhysicAttributes', 'ISceneNode', 'GS3DStuff'}
CROSS = {'CHudManager': 'K11', 'SoundManager': 'K12', 'AchievementManager': 'K13', 'Lock': 'K03'}
CROSS_EXEMPT = {'RetailScriptHost', 'RetailSideMissionHost', 'RetailMenuHost', 'RetailMenuMapHost',
                'RetailRenderFXHost', 'RetailSessionBoundary', 'RetailMissionHost', 'RetailReviveHost',
                'RetailRewardHost', 'RetailMissionManagerHost', 'RetailPreferencesSource',
                'RetailPreferencesTarget', 'RetailSaveSource', 'RetailScriptManagerHost',
                'RetailScriptGameWorld', 'RetailScriptGameManager', 'RetailDriveWellHost', 'RetailWantedHost',
                'RetailControlHost', 'RetailWorldLoadHost', 'RetailLoadingHost'}

# OG-184 interface clusters, plus explicit entries for interfaces added after 9e371f9 whose doc
# comment names no cluster or names a reader rather than the implementer.
IFACE_CLUSTER = {
    'RetailWorldLoadHost': 'K01', 'RetailLoadingHost': 'K01', 'RetailScenePoolTimer': 'K01',
    'RetailLevelObjectFactory': 'K01',
    'RetailSessionBoundary': 'K02', 'RetailBulletTraceHost': 'K02',
    'RetailLevelObjectTargetHost': 'K03', 'RetailLevelObjectLock': 'K03', 'RetailLevelObjectHighlightHost': 'K03',
    'RetailPlayerTargetLock': 'K03', 'RetailPlayerTargetCamera': 'K03', 'RetailPlayerTargetHost': 'K03',
    'RetailCharacterPhysics': 'K04',
    'RetailPlayerObserver': 'K05', 'RetailPlayerShop': 'K05', 'RetailDirectPlayerHost': 'K05',
    'RetailVehiclePhysicAttributes': 'K45', 'RetailWorldVehicles': 'K45',
    'RetailSoundSlotHost': 'K12', 'CarSoundCallbacks': 'K12', 'RetailVehicleRadioHost': 'K12',
    'RetailWeaponHud': 'K11', 'RetailHudInput': 'K11', 'RetailHudRewardSource': 'K11',
    'RetailWeaponHost': 'K14', 'RetailWeaponManagerHost': 'K14', 'RetailPlayerWeaponHost': 'K14',
    'RetailExplosionHost': 'K15', 'RetailRocketHost': 'K16', 'RetailRocketObjectHost': 'K16',
    'RetailNpcHost': 'K17', 'RetailAiBoundNpcHost': 'K17', 'RetailCharacterHost': 'K17', 'RetailNpcPathHost': 'K17',
    'RetailNpcRandomPosition': 'K17',
    'RetailCharacterCombatHost': 'K18', 'RetailNpcCombatHost': 'K19', 'RetailNpcCombatBindingHost': 'K19',
    'RetailNpcVehicle': 'K20', 'RetailCharacterVehicle': 'K20', 'RetailCombatSeatVehicle': 'K20',
    'RetailAiWorld': 'K21', 'RetailAiDetectHost': 'K21', 'RetailAiCombatSfxHost': 'K21',
    'RetailAiNpcBindingHost': 'K21', 'RetailAiVehicleBindingHost': 'K21',
    'RetailSpawnPointHost': 'K22', 'RetailSpawnPointActor': 'K22',
    'RetailContactHost': 'K23', 'RetailVisibilityHost': 'K23',
    'RetailCameraHost': 'K24',
    'RetailLevelObjectKindsHost': 'K27', 'RetailItemPickupHost': 'K27',
    'RetailScriptGameWorld': 'K28', 'RetailScriptGameManager': 'K28', 'RetailScriptManagerHost': 'K29',
    'RetailMissionHost': 'K30', 'RetailReviveHost': 'K31', 'RetailRewardHost': 'K31',
    'RetailMissionManagerHost': 'K31',
    'RetailWantedHost': 'K32', 'RetailDriveWellHost': 'K32',
    'RetailSaveSource': 'K41', 'RetailPreferencesSource': 'K41', 'RetailPreferencesTarget': 'K41',
    'RetailMenuHost': 'K42', 'RetailMenuMapHost': 'K43', 'RetailRenderFXHost': 'K43',
    # ---- added after the OG-184 snapshot
    'RetailFxEventListener': 'K43',            # RenderFX::EventListener (MenuFX), menu_runtime
    'RetailGS3DStuffHost': 'K01',              # the GS3DStuff state of the application StateMachine (OG-249/250)
    'RetailGSLoadingHost': 'K01', 'RetailLoadingScreen': 'K01',
    'RetailGSFailureHost': 'K31', 'RetailGSBustedMenuHost': 'K31',  # GSFailure / GSBustedMenu (OG-256 / OG-266)
    'RetailWorldAiSight': 'K21',               # LevelObject::canSeeLevelObject for the AI binding hosts (OG-271)
    'RetailWorldMissionSession': 'K01', 'RetailWorldMissionFlowSession': 'K01',  # session owners
    'RetailMissionPlayer': 'K01',              # MissionConditionStayWithin's PlayerTest reads (OG-321; the session binding)
    'RetailWorldVisibilityParts': 'K23',
    'RetailMissionConditionWorld': 'K30',      # MenuManager / StringManager / Player callees of the conditions (OG-753)
    'RetailScriptFlowWorld': 'K37',            # world_host_script_flow.h (its doc lists the K33..K37 siblings)
    'RetailBulletTraceSceneNode': 'K02',       # BulletTraceManager's ISceneNode side, beside RetailBulletTraceHost (OG-268)
    'RetailBulletTraceSceneHost': 'K02',       # its impacts and driver; only the session implements the four hooks (OG-746)
    'RetailGs3dWorld': 'K01',                  # GS3DStuff::update list-0 / proximity callees (OG-272, world_host_gs3d.h)
    'RetailItemPickupCallees': 'K27',          # Item::pickup 0x2fcff9 over the canonical RetailItem (OG-272)
    'Host': 'K08',                             # RetailVehicleExplosionStage::Host: postExplosion's immobilize / hideWheels (OG-294)
    'RetailVehicleDriverCallees': 'K20',       # Vehicle::initializeDriver (OG-272, world_host_gs3d.h)
    'RetailPlayerRespawnHost': 'K05',          # PlayerTest::Respawn 0x3049e5 callees (OG-275)
    'RetailGSMenusHost': 'K42',                # GSInGameMenu / GSCarRepairMenu / GSFade callees (OG-285b)
    'RetailApplicationWorldRows': 'K42',       # the GS* menu callees' world rows (OG-288)
    'RetailApplicationKeyHost': 'K42',         # Application::appKeyPressed / appKeyReleased callees (OG-479)
    'RetailGSBlockingTutorialHost': 'K38',     # GSBlockingTutorial callees (OG-351; the K38 / K42 tutorial owner)
    'RetailScriptManagerDrawHost': 'K29',      # ScriptManager::draw 0x33fe71 callees (OG-354)
    'RetailRaycastHost': 'K21',                # canSeeLevelObject / CastRay owners (retail_raycast.h; AI sight)
    'RetailPlayerAttackWorld': 'K05',          # PlayerTest attack / snipe / photo / acquireTarget, Vehicle::shoot (OG-276)
    'RetailPlayerAttackSelf': 'K05',           # the PlayerTest view those rows run over (OG-276)
    'RetailStageExplodeHost': 'K08',           # Vehicle::explode 0x3130a1 callees of a stage-owned Vehicle (OG-323)
    # CSceneManager registration / drawAll callees (OG-343, retail_scene_manager.h; the K02 boundary
    # owns the session's RetailSceneManager and the BulletTraceManager node beside RetailBulletTraceSceneNode)
    'RetailSceneRenderNode': 'K02', 'RetailSceneActiveCamera': 'K02', 'RetailSceneDrawAllHost': 'K02',
    'RetailCharacterVehicleTransition': 'K19', # Character vehicle transition callees (OG-350, retail_character_vehicle.h)
    # CCustomSceneManager::update 0x2d7179 callees (OG-358): the virtual timer and the root walk (K02 updateScene)
    'RetailSceneUpdateHost': 'K02',
    'RetailCharacterVehicleApproach': 'K35',   # Character::goToVehicle 0x2f2ed9 rows, bound over the Player (OG-362)
    # the scene manager root's non-actor children (OG-366, retail_actor_graph.h; RetailWorldSessionBoundary's RootChild)
    'RetailSceneRootChild': 'K02',
}


def cluster_of_header(header):
    stem = os.path.splitext(header)[0]
    for cid, c in CL.items():
        for f in c['resources']:
            f0 = f.split(' ')[0]
            if os.path.splitext(os.path.basename(f0))[0] == stem:
                return cid
    return None


def assign(x, iface):
    """(cluster, rule) for a host method."""
    i, o = x['interface'], owner(x)
    if i in OG184_HOSTS:
        if (i, x['method']) in PRODUCTION_LOAD and i == 'RetailPlayerObjectHost':
            return 'K04', 'og184'
        if i == 'RetailPlayerObjectHost' and x['method'] in ('realTime', 'createPhysicAttributes', 'targetWorld'):
            return 'K04', 'og184'
        if i not in CROSS_EXEMPT and o in CROSS:
            return CROSS[o], 'og184 owner class'
        if i == 'RetailPlayerObjectHost':
            return 'K05', 'og184'
        if i == 'RetailPlayerHost':
            return ('K06' if o in PLAYERHOST_VEHICLE else 'K07'), 'og184'
        if i == 'RetailVehicleHost':
            if phase(x) != 'frame' or o in VEH_SCENE:
                return 'K08', 'og184'
            if o in VEH_WORLD:
                return 'K10', 'og184'
            if x['method'] == 'createPhysicAttributes':
                return 'K45', 'og184'
            return 'K09', 'og184'
        if i == 'RetailControlHost':
            m = x['method']
            if o in CONTROL_FOOT or m.startswith('player') or m in ('setMovementKey', 'triggerClosestShop',
                                                                    'exitVehicleToSidewalk', 'rotatePlayer'):
                return 'K25', 'og184'
            if 'vehicle' in m.lower() or 'radio' in m.lower():
                return 'K26', 'og184'
            return 'K44', 'og184'
        if i == 'RetailScriptHost':
            for k, s in SCRIPT_SPLIT.items():
                if o in s:
                    return k, 'og184'
            return 'K33', 'og184'
        if i == 'RetailSideMissionHost':
            return ('K39' if o in SIDE_WORLD else 'K40'), 'og184'
        return IFACE_CLUSTER.get(i), 'og184'
    if i in IFACE_CLUSTER:
        return IFACE_CLUSTER[i], 'explicit'
    m = re.search(r'\bK(\d\d)\b', iface.get('doc', ''))
    if m and 'K' + m.group(1) in CL:
        return 'K' + m.group(1), 'doc comment'
    c = cluster_of_header(iface['file'])
    if c:
        return c, 'declaring header'
    return None, None


# =================================================================== records

def entry_functions(T, e, params):
    """The indexed bodies of one implementation entry: the overload with the declaration's argument count, else
    every overload of that class."""
    name, stem = e['method'], os.path.splitext(e['file'])[0]
    family = [f for f in T.by_cls_name.get((e['cls'], name), []) if os.path.splitext(f['file'])[0] == stem]
    at = [f for f in family if f['file'] == e['file'] and f['line'] == e['line']]
    if at:  # another class of that name in the file (two local `Host`s) is not this one
        n = len(at[0]['scope'])
        family = [f for f in family if f['scope'][-min(n, len(f['scope'])):] == at[0]['scope'][-min(n, len(f['scope'])):]]
    if len(family) > 1:
        fit = [f for f in family if arg_count(f['params']) == arg_count(params)]
        family = fit or family
    return family


def build(port, functions, queue_path, evidence=()):
    P = parse_port(port)
    T = P['throws'] = ThrowIndex(P)
    assign_paths(P)
    mark_unfilled_hooks(T)
    P['evidence_errors'] = apply_evidence(T, list(evidence))
    P['evidence'] = list(evidence)
    P['od_by'] = defaultdict(list)
    for o in P['outdefs']:
        P['od_by'][(o['cls'], o['method'])].append(o)
    clf = Classifier(noreturn_helpers(port))
    impl = resolve_impls(P, clf)
    addr2name, name2addr = load_functions(functions)
    cites = CitationIndex(port, P['ifaces'])
    ifaces = P['ifaces']
    WL = 'tests/retail_world_load.cpp'
    recs = []
    for k, v in sorted(ifaces.items(), key=lambda kv: (kv[1]['file'], kv[1]['line'])):
        ims = impl.get(k, {})
        hl = cites.code[v['file']]
        for m in v['methods']:
            text = (m['above'] + ' ' + m['comment']).strip()
            section = ''
            for i in range(m['line'] - 2, v['line'] - 1, -1):
                mm = re.match(r'//\s*-{2,}\s*(.*)', hl[i].strip())
                if mm:
                    section = mm.group(1).strip(' -')
                    break
            cal = callees(m['comment'], addr2name, name2addr)
            src = 'trailing'
            if not cal:
                cal = callees(m['above'], addr2name, name2addr)
                src = 'above'
            for c in cal:
                c['source'] = src
                c['port_citations'] = [cites.symbol_at(h) for h in cites.hits(c, m['method'])[:8]]
            entries = ims.get(m['method'], [])
            prod = []
            seen_at = set()
            for e in entries:
                if not e['prod'] or e['kind'] == 'declared' or (e['file'], e['line'], e['cls']) in seen_at:
                    continue
                seen_at.add((e['file'], e['line'], e['cls']))
                ent = dict(at=f"{e['file']}:{e['line']}", cls=e['cls'], kind=e['kind'], body=e['body'], via=None,
                           fns=entry_functions(T, dict(e, method=m['method']), m['params']))
                if not ent['fns']:
                    sys.exit(f"no indexed body for {ent['at']} {e['cls']}::{m['method']}")
                follow = e['kind'] == 'real' or (e['kind'] == 'throw' and not re.search(r'\bthrow\b', e['body'] or ''))
                if follow:
                    fw = follow_forward(P, clf, e)
                    if fw and fw[0] == 'iface':
                        ent['kind'], ent['via'], ent['via_iface'] = 'real', fw[1], fw[1][0]
                    elif fw:
                        ent['kind'], ent['via'], ent['body2'] = fw[0], fw[1], fw[2]
                prod.append(ent)
            tests = [e for e in entries if not e['prod']]
            recs.append(dict(
                interface=k, header=v['file'], line=m['line'], method=m['method'],
                signature=f"{m['ret']} {m['method']}({m['params']}){' const' if m['const'] else ''}",
                comment=text, section=section, callees=cal, production=prod,
                tests=[dict(at=f"{e['file']}:{e['line']}", cls=e['cls'], kind=e['kind']) for e in tests],
                world_load_rig=sorted({e['kind'] for e in tests if e['file'] == WL})))
    return P, recs


SEVERITY = ('gap', 'unported', 'undecided', 'deviation', 'unreachable', 'not-applicable', 'guard', 'noop')
# The reasons that keep a method `partial` or `strict`: an evidenced real gap, a throw whose text says that the
# behaviour is not ported (nobody has recorded whether play reaches it), a throw that no rule decides.
UNFINISHED = ('gap', 'unported', 'undecided')
CLASS_STATUS = {'deviation': 'deviation', 'unreachable': 'unreachable', 'not-applicable': 'unreachable',
                'guard': 'guarded', 'noop': 'documented-noop'}


_ZERO = re.compile(r'\breturn\s*(?:0(?:\.0*)?[uUlLfF]*|false|nullptr|NULL|(?:std\s*::\s*)?nullopt|"\s*"|\{\s*\}'
                       r'|[\w:]+(?:<[^;(){}]*>)?\s*\{\s*\})\s*;')


def answers_nothing(T, f):
    """The body without its throws, and with `return;` where it answers zero, false or nothing."""
    s = re.sub('(?:' + T.site_re.pattern + ')[^;]*;', ' ; ', f['s'])
    return _ZERO.sub('return;', s)


def silent_names(P):
    """The predicate of `does_nothing` over the production functions: every body of that name, macros included, is empty."""
    if 'silent' not in P:
        by_name = defaultdict(list)
        for f in P['functions']:
            by_name[f['name']].append(f)
        known = {}

        def silent(name):
            if name not in known:
                known[name] = False  # a recursion
                macro = P['macro_texts'].get(name)
                known[name] = (all(does_nothing(x, silent) for x in macro) if macro else name in by_name
                               and all(not f['noreturn'] and does_nothing(f['s'], silent) for f in by_name[name]))
            return known[name]
        P['silent'] = silent
    return P['silent']


def body_verdict(P, port, f, path, impl_functions):
    """What one production body does on one path, its forward chain included."""
    T = P['throws']
    chain, via, lost = T.chain(f, path, impl_functions)
    sites, marks, always = [], [], False
    for g in chain:
        if T.forward(g) is None and (path_mark(g, path) or {}).get('mark') not in ('unreachable', 'not-applicable',
                                                                                         'forwards'):
            s = T.unresolved_site(g, path)
            if s:
                sites.append(dict(s, file=g['file'], fn=g))
        m = path_mark(g, path)
        if m and m['mark'] == 'forwards':  # the target speaks for itself; the body's own throws were read as checks
            m = dict(m, mark='guard') if g['sites'] else None
        if m:
            marks.append(m)
        if m:  # the mark settles every throw of this body
            always = always or (m['mark'] == 'gap' and any(s['control'] == 'always' for s in g['sites']))
            continue
        sites += T.called_gaps(g, path)
        for s in g['sites']:
            sites.append(dict(s, file=g['file'], fn=g))
            always = always or s['control'] == 'always'
    classes = {m['mark'] for m in marks} | {s['cls'] for s in sites}
    cls = next((c for c in SEVERITY if c in classes), None)
    P.setdefault('host_bodies', set()).update(id(g) for g in chain)
    P.setdefault('path_bodies', {p: set() for p in PATHS})[path].update(id(g) for g in chain)
    last = chain[-1]
    inner = last['code'].strip()[1:-1].strip()
    # OG-765: whatever it is that a body holds, one without an effect does nothing. So does one that only checks, and one
    # that only answers zero, false or nothing: an evidence row says why that is all.
    empty = (cls is None or (cls == 'guard' and not marks and not via)) and (
        inner == '' or bool(VOID_ONLY.match(inner)) or does_nothing(answers_nothing(T, last), silent_names(P)))
    # the comment is read from the raw file: `code` has none
    doc = empty and documented(port, f"{last['file']}:{last['line']}", raw_body(P, port, last))
    if doc and GAP_TEXT.search(doc):  # a comment that admits the gap is no reason to do nothing
        cls = 'unported'
        sites.append(dict(line=last['line'], text=doc.strip(), cls=cls, control='comment', condition='', helper=None, pos=0,
                          end=0, rule='empty body whose comment says not ported', file=last['file'], fn=last))
    # OG-765: a comment alone does not settle an empty body, `/* */` least of all: a `noop` evidence row does, with the
    # reason and the ticket, and then `cls` is `noop` and `empty` is not set.
    return dict(fn=f, cls=cls, always=always, sites=sites, marks=marks, via=via, lost=lost, empty=empty)


def raw_body(P, port, f, cache={}):
    key = os.path.join(port, f['file'])
    if key not in cache:
        cache[key] = open(key, encoding='utf-8', errors='replace').read().split('\n')
    n = f['code'].count('\n')
    return '\n'.join(cache[key][f['open_line'] - 1:f['open_line'] + n])


def path_status(verdicts):
    """(status, reason) of the bodies of one path. The worst body decides; a body that no production code runs
    counts only when the path has no other."""
    verdicts = [v for v in verdicts if v['cls'] not in ('unreachable', 'not-applicable')] or verdicts
    classes = {v['cls'] for v in verdicts}
    worst = next((c for c in SEVERITY if c in classes), None)
    if worst in UNFINISHED:
        bad = [v for v in verdicts if v['cls'] in UNFINISHED]
        strict = len(bad) == len(verdicts) and all(v['always'] for v in verdicts)
        return ('strict' if strict else 'partial'), worst
    if any(v['empty'] for v in verdicts):  # another body that works does not hide it
        return 'noop', None
    if worst:
        return CLASS_STATUS[worst], worst
    return 'routed', None


def is_fallback(e):
    return (_file(e), e['cls']) in FALLBACK


def statuses_of(P, port, x, role, impl_functions):
    """{path: dict(status, reason, detail, bodies)}. A path without a body is `none` for a seam, `unbound` for a
    host method."""
    out = OrderedDict()
    for path in PATHS:
        verdicts = []
        for e in x['production']:
            if not is_fallback(e):
                verdicts += [body_verdict(P, port, f, path, impl_functions) for f in e['fns'] if path in f['paths']]
        if verdicts:
            st, reason = path_status(verdicts)
            detail = None
        elif role != 'host':
            st, reason, detail = 'none', None, 'no body on this path'
        else:
            city = sorted({e['cls'] + ' ' + e['at'] for e in x['production'] if not is_fallback(e)})
            st, reason = 'unbound', None
            detail = ('only code that the program does not run implements it (' + ', '.join(city) + ')' if city else
                      'only a fallback adapter' if x['production'] else 'no production override')
        out[path] = dict(status=st, reason=reason, detail=detail, verdicts=verdicts)
    return out


COMBINE = ('unbound', 'noop', 'deviation', 'unreachable', 'guarded', 'documented-noop', 'routed', 'none')


def combined(paths):
    """(status, reason) of a method over its paths: the worst one. `strict` only when no path has a body that
    does the work."""
    ps = [p for p in paths.values() if p['status'] != 'none']
    for reason in UNFINISHED:
        if any(p['reason'] == reason for p in ps):
            return ('strict' if all(p['status'] in ('strict', 'unbound') for p in ps) else 'partial'), reason
    st = next(s for s in COMBINE if s in [p['status'] for p in ps] or s == 'none')
    return st, next((p['reason'] for p in ps if p['status'] == st), None)


def all_addresses(text):
    out = []
    for m in HEX_RE.finditer(text or ''):
        a = int(m.group(1), 16)
        if TEXT_LO <= a < TEXT_HI and '0x%x' % a not in out:
            out.append('0x%x' % a)
    return out


def first_stop(x, paths):
    """(address, message, where, all addresses) of the first throw of the worst class (UNFINISHED order)."""
    for reason in UNFINISHED:
        for p in paths.values():
            for v in p['verdicts']:
                hits = [(s['fn'], s['line'], s['text']) for s in v['sites'] if s['cls'] == reason]
                for m in v['marks']:
                    if m['mark'] == reason:
                        hits.append((v['fn'], v['fn']['line'], m['reason']))
                for f, line, text in hits:
                    addrs = all_addresses(text) + [a for a in all_addresses(f['code']) if a not in all_addresses(text)]
                    at = f"{f['file']}:{line}"
                    if addrs:
                        return addrs[0], text[:200], at, addrs
                    for c in x['callees']:
                        if c.get('addr'):
                            return c['addr'], text[:200], at + ' (address from the declaration comment)', [c['addr']]
                    return None, text[:200], at, []
    return None, None, None, []


# =================================================================== session reach

def session_reach(P, port, host_ifaces):
    files = ['world_session.h', 'world_session.cpp']
    seen = set()
    while files:
        f = files.pop()
        if f in seen or not os.path.exists(os.path.join(port, f)):
            continue
        seen.add(f)
        for inc in P['includes'].get(f, []):
            if inc.startswith('world_host_') and inc.endswith('.h'):
                files.append(inc)
    names = set()
    for f in seen:
        names |= set(re.findall(r'\b(\w+)\b', P['texts'][f]))
    reach = {i for i in host_ifaces if i in names}
    stack = list(reach)
    while stack:
        i = stack.pop()
        for b in P['ifaces'][i]['bases']:
            if b in P['ifaces'] and b not in reach:
                reach.add(b)
                stack.append(b)
    return sorted(seen), reach


BIND_TARGET = r'(?<![\w.>])(?:this->)?{}\s*(?:=(?!=)\s*(?!nullptr\s*;|\{{\s*\}}|std::nullopt|NULL)|' \
              r'\.\s*(?:reset\s*\(\s*[^)\s]|emplace\s*\())'


def unbound_owners(T):
    """[(Class::member, [setters], [places that test it])]: members that a throw of the session path tests for absence,
    that only methods of the class other than its constructor set, and whose setters no session code calls.
    A library constructor that calls a setter counts when session code constructs that class."""
    callers = defaultdict(list)
    for f in T.fns:
        for m in re.finditer(r'(\w+)\s*(?:<([\w:]+)>\s*)?\(', f['s']):
            for w in {m.group(1), (m.group(2) or '').split('::')[-1]} - {''}:
                callers[w].append((f, m.start()))

    def runs(k):
        if 'session' not in k['paths']:
            return False
        return k['name'] != k['cls'] or k['file'].startswith(SESSION_FILES) \
            or any('session' in q['paths'] for q, _ in callers[k['cls']] if q is not k)

    found = OrderedDict()
    for f in T.fns:
        if not f['cls'] or 'session' not in f['paths']:
            continue
        for s in f['sites']:
            for part in re.split(r'\|\||&&', s['condition']) if s['control'] == 'if' else ():
                m = re.fullmatch(r'\s*(?:!\s*(\w+)|(\w+)\s*==\s*nullptr)\s*', part)
                if not m:
                    continue
                member = m.group(1) or m.group(2)
                key = (f['cls'], member)
                if key not in found:
                    pat = re.compile(BIND_TARGET.format(member))
                    set_by = [g for g in T.fns if g['cls'] == f['cls'] and member in g['s'] and pat.search(g['s'])]
                    dead = set_by and not any(g['name'] == g['cls'] or g is f for g in set_by) and not any(
                        k is not g and runs(k) for g in set_by for k, _ in callers[g['name']])
                    found[key] = (sorted({g['name'] for g in set_by}), []) if dead else None
                if found[key]:
                    found[key][1].append(f"{f['file']}:{s['line']}")
    return [(c + '::' + m, v[0], v[1]) for (c, m), v in found.items() if v]


def session_overrides(P):
    """OG-760: (class, method) -> True when every class of the session path that derives from `class` overrides
    `method`, itself or through a base below `class`. An abstract interface between them does not count; a class that
    nothing derives from has no answer."""
    def on_session(rel):
        return not rel.startswith('tests/') and not rel.startswith(CITY_FILES)
    derived, bases = defaultdict(set), defaultdict(set)
    for i in P['impls']:
        if on_session(i['file']) and (i['file'], i['cls']) not in CITY_ONLY and (i['file'], i['cls']) not in FALLBACK:
            for b in i['bases']:
                derived[b].add(i['cls'])
                bases[i['cls']].add(b)
    own = defaultdict(set)
    for i in P['impls']:
        if not i['file'].startswith('tests/'):
            own[i['cls']] |= set(i['methods'])

    def answer(cls, method):
        found, work, seen = False, sorted(derived[cls]), set()
        while work:
            c = work.pop()
            if c in seen or method in own[c]:
                found = found or method in own[c]
                continue
            seen.add(c)
            if c not in P['ifaces'] or not derived[c]:
                return False
            work += sorted(derived[c])
        return found
    return answer


def session_throws(P):
    """OG-760: [(function, site, class)] of the throws on the session path that no host method runs through. Settled:
      marked      an evidence row for the function
      helper      the body of a throwing helper; each of its calls is classified where it stands
      overridden  a virtual function that only throws, and every session class overrides it
      reviewed    the file's row for the rest of its throws (REST), whose hash holds
    Anything else keeps its class: `guard` by a rule, `gap`, `unported` or `undecided`, and the last three are open.
    A stale REST row is an evidence error."""
    T = P['throws']
    helpers = {id(f) for fs in T.helpers.values() for f in fs} & T.called_helpers
    overridden = session_overrides(P)
    inside = P.get('path_bodies', {}).get('session', set())
    out, rest = [], defaultdict(list)
    for f in T.fns:
        if 'session' not in f['paths'] or id(f) in inside:
            continue
        mark = path_mark(f, 'session')
        if mark and mark['mark'] == 'gap':
            out.append((f, dict(line=f['line'], text=mark['reason'], control='-', condition=''), 'gap'))
        for s in f['sites']:
            cls = s['cls']
            if mark:
                cls = 'marked'
            elif cls in UNFINISHED:
                if id(f) in helpers:
                    cls = 'helper'
                elif s['control'] == 'always' and f['cls'] and overridden(f['cls'], f['name']):
                    cls = 'overridden'
                elif cls == 'undecided':
                    rest[f['file']].append((f, s))
            out.append((f, s, cls))
    settled = set()
    for file in sorted(set(rest) | set(T.rest)):
        r, now = T.rest.get(file), rest_hash(rest[file]) if rest.get(file) else None
        if r is None:
            continue
        if now != r['hash']:
            P['evidence_errors'].append(
                f"evidence row {r['row']}: the undecided throws of {file} outside host methods changed (recorded {r['hash']}, "
                + (f"now {now}, {len(rest[file])} throws); read the new or changed ones, then write the new hash" if now else
                   'now none); delete the row'))
        else:
            settled |= {id(s) for _, s in rest[file]}
    return [(f, s, 'reviewed' if id(s) in settled else cls) for f, s, cls in out]


def split_top_level(s, sep):
    """The parts of `s` between the separators that stand in no bracket."""
    parts, depth, begin = [], 0, 0
    for i, c in enumerate(s):
        depth += (c in '([{') - (c in ')]}')
        if c == sep and depth == 0:
            parts.append(s[begin:i])
            begin = i + 1
    return [p for p in parts + [s[begin:]] if p.strip()]


def owner_structs(P):
    """{struct: [(member, whether it is a std::function without an initializer)]} of the plain structs of the headers,
    in the order that an aggregate initializer fills."""
    out = {}
    for rel, s in P['texts'].items():
        if rel.startswith('tests/') or not rel.endswith('.h'):
            continue
        for m in re.finditer(r'\bstruct\s+(\w+)\s*\{', s):
            members = []
            for part in split_top_level(s[m.end():match_brace(s, m.end() - 1)], ';'):
                declaration, _, value = part.strip().partition('=')
                hook = re.match(r'(?:mutable\s+)?std::function\s*<', declaration)
                name = re.search(r'(\w+)\s*(?:\{\s*\})?\s*$', declaration)
                if not name or re.match(r'(?:using|static|struct|enum|friend)\b', declaration):
                    continue  # a method ends with `)`, `const` or its body, which is no member
                if declaration.rstrip().endswith(('const', 'noexcept')):
                    continue
                members.append((name.group(1), bool(hook) and not value.strip()))
            if any(h for _, h in members):
                out[m.group(1)] = members
    return out


# A value that leaves a std::function empty.
EMPTY_HOOK = re.compile(r'\s*(?:nullptr|(?:std::function\s*<.*>\s*)?(?:\{\s*\}|\(\s*\)))\s*', re.S)


def filled_members(values, members):
    """The names of `members` that the initializer `values` (its top-level parts) gives a value other than an empty one."""
    out = set()
    for n, value in enumerate(values):
        designated = re.match(r'\s*\.(\w+)\s*(?==|\{)(?:=(?!=))?', value)
        name = designated.group(1) if designated else members[n][0] if n < len(members) else None
        if name and not EMPTY_HOOK.fullmatch(value[designated.end():] if designated else value):
            out.add(name)
    return out


def unfilled_hooks(T):
    """[(Struct::member, [places that construct the struct], [the sites that test it])]: std::function members of an
    owner struct that a throw of the session path tests for absence, although every place of the session code that
    constructs the struct (`Struct{...}`, `Struct name{...}`, `Struct name;`) leaves that member out or empty and no such
    code assigns it another value. A struct that no code constructs is not listed: nothing runs its tests. An assignment
    to a member of the same name in another struct hides a missing one."""
    P = T.P
    code = {rel: s for rel, s in P['texts'].items() if not rel.startswith(('tests/', 'city_'))}
    found = []
    for struct, members in owner_structs(P).items():
        made = []
        for rel, s in code.items():
            if struct in s:
                made += [(f"{rel}:{s.count(chr(10), 0, m.start()) + 1}",
                          split_top_level(s[m.end():match_brace(s, m.end() - 1)], ','))
                         for m in re.finditer(r'(?<!struct )\b' + struct + r'\s*(?:\w+\s*)?\{', s)]
                if not rel.endswith('.h'):  # in a header it is a member, which another place fills
                    made += [(f"{rel}:{s.count(chr(10), 0, m.start()) + 1}", [])
                             for m in re.finditer(r'(?<!struct )\b' + struct + r'\s+\w+\s*;', s)]
        filled = set().union(*(filled_members(values, members) for _, values in made)) if made else set()
        for member, hook in members:
            if not hook or not made or member in filled:
                continue
            if any(not EMPTY_HOOK.fullmatch(m.group(1)) for s in code.values()
                   for m in re.finditer(r'[\w\])]\s*(?:\.|->)\s*' + member + r'\s*=(?!=)([^;]*)', s)):
                continue
            absent = re.compile(r'(?:!\s*(?:\w+\s*(?:\.|->)\s*)+' + member + r'|(?:\w+\s*(?:\.|->)\s*)+' + member
                                + r'\s*==\s*nullptr)\s*')
            family = {rel for rel, s in code.items() if struct in s}
            family |= {os.path.splitext(rel)[0] + '.cpp' for rel in family}
            tests = [(f, t) for f in T.fns if f['file'] in family and 'session' in f['paths'] for t in f['sites']
                     if t['control'] == 'if' and any(absent.fullmatch(part) for part in split_top(t['condition'], '||'))]
            if tests:
                found.append((struct + '::' + member, [at for at, _ in made], tests))
    return found


def mark_unfilled_hooks(T):
    """The test of a hook that nothing fills is no guard: the call always stops there."""
    for name, _, tests in unfilled_hooks(T):
        for _, t in tests:
            t['cls'], t['rule'] = 'unported', f'the hook `{name}` is filled by no session code'


# =================================================================== WORK_QUEUE owners

TERMINAL = {'MERGED', 'DONE', 'VERIFIED'}


def queue_index(path):
    if not path or not os.path.exists(path):
        return []
    q = json.load(open(path, encoding='utf-8'))
    out = []
    for t in q.get('tasks', []):
        text = json.dumps({k: t.get(k) for k in ('description', 'scope', 'symbols', 'resources')})
        addrs = {int(m.group(1), 16) & ~1 for m in HEX_RE.finditer(text)}
        out.append(dict(id=t['id'], status=t.get('status'), text=text, addrs=addrs,
                        resources=' '.join(t.get('resources') or [])))
    return out


def owners_for(Q, rec, cluster_task):
    live = [t for t in Q if t['status'] not in TERMINAL]
    hit, used = [], []
    for a in rec.get('strict_addresses') or []:
        ai = int(a, 16) & ~1
        h = [t['id'] for t in live if ai in t['addrs'] and t['id'] not in hit]
        if h:
            hit += h
            used.append(a)
    if hit:
        return hit, 'address ' + ', '.join(used)
    for what, name in (('method', rec['interface'] + '::' + rec['method']), ('interface', rec['interface'])):
        pat = re.compile(r'\b' + re.escape(name) + r'\b')
        hit = [t for t in live if pat.search(t['text'])]
        if hit:
            return [t['id'] for t in hit], what
    f = (rec.get('strict_at') or '').split(':')[0]
    if f:
        stem = re.compile(r'\b' + re.escape(os.path.splitext(f)[0]) + r'\b')
        hit = [t for t in live if stem.search(t['resources'])]
        if 0 < len(hit) <= 2:  # a shared file (world_session.cpp) names no single owner
            return [t['id'] for t in hit], 'file'
    ct = cluster_task.get(rec['cluster'])
    if ct:
        return [ct['id']], 'cluster task (' + ct['status'] + ')'
    return [], None


# =================================================================== assemble

def callee_status(x):
    if not x['callees']:
        return 'unknown'
    return 'cited' if any(c['port_citations'] for c in x['callees']) else 'uncited'


APP_DUP = {
    'RetailCameraHost': 'city_view.cpp CityCameraHost (approximate playback)',
    'RetailVisibilityHost': 'world_static_batches.cpp CityVisibilityHost',
    'RetailScriptHost': 'retail_mission.cpp RetailMissionScriptHost -> RetailMissionHooks / RetailTravelHooks std::functions (only tests bind them)',
    'RetailWorldLoadHost': 'world_static_batches.cpp CityStaticBatches / CityAssets district scenes (steps 3/4), city_view CitySpawnScheduler (step 5), city_view b2World (step 6)',
}
FRONTEND = {'RetailMenuHost', 'RetailMenuMapHost', 'RetailRenderFXHost', 'RetailFxEventListener'}
STATUSES = ['routed', 'guarded', 'documented-noop', 'deviation', 'unreachable', 'partial', 'strict', 'noop', 'unbound']
OPEN = ('partial', 'strict', 'noop', 'unbound')
# OG-760: `partial` stays in the gate, and a seam's method too: its session bodies are read like a host method's. The
# session does not need a body for a seam method (`none`), so `unbound` and `adapter` are the host methods' alone.
GATE = ('partial', 'strict', 'noop', 'unbound', 'adapter')
SEAM_GATE = ('partial', 'strict', 'noop')


def path_record(p):
    rec = OrderedDict(status=p['status'], reason=p['reason'])
    rec['bodies'] = [OrderedDict(
        at=f"{v['fn']['file']}:{v['fn']['line']}", body=v['fn']['qual'], result=v['cls'] or ('empty' if v['empty'] else 'complete'),
        **({'forwards_to': v['via']} if v['via'] else {}), **({'forward_unresolved': True} if v['lost'] else {}),
        **({'evidence': [OrderedDict(mark=m['mark'], body=m['function'], evidence=m['evidence'], reason=m['reason'])
                         for m in v['marks']]} if v['marks'] else {}),
        **({'guards': n} if (n := sum(s['cls'] == 'guard' for s in v['sites'])) else {}),
        **({'throws': [OrderedDict(at=f"{s['file']}:{s['line']}", cls=s['cls'], rule=s['rule'], text=s['text'][:160])
                       for s in v['sites'] if s['cls'] != 'guard']} if v['cls'] in UNFINISHED else {}))
        for v in p['verdicts']]
    return rec


def assemble(P, recs, port, queue_path):
    roles = role_of(recs)
    bodies = defaultdict(list)
    for x in recs:
        for e in x['production']:
            if is_fallback(e):  # no path binds it, so no forward reaches it either
                continue
            bodies[(x['interface'], x['method'])] += [f for f in e['fns'] if f not in bodies[(x['interface'], x['method'])]]

    def impl_functions(iface, method):
        return bodies.get((iface, method), [])
    Q = queue_index(queue_path)
    cluster_task = {}
    for t in Q:
        m = re.search(r'"Host cluster (K\d\d)\b', t['text'])
        if m:
            cluster_task[m.group(1)] = t
    out = []
    for x in recs:
        b = backing(x)
        ph = phase(x)
        role = roles[x['interface']]
        paths = statuses_of(P, port, x, role, impl_functions)
        st, reason = combined(paths)
        detail = '; '.join(p['detail'] for p in paths.values() if p['detail'] and p['status'] != 'none') or None
        tests = defaultdict(set)
        for t in x['tests']:
            tests[t['kind']].add(t['at'].split(':')[0] + ':' + t['cls'])
        cid, rule = assign(x, P['ifaces'][x['interface']]) if role == 'host' else (None, None)
        rec = OrderedDict(
            id=f"{x['interface']}::{x['method']}@{x['line']}",
            interface=x['interface'], method=x['method'], header=f"{x['header']}:{x['line']}",
            signature=x['signature'], role=role, open=(role == 'host' and st in OPEN), backing=b,
            status=st, reason=reason, status_detail=detail,
            paths=OrderedDict((k, path_record(p)) for k, p in paths.items()), phase=ph,
            reached_by_retail_load_rig=x['world_load_rig'], load_evidence=load_evidence(x),
            original_callees=[OrderedDict(name=c.get('name'), address=c.get('addr'), symbol=c.get('symbol'),
                                          verified_in_functions_tsv=c.get('verified'),
                                          candidates=c.get('candidates'), source=c.get('source'),
                                          native_citations=c['port_citations']) for c in x['callees']],
            callee_comment=x['comment'][:400], owner_class=owner(x), native_owner=NATIVE_OWNER.get(owner(x)),
            callee_native_status=callee_status(x),
            production_implementations=[OrderedDict(at=e['at'], cls=e['cls'], kind=e['kind'],
                                                    **({'forwards_to': e['via']} if e.get('via') else {}))
                                        for e in x['production']],
            test_implementations={k: sorted(v) for k, v in sorted(tests.items())},
            cluster=cid, cluster_rule=rule,
        )
        if st in ('strict', 'partial'):
            a, msg, at, addrs = first_stop(x, paths)
            rec['strict_address'] = a
            rec['strict_addresses'] = addrs
            rec['strict_message'] = msg
            rec['strict_at'] = at
        if st in ('routed', 'guarded'):
            rec['routed_to'] = sorted({v['fn']['cls'] + (' -> ' + ', '.join(v['via']) if v['via'] else '')
                                       for v in (paths['session']['verdicts'])})
        rec['consolidation_target'] = APP_DUP.get(x['interface'])
        out.append(rec)

    key = {(r['interface'], r['method']): r for r in out}
    # An unbound host method whose cluster already has a part class defining the same method (the
    # facade that would forward to it is missing): name the part.
    cfiles = {cid: {os.path.basename(f.split(' ')[0]) for f in c['resources']} for cid, c in CL.items()}
    for r in out:
        if r['role'] != 'host' or r['status'] != 'unbound' or not r['cluster']:
            continue
        fam = set()
        for f in cfiles[r['cluster']]:
            stem = os.path.splitext(f)[0]
            fam |= {stem + '.h', stem + '.cpp'}
        impl = {e['cls'] for e in r['production_implementations']}
        parts = sorted({cn + '::' + r['method'] for cn, recs_ in P['classdefs'].items()
                        if cn not in P['ifaces'] and cn not in impl
                        for rc in recs_ if rc['file'] in fam and r['method'] in rc['methods']}
                       | {o['cls'] + '::' + r['method'] for o in P['outdefs'] if o['method'] == r['method']
                          and o['file'] in fam and o['cls'] not in P['ifaces'] and o['cls'] not in impl})
        if parts:
            r['part_candidates'] = parts

    host_ifaces = {r['interface'] for r in out if r['role'] == 'host'}
    reach_files, reach = session_reach(P, port, host_ifaces)
    for r in out:
        r['session_reachable'] = r['interface'] in reach
        status = r['paths']['session']['status']
        if r['role'] != 'host' and status in SEAM_GATE:
            r['gate_owner_tasks'], r['gate_owner_rule'] = [], None
        elif r['role'] == 'host' and r['session_reachable'] and status in GATE:
            ids, why = owners_for(Q, r, cluster_task)
            r['gate_owner_tasks'] = ids
            r['gate_owner_rule'] = why

    # OG-656: the throws of production functions that no host method runs through.
    T = P['throws']
    outside, sites, by_file = [], Counter(), defaultdict(Counter)
    for f in T.fns:
        if not f['paths']:
            continue
        inside = id(f) in P['host_bodies']
        marks = {m['mark']: m for m in f['mark'].values()}
        settled = '/'.join(sorted(k for k in marks if k != 'gap'))
        if 'gap' in marks and not inside:
            outside.append(OrderedDict(at=f"{f['file']}:{f['line']}", function=f['qual'], cls='gap', control='-',
                                       paths=[p for p in PATHS if p in f['mark']], text=marks['gap']['reason'][:200]))
        for s in f['sites']:
            cls = settled or s['cls']
            sites[('host bodies: ' if inside else 'elsewhere: ') + cls] += 1
            if inside:
                continue
            by_file[f['file']][cls] += 1
            if cls == 'unported' and 'gap' not in marks:
                outside.append(OrderedDict(at=f"{f['file']}:{s['line']}", function=f['qual'], paths=list(f['paths']),
                                           cls=cls, control=s['control'], text=s['text'][:200]))
    # OG-760: the session's, each settled or open.
    session = session_throws(P)
    session_open = [OrderedDict(at=f"{f['file']}:{s['line']}", function=f['qual'], cls=cls, control=s['control'],
                                text=s['text'][:200]) for f, s, cls in session if cls in UNFINISHED]

    clusters = []
    for cid, c in CL.items():
        ms = [r for r in out if r['cluster'] == cid]
        opn = [r for r in ms if r['open']]
        ct = cluster_task.get(cid)
        clusters.append(OrderedDict(
            id=cid, title=c['title'], resources=c['resources'], dependencies=c['dependencies'], note=c['note'],
            progress=c['progress'], queue_task=(ct['id'] + ' ' + ct['status']) if ct else None,
            size=len(ms), open_methods=len(opn), methods=[r['id'] for r in ms],
            by_status=OrderedDict((s, sum(1 for r in ms if r['status'] == s)) for s in STATUSES),
            load_methods=sum(1 for r in opn if r['phase'] == 'load'),
            teardown_methods=sum(1 for r in opn if r['phase'] == 'teardown'),
            interfaces=dict(Counter(r['interface'] for r in ms).most_common()),
            owner_classes=dict(Counter(r['owner_class'] for r in opn).most_common()),
            callee_uncited=sum(1 for r in opn if r['callee_native_status'] == 'uncited'),
            gate_methods=sum(1 for r in ms if 'gate_owner_tasks' in r)))

    host = [r for r in out if r['role'] == 'host']
    opn = [r for r in host if r['open']]
    gate = [r for r in out if 'gate_owner_tasks' in r]
    totals = OrderedDict(
        interfaces=len({r['interface'] for r in out}),
        pure_virtual_methods=len(out),
        seam_interfaces=sorted({r['interface'] for r in out if r['role'] == 'seam'}),
        seam_methods=sum(1 for r in out if r['role'] == 'seam'),
        seam_non_native_methods=sum(1 for r in out if r['role'] == 'seam' and r['backing'] != 'native'),
        host_interfaces=len({r['interface'] for r in host}),
        host_interfaces_og184_baseline=len({r['interface'] for r in host if r['interface'] in OG184_HOSTS}),
        host_interfaces_added=sorted({r['interface'] for r in host if r['interface'] not in OG184_HOSTS}),
        host_methods=len(host),
        host_methods_native=sum(1 for r in host if r['backing'] == 'native'),
        host_by_status=OrderedDict((s, sum(1 for r in host if r['status'] == s)) for s in STATUSES),
        host_by_path=OrderedDict((p, OrderedDict((k, n) for k, n in (
            (k, sum(1 for r in host if path_key(r['paths'][p]) == k)) for k in PATH_KEYS) if n)) for p in PATHS),
        host_open_by_reason=OrderedDict((k, sum(1 for r in host if r['reason'] == k)) for k in UNFINISHED),
        throw_sites=OrderedDict(sorted(sites.items())),
        evidence_marks=OrderedDict((k, sum(1 for r in P['evidence'] if r['mark'] == k)) for k in MARKS),
        unresolved_forwards=sum(1 for r in host if any(b.get('forward_unresolved') for p in r['paths'].values()
                                                       for b in p['bodies'])),
        all_by_status=OrderedDict((s, sum(1 for r in out if r['status'] == s)) for s in STATUSES),
        open_host_methods=len(opn),
        open_by_backing=dict(Counter(r['backing'] for r in opn).most_common()),
        open_by_phase=dict(Counter(r['phase'] for r in opn).most_common()),
        open_world_methods=sum(1 for r in opn if r['interface'] not in FRONTEND),
        open_frontend_methods=sum(1 for r in opn if r['interface'] in FRONTEND),
        callee_status_open=dict(Counter(r['callee_native_status'] for r in opn).most_common()),
        cluster_rule_counts=dict(Counter(r['cluster_rule'] for r in host).most_common()),
        clusters=len(CL),
        session_reach_files=reach_files,
        session_reachable_host_interfaces=sorted({r['interface'] for r in host if r['session_reachable']}),
        session_reachable_host_methods=sum(1 for r in host if r['session_reachable']),
        gate_methods=len(gate),
        gate_seam_methods=sum(1 for r in gate if r['role'] != 'host'),
        gate_throws=len(session_open),
        session_throws=OrderedDict(sorted(Counter(cls for _, _, cls in session).items())),
        session_unbound_owners=[OrderedDict(member=m, setters=w, tested_at=at) for m, w, at in unbound_owners(P['throws'])],
        session_unfilled_hooks=[OrderedDict(member=m, constructed_at=made,
                                            tested_at=[f"{f['file']}:{t['line']}" for f, t in tests])
                                for m, made, tests in unfilled_hooks(P['throws'])],
        gate_by_status=OrderedDict((s, sum(1 for r in gate if r['paths']['session']['status'] == s)) for s in GATE),
        gate_by_cluster=dict(sorted(Counter(r['cluster'] or 'seam' for r in gate).items())),
        gate_without_owner_task=sum(1 for r in gate if r['role'] == 'host' and not r['gate_owner_tasks']),
    )
    return OrderedDict(generated_from='port/tools/host_inventory.py (OG-287; successor of the OG-184 scripts)',
                       totals=totals, methods=out, clusters=clusters, throws_outside_host_methods=outside,
                       session_throws_open=session_open,
                       throws_outside_by_file=OrderedDict(
                           (f, OrderedDict(sorted(c.items()))) for f, c in sorted(by_file.items())),
                       evidence=[OrderedDict((k, r[k]) for k in EVIDENCE_COLUMNS) for r in P['evidence']])


def path_key(p):
    return p['status'] + (f" ({p['reason']})" if p['reason'] in UNFINISHED else '')


PATH_KEYS = [s + r for s in ('routed', 'guarded', 'documented-noop', 'deviation', 'unreachable', 'partial', 'strict',
                             'noop', 'unbound', 'none')
             for r in ([f' ({u})' for u in UNFINISHED] if s in ('partial', 'strict') else [''])]


def verify_throws(P):
    """Every `throw` of the production sources lies in one indexed function, so none escapes the analysis."""
    for file, s in P['texts'].items():
        if file.startswith('tests/'):
            continue
        spans = sorted((f['open'], f['close']) for f in P['functions'] if f['file'] == file)
        for m in re.finditer(r'\bthrow\b', s):
            i = bisect.bisect_right(spans, (m.start(), len(s)))
            assert any(a < m.start() < b for a, b in spans[:i]), \
                f'{file}: a throw outside every indexed function, line {s.count(chr(10), 0, m.start()) + 1}'


def verify(d):
    ms, cs, t = d['methods'], d['clusters'], d['totals']
    ids = [m['id'] for m in ms]
    assert len(ids) == len(set(ids)) == t['pure_virtual_methods'], 'unique method ids'
    host = [m for m in ms if m['role'] == 'host']
    un = [m['id'] for m in host if not m['cluster']]
    assert not un, 'unassigned host methods: ' + ', '.join(un[:10])
    inc = Counter(i for c in cs for i in c['methods'])
    assert set(inc) == {m['id'] for m in host} and max(inc.values()) == 1, 'each host method in exactly one cluster'
    assert sum(c['size'] for c in cs) == len(host)
    assert all(m['cluster'] is None for m in ms if m['role'] != 'host')
    assert sum(t['host_by_status'].values()) == len(host)
    assert all(m['status'] in STATUSES for m in ms), 'every status is listed in STATUSES'
    for p in PATHS:
        assert sum(t['host_by_path'][p].values()) == len(host), 'every host method has a status on each path'
    assert all((m['reason'] in UNFINISHED) == (m['status'] in ('partial', 'strict')) for m in ms), 'reason of open rows'
    pos = {c: n for n, c in enumerate(c for _, cl_ in ORDER for c in cl_)}
    assert sorted(pos) == sorted(c['id'] for c in cs), 'ORDER lists every cluster once'
    for c in cs:
        for dep in c['dependencies']:
            assert pos[dep] < pos[c['id']], (c['id'], dep)


# =================================================================== markdown

def esc(s):
    return (s or '').replace('|', '\\|').replace('\n', ' ')


def callee_txt(r):
    parts = []
    for c in r['original_callees'][:2]:
        nm = c['name'] or '?'
        parts.append(f"`{nm}` {c['address'] or ''}".strip())
    if not parts:
        return esc(r['callee_comment'][:60]) or '(no comment)'
    return '; '.join(parts)


def where_txt(r):
    s = r['status']
    if s in ('routed', 'guarded'):
        return esc(', '.join(r.get('routed_to') or [])) or '-'
    if s in ('strict', 'partial'):
        a = r.get('strict_address') or 'no address'
        at = (r.get('strict_at') or '').split(' ')[0]
        return esc(f"{r['reason']}: {a} at {at}")
    if s in ('deviation', 'unreachable'):
        return esc('; '.join(OrderedDict.fromkeys(e['evidence'] for p in r['paths'].values() for b in p['bodies']
                                                  for e in b.get('evidence', []) if CLASS_STATUS.get(e['mark']) == s)))
    if s in ('noop', 'documented-noop'):
        return esc(', '.join(sorted({e['cls'] for e in r['production_implementations']})) + ': empty body'
                   + (' (evidence row)' if s == 'documented-noop' else ''))
    s = r['status_detail'] or ''
    if r.get('part_candidates'):
        s += '; part exists: ' + ', '.join(r['part_candidates'][:2])
    return esc(s)


def tests_txt(r):
    return '; '.join(f"{k} {len(v)}" for k, v in r['test_implementations'].items()) or '-'


CELL_SPLIT = re.compile(r'(?<!\\)\|')
# OG-184 generated cell forms (anything else in those cells was written by hand)
OG184_PROD = re.compile(r'^(?:-|[\w:]+:[\w/]+(?:\(out-of-class\))?(?:; [\w:]+:[\w/]+(?:\(out-of-class\))?)*)$')
OG184_NATIVE = re.compile(r'^(?:callee not cited natively|cited: |no callee named)')


def harvest_notes(md):
    """Interface::method -> [note, ...] from the cluster method tables of the current document.

    The Notes column is carried verbatim. In an OG-184-format table (before OG-287) the hand-written
    "Native owner / citation" and "Prod impl" cells (those not in the OG-184 generated form) become the
    note, as is the backing cell of the OG-184 minimum-load table when it was annotated by hand."""
    out, minload = defaultdict(list), {}
    hdr = None
    for line in md.replace('\r\n', '\n').split('\n'):
        if line.startswith('| Interface::method |'):
            cols = [c.strip() for c in CELL_SPLIT.split(line)[1:-1]]
            # cluster method tables, the OG-184 minimum-load table, "Hand notes without a host method"
            hdr = cols if ('Test hosts' in cols or cols[2:3] == ['Backing'] or cols == ['Interface::method', 'Notes']) \
                else None
            continue
        if hdr is None or not line.startswith('|'):
            hdr = None
            continue
        cells = [c.strip() for c in CELL_SPLIT.split(line)[1:-1]]
        m = re.match(r'`([^`]+)`', cells[0]) if cells else None
        if not m:
            continue
        if len(cells) != len(hdr):  # a hand-edited row with a missing / extra cell: keep all of it
            out[m.group(1)].append('unparsed row: ' + ' \\| '.join(cells[1:]))
            continue
        row = dict(zip(hdr, cells))
        if 'Backing' in row:
            if '(' in row['Backing']:
                minload[m.group(1)] = 'min-load backing: ' + row['Backing']
            continue
        if 'Notes' in row:
            note = row['Notes']
        else:
            parts = []
            nat, prod = row.get('Native owner / citation', ''), row.get('Prod impl', '')
            if nat and not OG184_NATIVE.match(nat):
                parts.append('native owner: ' + nat)
            if prod and not OG184_PROD.match(prod):
                parts.append('prod impl: ' + prod)
            # the callee / owner cells were also corrected by hand; gen_sections keeps them when they
            # differ from what this script derives from the header comment
            note = ('; '.join(parts), row.get('Original callee', ''), row.get('Owner', ''))
        out[m.group(1)].append(note)  # one entry per table row, empty included (overloads keep their order)
    for k, note in minload.items():
        if not out[k]:
            out[k].append(note)
        elif isinstance(out[k][0], tuple):
            out[k][0] = ('; '.join(x for x in (out[k][0][0], note) if x),) + out[k][0][1:]
        elif note not in out[k][0]:
            out[k][0] = '; '.join(x for x in (out[k][0], note) if x)
    return out


def note_text(entry, callee='', owner_=''):
    """The Notes cell for a harvested entry; an OG-184-format entry keeps its hand-corrected callee /
    owner cells when they differ from the derived ones."""
    if not isinstance(entry, tuple):
        return entry
    note, old_callee, old_owner = entry
    parts = [note] if note else []
    if old_callee and old_callee not in ('(no comment)', callee):
        parts.append('callee: ' + old_callee)
    if old_owner and old_owner not in ('?', owner_):
        parts.append('owner: ' + old_owner)
    return '; '.join(parts)


def gen_sections(d, notes=None):
    t, ms, cs = d['totals'], d['methods'], d['clusters']
    host = [r for r in ms if r['role'] == 'host']
    cbyid = {c['id']: c for c in cs}
    S = OrderedDict()

    L = []
    w = L.append
    w('Generated by `python -I port/tools/host_inventory.py` (OG-287) from the working tree; '
      '`--check` reports a stale file. Every number in a generated section comes from that script. '
      'Prose outside the `GENERATED` markers is hand-written; counts quoted in it are those of the '
      'snapshot it names (OG-184: `9e371f9`, 117 interfaces / 1590 methods).')
    S['header'] = L

    L = []
    w = L.append
    w('## Totals\n')
    w('| Quantity | Count |')
    w('| --- | ---: |')
    w(f"| Interfaces with pure virtuals | {t['interfaces']} |")
    w(f"| Pure-virtual methods | {t['pure_virtual_methods']} |")
    w(f"| Seam interfaces / methods (port library classes implement them) | {len(t['seam_interfaces'])} / {t['seam_methods']} |")
    w(f"| Host interfaces / methods | {t['host_interfaces']} / {t['host_methods']} |")
    w(f"| of which OG-184 baseline host interfaces / added since | {t['host_interfaces_og184_baseline']} / {len(t['host_interfaces_added'])} |")
    w(f"| Host methods by status: {' / '.join(STATUSES)} | {' / '.join(str(t['host_by_status'][s]) for s in STATUSES)} |")
    w(f"| All methods by status: {' / '.join(STATUSES)} | {' / '.join(str(t['all_by_status'][s]) for s in STATUSES)} |")
    for p in PATHS:
        hp = t['host_by_path'][p]
        w(f"| Host methods on the {p} path: {' / '.join(hp)} | {' / '.join(str(v) for v in hp.values())} |")
    hr = t['host_open_by_reason']
    w(f"| Partial and strict host methods by reason: {' / '.join(hr)} | {' / '.join(str(v) for v in hr.values())} |")
    w(f"| Evidence rows: {' / '.join(t['evidence_marks'])} | {' / '.join(str(v) for v in t['evidence_marks'].values())} |")
    w(f"| Throw statements: {' / '.join(t['throw_sites'])} | {' / '.join(str(v) for v in t['throw_sites'].values())} |")
    w(f"| Host methods with a forward the tool could not follow | {t['unresolved_forwards']} |")
    w(f"| Open host methods (partial, strict, noop or unbound on a path) | {t['open_host_methods']} |")
    w(f"| of which world / front-end ({', '.join(sorted(FRONTEND))}) | {t['open_world_methods']} / {t['open_frontend_methods']} |")
    ob = t['open_by_backing']
    w(f"| Open by backing: {' / '.join(ob)} | {' / '.join(str(v) for v in ob.values())} |")
    op = t['open_by_phase']
    w(f"| Open by phase: {' / '.join(op)} | {' / '.join(str(v) for v in op.values())} |")
    cso = t['callee_status_open']
    w(f"| Open: callee {' / '.join(cso)} | {' / '.join(str(v) for v in cso.values())} |")
    cr = t['cluster_rule_counts']
    w(f"| Host methods by cluster rule: {' / '.join(cr)} | {' / '.join(str(v) for v in cr.values())} |")
    w(f"| Host interfaces / methods reachable from RetailWorldSession | {len(t['session_reachable_host_interfaces'])} / {t['session_reachable_host_methods']} |")
    w(f"| **Acceptance gate: methods open on the session path ({' / '.join(GATE)})** | **{t['gate_methods']}** |")
    w(f"| of which seam methods | {t['gate_seam_methods']} |")
    w(f"| **Acceptance gate: open session throws outside host methods ({' / '.join(UNFINISHED)})** | **{t['gate_throws']}** |")
    st = t['session_throws']
    w(f"| Session throws outside host methods: {' / '.join(st)} | {' / '.join(str(v) for v in st.values())} |")
    w(f"| Clusters | {t['clusters']} |")
    w('')
    w('Status (OG-656). A method has one status: the one of the bodies that the program can run. The program has one')
    w('production path since OG-746, `session` (every production source but city_*, which the program does not link, and')
    w('the few classes in CITY_ONLY).\n')
    w('* `routed`: the bodies work, and neither they nor the bodies they forward to throw. This is no proof that the')
    w('  original behaviour is complete (see "What the rules cannot decide").')
    w('* `guarded`: every throw is a guard: null, wrong type, wrong order, missing owner, out of range, or a fault of')
    w('  the original. Settled by a rule below or by a `guard` evidence row.')
    w('* `documented-noop`: a body does nothing and a `noop` evidence row says why. `noop`: no such row, with or without a')
    w('  comment.')
    w('  A body that works on the same path does not hide an empty one. A comment that says "not ported" is no reason:')
    w('  such a body is `unported`.')
    w('* `deviation`: an evidence row records the difference from the original.')
    w('* `unreachable`: an evidence row (`unreachable` or `not-applicable`) shows that no production code runs the body.')
    w('  A path is `unreachable` only when that holds for all its bodies; else the other bodies decide, and the mark')
    w('  stays visible in "Evidence marks" and in the JSON `paths` entry.')
    w('* `partial` / `strict`: a throw that is not settled; `strict` when no body of the path does any work. The reason:')
    w('  * `gap`: an evidence row says that play reaches missing behaviour. These are the real gaps.')
    w('  * `unported`: the text of the throw says that behaviour is missing; nobody has recorded whether play reaches it.')
    w('  * `undecided`: no rule decides the throw. It may be a check, or a gap whose text does not say so.')
    w('* `unbound`: no body on the session path. `none` (per path): no body on that path, and none is required.')
    w('')
    w('How a throw is classified, first match wins (`ThrowIndex.classify`):\n')
    w('1. An evidence row for the body settles all its throws.')
    w('2. The text, or the name or text of the throwing helper, says "not ported", "unported", "no native owner" or')
    w('   the like: `unported`. So is a call that CityRender only counts (`missionUnboundCalls`) before it goes on, and')
    w('   an `unported` throw in a function of the same class or file that the body calls.')
    w('3. It says that the call cannot happen ("unreachable", "never", ...): `undecided`, because a claim is no evidence.')
    w('4. No condition controls the throw: `undecided`.')
    w('5. The text names a fault of the original (a NULL dereference, a read past a table): guard.')
    w('6. The condition tests for an absent object, a range or a type, and the text names that kind of fault: guard.')
    w('7. Anything else: `undecided`.\n')
    w('What the rules cannot decide, by design:\n')
    w('* Whether an object that a guard finds missing should exist. A guard for an owner that the session never binds')
    w('  counts as a guard, although play would stop there. The script looks for one kind of it: a member that only a')
    w('  setter of its class fills, when no session code calls the setter. It does not see other owners in plain structs, in')
    w('  constructor arguments, or bound too late. Found on the session path: '
      + ('; '.join(f"`{o['member']}` ({', '.join(o['setters'])}; tested at {', '.join(o['tested_at'])})"
                   for o in t['session_unbound_owners']) or 'none') + '.')
    w('  It also looks for a `std::function` member of a plain owner struct that every initializer in the session code')
    w('  leaves out and that no statement assigns; its test then counts as `unported`, not as a guard. Found: '
      + ('; '.join(f"`{o['member']}` (constructed at {', '.join(o['constructed_at'])}; tested at "
                   f"{', '.join(o['tested_at'])})" for o in t['session_unfilled_hooks']) or 'none') + '.')
    w('* Behaviour that is missing without a throw or a count (an empty branch, a wrong constant, trails that are never drawn).')
    w('  Only a `gap` or `deviation` evidence row shows it.')
    w('* Whether play reaches an `unported` or `undecided` throw. That needs a trace of the callers and an evidence row.')
    w('* A forward whose receiver type is not found in the sources (`forward_unresolved` in the JSON): the callee is')
    w('  not looked at. When a body of that name on the path has a throw that is not a guard, the method is')
    w('  `undecided`; when none has, the forward is harmless whichever body it reaches (a throwing default that every')
    w('  session class overrides is no such body). The totals count these methods.')
    w('* Other throws in functions that a body calls without forwarding to them: `undecided` ones, and all of them more')
    w('  than one call deep or in another class. "Throws outside host methods" lists those whose text says "not ported",')
    w('  and counts the rest by file.\n')
    w('Throws of the session path outside host methods (OG-760, `session_throws`). `guard`, `gap`, `unported` and')
    w('`undecided` are the classes above, and the last three are open: the gate counts them. Settled are: `marked`, by an')
    w('evidence row for the function; `helper`, the body of a throwing helper, because each call of it is classified where')
    w('it stands; `overridden`, a virtual function that only throws and that every session class overrides; `reviewed`, by')
    w('the evidence row for the rest of the file. That row has the function `*` and the hash of the list of these throws')
    w('(function, condition and text), so it is stale when one is added, changed or removed. It cannot settle an')
    w('`unported` throw: that needs a row for its function.\n')
    w('Evidence rows are in port/host_inventory_evidence.tsv. Each needs an OG ticket or audit reference and a reason,')
    w('names one body and its path, and carries a hash of that body (comments and white space do not count).')
    w('`anchors` can pin other bodies that the reason rests on. When a marked body or an anchor changes or disappears,')
    w('the script stops and writes nothing, and `--check` fails. A new caller of an `unreachable` body is not noticed')
    w('unless it is in an anchor. `--hash NAME` prints the current hashes. A `forwards` row settles a')
    w('`forward_unresolved` body: an anchor names the function it calls, and the throws of that function count. When the')
    w('target is a lambda, the anchor is the function that binds it, and the reason says what the lambda does.')
    w('')
    w('Generator rules (OG-287; they supersede the counts and the role / backing rules quoted in "How the')
    w('inventory was computed", whose interface, implementation, phase and callee rules still apply):\n')
    w('* Implementations also include nested definitions (`struct A::B final : I`), `final` overriders, abstract')
    w('  bases that implement another interface\'s methods (`RetailAiBoundNpcHost`), and every test macro of the')
    w('  form `#define M(x) x override { ... }`. A `[[noreturn]]` function of port/ is a throwing helper. A port')
    w('  mixin template base (`RetailWorldCharacterCombatForward<RetailNpcCombatHost>`) adds its `Retail*`')
    w('  template argument as a base.')
    w('* Forwarding: a body that only calls one method on another object is followed to the class that does the work,')
    w('  through members, accessors, template facades, base classes and host interfaces, for any number of hops.')
    w('* A body without an effect is `empty`, whatever it holds: `{}`, `(void)x;`, `if (x) {}`, `if (false) ...`, a dead')
    w('  `#if 0` part, a variable or a lambda that nobody uses, an assert, a call of functions that are empty too, only')
    w('  guards, or `return` with 0, false, nullptr, `{}`, nullopt or an empty text (OG-765).')
    w('  `documented-noop` when a `noop` evidence row says why, else `noop` (a comment alone does not count).')
    w('  Two forms are not seen: arithmetic without a change (`x += 0;`) and a constant answer other than those.')
    w('* Backing `app` now means only city_view.cpp / city_assets.cpp (menu_runtime*.cpp is the K42 /')
    w('  K43 production owner). Backing decides the role only, not the status.')
    w('* Role: the 71 OG-184 host interfaces stay hosts; another interface is a host unless library classes')
    w('  outside world_host_* / world_session* implement it natively (>= 75%, or every method native or partial).')
    w('* Cluster: OG-184 rules for the 71; otherwise the explicit table in the script, else the first `Kxx` in the')
    w('  interface\'s doc comment, else the cluster reserving its header (`cluster_rule` in the JSON).')
    w('* Clusters keep their OG-184 dependencies; the per-cluster "Progress" column carries the hand-written')
    w('  completion notes of the previous tables (their counts are the computed status columns).')
    w('* The "Notes" column of each cluster method table is hand-written and carried by `Interface::method`; the')
    w('  first run moved the hand-edited "Native owner" / "Prod impl" / callee / owner cells of the OG-184 tables')
    w('  there. Notes of methods that are gone are listed under "Hand notes without a host method".')
    w('')
    w('Interfaces added since the OG-184 snapshot (host role):\n')
    w(', '.join(f"`{i}`" for i in t['host_interfaces_added']) or '-')
    w('')
    S['totals'] = L

    def rows_of(reason, path):
        out = []
        for r in ms:
            for b in r['paths'][path]['bodies']:
                if b['result'] == reason:
                    out.append((r, b))
        return out

    def stop_of(b, reason):
        for e in b.get('evidence', []):
            if e['mark'] == reason:
                return e['reason'], e['evidence']
        s = next((s for s in b.get('throws', []) if s['cls'] == reason), None)
        return (s['text'][:110] or '(no text)', s['at']) if s else ('', '')

    L = []
    w = L.append
    w('## Real gaps\n')
    w('Bodies with a `gap` evidence row: play reaches missing behaviour. Host methods first, then other functions.\n')
    w('| Path | Interface::method or function | Role | Body | Gap | Evidence |')
    w('| --- | --- | --- | --- | --- | --- |')
    for p in PATHS:
        for r, b in rows_of('gap', p):
            why, ev = stop_of(b, 'gap')
            w(f"| {p} | `{r['interface']}::{r['method']}` | {r['role']} | {b['at']} | {esc(why)} | {esc(ev)} |")
    for r in d['evidence']:
        if r['mark'] == 'gap' and any(o['cls'] == 'gap' and o['function'] == r['function'] and
                                      o['at'].split(':')[0] == r['file'] for o in d['throws_outside_host_methods']):
            w(f"| {r['path']} | `{r['function']}` | not a host method | {r['file']} | {esc(r['reason'])} | {esc(r['evidence'])} |")
    w('')
    S['gaps'] = L

    L = []
    w = L.append
    w('## Unsettled bodies\n')
    w('Bodies that keep a method `partial` or `strict` without an evidence row: `unported` (the text says so, nobody has')
    w('recorded whether play reaches it) and `undecided` (no rule decides). The first such throw of each body.\n')
    w('| Path | Reason | Interface::method | Role | Body | Throw | Text | Rule |')
    w('| --- | --- | --- | --- | --- | --- | --- | --- |')
    for p in PATHS:
        for reason in UNFINISHED[1:]:
            for r, b in rows_of(reason, p):
                s = next(s for s in b['throws'] if s['cls'] == reason)
                w(f"| {p} | {reason} | `{r['interface']}::{r['method']}` | {r['role']} | {b['at']} | {s['at']} | "
                  f"{esc(s['text'][:90]) or '(no text)'} | {s['rule']} |")
    w('')
    S['unsettled'] = L

    L = []
    w = L.append
    w('## Throws outside host methods\n')
    w('Production functions that no host method forwards to, with a throw whose text says that behaviour is not ported.')
    w('Nobody has recorded whether play reaches them, except for the rows of class `gap`.\n')
    w('| Function | At | Paths | Class | Text |')
    w('| --- | --- | --- | --- | --- |')
    for o in d['throws_outside_host_methods']:
        w(f"| `{o['function']}` | {o['at']} | {', '.join(o['paths'])} | {o['cls']} | {esc(o['text'][:120]) or '(no text)'} |")
    w('')
    w('All throws of those functions, by file:\n')
    heads = sorted({k for c in d['throws_outside_by_file'].values() for k in c})
    w('| File | ' + ' | '.join(heads) + ' |')
    w('| --- | ' + ' | '.join(['---:'] * len(heads)) + ' |')
    for f, c in d['throws_outside_by_file'].items():
        w(f"| {f} | " + ' | '.join(str(c.get(k, 0)) for k in heads) + ' |')
    w('')
    S['outside'] = L

    L = []
    w = L.append
    w('## Evidence marks\n')
    w('The rows of port/host_inventory_evidence.tsv other than the gaps above. Each was checked against the current')
    w('body: its hash matches.\n')
    w('| Mark | Path | Body | Evidence | Reason |')
    w('| --- | --- | --- | --- | --- |')
    for r in d['evidence']:
        if r['mark'] != 'gap':
            w(f"| {r['mark']} | {r['path']} | `{r['function']}` ({r['file']}) | {esc(r['evidence'])} | {esc(r['reason'])} |")
    w('')
    S['evidence'] = L

    L = []
    w = L.append
    w('## Status by cluster\n')
    w('| Cluster | Queue task | Host methods | ' + ' | '.join(STATUSES) + ' | Reachable gate | Title |')
    w('| --- | --- | ---: | ' + ' | '.join(['---:'] * len(STATUSES)) + ' | ---: | --- |')
    for _, cl_ in ORDER:
        for cid in cl_:
            c = cbyid[cid]
            w(f"| {cid} | {c['queue_task'] or '-'} | {c['size']} | " + ' | '.join(str(c['by_status'][s]) for s in STATUSES)
              + f" | {c['gate_methods']} | {esc(c['title'])} |")
    tot = Counter(r['status'] for r in host)
    w(f"| **all** | | **{len(host)}** | " + ' | '.join(f"**{tot[s]}**" for s in STATUSES) + f" | **{t['gate_methods']}** | |")
    w('')
    S['status'] = L

    L = []
    w = L.append
    w('## Acceptance gate: open work of RetailWorldSession\n')
    w('Gate: no host method reachable from the session is `partial`, `strict`, `noop`, `unbound` or `adapter` on the')
    w('session path, no seam method is `partial`, `strict` or `noop` there, and no throw of the session path outside')
    w('host methods is `gap`, `unported` or `undecided`. Reach is')
    w('interface-level and conservative: a host interface is reachable when its name appears in')
    w(', '.join(f"`{f}`" for f in t['session_reach_files']) + ' (world_session.h/.cpp and the world_host_*.h')
    w('headers they include, transitively), or it is a base of one that does. Every method of a reachable')
    w('interface is listed, whether or not a call path to it exists today. Owner task: the live WORK_QUEUE.json')
    w('task (status not MERGED / DONE / VERIFIED) that names an original address of the strict stop (rule')
    w('`address`), else `Interface::method` (`method`), else the interface (`interface`), else the strict stop\'s')
    w('file when at most two tasks reserve it (`file`), else the cluster\'s own host task (`cluster task`, any status).\n')
    w(f"{t['gate_methods']} methods: " + ', '.join(f"{s} {n}" for s, n in t['gate_by_status'].items())
      + f"; {t['gate_without_owner_task']} without an owner task.\n")
    gate = [r for r in ms if 'gate_owner_tasks' in r]
    order = [c for _, cl_ in ORDER for c in cl_]
    for cid in order:
        rs = [r for r in gate if r['cluster'] == cid]
        if not rs:
            continue
        c = cbyid[cid]
        w(f"### Gate {cid}: {esc(c['title'])} ({len(rs)})\n")
        w('| Interface::method | Status | Strict stop / detail | Owner task |')
        w('| --- | --- | --- | --- |')
        for r in rs:
            own = ', '.join(r['gate_owner_tasks']) or '-'
            if r['gate_owner_rule']:
                own += f" ({r['gate_owner_rule']})"
            p = r['paths']['session']
            w(f"| `{r['interface']}::{r['method']}` | {path_key(p)} | {where_txt(r)} | {esc(own)} |")
        w('')
    seam = [r for r in gate if r['role'] != 'host']
    if seam:
        w(f"### Gate seam methods ({len(seam)})\n")
        w('| Interface::method | Status | Strict stop / detail |')
        w('| --- | --- | --- |')
        for r in seam:
            w(f"| `{r['interface']}::{r['method']}` | {path_key(r['paths']['session'])} | {where_txt(r)} |")
        w('')
    if d['session_throws_open']:
        w(f"### Gate throws outside host methods ({len(d['session_throws_open'])})\n")
        w('| Function | At | Class | Text |')
        w('| --- | --- | --- | --- |')
        for o in d['session_throws_open']:
            w(f"| `{o['function']}` | {o['at']} | {o['cls']} | {esc(o['text'][:120]) or '(no text)'} |")
        w('')
    S['gate'] = L

    L = []
    w = L.append
    w('## Clusters (proposed order)\n')
    w('| Wave | Cluster | Title | Host methods | Open | Load | Teardown | Uncited callees | Depends on | Progress | Files (reserved) |')
    w('| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | --- | --- | --- |')
    for wave, cl_ in ORDER:
        for cid in cl_:
            c = cbyid[cid]
            w(f"| {wave} | {cid} | {esc(c['title'])} | {c['size']} | {c['open_methods']} | {c['load_methods']} | "
              f"{c['teardown_methods']} | {c['callee_uncited']} | {', '.join(c['dependencies']) or '-'} | "
              f"{esc(c['progress']) or '-'} | {esc(', '.join(c['resources']))} |")
    w('')
    S['clusters'] = L

    L = []
    w = L.append
    w('## Interfaces split across clusters\n')
    w('| Interface | Facade owner (anchor) | Host methods per cluster |')
    w('| --- | --- | --- |')
    byi = defaultdict(Counter)
    for r in host:
        byi[r['interface']][r['cluster']] += 1
    FACADE = {'RetailVehicleHost': 'K08', 'RetailPlayerObjectHost': 'K04', 'RetailPlayerHost': 'K04',
              'RetailControlHost': 'K25', 'RetailScriptHost': 'K33', 'RetailSideMissionHost': 'K39'}
    for i in sorted(byi):
        if len(byi[i]) > 1:
            anchor = FACADE.get(i) or byi[i].most_common(1)[0][0]
            w(f"| `{i}` | {anchor} | {', '.join(f'{k} {v}' for k, v in byi[i].most_common())} |")
    w('')
    S['split'] = L

    L = []
    w = L.append
    w('## Per-interface summary\n')
    w('| Interface | Header | Role | Methods | ' + ' | '.join(STATUSES) + ' | Open | Load | Teardown | Session | Production implementers | Test hosts | Clusters |')
    w('| --- | --- | --- | ---: | ' + ' | '.join(['---:'] * len(STATUSES)) + ' | ---: | ---: | ---: | --- | --- | ---: | --- |')
    by_i = defaultdict(list)
    for r in ms:
        by_i[r['interface']].append(r)
    for i in sorted(by_i):
        rs = by_i[i]
        sc = Counter(r['status'] for r in rs)
        o = [r for r in rs if r['open']]
        prods = sorted({e['cls'] for r in rs for e in r['production_implementations']})
        tests = sorted({x for r in rs for v in r['test_implementations'].values() for x in v})
        w(f"| `{i}` | {rs[0]['header'].split(':')[0]} | {rs[0]['role']} | {len(rs)} | "
          + ' | '.join(str(sc[s]) for s in STATUSES)
          + f" | {len(o)} | {sum(1 for r in o if r['phase'] == 'load')} | {sum(1 for r in o if r['phase'] == 'teardown')} | "
          f"{'yes' if rs[0]['session_reachable'] else '-'} | {esc(', '.join(prods)) or '-'} | {len(tests)} | "
          f"{', '.join(sorted({r['cluster'] for r in rs if r['cluster']})) or '-'} |")
    w('')
    S['interfaces'] = L

    L = []
    w = L.append
    w('## Minimum world-load set (open host methods the production load calls)\n')
    w('| Interface::method | Cluster | Status | Evidence | Original callee |')
    w('| --- | --- | --- | --- | --- |')
    for r in ms:
        if r['open'] and r['phase'] == 'load':
            w(f"| `{r['interface']}::{r['method']}` | {r['cluster']} | {r['status']} | {esc(r['load_evidence'])} | {esc(callee_txt(r))} |")
    w('')
    w('Teardown (reached when the loaded world is destroyed; the rig marks them `TEARDOWN`):\n')
    w('| Interface::method | Cluster | Status | Original callee |')
    w('| --- | --- | --- | --- |')
    for r in ms:
        if r['open'] and r['phase'] == 'teardown':
            w(f"| `{r['interface']}::{r['method']}` | {r['cluster']} | {r['status']} | {esc(callee_txt(r))} |")
    w('')
    S['minload'] = L

    L = []
    w = L.append
    w('## Natively backed host methods (done)\n')
    w('Host methods with status `routed` or `guarded` (the cluster tables list them too).\n')
    w('| Interface::method | Cluster | Status | Routed to | Phase |')
    w('| --- | --- | --- | --- | --- |')
    for r in host:
        if r['status'] in ('routed', 'guarded'):
            w(f"| `{r['interface']}::{r['method']}` | {r['cluster']} | {r['status']} | {where_txt(r)} | {r['phase']} |")
    w('')
    S['native'] = L

    L = []
    w = L.append
    w('## Seam interfaces: methods with a non-native branch (native partial blockers)\n')
    w('| Interface::method | Status | On the session path | Production implementation | Strict stop / detail |')
    w('| --- | --- | --- | --- | --- |')
    for r in ms:
        if r['role'] == 'seam' and r['status'] != 'routed':
            impl = '; '.join(sorted({f"{e['cls']}:{e['kind']}" for e in r['production_implementations']})) or '-'
            w(f"| `{r['interface']}::{r['method']}` | {r['status']} | {path_key(r['paths']['session'])} | {esc(impl)} | "
              f"{where_txt(r)} |")
    w('')
    S['seam'] = L

    L = []
    w = L.append
    w('## Strict stops without an original address\n')
    w('Strict methods whose throwing body and declaration comment cite no original address')
    w('(the script cannot name one; a reviewer should).\n')
    w('| Interface::method | Status | Thrown at | Message |')
    w('| --- | --- | --- | --- |')
    n = 0
    for r in ms:
        if r['status'] == 'strict' and not r.get('strict_address'):
            n += 1
            w(f"| `{r['interface']}::{r['method']}` | {r['status']} | {esc(r.get('strict_at'))} | {esc((r.get('strict_message') or '')[:120])} |")
    if not n:
        w('| - | - | - | - |')
    w('')
    S['noaddr'] = L

    L = []
    w = L.append
    w('## Documented no-op host methods\n')
    w('Host methods whose production bodies do nothing (`documented-noop`): not in the gate, because a `noop` evidence')
    w('row states why nothing is to be done there, but listed so that no no-op hides under `routed`. A `noop` without')
    w('such a row is in the gate instead, whatever its comment says.\n')
    w('| Interface::method | Status | Production body | Cluster |')
    w('| --- | --- | --- | --- |')
    n = 0
    for r in host:
        if r['status'] in ('documented-noop', 'noop'):
            n += 1
            at = ', '.join(e['at'] for e in r['production_implementations'] if 'empty' in e['kind'])
            w(f"| `{r['interface']}::{r['method']}` | {r['status']} | {esc(at)} | {r['cluster'] or '-'} |")
    if not n:
        w('| - | - | - | - |')
    w('')
    S['noops'] = L

    # Hand-written per-method notes, carried from the previous document (see harvest_notes).
    notes = {k: list(v) for k, v in (notes or {}).items()}
    tables = {}
    for c in cs:
        rs = [r for r in ms if r['cluster'] == c['id']]
        L = ['| Interface::method | Status | Phase | Original callee | Routed to / strict stop | Test hosts | Notes |',
             '| --- | --- | --- | --- | --- | --- | --- |']
        for r in rs:
            q = notes.get(f"{r['interface']}::{r['method']}")
            note = note_text(q.pop(0), esc(callee_txt(r)), r['owner_class']) if q else ''
            L.append(f"| `{r['interface']}::{r['method']}` ({r['header']}) | {r['status']} | {r['phase']} | "
                     f"{esc(callee_txt(r))} | {where_txt(r)} | {esc(tests_txt(r))} | {note} |")
        tables[c['id']] = L

    L = []
    w = L.append
    w('## Hand notes without a host method\n')
    w('Notes column entries whose `Interface::method` is no longer a host method (renamed, removed or now a')
    w('seam). Kept here so that regeneration never drops hand-written text; move or delete them by hand.\n')
    w('| Interface::method | Notes |')
    w('| --- | --- |')
    n = 0
    for k in sorted(notes):
        for note in map(note_text, notes[k]):
            if note:
                n += 1
                w(f"| `{k}` | {note} |")
    if not n:
        w('| - | - |')
    w('')
    S['orphans'] = L
    headings = {c['id']: f"### {c['id']} {c['title']} ({c['size']} host methods: "
                         + ', '.join(f"{s} {c['by_status'][s]}" for s in STATUSES if c['by_status'][s])
                         + f"; open load {c['load_methods']}, teardown {c['teardown_methods']})" for c in cs}
    return S, tables, headings


# Headings of the OG-184 document that the first (marker-less) run replaces, in document order.
LEGACY = OrderedDict([('totals', '## Totals'), ('clusters', '## Clusters (proposed order)'),
                      ('split', '## Interfaces split across clusters'), ('interfaces', '## Per-interface summary'),
                      ('minload', '## Minimum world-load set'), ('native', '## Natively backed host methods'),
                      ('seam', '## Seam interfaces: methods with a non-native branch')])
BEGIN = '<!-- BEGIN GENERATED: {} -->'
END = '<!-- END GENERATED: {} -->'


def migrate(lines):
    """Insert GENERATED markers into the OG-184 document (sections found by heading)."""
    def next_h2(i):
        j = i + 1
        while j < len(lines) and not lines[j].startswith('## '):
            j += 1
        return j
    out = list(lines)
    # whole sections, bottom-up so indices stay valid
    spans = []
    for name, h in LEGACY.items():
        idx = [i for i, l in enumerate(out) if l.startswith(h)]
        if idx:
            spans.append((idx[0], next_h2(idx[0]), name))
    for a, b, name in sorted(spans, reverse=True):
        out[a:b] = [BEGIN.format(name)] + out[a:b] + [END.format(name), '']
    # header paragraph: the "Snapshot:" paragraph and its usage block after the title
    if out and out[0].startswith('# '):
        j = 1
        while j < len(out) and not out[j].startswith('## '):
            j += 1
        out[1:j] = ['', BEGIN.format('header'), END.format('header'), '']
    # status + gate sections after the totals section
    k = out.index(END.format('totals'))
    out[k + 1:k + 1] = ['', BEGIN.format('status'), END.format('status'), '',
                        BEGIN.format('gate'), END.format('gate')]
    k = out.index(END.format('seam'))
    out[k + 1:k + 1] = ['', BEGIN.format('noaddr'), END.format('noaddr')]
    # per-cluster method tables
    i = 0
    while i < len(out):
        m = re.match(r'### (K\d\d) ', out[i])
        if m:
            j = i + 1
            while j < len(out) and not out[j].startswith('| Interface::method |') and not out[j].startswith('#'):
                j += 1
            if j < len(out) and out[j].startswith('| Interface::method |'):
                k = j
                while k < len(out) and out[k].startswith('|'):
                    k += 1
                out[j:k] = [BEGIN.format('table ' + m.group(1))] + out[j:k] + [END.format('table ' + m.group(1))]
                i = k + 2
                continue
        i += 1
    return out


def splice(text, S, tables, headings):
    lines = text.split('\n')
    if BEGIN.format('totals') not in lines:
        lines = migrate(lines)
    blocks = dict(S)
    blocks.update({'table ' + k: v for k, v in tables.items()})
    out = []
    i = 0
    done = set()
    while i < len(lines):
        m = re.match(r'<!-- BEGIN GENERATED: (.+) -->$', lines[i])
        if m:
            name = m.group(1)
            j = lines.index(END.format(name), i)
            if name in blocks:
                body = list(blocks[name])
                while body and body[-1] == '':
                    body.pop()
                out += [lines[i]] + body + [lines[j]]
                done.add(name)
            i = j + 1
            continue
        h = re.match(r'### (K\d\d) ', lines[i])
        if h and h.group(1) in headings:
            out.append(headings[h.group(1)])
            done.add('heading ' + h.group(1))
            i += 1
            continue
        out.append(lines[i])
        i += 1
    # clusters with no section yet: append under "## Cluster tables"
    missing = [k for k in tables if 'table ' + k not in done]
    if missing:
        add = []
        for k in missing:
            add += [headings[k], '', BEGIN.format('table ' + k)] + tables[k] + [END.format('table ' + k), '']
        try:
            pos = next(n for n, l in enumerate(out) if l.startswith('<!-- BEGIN GENERATED: native'))
        except StopIteration:
            pos = len(out)
        out[pos:pos] = add
    # generated sections the document has no markers for yet: after the previous section, in S order
    names = list(S)
    for n, name in enumerate(names):
        if name in done:
            continue
        prev = [END.format(p) for p in names[:n] if END.format(p) in out]
        pos = out.index(prev[-1]) + 1 if prev else len(out)
        out[pos:pos] = ['', BEGIN.format(name)] + _trim(S[name]) + [END.format(name)]
        done.add(name)
    return '\n'.join(out)


def _trim(body):
    body = list(body)
    while body and body[-1] == '':
        body.pop()
    return body


# =================================================================== main

def main():
    here = os.path.dirname(os.path.abspath(__file__))
    port_default = os.path.dirname(here)
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--port', default=port_default)
    ap.add_argument('--functions', default=None, help='games/gangstar-wch/config/functions.tsv')
    ap.add_argument('--queue', default=None, help='port/WORK_QUEUE.json')
    ap.add_argument('--evidence', default=None, help='port/host_inventory_evidence.tsv')
    ap.add_argument('--json', default=None)
    ap.add_argument('--md', default=None)
    ap.add_argument('--hash', metavar='NAME', help='print file, function and hash of the bodies whose name ends in NAME')
    ap.add_argument('--check', action='store_true', help='exit 1 when an output file would change')
    a = ap.parse_args()
    port = a.port
    if a.hash:
        for f in parse_port(port)['functions']:
            if ('::' + f['qual']).endswith('::' + a.hash):
                print(f['file'], f['line'], f['qual'], norm_hash(f['code']))
        return
    functions = a.functions or os.path.join(port, '..', 'games', 'gangstar-wch', 'config', 'functions.tsv')
    queue = a.queue or os.path.join(port, 'WORK_QUEUE.json')
    jpath = a.json or os.path.join(port, 'host_inventory.json')
    mpath = a.md or os.path.join(port, 'HOST_INVENTORY.md')
    if not os.path.exists(functions):
        sys.exit(f'functions.tsv not found: {functions} (pass --functions)')
    evidence = a.evidence or os.path.join(port, 'host_inventory_evidence.tsv')
    P, recs = build(port, functions, queue, load_evidence_rows(evidence))
    if P['evidence_errors']:
        print(f'{evidence}: {len(P["evidence_errors"])} stale or invalid rows; nothing was written')
        for err in P['evidence_errors']:
            print('  ' + err)
        sys.exit(1)
    d = assemble(P, recs, port, queue)
    if P['evidence_errors']:  # the rows for the rest of a file, which need the host methods' bodies
        print(f'{evidence}: {len(P["evidence_errors"])} stale or invalid rows; nothing was written')
        for err in P['evidence_errors']:
            print('  ' + err)
        sys.exit(1)
    verify_throws(P)
    verify(d)
    old_md = open(mpath, encoding='utf-8').read() if os.path.exists(mpath) else '# Host inventory\n'
    S, tables, headings = gen_sections(d, harvest_notes(old_md))
    new_json = json.dumps(d, indent=1) + '\n'
    new_md = splice(old_md.replace('\r\n', '\n'), S, tables, headings)
    if not new_md.endswith('\n'):
        new_md += '\n'
    if a.check:
        stale = []
        for p, new in ((jpath, new_json), (mpath, new_md)):
            cur = open(p, encoding='utf-8').read().replace('\r\n', '\n') if os.path.exists(p) else ''
            if cur != new:
                stale.append(p)
        if stale:
            print('stale:', ', '.join(stale))
            sys.exit(1)
        print('up to date')
        return
    with open(jpath, 'w', encoding='utf-8', newline='\n') as f:
        f.write(new_json)
    with open(mpath, 'w', encoding='utf-8', newline='\n') as f:
        f.write(new_md)
    t = d['totals']
    print('interfaces', t['interfaces'], 'methods', t['pure_virtual_methods'], 'host', t['host_interfaces'], '/',
          t['host_methods'], 'status', dict(t['host_by_status']), 'gate', t['gate_methods'],
          'open by reason', dict(t['host_open_by_reason']), 'gate throws', t['gate_throws'],
          'session throws', dict(t['session_throws']))


if __name__ == '__main__':
    main()
