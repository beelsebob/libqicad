# KiCad File-Format Conventions

## Purpose and precedence

This is the shared reference for rules that recur across KiCad file formats.
It does not replace a format's own specification. When this document and a
format document differ, the format document wins: it selects its lexical
profile, coordinate frame, required members, version range, and conversion
rules.

In particular, do not assume that a rule applies merely because two formats
look alike. A board, schematic, symbol library, worksheet, footprint, project
settings document, and database descriptor have deliberately different
histories and compatibility obligations.

## Conformance vocabulary

These terms have the same meaning throughout this documentation:

| Term | Meaning |
| --- | --- |
| Reader | Parses stored data into an in-memory representation. |
| Strict reader | Rejects malformed structure and known members with invalid values required by the selected format profile. It does not reject unknown extension data solely for being unknown. |
| Lenient reader | Retains malformed or unsupported material when possible, reports it, and does not execute or reinterpret it. |
| Lossless editor | Retains unknown material at its original parent and writes it back unless the user explicitly requests a lossy normalization. |
| Canonical writer | Emits the current, documented spelling and ordering conventions for a declared target version. It need not preserve whitespace, comments, or object-member order unless the format says those are semantic. |
| Normalizing writer | Rewrites accepted legacy representations into the target format. It may do so only when the relevant format specifies a conversion. |
| Downgrade | Writing a target version older than the effective version of the parsed document or any of its versioned embedded content. It requires explicit caller authorization. |

“Preserve” means retain the original parsed representation, including its
placement in the containing object or S-expression list. It does not mean
guess a typed interpretation, move the data to a different parent, or rewrite
it under a newer version number.

## Version-control-friendly writing

KiCad-native documents are intended to work well in line-oriented version
control. A writer must therefore make the smallest practical textual change,
not merely produce an equivalent document. This policy applies to ordinary
saves and lossless edits. A requested canonical rewrite, format upgrade,
explicit reformat, or downgrade may necessarily change more.

For an existing document, a version-control-friendly writer should:

- retain its newline convention, indentation style, and final-newline state;
- retain comments, blank lines, and ordinary whitespace near unchanged
  material whenever the format parser retains them;
- retain the original order of JSON object members, S-expression child lists,
  fields, mappings, and all semantic arrays;
- retain the original lexical spelling of an unchanged scalar where possible,
  including quoting, numeric precision, escapes, and a legacy spelling that
  remains valid at the selected target version;
- emit edits at the narrowest enclosing object or list, leaving unrelated
  serialized regions byte-for-byte unchanged where practical;
- leave unknown data in its original position relative to known siblings; and
- insert a new member adjacent to the related existing members using the
  document's local layout. If no local placement exists, use the owning
  format's canonical order.

A writer should never sort a user-maintained list, mapping, or object merely
to obtain deterministic output. Determinism for newly created documents is
still valuable: use the canonical order stated by the owning format, stable
indentation, and a stable line-ending policy.

When a full parse-and-reserialize implementation cannot retain lexical tokens,
it should at least preserve semantic ordering, comments where supported,
unknown-data placement, the existing format version where safe, and the
document's newline convention. It should offer an explicit formatting or
normalization operation rather than silently performing one during an ordinary
save.

### Full-reformat profile

When the user explicitly requests a full reformat, the default output remains
version-control-friendly by being structurally readable. Do not collapse a
whole document, object, list, or collection of independent records into one
long line merely because the syntax permits it.

For JSON, use a stable indentation width and place each object member on its
own line. Put each array element on its own line when it is an object, array,
or independently meaningful record. A short array of scalar values may remain
on one line only when it is plainly one logical value and remains comfortably
readable. Nested objects and arrays are indented one level further. Preserve
the semantic order required by the owning format; formatting must never sort
keys or list entries.

For S-expressions, place each semantically distinct child list on its own
indented line. A simple, compact leaf form may remain on one line, such as a
coordinate pair or a short scalar attribute. Lists that contain several
children, repeated records, geometry points, fields, properties, or embedded
data must use one logical child or chunk per line. Keep matching parentheses
visually aligned with their containing form. Base64 or other encoded payloads
may be wrapped into stable-size chunks, but writers must not concatenate them
into an unreadable single-line blob.

This profile is a presentation convention. Individual format documents may
specify a stricter canonical layout for a particular record or payload.

## Text encoding and line endings

All current KiCad-native documents use UTF-8. Writers emit UTF-8 without a
byte-order mark unless a format expressly says otherwise. A reader should
report malformed UTF-8 in a text position rather than silently replacing bytes
with a different Unicode character.

Line endings and indentation are normally presentation only. Writers may use
LF or the host platform's normal line ending unless a format specifies a
version-gated line-ending policy. Paths, strings, embedded base64 chunks, and
opaque extension data must not be normalized merely because a host platform
uses different line endings.

## Coordinates and ordinary rotation

The S-expression drawing formats use one of two coordinate frames.  Board,
footprint, schematic-sheet, and worksheet coordinates have X rightward and Y
downward.  An ordinary positive rotation in that frame is counter-clockwise as
seen on screen.  For a point relative to its rotation centre, it is:

`x' = x cos(a) + y sin(a)`

`y' = -x sin(a) + y cos(a)`

Thus a positive 90° turn maps `(x, y)` to `(y, -x)`: screen-right becomes
screen-up.  This is the convention for ordinary placement and text angles,
including `at` and `rotate` fields, unless the owning format explicitly
identifies a field as an exception.

Symbol-library source coordinates instead have Y upward.  Their ordinary
positive rotations use the usual mathematical formula and are likewise
counter-clockwise in that Y-up plane.  When a library symbol is rendered in a
schematic, this still produces the corresponding counter-clockwise visual
turn.

An angle that parameterizes a particular shape is not automatically an
ordinary rotation.  In particular, PCB/footprint ellipse
`rotation_angle`, `start_angle`, and `end_angle` have the separately documented
clockwise parametric convention.  Shape traversal rules, such as an explicit
rounded-rectangle outline order or dash starting point, are also independent
of the ordinary-rotation rule.

## JSON profile

Several settings and descriptor formats are JSON documents. Their common rules
are:

- A document is UTF-8 JSON, with objects, arrays, strings, numbers, Boolean
  values, and null having their standard JSON meanings.
- Object-member order is non-semantic unless the individual format explicitly
  declares it meaningful. Array order is semantic whenever it represents
  ordered jobs, fields, mappings, or user-visible lists.
- Unknown object members are extension data. A lossless editor preserves them
  at their original object nesting.
- Canonical writers emit strict JSON and ordinary JSON escapes. JSON comments,
  even where a KiCad reader accepts them, are non-semantic and need not be
  emitted or preserved.
- `null` is not interchangeable with an absent member. A format must state any
  exception explicitly.

Schema versions in JSON live in `meta.version` when the relevant format says
so. The integer is a schema selector, not a KiCad release number. Missing,
old, and future versions follow the individual format's rules; there is no
global implicit version.

The JSON profile applies to `.kicad_pro`, `.kicad_prl`, `.kicad_jobset`,
`.kicad_dbl`, and design-block metadata only to the degree stated by their
respective documents.

## S-expression profile

Boards, schematics, symbol libraries, footprint files, worksheets, and custom
design rules use parenthesized S-expressions. The shared structural model is a
tree of lists, atoms, and quoted strings:

- Parentheses delimit lists.
- Whitespace separates tokens.
- The first atom in a typed list is its keyword; its following atoms and child
  lists are its positional and named content.
- Keywords and enumeration atoms are case-sensitive.
- A quoted string uses double quotes. It cannot contain a raw physical line
  break. Writers quote user-controlled strings unless a format requires an
  atom.
- Common string escapes are escaped quote, escaped backslash, the conventional
  single-character control escapes, one to three octal digits, and one or two
  hexadecimal digits after `x`. There are no Unicode escapes; non-ASCII text
  is UTF-8.
- Comments, vertical-bar tokenization, permissible bare-atom characters,
  numeric notation, and the treatment of unknown escape sequences differ by
  format and sometimes by version. Consult the selected format's lexical
  section rather than importing a rule from another S-expression format.

Writers use enough decimal precision to recover the stored finite numeric
value. No shared fixed decimal-place count exists. An integer spelling is
normally acceptable where a decimal quantity is expected, but a format may
restrict a positional value to an integer.

## Versioned formats and conversion

Date-like S-expression version numbers are format dates, not application
release numbers. A `generator` or `generator_version` record identifies a
producer only; it does not select parsing semantics.

A reader selects syntax and interpretation from the document's declared
format version, including the effective version rules for embedded footprints.
It must not select a legacy interpretation merely because a legacy-looking
form appears in a newer document.

An ordinary save targets the document's supported current format unless the
format says it retains historical versions. A target version must be able to
represent every typed object and every known property being written. If a
conversion is not explicitly specified, preserve the original form or refuse
the conversion; do not invent geometry, identifiers, units, or semantics.

A lossless downgrade is semantic, not byte-for-byte: insignificant whitespace,
comments, and conventional ordering may change. It is permitted only when all
target-relevant data can be expressed with the same meaning. Any unsupported
known feature or unknown extension that cannot be represented prevents a
normalizing downgrade. The caller must opt in to the downgrade.

## Unknown data and extension safety

Unknown list forms and unknown child lists of recognized S-expression forms
must be stored with their original parent. Unknown JSON members must be stored
with their original object. Their relative ordering should be preserved where
the host representation can do so.

Do not apply apparently harmless global rewrites to opaque material. Examples
include changing a UUID spelling, splitting a token, expanding a text variable,
renaming a field, changing coordinate frames, or decoding/re-encoding embedded
binary data. Such a rewrite can change the meaning of a future-format form.

## Identity and references

Many KiCad formats use UUID text in the canonical `8-4-4-4-12` hexadecimal
shape. UUID scope, requiredness, and the legacy `tstamp` spelling are
format- and object-specific. A reader therefore preserves an otherwise usable
non-canonical UUID string unless the selected format requires strong UUID
validation. A canonical writer validates references before changing an ID and
never silently allocates a replacement for an existing referenced identity.

IDs that are used as references must be unique in their documented namespace.
Reference strings are compared exactly unless the format expressly specifies
case folding or normalization.

## Coordinates, units, and angles

Millimetres and decimal degrees are common but not universal. The PCB,
schematic, worksheet, footprint, and symbol formats define their own coordinate
frames; in particular, board and schematic sheet Y coordinates increase
downward, whereas symbol-library Y coordinates increase upward. A positive
angle must always be interpreted in the frame specified by the containing
format.

Never transfer geometry between formats by copying coordinate tuples without
the required frame conversion. Unit conversion, rounding, image scaling,
legacy arc construction, and footprint placement conversion remain
format-specific rules.

## Text and environment-variable substitution

### Stored text versus resolved text

A string that permits text substitution stores the source spelling, not its
displayed result.  Thus `"Batch ${REV}"` remains that exact logical string in
the file; a renderer, exporter, path resolver, or API expansion operation may
produce `"Batch A3"` later.  A reader and ordinary lossless writer must not
expand a stored string merely because it recognizes the notation.  The
containing format decides which strings are substitution-aware and when they
are resolved.

There are two deliberately separate substitution systems:

| System | Principal spelling | Normal use |
| --- | --- | --- |
| Text variables | `${TOKEN}` | Rendered text, title-block text, fields, and other format-defined text. |
| Environment variables | `${NAME}`, `$(NAME)`, or `$NAME`; `%NAME%` is also accepted on Windows | Paths, URIs, library-table locations, and an explicitly requested API expansion. |

The common braced spelling is ambiguous by design.  The operation performing
the expansion selects the system; it does not infer the source from the
spelling.  A text-only expansion tries only its text resolver.  An
environment-enabled expansion first performs text resolution, then performs
environment resolution on the resulting string.  Therefore a project text
variable of a given name takes precedence over a process environment variable
when both passes are enabled.

Text-variable names are case-sensitive.  In `${TOKEN}`, the token is the text
inside the matching braces; nested braces are recognized, so a contextual
form can contain another substitution, for example
`${J601:UNIT(${ROW})}`.  An unresolved text token is left visibly as
`${TOKEN}`.  This is not an empty-string substitution and it must not be
silently deleted by a writer.

Use `\${TOKEN}` to request the literal displayed text `${TOKEN}` rather than
substitution.  Similarly, `\@{...}` is literal arithmetic markup.  In a
normal text-display context the protecting backslash is not displayed.  In an
internal/raw-preserving context it remains present.  URI resolution is a
special case: a backslash is a path separator there, so it does not introduce
this escape.  A path resolver must account for this distinction before
interpreting Windows-style paths.

Some text contexts also recognise `@{EXPRESSION}`.  Its body is an arithmetic
expression after any nested `${...}` references have been resolved; it is not
an environment-variable form.  Arithmetic evaluation and the accepted
expression language are features of the consuming text context, not a general
file-parser transformation.  Do not evaluate it in strings that a format has
not declared as text-bearing.

In rendered board text, `@{...}` **is** evaluated. Its expression grammar is
parentheses; unary `+` and `-`; binary `+`, `-`, `*`, `/`, `%`, and `^`; and
the comparisons `<`, `>`, `<=`, `>=`, `==`, and `!=`. It has no `!`, `&&`, or
`||` operators. `+` concatenates when either operand is text; other arithmetic
coerces text to a number and fails if that is impossible. Comparisons yield
`1` or `0`. String literals may use either quotation mark and support the
calculator's backslash escapes. The text context supplies no arithmetic
variables beyond values introduced by nested text-variable substitution.
From lowest to highest precedence, comparisons bind first, then `+`/`-`, then
`*`/`/`/`%`, unary sign, and finally right-associative `^`; operators at each
other level are left-associative.

Numeric unit suffixes are `mm`, `cm`, `um`, `in`, `"`, `mil`, `mils`, `thou`,
`deg`, `°`, `ps`, `fs`, `ps/mm`, `ps/cm`, and `ps/in`. Board text uses a
millimetre-default evaluator. Length units convert to millimetres (`1in` is
`25.4`, for example). The evaluator does not retain a physical dimension. In
that millimetre-default context, `ps`, `fs`, `ps/mm`, `ps/cm`, and `ps/in` all
leave the written numeric value unchanged: `1ps`, `1fs`, `1ps/mm`, `1ps/cm`,
and `1ps/in` each evaluate to numeric `1`. The same is true of `deg` and `°`.
These suffixes are accepted syntax, not a time/angle/delay unit system for
rendered text. A writer must not rely on cross-dimension arithmetic to convey
a physical-unit meaning.

The complete function vocabulary is below. Argument counts shown as `…` accept
one or more arguments. Names are lower-case.

| Function | Result |
| --- | --- |
| `abs(x)`, `sqrt(x)`, `pow(x,y)`, `floor(x)`, `ceil(x)` | Ordinary numeric absolute value, non-negative square root, power, floor, and ceiling. |
| `round(x[,p])` | Round to `p` decimal places, default zero. |
| `min(x,…)`, `max(x,…)`, `sum(x,…)`, `avg(x,…)` | Numeric aggregate. |
| `shunt(a,b)` | Parallel value `a*b/(a+b)`; returns zero when `a+b` is not positive. |
| `db(x)`, `dbv(x)`, `fromdb(x)`, `fromdbv(x)` | Respectively `10 log10(x)`, `20 log10(x)`, `10^(x/10)`, and `10^(x/20)`; the first two require a positive argument. |
| `enearest(x[,series])`, `eup(x[,series])`, `edown(x[,series])` | Nearest, next-higher, and next-lower E-series value; default `E24`, with `E3`, `E6`, `E12`, `E24`, `E48`, `E96`, and `E192` accepted. |
| `upper(s)`, `lower(s)` | Unicode upper/lower case conversion. |
| `concat(a,b,…)` | Concatenate values after display conversion. |
| `beforefirst(s,c)`, `beforelast(s,c)`, `afterfirst(s,c)`, `afterlast(s,c)` | Portion of `s` before/after first/last occurrence of the first character of `c`. |
| `replace(s,old,new)` | Replace every non-empty `old` substring in `s` with `new`. |
| `format(x[,p])`, `fixed(x[,p])` | Fixed-point numeric text with `p` fractional digits, default two. |
| `currency(x[,symbol])` | Fixed two-decimal text prefixed by `symbol`, default `$`. |
| `if(condition,yes,no)` | `yes` when numeric `condition` is nonzero; otherwise `no`. |
| `today()`, `now()` | Current local date as days since 1970-01-01, and current Unix timestamp seconds. |
| `dateformat(days[,style])`, `timeformat(seconds[,style])` | Date/time text; default `ISO`. Date styles are `ISO`, `US`, `EU`/`european`, `long`, `short`, `Chinese`/`CN`, `Japanese`/`JP`, and `Korean`/`KR`, case-insensitively. |
| `datestring(text)`, `weekdayname(days)` | Parse a supported date string to epoch days, and English weekday name. |
| `random()` | A new pseudo-random real in `[0,1]`. |
| `vcsidentifier([n])`, `vcsbranch()`, `vcsauthor()`, `vcsauthoremail()`, `vcscommitter()`, `vcscommitteremail()`, `vcscommitdate([style])` | Current repository HEAD information; default identifier length is 40. |
| `vcsnearestlabel([pattern[,any_tags]])`, `vcslabeldistance([pattern[,any_tags]])`, `vcsdirty([include_untracked])`, `vcsdirtysuffix([suffix[,include_untracked]])` | Nearest tag/distance and working-tree status. `any_tags` and `include_untracked` are nonzero/zero flags. |
| `vcsfileidentifier(file[,n])`, `vcsfileauthor(file)`, `vcsfileauthoremail(file)`, `vcsfilecommitter(file)`, `vcsfilecommitteremail(file)`, `vcsfilecommitdate(file[,style])` | Corresponding information for the last commit affecting `file`. |

#### VCS evaluation context

VCS evaluation is relative to the **context path** supplied by the embedding
application.  It is not intrinsically tied to a project directory.  Board and
project renderers should normally supply their board or project context; absent
an explicit context, KiCad uses the process working directory.  A repository
is discovered from that context.

For every `vcsfile...` function, an absolute `file` argument identifies that
path directly.  A relative argument is resolved relative to the context
directory (or, when the context is itself a file, its parent directory).  The
resolved path must lie inside the discovered working tree.  Thus saying that a
file is “relative to the project folder” is correct only when the host chose
the project folder as its evaluation context.

The optional length of `vcsidentifier` and `vcsfileidentifier` is converted to
an integer by truncation toward zero, then clamped to **4 through 40**
characters.  Omission requests 40 characters.  Thus zero, a negative value,
and a value between zero and four all request four characters; a value above
40 requests 40.  Current KiCad's VCS evaluator has a fixed 40-hex-character
object-ID interface; it does not dynamically widen this result for a
SHA-256-format repository.

`vcscommitdate` and `vcsfilecommitdate` first reduce the selected commit
timestamp to whole epoch days, then apply the same date-style vocabulary as
`dateformat`.  They do **not** apply the timezone stored in the commit and are
not a commit-local-calendar-date operation.  A writer or clean-room renderer
that needs stable matching should use the timestamp divided by 86,400 seconds
(toward zero) before formatting that day.

`vcsnearestlabel` and `vcslabeldistance` search tags reachable from `HEAD`.
Their optional pattern uses Git's tag-name glob matching.  By default only
annotated tags participate; a nonzero `any_tags` also permits lightweight tags.
The matcher is the Git library's case-sensitive `fnmatch` matcher: `*` can
match a slash in a tag name, `?` matches one character, and bracket ranges
(including POSIX character classes such as `[[:digit:]]`) are accepted.

When several eligible tags name the same selected commit, KiCad does not apply
a semantic preference such as “first name” or “shortest name”.  It builds a
commit-to-tag map while iterating the matching tag-name array, so the **last**
name returned by the Git library for that commit replaces earlier names.  A
clean-room implementation that needs KiCad compatibility must reproduce that
library-result order; a canonical implementation should avoid relying on this
ambiguous case.

The search walks reachable commits in topological/time order and the reported
distance is the number of commits visited before the selected tag.  This is
similar to, but is not specified as, an exact reproduction of every
`git describe` option or first-parent mode.

`vcsdirty` returns decimal `1` when repository status has an index or working
tree entry and `0` otherwise.  Ignored paths do not count.  A nonzero
`include_untracked` makes untracked paths count; with its default zero they do
not.  `vcsdirtysuffix` returns its first argument when dirty and the empty
string when clean; its default suffix is `-dirty`.

The “last commit affecting file” used by the `vcsfile...` functions is not
defined by comparing each commit with its first parent.  KiCad walks history
from `HEAD` in time order and compares the file's blob identity with the
preceding encountered revision.  It retains the oldest consecutive revision
that has the current blob, stopping when an older encountered revision differs
or lacks the file.  On a simple linear history this normally identifies the
commit that introduced the current contents.  Merge and timestamp ordering can
make it differ from a first-parent or a command-line Git history query.

The lookup is against committed tree entries, not the working-tree object.  A
path absent from `HEAD` can therefore still return an older historical result
if it occurs in reachable history; an untracked-only path produces
`<unknown>`.  The evaluator does not require the path to name a regular file:
a directory can be treated as its tree entry and return history for changes to
that entry.  If the history walk encounters an unavailable object, including
at a shallow-history boundary, it retains the most recent result already found
rather than discarding it.  `vcsbranch()` has no detached-HEAD spelling:
detached, unborn, missing, or unresolvable branch state yields `<unknown>` in
rendered text.

Bare numeric output is decimal text: a value within `1e-10` of an integer is
shown without a decimal point; otherwise it uses the evaluator's shortest
general decimal formatting. Thus Boolean comparison output is `1` or `0`, not
`true` or `false`. Formatting functions are the portable way to request a
fixed number of decimal places. VCS functions without data yield `<unknown>`.
An invalid expression, unknown calculator variable/function, or calculation
error leaves the containing displayed text unchanged rather than substituting a
guessed number. This applies only to `@{...}`: a bare `{...}` has no special
meaning.

Equality and inequality compare two text operands as exact UTF-8 byte strings;
they do not case-fold or apply locale collation. When either comparison operand
is numeric, including a quoted string which parses as a number, both operands
are converted to numbers. Ordering comparisons always attempt numeric
conversion, so ordering arbitrary text is an evaluation error rather than a
lexical comparison.

Text-to-number conversion accepts only a complete decimal floating literal in
the calculator parser's numeric grammar: no surrounding whitespace, no unit
suffix, and no hexadecimal notation. Decimal exponent notation is accepted.
Do not rely on a leading `+` in converted text; portable input uses an optional
leading `-` only. Thus `"1e3"` is numeric, while `" 1"`, `"1mm"`, and
`"0x10"` are not. Non-numeric text used as an `if` condition is an evaluation
error, not false.

Inside calculator string literals, the recognised escapes are `\\`, `\"`,
`\'`, `\n`, `\t`, `\r`, `\0`, and `\xH` or `\xHH` for one or two hexadecimal
digits. `\x` with no hexadecimal digit remains literal `\x`. Any other
backslash sequence remains the two literal characters; there are no octal,
`\uXXXX`, or `\UXXXXXXXX` escapes. A raw newline terminates the string as an
error.

`round(x,p)` accepts an integral conversion of any numeric `p`, including a
negative value for tens/hundreds rounding; halves follow the host numeric
rounding operation, away from zero. `format` and `fixed` likewise convert
their precision argument to an integer without an application-defined clamp.
A negative or otherwise unsupported dynamic precision is a formatter error,
which leaves the containing rendered text unchanged; writers should use a
non-negative, modest precision. `currency` has fixed two decimal places and
places its symbol before the formatted signed amount, so a default negative
amount is `$-3.50`. Remainder uses floating `fmod` semantics: its sign follows
the dividend.

The E-series functions accept only positive values. They normalize a value
into its base-10 decade `[1,10)`, multiply by 100, and select from that
series' tabulated 100–999 values. `enearest` minimizes the **linear absolute
difference** in that normalized range, not logarithmic error; it does not
consider the adjacent decade's `1000` value. Ties retain the earlier table
entry. `eup` returns the first strictly greater series value and `edown` the
first strictly smaller one: an exact series value is skipped, not returned.
When no such value exists in the normalized decade, the result wraps to the
first entry of the next decade or the last entry of the preceding decade.
Series names are exactly `E3`, `E6`, `E12`, `E24`, `E48`, `E96`, or `E192`,
with only their lower-case `e` equivalents also accepted. The series argument
is converted to text, so numeric `24` becomes `"24"` and is invalid. An
invalid series or a non-positive value is an evaluation error.

`upper` and `lower` delegate Unicode case conversion to KiCad's host string
library. They are Unicode-aware but are not a format-level, locale-independent
case-mapping specification: platform/library versions may differ, including on
expanding mappings such as German sharp S. A clean-room implementation seeking
stable cross-platform output should select and document one Unicode case-mapping
library rather than promise byte-for-byte equivalence for every Unicode string.

`dateformat` produces these exact forms: `ISO` `YYYY-MM-DD`; `US`
`MM/DD/YYYY`; `EU`/`european` `DD/MM/YYYY`; `long` `Month D, YYYY`; `short`
`Mon D, YYYY`; Chinese and Japanese `YYYY年MM月DD日`; Korean
`YYYY년 MM월 DD일`. `timeformat` produces `HH:MM:SS` for `ISO`/`24h` and an
unknown style, `H:MM:SS AM` or `PM` for `12h`, `HHhMMmSSs` for
`HH_MM_SS`/`filename`, and `HH:MM` for `short`. These use local time.
`datestring` accepts a valid CJK `YYYY年MM月DD日` or `YYYY년MM월DD일` form
(Chinese/Korean markers may be mixed), eight digits `YYYYMMDD`, or integers
separated by `-`, `/`, or `.`. One part means year/January/1; two parts mean
year/month/1. With three slash-separated parts, `MM/DD/YYYY` wins when the
first part is at most 12 and the second at most 31; otherwise `DD/MM/YYYY`
wins when the second part is at most 12; all other three-part forms are
`YYYY/MM/DD`. Month/day ranges, including leap years, are validated.

An unknown `dateformat` style also falls back to ISO. The case variants
recognized by `dateformat` are only those named above (for example `ISO`/`iso`,
`US`/`us`, and `Chinese`/`chinese`/`CN`/`cn`); it does not generally
case-fold arbitrary style names. `timeformat` is narrower: only `ISO`/`iso`
have the documented case pair; `24h`, `12h`, `HH_MM_SS`, `filename`, and
`short` are otherwise exact spellings. A fractional `timeformat` timestamp is
converted to the host integral time type by truncation toward zero before its
local-time fields are extracted.

`datestring` uses integer parsing rather than a fixed-width grammar. Leading
and trailing whitespace accepted by integer parsing is accepted, and year,
month, and day parts need not be zero-padded; a CJK year likewise need not
have four digits. The parser first chooses one separator kind (`-` before `/`
before `.`) and parses each resulting part as an integer prefix. Consequently
mixed separators are not a portable input: a form such as `2000-01/01` can be
accepted as a two-part date because the integer parser stops at the unexpected
`/`. Writers must emit the zero-padded, single-separator forms documented
above and must not rely on this permissive behavior.

For `beforefirst`, `beforelast`, `afterfirst`, and `afterlast`, `c` is reduced
to its first display character; an empty `c` is therefore a single space. If
that character does not occur, a `before...` function returns all of `s` and
an `after...` function returns the empty string. Only that one character is a
delimiter; the remainder of `c` is ignored.

KiCad's rendered-text resolver may make several passes so that a resolved
value containing another text reference can itself be resolved.  The maximum
depth is a user-configurable bounded setting (six by default, with a maximum
of ten).  Implementations must bound recursion and leave any remaining source
notation intact rather than loop on self-references.  The IPC
`expand_text_variables` operation is intentionally a one-pass expansion of
each supplied string; it does not promise the rendered-text recursion
behaviour.

### Text-variable lookup order

There is no one global lookup chain because a text item may add a local
resolver.  The following order is the interoperable model; a source earlier
in its applicable chain wins over a later source with the same name.

1. The item's own contextual values: for example, a footprint's fields,
   `REFERENCE`, `VALUE`, layer, pad/net functions, or a placed schematic
   symbol's fields and instance-dependent values.  The complete board-footprint
   vocabulary and its item-specific precedence are specified in the PCB format
   document's **Footprint-context text variables** subsection.
2. The enclosing contextual object: in a schematic, the current sheet's
   fields, title block, page and hierarchy values, then ancestor sheets; in a
   board, the board's document values and title block.  Cross-reference forms
   such as an item reference followed by `:` are resolved at this contextual
   stage.
3. Built-in document/project names.  The universally project-backed names are
   `PROJECTNAME`, `CURRENT_DATE`, `CURRENT_TIME_HH_MM_SS`,
   `CURRENT_TIME_LOCALE`, `VCSHASH`, and `VCSSHORTHASH`; board and schematic
   contexts add their documented filename, variant, sheet, drill, and similar
   names.
4. The `text_variables` map in the active `.kicad_pro` file.
5. On a board only, legacy cached board properties are a final compatibility
   fallback after the live project map.  They do not override a project value.

Title-block names such as `TITLE`, `ISSUE_DATE`, `REVISION`, `COMPANY`,
and `COMMENT1` through `COMMENT9` are contextual names, and consequently win
before project-defined text variables.  Reserved built-in names likewise win
over a same-named entry in `text_variables`.  A clean-room implementation
should expose the resolver context explicitly rather than claiming that a
project map alone reproduces the displayed text of a schematic or board.

When a token resolves to a footprint field, that field first resolves its own
text in the field's normal context (its layer, parent footprint, board, and
project). If it leaves an inner `${...}` unresolved, the outer multi-pass
rendering can subsequently resolve that remaining token in the context of the
item that referenced the field. Thus the field's own values win where defined;
the requesting text's values are a fallback for residual notation. This is a
consequence of bounded repeated expansion, not file-read-time substitution.

### Environment-variable lookup order

Environment expansion is normally used only for paths, URIs, library-table
URIs, and callers that explicitly request it.  It is separate from text
rendering because process state is host-specific and is not portable project
content.

For each environment-style reference, lookup proceeds in this order:

1. The active project's built-in and `text_variables` names.
2. The application's effective process environment.  KiCad's configured
   environment-variable settings are installed into that effective
   environment for the application session, and therefore supersede an
   externally supplied process value of the same name.
3. For a small set of historical KiCad library-path names only, a compatible
   current versioned KiCad path variable, if one is available.  This fallback
   covers the historical 3D-model, symbol-library, footprint-library, and
   third-party path families; it is not a general fuzzy name lookup.

An unresolved environment reference is retained verbatim.  Environment values
may themselves contain variable references; expansion recurses with cycle
detection.  This behaviour is useful for paths but is a reason never to save
the expanded host result back into a portable project file unless the user
explicitly requested that materialization.

The IPC `expand_text_variables` operation follows the same split: with
`expand_env_vars` false it performs text resolution only; with it true it
performs text resolution first and then the environment lookup above.  The
operation returns strings in request order and does not modify the document.

## Text markup and overbars

The modern text-markup forms are `~{TEXT}` (overbar), `^{TEXT}`
(superscript), and `_{TEXT}` (subscript).  They are interpreted after ordinary
text-variable resolution, and only in a member that the containing format
declares to be markup-bearing text.  Do not automatically apply them to net
names, property names, arbitrary property values, paths, identifiers, or
opaque extension data.

Markup groups may nest, including groups of different kinds.  A nested
subscript or superscript remains at the font's one reduced-script size; the
sizes do not compound.  If both script styles are inherited, the subscript
placement takes precedence.  Each nested overbar produces its own bar.  A
literal `^`, `_`, or `~` that is not immediately followed by `{` is ordinary
text.  An incomplete opening sequence is ordinary text as well.  Outside a
completed markup group, braces are ordinary text; inside one, its first `}`
ends that group.  There is no separate backslash escape for a complete markup
opening sequence.

The renderer uses the following metrics, where `H` and `W` are the text
height and width in its local frame and positive Y is down:

| Face | Script glyph scale | Superscript baseline shift | Subscript baseline shift |
| --- | --- | ---: | ---: |
| KiCad stroke font | `0.8` in both axes | `−0.28 H` | `+0.12 H` |
| Outline face | `0.64` in both axes | `−0.4032 H` | `+0.224 H` |

Script runs are shaped at their reduced size, so their horizontal advances
shrink by the same factor.  An outline face's ordinary em is `1.4 H`; its
script shifts above are therefore `−0.288 em` and `+0.16 em`, respectively.

An overbar is one separate stroked glyph, even when the enclosed characters
use an outline face.  In the unrotated local frame its centreline runs from
`0.1 W` after the marked run's start to `0.1 W` before its end, at `1.23 H`
above the baseline.  It has round end caps, so its visible ends extend by half
its stroke width beyond those centreline endpoints.  It uses the text item's
effective stroke width (including an explicit text thickness where present),
rather than a thickness inherent in the outline face.  The bar geometry is
based on the enclosing text size, not on a reduced script run.  A thickness
check that erodes outline glyphs does not test this separate stroke glyph; it
is governed by the ordinary text stroke-width handling instead.

Historical single-tilde overbar notation and its conversion are not global.
They apply only to the format versions and text-bearing members identified in
the Schematic and Symbol Library format documents. A format that accepts a
string containing `~{` but does not opt into this markup stores literal text.

## Names, paths, and security-sensitive data

### Shared brace escapes in names and displayed text

The following case-sensitive brace tokens are decoded by the shared
display-string unescaping operation. They are distinct from the lexical
backslash escapes used to quote a string in a file.

| Token | Decoded character |
| --- | --- |
| `{slash}` | / |
| `{backslash}` | backslash |
| `{dblquote}` | double quote |
| `{quote}` | apostrophe |
| `{lt}` | < |
| `{gt}` | > |
| `{bar}` | vertical bar |
| `{comma}` | comma |
| `{colon}` | colon |
| `{space}` | space |
| `{dollar}` | dollar sign |
| `{tab}` | horizontal tab |
| `{return}` | line feed |
| `{brace}` | opening brace |

Unknown tokens retain their braces and text. Braces immediately introduced
by $, ~, ^ or _ retain their variable/markup role, even if their contents
spell an escape name. Escapes nested inside those braces are decoded.
Decoded characters are not themselves subjected to a second unescape
pass. This decoding operation is broader than any particular domain's
encoding operation. In particular, the net-name encoder replaces
only literal slashes with `{slash}` and removes carriage returns and
line feeds. It does not encode the other characters in the table.
See [Schematic Connectivity](Schematic%20Connectivity.md#names-and-name-scopes)
for the distinction between a stored label, its displayed text and its
resolved connectivity name.

Library item names, library nicknames, filesystem names, URIs, ODBC connection
strings, and project-variable expressions are distinct domains. Quoting a
string in an S-expression does not make it safe as a filename, shell argument,
or URI. Apply the validation and variable-expansion rules stated by the
containing format at the point the value is used.

Credentials, local UI state, and host keychain data are not portable project
content. Preserve an explicitly stored credential only under an explicit
writer policy; never add a credential obtained from the host environment to a
file implicitly.
