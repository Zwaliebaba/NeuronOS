// Tests/RuntimeTests/HandleTests.cpp
//
// Handles and their protocol states (Design/Components.md, "What `calli` reads" and "Handles and protocol state";
// ADR-009; AGENTS.md R27): a handle names only what the component was handed, a call is one the handle's state
// allows, and the state moves by the effect of the call and by nothing else. The runtime's check is the only
// enforcement there is, so every refusal is tried here with instructions no compiler would write.
#include "pch.h"
#include "PCode/ComponentFile.h"
#include "PCode/Fault.h"
#include "PCode/Outcome.h"
#include "Runtime/Instance.h"
#include "Tests/RuntimeTests/CallHelpers.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

using PCode::Detail;

constexpr std::uint64_t BASE = PCode::MEMORY_BASE_ADDRESS;

// The interface `File`, whose handle has three states: 0 shut, 1 open, 2 unsure.
//
//   Open     in 0: done -> 1, no effect -> 0
//   Read     in 1: done -> 1, no effect -> 1
//   Close    in 1: done -> closed, no effect -> 1
//   Try      in 0: done -> 0, no effect -> 2      takes a bool, so the runtime can refuse it after the protocol allowed it
//   Recover  in 2: done -> 0, no effect -> 2
//   Peek     in every state, changing none
//   Fetch    in 0: done -> 1, no effect -> 2      returns an array, so its answer can be refused
struct FileOperation
{
  std::string_view name;
  std::string_view lines;
  std::uint32_t valueSlotCount = 0;
};

constexpr std::array<FileOperation, 7> FILE_OPERATIONS{{
  {"Open", "    .protocol 0 1 0\n", 0},
  {"Read", "    .protocol 1 1 1\n", 0},
  {"Close", "    .protocol 1 closed 1\n", 0},
  {"Try", "    .protocol 0 0 2\n    .param value bool\n", 1},
  {"Recover", "    .protocol 2 0 2\n", 0},
  {"Peek", "", 0},
  {"Fetch", "    .protocol 0 1 2\n    .param value u32\n    .result array 1 { u8*1 @0 }\n", 4},
}};

constexpr std::uint32_t OPEN = 0;
constexpr std::uint32_t READ = 1;
constexpr std::uint32_t CLOSE = 2;
constexpr std::uint32_t TRY = 3;
constexpr std::uint32_t RECOVER = 4;
constexpr std::uint32_t PEEK = 5;
constexpr std::uint32_t FETCH = 6;
constexpr std::uint32_t FILE_OPERATION_COUNT = 7;

[[nodiscard]] std::string FileInterface(bool _isExported)
{
  std::string text = std::string(".interface File fused ") + (_isExported ? "export" : "import") + "\n  .states 3\n";
  for (const FileOperation& operation : FILE_OPERATIONS)
  {
    text +=
      "  .operation " + std::string(operation.name) + (operation.name == "Peek" ? " read\n" : " write\n") + std::string(operation.lines);
    if (_isExported)
    {
      text += "    .export " + std::string(operation.name) + "\n";
    }
  }
  return text + ".end\n";
}

[[nodiscard]] std::string OtherInterface(bool _isExported)
{
  return std::string(".interface Other fused ") + (_isExported ? "export" : "import") + "\n  .operation Ping write\n" +
         (_isExported ? "    .export Ping\n" : "") + ".end\n";
}

// A component that exports File and Other. Every function counts the call in the 8 bytes at its first address and
// answers *done*. Fetch says it returns as many bytes as it is told, whatever the room.
[[nodiscard]] std::string FileServiceText()
{
  std::string text =
    ".version 1\n.memory 256\n.frames 16\n.callarea 32\n" + FileInterface(true) + OtherInterface(true) + ".data\ncalls: .u64 0\n";
  for (const FileOperation& operation : FILE_OPERATIONS)
  {
    const std::uint32_t parameters = operation.valueSlotCount + 1;
    text += ".function " + std::string(operation.name) + " returns params " + std::to_string(parameters) + " slots " +
            std::to_string(parameters + 2) + "\n";
    // CountCall takes nothing and returns nothing, so both of the call's slots are fields without a meaning: zero.
    text += "    call    CountCall, s0, s0\n";
    if (operation.name == "Fetch")
    {
      // s1 how many it says, s2 the array, s3 the room, s4 where the count goes
      text += "    st32    s1, s4, 0\n";
    }
    text += "    const32 s" + std::to_string(parameters + 1) + ", 1\n    ret     s" + std::to_string(parameters + 1) + "\n.end\n";
  }
  text += R"pasm(
.function Ping returns params 1 slots 3
    call    CountCall, s0, s0
    const32 s2, 1
    ret     s2
.end
.function CountCall params 0 slots 2
    const32 s0, calls
    ld64    s1, s0, 0
    addi64  s1, 1
    st64    s1, s0, 0
    retv
.end
)pasm";
  return text;
}

// A component that imports File twice and Other once, so it is handed three handles: 1 and 2 are files, 3 is the
// other. Its list holds File at places 0 and 1 and Other at place 2, and since two entries share a name each `calli`
// names its interface by its place. For each place and each operation there is a function that makes the call.
[[nodiscard]] std::string FileClientText()
{
  std::string text = ".version 1\n.memory 256\n.frames 32\n" + FileInterface(false) + FileInterface(false) + OtherInterface(false);
  for (std::uint32_t place = 0; place < 2; ++place)
  {
    for (std::uint32_t operation = 0; operation < FILE_OPERATION_COUNT; ++operation)
    {
      text += Stub("Call" + std::to_string(place) + std::string(FILE_OPERATIONS[operation].name),
                   std::to_string((place * 65536) + operation), FILE_OPERATIONS[operation].valueSlotCount);
    }
  }
  text += Stub("CallPing", std::to_string(2 * 65536), 0);
  // The same calls asked for again, which nothing here can be.
  text += Stub("RetryRead", std::to_string(READ), 0, "retryi");
  text += Stub("RetryPing", std::to_string(2 * 65536), 0, "retryi");
  return text;
}

constexpr std::uint32_t CLIENT = 0;
constexpr std::uint32_t FIRST_SERVICE = 1;
constexpr std::uint32_t SECOND_SERVICE = 2;

constexpr std::uint64_t FIRST_FILE = 1;
constexpr std::uint64_t SECOND_FILE = 2;
constexpr std::uint64_t OTHER = 3;

// The client's function that calls an operation of File through the entry at a place of its list.
[[nodiscard]] constexpr std::uint32_t FileCall(std::uint32_t _operation, std::uint32_t _place = 0) noexcept
{
  return 1 + (_place * FILE_OPERATION_COUNT) + _operation;
}

constexpr std::uint32_t CALL_PING = 1 + (2 * FILE_OPERATION_COUNT);
constexpr std::uint32_t RETRY_READ = CALL_PING + 1;
constexpr std::uint32_t RETRY_PING = CALL_PING + 2;

// The first file is the first service's, the second file the second service's, and the other is the first's again.
[[nodiscard]] std::vector<Group::Part> ClientAndTwoServices()
{
  static const std::string CLIENT_TEXT = FileClientText();
  static const std::string SERVICE_TEXT = FileServiceText();
  return {
    {CLIENT_TEXT, {Group::ToComponent(FIRST_SERVICE, 0), Group::ToComponent(SECOND_SERVICE, 0), Group::ToComponent(FIRST_SERVICE, 1)}},
    {SERVICE_TEXT, {}},
    {SERVICE_TEXT, {}}};
}

// A call of an operation with no values, on a handle.
[[nodiscard]] std::uint64_t Do(Group& _group, std::uint32_t _operation, std::uint64_t _handle, std::uint32_t _place = 0)
{
  return _group.Returns(CLIENT, FileCall(_operation, _place), {_handle});
}

[[nodiscard]] std::uint64_t Try(Group& _group, std::uint64_t _handle, std::uint64_t _flag)
{
  return _group.Returns(CLIENT, FileCall(TRY), {_handle, _flag});
}

// Fetch into 4 bytes of room at the client's address BASE + 64, with the count at BASE + 72.
[[nodiscard]] std::uint64_t Fetch(Group& _group, std::uint64_t _handle, std::uint64_t _saidCount)
{
  return _group.Returns(CLIENT, FileCall(FETCH), {_handle, _saidCount, BASE + 64, 4, BASE + 72});
}

[[nodiscard]] std::uint64_t Calls(const Group& _group, std::uint32_t _service)
{
  return _group.U64At(_service, BASE);
}

} // namespace

TEST_CLASS(HandleTests)
{
public:
  TEST_METHOD(AHandleStartsInItsProtocolsFirstStateAndMovesByWhatWasDone)
  {
    Group group(ClientAndTwoServices());
    // Shut: only Open, Try, Fetch and Peek are allowed.
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Do(group, READ, FIRST_FILE));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Do(group, CLOSE, FIRST_FILE));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Do(group, RECOVER, FIRST_FILE));
    Assert::AreEqual(std::uint64_t{0}, Calls(group, FIRST_SERVICE));
    // A call that was out of order changed nothing: the handle is still shut, and Open is still allowed.
    Assert::AreEqual(DONE, Do(group, OPEN, FIRST_FILE));
    // Open: Read and Close, and not Open again.
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Do(group, OPEN, FIRST_FILE));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Try(group, FIRST_FILE, 1));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Do(group, RECOVER, FIRST_FILE));
    Assert::AreEqual(DONE, Do(group, READ, FIRST_FILE));
    Assert::AreEqual(DONE, Do(group, READ, FIRST_FILE));
    Assert::AreEqual(std::uint64_t{3}, Calls(group, FIRST_SERVICE));
    Assert::AreEqual(DONE, Do(group, CLOSE, FIRST_FILE));
    Assert::AreEqual(std::uint64_t{4}, Calls(group, FIRST_SERVICE));
  }

  TEST_METHOD(AClosedHandleAllowsNothing)
  {
    Group group(ClientAndTwoServices());
    Assert::AreEqual(DONE, Do(group, OPEN, FIRST_FILE));
    Assert::AreEqual(DONE, Do(group, CLOSE, FIRST_FILE));
    for (std::uint32_t operation = 0; operation < FILE_OPERATION_COUNT; ++operation)
    {
      if (operation == TRY || operation == FETCH)
      {
        continue;
      }
      // Peek too, which is allowed in every state: closed is not a state.
      Assert::AreEqual(RejectedFor(Detail::Closed), Do(group, operation, FIRST_FILE));
    }
    // Before anything about the call's values is looked at.
    Assert::AreEqual(RejectedFor(Detail::Closed), Try(group, FIRST_FILE, 2));
    Assert::AreEqual(RejectedFor(Detail::Closed), group.Returns(CLIENT, FileCall(FETCH), {FIRST_FILE, 0, 0, 4, 0}));
    Assert::AreEqual(RejectedFor(Detail::Closed), group.Returns(CLIENT, RETRY_READ, {FIRST_FILE}));
    Assert::AreEqual(std::uint64_t{2}, Calls(group, FIRST_SERVICE));
    // It stays closed, and the other handles are as they were.
    Assert::AreEqual(RejectedFor(Detail::Closed), Do(group, OPEN, FIRST_FILE));
    Assert::AreEqual(DONE, Do(group, OPEN, SECOND_FILE));
    Assert::AreEqual(DONE, group.Returns(CLIENT, CALL_PING, {OTHER}));
  }

  TEST_METHOD(EachHandleHasAStateOfItsOwn)
  {
    Group group(ClientAndTwoServices());
    Assert::AreEqual(DONE, Do(group, OPEN, FIRST_FILE));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Do(group, READ, SECOND_FILE));
    Assert::AreEqual(DONE, Do(group, READ, FIRST_FILE));
    Assert::AreEqual(DONE, Do(group, OPEN, SECOND_FILE));
    Assert::AreEqual(DONE, Do(group, CLOSE, FIRST_FILE));
    Assert::AreEqual(DONE, Do(group, READ, SECOND_FILE));
    // Each handle leads to the service it was bound to.
    Assert::AreEqual(std::uint64_t{3}, Calls(group, FIRST_SERVICE));
    Assert::AreEqual(std::uint64_t{2}, Calls(group, SECOND_SERVICE));
  }

  TEST_METHOD(AnInterfaceListedTwiceIsOneInterfaceAndTheStateIsTheHandles)
  {
    // The client lists File twice, once for each handle. A `calli` that names either entry names File, so either
    // goes with either handle, and the state that is looked at is the handle's.
    Group group(ClientAndTwoServices());
    Assert::AreEqual(DONE, Do(group, OPEN, FIRST_FILE, 1));
    Assert::AreEqual(DONE, Do(group, READ, FIRST_FILE, 0));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Do(group, READ, SECOND_FILE, 1));
    Assert::AreEqual(DONE, Do(group, OPEN, SECOND_FILE, 0));
    Assert::AreEqual(DONE, Do(group, CLOSE, SECOND_FILE, 1));
    Assert::AreEqual(RejectedFor(Detail::Closed), Do(group, PEEK, SECOND_FILE, 0));
    Assert::AreEqual(std::uint64_t{2}, Calls(group, FIRST_SERVICE));
    Assert::AreEqual(std::uint64_t{2}, Calls(group, SECOND_SERVICE));
  }

  TEST_METHOD(AHandleOfAnotherInterfaceRejectsTheCall)
  {
    Group group(ClientAndTwoServices());
    for (std::uint32_t operation = 0; operation < FILE_OPERATION_COUNT; ++operation)
    {
      if (operation == TRY || operation == FETCH)
      {
        continue;
      }
      Assert::AreEqual(RejectedFor(Detail::WrongInterface), Do(group, operation, OTHER));
      Assert::AreEqual(RejectedFor(Detail::WrongInterface), Do(group, operation, OTHER, 1));
    }
    Assert::AreEqual(RejectedFor(Detail::WrongInterface), group.Returns(CLIENT, CALL_PING, {FIRST_FILE}));
    Assert::AreEqual(RejectedFor(Detail::WrongInterface), group.Returns(CLIENT, CALL_PING, {SECOND_FILE}));
    // Before the values are looked at, and for a call asked for again as well.
    Assert::AreEqual(RejectedFor(Detail::WrongInterface), Try(group, OTHER, 2));
    Assert::AreEqual(RejectedFor(Detail::WrongInterface), group.Returns(CLIENT, RETRY_READ, {OTHER}));
    Assert::AreEqual(RejectedFor(Detail::WrongInterface), group.Returns(CLIENT, RETRY_PING, {FIRST_FILE}));
    Assert::AreEqual(std::uint64_t{0}, Calls(group, FIRST_SERVICE));
    Assert::AreEqual(std::uint64_t{0}, Calls(group, SECOND_SERVICE));
    // Nothing moved: every handle is where it started.
    Assert::AreEqual(DONE, Do(group, OPEN, FIRST_FILE));
    Assert::AreEqual(DONE, Do(group, OPEN, SECOND_FILE));
    Assert::AreEqual(DONE, group.Returns(CLIENT, CALL_PING, {OTHER}));
    Assert::AreEqual(std::uint64_t{2}, Calls(group, FIRST_SERVICE));
  }

  TEST_METHOD(ANumberThatIsNoHandleRejectsTheCallWhateverTheInterface)
  {
    Group group(ClientAndTwoServices());
    for (const std::uint64_t handle : {std::uint64_t{0}, std::uint64_t{4}, std::uint64_t{0x100000001u}, std::uint64_t{0xFFFFFFFFFFFFFFFFu}})
    {
      Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), Do(group, OPEN, handle));
      Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), Do(group, READ, handle, 1));
      Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), group.Returns(CLIENT, CALL_PING, {handle}));
      Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), group.Returns(CLIENT, RETRY_READ, {handle}));
    }
    Assert::AreEqual(std::uint64_t{0}, Calls(group, FIRST_SERVICE));
  }

  TEST_METHOD(AnOperationWithoutAProtocolIsAllowedInEveryStateAndChangesNone)
  {
    Group group(ClientAndTwoServices());
    Assert::AreEqual(DONE, Do(group, PEEK, FIRST_FILE));
    Assert::AreEqual(DONE, Do(group, OPEN, FIRST_FILE)); // still shut, so Open is allowed
    Assert::AreEqual(DONE, Do(group, PEEK, FIRST_FILE));
    Assert::AreEqual(DONE, Do(group, READ, FIRST_FILE)); // still open
    // And in the third state.
    Assert::AreEqual(RejectedFor(Detail::BadValue), Try(group, SECOND_FILE, 2));
    Assert::AreEqual(DONE, Do(group, PEEK, SECOND_FILE));
    Assert::AreEqual(DONE, Do(group, RECOVER, SECOND_FILE)); // still unsure
  }

  TEST_METHOD(ACallTheRuntimeRefusesOnceTheProtocolAllowedItMovesTheStateAsACallWithNoEffect)
  {
    Group group(ClientAndTwoServices());
    // Try is allowed in state 0. A bool of 2 is refused on its way over, so the service never sees the call, and
    // the handle goes where the protocol says a call with no effect leaves it: state 2.
    Assert::AreEqual(RejectedFor(Detail::BadValue), Try(group, FIRST_FILE, 2));
    Assert::AreEqual(std::uint64_t{0}, Calls(group, FIRST_SERVICE));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Do(group, OPEN, FIRST_FILE));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Try(group, FIRST_FILE, 1));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Do(group, READ, FIRST_FILE));
    Assert::AreEqual(DONE, Do(group, RECOVER, FIRST_FILE));
    // Back in state 0. A Try that is carried out leaves it there.
    Assert::AreEqual(DONE, Try(group, FIRST_FILE, 1));
    Assert::AreEqual(DONE, Try(group, FIRST_FILE, 0));
    Assert::AreEqual(DONE, Do(group, OPEN, FIRST_FILE));
    Assert::AreEqual(std::uint64_t{4}, Calls(group, FIRST_SERVICE));
  }

  TEST_METHOD(ValuesThatDoNotFitMoveTheStateAsACallWithNoEffect)
  {
    Group group(ClientAndTwoServices());
    // Fetch is allowed in state 0. Room for 64 bytes does not fit the service's call area: the call is refused
    // before the service is entered, so for the caller it had no effect: state 2.
    Assert::AreEqual(RejectedFor(Detail::TooLarge), group.Returns(CLIENT, FileCall(FETCH), {FIRST_FILE, 0, BASE + 64, 64, BASE + 72}));
    Assert::AreEqual(std::uint64_t{0}, Calls(group, FIRST_SERVICE));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Fetch(group, FIRST_FILE, 4));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), Do(group, OPEN, FIRST_FILE));
    Assert::AreEqual(DONE, Do(group, RECOVER, FIRST_FILE));
    // One that fits is done: state 1.
    Assert::AreEqual(DONE, Fetch(group, FIRST_FILE, 4));
    Assert::AreEqual(DONE, Do(group, READ, FIRST_FILE));
    Assert::AreEqual(std::uint64_t{3}, Calls(group, FIRST_SERVICE));
  }

  TEST_METHOD(AnAnswerThatBreaksTheInterfaceStopsTheInstance)
  {
    // The service is entered and says it returns five bytes into room for four. That is its fault, where it
    // returned: Fetch is the service's function 7, and its `ret` is instruction 3. No state is left to ask about.
    Group group(ClientAndTwoServices());
    const Runtime::RunResult result = group.Call(CLIENT, FileCall(FETCH), {FIRST_FILE, 5, BASE + 64, 4, BASE + 72});
    ExpectFaultIn(result, FIRST_SERVICE, PCode::FaultKind::BadAnswer, FETCH + 1, 3);
    Assert::AreEqual(std::uint64_t{1}, Calls(group, FIRST_SERVICE));
    Assert::AreEqual(std::uint64_t{0}, group.U64At(CLIENT, BASE + 72));
  }

  TEST_METHOD(AskingAgainIsRefusedWithoutLookingAtTheStateOrMovingIt)
  {
    Group group(ClientAndTwoServices());
    // Read is out of order in state 0, and that is not what is said: nothing is unknown, so there is nothing to
    // ask again for.
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), group.Returns(CLIENT, RETRY_READ, {FIRST_FILE}));
    Assert::AreEqual(DONE, Do(group, OPEN, FIRST_FILE));
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), group.Returns(CLIENT, RETRY_READ, {FIRST_FILE}));
    Assert::AreEqual(DONE, Do(group, READ, FIRST_FILE)); // still open
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), group.Returns(CLIENT, RETRY_PING, {OTHER}));
    Assert::AreEqual(std::uint64_t{2}, Calls(group, FIRST_SERVICE));
  }

  TEST_METHOD(AFaultInTheCallLeavesNoStateToAskAbout)
  {
    // An address of the caller's that is outside its memory stops the instance at the `calli`: Fetch is the
    // client's function of 5 passed slots, so the call is its instruction 5.
    Group group(ClientAndTwoServices());
    const Runtime::RunResult result = group.Call(CLIENT, FileCall(FETCH), {FIRST_FILE, 0, BASE + 254, 4, BASE + 72});
    ExpectFaultIn(result, CLIENT, PCode::FaultKind::OutsideMemory, FileCall(FETCH), 5);
    Assert::AreEqual(std::uint64_t{0}, Calls(group, FIRST_SERVICE));
  }
};

} // namespace Neuron::RuntimeTests
