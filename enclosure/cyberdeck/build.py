"""Generate the Wiredo desk cyberdeck STLs. All dimensions are in millimeters."""

import math
from pathlib import Path
import sys

import manifold3d as cad
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from enclosure import build as board  # Existing E32R32P mounting and connector geometry.

OUT = Path(__file__).resolve().parent
S = cad.Manifold
box, disk, slab, union = board.box, board.disk, board.slab, board.union
SEAM = board.SEAM
BACK = 17.4
WALL = 2.45
SKIN = 1.65
EPS = 0.03
BOTTOM = -20.0
LEAN = 21.0
Z_SLOPE = math.tan(math.radians(LEAN))
CASE_SCREWS = [(-54.2, -10.5), (54.2, -10.5), (-52.5, 54.0), (52.5, 54.0)]
COVER_SEAT = 14.35

# Asymmetric armor with a USB access waist on the right.
OUTLINE = [
    (-61.0, BOTTOM), (54.0, BOTTOM), (63.0, -11.0), (63.0, 15.2),
    (54.1, 22.8), (54.1, 42.2), (63.0, 48.8), (63.0, 55.8),
    (54.8, 64.0), (-59.0, 64.0), (-71.0, 52.0), (-71.0, -9.0),
]

PANEL_Y = -5.15
PANEL_W = 86.8
PANEL_H = 16.3
PANEL_POST_X = (-46.8, 46.8)
PANEL_SEAT = 3.8

AXLE_Y = 41.5
AXLE_Z = 24.7
SWING = 49.0
RAIL_SCREWS = (-23.0, 23.0)
RAIL_SCREW_Y = 52.7
RAIL_SCREW_SEAT = 21.5
STOP_X = (-29.2, 29.2)
# The deployed foot is trimmed to the same plane as the front of the case.
FOOT_END = -15.0


def polygon(points):
    return cad.CrossSection([points], cad.FillRule.EvenOdd)


def octagon(x0, x1, y0, y1, corner):
    return polygon([(x0 + corner, y0), (x1 - corner, y0), (x1, y0 + corner),
                    (x1, y1 - corner), (x1 - corner, y1), (x0 + corner, y1),
                    (x0, y1 - corner), (x0, y0 + corner)])


def outline(inset=0):
    section = polygon(OUTLINE)
    return section.offset(-inset, cad.JoinType.Miter) if inset else section


def desk_foot(solid, inset=0):
    normal = (0, 1, -Z_SLOPE)
    return solid.trim_by_plane(normal, BOTTOM / math.hypot(1, Z_SLOPE) + inset)


def armor_edge(solid, at_z, facing, bevel):
    # Clip only the outside convex edges; keep the port waist square.
    hull = outline().hull().to_polygons()[0]
    for a, b in zip(hull, np.roll(hull, -1, axis=0)):
        nx, ny = (b - a)[::-1] * (-1, 1)
        nx, ny = np.array((nx, ny)) / math.hypot(nx, ny)
        offset = nx * a[0] + ny * a[1] + facing * at_z + bevel
        solid = solid.trim_by_plane((nx, ny, facing), offset / math.sqrt(2))
    return solid


def panel_face(clearance=0):
    return octagon(-PANEL_W / 2 - clearance, PANEL_W / 2 + clearance,
                   PANEL_Y - PANEL_H / 2 - clearance, PANEL_Y + PANEL_H / 2 + clearance,
                   2.15)


def shoulder_lines():
    # Angled flutes recessed into the print face. These are closed-bottom details.
    holes = []
    for y in (18, 24.1, 30.2, 36.3, 42.4, 48.5):
        holes.append(slab(polygon([(-65.5, y), (-46.5, y), (-43.9, y + 2.5),
                                   (-62.9, y + 2.5)]), -EPS, 0.70))
    for y in (9.5, 14.9, 20.3, 43.8, 49.2, 54.6):
        holes.append(slab(polygon([(41.0, y), (50.0, y), (52.5, y + 2.5),
                                   (43.5, y + 2.5)]), -EPS, 0.70))
    for x in (-61, 48):
        points = [(x, -12.3), (x + 8.5, -12.3), (x + 11.6, -7.5), (x + 3.1, -7.5)]
        holes.append(slab(polygon(points), -EPS, 0.58))
    return union(holes)


def deck_mark():
    # Single-stroke lettering with bevel-free, printable recesses.
    letters = (
        [(0, 1), (.2, 0), (.5, .47), (.8, 0), (1, 1)],                   # W
        [(.5, 0), (.5, 1)],                                               # I
        [(0, 0), (0, 1), (.82, 1), (1, .84), (1, .64), (.82, .5),
         (0, .5), (1, 0)],                                               # R
        [(1, 1), (0, 1), (0, .5), (.75, .5), (0, .5), (0, 0), (1, 0)],   # E
        [(0, 0), (0, 1), (.72, 1), (1, .79), (1, .22), (.72, 0), (0, 0)], # D
        [(.17, 0), (0, .17), (0, .83), (.17, 1), (.83, 1), (1, .83),
         (1, .17), (.83, 0), (.17, 0)],                                   # O
    )
    strokes = []
    for x, letter in zip(np.linspace(-12, 4.5, 6), letters):
        points = np.array(letter) * (2.12, 2.65) + (x, 59.72)
        for start, end in zip(points, points[1:]):
            direction = end - start
            normal = np.array((-direction[1], direction[0])) * (0.32 / np.linalg.norm(direction))
            strokes.append(polygon([start - normal, end - normal, end + normal, start + normal]))
        for px, py in points:
            strokes.append(cad.CrossSection.circle(0.32, 16).translate((px, py)))
    return slab(cad.CrossSection.batch_boolean(strokes, cad.OpType.Add), -EPS, 0.6)


def screen_aperture():
    # The touch area retains the E32R32P's measured offset.
    face = slab(board.rounded(70.5, 53.0, 1.1, board.WINDOW_X), -1, EPS)
    throat = slab(board.rounded(67.4, 51.2, 0.3, board.WINDOW_X), 1.22, 2.25)
    return S.batch_hull([face, throat])


def front():
    exterior = desk_foot(armor_edge(slab(outline(), 0, SEAM), 0, 1, 1.45))
    cavity = desk_foot(slab(outline(WALL), SKIN, SEAM + EPS), WALL)
    shell = exterior - cavity
    support = box(board.USB_SEAT_X - board.USB_LIP, 54.2, board.BOARD_Y - 6, board.BOARD_Y + 6,
                  SKIN - EPS, board.USB_Z - 3.7)
    shell += exterior ^ (board.usb_collar() + support)

    bosses = [disk(x, y, SKIN - EPS, board.PCB_FRONT - SKIN + EPS, 6.1)
              for x, y in board.BOARD_HOLES]
    bosses += [disk(x, y, SKIN - EPS, SEAM - SKIN + EPS, 7.8) for x, y in CASE_SCREWS]
    bosses += [disk(x, PANEL_Y, SKIN - EPS, PANEL_SEAT - SKIN + EPS, 5.6)
               for x in PANEL_POST_X]
    shell += exterior ^ union(bosses)

    holes = [disk(x, y, 1.35, board.PCB_FRONT - 1.35 + EPS, 2.65)
             for x, y in board.BOARD_HOLES]
    holes += [disk(x, y, 1.7, SEAM - 1.7 + EPS, 2.65) for x, y in CASE_SCREWS]
    holes += [disk(x, PANEL_Y, 0.72, PANEL_SEAT, 2.18) for x in PANEL_POST_X]
    return (shell - union(holes) - screen_aperture() - board.usb_access() - shoulder_lines() - deck_mark()
            - slab(panel_face(0.31), -EPS, 2.70))


def control_panel():
    face = slab(panel_face(), 0, 2.45)
    # The blank face is thin enough to drill. The two hidden mounting ears
    # thicken the ends and leave the middle available for the user's buttons.
    wings = []
    for sign in (-1, 1):
        root = octagon(37.8, 43.25, PANEL_Y - 4.1, PANEL_Y + 4.1, 1.25)
        tip = octagon(38.1, 49.6, PANEL_Y - 3.3, PANEL_Y + 3.3, 1.1)
        wing = S.batch_hull([slab(root, 2.40, 2.44), slab(tip, PANEL_SEAT, 5.8)])
        # Anything outside the front cutout starts at the back of the posts.
        wing = (wing ^ slab(panel_face(), 2.38, 6)) + (wing ^ box(0, 52, -20, 0, PANEL_SEAT, 7))
        wings.append(wing if sign == 1 else wing.mirror((1, 0, 0)))
    panel = face + union(wings)
    return panel - union([disk(x, PANEL_Y, PANEL_SEAT - EPS, 2.1, 2.85) for x in PANEL_POST_X])


def rear():
    exterior = desk_foot(armor_edge(slab(outline(), SEAM, BACK), BACK, -1, 0.8))
    cavity = desk_foot(slab(outline(WALL), SEAM - EPS, BACK - 2.65), WALL)
    shell = exterior - cavity
    bosses = [disk(x, y, SEAM, BACK - SEAM, 7.8) for x, y in CASE_SCREWS]
    bosses += [disk(x, RAIL_SCREW_Y, 13.15, BACK - 13.15, 8.2) for x in RAIL_SCREWS]
    shell += exterior ^ (union(bosses) + board.usb_collar())
    holes = []
    for x, y in CASE_SCREWS:
        holes.extend((disk(x, y, SEAM - EPS, BACK - SEAM + 2*EPS, 3.4),
                      disk(x, y, COVER_SEAT, BACK - COVER_SEAT + EPS, 6.3)))
    holes += [disk(x, RAIL_SCREW_Y, 13.65, BACK - 13.65 + EPS, 2.65)
              for x in RAIL_SCREWS]
    return shell - union(holes) - board.usb_access() - board.button_access() - board.led_window()


def axle(x0, x1, radius):
    return S.cylinder(x1 - x0, radius, circular_segments=72).rotate((0, 90, 0)).translate(
        (x0, AXLE_Y, AXLE_Z))


def arc(radius, start, stop, steps=20):
    angles = np.radians(np.linspace(start, stop, steps))
    return [(AXLE_Y + radius * math.cos(a), AXLE_Z + radius * math.sin(a)) for a in angles]


def sector(x, width, inner, outer, theta1, theta2):
    return board.crosswise_profile(arc(outer, theta1, theta2) +
                                   arc(inner, theta2, theta1), x, width)


def hinge_rail():
    bar = slab(octagon(-42, 42, 45.5, 57.5, 2.7), BACK, RAIL_SCREW_SEAT + 0.35)
    ears = []
    for side in (-1, 1):
        ear = axle(35.60, 41.70, 5.85)
        root = board.crosswise_profile([(40.0, BACK), (51.0, BACK), (50.8, 21.7),
                                        (43.6, 27.1), (40.0, 25.3)], 38.65, 6.1)
        bore = axle(35.50, 41.80, 1.73)
        ear = (ear + root) - bore
        ears.append(ear if side == 1 else ear.mirror((1, 0, 0)))
    stops = [sector(x, 6.0, 6.25, 10.2, -44, 21) for x in STOP_X]
    stop_roots = [box(x - 3.0, x + 3.0, 47.8, 52.2, BACK, 22.85) for x in STOP_X]
    return (bar + union(ears + stops + stop_roots) - axle(-35.59, 35.59, 6.18)
            - union([disk(x, RAIL_SCREW_Y, BACK - EPS, 14, 1.68 * 2) for x in RAIL_SCREWS]))


def hinge_pose(solid, angle):
    return solid.translate((0, -AXLE_Y, -AXLE_Z)).rotate((-angle, 0, 0)).translate(
        (0, AXLE_Y, AXLE_Z))


def kickstand():
    # An open U frame leaves the LED and electronics accessible when folded.
    supports = []
    for side in (-1, 1):
        rail = polygon([(26.8, 43.3), (35.2, 43.3), (35.2, 16.0), (32.6, 5.1),
                        (32.6, -9.5), (24.1, -12.1), (24.1, 3.9), (26.8, 17.0)])
        side_frame = (slab(rail, 22.0, 27.1) + axle(25.95, 35.20, 5.85)
                      - axle(27.1, 35.25, 1.32))
        supports.append(side_frame if side == 1 else side_frame.mirror((1, 0, 0)))
    toe = slab(octagon(-34.2, 34.2, FOOT_END, -5.0, 2.4), 22.0, 27.1)
    toes = [box(x - 4.0, x + 4.0, FOOT_END, -9.5, 22.0, 25.0)
            for x in (-28.0, 28.0)]
    keys = [sector(x, 5.0, 4.3, 9.55, 70, 87) for x in STOP_X]
    stand = union([toe] + toes + supports + keys).trim_by_plane((0, 0, 1), 22.0)
    return hinge_pose(desk_foot(hinge_pose(stand, SWING)), -SWING)


def check_fit(bezel, cover, panel, rail, stand):
    parts = (bezel, cover, panel, rail, stand)
    for i, first in enumerate(parts):
        for second in parts[i+1:]:
            assert (first ^ second).volume() < 0.003
    for offset in np.linspace(0, 10, 21):
        assert (bezel ^ panel.translate((0, 0, float(offset)))).volume() < 0.001

    pcb = box(-46.85, 46.85, board.BOARD_Y - 27.52, board.BOARD_Y + 27.52,
              board.PCB_FRONT + EPS, board.PCB_BACK)
    assert ((bezel + cover + panel) ^ pcb).volume() < 0.001
    connector = board.usb_profile(9.15, 3.35, 0.90, board.USB_X - 0.4, board.USB_X + 0.4)
    grip = board.usb_profile(12.35, 6.50, 0.15, board.USB_SEAT_X + EPS, 65)
    assert ((bezel + cover) ^ (connector + grip)).volume() < 0.001
    for y in board.BUTTON_ROWS:
        assert not (cover + rail + stand).ray_cast((board.BUTTON_X, y, 8.45),
                                                   (board.BUTTON_X, y, 52))
    angle = math.radians(board.LED_ANGLE)
    end = (board.LED[0], board.LED[1] + 45 * math.sin(angle),
           board.LED[2] + 45 * math.cos(angle))
    for travel in np.linspace(0, SWING, 51):
        leg = hinge_pose(stand, float(travel))
        assert ((bezel + cover + rail) ^ leg).volume() < 0.01, travel
        assert not (cover + rail + leg).ray_cast(board.LED, end)
    assert (rail ^ hinge_pose(stand, SWING + 1.5)).volume() > 0.3
    deployed = hinge_pose(stand, SWING)
    for solid in (bezel, cover, deployed):
        z = solid.rotate((90 + LEAN, 0, 0)).bounding_box()[2]
        assert abs(z - BOTTOM * math.cos(math.radians(LEAN))) < 0.01, z


def main():
    bezel, cover, panel, rail, stand = front(), rear(), control_panel(), hinge_rail(), kickstand()
    check_fit(bezel, cover, panel, rail, stand)
    for name, part, orientation in (
        ("front-shell", bezel, 0), ("rear-shell", cover, 180),
        ("blank-control-panel", panel, 0), ("hinge-rail", rail, 0),
        ("folding-kickstand", stand, 0),
    ):
        mesh = board.mesh_for(board.print_orientation(part.simplify(0.003), orientation))
        mesh.export(OUT / (name + ".stl"))
        print(f"{name}: {np.round(mesh.extents, 2)} mm, {mesh.volume/1000:.1f} cm³")


if __name__ == "__main__":
    main()
