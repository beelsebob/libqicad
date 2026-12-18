# Footprint Checker

**Footprint Editor · KiCad 10.0.9 and KiCad 11 development build bed28eb8d8**

The Footprint Checker examines the current, editable footprint in isolation. It reports problems with courtyard geometry, mounting type, pads, holes, net ties and silkscreen. A clean result says nothing about clearance to neighbouring components, board-level net assignments, minimum annular ring or compliance with a fabricator’s rules.

These rules come from source review. The 10.0.0 baseline shares the 10.0.9 checks described here. Differences in the 11 build are marked below. The examples are original expected results, without GUI verification.

## Running and interpreting a check

Open **Inspect → Footprint Checker** and choose **Run Checks**. Opening the window alone displays existing markers. Each run replaces the previous markers, including hidden and excluded ones. With no footprint loaded, the prior markers are cleared and no new findings are produced.

Each finding has a category, severity, position and references to the affected items. Some categories carry additional detail. One object can have several findings. Counts refer to markers, so they can exceed the number of affected pads.

| Action | Observable result |
|---|---|
| Change the severity filters | Updates the list without rerunning checks. Errors and warnings are initially visible. Exclusions are initially hidden. Counts include hidden categories. Errors precede warnings. |
| Select All | Enables errors, warnings and exclusions. Clearing All leaves only errors enabled. |
| Select a result or one of its items | Focuses the corresponding object in the editor. A relevant layer can become visible and active. Selecting a canvas marker can reopen the list at its result. |
| Double-click a result | Hides the modeless window and preserves the selection for reopening. |
| Delete Marker | Removes that finding. The geometry stays unchanged and a later run can report it again. |
| Delete All Markers | Clears all results and resets the run status. Empty error and warning counts return to their pre-run state. A completed clean run shows zero. |
| Close | Clears the editor focus and leaves the markers available. Reopening on the same footprint preserves the run status. |

After editing the footprint, run the checks again to refresh the results.

## Diagnostic reference

The identifiers below are KiCad settings keys. The severity column describes the KiCad 10 Footprint Editor profile. The checker dialog filters existing results and has no controls for assigning severities.

| Identifier | Severity | Condition | Marker location |
|---|---|---|---|
| `malformed_courtyard` | Error | Open or self-intersecting courtyard | Gap or intersection |
| `missing_courtyard` | Error for a fresh library footprint, warning when loaded from a board | Neither side has an outline and the footprint requires one | Editor origin |
| `footprint_type_mismatch` | Warning | Declared and inferred mounting types disagree | Editor origin |
| `padstack_invalid` | Error | Invalid pad dimensions, shape or drill configuration | Pad position |
| `through_hole_pad_without_hole` | Error | Missing required drill dimension | Pad position |
| `padstack` | Warning | Questionable pad geometry, layers, margins or fabrication properties | Pad position |
| `holes_co_located` | Warning | Two round drills share a centre | Common centre |
| `hole_to_hole` | Warning | A distinct drill centre falls inside the first drill | First pad position |
| `shorting_items` | Error | Unauthorised direct pad contact or copper bridge in a net tie | Contact or bridge outline |
| `footprint` | Error | Unknown net-tie pad number or, in 11, membership in conflicting groups | Editor origin |
| `silk_over_copper` | Error | Silk graphic intersects a same-side solder mask opening | Collision point |

**KiCad 11 severity differences.** The active footprint tab’s settings matter. The editor reset profile uses the severities above. A new tab using default board settings can instead ignore missing courtyards and mounting mismatches and show silk-to-mask contact as a warning. A footprint opened from a board has missing courtyard set to warning. Compare the category and geometry separately from the visible list and counts. An ignored category can be absent from the list even when its geometric condition holds.

The editor origin is (0, 0). An origin marker may describe a footprint-wide condition even when no drawing or pad is present there.

## Courtyards

Front and back courtyard graphics form separate sets of contours. Text does not contribute. A footprint may have several disjoint closed contours. One side with an outline satisfies the presence requirement. Neither a matching outline on the opposite side nor enclosure of every pad is required by this check.

The endpoint joining tolerance is 0.02 mm. The geometric approximation tolerance for curves is 0.005 mm. Open contours can produce a marker midway across the gap. Self-intersections can identify both participating graphics. An invalid outline on one side is still reportable when the opposite side is valid.

**Allow missing courtyard** suppresses only the absence finding. Malformed geometry remains reportable. A malformed courtyard can also produce an absence finding if no outlines remain on either side.

## Mounting type

Only an explicit SMD or through-hole designation can produce a mismatch. The expected type depends on the following pad population.

| Eligible pads | Expected type |
|---|---|
| At least one plated through-hole (PTH) pad, including a mix with SMD pads | Through-hole |
| No PTH pads and at least one SMD pad on copper | SMD |
| Neither | Undetermined, so no mismatch |

Local and global fiducials, heatsink, castellated and mechanical pads are excluded from this inference. Ordinary, BGA, test-point and press-fit pads remain eligible. Non-plated through-hole (NPTH) and connector-type pads, as well as non-component pads in 11, do not establish a mounting type. A footprint with many SMD pads and one ordinary PTH pad therefore has an expected type of through-hole.

## Footprint file representation (questions 1–2)

The same format applies in a standalone `.kicad_mod` and a footprint inside a `.kicad_pcb`. For a standalone footprint use its file version. For an embedded footprint use the board file version.

| Feature | First format version | Where to look |
|---|---|---|
| Non-component pad | `20261031` | In the `pad` record, the positional type atom immediately after the pad number and before the shape is `non_component`. It occupies the same slot as `smd`. KiCad 10.0.9 has no such type. |
| Custom footprint stackup | `20250818` | A direct child `stackup` of the footprint contains repeated `layer` entries, each with one canonical layer name. Both target versions support it. |

**Absence of the footprint’s own stackup means automatic inner-layer expansion.** A valid explicit footprint stackup means custom layers. Neither the board’s physical stackup under `setup` nor a pad’s `padstack` selects this mode. The custom copper set must have an even count and be contiguous from the outer layers inwards. A four-layer example contains `F.Cu`, `In1.Cu`, `In2.Cu` and `B.Cu`. Technical layers are implicit and must be omitted.

For case 14 use an inner-layer non-component pad with front mask and omit the footprint stackup. Adding the four-layer stackup alone clears the automatic-expansion warning. The mask violation remains. A positive drill on such a pad is a model-level invalid state. The 11 reader resets an explicit ordinary drill on this pad type to zero, so a file carrying a positive drill need not reproduce that finding after loading.

## Individual pads

Geometry checks apply to each distinct padstack layer definition. A repeated warning at the same pad position can refer to more than one definition. Layer membership, drill requirements and fabrication properties also apply to the pad as a whole.

### Dimensions and shape

| Condition | Result |
|---|---|
| Standard pad width is zero or negative, or a non-circular standard pad has zero or negative height | Invalid padstack |
| Custom pad has more than one separate outer contour after combining its shapes | Invalid padstack. An internal cutout alone does not constitute a second outer contour. |
| Absolute horizontal trapezoid delta exceeds pad height, or absolute vertical delta exceeds pad width | Invalid padstack. Equality passes this test. |
| Negative rounded rectangle radius ratio or negative chamfer ratio | Invalid padstack |
| Rounded rectangle radius ratio exceeds 50 | Questionable padstack |
| Chamfer ratio exceeds 50 | Invalid padstack |

**Ratio compatibility detail.** The upper comparison in both versions uses the numeric value 50 on the ratio itself. A fractional ratio of 0.5 does not reach it. These thresholds describe this checker alone. Other editing or import constraints may prevent such values from reaching it.

### Holes and copper

**Drill comparisons (question 9).** Where the copper and drill prerequisites below hold, each padstack definition is tested against the same drill. A normal stack gives one comparison. Front/inner/back gives three, with one shared inner definition regardless of inner-layer count. A custom stack gives one per stored definition. Equal dimensions do not merge separate definitions. Multiple failures can therefore produce several findings at one position. Missing required drill dimensions are a pad-wide check.

- Both PTH and NPTH pads require a positive drill width. An oblong drill also requires positive height. Failure has the dedicated missing-hole category.
- An SMD or connector pad, or in 11 a non-component pad, with either drill dimension positive has an invalid padstack.
- For a pad on copper with positive drill width, either drill dimension at or below 4 nm (0.000004 mm) produces an invalid padstack. This numerical threshold supplies no manufacturing guarantee.
- For a drilled PTH pad on copper, a hole that removes all pad copper produces a warning. Partial breakout with copper remaining does not by itself trigger this warning. The Pad Properties dialog can separately flag incomplete containment.
- For other drilled pads on copper with positive drill width, the hole centre must lie within the pad shape. A centre outside warns.
- A non-NPTH pad with a nonzero drill dimension and neither front nor back copper warns.

### Layer and property combinations

All findings in this table are padstack warnings. The three SMD layer rows describe KiCad 10. The property and connector paste rows apply to both versions.

| Pad or property | Warning condition |
|---|---|
| Connector | Either paste layer is present. The SMD layer rules also apply. |
| SMD or connector | Both outer copper layers are present. |
| SMD or connector with one outer copper side | Opposite-side mask or paste is present. If both are wrong, only the mask mismatch is reported by this test. |
| SMD or connector without outer copper | At least one internal copper layer is present. A technical-layer-only pad escapes this particular warning. |
| Global or local fiducial, test point or heatsink | Pad type is NPTH. |
| Castellated or mechanical | Pad type differs from PTH. |
| Press-fit | Pad type differs from PTH or the hole lacks two equal positive dimensions. |
| BGA | Pad type differs from SMD. |

**KiCad 11 layer rules** replace the three SMD layer rows above. SMD and connector pads with no copper receive no copper-layer or side finding. For pads with copper the following conditions are independent.

| Condition | Result |
|---|---|
| More than one copper layer, including any combination with inner layers | One padstack warning |
| All copper is on inner layers | One padstack warning for missing outer copper |
| Front copper with back mask, or back copper with front mask | One mask warning |
| Front copper with back paste, or back copper with front paste | One paste warning |

The mask and paste tests still apply when both outer copper layers are present. The connector warning for paste on either side is additional. For example, a connector pad with front copper, back mask and back paste gives three warnings in 11 and two in 10.

**Non-component pads in 11** may occupy a single inner copper layer. They share the multiple-copper, mask-side and paste-side warnings above. Their other layer rules are distinct.

| Condition | Result |
|---|---|
| No copper | Invalid padstack. No further layer checks for this pad. |
| Only inner copper, with any front or back mask or paste | One invalid padstack finding |
| Any inner copper while the footprint automatically expands inner layers | One padstack warning that a custom stackup is needed |

### Non-component pad vocabulary

| Context | Value |
|---|---|
| Board or footprint pad type atom | `non_component` |
| Custom rule property `Pad_Type` | `Non-component` with a capital N and a hyphen |
| Gerber aperture function on outer or inner copper, ordinary pad with no special fabrication property | `Conductor` |

The rule value is nonempty. The Gerber default is correct for both copper layer classes when aperture attributes are enabled. Explicit fabrication properties can override it. Global and local fiducials, heatsink and castellated properties select their corresponding functions. BGA and test-point overrides apply on outer copper only. The ordinary copper function does not imply that a non-copper plot emits the same attribute.

### Local margins

A negative local electrical clearance warns. A negative local solder mask margin warns if its magnitude exceeds either full pad dimension. For custom shapes the comparison applies to each primitive’s bounding dimensions, with at most one such warning per layer definition. Equality does not trigger it.

For each axis of the paste check, let *d* be the pad dimension, *m* the signed local absolute margin and *r* the signed local ratio expressed as a fraction. Unset local values contribute zero. Custom pads use the pad bounding box dimensions.

**Tested dimension = d + m + round(d × r)**

Rounding is to the nearest nanometre. Either tested dimension at or below zero produces a warning. The absolute margin contributes once. For example, a 1 mm dimension, −0.75 mm margin and −25% ratio give exactly zero. This expression describes the diagnostic threshold only.

## Pairs of pads

### Round drills

A pair qualifies when each hole has equal, positive width and height. Unequal-axis slots are outside this pair check. Shared numbers and net ties never waive the drill check.

Coincident centres produce the co-location warning alone for the drill pair. For distinct centres, the distance must be strictly less than the first hole’s radius rounded up to whole nanometres to produce the proximity warning. The first pad is the earlier member of the pair in the footprint’s pad order.

**Order matters for unequal holes.** At 0.4 mm centre separation, a 1.0 mm drill followed by a 0.5 mm drill triggers the proximity warning. Reversing those pads does not. Two 1.0 mm drills 0.75 mm apart overlap physically yet escape this warning. Board-level hole clearance still needs checking.

### Boundary contact (question 3)

Direct pad contact, pad contact with a bridge outline and silk contact with mask all use zero added clearance. **Exact tangency has no universal yes/no answer.** The effective shapes matter. The following apply to both versions, using exact integer dimensions with no mask expansion.

| Effective geometry | Contact at equality |
|---|---|
| Two circular pads, centre distance equal to the sum of radii | No |
| Circle tangent externally to a straight rectangle edge or straight bridge outline | No |
| Two sharp rectangular pads sharing an edge or a corner | Yes |
| Sharp rectangular pad sharing a straight edge with a bridge polygon | Yes |
| Straight silk stroke beside a round mask opening, centreline distance equal to radius plus half the stroke width | No |

For the circular cases, moving one internal unit (1 nm) into overlap gives contact. For polygonal edges, an exact intersection or coincident point can suffice. Compare the actual outline after expansion and curve approximation. A polygonal approximation and an ideal circle can differ at the boundary.

### Straight sides of rounded shapes

In both versions, with ordinary unexpanded shapes, exact external tangency to a sharp rectangular edge gives **no finding** for a positive-radius rounded rectangle, a non-circular oval or a positive-width straight silk stroke. This holds along the flat span, away from the curved ends. The presence of a straight boundary alone does not determine the result.

| Pair, with parallel sides and overlapping spans | Exactly tangent | 1 nm penetration |
|---|---|---|
| 1 mm wide rounded rectangle with 0.2 mm corner radius against a sharp rectangle | No short | Short |
| 2 mm by 1 mm oval with its long side against a sharp rectangle | No short | Short |
| 0.2 mm silk stroke with centreline 0.1 mm outside a rectangular mask opening | No silk finding | Silk finding |
| Two sharp rectangular pads | Short | Short |

Assume different pad numbers on shared copper with no exemption and zero mask expansion. Use axis-aligned geometry and even dimensions in nanometres. A zero corner radius gives the sharp rectangle case. A round-ended pad tangent to the straight edge of a bridge polygon also needs penetration. A sharp rectangular pad can contact the same edge at equality. Polygonal approximations, including an expanded mask in 11, must be judged by their effective outlines.

### Direct copper contact

Pads must share at least one copper layer. Contact between effective pad shapes is tested at zero additional clearance for the relevant padstack layer combinations. Multiple layer combinations can yield multiple markers for one pair.

Contact is permitted for identical **non-empty** pad numbers or membership in the same declared net-tie group. Two blank numbers confer no exemption. Neither a positive board clearance requirement nor a schematic net assignment is needed to interpret this test.

**Fully drilled NPTH pads (question 8).** A non-plated hole that removes the entire nominal pad still participates with the full pad shape for direct contact and bridge checks. The drill is not subtracted for either comparison. The shared copper-layer requirement for direct contact still applies. For bridges the layer rules below apply. This differs from a test for remaining annular copper.

## Net ties

At least one non-empty group string enables the additional net-tie checks. Each group lists comma-separated pad numbers. Surrounding whitespace is stripped, empty entries are ignored and a backslash quotes the following character. For example, the group `A\,1, B` contains the two numbers `A,1` and `B`.

Each distinct unknown number produces one footprint-level error. Repetition inside a group is harmless. In 10, a known number in several groups has no separate diagnostic. In 11, each such number produces one footprint-level error regardless of how many groups contain it. In both versions the last group containing a number determines its contact permissions. A declared group permits a connection but does not require the pads to be physically joined.

Bridge checks are layer-specific.

| Version | Layers and participating pads |
|---|---|
| 10 | Only F.Cu, In1.Cu and B.Cu. A pad’s inferred shape can count even on a layer where the pad has no copper, giving a spurious bridge finding. |
| 11 | Every copper layer used by pads or other footprint copper. A pad participates only if present on that layer. |

Relevant copper includes footprint graphics and their children, copper fields and copper zones other than rule areas. For each connected outline of that non-pad copper touched by several pads, the first touching pad is the reference. Each subsequent pad outside the reference pad’s group, including an ungrouped pad, produces a short. Two ungrouped pads do not form a permitted group.

**Zones and repeated numbers (questions 6–7).** A non-rule copper zone contributes only its available filled polygons on the tested layer. An absent or empty fill contributes nothing, even when the zone boundary surrounds both pads. There is no outline fallback. Use the fill present at check time, which can differ from the saved fill after edits or a refill.

Two ungrouped pads with the same non-empty number joined by a copper graphic in a net-tie footprint produce a bridge short. The identical-number exemption applies only to direct contact. For example, with group `1,2` declared elsewhere, two separated pads numbered `9` on a single front copper bridge give one short. Including `9` in a declared group makes both members of that group.

The bridge marker lies on the outline nearest the midpoint of the two pad positions. It can identify the responsible copper object as well as the two pads. This additional bridge check applies only to net-tie footprints. An ordinary footprint still receives direct pad-contact checks.

## Silkscreen and mask

A front silkscreen graphic is checked against front mask graphics and pads with front mask openings. The equivalent pairing applies on the back. Each colliding pair can produce an error. The comparison uses the effective shapes at zero additional clearance.

Exposed copper alone does not establish a violation. A mask graphic without copper can trigger one. Opposite sides are independent. Separate footprint fields and zones are outside this graphic-pair check. It does not verify silk-to-silk spacing or minimum text dimensions.

### Mask openings and graphics (questions 4–5)

| Opening | KiCad 10.0.9 | KiCad 11 build |
|---|---|---|
| Pad on the corresponding mask layer | Effective pad shape alone. Pad, footprint and board mask margins have no effect here. | Same-side pad shape with the effective mask expansion. A pad with no copper layers gets zero expansion. |
| Outer copper graphic with `solder_mask` enabled | Participates on the matching mask side at its unexpanded geometry. | Participates on the matching side with the effective stroke width adjusted by twice the graphic’s mask expansion. |
| Graphic drawn directly on mask | Its own geometry | Its own geometry |

In 11, without active mask expansion rules, the first specified pad margin wins in this order — side-specific pad setting, footprint setting, current editor board setting, then zero. An explicit zero overrides inherited values. The values are never added. Negative expansion is limited to half the smaller pad dimension inward. A nominally copper-bearing NPTH pad remains eligible for expansion even when the hole consumes the pad. If the editor has active mask expansion constraints, the evaluated optimum supplies the pad margin, defaulting to zero if absent. The editor board’s settings need not match a separate project board.

For an outer copper graphic in 11, the first available value is the rule optimum, graphic margin, board expansion or zero. For an unfilled stroke, shrinkage stops at zero width. The footprint pad margin does not enter this graphic calculation.

Free text, text boxes, tables, dimensions and barcodes all qualify as footprint graphics on either side of the comparison. Free text uses its lettering, text boxes include lettering and enabled border geometry, dimensions include text and linework, and barcodes use their polygon geometry. Tables include the overall quadrilateral, so a blank cell interior can count. A table is one top-level item here. Separate footprint fields and zones remain excluded.

## Independent conformance cases

Start each case with a fresh library footprint, a valid closed front courtyard, unspecified mounting type and otherwise valid, separated pads. Apply only the stated changes. Compare the named findings independently of unrelated categories. Severity labels assume the 10 editor profile. In 11 use the active tab’s severity settings.

| Case | Change | Expected finding |
|---|---|---|
| 1 | Replace the front courtyard with two disjoint closed back rectangles | No courtyard finding |
| 2 | Remove all courtyard graphics | Missing courtyard error. Allowing a missing courtyard clears it. |
| 3 | Keep the front contour and add a back rectangle with a 0.1 mm gap | Malformed back courtyard only |
| 4 | Declare SMD and add one SMD pad and one ordinary PTH pad | Mounting mismatch warning. Marking the PTH pad mechanical removes the mismatch. |
| 5 | Overlap two front SMD pads numbered 1 and 2 | Short. Changing both numbers to 1 permits contact. |
| 6 | Place two PTH pads numbered 1 at the same position with identical round drills | Co-location warning, no direct short |
| 7 | Put front copper, back mask and back paste on one SMD pad | 10 gives one mask warning. 11 gives separate mask and paste warnings. |
| 8 | Declare groups `1,2` and `2,3` with all pads present | Only 11 reports conflicting membership for 2. In both versions pad 2 may touch 3. Direct contact between 1 and 2 produces a short. |
| 9 | Declare group `1,2` with only pad 1 present | Unknown pad 2 at the origin |
| 10 | Join separated pads 1, 2 and 3 with one front copper rectangle, with pad 1 first and only group `1,2` declared | Bridge short involving 1 and 3 |
| 11 | Cross a front mask rectangle with a front silk line | Silk error. Moving only the line to back silk clears it. |
| 12 | Delete a short marker and rerun without editing | The short reappears. Separating the pads and rerunning clears it. |
| 13 | Put one SMD pad on F.Cu and In1.Cu with no technical layers | No layer warning in 10. One multiple-copper warning in 11. |
| 14 | In 11, use a non-component pad on In1.Cu only, with front mask and automatic inner-layer expansion | One invalid padstack and one stackup warning. Removing mask and choosing a custom stackup clears both. |
| 15 | Declare groups `1,1,2` and `3,4` with all four pads present and separated | No membership error |
| 16 | On In2.Cu join PTH pads 1 and 3 with a filled copper rectangle. Use a stackup with that layer, separated pads and group `1,2` with pad 2 elsewhere | No bridge finding in 10. One bridge short in 11. |
| 17 | Two 1 mm circular SMD pads with different numbers, 1 mm apart centre to centre, then 0.999 mm apart | No short, then one short. Repeating with aligned 1 mm squares gives a short at both distances. |
| 18 | Put a 0.1 mm wide front silk line 0.60 mm from the centre of a 1 mm round front pad with front mask. Set pad mask expansion to +0.10 mm. | No silk finding in 10. One in 11. Explicit zero clears it in 11. |
| 19 | In a net tie, surround two separated ungrouped pads numbered 9 with a front copper zone. Declare group 1,2 elsewhere. | No bridge without fill. A single continuous fill overlapping both pads gives one bridge short. |
| 20 | Overlap a front SMD pad with a 1 mm round NPTH pad having a centred 1 mm drill and front copper membership | Direct short despite the absence of an annular ring |
| 21 | Use a 0.8 mm PTH drill and centred circular front, inner and back definitions of 1.4, 0.6 and 0.6 mm respectively | Two warnings for no remaining copper, one each for inner and back |
