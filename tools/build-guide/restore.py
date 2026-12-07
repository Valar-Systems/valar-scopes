"""Undo stage.py (run inside Fusion): restores visibility, appearances, opacity,
folder lights, analyses, visual style and camera saved in STATE, removes the
unused 'Guide <role>' appearances, then deletes the state file.

Appearance copies share ids, so everything is restored by appearance name.
KNOWN pins the parts whose recorded "original" could itself be a Guide colour.
"""
import adsk.core, adsk.fusion, json, os, re, tempfile

KNOWN = {}   # component name -> appearance name, for parts whose recorded original may itself be a Guide colour


def state_path(app):
    name = re.sub(r'[^A-Za-z0-9]+', '_', app.activeDocument.name)
    return os.path.join(tempfile.gettempdir(), 'guide_state_%s.json' % name)


def run(_context: str):
    app = adsk.core.Application.get()
    design = adsk.fusion.Design.cast(app.activeProduct)
    root = design.rootComponent
    STATE = state_path(app)
    if not os.path.exists(STATE):
        print('nothing staged (no', STATE, ')'); return
    st = json.load(open(STATE))
    byname = lambda n: design.appearances.itemByName(n) if n and not n.startswith('Guide ') else None
    comps = {}
    for o in root.allOccurrences:
        comps[o.component.name] = o.component
        s = st['occ'].get(o.fullPathName)
        if s is None:
            if o.appearance and o.appearance.name.startswith('Guide '): o.appearance = None
            if not o.isLightBulbOn: o.isLightBulbOn = True
            continue
        if o.isLightBulbOn != s['on']: o.isLightBulbOn = s['on']
        if (o.appearance.name if o.appearance else None) != s['app']: o.appearance = byname(s['app'])
    fa = st.get('faceapp', {})
    fixed = []
    for cname, comp in comps.items():
        for b in comp.bRepBodies:
            key = cname + '|' + b.name
            if key in st.get('bodyvis', {}) and b.isLightBulbOn != st['bodyvis'][key]:
                b.isLightBulbOn = st['bodyvis'][key]   # bodies a step hid (STEP['hide_bodies'])
            if b.appearance and b.appearance.name.startswith('Guide '):
                tgt = byname(KNOWN.get(cname)) or byname(st.get('bodyapp', {}).get(key)) or (b.material.appearance if b.material else None)
                b.appearance = tgt; fixed.append('%s -> %s' % (key[:40], tgt.name if tgt else None))
            for i, f in enumerate(b.faces):
                if f.appearance and f.appearance.name.startswith('Guide '):
                    f.appearance = byname(fa.get(key + '|' + str(i))) or b.appearance
            if key in st.get('opacity', {}): b.opacity = st['opacity'][key]
    for c in [root] + list(comps.values()):
        f = st['folders'].get(c.name)
        if f: c.isSketchFolderLightBulbOn, c.isConstructionFolderLightBulbOn, c.isOriginFolderLightBulbOn, c.isJointsFolderLightBulbOn = f
    for a in design.analyses:
        if a.name in st.get('analyses', {}) and a.isLightBulbOn != st['analyses'][a.name]: a.isLightBulbOn = st['analyses'][a.name]
    vp = app.activeViewport
    vp.visualStyle = st['visualStyle']
    e = st['camera']; cam = vp.camera
    cam.cameraType = adsk.core.CameraTypes.PerspectiveCameraType
    cam.eye = adsk.core.Point3D.create(*e[0:3]); cam.target = adsk.core.Point3D.create(*e[3:6]); cam.upVector = adsk.core.Vector3D.create(*e[6:9]); cam.isFitView = False
    vp.camera = cam
    removed = []
    for role in ('ctx', 'new', 'screw', 'bearing', 'nut', 'spring', 'rope', 'gray'):
        ap = design.appearances.itemByName('Guide ' + role)
        if ap and not ap.isUsed: ap.deleteMe(); removed.append(role)
    left = [n for n, c in comps.items() for b in c.bRepBodies if b.appearance and b.appearance.name.startswith('Guide ')]
    print('fixed:', fixed)
    print('removed guide appearances:', removed, '| guide colours left on bodies:', left[:5])
    print('visibility mismatches:', [o.fullPathName for o in root.allOccurrences if o.fullPathName in st['occ'] and o.isLightBulbOn != st['occ'][o.fullPathName]['on']][:5])
    os.remove(STATE)
