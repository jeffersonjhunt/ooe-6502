; ooap.inc: the OO-AP's host interface, contract (a)
; host contract 0.4, ooap commit 49970beae15289715542318380eb6c4b3d22e786
; Made by ooap's tools/gen_host.py from contracts/host.toml; don't edit it, change the table.
; The includer defines OOAP, the module's block ($F85000), before it uses a register's name.
; OOAP_ID, OOAP_ID_V1 and OOAP_DEVICE are the machine's (oo-2's backplane.inc).

.ifndef OOAP_INC_
OOAP_INC_ = 1

OOAP_HOST_MAJOR         = 0                     ; the host contract's version
OOAP_HOST_MINOR         = 4

; The card's identity and sizes
; OOAP_ID_V1 = $51: the machine's name, defined by oo-2's backplane.inc
; OOAP_DEVICE = $0051: the machine's name, defined by oo-2's backplane.inc
OOAP_MEMSIZE            = 16                    ; its DP_MEMSIZE: 1 MB of vector memory, in 64 KB units (host 0.4)
OOAP_SLOT               = 8                     ; a vector memory slot, in bytes: the handles' allocation unit
OOAP_TEXT_SIZE          = 32                    ; TEXT's bytes
OOAP_CONTROL_INIT       = $02                   ; CONTROL after any reset: RUN, MBF rounding, SINGLE and IEN off
OOAP_VREGS              = 16                    ; the direct mode's vector registers, V0-V15 (host 0.4)
OOAP_VREG_SIZE          = 64                    ; a vector register's bytes
OOAP_VL_INIT            = 16                    ; VL after a reset of the direct mode's pointers
OOAP_VL_MAX             = 64                    ; VL's largest: 64 byte lanes
OOAP_VREG_HANDLE        = $FFFF                 ; the reserved handle a program's JOB step names the vector registers by

; The card's own registers, at OOAP + $00-$7F (the rest of it reads $FF)
OOAP_VER                = OOAP + $01            ; the hardware's revision (high nibble), the resident microcode's (low)
OOAP_STATUS             = OOAP + $02            ; BUSY DONE ERR IRQ JOBS IDLE HALTED UCODE (bit 7 first)
OOAP_CONTROL            = OOAP + $03            ; SINGLE IACK . ROUND IEN STEP RUN RESET (bit 7 first)
OOAP_CMD                = OOAP + $04            ; a scalar command; writing it starts it and sets BUSY
OOAP_REGSEL             = OOAP + $05            ; the destination (high nibble) and the source (low), R0-R7
OOAP_FMT                = OOAP + $06            ; OPBUF's format
OOAP_ERRCODE            = OOAP + $07            ; INEXACT NOUCODE . BADOP OPERR DZ UNF OVF (bit 7 first)
OOAP_OPBUF              = OOAP + $08            ; 8 bytes: the operand and the result
OOAP_PRECMD             = OOAP + $10            ; a scalar command that a write to OPBUF's last byte starts; 0 none (host 0.4)
OOAP_UPC                = OOAP + $1A            ; 2 bytes: the microaddress now, 13 bits
OOAP_UBRK               = OOAP + $1C            ; 2 bytes: a microcode breakpoint, 13 bits, bit 15 enabling it
OOAP_OVSTAT             = OOAP + $20            ; OVINFO: bit 0, an overlay is loaded (host 0.3)
OOAP_OVREV              = OOAP + $21            ; the loaded overlay's revision
OOAP_OVCALLS            = OOAP + $22            ; 2 bytes: the call-table entries it uses
OOAP_OVCRC              = OOAP + $24            ; 4 bytes: its file's CRC-32, 0 for none
OOAP_OVNAME             = OOAP + $28            ; 8 bytes: its name, padded with spaces
OOAP_DWIN               = OOAP + $30            ; 16 bytes: the read window, a register from DRPTR on (host 0.4)
OOAP_TEXT               = OOAP + $40            ; 32 bytes: FTOA's result, NUL-terminated, and ATOF's input
OOAP_DIN                = OOAP + $60            ; 2 bytes: the input port, two bytes at DWPTR (or DSEEK)
OOAP_DWPTR              = OOAP + $64            ; 2 bytes: where DIN writes, the byte (low) and the register (high)
OOAP_DRPTR              = OOAP + $66            ; 2 bytes: where DWIN shows, the byte (low) and the register (high)
OOAP_DOP                = OOAP + $68            ; 4 bytes: one SIMD instruction, OOAP_DOP_*; writing +3 issues it
OOAP_DRUN               = OOAP + $6C            ; run prepared program 1-31
OOAP_DSTAT              = OOAP + $6D            ; BUSY DONE ERR IRQ, the first exception's class (bit 7 first)
OOAP_DERR               = OOAP + $6E            ; the direct mode's status, as a REPLY's
OOAP_VL                 = OOAP + $6F            ; the vector length in lanes, 1-64
OOAP_DSEEK              = OOAP + $70            ; 5 bytes: a handle (2) and a byte offset (3) DIN writes at; handle 0 off
OOAP_DELEM              = OOAP + $75            ; 2 bytes: the first exception's lane or element, OOAP_JR_NONE if none
OOAP_DPSTEP             = OOAP + $77            ; the program's step that had it, OOAP_DP_NONE if none
OOAP_DCTL               = OOAP + $78            ; bit 0 IEN, the direct mode's interrupt; bit 6 IACK, a strobe
; OOAP_ID = OOAP + $7F: the machine's name, defined by oo-2's backplane.inc

; STATUS's bits
OOAP_ST_BUSY            = $80                   ; a scalar command runs
OOAP_ST_DONE            = $40                   ; the last scalar command finished
OOAP_ST_ERR             = $20                   ; it set an ERRCODE bit
OOAP_ST_IRQ             = $10                   ; a scalar command's DONE or ERR; with IEN, DP_ISR's OWN
OOAP_ST_JOBS            = $08                   ; a job runs
OOAP_ST_IDLE            = $04                   ; no job waits
OOAP_ST_HALTED          = $02                   ; halted: RUN clear, a step done, or UBRK hit
OOAP_ST_UCODE           = $01                   ; the resident microcode is up

; CONTROL's bits
OOAP_CT_RESET           = $01                   ; a strobe: the scalar unit, and the sequencer when no job runs
OOAP_CT_RUN             = $02                   ; 0 halts
OOAP_CT_STEP            = $04                   ; a strobe: one microcycle
OOAP_CT_IEN             = $08                   ; the scalar unit's DONE and ERR interrupt
OOAP_CT_ROUND           = $10                   ; 0 MBF, 1 nearest-even
OOAP_CT_IACK            = $40                   ; a strobe: clears STATUS's IRQ
OOAP_CT_SINGLE          = $80                   ; round every result to 24 bits

; ERRCODE's bits
OOAP_EC_OVF             = $01                   ; overflow: the result saturated
OOAP_EC_UNF             = $02                   ; underflow: the result flushed to 0
OOAP_EC_DZ              = $04                   ; a divide by 0
OOAP_EC_OPERR           = $08                   ; an operand out of the operation's domain
OOAP_EC_BADOP           = $10                   ; a command or format the card doesn't know
OOAP_EC_NOUCODE         = $40                   ; the command's routine isn't in the control store
OOAP_EC_INEXACT         = $80                   ; an MBF64 load lost bits

; UBRK's enable
OOAP_UBRK_EN            = $8000                 ; UBRK's bit 15: the breakpoint is on

; The direct mode's bits: DSTAT, DCTL, DOP (host 0.4)
OOAP_DS_BUSY            = $80                   ; an instruction or a program runs
OOAP_DS_DONE            = $40                   ; the last one finished
OOAP_DS_ERR             = $20                   ; it, or a refused write, set DERR
OOAP_DS_IRQ             = $10                   ; DONE or ERR; with DCTL's IEN, DP_ISR's OWN
OOAP_DS_CLASS           = $0F                   ; the first exception's class, an OOAP_EC_* bit of bits 3-0
OOAP_DC_IEN             = $01                   ; DCTL: DONE and ERR interrupt
OOAP_DC_IACK            = $40                   ; DCTL: a strobe, clears DSTAT's IRQ
OOAP_DP_NONE            = $FF                   ; DPSTEP with no exception
OOAP_DOP_OP             = 0                     ; +0: the operation, OOAP_OP_*
OOAP_DOP_MODE           = 1                     ; +1: the lane width, OOAP_DM_*
OOAP_DOP_REGS           = 2                     ; +2: the destination (high nibble), the first source (low)
OOAP_DOP_SRC2           = 3                     ; +3: the second source (low nibble), or the constant; writing it issues
OOAP_DOP_LEN            = 4                     ; DOP's bytes, and a program step's instruction
OOAP_DM_W8              = $00                   ; +1 bits 1-0: 8-bit lanes
OOAP_DM_W16             = $01                   ; 16-bit lanes
OOAP_DM_W32             = $02                   ; 32-bit lanes
OOAP_DM_SAT             = $04                   ; +1 bit 2: saturate, not wrap
OOAP_DM_UNSIGNED        = $08                   ; +1 bit 3: the lanes are unsigned
OOAP_DM_CONST           = $10                   ; +1 bit 4: the second source is the constant in +3
OOAP_DM_FIXED           = $20                   ; +1 bit 5: 32-bit lanes are FIXED, VMUL FixedMul

; Formats (FMT, VCONV's PARAM)
OOAP_FMT_MBF40          = 0                     ; 5 bytes: the 6502 Microsoft BASICs' float
OOAP_FMT_IEEE32         = 1                     ; 4 bytes: IEEE 754 binary32, little-endian
OOAP_FMT_INT8           = 2                     ; 1 byte, signed
OOAP_FMT_INT16          = 3                     ; 2 bytes, signed, little-endian
OOAP_FMT_INT32          = 4                     ; 4 bytes, signed, little-endian
OOAP_FMT_FIXED          = 5                     ; 4 bytes: 16.16 fixed point, little-endian
OOAP_FMT_MBF32          = 6                     ; 4 bytes: GW-BASIC's single
OOAP_FMT_MBF64          = 7                     ; 8 bytes: GW-BASIC's double

; Scalar commands (CMD)
OOAP_C_NOP              = $00                   ; nothing
OOAP_C_FLD              = $01                   ; R[d] = OPBUF, from FMT
OOAP_C_FST              = $02                   ; OPBUF = R[s], to FMT
OOAP_C_FMOV             = $03                   ; R[d] = src
OOAP_C_FNEG             = $04                   ; R[d] = -src
OOAP_C_FABS             = $05                   ; R[d] = |src|
OOAP_C_FADD             = $08                   ; R[d] = R[d] + src
OOAP_C_FSUB             = $09                   ; R[d] = R[d] - src
OOAP_C_FMUL             = $0A                   ; R[d] = R[d] * src
OOAP_C_FDIV             = $0B                   ; R[d] = R[d] / src
OOAP_C_FCMP             = $0C                   ; OPBUF[0] = OOAP_CMP_*: R[d] against src
OOAP_C_FSQRT            = $0D                   ; R[d] = sqrt(src)
OOAP_C_FINT             = $10                   ; R[d] = floor(src)
OOAP_C_FTRUNC           = $11                   ; R[d] = trunc(src)
OOAP_C_FSIN             = $18                   ; R[d] = sin(src)
OOAP_C_FCOS             = $19                   ; R[d] = cos(src)
OOAP_C_FTAN             = $1A                   ; R[d] = tan(src)
OOAP_C_FATAN            = $1B                   ; R[d] = atan(src)
OOAP_C_FATAN2           = $1C                   ; R[d] = atan2(R[d], src), R[d+1] = the magnitude
OOAP_C_FEXP             = $1D                   ; R[d] = e^src
OOAP_C_FLN              = $1E                   ; R[d] = ln(src)
OOAP_C_FXMUL            = $20                   ; OPBUF[0-3] = FixedMul(OPBUF[0-3], OPBUF[4-7])
OOAP_C_FXDIV            = $21                   ; OPBUF[0-3] = FixedDiv(OPBUF[0-3], OPBUF[4-7])
OOAP_C_FXRECIP          = $22                   ; OPBUF[0-3] = FixedRecip(OPBUF[0-3])
OOAP_C_FTOA             = $30                   ; TEXT = R[s] as GW-BASIC's STR$ writes it
OOAP_C_ATOF             = $31                   ; R[d] = TEXT as GW-BASIC's VAL reads it
OOAP_C_REG              = $40                   ; CMD's bit 6: the source is R[s], not OPBUF
OOAP_CMP_LT             = $FF                   ; FCMP: R[d] < src
OOAP_CMP_EQ             = $00                   ; FCMP: equal
OOAP_CMP_GT             = $01                   ; FCMP: R[d] > src

; The class's commands (the device protocol's $20-$EF)
OOAP_JOB                = $20                   ; a vector job: OOAP_J_*
OOAP_PROG_DEF           = $21                   ; define a direct-mode program: OOAP_PD_* (host 0.4)
OOAP_PROG_FREE          = $22                   ; free one, or all: OOAP_PF_* (host 0.4)
OOAP_UCLOAD             = $30                   ; a microcode overlay: OOAP_U_*; a transfer opens

; JOB's arguments, its flags and its reply (host 0.4: LEN 44)
OOAP_J_OP               = 0                     ; the job operation, OOAP_OP_*
OOAP_J_FLAGS            = 1                     ; OOAP_JF_*
OOAP_J_WIDTHS           = 2                     ; the element widths: OOAP_JW_*, two bits each for A, B and D
OOAP_J_FMT              = 3                     ; the elements' format, OOAP_FMT_*
OOAP_J_COUNT            = 4                     ; 2 bytes: elements a row, 1-65,535
OOAP_J_ROWS             = 6                     ; 2 bytes: rows, 0 or 1 for one
OOAP_J_SCALAR           = 8                     ; the scalar register used, R0-R7
OOAP_J_MODES            = 9                     ; the addressing modes: OOAP_JM_*, two bits each for A, B and D
OOAP_J_PARAM            = 10                    ; 2 bytes: the operation's own
OOAP_J_A                = 12                    ; A's operand: OOAP_JO_*
OOAP_J_B                = 22                    ; B's operand
OOAP_J_D                = 32                    ; the result's operand
OOAP_J_LEN              = 44                    ; JOB's LEN; +42-43 reserved, 0
OOAP_JO_HANDLE          = 0                     ; an operand's +0, 2 bytes: its handle, 0 for none
OOAP_JO_OFF             = 2                     ; +2, 3 bytes: its first element, in elements
OOAP_JO_STRIDE          = 5                     ; +5, 2 bytes: its stride in elements, signed
OOAP_JO_PITCH           = 7                     ; +7, 3 bytes: its row pitch in elements, signed
OOAP_JO_LEN             = 10                    ; an operand's bytes
OOAP_JF_ACC             = $02                   ; FLAGS: accumulate into the scalar register
OOAP_JF_COMPLEX         = $04                   ; FLAGS: re, im pairs
OOAP_JF_SAT             = $08                   ; FLAGS: integers saturate, not wrap
OOAP_JF_UNSIGNED        = $10                   ; FLAGS: the integer formats read unsigned
OOAP_JW_A               = 0                     ; WIDTHS' and MODES' shift for A's two bits
OOAP_JW_B               = 2                     ; for B's
OOAP_JW_D               = 4                     ; for D's
OOAP_JW_SLOT            = 0                     ; a width: a slot, 8 bytes
OOAP_JW_4               = 1                     ; 4 bytes
OOAP_JW_2               = 2                     ; 2 bytes
OOAP_JW_1               = 3                     ; 1 byte
OOAP_JM_LINEAR          = 0                     ; a mode: linear
OOAP_JM_CIRCULAR        = 1                     ; circular: the handle's whole length is the buffer
OOAP_JM_BITREV          = 2                     ; bit-reversed: PARAM's high byte the bits
OOAP_JR_DONE            = 0                     ; the REPLY's results: 2 bytes, the elements done
OOAP_JR_FIRST           = 2                     ; 2 bytes: the first exception's element, OOAP_JR_NONE if none
OOAP_JR_LEN             = 4                     ; the REPLY's results' length
OOAP_JR_NONE            = $FFFF                 ; JR_FIRST with no exception

; PROG_DEF's and PROG_FREE's arguments (host 0.4)
OOAP_PD_PROG            = 0                     ; the program, 1-31
OOAP_PD_IN              = 1                     ; its input register, 0-15
OOAP_PD_OUT             = 2                     ; its output register, 0-15, or OOAP_PD_NOOUT
OOAP_PD_FLAGS           = 3                     ; OOAP_PD_AUTO, OOAP_PD_APPEND; bits 2-7 reserved, 0
OOAP_PD_STEPS           = 4                     ; the steps: each a tag byte, then a DOP or a JOB record
OOAP_PD_NOOUT           = $FF                   ; no output register
OOAP_PD_AUTO            = $01                   ; run when DIN has filled VL lanes of the input register
OOAP_PD_APPEND          = $02                   ; add these steps to the program already defined
OOAP_PS_DOP             = 1                     ; a step's tag: a DOP instruction follows (OOAP_DOP_LEN bytes)
OOAP_PS_JOB             = 2                     ; a step's tag: a JOB record follows (OOAP_J_LEN bytes)
OOAP_PROG_MAX           = 31                    ; the highest program number
OOAP_PROG_STEPS         = 64                    ; a program's most steps
OOAP_PF_PROG            = 0                     ; PROG_FREE's +0: the program, 0 for all
OOAP_PF_FLAGS           = 1                     ; +1: OOAP_PF_CLEAR; bits 1-7 reserved, 0
OOAP_PF_LEN             = 2                     ; PROG_FREE's LEN
OOAP_PF_CLEAR           = $01                   ; clear the vector registers too and reset the direct mode (OODOS's AP_CLOSE)

; UCLOAD's arguments, its flag and its XFERDONE's reason
OOAP_U_BANK             = 0                     ; the overlay's bank: 1 (anything else is E_PARAM)
OOAP_U_FLAGS            = 1                     ; OOAP_U_EMPTY; bits 1-7 and +2-3 reserved and checked (host 0.3)
OOAP_U_LENGTH           = 4                     ; 4 bytes: the .MC image's length, OOAP_U_MIN-OOAP_U_MAX; 0 with EMPTY
OOAP_U_LEN              = 8                     ; UCLOAD's LEN
OOAP_U_OVERLAY          = 1                     ; the one overlay bank
OOAP_U_EMPTY            = $01                   ; U_FLAGS: empty bank 1 and OVINFO, and open no transfer
OOAP_U_MIN              = 69                    ; the shortest .MC an overlay can be
OOAP_U_MAX              = 38400                 ; the longest UCLOAD takes
OOAP_UX_REASON          = 4                     ; UCLOAD's XFERDONE: the reason, after the bytes moved, for E_DATA or E_UCNEED
OOAP_UR_MAGIC           = 1                     ; the reason: the magic
OOAP_UR_VERSION         = 2                     ; the format's version isn't 2
OOAP_UR_BANK            = 3                     ; the bank isn't 1
OOAP_UR_LENGTHS         = 4                     ; h, n, m, c or the length
OOAP_UR_CRC             = 5                     ; the CRC
OOAP_UR_ENTRIES         = 6                     ; a mapping entry
OOAP_UR_NEEDS           = 7                     ; a needs bit this firmware doesn't know (E_UCNEED)
OOAP_UR_CALLS           = 8                     ; more call-table entries than this firmware has (E_UCNEED)
OOAP_OV_LOADED          = $01                   ; OVSTAT's bit 0

; Job operations (JOB's OP) and DOP's; $80-$BF are an overlay's
OOAP_OP_VCOPY           = $01                   ; D = A
OOAP_OP_VFILL           = $02                   ; D = R[s]
OOAP_OP_VCONV           = $03                   ; D = convert(A); PARAM the formats
OOAP_OP_VLD             = $04                   ; DOP only: a register from DSEEK's handle and offset
OOAP_OP_VST             = $05                   ; DOP only: a register to DSEEK's handle and offset
OOAP_OP_VSHUF           = $06                   ; DOP only: lanes reordered by the indices in a register
OOAP_OP_VLUT            = $07                   ; DOP only: each lane through a 16-entry table in a register
OOAP_OP_VADD            = $10                   ; D = A + B
OOAP_OP_VSUB            = $11                   ; D = A - B
OOAP_OP_VMUL            = $12                   ; D = A * B; FixedMul on FIXED
OOAP_OP_VDIV            = $13                   ; D = A / B; FixedDiv on FIXED
OOAP_OP_VSCALE          = $14                   ; D = R[s] * A
OOAP_OP_SAXPY           = $15                   ; D = R[s] * A + B
OOAP_OP_VLERP           = $16                   ; D = A + R[s] * (B - A)
OOAP_OP_VCLAMP          = $17                   ; D = clamp(A, R[s], R[s+1])
OOAP_OP_VFXRECIP        = $18                   ; D = FixedRecip(A)
OOAP_OP_VABS            = $19                   ; D = |A|
OOAP_OP_VNEG            = $1A                   ; D = -A
OOAP_OP_VMIN2           = $1B                   ; D = min(A, B)
OOAP_OP_VMAX2           = $1C                   ; D = max(A, B)
OOAP_OP_VAVG            = $1D                   ; D = the average of A and B
OOAP_OP_VSUM            = $20                   ; R[s] = the sum of A
OOAP_OP_VDOT            = $21                   ; R[s] = the sum of A * B
OOAP_OP_VMAX            = $22                   ; R[s] = max of A, R[s+1] its index
OOAP_OP_VMIN            = $23                   ; R[s] = min of A, R[s+1] its index
OOAP_OP_VGATHER         = $24                   ; D = T[A], T at B
OOAP_OP_VSCATTER        = $25                   ; D[A] = B: indices at A, values at B
OOAP_OP_VSCAN           = $26                   ; D = the running sum of A
OOAP_OP_VHIST           = $27                   ; D[A] += 1, or += B with ACC
OOAP_OP_VCMP            = $28                   ; D = -1, 0 or 1 for A against B, or a mask by PARAM
OOAP_OP_VSEL            = $29                   ; D = A where the mask at B is set, else R[s]
OOAP_OP_VCOMPRESS       = $2A                   ; D = the A whose mask at B is set, in order; the count to R[s]
OOAP_OP_VEXPAND         = $2B                   ; VCOMPRESS's inverse
OOAP_OP_VCOUNT          = $2C                   ; R[s] = the set elements of the mask at A
OOAP_OP_VSQRT           = $30                   ; D = sqrt(A)
OOAP_OP_VSIN            = $31                   ; D = sin(A)
OOAP_OP_VCOS            = $32                   ; D = cos(A)
OOAP_OP_VEXP            = $33                   ; D = e^A
OOAP_OP_VLN             = $34                   ; D = ln(A)
OOAP_OP_VATAN2          = $35                   ; D = atan2(A, B) and the magnitude
OOAP_OP_VSHL            = $38                   ; D = A shifted left, by PARAM or by B
OOAP_OP_VSAR            = $39                   ; D = A shifted right, arithmetic
OOAP_OP_VSHR            = $3A                   ; D = A shifted right, logical
OOAP_OP_VAND            = $3B                   ; D = A AND B
OOAP_OP_VOR             = $3C                   ; D = A OR B
OOAP_OP_VXOR            = $3D                   ; D = A XOR B
OOAP_OP_VPOLY           = $40                   ; D = a polynomial of A, coefficients at B, degree PARAM
OOAP_OP_VRAMP           = $41                   ; D = R[s] + i * R[s+1]
OOAP_OP_VFIR            = $42                   ; D = A filtered by PARAM taps at B
OOAP_OP_VBIQUAD         = $43                   ; D = A through a biquad: 5 coefficients at B
OOAP_OP_VCROSS          = $44                   ; D = the sign of A's and B's (x, y) pairs' cross product
OOAP_OP_VRAND           = $45                   ; D = xorshift random numbers, seeded from R[s]
OOAP_OP_MATMUL          = $50                   ; D = A * B, row-major matrices: ROWS, PARAM, COUNT
OOAP_OP_MAT4            = $51                   ; D = the 4x4 matrix at B times each 4-vector of A
OOAP_OP_VSORT           = $52                   ; D = A's indices in the order of their keys, stable (later)
OOAP_OP_FFTPASS         = $60                   ; one radix-2 pass, twiddles at B, the pass PARAM
OOAP_OP_BITREV          = $61                   ; the FFT's bit-reversed reorder
OOAP_OP_FTOA            = $70                   ; R[s] to text at D
OOAP_OP_ATOF            = $71                   ; text at A to R[s]
OOAP_OP_SYNC            = $7F                   ; nothing: a marker in the ring
OOAP_OP_OVERLAY         = $80                   ; the first overlay operation
OOAP_OP_OVERLAY_END     = $BF                   ; the last

; The class's errors (a REPLY's status, $40-$7F)
OOAP_E_OVF              = $40                   ; a job's first exception: overflow
OOAP_E_UNF              = $41                   ; underflow
OOAP_E_DZ               = $42                   ; a divide by 0
OOAP_E_OPERR            = $43                   ; an operand out of the operation's domain
OOAP_E_BADJOB           = $44                   ; an operation the card doesn't know, or bad arguments for it
OOAP_E_NOUCODE          = $45                   ; the operation's routine isn't in the control store
OOAP_E_UCNEED           = $46                   ; UCLOAD: the overlay is good, but needs a newer firmware (host 0.3)

; DP_FEATURES's byte 2, the class's
OOAP_F_JOBS             = $01                   ; JOB works
OOAP_F_OVERLAYS         = $02                   ; UCLOAD works
OOAP_F_DOUBLE           = $04                   ; reserved: doubles in full; 0 in v1

; SELFTEST's class bits (PROPOSED)
OOAP_T_VMEM             = $01                   ; vector memory, its contents kept
OOAP_T_CSTORE           = $02                   ; the control store's and the mapping RAM's CRC
OOAP_T_SLICES           = $04                   ; the slices
OOAP_T_CROM             = $08                   ; the constant ROM's CRC

; The mapping RAM's index
OOAP_MAP_JOB            = $100                  ; job operation n's entry is MAP_JOB + n; scalar command n's is n

.endif
