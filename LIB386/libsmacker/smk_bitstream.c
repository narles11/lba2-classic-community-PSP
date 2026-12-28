/**
	libsmacker - A C library for decoding .smk Smacker Video files
	Copyright (C) 2012-2017 Greg Kennedy

	See smacker.h for more information.

	smk_bitstream.c
		Implements a bitstream structure, which can extract and
		return a bit at a time from a raw block of bytes.
*/

#include "smk_bitstream.h"

/* malloc and friends */
#include "smk_malloc.h"

/* BITSTREAM Functions */
void smk_bs_init(struct smk_bit_t* bs, const unsigned char* b, const unsigned long size)
{
	bs->buffer = b;
	bs->size = size * 8;
	bs->pos = 0;
}

/* Reads a bit
	Returns -1 if error encountered */
signed char _smk_bs_read_1(struct smk_bit_t* bs)
{
	signed char ret;

	/* don't die when running out of bits, but signal */
	if (bs->pos >= bs->size)
	{
		fprintf(stderr, "libsmacker::_smk_bs_read_1(bs): ERROR: bitstream (length=%lu) exhausted.\n", bs->size / 8);
		return -1;
	}

	ret = (signed char)(smk_bs_peek(bs) & 1);
	bs->pos ++;
	return ret;
}

/* Reads a byte
	Returns -1 if error. */
short _smk_bs_read_8(struct smk_bit_t* bs)
{
	short ret;

	/* don't die when running out of bits, but signal */
	if (bs->pos + 8 > bs->size)
	{
		fprintf(stderr, "libsmacker::_smk_bs_read_8(bs): ERROR: bitstream (length=%lu) exhausted.\n", bs->size / 8);
		return -1;
	}

	ret = (short)(smk_bs_peek(bs) & 0xFF);
	bs->pos += 8;
	return ret;
}
