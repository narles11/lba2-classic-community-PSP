# libsmacker

C library for decoding .smk Smacker Video files (as used in LBA2).

- **License:** GNU LGPL 2.1. See [COPYING.txt](COPYING.txt).
- **Origin:** [libsmacker](https://libsmacker.sourceforge.net/) by Greg Kennedy (and others).
- **Changed in this repository:** films can be streamed through callbacks (`smk_open_stream` in [smacker.c](smacker.c)), and the decoder reads Huffman codes from tables over trees kept in one array each ([smk_hufftree.h](smk_hufftree.h)), draws four pixels at a time and checks sizes read from the file, for speed on handhelds. The pictures and sound are the original's. `git log -- LIB386/libsmacker` has the details.

This replaces the proprietary RAD Game Tools Smacker SDK for video playback in the community build.
