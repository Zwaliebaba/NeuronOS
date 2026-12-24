"""Temporary, never merged: has the port say what failed."""
p = "Platform/Windows/WindowsPort.cpp"
s = open(p, encoding="utf-8").read()
def r(a, b):
    global s
    assert s.count(a) == 1, a
    s = s.replace(a, b)
s = s.replace('#include "pch.h"', '#include "pch.h"\n#include <cstdio>', 1)
r("  const DWORD startError = started ? ERROR_SUCCESS : GetLastError();",
  '  const DWORD startError = started ? ERROR_SUCCESS : GetLastError();\n  fprintf(stderr, "   prepared %d, error %lu\\n", prepared, startError);')
r("  const DWORD error = GetLastError();\n  if (process->wait != nullptr)", '  const DWORD error = GetLastError();\n  fprintf(stderr, "   after its making %lu, held %d\\n", error, isHeld);\n  if (process->wait != nullptr)')
r("    if (const auto ready = PrepareContainer(containerName, path, container); !ready)\n", '    if (const auto ready = PrepareContainer(containerName, path, container); !ready && fprintf(stderr, "   no container %lu\\n", GetLastError()) > 0)\n')
r("    CloseHandle(own);\n    TOKEN_MANDATORY_LABEL label", '    const DWORD why = GetLastError();\n    fprintf(stderr, "   token %d %lu\\n", made, why);\n    CloseHandle(own);\n    TOKEN_MANDATORY_LABEL label')
open(p, "w", encoding="utf-8", newline="").write(s)
