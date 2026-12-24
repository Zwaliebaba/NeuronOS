// Tests/AppPackageTests/Publisher.h
//
// A maker of apps who is somebody else, for every suite that needs one.
#pragma once

#include "CppUnitTest.h"
#include "Crypto/HashKind.h"
#include "Crypto/Signature.h"
#include "Crypto/SigningKey.h"
#include "Encoding/AppManifest.h"
#include "Encoding/Keys.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Neuron::AppPackageTests
{

/// A key group with one key.
class Publisher
{
public:
  explicit Publisher(std::uint8_t _seed)
    : m_seed(Filled(_seed)),
      m_key(m_seed)
  {
    const auto key = m_key.PublicKey();
    m_group.keys = {
      {.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), .bytes = {key.bytes.begin(), key.bytes.end()}}};
  }

  [[nodiscard]] Crypto::Hash256 Name() const
  {
    return Encoding::NameOf(m_group).value_or(Crypto::Hash256{});
  }

  [[nodiscard]] Encoding::PublisherSignature Sign(const Encoding::AppManifest& _manifest) const
  {
    const auto bytes = Encoding::WriteAppManifest(_manifest);
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(bytes.has_value(), L"the manifest can be written");
    const Crypto::Hash256 subject = Crypto::HashOf(Crypto::HashKind::AppManifest, *bytes);
    std::vector<std::uint8_t> signature(Crypto::ED25519_SIGNATURE_BYTES);
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(m_key.Sign(subject, signature), L"the key signs");
    const Encoding::SignatureRecord record{
      .subject = subject,
      .groups = {{.keyGroup = Name(),
                  .signatures = {{.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), .bytes = signature}}}}};
    return {.keys = m_group, .signatures = Encoding::WriteSignatureRecord(record).value_or(std::vector<std::uint8_t>{})};
  }

private:
  [[nodiscard]] static std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES> Filled(std::uint8_t _byte)
  {
    std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES> seed{};
    seed.fill(_byte);
    return seed;
  }

  std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES> m_seed;
  Crypto::SigningKey m_key;
  Encoding::KeyGroup m_group;
};

} // namespace Neuron::AppPackageTests
