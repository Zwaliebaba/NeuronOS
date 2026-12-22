// Tests/CryptoTests/NistEcdsaP256.h
//
// Cases for ECDSA on P-256 from NIST's Automated Cryptographic Validation Protocol
// (https://github.com/usnistgov/ACVP-Server), gen-val/json-files, the internalProjection.json of ECDSA-SigVer-FIPS186-5
// and ECDSA-KeyVer-FIPS186-5 on its master branch as of 2026-12-22, whose SHA-256 begin 45f9e9425e68b099 and b8c47508838e8fb9. NIST is
// their source; its terms are in VectorLicenses.md beside this file. Changed from the original: written as C++ instead of
// JSON, only the cases for P-256 (with SHA-256, for signatures) taken, the key written in its uncompressed form and r and
// s as one signature.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace Neuron::CryptoTests
{

/// A message, hashed with SHA-256 for the digest, and whether the signature on it is genuine.
struct NistEcdsaSignatureCase
{
  std::uint32_t id;
  bool valid;
  std::string_view publicKeyHex;
  std::string_view messageHex;
  std::string_view signatureHex;
};

/// Whether a key is a public key of the curve. A coordinate of more than 32 bytes makes a key of another length, which is
/// never one.
struct NistEcdsaKeyCase
{
  std::uint32_t id;
  bool valid;
  std::string_view publicKeyHex;
};

inline constexpr std::array<NistEcdsaSignatureCase, 7> NIST_ECDSA_P256_SIGNATURES{{
  // modify r
  {50, false,
   "045fd0e5cd5ed27067f2746ca0ab0f82aeb964446d457abcedd99322d536f8b6cf744788f88666ee9dd47b7d322dc569"
   "60cbd128429d93e919d8cd83b56618e5af",
   "50d310baf99931f07eb492a22b1056b6965a656143ae8c24463c5b85a17255f640f05b81e01b799ba5b507997c70c8ea"
   "10325fbfcb23caac55f1d57235d6a6864d0e12f3fb67e8f61930850e5ae1151caf905b47f9a30553e457e9c91192cb2a"
   "c4617b928c787b6c7a5862d076ae033ebae60500006ae8c9a19f6c76d3624e7b",
   "79fc74d87c63917d48d27f0111278ece484189281d0742f1d4c20be66af3170d9aa823f15209eea6523e92ba6d851d53"
   "f7418d7b3520d86e52f25c88616e0488"},
  // modify message
  {51, false,
   "04bfa50b874ad5c75d6d09fd77ba123aaf8cb78d42e4f07116a85b9496a70f23206ca842d14b537beac3b067cba884d5"
   "6b56d880a6b946d26ceb71e97d71891aae",
   "6146082a6d1e3895562d085cfca2810784d74c66b78335b825fccc13b59c865a6f654c72c3ceed5f2f052adf317ccdcc"
   "60dc75410fa61cadb9cbf95b7d689a810d39d8c96fe1e4f9195c0cd431ee831e584a7b4f1d9394482fbc54a7c807bb3c"
   "d95bceb59a2517dc2c92d5a3ee4c690e72c16339a473dcdbef73ef86be108cee",
   "eafb309bb59e5b9d7d4e596b39f5211148bd6d9e2e81fdfbb41ca5c11a0db9450c9cda7ec5bdeb469309af85e7b1106a"
   "4e57b3b4dd145ee9654a5c2fb2609eb3"},
  // zero r
  {52, false,
   "0417fd2cfc845798c42b3831232284df02ff0b209bb6eeaebd14cd9e0854e1e77d1d89dfc6be883a778c5bd5bef58bbe"
   "6949d8a40715d4c26dc82b3b8628aa9f06",
   "03d98f6e1795a52eb55b54bafe1e453e7963d60d5347d3685198d199b6c3aab998c8f2f2d6c393815b369c06644ab666"
   "2c742ad79bec91f5cc6632ab1601645261b804b48472b2a33b72f9e53d9fce8343e79b1b150c729d7c77658967cef354"
   "1bd9a633cdfa4ec88f40e30e890e6d31ef99790956802c08ecd2aed23a41e31e",
   "0000000000000000000000000000000000000000000000000000000000000000d4a7dd178f0ae5b8bb0e84f97c36ed11"
   "3fd62da6a1744c3aeb6f46bfbc41c96e"},
  // modify s
  {53, false,
   "04a1f394019a369573c530600b7b3e859b73498db0ae9421137d49b5e67a17dc2022dd016d7b5bdff54a75bd9ac059aa"
   "1cf2e7636c4470800b287fe1eec8c106ea",
   "7a4b054d3f491f7db094ed93f86349c032ffe4779a92858cb185274287a1da0fb90875e8f4c1d6bf10aaf82082b2a548"
   "525f01b4cec16cef33f90f16093027a8b46f469eac9b2034b4b3380681b985c09c3172af4a8e7effa6218314f68a7349"
   "b17ad908734179c40f4c434dc11310b70e05a17c79d8228d78b9df25602f80f7",
   "594e223c438dad6e92fb5c9f403b6eef5ddaf9ce33d38fc800ff9f5c373c4eecf40ea03cf25863cc69704dc858860b5e"
   "6c82a903c581d15010d9f6df33bd7263"},
  // none
  {54, true,
   "0493167a1567dfa211c10829919113eab92591ce6d01ca9d75283a66206cd5ca0dd647da83c25592c03332dc2a057e1e"
   "f61eaed77fa413275beee034512f31c97d",
   "cf9838b2e0e94584cfb7edb86af4ea09458ffdd81c024e54fe7899babb52977723fc7f04118528a7fb830af205786168"
   "458d85bacc0df74f9d493809904107d9aaf230cc5c2f97ca49c9e51451eb9d368129fbc32c416a53c9dc33a8507170e1"
   "975cdea2aee3924051b2fb3660c02bd1f1887a01229f368895dfb0ef6fe87d44",
   "8f3c091eec05deeca81cd5e42aa7365736011c41fdda8b4c9973962645ae59bf597b95068c79b5c6ef763eea19836a3a"
   "6478101b3fea1c0811845f7366387d65"},
  // modify key
  {55, false,
   "049e2b110e46437b1c6dec75fe16c6f9d611e33ba8b410a62fadfd83236d8009919ad4ab38432878f08a322e020e57ab"
   "904eb142040425268da90136bbe0139cca",
   "9d9352f6951968f02fcb77428174fa9b0b5c07a03cdfc01f46a333a228f68bfefd13dc80878ea2b935a4f4d613665336"
   "9d8a0d7d7703857914d98538d39e9523a18aa9d5ab972618d97ea3c259d4f8cbdc0641bd1a2d89a7e98718ada77c38d9"
   "674dab0c32303dde4828aa01aa6f012d872cb50b78fc714d96db05e8766f4184",
   "48318ec59fbc5982e67031f87816bbbd65365d7b9e6ca9993ffb87dfdca31859cbf1ca8561d0ed5c70d1276dbab2c4b6"
   "b7c2b01db6eabf7c40b5fb60fdf24a33"},
  // zero s
  {56, false,
   "043f4a10ae572f44f3b8408b3e68bd4288ffe2e812fd338587902af603b50a1fd98a7d59774cdd50a8a9d50af1d0c2b7"
   "21bc732e6ea5fcab99a7c95cb6a5e8bf20",
   "0c1a0ef8fc8674ee683ec5aebad6563adc2559d698443f1897cbaa706ec80f04d790049edaee136d8f40c44b770bc9ca"
   "58d452dfb30c5611b9e9e70ff3032f2d893db984a1af0f2e040ce2ef55f8027edb9e739ef599419115a54eea1d187972"
   "2f1a44798aa469cc724878f49d6cb707d304286d765e47cdb644290a7c82767d",
   "fcfed67ecaef336448c4d374ebbfa3adbb3fdebab632bbd8eb455eb69208ee0a00000000000000000000000000000000"
   "00000000000000000000000000000000"},
}};

inline constexpr std::array<NistEcdsaKeyCase, 3> NIST_ECDSA_P256_KEYS{{
  // none
  {4, true,
   "047e01d79021449d59c97ce27dd7221110acfd86bfc11255058981ea2d20eca111eada8cdbae1835a6cb19f3d36f91c0"
   "b30394808dc3a9faa3333d9deb8e7e7ceb"},
  // x or y out of range
  {5, false,
   "040153e4349d53d820d44172a0424d82d8a2570a60c9a81819c974fb79a49786b9675b8ba4edfc093eae4cbb88e09c88"
   "909b57066b9c35f4fd8a274c52522322ff52"},
  // point not on curve
  {6, false,
   "04618cf3688603ae38589c95aff36ed517ea4ad327a295bbdbbd88202ddba4b980cd5e352f7f7ed94515ea7eef8ac819"
   "1f792dd34f0bedf8034c29eb462e92ede3"},
}};

} // namespace Neuron::CryptoTests
