
Huffman File Compressor (C)
===========================

This project implements a Huffman coding based compressor and decompressor in C.
It produces a custom archive with extension `.huff`. The archive format stores
the Huffman tree and compressed bitstream so the decompressor can restore the original file.

Features
- Compress a single file to `file.huff`.
- Decompress `file.huff` back to original.
- Command-line interface.

Build
-----
Run:
    make

Usage
-----
Compress:
    ./huffman compress /path/to/input.txt /path/to/output.huff

Decompress:
    ./huffman decompress /path/to/input.huff /path/to/output.txt

Notes
-----
- This is a demonstrative project for learning Huffman coding and file I/O in C.
- It does not create a PKZIP-compatible `.zip`. For ZIP-compatible archives use libzip or zlib.
