# Enclosure

3D printed case for the board, SEN66, DS3231, INA228 and two protected 18650
cells. Sensor at the bottom, screen above it, cells behind the screen. Wall or
desk, on the same rail. Started 2026-11-06. Facts marked **unconfirmed** still
need a measurement or a test.

**Status: Case v3 is printed, assembled and in use (2026-11-25).** The operator
stained the case and gave it a clear coat. Fusion project **SEN66
Air Monitor Case**, design **Case v3**. Superseded: **Case v2** (glass set in
1 mm), **Case v1** (screen behind a 1.5 mm lip) and **Case fit model**. User
parameters drive it and carry their sources. Vendor models are placed in it as
`REF` components, with the header pins and camera removed from the board. STLs are
in `cad/case-v3/`.

![The finished case, stained and clear coated (2026-11-25)](images/finished-monitor.jpg)

Model axes: X left to right from the front, Y front to back, Z up; origin at the
front, bottom, left outer corner. Checked 2026-11-06: no printed part or module
collides with a vendor model or another part (Fusion interference, parts under
1 mm3 of bounding volume skipped). The same check flags cells against the holder
springs and end walls, as it should: the model shows those uncompressed.

## Sources

- Waveshare drawing and STEP: https://files.waveshare.com/wiki/ESP32-S3-Touch-LCD-2/ESP32-S3-Touch-LCD-2-C.rar
- SEN6x datasheet v1.0 (Oct 2026), figure 8: https://sensirion.com/media/documents/FAFC548D/6AC50BC5/PS_DS_SEN6x.pdf
- SEN6x STEP: https://sensirion.com/media/documents/0005B7E5/68C12844/PS_CD_SEN6x_D1.STEP
- Example retainer and foam: https://sensirion.com/media/documents/6E25B2D8/682EF111/SEN6x_Example_Retainer.STEP, https://sensirion.com/media/documents/0167F89C/682EF130/SEN6x_Example_Retainer_Sealing_Foam.STEP
- SEN6x Mechanical Design and Assembly Guidelines v1.01 (July 2026): https://sensirion.com/media/documents/4C2A5D87/6A70A6FF/SEN6x_Mechanical_Design_and_Assembly_Guidelines.pdf
- SEN6x Handling Instructions v1.1 (Aug 2026): https://sensirion.com/media/documents/13034ACB/6A7B333B/PS_AN_SEN6x_Handling_Instructions_D1.pdf
- SEN6x Temperature Acceleration and Compensation Instructions: https://sensirion.com/resource/SEN6x-temp-compensation
- MPD BK-18650-PC4 drawing: https://www.batteryholders.com/uploads/parts/BK-18650-PC4/datasheets/BK-18650-PC4-datasheet.pdf
- MPD STEP: https://www.memoryprotectiondevices.com/3D/download.php?pn=BK-18650-PC4&id=1435
- DS3231 module size: the AITRIP listing's drawing (Amazon B09KPC8JZQ)

## Parts (mm)

| Part | Size | Notes |
|---|---|---|
| Cover glass | 58.80 x 37.10 x 1.10, R2.60 | Landscape. Active area 41.20 x 31.00; margins 7.51 (left), 10.29 (USB end), 3.06 top and bottom |
| Board | PCB 48.24 x 35.04 | Glass front to PCB back 7.20, M2 nuts 9.73, USB-C 10.49, battery socket 10.63 |
| M2 nuts | 4x M2, 2.5 high, holes 42.20 x 29.00 | Keep screws to M2 x 4: a longer one reaches the LCD stack |
| USB-C | 9.6 wide, centre 8.39 behind the glass front | Mid-mounted, tip 1.19 past the PCB edge, 3.9 inside the glass edge |
| RST, BOOT | Side-press, 18.95 apart, centre 7.92 behind the glass front | On the USB edge, centred on the USB-C |
| Glass overhang | 5.08 at the USB end, 5.50 at the other | From the STEP |
| SEN66 | 55.2 x 25.6 x 21.3, 20 g | Connector sits in a ~6 mm rear recess |
| Holder BK-18650-PC4 | 77.70 x 40.22 x 21.54, 19.55 g | Four separate contacts, cells side by side, same direction: not series |
| DS3231 module | 38 x 21.7 x 9.2 with the header removed | |
| INA228 module | 25 x 22 x 4 with the terminal removed | Measured |
| Cells | Protected, 69 long | Measured. Diameter not measured |

Holder, from its STEP: springs 62.52 apart free, solid at ~71.76, so a 69 mm cell
deflects each spring 3.24 of the 4.6 available. MPD rates it 65-68, so 69 is 1 mm
over the rating; both cells are in it and charge to 4.12 V (2026-11-25). End walls are 18.16 apart at the
cell's centre height, so cells press in and the walls flex; the case leaves 0.5
for that. Screw holes are 3.2 with a 5.08 counterbore only 0.51 deep, under the
cell: pan heads would lift it. M2 countersunk heads seat on the 3.2 hole edge and
stay below the floor.

The chip outlined at the non-USB end of the PCB (red, marked C3, about 7 x 2) looks
like the 2.4 GHz antenna (**unconfirmed**). The STEP does not show it.

## Layout

Outer size **82.7 W x 74.8 H x 39.8 D mm**, 42.8 with the rail. The cells set the
width; the display is centred.

- **Screen:** it goes in from the front. The glass sits in a pocket 59.1 x 37.4,
  R2.75, its face flush with the case front (`inset` 0), with a 0.2 chamfer around
  the pocket to counter first-layer squish. A seat about 0.8-0.85 wide takes the
  glass, behind 0.3 of foam. The outer 3 mm of the glass is bare on its back (the
  touch film and flex cable are further in), so the seat touches only glass. The
  opening behind the seat is 56.8 x 35.5: the PCB passes it with 0.24 per side at
  the tightest.
- **Sandwich:** the screen plate is fixed to the tub, and four M2 x 4 screws go
  through it into the board's nuts, pulling the board back until the nuts seat on
  the plate (`nutGap` 0). That sets the glass height, not screw torque: boss height
  plus the 9.73 from glass face to nut top. The 0.5 foam tape, squeezed to 0.3,
  preloads the glass against the screws and takes the print's tolerance. The model
  puts the glass 0.02 behind the case face. If a print comes out proud or sunk,
  the fix is the height of the four plate bosses.
- **Front to back, upper bay:** glass 0-1.1, foam, seat 1.4-2.6, board to the nuts
  at 9.73, screen plate 9.73-11.73, 4.0 for the holder pins, holder base 15.73, rim
  37.27, 0.5 gap, back cover 37.77-39.77.
- **Lower bay:** gasket 2.0-3.0, SEN66 to 24.3, foam strip, clamp plate
  25.3-27.3, modules on its back from 29.8.
- **Divider** at Z 29.6-31.6. Wires pass it through two 8 x 3.6 slots beside the
  sensor, in front of the holder; seal them with foam.

## Printed parts

| STL | Print | Size (mm) | PETG at 100% |
|---|---|---|---|
| `tub.stl` | Front face down, no supports | 82.7 x 74.8 x 41.4 | 46 g |
| `back-cover.stl` | Inner face down, rail up | 82.7 x 74.8 x 5.0 | 18 g |
| `screen-plate.stl` | Front face down, posts up | 78.3 x 40.8 x 6.0 | 5 g |
| `sensor-clamp.stl` | Front face down, rails up | 76.7 x 25.1 x 4.5 | 5 g |
| `wall-plate.stl` | Wall side down, channel up | 48.0 x 54.0 x 4.8 | 10 g |
| `desk-stand.stl` | Upright on its base, channel vertical | 48.0 x 45.0 x 68.5 | 31 g |
| `test-front-slice.stl` | Front face down. The first 13 mm of the tub | 82.7 x 74.8 x 13.0 | 21 g |
| `gasket-template.stl` | Flat. Trace it onto the foam | 55.2 x 25.6 x 1.0 | 1 g |

The STLs are exported already in these orientations, each starting at the
origin, so they drop onto the bed as they are (exported 2026-11-10 from Case v3,
version 6). The desk stand prints upright, so the dovetail channel's walls come
out straight; on its side they would overhang.

PETG, not ASA, at least for everything but the wall plate and stand: Sensirion
says not to use materials with a strong odor near the sensor, and ASA gives off
styrene when printed. Its heat and UV resistance add nothing indoors.

Fixed in Case v3 version 5 (2026-11-10): the back cover's hood lip and the desk
stand's two ribs had been sketched at fixed coordinates, so when v3 made the case
1.3 mm shallower they stayed at the v2 depth. The lip hung 1.3 mm past the end
of the hood and stood 1.65 mm or more off the cover, holding nothing, and the ribs
stood 1.3 mm off the upright. Both are now driven by parameters. The lip is a
square 1.45 x 1.45 hook, 0.15 behind the cover, which prints as a 1.45 mm
overhang with the tub face down.

## Wood look (Bambu Studio, H2C)

Set per object on the Case plate of the Bambu Studio project "Air Sensor
SEN66"; sliced and checked in the G-code, then printed, stained and clear coated
by the operator (seen 2026-11-25: the arches on the top wall and the lines on the
front both show through the finish). Reworked 2026-11-14:
the tub's sides went from fuzzy skin plus walnut rings painted by height to
painted grain lines, because the texture came out bumpy and the rings read as
flat bands.

- **Tub sides** (2026-11-14, top and bottom walls redone 2026-11-16): the case
  is treated as one flat-sawn board whose grain runs across the front face.
  *Left and right walls:* 22 walnut lines each, running front to back (vertical
  as printed), painted with the colour-painting tool's Circle brush from the
  Left and Right views. Each line starts where one of the front face's 22 lines
  meets the edge, so the grain runs round the edge; the first and last sit on
  the rounded corners. Pen 0.4 (0.8 mm) for most, 0.5 for five, 0.7 for one.
  Lines stop 0.15 mm short of every opening; the one on the 1.5 mm bar between
  the two slots is kept straight there. In every layer a line prints as a
  0.8 x 1.0 mm walnut piece (the paint goes half way through the 2 mm wall).
  *Top and bottom walls* (print front, with the hood and vent slots, and print
  rear), 2026-11-16: cathedral grain, the nested arches of a flat-sawn face.
  Seven arches per wall, tips pointing to the case's right, 0.8 mm wide along
  the legs and up to 2.4 mm at the tip. The pattern is laid out as if the wall
  had no openings, and the vent slots and round holes simply cut it: an arch
  shows on a bar between two slots where its centre line falls on the bar and
  not where it falls in a slot, and it carries on at the far side of a hole.
  Each arch is `z = tip_z +- h * sqrt(tanh((apex - x) / L))`, plus half the
  front face's waviness; as (apex x, tip z, h up, h down, L, half-width at the
  tip), top wall: (92, 20.4, 19.3, 21.1, 30, 1.2), (78, 20.6, 16.1, 17.8, 26,
  1.2), (68, 20.3, 13.7, 13.4, 21, 1.1), (58.5, 20.7, 10.5, 10.1, 17, 1.0),
  (49.5, 20.4, 7.8, 7.8, 14, 0.9), (41, 20.7, 4.7, 4.8, 11, 0.8), (33, 20.6,
  2.0, 2.0, 8, 0.7); bottom wall: (92, 18.9, 21.6, 19.6, 30, 1.2), (78, 18.9,
  17.9, 16.1, 26, 1.2), (68, 18.6, 14.5, 12.6, 21, 1.1), (58.5, 19.0, 10.7,
  9.8, 17, 1.0), (49.5, 18.7, 6.4, 5.8, 14, 0.9), (41, 19.0, 4.0, 3.8, 11,
  0.8), (33, 18.8, 1.6, 1.4, 8, 0.7). The first one's tip is beyond the wall's
  end; on the top wall its upper leg runs along the hood.
  Painted with the Circle brush at one pen size (0.4): a stroke along the
  centre line, one along each edge where the arch is wider than 1.1 mm, two
  more half way where it is wider than 1.8 mm. Every pen circle sits 0.15 mm
  clear of every edge; beside an opening it is moved by up to 0.55 mm to manage
  that, so a line on a 1.7 mm bar runs within 0.3 mm of the bar's middle.
  About 550 short strokes per wall.
  History of these two walls: 22 front-to-back lines each (2026-11-14; they ran
  across the grain of the front), then 13 + 9 solid lens-shaped patches (same
  day; they read as holes). Both came off with the Fill tool (Edge detection,
  smart fill angle 0, filament 1, one click per connected walnut area).
  Checked in the G-code: 99.5 % of the arches' stroke points print in walnut
  with no gap over 0.6 mm, no walnut is left where the patches were, all 44
  side lines are there in every layer they cross, nothing else above the floor
  is walnut, and the outer walls are straight. The first layer of the front
  face is not affected (the wall paint starts in layer 2).
  **Cost:** walnut is in all 207 layers. 7h02m against 4h32m before the walls
  were painted, 233 filament changes against 74, 71 g birch + 14.8 g walnut +
  2.9 g support (6h50m with the patches, 8h04m with lines on all four walls).
  The slicer (filament-saving grouping) puts
  walnut alone on the left nozzle and birch with the support filament on the
  right, and counts the purges saved that way; the filaments have to be loaded
  to match.
  Removed the same day: the fuzzy skin painting (Fuzzy skin painting tool,
  Erase all painting) and the 15 rings (Height range with filament 1, in 8 mm
  bands from 3.0 mm up; 8 mm is that tool's limit).
- **Flat faces:** infill direction 0 on the tub and 90 on the back cover, so the
  first layer of the front and the top layer of the back both run left to right.
  The top of the cover's rail is 15 layers above its outer face, so with
  Monotonic line it came out across the grain; a height range modifier on the
  cover (right-click the object, Height range Modifier), 2-5 mm with infill
  direction 0, turns it (2026-11-14).
- **Two wood colours** (2026-11-11): project filament 1 is Bambu PLA Wood
  Classic Birch (AMS A4) and filament 5 is Bambu PLA Wood Black Walnut (A3);
  filament 1 had been set as PLA Matte.
- **Grain lines on the two flat faces** (2026-11-11): walnut lines painted with
  the colour-painting tool's Circle brush, running left to right like the print
  lines. Tub front face: 22 lines, stopping at the screen pocket and the sensor
  openings. Back cover outer face: 15 lines, kept between the vent slot rows and
  stopping at the rail and the lip notch. Pen size is the radius: 0.3 for most
  (0.6 mm lines), 0.5 for some, 0.7 for one per face. Paint reaches 3 layers
  into the tub's face and 5 into the cover's (the profile's bottom / top paint
  penetration), so walnut is now also in layers 0.2-0.6 and 1.2-2.0. Sliced:
  74 filament changes, 4h32m, 67 g birch + 10 g walnut + 2.6 g support. A wide
  pen run right up to the pocket also colours the pocket's inner wall; that was
  painted back to birch with Height range, bottom 0.7 / thickness 1.4.
  2026-11-14: the eight cover lines that meet the dovetail rail now carry on
  across the rail's top face, pen 0.4 for six and 0.5 for two (not 0.3, so they
  print along their whole length; checked).
  **Known flaw, found 2026-11-12:** some of the 0.6 mm lines on both faces do
  not print along their whole length (gaps of 1-13 mm; about 90 % of the tub's
  line length prints). See the width limit under the wall plate below. Widening
  them to pen 0.4 would fix it; left as is for now, by choice (2026-11-12).
- **Wall plate** (Wall Mount plate, 2026-11-12), same treatment on the side that
  shows when the case is off the wall. Three walnut rings by height (bottom /
  thickness): 1.0/0.2, 3.2/0.2, 4.0/0.4. A band must not contain a horizontal
  face (channel floor 1.7, screw recess floors 2.3), or that whole face turns
  walnut. 16 grain lines across the rails and the channel floor, left to right,
  stopping at the screw recesses: ten at pen 0.4 (0.8 mm), three at 0.5, one at
  0.7, and the two edge lines at 0.3. The wall-side face is left plain: it sits
  against the wall. No fuzzy skin: the screw recesses leave only 0.4 mm of wall
  at the two long edges. Per-object settings: top surface pattern Aligned
  Rectilinear and infill direction 0, so the rails' top layer (4.8) and the
  channel floor's (1.8) both run left to right; with Monotonic line they are 15
  layers apart and always end up at right angles. Sliced: 24 layers, 44m42s, 13
  filament changes, 6.8 g birch + 1.5 g walnut; walnut only in layers 1.0-1.8,
  3.4 and 4.0-4.8.
- **Painted lines need to be 0.8 mm or wider.** The profile uses classic walls,
  which drop any painted strip narrower than about 0.65 mm. A 0.6 mm line (pen
  0.3) sits on that limit: on the wall plate's channel floor all of them
  printed, on its rails most of them vanished until they were repainted at pen
  0.4. The paint tool shows the line either way; only the sliced G-code tells.
  Keep the pen circle wholly on the face (0.15 mm inside every edge): a circle
  hanging over an edge can also colour the vertical wall below it.
  In a straight-on side view the paint tool draws everything in one flat
  colour, so most openings cannot be seen: place strokes from the STL's
  coordinates, never over an opening (the brush would paint whatever is behind
  it).
  The Fill tool with Edge detection and angle 0 stays on one flat face and
  recolours one connected area of one colour per click. After a run of clicks
  or strokes the view can keep showing the old state until the camera moves.
- **Shading within each colour:** `tools/woodgrain_bambu.py`, a post-processing
  script that varies the nozzle temperature with height (wood-filled filament
  prints darker when hotter). It is entered in the project under Process >
  Global > Others > Post-processing scripts as
  `"<python.exe>" "<repo>/tools/woodgrain_bambu.py" --filament 1,5 --min 205 --max 235 --grain 3`,
  and runs for every plate that uses filament 1 or 5. Bambu Studio shows a
  security warning before running it (seen on most slices, not all). On the
  Case plate it adds 216 temperature commands and retargets the slicer's own
  "back to print temperature" commands for the two woods.
  MoonCactus's original `wood.py` must not be used on Bambu G-code: it deletes
  every M104 (the heat-up, the pre-cool and reheat commands around filament
  changes and both hotend-off commands) and writes commands above the header.
  Ours only adds to the print body. Not tried on the printer yet: watch that
  the nozzle temperature on the screen moves between layers.

## Hardware

- 4x M2 x 4 pan: screen plate to the board's nuts. Not longer.
- 8x M2 x 6 pan: screen plate to tub (4), clamp to posts (2), back cover (2).
- 4x M2 x 6 countersunk: holder to screen plate.
- Screws go straight into 1.75 pilot holes (`pilot`); no inserts.
- 3 zip ties, 3 mm wide or less: DS3231 (2), INA228 (1).
- 4 rubber feet, about 8 x 2.5.
- 1.5 mm closed-cell foam sheet, no adhesive: face gasket, rear strip, wire slots.
- 0.5 mm foam tape, cut into ~0.8 mm strips: the glass seat.
- 4 wall screws, 4 mm shank or smaller, for the wall plate.

## Assembly order

1. Solder everything on the bench. Join the holder's two + pins and two - pins
   with short 22 AWG; empty, + to + should read open. Bring both cells to the
   same voltage first.
2. Screen plate to tub, from behind.
3. Foam strips on the seat. Feed the board's wires through the opening and the
   plate window, and set the board in from the front.
4. Four M2 x 4 from behind, through the plate into the board's nuts, until the
   nuts seat on the plate. These sit under the holder, so the holder comes after.
5. Holder to screen plate, from inside the cell bays.
6. Modules to the clamp plate.
7. **Last, after the parts have aired out:** gasket and SEN66 into the ring, foam
   strip, clamp plate.
8. Cells. Back cover: slide its top edge up under the hood lip, then two screws.

The holder screws are reached with the cells out. Taking the screen out means
taking the holder off first.

## Parts to prepare

- INA228: with the terminal removed, keep VBUS tied to VIN+ (bridge the "V+"
  pads) or the firmware falls back to the GPIO5 divider.
- Battery leads: short 22 AWG, soldered. The bench wiring's ~0.57 ohm stops the
  charge near 80% (HARDWARE.md, "Measured charge").
- Header: clip the pins to ~1.5 mm instead of desoldering 28 of them. The plastic
  body stays inside the screen plate's window.

## Rules from Sensirion

- Openings at least 56 mm2 (inlets) and 148 mm2 (outlet), straight through a short
  wall; a mesh needs more area. Since Case v3 version 6 the front wall has one
  opening per port, shaped like it: round over the round inlet, a rounded square
  over the square one, a circle over the outlet. Each is 0.75 larger than the
  port (`portMargin`) with a 0.4 chamfer (`portChamfer`): 117 mm2 for the inlets,
  382 for the outlet. The ports, from Sensirion's STEP and relative to the
  sensor's lower left front corner as mounted: round inlet 6.04 dia at (48.5,
  18.2), 1.0 deep to its filter; square inlet 7.04 square at (48.5, 6.3), 2.4
  deep; outlet a ring of slots 20.54 across at (12.8, 12.8). Before v6 the wall
  copied the long slots of Sensirion's example foam, which showed the sensor's
  flat face beside each inlet.
- The face gasket has the same three shapes, 0.2 larger again (`gasketMargin`),
  so no foam edge shows through the wall. That leaves 3.46 of foam between the
  inlets and 1.58 around the outlet.
- Inlets and outlet sealed from each other and from the inside of the case.
- The rest of the sensor stays at room pressure, so the bay has its own vents.
- Openings must not face up. Facing forward is fine (figures 5, 6).
- Sensor below heat sources, less than 5 K over ambient, not insulated.
- Firm fixture plus foam decoupling. The fan runs at 4000 RPM; its dominant
  resonance is 1000 Hz, with others at 66.7, 200 and 333 Hz.
- Materials: PC, PEEK, Teflon, FR4 and Viton are listed. PETG and foams are not,
  so test them; nothing with a strong odor. Hot melt sparingly.
- Fit the sensor last, after everything has cured and aired out. No solvents or
  IPA near it. Nothing goes into the ports: damage to the round inlet's filter is
  permanent. This case has stain and a clear coat, which give off VOCs until they
  have cured: recoat only with the sensor out.

Printing front face down, the seat is a ring of ~1 mm overhangs, which should
need no supports (**unconfirmed**). The test slice shows it.

Sensirion's example foam is 0.9 thick with about 0.1 of squeeze, for a molded
retainer. This case uses 1.5 foam squeezed to 1.0 to take up FDM and sensor
flatness (0.5 on the sensor's face): a design choice, not tested yet.

## Open risks

- **Wi-Fi.** -72 dBm on the bench (2026-11-06), with little margin. The cells sit
  ~10 mm behind the PCB. In the finished case: -71 to -81 dBm where it stood
  (2026-11-25), and one restart took about 2 minutes to get back on Wi-Fi, another
  24 s. Raising `batteryGap` to 8 gives ~19 mm and a case 8 mm deeper.
- **Tipping.** On its own, ~0.7 N at the screen rocks it backward (estimate). The
  desk stand's base reaches 45 mm further back, about 4x that.
- **Temperature.** Built now, so measure it against a reference, then set the
  SEN66's temperature offset, which the firmware does not do yet. Reading warm
  also makes humidity read low (about 2 % RH per degree C at 30 % RH).
- **Screws in plastic.** PETG pilot holes wear. If the back cover comes off often,
  move to M2 heat-set inserts.
- **Exposed glass edge.** With the glass flush, nothing stands proud of it, so a
  knock or a face-down set-down lands on the glass. The 0.15 gap around it is a
  visible line and collects dust.
- **USB recess.** 15.8 deep, so it needs a straight plug no bigger than ~12 x 7.
  RST and BOOT are 2 mm holes in the right wall, ~17 mm from the buttons.
