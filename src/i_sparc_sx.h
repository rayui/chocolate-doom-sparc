//
// SPARC port: the SX (SPAM) pixel accelerator.
//
// The SPARC's SX can move data between main memory and the VSIMM about
// three times faster than the CPU can store to it.  Instructions are
// issued by writing an instruction word to the "SX view" of the memory
// it refers to (an mmap of /dev/sx0 at the original virtual address),
// or to the instruction queue register for register-only operations.
// SX reads DRAM behind the CPU cache's back, so anything it is to load
// is first copied into a staging buffer that has been marked uncached.
//
// Things learned the hard way:
//  * a memory instruction's address is rounded down to 8 bytes, with
//    the low three bits carried in the instruction word itself;
//  * at most 32 registers per memory instruction, 16 per ALU one;
//  * a load of longs must come from a 4-byte boundary (from an odd
//    address it quietly loads the wrong bytes), and is much faster
//    from an 8-byte one;
//  * one instruction must not straddle two pages of DRAM;
//  * the CPU stalls if it touches the screen while SX is busy.
//
// sparc_sx 0 in the configuration file does without it.
//
// SPARC_SX_EMULATE: for the tests (test/blit_test.c), which run this
// code on another machine against a software model of SX.
//
// Included by i_sparc.h only.
//

#ifndef I_SPARC_SX_H
#define I_SPARC_SX_H

#define SPARC_SX_MEM(op, type, reg, cnt, off) \
    (0x80000000U | ((cnt) << 23) | ((op) << 19) | ((type) << 14) \
     | ((reg) << 7) | (off))

// Load bytes (one per register) or longs; store longs.  cnt is the
// number of registers less one.

#define SPARC_SX_LDB(reg, cnt) SPARC_SX_MEM(0xa, 0x00, reg, cnt, 0)
#define SPARC_SX_LD(reg, cnt)  SPARC_SX_MEM(0xa, 0x1b, reg, cnt, 0)
#define SPARC_SX_ST(reg, cnt)  SPARC_SX_MEM(0x0, 0x1b, reg, cnt, 0)

// d = sa << imm;  d = sa | sb.  Vectors of cnt + 1 registers.

#define SPARC_SX_SLLI(sa, imm, d, cnt) \
    (0xc0000000U | ((cnt) << 24) | (5 << 21) | ((sa) << 14) | ((d) << 7) \
     | (imm))
#define SPARC_SX_ORV(sa, sb, d, cnt) \
    (0xb0000000U | ((cnt) << 24) | (6 << 21) | ((sa) << 14) | ((d) << 7) \
     | (sb))

#define SPARC_SX_BUSY 0x8000

// Bytes per staged row: room for a row enlarged four times, plus slack
// for alignment, rounded up so that no row straddles two pages.

#define SPARC_SX_STAGEROW 2048
#define SPARC_SX_STAGEROWS (SCREENHEIGHT * 2)

#define SPARC_SX_VIEWS 4

#ifdef SPARC_SX_EMULATE
static byte *SPARC_SXEmuStage(size_t len);
static volatile struct sx_register_address *SPARC_SXEmuRegs(void);
static void SPARC_SXEmuMem(byte *addr, unsigned int insn);
static void SPARC_SXEmuOp(unsigned int insn);
#endif

static struct
{
    boolean tried;
    int fd;
    volatile struct sx_register_address *regs;   // NULL if unavailable
    byte *stage;            // uncached staging buffer
    byte *stage_view;       // SX view of it

    // SX views of other memory (planes of the framebuffer).

    struct
    {
        byte *cpu;
        size_t len;
        byte *view;
    } views[SPARC_SX_VIEWS];
} sparcsx;

// Open the accelerator.  Returns true if it can be used.

static boolean SPARC_SXInit(void)
{
    size_t stagelen = SPARC_SX_STAGEROW * SPARC_SX_STAGEROWS;
    sx_cachectrl_t cc;
    void *regs, *view;
    byte *stage;
    int fd;

    if (sparcsx.tried)
    {
        return sparcsx.regs != NULL;
    }

    sparcsx.tried = true;

    if (!SPARC_Settings()->sx)
    {
        return false;
    }

#ifdef SPARC_SX_EMULATE
    sparcsx.stage = SPARC_SXEmuStage(stagelen);
    sparcsx.stage_view = sparcsx.stage;
    sparcsx.regs = SPARC_SXEmuRegs();
    return true;
#endif

    fd = open("/dev/sx0", O_RDWR);

    if (fd < 0)
    {
        return false;
    }

    regs = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd,
                SX_REG_MAP);
    stage = memalign(4096, stagelen);

    if (regs == MAP_FAILED || stage == NULL)
    {
        close(fd);
        return false;
    }

    memset(stage, 0, stagelen);

    cc.sc_cmd = SX_PREP_FORSX;
    cc.sc_orig_vaddr = (uint_t) stage;
    cc.sc_len = stagelen;

    if (ioctl(fd, SX_CACHE_CTRL, &cc) < 0)
    {
        close(fd);
        return false;
    }

    view = mmap(0, stagelen, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd,
                (off_t) stage);

    if (view == MAP_FAILED)
    {
        close(fd);
        return false;
    }

    // The descriptor stays open: it is our SX context.

    sparcsx.fd = fd;
    sparcsx.stage = stage;
    sparcsx.stage_view = (byte *) view;
    sparcsx.regs = (volatile struct sx_register_address *) regs;

    printf("I_SPARC: using the SX accelerator.\n");

    return true;
}

// A memory instruction: load from or store to addr, in an SX view.

static inline void SPARC_SXMem(byte *addr, unsigned int insn)
{
#ifdef SPARC_SX_EMULATE
    SPARC_SXEmuMem(addr, insn);
#else
    *(volatile unsigned int *) ((unsigned long) addr & ~7UL)
        = insn | ((unsigned long) addr & 7);
#endif
}

// A register-only instruction.

static inline void SPARC_SXOp(unsigned int insn)
{
#ifdef SPARC_SX_EMULATE
    SPARC_SXEmuOp(insn);
#else
    sparcsx.regs->s_iq = insn;
#endif
}

static inline void SPARC_SXWait(void)
{
    while (sparcsx.regs->s_csr & SPARC_SX_BUSY)
    {
    }
}

// The SX view of len bytes of device memory that the CPU has mapped at
// cpu.  NULL if it can't be had.

static byte *SPARC_SXView(byte *cpu, size_t len)
{
    void *v;
    int i;

#ifdef SPARC_SX_EMULATE
    return sparcsx.regs != NULL ? cpu : NULL;
#endif

    for (i = 0; i < SPARC_SX_VIEWS; ++i)
    {
        if (sparcsx.views[i].cpu == cpu && sparcsx.views[i].len == len)
        {
            return sparcsx.views[i].view;
        }
    }

    for (i = 0; i < SPARC_SX_VIEWS; ++i)
    {
        if (sparcsx.views[i].cpu == NULL)
        {
            break;
        }
    }

    if (sparcsx.regs == NULL || cpu == NULL || i == SPARC_SX_VIEWS)
    {
        return NULL;
    }

    v = mmap(0, len, PROT_READ | PROT_WRITE, MAP_PRIVATE, sparcsx.fd,
             (off_t) cpu);

    if (v == MAP_FAILED)
    {
        return NULL;
    }

    sparcsx.views[i].cpu = cpu;
    sparcsx.views[i].len = len;
    sparcsx.views[i].view = (byte *) v;

    return (byte *) v;
}

// Let go of all views of device memory: the driver won't change
// resolution while the framebuffer is mapped, and that includes these.

static void SPARC_SXDropViews(void)
{
    int i;

    if (sparcsx.regs == NULL)
    {
        return;
    }

    SPARC_SXWait();

    for (i = 0; i < SPARC_SX_VIEWS; ++i)
    {
        if (sparcsx.views[i].cpu != NULL)
        {
            munmap((void *) sparcsx.views[i].view, sparcsx.views[i].len);
            sparcsx.views[i].cpu = NULL;
        }
    }
}

#endif /* #ifndef I_SPARC_SX_H */
