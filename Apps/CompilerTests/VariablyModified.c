// Apps/CompilerTests/VariablyModified.c
//
// Variably modified types (C23 6.7.6.2), as a compiler test (ADR-015, ADR-023): pointers to arrays whose size is a value
// of the running program, parameters that are arrays of them, `[*]` in a prototype, `sizeof` worked out as the program
// runs, a typedef whose size stays where it was made, and what moves a pointer to one. No object is a variable length
// array. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 96
// expect output: 32
// expect output: 32
// expect output: 8
// expect output: 32
// expect output: 8
// expect output: 23
// expect output: 138
// expect output: 11
// expect output: 20
// expect output: 13
// expect output: 23
// expect output: 32
// expect output: 32
// expect output: 1
// expect output: 1
// expect output: 12
// expect output: 21
// expect output: 12
// expect output: 24
// expect output: 7
// expect output: 36
// expect output: 12
// expect output: 123
// expect output: 48
// expect output: 16
// expect output: 48
// expect output: 80
// expect output: 111
// expect output: 16
// expect output: 16
// expect output: 8
// expect output: 24
// expect output: 3
// expect output: 5
// expect output: 8
// expect output: 6
// expect output: 13
// expect output: 21
// expect output: 32
// expect output: 12
// expect output: 32
// expect output: 16
// expect output: 28
// expect output: 1
#include <stdlib.h>

#include "Print.h"

static int g_sizeCalls;

static int Counted(int _value)
{
  ++g_sizeCalls;
  return _value;
}

static void Fill(int _rowCount, int _columnCount, double _a[*][*]);

static void Fill(int _rowCount, int _columnCount, double _a[_rowCount][_columnCount])
{
  for (int row = 0; row < _rowCount; ++row)
  {
    for (int column = 0; column < _columnCount; ++column)
    {
      _a[row][column] = row * 10 + column;
    }
  }
}

static long Sum(int _rowCount, int _columnCount, double _a[_rowCount][_columnCount])
{
  double total = 0;
  for (int row = 0; row < _rowCount; ++row)
  {
    for (int column = 0; column < _columnCount; ++column)
    {
      total += _a[row][column];
    }
  }
  return (long)total;
}

// The sizes of a parameter that is an array are evaluated on entry, in the order of the parameters, even where the
// adjustment to a pointer leaves them nothing to size.
static long Probe(int _count, int _a[Counted(_count)], double _b[Counted(2)][Counted(_count)])
{
  _a[0] = 1;
  return (long)sizeof(_b[0]);
}

static long KeepAndSize(int _width, int (*_next)[_width])
{
  static int (*kept)[_width];
  if (_next != 0)
  {
    kept = _next;
  }
  return (long)sizeof *kept;
}

int main(void)
{
  int rowCount = 3;
  int columnCount = 4;

  // A matrix from the heap, reached as a pointer to its rows.
  double (*grid)[columnCount] = (double (*)[columnCount])malloc(sizeof(double[rowCount][columnCount]));
  Fill(rowCount, columnCount, grid);
  PrintNumber((long)sizeof(double[rowCount][columnCount]));
  PrintNumber((long)sizeof *grid);
  PrintNumber((long)sizeof grid[1]);
  PrintNumber((long)sizeof grid[1][2]);
  PrintNumber((long)sizeof(double[columnCount]));
  PrintNumber((long)sizeof grid);
  PrintNumber((long)grid[2][3]);
  PrintNumber(Sum(rowCount, columnCount, grid));

  // What moves a pointer to a row moves it by a row.
  double (*row)[columnCount] = grid;
  row++;
  PrintNumber((long)(*row)[1]);
  row += 1;
  PrintNumber((long)(*row)[0]);
  --row;
  PrintNumber((long)row[0][3]);
  PrintNumber((long)(*(grid + 2))[3]);
  PrintNumber((char*)(grid + 1) - (char*)grid);
  PrintNumber((char*)row - (char*)grid);
  PrintNumber(row == grid + 1);
  PrintNumber(row < grid + 2);
  PrintNumber((long)(*((grid + 3) - 2))[2]);
  row = grid + 2;
  row--;
  PrintNumber((long)row[1][1]);

  // A typedef keeps the size it was made with.
  int count = 3;
  typedef int Row[count];
  count = 5;
  PrintNumber((long)sizeof(Row));
  PrintNumber((long)sizeof(Row[2]));
  Row* rows = (Row*)calloc(4, sizeof(Row));
  rows[2][1] = 7;
  PrintNumber(((int*)rows)[2 * 3 + 1]);
  PrintNumber((char*)(rows + 3) - (char*)rows);
  PrintNumber((long)sizeof rows[0]);
  free(rows);

  // Three dimensions.
  int pages = 2;
  int lines = 3;
  int columns = 4;
  int (*cube)[lines][columns] = (int (*)[lines][columns])malloc(sizeof(int[pages][lines][columns]));
  for (int page = 0; page < pages; ++page)
  {
    for (int line = 0; line < lines; ++line)
    {
      for (int column = 0; column < columns; ++column)
      {
        cube[page][line][column] = page * 100 + line * 10 + column;
      }
    }
  }
  PrintNumber(cube[1][2][3]);
  PrintNumber((long)sizeof *cube);
  PrintNumber((long)sizeof cube[0][1]);
  PrintNumber((char*)&cube[1] - (char*)cube);
  PrintNumber((char*)&cube[1][2] - (char*)cube);
  PrintNumber((*(cube + 1))[1][1]);
  free(cube);

  // An operand of `sizeof` that has a variable length array type is evaluated.
  int (*walker)[columnCount] = (int (*)[columnCount])calloc(2, sizeof(int[columnCount]));
  int (*start)[columnCount] = walker;
  PrintNumber((long)sizeof *walker++);
  PrintNumber((char*)walker - (char*)start);
  PrintNumber((long)sizeof walker);
  free(start);

  // The sizes of the types a declaration, a cast and a parameter list hold are each evaluated once.
  int values[2] = {0, 0};
  double more[2][3] = {{0, 0, 0}, {0, 0, 0}};
  g_sizeCalls = 0;
  PrintNumber(Probe(3, values, more));
  PrintNumber(g_sizeCalls);
  void* raw = grid;
  double (*again)[Counted(columnCount)] = (double (*)[Counted(columnCount)])raw;
  PrintNumber(g_sizeCalls);
  PrintNumber((long)sizeof(int[Counted(2)]));
  PrintNumber(g_sizeCalls);
  PrintNumber((long)again[1][3]);

  // The type of an initializer, and of an expression.
  auto inferred = grid;
  PrintNumber((long)inferred[2][1]);
  PrintNumber((long)sizeof *inferred);
  typeof(grid) copy = grid + 1;
  PrintNumber((long)copy[0][2]);
  PrintNumber((long)sizeof copy[0]);

  // A pointer to a variable length array may be static, and its size is the one of the call.
  int (*four)[4] = (int (*)[4])calloc(1, sizeof(int[4]));
  PrintNumber(KeepAndSize(4, four));
  PrintNumber(KeepAndSize(7, 0));
  free(four);

  // A jump out of the scope of such a pointer, and past one that has been left.
  int found = -1;
  for (int index = 0; index < rowCount; ++index)
  {
    double (*current)[columnCount] = grid + index;
    if ((*current)[0] == 10)
    {
      found = index;
      goto done;
    }
  }
done:
  PrintNumber(found);
  free(grid);
  return 0;
}
