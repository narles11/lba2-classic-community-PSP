/**
	libsmacker - A C library for decoding .smk Smacker Video files
	Copyright (C) 2012-2017 Greg Kennedy

	See smacker.h for more information.

	smk_hufftree.c
		Implementation of Smacker Huffman coding trees.
*/

#include "smk_hufftree.h"

/* malloc and friends */
#include "smk_malloc.h"

/* Deepest code accepted in a 16-bit tree, a guard for the stack: the longest in
	the game's films has 26 bits. */
#define SMK_HUFF16_DEPTH 512

/* Bits left in one smk_bs_peek once a table lookup has used its own */
#define SMK_PEEK_BITS 25

/*********************** 8-BIT HUFF-TREE FUNCTIONS ***********************/
/* Reads the subtree whose code so far is code, of length bits. */
static signed char smk_huff8_build_rec(struct smk_bit_t* bs, struct smk_huff8_t* t, unsigned int code, unsigned int length)
{
	unsigned int i, node, entry;
	char bit;
	short value;

	smk_bs_read_1(bs, bit);

	if (t->nodes >= SMK_HUFF8_NODES)
	{
		fputs("libsmacker::smk_huff8_build_rec - ERROR: too many nodes\n", stderr);
		goto error;
	}
	node = t->nodes ++;

	if (bit)
	{
		if (length == SMK_TABLE_BITS)
			t->table[code] = (unsigned short)(SMK_HUFF8_BRANCH | node);

		if (smk_huff8_build_rec(bs, t, code, length + 1) < 0)
			goto error;
		t->node[node] = (unsigned short)(SMK_HUFF8_BRANCH | t->nodes);
		return smk_huff8_build_rec(bs, t, (length < SMK_TABLE_BITS) ? (code | (1U << length)) : code, length + 1);
	}

	smk_bs_read_8(bs, value);
	t->node[node] = (unsigned short)value;
	if (length <= SMK_TABLE_BITS)
	{
		entry = (unsigned int)value | (length << SMK_HUFF8_LENGTH);
		for (i = code; i < SMK_TABLE_SIZE; i += 1U << length)
			t->table[i] = (unsigned short)entry;
	}
	return 0;

error:
	return -1;
}

/**
	Entry point for huff8 build. Basically just checks the start/end tags
	and calls smk_huff8_build_rec recursive function.
*/
signed char smk_huff8_build(struct smk_bit_t* bs, struct smk_huff8_t* t)
{
	char bit;

	t->nodes = 0;

	/* Smacker huff trees begin with a set-bit. */
	smk_bs_read_1(bs, bit);
	if (!bit)
	{
		/* Got a bit, but it was not 1. In theory, there could be a smk file
			without this particular tree. */
		fputs("libsmacker::smk_huff8_build(bs) - Warning: initial get_bit returned 0\n", stderr);
		goto error;
	}

	/* Begin parsing the tree data. */
	if (smk_huff8_build_rec(bs, t, 0, 0) < 0)
		goto error;

	/* huff trees end with an unset-bit */
	smk_bs_read_1(bs, bit);
	if (bit)
	{
		fputs("libsmacker::smk_huff8_build(bs) - ERROR: final get_bit returned 1\n", stderr);
		goto error;
	}

	return 0;

error:
	return -1;
}

int smk_huff8_walk(struct smk_bit_t* bs, const struct smk_huff8_t* t, unsigned int entry)
{
	unsigned int bits = smk_bs_peek(bs) >> SMK_TABLE_BITS;
	unsigned int left = SMK_PEEK_BITS - SMK_TABLE_BITS;
	unsigned int node = entry & (SMK_HUFF8_BRANCH - 1);

	bs->pos += SMK_TABLE_BITS;
	while ((entry = t->node[node]) & SMK_HUFF8_BRANCH)
	{
		if (bs->pos >= bs->size)
			return -1;
		if (!left)
		{
			bits = smk_bs_peek(bs);
			left = SMK_PEEK_BITS;
		}
		node = (bits & 1) ? (entry & (SMK_HUFF8_BRANCH - 1)) : (node + 1);
		bits >>= 1;
		left --;
		bs->pos ++;
	}
	return (int)entry;
}

/*********************** 16-BIT HUFF-TREE FUNCTIONS ***********************/
/* Reads the subtree whose code so far is code, of length bits. */
static signed char smk_huff16_build_rec(struct smk_bit_t* bs, struct smk_huff16_t* big, const struct smk_huff8_t* low8, const struct smk_huff8_t* hi8, unsigned int code, unsigned int length)
{
	unsigned long node;
	unsigned int i, entry;
	unsigned int* grown;
	char bit;
	int low, hi;

	smk_bs_read_1(bs, bit);

	if (big->nodes >= big->capacity)
	{
		big->capacity += big->capacity / 2;
		grown = realloc(big->node, big->capacity * sizeof(unsigned int));
		if (!grown)
		{
			fputs("libsmacker::smk_huff16_build_rec - ERROR: out of memory\n", stderr);
			goto error;
		}
		big->node = grown;
	}
	node = big->nodes ++;

	if (bit)
	{
		if (length >= SMK_HUFF16_DEPTH)
		{
			fputs("libsmacker::smk_huff16_build_rec - ERROR: tree too deep\n", stderr);
			goto error;
		}
		if (length == SMK_TABLE_BITS)
			big->table[code] = SMK_HUFF16_BRANCH | (unsigned int)node;

		if (smk_huff16_build_rec(bs, big, low8, hi8, code, length + 1) < 0)
			goto error;
		big->node[node] = SMK_HUFF16_BRANCH | (unsigned int)big->nodes;
		return smk_huff16_build_rec(bs, big, low8, hi8, (length < SMK_TABLE_BITS) ? (code | (1U << length)) : code, length + 1);
	}

	/* Bit unset signifies a Leaf node. */
	low = smk_huff8_lookup(bs, low8);
	hi = smk_huff8_lookup(bs, hi8);
	if (low < 0 || hi < 0)
	{
		fputs("libsmacker::smk_huff16_build_rec - ERROR: leaf without a value\n", stderr);
		goto error;
	}
	entry = (unsigned int)low | ((unsigned int)hi << 8);

	/* Some Values stand for the cache's positions instead of themselves. */
	for (i = 0; i < 3; i ++)
	{
		if (entry == big->cache[i])
			break;
	}
	entry |= i << SMK_HUFF16_CACHE;

	big->node[node] = entry;
	if (length <= SMK_TABLE_BITS)
	{
		entry |= length << SMK_HUFF16_LENGTH;
		for (i = code; i < SMK_TABLE_SIZE; i += 1U << length)
			big->table[i] = entry;
	}
	return 0;

error:
	return -1;
}

/* Entry point for building a big 16-bit tree. */
struct smk_huff16_t* smk_huff16_build(struct smk_bit_t* bs)
{
	struct smk_huff16_t* big = NULL;
	struct smk_huff8_t* byte8 = NULL;
	short low, hi;
	char bit;
	unsigned char i;

	/* Smacker huff trees begin with a set-bit. */
	smk_bs_read_1(bs, bit);
	if (!bit)
	{
		fputs("libsmacker::smk_huff16_build(bs) - ERROR: initial get_bit returned 0\n", stderr);
		goto error;
	}

	/* the low-8-bits tree, then the hi-8-bits one */
	smk_malloc(byte8, 2 * sizeof(struct smk_huff8_t));
	if (smk_huff8_build(bs, &byte8[0]) < 0 || smk_huff8_build(bs, &byte8[1]) < 0)
		goto error;

	/* Everything looks OK so far. Time to malloc structure. */
	smk_malloc(big, sizeof(struct smk_huff16_t));
	big->capacity = 1024;
	smk_malloc(big->node, big->capacity * sizeof(unsigned int));

	/* Init the escape code cache. */
	for (i = 0; i < 3; i ++)
	{
		smk_bs_read_8(bs, low);
		smk_bs_read_8(bs, hi);
		big->cache[i] = (unsigned short)(low | (hi << 8));
	}

	/* Finally, call recursive function to retrieve the Bigtree. */
	if (smk_huff16_build_rec(bs, big, &byte8[0], &byte8[1], 0, 0) < 0)
		goto error;

	/* Check final end tag. */
	smk_bs_read_1(bs, bit);
	if (bit)
	{
		fputs("libsmacker::smk_huff16_build(bs) - ERROR: final get_bit returned 1\n", stderr);
		goto error;
	}

	smk_free(byte8);
	return big;

error:
	smk_huff16_free(big);
	smk_free(byte8);
	return NULL;
}

unsigned int smk_huff16_walk(struct smk_bit_t* bs, const struct smk_huff16_t* big, unsigned int entry)
{
	unsigned int bits = smk_bs_peek(bs) >> SMK_TABLE_BITS;
	unsigned int left = SMK_PEEK_BITS - SMK_TABLE_BITS;
	unsigned int node = entry & ~SMK_HUFF16_BRANCH;

	bs->pos += SMK_TABLE_BITS;
	while ((entry = big->node[node]) & SMK_HUFF16_BRANCH)
	{
		if (bs->pos >= bs->size)
			return SMK_HUFF16_BRANCH;
		if (!left)
		{
			bits = smk_bs_peek(bs);
			left = SMK_PEEK_BITS;
		}
		node = (bits & 1) ? (entry & ~SMK_HUFF16_BRANCH) : (node + 1);
		bits >>= 1;
		left --;
		bs->pos ++;
	}
	return entry;
}

/* Resets a Big hufftree cache */
void smk_huff16_reset(struct smk_huff16_t* big)
{
	big->cache[0] = 0;
	big->cache[1] = 0;
	big->cache[2] = 0;
}

/* delete a (big) huffman tree */
void smk_huff16_free(struct smk_huff16_t* big)
{
	if (!big)
		return;
	smk_free(big->node);
	smk_free(big);
}
