// Tests/CryptoTests/PlatformCrypto.cpp
#include "pch.h"

#include <windows.h>

#include <bcrypt.h>

#include "Tests/CryptoTests/PlatformCrypto.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>

#pragma comment(lib, "bcrypt.lib")

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

constexpr std::size_t TAG_BYTES = 16;

void Check(NTSTATUS _status, std::wstring_view _what)
{
  if (_status < 0)
  {
    Assert::Fail(
      std::format(L"{} gave {:#x}. Is this Windows older than Windows 11, version 24H2?", _what, static_cast<std::uint32_t>(_status))
        .c_str());
  }
}

struct AlgorithmCloser
{
  void operator()(BCRYPT_ALG_HANDLE _handle) const noexcept
  {
    static_cast<void>(BCryptCloseAlgorithmProvider(_handle, 0));
  }
};
using Algorithm = std::unique_ptr<void, AlgorithmCloser>;

struct HashCloser
{
  void operator()(BCRYPT_HASH_HANDLE _handle) const noexcept
  {
    static_cast<void>(BCryptDestroyHash(_handle));
  }
};
using Hash = std::unique_ptr<void, HashCloser>;

struct KeyCloser
{
  void operator()(BCRYPT_KEY_HANDLE _handle) const noexcept
  {
    static_cast<void>(BCryptDestroyKey(_handle));
  }
};
using Key = std::unique_ptr<void, KeyCloser>;

struct SecretCloser
{
  void operator()(BCRYPT_SECRET_HANDLE _handle) const noexcept
  {
    static_cast<void>(BCryptDestroySecret(_handle));
  }
};
using Secret = std::unique_ptr<void, SecretCloser>;

// The platform takes a pointer to bytes it may write even where it only reads them.
PUCHAR Pointer(std::span<const std::uint8_t> _bytes)
{
  return const_cast<PUCHAR>(_bytes.data());
}

ULONG Size(std::span<const std::uint8_t> _bytes)
{
  return static_cast<ULONG>(_bytes.size());
}

Algorithm OpenAlgorithm(const wchar_t* _name)
{
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  Check(BCryptOpenAlgorithmProvider(&algorithm, _name, nullptr, 0), _name);
  return Algorithm(algorithm);
}

const wchar_t* NameOf(PlatformHash _hash)
{
  switch (_hash)
  {
  case PlatformHash::Sha256:
    return BCRYPT_SHA256_ALGORITHM;
  case PlatformHash::Sha512:
    return BCRYPT_SHA512_ALGORITHM;
  case PlatformHash::Sha3With256Bits:
    return BCRYPT_SHA3_256_ALGORITHM;
  case PlatformHash::Sha3With512Bits:
    return BCRYPT_SHA3_512_ALGORITHM;
  case PlatformHash::Shake128:
    return BCRYPT_CSHAKE128_ALGORITHM;
  case PlatformHash::Shake256:
    break;
  }
  return BCRYPT_CSHAKE256_ALGORITHM;
}

Key MakeAeadKey(const Algorithm& _algorithm, std::span<const std::uint8_t> _key)
{
  BCRYPT_KEY_HANDLE key = nullptr;
  Check(BCryptGenerateSymmetricKey(_algorithm.get(), &key, nullptr, 0, Pointer(_key), Size(_key), 0), L"making a ChaCha20-Poly1305 key");
  return Key(key);
}

BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO MakeAeadInfo(std::span<const std::uint8_t> _nonce, std::span<const std::uint8_t> _associated,
                                                   std::span<const std::uint8_t> _tag)
{
  BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
  BCRYPT_INIT_AUTH_MODE_INFO(info);
  info.pbNonce = Pointer(_nonce);
  info.cbNonce = Size(_nonce);
  info.pbAuthData = Pointer(_associated);
  info.cbAuthData = Size(_associated);
  info.pbTag = Pointer(_tag);
  info.cbTag = Size(_tag);
  return info;
}

template <typename Header> void AppendHeader(Bytes& _blob, const Header& _header)
{
  static_assert(std::is_trivially_copyable_v<Header>);
  const std::size_t offset = _blob.size();
  _blob.resize(offset + sizeof(Header));
  std::memcpy(_blob.data() + offset, &_header, sizeof(Header));
}

Key ImportKeyPair(const Algorithm& _algorithm, const wchar_t* _blobType, const Bytes& _blob, ULONG _flags)
{
  BCRYPT_KEY_HANDLE key = nullptr;
  Check(BCryptImportKeyPair(_algorithm.get(), nullptr, _blobType, &key, Pointer(_blob), Size(_blob), _flags),
        std::format(L"importing a {}", _blobType));
  return Key(key);
}

Bytes ExportKey(const Key& _key, const wchar_t* _blobType)
{
  ULONG byteCount = 0;
  Check(BCryptExportKey(_key.get(), nullptr, _blobType, nullptr, 0, &byteCount, 0), std::format(L"exporting a {}", _blobType));
  Bytes blob(byteCount);
  Check(BCryptExportKey(_key.get(), nullptr, _blobType, blob.data(), byteCount, &byteCount, 0), std::format(L"exporting a {}", _blobType));
  blob.resize(byteCount);
  return blob;
}

Algorithm OpenCurve25519()
{
  Algorithm algorithm = OpenAlgorithm(BCRYPT_ECDH_ALGORITHM);
  constexpr std::wstring_view CURVE = BCRYPT_ECC_CURVE_25519;
  std::wstring curve(CURVE);
  Check(BCryptSetProperty(algorithm.get(), BCRYPT_ECC_CURVE_NAME, reinterpret_cast<PUCHAR>(curve.data()),
                          static_cast<ULONG>((curve.size() + 1) * sizeof(wchar_t)), 0),
        L"choosing curve25519");
  return algorithm;
}

// A key is x, y and, for a private one, d. A Montgomery curve has no y here, and x is worked out from d when it is zero.
Key ImportCurvePrivateKey(const Algorithm& _algorithm, const CurveKey& _privateKey)
{
  // RFC 7748 section 5's decoding, which X25519 does itself and the platform wants done.
  CurveKey scalar = _privateKey;
  scalar[0] &= 0xF8u;
  scalar[31] = static_cast<std::uint8_t>((scalar[31] & 0x7Fu) | 0x40u);
  Bytes blob;
  AppendHeader(blob, BCRYPT_ECCKEY_BLOB{.dwMagic = BCRYPT_ECDH_PRIVATE_GENERIC_MAGIC, .cbKey = static_cast<ULONG>(scalar.size())});
  blob.resize(blob.size() + 2 * scalar.size());
  blob.insert(blob.end(), scalar.begin(), scalar.end());
  return ImportKeyPair(_algorithm, BCRYPT_ECCPRIVATE_BLOB, blob, 0);
}

Bytes MakeMlKemBlob(ULONG _magic, std::span<const std::uint8_t> _key)
{
  constexpr wchar_t PARAMETER_SET[] = BCRYPT_MLKEM_PARAMETER_SET_768;
  Bytes blob;
  AppendHeader(blob, BCRYPT_MLKEM_KEY_BLOB{.dwMagic = _magic, .cbParameterSet = sizeof(PARAMETER_SET), .cbKey = Size(_key)});
  AppendHeader(blob, PARAMETER_SET);
  blob.insert(blob.end(), _key.begin(), _key.end());
  return blob;
}

// Found by name, so that the rest of the suite runs on a Windows without them.
template <typename Function> Function* FindFunction(const char* _name)
{
  const HMODULE library = GetModuleHandleW(L"bcrypt.dll");
  Assert::IsTrue(library != nullptr);
  Function* function = reinterpret_cast<Function*>(GetProcAddress(library, _name));
  Assert::IsTrue(function != nullptr, L"this Windows has no ML-KEM");
  return function;
}

} // namespace

Bytes HashOnPlatform(PlatformHash _hash, std::span<const std::uint8_t> _message, std::size_t _hashBytes)
{
  const Algorithm algorithm = OpenAlgorithm(NameOf(_hash));
  BCRYPT_HASH_HANDLE handle = nullptr;
  Check(BCryptCreateHash(algorithm.get(), &handle, nullptr, 0, nullptr, 0, 0), L"starting a hash");
  const Hash hash(handle);
  Check(BCryptHashData(hash.get(), Pointer(_message), Size(_message), 0), L"hashing");
  Bytes result(_hashBytes);
  Check(BCryptFinishHash(hash.get(), result.data(), Size(result), 0), L"finishing a hash");
  return result;
}

Bytes SealOnPlatform(std::span<const std::uint8_t> _key, std::span<const std::uint8_t> _nonce, std::span<const std::uint8_t> _associated,
                     std::span<const std::uint8_t> _plaintext)
{
  const Algorithm algorithm = OpenAlgorithm(BCRYPT_CHACHA20_POLY1305_ALGORITHM);
  const Key key = MakeAeadKey(algorithm, _key);
  Bytes sealed(_plaintext.size() + TAG_BYTES);
  BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info = MakeAeadInfo(_nonce, _associated, std::span(sealed).last(TAG_BYTES));
  ULONG byteCount = 0;
  Check(BCryptEncrypt(key.get(), Pointer(_plaintext), Size(_plaintext), &info, nullptr, 0, sealed.data(), Size(_plaintext), &byteCount, 0),
        L"sealing");
  return sealed;
}

std::optional<Bytes> OpenOnPlatform(std::span<const std::uint8_t> _key, std::span<const std::uint8_t> _nonce,
                                    std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _sealed)
{
  constexpr NTSTATUS TAG_MISMATCH = static_cast<NTSTATUS>(0xC000A002);
  const Algorithm algorithm = OpenAlgorithm(BCRYPT_CHACHA20_POLY1305_ALGORITHM);
  const Key key = MakeAeadKey(algorithm, _key);
  const std::span<const std::uint8_t> ciphertext = _sealed.first(_sealed.size() - TAG_BYTES);
  BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info = MakeAeadInfo(_nonce, _associated, _sealed.last(TAG_BYTES));
  // One byte more than is written, so that there is somewhere to point when the message is empty.
  Bytes opened(ciphertext.size() + 1);
  ULONG byteCount = 0;
  const NTSTATUS status =
    BCryptDecrypt(key.get(), Pointer(ciphertext), Size(ciphertext), &info, nullptr, 0, opened.data(), Size(ciphertext), &byteCount, 0);
  if (status == TAG_MISMATCH)
  {
    return std::nullopt;
  }
  Check(status, L"opening");
  opened.resize(ciphertext.size());
  return opened;
}

CurveKey X25519PublicKeyOnPlatform(const CurveKey& _privateKey)
{
  const Algorithm algorithm = OpenCurve25519();
  const Bytes blob = ExportKey(ImportCurvePrivateKey(algorithm, _privateKey), BCRYPT_ECCPUBLIC_BLOB);
  CurveKey publicKey{};
  Assert::IsTrue(blob.size() >= sizeof(BCRYPT_ECCKEY_BLOB) + publicKey.size());
  std::copy_n(blob.begin() + sizeof(BCRYPT_ECCKEY_BLOB), publicKey.size(), publicKey.begin());
  return publicKey;
}

CurveKey X25519OnPlatform(const CurveKey& _privateKey, const CurveKey& _publicKey)
{
  const Algorithm algorithm = OpenCurve25519();
  const Key privateKey = ImportCurvePrivateKey(algorithm, _privateKey);
  Bytes blob;
  AppendHeader(blob, BCRYPT_ECCKEY_BLOB{.dwMagic = BCRYPT_ECDH_PUBLIC_GENERIC_MAGIC, .cbKey = static_cast<ULONG>(_publicKey.size())});
  blob.insert(blob.end(), _publicKey.begin(), _publicKey.end());
  blob.resize(blob.size() + _publicKey.size());
  const Key publicKey = ImportKeyPair(algorithm, BCRYPT_ECCPUBLIC_BLOB, blob, 0);

  BCRYPT_SECRET_HANDLE handle = nullptr;
  Check(BCryptSecretAgreement(privateKey.get(), publicKey.get(), &handle, 0), L"agreeing on a secret");
  const Secret secret(handle);
  CurveKey shared{};
  ULONG byteCount = 0;
  Check(BCryptDeriveKey(secret.get(), BCRYPT_KDF_RAW_SECRET, nullptr, shared.data(), Size(shared), &byteCount, 0), L"reading the secret");
  Assert::IsTrue(byteCount == shared.size());
  // The platform gives the bytes of a secret in the opposite order to its curve's encoding, for this curve as for others.
  std::ranges::reverse(shared);
  return shared;
}

Bytes MlKemPublicKeyOnPlatform(std::span<const std::uint8_t> _seed)
{
  const Algorithm algorithm = OpenAlgorithm(BCRYPT_MLKEM_ALGORITHM);
  const Key key = ImportKeyPair(algorithm, BCRYPT_MLKEM_PRIVATE_SEED_BLOB, MakeMlKemBlob(BCRYPT_MLKEM_PRIVATE_SEED_MAGIC, _seed), 0);
  Bytes blob = ExportKey(key, BCRYPT_MLKEM_PUBLIC_BLOB);
  const std::size_t headerBytes = MakeMlKemBlob(BCRYPT_MLKEM_PUBLIC_MAGIC, {}).size();
  Assert::IsTrue(blob.size() > headerBytes);
  blob.erase(blob.begin(), blob.begin() + static_cast<std::ptrdiff_t>(headerBytes));
  return blob;
}

PlatformEncapsulation MlKemEncapsulateOnPlatform(std::span<const std::uint8_t> _publicKey)
{
  const auto encapsulate = FindFunction<decltype(BCryptEncapsulate)>("BCryptEncapsulate");
  const Algorithm algorithm = OpenAlgorithm(BCRYPT_MLKEM_ALGORITHM);
  const Key key = ImportKeyPair(algorithm, BCRYPT_MLKEM_PUBLIC_BLOB, MakeMlKemBlob(BCRYPT_MLKEM_PUBLIC_MAGIC, _publicKey), 0);
  // FIPS 203 table 3.
  PlatformEncapsulation made{.ciphertext = Bytes(1088), .shared = Bytes(32)};
  ULONG sharedBytes = 0;
  ULONG ciphertextBytes = 0;
  Check(encapsulate(key.get(), made.shared.data(), Size(made.shared), &sharedBytes, made.ciphertext.data(), Size(made.ciphertext),
                    &ciphertextBytes, 0),
        L"encapsulating");
  Assert::IsTrue(sharedBytes == made.shared.size() && ciphertextBytes == made.ciphertext.size());
  return made;
}

Bytes MlKemDecapsulateOnPlatform(std::span<const std::uint8_t> _seed, std::span<const std::uint8_t> _ciphertext)
{
  const auto decapsulate = FindFunction<decltype(BCryptDecapsulate)>("BCryptDecapsulate");
  const Algorithm algorithm = OpenAlgorithm(BCRYPT_MLKEM_ALGORITHM);
  const Key key = ImportKeyPair(algorithm, BCRYPT_MLKEM_PRIVATE_SEED_BLOB, MakeMlKemBlob(BCRYPT_MLKEM_PRIVATE_SEED_MAGIC, _seed), 0);
  Bytes shared(32);
  ULONG byteCount = 0;
  Check(decapsulate(key.get(), Pointer(_ciphertext), Size(_ciphertext), shared.data(), Size(shared), &byteCount, 0), L"decapsulating");
  Assert::IsTrue(byteCount == shared.size());
  return shared;
}

PlatformEcdsaSignature SignEcdsaP256OnPlatform(std::span<const std::uint8_t> _digest)
{
  const Algorithm algorithm = OpenAlgorithm(BCRYPT_ECDSA_P256_ALGORITHM);
  BCRYPT_KEY_HANDLE handle = nullptr;
  Check(BCryptGenerateKeyPair(algorithm.get(), &handle, 256, 0), L"making a P-256 key");
  const Key key(handle);
  Check(BCryptFinalizeKeyPair(key.get(), 0), L"finishing a P-256 key");
  PlatformEcdsaSignature made{.publicKey = ExportKey(key, BCRYPT_ECCPUBLIC_BLOB), .signature = Bytes(64)};
  made.publicKey.erase(made.publicKey.begin(), made.publicKey.begin() + sizeof(BCRYPT_ECCKEY_BLOB));
  ULONG byteCount = 0;
  Check(BCryptSignHash(key.get(), nullptr, Pointer(_digest), Size(_digest), made.signature.data(), Size(made.signature), &byteCount, 0),
        L"signing with P-256");
  Assert::IsTrue(made.publicKey.size() == 64 && byteCount == made.signature.size());
  return made;
}

bool VerifyEcdsaP256OnPlatform(std::span<const std::uint8_t> _publicKey, std::span<const std::uint8_t> _digest,
                               std::span<const std::uint8_t> _signature)
{
  const Algorithm algorithm = OpenAlgorithm(BCRYPT_ECDSA_P256_ALGORITHM);
  Bytes blob;
  AppendHeader(blob, BCRYPT_ECCKEY_BLOB{.dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC, .cbKey = 32});
  blob.insert(blob.end(), _publicKey.begin(), _publicKey.end());
  const Key key = ImportKeyPair(algorithm, BCRYPT_ECCPUBLIC_BLOB, blob, 0);
  // It says no in more than one way: a number out of range is not called a wrong signature.
  return BCryptVerifySignature(key.get(), nullptr, Pointer(_digest), Size(_digest), Pointer(_signature), Size(_signature), 0) >= 0;
}

PlatformP256Key MakeP256KeyOnPlatform()
{
  constexpr std::size_t NUMBER_BYTES = 32;
  const Algorithm algorithm = OpenAlgorithm(BCRYPT_ECDH_P256_ALGORITHM);
  BCRYPT_KEY_HANDLE handle = nullptr;
  Check(BCryptGenerateKeyPair(algorithm.get(), &handle, 256, 0), L"making a P-256 key to agree with");
  const Key key(handle);
  Check(BCryptFinalizeKeyPair(key.get(), 0), L"finishing a P-256 key to agree with");
  // The header, then x, y and the private number.
  const Bytes blob = ExportKey(key, BCRYPT_ECCPRIVATE_BLOB);
  Assert::IsTrue(blob.size() == sizeof(BCRYPT_ECCKEY_BLOB) + 3 * NUMBER_BYTES);
  const auto numbers = blob.begin() + sizeof(BCRYPT_ECCKEY_BLOB);
  return {.privateKey = Bytes(numbers + 2 * NUMBER_BYTES, blob.end()), .publicKey = Bytes(numbers, numbers + 2 * NUMBER_BYTES)};
}

Bytes P256AgreeOnPlatform(const PlatformP256Key& _key, std::span<const std::uint8_t> _peerPublicKey)
{
  constexpr std::size_t NUMBER_BYTES = 32;
  Assert::IsTrue(_key.privateKey.size() == NUMBER_BYTES && _key.publicKey.size() == 2 * NUMBER_BYTES &&
                 _peerPublicKey.size() == 2 * NUMBER_BYTES);
  const Algorithm algorithm = OpenAlgorithm(BCRYPT_ECDH_P256_ALGORITHM);
  Bytes blob;
  AppendHeader(blob, BCRYPT_ECCKEY_BLOB{.dwMagic = BCRYPT_ECDH_PRIVATE_P256_MAGIC, .cbKey = static_cast<ULONG>(NUMBER_BYTES)});
  blob.insert(blob.end(), _key.publicKey.begin(), _key.publicKey.end());
  blob.insert(blob.end(), _key.privateKey.begin(), _key.privateKey.end());
  const Key privateKey = ImportKeyPair(algorithm, BCRYPT_ECCPRIVATE_BLOB, blob, 0);
  blob.clear();
  AppendHeader(blob, BCRYPT_ECCKEY_BLOB{.dwMagic = BCRYPT_ECDH_PUBLIC_P256_MAGIC, .cbKey = static_cast<ULONG>(NUMBER_BYTES)});
  blob.insert(blob.end(), _peerPublicKey.begin(), _peerPublicKey.end());
  const Key publicKey = ImportKeyPair(algorithm, BCRYPT_ECCPUBLIC_BLOB, blob, 0);

  BCRYPT_SECRET_HANDLE handle = nullptr;
  Check(BCryptSecretAgreement(privateKey.get(), publicKey.get(), &handle, 0), L"agreeing on a secret with P-256");
  const Secret secret(handle);
  Bytes shared(NUMBER_BYTES);
  ULONG byteCount = 0;
  Check(BCryptDeriveKey(secret.get(), BCRYPT_KDF_RAW_SECRET, nullptr, shared.data(), Size(shared), &byteCount, 0),
        L"reading the secret of P-256");
  Assert::IsTrue(byteCount == shared.size());
  // The platform gives the secret's bytes least significant first, and the curve's encoding has them the other way.
  std::ranges::reverse(shared);
  return shared;
}

} // namespace Neuron::CryptoTests
