/**
	libsmacker - A C library for decoding .smk Smacker Video files
	Copyright (C) 2012-2017 Greg Kennedy

	See smacker.h for more information.

	smk_hufftree.h
		SMK huffmann trees.  There are two types:
		- a basic 8-bit tree, and
		- a "big" 16-bit tree which includes a cache for recently
			searched values.
*/

#ifndef SMK_HUFFTREE_H
#define SMK_HUFFTREE_H

#include "smk_bitstream.h"

/**
	Both trees are an array of nodes in the order the file gives them, so the
	left child of a branch is the node after it and only the right child's index
	is stored. In front of the nodes sits a table indexed by the next
	SMK_TABLE_BITS bits, which holds the leaf itself for the short codes that
	make up most of a film, and the node to walk on from for the others.
*/
#define SMK_TABLE_BITS 8
#define SMK_TABLE_SIZE (1 << SMK_TABLE_BITS)

/** 8-bit tree. A leaf entry is the value, with its code length from
	SMK_HUFF8_LENGTH up; a branch is SMK_HUFF8_BRANCH and a node index. */
#define SMK_HUFF8_BRANCH 0x8000
#define SMK_HUFF8_LENGTH 8
#define SMK_HUFF8_NODES 511

struct smk_huff8_t
{
	unsigned short table[SMK_TABLE_SIZE];
	unsigned short node[SMK_HUFF8_NODES];
	unsigned short nodes;
};

/** 16-bit tree, with a cache of three recent values. A leaf is the value,
	SMK_HUFF16_CACHE + n where the value is the cache's n-th instead (3: none),
	and in the table its code length; a branch is SMK_HUFF16_BRANCH and a node
	index. */
#define SMK_HUFF16_BRANCH 0x80000000U
#define SMK_HUFF16_CACHE 16
#define SMK_HUFF16_LENGTH 20

struct smk_huff16_t
{
	unsigned short cache[3];
	unsigned int table[SMK_TABLE_SIZE];
	unsigned int* node;
	unsigned long nodes;
	unsigned long capacity;
};

/*********************** 8-BIT HUFF-TREE FUNCTIONS ***********************/
/** Build an 8-bit tree from a bitstream. Returns -1 on error. */
signed char smk_huff8_build(struct smk_bit_t* bs, struct smk_huff8_t* t);

/** The rest of a lookup whose code is longer than the table's.
	Returns -1 on error. */
int smk_huff8_walk(struct smk_bit_t* bs, const struct smk_huff8_t* t, unsigned int entry);

/** Look up an 8-bit value in the referenced tree by following a bitstream
	returns -1 on error */
static inline int smk_huff8_lookup(struct smk_bit_t* bs, const struct smk_huff8_t* t)
{
	const unsigned int entry = t->table[smk_bs_peek(bs) & (SMK_TABLE_SIZE - 1)];

	if (entry & SMK_HUFF8_BRANCH)
		return smk_huff8_walk(bs, t, entry);

	bs->pos += entry >> SMK_HUFF8_LENGTH;
	return (bs->pos > bs->size) ? -1 : (int)(entry & 0xFF);
}

/************************ 16-BIT HUFF-TREE FUNCTIONS ************************/
/** Build a 16-bit tree from a bitstream. Returns NULL on error. */
struct smk_huff16_t* smk_huff16_build(struct smk_bit_t* bs);

/** The rest of a lookup whose code is longer than the table's: the leaf
	found, or SMK_HUFF16_BRANCH on error. */
unsigned int smk_huff16_walk(struct smk_bit_t* bs, const struct smk_huff16_t* big, unsigned int entry);

/** Look up a 16-bit value in the bigtree by following a bitstream, and move
	it to the front of the cache.
	returns -1 on error */
static inline int smk_huff16_lookup(struct smk_bit_t* bs, struct smk_huff16_t* big)
{
	unsigned int entry = big->table[smk_bs_peek(bs) & (SMK_TABLE_SIZE - 1)];
	unsigned int which, val;

	if (entry & SMK_HUFF16_BRANCH)
	{
		entry = smk_huff16_walk(bs, big, entry);
		if (entry & SMK_HUFF16_BRANCH)
			return -1;
	}
	else
	{
		bs->pos += entry >> SMK_HUFF16_LENGTH;
	}
	if (bs->pos > bs->size)
		return -1;

	which = (entry >> SMK_HUFF16_CACHE) & 3;
	val = (which == 3) ? (entry & 0xFFFF) : big->cache[which];

	if (big->cache[0] != val)
	{
		big->cache[2] = big->cache[1];
		big->cache[1] = big->cache[0];
		big->cache[0] = (unsigned short)val;
	}
	return (int)val;
}

/** Reset the cache in a 16-bit tree */
void smk_huff16_reset(struct smk_huff16_t* big);

/** function to delete a 16-bit huffman tree */
void smk_huff16_free(struct smk_huff16_t* big);

#endif
