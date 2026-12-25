#!/usr/bin/env python3
"""Writes the online lobby's menu layout (src/gt4r/menu/projects/lobby/lobby.mproject; docs/specs/lobby-pages.md).

    tools/lobby-layout.py

The pages are 640 x 480, and on a wider screen as wide as it is (wide(); src/gt4r/menu/wide_page.h). Every picture named here is the player's own disc's, loaded by the script; none is in this repository.
"""
import os

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../src/gt4r/menu/projects/lobby/lobby.mproject")

INK, DIM, PALE, WHITE = (34, 24, 21), (110, 102, 98), (165, 165, 167), (235, 235, 235)
GOLD = (188, 146, 59)
PREGRID, HOME, GAME = "image/online/pregrid/", "image/online/home/", "image/online/game/"
WORK = "image/DesignWork/"
BUTTON = "../../component/image/online/pregrid/" # (the pregrid's buttons, as its pack names them)


def rgba(c):
    return "RGBA {%d %d %d %d}" % (tuple(c) + ((255,) if len(c) == 3 else ()))


def num(v):
    return ("%g" % v)


class W:
    """A widget: its class, name, rectangle, properties (as the layout has them) and children."""

    def __init__(self, kind, name, rect=None, props=(), children=()):
        self.kind, self.name, self.rect, self.props, self.children = kind, name, rect, list(props), list(children)

    def write(self, out, depth):
        t = "\t" * depth
        out.append(t + self.kind + " {")
        out.append(t + '\tname string {"%s"}' % self.name)
        for p in self.props:
            for line in p.split("\n"):
                out.append(t + "\t" + line)
        if self.rect:
            out.append(t + "\tgeometry rectangle {%s}" % " ".join(num(v) for v in self.rect))
        if self.children:
            out.append(t + "\tchildren [%d] {" % len(self.children))
            for c in self.children:
                c.write(out, depth + 2)
            out.append(t + "\t}")
        out.append(t + "}")


def wide(w, x=0, more=0):
    """How a widget follows a wider screen, in shares of what is beside the page on each side: how far it moves right, how much
    wider it gets (its place and size in its parent's)."""
    w.props += ["wide_x digit {%g}" % x] if x else []
    w.props += ["wide_w digit {%g}" % more] if more else []
    return w


def when(state):
    """A face's condition: its widget focused, or not (plain); a list's row under the cursor (row), or where the list stands (chosen)."""
    if state is None:
        return []
    cond, comp = {"focus": (2, 2), "plain": (0, 2), "chosen": (1, 1), "row": (4, 4)}[state]
    return (["visible_condition digit {%d}" % cond] if cond else []) + ["visible_compare digit {%d}" % comp]


def color(name, rect, *colors, state=None, hidden=False):
    c = "color [%d] {\n%s\n}" % (len(colors), "\n".join("\t" + rgba(x) for x in colors))
    return W("ColorFace", name, rect, [c] + when(state) + (["visible digit {0}"] if hidden else []))


def image(name, rect, path=None, state=None, tint=None, disk=False, hidden=False):
    p = []
    if tint:
        p.append("color [1] {\n\t%s\n}" % rgba(tint))
    if path:
        p.append('image_path string {"%s"}' % path)
    if disk:
        p += ["from_disk digit {1}", "cache digit {1}"]
    return W("ImageFace", name, rect, p + when(state) + (["visible digit {0}"] if hidden else []))


def slices(name, path, cuts):
    """A picture over the page whose middle alone gets wider: its left part goes with the left edge, its right one with the right."""
    a, b = cuts

    def part(n, x0, x1, x, more):
        uv = "".join("\n\tvector2 {%.9g %d}" % (u / 640, v) for u, v in ((x0, 0), (x1, 0), (x1, 1), (x0, 1)))
        return wide(W("ImageFace", name + n, (x0, 0, x1 - x0, 480), ['image_path string {"%s"}' % path, "texcoord [4] {%s\n}" % uv]), x, more)
    return [part("l", 0, a, -1, 0), part("m", a, b, -1, 2), part("r", b, 640, 1, 0)]


def text(name, rect, string="", font="hc_20", align=3, col=INK, scale=None, state=None, shadow=False, hidden=False):
    p = ['font string {"%s"}' % font, "align digit {%d}" % align, "text_color " + rgba(col)]
    if scale:
        p += ["scale_x digit {%g}" % scale, "scale_y digit {%g}" % (1 if font == "hc_20" else scale)]
    if shadow:
        p += ["shadow digit {1}"]
    if string:
        p.append('text string {"%s"}' % string)
    return W("TextFace", name, rect, p + when(state) + (["visible digit {0}"] if hidden else []))


def box(name, rect, children, focus=False, script=False, hidden=False, clip=False, align=None):
    p = []
    if script or focus:
        p.append("has_script digit {1}")
    if focus:
        p.append("can_focus digit {1}")
    if hidden:
        p.append("visible digit {0}")
    if clip:
        p.append("clip digit {1}")
    if align:
        p.append("cursor_align digit {%d}" % align)
    return W("Composite", name, rect, p, children)


def frame(name, rect, over=False, state=None):
    o = "o" if over else ""
    paths = [("t", "3"), ("b", "4"), ("tl", "1"), ("tr", "5"), ("bl", "2"), ("br", "6")]
    return W("FrameImageFace", name, rect, ['%s_image_path string {"%sbt_%s%s.png"}' % (k, WORK, o, n) for k, n in paths] +
             ["frame_width digit {16}", "frame_height digit {16}"] + when(state))


def button(name, rect, label):
    x, y, w, h = rect
    return box(name, rect, [frame("bg", (0, 0, w, h)), frame("bgf", (0, 0, w, h), True, "focus"), color("mark", (5, h - 7, w - 10, 3), GOLD, state="focus"), color("tint", (4, 4, w - 8, h - 8), GOLD + (110,), state="focus"),
                            text("label", (0, 1, w, h), label, "hm_16", 4)], focus=True)


def scroll(name, rect, bar=8, repeat=False, x=0, more=0):
    """A list with its scroll bar at the right; `x`, `more`: wide()'s."""
    x, y, w, h = rect
    return wide(W("ScrollBox", name, rect, ["has_script digit {1}"], [
        wide(W("ListBox", "List", (0, 0, w - bar, h), ["has_script digit {1}", "can_focus digit {1}", "clip digit {1}", "direction digit {1}",
                                                  "cursor_align digit {3}"] + (["repeat digit {1}"] if repeat else [])), 0, more),
        wide(color("base", (w - 6, 0, 5, h), (0, 0, 0, 90)), more),
        wide(color("pinch", (w - 6, 0, 5, h), (90, 82, 77)), more)]), x, more)


def picture(name, rect, hidden=False):
    """A picture the lobby itself draws in the face's place."""
    return W("RaceCourseMapFace", name, rect, ["visible digit {0}"] if hidden else [])


def page(name, children):
    return box(name, (0, 0, 640, 480), children, script=True, hidden=True)


def exit_button(rect=(586, 396, 44, 30)):
    x, y, w, h = rect
    return box("Exit", rect, [color("bgf", (-3, -3, w + 6, h + 6), GOLD + (200,), state="focus"), image("icon", (0, 0, w, h), HOME + "exit.png")], focus=True)


def over_page():
    """What lies over every page: the choices of a row, a question, the text being typed; then the line of help."""
    shade = lambda: color("shade", (0, 0, 640, 480), (0, 0, 0, 130))
    panel = lambda w, h: [color("shadow", (4, 4, w, h), (0, 0, 0, 120)), color("bg", (0, 0, w, h), (206, 204, 201, 255), (206, 204, 201, 255), (172, 169, 164, 255), (172, 169, 164, 255)),
                          color("bar", (0, 0, w, 26), (70, 64, 60, 255), (70, 64, 60, 255), (40, 36, 34, 255), (40, 36, 34, 255))]
    return [
        box("Choice", (0, 0, 640, 480), [shade(), box("Box", (180, 90, 280, 276), panel(280, 276) + [
            text("title", (10, 1, 260, 24), "", "hm_16", 3, WHITE), scroll("Scroll", (4, 30, 272, 240))])], focus=True, hidden=True),
        box("Ask", (0, 0, 640, 480), [shade(), box("Box", (120, 150, 400, 168), panel(400, 168) + [
            text("title", (10, 1, 380, 24), "", "hm_16", 3, WHITE), text("line0", (16, 34, 368, 26), "", "hc_20", 4),
            text("line1", (16, 62, 368, 20), "", "hm_16", 4, DIM), text("line2", (16, 84, 368, 20), "", "hm_16", 4, DIM),
            button("Yes", (44, 122, 148, 34), "Yes"), button("No", (208, 122, 148, 34), "No")])], focus=True, hidden=True),
        box("Typing", (0, 0, 640, 480), [shade(), box("Box", (100, 60, 440, 84), panel(440, 84) + [
            text("title", (10, 1, 420, 24), "", "hm_16", 3, WHITE), color("field", (14, 36, 412, 34), (240, 239, 236)),
            text("text", (22, 38, 396, 30))])], hidden=True),
        box("ToolTip", (0, 438, 640, 42), [
            color("bg", None, (0, 0, 0)),
            W("ToolTipFace", "tip", (0, 8, 640, 34), ["text_color " + rgba(PALE), "scale_x digit {1.15}", "scale_y digit {1.15}"]),
            box("Message", (0, 0, 640, 42), [color("bg", (0, 0, 640, 42), (24, 60, 30), (24, 60, 30), (10, 26, 13), (10, 26, 13)),
                                              color("bad", (0, 0, 640, 42), (120, 26, 18), (120, 26, 18), (60, 12, 8), (60, 12, 8)),
                                              text("text", (12, 6, 616, 28), "", "hm_16", 4, WHITE)], hidden=True)]),
    ]


def choice_row():
    return box("ChoiceRow", (0, 0, 264, 24), [
        color("bgf", None, GOLD + (222,), state="row"), color("dot", (6, 9, 6, 6), (168, 60, 20)),
        text("label", (18, 1, 240, 22), "", "hm_16")], clip=True)


def hidden(*rows):
    return box("hidden", (0, 0, 640, 480), rows, hidden=True)


# ---- The first page: the disc's online home.

def plate(name, y, icon, tint=None):
    return box(name, (152, y, 218, 60), [
        image("image", (-44, 14, 32, 32), HOME + "allow_right.png"),
        image("imagef", (-44, 14, 32, 32), HOME + "allow_right.png", "focus", (220, 172, 30)),
        image("icon", (0, 14, 32, 32), icon, tint=tint),
        text("label", (42, 6, 176, 28), "", "hb_24", 3, (222, 222, 222), 0.72, "plain"),
        text("labelf", (42, 6, 176, 28), "", "hb_24", 3, (240, 196, 70), 0.72, "focus"),
        text("info", (42, 32, 172, 20), "", "hm_16", 3, (170, 170, 172), 0.8)], focus=True, align=3)


def stand(name, rect, icon, icon_rect):
    return box(name, rect, [
        image("bg", (0, 22, 80, 80), HOME + "daiza.png", tint=(0, 0, 0, 114)),
        image("bgf", (0, 22, 80, 80), HOME + "daiza.png", "focus", (220, 172, 30, 204)),
        image("icon", icon_rect, HOME + icon),
        text("label", (-12, 70, 112, 24), "", "hb_24", 4, (255, 255, 255), 0.72, shadow=True),
        text("info", (-20, 92, 128, 20), "", "hm_16", 4, (210, 210, 210), 0.8, shadow=True)], focus=True)


home = page("Home", [
    image("bg", None, HOME + "home_bg.png"),
    image("bg1", (438, 0, 202, 440), HOME + "right_bg1.png"),
    image("bg2", (363, 0, 277, 440), HOME + "right_bg2.png"),
    text("Title", (32, 12, 380, 30), "Online Battle", "hb_24", 3, (222, 222, 222)),
    plate("Create", 78, HOME + "icon_arc.png"),
    plate("Internet", 146, HOME + "icon_news.png"),
    plate("Code", 214, GAME + "icon_lock.png", (222, 222, 222)),
    plate("Local", 282, HOME + "icon_priv.png"),
    plate("Address", 350, HOME + "icon_tune.png"),
    stand("Player", (452, 84, 90, 112), "icon_assessment.png", (8, 8, 66, 62)),
    stand("Server", (536, 184, 90, 112), "icon_setting.png", (8, -5, 80, 86)),
    stand("Leave", (452, 290, 90, 112), "exit.png", (14, 28, 58, 40)),
])


# ---- A list of rows, wide or beside a picture.

def list_row(name, w, value_x):
    right = w - 26
    return wide(box(name, (0, 0, w, 28), [ # (the label's width is the script's)
        color("bg_focus", None, GOLD + (150,), state="row"),
        color("bg_chosen", None, GOLD + (60,), state="chosen"),
        color("mark", (6, 10, 8, 8), (168, 60, 20), hidden=True),
        image("logo", (18, 2, 44, 24), disk=True, hidden=True),
        color("chipshade", (18, 5, 30, 18), (20, 20, 20, 101), hidden=True),
        color("chip", (19, 6, 28, 16), (255, 255, 255), hidden=True),
        text("label", (20, 0, value_x - 26, 28), scale=0.82),
        wide(text("value", (value_x, 0, right - value_x, 28), scale=0.82), 1, 1),
        wide(text("left", (value_x - 16, 0, 12, 28), "<", "hm_16", 4, INK, state="row"), 1),
        wide(text("right", (right + 2, 0, 12, 28), ">", "hm_16", 4, INK, state="row"), 2),
        wide(text("more", (right + 2, 0, 12, 28), ">", "hm_16", 4, INK), 2)], clip=True), 0, 2)


def bar(name, y, label):
    return [text("l" + name, (0, y, 58, 14), label, "hn_14", 3, (214, 214, 214), 0.8, shadow=True), color("s" + name, (60, y + 5, 108, 5), (0, 0, 0, 120)),
            color(name, (60, y + 5, 108, 5), GOLD)]


listing = page("Listing", [
    image("bg", None, GAME + "BG_lobby.png", tint=(206, 206, 206)),
    image("bgSide", None, GAME + "BG_racelist.png", hidden=True),
    wide(text("Title", (40, 12, 400, 32), "", "hb_24", 3, (222, 222, 222)), -1, 1),
    wide(text("Subtitle", (40, 46, 400, 22), "", "hm_16", 3, (200, 200, 200), 0.9), -1, 1),
    scroll("Scroll", (40, 132, 566, 280)), # (laid out by the script, for the wide screen too)
    text("Empty", (60, 200, 520, 28), "", "hc_20", 4, INK, hidden=True),
    wide(box("Pane", (460, 96, 172, 300), [
        color("back", (0, 0, 172, 128), (0, 0, 0, 90)),
        picture("PanePhoto", (0, 0, 172, 128)), picture("PaneCar", (0, 0, 172, 116)), picture("PaneMap", (6, 134, 76, 76)),
        picture("PaneLogo", (88, 140, 80, 60)),
        text("name", (0, 134, 172, 24), "", "hc_20", 3, (240, 240, 240), 0.8, shadow=True),
        text("line0", (0, 158, 172, 18), "", "hm_16", 3, (214, 214, 214), 0.8, shadow=True), text("line1", (0, 175, 172, 18), "", "hm_16", 3, (214, 214, 214), 0.8, shadow=True),
        text("line2", (0, 192, 172, 18), "", "hm_16", 3, (214, 214, 214), 0.8, shadow=True), text("line3", (0, 209, 172, 18), "", "hm_16", 3, (214, 214, 214), 0.8, shadow=True),
    ] + bar("bar0", 232, "Speed") + bar("bar1", 248, "Accel.") + bar("bar2", 264, "Handling") + bar("bar3", 280, "Braking"), hidden=True), 1),
    wide(exit_button(), 1),
])


# ---- The room: the disc's pregrid.

def command(name, rect, info_w, x=0, more=0):
    w = rect[2]
    return wide(box(name, rect, [
        wide(text("label", (27, 0, w - 28, 26), "", col=(0, 0, 0)), 0, more),
        wide(text("info", (4, 28, info_w, 28), "", col=(255, 255, 255), scale=0.85), 0, more),
        image("base", (0, 0, 24, 24), BUTTON + "bar_button_base.png"),
        image("shut", (0, 0, 24, 24), BUTTON + "bar_button_shut.png", hidden=True),
        image("off", (0, 0, 24, 24), BUTTON + "bar_button_off.png", "plain"),
        image("on", (0, 0, 24, 24), BUTTON + "bar_button_on.png", "focus")], focus=True), x, more)


player_row = wide(box("Player", (0, 0, 446, 28), [
    color("bg0", None, (131, 124, 118), (90, 82, 77), (90, 82, 77), (131, 124, 118)),
    color("bg1", None, (114, 105, 100), (80, 72, 68), (80, 72, 68), (114, 105, 100)),
    color("bgf", None, (220, 172, 30, 150), (220, 172, 30, 60), (220, 172, 30, 60), (220, 172, 30, 150), state="row"),
    image("base", (18, 1, 28, 28), PREGRID + "grid_button_base.png"),
    image("red", (18, 1, 28, 28), PREGRID + "grid_button_red.png", hidden=True),
    image("green", (18, 1, 28, 28), PREGRID + "grid_button_green.png", hidden=True),
    image("gray", (18, 1, 28, 28), PREGRID + "grid_button_gray.png", hidden=True),
    text("pos", (18, 1, 28, 26), "", "hm_16", 4, WHITE),
    wide(text("name", (54, 4, 112, 24), "", col=WHITE, scale=0.85, shadow=True), 0, 1),
    wide(text("state", (164, 1, 54, 14), "", "hn_14", 5, WHITE, 0.75), 1),
    wide(text("link", (164, 13, 54, 14), "", "hn_14", 5, (200, 200, 200), 0.75), 1),
    wide(color("line", (219, 2, 1, 26), (255, 255, 255, 40)), 1),
    wide(color("chipshade", (225, 3, 10, 22), (20, 20, 20, 101)), 1),
    wide(color("chip", (225, 3, 10, 22), (255, 255, 255)), 1),
    wide(text("car", (242, 4, 202, 24), "", col=WHITE, scale=0.85, shadow=True), 1, 1),
    wide(color("bad", (54, 13, 390, 5), (255, 16, 0, 128), hidden=True), 0, 2)], clip=True), 0, 2)

chat_row = wide(box("Line", (0, 0, 396, 16), [
    color("bgf", None, GOLD + (90,), state="row"),
    text("name", (2, 0, 90, 16), "", "hm_16", 3, (112, 60, 10), 0.85), wide(text("text", (96, 0, 298, 16), "", "hm_16", 3, (0, 0, 0), 0.85), 0, 2)], clip=True), 0, 2)

room = page("Room", slices("bg0", GAME + "BG_pregrid.png", (60, 400)) + [ # (the messages' frame is in the picture)
    color("bg1", (0, 70, 640, 200), (52, 46, 44)),
    wide(color("shade", (452, 104, 188, 54), (0, 0, 0, 0), (0, 0, 0, 0), (0, 0, 0, 255), (0, 0, 0, 255)), 1),
    image("bar0", (0, 44, 640, 26), PREGRID + "bar_base.png"),
    color("shad0", (0, 70, 640, 10), (0, 0, 0, 126), (0, 0, 0, 126), (0, 0, 0, 0), (0, 0, 0, 0)),
    wide(image("bar1", (453, 158, 187, 26), PREGRID + "bar_base.png"), 1),
    wide(color("shad1", (453, 184, 187, 10), (0, 0, 0, 126), (0, 0, 0, 126), (0, 0, 0, 0), (0, 0, 0, 0)), 1),
    wide(image("bar2", (453, 213, 187, 26), PREGRID + "bar_base.png"), 1),
    wide(color("shad2", (453, 239, 187, 10), (0, 0, 0, 126), (0, 0, 0, 126), (0, 0, 0, 0), (0, 0, 0, 0)), 1),
    color("shad3", (0, 270, 640, 10), (0, 0, 0, 126), (0, 0, 0, 126), (0, 0, 0, 0), (0, 0, 0, 0)),
] + [wide(color("line%d" % i, (x, 44, 1, 56), (255, 255, 255, 40)), i / 2) for i, x in enumerate((219, 322, 452))] + [
    wide(picture("RoomCar", (460, 72, 172, 86)), 1),
    wide(text("Title", (22, 4, 300, 24), "", "hb_24", 3, (222, 222, 222), 0.85), -1, 1),
    wide(text("Status", (22, 25, 300, 16), "", "hm_16", 3, PALE, 0.8), -1, 1),
    wide(box("Code", (456, 5, 176, 36), [
        color("bgf", None, GOLD + (120,), state="focus"), text("label", (4, 0, 80, 14), "", "hn_14", 3, PALE, 0.8),
        text("code", (4, 11, 168, 26), "", "hb_24", 3, (240, 196, 70), 0.9)], focus=True), 1),
    command("Course", (20, 44, 196, 56), 190, -1, 1), command("Laps", (225, 44, 95, 56), 90, 0, 0.5), command("Settings", (328, 44, 119, 56), 114, 0.5, 0.5),
    command("Car", (458, 44, 172, 28), 0, 1), command("Color", (457, 159, 172, 54), 164, 1), command("CarSettings", (458, 214, 172, 54), 164, 1),
    scroll("Players", (0, 101, 454, 168), x=-1, more=2),
    wide(color("logbg", (22, 281, 418, 130), (172, 169, 164), (130, 127, 124), (130, 127, 124), (172, 169, 164)), -1, 2),
    wide(text("Silent", (40, 290, 380, 20), "No messages yet", "hm_16", 3, (70, 66, 62), 0.85), -1),
    scroll("Log", (34, 283, 404, 128), x=-1, more=2),
    wide(text("Note", (30, 412, 404, 20), "", "hm_16", 3, WHITE, 0.85), -1, 2),
    wide(box("Ready", (506, 286, 80, 80), [
        image("base", None, BUTTON + "redy_button_base.png"), image("red", None, BUTTON + "ready_button_red.png"),
        image("green", None, BUTTON + "ready_button_green.png", hidden=True),
        color("bgf", (8, 76, 64, 3), GOLD, state="focus"),
        text("label", (4, 24, 72, 32), "", "hm_16", 4, WHITE)], focus=True), 1),
    wide(box("Start", (506, 296, 80, 80), [
        image("base", None, BUTTON + "start_button_base.png"), image("on", None, BUTTON + "start_button.png", hidden=True),
        image("shut", None, BUTTON + "start_button_shut.png"), color("bgf", (8, 76, 64, 3), GOLD, state="focus"),
        text("label", (6, 26, 68, 28), "Start", "hm_16", 4, WHITE)], focus=True), 1),
    wide(box("Quick", (456, 372, 178, 28), [
        color("bgf", None, GOLD + (110,), state="focus"), image("icon", (0, 0, 28, 28), BUTTON + "chat_button_list.png"),
        text("label", (32, 0, 140, 28), "Quick Text", col=(200, 201, 201))], focus=True), 1),
    wide(box("Chat", (456, 402, 120, 28), [
        color("bgf", None, GOLD + (110,), state="focus"), image("icon", (0, 0, 28, 28), BUTTON + "chat_button_talk.png"),
        text("label", (32, 0, 86, 28), "Text Chat", col=(200, 201, 201))], focus=True), 1),
    wide(exit_button((590, 402, 42, 28)), 1),
])


# ---- Everyone's car, six a page.

def card(i):
    x, y = 20 + (i % 3) * 202, 62 + (i // 3) * 172
    third = 2 / 3 # (three in a row share what is beside the page)
    return wide(box("Card%d" % i, (x, y, 196, 164), [
        color("bg", None, (131, 124, 118), (90, 82, 77), (90, 82, 77), (131, 124, 118)), wide(color("bar", (0, 0, 196, 24), (0, 0, 0, 110)), 0, third),
        wide(color("mine", (0, 24, 196, 2), GOLD, hidden=True), 0, third),
        wide(text("name", (8, 0, 120, 24), "", col=WHITE, scale=0.82), 0, third), wide(text("state", (120, 0, 70, 24), "", "hm_16", 5, PALE, 0.8), third),
        wide(picture("Card%dCar" % i, (8, 28, 180, 80)), third / 2), wide(text("none", (8, 58, 180, 20), "", "hm_16", 4, WHITE, 0.9), 0, third),
        wide(text("car", (8, 110, 182, 20), "", "hm_16", 3, WHITE, 0.9), 0, third), wide(text("stats", (8, 128, 182, 16), "", "hm_16", 3, (205, 205, 205), 0.85), 0, third),
        wide(text("detail", (8, 144, 182, 16), "", "hm_16", 3, (205, 205, 205), 0.85), 0, third)], hidden=True), (i % 3) * third - 1, third)


cards = page("Cards", [
    image("bg0", None, GAME + "BG_pregrid.png"),
    color("bg1", (0, 54, 640, 384), (52, 46, 44)),
    wide(text("Title", (22, 8, 300, 28), "", "hb_24", 3, (222, 222, 222)), -1, 1),
    wide(text("Subtitle", (330, 14, 290, 20), "", "hm_16", 5, PALE, 0.9), 1)] + [card(i) for i in range(6)] + [
    wide(button("Back", (20, 402, 110, 32), "Back"), -1), wide(button("Previous", (150, 402, 110, 32), "Previous"), -1),
    wide(button("Next", (270, 402, 110, 32), "Next"), -1), wide(button("Track", (400, 402, 110, 32), "Track"), -1),
])

# One root: each page a part of it, shown alone; the script opens the root again to go from one to another.
root = W("RootWindow", "LobbyRoot", None, ["has_script digit {1}", "wide_page digit {240}", "wide_side digit {0}"], [home, listing, room, cards] + over_page() + [
    hidden(list_row("Wide", 558, 292), list_row("Side", 410, 220), player_row, chat_row, choice_row())])
out = ["Project {", '\tname string {"LobbyProject"}', "\thas_script digit {1}", "\tchildren [1] {"]
root.write(out, 2)
out += ["\t}", "}", ""]
with open(OUT, "w") as f:
    f.write("\n".join(out))
