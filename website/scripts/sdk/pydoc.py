"""Read the public API of a Python package and print it as JSON.

The source is parsed with `ast`, so the package is never imported or run.
Usage: python3 pydoc.py <package directory>
"""
import ast
import json
import os
import re
import sys

FUNCS = (ast.FunctionDef, ast.AsyncFunctionDef)
METHODS = {"GET", "POST", "PUT", "PATCH", "DELETE"}


def src(node):
    return ast.unparse(node) if node is not None else ""


def ann(node):
    if isinstance(node, ast.Constant) and isinstance(node.value, str):
        return node.value
    return src(node)


def doc(node):
    text = ast.get_docstring(node) or ""
    text = re.sub(r":\w+:`~?([^`]+)`", r"`\1`", text)
    return re.sub(r"``([^`]+)``", r"`\1`", text)


def public(name):
    return not name.startswith("_")


def signature(fn, name=None, skip_self=False):
    a = fn.args
    params = []
    positional = a.posonlyargs + a.args
    defaults = [None] * (len(positional) - len(a.defaults)) + list(a.defaults)

    def one(arg, default, prefix=""):
        s = prefix + arg.arg
        if arg.annotation is not None:
            s += ": " + ann(arg.annotation)
        if default is not None:
            s += (" = " if arg.annotation is not None else "=") + src(default)
        return s

    for i, (arg, default) in enumerate(zip(positional, defaults)):
        if not (skip_self and i == 0):
            params.append(one(arg, default))
        if a.posonlyargs and i == len(a.posonlyargs) - 1:
            params.append("/")
    if a.vararg:
        params.append(one(a.vararg, None, "*"))
    elif a.kwonlyargs:
        params.append("*")
    params += [one(arg, d) for arg, d in zip(a.kwonlyargs, a.kw_defaults)]
    if a.kwarg:
        params.append(one(a.kwarg, None, "**"))

    head = (name or fn.name) + "("
    tail = ")"
    if name is None:
        head = ("async def " if isinstance(fn, ast.AsyncFunctionDef) else "def ") + head
        if fn.returns is not None:
            tail += " -> " + ann(fn.returns)
    line = head + ", ".join(params) + tail
    if len(line) <= 88:
        return line
    return head + "\n" + "".join(f"    {p},\n" for p in params) + tail


def route(node):
    """Turn a path expression into readable text such as /entities/{name}."""
    if isinstance(node, ast.Constant) and isinstance(node.value, str):
        return node.value
    if isinstance(node, ast.JoinedStr):
        out = ""
        for v in node.values:
            if isinstance(v, ast.Constant):
                out += str(v.value)
            else:
                e = v.value
                if isinstance(e, ast.Call):
                    e = e.args[0] if e.args and not src(e.func).startswith("self.") else e.func
                label = e.attr if isinstance(e, ast.Attribute) else e.id if isinstance(e, ast.Name) else "..."
                out += "{" + label.lstrip("_") + "}"
        return out
    return None


def endpoint(fn):
    """Find the single HTTP request a method sends, if there is one."""
    found = []
    for n in ast.walk(fn):
        if isinstance(n, ast.Call) and len(n.args) >= 2:
            m = n.args[0]
            if isinstance(m, ast.Constant) and m.value in METHODS:
                path = route(n.args[1])
                if path and path.startswith("/") and f"{m.value} {path}" not in found:
                    found.append(f"{m.value} {path}")
    return found[0] if len(found) == 1 else ""


def member(fn, in_class):
    decorators = [src(d) for d in fn.decorator_list]
    if any(d.endswith((".setter", ".deleter")) or d.endswith("overload") for d in decorators):
        return None
    if "property" in decorators or "cached_property" in decorators:
        return {"name": fn.name, "kind": "property", "type": ann(fn.returns), "doc": doc(fn)}
    skip = in_class and "staticmethod" not in decorators
    return {"name": fn.name, "kind": "method" if in_class else "function",
            "signature": signature(fn, skip_self=skip), "doc": doc(fn), "endpoint": endpoint(fn)}


def attributes(cls, init):
    out = {}
    args = init.args.args + init.args.kwonlyargs if init else []
    params = {a.arg: ann(a.annotation) for a in args if a.annotation is not None}

    def add(target, value, annotation=None):
        if isinstance(target, ast.Attribute) and src(target.value) == "self":
            name = target.attr
        elif isinstance(target, ast.Name):
            name = target.id
        else:
            return
        if not public(name) or name in out:
            return
        kind = ann(annotation)
        if not kind and isinstance(value, ast.Call) and src(value.func)[:1].isupper():
            kind = src(value.func)
        if not kind and isinstance(value, ast.Name):
            kind = params.get(value.id, "")
        if not kind and isinstance(value, ast.BoolOp) and isinstance(value.values[0], ast.Name):
            kind = params.get(value.values[0].id, "").replace(" | None", "")
        out[name] = {"name": name, "kind": "property", "type": kind, "doc": ""}

    for st in cls.body:
        if isinstance(st, ast.AnnAssign):
            add(st.target, st.value, st.annotation)
        elif isinstance(st, ast.Assign):
            for t in st.targets:
                add(t, st.value)
    for st in init.body if init else []:
        if isinstance(st, ast.AnnAssign):
            add(st.target, st.value, st.annotation)
        elif isinstance(st, ast.Assign):
            for t in st.targets:
                add(t, st.value)
    return list(out.values())


def klass(cls, module):
    init = next((s for s in cls.body if isinstance(s, FUNCS) and s.name == "__init__"), None)
    members = attributes(cls, init)
    for s in cls.body:
        if isinstance(s, FUNCS) and public(s.name):
            m = member(s, True)
            if m:
                members.append(m)
    return {
        "name": cls.name,
        "kind": "class",
        "module": module,
        "signature": signature(init, cls.name, True) if init else f"class {cls.name}",
        "bases": [src(b) for b in cls.bases],
        "doc": doc(cls) or (doc(init) if init else ""),
        "members": members,
    }


def main(root):
    package = os.path.basename(os.path.normpath(root))
    modules = {}
    for dirpath, _, files in os.walk(root):
        for f in sorted(files):
            if not f.endswith(".py"):
                continue
            rel = os.path.relpath(os.path.join(dirpath, f), root)[:-3].replace(os.sep, ".")
            mod = (package + "." + rel).removesuffix(".__init__")
            with open(os.path.join(dirpath, f), encoding="utf-8") as fh:
                modules[mod] = ast.parse(fh.read())

    exported = None
    for st in modules[package].body:
        if isinstance(st, ast.Assign) and any(src(t) == "__all__" for t in st.targets):
            exported = list(ast.literal_eval(st.value))

    classes, functions = {}, {}
    for mod, tree in sorted(modules.items()):
        if any(not public(part) for part in mod.split(".")):
            continue
        for st in tree.body:
            if isinstance(st, ast.ClassDef) and public(st.name):
                classes.setdefault(st.name, klass(st, mod))
            elif isinstance(st, FUNCS) and public(st.name):
                if exported is None or st.name in exported:
                    m = member(st, False)
                    if m:
                        functions.setdefault(st.name, m)

    # Keep exported classes and any class that their public API hands out.
    if exported is not None:
        keep = [n for n in exported if n in classes]
        queue = list(keep)
        while queue:
            c = classes[queue.pop(0)]
            text = " ".join([c["signature"], *c["bases"]] + [m.get("signature", "") + " " + m.get("type", "") for m in c["members"]])
            for word in re.findall(r"\w+", text):
                if word in classes and word not in keep:
                    keep.append(word)
                    queue.append(word)
        chosen = [classes[n] for n in keep]
        funcs = [functions[n] for n in exported if n in functions]
    else:
        chosen, funcs = list(classes.values()), list(functions.values())

    json.dump({"package": package, "doc": doc(modules[package]), "types": chosen, "functions": funcs}, sys.stdout)


if __name__ == "__main__":
    main(sys.argv[1])
