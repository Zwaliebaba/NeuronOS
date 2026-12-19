// Output.c — writing text to the console (stdio.h, stage 1). Standard output is gathered and handed over when it
// fills, when it is flushed and when the program ends; standard error is handed over at once.
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "Nc/NcConsole.h"
#include "NcLibc.h"

constexpr uint32_t NC_LIBC_OUTPUT_BYTES = 4096;

static uint8_t g_output[NC_LIBC_OUTPUT_BYTES];
static uint32_t g_outputCount;

static void WriteStream(NcConsoleStream _stream, const uint8_t* _bytes, uint32_t _byteCount)
{
  // A console that refuses has nowhere to say so: what was written is dropped, as a closed stream drops it.
  const NcResult result = NcConsoleWrite(NC_IMPORT(NcConsole), _stream, _bytes, _byteCount);
  (void)result;
}

void NcLibcFlushOutput(void)
{
  if (g_outputCount != 0)
  {
    WriteStream(NcConsoleStreamOutput, g_output, g_outputCount);
    g_outputCount = 0;
  }
}

int fputc(int _character, FILE* _stream)
{
  uint8_t byte = (uint8_t)_character;
  if (_stream == stderr)
  {
    WriteStream(NcConsoleStreamError, &byte, 1);
    return byte;
  }
  if (_stream != stdout)
  {
    return EOF;
  }
  if (g_outputCount == NC_LIBC_OUTPUT_BYTES)
  {
    NcLibcFlushOutput();
  }
  g_output[g_outputCount] = byte;
  ++g_outputCount;
  return byte;
}

int putc(int _character, FILE* _stream)
{
  return fputc(_character, _stream);
}

int putchar(int _character)
{
  return fputc(_character, stdout);
}

int fputs(const char* restrict _text, FILE* restrict _stream)
{
  for (const char* next = _text; *next != 0; ++next)
  {
    if (fputc(*next, _stream) == EOF)
    {
      return EOF;
    }
  }
  return 0;
}

int puts(const char* _text)
{
  if (fputs(_text, stdout) == EOF)
  {
    return EOF;
  }
  return putchar('\n') == EOF ? EOF : 0;
}

int fflush(FILE* _stream)
{
  if (_stream == stdout || _stream == nullptr)
  {
    NcLibcFlushOutput();
  }
  return 0;
}
