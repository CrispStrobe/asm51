# asm51

A small, free (MIT), clean-room assembler for the Intel 8051 / MCS-51 family,
including STC parts. It assembles typical Intel ASM51 / Keil A51 programs and
a practical subset of the sdas8051 (ASxxxx) syntax straight to an absolute
image. It needs no linker and no other toolchain: one C99 file with no
dependencies.

It is meant as a redistributable stand-in for ASEM-51 and sdas8051 when
assembling ordinary 8051 programs: teaching labs, firmware written in one
source file (plus include files), and reference images for tests.

```
make                 # builds ./asm51 with any C99 compiler
make test            # runs the test suite (needs python3)
./asm51 prog.a51     # writes prog.hex
```

## Usage

```
asm51 [options] source
  -o FILE     Intel HEX output (default: source with .hex)
  -b FILE     also write a raw binary image
  -l FILE     write a listing (address, bytes, line, source, symbol table)
  -s FILE     write the symbol table
  -I DIR      add an include directory
  -D NAME[=V] predefine a symbol
  -x DIALECT  asm51 | sdas | auto (default: auto)
  -f BYTE     fill byte for gaps in the binary image (default 0xFF)
  -B ADDR     start address of the binary image (default 0)
  -n          do not write the HEX file
```

The dialect is detected from the source: sdas-style directives (`.area`,
`.org`, `.db`, ...) or `::` labels select `sdas`, anything else `asm51`. The
two dialects differ only where they must: `asm51` folds the case of symbol
names, `sdas` keeps it and reads `'c` as a one-character constant. Both
accept the directives of the other.

Diagnostics are `file:line: error: message`; for lines that come from a
macro, the expansion site is appended. On any error no output file is
written and the exit status is 1. Errors are also shown in the listing.

### WebAssembly

`make wasm` builds `asm51.js` + `asm51.wasm` with Emscripten (`emcc`). The
build uses `NODERAWFS`, so under Node.js it reads and writes real files:
`node asm51.js prog.a51`. CI builds it and checks the output of one fixture.

## Dialect coverage

**Instructions.** The complete 8051 instruction set (all 255 defined opcodes)
with every addressing mode: `A`, `Rn`, `@Ri`, direct, `#data`, `#data16`,
bit, `/bit`, `C`, `DPTR`, `@DPTR`, `@A+DPTR`, `@A+PC`, `AB`, `rel`, `addr11`,
`addr16`. Range checks: relative branches (-128..127, error with the
offset), `AJMP`/`ACALL` 2K-page check, direct/bit addresses 0..255,
immediates -256..255, bit addressability for `byte.bit`.
Generic `JMP` and `CALL` are resolved like ASM51: for a target already
defined, `SJMP` if in reach, else `AJMP`/`ACALL` if in the same 2K page, else
`LJMP`/`LCALL`; forward references always get `LJMP`/`LCALL`.

**Intel ASM51 / Keil A51.**

- `ORG`, `END`, `DB`, `DW`, `DS`, `DBIT`, `EQU`, `SET`, `DATA`, `IDATA`,
  `XDATA`, `BIT`, `CODE`, `REG`, `USING` (sets `AR0`..`AR7`)
- absolute segments: `CSEG`, `DSEG`, `ISEG`, `BSEG`, `XSEG` with `AT`, each
  with its own location counter; labels take the segment's address space
- `IF` / `ELSEIF` / `ELSE` / `ENDIF`, `IFDEF` / `IFNDEF`, `IFN`
- macros: `MACRO` / `ENDM` with parameters, `LOCAL`, `EXITM`, `REPT`, `IRP`,
  `IRPC`, nested definitions, `<...>` literal arguments, `&` concatenation
  and substitution inside quotes (ASEM-51 rules)
- controls: `$INCLUDE(file)`, `$NOMOD51`, `$MOD51`/`$MOD52`, `$LIST`,
  `$NOLIST`; other `$` controls (`TITLE`, `PAGELENGTH`, `DEBUG`, `XREF`, ...)
  are accepted and ignored. A missing vendor MCU definition file
  (`89C52.MCU`, `AT89X52.h`, ...) falls back to the built-in 8052 set with a
  warning.
- numbers `0FFH`, `1010B`, `17O`/`17Q`, `99D`, `99`, plus `0x`, `0b`, `0o`,
  `0d` prefixes; characters `'A'`, `'AB'`, `"A"`
- `$` location counter
- operators: `+ - * /`, `MOD`, `SHL`, `SHR`, `AND`, `OR`, `XOR`, `NOT`,
  `HIGH`, `LOW`, `EQ NE LT LE GT GE` (also `= <> < <= > >=`), parentheses,
  `byte.bit`. ASM51 precedence; true is `0FFFFH`.
- predefined 8051 and 8052 SFR and bit names (`P0`..`P3`, `ACC`, `B`, `PSW`,
  `SP`, `DPL`, `DPH`, `TCON`, `TMOD`, `SCON`, `SBUF`, `IE`, `IP`, `PCON`,
  timers 0-2, `T2CON`, `RCAP2L/H`, and all their bits), `AR0`..`AR7`

**sdas8051 (ASxxxx) subset.**

- `.area NAME (ABS)`, `.org`, `.globl`, `.module`, `.optsdcc` (accepted)
- `.equ name, value`, `name = value`, `name == value`, `name =: value`
- `.db .byte .fcb`, `.dw .word .fdb`, `.ascii .asciz .ascis` (any
  delimiter), `.ds .blkb .rmb`, `.blkw`, `.even`, `.odd`, `.bndry`
- `.include "file"`, `.if .ifdef .ifndef .else .endif`
- labels `name:` and `name::`, local labels `n$` (scoped between ordinary
  labels), `.` location counter
- `0x 0h 0b 0o 0q 0d` numbers, leading zeros decimal, `'c` characters,
  C operators `% << >> & | ^ ~`, unary `<` (low byte) and `>` (high byte)
- predefined SFR and bit names are matched without case, as sdas8051 does

**STC include files.** `include/stc89.inc`, `include/stc12.inc` and
`include/stc15.inc` add the extra special function registers of the STC89,
STC12C5A and STC15 families on top of the built-in 8052 set. They are
checked against the SFR address maps of the public STC datasheets (each file
names the datasheet and section in its header); the test suite assembles
each one in both dialects. Not every part of a family has every register. Use them with
`$INCLUDE (stc12.inc)` or `.include "stc12.inc"` and `-I include`.

## Output

- **Intel HEX** (default): 16 data bytes per record, records split at gaps,
  `:00000001FF` end record.
- **binary** (`-b`): from `-B` (default 0) to the highest used address, gaps
  filled with `-f` (default `0xFF`).
- **listing** (`-l`): location, object bytes, line number (`+` marks macro
  lines, `=XXXX` shows equate values), source, any error, then the symbol
  table.
- **symbols** (`-s`): name, type and value of every user symbol.

When two `ORG` areas overlap, the later bytes win and a warning is given.

## Tests and comparison results

`make test` runs `tests/run_tests.py`:

| test | result |
|---|---|
| opcode encodings: one instruction for each of the 255 defined opcodes, upper and lower case, expected bytes derived from the published opcode map layout | 255/255 |
| Intel ASM51 programs with ASEM-51 V1.3 reference images (66 programs + 2 macro fixtures) | 68/68 byte-identical |
| handmade images (REPT/IRP/IRPC; dialect features) | 2/2 |
| sdas8051 programs with sdas8051 V02.00 + sdld reference images | 7/7 byte-identical |
| macro-processor controls (exact bytes or named diagnostic) | 28/28 |
| diagnostics (range, page, undefined, duplicate, bad operands, ...) | 10/10 |

Byte-identical means the same bytes at the same addresses and no others.
The reference images were made once with the original tools and are stored
beside the sources; neither ASEM-51 nor sdas8051 is distributed here or run
in CI. See the README in each fixture directory for provenance and licenses.

## Limits

- Absolute assembly only. There is no object-file format and no linker:
  `EXTRN`, `RSEG`, `SEGMENT` are rejected. Relocatable sdas `.area`s are
  laid out one after another from address 0 (code and data spaces
  separately) in order of first appearance, which matches a plain
  `sdld -i` link of one module with code at 0 but not arbitrary link maps.
- One source file per run (plus include files).
- No sdas macro directives (`.macro`, `.rept`, ...), no `.define`, no
  `.radix`; `JMP`/`CALL` generic forms are accepted in the sdas dialect too.
- `EQU` cannot alias registers (`R0`..`R7`, `A`).
- No type checking of symbol segments (a `DATA` symbol used as a code
  address is accepted, as by many assemblers in their lenient mode).
- No 8051 derivatives with extended instruction sets or more than 64K code.
- Listing format is asm51's own, not an ASM51/ASEM-51 lookalike.

## Clean-room statement

asm51 was written from public 8051 instruction-set documentation and public
datasheets, and checked against other assemblers only as black boxes
(comparing output images). No source code or headers of other assemblers or
compilers were consulted.

## License

MIT, see [LICENSE](LICENSE). Test fixtures keep their own licenses, noted in
each fixture directory.
