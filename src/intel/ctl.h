/* the page both processes share. Big-endian: it is ordinary memory for the PowerPC side. */
#define CTL_ADDR 0x5d800000u
#define CTL_SIZE 0x40000u         /* one page per Mac OS 9 processor thread: 0 Mac OS 9 itself, others preemptive (MP) tasks */
#define CTL_SLOTS 16
#define CTL_NOW (CTL_ADDR + 0x10000)    /* a bit per page: TruBlueEnvironment wants it write-protected */
#define CTL_MAPPED (CTL_ADDR + 0x30000) /* a byte per MB: the engine has some of it mapped */
#define ROM_BASE 0xff800000u        /* where the ROM is in the PowerPC process (0xffc00000 on 10.4: not available there) */
#define C_SEME 0x04     /* semaphore names in the PowerPC task: wakes the engine */
#define C_SEMP 0x08     /* wakes the PowerPC thread */
#define C_REQ 0x0c      /* what the PowerPC thread should do: 1 call, 2 exception, 3 return */
#define C_FN 0x10
#define C_STATE 0x14    /* 0 idle, 1 request posted, 2 answered, 3 thread gone: for the short spin before the semaphores */
#define C_TWI 0x18      /* trap table */
#define C_DESC 0x1c     /* exception data area (bbDescAddr) */
#define C_TASKENV 0x20
#define C_NOTIFY 0x24   /* Mac OS X wants an interrupt: set by any PowerPC thread, polled by the engine */
#define C_EXC 0x28      /* type, code, subcode, dar, dsisr, vector */
#define C_WAITE 0x40    /* that side sleeps on its semaphore */
#define C_WAITP 0x44
#define C_SEMM 0x48     /* page 0: the engine makes a processor for page C_NEW */
#define C_NEW 0x4c
#define C_R 0x100       /* r0-r31 */
#define C_F 0x180       /* f0-f31 */
#define C_PC 0x280      /* pc lr ctr cr xer msr fpscr */
#define C_TS 0x300      /* ppc_thread_state for exceptions: srr0 srr1 r0-r31 cr xer lr ctr mq vrsave */
#define C_SEMV 0x50     /* page 0: the engine forgets its mapping of C_VA (C_VN bytes); then signals C_SEMW */
#define C_SEMW 0x54
#define C_VA 0x58
#define C_VN 0x5c
#define C_VOP 0x60      /* 0: that; 1: which part of a picture at C_VA (C_VN bytes per row, C_VW bytes wide, C_VH rows) has changed since the last time: C_VR, x0 y0 x1 y1 */
#define C_VW 0x64
#define C_VH 0x68
#define C_VR 0x6c
#define C_VX 0x7c      /* first byte and row to look at */
#define C_VY 0x80
#define C_VRW 0x84     /* and how many */
#define C_VRH 0x88
