// Windows OS-sandbox backend: AppContainer + Job Object.
//
// A process cannot move itself into an AppContainer, so a run with
// --sandbox-os on Windows becomes two processes: this (unsandboxed)
// interpreter loads the policy, grants the sandbox identity the filesystem
// access the policy promises, and relaunches the same executable with the
// same options inside the container. The relaunched process verifies its own
// token is an AppContainer token (fail closed otherwise) and runs the script;
// every process it creates inherits the container, and the whole tree dies
// with the launcher through a kill-on-close job object. Constraints the
// mechanism cannot express (an executable allowlist) fail the run instead of
// being ignored.
//
// Minimum platform: Windows 10 (AppContainer SIDs, derived container names,
// nested job objects).

#ifdef _WIN32
#include "sandbox.h"

#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <userenv.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <io.h>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "userenv.lib")

namespace lang {
namespace cli {

namespace {

// Local UTF-8 to UTF-16 conversion (policy paths and the module's own strings
// are UTF-8; the Win32 process/ACL APIs need UTF-16).
std::wstring WideFromUtf8(const std::string &utf8) {
  if (utf8.empty()) {
    return std::wstring();
  }
  const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
  if (len <= 0) {
    return std::wstring();
  }
  std::wstring out(static_cast<size_t>(len), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), out.data(), len);
  out.resize(static_cast<size_t>(len));
  return out;
}

std::string Utf8FromWide(const std::wstring &wide) {
  if (wide.empty()) {
    return std::string();
  }
  const int len =
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
  if (len <= 0) {
    return std::string();
  }
  std::string out(static_cast<size_t>(len), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()), out.data(), len, nullptr, nullptr);
  out.resize(static_cast<size_t>(len));
  return out;
}

std::string LastErrorText(const char *what, DWORD err) {
  char buf[192];
  std::snprintf(buf, sizeof(buf), "%s (win32 error %lu)", what, static_cast<unsigned long>(err));
  return buf;
}

// Runs CheckNetIsolation with one LoopbackExempt operation on the container
// identity and returns the tool's exit code (0 = done), or -1 when the tool
// itself could not run. The loopback exemption list is the one place
// Windows lets an AppContainer reach 127.0.0.1 and ::1; writing it is a
// machine-wide change only an elevated token may make.
int RunLoopbackExempt(bool add, const std::wstring &sidText) {
  wchar_t tool[MAX_PATH + 32];
  const UINT len = GetSystemDirectoryW(tool, MAX_PATH);
  if (len == 0 || len > MAX_PATH) {
    return -1;
  }
  std::wstring exe = std::wstring(tool, len) + L"\\CheckNetIsolation.exe";
  std::wstring args = L"\"" + exe + L"\" LoopbackExempt " + (add ? L"-a" : L"-d") + L" -p=" + sidText;
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::vector<wchar_t> cmdline(args.begin(), args.end());
  cmdline.push_back(L'\0');
  if (!CreateProcessW(exe.c_str(), cmdline.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
                      &pi)) {
    return -1;
  }
  CloseHandle(pi.hThread);
  WaitForSingleObject(pi.hProcess, 15000);
  DWORD code = static_cast<DWORD>(-1);
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  return static_cast<int>(code);
}

// The container name is policy-derived (digest text), so the same policy
// maps to the same sandbox identity and the granted entries stay reusable.
std::wstring ContainerNameForPolicy(const std::string &policyPath) {
  // Fold the whole policy path into the name: two runs with the same policy
  // file land on one identity, different policies never share one.
  std::wstring name = L"ALang.Sandbox.";
  unsigned long long hash = 1469598103934665603ULL;
  for (unsigned char c : policyPath) {
    hash = (hash ^ c) * 1099511628211ULL;
  }
  wchar_t hex[24];
  swprintf(hex, 24, L"%016llX", hash);
  name += hex;
  return name;
}

// The sandboxed child refuses to run script code unless its own token is an
// AppContainer token; the environment cannot grant that.
bool ProcessInsideAppContainer() {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
    return false;
  }
  DWORD isContainer = 0;
  DWORD returnLen = 0;
  const BOOL ok = GetTokenInformation(token, TokenIsAppContainer, &isContainer, sizeof(isContainer), &returnLen);
  CloseHandle(token);
  return ok && isContainer != 0;
}

struct AclPatch {
  std::wstring path;
  PSID sid;
  DWORD accessMask;
  bool allow;
};

// Adds one inheritable trustee ACE to a path's DACL and propagates it through
// the subtree. Returns false when the entry cannot be written (the caller
// fails closed). *errCode carries the win32 error of the failing call so the
// caller reports the real cause: the trace through this function ends with
// LocalFree, which does not preserve GetLastError.
bool GrantPathAccess(const std::wstring &path, PSID sid, DWORD accessMask, bool allow, int *errCode) {
  PACL oldDacl = nullptr;
  PSECURITY_DESCRIPTOR sd = nullptr;
  const DWORD getRc = GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                            &oldDacl, nullptr, &sd);
  if (getRc != ERROR_SUCCESS) {
    if (errCode != nullptr) {
      *errCode = static_cast<int>(getRc);
    }
    return false;
  }
  EXPLICIT_ACCESSW ea{};
  ea.grfAccessPermissions = accessMask;
  ea.grfAccessMode = allow ? GRANT_ACCESS : DENY_ACCESS;
  ea.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
  ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
  ea.Trustee.ptstrName = reinterpret_cast<LPWCH>(sid);
  PACL newDacl = nullptr;
  const DWORD setEntriesRc = SetEntriesInAclW(1, &ea, oldDacl, &newDacl);
  LocalFree(sd);
  if (setEntriesRc != ERROR_SUCCESS) {
    if (errCode != nullptr) {
      *errCode = static_cast<int>(setEntriesRc);
    }
    return false;
  }
  const DWORD setRc = SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                            nullptr, nullptr, newDacl, nullptr);
  LocalFree(newDacl);
  if (setRc != ERROR_SUCCESS) {
    if (errCode != nullptr) {
      *errCode = static_cast<int>(setRc);
    }
    return false;
  }
  return true;
}

// The launcher must write the DACL of every granted path and the Low label of
// every write path. A UAC filtered token (schtasks default, non-elevated CI
// agents) carries the Administrators membership as deny-only, so those writes
// fail on a tree owned by Administrators - the filter grants no channel to
// self-authorize WRITE_DAC or the ownership check the label write needs. The
// error text points at the two working remedies instead of leaving a bare
// win32 code.
const char *kGrantDeniedHint =
  " (this session's token cannot modify the ACL of a tree it does not own; "
  "run elevated - scheduled tasks: /RL HIGHEST - or move the checkout under a user-owned path)";

// Grants (or revokes) the sandbox identity's ACE on a window object (a
// window station or desktop). The object is opened by name and changed
// through the user-object security calls: the named security-info form
// fails with access denied on the interactive window station even for an
// elevated token of the logged-on user, while the handle form carries the
// caller's own station access.
// *errCode carries the win32 error of the failing call so the caller reports
// the real cause.
// The trustee write modes: a grant adds an allow entry, a deny adds an
// access-denied entry (authz places deny entries ahead of the existing
// allows), and a revoke removes the trustee's entries from the object.
enum class TrusteeMode { Grant, Deny, Revoke };

bool SetNamedObjectTrustee(const wchar_t *name, PSID sid, DWORD accessMask, TrusteeMode mode, int *errCode) {
  const std::wstring fullName(name);
  const size_t slash = fullName.find(L'\\');
  const bool isDesktop = slash != std::wstring::npos;
  HANDLE object = nullptr;
  if (isDesktop) {
    object = OpenDesktopW(fullName.c_str() + slash + 1, 0, FALSE, READ_CONTROL | WRITE_DAC | DESKTOP_READOBJECTS);
  } else {
    object = OpenWindowStationW(fullName.c_str(), FALSE, READ_CONTROL | WRITE_DAC);
  }
  if (object == nullptr) {
    if (errCode != nullptr) {
      *errCode = static_cast<int>(GetLastError());
    }
    return false;
  }
  auto closeObject = [&]() {
    if (isDesktop) {
      CloseDesktop(static_cast<HDESK>(object));
    } else {
      CloseWindowStation(static_cast<HWINSTA>(object));
    }
  };
  // The first query with no buffer returns the size of the descriptor.
  SECURITY_INFORMATION queryInfo = DACL_SECURITY_INFORMATION;
  DWORD needed = 0;
  GetUserObjectSecurity(object, &queryInfo, nullptr, 0, &needed);
  std::vector<unsigned char> buffer(needed > sizeof(SECURITY_DESCRIPTOR) ? needed : sizeof(SECURITY_DESCRIPTOR));
  PACL oldDacl = nullptr;
  BOOL daclProtected = FALSE;
  if (needed > 0) {
    if (!GetUserObjectSecurity(object, &queryInfo, buffer.data(), static_cast<DWORD>(buffer.size()), &needed)) {
      if (errCode != nullptr) {
        *errCode = static_cast<int>(GetLastError());
      }
      closeObject();
      return false;
    }
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    GetSecurityDescriptorDacl(buffer.data(), &present, &oldDacl, &defaulted);
    if (!present) {
      oldDacl = nullptr;
    }
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    if (GetSecurityDescriptorControl(buffer.data(), &control, &revision)) {
      daclProtected = (control & SE_DACL_PROTECTED) != 0;
    }
  }
  // Preserve the DACL protection control bit on every write: writing the
  // list back without PROTECTED_DACL_SECURITY_INFORMATION re-enables ACE
  // inheritance, and the session object directory's entries then displace
  // the explicit ones - after a few grant/revoke cycles the launcher itself
  // loses access to the station and every later write fails with
  // ACCESS_DENIED.
  EXPLICIT_ACCESSW ea{};
  ea.grfAccessPermissions = accessMask;
  ea.grfAccessMode =
    mode == TrusteeMode::Grant ? GRANT_ACCESS : (mode == TrusteeMode::Deny ? DENY_ACCESS : REVOKE_ACCESS);
  ea.grfInheritance = 0;
  ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
  ea.Trustee.ptstrName = reinterpret_cast<LPWCH>(sid);
  PACL newDacl = nullptr;
  const DWORD setEntriesRc = SetEntriesInAclW(1, &ea, oldDacl, &newDacl);
  if (setEntriesRc != ERROR_SUCCESS) {
    if (errCode != nullptr) {
      *errCode = static_cast<int>(setEntriesRc);
    }
    closeObject();
    return false;
  }
  SECURITY_DESCRIPTOR newDescriptor;
  InitializeSecurityDescriptor(&newDescriptor, SECURITY_DESCRIPTOR_REVISION);
  SetSecurityDescriptorDacl(&newDescriptor, TRUE, newDacl, FALSE);
  if (daclProtected) {
    SetSecurityDescriptorControl(&newDescriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED);
  }
  SECURITY_INFORMATION writeInfo =
    DACL_SECURITY_INFORMATION | (daclProtected ? PROTECTED_DACL_SECURITY_INFORMATION : 0);
  const BOOL written = SetUserObjectSecurity(object, &writeInfo, &newDescriptor);
  const DWORD writeErr = written ? ERROR_SUCCESS : GetLastError();
  LocalFree(newDacl);
  closeObject();
  if (!written) {
    if (errCode != nullptr) {
      *errCode = static_cast<int>(writeErr);
    }
    return false;
  }
  return true;
}

// The desktop access a window program needs: create windows and menus, read
// and write objects, hooks and desktop switching (the standard set a GUI
// session grants its interactive user).
constexpr DWORD kDesktopDisplayMask = READ_CONTROL | DESKTOP_CREATEMENU | DESKTOP_CREATEWINDOW | DESKTOP_ENUMERATE |
                                      DESKTOP_HOOKCONTROL | DESKTOP_JOURNALPLAYBACK | DESKTOP_JOURNALRECORD |
                                      DESKTOP_READOBJECTS | DESKTOP_SWITCHDESKTOP | DESKTOP_WRITEOBJECTS;
// The window-station access behind the same grant: attributes, screen read,
// clipboard and global atoms (WINSTA_ACCESSPUBLICATOMS is absent from the
// SDK headers the Windows build hosts use).
constexpr DWORD kWinStaDisplayMask = READ_CONTROL | WINSTA_ENUMDESKTOPS | WINSTA_READATTRIBUTES | WINSTA_READSCREEN |
                                     WINSTA_WRITEATTRIBUTES | WINSTA_ACCESSCLIPBOARD | WINSTA_ACCESSGLOBALATOMS |
                                     WINSTA_CREATEDESKTOP;

// Best-effort cleanup: removes every ACE that belongs to the sandbox identity
// from the path's DACL (propagates through the subtree the same way).
void RevokePathAccess(const std::wstring &path, PSID sid) {
  PACL oldDacl = nullptr;
  PSECURITY_DESCRIPTOR sd = nullptr;
  if (GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &oldDacl,
                            nullptr, &sd) != ERROR_SUCCESS) {
    return;
  }
  ACL_SIZE_INFORMATION sizeInfo{};
  if (!GetAclInformation(oldDacl, &sizeInfo, sizeof(sizeInfo), AclSizeInformation)) {
    LocalFree(sd);
    return;
  }
  const DWORD newAclSize = sizeInfo.AclBytesInUse + sizeof(ACCESS_ALLOWED_ACE) * 2;
  std::vector<unsigned char> aclBuf(newAclSize);
  PACL newAcl = reinterpret_cast<PACL>(aclBuf.data());
  if (!InitializeAcl(newAcl, newAclSize, ACL_REVISION_DS)) {
    LocalFree(sd);
    return;
  }
  bool changed = false;
  for (DWORD i = 0; i < sizeInfo.AceCount; ++i) {
    LPVOID ace = nullptr;
    if (!GetAce(oldDacl, i, &ace)) {
      LocalFree(sd);
      return;
    }
    const ACE_HEADER *header = static_cast<const ACE_HEADER *>(ace);
    PSID aceSid = nullptr;
    if (header->AceType == ACCESS_ALLOWED_ACE_TYPE || header->AceType == ACCESS_DENIED_ACE_TYPE) {
      BYTE *sidBytes =
        const_cast<BYTE *>(reinterpret_cast<const BYTE *>(ace)) + sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD);
      aceSid = reinterpret_cast<PSID>(sidBytes);
    }
    if (aceSid != nullptr && EqualSid(aceSid, sid)) {
      changed = true;
      continue;
    }
    AddAce(newAcl, ACL_REVISION_DS, MAXDWORD, ace, header->AceSize);
  }
  LocalFree(sd);
  if (changed) {
    SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr,
                          newAcl, nullptr);
  }
}

// Write paths need a Low mandatory label: the AppContainer token runs at Low
// integrity and may only write objects labeled at or below its level. The
// label is written through LABEL_SECURITY_INFORMATION alone (WRITE_OWNER on
// an owned path suffices); the SACL is replaced with the label entry, which
// is the only entry a mandatory label carries.
bool SetLowMandatoryLabel(const std::wstring &path, std::string *error) {
  PSID lowSid = nullptr;
  if (!ConvertStringSidToSidW(L"S-1-16-4096", &lowSid)) {
    if (error != nullptr) {
      *error = LastErrorText("cannot build the Low integrity SID", GetLastError());
    }
    return false;
  }
  const DWORD aceSize = static_cast<DWORD>(sizeof(SYSTEM_MANDATORY_LABEL_ACE) + GetLengthSid(lowSid) - sizeof(DWORD));
  std::vector<unsigned char> aclBuf(sizeof(ACL) + aceSize);
  PACL newSacl = reinterpret_cast<PACL>(aclBuf.data());
  bool built = InitializeAcl(newSacl, static_cast<DWORD>(aclBuf.size()), ACL_REVISION_DS);
  SYSTEM_MANDATORY_LABEL_ACE labelAce{};
  labelAce.Header.AceType = SYSTEM_MANDATORY_LABEL_ACE_TYPE;
  labelAce.Header.AceFlags = OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE;
  labelAce.Header.AceSize = static_cast<WORD>(aceSize);
  labelAce.Mask = SYSTEM_MANDATORY_LABEL_NO_WRITE_UP;
  memcpy(&labelAce.SidStart, lowSid, GetLengthSid(lowSid));
  LocalFree(lowSid);
  if (!built || !AddAce(newSacl, ACL_REVISION_DS, 0, &labelAce, labelAce.Header.AceSize)) {
    if (error != nullptr) {
      *error = "cannot build the mandatory label ACL";
    }
    return false;
  }
  const DWORD setRc = SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT,
                                            LABEL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, newSacl);
  if (setRc != ERROR_SUCCESS) {
    if (error != nullptr) {
      *error = LastErrorText("cannot set the Low mandatory label", setRc);
    }
    return false;
  }
  return true;
}

void RelayPipe(HANDLE pipe, HANDLE sink) {
  char buf[4096];
  DWORD n = 0;
  while (ReadFile(pipe, buf, sizeof(buf), &n, nullptr) && n > 0) {
    DWORD written = 0;
    WriteFile(sink, buf, n, &written, nullptr);
  }
  CloseHandle(pipe);
}

// Builds the environment block for the child: the launcher's environment,
// UTF-16, sorted, double-NUL terminated.
std::vector<wchar_t> ChildEnvironment() {
  std::vector<std::wstring> entries;
  LPWCH block = GetEnvironmentStringsW();
  if (block != nullptr) {
    for (const wchar_t *p = block; *p != L'\0'; p += wcslen(p) + 1) {
      std::wstring entry(p);
      if (!entry.empty() && entry[0] == L'=') {
        continue;
      }
      entries.push_back(entry);
    }
    FreeEnvironmentStringsW(block);
  }
  std::sort(entries.begin(), entries.end());
  std::vector<wchar_t> out;
  for (const std::wstring &entry : entries) {
    out.insert(out.end(), entry.begin(), entry.end());
    out.push_back(L'\0');
  }
  if (out.empty()) {
    out.push_back(L'\0');
  }
  out.push_back(L'\0');
  return out;
}

}  // namespace

bool IsAppContainerProcess() { return ProcessInsideAppContainer(); }

int RunSandboxLauncher(const std::string &policyPath, const std::string &scriptPath, int eventFd, int argc, char **argv,
                       std::string *error) {
  const std::wstring containerName = ContainerNameForPolicy(policyPath);
  PSID containerSid = nullptr;
  // Register the container profile (registry hive plus a package folder) the
  // documented way; a profile that a previous run left behind resolves to the
  // same deterministic SID, so the granted access entries stay valid.
  const HRESULT createHr = CreateAppContainerProfile(containerName.c_str(), L"ALang verification sandbox",
                                                     L"ALang --sandbox-os container", nullptr, 0, &containerSid);
  if (FAILED(createHr)) {
    const HRESULT deriveHr = DeriveAppContainerSidFromAppContainerName(containerName.c_str(), &containerSid);
    if (FAILED(deriveHr)) {
      if (error != nullptr) {
        *error = LastErrorText("cannot prepare the sandbox identity", static_cast<DWORD>(createHr));
      }
      return -1;
    }
  }

  // Translate the policy into access entries. Unexpressible constraints fail
  // closed; every requested path must exist and accept the entry.
  SandboxPolicy policy;
  std::wstring loopbackSidText;
  {
    std::string policyErr;
    if (!LoadSandboxPolicy(policyPath, &policy, &policyErr)) {
      FreeSid(containerSid);
      DeleteAppContainerProfile(containerName.c_str());
      if (error != nullptr) {
        *error = policyErr;
      }
      return -1;
    }
    if (!policy.execAllow.empty()) {
      FreeSid(containerSid);
      DeleteAppContainerProfile(containerName.c_str());
      if (error != nullptr) {
        *error = "the Windows AppContainer backend cannot express an executable allowlist";
      }
      return -1;
    }
    if (policy.net == "loopback") {
      // AppContainer blocks loopback for its containers by default and the
      // exemption list is the one lever over it: the launcher enrolls this
      // run's container identity for the run and removes the enrollment
      // when the run ends. The list is machine-wide and only an elevated
      // token may write it; a launcher without that token fails closed
      // instead of silently widening the grant.
      LPWSTR sidRaw = nullptr;
      if (!ConvertSidToStringSidW(containerSid, &sidRaw) || sidRaw == nullptr) {
        FreeSid(containerSid);
        DeleteAppContainerProfile(containerName.c_str());
        if (error != nullptr) {
          *error = LastErrorText("cannot name the container identity for the loopback exemption", GetLastError());
        }
        return -1;
      }
      loopbackSidText = sidRaw;
      LocalFree(sidRaw);
      const int exemptCode = RunLoopbackExempt(true, loopbackSidText);
      if (exemptCode != 0) {
        FreeSid(containerSid);
        DeleteAppContainerProfile(containerName.c_str());
        if (error != nullptr) {
          *error = "cannot enroll the loopback exemption for the container (CheckNetIsolation exit " +
                   std::to_string(exemptCode) + "); the enrollment needs an elevated launcher";
        }
        return -1;
      }
    }
  }
  // Fail-closed cleanup: revoke every granted path, drop the container
  // identity and report the error. Every failure return after the profile
  // exists goes through this - a skipped cleanup used to leak the AppContainer
  // profile directory per failed run (LOCALAPPDATA\Packages\alang.sandbox.*
  // accumulated dozens of residues on one host).
  std::vector<std::wstring> grantedPaths;
  auto failClosed = [&](const std::string &msg) -> int {
    for (const std::wstring &path : grantedPaths) {
      RevokePathAccess(path, containerSid);
    }
    if (!loopbackSidText.empty()) {
      RunLoopbackExempt(false, loopbackSidText);
      loopbackSidText.clear();
    }
    FreeSid(containerSid);
    DeleteAppContainerProfile(containerName.c_str());
    if (error != nullptr) {
      *error = msg;
    }
    return -1;
  };
  auto grant = [&](const std::string &pathUtf8, DWORD mask, bool allow) -> bool {
    const std::wstring path = WideFromUtf8(pathUtf8);
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
      failClosed("sandbox policy path does not exist: " + pathUtf8);
      return false;
    }
    int grantErr = 0;
    if (allow && !GrantPathAccess(path, containerSid, mask, true, &grantErr)) {
      failClosed(LastErrorText(("cannot grant access to " + pathUtf8).c_str(), static_cast<DWORD>(grantErr)) +
                 kGrantDeniedHint);
      return false;
    }
    if (!allow && !GrantPathAccess(path, containerSid, mask, false, &grantErr)) {
      failClosed(LastErrorText(("cannot deny access to " + pathUtf8).c_str(), static_cast<DWORD>(grantErr)) +
                 kGrantDeniedHint);
      return false;
    }
    grantedPaths.push_back(path);
    return true;
  };
  const DWORD readMask = FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;
  const DWORD writeMask = FILE_GENERIC_READ | FILE_GENERIC_WRITE | DELETE;
  for (const std::string &path : policy.fsRead) {
    if (!grant(path, readMask, true)) {
      return -1;
    }
  }
  for (const std::string &path : policy.fsWrite) {
    if (!grant(path, writeMask, true)) {
      return -1;
    }
    std::string labelErr;
    if (!SetLowMandatoryLabel(WideFromUtf8(path), &labelErr)) {
      failClosed(labelErr + ": " + path + kGrantDeniedHint);
      return -1;
    }
  }
  for (const std::string &path : policy.fsDeny) {
    const std::wstring wide = WideFromUtf8(path);
    if (GetFileAttributesW(wide.c_str()) == INVALID_FILE_ATTRIBUTES) {
      // The container model is default-deny: a path the identity was never
      // granted is already unreachable, so the deny entry is satisfied.
      continue;
    }
    if (!grant(path, FILE_GENERIC_READ | FILE_GENERIC_WRITE | FILE_GENERIC_EXECUTE, false)) {
      return -1;
    }
  }

  // The interpreter tree, the policy file and the script must be readable
  // inside the container even when the policy did not name them.
  std::vector<std::string> implicitReads;
  {
    wchar_t exePathW[MAX_PATH + 2] = {};
    GetModuleFileNameW(nullptr, exePathW, MAX_PATH + 1);
    std::string exe = Utf8FromWide(exePathW);
    const size_t slash = exe.find_last_of("/\\");
    std::string binDir = slash == std::string::npos ? std::string(".") : exe.substr(0, slash);
    const size_t parentSlash = binDir.find_last_of("/\\");
    if (parentSlash != std::string::npos) {
      implicitReads.push_back(binDir.substr(0, parentSlash));
    }
    implicitReads.push_back(binDir);
    implicitReads.push_back(policyPath);
    if (!scriptPath.empty()) {
      implicitReads.push_back(scriptPath);
      const size_t scriptSlash = scriptPath.find_last_of("/\\");
      if (scriptSlash != std::string::npos) {
        implicitReads.push_back(scriptPath.substr(0, scriptSlash));
      }
    }
  }
  for (const std::string &path : implicitReads) {
    const std::wstring wide = WideFromUtf8(path);
    if (!wide.empty() && GetFileAttributesW(wide.c_str()) != INVALID_FILE_ATTRIBUTES) {
      // Explicit validation: an implicit grant the token cannot write used to
      // be ignored, and the container child started against an unreadable
      // interpreter tree - the first import failed with rc=1, which masked the
      // real cause. Fail closed with the grant error instead.
      int grantErr = 0;
      if (!GrantPathAccess(wide, containerSid, readMask, true, &grantErr)) {
        return failClosed(LastErrorText(("cannot grant read access to " + path).c_str(), static_cast<DWORD>(grantErr)) +
                          kGrantDeniedHint);
      }
      grantedPaths.push_back(wide);
    }
  }

  // Rebuild the command line: same options, with the event channel handed
  // over as an inheritable Win32 handle.
  std::string eventFdArg;
  HANDLE eventWriteHandle = nullptr;
  if (eventFd >= 0) {
    const intptr_t osHandle = _get_osfhandle(eventFd);
    if (osHandle != -1) {
      eventWriteHandle = reinterpret_cast<HANDLE>(osHandle);
      SetHandleInformation(eventWriteHandle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
      eventFdArg = std::string("--event-fd=handle:") + std::to_string(static_cast<unsigned long long>(osHandle));
    }
  }
  std::string cmdline;
  {
    wchar_t exePathW[MAX_PATH + 2] = {};
    const DWORD exeLen = GetModuleFileNameW(nullptr, exePathW, MAX_PATH + 1);
    if (exeLen == 0) {
      return failClosed(LastErrorText("cannot locate this executable", GetLastError()));
    }
    cmdline = "\"" + Utf8FromWide(exePathW) + "\"";
  }
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg.rfind("--event-fd", 0) == 0 && !eventFdArg.empty()) {
      cmdline += " \"" + eventFdArg + "\"";
    } else {
      cmdline += " \"" + arg + "\"";
    }
  }
  std::wstring wcmdline = WideFromUtf8(cmdline);

  SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE outRead = nullptr;
  HANDLE outWrite = nullptr;
  HANDLE errRead = nullptr;
  HANDLE errWrite = nullptr;
  if (!CreatePipe(&outRead, &outWrite, &inheritable, 0) || !SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0) ||
      !CreatePipe(&errRead, &errWrite, &inheritable, 0) || !SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0)) {
    if (outRead != nullptr) {
      CloseHandle(outRead);
    }
    if (outWrite != nullptr) {
      CloseHandle(outWrite);
    }
    if (errRead != nullptr) {
      CloseHandle(errRead);
    }
    if (errWrite != nullptr) {
      CloseHandle(errWrite);
    }
    return failClosed(LastErrorText("cannot create the launcher pipes", GetLastError()));
  }

  std::vector<SID_AND_ATTRIBUTES> capabilityAttrs;
  SECURITY_CAPABILITIES capabilities{};
  capabilities.AppContainerSid = containerSid;
  if (policy.net == "all") {
    // The network capability SIDs are fixed well-known values
    // (S-1-15-3-1 internetClient, S-1-15-3-2 privateNetworkClientServer);
    // building them from the strings avoids depending on the capability
    // name derivation API, whose import library is not in the default set.
    for (const wchar_t *sid : {L"S-1-15-3-1", L"S-1-15-3-2"}) {
      PSID capabilitySid = nullptr;
      if (ConvertStringSidToSidW(sid, &capabilitySid)) {
        capabilityAttrs.push_back(SID_AND_ATTRIBUTES{capabilitySid, 0});
      }
    }
    if (capabilityAttrs.empty()) {
      if (error != nullptr) {
        *error = "cannot build the outbound network capability SIDs";
      }
      FreeSid(containerSid);
      return -1;
    }
    capabilities.Capabilities = capabilityAttrs.data();
    capabilities.CapabilityCount = static_cast<DWORD>(capabilityAttrs.size());
  }

  STARTUPINFOEXW si{};
  si.StartupInfo.cb = sizeof(si);
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  si.StartupInfo.hStdOutput = outWrite;
  si.StartupInfo.hStdError = errWrite;
  si.StartupInfo.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  SIZE_T attrSize = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
  std::vector<unsigned char> attrBuf(attrSize);
  si.lpAttributeList = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
  if (!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attrSize) ||
      !UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &capabilities,
                                 sizeof(capabilities), nullptr, nullptr)) {
    const DWORD attrErr = GetLastError();
    CloseHandle(outRead);
    CloseHandle(outWrite);
    CloseHandle(errRead);
    CloseHandle(errWrite);
    return failClosed(LastErrorText("cannot prepare the container process attributes", attrErr));
  }

  // The display grant: give the sandbox identity its window-station and
  // desktop ACEs so container windows can be created. An ungrantable object
  // fails the launcher instead of starting a window program that cannot
  // reach the desktop.
  bool displayGranted = false;
  // The private per-run station for a withheld display: handles live until
  // the child exits, then the whole station goes away with them.
  HWINSTA privateStationHandle = nullptr;
  HDESK privateDesktopHandle = nullptr;
  std::wstring privateDesktopPath;
  static std::atomic<unsigned> privateStationSeq{0};
  if (policy.display) {
    int stationErr = 0;
    if (!SetNamedObjectTrustee(L"WinSta0", containerSid, kWinStaDisplayMask, TrusteeMode::Grant, &stationErr)) {
      return failClosed(
        LastErrorText("the display grant cannot write the window station entry", static_cast<DWORD>(stationErr)));
    }
    int desktopErr2 = 0;
    if (!SetNamedObjectTrustee(L"WinSta0\\Default", containerSid, kDesktopDisplayMask, TrusteeMode::Grant,
                               &desktopErr2)) {
      SetNamedObjectTrustee(L"WinSta0", containerSid, kWinStaDisplayMask, TrusteeMode::Revoke, nullptr);
      return failClosed(
        LastErrorText("the display grant cannot write the desktop entry", static_cast<DWORD>(desktopErr2)));
    }
    displayGranted = true;
  } else {
    // Withheld display: launch the child on a private per-run window
    // station whose DACL grants only the launcher's user. The container
    // identity then has no station or desktop access at all, and
    // deny-by-absence holds on a DACL we author ourselves - the session
    // station cannot be used this way because its stock DACL grants
    // ALL APPLICATION PACKAGES the window-creation rights, and rewriting
    // that DACL per spawn fails on restricted logon stations outright and
    // degrades it across repeated cycles in the same session.
    HANDLE token = nullptr;
    std::wstring userSidStr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
      DWORD tokLen = 0;
      GetTokenInformation(token, TokenUser, nullptr, 0, &tokLen);
      if (tokLen > 0 && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
        std::vector<unsigned char> tokBuf(tokLen);
        if (GetTokenInformation(token, TokenUser, tokBuf.data(), tokLen, &tokLen) &&
            tokBuf.size() >= sizeof(TOKEN_USER)) {
          auto *tokenUser = reinterpret_cast<TOKEN_USER *>(tokBuf.data());
          LPWSTR str = nullptr;
          if (ConvertSidToStringSidW(tokenUser->User.Sid, &str) && str != nullptr) {
            userSidStr = str;
            LocalFree(str);
          }
        }
      }
      CloseHandle(token);
    }
    if (userSidStr.empty()) {
      return failClosed("cannot resolve the launcher user for the private display station (win32 error " +
                        std::to_string(GetLastError()) + ")");
    }
    const DWORD stationAttrs = READ_CONTROL | WRITE_DAC | WINSTA_CREATEDESKTOP | WINSTA_ENUMDESKTOPS |
                               WINSTA_READATTRIBUTES | WINSTA_ACCESSCLIPBOARD | WINSTA_ACCESSGLOBALATOMS;
    const std::wstring sddl = L"D:(A;;GA;;;" + userSidStr + L")";
    PSECURITY_DESCRIPTOR stationSd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &stationSd, nullptr)) {
      return failClosed(LastErrorText("cannot build the private display station descriptor", GetLastError()));
    }
    SECURITY_ATTRIBUTES stationSa{sizeof(SECURITY_ATTRIBUTES), stationSd, FALSE};
    wchar_t stationName[48];
    swprintf(stationName, 48, L"ALangSB%08X%04X", GetCurrentProcessId(), static_cast<unsigned>(++privateStationSeq));
    privateStationHandle = CreateWindowStationW(stationName, 0, stationAttrs, &stationSa);
    LocalFree(stationSd);
    if (privateStationHandle == nullptr) {
      return failClosed(LastErrorText("cannot create the private display station", GetLastError()));
    }
    HWINSTA previousStation = GetProcessWindowStation();
    if (!SetProcessWindowStation(privateStationHandle)) {
      const DWORD switchErr = GetLastError();
      CloseWindowStation(privateStationHandle);
      privateStationHandle = nullptr;
      return failClosed(LastErrorText("cannot enter the private display station", switchErr));
    }
    PSECURITY_DESCRIPTOR desktopSd = nullptr;
    HDESK desktop = nullptr;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &desktopSd, nullptr)) {
      SECURITY_ATTRIBUTES desktopSa{sizeof(SECURITY_ATTRIBUTES), desktopSd, FALSE};
      desktop = CreateDesktopW(L"Default", nullptr, nullptr, 0, GENERIC_ALL, &desktopSa);
      LocalFree(desktopSd);
    }
    SetProcessWindowStation(previousStation);
    if (desktop == nullptr) {
      const DWORD deskErr = GetLastError();
      CloseWindowStation(privateStationHandle);
      privateStationHandle = nullptr;
      return failClosed(LastErrorText("cannot create the private display desktop", deskErr));
    }
    privateDesktopHandle = desktop;
    privateDesktopPath = std::wstring(stationName) + L"\\Default";
    si.StartupInfo.lpDesktop = privateDesktopPath.data();
  }
  std::vector<wchar_t> envBlock = ChildEnvironment();
  PROCESS_INFORMATION pi{};
  // The child runs with a rebuilt copy of the launcher environment (the
  // policy channel variables ride along). The block is Unicode, so
  // CreateProcessW must parse it as wide characters: without
  // CREATE_UNICODE_ENVIRONMENT the system reads the wide bytes as ANSI,
  // splits them into nameless entries and fails the spawn on every
  // non-empty block.
  const BOOL created = CreateProcessW(nullptr, wcmdline.data(), nullptr, nullptr, TRUE,
                                      EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT,
                                      envBlock.data(), nullptr, &si.StartupInfo, &pi);
  CloseHandle(outWrite);
  CloseHandle(errWrite);
  if (!created) {
    const DWORD createErr = GetLastError();
    CloseHandle(outRead);
    CloseHandle(errRead);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    if (displayGranted) {
      SetNamedObjectTrustee(L"WinSta0\\Default", containerSid, kDesktopDisplayMask, TrusteeMode::Revoke, nullptr);
      SetNamedObjectTrustee(L"WinSta0", containerSid, kWinStaDisplayMask, TrusteeMode::Revoke, nullptr);
    }
    if (privateStationHandle != nullptr) {
      CloseWindowStation(privateStationHandle);
    }
    return failClosed(LastErrorText("cannot start the sandboxed process", createErr) + ": " + cmdline);
  }
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  if (job != nullptr) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(job, pi.hProcess);
  }
  ResumeThread(pi.hThread);
  CloseHandle(pi.hThread);

  std::thread errRelay(RelayPipe, errRead, GetStdHandle(STD_ERROR_HANDLE));
  RelayPipe(outRead, GetStdHandle(STD_OUTPUT_HANDLE));
  errRelay.join();

  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD exitCode = 1;
  GetExitCodeProcess(pi.hProcess, &exitCode);
  CloseHandle(pi.hProcess);
  if (job != nullptr) {
    CloseHandle(job);
  }
  DeleteProcThreadAttributeList(si.lpAttributeList);
  if (displayGranted) {
    // Best-effort revocation of the display grant ACEs; the named writes
    // succeed for the launcher because it authored the entries itself.
    SetNamedObjectTrustee(L"WinSta0\\Default", containerSid, kDesktopDisplayMask, TrusteeMode::Revoke, nullptr);
    SetNamedObjectTrustee(L"WinSta0", containerSid, kWinStaDisplayMask, TrusteeMode::Revoke, nullptr);
  }
  if (privateDesktopHandle != nullptr) {
    CloseDesktop(privateDesktopHandle);
  }
  if (privateStationHandle != nullptr) {
    // The child has exited; closing the last launcher handle tears the
    // per-run station and its desktop down with it.
    CloseWindowStation(privateStationHandle);
  }
  for (const std::wstring &path : grantedPaths) {
    RevokePathAccess(path, containerSid);
  }
  if (!loopbackSidText.empty()) {
    // Best-effort removal of the run's loopback enrollment; the next run
    // with the same policy enrolls its identity again.
    RunLoopbackExempt(false, loopbackSidText);
  }
  FreeSid(containerSid);
  DeleteAppContainerProfile(containerName.c_str());
  return static_cast<int>(exitCode);
}

}  // namespace cli
}  // namespace lang

#endif  // _WIN32
