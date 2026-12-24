// Encoding/SigningChain.h
//
// How an item says who signed it and where it stands (Design/Identity.md, "Device lifecycle"). A device is named by
// the hash of the key event that added it.
//
// A chain is made of links. A link is the hash, as a ChainLink, of the device, the item's number, the link before it
// and the item's own name. A signature on an item that has a place is made over its link, a cut names a link, and an
// item says which link it follows. So whoever holds no more than the names of the items can work out every link, and
// a stretch with another item in it ends at another link than the one that was signed (ADR-043).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// More than a signer has a reason to name.
inline constexpr std::size_t LOG_POSITION_EVENTS_MAX = 256;

/// The key events that a signer says it had seen and that whoever judges its item looks for: a lift, the removal of the
/// signer, the event that made it an heir, or the withdrawals behind a new epoch (ADR-033). It names each by itself and
/// nothing that those had seen, and may be empty. It never names the event that added the signer, which is the
/// signer's own name, nor a suspension. In ascending order, compared as bytes.
using LogPosition = std::vector<Crypto::Hash256>;

/// What an approval or a hosting decision was given in knowledge of: the withdrawals about the same matter that its
/// signer had heard of, which so do not end it, and the removals of devices that withdraw, whose withdrawals then do not
/// either (ADR-086). In ascending order.
using GivenAfter = std::vector<Crypto::Hash256>;
inline constexpr std::size_t GIVEN_AFTER_MAX = 128;

/// A link of a device's signing chain, as a cut or a start names it: the item's number and the link's hash, which is
/// not the item's own. Number zero, with a hash of zeros, is the place before the first item.
struct ItemLink
{
  std::uint64_t number = 0;
  Crypto::Hash256 hash{};

  bool operator==(const ItemLink&) const = default;
};

/// Where a new item stands on its signer's chain: its number, and the hash of the link before it. The first has
/// number 1 and a previous hash of zeros.
struct ChainPlace
{
  std::uint64_t number = 0;
  Crypto::Hash256 previous{};

  bool operator==(const ChainPlace&) const = default;
};

/// The device that signs, and the certificate of the working key it signs with.
struct SigningDevice
{
  Crypto::Hash256 device{};
  Crypto::Hash256 certificate{};

  bool operator==(const SigningDevice&) const = default;
};

/// By what a device acts for somebody else, an agent or an active object: the token that was delegated to it and, for
/// an active object, the hosting decision that lets this device act for it.
struct Delegation
{
  Crypto::Hash256 token{};
  std::optional<Crypto::Hash256> hostingDecision;

  bool operator==(const Delegation&) const = default;
};

/// What kind of item a link of a signing chain is (ADR-129). It is in the link's hash, so whoever holds only the names
/// and kinds of a chain can work its links out, and nobody can pass an item of one kind off as another: under another
/// kind it has another link, which its device did not sign. A record has one kind, by its type and never by what a
/// sender says. Whatever else comes to stand on a chain takes the next number.
enum class LinkKind : std::uint8_t
{
  None = 0, // not set. No link has it and no reader takes it: an item whose kind was forgotten does not get written
  Change = 1,
  KeyEvent = 2, // a suspension: the only key event a working key signs
  EpochRecord = 3,
  KeyGrant = 4,
  Call = 5, // the first send of an intent
  BackupManifest = 6
};

/// An item of a chain as a link is made of it: its kind and its name.
struct LinkedItem
{
  LinkKind kind = LinkKind::None; // a kind that was not set is none, and is not written
  Crypto::Hash256 name{};

  bool operator==(const LinkedItem&) const = default;
};

/// The hash of the link that the item named `_item`, of kind `_kind`, makes at `_place` of the chain of `_device`. It
/// is what a signature on an item that has a place is made over, and it takes nothing but what the item says, what it
/// is and its name. A link has no version of its own: another form of it would be another hash kind.
[[nodiscard]] Crypto::Hash256 LinkOf(const Crypto::Hash256& _device, const ChainPlace& _place, LinkKind _kind,
                                     const Crypto::Hash256& _item) noexcept;

/// Where the chain of `_device` stands after `_items`, the names of the items that follow `_start` in order. The
/// answer says nothing about who made them: they are the device's only if it is the link that the device signed, or
/// the one a cut names. A start that is no link, or a number past the last there is, is a BadLink.
[[nodiscard]] std::expected<ItemLink, EncodingFault> FollowChain(const Crypto::Hash256& _device, const ItemLink& _start,
                                                                 std::span<const LinkedItem> _items) noexcept;

/// Puts names in the one order a record has them in, each once.
void SortNames(std::vector<Crypto::Hash256>& _names) noexcept;

} // namespace Neuron::Encoding
