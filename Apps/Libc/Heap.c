// Heap.c — the allocator (stdlib.h, stage 2a; ADR-017). The heap is one region whose bounds ncc knows. It is cut into
// blocks, each with a header of 16 bytes, so what it gives out is aligned to 16 as on 64-bit Linux. The free blocks are
// kept in a list in address order, which is what lets a freed block join its neighbors. A block given out carries a
// tag that free and realloc check, and a pointer that fails the check stops the instance.
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "NcLibc.h"

typedef struct NcLibcBlock NcLibcBlock;

struct NcLibcBlock
{
  uint64_t sizeBytes; // the whole block, its header included: a multiple of 16
  uint64_t tag;       // in use: NC_LIBC_HEAP_IN_USE with the block's address; free: the next free block's address, or 0
};

constexpr uint64_t NC_LIBC_HEAP_HEADER_BYTES = 16;
constexpr uint64_t NC_LIBC_HEAP_BLOCK_BYTES_MIN = 32;

// The high bits are set and no address in the memory has them, so a tag in use is never a free block's link.
constexpr uint64_t NC_LIBC_HEAP_IN_USE = 0xA110C0DE00000000UL;

static bool g_heapReady;
static NcLibcBlock* g_freeFirst;

static uint64_t HeapBegin(void)
{
  return (uint64_t)(uintptr_t)__nc_heap_begin();
}

static uint64_t HeapEnd(void)
{
  return (uint64_t)(uintptr_t)__nc_heap_end();
}

static NcLibcBlock* BlockAt(uint64_t _address)
{
  return (NcLibcBlock*)(uintptr_t)_address;
}

static uint64_t AddressOf(const NcLibcBlock* _block)
{
  return (uint64_t)(uintptr_t)_block;
}

/// The heap begins as one free block, the first time anything is asked of it.
static void MakeReady(void)
{
  if (g_heapReady)
  {
    return;
  }
  g_heapReady = true;
  const uint64_t begin = HeapBegin();
  const uint64_t end = HeapEnd();
  if (end - begin < NC_LIBC_HEAP_BLOCK_BYTES_MIN)
  {
    return;
  }
  g_freeFirst = BlockAt(begin);
  g_freeFirst->sizeBytes = end - begin;
  g_freeFirst->tag = 0;
}

static NcLibcBlock* NextFree(const NcLibcBlock* _block)
{
  return BlockAt(_block->tag);
}

[[noreturn]] static void StopForMisuse(void)
{
  NcLibcFlushOutput();
  __nc_stop(NC_LIBC_HEAP_MISUSE_CODE);
}

/// The block a pointer from malloc heads, or the instance stops: the pointer must lie in the heap where a block's
/// space begins, and the block must be in use.
static NcLibcBlock* CheckedBlock(void* _pointer)
{
  MakeReady();
  const uint64_t address = (uint64_t)(uintptr_t)_pointer;
  const uint64_t begin = HeapBegin();
  const uint64_t end = HeapEnd();
  if (address < begin + NC_LIBC_HEAP_HEADER_BYTES || address >= end || (address - begin) % NC_LIBC_HEAP_HEADER_BYTES != 0)
  {
    StopForMisuse();
  }
  NcLibcBlock* block = BlockAt(address - NC_LIBC_HEAP_HEADER_BYTES);
  if (block->tag != (NC_LIBC_HEAP_IN_USE ^ AddressOf(block)) || block->sizeBytes < NC_LIBC_HEAP_BLOCK_BYTES_MIN ||
      block->sizeBytes > end - AddressOf(block))
  {
    StopForMisuse();
  }
  return block;
}

/// The size of the block that holds `_byteCount` bytes, or 0 when no block in this heap could.
static uint64_t BlockBytesFor(size_t _byteCount)
{
  if (_byteCount > HeapEnd() - HeapBegin())
  {
    return 0;
  }
  const uint64_t bytes = (((uint64_t)_byteCount + 15) & ~(uint64_t)15) + NC_LIBC_HEAP_HEADER_BYTES;
  return bytes < NC_LIBC_HEAP_BLOCK_BYTES_MIN ? NC_LIBC_HEAP_BLOCK_BYTES_MIN : bytes;
}

void* malloc(size_t _byteCount)
{
  MakeReady();
  const uint64_t needs = BlockBytesFor(_byteCount);
  if (needs == 0)
  {
    return NULL;
  }
  // The first free block that is large enough, in address order.
  NcLibcBlock* previous = NULL;
  NcLibcBlock* block = g_freeFirst;
  while (block != NULL && block->sizeBytes < needs)
  {
    previous = block;
    block = NextFree(block);
  }
  if (block == NULL)
  {
    return NULL;
  }
  NcLibcBlock* next = NextFree(block);
  if (block->sizeBytes - needs >= NC_LIBC_HEAP_BLOCK_BYTES_MIN)
  {
    // What is left over stays free, in the same place in the list.
    NcLibcBlock* rest = BlockAt(AddressOf(block) + needs);
    rest->sizeBytes = block->sizeBytes - needs;
    rest->tag = AddressOf(next);
    block->sizeBytes = needs;
    next = rest;
  }
  if (previous == NULL)
  {
    g_freeFirst = next;
  }
  else
  {
    previous->tag = AddressOf(next);
  }
  block->tag = NC_LIBC_HEAP_IN_USE ^ AddressOf(block);
  return (void*)(uintptr_t)(AddressOf(block) + NC_LIBC_HEAP_HEADER_BYTES);
}

void free(void* _block)
{
  if (_block == NULL)
  {
    return;
  }
  NcLibcBlock* block = CheckedBlock(_block);
  // Its place in the list, in address order, between `previous` and `next`.
  NcLibcBlock* previous = NULL;
  NcLibcBlock* next = g_freeFirst;
  while (next != NULL && AddressOf(next) < AddressOf(block))
  {
    previous = next;
    next = NextFree(next);
  }
  block->tag = AddressOf(next);
  if (next != NULL && AddressOf(block) + block->sizeBytes == AddressOf(next))
  {
    block->sizeBytes += next->sizeBytes;
    block->tag = next->tag;
  }
  if (previous == NULL)
  {
    g_freeFirst = block;
  }
  else if (AddressOf(previous) + previous->sizeBytes == AddressOf(block))
  {
    previous->sizeBytes += block->sizeBytes;
    previous->tag = block->tag;
  }
  else
  {
    previous->tag = AddressOf(block);
  }
}

void* calloc(size_t _count, size_t _byteCount)
{
  if (_byteCount != 0 && _count > SIZE_MAX / _byteCount)
  {
    return NULL;
  }
  const size_t total = _count * _byteCount;
  void* block = malloc(total);
  if (block != NULL)
  {
    memset(block, 0, total);
  }
  return block;
}

void* realloc(void* _block, size_t _byteCount)
{
  if (_block == NULL)
  {
    return malloc(_byteCount);
  }
  NcLibcBlock* block = CheckedBlock(_block);
  if (_byteCount == 0)
  {
    free(_block);
    return NULL;
  }
  const uint64_t needs = BlockBytesFor(_byteCount);
  if (needs != 0 && needs <= block->sizeBytes)
  {
    return _block;
  }
  void* moved = malloc(_byteCount);
  if (moved != NULL)
  {
    memcpy(moved, _block, block->sizeBytes - NC_LIBC_HEAP_HEADER_BYTES);
    free(_block);
  }
  return moved;
}
