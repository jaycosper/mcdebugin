"""Minimal KiCad s-expression reader/writer and library symbol loader (bootstrap tooling)."""
import copy
import os
import re


class Q(str):
    """A quoted string atom."""


def parse(text):
    tokens = re.findall(r'"(?:\\.|[^"\\])*"|\(|\)|[^\s()"]+', text)
    stack = [[]]
    for t in tokens:
        if t == '(':
            stack.append([])
        elif t == ')':
            node = stack.pop()
            stack[-1].append(node)
        elif t.startswith('"'):
            stack[-1].append(Q(re.sub(r'\\(.)', r'\1', t[1:-1])))
        else:
            stack[-1].append(t)
    return stack[0][0]


def quote(s):
    return '"' + str(s).replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n') + '"'


def atom(a):
    if isinstance(a, Q):
        return quote(a)
    if isinstance(a, float):
        s = ('%.4f' % a).rstrip('0').rstrip('.')
        return '0' if s == '-0' else s
    return str(a)


def dump(node, indent=0):
    if not isinstance(node, list):
        return atom(node)
    simple = all(not isinstance(c, list) for c in node)
    if simple:
        return '(' + ' '.join(atom(c) for c in node) + ')'
    pad = '\t' * (indent + 1)
    head = []
    i = 0
    while i < len(node) and not isinstance(node[i], list):
        head.append(atom(node[i]))
        i += 1
    out = '(' + ' '.join(head)
    for c in node[i:]:
        out += '\n' + pad + dump(c, indent + 1)
    return out + '\n' + '\t' * indent + ')'


def find(node, key):
    return [c for c in node if isinstance(c, list) and c and c[0] == key]


def find1(node, key):
    r = find(node, key)
    return r[0] if r else None


class SymbolLib:
    """Loads symbols from KiCad 10 .kicad_symdir libraries (one file per symbol) or a .kicad_sym file."""

    def __init__(self, dirs):
        self.dirs = dirs  # {libname: path}
        self.cache = {}

    def _raw(self, lib, name):
        path = self.dirs[lib]
        if os.path.isdir(path):
            node = parse(open(os.path.join(path, name + '.kicad_sym')).read())
            syms = find(node, 'symbol')
        else:
            syms = find(parse(open(path).read()), 'symbol')
        for s in syms:
            if s[1] == name:
                return copy.deepcopy(s)
        raise KeyError(f'{lib}:{name}')

    def get(self, lib, name):
        key = (lib, name)
        if key in self.cache:
            return self.cache[key]
        sym = self._raw(lib, name)
        ext = find1(sym, 'extends')
        if ext:
            parent = self.get(lib, ext[1])
            flat = copy.deepcopy(parent['node'])
            flat[1] = Q(name)
            child_props = {p[1]: p for p in find(sym, 'property')}
            out = []
            for c in flat:
                if isinstance(c, list) and c[0] == 'property' and c[1] in child_props:
                    out.append(child_props.pop(c[1]))
                elif isinstance(c, list) and c[0] == 'symbol':
                    c[1] = Q(re.sub('^' + re.escape(parent['node'][1]), name, c[1]))
                    out.append(c)
                else:
                    out.append(c)
            # remaining child-only properties go after the last property
            idx = max(i for i, c in enumerate(out) if isinstance(c, list) and c[0] == 'property')
            out[idx + 1:idx + 1] = list(child_props.values())
            sym = out
        pins = []
        for unit in find(sym, 'symbol'):
            m = re.match(r'.*_(\d+)_(\d+)$', unit[1])
            if m:
                for p in find(unit, 'pin'):
                    at = find1(p, 'at')
                    pins.append({
                        'unit': int(m.group(1)),
                        'type': p[1],
                        'x': float(at[1]), 'y': float(at[2]), 'a': int(float(at[3])),
                        'name': find1(p, 'name')[1], 'num': find1(p, 'number')[1],
                        'hide': any(c == 'hide' or (isinstance(c, list) and c[:2] == ['hide', 'yes']) for c in p),
                    })
        props = {p[1]: p[2] for p in find(sym, 'property')}
        res = {'node': sym, 'pins': pins, 'props': props, 'lib': lib}
        self.cache[key] = res
        return res

    def embed(self, lib, name):
        node = copy.deepcopy(self.get(lib, name)['node'])
        node[1] = Q(f'{lib}:{name}')
        return node
