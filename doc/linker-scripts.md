# Linker scripts

Pass a script to [`ld`](invoke.md#linking) with `-T FILE`.
Use the [image language](#image-scripts) for named images, custom
[formats](#format-definitions), [containers](#containers-and-record-outputs)
and [separate links](#link-scopes). See [GNU linker scripts](#gnu-linker-scripts)
for the GNU ld subset, [Layout](#layout) for section placement and
[Segments](#segments) for program headers.

## Image scripts

`ld` preprocesses each script separately, including scripts named by
`link`. Each sees command-line macros, and none inherits macros from a
parent. The built-in preprocessor handles `#include`, `#define` and `#if`.
A quoted include searches the including file's directory before the
`-I` directories in command-line order. Diagnostics retain the source
positions of includes and expansions.

Identifiers and macros can contain `$`. Only `ld` predefines
`$::source::layout` to 1. In a header shared with `cc` or `cpp`, wrap
source-only declarations in `#ifndef $::source::layout`.

After preprocessing, any `image`, `fold`, `format`, `output`, `symbols`, `sections`,
`exports`, `fixups`, `relocations` or `link` declaration selects the image language.
The Windows default uses it too. All other scripts, including the ELF
defaults, use the [GNU language](#gnu-linker-scripts).

Use `INCLUDE FILE` for generated section orders and `#include` for macro
expansion. `INCLUDE` reads commands in their enclosing context at top
level, inside an image or inside a section. A section fragment inherits
image group and section attributes. Quote paths with spaces. Search
order is working directory, library path (`-L`), then including directory.
Fragments can nest 16 levels.

```text
#include "memmap.h"
#define BODY text { *(.text*) }; data { *(.data*) *(.rodata*) };

image app (.v = APP_START, .p = 0) {
    global app_start = .v;
    [[align(16), keep]] text { *(.text.boot) *(.text*) };
    .v = align(.v, 16);
    rodata { *(.rodata*) };
    data { *(.data*) };
    [[noload]] bss { *(.bss*) *(COMMON) };
    global app_end = .v;
    assert(app_end <= APP_LIMIT, "app too large");
}
image overlay1 (.p = 0, .v = OVERLAY_SLOT) { BODY }
image overlay2 (.v = OVERLAY_SLOT) { BODY }
```

`image NAME (.v = EXPRESSION, .p = EXPRESSION) { ... }` starts an image.
The designators may appear in either order; `.v` is required and `.p`
defaults to `.v`. `.v` is the run (virtual) address and `.p` the load
(physical) address. Images may overlap. Statements are evaluated eagerly in
script order. Use preprocessing to define macros and `-e` to select the
layout's entry point.

Inside an image, `NAME { DESCRIPTIONS };` places an output section named
`IMAGE.NAME` at the counters and advances both by its size. `[[noload]]`
creates a NOBITS section and advances `.v` only. `[[align(N)]]` aligns both
counters first and raises the section alignment to N bytes; N must be a
nonzero power of two. `[[keep]]` keeps the section's inputs with
`--gc-sections`. `[[readonly]]` clears the output section's writable flag
even when an input is writable. Attributes may be combined in one
`[[...]]` list or written in successive lists.

Use `[[end_at(TOP)]]` to place a section below an exclusive run-address
limit. With `align(A)`, its start is `(TOP - body_size) & ~(A - 1)`;
A defaults to one. For example, `[[noload, end_at(limit), align(16)]]`
places the body within fifteen bytes of the limit. The load counter follows
the usual alignment and load rules. Both attributes read the incoming
counters. The linker measures the actual body at run address zero, then
at each calculated start until the start repeats on consecutive trials.
Each trial sees the same earlier script values. Only the settled placement
defines symbols, emits data, or checks assertions. A section that cannot fit
or whose start does not settle within 64 trials is an error.

A section body may also contain assignments, assertions, and data
statements, in order with the input descriptions. `.` is the current run
address inside the section, also available as `.v`. Its starting run
address is available as `IMAGE.SECTION.v` throughout the body. For example,
`. = . + 16;` adds sixteen bytes of zero-filled padding. The counter can
only move forward. `.p` tracks the corresponding load address, or stays
fixed in a `[[noload]]` section. Use `u8(EXPR);`, `u16(EXPR);`,
`u32(EXPR);`, and `u64(EXPR);` to write the low 8, 16, 32, or 64 bits of
an expression in the target byte order. Data statements require a loadable
section. Data reserves its width where written. Its value uses the counters
and values already assigned at that point, and can also take addresses
and sizes defined later in the layout.

Each description is GNU's `FILE(SECTION ...)`, with `*`, `?`, and `[...]`
wildcards, `EXCLUDE_FILE` and the GNU sorting wrappers. Prefix a
description with `INPUT_SECTION_FLAGS (SHF_ALLOC & !SHF_STRINGS)` to
require allocated sections and exclude string sections. Flag masks use
the same syntax as in GNU scripts. Use `KEEP(DESCRIPTION)` to keep an
individual description's inputs. An optional `GROUP:` prefix selects a
compilation group. `*:` selects every group available in the link. Inside
a `link` scope a bare description selects that scope's inputs across all
their compilation groups, including in `size(...)`. A layout shared by
several scopes can use the same image name in each. Older scoped layouts
that relied on an image name to narrow a bare selection must write the
intended group prefix explicitly. Outside a scope the bare description
selects the group named like its image, or the default group if no such
group exists. Inputs without
a group belong to the default group. An object's non-allocated, excluded
`.cross.groups` table gives the groups of its sections and takes precedence
over a `NAME=FILE` input prefix. For unlisted assembler-generated
`.eh_frame` and MIPS `.pdr` records, the initial-PC relocation identifies
the function's group. When one section describes several groups, each
receives its records and the common unwind entries they reference. Other
unlisted sections belong to the default group. A relocatable link records
the resulting section ownership in its table. Each input section
is placed by its first match in script order. A surviving allocated input
section that no description places is an error naming the section; empty
sections, notes, and processor-specific metadata sections such as MIPS
`.reginfo` and `.MIPS.abiflags` stay outside images, in the ELF output only.

Use `FILE(source("PATTERN"))` to place sections by the qualified source
names of their definitions. For example, `*(source("io::read"))` selects
each section defining that source name regardless of the compiler's
mangling model. Source patterns use the same wildcards as section names.
A pattern that names several definitions selects their sections. A
selection takes the whole input section and respects the file and
compilation-group filters. Use `-ffunction-sections` or `-fdata-sections`
when selecting individual definitions.

An exact input section or source selector with no eligible input emits a
source-located warning. Use `optional(.old)` or
`optional(source("io::old"))` when a definition may be absent.
`--fatal-warnings` makes an unmatched-name warning fail the link.
An image script can use `extern(source("NAME"));` or
`extern("LINK-NAME");` at top level to keep a definition. See `EXTERN`
below for the common selection rules.

The other statements, also allowed outside images except counter assignments,
are `NAME = EXPRESSION;`, `global NAME = EXPRESSION;`,
`hidden NAME = EXPRESSION;`, and
`assert(EXPRESSION, "message");`, where adjacent strings form one message.
A name can be qualified, as in `global net::buffer_end = .v;`, which is the link
name `net::buffer_end`, and any link name can be written in double quotes.
Plain assignments define script values;
`global` also defines a symbol visible to objects and in the ELF symbol
table. `hidden` defines a symbol usable by objects in the same link, listed
in the map and bound locally in the ELF. An importing scope receives only
global and weak symbols. An unconditional symbol assignment in the
importing layout takes precedence over an imported definition. A GNU
`PROVIDE` or `PROVIDE_HIDDEN` keeps an existing imported value. A name
declared `hidden` remains local across reassignments in the same link.

A run address in a section carries its section through assignments,
addition or subtraction of a numeric offset, and `align`. This includes
`.` inside a section, a placed section's `.v` field, and `.v` just after a
nonempty section. The exported symbol uses that section, including at its
end. A new image or an explicit `.v = EXPRESSION;` in the image body sets
an absolute run counter. Load addresses and numeric values are absolute.
`.p = EXPRESSION;` sets the load counter in the image body.

Expressions can read earlier script names and the link's global and weak
object symbols. They can read a section-defined symbol's run address after
its section is placed.
`DEFINED(NAME)` tests whether an object defines the symbol or the script
has assigned it at that point. It is unaffected by garbage collection.
Expressions use integers, the counters, C's arithmetic,
bitwise, comparison and logical operators, and `?:`. Logical operators and
`?:` evaluate only the selected operands. `align(EXPRESSION, N)` rounds up
to a multiple of the nonzero power of two N. `size(DESCRIPTIONS)` measures
without placing: it is the number of bytes that a section of those
descriptions would take at that point, from an address aligned to the largest
alignment of its inputs; inputs that an earlier description placed do not
count. So `.v = (TOP - size(*(.bss*))) & ~0xf;` followed by
`[[noload]] bss { *(.bss*) };` places the section below `TOP` when its
inputs align to at most 16 bytes. A placed section's fields are
`IMAGE.SECTION.v`, `.p`, and `.size`. An image's `.v` and `.p` fields give
its counters after its body. Its `.start_v` and `.start_p` fields are the
initial counters, and `.size` is the advance of its load counter. Images
in the same layout share symbol resolution.

With `--gc-sections`, the entry, `-u`, `extern(...)` (including
`source(...)`), `[[keep]]`, `KEEP(...)`, and `SHF_GNU_RETAIN` select
roots. Assignments, including `global` assignments, use the surviving
layout. Reading a counter or a layout field leaves collection unaffected,
including fields of an empty output section. A required exact selector
in `size(...)` that matches only collected inputs is an error. Keep those
inputs explicitly, or use an optional selector when their absence is valid.

Use `-o NAME=FILE` to write a named image or output. Give distinct named
outputs and maps separate destination files. Input and scope layout files
are protected even when a destination names one through a symbolic or hard
link. The default image
format is `[[format(binary)]]`. It writes the loaded sections the image
places, from the lowest load address to the end of the last such section.
Gaps are zero-filled. An image with no loaded bytes writes an empty file.
When the layout's only top-level image applies a format definition,
plain `-o FILE` writes that image in its format.
Link scopes and output blocks do not count as images. For a built-in
format or multiple images, plain `-o FILE` writes the combined ELF with
debugger symbols and the images' load segments. A load segment covers
its members from their lowest run address through their highest end,
including sections placed downward with `end_at`. NOBITS extends the memory extent. A segment that
contains only NOBITS has a file size of zero. File-backed sections above
a lower NOBITS run can start another segment. The physical base equals
the virtual base unless the layout supplies a load counter with `.p`.

Put `[[format(elf)]]` after an image name to write a static ELF with the
selected image's sections and load segment. The image places sections in
the usual way. `entry(EXPRESSION)` overrides the link entry and
`flags(EXPRESSION)` overrides the ELF header flags.

## Containers and record outputs

An `output NAME { ... }` block assembles
bytes in statement order. Its format defaults to binary.
`[[format(text)]]` declares a text output, with byte encoding still given
by its statements. Within the block, `.p` is the file offset of the
current statement. Layout values, object symbols, and fields such as
`payload.text.v` can supply addresses and sizes. Use `DEFINED(NAME)` to
test a script or object definition. For example

```text
image payload (.v = 0x80000400, .p = 0x1000) {
    text { *(.text*) };
}
output cartridge {
    u32be(0x80371240);
    u32be(payload.text.v);
    u32be(checksum(crc32, body, end));
    text("DEMO\0");
    pad(0x40);
    mark(body);
    sections(payload);
    mark(end);
}
```

- `u8(EXPR)` and `u16le`, `u16be`, `u32le`, `u32be`, `u64le`, `u64be`
  write unsigned integers of the indicated bit width and byte order. An
  integer outside the field's range is an error. Integer fields reserve
  space immediately and may refer to marks later in the block.
- `text(STRING[, LIMIT])` writes bytes from a literal or a record's
  `name`. The optional limit truncates in bytes. Strings support `\n`,
  `\r`, `\t`, `\0`, `\"`, and `\\`. No terminator is added.
  `length(STRING)` gives the byte length before truncation.
  `decimal(EXPR)` and `hex(EXPR[, DIGITS])` write unsigned numbers in
  ASCII. Hexadecimal numbers use lowercase digits, an optional minimum
  width padded with zeros, and no `0x` prefix.
- `fill(COUNT[, BYTE])` repeats a byte. `pad(OFFSET[, BYTE])` fills up to
  an absolute file offset. The fill byte defaults to zero. Use
  `pad(align(.p, N))` to align the file position.
- In file output, `patch32le(OFFSET, VALUE)` replaces four bytes at a
  previously emitted offset, leaving the cursor in place.
  `fill32le(COUNT, VALUE)` writes COUNT copies of one word.
  Replace `32le` by `8`, `16le`, `16be`, `32be`, `64le` or `64be` for
  other widths and byte orders. The offset and count must be known at
  that point. Values follow the integer field rules, with later fields
  in the same pass overwriting earlier ones.
- `mark(NAME)` saves the current file offset. `mark(NAME, EXPR)` saves
  the value of EXPR evaluated at that point instead. Inside `records`,
  `mark(end, address + size);` lets the next row read `end[index - 1]`.
- `assert(EXPR, "message")` checks an expression at its position.
- `note("message")` emits a diagnostic without failing the link. It runs
  when writing the output and occupies no bytes. Use `when` to make it
  conditional.
- `sections(IMAGE[, "SECTION-GLOB", ...])` places the selected loaded
  sections of an already linked image or link scope at the current file
  offset. It starts with the lowest selected load address and preserves
  relative load addresses, filling gaps with zero bytes. With no
  patterns it places all loaded sections of the source. A second
  `sections` statement appends its own range at the next byte.
- `checksum(ALGORITHM, BEGIN, END)` in an integer field computes over
  the half-open range of file offsets `[BEGIN, END)`. Algorithms are
  `sum32` (byte sum modulo 2^32), `sum16le` (ones’ complement sum of
  little-endian 16-bit words with a final odd byte zero-extended), `crc16_modbus` (reflected polynomial
  `0xa001`, initial value `0xffff`, no final XOR), `crc32` (CRC-32/ISO-HDLC as used by
  ZIP), and `n64_6102` (CIC-6102 over a word-aligned 1 MiB range of
  big-endian words, with CRC1 in the upper 32 bits and CRC2 in the lower
  32). Use `u64be` for the adjacent N64 fields. Integer fields without
  checksums are written first. The linker then clears all checksum
  fields, including patches over previously written bytes, and writes
  their values in script order.

A top-level `fold` defines a checksum over consecutive words. For example

```text
fold weighted(u16le) {
    state sum = 0;
    state weight = 0;
    step {
        sum = sum + word;
        weight = weight + sum;
    }
    return weight & 0xffffffff;
}
output packet {
    u32le(checksum(weighted, 4, end));
    u16le(3); u16le(5); mark(end);
}
```

The type is any unsigned field type above. Both bounds must be aligned
to the word size. An optional second argument is an exact byte count
(integer literal), as in `fold n64_6102(u32be, 0x100000)`. Each call
initializes its states in order. For each word in increasing address
order, `step` assigns those states in statement order. Each assignment
sees the preceding updates and the current unsigned `word`. The return
expression sees the final states, or their initial values for an empty
range. Use integer expressions and mask intermediate results when
arithmetic should wrap below 64 bits. Fold names must be unique across
the script and the shipped algorithms. See `model/formats.ld` for
`sum32` and `n64_6102`.

Declare symbol records before an output uses them. For example

```text
symbols api [[from("payload"), section("payload.text"), defined,
              name("api_*"), sort(address)]];
output addresses [[format(text)]] {
    records(api) {
        hex(address, 8); text(" "); decimal(size); text(" "); text(name); text("\n");
    }
}
output index {
    u32le(api.count);
    records(api) { u32le(address); u32le(size); u8(binding); u8(type); text(name); u8(0); }
}
```

- `defined` is the default. `undefined` selects undefined symbols.
  By default the source is the linked symbol table, including local
  symbols and excluding file and section records. Add `files` to include
  named file records (type 4). `[[inputs]]` reads
  the regular symbol tables of ELF objects, ELF executables and ordinary
  AMD64 COFF objects on the command line. It uses the address or section
  offset recorded in each file. A stripped
  executable without a regular symbol table contributes no records.
  Inputs are read without resolving one input against another, so an
  undefined symbol in an object remains visible when another defines it.
- `from("GLOB", ...)` matches image names, link-scope names, or
  command-line group names with `inputs`. `section("GLOB", ...)` matches
  the symbol's section. `name("GLOB", ...)` admits names matching a
  pattern. `exclude("GLOB", ...)` rejects matching names. `code`
  selects symbols in executable sections. `where(EXPR)` retains rows
  where the expression is true. Use `matches("GLOB")` in a row
  expression to test the symbol name.
- `sort(name)` sorts bytewise by name. `sort(address)` sorts by
  address with a name tie-break. Otherwise records retain symbol-table
  order. `unique(name)` or `unique(address)` retains one row per key.
  `prefer(EXPR)` selects the largest unsigned score for each key.
  Equal scores keep the first row in the chosen order.
- `gaps(FALLBACK)` requires address sorting and uniqueness. It inserts
  an empty-name row where a nonzero-size symbol ends before the next
  symbol, and a final row at the last symbol's end. The fallback gives
  the final symbol's extent if its size is zero. Synthetic rows have
  zero size, binding, and type.
- `records(TABLE[, STRIDE]) { ... }` runs its statements for each row
  or every STRIDE-th row, starting at index zero. The integer fields
  are `address`, `size`, `binding`, `type`, and `index`. Binding and
  type are the ELF symbol codes. `section_index` counts nonempty sections
  from one in each image, or gives the original section number with
  `inputs`. It is zero without a section. `section_offset` gives the
  section-relative value, or the symbol value without a section. A table supplies `.count`, `.first`,
  and `.last` (row count and first and last address, or zero
  addresses when empty). A mark in a record is indexed by row and is
  referenced as `NAME[index]`. `prefix(BLOCK, LIMIT)` gives the common
  prefix length of the current and preceding names, truncated to LIMIT
  bytes. At the start of each BLOCK-row block it gives zero. The
  `suffix(BLOCK, LIMIT)` statement writes the rest of the truncated name.

## Format definitions

Use a format when several images share a file
layout, or when an image needs a header, a directory or extra mapped
data. This format writes a short header, then a directory of addresses,
sizes and file offsets, then the loaded bytes with no gaps between them.

```text
format packet(tag, version = 1) {
    sections parts [[from(image), where(loaded && size != 0)]];
    u32le(tag); u16le(version); u16le(image.machine);
    u64le(image.entry); u32le(parts.count);
    u32le(sum(parts, size));
    records(parts) {
        u64le(address); u32le(size); u32le(raw[index]);
    }
    records(parts) { mark(raw); contents(); }
}
image app [[format(packet, tag = signature), entry(app.code.v)]] (.v = 0x4000) {
    [[name(".text")]] code { *(.text*) };
    data { *(.rodata*) *(.data*) };
    [[noload]] bss { *(.bss*) *(optional(COMMON)) };
    signature = 0x12345678;
}
```

Write this image with `ld -T layout.ld -o packet.bin input.o` or
`-o app=packet.bin`. The first directory entry refers forward to
`raw[0]`, the file position at the start of the first section's bytes.

Declare a format at top level with
`format NAME(PARAM, PARAM = DEFAULT, ...) { ... }`. Apply it with
`[[format(NAME, PARAM = EXPR, ...)]]` after the image name. A format name
can start with a digit. Definitions can follow their uses. Give arguments
by name in any order. Each parameter without a default requires an
argument. A parameter whose default is a string takes a string in quotes.
Both the default and the argument accept the same escapes as a literal
in `text`. Unknown and duplicate arguments are errors. Each
image evaluates its arguments and the defaults it needs in the layout
environment at the end of its body, before the format adds sections. A
parameter is visible inside the format body. It does not change the layout
value of the same name.

In a format, `image` denotes the image being written. Use `image.start_v`,
`image.start_p`, `image.v`, `image.p`, `image.size` and
`image.SECTION.FIELD` as for a named image. `image.entry` is the link
entry address unless the image specifies `entry(EXPR)`. `image.machine`
is the machine number recorded by the inputs (ELF `e_machine` or COFF
`Machine`). The inputs must agree. `image.bits` is the object
class in bits (32 or 64) and `image.big_endian` is one for big-endian
inputs and zero otherwise. `image.flags` gives the target's combined
ELF header flags. `image.strip_all` is one when the link uses `-s`.
`image.shared` tests for shared output. `image.module` is the module
name supplied by the link.
The format's file statements work like
an `output` block,
including `.p` for the file offset and `sections(image)` for the loaded
image. Parameters, table names and marks are local to the application and
shadow layout names.

The linker looks up the shipped `pe`, [`gba`](consoles.md#game-boy-advance),
[`nds7` and `nds`](consoles.md#nintendo-ds), [`3dsx`](consoles.md#nintendo-3ds),
[`z64`](consoles.md#nintendo-64), [`psexe`](consoles.md#playstation),
[`pbp`](consoles.md#playstation-portable), [`nro`](consoles.md#nintendo-switch),
`dol` and [`rpx`](invoke.md#rpx-output) definitions by name.
`dol` writes a 256-byte big-endian header, then up to seven code and
eleven data segments. Align each segment to 32 bytes. Adjacent sections
of the same kind can share a segment; its file size rounds up to 32 bytes.
Place `noload` sections together in increasing address order: they describe
one zero range that must exclude all loaded bytes, including padding.

A format declared with `format NAME(...) [[pie]] { ... }` selects a
[static position-independent link](invoke.md#static-position-independent-executables)
for the entire link containing the image. The layout must place the
linker's dynamic tables, including the relocation section even if empty.
Use this attribute for images that move as a unit. It conflicts with
`-no-pie`, `-r`, `-shared` and cache placement. An explicit `-pie` is
optional. A replacement can use `[[pie, replaces]]`.

To override a shipped
definition, write `format NAME(...) [[replaces]] { ... }`. A replacement
must name a shipped definition. The built-in names `binary`, `elf` and
`text` cannot be redeclared.

## Section, fixup and relocation records

Declare these tables at top level before
use or inside a format. The statement `sections(app)` still writes
bytes. A declaration such as `sections parts [[from("app")]];` names a
table. All these tables accept the following filters.

- `from("GLOB", ...)` matches image or link-scope names. In a format,
  `from(image)` selects just the applied image.
- `section("GLOB", ...)` matches the qualified output section name
  `IMAGE.SECTION`, even when `[[name("...")]]` changes the recorded name.
  For a GNU link scope it matches the GNU output section name.
- `where(EXPR)` keeps rows for which the expression is nonzero.

`sections NAME;` lists output sections in placement order, including
empty image sections. Use `where(size != 0)` to omit empty ones. In a row,
`name` is the declared section identifier or the string supplied by
`[[name("STRING")]]`. Use `text(name)` to write it and `matches("GLOB")`
to test it. `address` and `load` are the run and load addresses. `size`
and `align` give the size and alignment in bytes. `loaded`, `writable`
and `executable` are zero or one. In a section row, `contents();` copies
the relocated bytes at the current position. A `[[noload]]` section
contributes no bytes. An explicit name also applies to a named ELF image.
The combined ELF keeps the qualified names.

Use `[[by_name]]` on a section with one input description and no `name`
attribute to create a separate output section for each distinct input
section name, in bytewise order. Each takes the input name as its recorded
name. Its qualified name is `IMAGE.SECTION.INPUT`.

Add `inputs` to a `sections` declaration to visit the input sections of
each matching output section in placement order. The `section` filter
still matches output sections. Each row now gives the name, extent,
flags and relocated bytes of one input section. `crc32` in a section row
is the CRC-32 of its loaded bytes before encoding, available after layout.
`contents(zlib_store);` writes those bytes in a zlib stream with stored
DEFLATE blocks of up to 65535 bytes and an Adler-32 trailer. As with
`contents();`, a `noload` section writes nothing.

`exports NAME;` lists the public interface in bytewise name order.
The string fields are `name` and `forwarder`, the latter empty for a
local definition. `address` gives the definition's run address or zero
for a forwarder. `ordinal` gives the assigned number. `noname` and `data`
test for ordinal-only and data exports. Use `sort(ordinal)` to visit
the exports in numeric order.

`fixups NAME;` lists absolute address fields in increasing run-address
order. A relocation contributes a row when it writes a 32- or 64-bit
address that moves with its section. Absolute constants, unresolved weak
symbols and PC-relative references contribute no rows. `address` is the
run address of the field, `width` is its size in bytes, and `kind` is
`abs32` or `abs64`. `target` is the unsigned value stored in the field.
It becomes available when the target is placed. For a reference to an
address cell that the loader or startup code must dereference, `indirect`
is true and `cell` gives the run address of the cell before any addend.
Both fields are zero for other fixups.

`relocations NAME;` lists fields retained for a loader, in address order.
This table is available in file output after relocation. Use `sort(EXPR)`
to sort the filtered rows by unsigned numeric key, preserving address
order on ties. ARM reports absolute byte, halfword, word and split-address
fields, words relative to the program counter and the absolute words in
GOT slots and veneers. Its absolute words also appear in `fixups`.
MIPS reports absolute halfwords, words and doublewords, direct
`R_MIPS_26` jumps and the `R_MIPS_HI16` and `R_MIPS_LO16` parts of
an address. For a high half with an in-place addend, `partner` gives
the run address of the low half that supplied the carry. For a field
without a partner, `partner` equals `address`. A format can use
`sort(2 * partner + (relocation != 5))` to place the high halves
immediately before their low half.
PowerPC reports
absolute word and split-address fields and PC-relative word and halfword
fields, including the address parts of generated long branches. `address`
and `width` describe the field, `relocation` is its ELF type number,
`destination` is the address of the referenced output section and `target`
is the full address including the addend. References resolved relative
to a small-data register need no loader fixup.

`locate(TABLE, ADDRESS)` gives the first zero-based row index with that
address or, for a section table, containing it. A missing address is an
error. `text(substr(name, N));` omits the first N bytes of a row name.
`when(EXPR) { ... }` emits the enclosed statements only for a nonzero
expression. Like a fill count, the expression must be known at that point.

All tables support `records(TABLE)`, zero-based `index`, `.count`,
`.first`, `.last` and `sum(TABLE, EXPR)`. The sum evaluates EXPR in each
row and adds the results modulo 2^64. Empty tables have sum zero. For
example, `sum(parts, align(size, 512))` measures individually padded parts.

## Generated sections and groups

A loadable section can mix output
statements with input descriptions. Here `.` and marks are run addresses,
`.p` is the load address and `pad(ADDRESS)` fills to a run address.
Checksum ranges also use run addresses. Integer fields may refer forward
to marks in the same section. The target-order `u8`, `u16`, `u32` and
`u64` statements keep their low-bit behavior. Fields with an explicit byte
order check that the value fits.

A section in a format body is appended to the applied image after its
layout body. Appended sections use the same counters, input selection and
attributes as ordinary sections. The file statements see the finished
image, including the appended sections. A table read in a section sees
only earlier sections. It excludes the section being built. If another
section placed later would contribute a row, the linker diagnoses it.
Narrow the table's filters or move the consuming section after its inputs.

This example appends a table of 64-bit address fields, grouped by 4 KiB
page. Each block starts with the page address and block length. It ends
with enough zero bytes to reach a multiple of four bytes.

```text
format paged() {
    fixups fields [[from(image), where(kind == abs64)]];
    [[align(4)]] pages {
        records(fields, group(address >> 12)) {
            mark(begin);
            u64le(address & ~0xfff);
            u32le(end[index] - begin[index]);
            records(group) { u16le(address & 0xfff); }
            pad(align(., 4));
            mark(end);
        }
    };
    u64le(image.pages.v); u32le(image.pages.size);
    sections(image);
}
```

`records(TABLE, group(KEY))` runs once per consecutive run of rows with
equal keys. It preserves table order. The body sees the first row's fields,
`group.count` for the run length and `index` for the zero-based group
number. Marks in this body are indexed by group. Inside it,
`records(group)` visits the members with their original table indices.

## Sorted entries

Use `[[sort_entries(SIZE, KEY)]]` on a loadable output
section to sort its relocated bytes as fixed-size entries. For example,
`[[sort_entries(12, read32(0))]] ranges { *(.ranges) };` sorts 12-byte
records by their first 32-bit field. SIZE must be positive and divide the
section size. Keys compare as unsigned integers. Equal keys keep their
original order. In KEY, `.` is the entry's original run address and
`read16(OFFSET)`, `read32(OFFSET)` and `read64(OFFSET)` read a field at
a byte offset within the entry, in target byte order. A read or fixup
cannot cross an entry boundary. A PC-relative relocation in a sorted
section is an error. Fixup addresses follow their entries.

## Link scopes

`link NAME ("layout.ld");` links the `NAME=FILE` inputs
using that GNU or image layout in a separate symbol namespace. A script
can contain both images and scopes. The top-level images place inputs
whose command-line groups do not name a scope. Use `-L` for the linker
`INCLUDE` search path.

`[[imports(OTHER, ...)]]` takes addresses from earlier scopes or
images as `-R` would. Top-level images share their own link and symbol
namespace. `gc_sections` enables collection in the scope and
`roots(TABLE, ...)` uses the selected records as `EXTERN` roots.
`define(NAME, EXPR)` evaluates EXPR in the enclosing script and defines
NAME in this scope. An image layout starts with these definitions in
attribute order, after any command-line definitions preceding `-T`.
Its first statement can use the name, including in `DEFINED(NAME)` or
an image header. A later assignment follows the usual source order.
A GNU scope applies its definitions after the layout, like `--defsym`
following `-T`.
`entry(SYMBOL)` gives a scope its own entry and GC root, overriding `-e`
and the layout's `ENTRY` for that scope. Quote the name when necessary.
Without the attribute, the scope uses the normal `-e` and `ENTRY` rules.

Scopes are linked in declaration order in the same invocation, exposing
their sections, fixups and symbols to subsequent tables and output
blocks. `-o NAME=FILE` writes a scope's ELF and `-Map NAME=FILE`
writes its map from the same link. Scope, image, and output names share a
namespace. Plain `-o FILE` and `-Map FILE` select the top-level image link
when the script has one.

## GNU linker scripts

The accepted commands are `SECTIONS`, `MEMORY` (with
region attributes `R`, `W`, `X`, `A`, `I`, `L`, and `!`), `PHDRS`, `ENTRY`,
`INCLUDE` (searched in the current directory, the `-L` and `SEARCH_DIR`
directories, and the including script's directory; also inside output
section descriptions), `INPUT` and `GROUP` (files, `-lNAME` libraries, and
`AS_NEEDED` lists, searched in the current directory and the library
directories). `AS_NEEDED` applies to the shared inputs in its list. The
script also accepts `SEARCH_DIR`, `EXTERN`, `INSERT AFTER` and `INSERT BEFORE`,
`REGION_ALIAS`, `NOCROSSREFS`, `NOCROSSREFS_TO`, `ASSERT`, `OUTPUT_ARCH`,
`OUTPUT_FORMAT` (selects the ELF output format with `TARGET`), and assignments, also inside `PROVIDE`,
`HIDDEN`, and `PROVIDE_HIDDEN`. `PROVIDE` and `PROVIDE_HIDDEN` supply a
symbol only when it is referenced and defined nowhere else. In a conditional
expression, evaluation requests symbols from the condition and the selected
arm. An object or
`--defsym` definition takes precedence regardless of which side of `-T` the
option appears on. `PROVIDE_HIDDEN` also gives the symbol hidden visibility.
An unresolved name requested by `EXTERN` or `-u` stays undefined in the
executable symbol table.

The GNU front end also accepts Cross's `source("PATTERN")` and
`optional(...)` in input section descriptions. An unquoted section
pattern can contain `::`, for example `*(.text.io::read)`. Quote that
spelling in an `EXTERN` link-name entry, as GNU ld requires.

`EXTERN(source("PATTERN"))` keeps definitions by source name, including
local definitions in linked inputs. For archive members it requests a
matching global definition through the archive's link-name index.
Plain `EXTERN("LINK-NAME")` retains the GNU link-name lookup.
An exact request for an absent definition warns at its script position.
Wrap an intentional optional request in `optional(...)` to omit the warning.
Ordinary assignments and `--defsym` expressions are evaluated in command-line
and script order: an assignment after `-T` replaces the final symbol value,
while earlier script expressions use the value at their position.
An unrecognized binary file containing a null byte is rejected unless
read as raw data with `-b binary`. A text file that is neither an object nor
an archive is an implicit linker script, which adds to the main one; files
its `INPUT` names are searched in its own directory first. A script with
`INSERT` adds to the default layout instead of replacing it: the statements
before each `INSERT` move after (or before) the named output section.

An output section description may give an address, a type (`NOLOAD`;
`DSECT`, `COPY`, `INFO`, or `OVERLAY` for a section without memory;
`READONLY`; `TYPE = SHT_PROGBITS` and the other GNU ld type names or a
number), `AT(...)`, `ALIGN(...)`, `ALIGN_WITH_INPUT`, `SUBALIGN(...)`,
`ONLY_IF_RO` or `ONLY_IF_RW`, `>REGION`, `AT>REGION`, `:PHDR`, and `=FILL`;
its contents are input section descriptions, `BYTE`, `SHORT`, `LONG`, `QUAD`,
`SQUAD`, `FILL(...)`, `CONSTRUCTORS` and `LINKER_VERSION` (which place
nothing), assignments to
symbols and to `.`, and `ASSERT`. A data command's operand uses the
expression rules for outside an output section, with `.` set to the
address of the field. For an explicit section address, the ELF
header alignment is the largest power of two that divides the address,
capped at the section's required alignment. Input placement and `ALIGNOF` use the
required alignment. `OVERLAY` gives its sections one address
and consecutive load addresses, defines `__load_start_NAME` and
`__load_stop_NAME` for each (NAME being the section name without characters
other than letters, digits, and `_`), and moves `.` past the largest. An input
section description is `FILE(SECTION ...)` with the wildcards `*`, `?`, and
`[...]`, optionally in `KEEP(...)`, with `EXCLUDE_FILE(...)`, `SORT`,
`SORT_BY_NAME`, `SORT_BY_ALIGNMENT`, `SORT_BY_INIT_PRIORITY`, `SORT_NONE`, and
`ARCHIVE:MEMBER` file patterns; a file pattern matches the path as written,
and an archive member matches its archive's path.
`INPUT_SECTION_FLAGS (SHF_ALLOC & !SHF_WRITE)` before a description restricts
it to inputs with every required flag bit and none of the negated bits.
Operands are ELF `SHF_*` names or numeric masks (decimal, octal, or hexadecimal),
joined with `&`; this also works inside `KEEP` with sorted descriptions, for
example `KEEP(INPUT_SECTION_FLAGS (!SHF_STRINGS) *(SORT_BY_NAME(.rodata.*)))`.
`COMMON` names the common
symbols and `/DISCARD/` drops what it matches. Expressions have C's operators
and the functions `ABSOLUTE`, `ADDR`, `ALIGN`, `ALIGNOF`, `BLOCK`, `CONSTANT`,
`DATA_SEGMENT_ALIGN`, `DATA_SEGMENT_END`, `DATA_SEGMENT_RELRO_END`, `DEFINED`,
`LENGTH`, `LOADADDR`, `LOG2CEIL`, `MAX`, `MIN`, `NEXT`, `ORIGIN`,
`SEGMENT_START`, `SIZEOF`, and `SIZEOF_HEADERS`; `NEXT_SECTION` names the next
output section. `STARTUP(file)` places one input first. The first `OUTPUT(file)`
sets the output path unless the command specifies `-o`. `TARGET(format)`
selects the input format for subsequent files, including files on the command
line after the script. It accepts `binary`, `default`, and the supported ELF
format names. When reading binary input, select an ELF output with
`--oformat` or `OUTPUT_FORMAT`. `CREATE_OBJECT_SYMBOLS` adds no symbols on
ELF. `SPECIAL` requires no input filter on MIPS or AArch64.

## Layout

Addresses, load addresses, empty sections, and the location
counter follow GNU ld. An omitted section still has an address for `ADDR`
and `LOADADDR`, and its `SIZEOF` is zero. An output section that is empty before `.eh_frame`
and `.pdr` editing is left out unless a `KEEP` input section or an
assignment to `.` keeps it (`. = 0`, `. = . + 0`, and
`. = ALIGN(. != 0 ? EXPRESSION : 1)` do not); a left-out section's address
still counts when it defines symbols, which move to a nearby section. A
section of assignments alone becomes zero-filled space once `.` advances in
it and is otherwise not allocated. An address given to a section sets `.`
even when the section is left out; a section without an address follows the
location counter, or its region with `>REGION`, at its alignment. When
`MEMORY` defines regions, an allocated section without `>REGION` goes to the
first region whose attributes match its contents (read-only data counts as
both `R` and `W`, as in GNU ld), and one that no region takes is an error;
an `AT>REGION` without `>REGION` or an address also gives the run-time
region; a section that names an undeclared region gets a warning and a
region at address 0. A section without `AT` or `AT>` keeps the difference
between load and virtual address of the last section of its region that had
one, a later section of an `OVERLAY` loads after the previous one, and a
section without them that follows a section with `AT>` in the same region
also loads in that region.

Expression values are plain numbers, absolute addresses, or addresses
relative to an output section, as in GNU ld. Inside an output section, a
plain number assigned to a symbol or to `.` is an offset from the section's
start, and an absolute symbol counts as a plain number. An operator on a
relative value and a plain number works on the offset in the section and
keeps the section, so inside a section `. != 0` tells whether it has
contents so far and `. = MAX(., 16)` makes it at least 16 bytes long; values
of two different sections are made absolute first; arithmetic on two values
of one section, or on two absolute values, gives a plain number inside
output sections and an absolute value outside them; comparisons give plain
numbers. `ALIGN(EXPRESSION, ALIGNMENT)`, `MAX`, and `MIN` keep the section
of a relative result. A symbol assigned from `.` outside output sections
belongs to the previous allocated section, or after an assignment to `.` to
the next one (but past `_end` to the previous). A non-allocated script
section without an address gets the location counter as its address and
moves `.` past its end, as in GNU ld, so debugging sections need the
address 0. `ONLY_IF_RO` and `ONLY_IF_RW`
sections whose input sections are not all read-only (or all writable) are
dropped, leaving their input sections to later statements. `SUBALIGN`
replaces the alignment of the section and of its input sections. A fill
pattern fills each gap from its start: a hexadecimal literal gives all its
digits as the pattern, any other value its low four bytes, big-endian.
`DATA_SEGMENT_ALIGN(MAXPAGESIZE, COMMONPAGESIZE)` gives the next page at the
same offset, or the form that saves a common page when the data's partial
first and last pages fit in one. With `-z relro`, input sections between
that assignment and `DATA_SEGMENT_RELRO_END(OFFSET, END)` form a protected
range ending at a page boundary. OFFSET includes a prefix of the following
section. Without a protected range the expression gives END. An input section that no rule matches keeps its name and follows the
last output section of its kind (code, read-only data, data, or zero-filled
data), or of an earlier kind, in that section's regions; non-allocated ones
follow `.comment` (or come last) at address 0, and `COMMON` goes to `.bss`.
Without `-T` the layout is a subset of GNU ld's default for MIPS: the ABI
sections and code at 0x400000 (0x120000000 for ELF64), `.eh_frame_hdr`,
`.eh_frame`, and `.gcc_except_table` after the read-only data (or, when
writable, before the data), the data placed by `DATA_SEGMENT_ALIGN`, `_gp`
32 KiB past the start of the small data, `_etext`, `_edata`, `__bss_start`,
and `_end`, then `.comment`, the debugging sections, and `.gnu.attributes`
at address 0. For AArch64 it is GNU ld's `aarch64linux` default (with RELRO selected by `-z relro`): the file and program headers
at 0x400000 (at 0 with `-pie`), then the dynamic symbol, string, and
relocation tables, `.init`, `.text`, `.fini`, `.rodata`, `.eh_frame_hdr`,
`.eh_frame`, and `.gcc_except_table`, then from `DATA_SEGMENT_ALIGN` the TLS
sections, the initializer tables, `.data.rel.ro`, `.dynamic`, `.got`,
`.data`, and `.bss`, with `__executable_start`, `_etext`, `__tdata_start`,
`_edata`, `__bss_start`, `__end__`, and `_end`, and the debugging sections at
address 0. For ARM the headers are at 0x10000 and writable data starts on a
new 4 KiB page. For PowerPC it follows GNU ld's `elf32ppclinux`: the headers at
0x10000000 (0 for `-pie`), code, read-only data with `.sdata2` and `.sbss2`, then the
initializer tables, `.data`, `.sdata`, `.sbss`, and `.bss`. On x86-64 the
`elf_x86_64` layout starts at 0x400000 (0 for
`-pie`). The headers, executable code, and read-only data start on separate
pages. Writable sections include the TLS template, priority-sorted
initializer and finalizer arrays, the GOT, data, and zero-filled storage.
A `-r` link preserves RELA records and individual function sections for
the final link.

## Segments

Without `PHDRS`, allocated sections share a loadable segment
unless a section's load and virtual addresses differ by another amount, it
overlaps the previous section or starts more than a page after its end, it
holds data after a zero-filled section, or it is writable after read-only
sections and on another page. With `PHDRS`, a section without `:PHDR` takes
the program headers of the previous section unless it is `NOLOAD`. The file
and program headers join the first loadable segment when there is room for
them below its first section in that page, without `PHDRS` or when the
segment's entry has `FILEHDR` or `PHDRS`. A loadable segment is aligned to
the page size or to its most aligned section; one without file contents gets
an offset within the first page. A `.MIPS.abiflags` or `.reginfo` output
section also gets a `PT_MIPS_ABIFLAGS` or `PT_MIPS_REGINFO` header, and the
output section holding `.eh_frame_hdr` a `PT_GNU_EH_FRAME` header, and the
one holding `.dynamic` a `PT_DYNAMIC` header. Once an input has a
`.note.GNU-stack` section, a `PT_GNU_STACK` header tells whether the stack
is executable: it is when an input's note asks for it or, for MIPS (as in
GNU ld), an input has no note.

AArch64 and x86-64 links merge GNU property notes across the input objects.
Feature bits such as BTI, PAC, IBT and SHSTK require every input to declare
them. Needed bits accumulate across inputs. The default segment layout
exposes the merged note through `PT_GNU_PROPERTY`. In a BTI image, a
range-extension veneer that would jump indirectly to an unmarked target
jumps to a nearby `bti c` landing pad that branches directly to the target.
