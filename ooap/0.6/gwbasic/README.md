# GW-BASIC's answers to the vectors: contract (d)'s data

Made by oodos's GW-BASIC test runner (`oodos/gwbasic/test/run6502.cpp`, its `--ooap-operands` mode, version 1), driven by `oodos/gwbasic/test/ooap_data.py` (`make -C oodos/gwbasic ooap-data`): each vectors file below answered by GW-BASIC 1.x's own routines on the emulated W65C02S. The format is [contract (d)](https://github.com/jeffersonjhunt/ooap/blob/5bd066d7a6b7dfe06e4156d8c09c6fa0237506e8/contracts/gwbasic.md), version 0.1.

- **oodos commit:** `d4487f1065a209fe3ccff8923f3cb7cae0431568`
- **GW-BASIC build:** GW-BASIC for the OO-1
- **The vectors:** ooap `ooap-0.1` (`5b35114b8ebc2480b0e7e1999eeb9c6477f78edb`)
- **FLD:** only the records contract (d) covers are taken: from MBF32 the ones to MBF64 (CDBL), from MBF64 the ones to MBF32 (CSNG); so those files hold fewer records than their vectors.

16 files, 843 records. `SHA256SUMS` holds each file's sum (`sha256sum -c SHA256SUMS`); its own sha256 is `5158da5ee5d799f49ce928c415be1cee2f1c0b5153f4befa070fd9f2a0a3e437`.

| File | Records | From | Its records | Its CRC-32 | sha256 |
|---|---:|---|---:|---|---|
| `edge/fadd-mbf32.gwb` | 70 | `vectors/edge/fadd-mbf-single-mbf32.vec` | 70 | `8330a72a` | `6be832354ac7c340d6df2a7fe74e95607ab005dca11b007b2396a0262417ceff` |
| `edge/fsub-mbf32.gwb` | 70 | `vectors/edge/fsub-mbf-single-mbf32.vec` | 70 | `77ec613c` | `a73796c4056a42c9e5e8e2fb67b7719894d460653c4a2211576a9d89a3350930` |
| `edge/fmul-mbf32.gwb` | 70 | `vectors/edge/fmul-mbf-single-mbf32.vec` | 70 | `d53cfb8d` | `96ab7b1397cc8e390a2733d83ccce5eab03bdb6421945121755e16e383f9fa55` |
| `edge/fdiv-mbf32.gwb` | 70 | `vectors/edge/fdiv-mbf-single-mbf32.vec` | 70 | `1ecad2e7` | `0f6a75db695fe1565ead6c2e2d557575bb20630ad18f2dfd4ce27a42f6a33726` |
| `edge/fint-mbf32.gwb` | 34 | `vectors/edge/fint-mbf-single-mbf32.vec` | 34 | `ca7746fb` | `ba0142b229597ed65261ddcff75a65908e5bfcc2b5c69594de2b428c68608261` |
| `edge/ftrunc-mbf32.gwb` | 34 | `vectors/edge/ftrunc-mbf-single-mbf32.vec` | 34 | `8088bbbb` | `5e6f9e68609b83b0a6216eee7f6a6d535d7ead8da5e1c6c03ca74453be3e1484` |
| `edge/fld-mbf32.gwb` | 21 | `vectors/edge/fld-mbf-single-mbf32.vec` | 168 | `9ff617b0` | `ccdc75249148ac4fc045e73b550b69f4deb357e4b4657aa56ec926fc37f06b39` |
| `edge/fld-mbf64.gwb` | 18 | `vectors/edge/fld-mbf-single-mbf64.vec` | 144 | `fd867f16` | `6801ef8a7d8cbebf9d11ec70583e190da1c7633c0aba275b7ab3682ceb1da2b3` |
| `basic/fadd-mbf32.gwb` | 96 | `vectors/basic/fadd-mbf-single-mbf32.vec` | 96 | `29d06d1d` | `2fe38b1500444ee1df08255e5bbfdcc93d9418592888d7a78680c283519a1f06` |
| `basic/fsub-mbf32.gwb` | 96 | `vectors/basic/fsub-mbf-single-mbf32.vec` | 96 | `bf14d72c` | `c47053ba313f6462cb2fe7163b0e80d86b5de5b213dd8710c50d7aa70110a1e6` |
| `basic/fmul-mbf32.gwb` | 96 | `vectors/basic/fmul-mbf-single-mbf32.vec` | 96 | `f7b25308` | `cbbd7b7bb742b4fe7ccd58a3489b12a786e3c05b50f977308bc218d26976454e` |
| `basic/fdiv-mbf32.gwb` | 96 | `vectors/basic/fdiv-mbf-single-mbf32.vec` | 96 | `e08e3323` | `1d7731f181c67ae3781c69bc20fa4b61d99e36e4f174b5b412ec5de5166858de` |
| `basic/fint-mbf32.gwb` | 32 | `vectors/basic/fint-mbf-single-mbf32.vec` | 32 | `a2295290` | `519251db24697db5741bf02230b5d8726589c503ff6a5bc1114f301c790e559f` |
| `basic/ftrunc-mbf32.gwb` | 32 | `vectors/basic/ftrunc-mbf-single-mbf32.vec` | 32 | `200ea51a` | `c03a8541bdd526e316a9eae0507f11f5a2d0298a63a0ff2288592ced738de935` |
| `basic/fld-mbf32.gwb` | 4 | `vectors/basic/fld-mbf-single-mbf32.vec` | 32 | `d06df640` | `24e841c0de31df25130350ea67328decd42a5c035994055ce1bf9f08815d44c3` |
| `basic/fld-mbf64.gwb` | 4 | `vectors/basic/fld-mbf-single-mbf64.vec` | 32 | `832c7ccf` | `5a0b1a443341120467b41e9d52e7b6cf9dc1c6fa8d8024cfa256443b938f0593` |
