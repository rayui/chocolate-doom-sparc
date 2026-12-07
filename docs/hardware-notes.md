# Hardware notes

Things found out about the SPARCstation 20's display hardware while
making this port, mostly by experiment.  Solaris 9, Xsun, 8 MB VSIMM.

## SX accelerator

* Open `/dev/sx0`.  Registers are an mmap at `SX_REG_MAP`.  To have SX
  work on some memory, mmap `/dev/sx0` with the memory's own virtual
  address as the offset; that mapping is the "SX view".
* A memory instruction is issued by writing the instruction word to the
  SX view of the address it refers to.  The address is rounded down to
  8 bytes, and the low three bits go in the low bits of the instruction
  word.
* Register-only instructions are written to `s_iq`.  Busy is bit
  0x8000 of `s_csr`.
* At most 32 registers per memory instruction and 16 per ALU
  instruction.  R8 to R127 are free to use.
* SX reads DRAM behind the CPU cache's back.  Memory it loads from must
  be marked uncached first (`SX_CACHE_CTRL` with `SX_PREP_FORSX`).
* One memory instruction must not straddle two pages of DRAM: the
  second page is not where SX expects it (SIGSEGV, ENXIO).
* Loading longs from an address that is not a multiple of 4 does not
  fail; it loads the wrong bytes.  Loading from a multiple of 8 is
  noticeably faster than from a multiple of 4 that is not.
* The CPU stalls if it writes to the framebuffer while SX is busy.
  Collect such writes and do them after SX goes idle.
* Loading a row, storing it several times is close to free per extra
  store.  Anything that makes every screen row different (so that each
  needs its own load) roughly doubles the time.
* At 320x200 unenlarged, the CPU's own 8-byte copy is faster than SX.

## cgfourteen under Xsun

* With a 24-bit default depth, an 8-bit PseudoColor window keeps its
  pixels in the blue plane of the 32-bit framebuffer
  (`MDI_PLANAR_B32_MAP`).
* Each pixel's X byte indexes the X look-up table.  Xsun marks 8-bit
  windows with X = 0xfa and the 24-bit desktop with 0xfc.  After an
  8-bit window goes away its X bytes stay until something repaints;
  `xrefresh` clears them.
* A window manager can shrink a wide window's frame so that part of the
  window is cut off, while X still reports it unobscured.  Intersect
  the window with all of its ancestors to find what is visible.

## Blending

An X look-up entry is four 2-bit fields:

| Bits | Meaning |
|---|---|
| 7:6 | colour table for the left source: 01 table 1, 10 table 2 |
| 5:4 | colour table for the right source |
| 3:2 | left source: 00 true colour, 01 blue, 10 green, 11 red byte |
| 1:0 | right source: 00 the X byte, 01 blue, 10 green, 11 red byte |

* 0x44 is "blue byte through table 1" (an ordinary 8-bit pixel).  0x66
  is that, blended with the green byte through table 2.
* The blend weight is the alpha in the table 2 entry, and it is the
  weight of the *left* source.  It counts out of 128, not 255: an alpha
  of 64 is half and half.  128 or more is stored by the board as 255
  and means "left source only", so nothing is blended.  (Read the table
  back through `MDI_DIRECT_MAP` to see what was stored; `MDI_GET_CLUT`
  only returns the driver's copy of what was asked for.)  The exact
  scale between 0 and 127 was judged by eye, not measured.
* Entries that send both sources through the same table (0x56, 0xa6)
  did not blend as hoped: pixels using them came out unsmoothed.  The
  likely reason is one look-up per table per pixel; this was not
  confirmed.
* `MDI_SET_XLUT`'s `mask` is the bits to change.  The header says
  "preserve"; a mask of 0 changes nothing.
* `MDI_SET_CLUT` waits for vertical retrace, so calling it every frame
  caps the frame rate.  The table registers can be written directly
  through `MDI_DIRECT_MAP`, but doing so while the screen is being
  drawn puts lines of snow across the whole display.
* `MDI_SET_PIXELMODE` takes the mode by value, not a pointer to it.

## Console video modes

* `MDI_SET_RESOLUTION` only accepts pixel clocks of 189, 135, 117, 108,
  81, 64 and 54 MHz, so 640x400 is out; 1280x400 at 54 MHz with a
  1716-pixel line gives exactly the VGA text mode's sync rates
  (31.47 kHz, 70 Hz), with a narrow blank band at each side.  A mode
  at 32.5 kHz / 72 Hz was refused by an LCD monitor; 1280x480 at
  32.5 kHz / 62 Hz was accepted.
* The driver refuses to change resolution while the framebuffer is
  mapped, SX views included.
* The vertical retrace interrupt (`FBIOVERTICAL`) comes at the start of
  the sync pulse.
* Stores to the framebuffer are slower in 32-bit mode than in 8-bit
  mode: the same console picture took 13.4 ms against 7.7 ms.

## Things that looked like bugs and weren't

* Bands across the picture with scan lines on an LCD.  The monitor
  used (Sun's 22-inch, 1680x1050 native) stretches the 1024 lines X
  sends by about 2.5%, so roughly every 39th line is spread over an
  extra panel row, and a fine pattern of lit and black lines slips by
  one row each time: about 18 bands down a 720-line window.  Neither
  console mode is a whole fraction of 1050 either.  Dragging the
  window shows it: the bands stay on the glass.
* A blank screen for a quarter of a minute at startup with
  `aspect_ratio_correct` on.  Chocolate Doom's stretching scalers
  build blending tables first, and on this CPU that takes about 15
  seconds.  (`-timedemo` starts its clock before then, so it also
  makes the frame rate look a third lower than it is.)
* A white screen for several seconds when console mode starts: colour
  0 is white in the console's own colour table, and the game doesn't
  load its palette until the first frame.

## cgsix (GX)

* `FBIOGTYPE` says the board is a cgfour (type 8), which it can stand
  in for; `FBIOGATTR`'s `real_type` says what it is (12).
* The framebuffer is at mmap offset `CG6_VADDR_COLOR`, one byte per
  pixel, and under X an 8-bit window's pixels are there as they are.
* Stores cost about 100 ns a byte on a SPARCstation 10, the same by
  `memcpy` or 8 bytes at a time; reads are nearly four times slower.
* The accelerator registers are at mmap offset `CG6_VADDR_FBC`, and
  the driver keeps a separate set for each process that maps them,
  switched in when the process touches them: a program can use the
  accelerator beside the X server without either seeing the other's
  settings.  A fresh set reads as all zeroes.
* A screen-to-screen copy: set the mode (`0x0022b280`: blit with
  source, 8-bit, render, buffer 0), clip to the screen, raster op
  `0xe880cccc`, masks all ones; write the source corners to x0,y0 and
  x1,y1 and the destination's to x2,y2 and x3,y3; read the blit
  register, again while the answer is negative with bit 29 set.  Busy
  is bit 28 of the status register.  640x1 takes 17 microseconds,
  960x2 46.

## Being kept from running

Timing each line of a test pattern against the beam shows when the
program wasn't running: on the calibration screen it is a blip once a
second.  On an otherwise idle Solaris 9 machine with 320 MB the
program is held up for 6 to 7 ms once a second, and for 30 to 70 ms
every 30 seconds.

That is the kernel's `fsflush`, as near as can be told without root:

* `sysdef` gives its settings: it runs every second (`FSFLUSHR` 1) and
  gets round all of memory every 30 (`NAUTOUP` 30).  So each second it
  looks over a thirtieth of memory, 2700 pages here, which at 6 ms is
  about 2 microseconds a page; and every 30 seconds it also writes
  out what has changed in the file system.
* A program that spins on `gethrtime()` loses the CPU within a
  millisecond of the same point in every second, the clock tick that
  starts a new second.  Nothing else on the machine keeps time like
  that.
* When a hold-up lasted more than 20 ms, `fsflush` was the process
  whose CPU time had gone up.
* `ps` shows `fsflush` with only 16 seconds of CPU time after 12 hours,
  which looks like an alibi and isn't.  CPU time is counted by looking
  at what is running at each clock tick, 10 ms apart; `fsflush` starts
  on a tick and is finished 6 ms later, before the next one looks.

The hold-up grows with memory and shrinks as `autoup` grows.  With
`set autoup=240` in `/etc/system` (an eighth of the work each second,
at the price of changed file data waiting up to four minutes to be
written) the once-a-second hold-up went, and so did the blip on the
calibration screen.  What was left in 20 seconds of spinning: a dozen
hold-ups of 2 to 3 ms, two of 6 to 7, one of 18 charged to `fsflush`
and one of 30 charged to the SNMP agent `mibiisa`.  The calibrated
offset also moved, from about -7 to -17, steady from -15 to -18; why
is not known.

The 100 Hz clock interrupt, with whatever threads it wakes, takes
another 220 to 790 microseconds every 10 ms.  With `autoup` at 30 one
refresh a second is therefore beyond saving; and the retrace tracking has to
disbelieve the late wake-ups that follow, or one long hold-up leaves
it milliseconds out.
