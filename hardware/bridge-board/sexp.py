"""Tiny s-expression reader/writer for KiCad files (no dependencies)."""


class Sym(str):
    """A bare (unquoted) atom."""


def parse(text):
    i, n = 0, len(text)
    stack, cur = [], None
    root = None
    while i < n:
        c = text[i]
        if c.isspace():
            i += 1
        elif c == "(":
            new = []
            if cur is not None:
                cur.append(new)
                stack.append(cur)
            cur = new
            i += 1
        elif c == ")":
            if stack:
                cur = stack.pop()
            else:
                root, cur = cur, None
            i += 1
        elif c == '"':
            j = i + 1
            out = []
            while text[j] != '"':
                if text[j] == "\\":
                    j += 1
                    out.append({"n": "\n", "t": "\t"}.get(text[j], text[j]))
                else:
                    out.append(text[j])
                j += 1
            cur.append("".join(out))
            i = j + 1
        else:
            j = i
            while j < n and not text[j].isspace() and text[j] not in "()":
                j += 1
            cur.append(Sym(text[i:j]))
            i = j
    return root


def dump(node, depth=0):
    if isinstance(node, list):
        simple = all(not isinstance(x, list) for x in node)
        if simple:
            return "(" + " ".join(dump(x) for x in node) + ")"
        pad = "\n" + "\t" * (depth + 1)
        parts = []
        for k, x in enumerate(node):
            s = dump(x, depth + 1)
            parts.append(s if k == 0 or not isinstance(x, list) else pad + s)
        return "(" + " ".join(p if not p.startswith("\n") else p for p in parts).replace(" \n", "\n") + "\n" + "\t" * depth + ")"
    if isinstance(node, Sym):
        return str(node)
    if isinstance(node, str):
        return '"' + node.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'
    if isinstance(node, float):
        return f"{node:.4f}".rstrip("0").rstrip(".")
    return str(node)


def find(node, name):
    return [x for x in node if isinstance(x, list) and x and x[0] == name]


def first(node, name):
    r = find(node, name)
    return r[0] if r else None
