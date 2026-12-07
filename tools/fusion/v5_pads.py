"""Add the four non-slip pads to the Blipscope V5 model (Fusion "Blipscope V5").

Run inside Fusion with "Blipscope V5" active (Fusion MCP loader or Utilities >
Scripts and Add-Ins). Finds the round pad recesses under the bottom housing
(vertical cylindrical faces of radius PAD_RECESS_R, open at the underside) and
puts a PAD_D x PAD_T disc in each, seated on the recess floor and standing
proud of the base. Re-running deletes and rebuilds the 'pads' component.
"""
import adsk.core, adsk.fusion

PAD_RECESS_R = (3.9, 4.2)   # recess radius range to look for (mm)
PAD_D = 8.0                 # pad diameter (mm)
PAD_T = 2.0                 # pad thickness (mm); the recesses are 1 mm deep
APPEARANCE = 'Rubber - Soft'
BOTTOM = 'bottom-housing:1'


def run(_context: str):
    app = adsk.core.Application.get()
    design = adsk.fusion.Design.cast(app.activeProduct)
    root = design.rootComponent
    if app.activeDocument.name != 'Blipscope V5':
        print('activate "Blipscope V5" first'); return
    occ = [o for o in root.allOccurrences if o.fullPathName.endswith(BOTTOM)][0]
    body = occ.bRepBodies.item(0)
    zmin = body.boundingBox.minPoint.z * 10
    recesses = {}
    for f in body.faces:
        g = f.geometry
        if not (isinstance(g, adsk.core.Cylinder) and abs(abs(g.axis.z) - 1) < 1e-3):
            continue
        r = g.radius * 10
        fb = f.boundingBox
        if PAD_RECESS_R[0] <= r <= PAD_RECESS_R[1] and abs(fb.minPoint.z * 10 - zmin) < 0.05:
            recesses[(round(g.origin.x * 10, 2), round(g.origin.y * 10, 2))] = fb.maxPoint.z * 10   # recess floor
    if len(recesses) != 4:
        print('expected 4 pad recesses, found', recesses); return
    for o in list(root.occurrences):
        if o.component.name == 'pads':
            o.deleteMe()
    pocc = root.occurrences.addNewComponent(adsk.core.Matrix3D.create())
    comp = pocc.component
    comp.name = 'pads'
    sk = comp.sketches.addWithoutEdges(comp.xYConstructionPlane)
    sk.name = 'pads'
    for (x, y) in recesses:
        sk.sketchCurves.sketchCircles.addByCenterRadius(sk.modelToSketchSpace(adsk.core.Point3D.create(x / 10, y / 10, 0)), PAD_D / 20)
    floor = min(recesses.values())
    profs = adsk.core.ObjectCollection.create()
    for p in sk.profiles:
        profs.add(p)
    ei = comp.features.extrudeFeatures.createInput(profs, adsk.fusion.FeatureOperations.NewBodyFeatureOperation)
    # the XY plane's normal is +Z: start at the recess floor and extrude down
    ei.startExtent = adsk.fusion.OffsetStartDefinition.create(adsk.core.ValueInput.createByReal(floor / 10))
    ei.setDistanceExtent(False, adsk.core.ValueInput.createByReal(-PAD_T / 10))
    comp.features.extrudeFeatures.add(ei)
    sk.isVisible = False
    lib = [l for l in app.materialLibraries if l.name == 'Fusion Appearance Library'][0]
    ap = design.appearances.itemByName(APPEARANCE) or design.appearances.addByCopy(lib.appearances.itemByName(APPEARANCE), APPEARANCE)
    for i, b in enumerate(comp.bRepBodies):
        b.name = 'pad %d' % (i + 1)
        b.appearance = ap
        bb = b.boundingBox
        print(b.name, 'x %.1f y %.1f z %.2f..%.2f' % ((bb.minPoint.x + bb.maxPoint.x) * 5, (bb.minPoint.y + bb.maxPoint.y) * 5, bb.minPoint.z * 10, bb.maxPoint.z * 10))
    # clash check against the bottom housing and the screws under it
    coll = adsk.core.ObjectCollection.create()
    for b in pocc.bRepBodies:
        coll.add(b)
    coll.add(body)
    for o in root.allOccurrences:
        if o.name.startswith('95893A395'):
            for b in o.bRepBodies:
                coll.add(b)
    ii = design.createInterferenceInput(coll)
    ii.areCoincidentFacesIncluded = False
    hits = ['%s x %s %.3f mm3' % (x.entityOne.name, x.entityTwo.name, x.interferenceBody.volume * 1000)
            for x in design.analyzeInterference(ii) if 'pad' in x.entityOne.name or 'pad' in x.entityTwo.name]
    print('clashes:', hits or 'none')
