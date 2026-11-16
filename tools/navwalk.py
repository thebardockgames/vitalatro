#!/usr/bin/env python3
"""Walk a menu with the d-pad through the dev server and print the focus trail (run INSIDE WSL
against a headless PC dev build, or against a Vita).

  python3 tools/navwalk.py [--ip IP] [--port N] [--list] [--shot DIR] SCREEN [SEQ...]

SCREEN is a recipe name (see RECIPES below, e.g. options, settings, collection_jokers, run_setup,
run_info, shop...) or "here" (walk whatever is on screen now). SEQ are presses: down up left right
cross circle l r ..., with an optional repeat count: down*6. Default SEQ: down*12 up*3.
--list prints every focusable node (the dev command `focusables`) before walking.
Each line: the press, then the focused element (button / id / text / box in tiles).
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
args = sys.argv[1:]
ip = '127.0.0.1'
port = os.environ.get('VL_DEV_PORT', '7795')
list_all = False
shot_dir = None
while args and args[0].startswith('--'):
    o = args.pop(0)
    if o == '--ip':
        ip = args.pop(0)
    elif o == '--port':
        port = args.pop(0)
    elif o == '--list':
        list_all = True
    elif o == '--shot':
        shot_dir = args.pop(0)
os.environ['VL_DEV_PORT'] = port
import vitactl  # noqa: E402  (reads VL_DEV_PORT at import)

C = vitactl.Conn(ip)


def v(*a):
    ok, data = vitactl.run(C, list(a))
    return data.strip() if isinstance(data, str) else data


def state():
    m = re.search(r'state (\d+) stage (\d+) .* overlay (\d)', v('state'))
    return (int(m.group(1)), int(m.group(2)), int(m.group(3))) if m else (-1, -1, 0)


def wait_state(want, t=30):
    t0 = time.time()
    while time.time() - t0 < t:
        s = state()
        if s[0] in want:
            return s
        time.sleep(0.4)
    return state()


def close():
    for _ in range(3):
        if not state()[2]:
            return
        v('func', 'exit_overlay_menu')
        time.sleep(1.2)


def to_menu():
    close()
    if state()[1] != 1:
        v('menu')
        wait_state({11}, 30)
        time.sleep(3)


def func(name, wait=2.0):
    v('func', name)
    time.sleep(wait)


def key(*buttons, wait=1.0):
    for b in buttons:
        v('input', '1:' + b)
        time.sleep(wait)


def tap(x, y, wait=1.2):
    v('input', f'1:touch:{x}:{y}')
    time.sleep(wait)


def in_run():
    """a fresh run at blind select (unless one is already going)"""
    close()
    if state()[1] != 2:
        v('run', 'NAVWALK', '1')
        wait_state({7}, 30)
        time.sleep(3)


def new_run():
    close()
    v('run', 'NAVWALK', '1')
    wait_state({7}, 30)
    time.sleep(3)


def select_blind():
    for _ in range(12):
        tap(330, 188, 0.3)
        if wait_state({1}, 2.5)[0] == 1:
            break
    time.sleep(1.5)


def to_round_eval():
    select_blind()
    v('chips', '1')
    for cx in (290, 360, 430, 500, 570):
        tap(cx, 370, 0.35)
    tap(395, 476, 0)
    wait_state({8}, 40)
    time.sleep(9)


def to_shop():
    to_round_eval()
    for _ in range(12):
        tap(515, 216, 0.3)
        if wait_state({5}, 2.5)[0] == 5:
            break
    time.sleep(2.5)


def game_over():
    new_run()
    select_blind()
    v('chips', '1e15')
    for _ in range(5):
        if state()[2]:
            break
        tap(290, 370, 0.6)
        tap(395, 476, 0)
        for _ in range(20):
            if state()[0] == 1 or state()[2]:
                break
            time.sleep(0.5)
        time.sleep(1)
    for _ in range(40):
        if state()[2]:
            break
        time.sleep(0.5)
    time.sleep(4.5)


def coll(page):
    return lambda: (to_menu(), func('your_collection'), func('your_collection_' + page))


RECIPES = {
    'here': lambda: None,
    'options': lambda: (to_menu(), func('options')),
    'settings': lambda: (to_menu(), func('settings')),
    'language': lambda: (to_menu(), func('language_selection')),
    'credits': lambda: (to_menu(), func('show_credits')),
    'customize_deck': lambda: (to_menu(), func('customize_deck')),
    'profile': lambda: (to_menu(), func('profile_select')),
    'stats': lambda: (to_menu(), func('high_scores')),
    'card_stats': lambda: (to_menu(), func('usage')),
    'collection': lambda: (to_menu(), func('your_collection')),
    'run_setup': lambda: (to_menu(), func('setup_run', 2.5)),
    'challenge_list': lambda: (to_menu(), func('challenge_list', 2.5)),
    'blind_select': lambda: new_run(),
    'hand': lambda: (new_run(), select_blind()),
    'run_info': lambda: (in_run(), func('run_info')),
    'deck_view': lambda: (in_run(), func('deck_info')),
    'ingame_options': lambda: (in_run(), func('options')),
    'round_eval': lambda: (new_run(), to_round_eval()),
    'shop': lambda: (new_run(), to_shop()),
    # (opens the shop's first booster pack: focus it with the d-pad, then R buys and opens it)
    'booster': lambda: (new_run(), to_shop(), key('down', 'down', 'down', 'right', wait=1.0), time.sleep(1), key('r', wait=10)),
    'game_over': game_over,
}
for p in ('jokers', 'tarots', 'planets', 'spectrals', 'vouchers', 'boosters', 'enhancements', 'seals', 'editions', 'decks', 'tags',
          'blinds'):
    RECIPES['collection_' + p] = coll(p)

BTN = {'down', 'up', 'left', 'right', 'cross', 'circle', 'square', 'triangle', 'l', 'r', 'start', 'select'}


def short(f):
    m = re.match(r'(\S+) button=(\S*) id=(\S*) func=(\S*) text="([^"]*)" box=(\S+) (\S+)(.*)', f)
    if not m:
        return f
    typ, btn, id_, fn, text, pos, size, rest = m.groups()
    typ = re.sub(r'^\d+', '', typ)
    parts = [typ]
    if btn and btn != 'nil':
        parts.append('btn=' + btn)
    if id_ and id_ != 'nil':
        parts.append('id=' + id_)
    if text:
        parts.append('"' + text[:28] + '"')
    parts.append('@' + pos + ' ' + size + rest)
    return ' '.join(parts)


def main():
    if not args:
        print(__doc__)
        return 1
    screen, seq = args[0], args[1:] or ['down*12', 'up*3']
    if screen not in RECIPES:
        print('unknown screen; one of:', ' '.join(sorted(RECIPES)))
        return 1
    RECIPES[screen]()
    # make the controller the active input (a touch/mouse in between leaves focus "none")
    f = v('focus')
    if f == 'none':
        key('right', wait=0.4)  # a pad press, to make the controller the active input (not select: it opens Run Info in a run)
        f = v('focus')
    if list_all:
        print(v('focusables'))
    print('start      ', short(f))
    n = 0
    for tok in seq:
        b, _, rep = tok.partition('*')
        if b not in BTN:
            print('bad press', b)
            return 1
        for _ in range(int(rep or 1)):
            v('input', '1:' + b)
            time.sleep(0.5 if b in ('cross', 'circle', 'l', 'r') else 0.25)
            n += 1
            f = v('focus')
            print(f'{n:2d} {b:8s}', short(f), flush=True)
            if shot_dir:
                v('shot', os.path.join(shot_dir, f'{screen}_{n:02d}.png'))
    return 0


sys.exit(main())
