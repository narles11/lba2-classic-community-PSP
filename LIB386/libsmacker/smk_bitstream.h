/**
	libsmacker - A C library for decoding .smk Smacker Video files
	Copyright (C) 2012-2017 Greg Kennedy

	See smacker.h for more information.

	smk_bitstream.h
		SMK bitstream structure. Presents a block of raw bytes one
		bit at a time, and protects against over-read.
*/

#ifndef SMK_BITSTREAM_H
#define SMK_BITSTREAM_H

/** Bytes that must be readable after the end of a bitstream's data:
	smk_bs_peek fetches four at a time, whatever is left, and a decoder may
	take a second code before it notices that the first ran out. */
#define SMK_BS_PADDING 8

/**
	Bitstream structure
	Pointer to raw block of data, its size and the read position, in bits.
	Defined here for the decoders, which keep a copy on their stack and read
	it in place.
*/
struct smk_bit_t
{
	const unsigned char* buffer;
	unsigned long size;
	unsigned long pos;
};

/** The bits at the read position, the next one lowest. At least 25 are valid.
	Four byte loads joined by shifts: compilers turn them into the CPU's own
	unaligned load where it has one. */
static inline unsigned int smk_bs_peek(const struct smk_bit_t* bs)
{
	const unsigned char* p = bs->buffer + (bs->pos >> 3);

	return ((unsigned int)p[0] | ((unsigned int)p[1] << 8) |
		((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24)) >> (bs->pos & 7);
}

/* BITSTREAM Functions */
/** Initialize a bitstream over size bytes, followed by SMK_BS_PADDING more */
void smk_bs_init(struct smk_bit_t* bs, const unsigned char* b, unsigned long size);

/** This macro checks return code from _smk_bs_read_1 and
	jumps to error label if problems occur. */
#define smk_bs_read_1(t,uc) \
{ \
	if ((signed char)(uc = _smk_bs_read_1(t)) < 0) \
	{ \
		fprintf(stderr, "libsmacker::smk_bs_read_1(" #t ", " #uc ") - ERROR (file: %s, line: %lu)\n", __FILE__, (unsigned long)__LINE__); \
		goto error; \
	} \
}
/** Read a single bit from the bitstream, and advance.
	Returns -1 on error. */
signed char _smk_bs_read_1(struct smk_bit_t* bs);

/** This macro checks return code from _smk_bs_read_8 and
	jumps to error label if problems occur. */
#define smk_bs_read_8(t,s) \
{ \
	if ((short)(s = _smk_bs_read_8(t)) < 0) \
	{ \
		fprintf(stderr, "libsmacker::smk_bs_read_8(" #t ", " #s ") - ERROR (file: %s, line: %lu)\n", __FILE__, (unsigned long)__LINE__); \
		goto error; \
	} \
}
/** Read eight bits from the bitstream (one byte), and advance.
	Returns -1 on error. */
short _smk_bs_read_8(struct smk_bit_t* bs);

#endif
