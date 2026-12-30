# libchdr

Reads CHD images. Version 0.3.0 from https://github.com/rtissera/libchdr/releases/tag/v0.3.0 (archive SHA-256
`313f6bf5537e2494daa3daa8a931a2536fc4f2b8312c07e3c3d5324d2052fa20`), built as one file, `unity.c`.

Only the files the build needs are here. Changed: `src/libchdr_huffman.c` and `src/libchdr_codec_huff.c` (marked "CVX port"), the Huffman
table is as long as the longest code in the hunk. Half of a default `createdvd` image is Huffman, and this halves its time. Line ends are LF.

| Part | License |
|---|---|
| libchdr, with code from MAME | BSD-3-Clause, `LICENSE.txt` |
| `deps/lzma-25.01` | public domain |
| `deps/miniz-3.1.1` | MIT, in `miniz.c` |
| `deps/zstd-1.5.7` | BSD-3-Clause |
| `include/dr_libs/dr_flac.h` | public domain or MIT-0, in the file |

The texts are also in `port/mister/licenses/libchdr.txt`, which is in the package.
