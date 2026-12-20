# Schematic and board synchronization

KiCad provides two explicit operations. **Update PCB from Schematic**
(forward annotation, F8) applies schematic design data to the board.
**Update Schematic from PCB** (back annotation) applies selected changes
from linked footprints to the schematic. Both list proposed changes and
diagnostics before applying them. The editor-to-editor workflow exchanges
netlist data directly. There is no intermediate file to save or import.
The numbered file results describe the 10.0.0 baseline. See
[Changes after 10.0.0](#changes-after-1000) for corrections in 10.0.7
and additional behavior in the development checkout.

## Matching footprints and symbols

Normally the board footprint's `path` identifies the schematic symbol
in its sheet instance. A symbol UUID identifies the item within its
schematic file, and the sheet path distinguishes repeated uses of that
file. The footprint has a separate board UUID. Its reference is a
designator shown to the user and may change independently of the link.
For a multi-unit component, forward annotation can match a path belonging
to any of the component's units. Back annotation applies the footprint's
component changes to the matched multi-unit component.

Both directions offer **Re-link footprints to schematic symbols based on
their reference designators**. Use reference matching to recover associations
when symbol identities have changed, for example after recreating a symbol
under the same designator. The board gets the current schematic link when
the operation is applied. Use path matching for ordinary reannotation and
after re-linking. An ambiguous reference is unsuitable as an identity.
Back annotation disables reference-designator updates in re-link mode,
because the designator is the match key. The back-annotation re-link step
also invokes the board-side update by reference with footprint replacement,
unused-footprint deletion and group transfer disabled.

For the logical input, see [Schematic Connectivity](Schematic%20Connectivity.md)
and [Netlist Export](Netlist%20Export.md). The schematic hierarchy and
footprint's stored `path` are the authority for links. The display sheet
name and exported netlist path fields have their own conventions.

## Update PCB from Schematic

1. Resolve the schematic's components, footprint assignments and connectivity.
   A symbol excluded from the board contributes no footprint. DNP and
   exclusion from BOM still permit a footprint and its connections.
2. Match existing footprints and load library footprints for components
   that need new ones. The added footprints are presented for board
   placement. A missing library definition can prevent the corresponding
   add or replacement and is reported. Replacing a footprint uses the
   existing placement, side and board identity. See [Replacing a placed
   footprint](Footprint%20File%20Format.md#replacing-a-placed-footprint).
3. Update the linked footprint's reference, value, schematic path, sheet
   metadata and footprint filters. Transfer the applicable DNP, BOM and
   position-file attributes, schematic component classes, and multi-unit
   pin information. Schematic class assignments become stored footprint
   memberships. Dynamic PCB assignments still resolve from project rules.
4. Assign nets to copper pads through the logical component's pin-to-pad
   mapping. The assignment is per pad number after mapping and includes
   schematic pin function and type metadata. A pad with no corresponding
   logical net, or with no copper, is disconnected. Existing copper is
   retained for the layout. Board connectivity is rebuilt, so retained
   tracks and vias can acquire updated net assignments. For obsolete zone
   nets, KiCad can use a formerly connected pad's new net or a detected
   old-to-new net name change. Stitching vias can use the name change
   where there is one. An unresolved assignment can need manual repair.

| Option | Effect |
| --- | --- |
| Replace footprints with those specified by symbols | Allows exchanging the existing library footprint for the schematic's assigned one. A footprint lock blocks exchange unless overridden. This option concerns a changed assignment. Use **Update Footprints from Library** to refresh the definition of an existing assignment. |
| Delete footprints with no symbols | Deletes unused footprints. A footprint marked `board_only` is protected from ordinary unused-footprint cleanup. If an unmatched footprint is retained, KiCad 10.0.0 can clear its obsolete schematic path. |
| Override locks | Allows otherwise applicable deletion or replacement of locked footprints. |
| Group footprints based on symbol group | Transfers schematic group association for linked footprints. This can change an existing board group membership. |
| Update footprint fields from symbols | Transfers field values by name. Existing field placement and style are retained. New fields start hidden on the Fab layer of the footprint side. Reference and Value are updated independently of this option. |
| Remove footprint fields not found in symbols | Removes extra user fields. Built-in fields are protected from deletion. |

Forward annotation also transfers the schematic's variant registry and
applicable per-footprint variant data. Where variants assign different
library footprints to one component, the board can contain a separate
physical footprint for each distinct assignment, sharing the schematic
association. These are alternatives for different variants. In 10.0.0,
when replacement is enabled, stale variant alternatives can be removed
even if ordinary unused-footprint deletion is disabled. A footprint lock
still protects them unless overridden. With replacement disabled, the
10.0.0 updater can add a missing assigned footprint while leaving an
existing footprint with a different library ID in place. Review the
preview for additions as well as exchanges.

Forward annotation transfers connectivity and metadata. Trace routing,
component placement and copper-zone outlines remain board design work.
Recheck DRC and zone fills after changes that affect copper or placement.

### Forward annotation file results in KiCad 10.0.0

1. **Defaults.** Replacement and field updates are on. Reference re-linking,
   unused-footprint deletion, lock override, group transfer and extra-field
   removal are off. These switches are not project-file settings. An
   independent tool reading a netlist can expose its own option defaults.
2. **Added footprint.** The library supplies the side, orientation and lock
   state. A normal KiCad library file is saved in its front-side, zero-angle
   frame. The sync has no final design position to transfer from the schematic.
   Before manual positioning, KiCad uses the page centre for an empty board,
   or the horizontal centre of the board-edge bounds and 10 mm below their
   bottom for a nonempty board with nondegenerate edge bounds. With no usable
   edge bounds on a nonempty board, the initial anchor is the page origin.
   The final file stores the resulting placement. Sync does not set `placed`
   to true. A standalone tool's choice of initial position is a convention.
3. **Multi-unit link.** Matching accepts any listed unit UUID under the
   component's UUID sheet prefix. The written path always appends the
   **first** UUID in `tstamps`, even if another listed unit matched the
   previous path. This applies to new and existing footprints. The primary
   UUID is normally last in native netlist output. For a single-root
   design, a root placement has `/SYMBOL-UUID` and a child placement has
   `/SHEET-SYMBOL-UUID/SYMBOL-UUID`.
4. **Value.** The netlist's `~` is copied literally to Value. A native
   netlist uses it to encode an empty schematic Value.
5. **Sheet metadata.** `sheetname` takes the component's human sheet path,
   with its existing slashes, or its `Sheetname` property when the path is
   empty. `sheetfile` takes the component's `Sheetfile` property as supplied.
   No lookup in `design.sheets`, basename conversion or path relativization
   is needed. An unnamed root has human path `/`. A root with no populated
   `Sheetfile` property gets empty `sheetfile`, not an inferred filename.
6. **Units and jumpers.** Copy the component's unit name and number lists.
   KiCad exports them from the cached library symbol, including for a
   single-unit symbol. These are symbol pin numbers, with stacked pin
   numbers expanded, independently of the mappings used for net nodes.
   The duplicate-number jumper flag and jumper groups also come from the
   component data. Incoming empty groups can clear library groups.
7. **Attributes.** Transfer DNP, Exclude from BOM and Exclude from Position
   Files, with absent properties clearing the corresponding flags.
   Exclude from Position Files comes from the schematic symbol's setting.
   Variant alternatives can take their associated variant's values.
   Exclude from Simulation and Exclude from Board do not become footprint
   flags in this transfer. Excluded symbols are omitted by the native
   board exporter and skipped if marked in an imported component.
8. **Field updates.** Reference and Value are independent. Footprint is the
   library identifier. Other incoming field entries, including Datasheet
   and Description when supplied, follow the field-update setting.
   An explicitly empty incoming value is assigned even to a newly created
   field. A field omitted by the exporter is a different case. An existing
   field keeps its style and position. A new field is hidden at the
   footprint anchor on its side's Fab layer and uses board field style
   defaults, including the applicable orientation.
9. **Field deletion.** The protected built-in fields are Reference, Value,
   Datasheet and Description. A `ki_` prefix grants no general protection
   to an ordinary user field. Reserved metadata may have a separate form.
10. **Footprint filters.** The reserved `(property ki_fp_filters STRING)`
    is schematic footprint-filter metadata, without text placement or
    effects. An absent input clears it and empty metadata is omitted.
11. **Variant alternatives.** Try to reuse each requested footprint ID
    among linked footprints. Replacement can exchange an unused,
    no-longer-requested footprint for the missing base assignment.
    Missing requested alternatives are added from the library. With
    replacement off, even a sole missing base assignment can be added
    alongside a retained old footprint. Stale alternatives can be removed
    when replacement is on, subject to locks. The alternatives receive the
    same component link, pad assignments and class membership. A
    non-base alternative has base DNP set. Store variant overrides only on
    the footprint associated with that variant, including the base
    footprint when it is the selected one. The `Footprint` override
    selects the physical footprint and is not copied as an ordinary
    variant field. A variant selecting another footprint does not require
    a synthetic DNP override on the base footprint. For an alternative,
    the first associated variant can supply its base field and attribute
    values. The native output is not a verbatim copy of the input
    variant records.
12. **Retained unmatched footprints.** Clear the obsolete `path` and leave
    `sheetname` and `sheetfile` alone. This applies even when a lock or
    `board_only` protects the unmatched footprint from ordinary deletion.
    A footprint that still matches a participating component can retain
    its link even when it was not selected for an exchange.
13. **Variant registry.** Synchronize names and descriptions to the
    schematic list, removing names no longer present. The board writer
    omits an empty registry. Otherwise `variants` is a root record in
    the header after setup and board properties, ahead of the board items.
14. **Groups.** Match by the transferred group UUID. A new group uses that
    UUID and takes the name and design-block library link from the
    transferred group. A linked footprint leaves its prior group when
    its incoming group differs, including when it has no incoming group.
    KiCad can remove a prior group reduced below two members by this
    transfer. The transfer assigns footprints to their reported group.
    It does not reconstruct a tree of nested group memberships.
15. **Routed copper.** Net propagation uses the board connectivity graph,
    with contact of effective copper on a shared layer. It does not
    require coincident endpoints or equal old nets. It uses the new pad
    assignments, including unchanged pads, and skips propagation through
    a cluster with conflicting pad nets. Zones are excluded from this
    propagation. A cluster with no pad can use an existing net from the
    cluster. Loss of pad contact by itself does not clear a track's net.
16. **Zones and stitching vias.** A net absent from the incoming netlist
    is eligible for this repair. For a copper zone, prefer the first
    changed net of a pad previously connected to its fill, then use a
    recorded old-to-new pad net change. The lookup is not an
    outline-containment or unanimity test. For a via with a missing net,
    use the recorded name change directly. If several pad changes supply
    different targets for one old name, the last recorded change for
    that name supplies this fallback. Unresolved cases are reported.
    Rule areas are skipped. The zone check also accepts a name starting
    with a present net name, accommodating internally suffixed nets.
17. **Pad eligibility.** A net requires a copper layer and a valid
    pad-number match. Empty pad numbers cannot supply a valid match.
   Native lookup also accepts a match by expanded stacked pin number.
   The copper test is on pad layers, so a non-plated
    drill does not by itself imply the absence of copper. Net and pin
    metadata have separate handling. A matching pin type can survive
    on a non-copper pad. A disconnected pad has its pin function cleared.
18. **Ambiguous reference.** There is no general forward-annotation
    policy that rejects every footprint and component with a duplicate
    reference. The matching pass collects case-insensitive matches and
    can select an existing footprint by the requested library ID from
    those candidates. In normal direct transfer the schematic must
    first satisfy annotation requirements. With ambiguous imported data
    there is no portable expectation of a unique association. Refusing
    ambiguity in a separate tool is a tool policy.

## Update Schematic from PCB

This direction works on linked components in the schematic hierarchy.
Board-only footprints are skipped. A footprint with no matching symbol
does not create one, and deleting a footprint does not delete its symbol.
The board provides the current footprint assignment, field values,
assembly flags and pad net names. Placement, pad geometry, routed shapes,
copper fills and board design rules remain in the board.

| Option | Effect |
| --- | --- |
| Reference designators | Copies the linked footprint's reference to the symbol's matching schematic instance. |
| Values | Updates the symbol's Value field. |
| Footprint assignments | Sets the symbol's Footprint field to the footprint's library ID. The schematic symbol definition stays the same. |
| Attributes | In KiCad 10.0.0, transfers DNP and Exclude from BOM. |
| Other fields | Updates field text by name, creates missing fields hidden at the symbol anchor, and removes nonmandatory schematic fields absent from the footprint. Existing field styling and placement are retained. |
| Net names | Uses the linked footprint's numbered pads with nonempty net names to infer changes to the schematic nets. |
| Prefer symbol unit swaps over label swaps | When net changes can be explained by swapping compatible units of the same component, changes the instance unit selections. Requires Net names. |
| Prefer symbol pin swaps over label swaps | When a reciprocal net swap can be explained by swapping two pins of one symbol, prefers that change if unconstrained pin swaps are enabled and the placement can be edited independently. Requires Net names. |

Existing schematic fields that contain text variables are protected from
the ordinary text replacement. In 10.0.0 the board data used by this
operation carries base footprint fields and attributes. It does not carry
the board variant registry or write variant overrides back to the
schematic. Multiple incoming footprints with the same match key produce
a duplicate association diagnostic.

### What a net-name update changes

Back annotation compares the board pad's short net name with the
schematic connection's local name in the matched instance. It works
through the schematic connection and its physically connected naming
items. It can change a driving local, global or hierarchical label or
sheet pin. If an ordinary pin names the connection, it can add a local
label at that pin. A power-pin-driven net cannot be renamed this way and
produces a diagnostic. When an eligible unit or pin swap is applied, the
corresponding label edits are unnecessary. KiCad recalculates connectivity
after applying the edits.

An empty board pad net does not request deletion of a schematic wire.
This operation uses named pad connections and schematic labels or swaps.
It does not reconstruct the schematic topology from track or zone
geometry.

The older `.cmp` association-file workflow can transfer footprint
assignments and fields. It does not provide the net-name and swap
operations described above.

## Back annotation file results in KiCad 10.0.0

19. **Defaults.** Reference re-linking is off. References, values,
    footprint assignments, attributes, other fields, net names and both
    swap preferences are on. The separate unconstrained-pin-swap
    permission defaults to false. These synchronization switches are not
    project-file settings.
20. **References.** Change the instance reference for each matched unit
    on that unit's own sheet path. The file's placed Reference property is
    serialized from the ordinal instance, the first hierarchy path for
    that screen, with a fallback to the first stored instance. It can
    therefore change for a reused sheet when that instance is updated.
21. **Other fields.** Datasheet and Description are included. Reference
    and Value are skipped in the board's field map, and library assignment
    comes through the dedicated Footprint option. Mandatory schematic
    fields are protected from deletion. There is no generic `ki_`
    prefix exception for user fields actually present in the field map.
22. **Variables.** Existing Reference, Value, Footprint and other fields
    with recognized text variables are skipped for value replacement.
    This does not protect a nonmandatory field from deletion when the
    board supplies no such field. There is no required warning for a
    protected value.
23. **New fields.** An added user field starts hidden at the symbol
    anchor, with the schematic's default text size and normal field
    text defaults. The default is 50 mil (1.27 mm) if no project setting
    changes it.
24. **Attributes.** Write DNP and the inverse of Exclude from BOM
    (`in_bom`) on the placed symbol. These are base flags, not
    per-instance or per-variant overrides.
25. **Name comparison.** Compare the board's stored short name, after
    the last actual slash, with the schematic connection's local name.
    Preserve brace escapes in this comparison. An escaped slash is
    part of the name. Nonempty generated names are included. No
    special filter prevents their use as label text.
26. **Renaming.** Choose the highest-priority naming item physically
    connected to the pin in that sheet instance. A label or sheet pin
    can be renamed directly. A sheet-pin rename has no paired child-label
    rename. Editing a shared sheet item can affect every use. An ordinary
    driving pin gets a local label. A pin without a connection record
    is skipped, and a power-pin driver produces a diagnostic. There is
    no conflict-wide rejection for inconsistent pad requests and no
    general rejection of bus-member names. This is not a net-wide
    transaction that validates all names before changing labels.
27. **New labels.** Write a local label at the driving pin's connection
    point, with the project default schematic text size and no extra
    fields. Its direction is derived from the pin direction after the
    symbol's rotation and mirrors. The label extends away from the body.
28. **Unit swaps.** Within a matched component, compare whole ordered
    sequences of nets in library unit pin order. A swap requires a
    one-to-one assignment of those sequences across the units. There
    is no separate equality test of pin names or electrical types.
    Save the resulting instance unit selections. The top-level unit
    follows the ordinary ordinal-instance save convention. Pin UUIDs
    are not reassigned by matching pin names.
29. **Pin swaps.** A reciprocal net change can exchange the two pins'
    positions, orientations and lengths in the schematic's cached
    symbol definition. This is a geometry edit, with pin numbers still
    identifying the same logical pins. It is not a `pin_map_override`.
    The permission is `input.allow_unconstrained_pin_swaps` in the
    per-user `eeschema.json`. A symbol shared by multiple sheet
    instances or across projects is ineligible for this local edit.
    A design-block library link alone is not the eligibility test.
30. **Re-link sequencing.** Back annotate by reference first, with
    reference renaming disabled. Then update the board by reference
    using the resulting schematic. The board step disables replacement,
    unused-footprint deletion, group transfer and optional user-field
    updates and deletion. It still applies ordinary board synchronization
    data, including pad nets, values and links.
31. **Duplicate associations.** Back annotation retains the first
    incoming footprint for a match key and reports an error for the
    later duplicate. The first can still be applied. There is no
    rule that discards both.
32. **Shared sheets.** References are instance data. Value, Footprint,
    other field text and the two base attributes are shared by all
    uses of the same symbol record. KiCad 10.0.0 can apply multiple
    edits to that same record without a shared-field conflict
    diagnostic. Its matched changes are ordered by sheet-path length,
    then sheet UUIDs, then symbol UUID. Later applicable writes can
    overwrite earlier writes. This is not page order.

## Changes after 10.0.0

This comparison uses the `10.0.0` and `10.0.7` release tags and the
development snapshot `855da262dc`. That snapshot identifies its
development line as `10.99.0`. The table names the releases checked
and does not assign a first point release to each change.

### Already present in 10.0.7

| Answers affected | Saved result |
| --- | --- |
| Q6–Q8, Q24, Q30 | Forward transfer of the base Exclude from Position Files flag and of schematic jumper attributes follows **Update footprint fields**. Back annotation with **Attributes** also transfers Exclude from Position Files to the symbol's base flag. Consequently a re-link pass with optional board field updates off does not resync those base footprint fields and attributes. |
| Q11 | With replacement off, an eligible linked footprint with a different library ID can serve as the base footprint. Its old library ID is retained and a duplicate base is not added. A separately requested variant footprint can still be added. In a set of alternatives, footprints inactive in a named variant are DNP in that variant. A populated base therefore needs a DNP override for a variant using another footprint. |
| Q14 | Group transfer preserves nested groups and separates copies from repeated uses of a sheet. The incoming group identity includes its sheet instance. A grouped sheet can bring its descendant components into the corresponding board group. An optional design-block layout transfer can also apply the linked layout for a newly transferred group, affecting placement and board contents. |
| Q22 | When **Other fields** removes several schematic-only fields, all eligible names can be removed in the same update. The 10.0.0 removal policy is unchanged. |
| Q26 | If the local driver search misses a label, such as a label on an unsplit wire, back annotation can use the resolved connection driver. It can rename the existing label where 10.0.0 would add another. A power symbol reached through this fallback can receive the new name in its Value field. A directly found power-pin driver still produces the diagnostic. |

### Additional results in development snapshot `855da262dc`

| Answers affected | Saved result |
| --- | --- |
| Q1, Q19 | The previously listed synchronization switch defaults still apply. The additional design-block layout option starts off and requires group transfer. |
| Q1–Q2, Q11 | A matching `board_only` footprint is excluded from the update candidates and produces a warning. A separate library footprint can be added for the symbol. Library exchange can also adjust the replacement anchor and angle to align corresponding pads when the library's origin or zero orientation changed. |
| Q7, Q24, Q30 | The base Exclude from Simulation flag joins the forward field-controlled transfers and the reverse attribute transfers. On the board it is `exclude_from_sim` in the footprint's `attr` list, and on the schematic it is the placed symbol's base `exclude_from_sim`. The forward update also handles that flag in footprint variants. |
| Q11 | A separate alternative is DNP in the default configuration. In a named variant its DNP reflects whether that variant selects it and whether the schematic makes it DNP. The updater can still synchronize other attribute and field overrides on an inactive alternative. **Update footprint fields** controls variant field updates. An explicit empty variant value can override nonempty base text. The Footprint field selects the alternative and is consumed as an assignment. A legacy unqualified ID can match the item name of a qualified board ID. |
| Q13 and net chains | The native board transfer can also carry schematic net-chain membership, terminal pins, display colours and class assignments. Forward annotation refreshes those assignments from the transfer data, clearing stale assignments. The board saves named chain members and terminal-pad UUIDs in `net_chains`. Chain class mappings are project net settings. Reverse annotation does not recreate schematic chain definitions. |
| Q28–Q29 | Unit-swap detection translates board pad nets through the effective pin-to-pad mapping for the selected schematic variant before comparing the ordered logical pin sequences. Stacked logical pins need a consistent mapped net for this comparison. The stored unit change remains an instance unit selection. Preferred pin swaps still change cached pin geometry. Ordinary net-name fallback and the reciprocal pin-swap lookup still use the incoming numbers directly in this snapshot. |

The file-result differences are independent of whether the transfer is
triggered from the schematic or the board editor. The original 10.0.0
answers remain applicable to the 10.0.0 compatibility target.

## Synchronization follow-up

All 13 answers were checked against KiCad 10.0.7 and the development
checkout `855da262dc` (`10.99.0`). The results below apply to both
unless a version is specified. The comparison covers file results
derived from the source. It does not establish that the two versions
select identical drivers on every ambiguous design.

### Forward annotation

1. **Empty board and new placement.** The empty-board test checks for
   drawings, footprints, tracks and vias, zones, and points. Group
   records alone do not make a board nonempty. Text or a drawing on a
   user layer does. A nonempty board without usable edge bounds gives
   the additions an initial anchor at the origin. That provisional
   anchor is calculated for each addition, with no fixed per-part
   increment. The interactive transfer subsequently packs the new
   footprints by sheet for placement. The file records the final
   coordinates. The development checkout also supports a headless
   transfer. That transfer uses the provisional anchors without the
   interactive packing and placement step. A separate file-only tool
   may choose its own packing policy.
2. **New footprint field angle.** The field begins at zero relative to
   the footprint and takes the footprint's board angle. A placed field
   in 10.0.7 writes that angle in `at` using the board-angle convention.
   The Fab-layer defaults supply size, thickness, italic and keep-upright.
   Back Fab also gets mirrored text. Keep-upright affects the displayed
   angle without replacing the stored angle.
3. **Group UUIDs.** A bare UUID from a legacy transfer record is used
   directly. For a slash-prefixed identity, use UUID version 5 with
   namespace `8b8b58e2-3d21-4a24-9dcf-42e0f14001a2` and the UTF-8 bytes
   of the canonical full path as the name. The path has lowercase
   hyphenated UUIDs, a leading slash and no trailing slash. This
   includes a root group whose incoming name is `/GROUP-UUID`.
   Each reused sheet produces a different group UUID. A board group
   lists a nested board group's UUID in its `members`. That child
   UUID is derived from the child group's own full path for a path
   with at least two UUIDs. Both versions have an exception at the
   root. The group definition `/CHILD-UUID` gets a derived UUID, but
   the nested-member lookup treats its single path element as a bare
   UUID. Consequently a freshly transferred root-level nested group
   can be present as a board group with no link from its parent.
   When a schematic group contains a sheet symbol, the descendant components
   are added to the group that contains the sheet symbol. The group
   still uses its own path for identity. There is no separate board
   group derived from the sheet symbol's UUID.
4. **Netless pads.** They do not vote for a net or create a conflict.
   Pads marked free also do not vote. Conflicting positive pad nets
   prevent the cluster from adopting a pad net. A cluster with no
   controlling pad can still retain or propagate a positive net already
   on an eligible connected item. In 10.0.7 the first positive net
   depends on connectivity traversal. The development checkout takes
   the first positive net in the connectivity item list for such a
   cluster. This is not a sortable key in the board format.
5. **Previous zone connection.** Use direct pad contact with a stored
   fill island on a shared layer. It qualifies when the island contains
   the pad anchor or touches the pad's effective land on that layer.
   The check honours layer removals from machining and explicit
   no-zone-contact overrides on conditionally flashed lands. It asks
   about existing copper contact, not the zone outline, thermal mode,
   or a separate equality test of the old net names. KiCad's choice
   among multiple candidates is not in board-file order. A clean-room
   reader may document its own deterministic tie-break. With no stored
   fill there is no previous pad contact, so only the recorded net
   rename can supply the replacement.
6. **Prefix exception.** Yes for copper zones. An obsolete-looking
   name is accepted when it starts with any incoming net name, without
   requiring an underscore or a numeric suffix. This is checked before
   zone repair. Vias use exact name membership and can use the
   recorded rename when the old name is absent.
7. **Alternatives on repeated sheets.** Yes, for separately annotated
   components. Each effective component has its own sheet-instance
   association and its own set of board footprint alternatives.

### Back annotation

8. **Unit swaps and pin UUIDs.** A unit swap changes the placed and
   instance unit selections. It does not rebuild or reorder the pin
   records. Existing pin-number and UUID associations are retained,
   including the records for other units of that body style. The
   selected unit changes which of those records is active.
9. **Pin swap and the cached definition.** Apply the ordinary schematic
   cache identity rules. When the edited placement is the only user,
   it can retain its cache name. If another placement still needs the
   old definition, retain both copies. Reuse an equivalent existing
   copy where available, or assign the edited copy a free
   `ITEM-NAME_1`, `ITEM-NAME_2`, and so on. The placement selects
   the copy with `lib_name` when needed. A symbol is considered
   shared when its stored instances give more than one distinct sheet
   path or include a nonempty project name other than the current
   project. One foreign project name is sufficient.
10. **Pin-swap eligibility.** With unconstrained swaps enabled, the
    two candidates must belong to the same placed symbol and have
    reciprocal nonempty net changes. They must be connectable and
    neither may be a power pin. The stored instance sharing test in
    Q9 applies. There is no separate rule requiring matching library
    body records or one pad per pin. The pin-swap lookup uses incoming
    pad numbers directly as pin numbers. A pin map or stacked pin
    is not itself a veto, but a mapping that changes those numbers
    can prevent the direct lookup from finding the intended pin.
    The development snapshot's mapping-aware **unit** swap does not
    change this rule for **pin** swaps.
11. **Names supplied through buses.** A bus entry can contribute to
    resolved connectivity, but it does not itself become a scalar
    label to rename. If the pad's requested name differs and the
    connection has a renameable local or resolved driver, the ordinary
    rename applies. If the ordinary driving pin is all that remains,
    add a local label. A bus member name alone supplies neither a
    separate rename target nor a reason to reject the update.
12. **Resolved-driver fallback.** The initial choice uses the
    highest-priority item reachable through the pin's direct
    item-to-item connections for that sheet instance. A power pin
    selected there triggers the diagnostic. If the initial choice is
    an ordinary pin, the fallback consults the resolved connectivity
    driver. The resolved graph can reach farther, for example through
    merging named islands or recognizing a label on an unsplit wire.
    If that driver has at least local-label priority, edit it in its
    own sheet context. For a resolved power-pin driver, set its
    symbol's Value. This distinction depends on the two connection
    lookups, so the mere absence of a shared wire does not establish
    which result is written. In the development checkout the fallback
    can use the newer connectivity engine's driver for the pin UUID
    and its sheet instance. The saved changes are still a driver label
    edit, a power-symbol Value edit, or a new local label when the
    fallback finds no eligible driver.
13. **References with variables.** Yes. When the placed Reference
    field is recognized as containing a text variable, the
    reference-update option skips recording a new instance reference.
    It does not merely protect the placed field's displayed text.

## Synchronization follow-up, round 3

All seven answers below were checked against KiCad 10.0.7 and the
development checkout `855da262dc` (`10.99.0`). They agree on the rules
below. The different traversal for padless clusters remains relevant
to Q2.

### Forward annotation

1. **Free pads and vias.** A pad is free for net propagation only
   when its `pintype` is exactly `free` and its short net name starts
   with `unconnected-(`. The short name is the stored name after the
   last actual slash, if any. A via with `(free yes)` retains its net
   during cluster propagation. The separate obsolete-net repair can
   still rename that via's net.
2. **Runs without a controlling pad.** A positive origin net is
   propagated to every net-changeable item in the cluster, including
   tracks, arcs and non-free vias already on a different positive net.
   Pads and free vias keep their own nets, but their positive nets can
   supply the origin if no controlling pad votes. A cluster with no
   positive net has nothing to propagate. KiCad 10.0.7's first positive
   net comes from connectivity traversal. The development checkout
   chooses the first positive net in its connectivity item list.
   Neither rule establishes a board-file ordering contract.
3. **Zone repair candidates.** Of the pads previously connected
   directly to the stored fill, take the first whose post-update net
   differs from the zone's old net. A pad already on a different net
   can qualify even if the update leaves that pad unchanged. The
   search can stop at a pad that now has no net. In that case it
   falls back to the recorded net rename, without trying later pads.
   Candidate order is not defined by the board file. If the rename
   is also absent, the update reports the unresolved zone.
4. **Fab defaults.** Both versions use 1.0 × 1.0 mm text, a 0.15 mm
   stroke and italic off. With project settings loaded, a missing
   `board.design_settings.defaults.fab_text_upright` defaults to
   true. A detached board's initial design settings have keep-upright
   false, before project settings are loaded. A missing physical
   project file does not by itself identify that detached state.
   The development headless updater also applies the effective
   board defaults to newly synchronized fields.

### Back annotation

5. **Power pins in swaps.** The exclusion covers effective
   `power_in` pins of local or global power symbols and hidden
   `power_in` pins of ordinary symbols. A visible `power_in` pin
   of an ordinary symbol and a `power_out` pin can be eligible.
   `no_connect` as an electrical type does not itself fail the
   connectability test. Every candidate still needs the required
   reciprocal nonempty net changes.
6. **Hidden power-input drivers.** A hidden `power_in` pin of an
   ordinary symbol is a legacy global power driver. When selected
   by the direct search it causes the power-pin diagnostic. When
   selected by the resolved-driver fallback, both versions write
   the proposed name into the owner symbol's Value field, even
   for an ordinary symbol. They do not add a local label in that
   case. The legacy implicit net takes its name from the pin,
   so changing the ordinary symbol's Value need not rename that
   net.
7. **Sharing with an empty current project name.** With no effective
   current project name, any nonempty project name in the stored
   instances counts as foreign. More than one distinct stored
   sheet path also makes the symbol shared. If there is exactly
   one named project in the instances, the update does not infer
   that it is the current one. Use the actual project context when
   available. An absent project file does not imply an empty name
   when the project context still supplies one.

See the [KiCad 10 forward and back annotation manual](https://docs.kicad.org/10.0/en/pcbnew/pcbnew.html#forward-and-back-annotation)
for the editor commands and options.

### KiCad 11 rule-area flags and non-component pads

For a schematic-to-board update, resolve the symbol's rule-area flags and inherited sheet flags before generating the component record. Apply the [schematic rule-area rules](Schematic%20File%20Format.md#effective-rule-area-flags) per sheet instance and active variant. Effective board exclusion omits the symbol from the transfer. Effective DNP and BOM status are attributes of a participating component.

A `non_component` pad in a footprint participating in net update follows normal number matching. A copper pad takes the matching incoming net, or loses its previous net if there is no matching incoming pin. The pad's independent type does not exempt it. A numbered copper pad with no match and no old net can receive the normal missing-pin warning. Net-tie and jumper pad groups use pad numbers with the usual membership checks, without a separate exclusion for this pad type.
