// Tests/ComponentWriterTests/InterfacePartsTests.cpp
//
// The canonical encoding of an interface's description as the writer writes it (Design/Components.md, "The
// interface's encoding"): against bytes written out by hand, the hash that names it, the order and the numbering of
// the interfaces one names, and everything the writer refuses.
#include "pch.h"
#include "Tools/ComponentWriter/InterfaceParts.h"
#include "Tools/ComponentWriter/WriteFault.h"
#include "Crypto/Hash256.h"
#include "Crypto/HashKind.h"
#include "PCode/InterfaceEncoding.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ComponentWriterTests
{

namespace
{

using ComponentWriter::EncodeInterfaces;
using ComponentWriter::InterfaceParts;
using ComponentWriter::OperationParts;
using ComponentWriter::RunParts;
using ComponentWriter::ValueParts;
using ComponentWriter::WriteFault;

using Bytes = std::vector<std::uint8_t>;

constexpr std::size_t NO_CEILING = 1u << 20u;
constexpr std::uint8_t FUSED = 1;
constexpr std::uint8_t WRITE = 2;
constexpr std::uint8_t ONE = 1;
constexpr std::uint8_t BLOCK = 2;
constexpr std::uint8_t U32 = 3;
constexpr std::uint8_t HANDLE = 12;
constexpr std::uint8_t LENT = 1;

// Where things lie in the description of an interface with a name of one character that names `_namedCount`
// others and has one operation, also with a name of one character, one state and one value of several runs.
constexpr std::size_t NAMED_COUNT_OFFSET = 8;
constexpr std::size_t FIRST_HASH_OFFSET = 11;
[[nodiscard]] constexpr std::size_t HandleInterfaceOffset(std::size_t _namedCount, std::size_t _run) noexcept
{
  // The hashes; the operation's name, kind and two counts; its one protocol step; the value's shape, size and count
  // of runs; then 12 bytes a run, with the interface it is a handle of after its kind and its mode.
  return FIRST_HASH_OFFSET + (_namedCount * Crypto::HASH256_BYTES) + 2 + 3 + 3 + 7 + (_run * 12) + 2;
}

// The interface `Io`: one state, and one operation `Put` that takes a 32-bit number.
[[nodiscard]] InterfaceParts Io()
{
  InterfaceParts io;
  io.name = "Io";
  io.linkKind = FUSED;
  OperationParts& put = io.operations.emplace_back();
  put.name = "Put";
  put.kind = WRITE;
  put.protocol = {{.isAllowed = true, .stateWhenDone = 0, .stateWhenNone = 0}};
  put.parameters = {ValueParts{.shape = ONE, .elementBytes = 0, .runs = {RunParts{.kind = U32, .count = 1}}}};
  return io;
}

// An interface with a name of one character and one operation `o`, whose one value is a block of handles of the
// interfaces at these places. HANDLE_OF_ITSELF is a handle of the interface itself.
[[nodiscard]] InterfaceParts Naming(std::string_view _name, std::initializer_list<std::uint32_t> _targets)
{
  InterfaceParts entry;
  entry.name = _name;
  entry.linkKind = FUSED;
  OperationParts& operation = entry.operations.emplace_back();
  operation.name = "o";
  operation.kind = WRITE;
  operation.protocol = {{.isAllowed = true, .stateWhenDone = 0, .stateWhenNone = 0}};
  ValueParts& value = operation.parameters.emplace_back();
  value.shape = BLOCK;
  value.elementBytes = static_cast<std::uint32_t>(_targets.size() * 8);
  std::uint32_t placeBytes = 0;
  for (const std::uint32_t target : _targets)
  {
    value.runs.push_back(RunParts{.kind = HANDLE, .handleMode = LENT, .handleTarget = target, .count = 1, .placeBytes = placeBytes});
    placeBytes += 8;
  }
  return entry;
}

void ExpectFault(WriteFault _fault, std::uint32_t _interfaceIndex, std::span<const InterfaceParts> _interfaces,
                 std::size_t _descriptionBytesMax = NO_CEILING)
{
  const auto encoded = EncodeInterfaces(_interfaces, _descriptionBytesMax);
  Assert::IsFalse(encoded.has_value(), L"the interfaces must be refused");
  Assert::AreEqual(static_cast<std::uint32_t>(_fault), static_cast<std::uint32_t>(encoded.error().fault));
  Assert::AreEqual(_interfaceIndex, encoded.error().interfaceIndex);
}

[[nodiscard]] bool HoldsHash(const Bytes& _description, std::size_t _offset, const Crypto::Hash256& _hash)
{
  return _description.size() >= _offset + _hash.size() &&
         std::equal(_hash.begin(), _hash.end(), _description.begin() + static_cast<std::ptrdiff_t>(_offset));
}

} // namespace

TEST_CLASS(InterfacePartsTests)
{
public:
  TEST_METHOD(ADescriptionIsTheBytesTheEncodingSays)
  {
    const std::vector<InterfaceParts> interfaces = {Io()};
    const auto encoded = EncodeInterfaces(interfaces, NO_CEILING);
    Assert::IsTrue(encoded.has_value());
    Assert::AreEqual(std::size_t{1}, encoded->size());
    const Bytes expected = {
      0x01, 0x00, 0x00, 0x00, // the version of the encoding
      0x01,                   // fused
      0x01,                   // one state
      0x01, 0x00,             // one operation
      0x00,                   // it names no other interface
      0x02, 'I',  'o',        // its name
      0x03, 'P',  'u',  't',  // the operation's name
      0x02,                   // a write
      0x01, 0x00,             // one parameter, no result
      0x01, 0x00, 0x00,       // in state 0: allowed, and state 0 after it either way
      0x01,                   // the parameter: one number
      0x00, 0x00, 0x00, 0x00, //   which has no element size of its own
      0x01, 0x00,             //   in one run
      0x03, 0x00,             //   a u32, not a handle
      0x00, 0x00,             //   of no interface
      0x01, 0x00, 0x00, 0x00, //   one of them
      0x00, 0x00, 0x00, 0x00, //   at the start
    };
    Assert::IsTrue(expected == encoded->front().description);
    // The interface's name is the hash of an interface over those bytes (AGENTS.md R28).
    Assert::IsTrue(Crypto::HashOf(Crypto::HashKind::Interface, expected) == encoded->front().hash);
    Assert::AreEqual(std::uint32_t{PCode::INTERFACE_ENCODING_VERSION}, std::uint32_t{expected[0]});
  }

  TEST_METHOD(AStateTheOperationIsNotAllowedInHasNothingAfterIt)
  {
    InterfaceParts io = Io();
    io.stateCount = 3;
    io.operations[0].protocol = {{.isAllowed = true, .stateWhenDone = 2, .stateWhenNone = 1},
                                 {.isAllowed = false, .stateWhenDone = 9, .stateWhenNone = 9},
                                 {.isAllowed = true, .stateWhenDone = PCode::STATE_CLOSED, .stateWhenNone = 2}};
    const auto encoded = EncodeInterfaces(std::span<const InterfaceParts>(&io, 1), NO_CEILING);
    Assert::IsTrue(encoded.has_value());
    const Bytes& description = encoded->front().description;
    Assert::AreEqual(std::uint32_t{3}, std::uint32_t{description[5]});
    // The steps follow the operation's name, kind and two counts, which end at offset 19.
    const Bytes steps(description.begin() + 19, description.begin() + 28);
    Assert::IsTrue(steps == Bytes{1, 2, 1, 0, 0, 0, 1, 255, 2});
  }

  TEST_METHOD(TheInterfacesOneNamesAreNumberedInTheOrderItFirstNamesThem)
  {
    // A names C, then B, then C again. B names none. C names itself and B.
    const std::vector<InterfaceParts> interfaces = {Naming("A", {2, 1, 2}), Naming("B", {}),
                                                    Naming("C", {ComponentWriter::HANDLE_OF_ITSELF, 1})};
    const auto encoded = EncodeInterfaces(interfaces, NO_CEILING);
    Assert::IsTrue(encoded.has_value());
    Assert::AreEqual(std::size_t{3}, encoded->size());
    const Bytes& a = (*encoded)[0].description;
    const Bytes& b = (*encoded)[1].description;
    const Bytes& c = (*encoded)[2].description;
    // Each is at the place it was handed in at, whatever order they had to be encoded in.
    Assert::AreEqual(std::uint32_t{'A'}, std::uint32_t{a[10]});
    Assert::AreEqual(std::uint32_t{'B'}, std::uint32_t{b[10]});
    Assert::AreEqual(std::uint32_t{'C'}, std::uint32_t{c[10]});

    Assert::AreEqual(std::uint32_t{2}, std::uint32_t{a[NAMED_COUNT_OFFSET]});
    Assert::IsTrue(HoldsHash(a, FIRST_HASH_OFFSET, (*encoded)[2].hash), L"A names C first");
    Assert::IsTrue(HoldsHash(a, FIRST_HASH_OFFSET + Crypto::HASH256_BYTES, (*encoded)[1].hash), L"and B second");
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{a[HandleInterfaceOffset(2, 0)]});
    Assert::AreEqual(std::uint32_t{2}, std::uint32_t{a[HandleInterfaceOffset(2, 1)]});
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{a[HandleInterfaceOffset(2, 2)]});

    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{b[NAMED_COUNT_OFFSET]});

    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{c[NAMED_COUNT_OFFSET]});
    Assert::IsTrue(HoldsHash(c, FIRST_HASH_OFFSET, (*encoded)[1].hash));
    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{c[HandleInterfaceOffset(1, 0)]}, L"a handle of the interface itself names none");
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{c[HandleInterfaceOffset(1, 1)]});

    // Every hash is that of its own description.
    for (const ComponentWriter::EncodedInterface& entry : *encoded)
    {
      Assert::IsTrue(Crypto::HashOf(Crypto::HashKind::Interface, entry.description) == entry.hash);
    }
  }

  TEST_METHOD(ARunThatIsNoHandleNamesNoInterfaceWhateverItsTargetSays)
  {
    InterfaceParts io = Io();
    io.operations[0].parameters[0].runs[0].handleTarget = 99;
    const auto plain = EncodeInterfaces(std::vector<InterfaceParts>{Io()}, NO_CEILING);
    const auto wild = EncodeInterfaces(std::span<const InterfaceParts>(&io, 1), NO_CEILING);
    Assert::IsTrue(plain.has_value() && wild.has_value());
    Assert::IsTrue(plain->front().description == wild->front().description);
  }

  TEST_METHOD(InterfacesThatNameEachOtherInACircleAreRefused)
  {
    // The one that closes the circle is the one the fault names.
    const std::vector<InterfaceParts> two = {Naming("A", {1}), Naming("B", {0})};
    ExpectFault(WriteFault::InterfaceNamesItself, 1, two);
    const std::vector<InterfaceParts> three = {Naming("A", {}), Naming("B", {2}), Naming("C", {0, 1})};
    ExpectFault(WriteFault::InterfaceNamesItself, 2, three);
    // By its own place is a circle of one: a handle of the interface itself is written as HANDLE_OF_ITSELF.
    const std::vector<InterfaceParts> one = {Naming("A", {0})};
    ExpectFault(WriteFault::InterfaceNamesItself, 0, one);
  }

  TEST_METHOD(AHandleOfAnInterfaceThatIsNotThereIsRefused)
  {
    const std::vector<InterfaceParts> interfaces = {Naming("A", {}), Naming("B", {2})};
    ExpectFault(WriteFault::NoSuchInterface, 1, interfaces);
  }

  TEST_METHOD(ACountThatDoesNotFitItsFieldIsRefused)
  {
    const std::string longName(256, 'n');
    const std::string longestName(255, 'n');

    InterfaceParts entry = Io();
    entry.name = longName;
    ExpectFault(WriteFault::CountOutOfRange, 0, std::span<const InterfaceParts>(&entry, 1));
    entry.name = longestName;
    Assert::IsTrue(EncodeInterfaces(std::span<const InterfaceParts>(&entry, 1), NO_CEILING).has_value());

    entry = Io();
    entry.operations[0].name = longName;
    ExpectFault(WriteFault::CountOutOfRange, 0, std::span<const InterfaceParts>(&entry, 1));
    entry.operations[0].name = longestName;
    Assert::IsTrue(EncodeInterfaces(std::span<const InterfaceParts>(&entry, 1), NO_CEILING).has_value());

    // A step for each state, no more and no fewer.
    entry = Io();
    entry.stateCount = 2;
    ExpectFault(WriteFault::CountOutOfRange, 0, std::span<const InterfaceParts>(&entry, 1));
    entry.stateCount = 0;
    ExpectFault(WriteFault::CountOutOfRange, 0, std::span<const InterfaceParts>(&entry, 1));
    entry = Io();
    entry.stateCount = 256;
    entry.operations[0].protocol.assign(256, {.isAllowed = true, .stateWhenDone = 0, .stateWhenNone = 0});
    ExpectFault(WriteFault::CountOutOfRange, 0, std::span<const InterfaceParts>(&entry, 1));
    entry.stateCount = 255;
    entry.operations[0].protocol.pop_back();
    Assert::IsTrue(EncodeInterfaces(std::span<const InterfaceParts>(&entry, 1), NO_CEILING).has_value());

    // 255 values of a kind, and not one more.
    entry = Io();
    entry.operations[0].parameters.assign(256, Io().operations[0].parameters[0]);
    ExpectFault(WriteFault::CountOutOfRange, 0, std::span<const InterfaceParts>(&entry, 1));
    entry.operations[0].parameters.pop_back();
    entry.operations[0].results = entry.operations[0].parameters;
    Assert::IsTrue(EncodeInterfaces(std::span<const InterfaceParts>(&entry, 1), NO_CEILING).has_value());
    entry.operations[0].results.push_back(Io().operations[0].parameters[0]);
    ExpectFault(WriteFault::CountOutOfRange, 0, std::span<const InterfaceParts>(&entry, 1));

    // 65535 runs in a value, and 65535 operations.
    entry = Io();
    entry.operations[0].parameters[0].runs.assign(65536, RunParts{.kind = U32, .count = 1});
    ExpectFault(WriteFault::CountOutOfRange, 0, std::span<const InterfaceParts>(&entry, 1));
    entry.operations[0].parameters[0].runs.pop_back();
    Assert::IsTrue(EncodeInterfaces(std::span<const InterfaceParts>(&entry, 1), NO_CEILING).has_value());
    entry = Io();
    entry.operations.assign(65536, Io().operations[0]);
    ExpectFault(WriteFault::CountOutOfRange, 0, std::span<const InterfaceParts>(&entry, 1), std::size_t{1} << 24u);
    entry.operations.pop_back();
    Assert::IsTrue(EncodeInterfaces(std::span<const InterfaceParts>(&entry, 1), std::size_t{1} << 24u).has_value());
    entry.operations.push_back(Io().operations[0]);

    // The fault says which interface it was.
    const std::vector<InterfaceParts> second = {Io(), entry};
    ExpectFault(WriteFault::CountOutOfRange, 1, second, std::size_t{1} << 24u);
  }

  TEST_METHOD(AnInterfaceNamesAtMost255Others)
  {
    // One interface with a handle of each of the others, which differ in their names and so in their hashes.
    std::vector<std::string> names;
    for (std::uint32_t other = 0; other <= 256; ++other)
    {
      names.push_back("B" + std::to_string(other));
    }
    const auto naming = [&names](std::uint32_t _othersCount)
    {
      std::vector<InterfaceParts> interfaces(_othersCount + 1);
      for (std::uint32_t other = 1; other <= _othersCount; ++other)
      {
        interfaces[other] = Naming(names[other], {});
      }
      interfaces[0] = Naming("A", {});
      ValueParts& value = interfaces[0].operations[0].parameters[0];
      for (std::uint32_t other = 1; other <= _othersCount; ++other)
      {
        value.runs.push_back(
          RunParts{.kind = HANDLE, .handleMode = LENT, .handleTarget = other, .count = 1, .placeBytes = (other - 1) * 8});
      }
      return interfaces;
    };
    const auto most = EncodeInterfaces(naming(255), NO_CEILING);
    Assert::IsTrue(most.has_value());
    Assert::AreEqual(std::uint32_t{255}, std::uint32_t{most->front().description[NAMED_COUNT_OFFSET]});
    ExpectFault(WriteFault::CountOutOfRange, 0, naming(256));
  }

  TEST_METHOD(AnInterfaceThatIsInTheSetTwiceIsNamedOnce)
  {
    // An interface is its hash. B stands at two places, and A has a handle of each, with a third interface between
    // them: A names two interfaces, not three, and both handles of B say the same one.
    const std::vector<InterfaceParts> interfaces = {Naming("B", {}), Naming("B", {}), Naming("C", {}), Naming("A", {0, 2, 1})};
    const auto encoded = EncodeInterfaces(interfaces, NO_CEILING);
    Assert::IsTrue(encoded.has_value());
    Assert::IsTrue((*encoded)[0].hash == (*encoded)[1].hash);
    const Bytes& a = (*encoded)[3].description;
    Assert::AreEqual(std::uint32_t{2}, std::uint32_t{a[NAMED_COUNT_OFFSET]});
    Assert::IsTrue(HoldsHash(a, FIRST_HASH_OFFSET, (*encoded)[0].hash));
    Assert::IsTrue(HoldsHash(a, FIRST_HASH_OFFSET + Crypto::HASH256_BYTES, (*encoded)[2].hash));
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{a[HandleInterfaceOffset(2, 0)]});
    Assert::AreEqual(std::uint32_t{2}, std::uint32_t{a[HandleInterfaceOffset(2, 1)]});
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{a[HandleInterfaceOffset(2, 2)]});
    Assert::AreEqual(HandleInterfaceOffset(2, 3) - 2, a.size(), L"three runs, and nothing after them");
  }

  TEST_METHOD(DescriptionsLargerTogetherThanTheirCeilingAreRefused)
  {
    const std::vector<InterfaceParts> interfaces = {Naming("A", {}), Io()};
    const auto encoded = EncodeInterfaces(interfaces, NO_CEILING);
    Assert::IsTrue(encoded.has_value());
    const std::size_t aBytes = (*encoded)[0].description.size();
    const std::size_t ioBytes = (*encoded)[1].description.size();
    Assert::AreEqual(std::size_t{26}, aBytes);
    Assert::AreEqual(std::size_t{41}, ioBytes);
    // The ceiling is for all of them together, and the fault says which one went over it.
    Assert::IsTrue(EncodeInterfaces(interfaces, aBytes + ioBytes).has_value());
    ExpectFault(WriteFault::TooLarge, 1, interfaces, aBytes + ioBytes - 1);
    ExpectFault(WriteFault::TooLarge, 1, interfaces, ioBytes);
    ExpectFault(WriteFault::TooLarge, 0, interfaces, aBytes - 1);
    ExpectFault(WriteFault::TooLarge, 0, interfaces, 0);
  }

  TEST_METHOD(NoInterfacesIsNoDescriptions)
  {
    const auto encoded = EncodeInterfaces({}, NO_CEILING);
    Assert::IsTrue(encoded.has_value());
    Assert::IsTrue(encoded->empty());
  }
};

} // namespace Neuron::ComponentWriterTests
