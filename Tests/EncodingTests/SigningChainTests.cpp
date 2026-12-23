// Tests/EncodingTests/SigningChainTests.cpp: the links of a signing chain, and what is refused of a forged one.
#include "pch.h"
#include "Encoding/SigningChain.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstdint>
#include <limits>
#include <span>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Encoding::ItemLink;
using Encoding::LinkKind;
using Names = std::vector<Encoding::LinkedItem>;

/// A change of that name: what the other writer's chain is made of.
[[nodiscard]] Encoding::LinkedItem Item(std::uint8_t _fill, LinkKind _kind = LinkKind::Change)
{
  return {.kind = _kind, .name = Name(_fill)};
}

constexpr ItemLink BEFORE_THE_FIRST{};

[[nodiscard]] Names Items()
{
  return {Item(0xB1), Item(0xB2), Item(0xB3)};
}

/// The end of a stretch, which the caller knows to be one.
[[nodiscard]] ItemLink EndOf(const Crypto::Hash256& _device, const ItemLink& _start, std::span<const Encoding::LinkedItem> _items)
{
  const auto end = Encoding::FollowChain(_device, _start, _items);
  Assert::IsTrue(end.has_value());
  return end.value_or(ItemLink{});
}

/// What a device that holds no items is left with: the link that was signed is not where this chain ends.
void RequireForged(const Names& _items)
{
  const ItemLink signedLink = EndOf(Name(0x11), BEFORE_THE_FIRST, Items());
  Assert::IsFalse(EndOf(Name(0x11), BEFORE_THE_FIRST, _items) == signedLink);
}

} // namespace

TEST_CLASS(SigningChainTests)
{
public:
  TEST_METHOD(TheLinksAreTheOtherWritersLinks)
  {
    const Names items = Items();
    RequireSameName(SAMPLE_FIRST_LINK, Encoding::LinkOf(Name(0x11), {.number = 1, .previous = {}}, items[0].kind, items[0].name));
    const ItemLink end = EndOf(Name(0x11), BEFORE_THE_FIRST, items);
    Assert::AreEqual(std::uint64_t{3}, end.number);
    RequireSameName(SAMPLE_THIRD_LINK, end.hash);
  }

  TEST_METHOD(AChainIsFollowedInStretches)
  {
    const Names items = Items();
    const std::span<const Encoding::LinkedItem> all(items);
    const ItemLink first = EndOf(Name(0x11), BEFORE_THE_FIRST, all.first(1));
    Assert::IsTrue(EndOf(Name(0x11), first, all.subspan(1)) == EndOf(Name(0x11), BEFORE_THE_FIRST, all));
    Assert::IsTrue(EndOf(Name(0x11), first, {}) == first);
  }

  TEST_METHOD(AForgedEntryIsRefused)
  {
    // The device that passes the chain on puts an item of its own at place 2, behind a link that was signed.
    RequireForged({Item(0xB1), Item(0xC2), Item(0xB3)});
    RequireForged({Item(0xB1), Item(0xB3)});
    RequireForged({Item(0xB1), Item(0xB2), Item(0xC2), Item(0xB3)});
    RequireForged({Item(0xB2), Item(0xB1), Item(0xB3)});
    // It says of an item that it is something else, as a store would that wants a change passed over.
    RequireForged({Item(0xB1), Item(0xB2, LinkKind::Call), Item(0xB3)});
    // It gives the number that was signed too, by starting a shorter chain later.
    const ItemLink signedLink = EndOf(Name(0x11), BEFORE_THE_FIRST, Items());
    const ItemLink later = EndOf(Name(0x11), Link(1, 0xC1), Names{Item(0xB2), Item(0xB3)});
    Assert::AreEqual(signedLink.number, later.number);
    Assert::IsFalse(later == signedLink);
  }

  TEST_METHOD(ALinkIsOnOneDevicesChainAndAtOnePlace)
  {
    const Crypto::Hash256 link = Encoding::LinkOf(Name(0x11), {.number = 2, .previous = Name(0x61)}, LinkKind::Change, Name(0xB2));
    Assert::IsFalse(Encoding::LinkOf(Name(0x13), {.number = 2, .previous = Name(0x61)}, LinkKind::Change, Name(0xB2)) == link);
    Assert::IsFalse(Encoding::LinkOf(Name(0x11), {.number = 3, .previous = Name(0x61)}, LinkKind::Change, Name(0xB2)) == link);
    Assert::IsFalse(Encoding::LinkOf(Name(0x11), {.number = 2, .previous = Name(0x62)}, LinkKind::Change, Name(0xB2)) == link);
    Assert::IsFalse(Encoding::LinkOf(Name(0x11), {.number = 2, .previous = Name(0x61)}, LinkKind::Change, Name(0xB3)) == link);
    // An item of one kind is no link as an item of another: a change can't be passed off as a call (ADR-129).
    Assert::IsFalse(Encoding::LinkOf(Name(0x11), {.number = 2, .previous = Name(0x61)}, LinkKind::Call, Name(0xB2)) == link);
  }

  TEST_METHOD(AStartThatIsNoLinkIsRefused)
  {
    const Names items = Items();
    RequireFault(EncodingFault::BadLink, Encoding::FollowChain(Name(0x11), {.number = 0, .hash = Name(0x61)}, items));
    RequireFault(EncodingFault::BadLink, Encoding::FollowChain(Name(0x11), {.number = 1, .hash = {}}, items));
  }

  TEST_METHOD(ANumberNeverStartsAgainFromZero)
  {
    const Names items = Items();
    constexpr std::uint64_t LAST = std::numeric_limits<std::uint64_t>::max();
    Assert::AreEqual(LAST, EndOf(Name(0x11), Link(LAST - 3, 0x61), items).number);
    RequireFault(EncodingFault::BadLink, Encoding::FollowChain(Name(0x11), Link(LAST - 2, 0x61), items));
  }
};

} // namespace Neuron::EncodingTests
