#!/usr/bin/python3 -I
# SPDX-License-Identifier: GPL-3.0-or-later
"""Touch target audit: lists everything on the screen that can be pressed and is smaller than a finger needs.

Asks the accessibility bus (AT-SPI) of the running session for every element that has an action (buttons,
switches, list rows, links ...), takes its size on the screen and compares it with the sizes found in
research: 9.2 mm for a single target and 9.6 mm in rows (Parhi, Karlson, Bederson 2006); 7 mm is the floor
used here for the middle of the screen. Sizes are in logical pixels; MM gives millimetres per logical pixel
(Mi 9 SE: 63.55 mm / 360 px).

  targets.py [--all] [--app NAME] [--mm 0.1765] [--min 7.0] [--good 9.2]
Run it inside the session (it needs the session's D-Bus). Without --all only elements that are showing count."""
import sys, collections
import gi
gi.require_version('Atspi', '2.0')
from gi.repository import Atspi

args = sys.argv[1:]; opt = lambda k, d: type(d)(args[args.index(k) + 1]) if k in args else d
MM = opt('--mm', 0.1765); MIN = opt('--min', 7.0); GOOD = opt('--good', 9.2); ONLY = opt('--app', ''); ALL = '--all' in args
PRESS = {Atspi.Role.PUSH_BUTTON, Atspi.Role.TOGGLE_BUTTON, Atspi.Role.CHECK_BOX, Atspi.Role.RADIO_BUTTON, Atspi.Role.LINK,
         Atspi.Role.MENU_ITEM, Atspi.Role.LIST_ITEM, Atspi.Role.PAGE_TAB, Atspi.Role.SLIDER, Atspi.Role.SPIN_BUTTON, Atspi.Role.COMBO_BOX,
         Atspi.Role.ENTRY, Atspi.Role.PASSWORD_TEXT, Atspi.Role.ICON, Atspi.Role.TABLE_CELL}
try: PRESS.add(Atspi.Role.SWITCH)
except AttributeError: pass

def walk(o, depth=0):
    if o is None or depth > 60: return
    yield o
    try: n = o.get_child_count()
    except Exception: return
    for i in range(min(n, 400)):
        try: c = o.get_child_at_index(i)
        except Exception: continue
        yield from walk(c, depth + 1)

rows = []; seen = collections.Counter()
desk = Atspi.get_desktop(0)
for i in range(desk.get_child_count()):
    app = desk.get_child_at_index(i)
    try: aname = app.get_name() or '?'
    except Exception: continue
    if ONLY and ONLY not in aname: continue
    for o in walk(app):
        try:
            role = o.get_role()
            if role not in PRESS: continue
            if role in (Atspi.Role.ICON, Atspi.Role.TABLE_CELL, Atspi.Role.LIST_ITEM):     # only if they really react to a press
                act = o.get_action_iface()
                if act is None or act.get_n_actions() == 0: continue
            st = o.get_state_set()
            if not ALL and not (st.contains(Atspi.StateType.SHOWING) and st.contains(Atspi.StateType.VISIBLE)): continue
            if not st.contains(Atspi.StateType.SENSITIVE) and not st.contains(Atspi.StateType.ENABLED): continue
            e = o.get_extents(Atspi.CoordType.SCREEN)
            if e.width <= 0 or e.height <= 0: continue
            name = (o.get_name() or o.get_description() or '').strip().replace('\n', ' ')[:40]
            seen[aname] += 1
            rows.append((min(e.width, e.height) * MM, aname, o.get_role_name(), name, e.width, e.height, e.x, e.y))
        except Exception:
            continue

rows.sort()
bad = [r for r in rows if r[0] < MIN]; mid = [r for r in rows if MIN <= r[0] < GOOD]
print(f'{len(rows)} pressable elements in {len(seen)} programs ({", ".join(f"{k} {v}" for k, v in seen.most_common(8))})')
print(f'too small (< {MIN} mm): {len(bad)}   small (< {GOOD} mm): {len(mid)}   fine: {len(rows) - len(bad) - len(mid)}')
for title, part in (('TOO SMALL', bad), ('SMALL', mid)):
    if part: print(f'--- {title}: shorter side mm | program | kind | name | width x height px @ x,y')
    for mm, a, role, name, w, h, x, y in part[:80]: print(f'{mm:5.1f} | {a[:18]} | {role} | {name} | {w}x{h} @ {x},{y}')
