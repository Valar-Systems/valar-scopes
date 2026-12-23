"""Model the USB-C panel-mount extension cable in the Blipscope V5 model (Fusion "Blipscope V5").

From photos of the kit's cable: a flat ribbon of five round black wires bonded side by
side, a 90-degree USB-C plug at the board end (the plug stands straight out of the
ribbon's flat face, its wide side across the ribbon), black heat-shrink at both ends,
and a straight panel-mount USB-C socket with a mounting plate at the other end.
Dimensions: measured by the owner, 10 mm from the plug's tip to the back of its overmold
(calipers, 2026-12-03); estimates for the rest: ribbon 5 x 1.8 mm wires (9 mm wide), the
standard 8.25 x 2.4 mm plug shell (6.65 mm exposed), ~10 cm overall.

Builds a new root component 'usb-cable' and hides the old 'USB-connector:1' (its panel
end is reused: the old body is copied and cut off behind the panel housing, so the
plate and its screw holes sit exactly where the port block's screws expect them).
The plug is seated in the board's USB-C socket, found from the model; the ribbon
leaves along the board's back normal, rises in a hump behind the board and comes back
down into the panel mount ("like a roller coaster"), as lines and fixed-radius arcs.
Re-running rebuilds 'usb-cable'.

Writes its report to %TEMP%/blip_usb_cable.txt (the MCP's print capture can be empty).
"""
import adsk.core, adsk.fusion, math, os, tempfile, traceback

OUT = os.path.join(tempfile.gettempdir(), 'blip_usb_cable.txt')
WIRE_D = 1.8          # each of the five wires (mm)
WIRES = 5
PLUG_W, PLUG_T, PLUG_IN = 8.25, 2.4, 6.65  # USB-C plug shell width, thickness, exposed length
PLUG_TIP_TO_BACK = 10.0                    # measured: plug tip to the back of the overmold
PLUG_GAP = 0.2                             # the overmold stops this far short of the socket's face
OVERMOLD = (10.6, 6.0, PLUG_TIP_TO_BACK - PLUG_IN)   # across x, along the board normal, along the plug axis
SLEEVE_T, SLEEVE_PLUG, SLEEVE_PANEL = 2.6, 5.0, 8.0    # heat-shrink thickness and lengths
HUMP_TOP = 20.0       # top of the hump (z, mm); the antenna lead runs higher up, behind the board's top
R_TURN, R_TOP = 3.0, 3.0   # bend radii (mm): lines and arcs, so no bend is tighter than the wires allow
PANEL_BACK_Y = 9.85   # where the old body's stub met the panel housing
BLACK, METAL = 'Plastic - Matte (Black)', 'Steel - Satin'

log = []


def P(x, y, z):
    return adsk.core.Point3D.create(x / 10, y / 10, z / 10)


def V(x, y, z):
    v = adsk.core.Vector3D.create(x, y, z); v.normalize(); return v


def add(p, v, s):
    return (p[0] + v[0] * s, p[1] + v[1] * s, p[2] + v[2] * s)


def box(tbm, center, ldir, wdir, l, w, h):
    obb = adsk.core.OrientedBoundingBox3D.create(P(*center), V(*ldir), V(*wdir), l / 10, w / 10, h / 10)
    return tbm.createBox(obb)


def appearance(design, app, name):
    ap = design.appearances.itemByName(name)
    if ap: return ap
    lib = [l for l in app.materialLibraries if l.name == 'Fusion Appearance Library'][0]
    return design.appearances.addByCopy(lib.appearances.itemByName(name), name)


def socket_frame(root):
    """Opening centre O of the board's USB-C socket, its axis a (into the socket) and the board's back normal n.

    The socket lies in the board's plane with its width along x, so its axis is the in-plane direction
    perpendicular to x. It overhangs the board's bottom edge, so the opening is its lowest end and a points up.
    """
    pcb = [o for o in root.allOccurrences if o.name.startswith('ESP32S3_SPI_GC9A01 PCB')][0].bRepBodies.item(0)
    big = max((f for f in pcb.faces if isinstance(f.geometry, adsk.core.Plane)), key=lambda f: f.area)
    _, nf = big.evaluator.getNormalAtPoint(big.pointOnFace)
    n = (0.0, abs(nf.y), -nf.z if nf.y < 0 else nf.z)        # the board's back normal, pointing to +y (the back plate)
    a = (0.0, -n[2], n[1]) if n[1] > 0 else (0.0, n[2], -n[1])
    if a[2] < 0: a = (0.0, -a[1], -a[2])                       # into the socket = up
    occ = [o for o in root.allOccurrences if o.name.startswith('TYPE-C_16P')][0]
    bodies = [b for o in [occ] + list(occ.childOccurrences) for b in o.bRepBodies]
    pts = [(v.geometry.x * 10, v.geometry.y * 10, v.geometry.z * 10) for b in bodies for v in b.vertices]
    dot = lambda p, d: p[0] * d[0] + p[1] * d[1] + p[2] * d[2]
    lo = min(dot(p, a) for p in pts)
    xs, ns = [p[0] for p in pts], [dot(p, n) for p in pts]
    mid_x, mid_n = (min(xs) + max(xs)) / 2, (min(ns) + max(ns)) / 2
    # O = mid_x * x + mid_n * n + lo * a  (x, n and a are orthonormal)
    O = (mid_x, mid_n * n[1] + lo * a[1], mid_n * n[2] + lo * a[2])
    return O, a, n


def wire_path(S0, n, E1, E0):
    """The roller coaster in the y-z plane as ('line', a, b) / ('arc', a, mid, b) pieces of (y, z):
    out of the plug along n, a turn to straight up, up to HUMP_TOP, over the top, down,
    and a turn into the panel mount along +y."""
    yz = lambda p: (p[1], p[2])
    s0, s1 = yz(S0), yz(add(S0, n, SLEEVE_PLUG + 1.0))
    left = (-n[2], n[1])                              # n turned 90 degrees towards up
    c1 = (s1[0] + R_TURN * left[0], s1[1] + R_TURN * left[1])
    a0 = math.atan2(s1[1] - c1[1], s1[0] - c1[0])
    a1 = (c1[0] + R_TURN, c1[1])                      # heading straight up
    m1 = (c1[0] + R_TURN * math.cos(a0 / 2), c1[1] + R_TURN * math.sin(a0 / 2))
    yu = a1[0]
    r_top = min(R_TOP, (E1[1] - R_TURN - yu) / 2)     # as round as the room before the panel sleeve allows
    if r_top < 1.0:
        raise RuntimeError('no room for the hump: top bend radius %.2f mm' % r_top)
    yd = yu + 2 * r_top
    top_c = (yu + r_top, HUMP_TOP - r_top)
    c3 = (yd + R_TURN, E1[2] + R_TURN)
    end3 = (yd + R_TURN, E1[2])
    if end3[0] > E1[1]:
        raise RuntimeError('no room for the bottom turn before the panel sleeve: %.2f > %.2f' % (end3[0], E1[1]))
    m3 = (c3[0] + R_TURN * math.cos(math.radians(225)), c3[1] + R_TURN * math.sin(math.radians(225)))
    return [('line', s0, s1), ('arc', s1, m1, a1), ('line', a1, (yu, top_c[1])),
            ('arc', (yu, top_c[1]), (top_c[0], HUMP_TOP), (yd, top_c[1])), ('line', (yd, top_c[1]), (yd, c3[1])),
            ('arc', (yd, c3[1]), m3, end3), ('line', end3, (E0[1], E0[2]))]


def piece_length(pc):
    if pc[0] == 'line':
        return math.dist(pc[1], pc[2])
    (ax, ay), (bx, by), (cx, cy) = pc[1], pc[2], pc[3]
    d = 2 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by))
    ux = ((ax*ax + ay*ay) * (by - cy) + (bx*bx + by*by) * (cy - ay) + (cx*cx + cy*cy) * (ay - by)) / d
    uy = ((ax*ax + ay*ay) * (cx - bx) + (bx*bx + by*by) * (ax - cx) + (cx*cx + cy*cy) * (bx - ax)) / d
    r = math.dist((ux, uy), pc[1])
    ang = lambda p: math.atan2(p[1] - uy, p[0] - ux)
    t0, tm, t1 = ang(pc[1]), ang(pc[2]), ang(pc[3])
    ccw = (tm - t0) % (2 * math.pi) < (t1 - t0) % (2 * math.pi)
    sweep = (t1 - t0) % (2 * math.pi) if ccw else (t0 - t1) % (2 * math.pi)
    return r * sweep


def run(_context: str):
    try:
        app = adsk.core.Application.get()
        design = adsk.fusion.Design.cast(app.activeProduct)
        root = design.rootComponent
        if app.activeDocument.name != 'Blipscope V5':
            log.append('activate "Blipscope V5" first'); return
        tbm = adsk.fusion.TemporaryBRepManager.get()
        O, a, n = socket_frame(root)
        log.append('socket opening O %s axis a %s back normal n %s' % (tuple(round(v, 2) for v in O), a, tuple(round(v, 3) for v in n)))
        old = [o for o in root.occurrences if o.name == 'USB-connector:1'][0]
        for o in list(root.occurrences):
            if o.component.name == 'usb-cable':
                o.deleteMe()
        occ = root.occurrences.addNewComponent(adsk.core.Matrix3D.create())
        comp = occ.component
        comp.name = 'usb-cable'
        black, metal = appearance(design, app, BLACK), appearance(design, app, METAL)
        x = (1.0, 0.0, 0.0)
        bodies = {}
        # panel end: the old body cut off behind the panel housing
        panel = tbm.copy(old.bRepBodies.item(0))
        tbm.booleanOperation(panel, box(tbm, (0, PANEL_BACK_Y - 30, 2.07), (0, 1, 0), x, 60, 60, 60), adsk.fusion.BooleanTypes.DifferenceBooleanType)
        bodies['panel mount'] = (panel, metal)
        # board end: plug shell (stadium), overmold, heat-shrink
        shell_c = add(O, a, PLUG_IN / 2 - PLUG_GAP)
        plug = box(tbm, shell_c, a, x, PLUG_IN, PLUG_W - PLUG_T, PLUG_T)
        for sx in (-1, 1):
            e = (sx * (PLUG_W - PLUG_T) / 2, 0, 0)
            p1, p2 = add(add(O, a, -PLUG_GAP), e, 1), add(add(O, a, PLUG_IN - PLUG_GAP), e, 1)
            tbm.booleanOperation(plug, tbm.createCylinderOrCone(P(*p1), PLUG_T / 20, P(*p2), PLUG_T / 20), adsk.fusion.BooleanTypes.UnionBooleanType)
        bodies['plug shell'] = (plug, metal)
        om_c = add(add(O, a, -PLUG_GAP - OVERMOLD[2] / 2), n, OVERMOLD[1] / 2 - PLUG_T / 2 - 0.4)
        bodies['plug overmold'] = (box(tbm, om_c, a, x, OVERMOLD[2], OVERMOLD[0], OVERMOLD[1]), black)
        S0 = add(add(O, a, -PLUG_GAP - OVERMOLD[2] / 2), n, OVERMOLD[1] - PLUG_T / 2 - 0.4)
        bodies['heat-shrink plug end'] = (box(tbm, add(S0, n, SLEEVE_PLUG / 2), n, x, SLEEVE_PLUG, WIRE_D * WIRES + 0.8, SLEEVE_T), black)
        E0 = (0, PANEL_BACK_Y + 0.4, 2.07)
        log.append('plug-end wire start S0 %s' % (tuple(round(v, 2) for v in S0),))
        E1 = (0, PANEL_BACK_Y - SLEEVE_PANEL, 2.07)
        bodies['heat-shrink panel end'] = (box(tbm, (0, PANEL_BACK_Y - SLEEVE_PANEL / 2, 2.07), (0, 1, 0), x, SLEEVE_PANEL, WIRE_D * WIRES + 0.8, SLEEVE_T), black)
        bf = comp.features.baseFeatures.add()
        bf.startEdit()
        for name, (b, ap) in bodies.items():
            nb = comp.bRepBodies.add(b, bf)
            nb.name = name
        bf.finishEdit()
        for name, (b, ap) in bodies.items():
            comp.bRepBodies.itemByName(name).appearance = ap
        # the five wires: pipes along the same path, side by side in x
        path = wire_path(add(S0, n, -1.0), n, E1, E0)
        length = sum(piece_length(pc) for pc in path)
        for i in range(WIRES):
            off = (i - (WIRES - 1) / 2) * WIRE_D
            pin = comp.constructionPlanes.createInput()
            pin.setByOffset(comp.yZConstructionPlane, adsk.core.ValueInput.createByReal(off / 10))
            pl = comp.constructionPlanes.add(pin)
            pl.isLightBulbOn = False
            sk = comp.sketches.add(pl)
            sk.name = 'wire %d path' % (i + 1)
            def sp(q):
                m = sk.modelToSketchSpace(P(off, q[0], q[1]))
                return adsk.core.Point3D.create(m.x, m.y, 0)
            cur = sk.sketchPoints.add(sp(path[0][1]))
            first = None
            for pc in path:
                end = sk.sketchPoints.add(sp(pc[-1]))
                if pc[0] == 'line':
                    cv = sk.sketchCurves.sketchLines.addByTwoPoints(cur, end)
                else:
                    cv = sk.sketchCurves.sketchArcs.addByThreePoints(cur, sp(pc[2]), end)
                first = first or cv
                cur = end
            sk.isVisible = False
            pi = comp.features.pipeFeatures.createInput(comp.features.createPath(first, True), adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
            pi.sectionType = adsk.fusion.PipeSectionTypes.CircularPipeSectionType
            pi.sectionSize = adsk.core.ValueInput.createByReal(WIRE_D / 10)
            f = comp.features.pipeFeatures.add(pi)
            w = f.bodies.item(0)
            w.name = 'wire %d' % (i + 1)
            w.appearance = black
        old.isLightBulbOn = False
        log.append('wire path length %.1f mm (+ plug %.1f, panel end %.1f)' % (length, PLUG_IN + OVERMOLD[2], 14.45 - PANEL_BACK_Y))
        # clashes against everything visible near the cable
        coll = adsk.core.ObjectCollection.create()
        for b in occ.bRepBodies:
            coll.add(b)
        bb = None
        for b in occ.bRepBodies:
            bb = adsk.core.BoundingBox3D.create(b.boundingBox.minPoint, b.boundingBox.maxPoint) if bb is None else (bb.combine(b.boundingBox) and bb)
        for o in root.allOccurrences:
            if o.component.name == 'usb-cable' or not o.isVisible or o.childOccurrences.count:
                continue
            for b in o.bRepBodies:
                if b.isVisible and b.boundingBox.intersects(bb):
                    coll.add(b)
        ii = design.createInterferenceInput(coll)
        ii.areCoincidentFacesIncluded = False
        hits = []
        for r in design.analyzeInterference(ii):
            ctx = [(y.assemblyContext.fullPathName if y.assemblyContext else '?') for y in (r.entityOne, r.entityTwo)]
            if any('usb-cable' in c for c in ctx) and not all('usb-cable' in c for c in ctx):
                mine, other = (r.entityOne, r.entityTwo) if 'usb-cable' in ctx[0] else (r.entityTwo, r.entityOne)
                hits.append('%s x %s/%s %.3f mm3' % (mine.name, other.assemblyContext.fullPathName.split('+')[-1], other.name, r.interferenceBody.volume * 1000))
        log.append('bodies: %s' % [b.name for b in comp.bRepBodies])
        log.append('clashes: %s' % (hits or 'none'))
    except Exception:
        log.append(traceback.format_exc())
    finally:
        open(OUT, 'w', encoding='utf-8').write('\n'.join(log))
