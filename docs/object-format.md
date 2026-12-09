# asm51 object and library formats

`asm51 -c` writes a relocatable object (`.o51`), `ar51` collects objects in a
library, and `ld51` links objects and libraries into an absolute image. Both
formats are plain text so that objects can be read, diffed and produced by
other tools. They are asm51's own formats, not OMF-51 or the ASxxxx `.rel`
format.

## Object file

An object is a sequence of lines; fields are separated by single spaces.
Numbers are hexadecimal without prefix or suffix, except indices, which are
decimal. A relocation addend may carry a leading `-`.

```
ASM51-OBJ 1                         first line, format version
MODULE <name>                       NAME / .module, else the source base name
USING <mask>                        register banks named by USING (bit n = bank n)
SEG <i> <name> <space> <ABS|REL> <size> <reloc>
RES <seg> <addr> <len>              absolute range used in an ABS segment
DATA <seg> <offset> <hexbytes>      contents (CODE segments only), up to 32 bytes
PUB <name> <seg> <value> <type>     exported symbol; seg -1 = absolute value
EXT <idx> <name> <type>             imported symbol
REL <seg> <offset> <type> <target> <addend>
END
```

**Segments.** `SEG` records are numbered 0, 1, 2... in order. `space` is one
of `CODE`, `XDATA`, `DATA`, `IDATA`, `BIT`; `BIT` sizes and offsets count
bits. A `REL` segment is placed by the linker: its `size` is its length and
all its offsets are relative to its start. An `ABS` segment (`CSEG AT`,
`DSEG AT`, ..., `.area X (ABS)`) has fixed addresses: its offsets are
absolute addresses, its size field is 0, and `RES` records list the ranges it
occupies (bytes emitted and space reserved with `DS`/`DBIT`).
`reloc` is the ASM51 relocation type: `UNIT` (none), `PAGE` (start on a 256
byte boundary), `INPAGE` (must not cross a 256 byte boundary), `INBLOCK`
(must not cross a 2K boundary), `BITADDRESSABLE` (DATA in 20h-2Fh). sdas
`(PAG)` areas are `PAGE`.

**Symbols.** `PUB` values are offsets in segment `seg` (or absolute values
when `seg` is -1). `type` is informational: `CODE`, `LABEL`, `DATA`, `IDATA`,
`XDATA`, `BIT`, `NUMB`. In the ASM51 dialect names are written in upper case
(ASM51 folds case); sdas names keep their case. The linker matches names
exactly.

**Relocations.** A `REL` record patches the bytes at `offset` in CODE
segment `seg`. The value is `target + addend`, where target is

- `A` - absolute: the value is just the addend (used for `AJMP`/`ACALL` to a
  fixed address from a relocatable segment),
- `S<n>` - the placed start address of segment `n` of this object,
- `E<n>` - the address of the external symbol with `EXT` index `n`.

| type | bytes | patch | check |
|---|---|---|---|
| `ABS8` | 1 | value | 0..FFh |
| `LO` | 1 | value & FFh | none |
| `HI` | 1 | (value >> 8) & FFh | none |
| `ABS16` | 2 | value, high byte first | 0..FFFFh |
| `A11` | 2 | opcode bits 7..5 = value bits 10..8, next byte = value & FFh | value in the same 2K page as offset+2 |

For `A11` the record points at the opcode byte (`AJMP` 01h / `ACALL` 11h with
the page bits zero). `LO`/`HI` come from `LOW`/`HIGH` and sdas `<`/`>`;
their addend is the full 16-bit value, so `HIGH(TABLE+300)` is exact.

There is no PC-relative relocation: `SJMP`, `JZ`, `DJNZ`, `CJNE`, `JB`,
... must target the same segment of the same module, where the distance is
fixed at assembly time. The assembler rejects a relative branch to another
segment or to an external symbol. Generic `JMP`/`CALL` with a relocatable
or external target becomes `LJMP`/`LCALL` (or `SJMP` within the segment).

Expressions with relocatable or external values must have the form
`sym`, `sym + const`, `sym - const`, `LOW(...)` / `HIGH(...)` of those, or
the difference of two labels of the same segment (a constant). Anything else
is the error "expression is too complex for a relocatable or external value".

### Example

```
ASM51-OBJ 1
MODULE UTIL
USING 0
SEG 0 CSEG CODE ABS 0 UNIT
SEG 1 ?PR?UTIL CODE REL 5 UNIT
SEG 2 ?DT?UTIL DATA REL 1 UNIT
DATA 1 0 7F0ADFFE22
PUB DELAY 1 0 LABEL
PUB CNT 2 0 DATA
END
```

## Library file

```
!<ar51>
MEMBER <name> <size>
<size bytes: the object, verbatim>
MEMBER <name> <size>
...
```

`ar51 r lib.lib51 a.o51 b.o51` adds or replaces members, `ar51 d` deletes,
`ar51 t` lists (`tv` also lists each member's public symbols), `ar51 x`
extracts. `ld51` takes a library like an object, but links only the members
that define a symbol that is still undefined, repeating until nothing more is
pulled in; so members can depend on each other and the library may come
before or after the objects that use it.

## Linking rules (ld51)

1. Every object on the command line is linked; library members only on
   demand (above). Two linked modules exporting the same name is an error.
2. Relocatable segments with the same name are concatenated in link order
   (as sdas `.area`s of the same name are); a `PAGE` part starts on a page
   boundary within its group. A name used for segments of different spaces
   is an error.
3. Absolute segments and register banks are reserved first: bank 0
   (00h-07h) always, and every bank named by `USING` in a linked module.
4. Segments given with `--seg NAME=ADDR` are placed next, then the others by
   space in the order BIT, DATA, IDATA, XDATA, CODE, each first-fit from the
   space's start address (`--bit-loc`, `--data-loc`, ...) in order of first
   appearance. BIT segments use bit addresses 00h-7Fh and reserve the bytes
   20h-2Fh they cover. DATA stays below 80h; `BITADDRESSABLE` DATA goes to
   20h-2Fh; IDATA may use up to FFh. A segment that does not fit is an error.
5. External symbols are resolved; `s_NAME` and `l_NAME` (start and length of
   segment NAME, as sdld provides) are defined on demand. An undefined
   symbol that is referenced is an error naming the module.
6. Relocations are applied with the range and page checks in the table.
   Two modules writing the same code byte is an error.
