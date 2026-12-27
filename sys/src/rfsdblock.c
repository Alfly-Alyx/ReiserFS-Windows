/*
 * COPYRIGHT:        GNU GENERAL PUBLIC LICENSE VERSION 2
 * PROJECT:          ReiserFs file system driver for Windows NT/2000/XP/Vista.
 * FILE:             rfsdblock.c
 * PURPOSE:          Disk block operations that are specific to ReiserFS.
 * PROGRAMMER:       Mark Piper, Matt Wu, Bo Brantén.
 * HOMEPAGE:         
 * UPDATE HISTORY: 
 */

/* INCLUDES *****************************************************************/

#include "rfsd.h"

/* GLOBALS ***************************************************************/

extern PRFSD_GLOBAL RfsdGlobal;

/* DEFINITIONS *************************************************************/


#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, RfsdIsTreeBlockValid)
#pragma alloc_text(PAGE, RfsdAllocateAndLoadBlock)
#pragma alloc_text(PAGE, RfsdFindItemHeaderInBlock)
#pragma alloc_text(PAGE, RfsdLoadItem)
#endif

/* FUNCTIONS *************************************************************/

/**
 Checks that everything the other functions follow inside a block of the tree stays within the block.
 On a damaged volume the block can contain anything.
*/
BOOLEAN
RfsdIsTreeBlockValid(
	IN	PRFSD_VCB			Vcb,
	IN	PUCHAR				pBlockBuffer)
{
	PRFSD_BLOCK_HEAD	pBlockHeader	= (PRFSD_BLOCK_HEAD) pBlockBuffer;
	ULONG				countItems		= pBlockHeader->blk_nr_item;
	ULONG				i, j;

    PAGED_CODE();

	if (pBlockHeader->blk_level < RFSD_LEAF_BLOCK_LEVEL || pBlockHeader->blk_level > RFSD_MAX_BLOCK_LEVEL)
		{ return FALSE; }

	// An internal node contains n keys and n + 1 references
	if (pBlockHeader->blk_level != RFSD_LEAF_BLOCK_LEVEL)
	{
		return sizeof(RFSD_BLOCK_HEAD) + countItems * sizeof(RFSD_KEY_ON_DISK)
			+ (countItems + 1) * sizeof(RFSD_DISK_NODE_REF) <= Vcb->BlockSize;
	}

	if (sizeof(RFSD_BLOCK_HEAD) + countItems * sizeof(RFSD_ITEM_HEAD) > Vcb->BlockSize)
		{ return FALSE; }

	for (i = 0; i < countItems; i++)
	{
		PRFSD_ITEM_HEAD		pItemHeader = (PRFSD_ITEM_HEAD) (pBlockBuffer + sizeof(RFSD_BLOCK_HEAD)) + i;
		RFSD_KEY_IN_MEMORY	Key;

		if ((ULONG) pItemHeader->ih_item_location + pItemHeader->ih_item_len > Vcb->BlockSize)
			{ return FALSE; }

		Key.k_type = 0;
		FillInMemoryKey(&(pItemHeader->ih_key), pItemHeader->ih_version, &Key);

		// The names of a directory item are stored backwards, from its end down to its entry headers
		if (Key.k_type == RFSD_KEY_TYPE_v2_DIRENTRY)
		{
			PRFSD_DENTRY_HEAD	pDentry		= (PRFSD_DENTRY_HEAD) (pBlockBuffer + pItemHeader->ih_item_location);
			ULONG				HeadersEnd	= pItemHeader->u.ih_entry_count * sizeof(RFSD_DENTRY_HEAD);
			ULONG				NameEnd		= pItemHeader->ih_item_len;

			if (HeadersEnd > NameEnd)
				{ return FALSE; }

			for (j = 0; j < pItemHeader->u.ih_entry_count; j++)
			{
				if (pDentry[j].deh_location < HeadersEnd || pDentry[j].deh_location > NameEnd)
					{ return FALSE; }
				NameEnd = pDentry[j].deh_location;
			}
		}
	}

	return TRUE;
}

/** 
 Returns the address of an allocated buffer (WHICH THE CALLER WILL BE RESPONSIBLE FOR FREEING!), filled with the contents of the given block number on disk.
 (This is an alternative interface to LoadBlock for the blocks of the tree; a damaged block is refused)
*/
PUCHAR
RfsdAllocateAndLoadBlock(
	IN	PRFSD_VCB			Vcb,
	IN	ULONG				BlockIndex)			// The ordinal block number to read
{
	// Allocate the return buffer (the caller will be responsible for freeing this!)
	PUCHAR pReturnBuffer = ExAllocatePoolWithTag(NonPagedPool, Vcb->BlockSize, RFSD_POOL_TAG);		// NOTE: for now, I'm switching this to non-paged, because i was getting crashes

    PAGED_CODE();

    if (!pReturnBuffer) 
		{ DbgBreak(); return NULL; }

	// Read the block in from disk, or from cache.
	if (!RfsdLoadBlock(Vcb, BlockIndex, pReturnBuffer))
	{
		// No disk has it: the reference is wrong.  Otherwise the disk may just have been unplugged.
		if (BlockIndex >= Vcb->SuperBlock->s_blocks_count) { RfsdReportDamage(Vcb); }
		DbgBreak(); ExFreePool(pReturnBuffer);  return NULL;
	}

	if (!RfsdIsTreeBlockValid(Vcb, pReturnBuffer))
	{
		RfsdPrint((DBG_ERROR, "RfsdAllocateAndLoadBlock: block %u of the tree is damaged\n", BlockIndex));
		RfsdReportDamage(Vcb);
		ExFreePool(pReturnBuffer);
		return NULL;
	}

	// Return the result to the caller.
	return pReturnBuffer;
}

/**
  Finds the item header inside a given leaf node block that matches a given key.

  STATUS_INVALID_HANDLE if the block given to search is invalid
  STATUS_NO_SUCH_MEMBER if the key is not found in the block given
*/
NTSTATUS
RfsdFindItemHeaderInBlock(
	 IN PRFSD_VCB			Vcb,
	 IN PRFSD_KEY_IN_MEMORY	pTargetKey,					// The key to match against
	 IN PUCHAR				pBlockBuffer,				// A filled disk block, provided by the caller
	 OUT PRFSD_ITEM_HEAD*	ppMatchingItemHeader,		// A pointer to a PRFSD_ITEM_HEAD.  The PRFSD_ITEM_HEAD will point to the item head matching Key, or NULL if there was no such item head in the given block.
	 IN	RFSD_KEY_COMPARISON (*fpComparisonFunction)(PRFSD_KEY_IN_MEMORY, PRFSD_KEY_IN_MEMORY)
	 )
{
	// Read the block header
	PRFSD_BLOCK_HEAD	pBlockHeader			= (PRFSD_BLOCK_HEAD) pBlockBuffer;
	PUCHAR				pItemHeaderListBuffer	= (PUCHAR) pBlockBuffer + sizeof(RFSD_BLOCK_HEAD);

    PAGED_CODE();

	*ppMatchingItemHeader = NULL;

	// Sanity check that the block (and therefore its header) is there
	if (!pBlockHeader) { return STATUS_INVALID_HANDLE; }
	ASSERT(pBlockHeader->blk_level == 1);
	
	// Search through the item headers to find one with a key matching pTargetKey
	{
		ULONG					idxCurrentItemHeader	= 0;
		PRFSD_ITEM_HEAD			pCurrentItemHeader		= NULL;
		RFSD_KEY_IN_MEMORY		CurrentItemKey;

		for(idxCurrentItemHeader = 0; idxCurrentItemHeader < pBlockHeader->blk_nr_item; idxCurrentItemHeader++)
		{
			// Grab the item header, and its key
			pCurrentItemHeader = (PRFSD_ITEM_HEAD) (pItemHeaderListBuffer + idxCurrentItemHeader * sizeof(RFSD_ITEM_HEAD));
					
			FillInMemoryKey(
				&( pCurrentItemHeader->ih_key ), pCurrentItemHeader->ih_version, 
				&( CurrentItemKey )	);											// <
			
			// Check if this item is the one being searched for
			if ( RFSD_KEYS_MATCH == (*fpComparisonFunction)( pTargetKey , &CurrentItemKey ) )
			{
				*ppMatchingItemHeader = pCurrentItemHeader;
				return STATUS_SUCCESS;
			}
		}

		// If a matching key was never found, simply return
		return STATUS_NO_SUCH_MEMBER;
	}	
}

/** 
Given an item's key, load the block, the item header, and the item buffer associated with the key. 

STATUS_INTERNAL_ERROR				if leaf node could not be reached
STATUS_NO_SUCH_MEMBER				if the item header could not be located
STATUS_INSUFFICIENT_RESOURCES		if the leaf node buffer could not be allocated

*/
NTSTATUS
RfsdLoadItem(
	IN	 PRFSD_VCB				Vcb,
	IN   PRFSD_KEY_IN_MEMORY	pItemKey,					// The key of the item to find
	OUT  PRFSD_ITEM_HEAD*		ppMatchingItemHeader,
	OUT  PUCHAR*				ppItemBuffer,				
	OUT  PUCHAR*				ppBlockBuffer,				// Block buffer, which backs the other output data structures.  The caller must free this (even in the case of an error)!
	OPTIONAL OUT PULONG			pBlockNumber,				// The ordinal disk block number at which the item was found
	IN	RFSD_KEY_COMPARISON (*fpComparisonFunction)(PRFSD_KEY_IN_MEMORY, PRFSD_KEY_IN_MEMORY)
	)
{
	NTSTATUS	Status;
	ULONG		LeafNodeBlockNumber;

    PAGED_CODE();

	// Clear the output pointers
	*ppItemBuffer = *ppBlockBuffer = NULL;
	*ppMatchingItemHeader = NULL;
	if (pBlockNumber) *pBlockNumber = 0;


	// Find the block number of the leaf node bock (on disk), that should contain the item w/ pItemKey	
	Status = NavigateToLeafNode(
		Vcb, pItemKey, Vcb->SuperBlock->s_root_block, 
		&(LeafNodeBlockNumber) 
	);	
	if (!NT_SUCCESS(Status)){ return STATUS_INTERNAL_ERROR; }
	if (pBlockNumber) *pBlockNumber = LeafNodeBlockNumber;


	// Load the block (which the caller must later free)
	*ppBlockBuffer = RfsdAllocateAndLoadBlock(Vcb, LeafNodeBlockNumber);
    if (!*ppBlockBuffer) { return STATUS_INSUFFICIENT_RESOURCES; }	


	// Get the item header and its information
	Status = RfsdFindItemHeaderInBlock(
		Vcb, pItemKey, *ppBlockBuffer,
		( ppMatchingItemHeader ),			//< 
		fpComparisonFunction
	); 
	if (Status == STATUS_NO_SUCH_MEMBER)		{ return STATUS_NO_SUCH_MEMBER; }
	if (!*ppMatchingItemHeader)					{ return STATUS_INTERNAL_ERROR; }
	
	// The item must lie within its block, otherwise the volume is damaged
	if ((ULONG) (*ppMatchingItemHeader)->ih_item_location + (*ppMatchingItemHeader)->ih_item_len > Vcb->BlockSize)
		{ RfsdReportDamage(Vcb); return STATUS_FILE_CORRUPT_ERROR; }

	// Setup the item buffer
	*ppItemBuffer = (PUCHAR) *ppBlockBuffer + (*ppMatchingItemHeader)->ih_item_location;

	return STATUS_SUCCESS;
}
