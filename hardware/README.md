# Blipscope enclosure (V5)

The printed case for Blipscope: the same parts we print for the assembled units.

```
enclosure-v5/
  step/   source geometry, one file per part (re-slice or remix)
  3mf/    Bambu Studio projects with our print settings, one per plate
```

STL files are on Printables and MakerWorld for anyone who needs them.

## Parts

| Part | Plate | Colour |
|---|---|---|
| bezel (instrument ring) | 1 | black |
| bottom-housing (weighted base) | 1 | black |
| back-small (USB port block) | 1 | black |
| front-housing | 2 | body colour |
| back-plate | 2 | body colour |

Assembled units are printed in Polymaker Panchroma PLA Matte: Ash Grey body, black bezel and base.

## Print settings

- 0.4 mm nozzle, 0.20 mm layers
- 2 walls, 15% gyroid infill
- No supports; every part is oriented to print support-free
- Auto brim
- PLA Matte

The 3MF projects are set up for a Bambu Lab P2S. Any printer with a 180 mm bed works; import the STEP files and use the settings above.

## Hardware

Everything below comes in the [Blipscope DIY Kit](https://valarsystems.com/products/blipscope-diy-kit). The only thing to buy separately is the printed case.

- Flashed ESP32-S3 board with 1.28" round touch display
- 2.4 GHz FPC antenna
- USB-C panel-mount extension, 10 cm
- 8 × M2.2 × 10 mm flat-head (90°) T6 Torx thread-forming screws (bezel and housing)
- 2 × M2 pan-head screws + 2 × M2 hex nuts (USB panel mount)
- 4 × stick-on steel weights (wheel-balancing type), 16 × 19 × 3 mm (base)
- 4 × non-slip pads

## Assembly

The step-by-step guide with a picture for every step is on the support page,
[scopes.valarsystems.com/blipscope/support](https://scopes.valarsystems.com/blipscope/support#kit),
and as a printable PDF, [`docs/Blipscope-Build-Guide.pdf`](../docs/Blipscope-Build-Guide.pdf). In short
(the M2.2 × 10 case screws cut their own thread, so drive them snug, not tight):

1. Print both plates. Let the bezel cool on the bed before removing it so it stays flat.
2. Peel the plastic backing off the four stick-on weights and press them into the pockets in the bottom housing.
3. Plug the antenna's U.FL plug into the board's antenna socket first: it is very hard to reach once the board is in the case. It takes a firm, straight push; press on top of the plug with something flat and hard (a coin, a small flat screwdriver tip) until it clicks.
4. Feed the antenna, sticker first, through the front housing's round display opening from the front, then set the board into the opening, display out. The bezel holds it: four M2.2 × 10 screws through the bezel. There are no board screws.
5. Plug the USB panel-mount lead into the board's USB-C now, before the base: the socket is very hard to reach afterwards. Leave its panel-mount end loose.
6. Lower the front housing into the bottom housing's lip and drive two M2.2 × 10 screws up through the base, at its back corners.
7. Seat the two M2 nuts in the back-small port block first. The pockets are a deliberate press fit; to pull a nut in, set it on its pocket, run a pan-head screw through the block from the other side into it and tighten, then back the screw out (or use a vise or press). Then fit the USB-C panel mount and the port block to the inside of the back plate: two pan-head screws from outside, through the plate and the block, into the nuts.
8. Stick the antenna in the ANTENNA recess on the inside of the back plate. Power it once here to check the screen lights.
9. Slide the back plate in against the front housing, tucking the leads inside, and drive the last two M2.2 × 10 screws at its top corners.
10. Stick the four pads into the recesses underneath, then follow the setup guide on the support page.

## License

The enclosure files in this folder are licensed under [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/): print them, modify them and share remixes with credit to Valar Systems, but don't sell prints. This matches the MakerWorld and Printables listings. The firmware in the rest of the repository is under the Open Community License (OCL v1); see [LICENSE](../LICENSE).
