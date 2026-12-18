# Reference images in rotated and flipped footprints

KiCad 11 development revision `bed28eb8d8` · Native PCB and footprint formats · Source review only

## 1. Image position and rotation

**In a saved board, an image inside a placed footprint has a board-space centre and a board-space angle.** This corrects the earlier description of the centre as footprint-local. The child keyword is `image`. The same image layout applies at board level and inside a footprint.

In normal board output the footprint placement precedes its images. Read the image’s `at` as the final centre in millimetres and `rotate` as the final counter-clockwise angle in degrees, with zero for an omitted angle. Do not add the parent angle or transform the centre again. The image has its own scale. The footprint’s scale is not an extra image multiplier.

A standalone library footprint normally faces front at zero rotation. Its image coordinates and angle describe that library drawing. **Placing or editing** a footprint changes the image along with it. Moving the footprint translates the image centre by the same displacement. Turning the footprint rotates the centre around the pivot and adds the turn to the image angle. The next board save already includes both changes.

**Example.** A front library footprint anchored at the origin contains an image centred at (3, 1) mm with a 20° angle. Place the anchor at (100, 50) mm and turn the footprint +90° at unit scale. The offset becomes (1, −3) mm. The board image records (101, 47) mm and 110°. Reopening that board leaves both values unchanged. If the same board record instead omits `rotate`, the image is at 0° even though the footprint is at 90°.

## 2. Flipping to the other side

**A flip reflects the centre, mirrors the actual raster and changes the angle.** A paired layer changes to its opposite, for example from front fabrication to back fabrication. Image scale and opacity are unchanged. The mirrored pixels are saved in `data`. There is no additional image mirror flag to apply on read. A back-side layer alone does not request another reflection.

Let θ be the image’s current board angle. The raster columns in the table describe the decoded, unrotated picture. The rotation applies to that picture. Reduce image angles to the interval from 0° inclusive to 360° exclusive. A zero result normally omits `rotate`.

| Object flipped | Direction | Change to decoded raster | Saved image angle |
|---|---|---|---|
| Image alone | Top–bottom | Reverse row order | −θ |
| Image alone | Left–right | Reverse column order | −θ |
| Whole footprint | Top–bottom | Reverse row order | −θ |
| Whole footprint | Left–right | Reverse row order | 180° − θ |

For a flip about a point (a, b), a centre (x, y) becomes (x, 2b − y) for top–bottom, or (2a − x, y) for left–right. The whole-footprint formulas use the same pivot as the footprint. Its own angle φ becomes −φ or 180° − φ respectively, modulo a full turn.

A left–right flip has two equivalent visual representations. Reversing the rows and adding a half-turn gives the same displayed reflection as reversing the columns. This explains why flipping the whole footprint and flipping only its image can produce different saved angles and raster data for the same visible result.

## Conformance cases

Start each case with a front-side image at (103, 51) mm and 30°, and use (100, 50) mm as pivot. For the footprint cases, put the footprint anchor at that pivot. Use a lossless picture with a distinctive mark in the upper-left corner. Inspect the decoded raster before applying its saved rotation.

| Operation | Saved centre (mm) | Saved angle | Mark in decoded raster |
|---|---|---|---|
| Flip image top–bottom | (103, 49) | 330° | Lower left |
| Flip image left–right | (97, 51) | 330° | Upper right |
| Flip footprint top–bottom | (103, 49) | 330° | Lower left |
| Flip footprint left–right | (97, 51) | 150° | Lower left |

Repeating the same flip restores the original geometry, layer and pixel orientation. Encoded bytes may differ after re-encoding. Changing only the viewing side leaves the stored image unchanged.

## Version boundary

The image `rotate` and `opacity` members begin at `20261025`. KiCad 10.0.9 has no stored arbitrary image angle. Its side flips also mirror the bitmap. For a KiCad 10 file, inspect the decoded picture itself rather than expecting a rotation member.

### KiCad 10.0.9 — turning a placed footprint

A footprint containing an image can be turned by 45° and saved. The image centre follows the full turn about the pivot. The picture itself turns only in quarter turns, applied at edit time. Each edit uses the **change** in footprint orientation, independently of earlier turns. Express that change as a counter-clockwise angle from 0° inclusive to 360° exclusive. At an exact halfway angle the smaller adjacent quarter turn wins in that range.

| Change in footprint angle | Change in picture orientation |
|---|---|
| 0° through 45° inclusive | None |
| Above 45° through 135° inclusive | 90° counter-clockwise |
| Above 135° through 225° inclusive | 180° |
| Above 225° through 315° inclusive | 90° clockwise |
| Above 315° and below 360° | One full turn, visually unchanged |

For example, start with a 60 × 40 pixel image whose centre is 2 mm to the right of the footprint anchor. Rotate about that anchor. Offsets below are in millimetres, with positive Y down.

| Edit | Final centre offset | Final raster |
|---|---|---|
| One +90° turn | (0, −2) | 40 × 60, turned 90° counter-clockwise |
| One +45° turn | (1.414214, −1.414214) | 60 × 40, unchanged |
| One −45° turn | (1.414214, 1.414214) | 40 × 60, turned 90° clockwise |
| Two successive +45° turns | Approximately (0, −2) | 60 × 40, unchanged |

A board save records the resulting centre and embedded picture without an image angle. On reload, use them as stored. The final footprint angle alone cannot recover the picture orientation. A non-quarter-turn footprint angle is valid in KiCad 10. This rule describes native edits and does not guarantee lossless conversion of a KiCad 11 image carrying its own arbitrary angle.
