"""Build Guide render specs for Blipscope V5 (Fusion "Blipscope V5"); data only.

STEPS[name] is a stage.py STEP; IMAGES[file] says which steps make each published
image and how it is finished (screenshot size, then finish / label / pair, with label
leader points in screenshot pixels). Model axes: z up, the display faces -y.
Run a step with the loader in README.md: STEP = STEPS['<name>'].
"""
C = 'Case and mounting points:1+'
FRONT = C + 'front-housing:1'
BOTTOM = C + 'bottom-housing:1'
BACK_PLATE = C + 'back-housing:1+back-plate:1'
PORT_BLOCK = C + 'back-housing:1+back-small:1'
BOARD = 'ESP32S3_SPI_GC9A01:1'
BEZEL = 'Bezel:1'
USB = 'USB-connector:1'
ANTENNA = 'FPC antenna 42x12 (U.FL):1'
WEIGHTS = ['Weight:1', 'Weight:5', 'Weight:6', 'Weight:7']
CASE_SCREW = '95893A395_Flat Head Thread-Forming Screws for Plastic:%d'
BEZEL_SCREWS = [CASE_SCREW % i for i in (1, 2, 3, 4)]
BOTTOM_SCREWS = [CASE_SCREW % i for i in (9, 10, 11, 12)]
BACK_SCREWS = [CASE_SCREW % i for i in (13, 14)]
PAN_SCREWS = ['90362A138_18-8 Stainless Steel Pan Head Torx Screws:%d' % i for i in (1, 2)]
NUTS = ['90591A111_Zinc-Plated Steel Hex Nut:%d' % i for i in (1, 2)]
PADS = 'pads:1'


def roles(**groups):
    out = {}
    for role, parts in groups.items():
        for p in ([parts] if isinstance(parts, str) else parts):
            out[p] = role
    return out


FRONT_UNIT = [FRONT, BOARD, BEZEL] + BEZEL_SCREWS            # after step 2
BASE_UNIT = [BOTTOM] + WEIGHTS                                 # after step 1
BACK_UNIT = [BACK_PLATE, PORT_BLOCK, USB] + PAN_SCREWS + NUTS  # after step 4

STEPS = {
    '01-weights': {'show': roles(ctx=BOTTOM, new=WEIGHTS),
                   'dir': (0.55, -0.8, 1.0), 'up': (0, 0, 1), 'zoom': 0.9},
    '02a-board': {'show': roles(ctx=FRONT, natural=BOARD, new=BOARD + '+ESP32S3_SPI_GC9A01 PCB:1'),
                  'dir': (0.55, 1.0, 0.7), 'up': (0, 0, 1), 'focus': [FRONT], 'zoom': 0.95},
    '02b-bezel': {'show': roles(ctx=FRONT, natural=BOARD, new=BEZEL, screw=BEZEL_SCREWS),
                  'dir': (0.6, -1.0, 0.45), 'up': (0, 0, 1), 'focus': [FRONT], 'zoom': 0.95},
    # all ten case screws share one component, so one colour applies to all of them:
    # each view keeps the screws it doesn't highlight out of sight
    '03a-front-in-lip': {'show': roles(ctx=BASE_UNIT, new=FRONT, natural=[BOARD, BEZEL] + BEZEL_SCREWS),
                         'dir': (0.75, -1.0, 0.55), 'up': (0, 0, 1), 'zoom': 0.95},
    # the black base hides the screws from below, so it is drawn light gray, and
    # see-through: in the model the two front screw heads sit 0.7 mm into the
    # pad-recess floor, so an opaque base hides them
    '03b-bottom-screws': {'show': roles(gray=BOTTOM, new=FRONT, natural=[BOARD, BEZEL] + BEZEL_SCREWS, screw=BOTTOM_SCREWS),
                          'fade': {BOTTOM: 0.55},
                          'dir': (0.2, 0.3, -1.0), 'up': (0, 1, 0), 'focus': [BOTTOM], 'zoom': 0.85},
    '04a-usb-inside': {'show': roles(ctx=BACK_PLATE, new=PORT_BLOCK, natural=USB, screw=PAN_SCREWS, nut=NUTS),
                       'dir': (0.55, -1.0, 0.45), 'up': (0, 0, 1), 'focus': [PORT_BLOCK, USB], 'zoom': 1.7},
    '04b-usb-outside': {'show': roles(ctx=BACK_PLATE, new=PORT_BLOCK, natural=USB, screw=PAN_SCREWS, nut=NUTS),
                        'dir': (0.45, 1.0, 0.35), 'up': (0, 0, 1), 'focus': [PORT_BLOCK, USB], 'zoom': 1.7},
    '05-antenna': {'show': roles(ctx=[BACK_PLATE, PORT_BLOCK] + PAN_SCREWS + NUTS, natural=USB, new=ANTENNA),
                   'dir': (0.45, -1.0, 0.35), 'up': (0, 0, 1), 'focus': [BACK_PLATE], 'zoom': 0.95},
    # the back plate, its port block and the antenna sticker are left out so the view
    # reaches the board: only the two leads (blue) and their plugs show
    '06-plug-in': {'show': roles(ctx=BASE_UNIT + [FRONT, BEZEL] + BEZEL_SCREWS + BOTTOM_SCREWS, natural=BOARD, new=[USB, ANTENNA]),
                   'hide_bodies': [(ANTENNA, 'antenna patch')],
                   'dir': (0.35, 1.0, 0.4), 'up': (0, 0, 1), 'focus': [BOARD], 'zoom': 1.5},
    '07-back-plate': {'show': roles(ctx=BASE_UNIT + FRONT_UNIT + BOTTOM_SCREWS, new=[BACK_PLATE, PORT_BLOCK], natural=[USB] + PAN_SCREWS,
                                    screw=BACK_SCREWS),
                      'dir': (0.65, 1.0, 0.6), 'up': (0, 0, 1), 'zoom': 0.95},
    # gray base for contrast, the same view as 03b
    '08-pads': {'show': roles(gray=BOTTOM, ctx=WEIGHTS + FRONT_UNIT + BACK_UNIT + BOTTOM_SCREWS + BACK_SCREWS, new=PADS),
                'dir': (0.2, 0.3, -1.0), 'up': (0, 1, 0), 'focus': [BOTTOM], 'zoom': 0.85},
}
for _name, _step in STEPS.items():
    _step['name'] = _name

# How each published image in docs/images/build-guide-v5/ is made from the steps above.
# Screenshots are transparent (Fusion MCP read, queryType 'screenshot', direction 'current').
# 'pair' halves are finished with finish.py first, then joined by pair.py with the captions.
SHOT = {'width': 1200, 'height': 900}
IMAGES = {
    '01-weights.png': {'steps': ['01-weights'], 'screenshot': SHOT, 'post': {'tool': 'finish'}},
    '02-board-bezel.png': {'steps': ['02a-board', '02b-bezel'], 'screenshot': SHOT,
                           'post': {'tool': 'pair', 'captions': ['Board in the opening (from behind)', 'Bezel and 4 screws hold it']}},
    '03-front-on-base.png': {'steps': ['03a-front-in-lip', '03b-bottom-screws'], 'screenshot': SHOT,
                             'post': {'tool': 'pair', 'captions': ["Front housing drops into the base's lip", '4 screws from underneath']}},
    '04-usb-port.png': {'steps': ['04a-usb-inside', '04b-usb-outside'], 'screenshot': SHOT,
                        'post': {'tool': 'pair', 'captions': ['Inside: port block and 2 nuts', 'Outside: 2 screws beside the port']}},
    '05-antenna.png': {'steps': ['05-antenna'], 'screenshot': SHOT, 'post': {'tool': 'finish'}},
    # labelled: shot at the viewport's own size so modelToViewSpace() gives the leader points
    # (U.FL plug at model (7.8, -6.0, 36.4) mm, the board's USB-C at (0.1, -15.5, 5.4) mm)
    '06-plug-in.png': {'steps': ['06-plug-in'], 'screenshot': {'width': 1520, 'height': 817},
                       'post': {'tool': 'label', 'spec': {'size': 27, 'labels': [
                           {'text': 'Antenna lead: press the plug', 'at': [30, 190], 'to': [[719, 340]]},
                           {'text': 'onto the small round socket', 'at': [30, 226], 'to': []},
                           {'text': 'USB lead: into the', 'at': [1190, 560], 'to': [[757, 537]]},
                           {'text': 'USB-C socket', 'at': [1190, 596], 'to': []}]}}},
    '07-back-plate.png': {'steps': ['07-back-plate'], 'screenshot': SHOT, 'post': {'tool': 'finish'}},
    '08-pads.png': {'steps': ['08-pads'], 'screenshot': SHOT, 'post': {'tool': 'finish'}},
}
