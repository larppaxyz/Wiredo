"""Build the E32R32P enclosure in millimeters with manifold3d and trimesh."""
import math
from pathlib import Path

import manifold3d as cad
import numpy as np
import trimesh

OUT = Path(__file__).resolve().parent

# Viewed from the front in landscape, with USB on the right and y pointing up.
# z increases from the outer bezel face toward the rear.
WIDTH = 108.4
HEIGHT = 63.5
SEAM = 9.5
WALL = 2.4
LEAN = 15
BACK_DEPTH = 16.6
CORNER = 4.8

BOARD_Y = HEIGHT / 2 + 0.7
PCB_FRONT = 6.10
PCB_BACK = PCB_FRONT + 1.60
WINDOW_X = -93.70 / 2 + 10.62 + 66.80 / 2
USB_X = 93.70 / 2
USB_Z = PCB_BACK + 1.58  # Center of the connector shell in the side drawing.
USB_SEAT_X = USB_X + 1.05
USB_LIP = 0.90
BUTTON_X = USB_X - 3.26
BUTTON_ROWS = (BOARD_Y - 13.60, BOARD_Y + 13.60)
LED = (2.25, BOARD_Y, 9.4)  # From the manufacturer's rear photograph.
LED_ANGLE = 31

# Allow for a protected/rewrapped cylindrical cell body and separate wire exit.
BATTERY_LENGTH = 72.0
BATTERY_DIAMETER = 19.5
BATTERY_Y = 19.3
BATTERY_Z = 24.0
POD_WIDTH = 83.6
POD_BOTTOM = 4.25
POD_TOP = 33.25
OPENING_WIDTH = 79.0
OPENING_BOTTOM = 6.65
OPENING_TOP = 31.05
INNER_BACK = BACK_DEPTH - WALL
LATCH_X = -12.0
HOOK_X = (-24.0, 24.0)

FOOT_SLOPE = math.tan(math.radians(LEAN))
SMALL = 0.03
SOLID = cad.Manifold
BOARD_HOLES = [(x, BOARD_Y + dy) for x in (-43.35, 43.35) for dy in (-24, 24)]
CASE_HOLES = [(x, y) for x in (-50.55, 50.55) for y in (8.9, 54.6)]
SCREW_SEAT = 14.1


def box(x0, x1, y0, y1, z0, z1):
    return SOLID.cube((x1 - x0, y1 - y0, z1 - z0)).translate((x0, y0, z0))


def disk(x, y, z, height, diameter):
    return SOLID.cylinder(height, diameter / 2, circular_segments=64).translate((x, y, z))


def rounded(width, height, radius, x=0, y=BOARD_Y):
    core = cad.CrossSection.square((width - 2 * radius, height - 2 * radius), True)
    return core.offset(radius, cad.JoinType.Round, circular_segments=72).translate((x, y))


def outline(inset=0):
    return rounded(WIDTH - 2 * inset, HEIGHT - 2 * inset, CORNER - inset, y=HEIGHT / 2)


def slab(section, z0, z1):
    return section.extrude(z1 - z0).translate((0, 0, z0))


def union(parts):
    return SOLID.batch_boolean(parts, cad.OpType.Add)


def foot_limit(solid, offset=0):
    # y - z*tan(LEAN) >= offset measured normal to the foot.
    return solid.trim_by_plane((0, 1, -FOOT_SLOPE), offset)


def usb_profile(width, height, radius, x0, x1):
    section = rounded(width, height, radius, 0, 0)
    return section.extrude(x1 - x0).transform(
        ((0, 0, 1, x0), (1, 0, 0, BOARD_Y), (0, 1, 0, USB_Z))
    )


def usb_collar():
    return usb_profile(15.5, 9.7, 2.0, USB_SEAT_X - USB_LIP, WIDTH / 2)


def usb_access():
    # Only the metal shell passes through the small slot. The external
    # pocket admits the cable grip nearly to the receptacle mating face.
    slot = usb_profile(9.6, 4.1, 0.85, USB_X - 0.15, WIDTH / 2 + 1)
    seat = usb_profile(13.0, 7.2, 1.05, USB_SEAT_X, USB_SEAT_X + SMALL)
    mouth = usb_profile(13.7, 7.9, 1.4, WIDTH / 2, WIDTH / 2 + 1)
    return slot + SOLID.batch_hull([seat, mouth])


def button_access():
    # Both tactile switches are actuated perpendicular to the back of the PCB.
    return union([disk(BUTTON_X, y, 8.4, 42, 2.0) for y in BUTTON_ROWS])


def front():
    face = slab(outline(0.55), 0, 0.03)
    rim = slab(outline(), 0.58, SEAM)
    exterior = foot_limit(SOLID.batch_hull([face, rim]))
    cavity = foot_limit(slab(outline(WALL), 1.6, SEAM + SMALL), WALL)
    shell = exterior - cavity
    # Support the forward half of the USB collar from the face plate.
    collar_support = box(USB_SEAT_X - USB_LIP, WIDTH / 2, BOARD_Y - 6.0, BOARD_Y + 6.0,
                         1.55, USB_Z - 3.7)
    shell += exterior ^ (usb_collar() + collar_support)

    mounts = [disk(x, y, 1.55, PCB_FRONT - 1.55, 6.0) for x, y in BOARD_HOLES]
    mounts += [disk(x, y, 1.55, SEAM - 1.55, 6.6) for x, y in CASE_HOLES]
    shell += union(mounts)

    # A wider entry at the front gives the stylus more room near the screen edges.
    lip = slab(rounded(69.0, 52.8, 1.1, WINDOW_X), -1, 0.035)
    throat = slab(rounded(67.4, 51.2, 0.3, WINDOW_X), 0.835, 2.2)
    shell -= SOLID.batch_hull([lip, throat]) + throat
    shell -= usb_access()

    bores = [disk(x, y, 1.4, PCB_FRONT - 1.4 + SMALL, 2.65) for x, y in BOARD_HOLES]
    bores += [disk(x, y, 2.0, SEAM - 2.0 + SMALL, 2.65) for x, y in CASE_HOLES]
    return shell - union(bores)


def cell_cylinder(length, diameter):
    return SOLID.cylinder(length, diameter / 2, circular_segments=96).rotate((0, 90, 0)).translate(
        (-length / 2, BATTERY_Y, BATTERY_Z)
    )


def battery_seat():
    # Two saddles bed the cylinder against thin battery mounting tape. The front
    # half of each saddle stays open so the cell can be lifted out after wiring.
    radius = BATTERY_DIAMETER / 2 + 0.70
    ribs = [box(x - 5, x + 5, BATTERY_Y - 10.8, BATTERY_Y + 10.8, 19.0, 55)
            for x in (-23, 23)]
    insertion = cell_cylinder(BATTERY_LENGTH + 1.6, radius * 2)
    insertion += box(-BATTERY_LENGTH / 2 - 0.8, BATTERY_LENGTH / 2 + 0.8,
                     BATTERY_Y - radius, BATTERY_Y + radius, 0, BATTERY_Z)
    saddles = union(ribs) - insertion

    ends = []
    for x in (-BATTERY_LENGTH / 2 - 1.6, BATTERY_LENGTH / 2 + 1.6):
        stop = box(x - 1.0, x + 1.0, BATTERY_Y - 6.5, BATTERY_Y + 6.5, 24, 55)
        # Center relief for a pigtail leaving either end of the cell.
        stop -= box(x - 2, x + 2, BATTERY_Y - 3.4, BATTERY_Y + 3.4, 15, BATTERY_Z + 6)
        ends.append(stop)
    return saddles + union(ends)


def led_window():
    # Aim slightly up from the LED so the opening clears the battery shoulder.
    return (slab(rounded(9.4, 5.8, 2.4, 0, 0), 2, 38)
            .rotate((-LED_ANGLE, 0, 0)).translate(LED))


def bezier(p0, p1, p2, p3):
    t = np.linspace(0, 1, 57)[:, None]
    return ((1 - t)**3 * p0 + 3 * (1 - t)**2 * t * p1
            + 3 * (1 - t) * t**2 * p2 + t**3 * p3)


def battery_profile():
    """Side view of the battery bulge, with tangent blends at both ends."""
    radius = BATTERY_DIAMETER / 2 + WALL + 0.85
    angles = np.deg2rad(np.linspace(-16, 66, 110))
    arc = np.column_stack((BATTERY_Y + radius * np.sin(angles),
                           BATTERY_Z + radius * np.cos(angles)))
    lower = bezier(np.array((10, 35.6)), np.array((12, 35.6)),
                   arc[0] - (1.8, 1.8 * -np.tan(angles[0])), arc[0])
    upper = bezier(arc[-1], arc[-1] + (0.87, -0.87 * np.tan(angles[-1])),
                   np.array((32.2, BACK_DEPTH)), np.array((34.6, BACK_DEPTH)))
    return np.concatenate((lower[:-1], arc, upper[1:]))


def back_surface(x, y, profile):
    # Roll the two ends of the holder inward beyond the battery stops.
    transition = np.clip((np.abs(x) - (BATTERY_LENGTH / 2 + 3.4)) / 10, 0, 1)
    fade = 1.0 - transition**2 * (3 - 2 * transition)
    depth = np.interp(y, profile[:, 0], profile[:, 1])
    return BACK_DEPTH + (depth - BACK_DEPTH) * fade


def back_surfaces():
    profile = battery_profile()
    assert np.all(np.diff(profile[:, 0]) > 0)
    x, y = np.meshgrid(np.linspace(-56, 56, 281),
                       np.r_[-4, 0, np.linspace(4, 38, 171), 45, 55, 64, 67])
    outside = back_surface(x, y, profile)
    inside = outside - WALL
    # Offset the curved shell inward by sampling a ball of the wall thickness.
    # Sampling both axes also gives the rounded ends a real wall, even where
    # the surface slopes steeply across the width.
    for radius in WALL * np.sin(np.linspace(0, np.pi / 2, 13)[1:]):
        dz = math.sqrt(max(0, WALL**2 - radius**2))
        for angle in np.linspace(0, math.tau, 48, endpoint=False):
            sample = back_surface(x + radius * math.cos(angle),
                                  y + radius * math.sin(angle), profile) - dz
            np.minimum(inside, sample, out=inside)
    return x, y, outside, inside


def solid_below(x, y, height):
    """Close a sampled height surface to make a manifold Boolean tool."""
    rows, cols = x.shape
    top = np.column_stack((x.ravel(), y.ravel(), height.ravel()))
    base = top.copy()
    base[:, 2] = 0
    count = len(top)
    index = np.arange(count).reshape(rows, cols)
    a, b = index[:-1, :-1].ravel(), index[:-1, 1:].ravel()
    c, d = index[1:, :-1].ravel(), index[1:, 1:].ravel()
    top_faces = np.column_stack((np.r_[a, a], np.r_[b, d], np.r_[d, c]))
    bottom_faces = top_faces[:, ::-1] + count
    edge = np.r_[index[0, :-1], index[:-1, -1], index[-1, :0:-1], index[:0:-1, 0]]
    next_edge = np.roll(edge, -1)
    wall_faces = np.column_stack((np.r_[edge, edge], np.r_[edge + count, next_edge + count],
                                 np.r_[next_edge + count, next_edge]))
    mesh = cad.Mesh64(np.vstack((top, base)),
                      np.vstack((top_faces, bottom_faces, wall_faces)).astype(np.uint64))
    solid = SOLID(mesh)
    assert solid.status() == cad.Error.NoError
    return solid.simplify(0.018)


def battery_opening():
    return rounded(OPENING_WIDTH, OPENING_TOP - OPENING_BOTTOM, 2.4, 0,
                   (OPENING_BOTTOM + OPENING_TOP) / 2)


def rear_plate():
    exterior = foot_limit(slab(outline(), SEAM, BACK_DEPTH))
    # Bevel the edges of the slim panel on three sides, away from the foot.
    for sign in (-1, 1):
        exterior = exterior.trim_by_plane((-sign, 0, -0.5),
                                            -(WIDTH / 2 + 0.5 * BACK_DEPTH - 0.65) /
                                            math.hypot(1, 0.5))
    exterior = exterior.trim_by_plane((0, -1, -1), -(HEIGHT + BACK_DEPTH - 0.65) / math.sqrt(2))
    cavity = foot_limit(slab(outline(WALL), SEAM - SMALL, INNER_BACK), WALL)
    mounts = [disk(x, y, SEAM, 40, 6.8) for x, y in CASE_HOLES]
    shell = exterior - cavity + (exterior ^ (union(mounts) + usb_collar()))

    rear_bores = []
    for x, y in CASE_HOLES:
        rear_bores.extend((disk(x, y, SEAM - SMALL, 32, 3.35),
                           disk(x, y, SCREW_SEAT, 28, 6.15)))
    access = slab(battery_opening(), SEAM - SMALL, BACK_DEPTH + SMALL)
    hook_seats = union([box(x - 3.55, x + 3.55, OPENING_BOTTOM - 1.15,
                            OPENING_BOTTOM + SMALL, SEAM - SMALL, INNER_BACK + SMALL)
                        for x in HOOK_X])
    latch_entry = crosswise_profile(
        [(OPENING_TOP - 0.1, BACK_DEPTH - 0.9), (OPENING_TOP + 0.34, BACK_DEPTH),
         (OPENING_TOP + 0.34, BACK_DEPTH + SMALL), (OPENING_TOP - 0.1, BACK_DEPTH + SMALL)],
        LATCH_X, 8.5)
    return (shell - union(rear_bores) - usb_access() - button_access() - led_window()
            - access - hook_seats - latch_entry)


def crosswise_profile(points, x, width):
    """Extrude a polygon in the y-z plane, centered on x."""
    section = cad.CrossSection([points], cad.FillRule.EvenOdd)
    return section.extrude(width).transform(
        ((0, 0, 1, x - width / 2), (1, 0, 0, 0), (0, 1, 0, 0))
    )


def bottom_hooks():
    # Hook the bottom edge before pushing the top inward. The sloped noses
    # guide the hooks through the opening with the holder tilted.
    edge = OPENING_BOTTOM
    section = [(edge + 0.26, 19.5), (edge - 0.40, 20.8),
               (edge + 0.28, 16.65), (edge + 0.28, 13.95),
               (edge - 0.90, 13.95), (edge - 0.35, 12.95),
               (edge + 1.65, 12.95), (edge + 1.88, 16.4),
               (edge + 1.7, 19.4)]
    return union([crosswise_profile(section, x, 6.5) for x in HOOK_X])


def latch():
    # A cantilever on the inside of the shoulder, released by pushing its
    # paddle toward the battery. The spring and paddle print with the holder.
    edge = OPENING_TOP
    spring = crosswise_profile(
        [(edge - 1.42, 13.20), (edge - 0.25, 12.95), (edge + 0.77, 13.88),
         (edge + 0.77, 14.0), (edge - 0.25, 14.0), (edge - 0.25, 26.0),
         (edge + 0.43, 28.1), (edge - 0.18, 30.0), (edge - 1.78, 29.45),
         (edge - 1.42, 26.4)], LATCH_X, 7.0)
    paddle = crosswise_profile(
        [(edge - 0.85, 18.5), (edge + 1.90, 19.8), (edge + 2.32, 21.1),
         (edge + 2.20, 23.65), (edge + 1.58, 24.3), (edge - 0.85, 24.6)],
        LATCH_X, 7.6)
    return spring + paddle


def battery_holder():
    center_y = (POD_TOP + POD_BOTTOM) / 2
    height = POD_TOP - POD_BOTTOM
    outside_shape = rounded(POD_WIDTH, height, 3.5, 0, center_y)
    inside_shape = rounded(POD_WIDTH - 2 * WALL, height - 2 * WALL, 1.1, 0, center_y)
    x, y, outside, inside = back_surfaces()
    exterior = foot_limit(slab(outside_shape, BACK_DEPTH, 50) ^ solid_below(x, y, outside))
    cavity = foot_limit(slab(inside_shape, BACK_DEPTH - SMALL, 50) ^ solid_below(x, y, inside), WALL)
    shell = exterior - cavity + (exterior ^ battery_seat())
    # Clear both sides of the cantilever and expose its release paddle at
    # the top. The window ends ahead of the spring's integral root.
    relief = box(LATCH_X - 4.4, LATCH_X + 4.4, 27.5, 36, BACK_DEPTH - SMALL, 27.2)
    shell -= relief
    return shell + bottom_hooks() + latch()


def mesh_for(solid):
    data = solid.to_mesh64()
    mesh = trimesh.Trimesh(vertices=np.asarray(data.vert_properties)[:, :3],
                           faces=np.asarray(data.tri_verts), process=True)
    assert solid.status() == cad.Error.NoError
    assert len(solid.decompose()) == 1
    assert mesh.is_volume
    return mesh


def print_orientation(solid, angle=0):
    rotated = solid.rotate((angle, 0, 0))
    z0 = rotated.bounding_box()[2]
    return rotated.translate((0, 0, -z0))


def main():
    bezel, cover, holder = front(), rear_plate(), battery_holder()
    assert (bezel ^ cover).volume() < 0.001
    assert ((bezel + cover) ^ holder).volume() < 0.001
    # Clearance checks for the PCB outline and the full cylindrical wrapper.
    pcb = box(-46.85, 46.85, BOARD_Y - 27.52, BOARD_Y + 27.52,
              PCB_FRONT + SMALL, PCB_BACK)
    assert ((bezel + cover) ^ pcb).volume() < 0.001
    cell = cell_cylinder(BATTERY_LENGTH, BATTERY_DIAMETER)
    assert ((bezel + cover + holder) ^ cell).volume() < 0.001
    for offset in range(1, 29):
        assert (holder ^ cell.translate((0, 0, -offset))).volume() < 0.001
    angle = math.radians(LED_ANGLE)
    assert not (cover + holder).ray_cast(
        LED, (LED[0], LED[1] + 37 * math.sin(angle), LED[2] + 37 * math.cos(angle)))
    for x, y in CASE_HOLES:
        assert not bezel.ray_cast((x, y, SEAM + SMALL), (x, y, 2.1))
        assert len(bezel.ray_cast((x, y, -1), (x, y, 1))) == 1
        assert not cover.ray_cast((x, y, SEAM - 1), (x, y, 25))

    case = bezel + cover + holder
    # Nominal receptacle and fully seated cable, using the available grip width.
    connector = usb_profile(9.15, 3.35, 0.9, USB_X - 0.4, USB_X + 0.4)
    grip = usb_profile(12.35, 6.50, 0.15, USB_SEAT_X + SMALL, WIDTH / 2 + 2)
    assert (case ^ (connector + grip)).volume() < 0.001
    for y in BUTTON_ROWS:
        assert not case.ray_cast((BUTTON_X, y, 8.45), (BUTTON_X, y, 50))
        assert (case ^ disk(BUTTON_X, y, 8.45, 41.5, 1.6)).volume() < 0.001
    for name, solid in (("front-bezel", print_orientation(bezel)),
                        ("rear-backplate", print_orientation(cover, 180)),
                        ("snap-on-battery-holder", print_orientation(holder, 90 + LEAN))):
        mesh = mesh_for(solid)
        mesh.export(OUT / f"{name}.stl")
        print(f"{name}: {len(mesh.faces)} faces, {mesh.volume / 1000:.1f} cm³,"
              f" print bounds {np.round(mesh.extents, 2)} mm")

    fit_frame = foot_limit(slab(outline(), 0, 1.6)) - slab(
        rounded(67.4, 51.2, 0.3, WINDOW_X), -1, 3
    )
    # A quick gauge for the window and PCB hole positions, using through holes.
    fit_frame -= union([disk(x, y, -1, 4, 3.35) for x, y in BOARD_HOLES])
    mesh_for(fit_frame).export(OUT / "screen-fit-gauge.stl")


if __name__ == "__main__":
    main()
