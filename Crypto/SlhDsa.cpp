// Crypto/SlhDsa.cpp
//
// Written from FIPS 205, and the names are the standard's: the address ADRS and its compressed form ADRSc, WOTS+ and its
// chains, XMSS, the hypertree, FORS, and the functions F, H, T, PRF, PRF_msg and H_msg as section 11.2.1 defines them
// for SHA2 at security category 1. Numbers in an address and in the digest are big-endian.
#include "pch.h"
#include "Crypto/SlhDsa.h"
#include "Crypto/ConstantTime.h"
#include "Crypto/SecureWipe.h"
#include "Crypto/Sha256.h"

#include <algorithm>

namespace Neuron::Crypto
{

namespace
{

// Table 2, SLH-DSA-SHA2-128s.
constexpr std::size_t N = SLHDSA_SEED_BYTES;
constexpr std::uint32_t TREE_HEIGHT = 63;
constexpr std::uint32_t LAYER_COUNT = 7;
constexpr std::uint32_t XMSS_HEIGHT = 9;
constexpr std::uint32_t FORS_HEIGHT = 12;
constexpr std::uint32_t FORS_TREE_COUNT = 14;
constexpr std::uint32_t LG_W = 4;
constexpr std::uint32_t W = 16;
constexpr std::size_t DIGEST_BYTES = 30;
// Section 5: len1 = 8n / lg_w, len2 = 3.
constexpr std::uint32_t LEN1 = 32;
constexpr std::uint32_t LEN2 = 3;
constexpr std::uint32_t LEN = LEN1 + LEN2;

constexpr std::size_t WOTS_SIGNATURE_BYTES = LEN * N;
constexpr std::size_t XMSS_SIGNATURE_BYTES = (LEN + XMSS_HEIGHT) * N;
constexpr std::size_t FORS_SIGNATURE_BYTES = N * FORS_TREE_COUNT * (FORS_HEIGHT + 1);
constexpr std::size_t HT_OFFSET = N + FORS_SIGNATURE_BYTES;
static_assert(HT_OFFSET + LAYER_COUNT * XMSS_SIGNATURE_BYTES == SLHDSA_SIGNATURE_BYTES);

// Section 11.2: the digest is md, then the tree's index, then the leaf's.
constexpr std::size_t MD_BYTES = (FORS_TREE_COUNT * FORS_HEIGHT + 7) / 8;
constexpr std::size_t TREE_INDEX_BYTES = (TREE_HEIGHT - XMSS_HEIGHT + 7) / 8;
constexpr std::size_t LEAF_INDEX_BYTES = (XMSS_HEIGHT + 7) / 8;
static_assert(MD_BYTES + TREE_INDEX_BYTES + LEAF_INDEX_BYTES == DIGEST_BYTES);

using Node = std::array<std::uint8_t, N>;

// Section 4.2: the kinds of address.
enum class AddressType : std::uint32_t
{
  WotsHash = 0,
  WotsPk = 1,
  Tree = 2,
  ForsTree = 3,
  ForsRoots = 4,
  WotsPrf = 5,
  ForsPrf = 6
};

// Section 4.2's 32-byte address, in four-byte words: layer, tree (three words), type, then three words whose meaning the
// type gives.
class Address
{
public:
  void SetLayer(std::uint32_t _layer) noexcept
  {
    SetWord(0, _layer);
  }

  void SetTree(std::uint64_t _tree) noexcept
  {
    SetWord(4, 0);
    SetWord(8, static_cast<std::uint32_t>(_tree >> 32u));
    SetWord(12, static_cast<std::uint32_t>(_tree & 0xFFFFFFFFu));
  }

  void SetTypeAndClear(AddressType _type) noexcept
  {
    SetWord(16, static_cast<std::uint32_t>(_type));
    std::fill(m_bytes.begin() + 20, m_bytes.end(), std::uint8_t{0});
  }

  void SetKeyPair(std::uint32_t _keyPair) noexcept
  {
    SetWord(20, _keyPair);
  }

  [[nodiscard]] std::uint32_t KeyPair() const noexcept
  {
    return Word(20);
  }

  // The chain address and the tree height share a word, as do the hash address and the tree index.
  void SetChain(std::uint32_t _chain) noexcept
  {
    SetWord(24, _chain);
  }

  void SetTreeHeight(std::uint32_t _height) noexcept
  {
    SetWord(24, _height);
  }

  void SetHash(std::uint32_t _hash) noexcept
  {
    SetWord(28, _hash);
  }

  void SetTreeIndex(std::uint32_t _index) noexcept
  {
    SetWord(28, _index);
  }

  [[nodiscard]] std::uint32_t TreeIndex() const noexcept
  {
    return Word(28);
  }

  // Section 11.2: ADRSc, 22 bytes: the last byte of the layer, the last eight of the tree, the last byte of the type, and
  // the three words after it.
  [[nodiscard]] std::array<std::uint8_t, 22> Compressed() const noexcept
  {
    std::array<std::uint8_t, 22> compressed{};
    compressed[0] = m_bytes[3];
    std::copy_n(m_bytes.begin() + 8, 8, compressed.begin() + 1);
    compressed[9] = m_bytes[19];
    std::copy_n(m_bytes.begin() + 20, 12, compressed.begin() + 10);
    return compressed;
  }

private:
  void SetWord(std::size_t _offset, std::uint32_t _value) noexcept
  {
    for (std::size_t index = 0; index < 4; ++index)
    {
      m_bytes[_offset + index] = static_cast<std::uint8_t>((_value >> (24u - 8u * index)) & 0xFFu);
    }
  }

  [[nodiscard]] std::uint32_t Word(std::size_t _offset) const noexcept
  {
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < 4; ++index)
    {
      value = (value << 8u) | m_bytes[_offset + index];
    }
    return value;
  }

  std::array<std::uint8_t, 32> m_bytes{};
};

// What every keyed hash of one key pair begins with: PK.seed and zeros to a whole block, hashed once (section 11.2.1).
// SK.seed is here only when signing.
class HashContext
{
public:
  HashContext(std::span<const std::uint8_t, N> _publicSeed, const std::uint8_t* _secretSeed) noexcept
    : m_secretSeed(_secretSeed)
  {
    std::ranges::copy(_publicSeed, m_publicSeed.begin());
    constexpr std::array<std::uint8_t, SHA256_BLOCK_BYTES - N> ZEROS{};
    m_prefix.Update(_publicSeed);
    m_prefix.Update(ZEROS);
  }

  // F, H and T: the first n bytes of SHA-256(PK.seed, zeros, ADRSc, the inputs).
  [[nodiscard]] Node Tweak(const Address& _address, std::span<const std::uint8_t> _first,
                           std::span<const std::uint8_t> _second = {}) const noexcept
  {
    Sha256 sha;
    sha.ContinueFrom(m_prefix);
    sha.Update(_address.Compressed());
    sha.Update(_first);
    sha.Update(_second);
    return Finish(sha);
  }

  // PRF: F over SK.seed.
  [[nodiscard]] Node Secret(const Address& _address) const noexcept
  {
    return Tweak(_address, std::span<const std::uint8_t>(m_secretSeed, N));
  }

  // T over many nodes, hashed as they are made.
  void BeginMany(Sha256& _sha, const Address& _address) const noexcept
  {
    _sha.ContinueFrom(m_prefix);
    _sha.Update(_address.Compressed());
  }

  [[nodiscard]] static Node Finish(Sha256& _sha) noexcept
  {
    std::array<std::uint8_t, SHA256_HASH_BYTES> hash{};
    _sha.Finish(hash);
    Node node{};
    std::copy_n(hash.begin(), N, node.begin());
    SecureWipeObject(hash);
    return node;
  }

  [[nodiscard]] std::span<const std::uint8_t, N> PublicSeed() const noexcept
  {
    return m_publicSeed;
  }

private:
  std::array<std::uint8_t, N> m_publicSeed{};
  const std::uint8_t* m_secretSeed;
  Sha256 m_prefix;
};

// The message a signature is over, in up to three parts that are hashed as one: for slh_sign, a zero byte and the
// context's length, the context, and the message (section 10.2).
struct MessageParts
{
  std::span<const std::uint8_t> first;
  std::span<const std::uint8_t> second;
  std::span<const std::uint8_t> third;

  void HashInto(Sha256& _sha) const noexcept
  {
    _sha.Update(first);
    _sha.Update(second);
    _sha.Update(third);
  }
};

// Algorithm 4, base_2b: `_count` numbers of `_bits` bits each, read from the top of `_bytes`.
template <std::size_t Count> std::array<std::uint32_t, Count> Base2b(std::span<const std::uint8_t> _bytes, std::uint32_t _bits) noexcept
{
  std::array<std::uint32_t, Count> numbers{};
  std::size_t in = 0;
  std::uint32_t bits = 0;
  std::uint64_t total = 0;
  for (std::uint32_t& number : numbers)
  {
    while (bits < _bits)
    {
      total = (total << 8u) | _bytes[in];
      ++in;
      bits += 8;
    }
    bits -= _bits;
    number = static_cast<std::uint32_t>((total >> bits) & ((std::uint64_t{1} << _bits) - 1u));
  }
  return numbers;
}

// Algorithm 5, chain: `_steps` steps from step `_start`.
Node Chain(const HashContext& _context, Node _value, std::uint32_t _start, std::uint32_t _steps, Address& _address) noexcept
{
  for (std::uint32_t step = _start; step < _start + _steps; ++step)
  {
    _address.SetHash(step);
    _value = _context.Tweak(_address, _value);
  }
  return _value;
}

// The private value of a WOTS+ chain, or of a FORS leaf: PRF at the address `_address` names, as type `_type`.
Node SecretAt(const HashContext& _context, const Address& _address, AddressType _type, std::uint32_t _word) noexcept
{
  Address secretAddress = _address;
  secretAddress.SetTypeAndClear(_type);
  secretAddress.SetKeyPair(_address.KeyPair());
  if (_type == AddressType::WotsPrf)
  {
    secretAddress.SetChain(_word);
  }
  else
  {
    secretAddress.SetTreeIndex(_word);
  }
  return _context.Secret(secretAddress);
}

// The message digits and checksum of Algorithms 7 and 8.
std::array<std::uint32_t, LEN> WotsDigits(std::span<const std::uint8_t, N> _message) noexcept
{
  const std::array<std::uint32_t, LEN1> message = Base2b<LEN1>(_message, LG_W);
  std::uint32_t checksum = 0;
  for (const std::uint32_t digit : message)
  {
    checksum += W - 1 - digit;
  }
  // Shifted so that the checksum's digits fill whole bytes: (8 - (len2 * lg_w) mod 8) mod 8 = 4.
  checksum <<= 4u;
  const std::array<std::uint8_t, 2> checksumBytes{static_cast<std::uint8_t>((checksum >> 8u) & 0xFFu),
                                                  static_cast<std::uint8_t>(checksum & 0xFFu)};
  const std::array<std::uint32_t, LEN2> checksumDigits = Base2b<LEN2>(checksumBytes, LG_W);
  std::array<std::uint32_t, LEN> digits{};
  std::ranges::copy(message, digits.begin());
  std::ranges::copy(checksumDigits, digits.begin() + LEN1);
  return digits;
}

// Algorithm 6, wots_pkGen, and Algorithm 8, wots_pkFromSig: the chains' ends compressed into one node. With a signature,
// each chain starts from its part of it; without, from its private value.
Node WotsPublicKey(const HashContext& _context, Address& _address, const std::uint8_t* _signature,
                   const std::array<std::uint32_t, LEN>* _digits) noexcept
{
  Address publicAddress = _address;
  publicAddress.SetTypeAndClear(AddressType::WotsPk);
  publicAddress.SetKeyPair(_address.KeyPair());
  Sha256 sha;
  _context.BeginMany(sha, publicAddress);
  for (std::uint32_t chain = 0; chain < LEN; ++chain)
  {
    _address.SetChain(chain);
    Node end{};
    if (_signature == nullptr)
    {
      Node secret = SecretAt(_context, _address, AddressType::WotsPrf, chain);
      end = Chain(_context, secret, 0, W - 1, _address);
      SecureWipeObject(secret);
    }
    else
    {
      Node start{};
      std::copy_n(_signature + chain * N, N, start.begin());
      const std::uint32_t digit = (*_digits)[chain];
      end = Chain(_context, start, digit, W - 1 - digit, _address);
    }
    sha.Update(end);
  }
  return HashContext::Finish(sha);
}

// Algorithm 7, wots_sign.
void WotsSign(const HashContext& _context, std::span<const std::uint8_t, N> _message, Address& _address,
              std::uint8_t* _outSignature) noexcept
{
  const std::array<std::uint32_t, LEN> digits = WotsDigits(_message);
  for (std::uint32_t chain = 0; chain < LEN; ++chain)
  {
    _address.SetChain(chain);
    Node secret = SecretAt(_context, _address, AddressType::WotsPrf, chain);
    const Node part = Chain(_context, secret, 0, digits[chain], _address);
    std::ranges::copy(part, _outSignature + chain * N);
    SecureWipeObject(secret);
  }
}

// Algorithm 9, xmss_node.
Node XmssNode(const HashContext& _context, std::uint32_t _index, std::uint32_t _height, Address& _address) noexcept
{
  if (_height == 0)
  {
    _address.SetTypeAndClear(AddressType::WotsHash);
    _address.SetKeyPair(_index);
    return WotsPublicKey(_context, _address, nullptr, nullptr);
  }
  const Node left = XmssNode(_context, 2 * _index, _height - 1, _address);
  const Node right = XmssNode(_context, 2 * _index + 1, _height - 1, _address);
  _address.SetTypeAndClear(AddressType::Tree);
  _address.SetTreeHeight(_height);
  _address.SetTreeIndex(_index);
  return _context.Tweak(_address, left, right);
}

// Algorithm 10, xmss_sign.
void XmssSign(const HashContext& _context, std::span<const std::uint8_t, N> _message, std::uint32_t _leaf, Address& _address,
              std::uint8_t* _outSignature) noexcept
{
  for (std::uint32_t height = 0; height < XMSS_HEIGHT; ++height)
  {
    const std::uint32_t sibling = (_leaf >> height) ^ 1u;
    const Node node = XmssNode(_context, sibling, height, _address);
    std::ranges::copy(node, _outSignature + WOTS_SIGNATURE_BYTES + height * N);
  }
  _address.SetTypeAndClear(AddressType::WotsHash);
  _address.SetKeyPair(_leaf);
  WotsSign(_context, _message, _address, _outSignature);
}

// The root a leaf and its authentication path lead to (Algorithms 11 and 17).
Node RootFromPath(const HashContext& _context, Node _node, std::uint32_t _leaf, const std::uint8_t* _path, std::uint32_t _height,
                  Address& _address) noexcept
{
  for (std::uint32_t level = 0; level < _height; ++level)
  {
    Node sibling{};
    std::copy_n(_path + level * N, N, sibling.begin());
    _address.SetTreeHeight(level + 1);
    if (((_leaf >> level) & 1u) == 0)
    {
      _address.SetTreeIndex(_address.TreeIndex() / 2);
      _node = _context.Tweak(_address, _node, sibling);
    }
    else
    {
      _address.SetTreeIndex((_address.TreeIndex() - 1) / 2);
      _node = _context.Tweak(_address, sibling, _node);
    }
  }
  return _node;
}

// Algorithm 11, xmss_pkFromSig.
Node XmssRootFromSignature(const HashContext& _context, std::uint32_t _leaf, const std::uint8_t* _signature,
                           std::span<const std::uint8_t, N> _message, Address& _address) noexcept
{
  _address.SetTypeAndClear(AddressType::WotsHash);
  _address.SetKeyPair(_leaf);
  const std::array<std::uint32_t, LEN> digits = WotsDigits(_message);
  const Node leafNode = WotsPublicKey(_context, _address, _signature, &digits);
  _address.SetTypeAndClear(AddressType::Tree);
  _address.SetTreeIndex(_leaf);
  return RootFromPath(_context, leafNode, _leaf, _signature + WOTS_SIGNATURE_BYTES, XMSS_HEIGHT, _address);
}

// Algorithm 12, ht_sign.
void HypertreeSign(const HashContext& _context, Node _message, std::uint64_t _tree, std::uint32_t _leaf,
                   std::uint8_t* _outSignature) noexcept
{
  Address address;
  for (std::uint32_t layer = 0; layer < LAYER_COUNT; ++layer)
  {
    if (layer != 0)
    {
      _leaf = static_cast<std::uint32_t>(_tree & ((std::uint64_t{1} << XMSS_HEIGHT) - 1u));
      _tree >>= XMSS_HEIGHT;
    }
    address.SetLayer(layer);
    address.SetTree(_tree);
    std::uint8_t* const layerSignature = _outSignature + layer * XMSS_SIGNATURE_BYTES;
    XmssSign(_context, _message, _leaf, address, layerSignature);
    if (layer + 1 < LAYER_COUNT)
    {
      _message = XmssRootFromSignature(_context, _leaf, layerSignature, _message, address);
    }
  }
}

// Algorithm 13, ht_verify.
bool HypertreeVerify(const HashContext& _context, Node _message, const std::uint8_t* _signature, std::uint64_t _tree, std::uint32_t _leaf,
                     std::span<const std::uint8_t, N> _root) noexcept
{
  Address address;
  for (std::uint32_t layer = 0; layer < LAYER_COUNT; ++layer)
  {
    if (layer != 0)
    {
      _leaf = static_cast<std::uint32_t>(_tree & ((std::uint64_t{1} << XMSS_HEIGHT) - 1u));
      _tree >>= XMSS_HEIGHT;
    }
    address.SetLayer(layer);
    address.SetTree(_tree);
    _message = XmssRootFromSignature(_context, _leaf, _signature + layer * XMSS_SIGNATURE_BYTES, _message, address);
  }
  return ConstantTimeEqual(_message, _root);
}

// Algorithm 15, fors_node.
Node ForsNode(const HashContext& _context, std::uint32_t _index, std::uint32_t _height, Address& _address) noexcept
{
  if (_height == 0)
  {
    Node secret = SecretAt(_context, _address, AddressType::ForsPrf, _index);
    _address.SetTreeHeight(0);
    _address.SetTreeIndex(_index);
    const Node node = _context.Tweak(_address, secret);
    SecureWipeObject(secret);
    return node;
  }
  const Node left = ForsNode(_context, 2 * _index, _height - 1, _address);
  const Node right = ForsNode(_context, 2 * _index + 1, _height - 1, _address);
  _address.SetTreeHeight(_height);
  _address.SetTreeIndex(_index);
  return _context.Tweak(_address, left, right);
}

// Algorithm 16, fors_sign.
void ForsSign(const HashContext& _context, std::span<const std::uint8_t, MD_BYTES> _digest, Address& _address,
              std::uint8_t* _outSignature) noexcept
{
  const std::array<std::uint32_t, FORS_TREE_COUNT> indices = Base2b<FORS_TREE_COUNT>(_digest, FORS_HEIGHT);
  for (std::uint32_t tree = 0; tree < FORS_TREE_COUNT; ++tree)
  {
    std::uint8_t* const treeSignature = _outSignature + N * tree * (FORS_HEIGHT + 1);
    Node secret = SecretAt(_context, _address, AddressType::ForsPrf, (tree << FORS_HEIGHT) + indices[tree]);
    std::ranges::copy(secret, treeSignature);
    SecureWipeObject(secret);
    for (std::uint32_t height = 0; height < FORS_HEIGHT; ++height)
    {
      const std::uint32_t sibling = (indices[tree] >> height) ^ 1u;
      const Node node = ForsNode(_context, (tree << (FORS_HEIGHT - height)) + sibling, height, _address);
      std::ranges::copy(node, treeSignature + (height + 1) * N);
    }
  }
}

// Algorithm 17, fors_pkFromSig.
Node ForsPublicKeyFromSignature(const HashContext& _context, const std::uint8_t* _signature,
                                std::span<const std::uint8_t, MD_BYTES> _digest, Address& _address) noexcept
{
  const std::array<std::uint32_t, FORS_TREE_COUNT> indices = Base2b<FORS_TREE_COUNT>(_digest, FORS_HEIGHT);
  Address rootsAddress = _address;
  rootsAddress.SetTypeAndClear(AddressType::ForsRoots);
  rootsAddress.SetKeyPair(_address.KeyPair());
  Sha256 sha;
  _context.BeginMany(sha, rootsAddress);
  for (std::uint32_t tree = 0; tree < FORS_TREE_COUNT; ++tree)
  {
    const std::uint8_t* const treeSignature = _signature + N * tree * (FORS_HEIGHT + 1);
    const std::uint32_t leaf = (tree << FORS_HEIGHT) + indices[tree];
    _address.SetTreeHeight(0);
    _address.SetTreeIndex(leaf);
    const Node leafNode = _context.Tweak(_address, std::span<const std::uint8_t>(treeSignature, N));
    sha.Update(RootFromPath(_context, leafNode, indices[tree], treeSignature + N, FORS_HEIGHT, _address));
  }
  return HashContext::Finish(sha);
}

// H_msg (section 11.2.1): MGF1-SHA-256(R, PK.seed, SHA-256(R, PK.seed, PK.root, M)), 30 bytes; then md and the two
// indices it is cut into (Algorithms 19 and 20).
struct Digest
{
  std::array<std::uint8_t, MD_BYTES> md{};
  std::uint64_t tree = 0;
  std::uint32_t leaf = 0;
};

Digest HashMessage(std::span<const std::uint8_t, N> _randomizer, std::span<const std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _publicKey,
                   const MessageParts& _message) noexcept
{
  Sha256 inner;
  inner.Update(_randomizer);
  inner.Update(_publicKey);
  _message.HashInto(inner);
  std::array<std::uint8_t, SHA256_HASH_BYTES> innerHash{};
  inner.Finish(innerHash);

  Sha256 outer;
  outer.Update(_randomizer);
  outer.Update(_publicKey.first<N>());
  outer.Update(innerHash);
  constexpr std::array<std::uint8_t, 4> COUNTER_ZERO{};
  outer.Update(COUNTER_ZERO);
  std::array<std::uint8_t, SHA256_HASH_BYTES> bytes{};
  outer.Finish(bytes);

  Digest digest;
  std::copy_n(bytes.begin(), MD_BYTES, digest.md.begin());
  for (std::size_t index = 0; index < TREE_INDEX_BYTES; ++index)
  {
    digest.tree = (digest.tree << 8u) | bytes[MD_BYTES + index];
  }
  digest.tree &= (std::uint64_t{1} << (TREE_HEIGHT - XMSS_HEIGHT)) - 1u;
  for (std::size_t index = 0; index < LEAF_INDEX_BYTES; ++index)
  {
    digest.leaf = (digest.leaf << 8u) | bytes[MD_BYTES + TREE_INDEX_BYTES + index];
  }
  digest.leaf &= (1u << XMSS_HEIGHT) - 1u;
  return digest;
}

// PRF_msg (section 11.2.1): HMAC-SHA-256 under SK.prf over opt_rand and the message, cut to n bytes.
Node MessageRandomizer(std::span<const std::uint8_t, N> _secretPrf, std::span<const std::uint8_t, N> _optionalRandom,
                       const MessageParts& _message) noexcept
{
  std::array<std::uint8_t, SHA256_BLOCK_BYTES> innerPad{};
  std::array<std::uint8_t, SHA256_BLOCK_BYTES> outerPad{};
  for (std::size_t index = 0; index < SHA256_BLOCK_BYTES; ++index)
  {
    const std::uint8_t keyByte = index < N ? _secretPrf[index] : std::uint8_t{0};
    innerPad[index] = static_cast<std::uint8_t>(keyByte ^ 0x36u);
    outerPad[index] = static_cast<std::uint8_t>(keyByte ^ 0x5Cu);
  }
  Sha256 inner;
  inner.Update(innerPad);
  inner.Update(_optionalRandom);
  _message.HashInto(inner);
  std::array<std::uint8_t, SHA256_HASH_BYTES> innerHash{};
  inner.Finish(innerHash);
  Sha256 outer;
  outer.Update(outerPad);
  outer.Update(innerHash);
  const Node randomizer = HashContext::Finish(outer);
  SecureWipeObject(innerPad);
  SecureWipeObject(outerPad);
  SecureWipeObject(innerHash);
  return randomizer;
}

void Sign(const SlhDsaSeeds& _seeds, std::span<const std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _publicKey, const MessageParts& _message,
          std::span<const std::uint8_t> _randomness, std::span<std::uint8_t, SLHDSA_SIGNATURE_BYTES> _outSignature) noexcept
{
  const HashContext context(_seeds.publicSeed, _seeds.secretSeed.data());
  const std::span<const std::uint8_t, N> optionalRandom =
    _randomness.size() == N ? _randomness.first<N>() : std::span<const std::uint8_t, N>(_seeds.publicSeed);
  const Node randomizer = MessageRandomizer(_seeds.secretPrf, optionalRandom, _message);
  std::ranges::copy(randomizer, _outSignature.begin());

  const Digest digest = HashMessage(randomizer, _publicKey, _message);
  Address address;
  address.SetTree(digest.tree);
  address.SetTypeAndClear(AddressType::ForsTree);
  address.SetKeyPair(digest.leaf);
  std::uint8_t* const forsSignature = _outSignature.data() + N;
  ForsSign(context, digest.md, address, forsSignature);
  const Node forsPublicKey = ForsPublicKeyFromSignature(context, forsSignature, digest.md, address);
  HypertreeSign(context, forsPublicKey, digest.tree, digest.leaf, _outSignature.data() + HT_OFFSET);
}

bool Verify(std::span<const std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _publicKey, const MessageParts& _message,
            std::span<const std::uint8_t, SLHDSA_SIGNATURE_BYTES> _signature) noexcept
{
  const HashContext context(_publicKey.first<N>(), nullptr);
  const Digest digest = HashMessage(_signature.first<N>(), _publicKey, _message);
  Address address;
  address.SetTree(digest.tree);
  address.SetTypeAndClear(AddressType::ForsTree);
  address.SetKeyPair(digest.leaf);
  const Node forsPublicKey = ForsPublicKeyFromSignature(context, _signature.data() + N, digest.md, address);
  return HypertreeVerify(context, forsPublicKey, _signature.data() + HT_OFFSET, digest.tree, digest.leaf, _publicKey.last<N>());
}

} // namespace

void MakeSlhDsaPublicKey(const SlhDsaSeeds& _seeds, std::span<std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _outPublicKey) noexcept
{
  const HashContext context(_seeds.publicSeed, _seeds.secretSeed.data());
  Address address;
  address.SetLayer(LAYER_COUNT - 1);
  const Node root = XmssNode(context, 0, XMSS_HEIGHT, address);
  std::ranges::copy(_seeds.publicSeed, _outPublicKey.begin());
  std::ranges::copy(root, _outPublicKey.begin() + N);
}

void SignSlhDsaInternal(const SlhDsaSeeds& _seeds, std::span<const std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _publicKey,
                        std::span<const std::uint8_t> _message, std::span<const std::uint8_t> _randomness,
                        std::span<std::uint8_t, SLHDSA_SIGNATURE_BYTES> _outSignature) noexcept
{
  Sign(_seeds, _publicKey, {.first = {}, .second = {}, .third = _message}, _randomness, _outSignature);
}

bool SignSlhDsa(const SlhDsaSeeds& _seeds, std::span<const std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _publicKey,
                std::span<const std::uint8_t> _message, std::span<const std::uint8_t> _context, std::span<const std::uint8_t> _randomness,
                std::span<std::uint8_t, SLHDSA_SIGNATURE_BYTES> _outSignature) noexcept
{
  if (_context.size() > SLHDSA_CONTEXT_BYTES_MAX || (!_randomness.empty() && _randomness.size() != N))
  {
    return false;
  }
  const std::array<std::uint8_t, 2> prefix{0, static_cast<std::uint8_t>(_context.size())};
  Sign(_seeds, _publicKey, {.first = prefix, .second = _context, .third = _message}, _randomness, _outSignature);
  return true;
}

bool VerifySlhDsaInternal(std::span<const std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _publicKey, std::span<const std::uint8_t> _message,
                          std::span<const std::uint8_t, SLHDSA_SIGNATURE_BYTES> _signature) noexcept
{
  return Verify(_publicKey, {.first = {}, .second = {}, .third = _message}, _signature);
}

bool VerifySlhDsa(std::span<const std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _publicKey, std::span<const std::uint8_t> _message,
                  std::span<const std::uint8_t> _context, std::span<const std::uint8_t, SLHDSA_SIGNATURE_BYTES> _signature) noexcept
{
  if (_context.size() > SLHDSA_CONTEXT_BYTES_MAX)
  {
    return false;
  }
  const std::array<std::uint8_t, 2> prefix{0, static_cast<std::uint8_t>(_context.size())};
  return Verify(_publicKey, {.first = prefix, .second = _context, .third = _message}, _signature);
}

} // namespace Neuron::Crypto
