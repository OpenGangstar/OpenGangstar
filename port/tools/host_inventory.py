#!/usr/bin/env python3
"""OG-287: the host-method inventory (port/host_inventory.json, port/HOST_INVENTORY.md).

Successor of the OG-184 scripts (port/build/reviews/OG-184: parse_hosts.py, impls.py,
build_inventory.py, classify.py, final.py, verify.py), in one reproducible file. Standard library
only. Run from the repository root:

    python -I port/tools/host_inventory.py              # regenerate both files
    python -I port/tools/host_inventory.py --check      # exit 1 when either file is stale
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
  one-statement body that forwards to a same-file-family class method is followed one hop.
* Role: an interface is a *host* when OG-184 classified it so (the frozen 71-interface baseline
  below), or when the port's library classes (production code outside world_host_* / world_session*,
  the application files and the fallbacks) do not implement it natively (the OG-184 75% rule).
  Everything else is a *seam*.
* Status (every method): routed / documented-noop / partial / strict / noop / unbound / adapter, from the
  production overrides: the library bodies, else (OG-359) the bodies of the --retail-session application
  classes (APP_SESSION: vulkan.cpp ApplicationWorld) by the same rules; unbound = no production body the
  session or that application binds (none, only the CityRender path, a script hook or a fallback adapter);
  adapter = a port-side CityRender interface the session must not bind (CITY_ADAPTERS, OG-641).
* Cluster (every host method): the OG-184 assignment for the baseline interfaces; for newer
  interfaces an explicit entry, else the first `Kxx` named in the interface's doc comment, else the
  cluster that reserves the declaring header.
* Acceptance gate: host methods of the interfaces RetailWorldSession reaches (named in
  world_session.h/.cpp or in the world_host_*.h headers it includes, transitively, plus their
  bases) whose status is strict, noop, unbound or adapter; owner = the WORK_QUEUE.json task that names the
  strict stop's address, else the interface / method, else the strict stop's file, else the
  cluster's own task.
"""
import argparse
import glob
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


# =================================================================== parse port/

def parse_port(port):
    ifaces = {}
    headers = sorted(glob.glob(os.path.join(port, '*.h')))
    for path in headers:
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
    for path in prod_files + test_files:
        rel = os.path.relpath(path, port).replace('\\', '/')
        raw = expand_macros(open(path, encoding='utf-8', errors='replace').read(), macros)
        s, _ = strip(raw)
        texts[rel] = s
        includes[rel] = re.findall(r'(?m)^\s*#\s*include\s+"([^"]+)"', raw)
        line_of = LineIndex(s)
        cls = classes_in(s)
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
                texts=texts, macros=sorted(macros))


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


def documented(port, at, body, cache={}):
    """True when an empty body carries a comment: inside the braces, on its definition line, or in the
    `//` lines directly above it."""
    if '//' in (body or '') or '/*' in (body or ''):
        return True
    rel, line = at.rsplit(':', 1)
    if rel not in cache:
        cache[rel] = open(os.path.join(port, rel), encoding='utf-8', errors='replace').read().split('\n')
    lines, i = cache[rel], int(line) - 1
    if '//' in lines[i] or '/*' in lines[i]:
        return True
    above = lines[i - 1].strip() if i > 0 else ''
    return above.startswith(('//', '/*', '*')) and not re.match(r'//\s*-{2,}', above)  # not a section rule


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


# =================================================================== implementations

APP_FILES = ('vulkan.cpp', 'city_view.cpp', 'city_assets.cpp')
FALLBACK = {('retail_mission.h', 'NativeHost'), ('retail_events.cpp', 'IndexCreators'),
            ('retail_radio.cpp', 'NoVehicleHost')}
HOST_FILES = ('world_host_', 'world_session')
NATIVE_KINDS = ('real', 'empty', 'recorded')
# OG-359: the application classes of the --retail-session production application (vulkan.cpp ApplicationWorld,
# OG-284 / OG-288). Only these application bodies give an application-only (`app`) method a status; every other
# application body (the CityRender City* hosts, city_view.cpp / city_assets.cpp) is the old CityRender path that
# OG-289 / OG-290 retire, binds nothing in RetailWorldSession, and leaves the method `unbound`.
APP_SESSION = {('vulkan.cpp', 'GSMenuRows'): 'ApplicationWorld::GSMenuRows'}
# OG-183: library classes that serve only the CityRender start (Continue's ScriptManager::loadGame over the Windows
# checkpoint, retailCheckpointLoadGame in retail_mission.cpp). They are counted with the CityRender application
# bodies, never as the session's routing.
CITY_LIB = {('retail_mission.cpp', 'CheckpointScriptManager'), ('retail_mission.cpp', 'CheckpointScriptWorld')}
# OG-641: port-side adapters over the CityRender playback's words, not original interfaces. RetailWorldSession must not
# bind them: it answers the same original calls on its own objects, in the production body named for each method
# (WORLD_LOAD.md "OG-641"). Their status is `adapter`, not `unbound`: nothing is missing. assemble() exits unless
# every method is listed and each named body is the working production body of the interface given here, and
# `adapter` stays in GATE, so a session that came to reach such an interface would still fail the gate.
CITY_ADAPTERS = {'CharacterBodyHost': ('RetailContactHost', 'RetailWorldContactHost', {
    'front': 'front', 'right': 'right', 'dying': 'dying', 'dead': 'dead', 'health': 'health', 'hitByCar': 'hitByCar',
    'setTarget': 'setTarget', 'lockPlayerControls': 'lockPlayerControls',
    'killedByPlayerVehicle': 'playerOnObjectKilled', 'playerCarState372': 'character', 'npcCategory428': 'npc',
    'npcHasPathToFollow': 'npc', 'npcFlags356': 'npc', 'position': 'position', 'destination': 'destination',
    'setDestination': 'setDestination', 'runToLocation': 'runToLocationBase'})}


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


def status_entries(x, b):
    """The production bodies a method's status is read from: the library bodies; when backing is `app`
    (no library body, OG-359), the bodies of the --retail-session application classes (APP_SESSION),
    classified by the same rules, so an application override that throws stays `strict`. A CityRender-path
    application body (any other vulkan.cpp / city_view.cpp / city_assets.cpp class) is never one."""
    if b == 'app':
        return [e for e in x['production'] if (_file(e), e['cls']) in APP_SESSION]
    return [e for e in x['production'] if not _city(e) and (_file(e), e['cls']) not in FALLBACK]


def app_backing(entries):
    """`native` / `partial` / `throws` of application bodies, by backing()'s library rules."""
    ak = {k for e in entries for k in base_kind(e['kind']).split('/')}
    if ak & set(NATIVE_KINDS):
        return 'native'
    if 'mixed' in ak:
        return 'partial'
    return 'throws'


def role_of(records):
    """host: an OG-184 host, or an interface the port's library classes (outside world_host_* /
    world_session*) do not implement natively (>= 75% native, or all native / partial)."""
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
   'RetailSessionBoundary + RetailBulletTraceHost. Replaces vulkan.cpp CityRender::sky / sunGlow (duplicates).')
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
   'vulkan.cpp CityPlayerCarHost implements RetailPlayerHost over city_view playback: consolidation target.')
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
   'Binds the native RetailHud (retail_hud.h); vulkan.cpp CityRender owns wantedMeter / hudMessage: consolidation.')
cl('K12', 'SoundManager / CSound / CarSounds / radio callees across world hosts', [
    'port/world_host_sound.h', 'port/world_host_sound.cpp'], ['K01'],
   'Binds RetailAudio (retail_audio.h) owned by vulkan.cpp CityRender::audio: consolidation.', progress='OG-199: done')
cl('K13', 'AchievementManager and PlayerTest stats callees across world hosts', [
    'port/world_host_achievements.h', 'port/world_host_achievements.cpp'], ['K01'],
   'Binds RetailAchievementState; vulkan.cpp CityRender::achievements is the duplicate owner.')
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
   'city_view CityVisibilityHost is the duplicate implementation.', progress='OG-200: done; K15 / K18 / K20 parts, collision bodies strict')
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
   ['K28', 'K11'], 'vulkan.cpp CityMissionHost implements it over the city playback: consolidation target.',
   progress="OG-217: done; K13, K31 / K33 / K41 dependencies; K12 the session's, OG-199")
cl('K31', 'Revive / reward / mission manager hosts', ['port/world_host_mission_flow.h', 'port/world_host_mission_flow.cpp'],
   ['K30'], 'vulkan.cpp CityReviveHost / CityRewardHost / CityMissionHost: consolidation targets.')
cl('K32', 'Wanted level and drive-well condition hosts', ['port/world_host_wanted.h', 'port/world_host_wanted.cpp'],
   ['K11', 'K09'], 'vulkan.cpp CityWantedHost and retail_mission.h NativeHost fallback: consolidation.',
   progress='OG-219: done; K13, K38 / K42, K34 dependencies')
cl('K33', 'Script VM host S1: level objects, GOM, items, shops, paths',
   ['port/world_host_script_objects.h', 'port/world_host_script_objects.cpp'],
   ['K28'], 'RetailMissionScriptHost answers via RetailMissionHooks/RetailTravelHooks bound in vulkan.cpp.')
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
    'RetailScriptFlowWorld': 'K37',            # world_host_script_flow.h (its doc lists the K33..K37 siblings)
    'RetailBulletTraceSceneNode': 'K02',       # BulletTraceManager's ISceneNode side, beside RetailBulletTraceHost (OG-268)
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

def build(port, functions, queue_path):
    P = parse_port(port)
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
                ent = dict(at=f"{e['file']}:{e['line']}", cls=e['cls'], kind=e['kind'], body=e['body'], via=None)
                if 'empty' in e['kind']:
                    ent['documented'] = documented(port, ent['at'], e['body'])
                follow = e['kind'] == 'real' or (e['kind'] == 'throw' and not re.search(r'\bthrow\b', e['body'] or ''))
                if follow:
                    fw = follow_forward(P, clf, e)
                    if fw and fw[0] == 'iface':
                        ent['kind'], ent['via'], ent['via_iface'] = 'real', fw[1], fw[1][0]
                    elif fw:
                        ent['kind'], ent['via'], ent['body2'] = fw[0], fw[1], fw[2]
                        if fw[0] == 'empty':
                            ent['documented'] = documented(port, fw[3], fw[2])
                prod.append(ent)
            tests = [e for e in entries if not e['prod']]
            recs.append(dict(
                interface=k, header=v['file'], line=m['line'], method=m['method'],
                signature=f"{m['ret']} {m['method']}({m['params']}){' const' if m['const'] else ''}",
                comment=text, section=section, callees=cal, production=prod,
                tests=[dict(at=f"{e['file']}:{e['line']}", cls=e['cls'], kind=e['kind']) for e in tests],
                world_load_rig=sorted({e['kind'] for e in tests if e['file'] == WL})))
    return P, recs


def status_of(x, b):
    """routed / documented-noop / partial / strict / noop / unbound (+ detail) from the production overrides."""
    lib = status_entries(x, b)
    if b != 'app':
        return _status(lib, b)
    # OG-359: an application-only implementation of the --retail-session application (APP_SESSION) is
    # classified like a library one (`status_detail` names it).
    if lib:
        st, detail = _status(lib, app_backing(lib))
        detail = detail or ('every production body throws' if st == 'strict' else 'implemented')
        return st, detail + ' (application implementation: ' + ', '.join(
            sorted({APP_SESSION[(_file(e), e['cls'])] + ' ' + e['at'] for e in lib})) + ')'
    # Only CityRender-path bodies: still unbound (no RetailWorldSession binding); the detail says what that
    # body would be, so the CityRender implementation is visible without counting as routed.
    city = [e for e in x['production'] if _city(e)]
    st, _ = _status(city, app_backing(city))
    where = ', '.join(sorted({e['cls'] + ' ' + e['at'] for e in city})) + ': ' + st + ' there'
    if x['interface'] in CITY_ADAPTERS:
        _, cls, methods = CITY_ADAPTERS[x['interface']]
        return 'adapter', (f'CityRender playback adapter ({where}), not to be bound by RetailWorldSession: the session '
                           f"answers the same original call in {cls}::{methods.get(x['method'])} (OG-641)")
    return 'unbound', 'only the CityRender path implements it (' + where + '); no RetailWorldSession override'


def _status(lib, b):
    if b == 'native':
        kinds = {k for e in lib for k in base_kind(e['kind']).split('/')}
        if kinds & {'real', 'recorded'} or (kinds != {'empty'} and any(e['cls'] == 'RetailSessionHost' for e in lib)):
            return 'routed', None
        empties = [e for e in lib if 'empty' in e['kind']]
        if empties and all(e.get('documented') for e in empties):
            # Visible, not hidden under `routed`: the body does nothing and a comment says why.
            return 'documented-noop', 'empty body; its comment states why the method does nothing'
        return 'noop', 'empty production body without a comment'
    if b == 'frontier':
        return 'routed', 'RetailSessionHost forwards to its frontier (RetailWorldLoadHost)'
    if b == 'partial':
        return 'partial', 'production body has a throwing branch'
    if b == 'throws':
        return 'strict', None
    return 'unbound', {'none': 'no production override',
                       'hook': 'RetailMissionScriptHost std::function hook bound in vulkan.cpp',
                       'fallback': 'only a fallback adapter'}[b]


def all_addresses(text):
    out = []
    for m in HEX_RE.finditer(text or ''):
        a = int(m.group(1), 16)
        if TEXT_LO <= a < TEXT_HI and '0x%x' % a not in out:
            out.append('0x%x' % a)
    return out


def strict_stop(x, b):
    """(address, message, where, all addresses) of the first throwing production body (followed one hop).
    OG-359: application bodies are followed one hop now; an application duplicate that throws only through
    that forward never names the stop of a method whose status the library bodies decide."""
    for e in x['production']:
        if b != 'app' and _file(e) in APP_FILES and e.get('via'):
            continue
        if b != 'app' and (_file(e), e['cls']) in CITY_LIB:
            continue
        if 'throw' not in e['kind'] and 'mixed' not in e['kind']:
            continue
        body = (e.get('body2') or '') + ' ' + (e.get('body') or '')
        msg = message_of(e.get('body2') or e.get('body'))
        addrs = all_addresses(body)
        if addrs:
            return addrs[0], msg, e['at'], addrs
        for c in x['callees']:
            if c.get('addr'):
                return c['addr'], msg, e['at'] + ' (address from the declaration comment)', [c['addr']]
        return None, msg, e['at'], []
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
    'RetailVisibilityHost': 'city_view.cpp CityVisibilityHost',
    'RetailPlayerHost': 'vulkan.cpp CityPlayerCarHost / CityRender::scriptPlayerCar',
    'RetailMissionHost': 'vulkan.cpp CityMissionHost / CityRender::mission, missionHost',
    'RetailMissionManagerHost': 'vulkan.cpp CityMissionHost / CityRender::missionManager',
    'RetailReviveHost': 'vulkan.cpp CityReviveHost / CityRender::revive',
    'RetailRewardHost': 'vulkan.cpp CityRewardHost / CityRender::reward',
    'RetailWantedHost': 'vulkan.cpp CityWantedHost / CityRender::wanted, wantedMeter (and the session RetailWantedState)',
    'RetailCheckpointHost': 'vulkan.cpp CityCheckpointHost',
    'RetailScriptHost': 'retail_mission.cpp RetailMissionScriptHost -> RetailMissionHooks / RetailTravelHooks std::functions bound in vulkan.cpp over city_view (CityRender::playback)',
    'RetailSessionBoundary': 'vulkan.cpp CityRender::sky / skyTextureState / sunGlow / sunAnchor (the session builds its own RetailSkyBox / RetailSunGlow)',
    'RetailWorldLoadHost': 'vulkan.cpp CityStaticBatches / CityAssets district scenes (steps 3/4), city_view CitySpawnScheduler (step 5), city_view b2World (step 6)',
}
FRONTEND = {'RetailMenuHost', 'RetailMenuMapHost', 'RetailRenderFXHost', 'RetailFxEventListener'}
STATUSES = ['routed', 'documented-noop', 'partial', 'strict', 'noop', 'unbound', 'adapter']
GATE = ('strict', 'noop', 'unbound', 'adapter')


def assemble(P, recs, port, queue_path):
    roles = role_of(recs)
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
        st, detail = status_of(x, b)
        tests = defaultdict(set)
        for t in x['tests']:
            tests[t['kind']].add(t['at'].split(':')[0] + ':' + t['cls'])
        cid, rule = assign(x, P['ifaces'][x['interface']]) if role == 'host' else (None, None)
        rec = OrderedDict(
            id=f"{x['interface']}::{x['method']}@{x['line']}",
            interface=x['interface'], method=x['method'], header=f"{x['header']}:{x['line']}",
            signature=x['signature'], role=role, open=(role == 'host' and b != 'native'), backing=b,
            status=st, status_detail=detail, phase=ph,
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
            a, msg, at, addrs = strict_stop(x, b)
            rec['strict_address'] = a
            rec['strict_addresses'] = addrs
            rec['strict_message'] = msg
            rec['strict_at'] = at
        if st == 'routed':
            rec['routed_to'] = sorted({e['cls'] + (' -> ' + ', '.join(e['via']) if e.get('via') else '')
                                       for e in (status_entries(x, b) if b == 'app' else
                                                 [e for e in x['production'] if not _city(e)])})
        rec['consolidation_target'] = APP_DUP.get(x['interface'])
        out.append(rec)

    # A routed body that only forwards to another host interface's method takes that method's status.
    key = {(r['interface'], r['method']): r for r in out}
    for _ in range(8):
        changed = False
        for r, x in zip(out, recs):
            if r['status'] != 'routed':
                continue
            lib = status_entries(x, r['backing'])
            if not lib or not all(e.get('via_iface') for e in lib):
                continue
            tgts = [key.get(tuple(e['via_iface'].split('::'))) for e in lib]
            if any(t is None or t is r for t in tgts):
                continue
            sts = {t['status'] for t in tgts}
            new = next((s for s in ('unbound', 'adapter', 'strict', 'noop', 'partial', 'documented-noop') if s in sts), None)
            if not new:
                continue
            t = next(t for t in tgts if t['status'] == new)
            r['status'] = new
            r['status_detail'] = f"forwards to {t['interface']}::{t['method']} ({new})"
            r.pop('routed_to', None)
            for k in ('strict_address', 'strict_addresses', 'strict_message', 'strict_at'):
                if k in t:
                    r[k] = t[k]
            changed = True
        if not changed:
            break
    for r in out:
        r['open'] = r['role'] == 'host' and r['status'] not in ('routed', 'adapter')
    # OG-641: an adapter's named session body must be the production body of a session host method that works.
    for iface, (host_iface, cls, methods) in CITY_ADAPTERS.items():
        if set(methods) != {r['method'] for r in out if r['interface'] == iface}:
            sys.exit(f'CITY_ADAPTERS: {iface} does not list exactly its methods')
        for body in sorted(set(methods.values())):
            # The class's own body: the row's status also counts city_vehicle_physics.cpp's Impl of the interface.
            row = key.get((host_iface, body))
            kinds = {k for e in row['production_implementations'] if e['cls'] == cls
                     for k in base_kind(e['kind']).split('/')} if row else set()
            if not kinds & {'real', 'recorded', 'mixed'}:
                sys.exit(f'CITY_ADAPTERS: {iface}: {cls}::{body} is not a working production body of {host_iface}')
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
        if r['role'] == 'host' and r['session_reachable'] and r['status'] in GATE:
            ids, why = owners_for(Q, r, cluster_task)
            r['gate_owner_tasks'] = ids
            r['gate_owner_rule'] = why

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
        gate_by_status=OrderedDict((s, sum(1 for r in gate if r['status'] == s)) for s in GATE),
        gate_by_cluster=dict(sorted(Counter(r['cluster'] for r in gate).items())),
        gate_without_owner_task=sum(1 for r in gate if not r['gate_owner_tasks']),
    )
    return OrderedDict(generated_from='port/tools/host_inventory.py (OG-287; successor of the OG-184 scripts)',
                       totals=totals, methods=out, clusters=clusters)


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
    pos = {c: n for n, c in enumerate(c for _, cl_ in ORDER for c in cl_)}
    assert sorted(pos) == sorted(c['id'] for c in cs), 'ORDER lists every cluster once'
    for c in cs:
        for dep in c['dependencies']:
            assert pos[dep] < pos[c['id']], (c['id'], dep)
    for m in ms:
        if m['status'] == 'strict' and not m.get('strict_address'):
            pass  # reported in "Strict stops without an address"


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
    if s == 'routed':
        return esc(', '.join(r.get('routed_to') or [])) or '-'
    if s in ('strict', 'partial'):
        a = r.get('strict_address') or 'no address'
        at = (r.get('strict_at') or '').split(' ')[0]
        return esc(f"{a} at {at}")
    if s in ('noop', 'documented-noop'):
        return esc(', '.join(sorted({e['cls'] for e in r['production_implementations']})) + ': empty body'
                   + (' (commented)' if s == 'documented-noop' else ''))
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
    w(f"| Open host methods (status not routed or adapter) | {t['open_host_methods']} |")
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
    w(f"| **Acceptance gate: reachable host methods still strict / noop / unbound / adapter** | **{t['gate_methods']}** |")
    w(f"| Clusters | {t['clusters']} |")
    w('')
    w('Status (per method, from the production overrides in port/, tests excluded):\n')
    w('* `routed`: a production library class (world_host_*, world_session*, retail_*, menu_runtime*) implements it')
    w('  with a non-throwing body (a session frontier forward counts). `routed_to` names the class (and the')
    w('  one-hop forward target).')
    w('* `partial`: routed, but the body has a throwing branch (`strict_address` / `strict_at` name the first one).')
    w('* `strict`: every production body throws (directly, through a `[[noreturn]]` helper, or one hop into a part')
    w('  method that throws). `strict_address` is the first original address in the throwing body (else in the')
    w('  declaration comment); `strict_message` the thrown text.')
    w('* `documented-noop`: the only production bodies do nothing (`{}`, or only `(void)x;` /')
    w('  `static_cast<void>(x);` / `return;`), and each carries a comment (inside the body, on its line, or in the')
    w('  `//` lines directly above) saying why. Not in the gate, but listed in "Documented no-op host methods" so no')
    w('  no-op is hidden under `routed`.')
    w('* `noop`: the same, without a comment (a silent no-op; in the gate).')
    w('* `unbound`: no production override that RetailWorldSession or the --retail-session application binds')
    w('  (`status_detail`: none / only the CityRender path implements it / script hook / fallback adapter).')
    w('* `adapter`: a method of a port-side interface over the CityRender playback, not of an original one (the')
    w('  script\'s CITY_ADAPTERS table, OG-641). RetailWorldSession must not bind it: it answers the same original')
    w('  call on its own objects, in the body that `status_detail` names. The script exits when such a body is')
    w('  missing, throws or does nothing. Not open work, but in the gate if the session ever reaches the interface.')
    w('* OG-359: a method with no library override but an override in a --retail-session application class')
    w('  (backing `app`; the script\'s APP_SESSION table: vulkan.cpp ApplicationWorld::GSMenuRows) takes its status')
    w('  from those bodies by the same rules (routed / partial / strict / documented-noop / noop; one-hop forwarding')
    w('  included); `status_detail` ends with "(application implementation: <class> <file:line>)". An application')
    w('  body that throws stays `strict`. A method only the CityRender path implements (its City* hosts in')
    w('  vulkan.cpp, city_view.cpp, city_assets.cpp) stays `unbound`; its `status_detail` names that body and what it')
    w('  would classify as there.')
    w('')
    w('Generator rules (OG-287; they supersede the counts and the role / backing rules quoted in "How the')
    w('inventory was computed", whose interface, implementation, phase and callee rules still apply):\n')
    w('* Implementations also include nested definitions (`struct A::B final : I`), `final` overriders, abstract')
    w('  bases that implement another interface\'s methods (`RetailAiBoundNpcHost`), and every test macro of the')
    w('  form `#define M(x) x override { ... }`. A `[[noreturn]]` function of port/ is a throwing helper. A port')
    w('  mixin template base (`RetailWorldCharacterCombatForward<RetailNpcCombatHost>`) adds its `Retail*`')
    w('  template argument as a base.')
    w('* One-hop forwarding: a one-statement body `recv.N(...)` / `o.recv().N(...)` whose receiver is declared (in')
    w('  the implementer\'s file, else its .h/.cpp family and their direct includes) as a port class takes the')
    w('  class body\'s kind when that body throws or does nothing (`forwards_to`); as a host interface, it takes')
    w('  that interface method\'s status. An accessor declaration `X &recv()` wins over a same-named parameter.')
    w('* A body that does nothing (`{}`, or only `(void)x;` / `static_cast<void>(x);` / `return;`) is `empty`;')
    w('  `documented-noop` when a comment says why, else `noop`. The `RetailSessionHost` exception (a throwing')
    w('  branch there still counts as routed) does not apply to empty bodies.')
    w('* Backing `app` now means only vulkan.cpp / city_view.cpp / city_assets.cpp (menu_runtime*.cpp is the K42 /')
    w('  K43 production owner); a library body that throws wins over an application duplicate (`throws`), and')
    w('  an application duplicate never changes the status of a method that has a library body.')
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
    w('## Acceptance gate: open host methods reachable from RetailWorldSession\n')
    w('Gate: no host method reachable from the session is `strict`, `noop`, `unbound` or `adapter`. Reach is')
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
            w(f"| `{r['interface']}::{r['method']}` | {r['status']} | {where_txt(r)} | {esc(own)} |")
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
    w('Host methods with status `routed` (the cluster tables list them too).\n')
    w('| Interface::method | Cluster | Routed to | Phase |')
    w('| --- | --- | --- | --- |')
    for r in host:
        if r['status'] == 'routed':
            w(f"| `{r['interface']}::{r['method']}` | {r['cluster']} | {where_txt(r)} | {r['phase']} |")
    w('')
    S['native'] = L

    L = []
    w = L.append
    w('## Seam interfaces: methods with a non-native branch (native partial blockers)\n')
    w('| Interface::method | Status | Production implementation | Strict stop / detail |')
    w('| --- | --- | --- | --- |')
    for r in ms:
        if r['role'] == 'seam' and r['status'] != 'routed':
            impl = '; '.join(sorted({f"{e['cls']}:{e['kind']}" for e in r['production_implementations']})) or '-'
            w(f"| `{r['interface']}::{r['method']}` | {r['status']} | {esc(impl)} | {where_txt(r)} |")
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
    w('Host methods whose production bodies do nothing (`documented-noop`): not in the gate, because the comment')
    w('states why the original does nothing there, but listed so that no no-op hides under `routed`. A silent')
    w('`noop` (no comment) is in the gate instead.\n')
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
    ap.add_argument('--json', default=None)
    ap.add_argument('--md', default=None)
    ap.add_argument('--check', action='store_true', help='exit 1 when an output file would change')
    a = ap.parse_args()
    port = a.port
    functions = a.functions or os.path.join(port, '..', 'games', 'gangstar-wch', 'config', 'functions.tsv')
    queue = a.queue or os.path.join(port, 'WORK_QUEUE.json')
    jpath = a.json or os.path.join(port, 'host_inventory.json')
    mpath = a.md or os.path.join(port, 'HOST_INVENTORY.md')
    if not os.path.exists(functions):
        sys.exit(f'functions.tsv not found: {functions} (pass --functions)')
    P, recs = build(port, functions, queue)
    d = assemble(P, recs, port, queue)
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
          t['host_methods'], 'status', dict(t['host_by_status']), 'gate', t['gate_methods'])


if __name__ == '__main__':
    main()
