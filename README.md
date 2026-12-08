# Chocolate Doom for SPARC Solaris

[Chocolate Doom](https://www.chocolate-doom.org/) 2.2.1 on sun4m SPARC
machines under Solaris 9, with sound effects and OPL music, in a
window under X or full screen on the bare console, drawing straight
to a cgfourteen (with the SX accelerator) or a cgsix (GX).

The machines it was made on: a SPARCstation 20 (SM71, 75 MHz
SuperSPARC II, 8 MB VSIMM) and a SPARCstation 10 (50 MHz SuperSPARC,
cgsix).

## Status

The code on `main` runs on the machine, under X (in a window and full
screen) and on the console, in every picture mode below.  Tear
avoidance has been calibrated and judged by eye on the console; under
X it has been run and timed, but nobody has yet watched it for
tearing, and it uses the offset found on the console.  The first commit
in the history is the port before the drawing code was reorganised,
should anything need comparing with it.

A cgsix (GX) is drawn on directly too: the CPU stores one screen row
of each game row and the board's accelerator copies it to the rest.
That has been run on a SPARCstation 10 (50 MHz SuperSPARC), under X in
windows of two and three times the size and on the console.  It has no
hardware effects; row skipping, interlace and terminal mode work.  On any
other framebuffer the game should run under X as ordinary Chocolate
Doom does.

## What is gained

**Over Chocolate Doom 2.2.1**, built for the same machine with nothing
changed:

* It is faster with the same sound and music, and more so the larger
  the picture: 37 frames a second against 22 in a 640x400 window, 26
  against 8 at 1280x800 (the tables are under [Speed](#speed)).
* It runs without X, full screen on the console.
* The picture can be smoothed by the display board itself, or shown
  as a green, amber or white terminal.
* Screen updates can be timed against the monitor's beam so that they
  don't tear.
* The 4:3 picture starts at once instead of after a quarter of a
  minute, and sound effects no longer break up or hold the game up
  for a moment the first time each one is played.

**Over the 1994 Sun ports** (`sundgadoom` and `sunxdoom`, id Software's
own, v1.8):

* It has music.  The 1994 ports have sound effects only.
* With the music playing it is level with `sundgadoom` in small
  windows (47 against 48 at 320x200, 37 against 36 at 640x400) and
  faster in large ones: 33 against 27 at 960x600, 26 against 21 at
  1280x800.  With music off, so that the two are doing the same work,
  it is ahead at every size.  `sunxdoom`, which draws through X,
  managed 24 at 640x400.
* It runs with the X server at 8 or 24 bits; `sundgadoom` needs 8.
* It is Chocolate Doom underneath, so it plays what that plays (Doom
  II, Final Doom, Freedoom) and behaves as the DOS game did.  Only
  `doom.wad` and Freedoom: Phase 2 have been run here.

How it was done is under
[How the speed was got](#how-the-speed-was-got).

## What it does

Where the picture goes:

* **Direct framebuffer output under X.**  The picture is written
  straight into the cgfourteen, skipping the X server, at 2, 3 or 4
  times its size, in a window or full screen.  The SX accelerator does
  the copying, and rows that haven't changed are left alone.
* **Square pixels or 4:3.**  With Chocolate Doom's
  `aspect_ratio_correct` the picture is stretched a fifth taller
  (640x480, 960x720, 1280x960), the shape Doom was drawn for, and is
  still drawn directly.
* **Windows that behave.**  The window is nudged sideways onto an
  8-pixel boundary, where the copy is fastest.  Windows partly off the
  screen are clipped; obscured ones fall back to ordinary SDL.  It
  works with the X server at 8 or 24 bits.
* **Console mode, no X needed.**  The cgfourteen is switched to a
  1280x400 mode with the VGA text mode's timing, which the picture
  fills, or to 1280x480 with the picture stretched to fill that.  A
  cgsix can't change its mode, so there the picture is drawn at three
  times its size in the middle of the screen.  The game reads the
  keyboard and mouse directly, and everything is put back on exit.

How it looks:

* **Hardware smoothing.**  In 32-bit mode the cgfourteen can blend two
  sources per pixel on the way to the monitor.  Smoothing blends the
  picture with a copy of itself moved half a game pixel.  Where a
  game pixel is 4 screen pixels wide and at least 2 tall (the console,
  and 4x under X) the upper screen rows are blended with the row above
  and the lower ones sideways, the right half of each pixel with the
  pixel to its right.  It costs the time to store the picture twice
  (30 against 43 frames a second on the console, same demo).  Fast
  smoothing (`-vsmooth`) leaves out the sideways blend and stores half
  as much of the second copy: 34 frames a second.
* **Interlace.**  Alternate frames write alternate rows, which is
  quicker when the picture is large.
* **Terminal mode.**  The picture as a green, amber or white screen
  terminal might show it: brightness in the phosphor's colour running
  to white, and black scan lines, which can be turned off.
* **Tear avoidance** by timing each screen update against the beam,
  with a calibration screen for finding where the beam is.

Sound:

* **Sound effects and OPL music**, as in Chocolate Doom.
* **A leaner sound mixer**, and a deeper queue in SDL's Sun audio
  driver so that sound doesn't break up when the audio thread is held
  up.

And:

* **Settings in a file of its own**, `sparc.cfg`, with arguments to
  override the ones that change from run to run.
* **Quicker starts**: the tables Chocolate Doom builds for its
  stretched modes, a quarter of a minute's work on this machine, are
  not needed and not built.
* **A test that runs without the machine**: the real drawing code
  under emulation, against a model of the accelerator.

## Speed

All figures are frames per second from `-timedemo demo1` with the
registered `doom.wad` (v1.8), on the machine described above, in a
window under X.

### Against Chocolate Doom and the 1994 Sun port

| Window | Chocolate Doom 2.2.1 as first built | This port | This port, no music | `sundgadoom` (1994) |
|---|---|---|---|---|
| 320x200 | 35 | 47 | 51 | 48 |
| 640x400 | 22 | 37 | 41 | 36 |
| 960x600 | 13 | 33 | 36 | 27 |
| 1280x800 | 8 | 26 | 28 | 21 |

* *Chocolate Doom 2.2.1 as first built* is the first build that ran
  on the machine, before any of the work here, with sound and music.
* *This port* is with sound effects and music; the next column is
  with `-nomusic`.
* `sundgadoom` is id Software's own port for Sun's DGA, v1.8.  It has
  sound effects but no music, so the column that does the same work
  is "no music".  It needs the X server at 8 bits; its figures and
  this port's were taken in one session at 8 bits, and Chocolate
  Doom's at 24 bits, where this port came out the same to within a
  frame.  640x400 was run twice for each and agreed to a tenth of a
  frame; `sundgadoom` at 320x200 is from two later runs, the first
  having been disturbed (39).  The same archive's `sunxdoom`, which
  draws through X, managed 24 at 640x400 on 4 December 2026, on a
  busier machine.
* The machine was quiet for all of these: see the note under
  "Picture modes".

Freedoom: Phase 2 (`freedoom2.wad`, a free stand-in for Doom II) also
runs: its `demo1` plays at 26 in a 640x400 window with music.

### On a SPARCstation 10 with a cgsix

50 MHz SuperSPARC, 1152x900 at 8 bits, no sound hardware attached, so
these are without sound.  With no display at all the same demo runs at
28, which is as fast as this CPU can play it.

| Window | Chocolate Doom 2.2.1 as first built | This port, through SDL | Direct, CPU only | Direct, with GX |
|---|---|---|---|---|
| 320x200 | 23 | 24 | 27 | |
| 640x400 | 13 | 14 | 16 | 19-20 |
| 960x600 | 8 | 7 | 10 | 15 |
| 960x600, interlace | | | 14 | 16 |
| Console (960x600) | | | | 17.5 |

The cgsix takes about 100 ns for every byte the CPU stores in it
(24 ms for a 640x400 picture); its accelerator copies a row already
on the screen in about a quarter of that.

### Picture modes

With sound and music, X at 24 bits, from `-timedemo demo3`.  The same
run repeated comes out a frame or two either way (plain on the
console gave 43 and 44, in a window 40 twice).  The machine was
quiet: `autoup` at 240 (see "Setting up tear avoidance") and no
card-reader polling script, which between them had been costing a
tenth or more.

| Where | Picture | Frames per second |
|---|---|---|
| X, 640x400 window | plain | 40 |
| X, 640x400 window | smoothing | 31 |
| X, 640x400 window | terminal | 39 |
| X, 640x400 window | plain, tear avoidance | 37 |
| X, 640x480 window (4:3) | plain | 39 |
| X, 640x480 window (4:3) | smoothing | 31 |
| X, full screen | plain | 30 |
| X, full screen | plain, interlace | 37 |
| X, full screen | smoothing | 22 |
| X, full screen | fast smoothing | 26 |
| X, full screen | smoothing, interlace | 24 |
| X, full screen | plain, tear avoidance | 26 |
| X, full screen 4:3 | plain | 28 |
| X, full screen 4:3 | plain, interlace | 35 |
| X, full screen 4:3 | smoothing | 20 |
| X, full screen 4:3 | fast smoothing | 24 |
| X, full screen 4:3 | terminal | 35 |
| Console, 400 lines | plain | 43 |
| Console, 400 lines | plain, interlace | 45 |
| Console, 400 lines | smoothing | 30 |
| Console, 400 lines | fast smoothing | 34 |
| Console, 400 lines | terminal | 43 |
| Console, 400 lines | plain, tear avoidance | 37 |
| Console, 480 lines | plain | 43 |
| Console, 480 lines | smoothing | 28 |

Full screen, smoothing is the kind that blends both ways (a game
pixel is 4 screen pixels across there), which is why it costs more
than in a window, and why the fast kind exists.

Through SDL instead of the direct path (`sparc_direct 0`), a 640x400
window manages 25.  That figure, and the "through SDL" column for
the cgsix above, were taken with a quicker 2x scaler patched into
Chocolate Doom's `i_scale.c`.  The patch has since been dropped to
keep the changes to Chocolate Doom small; without a display the
same demo then took about 12% longer at 640x400.

## How the speed was got

Chocolate Doom as first built spent most of its time not in the game
but in getting the picture to the glass and the sound to the speaker.
The game itself is hardly touched.  In the order of what each was
worth:

**Skipping the X server.**  Chocolate Doom enlarges the picture into a
buffer and SDL hands that to the X server, which copies it into the
framebuffer: every pixel is moved three times.  Under Xsun at 24 bits
an 8-bit window's pixels are simply the blue bytes of the 32-bit
framebuffer, and the board's look-up tables turn them into colours.
So the port asks X where its window is, maps the framebuffer and
writes the blue plane itself.  X still owns the window, the palette
and the input.  If the window is covered the port goes back to SDL
until it is clear again.

**Having SX do the copying.**  The cgfourteen's memory is slow to
store to from the CPU, and an enlarged picture is mostly repetition:
at four times the size every game row is the same 1280 bytes four
times over.  The SX accelerator can load 128 bytes of ordinary memory
into its registers and store them anywhere in the framebuffer, and
once a row is loaded each further store of it is close to free.  The
CPU therefore enlarges each game row sideways once, into a staging
row in ordinary memory, and SX loads that and stores it to each of
the screen rows.  At four times the size SX does the sideways
enlarging as well, in its registers.  Three things had to be found
out on the way: memory SX reads must be marked uncached, one
instruction must not cross a page, and the CPU stalls if it touches
the framebuffer while SX is busy, so the few bytes at the ragged ends
of a row are collected and written afterwards.

**Not drawing what hasn't changed.**  Each game row is compared with
the same row of the frame before, and left alone if it is the same.
The status bar and much of a still scene cost nothing.

**Alignment.**  SX is quickest loading from and storing to multiples
of 8 bytes, so under X the window is moved sideways by up to 7 pixels
onto such a boundary.  That alone made the copy about a third faster.

**Interlace.**  Writing alternate screen rows on alternate frames
halves the stores, which matters most full screen: 37 frames a second
against 30.

**Smoothing for the price of a copy.**  Smoothing is not computed.
The cgfourteen has a blender in its output stage: a fourth byte in
each pixel says which two of the other bytes to look up, in which
colour tables, and the two results are mixed on their way to the
monitor.  The port marks the picture's pixels once, and after that
all it does is keep a second copy of the picture in the green bytes,
moved half a pixel; the board averages the two in true colour.  The
storing of that second copy is the whole cost, and fast smoothing
halves it.  Terminal mode costs nothing: it is a
different palette, and its black scan lines are rows that are never
stored at all.

**Not building tables nobody uses.**  Chocolate Doom's 4:3 modes blend
neighbouring rows through tables that take this CPU 15 seconds to
make.  The direct path stretches by repeating rows, and the tables
are not made.

**The console.**  With no X server there is nothing to share the
machine with.  The board is put in an 8-bit mode where stores are
nearly twice as fast as in the 32-bit mode X uses (7.7 ms a picture
against 13.4), and into a 1280x400 resolution that the picture fills
exactly, so that no row is stored more than twice.  The effects need
the 32-bit mode and switch to it.

**The cgsix.**  The same idea with a different accelerator: the CPU
stores one screen row of each game row and GX copies it, screen to
screen, to the rows below in a quarter of the time.

**Sound.**  Sound runs on a second thread, but the machine has one
CPU, so every millisecond of mixing comes out of the frame rate.
SDL_mixer mixed the effects in three passes over each sound, one of
them a stereo positioning routine that converted every sample to
floating point and back and took a tenth of the machine.  The port
mixes them itself in one pass of integer arithmetic, straight into
the output buffer after the music.
SDL's Sun audio driver keeps two fragments queued, not one, so
that a late audio thread no longer means a gap.  And every sound is
converted to the output format at start-up; before, each was
converted the first time it was heard, holding the game up for as
much as 18 ms.

**In the game.**  Nothing is changed.  The compiler is gcc 4.8.5 for the SuperSPARC, with `-O3 -funroll-loops`.

**Tear avoidance without the wait.**  Waiting for vertical retrace
before each frame cost a quarter of the frame rate.  The port
watches the retrace interrupt from a thread, so it knows where the
beam is at any moment, and holds a frame back only when the copy and
the beam would otherwise cross on the screen.

The measurements behind these are in `docs/hardware-notes.md`.

## Running it

    chocolate-doom -iwad doom.wad -gameversion 1.8

With `DISPLAY` set it opens an X window; without, or with `-console`,
it takes over the console.  You need your own WAD file.

The picture is plain by default: no effect, no interlace, no tear
avoidance.  The settings are kept in `sparc.cfg`, a file of the
port's own beside `chocolate-doom.cfg` (in `~/.chocolate-doom/`), one
`name value` to a line; the game writes one with everything as it
starts out if there is none.  `-sparcconfig <file>` reads another
file instead.  The ones you might change for a single run also have
arguments, which override the file and are not saved.

| In `sparc.cfg` | Argument | | Where |
|---|---|---|---|
| `sparc_effect` 0, 1, 2 | `-plain`, `-smooth`, `-vsmooth` | No effect, smoothing, or fast smoothing (up and down only).  2 is the same as 1 except where a pixel is 4 across and 2 or more down (the console, and full screen under X).  The last argument given counts. | console, X |
| `sparc_interlace` | `-interlace`, `-nointerlace` | Alternate frames write alternate screen rows.  Not with scan lines. | console, X |
| `sparc_terminal` 0, 1, 2, 3 | `-terminal [green\|amber\|white]`, `-noterminal` | Terminal mode, on a green (1), amber (2) or white (3) screen: brightness in the phosphor's colour running to white, black scan lines.  `-terminal` alone gives the file's colour, or green. | console, X |
| `sparc_scanlines` | `-scanlines`, `-noscanlines` | Terminal mode: black scan lines (default 1).  With them there is no smoothing or interlace; without, the picture is drawn as usual, only green. | console, X |
| `sparc_terminal_contrast` | | Terminal mode: how much the dark end is lifted, percent (default 300; 100 is none). | console, X |
| `sparc_terminal_bright` | | Terminal mode: the brightest green, percent (default 88). | console, X |
| `sparc_terminal_white` | | Terminal mode: the luminance at which white starts to come in, percent (default 70). | console, X |
| `sparc_vsync` | `-vsync`, `-novsync` | Tear avoidance. | console, X |
| `sparc_vsync_offset` | | Tear avoidance: correction to where the beam is taken to be, in scan lines (default 0). | console, X |
| `sparc_vsync_slack` | | Tear avoidance: allowance for the copy being held up, microseconds (default 300). | console, X |
| `sparc_console_lines` | | 400 (the default) or 480.  Either way the picture fills the screen; with 480 there are more lines and the picture is stretched a fifth taller to fill them, at some cost in speed. | console |
| `sparc_sx` | | Use the SX accelerator, or a cgsix's GX (default 1). | console, X |
| `sparc_snap` | | Move the window sideways onto an 8-pixel boundary, which makes the copy about a third faster (default 1). | X window |
| `sparc_direct` | | Draw straight to the framebuffer rather than through SDL (default 1).  Without it there are no effects, interlace or scan lines. | X |
| | `-vsynccal` | Find the vsync offset on a test pattern: a rectangle that is only lit while the offset shown beside it is right.  Left and right change it by one line, down and up by ten; Enter saves it, Escape leaves. | cgfourteen console |
| | `-console` | Use the console even if `DISPLAY` is set. | |

For example, to make smoothing the usual picture, put this in
`~/.chocolate-doom/sparc.cfg`:

    sparc_effect 1

or for an amber terminal without scan lines:

    sparc_terminal 2
    sparc_scanlines 0

Chocolate Doom's own `-fullscreen`, `-window`, `-1`/`-2`/`-3` and
`-geometry` apply under X only; the console is always full screen.

**The shape of the picture.**  Doom's 320x200 was drawn to fill a 4:3
screen.  Under X, Chocolate Doom's `aspect_ratio_correct 1` gives that
shape (640x480, 960x720, or 1280x960 full screen) and 0 gives square
pixels (640x400 and so on); both are drawn directly.  The stretched
sizes repeat some rows rather than blending them as Chocolate Doom
does elsewhere, which also spares the quarter of a minute its blending
tables take to make on this machine.  On the console the picture
always fills the screen, so its shape is the monitor's.

**Full screen under X.**  `-fullscreen` alone shows the picture at
whatever size `screen_width` and `screen_height` say, in the middle of
a black screen.  To fill a 1280x1024 screen, set the size to match:

    chocolate-doom -iwad doom.wad -gameversion 1.8 -fullscreen -geometry 1280x1024

which gives 1280x800 with square pixels, or 1280x960 if
`aspect_ratio_correct` is 1 in `chocolate-doom.cfg`.

Under X, smoothing needs the server running at 24 bits
(`-defdepth 24`) and the window fully visible.

Leave `screen_bpp` at 8 in `chocolate-doom.cfg`.  With 24 or 32 the
game can't draw directly; it falls back to SDL, converts every frame,
and is very slow.

### Setting up tear avoidance

Tear avoidance (`-vsync`, or `sparc_vsync 1`) has to know where the
monitor's beam is, and it works that out from the board's vertical
retrace interrupt.  How far the interrupt is from the top of the
picture is set by `sparc_vsync_offset`, in scan lines.  The default
is 0; on the machine the port was made on, calibration in the 400-line
console mode gave -17, steady from about -15 to -18.  To find it for
yours, on a cgfourteen:

1. Leave X, so that the console is free, and run

       chocolate-doom -iwad doom.wad -console -vsynccal

2. The screen shows a rectangle on the left and a number, the offset
   being tried, on the right.  The rectangle is drawn line by line in
   step with where the beam is taken to be, and rubbed out behind it.
   It is only lit, whole and steady, while the offset is right.

3. Left and right arrows change the offset by one line, down and up
   by ten.  Find the two offsets at which the rectangle stops being
   whole and settle half way between them.

4. Enter saves the number as `sparc_vsync_offset` in
   `sparc.cfg` and leaves; Escape leaves without saving.

Then play with `-vsync`.  If the calibration screen blips once a
second, that is Solaris holding the program up for 6 ms while it
looks through memory for file data to write out, and one frame a
second will tear in play too.  `set autoup=240` in `/etc/system` and
a reboot cured it here, at a price: see `docs/hardware-notes.md`,
"Being kept from running".  Anything else that takes the CPU for
milliseconds at a time shows the same way; a shell script polling a
card reader every two seconds made the screen flash at every offset.
The odd frame still tears.  If you see more than that, raise
`sparc_vsync_slack`, the allowance in microseconds for the copy being
held up, from 300 to 500 or so; a larger allowance holds more frames
back, so it costs a little speed.

The same offset is used under X.  The calibration screen needs the SX
accelerator, and there is none for the cgsix, which has no tear
avoidance.

If console mode is ever killed without cleaning up, `tools/fixconsole`
puts the resolution, pixel mode, colours and keyboard back, and clears
the screen.

## Building

The game is cross-compiled on Linux.

1. **A sysroot.**  Copy `/usr/include`, `/usr/lib`, `/usr/openwin` and
   `/usr/platform/sun4m/include` from your own Solaris 9 machine into a
   directory, keeping the paths.  These are Sun's files and are not in
   this repository.

2. **A cross toolchain**, binutils 2.30 and gcc 4.8.5, configured like
   this (gcc 4.8 needs an old C dialect to build with a modern
   compiler):

       binutils-2.30/configure --target=sparc-sun-solaris2.9 \
           --prefix=$TOOLCHAIN --with-sysroot=$SYSROOT \
           --disable-nls --disable-werror --disable-gdb

       gcc-4.8.5/configure --target=sparc-sun-solaris2.9 \
           --prefix=$TOOLCHAIN --with-sysroot=$SYSROOT \
           --enable-languages=c --with-gnu-as --with-gnu-ld \
           --with-cpu=supersparc --disable-nls --disable-libssp \
           --disable-libgomp --disable-libquadmath --disable-libmudflap \
           --disable-libatomic --disable-libitm --disable-libsanitizer \
           --disable-multilib --disable-bootstrap \
           CC="gcc -std=gnu89 -fpermissive" \
           CXX="g++ -std=gnu++98 -fpermissive"

3. **The game:**

       export PATH=$TOOLCHAIN/bin:$PATH SYSROOT=...
       ./build.sh all

   This fetches Chocolate Doom, SDL 1.2, SDL_mixer and SDL_net, applies
   the two patches, and builds everything statically under `work/`.  The
   script is the same commands that were used by hand, but it has not
   itself been run from start to finish.

## Layout

    patches/    changes to Chocolate Doom and SDL 1.2
    src/        files added to Chocolate Doom's src/
      i_sparc.h          the handful of calls i_video.c makes; sparc.cfg
      i_sparc_opt.h      settings: what they are, and the arguments
      i_sparc_sx.h       the SX accelerator
      i_sparc_draw.h     drawing the picture; effects, terminal mode
      i_sparc_vsync.h    tear avoidance
      i_cg14.h          X: finding the window in the framebuffer
      i_suncons.h       console: video mode, keyboard, mouse
      i_sparc_sound.h    the lean sound effect mixer
    test/       the drawing code run against a model of the hardware
    tools/      fixconsole, which puts a console right after a kill
    docs/       what was learned about the hardware

The changes to Chocolate Doom's own files are kept small, 76 lines
added in all: `i_video.c` calls ten functions from `i_sparc.h`, which
do nothing on any other machine, and leaves out the disk icon;
`i_sdlsound.c` calls six from `i_sparc_sound.h`; and `i_swap.h` has a
fix for big-endian machines.  SDL has two changes, both to its audio
(see "How the speed was got"); SDL_mixer and SDL_net are as released.

## Testing without the machine

    CC=sparc-sun-solaris2.9-gcc \
    SUN4M_INCLUDE=$SYSROOT/usr/platform/sun4m/include test/run.sh

builds the real drawing code with the real cross compiler and runs it
under `qemu-sparc` against a software model of SX and of the
cgfourteen's look-up tables.  It draws runs of frames in each
arrangement (console, window and full screen, every size and
alignment, clipped, interlaced, with each effect, with scan lines)
and compares every byte of every plane
with what should be there.

It checks the logic, not the hardware: the model only knows what
`docs/hardware-notes.md` says about SX.

## Licence

GNU General Public License version 2, as Chocolate Doom; see `COPYING`.
Doom's WAD files are not included.
