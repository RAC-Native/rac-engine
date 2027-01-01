"""Undo for the editor's models: the source document (a level.txt's entries, a gameplay document: dicts, lists and plain
values) as it was after each edit.

A step is put back *into the same dicts and lists*: an entity is known by its record (game_session.GameSession.key,
rac_editor.source_of), so what was selected, or matched with the game's object, still is after an undo. A state shares with the
one before everything the edit did not touch: a step costs what it changed."""


class _Node:
    __slots__ = ("obj", "keys", "kids")

    def __init__(self, obj, keys, kids):
        self.obj, self.keys, self.kids = obj, keys, kids


def _same(a, b):
    return a is b or (type(a) is type(b) and not isinstance(a, _Node) and a == b)


def _capture(x, old):
    """`x` as a tree of nodes; `old` (the same object's node in the state before) itself when nothing in it changed."""
    if not isinstance(x, (dict, list)):
        return x
    if not isinstance(old, _Node) or old.obj is not x:
        old = None
    if isinstance(x, dict):
        keys = list(x)
        if old is not None and old.keys == keys:
            kids = [_capture(v, o) for v, o in zip(x.values(), old.kids)]
        else:
            was = dict(zip(old.keys, old.kids)) if old is not None else {}
            kids = [_capture(v, was.get(k)) for k, v in x.items()]
    else:
        keys = None
        if old is not None and len(old.kids) == len(x):
            kids = [_capture(v, o) for v, o in zip(x, old.kids)]
        else:  # (one came or went: the others found by what they are)
            was = {id(k.obj): k for k in old.kids if isinstance(k, _Node)} if old is not None else {}
            kids = [_capture(v, was.get(id(v))) for v in x]
    if old is not None and old.keys == keys and len(old.kids) == len(kids) and all(map(_same, kids, old.kids)):
        return old
    return _Node(x, keys, kids)


def _restore(node, now):
    """The node's object made again as it was; `now`: the node of the state it is in (what both share is left alone)."""
    if not isinstance(node, _Node) or node is now:
        return
    at = {id(k.obj): k for k in now.kids if isinstance(k, _Node)} if isinstance(now, _Node) else {}
    for k in node.kids:
        if isinstance(k, _Node):
            _restore(k, at.get(id(k.obj)))
    values = [k.obj if isinstance(k, _Node) else k for k in node.kids]
    if node.keys is not None:
        node.obj.clear()
        node.obj.update(zip(node.keys, values))
    else:
        node.obj[:] = values


class History:
    def __init__(self, doc, limit=200):
        self.doc, self.limit = doc, limit
        self.states, self.at = [_capture(doc, None)], 0

    def record(self):
        """The document as it is now made a step; False when nothing changed since the last one."""
        now = _capture(self.doc, self.states[self.at])
        if now is self.states[self.at]:
            return False
        del self.states[self.at + 1:]
        self.states.append(now)
        del self.states[:max(0, len(self.states) - self.limit - 1)]
        self.at = len(self.states) - 1
        return True

    def _go(self, to):
        if not 0 <= to < len(self.states):
            return False
        _restore(self.states[to], self.states[self.at])
        self.at = to
        return True

    def undo(self):
        self.record()  # (an edit not recorded yet is a step of its own: undone, and there for redo)
        return self._go(self.at - 1)

    def redo(self):
        return not self.record() and self._go(self.at + 1)
