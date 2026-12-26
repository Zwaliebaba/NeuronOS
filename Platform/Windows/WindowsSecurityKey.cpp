// Platform/Windows/WindowsSecurityKey.cpp
#include "pch.h"

#include "Platform/Windows/WindowsSecurityKey.h"

#include <webauthn.h>

#include "Platform/Windows/ExclusiveLock.h"
#include "Platform/Windows/WindowsWindow.h"

#include <werapi.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace Neuron::Platform
{

namespace
{

// The first version of the functions that says which way an answer came (ADR-145).
constexpr DWORD FUNCTIONS_VERSION = WEBAUTHN_API_VERSION_6;
// The versions of what Windows gives back that have all that is read here.
constexpr DWORD MADE_VERSION = WEBAUTHN_CREDENTIAL_ATTESTATION_VERSION_5;
constexpr DWORD SIGNED_VERSION = WEBAUTHN_ASSERTION_VERSION_4;
constexpr DWORD SECURITY_KEY_WAYS = DWORD{WEBAUTHN_CTAP_TRANSPORT_USB} | DWORD{WEBAUTHN_CTAP_TRANSPORT_NFC};
// What Windows is told, and it doesn't hold to it: whoever asks gives up by itself.
constexpr DWORD ASK_MILLISECONDS = 120'000;
constexpr DWORD GIVE_UP_WAIT_MILLISECONDS = 1'000;

template <typename T> [[nodiscard]] bool Find(HMODULE _library, const char* _name, T& _function) noexcept
{
  _function = reinterpret_cast<T>(GetProcAddress(_library, _name));
  return _function != nullptr;
}

/// webauthn.dll's functions and the two of user32.dll that find a window. No program is linked with either library
/// (ADR-123). R8: a plain aggregate, each field named for the function it holds.
struct Functions
{
  decltype(&::WebAuthNGetApiVersionNumber) getVersion = nullptr;
  decltype(&::WebAuthNAuthenticatorMakeCredential) makeCredential = nullptr;
  decltype(&::WebAuthNAuthenticatorGetAssertion) getAssertion = nullptr;
  decltype(&::WebAuthNFreeCredentialAttestation) freeAttestation = nullptr;
  decltype(&::WebAuthNFreeAssertion) freeAssertion = nullptr;
  decltype(&::WebAuthNGetCancellationId) getCancellationId = nullptr;
  decltype(&::WebAuthNCancelCurrentOperation) cancel = nullptr;
  decltype(&::FindWindowExW) findWindow = nullptr;
  decltype(&::GetWindowThreadProcessId) getWindowProcess = nullptr;

  /// False if this Windows can't do what is asked of it.
  [[nodiscard]] bool Load() noexcept
  {
    const HMODULE keys = LoadLibraryExW(L"webauthn.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const HMODULE user = keys == nullptr ? nullptr : LoadLibraryExW(L"user32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return user != nullptr && Find(keys, "WebAuthNGetApiVersionNumber", getVersion) &&
           Find(keys, "WebAuthNAuthenticatorMakeCredential", makeCredential) &&
           Find(keys, "WebAuthNAuthenticatorGetAssertion", getAssertion) &&
           Find(keys, "WebAuthNFreeCredentialAttestation", freeAttestation) && Find(keys, "WebAuthNFreeAssertion", freeAssertion) &&
           Find(keys, "WebAuthNGetCancellationId", getCancellationId) && Find(keys, "WebAuthNCancelCurrentOperation", cancel) &&
           Find(user, "FindWindowExW", findWindow) && Find(user, "GetWindowThreadProcessId", getWindowProcess) &&
           getVersion() >= FUNCTIONS_VERSION;
  }

  [[nodiscard]] HWND WindowOf(DWORD _process) const noexcept
  {
    HWND window = nullptr;
    while ((window = findWindow(nullptr, window, PORT_WINDOW_CLASS, nullptr)) != nullptr)
    {
      DWORD process = 0;
      getWindowProcess(window, &process);
      if (process == _process)
        return window;
    }
    return nullptr;
  }
};

/// What Windows's answer to a question that brought nothing means.
[[nodiscard]] SecurityKeyOutcome OutcomeOf(HRESULT _refusal) noexcept
{
  if (_refusal == NTE_USER_CANCELLED || _refusal == HRESULT_FROM_WIN32(ERROR_CANCELLED) || _refusal == HRESULT_FROM_WIN32(ERROR_TIMEOUT))
    return SecurityKeyOutcome::GivenUp;
  if (_refusal == NTE_TOKEN_KEYSET_STORAGE_FULL)
    return SecurityKeyOutcome::KeyFull;
  return _refusal == NTE_EXISTS ? SecurityKeyOutcome::AlreadyHeld : SecurityKeyOutcome::Refused;
}

[[nodiscard]] std::span<const std::uint8_t> View(const BYTE* _bytes, DWORD _byteCount) noexcept
{
  return _bytes == nullptr ? std::span<const std::uint8_t>{} : std::span<const std::uint8_t>(_bytes, _byteCount);
}

/// Windows says one way, or this is none of a security key's.
[[nodiscard]] SecurityKeyWay WayOf(DWORD _transport) noexcept
{
  if (_transport == WEBAUTHN_CTAP_TRANSPORT_USB)
    return SecurityKeyWay::Usb;
  if (_transport == WEBAUTHN_CTAP_TRANSPORT_NFC)
    return SecurityKeyWay::Nfc;
  return _transport == 0 || (_transport & SECURITY_KEY_WAYS) != 0 ? SecurityKeyWay::Unsaid : SecurityKeyWay::Other;
}

/// Older versions of what Windows gives have no field for the way, and then nothing of them is read.
[[nodiscard]] SecurityKeySaid WhatIsSaid(const WEBAUTHN_CREDENTIAL_ATTESTATION& _made) noexcept
{
  if (_made.dwVersion < MADE_VERSION)
    return {};
  SecurityKeySaid said{};
  said.way = WayOf(_made.dwUsedTransport);
  said.canGiveSecrets = _made.bPrfEnabled != FALSE;
  said.isDiscoverable = _made.bResidentKey != FALSE;
  said.authenticatorData = View(_made.pbAuthenticatorData, _made.cbAuthenticatorData);
  return said;
}

[[nodiscard]] SecurityKeySaid WhatIsSaid(const WEBAUTHN_ASSERTION& _signed) noexcept
{
  if (_signed.dwVersion < SIGNED_VERSION)
    return {};
  SecurityKeySaid said{};
  said.way = WayOf(_signed.dwUsedTransport);
  said.credential = View(_signed.Credential.pbId, _signed.Credential.cbId);
  said.authenticatorData = View(_signed.pbAuthenticatorData, _signed.cbAuthenticatorData);
  said.signature = View(_signed.pbSignature, _signed.cbSignature);
  // One salt was given, so a second secret is none that was asked for, and neither is taken.
  if (_signed.pHmacSecret != nullptr && _signed.pHmacSecret->cbSecond == 0)
    said.secret = View(_signed.pHmacSecret->pbFirst, _signed.pHmacSecret->cbFirst);
  return said;
}

/// Room for one part of what a key said.
template <std::size_t Room> struct Part
{
  std::size_t byteCount = 0;
  std::array<std::uint8_t, Room> room{};

  void Take(std::span<const std::uint8_t> _bytes) noexcept
  {
    byteCount = std::min(_bytes.size(), Room);
    std::ranges::copy(_bytes.first(byteCount), room.begin());
  }
  [[nodiscard]] std::span<const std::uint8_t> View() const noexcept
  {
    return std::span(room).first(byteCount);
  }
};

struct Words
{
  SecurityKeyOutcome outcome = SecurityKeyOutcome::Refused;
  Part<SECURITY_KEY_ID_BYTES_MAX> credential;
  Part<SECURITY_KEY_DATA_BYTES_MAX> data;
  Part<SECURITY_KEY_SIGNATURE_BYTES_MAX> signature;
  Part<SECURITY_KEY_NUMBER_BYTES> secret;
};
static_assert(std::is_trivially_destructible_v<Words>);

/// What a key said, in memory of its own: Windows keeps it out of its page file and out of what it reports of a process
/// that failed, as far as Windows does so, and it is wiped when it ends.
class KeptWords
{
public:
  KeptWords() noexcept
  {
    void* const memory = VirtualAlloc(nullptr, sizeof(Words), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (memory == nullptr)
      return;
    // Neither is a promise of Windows's, and there is no better one to be had: the answer is taken without them.
    static_cast<void>(VirtualLock(memory, sizeof(Words)));
    static_cast<void>(WerRegisterExcludedMemoryBlock(memory, sizeof(Words)));
    m_words = ::new (memory) Words;
  }
  ~KeptWords()
  {
    if (m_words == nullptr)
      return;
    SecureZeroMemory(m_words, sizeof(Words));
    static_cast<void>(WerUnregisterExcludedMemoryBlock(m_words));
    VirtualFree(m_words, 0, MEM_RELEASE);
  }
  KeptWords(const KeptWords&) = delete;
  KeptWords& operator=(const KeptWords&) = delete;
  KeptWords(KeptWords&&) = delete;
  KeptWords& operator=(KeptWords&&) = delete;

  /// Whether there is memory for them. Without it nothing else here may be called.
  [[nodiscard]] bool HasRoom() const noexcept
  {
    return m_words != nullptr;
  }

  void Take(SecurityKeyOutcome _outcome) noexcept
  {
    m_words->outcome = _outcome;
  }
  /// Keeps what a key said, if it is an answer to the task, and otherwise only why it isn't.
  void Take(SecurityKeyTask _task, bool _isDiscoverable, const SecurityKeySaid& _said) noexcept
  {
    m_words->outcome = JudgeSecurityKey(_task, _isDiscoverable, _said);
    if (m_words->outcome != SecurityKeyOutcome::Answered)
      return;
    m_words->credential.Take(_said.credential);
    m_words->data.Take(_said.authenticatorData);
    m_words->signature.Take(_said.signature);
    m_words->secret.Take(_said.secret);
  }

  /// The event, with views of what is here.
  [[nodiscard]] SecurityKeyAnswered Answer() const noexcept
  {
    return {.outcome = m_words->outcome,
            .credential = m_words->credential.View(),
            .authenticatorData = m_words->data.View(),
            .signature = m_words->signature.View(),
            .secret = m_words->secret.View()};
  }

private:
  Words* m_words = nullptr;
};

} // namespace

// ── The question ──

/// A question on its way, which the thread and whoever asked hold together. Windows takes every pointer in it as one that it
/// may write to, so all is a copy.
struct WindowsSecurityKey::Asking
{
  SecurityKeyTask task = SecurityKeyTask::Sign;
  std::wstring name;
  std::wstring title;
  std::vector<std::uint8_t> clientData;
  std::vector<std::vector<std::uint8_t>> credentials;
  std::vector<std::uint8_t> number;
  bool isPinRequired = true;
  bool isDiscoverable = false;
  DWORD windowOwner = 0;
  ULONG_PTR completionKey = 0;
  KeptWords words;
  std::shared_ptr<Asking> forThread; // the thread's hold on this, until it takes it

  // Shared by the two threads, and touched only under the lock. Whoever asked takes the completion port away when it goes.
  SRWLOCK lock = SRWLOCK_INIT;
  HANDLE completionPort = nullptr;
  decltype(&::WebAuthNCancelCurrentOperation) cancel = nullptr; // there while Windows has the question
  GUID cancellation{};
  bool isGivenUp = false;

  void Run() noexcept;
  void Make(const Functions& _functions, HWND _window, WEBAUTHN_CLIENT_DATA& _data, WEBAUTHN_CREDENTIAL_LIST& _list) noexcept;
  void Sign(const Functions& _functions, HWND _window, WEBAUTHN_CLIENT_DATA& _data, WEBAUTHN_CREDENTIAL_LIST& _list) noexcept;
};

void WindowsSecurityKey::Asking::Run() noexcept
{
  Functions functions;
  if (!functions.Load())
    return words.Take(SecurityKeyOutcome::PlatformTooOld);
  const HWND window = functions.WindowOf(windowOwner);
  if (window == nullptr)
    return words.Take(SecurityKeyOutcome::Refused);
  {
    const ExclusiveLock held(lock);
    if (isGivenUp)
      return words.Take(SecurityKeyOutcome::GivenUp);
    if (FAILED(functions.getCancellationId(&cancellation)))
      return words.Take(SecurityKeyOutcome::Refused);
    cancel = functions.cancel;
  }

  WEBAUTHN_CLIENT_DATA data{.dwVersion = WEBAUTHN_CLIENT_DATA_CURRENT_VERSION,
                            .cbClientDataJSON = static_cast<DWORD>(clientData.size()),
                            .pbClientDataJSON = clientData.data(),
                            .pwszHashAlgId = WEBAUTHN_HASH_ALGORITHM_SHA_256};
  std::array<WEBAUTHN_CREDENTIAL_EX, SECURITY_KEY_CREDENTIAL_COUNT_MAX> named{};
  std::array<PWEBAUTHN_CREDENTIAL_EX, SECURITY_KEY_CREDENTIAL_COUNT_MAX> pointers{};
  for (std::size_t index = 0; index < credentials.size(); ++index)
  {
    named[index] = {.dwVersion = WEBAUTHN_CREDENTIAL_EX_CURRENT_VERSION,
                    .cbId = static_cast<DWORD>(credentials[index].size()),
                    .pbId = credentials[index].data(),
                    .pwszCredentialType = WEBAUTHN_CREDENTIAL_TYPE_PUBLIC_KEY,
                    .dwTransports = SECURITY_KEY_WAYS};
    pointers[index] = &named[index];
  }
  WEBAUTHN_CREDENTIAL_LIST list{.cCredentials = static_cast<DWORD>(credentials.size()), .ppCredentials = pointers.data()};
  if (task == SecurityKeyTask::MakeCredential)
    Make(functions, window, data, list);
  else
    Sign(functions, window, data, list);

  const ExclusiveLock held(lock);
  cancel = nullptr;
}

void WindowsSecurityKey::Asking::Make(const Functions& _functions, HWND _window, WEBAUTHN_CLIENT_DATA& _data,
                                      WEBAUTHN_CREDENTIAL_LIST& _list) noexcept
{
  WEBAUTHN_RP_ENTITY_INFORMATION service{};
  service.dwVersion = WEBAUTHN_RP_ENTITY_INFORMATION_CURRENT_VERSION;
  service.pwszId = name.c_str();
  service.pwszName = title.c_str();
  WEBAUTHN_USER_ENTITY_INFORMATION owner{};
  owner.dwVersion = WEBAUTHN_USER_ENTITY_INFORMATION_CURRENT_VERSION;
  owner.cbId = static_cast<DWORD>(number.size());
  owner.pbId = number.data();
  owner.pwszName = title.c_str();
  owner.pwszDisplayName = title.c_str();
  WEBAUTHN_COSE_CREDENTIAL_PARAMETER algorithm{.dwVersion = WEBAUTHN_COSE_CREDENTIAL_PARAMETER_CURRENT_VERSION,
                                               .pwszCredentialType = WEBAUTHN_CREDENTIAL_TYPE_PUBLIC_KEY,
                                               .lAlg = WEBAUTHN_COSE_ALGORITHM_ECDSA_P256_WITH_SHA256};
  const WEBAUTHN_COSE_CREDENTIAL_PARAMETERS algorithms{.cCredentialParameters = 1, .pCredentialParameters = &algorithm};
  // Whoever finds the key gets nothing from the credential that signs with a touch alone, unless they know its ID. One that
  // gives secrets has its ID readable in a lock, so the key must never use it without the PIN (ADR-146).
  const DWORD level =
    static_cast<DWORD>(isDiscoverable ? WEBAUTHN_USER_VERIFICATION_OPTIONAL_WITH_CREDENTIAL_ID_LIST : WEBAUTHN_USER_VERIFICATION_REQUIRED);
  WEBAUTHN_CRED_PROTECT_EXTENSION_IN protection{.dwCredProtect = level, .bRequireCredProtect = TRUE};
  WEBAUTHN_EXTENSION extension{
    .pwszExtensionIdentifier = WEBAUTHN_EXTENSIONS_IDENTIFIER_CRED_PROTECT, .cbExtension = sizeof(protection), .pvExtension = &protection};
  const WEBAUTHN_EXTENSIONS extensions{.cExtensions = 1, .pExtensions = &extension};
  WEBAUTHN_AUTHENTICATOR_MAKE_CREDENTIAL_OPTIONS options{};
  options.dwVersion = WEBAUTHN_AUTHENTICATOR_MAKE_CREDENTIAL_OPTIONS_VERSION_6;
  options.dwTimeoutMilliseconds = ASK_MILLISECONDS;
  options.dwAuthenticatorAttachment = WEBAUTHN_AUTHENTICATOR_ATTACHMENT_CROSS_PLATFORM;
  options.Extensions = extensions;
  options.bRequireResidentKey = isDiscoverable ? TRUE : FALSE;
  options.dwUserVerificationRequirement = WEBAUTHN_USER_VERIFICATION_REQUIREMENT_REQUIRED;
  options.dwAttestationConveyancePreference = WEBAUTHN_ATTESTATION_CONVEYANCE_PREFERENCE_NONE;
  options.pCancellationId = &cancellation;
  options.pExcludeCredentialList = &_list;
  options.dwEnterpriseAttestation = WEBAUTHN_ENTERPRISE_ATTESTATION_NONE;
  options.dwLargeBlobSupport = WEBAUTHN_LARGE_BLOB_SUPPORT_NONE;
  options.bPreferResidentKey = FALSE;
  options.bEnablePrf = isDiscoverable ? FALSE : TRUE;

  PWEBAUTHN_CREDENTIAL_ATTESTATION made = nullptr;
  const HRESULT result = _functions.makeCredential(_window, &service, &owner, &algorithms, &_data, &options, &made);
  if (FAILED(result) || made == nullptr)
    words.Take(OutcomeOf(result));
  else
    words.Take(task, isDiscoverable, WhatIsSaid(*made));
  if (made != nullptr)
    _functions.freeAttestation(made);
}

void WindowsSecurityKey::Asking::Sign(const Functions& _functions, HWND _window, WEBAUTHN_CLIENT_DATA& _data,
                                      WEBAUTHN_CREDENTIAL_LIST& _list) noexcept
{
  const bool hasSecret = task == SecurityKeyTask::GiveSecret;
  WEBAUTHN_HMAC_SECRET_SALT salt{};
  salt.cbFirst = static_cast<DWORD>(number.size());
  salt.pbFirst = number.data();
  WEBAUTHN_HMAC_SECRET_SALT_VALUES salts{};
  salts.pGlobalHmacSalt = &salt;
  WEBAUTHN_AUTHENTICATOR_GET_ASSERTION_OPTIONS options{};
  options.dwVersion = WEBAUTHN_AUTHENTICATOR_GET_ASSERTION_OPTIONS_VERSION_6;
  options.dwTimeoutMilliseconds = ASK_MILLISECONDS;
  options.dwAuthenticatorAttachment = WEBAUTHN_AUTHENTICATOR_ATTACHMENT_CROSS_PLATFORM;
  options.dwUserVerificationRequirement =
    isPinRequired ? WEBAUTHN_USER_VERIFICATION_REQUIREMENT_REQUIRED : WEBAUTHN_USER_VERIFICATION_REQUIREMENT_DISCOURAGED;
  // The salt goes to the key as it is. Without this Windows would hash it once more, as a browser does (ADR-145).
  options.dwFlags = hasSecret ? WEBAUTHN_AUTHENTICATOR_HMAC_SECRET_VALUES_FLAG : 0;
  options.pCancellationId = &cancellation;
  options.pAllowCredentialList = _list.cCredentials == 0 ? nullptr : &_list; // without one, the key looks for its own
  options.dwCredLargeBlobOperation = WEBAUTHN_CRED_LARGE_BLOB_OPERATION_NONE;
  options.pHmacSecretSaltValues = hasSecret ? &salts : nullptr;

  PWEBAUTHN_ASSERTION answer = nullptr;
  const HRESULT result = _functions.getAssertion(_window, name.c_str(), &_data, &options, &answer);
  if (FAILED(result) || answer == nullptr)
    words.Take(OutcomeOf(result));
  else
    words.Take(task, isDiscoverable, WhatIsSaid(*answer));
  if (answer == nullptr)
    return;
  if (answer->dwVersion >= WEBAUTHN_ASSERTION_VERSION_3 && answer->pHmacSecret != nullptr)
  {
    if (answer->pHmacSecret->pbFirst != nullptr)
      SecureZeroMemory(answer->pHmacSecret->pbFirst, answer->pHmacSecret->cbFirst);
    if (answer->pHmacSecret->pbSecond != nullptr)
      SecureZeroMemory(answer->pHmacSecret->pbSecond, answer->pHmacSecret->cbSecond);
  }
  _functions.freeAssertion(answer);
}

// ── Whoever asks ──

std::expected<std::unique_ptr<WindowsSecurityKey>, PortFault>
WindowsSecurityKey::Ask(const SecurityKeyQuestion& _question, DWORD _windowOwner, HANDLE _completionPort, ULONG_PTR _completionKey) noexcept
{
  if (!IsSecurityKeyQuestion(_question))
    return std::unexpected(PortFault::Invalid);
  auto asking = std::make_shared<Asking>();
  asking->task = _question.task;
  asking->name.assign(_question.name.begin(), _question.name.end()); // both are ASCII
  asking->title.assign(_question.title.begin(), _question.title.end());
  asking->clientData.assign(_question.clientData.begin(), _question.clientData.end());
  for (const std::span<const std::uint8_t> id : _question.credentials)
    asking->credentials.emplace_back(id.begin(), id.end());
  asking->number.assign(_question.number.begin(), _question.number.end());
  asking->isPinRequired = _question.isPinRequired;
  asking->isDiscoverable = _question.isDiscoverable;
  asking->windowOwner = _windowOwner;
  asking->completionPort = _completionPort;
  asking->completionKey = _completionKey;
  if (!asking->words.HasRoom())
    return std::unexpected(PortFault::Exhausted);

  asking->forThread = asking;
  const HANDLE thread = CreateThread(nullptr, 0, &WindowsSecurityKey::ThreadMain, asking.get(), 0, nullptr);
  if (thread == nullptr)
  {
    asking->forThread.reset();
    return std::unexpected(PortFault::Exhausted);
  }
  return std::make_unique<WindowsSecurityKey>(std::move(asking), thread);
}

WindowsSecurityKey::WindowsSecurityKey(std::shared_ptr<Asking> _asking, HANDLE _thread) noexcept
  : m_asking(std::move(_asking)),
    m_thread(_thread)
{
}

WindowsSecurityKey::~WindowsSecurityKey()
{
  GiveUp();
  WaitForSingleObject(m_thread, GIVE_UP_WAIT_MILLISECONDS);
  CloseHandle(m_thread);
  const ExclusiveLock held(m_asking->lock);
  m_asking->completionPort = nullptr;
}

DWORD WINAPI WindowsSecurityKey::ThreadMain(void* _asking) noexcept
{
  Asking& asking = *static_cast<Asking*>(_asking);
  const std::shared_ptr<Asking> held = std::move(asking.forThread);
  asking.Run();
  const ExclusiveLock locked(asking.lock);
  // One that nobody waits for any more is wiped with the last of the two that hold it.
  if (asking.completionPort != nullptr && PostQueuedCompletionStatus(asking.completionPort, 0, asking.completionKey, nullptr) == FALSE)
    std::abort(); // a port that cannot post to its own queue can keep none of its promises
  return 0;
}

void WindowsSecurityKey::GiveUp() noexcept
{
  const ExclusiveLock held(m_asking->lock);
  m_asking->isGivenUp = true;
  if (m_asking->cancel != nullptr)
    static_cast<void>(m_asking->cancel(&m_asking->cancellation));
}

SecurityKeyAnswered WindowsSecurityKey::Answer() const noexcept
{
  return m_asking->words.Answer();
}

} // namespace Neuron::Platform
