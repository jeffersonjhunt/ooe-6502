/*
 * ooap.h: the OO-AP's host interface, contract (a)
 * host contract 0.4, ooap commit 49970beae15289715542318380eb6c4b3d22e786
 * Made by ooap's tools/gen_host.py from contracts/host.toml; don't edit it, change the table.
 * The includer defines OOAP, the module's block ($F85000), before it uses a register's name.
 * OOAP_ID, OOAP_ID_V1 and OOAP_DEVICE are the machine's (oo-2's backplane.inc).
 */

#ifndef OOAP_H_
#define OOAP_H_

#define OOAP_HOST_MAJOR 0  /* the host contract's version */
#define OOAP_HOST_MINOR 4

/* The card's identity and sizes */
#ifndef OOAP_ID_V1
#define OOAP_ID_V1       0x51             /* the ID byte: module 5, revision 1 */
#endif
#ifndef OOAP_DEVICE
#define OOAP_DEVICE      0x0051           /* its DP_DEVICE, DP_VENDOR $4F4F's */
#endif
#define OOAP_MEMSIZE     16               /* its DP_MEMSIZE: 1 MB of vector memory, in 64 KB units (host 0.4) */
#define OOAP_SLOT        8                /* a vector memory slot, in bytes: the handles' allocation unit */
#define OOAP_TEXT_SIZE   32               /* TEXT's bytes */
#define OOAP_CONTROL_INIT  0x02             /* CONTROL after any reset: RUN, MBF rounding, SINGLE and IEN off */
#define OOAP_VREGS       16               /* the direct mode's vector registers, V0-V15 (host 0.4) */
#define OOAP_VREG_SIZE   64               /* a vector register's bytes */
#define OOAP_VL_INIT     16               /* VL after a reset of the direct mode's pointers */
#define OOAP_VL_MAX      64               /* VL's largest: 64 byte lanes */
#define OOAP_VREG_HANDLE  0xFFFF           /* the reserved handle a program's JOB step names the vector registers by */

/* The card's own registers, at OOAP + $00-$7F (the rest of it reads $FF) */
#define OOAP_VER         (OOAP + 0x01)    /* the hardware's revision (high nibble), the resident microcode's (low) */
#define OOAP_STATUS      (OOAP + 0x02)    /* BUSY DONE ERR IRQ JOBS IDLE HALTED UCODE (bit 7 first) */
#define OOAP_CONTROL     (OOAP + 0x03)    /* SINGLE IACK . ROUND IEN STEP RUN RESET (bit 7 first) */
#define OOAP_CMD         (OOAP + 0x04)    /* a scalar command; writing it starts it and sets BUSY */
#define OOAP_REGSEL      (OOAP + 0x05)    /* the destination (high nibble) and the source (low), R0-R7 */
#define OOAP_FMT         (OOAP + 0x06)    /* OPBUF's format */
#define OOAP_ERRCODE     (OOAP + 0x07)    /* INEXACT NOUCODE . BADOP OPERR DZ UNF OVF (bit 7 first) */
#define OOAP_OPBUF       (OOAP + 0x08)    /* 8 bytes: the operand and the result */
#define OOAP_PRECMD      (OOAP + 0x10)    /* a scalar command that a write to OPBUF's last byte starts; 0 none (host 0.4) */
#define OOAP_UPC         (OOAP + 0x1A)    /* 2 bytes: the microaddress now, 13 bits */
#define OOAP_UBRK        (OOAP + 0x1C)    /* 2 bytes: a microcode breakpoint, 13 bits, bit 15 enabling it */
#define OOAP_OVSTAT      (OOAP + 0x20)    /* OVINFO: bit 0, an overlay is loaded (host 0.3) */
#define OOAP_OVREV       (OOAP + 0x21)    /* the loaded overlay's revision */
#define OOAP_OVCALLS     (OOAP + 0x22)    /* 2 bytes: the call-table entries it uses */
#define OOAP_OVCRC       (OOAP + 0x24)    /* 4 bytes: its file's CRC-32, 0 for none */
#define OOAP_OVNAME      (OOAP + 0x28)    /* 8 bytes: its name, padded with spaces */
#define OOAP_DWIN        (OOAP + 0x30)    /* 16 bytes: the read window, a register from DRPTR on (host 0.4) */
#define OOAP_TEXT        (OOAP + 0x40)    /* 32 bytes: FTOA's result, NUL-terminated, and ATOF's input */
#define OOAP_DIN         (OOAP + 0x60)    /* 2 bytes: the input port, two bytes at DWPTR (or DSEEK) */
#define OOAP_DWPTR       (OOAP + 0x64)    /* 2 bytes: where DIN writes, the byte (low) and the register (high) */
#define OOAP_DRPTR       (OOAP + 0x66)    /* 2 bytes: where DWIN shows, the byte (low) and the register (high) */
#define OOAP_DOP         (OOAP + 0x68)    /* 4 bytes: one SIMD instruction, OOAP_DOP_*; writing +3 issues it */
#define OOAP_DRUN        (OOAP + 0x6C)    /* run prepared program 1-31 */
#define OOAP_DSTAT       (OOAP + 0x6D)    /* BUSY DONE ERR IRQ, the first exception's class (bit 7 first) */
#define OOAP_DERR        (OOAP + 0x6E)    /* the direct mode's status, as a REPLY's */
#define OOAP_VL          (OOAP + 0x6F)    /* the vector length in lanes, 1-64 */
#define OOAP_DSEEK       (OOAP + 0x70)    /* 5 bytes: a handle (2) and a byte offset (3) DIN writes at; handle 0 off */
#define OOAP_DELEM       (OOAP + 0x75)    /* 2 bytes: the first exception's lane or element, OOAP_JR_NONE if none */
#define OOAP_DPSTEP      (OOAP + 0x77)    /* the program's step that had it, OOAP_DP_NONE if none */
#define OOAP_DCTL        (OOAP + 0x78)    /* bit 0 IEN, the direct mode's interrupt; bit 6 IACK, a strobe */
#ifndef OOAP_ID
#define OOAP_ID          (OOAP + 0x7F)    /* the ID byte */
#endif

/* STATUS's bits */
#define OOAP_ST_BUSY     0x80             /* a scalar command runs */
#define OOAP_ST_DONE     0x40             /* the last scalar command finished */
#define OOAP_ST_ERR      0x20             /* it set an ERRCODE bit */
#define OOAP_ST_IRQ      0x10             /* a scalar command's DONE or ERR; with IEN, DP_ISR's OWN */
#define OOAP_ST_JOBS     0x08             /* a job runs */
#define OOAP_ST_IDLE     0x04             /* no job waits */
#define OOAP_ST_HALTED   0x02             /* halted: RUN clear, a step done, or UBRK hit */
#define OOAP_ST_UCODE    0x01             /* the resident microcode is up */

/* CONTROL's bits */
#define OOAP_CT_RESET    0x01             /* a strobe: the scalar unit, and the sequencer when no job runs */
#define OOAP_CT_RUN      0x02             /* 0 halts */
#define OOAP_CT_STEP     0x04             /* a strobe: one microcycle */
#define OOAP_CT_IEN      0x08             /* the scalar unit's DONE and ERR interrupt */
#define OOAP_CT_ROUND    0x10             /* 0 MBF, 1 nearest-even */
#define OOAP_CT_IACK     0x40             /* a strobe: clears STATUS's IRQ */
#define OOAP_CT_SINGLE   0x80             /* round every result to 24 bits */

/* ERRCODE's bits */
#define OOAP_EC_OVF      0x01             /* overflow: the result saturated */
#define OOAP_EC_UNF      0x02             /* underflow: the result flushed to 0 */
#define OOAP_EC_DZ       0x04             /* a divide by 0 */
#define OOAP_EC_OPERR    0x08             /* an operand out of the operation's domain */
#define OOAP_EC_BADOP    0x10             /* a command or format the card doesn't know */
#define OOAP_EC_NOUCODE  0x40             /* the command's routine isn't in the control store */
#define OOAP_EC_INEXACT  0x80             /* an MBF64 load lost bits */

/* UBRK's enable */
#define OOAP_UBRK_EN     0x8000           /* UBRK's bit 15: the breakpoint is on */

/* The direct mode's bits: DSTAT, DCTL, DOP (host 0.4) */
#define OOAP_DS_BUSY     0x80             /* an instruction or a program runs */
#define OOAP_DS_DONE     0x40             /* the last one finished */
#define OOAP_DS_ERR      0x20             /* it, or a refused write, set DERR */
#define OOAP_DS_IRQ      0x10             /* DONE or ERR; with DCTL's IEN, DP_ISR's OWN */
#define OOAP_DS_CLASS    0x0F             /* the first exception's class, an OOAP_EC_* bit of bits 3-0 */
#define OOAP_DC_IEN      0x01             /* DCTL: DONE and ERR interrupt */
#define OOAP_DC_IACK     0x40             /* DCTL: a strobe, clears DSTAT's IRQ */
#define OOAP_DP_NONE     0xFF             /* DPSTEP with no exception */
#define OOAP_DOP_OP      0                /* +0: the operation, OOAP_OP_* */
#define OOAP_DOP_MODE    1                /* +1: the lane width, OOAP_DM_* */
#define OOAP_DOP_REGS    2                /* +2: the destination (high nibble), the first source (low) */
#define OOAP_DOP_SRC2    3                /* +3: the second source (low nibble), or the constant; writing it issues */
#define OOAP_DOP_LEN     4                /* DOP's bytes, and a program step's instruction */
#define OOAP_DM_W8       0x00             /* +1 bits 1-0: 8-bit lanes */
#define OOAP_DM_W16      0x01             /* 16-bit lanes */
#define OOAP_DM_W32      0x02             /* 32-bit lanes */
#define OOAP_DM_SAT      0x04             /* +1 bit 2: saturate, not wrap */
#define OOAP_DM_UNSIGNED  0x08             /* +1 bit 3: the lanes are unsigned */
#define OOAP_DM_CONST    0x10             /* +1 bit 4: the second source is the constant in +3 */
#define OOAP_DM_FIXED    0x20             /* +1 bit 5: 32-bit lanes are FIXED, VMUL FixedMul */

/* Formats (FMT, VCONV's PARAM) */
#define OOAP_FMT_MBF40   0                /* 5 bytes: the 6502 Microsoft BASICs' float */
#define OOAP_FMT_IEEE32  1                /* 4 bytes: IEEE 754 binary32, little-endian */
#define OOAP_FMT_INT8    2                /* 1 byte, signed */
#define OOAP_FMT_INT16   3                /* 2 bytes, signed, little-endian */
#define OOAP_FMT_INT32   4                /* 4 bytes, signed, little-endian */
#define OOAP_FMT_FIXED   5                /* 4 bytes: 16.16 fixed point, little-endian */
#define OOAP_FMT_MBF32   6                /* 4 bytes: GW-BASIC's single */
#define OOAP_FMT_MBF64   7                /* 8 bytes: GW-BASIC's double */

/* Scalar commands (CMD) */
#define OOAP_C_NOP       0x00             /* nothing */
#define OOAP_C_FLD       0x01             /* R[d] = OPBUF, from FMT */
#define OOAP_C_FST       0x02             /* OPBUF = R[s], to FMT */
#define OOAP_C_FMOV      0x03             /* R[d] = src */
#define OOAP_C_FNEG      0x04             /* R[d] = -src */
#define OOAP_C_FABS      0x05             /* R[d] = |src| */
#define OOAP_C_FADD      0x08             /* R[d] = R[d] + src */
#define OOAP_C_FSUB      0x09             /* R[d] = R[d] - src */
#define OOAP_C_FMUL      0x0A             /* R[d] = R[d] * src */
#define OOAP_C_FDIV      0x0B             /* R[d] = R[d] / src */
#define OOAP_C_FCMP      0x0C             /* OPBUF[0] = OOAP_CMP_*: R[d] against src */
#define OOAP_C_FSQRT     0x0D             /* R[d] = sqrt(src) */
#define OOAP_C_FINT      0x10             /* R[d] = floor(src) */
#define OOAP_C_FTRUNC    0x11             /* R[d] = trunc(src) */
#define OOAP_C_FSIN      0x18             /* R[d] = sin(src) */
#define OOAP_C_FCOS      0x19             /* R[d] = cos(src) */
#define OOAP_C_FTAN      0x1A             /* R[d] = tan(src) */
#define OOAP_C_FATAN     0x1B             /* R[d] = atan(src) */
#define OOAP_C_FATAN2    0x1C             /* R[d] = atan2(R[d], src), R[d+1] = the magnitude */
#define OOAP_C_FEXP      0x1D             /* R[d] = e^src */
#define OOAP_C_FLN       0x1E             /* R[d] = ln(src) */
#define OOAP_C_FXMUL     0x20             /* OPBUF[0-3] = FixedMul(OPBUF[0-3], OPBUF[4-7]) */
#define OOAP_C_FXDIV     0x21             /* OPBUF[0-3] = FixedDiv(OPBUF[0-3], OPBUF[4-7]) */
#define OOAP_C_FXRECIP   0x22             /* OPBUF[0-3] = FixedRecip(OPBUF[0-3]) */
#define OOAP_C_FTOA      0x30             /* TEXT = R[s] as GW-BASIC's STR$ writes it */
#define OOAP_C_ATOF      0x31             /* R[d] = TEXT as GW-BASIC's VAL reads it */
#define OOAP_C_REG       0x40             /* CMD's bit 6: the source is R[s], not OPBUF */
#define OOAP_CMP_LT      0xFF             /* FCMP: R[d] < src */
#define OOAP_CMP_EQ      0x00             /* FCMP: equal */
#define OOAP_CMP_GT      0x01             /* FCMP: R[d] > src */

/* The class's commands (the device protocol's $20-$EF) */
#define OOAP_JOB         0x20             /* a vector job: OOAP_J_* */
#define OOAP_PROG_DEF    0x21             /* define a direct-mode program: OOAP_PD_* (host 0.4) */
#define OOAP_PROG_FREE   0x22             /* free one, or all: OOAP_PF_* (host 0.4) */
#define OOAP_UCLOAD      0x30             /* a microcode overlay: OOAP_U_*; a transfer opens */

/* JOB's arguments, its flags and its reply (host 0.4: LEN 44) */
#define OOAP_J_OP        0                /* the job operation, OOAP_OP_* */
#define OOAP_J_FLAGS     1                /* OOAP_JF_* */
#define OOAP_J_WIDTHS    2                /* the element widths: OOAP_JW_*, two bits each for A, B and D */
#define OOAP_J_FMT       3                /* the elements' format, OOAP_FMT_* */
#define OOAP_J_COUNT     4                /* 2 bytes: elements a row, 1-65,535 */
#define OOAP_J_ROWS      6                /* 2 bytes: rows, 0 or 1 for one */
#define OOAP_J_SCALAR    8                /* the scalar register used, R0-R7 */
#define OOAP_J_MODES     9                /* the addressing modes: OOAP_JM_*, two bits each for A, B and D */
#define OOAP_J_PARAM     10               /* 2 bytes: the operation's own */
#define OOAP_J_A         12               /* A's operand: OOAP_JO_* */
#define OOAP_J_B         22               /* B's operand */
#define OOAP_J_D         32               /* the result's operand */
#define OOAP_J_LEN       44               /* JOB's LEN; +42-43 reserved, 0 */
#define OOAP_JO_HANDLE   0                /* an operand's +0, 2 bytes: its handle, 0 for none */
#define OOAP_JO_OFF      2                /* +2, 3 bytes: its first element, in elements */
#define OOAP_JO_STRIDE   5                /* +5, 2 bytes: its stride in elements, signed */
#define OOAP_JO_PITCH    7                /* +7, 3 bytes: its row pitch in elements, signed */
#define OOAP_JO_LEN      10               /* an operand's bytes */
#define OOAP_JF_ACC      0x02             /* FLAGS: accumulate into the scalar register */
#define OOAP_JF_COMPLEX  0x04             /* FLAGS: re, im pairs */
#define OOAP_JF_SAT      0x08             /* FLAGS: integers saturate, not wrap */
#define OOAP_JF_UNSIGNED  0x10             /* FLAGS: the integer formats read unsigned */
#define OOAP_JW_A        0                /* WIDTHS' and MODES' shift for A's two bits */
#define OOAP_JW_B        2                /* for B's */
#define OOAP_JW_D        4                /* for D's */
#define OOAP_JW_SLOT     0                /* a width: a slot, 8 bytes */
#define OOAP_JW_4        1                /* 4 bytes */
#define OOAP_JW_2        2                /* 2 bytes */
#define OOAP_JW_1        3                /* 1 byte */
#define OOAP_JM_LINEAR   0                /* a mode: linear */
#define OOAP_JM_CIRCULAR  1                /* circular: the handle's whole length is the buffer */
#define OOAP_JM_BITREV   2                /* bit-reversed: PARAM's high byte the bits */
#define OOAP_JR_DONE     0                /* the REPLY's results: 2 bytes, the elements done */
#define OOAP_JR_FIRST    2                /* 2 bytes: the first exception's element, OOAP_JR_NONE if none */
#define OOAP_JR_LEN      4                /* the REPLY's results' length */
#define OOAP_JR_NONE     0xFFFF           /* JR_FIRST with no exception */

/* PROG_DEF's and PROG_FREE's arguments (host 0.4) */
#define OOAP_PD_PROG     0                /* the program, 1-31 */
#define OOAP_PD_IN       1                /* its input register, 0-15 */
#define OOAP_PD_OUT      2                /* its output register, 0-15, or OOAP_PD_NOOUT */
#define OOAP_PD_FLAGS    3                /* OOAP_PD_AUTO, OOAP_PD_APPEND; bits 2-7 reserved, 0 */
#define OOAP_PD_STEPS    4                /* the steps: each a tag byte, then a DOP or a JOB record */
#define OOAP_PD_NOOUT    0xFF             /* no output register */
#define OOAP_PD_AUTO     0x01             /* run when DIN has filled VL lanes of the input register */
#define OOAP_PD_APPEND   0x02             /* add these steps to the program already defined */
#define OOAP_PS_DOP      1                /* a step's tag: a DOP instruction follows (OOAP_DOP_LEN bytes) */
#define OOAP_PS_JOB      2                /* a step's tag: a JOB record follows (OOAP_J_LEN bytes) */
#define OOAP_PROG_MAX    31               /* the highest program number */
#define OOAP_PROG_STEPS  64               /* a program's most steps */
#define OOAP_PF_PROG     0                /* PROG_FREE's +0: the program, 0 for all */
#define OOAP_PF_FLAGS    1                /* +1: OOAP_PF_CLEAR; bits 1-7 reserved, 0 */
#define OOAP_PF_LEN      2                /* PROG_FREE's LEN */
#define OOAP_PF_CLEAR    0x01             /* clear the vector registers too and reset the direct mode (OODOS's AP_CLOSE) */

/* UCLOAD's arguments, its flag and its XFERDONE's reason */
#define OOAP_U_BANK      0                /* the overlay's bank: 1 (anything else is E_PARAM) */
#define OOAP_U_FLAGS     1                /* OOAP_U_EMPTY; bits 1-7 and +2-3 reserved and checked (host 0.3) */
#define OOAP_U_LENGTH    4                /* 4 bytes: the .MC image's length, OOAP_U_MIN-OOAP_U_MAX; 0 with EMPTY */
#define OOAP_U_LEN       8                /* UCLOAD's LEN */
#define OOAP_U_OVERLAY   1                /* the one overlay bank */
#define OOAP_U_EMPTY     0x01             /* U_FLAGS: empty bank 1 and OVINFO, and open no transfer */
#define OOAP_U_MIN       69               /* the shortest .MC an overlay can be */
#define OOAP_U_MAX       38400            /* the longest UCLOAD takes */
#define OOAP_UX_REASON   4                /* UCLOAD's XFERDONE: the reason, after the bytes moved, for E_DATA or E_UCNEED */
#define OOAP_UR_MAGIC    1                /* the reason: the magic */
#define OOAP_UR_VERSION  2                /* the format's version isn't 2 */
#define OOAP_UR_BANK     3                /* the bank isn't 1 */
#define OOAP_UR_LENGTHS  4                /* h, n, m, c or the length */
#define OOAP_UR_CRC      5                /* the CRC */
#define OOAP_UR_ENTRIES  6                /* a mapping entry */
#define OOAP_UR_NEEDS    7                /* a needs bit this firmware doesn't know (E_UCNEED) */
#define OOAP_UR_CALLS    8                /* more call-table entries than this firmware has (E_UCNEED) */
#define OOAP_OV_LOADED   0x01             /* OVSTAT's bit 0 */

/* Job operations (JOB's OP) and DOP's; $80-$BF are an overlay's */
#define OOAP_OP_VCOPY    0x01             /* D = A */
#define OOAP_OP_VFILL    0x02             /* D = R[s] */
#define OOAP_OP_VCONV    0x03             /* D = convert(A); PARAM the formats */
#define OOAP_OP_VLD      0x04             /* DOP only: a register from DSEEK's handle and offset */
#define OOAP_OP_VST      0x05             /* DOP only: a register to DSEEK's handle and offset */
#define OOAP_OP_VSHUF    0x06             /* DOP only: lanes reordered by the indices in a register */
#define OOAP_OP_VLUT     0x07             /* DOP only: each lane through a 16-entry table in a register */
#define OOAP_OP_VADD     0x10             /* D = A + B */
#define OOAP_OP_VSUB     0x11             /* D = A - B */
#define OOAP_OP_VMUL     0x12             /* D = A * B; FixedMul on FIXED */
#define OOAP_OP_VDIV     0x13             /* D = A / B; FixedDiv on FIXED */
#define OOAP_OP_VSCALE   0x14             /* D = R[s] * A */
#define OOAP_OP_SAXPY    0x15             /* D = R[s] * A + B */
#define OOAP_OP_VLERP    0x16             /* D = A + R[s] * (B - A) */
#define OOAP_OP_VCLAMP   0x17             /* D = clamp(A, R[s], R[s+1]) */
#define OOAP_OP_VFXRECIP  0x18             /* D = FixedRecip(A) */
#define OOAP_OP_VABS     0x19             /* D = |A| */
#define OOAP_OP_VNEG     0x1A             /* D = -A */
#define OOAP_OP_VMIN2    0x1B             /* D = min(A, B) */
#define OOAP_OP_VMAX2    0x1C             /* D = max(A, B) */
#define OOAP_OP_VAVG     0x1D             /* D = the average of A and B */
#define OOAP_OP_VSUM     0x20             /* R[s] = the sum of A */
#define OOAP_OP_VDOT     0x21             /* R[s] = the sum of A * B */
#define OOAP_OP_VMAX     0x22             /* R[s] = max of A, R[s+1] its index */
#define OOAP_OP_VMIN     0x23             /* R[s] = min of A, R[s+1] its index */
#define OOAP_OP_VGATHER  0x24             /* D = T[A], T at B */
#define OOAP_OP_VSCATTER  0x25             /* D[A] = B: indices at A, values at B */
#define OOAP_OP_VSCAN    0x26             /* D = the running sum of A */
#define OOAP_OP_VHIST    0x27             /* D[A] += 1, or += B with ACC */
#define OOAP_OP_VCMP     0x28             /* D = -1, 0 or 1 for A against B, or a mask by PARAM */
#define OOAP_OP_VSEL     0x29             /* D = A where the mask at B is set, else R[s] */
#define OOAP_OP_VCOMPRESS  0x2A             /* D = the A whose mask at B is set, in order; the count to R[s] */
#define OOAP_OP_VEXPAND  0x2B             /* VCOMPRESS's inverse */
#define OOAP_OP_VCOUNT   0x2C             /* R[s] = the set elements of the mask at A */
#define OOAP_OP_VSQRT    0x30             /* D = sqrt(A) */
#define OOAP_OP_VSIN     0x31             /* D = sin(A) */
#define OOAP_OP_VCOS     0x32             /* D = cos(A) */
#define OOAP_OP_VEXP     0x33             /* D = e^A */
#define OOAP_OP_VLN      0x34             /* D = ln(A) */
#define OOAP_OP_VATAN2   0x35             /* D = atan2(A, B) and the magnitude */
#define OOAP_OP_VSHL     0x38             /* D = A shifted left, by PARAM or by B */
#define OOAP_OP_VSAR     0x39             /* D = A shifted right, arithmetic */
#define OOAP_OP_VSHR     0x3A             /* D = A shifted right, logical */
#define OOAP_OP_VAND     0x3B             /* D = A AND B */
#define OOAP_OP_VOR      0x3C             /* D = A OR B */
#define OOAP_OP_VXOR     0x3D             /* D = A XOR B */
#define OOAP_OP_VPOLY    0x40             /* D = a polynomial of A, coefficients at B, degree PARAM */
#define OOAP_OP_VRAMP    0x41             /* D = R[s] + i * R[s+1] */
#define OOAP_OP_VFIR     0x42             /* D = A filtered by PARAM taps at B */
#define OOAP_OP_VBIQUAD  0x43             /* D = A through a biquad: 5 coefficients at B */
#define OOAP_OP_VCROSS   0x44             /* D = the sign of A's and B's (x, y) pairs' cross product */
#define OOAP_OP_VRAND    0x45             /* D = xorshift random numbers, seeded from R[s] */
#define OOAP_OP_MATMUL   0x50             /* D = A * B, row-major matrices: ROWS, PARAM, COUNT */
#define OOAP_OP_MAT4     0x51             /* D = the 4x4 matrix at B times each 4-vector of A */
#define OOAP_OP_VSORT    0x52             /* D = A's indices in the order of their keys, stable (later) */
#define OOAP_OP_FFTPASS  0x60             /* one radix-2 pass, twiddles at B, the pass PARAM */
#define OOAP_OP_BITREV   0x61             /* the FFT's bit-reversed reorder */
#define OOAP_OP_FTOA     0x70             /* R[s] to text at D */
#define OOAP_OP_ATOF     0x71             /* text at A to R[s] */
#define OOAP_OP_SYNC     0x7F             /* nothing: a marker in the ring */
#define OOAP_OP_OVERLAY  0x80             /* the first overlay operation */
#define OOAP_OP_OVERLAY_END  0xBF             /* the last */

/* The class's errors (a REPLY's status, $40-$7F) */
#define OOAP_E_OVF       0x40             /* a job's first exception: overflow */
#define OOAP_E_UNF       0x41             /* underflow */
#define OOAP_E_DZ        0x42             /* a divide by 0 */
#define OOAP_E_OPERR     0x43             /* an operand out of the operation's domain */
#define OOAP_E_BADJOB    0x44             /* an operation the card doesn't know, or bad arguments for it */
#define OOAP_E_NOUCODE   0x45             /* the operation's routine isn't in the control store */
#define OOAP_E_UCNEED    0x46             /* UCLOAD: the overlay is good, but needs a newer firmware (host 0.3) */

/* DP_FEATURES's byte 2, the class's */
#define OOAP_F_JOBS      0x01             /* JOB works */
#define OOAP_F_OVERLAYS  0x02             /* UCLOAD works */
#define OOAP_F_DOUBLE    0x04             /* reserved: doubles in full; 0 in v1 */

/* SELFTEST's class bits (PROPOSED) */
#define OOAP_T_VMEM      0x01             /* vector memory, its contents kept */
#define OOAP_T_CSTORE    0x02             /* the control store's and the mapping RAM's CRC */
#define OOAP_T_SLICES    0x04             /* the slices */
#define OOAP_T_CROM      0x08             /* the constant ROM's CRC */

/* The mapping RAM's index */
#define OOAP_MAP_JOB     0x100            /* job operation n's entry is MAP_JOB + n; scalar command n's is n */

#endif /* OOAP_H_ */
