// Tests/PlatformTests/StoreTests.cpp
//
// Byte stores through the platform contract, in real files on the machine the suite runs on (ADR-025, ADR-035, ADR-112,
// ADR-113). What every port does alike of reading back and removing is in StoreContract.h. What a
// loss of power does is in StoreLogTests.cpp, on a simulated disk. What the end of a process does is here:
// Tests/PortProbe writes a store, confined, and is stopped in the middle of it.
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Port.h"
#include "Tests/PlatformTests/StoreContract.h"

#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlatformTests
{

namespace
{

// Far longer than any of this takes: a store that has not answered by then will not.
constexpr std::uint64_t STORE_WAIT_NANOSECONDS = 30'000'000'000;

std::span<const std::uint8_t> Bytes(std::string_view _text)
{
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

std::string Utf8(const std::filesystem::path& _path)
{
  const std::u8string text = _path.u8string();
  return {text.begin(), text.end()};
}

/// An installation of its own for a test, with nothing in it.
std::filesystem::path EmptyInstallation(std::wstring_view _test)
{
  const auto folder = std::filesystem::temp_directory_path() / L"NeuronCoreStoreTests" / _test;
  std::filesystem::remove_all(folder);
  std::filesystem::create_directories(folder);
  return folder;
}

std::filesystem::path StorePath(const std::filesystem::path& _installation, std::wstring_view _file)
{
  return _installation / L"Stores" / (L"store-" + std::wstring(_file) + L".ncstore");
}

std::unique_ptr<Platform::Port> OpenIn(const std::filesystem::path& _installation)
{
  auto opened = Platform::OpenPort();
  if (!opened)
    Assert::Fail(std::format(L"OpenPort failed with fault {}", static_cast<std::uint32_t>(opened.error())).c_str());
  Assert::IsTrue((*opened)->OpenInstallation(Bytes(Utf8(_installation))).has_value());
  return std::move(*opened);
}

/// The next event, which is to be an E.
template <typename E> E Expect(Platform::Port& _port)
{
  const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + STORE_WAIT_NANOSECONDS);
  if (const auto* failed = std::get_if<Platform::StoreFailed>(&event); failed != nullptr && !std::holds_alternative<E>(event))
    Assert::Fail(std::format(L"the store failed with fault {}", static_cast<std::uint32_t>(failed->fault)).c_str());
  Assert::IsTrue(std::holds_alternative<E>(event), std::format(L"another event came: number {}", event.index()).c_str());
  return std::get<E>(event);
}

struct Store
{
  Platform::StoreId id{};
  std::vector<std::string> records;
  std::uint64_t cutBytes = 0;
};

Platform::StoreId StartOpening(Platform::Port& _port, std::string_view _name)
{
  const auto store = _port.OpenStore(_name);
  if (!store)
    Assert::Fail(std::format(L"OpenStore failed with fault {}", static_cast<std::uint32_t>(store.error())).c_str());
  return *store;
}

/// Opens a store and reads it to its end.
Store OpenWhole(Platform::Port& _port, std::string_view _name)
{
  Store store{.id = StartOpening(_port, _name), .records = {}};
  for (;;)
  {
    const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + STORE_WAIT_NANOSECONDS);
    if (const auto* record = std::get_if<Platform::RecordRead>(&event))
    {
      Assert::IsTrue(record->store == store.id);
      store.records.emplace_back(reinterpret_cast<const char*>(record->bytes.data()), record->bytes.size());
    }
    else if (const auto* opened = std::get_if<Platform::StoreOpened>(&event))
    {
      Assert::IsTrue(opened->store == store.id);
      Assert::AreEqual<std::uint64_t>(store.records.size(), opened->recordCount);
      store.cutBytes = opened->cutBytes;
      return store;
    }
    else
    {
      Assert::Fail(std::format(L"another event came: number {}", event.index()).c_str());
    }
  }
}

/// Flushes, and waits until this many records are durable.
void FlushAll(Platform::Port& _port, const Store& _store, std::uint64_t _recordCount)
{
  Assert::IsTrue(_port.Flush(_store.id).has_value());
  const auto durable = Expect<Platform::StoreDurable>(_port);
  Assert::IsTrue(durable.store == _store.id);
  Assert::AreEqual(_recordCount, durable.recordCount);
}

bool IsFault(const auto& _result, Platform::PortFault _fault)
{
  return !_result.has_value() && _result.error() == _fault;
}

std::string ReadFile(const std::filesystem::path& _path)
{
  std::ifstream file(_path, std::ios::binary);
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

/// A test that needs the probe, which Asan does not build. There it is marked as ignored, so that vstest counts it as skipped and not
/// as passed (ADR-070).
#if defined(__SANITIZE_ADDRESS__)
#   define PROBE_TEST_METHOD(_name)     \
     BEGIN_TEST_METHOD_ATTRIBUTE(_name) \
     TEST_IGNORE()                      \
     END_TEST_METHOD_ATTRIBUTE()        \
     TEST_METHOD(_name)
#else
#   define PROBE_TEST_METHOD(_name) TEST_METHOD(_name)
#endif

/// What the probe writes as its records (Tests/PortProbe/Main.cpp).
std::string ProbeRecord(std::uint64_t _number)
{
  return std::format("record {} ", _number) + std::string(static_cast<std::size_t>(_number * 37 % 3000), 'x');
}

/// The probe, started in the port's installation, and the channel it reports on.
struct Probe
{
  Platform::ProcessId process{};
  Platform::ChannelId channel{};
};

Probe StartProbe(Platform::Port& _port, std::string_view _startup, bool _isGrantedStorage)
{
  const auto pair = _port.CreateChannelPair();
  Assert::IsTrue(pair.has_value());
  const std::array handed{pair->second};
  Platform::ProcessStart start{};
  start.program = "PortProbe";
  start.channels = handed;
  start.startupBytes = Bytes(_startup);
  start.grants.storage = _isGrantedStorage;
  const auto started = _port.StartProcess(start);
  if (!started)
    Assert::Fail(std::format(L"StartProcess failed with fault {}", static_cast<std::uint32_t>(started.error())).c_str());
  return {*started, pair->first};
}

/// The probe's next report, or nothing once it has ended.
std::optional<std::string> NextReport(Platform::Port& _port, const Probe& _probe)
{
  const std::uint64_t deadline = _port.MonotonicNanoseconds() + STORE_WAIT_NANOSECONDS;
  for (;;)
  {
    const Platform::Event event = _port.Wait(deadline);
    if (std::holds_alternative<Platform::TimedOut>(event))
      Assert::Fail(L"the probe did not answer in time");
    if (const auto* message = std::get_if<Platform::MessageArrived>(&event); message != nullptr && message->channel == _probe.channel)
      return std::string(reinterpret_cast<const char*>(message->bytes.data()), message->bytes.size());
    if (const auto* ended = std::get_if<Platform::ProcessEnded>(&event); ended != nullptr && ended->process == _probe.process)
      return std::nullopt;
  }
}

/// Lets the probe go once it has said what it had to.
void EndProbe(Platform::Port& _port, const Probe& _probe)
{
  _port.CloseChannel(_probe.channel);
  while (NextReport(_port, _probe))
  {
  }
}

/// Takes away the folder's entry for this account, or sets it to one for reading the folder alone.
void ChangeAccountsEntry(const std::filesystem::path& _folder, ACCESS_MODE _how)
{
  std::wstring folder = _folder.wstring();
  std::wstring account = L"CURRENT_USER";
  PACL list = nullptr;
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  Assert::AreEqual<DWORD>(ERROR_SUCCESS, GetNamedSecurityInfoW(folder.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                                               &list, nullptr, &descriptor));
  EXPLICIT_ACCESS_W entry{};
  BuildExplicitAccessWithNameW(&entry, account.data(), FILE_GENERIC_READ, _how, NO_INHERITANCE);
  PACL changed = nullptr;
  const DWORD made = SetEntriesInAclW(1, &entry, list, &changed);
  LocalFree(descriptor);
  Assert::AreEqual<DWORD>(ERROR_SUCCESS, made);
  const DWORD set = SetNamedSecurityInfoW(folder.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, changed, nullptr);
  LocalFree(changed);
  Assert::AreEqual<DWORD>(ERROR_SUCCESS, set);
}

/// The machine this runs on, for StoreContract.h.
class RealWorld
{
public:
  explicit RealWorld(std::wstring_view _test)
    : m_installation(EmptyInstallation(_test)),
      m_port(OpenIn(m_installation))
  {
  }

  [[nodiscard]] Platform::Port& Port() const
  {
    return *m_port;
  }

  void StartAgain()
  {
    m_port.reset();
    m_port = OpenIn(m_installation);
  }

  /// The port lets nobody else write to an open store, so this writes through the port's own handle to the file, which
  /// it looks for among this process's.
  void Damage(std::wstring_view _name, Platform::RecordPlace _place) const
  {
    const std::filesystem::path path = StorePath(m_installation, _name);
    constexpr ULONG HANDLE_VALUE_MAX = 0x10000;
    constexpr ULONG HANDLE_STEP = 4;
    bool isDone = false;
    for (ULONG value = HANDLE_STEP; value < HANDLE_VALUE_MAX && !isDone; value += HANDLE_STEP)
    {
      const HANDLE file = ULongToHandle(value);
      std::array<wchar_t, 1024> name{};
      if (GetFileType(file) != FILE_TYPE_DISK || GetFinalPathNameByHandleW(file, name.data(), static_cast<DWORD>(name.size()), 0) == 0 ||
          !std::wstring_view(name.data()).ends_with(path.filename().native()))
        continue;
      OVERLAPPED at{};
      at.Offset = static_cast<DWORD>(static_cast<std::uint64_t>(_place) + 8); // the first of the record's own bytes
      constexpr char OTHER = '#';
      DWORD written = 0;
      isDone = WriteFile(file, &OTHER, 1, &written, &at) != FALSE;
    }
    Assert::IsTrue(isDone, L"the port's file was not found");
  }
  void Damage(std::string_view _name, std::uint64_t /*_number*/, Platform::RecordPlace _place) const
  {
    Damage(std::wstring(_name.begin(), _name.end()), _place);
  }

private:
  std::filesystem::path m_installation;
  std::unique_ptr<Platform::Port> m_port;
};

} // namespace

TEST_CLASS(StoreTests)
{
public:
  TEST_METHOD(RecordsAreReadBackByTheirPlaces)
  {
    RealWorld world(L"Places");
    StoreContract::RecordsAreReadBackByTheirPlaces(world);
  }

  TEST_METHOD(OnlyAPlaceInAnOpenStoreIsRead)
  {
    RealWorld world(L"OnlyPlaces");
    StoreContract::OnlyAPlaceInAnOpenStoreIsRead(world);
  }

  TEST_METHOD(ADamagedRecordIsRefusedAndSoIsItsStore)
  {
    RealWorld world(L"Damaged");
    StoreContract::ADamagedRecordIsRefusedAndSoIsItsStore(world);
  }

  TEST_METHOD(ARemovedStoreIsGoneAndItsNameIsFree)
  {
    RealWorld world(L"Removed");
    StoreContract::ARemovedStoreIsGoneAndItsNameIsFree(world);
  }

  TEST_METHOD(ARemovalNobodyWaitsForLeavesTheStoreWholeOrGone)
  {
    RealWorld world(L"RemovedUnheard");
    StoreContract::ARemovalNobodyWaitsForLeavesTheStoreWholeOrGone(world);
  }

  TEST_METHOD(AStoreGivesBackWhatWasMadeDurableInOrder)
  {
    const auto installation = EmptyInstallation(L"InOrder");
    const std::vector<std::string> records{"first", "", std::string("a\0b", 3), std::string(100'000, 'x'), "last"};
    auto port = OpenIn(installation);
    Store store = OpenWhole(*port, "Chunks");
    Assert::IsTrue(store.records.empty());
    Assert::AreEqual<std::uint64_t>(0u, store.cutBytes);
    for (const std::string& record : records)
      Assert::IsTrue(port->Append(store.id, Bytes(record)).has_value());
    FlushAll(*port, store, records.size());
    // A flush with nothing new to flush is answered as any other.
    FlushAll(*port, store, records.size());
    port.reset();

    port = OpenIn(installation);
    store = OpenWhole(*port, "Chunks");
    Assert::IsTrue(records == store.records);
    // The count goes on from what was there.
    Assert::IsTrue(port->Append(store.id, Bytes("more")).has_value());
    FlushAll(*port, store, records.size() + 1);
  }

  TEST_METHOD(AStoreIsNamedInAnInstallationAndOpenOnce)
  {
    const auto installation = EmptyInstallation(L"Named");
    {
      auto outside = Platform::OpenPort();
      Assert::IsTrue(outside.has_value());
      Assert::IsTrue(IsFault((*outside)->OpenStore("Chunks"), Platform::PortFault::Invalid));
    }
    auto port = OpenIn(installation);
    for (const std::string_view name : {std::string_view(""), std::string_view("a.b"), std::string_view("..\\a"), std::string_view("a b"),
                                        std::string_view("a_b"), std::string_view("ThirtyThreeCharactersIsOneTooMany")})
      Assert::IsTrue(IsFault(port->OpenStore(name), Platform::PortFault::Invalid));

    // Names Windows would take for one another, or for a device, are stores of their own.
    std::vector<Store> stores;
    for (const std::string_view name : {std::string_view("chunks"), std::string_view("Chunks"), std::string_view("nul"),
                                        std::string_view("ThirtyTwoCharactersIsNotTooMany1")})
    {
      stores.push_back(OpenWhole(*port, name));
      Assert::IsTrue(port->Append(stores.back().id, Bytes(name)).has_value());
      FlushAll(*port, stores.back(), 1);
    }
    Assert::IsTrue(IsFault(port->OpenStore("chunks"), Platform::PortFault::Invalid));
    for (const Store& store : stores)
      port->CloseStore(store.id);
    for (const std::string_view name : {std::string_view("chunks"), std::string_view("Chunks"), std::string_view("nul")})
      Assert::IsTrue(std::vector{std::string(name)} == OpenWhole(*port, name).records);
  }

  TEST_METHOD(AppendsAreTakenOnlyByAnOpenStoreAndUpToTheCeiling)
  {
    auto port = OpenIn(EmptyInstallation(L"Refused"));
    const auto id = StartOpening(*port, "Chunks");
    Assert::IsTrue(IsFault(port->Append(id, Bytes("early")), Platform::PortFault::Invalid));
    Assert::IsTrue(IsFault(port->Flush(id), Platform::PortFault::Invalid));
    Assert::IsTrue(Expect<Platform::StoreOpened>(*port).store == id);
    const std::string largest(Platform::STORE_RECORD_BYTES_MAX, 'x');
    Assert::IsTrue(IsFault(port->Append(id, Bytes(largest + "x")), Platform::PortFault::Invalid));
    Assert::IsTrue(port->Append(id, Bytes(largest)).has_value());
    Assert::IsTrue(port->Flush(id).has_value());
    Assert::AreEqual<std::uint64_t>(1u, Expect<Platform::StoreDurable>(*port).recordCount);

    Assert::IsTrue(IsFault(port->Append(Platform::StoreId{12345}, Bytes("x")), Platform::PortFault::Invalid));
    port->CloseStore(id);
    Assert::IsTrue(IsFault(port->Append(id, Bytes("late")), Platform::PortFault::Invalid));
    Assert::IsTrue(IsFault(port->Flush(id), Platform::PortFault::Invalid));
    const Store again = OpenWhole(*port, "Chunks");
    Assert::IsTrue(std::vector{largest} == again.records);
    Assert::IsTrue(again.id != id);
  }

  TEST_METHOD(ManyRecordsComeBackEachWithItsOwnBytes)
  {
    const auto installation = EmptyInstallation(L"Many");
    auto port = OpenIn(installation);
    const Store store = OpenWhole(*port, "Chunks");
    constexpr std::uint32_t RECORD_COUNT = 40'000;
    std::vector<std::string> records;
    records.reserve(RECORD_COUNT);
    for (std::uint32_t number = 0; number < RECORD_COUNT; ++number)
      records.push_back(std::format("{}", number) + std::string(number % 97, '.'));
    for (const std::string& record : records)
      Assert::IsTrue(port->Append(store.id, Bytes(record)).has_value());
    FlushAll(*port, store, records.size());
    port->CloseStore(store.id);
    Assert::IsTrue(records == OpenWhole(*port, "Chunks").records);
  }

  TEST_METHOD(AStoreThatIsFullSaysWhenItHasRoom)
  {
    auto port = OpenIn(EmptyInstallation(L"Full"));
    const Store store = OpenWhole(*port, "Chunks");
    // The disk can be faster than this loop, so it goes on until it is told Full, up to far more than fits.
    const std::string record(Platform::STORE_RECORD_BYTES_MAX, 'x');
    constexpr std::uint64_t RECORD_COUNT_MAX = 100;
    std::uint64_t appended = 0;
    bool isFull = false;
    while (!isFull && appended < RECORD_COUNT_MAX)
    {
      const auto result = port->Append(store.id, Bytes(record));
      isFull = !result.has_value();
      Assert::IsTrue(!isFull || result.error() == Platform::PortFault::Full);
      appended += isFull ? 0u : 1u;
    }
    if (!isFull)
    {
      Logger::WriteMessage("the disk kept up with 400 MiB: nothing was ever Full\n");
      return;
    }
    Assert::IsTrue(Expect<Platform::StoreWritable>(*port).store == store.id);
    Assert::IsTrue(port->Append(store.id, Bytes(record)).has_value());
    FlushAll(*port, store, appended + 1);
  }

  TEST_METHOD(ATornEndIsCutAndTheStoreGoesOn)
  {
    const auto installation = EmptyInstallation(L"Torn");
    auto port = OpenIn(installation);
    Store store = OpenWhole(*port, "chunks");
    for (const std::string_view record : {std::string_view("one"), std::string_view("two"), std::string_view("three")})
      Assert::IsTrue(port->Append(store.id, Bytes(record)).has_value());
    FlushAll(*port, store, 3);
    port.reset();

    // Half a record after them, as a process leaves that is stopped while it writes: a length of 8, and 3 bytes of it.
    const auto path = StorePath(installation, L"chunks");
    const auto wholeBytes = std::filesystem::file_size(path);
    // Text mode would change a line end, and there is none in it.
    std::ofstream(path, std::ios::app) << std::string("\x08\0\0\0crc!abc", 11);
    port = OpenIn(installation);
    store = OpenWhole(*port, "chunks");
    Assert::IsTrue(std::vector<std::string>{"one", "two", "three"} == store.records);
    Assert::AreEqual<std::uint64_t>(11, store.cutBytes);
    Assert::AreEqual<std::uint64_t>(wholeBytes, std::filesystem::file_size(path));
    Assert::IsTrue(port->Append(store.id, Bytes("four")).has_value());
    FlushAll(*port, store, 4);
    port->CloseStore(store.id);
    store = OpenWhole(*port, "chunks");
    Assert::IsTrue(std::vector<std::string>{"one", "two", "three", "four"} == store.records);
    Assert::AreEqual<std::uint64_t>(0u, store.cutBytes);
  }

  TEST_METHOD(AStoreThatMissesADurableByteIsLeftAsItIs)
  {
    const auto installation = EmptyInstallation(L"Shorter");
    auto port = OpenIn(installation);
    const Store store = OpenWhole(*port, "chunks");
    for (const std::string_view record : {std::string_view("one"), std::string_view("two")})
      Assert::IsTrue(port->Append(store.id, Bytes(record)).has_value());
    FlushAll(*port, store, 2);
    port.reset();

    const auto path = StorePath(installation, L"chunks");
    std::filesystem::resize_file(path, std::filesystem::file_size(path) - 1);
    const std::string before = ReadFile(path);
    port = OpenIn(installation);
    StartOpening(*port, "chunks");
    Assert::IsTrue(Expect<Platform::StoreFailed>(*port).fault == Platform::PortFault::Damaged);
    port.reset();
    Assert::IsTrue(before == ReadFile(path));
  }

  TEST_METHOD(AFileThatIsNoStoreFailsAndIsLeftAsItIs)
  {
    const auto installation = EmptyInstallation(L"NoStore");
    const auto path = StorePath(installation, L"chunks");
    std::filesystem::create_directories(path.parent_path());
    const std::string text = "this was never a store of NeuronCore's";
    std::ofstream(path, std::ios::binary) << text;
    auto port = OpenIn(installation);
    const auto id = StartOpening(*port, "chunks");
    const auto failed = Expect<Platform::StoreFailed>(*port);
    Assert::IsTrue(failed.store == id && failed.fault == Platform::PortFault::Damaged);
    Assert::AreEqual(text, ReadFile(path));
    // It is closed: its number names nothing, and its name can be opened again.
    Assert::IsTrue(IsFault(port->Append(id, Bytes("x")), Platform::PortFault::Invalid));
    std::filesystem::remove(path);
    Assert::IsTrue(OpenWhole(*port, "chunks").records.empty());
  }

  TEST_METHOD(AStoreAnotherProcessHasOpenFails)
  {
    const auto installation = EmptyInstallation(L"Shared");
    auto port = OpenIn(installation);
    port->CloseStore(OpenWhole(*port, "chunks").id);
    OpenWhole(*port, "other"); // by when the first has let go of its file, or soon after
    const auto path = StorePath(installation, L"chunks");
    HANDLE file = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 100 && file == INVALID_HANDLE_VALUE; ++attempt)
    {
      file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
      if (file == INVALID_HANDLE_VALUE)
        Sleep(20);
    }
    Assert::IsTrue(file != INVALID_HANDLE_VALUE);
    StartOpening(*port, "chunks");
    Assert::IsTrue(Expect<Platform::StoreFailed>(*port).fault == Platform::PortFault::Failed);
    CloseHandle(file);

    // And while the port has it, nobody else writes to it.
    OpenWhole(*port, "chunks");
    file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    Assert::IsTrue(file == INVALID_HANDLE_VALUE);
  }

  TEST_METHOD(AStoreClosedAndOpenedAtOnceHoldsAWholePrefix)
  {
    auto port = OpenIn(EmptyInstallation(L"Again"));
    std::vector<std::string> records;
    std::uint64_t durable = 0;
    for (std::uint32_t round = 0; round < 20; ++round)
    {
      const Store store = OpenWhole(*port, "chunks");
      Assert::IsTrue(store.records.size() >= durable && store.records.size() <= records.size());
      Assert::IsTrue(std::ranges::equal(store.records, std::span(records).first(store.records.size())));
      records.resize(store.records.size());
      for (std::uint32_t number = 0; number < 50; ++number)
      {
        records.push_back(std::format("{} {}", round, number) + std::string(std::size_t{number} * 100, '.'));
        Assert::IsTrue(port->Append(store.id, Bytes(records.back())).has_value());
        if (number == 25)
        {
          FlushAll(*port, store, records.size());
          durable = records.size();
        }
      }
      port->CloseStore(store.id);
      // Closed again before it is open, and with a record delivered and more to come.
      port->CloseStore(StartOpening(*port, "chunks"));
      const auto reading = StartOpening(*port, "chunks");
      Assert::IsTrue(Expect<Platform::RecordRead>(*port).store == reading);
      port->CloseStore(reading);
    }
    // Nothing is left to be heard of any of them.
    Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(port->Wait(port->MonotonicNanoseconds() + 50'000'000)));
  }

  TEST_METHOD(AProcessHasAtMostSoManyStoresOpen)
  {
    auto port = OpenIn(EmptyInstallation(L"Count"));
    for (std::size_t number = 0; number < Platform::STORE_COUNT_MAX; ++number)
      OpenWhole(*port, std::format("s{}", number));
    Assert::IsTrue(IsFault(port->OpenStore("more"), Platform::PortFault::Exhausted));
  }

  PROBE_TEST_METHOD(AStoppedProcessLosesNoDurableRecord)
  {
    // The probe writes a store, confined, and is stopped in the middle of a write, three times over. Each time every
    // record it was told was durable is there, and what is there is its records in order.
    const auto installation = EmptyInstallation(L"Stopped");
    std::uint64_t durable = 0;
    for (int round = 0; round < 3; ++round)
    {
      auto port = OpenIn(installation);
      const Probe probe = StartProbe(*port, "store\nchunks", true);
      const std::string opened = NextReport(*port, probe).value_or("no report");
      Assert::IsTrue(opened.starts_with("opened "), std::wstring(opened.begin(), opened.end()).c_str());
      Assert::IsTrue(std::stoull(opened.substr(7)) >= durable);
      int reports = 0;
      while (const auto report = NextReport(*port, probe))
      {
        Assert::IsTrue(report->starts_with("durable "), std::wstring(report->begin(), report->end()).c_str());
        durable = std::stoull(report->substr(8));
        if (++reports == 20 + round)
          port->StopProcess(probe.process);
      }
      Assert::IsTrue(reports >= 20 + round);

      const Store store = OpenWhole(*port, "chunks");
      Assert::IsTrue(store.records.size() >= durable);
      for (std::size_t number = 0; number < store.records.size(); ++number)
        Assert::IsTrue(store.records[number] == ProbeRecord(number));
    }
  }

  PROBE_TEST_METHOD(OnlyAProcessGrantedStorageReachesTheStores)
  {
    const auto installation = EmptyInstallation(L"Granted");
    auto port = OpenIn(installation);
    port->CloseStore(OpenWhole(*port, "chunks").id);
    const std::string reach = "reach\n" + Utf8(installation / L"Stores");

    // The same program without the grant, with it, and without it again: what it had is taken away.
    for (const bool isGranted : {false, true, false})
    {
      const Probe probe = StartProbe(*port, reach, isGranted);
      const std::string answer = isGranted ? "allowed" : "denied";
      for (const std::string what : {"read ", "write "})
      {
        const std::string report = NextReport(*port, probe).value_or("no report");
        Assert::IsTrue(report == what + answer, std::wstring(report.begin(), report.end()).c_str());
      }
      EndProbe(*port, probe);
    }
    const Probe probe = StartProbe(*port, "store\nchunks", false);
    const auto report = NextReport(*port, probe);
    Assert::IsTrue(report == std::format("refused {}", static_cast<std::uint32_t>(Platform::PortFault::Denied)));
    EndProbe(*port, probe);
  }

  /// A folder at the root of a disk admits the account only as one of those who signed in. What a confined process writes
  /// has to admit the account by name, so the port adds that (ADR-147).
  PROBE_TEST_METHOD(AStoreIsWrittenWhereTheAccountIsAdmittedOnlyAsOneOfAGroup)
  {
    const auto installation = EmptyInstallation(L"OfAGroup");
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    Assert::IsTrue(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;OICI;FA;;;BA)(A;OICI;FA;;;SY)(A;OICI;0x1301bf;;;AU)",
                                                                        SDDL_REVISION_1, &descriptor, nullptr) != FALSE);
    PACL list = nullptr;
    BOOL isPresent = FALSE;
    BOOL isDefault = FALSE;
    std::wstring folder = installation.wstring();
    const bool isSet = GetSecurityDescriptorDacl(descriptor, &isPresent, &list, &isDefault) != FALSE &&
                       SetNamedSecurityInfoW(folder.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                             nullptr, nullptr, list, nullptr) == ERROR_SUCCESS;
    LocalFree(descriptor);
    Assert::IsTrue(isSet, L"the folder's list");
    auto port = OpenIn(installation);
    port->CloseStore(OpenWhole(*port, "chunks").id);
    // Then as an installation from before the account's entry, with the container's alone, and with one for the account that
    // allows less and reaches no file.
    for (const ACCESS_MODE before : {NOT_USED_ACCESS, REVOKE_ACCESS, SET_ACCESS})
    {
      if (before != NOT_USED_ACCESS)
        ChangeAccountsEntry(installation / L"Stores", before);
      const Probe probe = StartProbe(*port, "reach\n" + Utf8(installation / L"Stores"), true);
      Assert::AreEqual(std::string("read allowed"), NextReport(*port, probe).value_or("no report"));
      Assert::AreEqual(std::string("write allowed"), NextReport(*port, probe).value_or("no report"));
      EndProbe(*port, probe);
    }
  }
};

} // namespace Neuron::PlatformTests
