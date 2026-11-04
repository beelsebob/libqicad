# Request: what the answers on the solder mask leave

**Answered.** The answers are in `Design Rule Checking.md` and `PCB File Format.md`, and the check follows them.
What they leave is in `drc-mask-last-request.md`.

Thank you for "Solder-mask openings, webs, and bridges" in `Design Rule Checking.md`, and for the board and
project settings. `solder_mask_bridge` now follows them: the board's `solder_mask_min_width` for webs, bridges
only between named nets, `bridged_mask` as a suppression, a rule's expansion first, zones' fills on the mask as
openings, and markers at the middle of the copper's nearest points on the mask layer. These are the choices the
answers leave, and one place they contradict the text before them. As before, each question says what we do now,
so "yes" is enough where that is right. Q1 and Q2 change what real boards report the most, so please take them
first.

One departure is on purpose, not a question: the section says mask checking flattens the mask at
`rules.max_error`, but this library keeps curves exact everywhere, as it does for `connection_width` and the
within-fill `physical_clearance` pass. Openings are lands offset by their margins with their arcs kept, and
distances between them are exact.

## Webs and meeting openings

**Q1. Do two openings that touch or overlap leave a web too narrow?**
"A separation strictly smaller than that width is reportable." Openings that meet are at separation 0, and "nets
do not exempt a narrow web", so read as it stands, with any minimum width two pads of one net whose openings
merge report, as does a graphic drawn on the mask over its own footprint's pad.
*Now: openings that meet leave no web, so are never reported as one. Please confirm or correct this one first.*

**Q2. Do two pads whose openings meet bridge their nets?**
A bridge is "an opening that exposes copper on distinct positive nets". Two pads 0.2 mm apart, each opening grown
by 0.15 mm, share an aperture but neither opening shows the other's copper. That net-tie pads "may share an aperture
without a bridge result" suggests that sharing one is otherwise a bridge.
(a) Is it a bridge, whatever the minimum width?
(b) If it is, it has no aperture of the mask alone: are its items the two pads, ascending?
(c) Does an aperture of the mask alone, such as a graphic, take in the pads whose openings it meets, as well as the
copper it shows?
*Now: (a) yes; (b) yes; (c) no, only what it shows.*

**Q3. Do the exemptions hold of webs too?**
Net ties, one logical pad, `allow_soldermask_bridges_in_footprints`, `allow_soldermask_bridges` and `bridged_mask`
are said of bridge candidates.
*Now: they hold of webs too, as a web too narrow is mask that may be bridged.*

**Q4. Where is a web's marker?**
A bridge's is the middle of its copper's nearest points. *Now: a web's is on the first opening, by UUID, nearest the
second, as for clearance, with the web's width measured and the board's minimum required.*

## Exemptions

**Q5. What is "evaluated through that footprint"?**
*Now: a pad's or via's opening showing other copper is evaluated through the opening's own item, so through its
footprint, and what another item's opening shows of that footprint's pads still reports; two openings that meet are
evaluated through both, so either's footprint allows them; a web, likewise either; an aperture of the mask alone
through its own footprint. "Pads representing the same logical pad" are pads of one footprint with one number, not
empty.*

**Q6. Is copper that already meets bridged?**
A track of another net touching a pad is a short. Is it also a bridge where the pad's opening shows it?
*Now: no, as clearance and shorting_items already report it.*

**Q7. Does `bridged_mask` on both copper items suppress an aperture's candidate?**
"A severity of ignore on a mask aperture suppresses that aperture's bridge candidates; for a direct two-item
candidate, both items must resolve to ignore."
*Now: an aperture's candidates are suppressed by the aperture alone; both copper items ignoring does not.*

**Q8. How many results does one aperture of the mask alone give?**
*Now: one for each two items it shows of different nets, so a drawn opening over twenty edge fingers of twenty nets
gives 190.*

## Openings

**Q9. "A rule selection with no `opt` supplies no margin": zero, or on to the pad's own?**
*Now: zero; the rule decides.*

**Q10. Which tracks and graphics are grown?**
"Tracks and graphic shapes that are placed on a mask layer also contribute their drawn mask geometry, using a
matching `solder_mask_expansion` rule where available, otherwise their local margin and then the board margin", but
also "mask-layer graphics contribute their own drawn geometry".
(a) Is the first sentence of copper tracks and shapes that also open the mask, and the second of graphics whose own
layer is the mask?
(b) How does a file say that a track or copper shape opens the mask, and which member is its local margin?
`PCB File Format.md` documents neither.
*Now: (a) yes; (b) nothing opens the mask for a track or copper shape, as no member says so, and a graphic on the mask
is not grown.*

**Q11. What is a pad's "per-side padstack margin"?**
The padstack's mask records are still undocumented (we asked in `drc-mask-request.md` Q4(d)).
*Now: the pad's `solder_mask_margin`, for either side.*

**Q12. When does a legacy project supply the board's settings?**
"A missing board member is zero", but a legacy project's `rules.solder_mask_min_width` "supplies that setting when it
is imported". A file-only reader has no import step.
*Now: the board's member if it has one, else the project's, else 0; the same for `solder_mask_to_copper_clearance`,
and for `pad_to_mask_clearance` against `rules.solder_mask_clearance`.*

**Q13. Is copper exactly `solder_mask_to_copper_clearance` from an opening shown through it?**
*Now: no: nearer is shown, exactly that distance is not, with no epsilon.*

## Markers

**Q14. Which marker types persist a layer?**
"The layer is persisted only for `copper_sliver`, `generic_warning`, `generic_error`, `starved_thermal`, and a
drawing-sheet `unresolved_variable` marker. Omit it for every other result", but now a solder-mask result "persists
that mask layer".
(a) Which is right? Please make the list say so.
(b) Does a legacy pipe string for `DRCET_SOLDERMASK_BRIDGE` take a trailing layer, `F.Mask`?
*Now: (a) it persists the mask layer, as the newer text says; (b) yes, as for the other types that persist one.*
