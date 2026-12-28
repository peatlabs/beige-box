#!/usr/bin/env python3
"""Makes Beige Box's theme for the Appearance Manager of Mac OS 8.5 to 9.2.

    python3 make_appearance.py "Beige Box.rsrc"

Mac OS 8.5 to 9 can still draw everything with a theme, as Copland was to do, though Apple
only shipped its own look, Apple platinum. A theme is the resource fork of a file of type
'thme' in System Folder:Appearance:Theme Files. The colors and most pictures are those of
the Kaleidoscope scheme in make_theme.py, all drawn here. Needs Pillow.

The resources, as worked out by the Mac Themes Project (macthemes.sourceforge.net):

    pxm#    pictures of one size, with masks, that are repeated to fill a place
    layo    what to draw where for a window, control or menu, and in which state. Some
            have numbers the system knows, like 405 for a vertical scroll bar
    frme    lines around a rectangle
    plut    lists of colors: 386 has the system's, 387 our own
    clr#    text colors
    tinf    sizes
    tdat    a list of the resources above

If one the system asks for is missing, the program that asked quits.
"""

import math
import struct
import sys

from PIL import Image

import make_theme as scheme
from make_theme import (BLUE, BLUE_DARK, CLOSE, COLLAPSE, EDGE, EDGE_INACTIVE, LINE, TEXT, TEXT_INACTIVE,
                        TITLE, TITLE_INACTIVE, TRACK, WHITE, WINDOW, ZOOM, Canvas, chevron, light)

resources = {}
listed = []                     # For tdat

TOP, LEFT, BOTTOM, RIGHT = -1, -2, -3, -4       # The sides of the place to draw in

# What a layout item does (the numbers of scheme2theme and the Mac Themes Project)
TITLE_BAR, CLOSE_BOX, ZOOM_BOX, DRAG, GROW_BOX, COLLAPSE_BOX = 1, 4, 8, 0x20, 0x40, 0x80
VISIBLE, CONTENT, PANE = 0x100, 0x200, 0x20000000
GROW_RIGHT, GROW_LEFT = GROW_BOX | 0x1000, GROW_BOX | 0x2000

# States: a layout item is drawn if all bits of the first number are set, and none of the second
INACTIVE, PRESSED = 1, 0x20
COLLAPSED = 0x100
BUTTON_STATES = ((INACTIVE, 0), (0, INACTIVE | PRESSED), (PRESSED, INACTIVE))      # As in the scheme


def store(kind, rid, data, listing=True):
    if (kind, rid) in resources:
        raise ValueError('%s %d is there already' % (kind, rid))
    resources[kind, rid] = data
    if listing:
        listed.append((kind, rid))


# --- Colors ----------------------------------------------------------------

own_colors = []


def color(rgb):
    """The number of one of our own colors, for a layout."""
    if rgb not in own_colors:
        own_colors.append(rgb)
    return -1 - own_colors.index(rgb)


def gray(value):
    return (value, value, value)


def brushes(colors):
    return (struct.pack('>IHH', 8, 42, len(colors)) +
            b''.join(struct.pack('>4H', 0, *(v * 257 for v in rgb)) for rgb in colors))


FOCUS_RING = 19                 # The system's color for it


def system_colors():
    ring = (0x99, 0xbd, 0xff)
    # Backgrounds of dialogs, alerts and tool windows; lists; drag highlight; windows;
    # scroll bar edges; focus; pop-up arrows; placards; button and bevel shades
    store('plut', 386, brushes(
        [WINDOW] * 8 + [(244, 247, 252), WHITE, WHITE, gray(238), gray(49), ring, WINDOW, WINDOW] +
        [gray(123)] * 2 + [ring, gray(156), gray(136), gray(156), gray(173), gray(0), WINDOW, WINDOW] +
        [gray(v) for v in (140, 189, 238, 238, 156, 198, 127, 140, 189, 176, 247, 247, 140, 66, 156, 156,
                           69, 115, 66, 189, 156, 238)]))
    dark, off, body = gray(0), gray(140), gray(30)
    pale, blueish = gray(160), (0x51, 0x56, 0x5d)
    text = ([dark, off] * 5 + [WHITE, body, pale] * 2 + [WHITE, dark, off, WHITE, gray(25), dark] +
            [dark, blueish] * 4 + [body, body, gray(138), dark, WHITE, off, dark, off] +
            [body] * 3 + [pale, pale, WHITE, WHITE, pale, dark, dark])
    store('clr#', 384, struct.pack('>I', 46) + b''.join(struct.pack('>3H', *(v * 257 for v in c)) for c in text))


# --- Pictures --------------------------------------------------------------

next_picture = [2000]


def pictures(rid, images, one_mask=True):
    """images must have the same size. With one mask, it's that of the first."""
    images = [i.image if isinstance(i, Canvas) else i for i in images]
    w, h = images[0].size
    row = (w + 1) // 2 * 2
    sheet = Image.new('RGBA', (w, h * len(images)))
    for i, image in enumerate(images):
        if image.size != (w, h):
            raise ValueError('%d: different sizes' % rid)
        sheet.paste(image, (0, i * h))
    pixels = [p[:3] if p[3] >= 128 else WHITE for p in zip(*[iter(sheet.tobytes())] * 4)]
    colors = sorted(set(pixels) | {WHITE, (0, 0, 0)}, reverse=True)
    if len(colors) > 256:
        raise ValueError('%d: too many colors' % rid)
    index = {c: i for i, c in enumerate(colors)}
    data = b''.join(bytes(index[p] for p in pixels[y:y + w]).ljust(row, b'\0') for y in range(0, len(pixels), w))
    masks = b''.join(scheme.bitmap(i, lambda p: p[3] >= 128)[1] for i in (images[:1] if one_mask else images))
    store('clut', rid, scheme.color_table(colors))
    store('pxm#', rid, struct.pack('>2H4h2HI2H', 1, one_mask, 0, 0, h, w, 8, 8, 0, rid, len(images)) + masks + data)
    return rid


def new_pictures(images):
    """Pictures only we use."""
    next_picture[0] += 1
    return pictures(next_picture[0], images, False)


def turned(image):
    return (image.image if isinstance(image, Canvas) else image).transpose(Image.TRANSPOSE)


def mirrored(image):
    return image.transpose(Image.FLIP_LEFT_RIGHT)


def upside_down(image):
    return image.transpose(Image.FLIP_TOP_BOTTOM)


def plain(w, h, rgb):
    return Canvas(w, h, (*rgb, 255))


# --- Layouts ---------------------------------------------------------------

class Layout:
    def __init__(self, rid):
        self.rid, self.places, self.items = rid, [], []

    def place(self, *numbers):
        if numbers not in self.places:
            self.places.append(numbers)
        return self.places.index(numbers) + 1

    def at(self, side, offset=0):
        return self.place(0, offset, side, 0, 0, 0) if offset else side

    def variable(self, side, number):
        """One the system fills in, like where the thumb of a scroll bar is."""
        return self.place(1, number, side, 0, 0, 0)

    def middle(self, a, b):
        return self.place(2, 0, a, 0, 0, b)

    def limited(self, side, offset, limit, number=False):
        """Not past the limit."""
        return self.place(int(number), offset, side, 1, 0, limit)

    def item(self, box, kind, rid, align, image, does, shown, hidden):
        top, left, bottom, right = box
        self.items.append(struct.pack('>3I4hi4s3h6x', shown, hidden, does, top, left, bottom, right, 0,
                                      kind, rid, align, image))

    def picture(self, box, rid, image=0, does=VISIBLE, shown=0, hidden=0, align=1):
        self.item(box, b'pxm#', rid, align, image, does, shown, hidden)

    def fill(self, box, rgb, does=VISIBLE, shown=0, hidden=0):
        self.item(box, b'plut', color(rgb), 1, 0, does, shown, hidden)

    def nothing(self, box, does, shown=0, hidden=0):
        """Not drawn: a place for text, contents or clicks."""
        self.item(box, b'NULL', 0, 1, 0, does, shown, hidden)

    def stretched(self, box, images, states, corner, does=VISIBLE, middle=True):
        """Draws a small picture at any size: the corners as they are, the sides repeated and
        the middle in one color. A picture for each state."""
        images = [i.image if isinstance(i, Canvas) else i for i in images]
        tiles = new_pictures([t for i in images for t in self.tiles(i, corner)])
        top, left, bottom, right = box
        ys = (top, self.at(top, corner), self.at(bottom, -corner), bottom)
        xs = (left, self.at(left, corner), self.at(right, -corner), right)
        for n, (image, (shown, hidden)) in enumerate(zip(images, states)):
            if middle:
                self.fill((ys[1], xs[1], ys[2], xs[2]), image.getpixel((image.width // 2, image.height // 2))[:3],
                          does, shown, hidden)
            for k, (row, column) in enumerate(self.PARTS):
                self.picture((ys[row], xs[column], ys[row + 1], xs[column + 1]), tiles, n * 8 + k, does, shown,
                             hidden, 1 + (column == 2) + 2 * (row == 2))

    PARTS = ((0, 1), (1, 0), (1, 2), (2, 1), (0, 0), (0, 2), (2, 0), (2, 2))

    def tiles(self, image, size):
        w, h = image.size
        xs = ((0, size), (w // 2, w // 2 + 1), (w - size, w))
        ys = ((0, size), (h // 2, h // 2 + 1), (h - size, h))
        for row, column in self.PARTS:
            (x0, x1), (y0, y1) = xs[column], ys[row]
            part = image.crop((x0, y0, x1, y1))
            tile = Image.new('RGBA', (size, size))
            for y in range(0, size, part.height):
                for x in range(0, size, part.width):
                    tile.paste(part, (x, y))
            yield tile

    def save(self):
        store('layo', self.rid, bytes(6) + struct.pack('>H', len(self.places)) +
              b''.join(struct.pack('>6hi', *p, 0) for p in self.places) +
              struct.pack('>H', len(self.items)) + b''.join(self.items), False)


ALL = (TOP, LEFT, BOTTOM, RIGHT)


def right_to_left(source, rid):
    """The same control the other way around, for Hebrew and Arabic."""
    data = resources['layo', source]
    count, = struct.unpack_from('>H', data, 6)
    out = bytearray(data)
    other = {LEFT: RIGHT, RIGHT: LEFT}
    across = set()
    for at in range(10 + 16 * count, len(data), 40):
        top, left, bottom, right = struct.unpack_from('>4h', data, at + 12)
        align, = struct.unpack_from('>h', data, at + 30)
        across |= {left, right}
        struct.pack_into('>4h', out, at + 12, top, other.get(right, right), bottom, other.get(left, left))
        struct.pack_into('>h', out, at + 30, {1: 2, 2: 1, 3: 4, 4: 3}[align])
    waiting, done = [p for p in across if p > 0], set()
    while waiting:
        place = waiting.pop()
        if place in done:
            continue
        done.add(place)
        at = 8 + 16 * (place - 1)
        kind, offset, side, limit, offset2, side2 = struct.unpack_from('>6h', data, at)
        waiting += [p for p in (side, side2) if p > 0]
        struct.pack_into('>6h', out, at, kind, -offset, other.get(side, side), limit, -offset2, other.get(side2, side2))
    store('layo', rid, bytes(out), False)


# --- Windows ---------------------------------------------------------------

def window(rid, active, bar, cell, top, lights, boxes, off, text, radius):
    """A window with a title bar: 'bar' high, buttons of 'cell' points at 'lights'."""
    edge, title = (EDGE, TITLE) if active else (EDGE_INACTIVE, TITLE_INACTIVE)
    c = Canvas(48, 60)
    c.rounded(0, 0, 48, 60, radius, edge, (True, True, False, False))
    c.rounded(1, 1, 47, 60, radius - 1, title, (True, True, False, False))
    c.rect(1, bar - 1, 47, bar, (*LINE, 255))
    middle = Image.new('RGBA', (16, bar))
    for x in range(16):
        middle.paste(c.image.crop((24, 0, 25, bar)), (x, 0))
    parts = new_pictures([c.image.crop((0, 0, 16, bar)), c.image.crop((32, 0, 48, bar)), middle])

    y = Layout(rid)
    a = y.at
    above, bar_does = a(TOP, -bar), VISIBLE | TITLE_BAR | DRAG
    y.picture((above, a(LEFT, 9), TOP, a(RIGHT, -9)), parts, 2, bar_does)
    y.picture((above, a(LEFT, -1), TOP, a(LEFT, 9)), parts, 0, bar_does)
    y.picture((above, a(RIGHT, -9), TOP, a(RIGHT, 1)), parts, 1, bar_does, align=1)
    y.fill((TOP, a(LEFT, -1), BOTTOM, LEFT), edge, VISIBLE | DRAG, 0, COLLAPSED)
    y.fill((TOP, RIGHT, BOTTOM, a(RIGHT, 1)), edge, VISIBLE | DRAG, 0, COLLAPSED)
    y.fill((BOTTOM, a(LEFT, -1), a(BOTTOM, 1), a(RIGHT, 1)), edge, VISIBLE | DRAG, 0, COLLAPSED)
    y.fill((a(TOP, -1), a(LEFT, -1), TOP, a(RIGHT, 1)), edge, VISIBLE | DRAG, COLLAPSED)
    t0, t1 = a(TOP, -top), a(TOP, cell - top)
    # The zoom box has pictures for both ways, across and down
    for x, box, does, kinds in ((lights[0], boxes[0], CLOSE_BOX, ((0x20, 0),)),
                                (lights[1], boxes[1], COLLAPSE_BOX, ((0x40, 0),)),
                                (lights[2], boxes[2], ZOOM_BOX, ((0x10, 4), (8, 2), (0x18, 0)))):
        for shown, image in kinds:
            place = (t0, a(LEFT, x), t1, a(LEFT, x + cell))
            if active:
                y.picture(place, box, image, VISIBLE | TITLE_BAR | does, shown)
            else:
                y.picture(place, off, 0, bar_does, shown)
    y.picture((a(BOTTOM, -15), a(RIGHT, -15), BOTTOM, RIGHT), GROW if active else GROW_OFF, 0,
              VISIBLE | GROW_RIGHT, 1, 2 | COLLAPSED)
    center = y.middle(RIGHT, LEFT)
    y.nothing((above, y.limited(center, -2, a(LEFT, text), True), TOP, y.limited(center, 2, a(RIGHT, -12), True)),
              VISIBLE | TITLE_BAR | 2 | DRAG)
    y.nothing(ALL, VISIBLE | CONTENT, 0, COLLAPSED)
    y.save()


def dialog(rid, active, movable):
    border = 3
    top = 22 + border if movable else border
    c = Canvas(48, 60).framed(0, 0, 48, 60, 8 if movable else 3, EDGE if active else EDGE_INACTIVE, WINDOW)
    height = 26

    def part(x0, y0, x1, y1):
        whole = Image.new('RGBA', (16, height))
        piece = c.image.crop((x0, y0, x1, y1))
        for x in range(0, 16, piece.width):
            whole.paste(piece, (x, 0))
        return whole
    parts = new_pictures([part(0, 0, 16, top), part(32, 0, 48, top), part(24, 0, 25, top),
                          part(0, 57, 16, 60), part(32, 57, 48, 60), part(24, 57, 25, 60)])
    edge = EDGE if active else EDGE_INACTIVE
    y = Layout(rid)
    a = y.at
    above, below = a(TOP, -top), a(BOTTOM, border)
    bar, side = VISIBLE | DRAG | (TITLE_BAR if movable else 0), VISIBLE | DRAG
    y.picture((above, a(LEFT, 8), TOP, a(RIGHT, -8)), parts, 2, bar)
    y.picture((above, a(LEFT, -border), TOP, a(LEFT, 8)), parts, 0, bar)
    y.picture((above, a(RIGHT, -13), TOP, a(RIGHT, border)), parts, 1, bar)
    y.fill((TOP, a(LEFT, -3), BOTTOM, a(LEFT, -2)), edge, side)
    y.fill((TOP, a(LEFT, -2), BOTTOM, LEFT), WINDOW, side)
    y.fill((TOP, RIGHT, BOTTOM, a(RIGHT, 2)), WINDOW, side)
    y.fill((TOP, a(RIGHT, 2), BOTTOM, a(RIGHT, 3)), edge, side)
    y.picture((BOTTOM, a(LEFT, 8), below, a(RIGHT, -8)), parts, 5, side)
    y.picture((BOTTOM, a(LEFT, -border), below, a(LEFT, 8)), parts, 3, side)
    y.picture((BOTTOM, a(RIGHT, -13), below, a(RIGHT, border)), parts, 4, side)
    if movable:
        center = y.middle(RIGHT, LEFT)
        y.nothing((above, y.limited(center, -2, a(LEFT, 6), True), TOP, y.limited(center, 2, a(RIGHT, -6), True)),
                  VISIBLE | TITLE_BAR | 2 | DRAG)
    y.nothing(ALL, VISIBLE | CONTENT, 0, COLLAPSED)
    y.save()


def side_window(rid, active):
    """A tool window with its title bar at the left."""
    edge, title = (EDGE, TITLE) if active else (EDGE_INACTIVE, TITLE_INACTIVE)
    y = Layout(rid)
    a = y.at
    side = VISIBLE | DRAG
    y.fill((TOP, a(LEFT, -16), BOTTOM, LEFT), title, side | TITLE_BAR)
    for box in ((a(TOP, -1), a(LEFT, -16), TOP, a(RIGHT, 1)), (BOTTOM, a(LEFT, -16), a(BOTTOM, 1), a(RIGHT, 1)),
                (TOP, a(LEFT, -17), BOTTOM, a(LEFT, -16)), (TOP, RIGHT, BOTTOM, a(RIGHT, 1))):
        y.fill(box, edge, side)
    y.fill((TOP, a(LEFT, -1), BOTTOM, LEFT), LINE, side)
    for top, box, does, kinds in ((4, 201, CLOSE_BOX, ((0x20, 0),)), (18, 211, COLLAPSE_BOX, ((0x40, 0),)),
                                  (32, 221, ZOOM_BOX, ((0x10, 4), (8, 2), (0x18, 0)))):
        for shown, image in kinds:
            place = (a(TOP, top), a(LEFT, -14), a(TOP, top + 11), a(LEFT, -3))
            if active:
                y.picture(place, box, image, VISIBLE | TITLE_BAR | does, shown)
            else:
                y.picture(place, SMALL_OFF, 0, side | TITLE_BAR, shown)
    y.picture((a(BOTTOM, -15), a(RIGHT, -15), BOTTOM, RIGHT), GROW if active else GROW_OFF, 0,
              VISIBLE | GROW_RIGHT, 1, 2 | COLLAPSED)
    y.nothing(ALL, VISIBLE | CONTENT | PANE, 0, COLLAPSED)
    y.save()


def popup_window(rid, active):
    """A Finder window with a tab, at the bottom of the screen."""
    edge, title = (EDGE, TITLE) if active else (EDGE_INACTIVE, TITLE_INACTIVE)
    y = Layout(rid)
    a = y.at
    side = VISIBLE | DRAG
    above, foot, left, right = a(TOP, -24), a(TOP, -4), y.variable(LEFT, 5), y.variable(LEFT, 6)
    inside = (a(left, 1), a(right, -1))
    y.fill((above, left, foot, right), edge, side | TITLE_BAR)
    y.fill((a(above, 1), inside[0], foot, inside[1]), title, side | TITLE_BAR)
    y.fill((foot, a(LEFT, -1), TOP, a(RIGHT, 1)), edge, side)
    y.fill((a(foot, 1), LEFT, TOP, RIGHT), title, side)
    y.fill((foot, inside[0], a(foot, 1), inside[1]), title, side)
    y.fill((TOP, a(LEFT, -1), BOTTOM, LEFT), edge, side)
    y.fill((TOP, RIGHT, BOTTOM, a(RIGHT, 1)), edge, side)
    if active:
        y.picture((TOP, LEFT, a(TOP, 15), a(LEFT, 15)), 459, 0, VISIBLE | GROW_LEFT | 0x400, 1)
        y.picture((TOP, a(RIGHT, -16), a(TOP, 16), RIGHT), 458, 0, VISIBLE | GROW_RIGHT | 0x400, 1)
    y.nothing(ALL, VISIBLE | CONTENT | PANE)
    y.nothing((a(above, 3), a(left, 8), a(foot, 1), a(right, -8)), VISIBLE | TITLE_BAR | 2 | DRAG)
    y.save()


GROW, GROW_OFF, BOX_OFF, SMALL_OFF = 460, 461, 230, 231         # 460 and 461 are replaced below


def windows():
    global GROW, GROW_OFF
    for cell, size, first, off in ((15, 12, 200, BOX_OFF), (11, 9, 201, SMALL_OFF)):
        for kind, rid, count in ((CLOSE, first, 1), (COLLAPSE, first + 10, 1 if first == 200 else 2),
                                 (ZOOM, first + 20, 3)):
            pictures(rid, [light(kind, cell, cell, size, state) for _ in range(count) for state in ('active', 'pressed')])
        pictures(off, [light(CLOSE, cell, cell, size, 'inactive', TITLE_INACTIVE)])
    corner = plain(15, 15, TRACK)
    for i in (4, 8):
        corner.line([(11 - i, 12), (12, 11 - i)], 1, gray(150))
    GROW, GROW_OFF = new_pictures([corner]), new_pictures([plain(15, 15, TITLE_INACTIVE)])

    for i, active in enumerate((True, False)):
        window(128 + i, active, 22, 15, 19, (6, 26, 46), (200, 210, 220), BOX_OFF, 66, 8)
        window(136 + i, active, 16, 11, 14, (5, 19, 33), (201, 211, 221), SMALL_OFF, 48, 5)
        side_window(138 + i, active)
        popup_window(140 + i, active)
        dialog(130 + i, active, False)
        dialog(132 + i, active, False)
        dialog(134 + i, active, True)
        dialog(142 + i, active, True)


# --- Menus -----------------------------------------------------------------

def menus(art):
    y = Layout(256)                                             # The menu bar
    y.stretched(ALL, [art[-12240]], [(0, 0)], 5)
    y.save()
    for rid, picture in ((257, -12237), (258, -12234), (259, -12234)):
        y = Layout(rid)
        y.stretched(ALL, [art[picture]], [(0, 0)], 7)
        y.save()

    states = ((0, 0x22), (2, 0x20), (0x22, 0))
    y = Layout(260)                                             # A title
    y.stretched((TOP, y.at(LEFT, -1), BOTTOM, RIGHT), [art[-12240], art[-12239], art[-12238]], states, 5,
                VISIBLE | GROW_BOX)
    y.nothing((TOP, y.at(LEFT, 6), BOTTOM, y.at(RIGHT, -6)), VISIBLE | CONTENT | GROW_BOX)
    y.save()

    y = Layout(261)                                             # An item
    y.stretched(ALL, [art[-12236]], [(PRESSED, 0)], 7)
    y.nothing(ALL, VISIBLE)
    y.save()

    y = Layout(262)                                             # The handle of the program menu
    handle = new_pictures([art[-12231], art[-12230], art[-12229]])
    for i, (shown, hidden) in enumerate(states):
        y.picture((y.at(BOTTOM, -20), LEFT, BOTTOM, y.at(LEFT, 6)), handle, i, VISIBLE, shown, hidden, 3)
    y.save()

    y = Layout(263)                                             # A line between items
    middle = y.middle(TOP, BOTTOM)
    y.fill((middle, LEFT, y.at(middle, 1), RIGHT), LINE)
    y.save()


# --- Tabs ------------------------------------------------------------------

def tabs(art):
    y = Layout(300)
    y.stretched(ALL, [art[-9978], art[-9977]], ((2, 0), (0, 2)), 8, VISIBLE | CONTENT | PANE)
    y.save()
    # In front, in front but off, behind, behind but off, pressed
    states = ((1, 0x22), (3, 0x20), (0, 0x23), (2, 0x21), (PRESSED, 3))
    order = (4, 3, 1, 0, 2)
    for base, small in ((-9984, 0), (-9976, 5)):
        up = [art[base + i] for i in order]
        down = [upside_down(i) for i in up]
        for rid, images in ((310, up), (320, down), (330, [turned(i) for i in up]), (340, [turned(i) for i in down])):
            y = Layout(rid + small)
            a = y.at
            # The one in front reaches over the edge of the pane; the others stop short of it
            front, behind = {310: ((TOP, LEFT, a(BOTTOM, 1), RIGHT), (TOP, LEFT, a(BOTTOM, -3), RIGHT)),
                             320: ((a(TOP, -1), LEFT, BOTTOM, RIGHT), (a(TOP, 3), LEFT, BOTTOM, RIGHT)),
                             330: ((TOP, LEFT, BOTTOM, a(RIGHT, 1)), (TOP, LEFT, BOTTOM, a(RIGHT, -3))),
                             340: ((TOP, a(LEFT, -1), BOTTOM, RIGHT), (TOP, a(LEFT, 3), BOTTOM, RIGHT))}[rid]
            y.stretched(front, images[:2], states[:2], 7)
            y.stretched(behind, images[2:], states[2:], 7)
            y.nothing({310: (a(TOP, 2), a(LEFT, 12), a(BOTTOM, -5), a(RIGHT, -12)),
                       320: (a(TOP, 5), a(LEFT, 12), a(BOTTOM, -2), a(RIGHT, -12)),
                       330: (a(TOP, 12), a(LEFT, 2), a(BOTTOM, -12), a(RIGHT, -5)),
                       340: (a(TOP, 12), a(LEFT, 5), a(BOTTOM, -12), a(RIGHT, -2))}[rid], VISIBLE | CONTENT)
            y.save()


# --- Buttons, check boxes, pop-up menus ------------------------------------

LABEL, CLICK = VISIBLE | 1, VISIBLE | 2


def buttons(art):
    push = [art[-10240 + i] for i in range(3)]
    y = Layout(500)
    y.stretched(ALL, push, BUTTON_STATES, 7, CLICK)
    y.nothing(ALL, LABEL)
    y.save()
    y = Layout(501)                                             # The default one, with a ring
    a = y.at
    y.stretched((a(TOP, -4), a(LEFT, -4), a(BOTTOM, 4), a(RIGHT, 4)), [art[-10232], art[-10231]],
                ((INACTIVE, 0), (0, INACTIVE)), 9, CLICK, False)
    y.stretched(ALL, push, BUTTON_STATES, 7, CLICK)
    y.nothing(ALL, LABEL)
    y.save()

    for rid, base in ((530, -10176), (531, -10167), (532, -10158)):     # Bevel buttons
        off, on = [art[base + i] for i in range(3)], [art[base + 3 + i] for i in range(3)]
        y = Layout(rid)
        # 2: on, 4: partly on
        y.stretched(ALL, off + on + on, [(s | v, h | (6 & ~v)) for v in (0, 2, 4) for s, h in BUTTON_STATES], 5, CLICK)
        a = y.at
        y.nothing((a(TOP, 2), a(LEFT, 2), a(BOTTOM, -2), a(RIGHT, -2)), LABEL)
        y.save()

    # Check boxes and radio buttons. 2: on, 4: partly on, 0x82: on, with a cross
    for rid, base, marks in ((510, -9504, ((0, 6), (2, 0x84), (4, 2), (0x82, 4))), (515, -9492, ((0, 6), (2, 4), (4, 2)))):
        boxes = new_pictures([art[base + 3 * j + i] for j in range(len(marks)) for i in range(3)])
        y = Layout(rid)
        a = y.at
        middle = y.middle(TOP, BOTTOM)
        for j, (value, other) in enumerate(marks):
            for i, (shown, hidden) in enumerate(BUTTON_STATES):
                y.picture((a(middle, -9), a(LEFT, 2), a(middle, 8), a(LEFT, 17)), boxes, j * 3 + i, CLICK,
                          shown | value, hidden | other)
        y.nothing((TOP, a(LEFT, 18), BOTTOM, RIGHT), LABEL)
        y.save()
        right_to_left(rid, rid + 1)

    y = Layout(520)                                             # A pop-up menu
    a = y.at
    end = a(RIGHT, -18)
    y.stretched((TOP, LEFT, BOTTOM, end), [art[-8208 + i] for i in range(3)], BUTTON_STATES, 6)
    y.stretched((TOP, end, BOTTOM, RIGHT), [art[-8205 + i] for i in range(3)], BUTTON_STATES, 6)
    y.nothing((a(TOP, 2), a(LEFT, 7), a(BOTTOM, -2), a(RIGHT, -20)), 1)
    y.nothing(ALL, 2)
    middle = y.middle(TOP, BOTTOM)
    for i, (shown, hidden) in enumerate(BUTTON_STATES):
        y.picture((a(middle, -5), a(RIGHT, -12), a(middle, 5), a(RIGHT, -5)), 356, i, VISIBLE, shown, hidden)
    y.save()
    right_to_left(520, 521)

    y = Layout(525)                                             # One without text
    a = y.at
    y.stretched(ALL, [art[-8202 + i] for i in range(3)], BUTTON_STATES, 6)
    y.nothing(ALL, 2)
    middle, center = y.middle(TOP, BOTTOM), y.middle(LEFT, RIGHT)
    for i, (shown, hidden) in enumerate(BUTTON_STATES):
        y.picture((a(middle, -5), a(center, -3), a(middle, 5), a(center, 4)), 356, i, VISIBLE, shown, hidden)
    y.save()


def small_controls(art):
    pictures(350, [art[-10047], art[-10046], art[-10045], art[-10048]])
    y = Layout(540)                                             # Little arrows
    a = y.at
    box = (TOP, LEFT, a(TOP, 23), a(LEFT, 13))
    y.nothing(box, VISIBLE)
    for i, (shown, hidden) in enumerate(((0, 0x61), (0x20, 0x41), (0x40, 0x21), (INACTIVE, 0))):
        y.picture(box, 350, i, VISIBLE, shown, hidden)
    y.nothing((a(TOP, -1), LEFT, a(TOP, 11), a(LEFT, 13)), VISIBLE | 2, 0, INACTIVE)
    y.nothing((a(TOP, 12), LEFT, a(TOP, 24), a(LEFT, 13)), VISIBLE | 4, 0, INACTIVE)
    y.save()

    y = Layout(550)                                             # Triangles
    a = y.at
    box = (TOP, LEFT, a(TOP, 11), a(LEFT, 11))
    y.nothing(box, CLICK)
    y.nothing((TOP, y.limited(a(LEFT, 11), 4, RIGHT), BOTTOM, RIGHT), LABEL)
    for rid, base, value in ((340, -10112, 0), (343, -10104, 2), (342, -10096, 4)):
        pictures(rid, [art[base + i].crop((0, 0, 11, 11)) for i in (1, 2, 0)])
        y.picture(box, rid, 0, CLICK, value, 6 & ~value | 0x21)
        y.picture(box, rid, 1, CLICK, value | PRESSED, 6 & ~value | INACTIVE)
        y.picture(box, rid, 2, VISIBLE, value | INACTIVE, 6 & ~value)
    y.save()

    y = Layout(600)                                             # A frame around a picture
    a = y.at
    for box in ((TOP, LEFT, a(TOP, 1), RIGHT), (a(BOTTOM, -1), LEFT, BOTTOM, RIGHT),
                (TOP, LEFT, BOTTOM, a(LEFT, 1)), (TOP, a(RIGHT, -1), BOTTOM, RIGHT)):
        y.fill(box, gray(165))
    y.nothing(ALL, VISIBLE | PANE)
    y.save()


# --- Scroll bars, sliders, progress bars -----------------------------------

HAS_VALUE, GRABBED, GHOST = 0x10, 0x110, 0x30
THUMB, NEXT, BEFORE, WHOLE = 1, 2, 4, 8                         # What a click does


def scroll_track(breadth, length, rgb=TRACK):
    c = plain(breadth, length, rgb)
    return c.rect(0, 0, 1, length, (*LINE, 255)).rect(breadth - 1, 0, breadth, length, (*LINE, 255))


def scroll_arrows():
    """The ends of scroll bars: one arrow or two. The system draws these by number."""
    def draw(breadth, length, down, last, state, pressed=None):
        c = scroll_track(breadth, length, TITLE_INACTIVE if state == 'empty' else TRACK)
        arrows = 2 if length > breadth else 1
        half = length if arrows == 1 else breadth
        for i in range(arrows):
            y = i * (length - half)
            if pressed == i:
                c.rect(1, y, breadth - 1, y + half, (*gray(214), 255))
            if state != 'empty':
                ink = gray(200) if state == 'inactive' else gray(40) if pressed == i else gray(140)
                chevron(c, breadth / 2, y + half / 2 + 0.5, 2.8 if breadth > 12 else 2,
                        'down' if (i if arrows == 2 else down) else 'up', ink)
        y = length - 1 if last else 0
        return c.rect(0, y, breadth, y + 1, (*LINE, 255)).image

    for first, breadth in ((321, 16), (471, 11)):
        for across, base in ((False, first), (True, first + 10)):
            turn = turned if across else (lambda image: image)
            for last in (0, 1):
                one = [draw(breadth, breadth, last, last, s, p)
                       for s, p in (('normal', None), ('normal', 0), ('inactive', None), ('empty', None))]
                pictures(base + last, [turn(i) for i in one])
                length = 31 if breadth == 16 else 22
                two = [draw(breadth, length, 0, last, s, p)
                       for s, p in (('normal', None), ('normal', last), ('inactive', None), ('empty', None),
                                    ('normal', 1 - last))]
                pictures(base + 2 + last, [turn(i) for i in two])
                pictures(base + 4 + last, [turn(plain(breadth, 1, LINE).image)] * 4)


def scroll_bar(rid, breadth, upright):
    y = Layout(rid)
    a = y.at
    start, end = (TOP, BOTTOM) if upright else (LEFT, RIGHT)
    turn = (lambda c: c.image) if upright else turned

    def box(s, e):
        return (s, LEFT, e, RIGHT) if upright else (TOP, s, BOTTOM, e)
    track = new_pictures([turn(scroll_track(breadth, 8)), turn(scroll_track(breadth, 8, TITLE_INACTIVE))])
    y.nothing(ALL, WHOLE)
    y.picture(ALL, track, 0, VISIBLE, 0, 3)
    y.picture(ALL, track, 1, VISIBLE, INACTIVE)
    y.picture(ALL, track, 1, VISIBLE, 2)                        # Nothing to scroll
    width = 8 if breadth > 12 else 7
    x = (breadth - width) / 2

    def thumb(shade):
        c = Canvas(breadth, 24).rounded(x, 1, x + width, 23, width / 2, gray(shade))
        part = Canvas(breadth, 8)
        for top in (0, 8, 16):
            part.image = c.image.crop((0, top, breadth, top + 8))
            yield turn(part)
    thumbs = new_pictures([*thumb(186), *thumb(128), *thumb(222)])
    thumb_start, thumb_end, ghost_start, ghost_end = (y.variable(start, n) for n in (3, 4, 5, 6))
    for i, s, e, shown, hidden in ((2, ghost_start, ghost_end, GHOST, 3),
                                   (0, thumb_start, thumb_end, HAS_VALUE, 0x103),
                                   (1, thumb_start, thumb_end, GRABBED, 3)):
        s1, e1 = a(s, 8), a(e, -8)
        y.picture(box(s1, e1), thumbs, i * 3 + 1, VISIBLE, shown, hidden)
        y.picture(box(s, s1), thumbs, i * 3, VISIBLE, shown, hidden)
        y.picture(box(e1, e), thumbs, i * 3 + 2, VISIBLE, shown, hidden, 3 if upright else 2)
    y.nothing(box(thumb_start, thumb_end), THUMB, HAS_VALUE, 3)
    y.nothing(box(start, thumb_start), BEFORE, HAS_VALUE, 3)
    y.nothing(box(thumb_end, end), NEXT, HAS_VALUE, 3)
    y.save()


def slider(rid, upright, far, knob, art):
    y = Layout(rid)
    a = y.at
    start, end = (TOP, BOTTOM) if upright else (LEFT, RIGHT)
    near = LEFT if upright else TOP
    first = a(RIGHT if upright else BOTTOM, -15) if far else near
    last = a(first, 15)

    def box(s, e, c0=first, c1=last):
        return (s, c0, e, c1) if upright else (c0, s, c1, e)
    y.nothing(box(start, end), WHOLE)
    images = []
    for i in range(2):
        image = art[(-10128 if upright else -10144) + i]
        for at in (0, 8, 13):
            images.append(image.crop((0, at, 6, at + 3) if upright else (at, 0, at + 3, 6)))
    track = new_pictures(images)
    s1, e1, c0, c1 = a(start, 3), a(end, -3), a(first, 5), a(first, 11)
    for i, (shown, hidden) in enumerate(((INACTIVE, 0), (0, INACTIVE))):
        y.picture(box(s1, e1, c0, c1), track, i * 3 + 1, VISIBLE, shown, hidden)
        y.picture(box(start, s1, c0, c1), track, i * 3, VISIBLE, shown, hidden)
        y.picture(box(e1, end, c0, c1), track, i * 3 + 2, VISIBLE, shown, hidden)
    thumb, ghost = y.variable(start, 3), y.variable(start, 5)
    place = box(thumb, a(thumb, 13))
    y.picture(box(ghost, a(ghost, 13)), knob, 3, VISIBLE, GHOST, INACTIVE)
    y.picture(place, knob, 0, VISIBLE | THUMB, HAS_VALUE, 0x101)
    y.picture(place, knob, 2, VISIBLE | THUMB, GRABBED, INACTIVE)
    y.picture(place, knob, 1, VISIBLE | THUMB, HAS_VALUE | INACTIVE)
    y.nothing(box(start, thumb), BEFORE, HAS_VALUE, INACTIVE)
    y.nothing(box(a(thumb, 13), end), NEXT, HAS_VALUE, INACTIVE)
    y.save()


def values(art):
    scroll_arrows()
    for rid, breadth, upright in ((400, 16, False), (405, 16, True), (410, 11, False), (415, 11, True)):
        scroll_bar(rid, breadth, upright)

    knobs = [Canvas(13, 15).framed(0, 1, 13, 14, 6.4, edge, fill).image
             for edge, fill in ((gray(165), WHITE), (LINE, gray(243)), (gray(130), gray(222)), (gray(190), WHITE))]
    across, up = new_pictures(knobs), new_pictures([turned(k) for k in knobs])
    for rid, far in ((420, False), (421, False), (422, True)):
        slider(rid, False, far, across, art)
    for rid, far in ((425, False), (426, False), (427, True)):
        slider(rid, True, far, up, art)

    pale_blue = (176, 200, 232)
    rings, states = [art[-10080], art[-10077]], ((0, INACTIVE), (INACTIVE, 0))
    y = Layout(430)                                             # A progress bar
    a = y.at
    y.nothing((a(TOP, 1), a(LEFT, 2), a(TOP, 12), a(RIGHT, -2)), WHOLE)
    y.stretched((TOP, LEFT, a(TOP, 14), RIGHT), rings, states, 3)
    done = (a(TOP, 2), a(LEFT, 2), a(TOP, 12), y.variable(a(LEFT, 2), 3))
    y.fill(done, BLUE, VISIBLE, HAS_VALUE, INACTIVE)
    y.fill(done, pale_blue, VISIBLE, HAS_VALUE | INACTIVE)
    y.save()

    y = Layout(440)                                             # One for an unknown time
    a = y.at
    y.nothing((TOP, a(LEFT, 1), a(TOP, 14), a(RIGHT, -1)), WHOLE)
    y.stretched((TOP, LEFT, a(TOP, 14), RIGHT), rings, states, 3)
    images = []
    for dark, pale in ((BLUE, (110, 178, 255)), (pale_blue, (206, 220, 240))):
        for step in range(4):
            c = Canvas(16, 16)
            for py in range(16):
                for px in range(16):
                    c.dot(px, py, dark if (px + py - step * 4) % 16 < 8 else pale)
            images.append(c)
    stripes = new_pictures(images)
    for off in (0, 1):
        for step in range(4):
            y.picture((a(TOP, 2), a(LEFT, 2), a(TOP, 12), a(RIGHT, -2)), stripes, off * 4 + step, VISIBLE,
                      0x40 << step | off, 0x3c0 & ~(0x40 << step) | (0x400 if off else 1))
    y.save()


# --- Pictures the system draws by number -----------------------------------

def silhouettes(w, h, inside, shades):
    for shade in shades:
        c = Canvas(w, h)
        for y in range(h):
            for x in range(w):
                if inside(x, y):
                    c.dot(x, y, shade)
        yield c.image


def numbered(art):
    for i, w in enumerate((3, 5, 7, 9, 11)):                    # Arrows of all sizes
        down = list(silhouettes(w, (w + 1) // 2, lambda x, y: y <= x < w - y, (gray(60), gray(30), gray(180))))
        pictures(360 + i, down)
        pictures(385 + i, [upside_down(p) for p in down])
        pictures(370 + i, [turned(p) for p in down])
        pictures(380 + i, [mirrored(turned(p)) for p in down])
    right = list(silhouettes(6, 11, lambda x, y: x <= min(y, 10 - y), (gray(70), WHITE, gray(190))))
    pictures(250, right + [mirrored(p) for p in right], False)  # Submenus
    up = list(silhouettes(11, 6, lambda x, y: 5 - y <= x <= 5 + y, (gray(70), gray(190))))
    pictures(251, up)                                           # Menus that scroll
    pictures(252, [upside_down(p) for p in up])

    for rid, w, h, size in ((355, 5, 7, 1.6), (356, 7, 10, 2.2)):       # Pop-up menus
        c = Canvas(w, h)
        chevron(c, w / 2, h / 2 - size - 0.6, size, 'up', WHITE, 1.3)
        chevron(c, w / 2, h / 2 + size + 0.6, size, 'down', WHITE, 1.3)
        pictures(rid, [c] * 3)

    def mark(base, j, i):
        return art[base + 3 * j + i].crop((1, 3, 13, 15))
    pictures(300, [mark(-9504, j, i) for i in (1, 2, 0) for j in (0, 1, 3, 2)], False)
    pictures(310, [mark(-9492, j, i) for i in (1, 0) for j in (0, 1, 2)], False)
    pictures(312, [mark(-9492, j, 2) for j in (0, 1)], False)
    for rid, w, h, radius in ((301, 20, 12, 3), (311, 15, 15, 7), (341, 17, 17, 4), (351, 17, 27, 5)):  # Focus
        pictures(rid, [Canvas(w, h).rounded(0, 0, w, h, radius, (90, 165, 255)).cut(2, 2, w - 2, h - 2, radius - 2)])

    turning = []                                                # The arrows that turn while busy
    for i in range(16):
        c = Canvas(16, 16)
        for half in (0, math.pi):
            angles = [i * math.pi / 8 + half + t * 0.22 for t in range(10)]
            c.line([(8 + 5 * math.cos(t), 8 + 5 * math.sin(t)) for t in angles], 1.6, gray(40))
        turning.append(c)
    pictures(390, turning, False)
    for rid, w, h in ((395, 3, 1), (396, 1, 3)):                # Tick marks of sliders
        pictures(rid, [plain(w, h, gray(v)) for v in (110, 190, 110, 190)])

    for rid, size, left in ((450, 21, 0), (451, 21, 1), (454, 22, 0), (455, 22, 1), (456, 16, 0), (457, 16, 1),
                            (458, 16, 0), (459, 15, 1), (462, 11, 0), (463, 11, 1)):     # Grow boxes
        c = plain(size, size, TRACK)
        for i in ((4, 8) if size > 12 else (4,)):
            c.line([(size - 4 - i, size - 3), (size - 3, size - 4 - i)], 1, gray(150))
        pictures(rid, [mirrored(c.image) if left else c.image, plain(size, size, TITLE_INACTIVE).image])
    for rid, size in ((452, 16), (453, 16), (460, 11), (461, 11)):
        pictures(rid, [plain(size, size, TRACK), plain(size, size, TITLE_INACTIVE)])


# --- Lines around things ---------------------------------------------------

AROUND, AT_LEFT, AT_TOP, AT_BOTTOM = 0xffffffff, 0xff000000, 0x00ff0000, 0x000000ff


def frame(rid, lines, inside=0):
    """lines: (how far in, color, sides)"""
    insets = [line[0] for line in lines]
    store('frme', rid, struct.pack('>HHBbBbhH', 2, 0, 0, min(insets), 0, max(insets), inside, len(lines)) +
          b''.join(struct.pack('>BbhI', 0, inset, brush, sides) for inset, brush, sides in lines))


def frames():
    line = color(LINE)
    for off in (0, 1):
        field = color(gray(214) if off else gray(165))
        title = color(TITLE_INACTIVE if off else TITLE)
        for rid in (500, 502):
            frame(rid + off, [(0, line, AROUND)])                       # Groups
        frame(510 + off, [(0, line, AT_TOP)])                           # Separators
        frame(512 + off, [(0, line, AT_LEFT)])
        frame(520 + off, [(-1, field, AROUND)])                         # Text to edit
        frame(530 + off, [(-1, field, AROUND)])                         # Lists
        frame(540 + off, [(-1, color(WINDOW), AROUND)])                 # The edge of a dialog
        frame(542 + off, [(0, line, AT_BOTTOM)], title)                 # The top of a Finder window
        frame(544 + off, [(0, line, AROUND)], title)                    # Placards
    frame(546, [(0, line, AROUND)], color(gray(214)))
    frame(560, [(-3, FOCUS_RING, AROUND), (-2, FOCUS_RING, AROUND)])


# --- The rest --------------------------------------------------------------

def sizes():
    """Slider ticks and thumbs, menu bar height, scroll bar thumbs, colors needed, menus."""
    settings = {'hslt': 6, 'lhtw': 15, 'lvth': 15, 'mbht': 22, 'mhtw': 20, 'mind': 0, 'msht': 12, 'mtlo': -1,
                'mtro': 1, 'mvth': 20, 'pwlo': -6, 'pwro': 6, 'recd': 8, 'shtw': 16, 'svth': 16, 'vers': 1, 'vslt': 7}
    out = struct.pack('>HIIH', 1, 0x4000, 0, len(settings))
    for i, tag in enumerate(sorted(settings)):
        out += struct.pack('>4sIII', tag.encode(), 0, 0x40000000, 4 + 6 * i)
    out += struct.pack('>I', 6 * len(settings))
    for tag in sorted(settings):
        out += struct.pack('>Ih', 2, settings[tag])
    store('tinf', 128, out, False)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    scheme.menus()
    scheme.buttons()
    scheme.small_controls()
    art = dict(scheme.pictures)
    system_colors()
    windows()
    menus(art)
    tabs(art)
    buttons(art)
    small_controls(art)
    values(art)
    numbered(art)
    frames()
    sizes()
    store('plut', 387, brushes(own_colors))
    store('tdat', 1, b''.join(struct.pack('>4shhq', kind.encode(), rid, rid, 0) for kind, rid in listed), False)
    store('vers', 1, bytes([1, 0, 0x80, 0, 0, 0]) + scheme.pascal('1.0') + scheme.pascal('1.0, part of Beige Box'), False)
    scheme.resources.clear()
    scheme.resources.update(resources)
    scheme.SYSTEM_HEAP = 0
    with open(sys.argv[1], 'wb') as f:
        f.write(scheme.resource_fork())


if __name__ == '__main__':
    main()
