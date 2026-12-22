"""Stage the Fusion model for one Build Guide render (run inside Fusion).

The runner defines STEP before exec'ing this file (see README.md):
  STEP = {'name': '20a',
          'show': {occurrence fullPathName: role, ...},   # everything else is hidden
          'fade': {fullPathName: opacity},                # optional see-through parts
          'dir': (x, y, z), 'up': (0, 1, 0), 'zoom': 1.0, # camera direction from the focus centre
          'focus': [fullPathName, ...],                   # parts the camera frames (default: all shown)
          'hide': [fullPathName, ...],                    # optional children of shown parts to hide
          'model': 'Blipscope V5',                        # optional: the document the step renders from
          'occ_colour': [component name, ...]}            # optional: colour these per occurrence (see below)
Roles: 'natural' keeps the part's own look, 'ctx' neutral gray, 'new' blue, 'screw' red,
'bearing' green, 'nut' orange, 'spring' purple, 'rope' yellow, 'gray'.

The first run saves the model's original visibility/appearances/camera to a temp
file named after the document; restore.py puts them back and deletes it. Run restore.py before saving the model.
"""
import adsk.core, adsk.fusion, json, os, math, re, tempfile

def state_path(app):
    # one state file per document, so staging two models never mixes them up
    name = re.sub(r'[^A-Za-z0-9]+', '_', app.activeDocument.name)
    return os.path.join(tempfile.gettempdir(), 'guide_state_%s.json' % name)
PALETTE = {'ctx': (188, 193, 200), 'new': (47, 127, 216), 'screw': (216, 58, 58), 'bearing': (59, 170, 92), 'nut': (242, 140, 40), 'spring': (142, 68, 173), 'rope': (230, 190, 40), 'gray': (175, 180, 188)}
try:
    STEP
except NameError:
    STEP = None


def guide_appearance(design, app, role):
    name = 'Guide ' + role
    ap = design.appearances.itemByName(name)
    if ap: return ap
    lib = [l for l in app.materialLibraries if l.name == 'Fusion Appearance Library'][0]
    ap = design.appearances.addByCopy(lib.appearances.itemByName('Plastic - Matte (White)'), name)
    for p in ap.appearanceProperties:
        if isinstance(p, adsk.core.ColorProperty) and p.id in ('opaque_albedo', 'generic_diffuse', 'surface_albedo'):
            p.value = adsk.core.Color.create(*PALETTE[role], 255); break
    return ap


def save_state(app, design, root):
    st = {'occ': {}, 'folders': {}, 'opacity': {}, 'bodyapp': {}}
    for o in root.allOccurrences:
        st['occ'][o.fullPathName] = {'on': o.isLightBulbOn, 'app': o.appearance.name if o.appearance else None}
    for c in [root] + [o.component for o in root.allOccurrences]:
        st['folders'][c.name] = [c.isSketchFolderLightBulbOn, c.isConstructionFolderLightBulbOn, c.isOriginFolderLightBulbOn, c.isJointsFolderLightBulbOn]
    cam = app.activeViewport.camera
    st['camera'] = [cam.eye.x, cam.eye.y, cam.eye.z, cam.target.x, cam.target.y, cam.target.z, cam.upVector.x, cam.upVector.y, cam.upVector.z]
    st['visualStyle'] = app.activeViewport.visualStyle
    st['analyses'] = {a.name: a.isLightBulbOn for a in design.analyses}
    json.dump(st, open(state_path(app), 'w'), indent=0)
    for a in design.analyses:
        if a.isLightBulbOn: a.isLightBulbOn = False
    for c in [root] + [o.component for o in root.allOccurrences]:
        c.isSketchFolderLightBulbOn = False; c.isConstructionFolderLightBulbOn = False; c.isJointsFolderLightBulbOn = False


def run(_context: str):
    if not STEP:
        print('define STEP before running stage.py'); return
    app = adsk.core.Application.get()
    if STEP.get('model') and app.activeDocument.name != STEP['model']:
        print('WRONG MODEL: %s renders from %r, the active document is %r' % (STEP.get('name'), STEP['model'], app.activeDocument.name)); return
    design = adsk.fusion.Design.cast(app.activeProduct)
    root = design.rootComponent
    STATE = state_path(app)
    if not os.path.exists(STATE):
        save_state(app, design, root)
    st = json.load(open(STATE))
    show, fade = STEP['show'], STEP.get('fade', {})
    occs = {o.fullPathName: o for o in root.allOccurrences}
    missing = [n for n in show if n not in occs]
    if missing:
        print('MISSING', missing); return
    shown = set(show)
    comp_role, comps = {}, {}
    for path, o in occs.items():
        on = path in shown or any(s.startswith(path + '+') for s in shown)
        if path in shown and o.childOccurrences.count:
            on = True
        if o.isLightBulbOn != on: o.isLightBulbOn = on
        comps[o.component.name] = o.component
        if path in shown:
            role = show[path]
            want = None if role == 'natural' else guide_appearance(design, app, role)
            if (o.appearance.name if o.appearance else None) != (want.name if want else None):
                o.appearance = want
            # a role colour normally goes on the component's bodies too, because printed parts carry
            # their own body appearance, which beats an occurrence's; that colours every instance alike.
            # STEP['occ_colour'] names components (the case screws) whose instances need different
            # roles in one view: they keep their body look and are coloured per occurrence only
            if role not in ('natural', 'ctx') and o.component.name not in STEP.get('occ_colour', []):
                comp_role[o.component.name] = role
    # children of shown assemblies stay on, except the paths in STEP['hide']
    hide = set(STEP.get('hide', []))
    for path, o in occs.items():
        on = path not in hide and not any(path.startswith(h + '+') for h in hide)
        if any(path.startswith(s + '+') for s in shown) and on and not o.isLightBulbOn:
            o.isLightBulbOn = True
        if not on and o.isLightBulbOn:
            o.isLightBulbOn = False
    # STEP['hide_bodies']: [(occurrence path, body name)] hidden for this step only;
    # bodies an earlier step hid come back first, with their original visibility kept in STATE
    bodyvis = st.setdefault('bodyvis', {})
    want_hidden = {(occs[p].component.name + '|' + n) for p, n in STEP.get('hide_bodies', []) if p in occs}
    for cname, comp in comps.items():
        for b in comp.bRepBodies:
            key = cname + '|' + b.name
            if key in want_hidden:
                bodyvis.setdefault(key, b.isLightBulbOn)
                if b.isLightBulbOn: b.isLightBulbOn = False
            elif key in bodyvis and b.isLightBulbOn != bodyvis[key]:
                b.isLightBulbOn = bodyvis[key]
    # body-level overrides (printed parts carry their own appearance), one role per component
    for cname, comp in comps.items():
        role = comp_role.get(cname)
        for b in comp.bRepBodies:
            key = cname + '|' + b.name
            cur = b.appearance
            fa_st = st.setdefault('faceapp', {})
            if role:
                ap = guide_appearance(design, app, role)
                if key not in st['bodyapp']:
                    st['bodyapp'][key] = cur.name if cur else None
                if not cur or cur.name != ap.name:
                    b.appearance = ap
                for i, f in enumerate(b.faces):
                    fa = f.appearance
                    if fa and fa.name != ap.name:
                        fa_st.setdefault(key + '|' + str(i), fa.name)
                        f.appearance = ap
            else:
                if key in st['bodyapp'] and cur and cur.name.startswith('Guide '):
                    orig = st['bodyapp'][key]
                    tgt = design.appearances.itemByName(orig) if orig and not orig.startswith('Guide ') else None
                    b.appearance = tgt or (b.material.appearance if b.material else None)
                for i, f in enumerate(b.faces):
                    fk = key + '|' + str(i)
                    if fk in fa_st and f.appearance and f.appearance.name.startswith('Guide '):
                        tgt = design.appearances.itemByName(fa_st[fk])
                        if tgt: f.appearance = tgt
    fade_comps = {occs[p].component.name: v for p, v in fade.items()}
    for cname, comp in comps.items():
        for b in comp.bRepBodies:
            key = cname + '|' + b.name
            if cname in fade_comps:
                st['opacity'].setdefault(key, b.opacity); b.opacity = fade_comps[cname]
            elif key in st['opacity'] and abs(b.opacity - st['opacity'][key]) > 1e-6:
                b.opacity = st['opacity'][key]
    json.dump(st, open(STATE, 'w'), indent=0)
    focus = STEP.get('focus') or list(show)
    bb = None
    for p in focus:
        b = occs[p].boundingBox
        bb = adsk.core.BoundingBox3D.create(b.minPoint, b.maxPoint) if bb is None else (bb.combine(b) and bb)
    c = adsk.core.Point3D.create((bb.minPoint.x+bb.maxPoint.x)/2, (bb.minPoint.y+bb.maxPoint.y)/2, (bb.minPoint.z+bb.maxPoint.z)/2)
    vp = app.activeViewport
    vp.visualStyle = adsk.core.VisualStyles.ShadedWithVisibleEdgesOnlyVisualStyle
    cam = vp.camera
    # orthographic renders came out blank through the API, so renders use perspective
    cam.cameraType = adsk.core.CameraTypes.PerspectiveCameraType
    d = adsk.core.Vector3D.create(*STEP['dir']); d.normalize()
    r = bb.minPoint.distanceTo(bb.maxPoint) / 2
    dist = r / math.sin(cam.perspectiveAngle / 2) * STEP.get('zoom', 1.0)
    d.scaleBy(dist)
    eye = c.copy(); eye.translateBy(d)
    cam.target = c; cam.eye = eye; cam.upVector = adsk.core.Vector3D.create(*STEP.get('up', (0, 1, 0)))
    cam.isFitView = False
    cam.isSmoothTransition = False
    # Fusion also places a perspective eye from viewExtents; left at a stale value
    # (Blipscope V5 had 0.4 cm) it puts the eye metres away, so set it to match
    cam.viewExtents = r * STEP.get('zoom', 1.0)
    vp.camera = cam
    vp.refresh()
    print('staged', STEP.get('name'), len(show), 'parts, r %.1f mm' % (r*10))
