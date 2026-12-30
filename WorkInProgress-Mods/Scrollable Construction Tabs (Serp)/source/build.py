"""Builds the two UI files of "Scrollable Construction Tabs (Serp)" from the original files of the installed game.

Needs Python 3.12 or newer and a clone of https://github.com/SunnyM00n/anno-toolbox (made with v0.7.0).

    python -B build.py <anno-toolbox folder> <Anno 1800 folder> [output mod folder]

Without the third argument the files of this mod folder are overwritten. How it works: ../TECHNICAL-DETAILS.md
"""
import re, struct, sys, uuid, zlib
from pathlib import Path

if len(sys.argv) not in (3, 4): sys.exit(__doc__)
TOOLBOX, GAME = Path(sys.argv[1]), Path(sys.argv[2])
OUT = Path(sys.argv[3]) if len(sys.argv) == 4 else Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLBOX / 'src'))
from annotoolbox.formats import phoenix, phoenixedit as pe, phoenixfields as pf, phoenixread, phoenixwrite, rda
from annotoolbox.uiengine import bindings as B, innerrefs

SCHEMA = phoenix.load_schema(TOOLBOX / 'docs/formats/phoenix-schema-1800.json')   # not phoenix-schema.json, that one is Anno 117
FOLDER = 'data/ui/studio/generated/'
BAR = 'eff2372a-9b6d-44c8-8b18-fb143d7f338f'       # construction menu (PC), contains the tab list
PAGE = '867c89f9-79d5-4175-993c-0842408ab613'      # page button of the game, template of the arrow
DONOR = 'e71088d6-4c0f-4b83-a7b8-57c2b1f1bab9'     # original file that uses Greater with the same number types
ARROW = str(uuid.uuid5(uuid.NAMESPACE_URL, 'Scrollable_Construction_Tabs_Serp/arrow'))   # stable, so a rebuild gives the same bytes
VISIBLE = 7                                        # the original menu never has more tabs than this
TAB, CENTER, Y = 128.0, 485.0, -38.5               # tab width, centre and height of the tab list
SQUEEZE = 0.93                                     # otherwise the arrows would lie below the toggle buttons at the edges (free: 28 to 941)

# Property ids of the tab list: FirstVisibleIndex, TotalItemCount, VisibleItemCount
FIRST, TOTAL, COUNT = 0x344F4426, 0x3E50D33B, 0x374A4E11
# Button event, sound trigger, visibility of a widget, data object of the original page button
ON_RELEASE, PLAY, VIS, DATA_OBJECT = 0x302142A6, 0x7D1C6CC6, 0x80000007, 0x3D453EE4
# Converters. Their names are in the schema: Add, Substract, Greater, EventAssign, Assign
ADD, SUB, GREATER, EVENT_ASSIGN, ASSIGN = '97f3862c', 'd251ac32', '14cebcc9', 'a3de9f56', 'c346a1bd'
U32 = 0x800                                        # value type code


def latest(names):
    """The game uses the file from the data archive with the highest number."""
    found = {}
    archives = [p for p in (GAME / 'maindata').glob('data*.rda') if re.fullmatch(r'data\d+', p.stem)]
    for path in sorted(archives, key=lambda p: int(p.stem[4:]), reverse=True):
        archive = rda.CRdaArchive(path)
        for n in names:
            if n not in found and FOLDER + n in archive.entries: found[n] = archive.read(FOLDER + n)
        if len(found) == len(names): return found
    raise SystemExit(f'not found: {set(names) - set(found)}')


vanilla = latest([BAR, PAGE, DONOR])
def load(n): return phoenixread.load(vanilla[n], SCHEMA)
def maker(doc):
    # New objects get the same layout as the rest of the file. If a type is missing there (Greater), use the layout of the donor file.
    for t, g in phoenix.layout_versions([phoenixread.type_table(vanilla[DONOR])]).items(): doc.m_guid_of.setdefault(t, g)
    return lambda t: pe.new_object(SCHEMA, t, versions=doc.m_guid_of)
def inst(node): return str(uuid.UUID(bytes_le=node['guid']))
def vec(node, field, fn):
    pe.set_raw(node, field, struct.pack('<3f', *fn(*struct.unpack('<3f', pe.raw_of(node, field)))))

# 1. Own arrow: copy of the page button, half as high, without its link to the data object of the game.
# Every inner object needs an own identifier as well: the game keeps them for all files together and
# waits forever while loading if two files carry the same one.
arrow = load(PAGE); old = [n['guid'] for n in pe.walk(arrow.m_root) if n.get('guid')]
arrow.m_root = root = pe.clone_object(arrow.m_root, salt=ARROW); made = root['guid']
root['guid'] = uuid.UUID(ARROW).bytes_le
ed = B.CEditor(root, maker(arrow))
for b in [b for b in B.read(root).bindings if any(e.ids[:1] == [DATA_OBJECT] for e in (*b.sources, *b.targets))]:
    ed.remove(b.node)
for o in pe.objects(root, 'WidgetInstances'):
    if pe.object_name(o) == 'Icon': vec(o, 'Position', lambda x, y, z: (x, 7.0, z))
    else: vec(o, 'Scale', lambda x, y, z: (x, y / 2, z))

# 2. Construction menu: 7 instead of 100 visible tabs, plus two arrows.
bar = load(BAR); root = bar.m_root; ed = B.CEditor(root, maker(bar))
tabs = pe.find_named(root, 'ConstrBarTabList')[0]
def set_value(node, path, code, value):
    for p in pe.objects(node, 'PropertyValues'):
        raw = pe.raw_of(p, 'PropertyIdPath'); ids = struct.unpack(f'<{raw[0]}I', raw[1:1 + 4 * raw[0]])
        if ids == path: pf.set_value(p, 'Value', (code, value)); return
    raise KeyError(path)
set_value(tabs, (COUNT,), U32, VISIBLE)
vec(tabs, 'Scale', lambda x, y, z: (x * SQUEEZE, y, z))

def add_arrow(side, x):
    node = pe.clone_object(pe.find_named(root, f'ConstrBarPageButton{side}')[0], salt=ARROW + side)
    pe.set_name(node, f'ConstrTabScroll{side}')
    pe.set_ref(node, 'Template', 'da06bd6e', ARROW)
    pe.set_raw(node, 'Position', struct.pack('<3f', x, Y, 0.0))
    # Tutorial marker and effect of the template belong to the page button, not to the arrow.
    keep = [c for c in pe.objects(node, 'Components') if pe.object_name(c) == 'ReleaseSound']
    sound = pe.u32_of(keep[0], 'UniqueId'); gone = [pe.u32_of(c, 'UniqueId') for c in pe.objects(node, 'Components') if c is not keep[0]]
    pe.set_objects(node, 'Components', keep); pe.set_objects(node, 'Effects', [])
    def first(p): return struct.unpack('<I', pe.raw_of(p, 'PropertyIdPath')[1:5])[0]
    pe.set_objects(node, 'PropertyValues', [p for p in pe.objects(node, 'PropertyValues') if first(p) not in gone])
    lst = pe.get_entry(root, 'WidgetInstances')
    pe.insert_object(lst, node, next(i for i, o in enumerate(lst['objs']) if o is tabs) + 1)
    return inst(node), sound

uid = lambda name: pe.unique_id(0x10000000, ARROW, name)
def own_property(name, ptype, code, value, access=2):
    """Helper value as an own property, the way the game stores results of calculations."""
    src = next(p for p in B.custom_properties(root) if pe.object_name(p) == 'Subtraction')
    p = pe.clone_object(src); pe.set_name(p, name)
    pe.set_field(p, 'UniqueId', uid(name)); pe.set_field(p, 'PropertyType', ptype)
    pe.set_field(p, 'PropertyAccessibility', access)            # 2 result, 3 constant
    if code is None: pe.set_raw(p, 'DefaultValue', b'\0\0')      # event, has no value
    else: pf.set_value(p, 'DefaultValue', (code, value))
    if pe.has_field(p, 'PropertyNameCrc'): pe.set_field(p, 'PropertyNameCrc', zlib.crc32(name.encode()))
    pe.insert_object(pe.get_entry(root, B.list_name(root, B.CUSTOM_PROPERTIES)), p)

margin = (2 * CENTER - VISIBLE * TAB * SQUEEZE) / 2             # 68 on each side, the arrow is 28 wide
left, lsound = add_arrow('Left', margin - 4 - 28)
right, rsound = add_arrow('Right', 2 * CENTER - margin + 4)
for name in ('Previous', 'Next', 'Last'): own_property(f'TabScroll_{name}', 2, U32, 0)
for v in (0, 1, VISIBLE): own_property(f'TabScroll_Const_{v}', 2, U32, v, access=3)   # 1800 stores constants this way
own_property('TabScroll_Reset', 9, None, None)

# 3. Bindings: ed.add([sources], [targets], converter)
E = B.SEndSpec; T = inst(tabs)
lst = lambda i: E('path', T, (i,)); own = lambda n: E('path', None, (uid(n),)); num = lambda v: own(f'TabScroll_Const_{v}')
at = lambda g, *ids: E('path', g, ids)
ed.add([lst(FIRST), num(1)], [own('TabScroll_Previous')], SUB)
ed.add([lst(FIRST), num(1)], [own('TabScroll_Next')], ADD)
ed.add([lst(FIRST), num(VISIBLE)], [own('TabScroll_Last')], ADD)
ed.add([own('TabScroll_Previous'), at(left, ON_RELEASE)], [lst(FIRST)], EVENT_ASSIGN)
ed.add([own('TabScroll_Next'), at(right, ON_RELEASE)], [lst(FIRST)], EVENT_ASSIGN)
# Other view, other number of tabs: start at the front again, otherwise the bar would stay empty. Pattern from 04d87e31.
ed.add([lst(TOTAL)], [own('TabScroll_Reset')], pe.VALUE_CHANGE)
ed.add([num(0), own('TabScroll_Reset')], [lst(FIRST)], EVENT_ASSIGN)
# Show an arrow only if there is more in its direction, so never with the 7 tabs of the original.
ed.add([lst(FIRST), num(0)], [at(left, VIS)], GREATER)
ed.add([lst(TOTAL), own('TabScroll_Last')], [at(right, VIS)], GREATER)
for g, s in ((left, lsound), (right, rsound)): ed.add([at(g, ON_RELEASE)], [at(g, s, PLAY)], ASSIGN)

# 4. Check and write.
gen = OUT / FOLDER; gen.mkdir(parents=True, exist_ok=True)
for name, doc, src in ((BAR, bar, BAR), (ARROW, arrow, PAGE)):
    data = phoenixwrite.save(doc); again = phoenixread.load(data, SCHEMA)
    assert phoenixwrite.save(again) == data, 'not stable'
    if name == ARROW: assert not any(g in data for g in [*old, made]), 'identifier of the template left'
    new = innerrefs.introduced(innerrefs.check(again.m_root), innerrefs.check(load(src).m_root))
    (gen / name).write_bytes(data); print(name, len(vanilla[src]), '->', len(data), 'new inner errors:', new)
