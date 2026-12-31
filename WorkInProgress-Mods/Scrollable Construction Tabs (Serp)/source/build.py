"""Builds the four UI files of "Scrollable Construction Tabs (Serp)" from the original files of the installed game.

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
LIST = '24b50131-7f58-4bab-8570-8483fb76b8da'      # list of tabs, also used by the console menu, so it is copied
TAB = 'b5724195-eee1-4e6d-9cc1-6e28b5799f72'       # one tab, only used by that list
PAGE = '867c89f9-79d5-4175-993c-0842408ab613'      # page button of the game, template of the arrow
TOOLTIP = '79be2802-8917-4c8c-96b2-ab475aa12ca4'   # normal tooltip of the game, source of the tooltip background
TIPTEXT = 'ee06990a-441a-4b84-8cac-47943cf7a0f7'   # heading of a normal tooltip, source of the text colour
NAMETIP = '22cdd397-9e0a-49ca-b080-82a4b076adf8'   # map button that shows its name while hovered, source of the label
# Original files that use the same converters. New objects get the layout versions found there.
DONORS = ('e71088d6-4c0f-4b83-a7b8-57c2b1f1bab9', '318b9d42-260d-46e2-b9e3-7c42e4e1b6dd', '9ab71578-8c3e-4173-a0ac-7c7df3dcf64c',
          '2a352ee4-2290-46fa-a3dd-6abfd94bae0d', '6786c042-794a-4f7f-a5fa-71b944f3a622', 'e818b972-e73d-4d01-adef-3d17916163e9', NAMETIP, TOOLTIP, TAB,
          '04d87e31-5c27-4e09-9e02-5cfd61c80d3e')

def own_guid(name): return str(uuid.uuid5(uuid.NAMESPACE_URL, 'Scrollable_Construction_Tabs_Serp/' + name))   # stable, so a rebuild gives the same bytes
ARROW, NEW_LIST, NEW_TAB = own_guid('arrow'), own_guid('list'), own_guid('tab')

# Sizes in interface units. Between the toggle buttons at the edges 28 to 941 is free, the list is centred at 485.
OPEN = 128.0                                       # open tab: icon and name, the original width of every tab
SMALLEST = 48.0                                    # closed tab: the 32 wide icon and a little space
FREE = 905.0                                       # 913 are free. 8 less, because the picture of the open tab is 136 wide
FIT = int((FREE - OPEN) // SMALLEST) + 1           # 17 tabs fit without scrolling
SCROLLED = FIT - 1                                 # 16 tabs beside the arrows
CENTER, Y = 485.0, -38.5
TIP_BOTTOM, TIP_HEIGHT, TIP_TEXT, TIP_PADDING = -42.0, 32.0, 20.4, 24.0
TIP_W, TIP_H = 0x13910E9A, 0x19E67819              # TotalWidth and TotalHeight of the tooltip background

# Property ids of the tab list: FirstVisibleIndex, TotalItemCount, VisibleItemCount, RepositionOnItemSizeChange
FIRST, TOTAL, COUNT, REPOSITION = 0x344F4426, 0x3E50D33B, 0x374A4E11, 0x3100F6C3
# Button events, sound trigger, data object of a button and two of its values
ON_RELEASE, ON_ENTER, ON_LEAVE, PLAY = 0x302142A6, 0x37FBD979, 0x3F62520F, 0x7D1C6CC6
DATA_OBJECT, IS_SELECTED, NAME = 0x3D453EE4, 0x2E7B2E06, 0x28A70DA7
INFOTIP = 0x7ED3E940                               # tooltip component of the tab
# Built-in properties of every widget, and the event "added to the scene"
POS, PIVOT, SIZE, VIS, TEXT = 0x80000001, 0x80000002, 0x80000004, 0x80000007, 0x80000008
SCALE, ADDED = 0x80000035, 0x8000003C
# Converters. Their names are in the schema
ADD, SUB, DIVIDE, MAX, CLAMP, FLOOR = '97f3862c', 'd251ac32', 'b52f3dd9', '4815136f', '76af01ea', '55bed03f'
GREATER, EQUAL, ASSIGN = '14cebcc9', '9bd3b2dc', 'c346a1bd'
EVENT_ASSIGN, TO_FALSE, IF_TRUE, IF_FALSE = 'a3de9f56', '130e634e', '0b2ef3a9', 'e6623aa6'
# Value type codes with the matching property type
BOOL, U32, FLOAT, STRING, EVENT = (0x100, 0), (0x800, 2), (0x1000, 3), (0x1700, 4), (None, 9)
X = 2                                              # field of a binding end: 1 whole value, 2 x, 3 y
INPUT, OUTPUT, RESULT, CONSTANT = 0, 1, 2, 3       # accessibility of an own property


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


vanilla = latest({BAR, LIST, PAGE, TIPTEXT, *DONORS})
donor_layouts = phoenix.layout_versions([phoenixread.type_table(vanilla[n]) for n in DONORS])
def load(n): return phoenixread.load(vanilla[n], SCHEMA)
def inst(node): return str(uuid.UUID(bytes_le=node['guid']))
def vec(node, field, fn):
    pe.set_raw(node, field, struct.pack('<3f', *fn(*struct.unpack('<3f', pe.raw_of(node, field)))))
def widget(root, name): return pe.find_named(root, name)[0]
def set_value(node, path, code, value):
    for p in pe.objects(node, 'PropertyValues'):
        if tuple(pf.get(p, 'PropertyIdPath')) == path: pf.set_value(p, 'Value', (code, value)); return
    raise KeyError(path)


class Editor(B.CEditor):
    """Bindings and own properties of one file."""
    def __init__(self, doc, salt):
        # New objects get the same layout as the rest of the file. If a type is missing there, use the layout of a donor file.
        for t, g in donor_layouts.items(): doc.m_guid_of.setdefault(t, g)
        self.salt, self.make = salt, lambda t: pe.new_object(SCHEMA, t, versions=doc.m_guid_of)
        super().__init__(doc.m_root, self.make)

    def data_object(self, instance, via=()):
        # In a list file, mode 3 stands for "each item". The original list already has that data object.
        if instance != 'item': return super().data_object(instance, via)
        return next(i for i, d in enumerate(self._list(B.DATA_OBJECTS)) if B._steps(d) == [(3, None)])

    def uid(self, name): return pe.unique_id(0x10000000, self.salt, name)

    def prop(self, name, kind, value=None, access=RESULT):
        """Declares an own property and returns its binding end."""
        code, ptype = kind
        p = self.make(pe.objects(load(TAB).m_root, 'CustomProperties')[0]['schema_type'])
        pe.set_name(p, name); pe.set_field(p, 'UniqueId', self.uid(name)); pe.set_field(p, 'PropertyType', ptype)
        pe.set_field(p, 'PropertyAccessibility', access)
        if code is None: pe.set_raw(p, 'DefaultValue', b'\0\0')      # event, has no value
        else: pf.set_value(p, 'DefaultValue', (code, value))
        if pe.has_field(p, 'PropertyNameCrc'): pe.set_field(p, 'PropertyNameCrc', zlib.crc32(name.encode()))
        field = B.list_name(self.m_root, B.CUSTOM_PROPERTIES)
        pe.set_objects(self.m_root, field, [*pe.objects(self.m_root, field), p])
        return at(None, self.uid(name))

    def const(self, value, kind=FLOAT):
        name = f'Tabs_Const_{"i" if kind is U32 else "b" if kind is BOOL else ""}{value:g}'
        if not any(pe.object_name(p) == name for p in B.custom_properties(self.m_root)): self.prop(name, kind, value, CONSTANT)
        return at(None, self.uid(name))


def at(instance, *ids, field=1): return B.SEndSpec('path', instance, ids, field)

def copy_of(source, new):
    """Copy of an original file. Every inner object needs an own identifier as well: the game keeps them for all
    files together and waits forever while loading if two files carry the same one."""
    doc = load(source); old = [n['guid'] for n in pe.walk(doc.m_root) if n.get('guid')]
    doc.m_root = pe.clone_object(doc.m_root, salt=new); old.append(doc.m_root['guid'])
    doc.m_root['guid'] = uuid.UUID(new).bytes_le
    return doc, old

files = []                                         # (name, document, source, identifiers that must be gone)

# 1. Arrow: copy of the page button, half as high, without its link to the data object of the game.
arrow, old = copy_of(PAGE, ARROW); files.append((ARROW, arrow, PAGE, old))
ed = Editor(arrow, ARROW)
for b in [b for b in B.read(arrow.m_root).bindings if any(e.ids[:1] == [DATA_OBJECT] for e in (*b.sources, *b.targets))]:
    ed.remove(b.node)
for o in pe.objects(arrow.m_root, 'WidgetInstances'):
    if pe.object_name(o) == 'Icon': vec(o, 'Position', lambda x, y, z: (x, 7.0, z))
    else: vec(o, 'Scale', lambda x, y, z: (x, y / 2, z))

# 2. Tab: takes the width of a closed tab from the list. The open tab keeps the original width.
tab, old = copy_of(TAB, NEW_TAB); files.append((NEW_TAB, tab, TAB, old))
root = tab.m_root; ed = Editor(tab, NEW_TAB); selected = at(None, DATA_OBJECT, IS_SELECTED)
closed_width = ed.prop('ClosedWidth', FLOAT, OPEN, INPUT)
width = ed.prop('TabWidth', FLOAT, OPEN, OUTPUT)
ed.prop('IsHoverOwner', BOOL, False, INPUT)
unscaled = ed.prop('ContentScale', FLOAT, 1.0)
ed.add([ed.const(OPEN), selected], [width], IF_TRUE)
ed.add([closed_width, selected], [width], IF_FALSE)
# The original forces every tab to 128 x 38 (ForceReferenceSize). Keep that and set the width, as 7bacadc0 does.
# Letting the list measure the tab does not work: hidden parts count as well, for example the picture of the open tab.
ed.add([width], [at(None, SIZE, field=X)])
# A set size squeezes everything inside. Right for the background and the click area, icon and name are stretched back.
ed.add([ed.const(OPEN), width], [unscaled], DIVIDE)
ed.add([unscaled], [at(inst(widget(root, 'ConstructionBar_IconText')), SCALE, field=X)])
# The game shows the name of a tab beside the mouse pointer. The tooltip of the bar replaces that one.
for b in [b for b in B.read(root).bindings if any(e.ids[:1] == [INFOTIP] for e in b.targets)]: ed.remove(b.node)

# 3. List: works out the width of the closed tabs and reports the hovered tab.
tabs_file, old = copy_of(LIST, NEW_LIST); files.append((NEW_LIST, tabs_file, LIST, old))
item = pe.objects(tabs_file.m_root, 'WidgetInstances')[0]; pe.set_ref(item, 'Template', 'da06bd6e', NEW_TAB)
ed = Editor(tabs_file, NEW_LIST); tab_id = lambda n: pe.unique_id(0x10000000, NEW_TAB, n)
each = lambda *ids, field=1: at('item', *ids, field=field)
others, divisor = ed.prop('OtherTabs', FLOAT, 0.0), ed.prop('Divisor', FLOAT, 1.0)
share, limited, closed = ed.prop('Share', FLOAT, OPEN), ed.prop('Limited', FLOAT, OPEN), ed.prop('ClosedWidth', FLOAT, OPEN)
ed.add([at(None, TOTAL), ed.const(1.0)], [others], SUB)
ed.add([others, ed.const(1.0)], [divisor], MAX)                      # never divide by zero
ed.add([ed.const(FREE - OPEN), divisor], [share], DIVIDE)
ed.add([share, ed.const(SMALLEST), ed.const(OPEN)], [limited], CLAMP)
ed.add([limited], [closed], FLOOR)
ed.add([closed], [each(tab_id('ClosedWidth'))])
# Tooltip data. It is latched when the mouse enters a tab, so it does not depend on the order of the tabs.
hover_name, hover_x = ed.prop('HoverName', STRING, '', OUTPUT), ed.prop('HoverX', FLOAT, 0.0)
hover_width, hover_half = ed.prop('HoverWidth', FLOAT, OPEN), ed.prop('HoverHalf', FLOAT, OPEN / 2)
hover_center = ed.prop('HoverCenter', FLOAT, 0.0, OUTPUT)
hovering, hover_end = ed.prop('IsHovering', BOOL, False, OUTPUT), ed.prop('HoverEnd', EVENT, None, INPUT)
ed.add([each(DATA_OBJECT, NAME), each(ON_ENTER)], [hover_name], EVENT_ASSIGN)
ed.add([each(POS, field=X), each(ON_ENTER)], [hover_x], EVENT_ASSIGN)
ed.add([each(tab_id('TabWidth')), each(ON_ENTER)], [hover_width], EVENT_ASSIGN)
ed.add([ed.const(True, BOOL), each(ON_ENTER)], [hovering], EVENT_ASSIGN)
ed.add([hover_width, ed.const(2.0)], [hover_half], DIVIDE)
ed.add([hover_x, hover_half], [hover_center], ADD)
# The next tab may report "enter" before this one reports "leave". Only the tab that was entered last may end it.
ed.add([hover_x, each(POS, field=X)], [each(tab_id('IsHoverOwner'))], EQUAL)
ed.add([each(ON_LEAVE), each(tab_id('IsHoverOwner'))], [hover_end], IF_TRUE)
ed.add([each(ON_RELEASE)], [hover_end])
# Another tab opens, also by shortcut: the tabs change their widths and the remembered place is no longer right.
ed.add([each(DATA_OBJECT, IS_SELECTED)], [hover_end], pe.VALUE_CHANGE)
ed.add([hover_end], [hovering], TO_FALSE)

# 4. Construction menu: use the new list, scroll only if the smallest tabs do not fit, two arrows and the tooltip.
bar = load(BAR); files.append((BAR, bar, BAR, [])); root = bar.m_root; ed = Editor(bar, ARROW)
tabs = widget(root, 'ConstrBarTabList'); T = inst(tabs); list_id = lambda n: pe.unique_id(0x10000000, NEW_LIST, n)
pe.set_ref(tabs, 'Template', 'da06bd6e', NEW_LIST)
set_value(tabs, (COUNT,), U32[0], FIT); set_value(tabs, (REPOSITION,), BOOL[0], True)

def add_arrow(side, x):
    node = pe.clone_object(widget(root, f'ConstrBarPageButton{side}'), salt=ARROW + side)
    pe.set_name(node, f'ConstrTabScroll{side}')
    pe.set_ref(node, 'Template', 'da06bd6e', ARROW)
    pe.set_raw(node, 'Position', struct.pack('<3f', x, Y, 0.0))
    # Tutorial marker and effect of the template belong to the page button, not to the arrow.
    keep = [c for c in pe.objects(node, 'Components') if pe.object_name(c) == 'ReleaseSound']
    sound = pe.u32_of(keep[0], 'UniqueId'); gone = [pe.u32_of(c, 'UniqueId') for c in pe.objects(node, 'Components') if c is not keep[0]]
    pe.set_objects(node, 'Components', keep); pe.set_objects(node, 'Effects', [])
    pe.set_objects(node, 'PropertyValues', [p for p in pe.objects(node, 'PropertyValues') if pf.get(p, 'PropertyIdPath')[0] not in gone])
    lst = pe.get_entry(root, 'WidgetInstances')
    pe.insert_object(lst, node, next(i for i, o in enumerate(lst['objs']) if o is tabs) + 1)
    return inst(node), sound

margin = CENTER - (OPEN + (SCROLLED - 1) * SMALLEST) / 2             # 61 on each side, the arrow is 28 wide
left, lsound = add_arrow('Left', margin - 4 - 28)
right, rsound = add_arrow('Right', 2 * CENTER - margin + 4)
lst = lambda i: at(T, i)
previous, following, last = (ed.prop(f'TabScroll_{n}', U32, 0) for n in ('Previous', 'Next', 'Last'))
many, visible, reset = ed.prop('TabScroll_Needed', BOOL, False), ed.prop('TabScroll_Visible', U32, FIT), ed.prop('TabScroll_Reset', EVENT)
num = lambda v: ed.const(v, U32)
ed.add([lst(TOTAL), num(FIT)], [many], GREATER)
ed.add([num(SCROLLED), many], [visible], IF_TRUE)
ed.add([num(FIT), many], [visible], IF_FALSE)
ed.add([visible], [lst(COUNT)])
ed.add([lst(FIRST), num(1)], [previous], SUB)
ed.add([lst(FIRST), num(1)], [following], ADD)
ed.add([lst(FIRST), visible], [last], ADD)
ed.add([previous, at(left, ON_RELEASE)], [lst(FIRST)], EVENT_ASSIGN)
ed.add([following, at(right, ON_RELEASE)], [lst(FIRST)], EVENT_ASSIGN)
# Other view, other number of tabs: start at the front again, otherwise the bar would stay empty. Pattern from 04d87e31.
ed.add([lst(TOTAL)], [reset], pe.VALUE_CHANGE)
ed.add([num(0), reset], [lst(FIRST)], EVENT_ASSIGN)
# Show an arrow only if there is more in its direction, so never while all tabs fit.
ed.add([lst(FIRST), num(0)], [at(left, VIS)], GREATER)
ed.add([lst(TOTAL), last], [at(right, VIS)], GREATER)
for g, sound in ((left, lsound), (right, rsound)): ed.add([at(g, ON_RELEASE)], [at(g, sound, PLAY)])

# Tooltip: the background every normal tooltip of the game uses, with the text style and colour of tooltip headings.
# It is not part of the tab, where it would count towards the tab's width.
def add_tip(source, widget_name, name, y):
    donor = load(source); node = pe.clone_object(widget(donor.m_root, widget_name), salt=ARROW + name); pe.adopt(bar, donor, node)
    pe.set_name(node, name); pe.set_raw(node, 'Position', struct.pack('<3f', CENTER, y, 0.0)); pe.set_field(node, 'Visible', False)
    pe.set_field(node, 'ZIndex', 100)
    pe.insert_object(pe.get_entry(root, 'WidgetInstances'), node)
    return node
back = add_tip(TOOLTIP, 'InfoTipTemplate', 'ConstrTabTip_Back', TIP_BOTTOM - TIP_HEIGHT)
label = add_tip(NAMETIP, 'Label_Autosize', 'ConstrTabTip_Name', TIP_BOTTOM - (TIP_HEIGHT + TIP_TEXT) / 2)
set_value(back, (TIP_H,), FLOAT[0], TIP_HEIGHT)
palette, entry, rgb = pf.color_of(widget(load(TIPTEXT).m_root, 'Textfield')); pf.set_color(label, 'ColorTint', rgb, palette, entry)
tip_x, tip_width = ed.prop('TabTip_X', FLOAT, CENTER), ed.prop('TabTip_Width', FLOAT, OPEN)
tip_half, tip_left = ed.prop('TabTip_Half', FLOAT, OPEN / 2), ed.prop('TabTip_Left', FLOAT, CENTER)
shown = lst(list_id('IsHovering'))
ed.add([at(T, POS, field=X), lst(list_id('HoverCenter'))], [tip_x], ADD)
ed.add([lst(list_id('HoverName'))], [at(inst(label), TEXT)])
ed.add([at(inst(label), SIZE, field=X), ed.const(2.0)], [at(inst(label), PIVOT, field=X)], DIVIDE)
ed.add([at(inst(label), SIZE, field=X), ed.const(TIP_PADDING)], [tip_width], ADD)
ed.add([tip_width], [at(inst(back), TIP_W)])
ed.add([tip_width, ed.const(2.0)], [tip_half], DIVIDE)
ed.add([tip_x, tip_half], [tip_left], SUB)                           # the background starts at its left edge
ed.add([tip_left], [at(inst(back), POS, field=X)])
ed.add([tip_x], [at(inst(label), POS, field=X)])
for n in (inst(back), inst(label)): ed.add([shown], [at(n, VIS)])
# The tabs move without the mouse leaving them, or the menu opens again: no old tooltip.
ed.add([lst(FIRST)], [lst(list_id('HoverEnd'))], pe.VALUE_CHANGE)
ed.add([lst(TOTAL)], [lst(list_id('HoverEnd'))], pe.VALUE_CHANGE)
ed.add([at(None, ADDED)], [lst(list_id('HoverEnd'))])

# 5. Check and write.
gen = OUT / FOLDER; gen.mkdir(parents=True, exist_ok=True)
for name, doc, src, old in files:
    data = phoenixwrite.save(doc); again = phoenixread.load(data, SCHEMA)
    assert phoenixwrite.save(again) == data, 'not stable'
    assert not any(g in data for g in old), 'identifier of the template left'
    new = innerrefs.introduced(innerrefs.check(again.m_root), innerrefs.check(load(src).m_root))
    (gen / name).write_bytes(data); print(name, len(vanilla[src]), '->', len(data), 'new inner errors:', new)
