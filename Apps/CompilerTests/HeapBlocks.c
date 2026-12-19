// Apps/CompilerTests/HeapBlocks.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 4950
// expect output: 1
// expect output: 0
// expect output: 499500
// expect output: 1
// expect output: 1
// expect output: 10000
#include <stdint.h>
#include <stdlib.h>

#include "Print.h"

typedef struct Node Node;

struct Node
{
  long value;
  Node* next;
};

int main(void)
{
  // An array from the heap, filled and summed.
  long* values = malloc(100 * sizeof(long));
  long sum = 0;
  for (long index = 0; index < 100; ++index)
  {
    values[index] = index;
  }
  for (long index = 0; index < 100; ++index)
  {
    sum += values[index];
  }
  PrintNumber(sum);
  PrintNumber((long)((uintptr_t)values % 16 == 0));
  free(values);

  // calloc gives zeros, even where a freed block has been written.
  unsigned char* zeros = calloc(64, 4);
  long nonZero = 0;
  for (int index = 0; index < 256; ++index)
  {
    nonZero += zeros[index] != 0;
  }
  PrintNumber(nonZero);
  free(zeros);

  // realloc keeps what was written as the block grows.
  int* grown = NULL;
  for (int count = 1; count <= 1000; ++count)
  {
    grown = realloc(grown, (size_t)count * sizeof(int));
    grown[count - 1] = count - 1;
  }
  long total = 0;
  for (int index = 0; index < 1000; ++index)
  {
    total += grown[index];
  }
  PrintNumber(total);
  free(grown);

  // A list of blocks that are freed out of order and asked for again.
  Node* first = NULL;
  for (long index = 0; index < 50; ++index)
  {
    Node* node = malloc(sizeof(Node));
    node->value = index;
    node->next = first;
    first = node;
  }
  long ordered = 1;
  long expected = 49;
  for (Node* node = first; node != NULL; node = node->next)
  {
    ordered = ordered && node->value == expected;
    --expected;
  }
  PrintNumber(ordered);
  while (first != NULL)
  {
    Node* next = first->next;
    free(first);
    first = next;
  }
  free(NULL);
  PrintNumber(1);

  // Many short lives: each block is freed before the next is asked for.
  long lives = 0;
  for (int index = 0; index < 10000; ++index)
  {
    char* block = malloc((size_t)(index % 200) + 1);
    block[0] = 'x';
    lives += block[0] == 'x';
    free(block);
  }
  PrintNumber(lives);
  return 0;
}
