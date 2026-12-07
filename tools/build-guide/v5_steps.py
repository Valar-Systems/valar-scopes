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
USB = 'usb-cable:1'                     # tools/fusion/v5_usb_cable.py (the old 'USB-connector:1' is hidden)
ANTENNA = 'FPC antenna 42x12 (U.FL):1'
WEIGHTS = ['Weight:1', 'Weight:5', 'Weight:6', 'Weight:7']
CASE_SCREW = '95893A395_Flat Head Thread-Forming Screws for Plastic:%d'
BEZEL_SCREWS = [CASE_SCREW % i for i in (1, 2, 3, 4)]
BOTTOM_SCREWS = [CASE_SCREW % i for i in (9, 12)]      # back corners; the front pair (10, 11) was dropped from the design 2026-12-02
BACK_SCREWS = [CASE_SCREW % i for i in (13, 14)]
PAN_SCREWS = ['90362A138_18-8 Stainless Steel Pan Head Torx Screws:%d' % i for i in (1, 2)]
NUTS = ['90591A111_Zinc-Plated Steel Hex Nut:%d' % i for i in (1, 2)]
PADS = 'pads:1'
# the cable's plug end and ribbon, hidden in the back-plate views: there the plug sits in the board, off to
# one side, and the ribbon would cover the port block; only the panel mount and its heat-shrink stay
CABLE_REST = [(USB, n) for n in ('wire 1', 'wire 2', 'wire 3', 'wire 4', 'wire 5', 'plug shell', 'plug overmold', 'heat-shrink plug end')]


def roles(**groups):
    out = {}
    for role, parts in groups.items():
        for p in ([parts] if isinstance(parts, str) else parts):
            out[p] = role
    return out


FRONT_UNIT = [FRONT, BOARD, BEZEL] + BEZEL_SCREWS            # after step 3
BASE_UNIT = [BOTTOM] + WEIGHTS                                 # after step 1
BACK_UNIT = [BACK_PLATE, PORT_BLOCK, USB] + PAN_SCREWS + NUTS  # after step 6

STEPS = {
    '01-weights': {'show': roles(ctx=BOTTOM, new=WEIGHTS),
                   'dir': (0.55, -0.8, 1.0), 'up': (0, 0, 1), 'zoom': 0.9},
    # the antenna goes onto the board before the board goes in: the socket is hard to reach after
    '02-antenna-plug': {'show': roles(natural=BOARD, new=ANTENNA),
                        'dir': (0.3, 0.75, 1.0), 'up': (0, 0, 1), 'focus': [BOARD], 'zoom': 1.25},
    # the antenna was fed through the display opening first; its sticker is hidden here
    # because it would cover the board, so only its lead shows
    '03a-board': {'show': roles(ctx=FRONT, natural=[BOARD, ANTENNA], new=BOARD + '+ESP32S3_SPI_GC9A01 PCB:1'),
                  'hide_bodies': [(ANTENNA, 'antenna patch')],
                  'dir': (0.55, 1.0, 0.7), 'up': (0, 0, 1), 'focus': [FRONT], 'zoom': 0.95},
    '03b-bezel': {'show': roles(ctx=FRONT, natural=BOARD, new=BEZEL, screw=BEZEL_SCREWS),
                  'dir': (0.6, -1.0, 0.45), 'up': (0, 0, 1), 'focus': [FRONT], 'zoom': 0.95},
    # the USB lead goes into the board before the base: the socket is hard to reach after.
    # Its panel-mount end hangs where the back plate will go; the antenna sticker is hidden
    '04-usb-lead': {'show': roles(ctx=[FRONT, BEZEL] + BEZEL_SCREWS, natural=[BOARD, ANTENNA], new=USB),
                    'hide_bodies': [(ANTENNA, 'antenna patch')],
                    'dir': (0.35, 1.0, 0.3), 'up': (0, 0, 1), 'focus': [BOARD], 'zoom': 1.5},
    # all the case screws share one component, so one colour applies to all of them:
    # each view keeps the screws it doesn't highlight out of sight
    '05a-front-in-lip': {'show': roles(ctx=BASE_UNIT, new=FRONT, natural=[BOARD, BEZEL] + BEZEL_SCREWS),
                         'dir': (0.75, -1.0, 0.55), 'up': (0, 0, 1), 'zoom': 0.95},
    # the black base hides the screws from below, so it is drawn light gray
    '05b-bottom-screws': {'show': roles(gray=BOTTOM, new=FRONT, natural=[BOARD, BEZEL] + BEZEL_SCREWS, screw=BOTTOM_SCREWS),
                          'dir': (0.2, 0.3, -1.0), 'up': (0, 1, 0), 'focus': [BOTTOM], 'zoom': 0.85},
    '06a-usb-inside': {'show': roles(ctx=BACK_PLATE, new=PORT_BLOCK, natural=USB, screw=PAN_SCREWS, nut=NUTS),
                       'hide_bodies': CABLE_REST,
                       'dir': (0.55, -1.0, 0.45), 'up': (0, 0, 1), 'focus': [PORT_BLOCK], 'zoom': 2.2},
    '06b-usb-outside': {'show': roles(ctx=BACK_PLATE, new=PORT_BLOCK, natural=USB, screw=PAN_SCREWS, nut=NUTS),
                        'hide_bodies': CABLE_REST,
                        'dir': (0.45, 1.0, 0.35), 'up': (0, 0, 1), 'focus': [PORT_BLOCK], 'zoom': 2.2},
    '07-antenna-sticker': {'show': roles(ctx=[BACK_PLATE, PORT_BLOCK] + PAN_SCREWS + NUTS, natural=USB, new=ANTENNA),
                           'hide_bodies': CABLE_REST,
                           'dir': (0.45, -1.0, 0.35), 'up': (0, 0, 1), 'focus': [BACK_PLATE], 'zoom': 0.95},
    '08-back-plate': {'show': roles(ctx=BASE_UNIT + FRONT_UNIT + BOTTOM_SCREWS, new=[BACK_PLATE, PORT_BLOCK], natural=[USB] + PAN_SCREWS,
                                    screw=BACK_SCREWS),
                      'dir': (0.65, 1.0, 0.6), 'up': (0, 0, 1), 'zoom': 0.95},
    # gray base for contrast, the same view as 05b
    '09-pads': {'show': roles(gray=BOTTOM, ctx=WEIGHTS + FRONT_UNIT + BACK_UNIT + BOTTOM_SCREWS + BACK_SCREWS, new=PADS),
                'dir': (0.2, 0.3, -1.0), 'up': (0, 1, 0), 'focus': [BOTTOM], 'zoom': 0.85},
}
for _name, _step in STEPS.items():
    _step['name'] = _name

# How each published image in docs/images/build-guide-v5/ is made from the steps above.
# Screenshots are transparent (Fusion MCP read, queryType 'screenshot', direction 'current').
# 'pair' halves are finished with finish.py first, then joined by pair.py with the captions.
# Labelled images are shot at the viewport's own size so modelToViewSpace() gives the leader
# points (the board's U.FL socket is at model (7.8, -6.0, 36.4) mm, its USB-C at (0.1, -15.5, 5.4) mm).
SHOT = {'width': 1200, 'height': 900}
VIEWPORT = {'width': 1520, 'height': 817}
IMAGES = {
    '01-weights.png': {'steps': ['01-weights'], 'screenshot': SHOT, 'post': {'tool': 'finish'}},
    '02-antenna-plug.png': {'steps': ['02-antenna-plug'], 'screenshot': VIEWPORT,
                            'post': {'tool': 'label', 'spec': {'size': 27, 'labels': [
                                {'text': 'Press the plug onto the small', 'at': [60, 260], 'to': [[716, 402]]},
                                {'text': 'round socket until it clicks', 'at': [60, 296], 'to': []},
                                {'text': 'Antenna sticker: loose', 'at': [1110, 640], 'to': [[1000, 560]]},
                                {'text': 'for now', 'at': [1110, 676], 'to': []}]}}},
    '03-board-bezel.png': {'steps': ['03a-board', '03b-bezel'], 'screenshot': SHOT,
                           'post': {'tool': 'pair', 'captions': ['Board in the opening (from behind)', 'Bezel and 4 screws hold it']}},
    '04-usb-lead.png': {'steps': ['04-usb-lead'], 'screenshot': VIEWPORT,
                        'post': {'tool': 'label', 'spec': {'size': 27, 'labels': [
                            {'text': 'Antenna lead: plugged', 'at': [80, 230], 'to': [[720, 330]]},
                            {'text': 'in at step 2', 'at': [80, 266], 'to': []},
                            {'text': 'USB lead: into the USB-C', 'at': [1140, 500], 'to': [[738, 584]]},
                            {'text': 'socket, before the base', 'at': [1140, 536], 'to': []}]}}},
    '05-front-on-base.png': {'steps': ['05a-front-in-lip', '05b-bottom-screws'], 'screenshot': SHOT,
                             'post': {'tool': 'pair', 'captions': ["Front housing drops into the base's lip", '2 screws from underneath']}},
    '06-usb-port.png': {'steps': ['06a-usb-inside', '06b-usb-outside'], 'screenshot': SHOT,
                        'post': {'tool': 'pair', 'captions': ['Inside: port block and 2 nuts', 'Outside: 2 screws beside the port']}},
    '07-antenna-sticker.png': {'steps': ['07-antenna-sticker'], 'screenshot': SHOT, 'post': {'tool': 'finish'}},
    '08-back-plate.png': {'steps': ['08-back-plate'], 'screenshot': SHOT, 'post': {'tool': 'finish'}},
    '09-pads.png': {'steps': ['09-pads'], 'screenshot': SHOT, 'post': {'tool': 'finish'}},
}
