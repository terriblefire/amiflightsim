"""Amiga icons (.info files), drawn here, in the four colours of a Workbench 2 or 3 as it comes."""
import struct

GREY, BLACK, WHITE, BLUE = range(4)
TOOL, PROJECT, DRAWER = 3, 4, 2
NOWHERE = 0x80000000            # let Workbench find a place

SHAPES = {                      # 3 by 5
    "0": ("###", "# #", "# #", "# #", "###"),
    "3": ("###", "  #", "###", "  #", "###"),
    "6": ("###", "#  ", "###", "# #", "###"),
}
PLANE = """\
                 ###
                 # #
  ################ ################
  #                               #
  #################################
             ##       ##
             #  #####  #
             # #     # #
             # # ### # #
             ##  ###  ##
              #       #
               #######
              #   #   #
             ###     ###
             ###     ###"""
LEAF = """\
 ##################
 #               ##
 #  ##########   # #
 #               ####
 #  #############   #
 #                  #
 #  ##########      #
 #                  #
 #  #############   #
 #                  #
 #  ########        #
 #                  #
 ####################"""


class Picture:
    def __init__(self, wide, high, color):
        self.wide, self.high = wide, high
        self.at = [[color] * wide for _ in range(high)]
        for x in range(wide):           # raised
            self.at[0][x], self.at[-1][x] = WHITE, BLACK
        for y in range(high):
            self.at[y][0], self.at[y][-1] = WHITE, BLACK

    def draw(self, x, y, rows, ink, fill=None, scale=1):
        """Shapes of #; with fill, what they enclose from left to right too."""
        for r, row in enumerate(rows):
            for c in range(len(row)):
                inside = fill is not None and "#" in row[:c] and "#" in row[c:]
                color = ink if row[c] == "#" else fill if inside else None
                if color is not None:
                    for i in range(scale):
                        self.at[y + r][x + c * scale + i] = color

    def pack(self):
        words = (self.wide + 15) // 16
        planes = b""
        for bit in (1, 2):
            for row in self.at:
                n = sum(1 << (words * 16 - 1 - x) for x, c in enumerate(row) if c & bit)
                planes += n.to_bytes(words * 2, "big")
        return struct.pack(">5hI2BI", 0, 0, self.wide, self.high, 2, 1, 3, 0, 0) + planes


def aircraft(number=""):
    p = Picture(58, 29 if number else 21, BLUE)
    p.draw(11, 3, PLANE.splitlines(), BLACK, WHITE)
    for i, c in enumerate(number):
        p.draw(18 + i * 8, 21, SHAPES[c], WHITE, scale=2)
    return p


def leaf():
    p = Picture(34, 19, GREY)
    p.draw(6, 3, LEAF.splitlines(), BLACK, WHITE)
    return p


def icon(kind, picture, x=NOWHERE, y=NOWHERE, stack=0, opens="", window=None):
    """The .info file. opens: the program for a project; window: left, top, width, height of a drawer's."""
    gadget = struct.pack(">I4h3H5IHI", 0, 0, 0, picture.wide, picture.high, 4, 3, 1, 1, 0, 0, 0, 0, 0, 1)
    out = struct.pack(">2H", 0xe310, 1) + gadget + struct.pack(
        ">2B7I", kind, 0, bool(opens), 0, x, y, bool(window), 0, stack)
    if window:
        out += struct.pack(">4h2B7I4hH2i", *window, 255, 255, 0, 0x0240027f, 0, 0, 0, 0, 0, 90, 40, -1, -1, 1, 0, 0)
    out += picture.pack()
    if opens:
        out += struct.pack(">I", len(opens) + 1) + opens.encode("latin-1") + b"\0"
    if window:
        out += struct.pack(">IH", 1, 1) # only what has an icon, by icon
    return out
