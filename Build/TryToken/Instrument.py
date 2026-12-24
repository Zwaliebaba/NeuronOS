"""Temporary, never merged: has the port say what failed."""
p = "Platform/Windows/WindowsPort.cpp"
s = open(p, encoding="utf-8").read()
def r(a, b):
    global s
    assert s.count(a) == 1, a
    s = s.replace(a, b)
s = s.replace('#include "pch.h"', '#include "pch.h"\n', 1)
r("// The request to stop arrives on a thread", '''void SayTried(const char* _what, unsigned _one, unsigned _error)
{
  std::string line = std::string(_what) + " " + std::to_string(_one) + " " + std::to_string(_error) + "\\r\\n";
  const HANDLE file = CreateFileW(L"D:\\\\a\\\\tried.txt", FILE_APPEND_DATA, 7, nullptr, OPEN_ALWAYS, 0, nullptr);
  DWORD n = 0;
  WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &n, nullptr);
  CloseHandle(file);
  SetLastError(_error);
}

// The request to stop arrives on a thread''')
r("  if (FAILED(made))\n    return std::unexpected(PortFault::Failed);", '  if (FAILED(made))\n    SayTried("profile", 0, static_cast<unsigned>(made));\n  if (FAILED(made))\n    return std::unexpected(PortFault::Failed);')
r("  const DWORD startError = started ? ERROR_SUCCESS : GetLastError();",
  '  const DWORD startError = started ? ERROR_SUCCESS : GetLastError();\n  SayTried(asksSecurityKeys ? "ask: prepared" : "start: prepared", prepared, startError);')
r("  const DWORD error = GetLastError();\n  if (process->wait != nullptr)", '  const DWORD error = GetLastError();\n  SayTried("after its making", isHeld, error);\n  if (process->wait != nullptr)')
r("  if (!CloseProfileFolder(profiles, _container.Get()) || !CloseProfileKey(_name) || !GrantProgram(_path, _container.Get()))\n    return std::unexpected(PortFault::Failed);",
  '''  const auto step = [](const char* _what, bool _isDone)
  {
    if (!_isDone)
      SayTried(_what, 0, GetLastError());
    return _isDone;
  };
  if (!step("folder", CloseProfileFolder(profiles, _container.Get())) || !step("key", CloseProfileKey(_name)) || !step("program", GrantProgram(_path, _container.Get())))
    return std::unexpected(PortFault::Failed);''')
r("    CloseHandle(own);\n    TOKEN_MANDATORY_LABEL label", '    SayTried("token", made, GetLastError());\n    CloseHandle(own);\n    TOKEN_MANDATORY_LABEL label')
open(p, "w", encoding="utf-8", newline="").write(s)
