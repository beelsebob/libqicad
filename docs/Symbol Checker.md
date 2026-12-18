# Symbol Checker

**Symbol Editor · KiCad 10.0.9 and KiCad 11 development build bed28eb8d8**

The Symbol Checker examines the current library symbol, including hidden pins and units and body styles outside the current view. It reports suspect reference prefixes, duplicate numbers, power-symbol problems, hidden power inputs, off-grid connections and certain degenerate shapes. It makes no edits. A clean result gives no assurance about schematic connectivity, footprint pad correspondence or library conventions.

These rules come from source review. The 10.0.0 baseline shares the 10.0.9 checks. Differences in the 11 build are marked below. The examples are original expected results, without GUI verification.

## Running and reading a check

Choose **Inspect → Symbol Checker** in the Symbol Editor. No selection is required. With no current symbol there is no report. A clean check gives an informational confirmation. Otherwise one modal report contains all findings, including informational entries. There are no persistent violation markers, exclusions or automatic fixes.

Report order is reference, duplicate pairs, power-symbol checks, individual pins, then graphics. A pin’s hidden-input information precedes its grid warning. A single pin may contribute to several entries.

A **graphical pin** is one drawn pin, counted once even if shared by all units or body styles. A **logical number** is one number represented by that pin. Only the duplicate check uses expanded logical numbers. Derived symbols use inherited pins. The graphics checks cover shapes in the current symbol’s own drawing list.

## Reference prefix

An empty reference field gives one warning. Otherwise a final ASCII digit or `?` gives one warning. The rest of the text is unrestricted by this check. Whitespace is significant. For example, `R2` fails, while `R2A` and `R2` followed by a space pass.

**Derived symbols (question 10).** Both versions check the current library symbol’s own reference. An omitted reference property leaves its mandatory local field empty. A missing or explicitly empty local reference gives one warning even when the parent has a valid prefix. A valid local prefix passes even if the parent’s prefix would fail. Inherited pins are still checked.

## Duplicate pin numbers

Two different graphical pins can conflict anywhere in the symbol, even in different units or at different positions. Pin names, visibility and electrical types do not affect matching. Number comparison is exact and case-sensitive. `01` differs from `1`, `a1` differs from `A1` and two empty numbers can match.

### Numbers represented by one pin

| Number as stored | Logical numbers used for comparison |
|---|---|
| `3,4` | One literal number containing a comma |
| `[3,4,,]` | `3` and `4` |
| `[04,7-9]` | `04`, `7`, `8` and `9` |
| `[A03-A05]` | `A3`, `A4` and `A5` |
| `[1,5-3]` or `[A1-B2]` | The whole original string as one number |
| `[A\,B,7]` | In 10, `A\`, `B` and `7`. In 11, `A,B` and `7`. |

**Older files (question 11).** The format date `20250901` marks the introduction of stacked notation. It does not disable expansion when either target version checks an older library. A pin loaded from a `20250801` library with number `[1,2]` participates as both `1` and `2`. A second pin numbered `2` in the same body style therefore gives one duplicate. A checker that preserves the old literal for file round trips still needs this comparison behaviour.

Pin numbers in the table are the values after loading. Both versions convert ordinary spaces in a pin number to underscores on input. For example, file text `[1, 2]` becomes `[1,_2]`, so the second member is `_2`. The trimming rule below applies to whitespace that survives loading.

A stack requires enclosing square brackets around the entire number. Commas separate members. Leading and trailing whitespace around members and range endpoints is ignored, as are empty members. The first unescaped hyphen in a member denotes an inclusive range. Both endpoints need trailing decimal digits, identical prefixes and a nondecreasing numeric value. Range members lose leading zeroes in the numeric suffix. Individual literals retain them.

In 10 a backslash has no quoting effect. In 11 it quotes a following square bracket, comma, hyphen or backslash inside the list. Other backslashes remain literal. The 11 build also rejects expansion beyond 2,147,483,647 members. Invalid notation or an empty expansion falls back to the entire original number. No separate syntax warning is issued.

### Escapes in older libraries

**KiCad 11 interprets the escaped comma even in a library dated 20250901–20260621.** The checker uses the loaded pin number. It does not first convert old backslashes to preserve KiCad 10’s interpretation. The date `20260622` identifies the notation change for writers. A conversion intended to preserve the older logical members is a separate operation.

All examples below refer to pin text **after** quoted-string decoding. A single backslash in the decoded number is normally written as two backslashes in the quoted file string.

| Decoded number | KiCad 10.0.9 members | KiCad 11 members |
|---|---|---|
| `[A\,B,7]` | `A\`, `B`, `7` | `A,B`, `7` |
| `[A\\,B,7]` | `A\\`, `B`, `7` | `A\`, `B`, `7` |

For a library dated `20260101`, check the first row against a separate same-style pin numbered `A,B`. Expect one duplicate in 11 and none in 10. Replace that second number with `B` and the results reverse. Rewriting the first row as the second before checking would change the answer in 11.

### Which pairs appear

For each logical number, the report considers adjacent occurrences in ascending body-style order and then ascending unit order. Shared style and shared unit have index zero and precede specific entries within their respective groups. Ties between different pins with the same style and unit have no portable order.

- Occurrences from the same graphical pin never conflict with each other.
- Different specific body styles are exempt. A shared style can conflict with a specific style.
- Different units confer no exemption. Each remaining adjacent pair gives one entry.

Three separate pins with the same number and style give two entries. With one shared-style pin and one pin in each of styles 1 and 2, only the shared pin and style 1 conflict. Styles 1 and 2 are exempt, and the shared pin and style 2 are nonadjacent. Two pins with overlapping stacks may yield entries for several different numbers.

## Power symbols and hidden pins

For both local and global power symbols, a unit count other than one and a graphical pin count other than one are independent findings. A stack counts as one pin. Alternate body styles have no separate prohibition, although additional drawn pins can break the count rule.

When pins exist, only the first graphical pin receives the power-symbol electrical and visibility checks, even after a count warning. The order is by literal number as text, then body style, then unit. Thus `10` precedes `2`. A type other than power input or power output gives one warning. A hidden power input gives an advisory that it can be visible.

In 11, a pinless power symbol produces a count finding and checking continues. In 10 the count is recognised but completion of the check is undefined for this input. A clean result cannot be inferred.

Separately, every hidden power input on a symbol other than a global power symbol produces information about the pin name’s effect on connected nets. This includes pins after the first.

| Symbol with one hidden power input | Visibility advisory | Net-name information |
|---|---|---|
| Ordinary | No | Yes |
| Local power | Yes | Yes |
| Global power | Yes | No |

A hidden power output produces neither message. Grid checks still apply.

## Connection grid

The pitch for **both axes** is the larger of 25 mil and the editor’s horizontal grid spacing rounded to the nearest schematic internal unit. One unit is 0.0001 mm, so 25 mil equals 0.635 mm or 6,350 units. A different vertical spacing has no effect.

The pin’s electrical connection point must lie on an exact multiple of the pitch in both coordinates relative to (0, 0). Negative multiples pass. There is no tolerance. One or both coordinates off grid give one finding per graphical pin. The pin’s length and opposite endpoint are irrelevant.

## Graphics

| Shape | Finding |
|---|---|
| Rectangle | Start and end points coincide. A single zero dimension alone passes. |
| Circle | Effective radius is nonpositive. Ordinary circles have an effective minimum radius of one internal unit, so coincident defining points alone do not reliably give a warning. |
| Ellipse or elliptical arc, 11 only | Either radius is nonpositive. Both radii failing together give one entry. |
| Elliptical arc, 11 only | Equal stored start and end angles give an additional entry. The test does not reduce the angles modulo one turn. |

Other shapes, including circular arcs, polygons and Bézier curves, have no corresponding checks here. Text is outside these tests.

## Report details

Pin findings identify the pin number and position. Duplicate entries identify both pins and can show the original stack beside the conflicting logical number. Empty names are omitted. Hidden-input and grid entries also omit the placeholder `~`. Positions use the editor’s display units and library coordinates with positive Y upwards. If starting with Y-down schematic coordinates, reverse Y once.

For multi-unit symbols the individual pin entries use A for unit 1, B for unit 2 and so on. Shared unit zero can appear as `@`. Specific body styles are identified on multi-style symbols. Duplicate messages use unit display names when both units are specific. In a multi-style symbol the later pin’s specific style determines whether style detail appears, but the description is taken from the earlier pin.

## Independent conformance cases

Begin with an ordinary single-unit symbol, reference `U`, a 50 mil grid, distinct visible passive pins on grid and valid graphics. Apply each row independently. Coordinates are in mils. Compare findings by subject and count, independently of localisation.

| Case | Change | Expected result |
|---|---|---|
| 1 | Clear the reference, then try `U?` and `U3A` in separate runs | One warning, one warning, then none |
| 2 | Give pins in units A and B number `8` in the same style | One duplicate |
| 3 | Give two pins number `8` in different specific styles | No duplicate |
| 4 | Put `[1,2,3]` and `[2,3,4]` on separate pins in one style | Two duplicates, for 2 and 3 |
| 5 | Use only one pin numbered `[7,7]` | No duplicate |
| 6 | Put two differently numbered pins at (0, 0) | No location conflict |
| 7 | Place one pin at (25, −25), then change the grid to 10 mil | One grid warning, then none |
| 8 | Set horizontal pitch to 40 and vertical pitch to 50. Place one pin at (40, 50) | One grid warning for Y |
| 9 | Make a local power symbol with one hidden power input `[1,2]` at (10, 10) | Three entries comprising visibility, net-name information and grid. Pin count passes. |
| 10 | Make a global power symbol with visible passive pin `10` and visible power output `2` | Pin-count and electrical-type warnings. Exchanging their numbers leaves only the count warning. |
| 11 | Add one rectangle with coincident corners and another with only zero width | One rectangle warning |
| 12 | In 11, add an elliptical arc with one zero radius and equal stored angles | Two graphics findings |
| 13 | Compare `[A\,B,7]` with a second pin numbered `A,B` | No duplicate in 10. One in 11. |
| 14 | Derive from a parent with reference U and omit the local reference property | One empty-reference warning. Setting a local reference of R clears it. |
| 15 | Load a pre-20250901 library with pins `[1,2]`, `1` and `2` in the same unit and style | Two duplicate entries in both versions |
| 16 | In the previous case change the file text to `[1, 2]` with one ordinary space | Only the duplicate for 1 remains |
