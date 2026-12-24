// Which lowered token starts a process, and what that process then is. Temporary, never merged.
#include <windows.h>
#include <sddl.h>
#include <array>
#include <cstdio>
#include <string>
#include <vector>
#pragma comment(lib, "advapi32.lib")
using Sid = std::array<BYTE, SECURITY_MAX_SID_SIZE>;
static Sid Known(WELL_KNOWN_SID_TYPE t) { Sid s{}; DWORD n = sizeof(s); CreateWellKnownSid(t, nullptr, s.data(), &n); return s; }
struct User { TOKEN_USER u; Sid s; };
struct Owner { TOKEN_OWNER o; Sid s; };
struct Label { TOKEN_MANDATORY_LABEL l; Sid s; };
static int Look()
{
  HANDLE t; DWORD n; User u{}; Owner o{}; Label l{}; BOOL admin = TRUE; struct { TOKEN_PRIVILEGES p; LUID_AND_ATTRIBUTES m[64]; } p{};
  OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t);
  GetTokenInformation(t, TokenUser, &u, sizeof u, &n); GetTokenInformation(t, TokenOwner, &o, sizeof o, &n);
  GetTokenInformation(t, TokenIntegrityLevel, &l, sizeof l, &n); GetTokenInformation(t, TokenPrivileges, &p, sizeof p, &n);
  Sid a = Known(WinBuiltinAdministratorsSid); CheckTokenMembership(nullptr, a.data(), &admin);
  const DWORD level = *GetSidSubAuthority(l.l.Label.Sid, *GetSidSubAuthorityCount(l.l.Label.Sid) - 1);
  LPWSTR dacl = nullptr; std::vector<BYTE> d(4096); GetTokenInformation(t, TokenDefaultDacl, d.data(), 4096, &n);
  SECURITY_DESCRIPTOR sd; InitializeSecurityDescriptor(&sd, 1); SetSecurityDescriptorDacl(&sd, TRUE, reinterpret_cast<TOKEN_DEFAULT_DACL*>(d.data())->DefaultDacl, FALSE);
  ConvertSecurityDescriptorToStringSecurityDescriptorW(&sd, 1, DACL_SECURITY_INFORMATION, &dacl, nullptr);
  printf("    runs: owner %s, admin %d, level %lx, privileges %lu, default dacl %ls\n", EqualSid(u.u.User.Sid, o.o.Owner) ? "itself" : "another", admin, level, p.p.PrivilegeCount, dacl);
  fflush(stdout); return 0;
}
int wmain(int c, wchar_t** v)
{
  if (c > 1) return Look();
  Look();
  std::array<wchar_t, MAX_PATH> path{}, sys{}; GetModuleFileNameW(nullptr, path.data(), MAX_PATH); GetSystemDirectoryW(sys.data(), MAX_PATH);
  for (int access = 0; access < 2; ++access) for (int lua = 0; lua < 2; ++lua) for (int deny = 0; deny < 2; ++deny) for (int own = 0; own < 2; ++own) for (int port = 0; port < 2; ++port)
  {
    if (lua && own) continue;
    printf("access %s, lua %d, administrators named %d, owner set %d, as the port %d\n", access ? "all" : "few", lua, deny, own, port); fflush(stdout);
    HANDLE me = nullptr, low = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), access ? TOKEN_ALL_ACCESS : TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT, &me)) { printf("  open %lu\n", GetLastError()); continue; }
    Sid admins = Known(WinBuiltinAdministratorsSid), medium = Known(WinMediumLabelSid); SID_AND_ATTRIBUTES d{admins.data(), 0};
    if (!CreateRestrictedToken(me, DISABLE_MAX_PRIVILEGE | (lua ? LUA_TOKEN : 0), deny, deny ? &d : nullptr, 0, nullptr, 0, nullptr, &low)) { printf("  CreateRestrictedToken %lu\n", GetLastError()); continue; }
    DWORD n; User u{}; GetTokenInformation(me, TokenUser, &u, sizeof u, &n);
    std::array<BYTE, 512> aclRoom{}; auto* acl = reinterpret_cast<ACL*>(aclRoom.data()); InitializeAcl(acl, 512, ACL_REVISION); AddAccessAllowedAce(acl, ACL_REVISION, GENERIC_ALL, u.u.User.Sid);
    if (own)
    {
      TOKEN_OWNER o{u.u.User.Sid}; if (!SetTokenInformation(low, TokenOwner, &o, sizeof o)) printf("  owner %lu\n", GetLastError());
      TOKEN_DEFAULT_DACL dd{acl}; if (!SetTokenInformation(low, TokenDefaultDacl, &dd, sizeof dd)) printf("  dacl %lu\n", GetLastError());
    }
    TOKEN_MANDATORY_LABEL label{{medium.data(), SE_GROUP_INTEGRITY}};
    if (!SetTokenInformation(low, TokenIntegrityLevel, &label, sizeof label + GetLengthSid(medium.data()))) { printf("  integrity %lu\n", GetLastError()); continue; }
    SECURITY_DESCRIPTOR sd; InitializeSecurityDescriptor(&sd, 1); SetSecurityDescriptorDacl(&sd, TRUE, acl, FALSE); SECURITY_ATTRIBUTES sa{sizeof sa, &sd, FALSE};
    std::wstring cmd = L"\"" + std::wstring(path.data()) + L"\" look"; STARTUPINFOW si{}; si.cb = sizeof si; si.dwFlags = STARTF_USESTDHANDLES;
    HANDLE out; DuplicateHandle(GetCurrentProcess(), GetStdHandle(STD_OUTPUT_HANDLE), GetCurrentProcess(), &out, 0, TRUE, DUPLICATE_SAME_ACCESS); si.hStdOutput = si.hStdError = out;
    std::wstring env; for (const wchar_t* name : {L"LOCALAPPDATA", L"SystemRoot", L"TEMP", L"TMP"}) { wchar_t b[MAX_PATH]; GetEnvironmentVariableW(name, b, MAX_PATH); env += std::wstring(name) + L"=" + b; env.push_back(0); } env.push_back(0);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessAsUserW(low, path.data(), cmd.data(), port ? &sa : nullptr, port ? &sa : nullptr, TRUE, DETACHED_PROCESS | CREATE_UNICODE_ENVIRONMENT, port ? env.data() : nullptr, port ? sys.data() : nullptr, &si, &pi)) { printf("  CreateProcessAsUser %lu\n", GetLastError()); fflush(stdout); continue; }
    WaitForSingleObject(pi.hProcess, 10000); DWORD code = 0; GetExitCodeProcess(pi.hProcess, &code); printf("  ended %lx\n", code); fflush(stdout);
  }
}
