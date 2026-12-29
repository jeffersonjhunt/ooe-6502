; ooap.inc: the OO-AP's host interface, contract (a)
; host contract 0.3, ooap commit 5bd066d7a6b7dfe06e4156d8c09c6fa0237506e8
; Made by ooap's tools/gen_host.py from contracts/host.toml; don't edit it, change the table.
; The includer defines OOAP, the module's block ($F85000), before it uses a register's name.
; OOAP_ID, OOAP_ID_V1 and OOAP_DEVICE are the machine's (oo-2's backplane.inc).

.ifndef OOAP_INC_
OOAP_INC_ = 1

OOAP_HOST_MAJOR         = 0                     ; the host contract's version
OOAP_HOST_MINOR         = 3

; The card's identity and sizes
; OOAP_ID_V1 = $51: the machine's name, defined by oo-2's backplane.inc
; OOAP_DEVICE = $0051: the machine's name, defined by oo-2's backplane.inc
OOAP_MEMSIZE            = 4                     ; its DP_MEMSIZE: 256 KB of vector memory, in 64 KB units
OOAP_SLOT               = 8                     ; a vector memory slot, in bytes: the handles' allocation unit
OOAP_TEXT_SIZE          = 32                    ; TEXT's bytes
OOAP_CONTROL_INIT       = $02                   ; CONTROL after any reset: RUN, MBF rounding, SINGLE and IEN off

; The card's own registers, at OOAP + $00-$7F (the rest of it reads $FF)
OOAP_VER                = OOAP + $01            ; the hardware's revision (high nibble), the resident microcode's (low)
OOAP_STATUS             = OOAP + $02            ; BUSY DONE ERR IRQ JOBS IDLE HALTED UCODE (bit 7 first)
OOAP_CONTROL            = OOAP + $03            ; SINGLE IACK . ROUND IEN STEP RUN RESET (bit 7 first)
OOAP_CMD                = OOAP + $04            ; a scalar command; writing it starts it and sets BUSY
OOAP_REGSEL             = OOAP + $05            ; the destination (high nibble) and the source (low), R0-R7
OOAP_FMT                = OOAP + $06            ; OPBUF's format
OOAP_ERRCODE            = OOAP + $07            ; INEXACT NOUCODE . BADOP OPERR DZ UNF OVF (bit 7 first)
OOAP_OPBUF              = OOAP + $08            ; 8 bytes: the operand and the result
OOAP_UPC                = OOAP + $1A            ; 2 bytes: the microaddress now, 13 bits
OOAP_UBRK               = OOAP + $1C            ; 2 bytes: a microcode breakpoint, 13 bits, bit 15 enabling it
OOAP_OVSTAT             = OOAP + $20            ; OVINFO: bit 0, an overlay is loaded (host 0.3)
OOAP_OVREV              = OOAP + $21            ; the loaded overlay's revision
OOAP_OVCALLS            = OOAP + $22            ; 2 bytes: the call-table entries it uses
OOAP_OVCRC              = OOAP + $24            ; 4 bytes: its file's CRC-32, 0 for none
OOAP_OVNAME             = OOAP + $28            ; 8 bytes: its name, padded with spaces
OOAP_TEXT               = OOAP + $40            ; 32 bytes: FTOA's result, NUL-terminated, and ATOF's input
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
OOAP_UCLOAD             = $30                   ; a microcode overlay: OOAP_U_*; a transfer opens

; JOB's arguments, its flags and its reply
OOAP_J_OP               = 0                     ; the job operation, OOAP_OP_*
OOAP_J_FLAGS            = 1                     ; OOAP_JF_*
OOAP_J_COUNT            = 2                     ; 2 bytes: elements, 1-65,535
OOAP_J_A                = 4                     ; 2 bytes: A's handle, 0 for none
OOAP_J_AOFF             = 6                     ; 2 bytes: A's first element (OOAP_OFF_HALF the packed half)
OOAP_J_B                = 8                     ; 2 bytes: B's handle
OOAP_J_BOFF             = 10                    ; 2 bytes: B's first element
OOAP_J_D                = 12                    ; 2 bytes: the result's handle
OOAP_J_DOFF             = 14                    ; 2 bytes: its first element
OOAP_J_STRA             = 16                    ; A's stride, signed, in elements
OOAP_J_STRB             = 17                    ; B's stride
OOAP_J_STRD             = 18                    ; the result's stride
OOAP_J_SCALAR           = 19                    ; the scalar register used, R0-R7
OOAP_J_PARAM            = 20                    ; the operation's own
OOAP_J_FMT              = 21                    ; the elements' format, OOAP_FMT_* (host 0.2)
OOAP_J_LEN              = 24                    ; JOB's LEN; +22-23 reserved, 0
OOAP_JF_ACC             = $02                   ; FLAGS: accumulate into the scalar register
OOAP_JF_COMPLEX         = $04                   ; FLAGS: re, im pairs
OOAP_JF_PACKED          = $10                   ; FLAGS: 4-byte elements, two a slot
OOAP_OFF_HALF           = $8000                 ; an offset's bit 15: the slot's upper half, when packed
OOAP_JR_DONE            = 0                     ; the REPLY's results: 2 bytes, the elements done
OOAP_JR_FIRST           = 2                     ; 2 bytes: the first exception's element, OOAP_JR_NONE if none
OOAP_JR_LEN             = 4                     ; the REPLY's results' length
OOAP_JR_NONE            = $FFFF                 ; JR_FIRST with no exception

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

; Job operations (JOB's OP); $80-$BF are an overlay's
OOAP_OP_VCOPY           = $01                   ; D = A
OOAP_OP_VFILL           = $02                   ; D = R[s]
OOAP_OP_VCONV           = $03                   ; D = convert(A); PARAM the formats
OOAP_OP_VADD            = $10                   ; D = A + B
OOAP_OP_VSUB            = $11                   ; D = A - B
OOAP_OP_VMUL            = $12                   ; D = A * B
OOAP_OP_VDIV            = $13                   ; D = A / B
OOAP_OP_VSCALE          = $14                   ; D = R[s] * A
OOAP_OP_SAXPY           = $15                   ; D = R[s] * A + B
OOAP_OP_VLERP           = $16                   ; D = A + R[s] * (B - A)
OOAP_OP_VCLAMP          = $17                   ; D = clamp(A, R[s], R[s+1])
OOAP_OP_VFXMUL          = $18                   ; D = FixedMul(A, B)
OOAP_OP_VFXDIV          = $19                   ; D = FixedDiv(A, B)
OOAP_OP_VFXRECIP        = $1A                   ; D = FixedRecip(A)
OOAP_OP_VSUM            = $20                   ; R[s] = the sum of A
OOAP_OP_VDOT            = $21                   ; R[s] = the sum of A * B
OOAP_OP_VMAX            = $22                   ; R[s] = max of A, R[s+1] its index
OOAP_OP_VMIN            = $23                   ; R[s] = min of A, R[s+1] its index
OOAP_OP_VGATHER         = $24                   ; D = T[A], T at B
OOAP_OP_VSQRT           = $30                   ; D = sqrt(A)
OOAP_OP_VSIN            = $31                   ; D = sin(A)
OOAP_OP_VCOS            = $32                   ; D = cos(A)
OOAP_OP_VEXP            = $33                   ; D = e^A
OOAP_OP_VLN             = $34                   ; D = ln(A)
OOAP_OP_VATAN2          = $35                   ; D = atan2(A, B) and the magnitude
OOAP_OP_VPOLY           = $40                   ; D = a polynomial of A, coefficients at B, degree PARAM
OOAP_OP_MATMUL          = $50                   ; D = A * B, row-major matrices
OOAP_OP_MAT4            = $51                   ; D = the 4x4 matrix at B times each 4-vector of A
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
