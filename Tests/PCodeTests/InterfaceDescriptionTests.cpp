// Tests/PCodeTests/InterfaceDescriptionTests.cpp
//
// The reader of an interface's description, against descriptions written out as bytes: one that uses everything the
// encoding has, every way of cutting it short, and for each rule a description that breaks that rule and no other.
// TooLarge is the one fault with no test: it takes a description of more than 4 GiB.
#include "pch.h"
#include "PCode/InterfaceDescription.h"
#include "Tests/PCodeTests/DescriptionBytes.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PCodeTests
{

namespace
{

constexpr std::uint32_t U8_KIND = 1;
constexpr std::uint32_t U16_KIND = 2;
constexpr std::uint32_t U32_KIND = 3;
constexpr std::uint32_t U64_KIND = 4;
constexpr std::uint32_t HANDLE_KIND = 12;

PCode::DescriptionFault Read(const Bytes& _bytes)
{
  PCode::InterfaceDescription description{};
  return PCode::ReadInterfaceDescription(_bytes, description);
}

void ExpectFault(PCode::DescriptionFault _expected, const Bytes& _bytes)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(Read(_bytes)));
}

void ExpectAccepted(const Bytes& _bytes)
{
  ExpectFault(PCode::DescriptionFault::None, _bytes);
}

bool NameIs(std::span<const std::uint8_t> _name, std::string_view _expected)
{
  if (_name.size() != _expected.size())
  {
    return false;
  }
  for (std::size_t index = 0; index < _name.size(); ++index)
  {
    if (_name[index] != static_cast<std::uint8_t>(_expected[index]))
    {
      return false;
    }
  }
  return true;
}

// A fused interface of one state, with one operation, a write that is allowed and leaves the handle as it is, taking
// one parameter and returning nothing. It names `_namedInterfaceCount` other interfaces.
Bytes WithParameter(const Bytes& _value, std::uint32_t _namedInterfaceCount = 0)
{
  Bytes bytes = Start(1, 1, 1, 1, _namedInterfaceCount, "Thing");
  for (std::uint32_t index = 0; index < _namedInterfaceCount; ++index)
  {
    bytes = Join({bytes, Hash(0xA0u + index)});
  }
  return Join({bytes, Operation("Do", 2, 1, 0), Step(1, 0, 0), _value});
}

// The same interface with no parameter, and the given protocol entry for its one state.
Bytes WithStep(const Bytes& _step)
{
  return Join({Start(1, 1, 1, 1, 0, "Thing"), Operation("Do", 2, 0, 0), _step});
}

// A journal: opened with a number, appended to with bytes and a record, and closed. It uses every shape, a handle
// of its own interface that is given and one of a named interface that is lent, and a state in which a call is not
// allowed.
Bytes Journal()
{
  return Join({
    Start(1, 1, 2, 3, 1, "Journal"),
    Hash(0xAB),

    Operation("Open", 2, 1, 1),
    Step(1, 1, 0),
    Step(0, 0, 0),
    One(U32_KIND),
    Value(1, 0, 1),
    Run(HANDLE_KIND, 2, 0, 1, 0),

    Operation("Append", 2, 2, 1),
    Step(0, 0, 0),
    Step(1, 1, 1),
    Value(3, 1, 1),
    Run(U8_KIND, 0, 0, 1, 0),
    Value(2, 24, 4),
    Run(U32_KIND, 0, 0, 1, 0),
    Run(U16_KIND, 0, 0, 2, 4),
    Run(U64_KIND, 0, 0, 1, 8),
    Run(HANDLE_KIND, 1, 1, 1, 16),
    One(U64_KIND),

    Operation("Close", 1, 0, 0),
    Step(0, 0, 0),
    Step(1, 255, 255),
  });
}

} // namespace

TEST_CLASS(InterfaceDescriptionTests)
{
public:
  TEST_METHOD(ADescriptionThatUsesEverythingReads)
  {
    const Bytes bytes = Journal();
    PCode::InterfaceDescription description{};
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::DescriptionFault::None),
                     static_cast<std::uint32_t>(PCode::ReadInterfaceDescription(bytes, description)));

    Assert::IsTrue(description.linkKind == PCode::LinkKind::Fused);
    Assert::AreEqual<std::uint32_t>(2, description.stateCount);
    Assert::AreEqual<std::uint32_t>(1, description.namedInterfaceCount);
    Assert::IsTrue(NameIs(description.name, "Journal"));
    Assert::AreEqual<std::size_t>(32, description.namedInterfaceHashes.size());
    Assert::AreEqual<std::uint32_t>(0xAB, description.namedInterfaceHashes[31]);
    Assert::AreEqual<std::size_t>(3, description.operations.size());

    const PCode::OperationDescription& open = description.operations[0];
    Assert::IsTrue(NameIs(open.name, "Open"));
    Assert::IsTrue(open.kind == PCode::OperationKind::Write);
    const std::span<const PCode::ProtocolStep> openProtocol = description.ProtocolOf(open);
    Assert::AreEqual<std::size_t>(2, openProtocol.size());
    Assert::IsTrue(openProtocol[0].allowed);
    Assert::AreEqual<std::uint32_t>(1, openProtocol[0].stateWhenDone);
    Assert::AreEqual<std::uint32_t>(0, openProtocol[0].stateWhenNone);
    Assert::IsFalse(openProtocol[1].allowed);
    Assert::AreEqual<std::size_t>(1, description.ParametersOf(open).size());
    Assert::AreEqual<std::size_t>(1, description.ResultsOf(open).size());
    const PCode::ValueRun& openedHandle = description.RunsOf(description.ResultsOf(open)[0])[0];
    Assert::IsTrue(openedHandle.kind == PCode::ValueKind::Handle);
    Assert::IsTrue(openedHandle.handleMode == PCode::HandleMode::Given);
    Assert::AreEqual<std::uint32_t>(0, openedHandle.handleInterface);

    const PCode::OperationDescription& append = description.operations[1];
    Assert::IsTrue(NameIs(append.name, "Append"));
    const std::span<const PCode::ValueDescription> appendParameters = description.ParametersOf(append);
    Assert::AreEqual<std::size_t>(2, appendParameters.size());
    Assert::IsTrue(appendParameters[0].shape == PCode::ValueShape::CountedArray);
    Assert::AreEqual<std::uint32_t>(1, appendParameters[0].elementBytes);
    Assert::IsTrue(appendParameters[1].shape == PCode::ValueShape::Block);
    Assert::AreEqual<std::uint32_t>(24, appendParameters[1].elementBytes);
    const std::span<const PCode::ValueRun> recordRuns = description.RunsOf(appendParameters[1]);
    Assert::AreEqual<std::size_t>(4, recordRuns.size());
    Assert::IsTrue(recordRuns[1].kind == PCode::ValueKind::U16);
    Assert::AreEqual<std::uint32_t>(2, recordRuns[1].count);
    Assert::AreEqual<std::uint32_t>(4, recordRuns[1].placeBytes);
    Assert::IsTrue(recordRuns[3].kind == PCode::ValueKind::Handle);
    Assert::IsTrue(recordRuns[3].handleMode == PCode::HandleMode::Lent);
    Assert::AreEqual<std::uint32_t>(1, recordRuns[3].handleInterface);
    Assert::AreEqual<std::uint32_t>(16, recordRuns[3].placeBytes);
    const std::span<const PCode::ValueDescription> appendResults = description.ResultsOf(append);
    Assert::AreEqual<std::size_t>(1, appendResults.size());
    Assert::IsTrue(description.RunsOf(appendResults[0])[0].kind == PCode::ValueKind::U64);

    const PCode::OperationDescription& close = description.operations[2];
    Assert::IsTrue(close.kind == PCode::OperationKind::Read);
    Assert::AreEqual<std::size_t>(0, description.ParametersOf(close).size());
    Assert::AreEqual<std::size_t>(0, description.ResultsOf(close).size());
    Assert::AreEqual<std::uint32_t>(255, description.ProtocolOf(close)[1].stateWhenDone);
    Assert::AreEqual<std::uint32_t>(255, description.ProtocolOf(close)[1].stateWhenNone);
  }

  TEST_METHOD(EveryWayOfCuttingItShortIsTruncated)
  {
    const Bytes bytes = Journal();
    for (std::size_t length = 0; length < bytes.size(); ++length)
    {
      const std::span<const std::uint8_t> prefix(bytes.data(), length);
      PCode::InterfaceDescription description{};
      Assert::AreEqual(static_cast<std::uint32_t>(PCode::DescriptionFault::Truncated),
                       static_cast<std::uint32_t>(PCode::ReadInterfaceDescription(prefix, description)));
    }
  }

  TEST_METHOD(BytesAfterTheLastOperationAreRefused)
  {
    ExpectFault(PCode::DescriptionFault::TrailingBytes, Join({Journal(), U8(0)}));
    ExpectFault(PCode::DescriptionFault::TrailingBytes, Join({WithStep(Step(1, 0, 0)), U8(0)}));
  }

  TEST_METHOD(AnInterfaceWithNoOperationsReads)
  {
    ExpectAccepted(Start(1, 1, 1, 0, 0, "Empty"));
    ExpectAccepted(Start(1, 2, 254, 0, 0, "_"));
  }

  TEST_METHOD(OnlyVersionOneIsRead)
  {
    ExpectFault(PCode::DescriptionFault::UnsupportedVersion, Start(0, 1, 1, 0, 0, "Thing"));
    ExpectFault(PCode::DescriptionFault::UnsupportedVersion, Start(2, 1, 1, 0, 0, "Thing"));
    ExpectFault(PCode::DescriptionFault::UnsupportedVersion, Start(0x01000000, 1, 1, 0, 0, "Thing"));
  }

  TEST_METHOD(ALinkIsFusedOrSplittable)
  {
    ExpectFault(PCode::DescriptionFault::BadLinkKind, Start(1, 0, 1, 0, 0, "Thing"));
    ExpectFault(PCode::DescriptionFault::BadLinkKind, Start(1, 3, 1, 0, 0, "Thing"));
  }

  TEST_METHOD(AHandleHasFrom1To254States)
  {
    ExpectFault(PCode::DescriptionFault::BadStateCount, Start(1, 1, 0, 0, 0, "Thing"));
    ExpectFault(PCode::DescriptionFault::BadStateCount, Start(1, 1, 255, 0, 0, "Thing"));
  }

  TEST_METHOD(ANameIsNotEmpty)
  {
    ExpectFault(PCode::DescriptionFault::EmptyName, Start(1, 1, 1, 0, 0, ""));
    ExpectFault(PCode::DescriptionFault::EmptyName, Join({Start(1, 1, 1, 1, 0, "Thing"), Operation("", 2, 0, 0), Step(1, 0, 0)}));
  }

  TEST_METHOD(ANameIsACIdentifier)
  {
    ExpectFault(PCode::DescriptionFault::NameNotIdentifier, Start(1, 1, 1, 0, 0, "9Lives"));
    ExpectFault(PCode::DescriptionFault::NameNotIdentifier, Start(1, 1, 1, 0, 0, "Two Words"));
    ExpectFault(PCode::DescriptionFault::NameNotIdentifier, Start(1, 1, 1, 0, 0, "Caf\xC3\xA9"));
    ExpectFault(PCode::DescriptionFault::NameNotIdentifier,
                Join({Start(1, 1, 1, 1, 0, "Thing"), Operation("Do-It", 2, 0, 0), Step(1, 0, 0)}));

    const Bytes good = Name("_a9Z");
    Assert::IsTrue(PCode::IsIdentifier(std::span<const std::uint8_t>(good).subspan(1)));
    const Bytes withNul = Bytes{'a', 0, 'b'};
    Assert::IsFalse(PCode::IsIdentifier(withNul));
    Assert::IsFalse(PCode::IsIdentifier(std::span<const std::uint8_t>{}));
  }

  TEST_METHOD(NoTwoOperationsOfAnInterfaceHaveOneName)
  {
    const auto withOperations = [](std::initializer_list<std::string_view> _names)
    {
      Bytes bytes = Start(1, 1, 1, static_cast<std::uint32_t>(_names.size()), 0, "Thing");
      for (const std::string_view name : _names)
      {
        bytes = Join({bytes, Operation(name, 2, 0, 0), Step(1, 0, 0)});
      }
      return bytes;
    };
    ExpectFault(PCode::DescriptionFault::OperationNameRepeated, withOperations({"Do", "Do"}));
    ExpectFault(PCode::DescriptionFault::OperationNameRepeated, withOperations({"Open", "Read", "Close", "Read"}));
    ExpectFault(PCode::DescriptionFault::OperationNameRepeated, withOperations({"A", "B", "C", "D", "E", "A"}));
    // Names are bytes: another case is another name, and so is a name that only begins like one.
    ExpectAccepted(withOperations({"Do", "do", "DO", "Do_", "D"}));
    // The interface's own name is not an operation's, and a word C keeps for itself is not looked for.
    ExpectAccepted(withOperations({"Thing", "while", "int"}));
    // Another fault is found first: the name is the last thing looked at.
    ExpectFault(PCode::DescriptionFault::TrailingBytes, Join({withOperations({"Do", "Do"}), U8(0)}));
  }

  TEST_METHOD(ARepeatedNameIsFoundAmongAsManyOperationsAsThereCanBe)
  {
    // 65,535 operations, the most a description counts, each with a name of its own but for the last, which is the
    // first again. This is quick only if no name is held against every other.
    const std::uint32_t count = 65535;
    const auto nameOf = [](std::uint32_t _index)
    {
      std::string name = "Op";
      for (std::uint32_t rest = _index; rest != 0; rest /= 26u)
      {
        name.push_back(static_cast<char>('a' + (rest % 26u)));
      }
      return name;
    };
    Bytes bytes = Start(1, 1, 1, count, 0, "Wide");
    for (std::uint32_t index = 0; index < count; ++index)
    {
      const Bytes operation = Join({Operation(nameOf(index), 2, 0, 0), Step(1, 0, 0)});
      bytes.insert(bytes.end(), operation.begin(), operation.end());
    }
    ExpectAccepted(bytes);

    Bytes repeated = Start(1, 1, 1, count, 0, "Wide");
    for (std::uint32_t index = 0; index < count; ++index)
    {
      const Bytes operation = Join({Operation(nameOf(index + 1 == count ? 0 : index), 2, 0, 0), Step(1, 0, 0)});
      repeated.insert(repeated.end(), operation.begin(), operation.end());
    }
    ExpectFault(PCode::DescriptionFault::OperationNameRepeated, repeated);
  }

  TEST_METHOD(AnOperationIsAReadOrAWrite)
  {
    ExpectFault(PCode::DescriptionFault::BadOperationKind, Join({Start(1, 1, 1, 1, 0, "Thing"), Operation("Do", 0, 0, 0), Step(1, 0, 0)}));
    ExpectFault(PCode::DescriptionFault::BadOperationKind, Join({Start(1, 1, 1, 1, 0, "Thing"), Operation("Do", 3, 0, 0), Step(1, 0, 0)}));
  }

  TEST_METHOD(ACallIsAllowedOrNot)
  {
    ExpectAccepted(WithStep(Step(1, 0, 0)));
    ExpectAccepted(WithStep(Step(0, 0, 0)));
    ExpectFault(PCode::DescriptionFault::BadProtocolAllowed, WithStep(Step(2, 0, 0)));
    ExpectFault(PCode::DescriptionFault::BadProtocolAllowed, WithStep(Step(255, 0, 0)));
  }

  TEST_METHOD(TheStateAfterACallIsAStateOrClosed)
  {
    ExpectAccepted(WithStep(Step(1, 255, 0)));
    ExpectAccepted(WithStep(Step(1, 0, 255)));
    ExpectFault(PCode::DescriptionFault::BadProtocolState, WithStep(Step(1, 1, 0)));
    ExpectFault(PCode::DescriptionFault::BadProtocolState, WithStep(Step(1, 0, 1)));
    ExpectFault(PCode::DescriptionFault::BadProtocolState, WithStep(Step(1, 254, 0)));
  }

  TEST_METHOD(TheStatesAfterACallThatIsNotAllowedAreZero)
  {
    ExpectFault(PCode::DescriptionFault::ProtocolNotZero, WithStep(Step(0, 255, 0)));
    ExpectFault(PCode::DescriptionFault::ProtocolNotZero, WithStep(Step(0, 0, 255)));
    ExpectFault(PCode::DescriptionFault::ProtocolNotZero, WithStep(Step(0, 1, 1)));
  }

  TEST_METHOD(AValueHasOneOfThreeShapes)
  {
    ExpectAccepted(WithParameter(One(U32_KIND)));
    ExpectFault(PCode::DescriptionFault::BadShape, WithParameter(Join({Value(0, 0, 1), Run(U32_KIND, 0, 0, 1, 0)})));
    ExpectFault(PCode::DescriptionFault::BadShape, WithParameter(Join({Value(4, 0, 1), Run(U32_KIND, 0, 0, 1, 0)})));
  }

  TEST_METHOD(OneNumberHasNoElementSize)
  {
    ExpectFault(PCode::DescriptionFault::BadElementBytes, WithParameter(Join({Value(1, 4, 1), Run(U32_KIND, 0, 0, 1, 0)})));
  }

  TEST_METHOD(OneNumberIsOneRunAndABlockIsAtLeastOne)
  {
    ExpectFault(PCode::DescriptionFault::BadRunCount, WithParameter(Value(1, 0, 0)));
    ExpectFault(PCode::DescriptionFault::BadRunCount,
                WithParameter(Join({Value(1, 0, 2), Run(U32_KIND, 0, 0, 1, 0), Run(U32_KIND, 0, 0, 1, 0)})));
    ExpectFault(PCode::DescriptionFault::BadRunCount, WithParameter(Value(2, 8, 0)));
    ExpectFault(PCode::DescriptionFault::BadRunCount, WithParameter(Value(3, 1, 0)));
  }

  TEST_METHOD(AKindIsFrom1To12)
  {
    for (std::uint32_t kind = 1; kind <= 11; ++kind)
    {
      ExpectAccepted(WithParameter(One(kind)));
    }
    ExpectFault(PCode::DescriptionFault::BadValueKind, WithParameter(One(0)));
    ExpectFault(PCode::DescriptionFault::BadValueKind, WithParameter(One(13)));
    ExpectFault(PCode::DescriptionFault::BadValueKind, WithParameter(One(255)));
  }

  TEST_METHOD(AHandleIsLentOrGivenAndNothingElseHasAMode)
  {
    ExpectAccepted(WithParameter(Join({Value(1, 0, 1), Run(HANDLE_KIND, 1, 0, 1, 0)})));
    ExpectAccepted(WithParameter(Join({Value(1, 0, 1), Run(HANDLE_KIND, 2, 0, 1, 0)})));
    ExpectFault(PCode::DescriptionFault::BadHandleMode, WithParameter(Join({Value(1, 0, 1), Run(HANDLE_KIND, 0, 0, 1, 0)})));
    ExpectFault(PCode::DescriptionFault::BadHandleMode, WithParameter(Join({Value(1, 0, 1), Run(HANDLE_KIND, 3, 0, 1, 0)})));
    ExpectFault(PCode::DescriptionFault::BadHandleMode, WithParameter(Join({Value(1, 0, 1), Run(U32_KIND, 1, 0, 1, 0)})));
  }

  TEST_METHOD(AHandleNamesAnInterfaceInTheListAndNothingElseNamesOne)
  {
    ExpectAccepted(WithParameter(Join({Value(1, 0, 1), Run(HANDLE_KIND, 1, 1, 1, 0)}), 1));
    ExpectFault(PCode::DescriptionFault::BadHandleInterface, WithParameter(Join({Value(1, 0, 1), Run(HANDLE_KIND, 1, 1, 1, 0)})));
    ExpectFault(PCode::DescriptionFault::BadHandleInterface, WithParameter(Join({Value(1, 0, 1), Run(HANDLE_KIND, 1, 2, 1, 0)}), 1));
    ExpectFault(PCode::DescriptionFault::BadHandleInterface, WithParameter(Join({Value(1, 0, 1), Run(U32_KIND, 0, 1, 1, 0)})));
  }

  TEST_METHOD(ARunIsOfAtLeastOneAndASingleNumberIsOne)
  {
    ExpectFault(PCode::DescriptionFault::BadCount, WithParameter(Join({Value(1, 0, 1), Run(U32_KIND, 0, 0, 0, 0)})));
    ExpectFault(PCode::DescriptionFault::BadCount, WithParameter(Join({Value(1, 0, 1), Run(U32_KIND, 0, 0, 2, 0)})));
    ExpectFault(PCode::DescriptionFault::BadCount, WithParameter(Join({Value(2, 8, 1), Run(U32_KIND, 0, 0, 0, 0)})));
  }

  TEST_METHOD(ASingleNumberIsAtPlaceZero)
  {
    ExpectFault(PCode::DescriptionFault::BadPlace, WithParameter(Join({Value(1, 0, 1), Run(U32_KIND, 0, 0, 1, 4)})));
  }

  TEST_METHOD(RunsLieInOrderAndDoNotOverlap)
  {
    ExpectAccepted(WithParameter(Join({Value(2, 8, 2), Run(U32_KIND, 0, 0, 1, 0), Run(U8_KIND, 0, 0, 1, 4)})));
    ExpectFault(PCode::DescriptionFault::RunsOverlap,
                WithParameter(Join({Value(2, 8, 2), Run(U32_KIND, 0, 0, 1, 0), Run(U8_KIND, 0, 0, 1, 3)})));
    ExpectFault(PCode::DescriptionFault::RunsOverlap,
                WithParameter(Join({Value(2, 8, 2), Run(U8_KIND, 0, 0, 1, 4), Run(U32_KIND, 0, 0, 1, 0)})));
  }

  TEST_METHOD(ARunEndsInsideTheElement)
  {
    ExpectAccepted(WithParameter(Join({Value(2, 8, 1), Run(U32_KIND, 0, 0, 2, 0)})));
    ExpectFault(PCode::DescriptionFault::RunPastElement, WithParameter(Join({Value(2, 7, 1), Run(U32_KIND, 0, 0, 2, 0)})));
    ExpectFault(PCode::DescriptionFault::RunPastElement, WithParameter(Join({Value(3, 0, 1), Run(U8_KIND, 0, 0, 1, 0)})));
    // The end of a run is worked out in 64 bits: these would both end inside the element if it wrapped at 32.
    ExpectFault(PCode::DescriptionFault::RunPastElement,
                WithParameter(Join({Value(2, 0xFFFFFFFFu, 1), Run(U64_KIND, 0, 0, 0x20000000u, 8)})));
    ExpectFault(PCode::DescriptionFault::RunPastElement,
                WithParameter(Join({Value(2, 0xFFFFFFFFu, 1), Run(U8_KIND, 0, 0, 2, 0xFFFFFFFFu)})));
    ExpectAccepted(WithParameter(Join({Value(2, 0xFFFFFFFFu, 1), Run(U8_KIND, 0, 0, 0xFFFFFFFFu, 0)})));
  }

  TEST_METHOD(RunsOfOneKindSideBySideAreOneRun)
  {
    ExpectFault(PCode::DescriptionFault::RunsNotMerged,
                WithParameter(Join({Value(2, 8, 2), Run(U32_KIND, 0, 0, 1, 0), Run(U32_KIND, 0, 0, 1, 4)})));
    ExpectFault(PCode::DescriptionFault::RunsNotMerged,
                WithParameter(Join({Value(2, 16, 2), Run(HANDLE_KIND, 1, 0, 1, 0), Run(HANDLE_KIND, 1, 0, 1, 8)})));
    // A gap between them, another kind, or a handle that is passed another way, and they are two runs.
    ExpectAccepted(WithParameter(Join({Value(2, 12, 2), Run(U32_KIND, 0, 0, 1, 0), Run(U32_KIND, 0, 0, 1, 8)})));
    ExpectAccepted(WithParameter(Join({Value(2, 8, 2), Run(U32_KIND, 0, 0, 1, 0), Run(7, 0, 0, 1, 4)})));
    ExpectAccepted(WithParameter(Join({Value(2, 16, 2), Run(HANDLE_KIND, 1, 0, 1, 0), Run(HANDLE_KIND, 2, 0, 1, 8)})));
    ExpectAccepted(WithParameter(Join({Value(2, 16, 2), Run(HANDLE_KIND, 1, 0, 1, 0), Run(HANDLE_KIND, 1, 1, 1, 8)}), 1));
  }

  TEST_METHOD(NamedInterfacesAreListedInTheOrderTheyAreFirstNamed)
  {
    ExpectAccepted(
      WithParameter(Join({Value(2, 24, 3), Run(HANDLE_KIND, 1, 1, 1, 0), Run(HANDLE_KIND, 1, 2, 1, 8), Run(HANDLE_KIND, 1, 1, 1, 16)}), 2));
    ExpectFault(PCode::DescriptionFault::NamedInterfaceOrder,
                WithParameter(Join({Value(2, 16, 2), Run(HANDLE_KIND, 1, 2, 1, 0), Run(HANDLE_KIND, 1, 1, 1, 8)}), 2));
  }

  TEST_METHOD(ANamedInterfaceIsNamedByAValue)
  {
    ExpectFault(PCode::DescriptionFault::NamedInterfaceUnused, WithParameter(One(U32_KIND), 1));
    ExpectFault(PCode::DescriptionFault::NamedInterfaceUnused, WithParameter(Join({Value(1, 0, 1), Run(HANDLE_KIND, 1, 1, 1, 0)}), 2));
    ExpectFault(PCode::DescriptionFault::NamedInterfaceUnused, Join({Start(1, 1, 1, 0, 1, "Thing"), Hash(1)}));
  }

  TEST_METHOD(AListOfHashesThatIsCutShortIsTruncated)
  {
    Bytes bytes = Join({Start(1, 1, 1, 0, 2, "Thing"), Hash(1), Hash(2)});
    bytes.pop_back();
    ExpectFault(PCode::DescriptionFault::Truncated, bytes);
  }
};

} // namespace Neuron::PCodeTests
