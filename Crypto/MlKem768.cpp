// Crypto/MlKem768.cpp
//
// Written from FIPS 203, for the one parameter set ML-KEM-768 (section 8): k = 3, both eta = 2, du = 10, dv = 4. The
// numbered algorithms and the letters are the standard's.
//
// A coefficient is always below q, held in 16 bits. There is no division and no remainder operator on one, because the
// time a processor takes to divide depends on the numbers, and that is how other implementations gave their keys away.
// There is no branch on one either. The only values that decide a branch are the public key and the matrix made from it.
#include "pch.h"
#include "Crypto/MlKem768.h"
#include "Crypto/Keccak.h"
#include "Crypto/SecureWipe.h"

#include <algorithm>
#include <initializer_list>

namespace Neuron::Crypto
{

namespace
{

constexpr std::uint32_t Q = 3329;
constexpr std::size_t N = 256;
constexpr std::size_t K = 3;
constexpr std::uint32_t DU = 10;
constexpr std::uint32_t DV = 4;
constexpr std::size_t SYMBOL_BYTES = 32;
constexpr std::size_t ENCODED_POLYNOMIAL_BYTES = 384;
constexpr std::size_t U_BYTES = std::size_t{32} * DU;
constexpr std::size_t V_BYTES = std::size_t{32} * DV;
static_assert(K * ENCODED_POLYNOMIAL_BYTES + SYMBOL_BYTES == MLKEM768_PUBLIC_KEY_BYTES);
static_assert(K * U_BYTES + V_BYTES == MLKEM768_CIPHERTEXT_BYTES);

using Polynomial = std::array<std::uint16_t, N>;
using PolynomialVector = std::array<Polynomial, K>;

// Dividing by q is multiplying by RECIPROCAL and dropping RECIPROCAL_BITS bits. RECIPROCAL is a little above 2^36 / q,
// so the quotient is exact for every number below DIVIDEND_LIMIT, where that little can't add up to one.
constexpr std::uint32_t RECIPROCAL_BITS = 36;
constexpr std::uint64_t RECIPROCAL = (std::uint64_t{1} << RECIPROCAL_BITS) / Q + 1;
constexpr std::uint64_t RECIPROCAL_EXCESS = RECIPROCAL * Q - (std::uint64_t{1} << RECIPROCAL_BITS);
constexpr std::uint64_t DIVIDEND_LIMIT = (std::uint64_t{1} << RECIPROCAL_BITS) / RECIPROCAL_EXCESS;
static_assert(DIVIDEND_LIMIT > std::uint64_t{2} * (Q - 1) * (Q - 1), "two products can be added before reducing");
static_assert(DIVIDEND_LIMIT > ((Q - 1) << DU) + Q, "the largest number that Compress divides");

constexpr std::uint32_t DivideByQ(std::uint32_t _number) noexcept
{
  return static_cast<std::uint32_t>((_number * RECIPROCAL) >> RECIPROCAL_BITS);
}

constexpr std::uint16_t ReduceByQ(std::uint32_t _number) noexcept
{
  return static_cast<std::uint16_t>(_number - DivideByQ(_number) * Q);
}

constexpr std::uint16_t MultiplyByQ(std::uint32_t _left, std::uint32_t _right) noexcept
{
  return ReduceByQ(_left * _right);
}

constexpr std::uint16_t AddByQ(std::uint32_t _left, std::uint32_t _right) noexcept
{
  return ReduceByQ(_left + _right);
}

constexpr std::uint16_t SubtractByQ(std::uint32_t _left, std::uint32_t _right) noexcept
{
  return ReduceByQ(_left + Q - _right);
}

// Section 4.3 and appendix A: 17 is a 256th root of one, and the transform uses its powers in the order of their
// numbers' bits reversed. The second table is for the products of pairs.
constexpr std::uint32_t PowerOf17(std::uint32_t _exponent) noexcept
{
  std::uint32_t power = 1;
  for (std::uint32_t step = 0; step < _exponent; ++step)
  {
    power = MultiplyByQ(power, 17);
  }
  return power;
}

constexpr std::uint32_t ReverseSevenBits(std::uint32_t _number) noexcept
{
  std::uint32_t reversed = 0;
  for (std::uint32_t bit = 0; bit < 7; ++bit)
  {
    reversed |= ((_number >> bit) & 1u) << (6u - bit);
  }
  return reversed;
}

constexpr std::array<std::uint16_t, 128> MakeZetas(std::uint32_t _factor, std::uint32_t _addend) noexcept
{
  std::array<std::uint16_t, 128> zetas{};
  for (std::uint32_t index = 0; index < zetas.size(); ++index)
  {
    zetas[index] = static_cast<std::uint16_t>(PowerOf17(_factor * ReverseSevenBits(index) + _addend));
  }
  return zetas;
}

constexpr std::array<std::uint16_t, 128> ZETAS = MakeZetas(1, 0);
constexpr std::array<std::uint16_t, 128> PAIR_ZETAS = MakeZetas(2, 1);
// 128^-1 modulo q.
constexpr std::uint32_t INVERSE_OF_128 = 3303;
static_assert(MultiplyByQ(INVERSE_OF_128, 128) == 1);

// Algorithm 9.
void TransformForward(Polynomial& _f) noexcept
{
  std::size_t zetaIndex = 1;
  for (std::size_t length = 128; length >= 2; length /= 2)
  {
    for (std::size_t start = 0; start < N; start += 2 * length)
    {
      const std::uint32_t zeta = ZETAS[zetaIndex];
      ++zetaIndex;
      for (std::size_t index = start; index < start + length; ++index)
      {
        const std::uint32_t t = MultiplyByQ(zeta, _f[index + length]);
        _f[index + length] = SubtractByQ(_f[index], t);
        _f[index] = AddByQ(_f[index], t);
      }
    }
  }
}

// Algorithm 10.
void TransformBack(Polynomial& _f) noexcept
{
  std::size_t zetaIndex = 127;
  for (std::size_t length = 2; length <= 128; length *= 2)
  {
    for (std::size_t start = 0; start < N; start += 2 * length)
    {
      const std::uint32_t zeta = ZETAS[zetaIndex];
      --zetaIndex;
      for (std::size_t index = start; index < start + length; ++index)
      {
        const std::uint32_t t = _f[index];
        _f[index] = AddByQ(t, _f[index + length]);
        _f[index + length] = MultiplyByQ(zeta, SubtractByQ(_f[index + length], t));
      }
    }
  }
  for (std::uint16_t& coefficient : _f)
  {
    coefficient = MultiplyByQ(coefficient, INVERSE_OF_128);
  }
}

// Algorithms 11 and 12: adds the product of two transformed polynomials to a third.
void AddProduct(const Polynomial& _f, const Polynomial& _g, Polynomial& _sum) noexcept
{
  for (std::size_t pair = 0; pair < N / 2; ++pair)
  {
    const std::uint32_t a0 = _f[2 * pair];
    const std::uint32_t a1 = _f[2 * pair + 1];
    const std::uint32_t b0 = _g[2 * pair];
    const std::uint32_t b1 = _g[2 * pair + 1];
    const std::uint32_t c0 = ReduceByQ(a0 * b0 + std::uint32_t{MultiplyByQ(a1, b1)} * PAIR_ZETAS[pair]);
    const std::uint32_t c1 = ReduceByQ(a0 * b1 + a1 * b0);
    _sum[2 * pair] = AddByQ(_sum[2 * pair], c0);
    _sum[2 * pair + 1] = AddByQ(_sum[2 * pair + 1], c1);
  }
}

void AddPolynomial(Polynomial& _sum, const Polynomial& _addend) noexcept
{
  for (std::size_t index = 0; index < N; ++index)
  {
    _sum[index] = AddByQ(_sum[index], _addend[index]);
  }
}

// Section 4.2.1, Compress: the nearest multiple of q / 2^d, modulo 2^d. d is 1, 4 or 10.
constexpr std::uint32_t Compress(std::uint32_t _x, std::uint32_t _bits) noexcept
{
  return DivideByQ((_x << _bits) + Q / 2) & ((1u << _bits) - 1u);
}

// Section 4.2.1, Decompress.
constexpr std::uint16_t Decompress(std::uint32_t _y, std::uint32_t _bits) noexcept
{
  return static_cast<std::uint16_t>((_y * Q + (1u << (_bits - 1u))) >> _bits);
}

// Algorithm 5, ByteEncode, over any run of numbers of `_bits` bits: `_next` gives them in order.
template <typename Next> void EncodeBits(std::uint32_t _bits, std::span<std::uint8_t> _out, Next _next) noexcept
{
  std::uint32_t held = 0;
  std::uint32_t heldBits = 0;
  std::size_t written = 0;
  for (std::size_t index = 0; index < N; ++index)
  {
    held |= std::uint32_t{_next(index)} << heldBits;
    heldBits += _bits;
    while (heldBits >= 8)
    {
      _out[written] = static_cast<std::uint8_t>(held & 0xFFu);
      ++written;
      held >>= 8u;
      heldBits -= 8;
    }
  }
}

// Algorithm 6, ByteDecode, without the reduction it makes for 12 bits: `_take` is handed each number in order.
template <typename Take> void DecodeBits(std::uint32_t _bits, std::span<const std::uint8_t> _in, Take _take) noexcept
{
  std::uint32_t held = 0;
  std::uint32_t heldBits = 0;
  std::size_t index = 0;
  for (const std::uint8_t byte : _in)
  {
    held |= std::uint32_t{byte} << heldBits;
    heldBits += 8;
    while (heldBits >= _bits)
    {
      _take(index, held & ((1u << _bits) - 1u));
      ++index;
      held >>= _bits;
      heldBits -= _bits;
    }
  }
}

void EncodePolynomial(const Polynomial& _f, std::span<std::uint8_t> _out) noexcept
{
  EncodeBits(12, _out, [&_f](std::size_t _index) { return _f[_index]; });
}

void CompressPolynomial(const Polynomial& _f, std::uint32_t _bits, std::span<std::uint8_t> _out) noexcept
{
  EncodeBits(_bits, _out, [&_f, _bits](std::size_t _index) { return Compress(_f[_index], _bits); });
}

void DecompressPolynomial(std::span<const std::uint8_t> _in, std::uint32_t _bits, Polynomial& _out) noexcept
{
  DecodeBits(_bits, _in, [&_out, _bits](std::size_t _index, std::uint32_t _y) { _out[_index] = Decompress(_y, _bits); });
}

// Reads the vector t out of a public key. False when a number in it is not below q: section 7.2's modulus check.
bool DecodePublicKey(std::span<const std::uint8_t, MLKEM768_PUBLIC_KEY_BYTES> _publicKey, PolynomialVector& _outT) noexcept
{
  bool isBelowQ = true;
  for (std::size_t row = 0; row < K; ++row)
  {
    Polynomial& t = _outT[row];
    DecodeBits(12, _publicKey.subspan(row * ENCODED_POLYNOMIAL_BYTES, ENCODED_POLYNOMIAL_BYTES),
               [&t, &isBelowQ](std::size_t _index, std::uint32_t _number)
               {
                 isBelowQ = isBelowQ && _number < Q;
                 t[_index] = static_cast<std::uint16_t>(_number);
               });
  }
  return isBelowQ;
}

// Algorithm 7, SampleNTT. It throws numbers away until it has enough, so its time depends on `_rho`, which is public.
void SampleUniform(std::span<const std::uint8_t> _rho, std::uint8_t _column, std::uint8_t _row, Polynomial& _out) noexcept
{
  Keccak xof(KeccakFunction::Shake128);
  xof.Add(_rho);
  xof.Add(std::array{_column, _row});
  std::array<std::uint8_t, 3> bytes{};
  std::size_t count = 0;
  while (count < N)
  {
    xof.Squeeze(bytes);
    const std::uint32_t d1 = bytes[0] + 256u * (bytes[1] & 0x0Fu);
    const std::uint32_t d2 = (static_cast<std::uint32_t>(bytes[1]) >> 4u) + 16u * bytes[2];
    for (const std::uint32_t candidate : {d1, d2})
    {
      if (candidate < Q && count < N)
      {
        _out[count] = static_cast<std::uint16_t>(candidate);
        ++count;
      }
    }
  }
}

// Algorithm 8, SamplePolyCBD, for eta = 2, on the PRF of section 4.1: each coefficient is the difference of two sums
// of two bits.
void SampleNoise(std::span<const std::uint8_t> _seed, std::uint8_t _counter, Polynomial& _out) noexcept
{
  std::array<std::uint8_t, N / 2> bytes{};
  Keccak prf(KeccakFunction::Shake256);
  prf.Add(_seed);
  prf.Add(std::array{_counter});
  prf.Squeeze(bytes);
  for (std::size_t index = 0; index < N; ++index)
  {
    const std::uint32_t bits = static_cast<std::uint32_t>(bytes[index / 2]) >> (4u * (index % 2));
    const std::uint32_t x = (bits & 1u) + ((bits >> 1u) & 1u);
    const std::uint32_t y = ((bits >> 2u) & 1u) + ((bits >> 3u) & 1u);
    _out[index] = SubtractByQ(x, y);
  }
  SecureWipeObject(bytes);
}

// G of section 4.1: SHA3-512 of two or three parts, as two halves.
void HashToTwoSecrets(std::initializer_list<std::span<const std::uint8_t>> _parts, SecretBytes<64>& _out) noexcept
{
  Keccak hash(KeccakFunction::Sha3With512Bits);
  for (const std::span<const std::uint8_t> part : _parts)
  {
    hash.Add(part);
  }
  hash.Squeeze(_out.Fill());
}

// H of section 4.1.
void HashPublicKey(std::span<const std::uint8_t, MLKEM768_PUBLIC_KEY_BYTES> _publicKey, std::span<std::uint8_t> _out) noexcept
{
  Keccak hash(KeccakFunction::Sha3With256Bits);
  hash.Add(_publicKey);
  hash.Squeeze(_out);
}

// Algorithm 14, K-PKE.Encrypt, on a vector t that DecodePublicKey accepted.
void Encrypt(const PolynomialVector& _t, std::span<const std::uint8_t> _rho, std::span<const std::uint8_t, SYMBOL_BYTES> _message,
             std::span<const std::uint8_t> _noiseSeed, std::span<std::uint8_t, MLKEM768_CIPHERTEXT_BYTES> _outCiphertext) noexcept
{
  PolynomialVector y{};
  for (std::size_t row = 0; row < K; ++row)
  {
    SampleNoise(_noiseSeed, static_cast<std::uint8_t>(row), y[row]);
    TransformForward(y[row]);
  }

  Polynomial noise{};
  Polynomial entry{};
  for (std::size_t row = 0; row < K; ++row)
  {
    // u = the inverse transform of A transposed times y, plus e1.
    Polynomial u{};
    for (std::size_t column = 0; column < K; ++column)
    {
      SampleUniform(_rho, static_cast<std::uint8_t>(row), static_cast<std::uint8_t>(column), entry);
      AddProduct(entry, y[column], u);
    }
    TransformBack(u);
    SampleNoise(_noiseSeed, static_cast<std::uint8_t>(K + row), noise);
    AddPolynomial(u, noise);
    CompressPolynomial(u, DU, _outCiphertext.subspan(row * U_BYTES, U_BYTES));
    SecureWipeObject(u);
  }

  // v = the inverse transform of t times y, plus e2, plus the message, a bit to a coefficient.
  Polynomial v{};
  for (std::size_t row = 0; row < K; ++row)
  {
    AddProduct(_t[row], y[row], v);
  }
  TransformBack(v);
  SampleNoise(_noiseSeed, static_cast<std::uint8_t>(2 * K), noise);
  AddPolynomial(v, noise);
  DecompressPolynomial(_message, 1, noise);
  AddPolynomial(v, noise);
  CompressPolynomial(v, DV, _outCiphertext.last<V_BYTES>());

  SecureWipeObject(y);
  SecureWipeObject(noise);
  SecureWipeObject(v);
}

} // namespace

// Algorithms 13 and 16.
MlKem768PrivateKey::MlKem768PrivateKey(std::span<const std::uint8_t, MLKEM768_SEED_BYTES> _seed) noexcept
{
  static_assert(SECRET_COEFFICIENT_COUNT == K * N);
  std::ranges::copy(_seed.last<SYMBOL_BYTES>(), m_rejectionSecret.Fill().begin());

  constexpr std::array<std::uint8_t, 1> PARAMETER_K{static_cast<std::uint8_t>(K)};
  SecretBytes<64> rhoAndSigma;
  HashToTwoSecrets({_seed.first<SYMBOL_BYTES>(), PARAMETER_K}, rhoAndSigma);
  const std::span<const std::uint8_t> rho = rhoAndSigma.View().first<SYMBOL_BYTES>();
  const std::span<const std::uint8_t> sigma = rhoAndSigma.View().last<SYMBOL_BYTES>();

  PolynomialVector s{};
  for (std::size_t row = 0; row < K; ++row)
  {
    SampleNoise(sigma, static_cast<std::uint8_t>(row), s[row]);
    TransformForward(s[row]);
    std::ranges::copy(s[row], m_secret.begin() + static_cast<std::ptrdiff_t>(row * N));
  }

  Polynomial entry{};
  for (std::size_t row = 0; row < K; ++row)
  {
    // t = A times s, plus e.
    Polynomial t{};
    SampleNoise(sigma, static_cast<std::uint8_t>(K + row), t);
    TransformForward(t);
    for (std::size_t column = 0; column < K; ++column)
    {
      SampleUniform(rho, static_cast<std::uint8_t>(column), static_cast<std::uint8_t>(row), entry);
      AddProduct(entry, s[column], t);
    }
    EncodePolynomial(t, std::span(m_publicKey).subspan(row * ENCODED_POLYNOMIAL_BYTES, ENCODED_POLYNOMIAL_BYTES));
  }
  std::ranges::copy(rho, std::span(m_publicKey).last<SYMBOL_BYTES>().begin());
  HashPublicKey(m_publicKey, m_publicKeyHash);
  SecureWipeObject(s);
}

MlKem768PrivateKey::~MlKem768PrivateKey()
{
  SecureWipeObject(m_secret);
}

std::span<const std::uint8_t, MLKEM768_PUBLIC_KEY_BYTES> MlKem768PrivateKey::PublicKey() const noexcept
{
  return m_publicKey;
}

// Algorithms 15 and 18.
void MlKem768PrivateKey::Decapsulate(std::span<const std::uint8_t, MLKEM768_CIPHERTEXT_BYTES> _ciphertext,
                                     std::span<std::uint8_t, MLKEM768_SHARED_BYTES> _outShared) const noexcept
{
  // w = v minus the inverse transform of s times u, which is the message and a little noise.
  Polynomial product{};
  for (std::size_t row = 0; row < K; ++row)
  {
    Polynomial u{};
    DecompressPolynomial(_ciphertext.subspan(row * U_BYTES, U_BYTES), DU, u);
    TransformForward(u);
    Polynomial s{};
    std::copy_n(m_secret.begin() + static_cast<std::ptrdiff_t>(row * N), N, s.begin());
    AddProduct(s, u, product);
    SecureWipeObject(s);
  }
  TransformBack(product);
  Polynomial w{};
  DecompressPolynomial(_ciphertext.last<V_BYTES>(), DV, w);
  for (std::size_t index = 0; index < N; ++index)
  {
    w[index] = SubtractByQ(w[index], product[index]);
  }
  SecretBytes<SYMBOL_BYTES> message;
  CompressPolynomial(w, 1, message.Fill());
  SecureWipeObject(product);
  SecureWipeObject(w);

  SecretBytes<64> sharedAndSeed;
  HashToTwoSecrets({message.View(), m_publicKeyHash}, sharedAndSeed);

  // What a ciphertext that nobody made with this key gives instead.
  SecretBytes<MLKEM768_SHARED_BYTES> rejected;
  Keccak rejection(KeccakFunction::Shake256);
  rejection.Add(m_rejectionSecret.View());
  rejection.Add(_ciphertext);
  rejection.Squeeze(rejected.Fill());

  // The message is encrypted again, and has to give the same ciphertext. Whether it does is a secret: the differences
  // are gathered over every byte and become a mask, and no branch ever learns the answer.
  PolynomialVector t{};
  static_cast<void>(DecodePublicKey(m_publicKey, t));
  std::array<std::uint8_t, MLKEM768_CIPHERTEXT_BYTES> again{};
  Encrypt(t, std::span(m_publicKey).last<SYMBOL_BYTES>(), message.View(), sharedAndSeed.View().last<SYMBOL_BYTES>(), again);
  std::uint32_t difference = 0;
  for (std::size_t index = 0; index < again.size(); ++index)
  {
    difference |= static_cast<std::uint32_t>(again[index] ^ _ciphertext[index]);
  }
  // All ones when there is a difference: of the numbers from 0 to 255, only zero has its top bit set when one is taken
  // away.
  const std::uint32_t rejectMask = ((difference - 1u) >> 31u) - 1u;
  static_assert(MLKEM768_SHARED_BYTES == SYMBOL_BYTES);
  for (std::size_t index = 0; index < _outShared.size(); ++index)
  {
    const std::uint32_t accepted = sharedAndSeed.View()[index];
    _outShared[index] = static_cast<std::uint8_t>((accepted ^ ((accepted ^ rejected.View()[index]) & rejectMask)) & 0xFFu);
  }
  SecureWipeObject(again);
}

// Algorithms 17 and 20.
bool MlKem768Encapsulate(std::span<const std::uint8_t, MLKEM768_PUBLIC_KEY_BYTES> _publicKey,
                         std::span<const std::uint8_t, MLKEM768_RANDOM_BYTES> _random,
                         std::span<std::uint8_t, MLKEM768_CIPHERTEXT_BYTES> _outCiphertext,
                         std::span<std::uint8_t, MLKEM768_SHARED_BYTES> _outShared) noexcept
{
  PolynomialVector t{};
  if (!DecodePublicKey(_publicKey, t))
  {
    return false;
  }
  std::array<std::uint8_t, 32> publicKeyHash{};
  HashPublicKey(_publicKey, publicKeyHash);
  SecretBytes<64> sharedAndSeed;
  HashToTwoSecrets({_random, publicKeyHash}, sharedAndSeed);
  Encrypt(t, _publicKey.last<SYMBOL_BYTES>(), _random, sharedAndSeed.View().last<SYMBOL_BYTES>(), _outCiphertext);
  std::ranges::copy(sharedAndSeed.View().first<MLKEM768_SHARED_BYTES>(), _outShared.begin());
  return true;
}

} // namespace Neuron::Crypto
