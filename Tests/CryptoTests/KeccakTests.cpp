// Tests/CryptoTests/KeccakTests.cpp
//
// Known answers for SHA-3 and SHAKE (AGENTS.md R15, ADR-039), either side of a full block of each rate: 72, 136 and 168
// bytes. They were produced by CPython's hashlib, which is OpenSSL.
#include "pch.h"
#include "Crypto/Keccak.h"
#include "Tests/CryptoTests/HexBytes.h"
#include "Tests/CryptoTests/TestBytes.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Crypto::KeccakFunction;

Bytes OutputOf(KeccakFunction _function, std::span<const std::uint8_t> _message, std::size_t _outputBytes)
{
  Crypto::Keccak sponge(_function);
  sponge.Add(_message);
  Bytes output(_outputBytes);
  sponge.Squeeze(output);
  return output;
}

} // namespace

TEST_CLASS(KeccakTests)
{
public:
  TEST_METHOD(KnownAnswers)
  {
    struct Answer
    {
      std::size_t messageBytes;
      std::string_view sha3With256Bits;
      std::string_view sha3With512Bits;
      std::string_view shake128;
      std::string_view shake256;
    };
    constexpr Answer ANSWERS[] = {
      {0, "a7ffc6f8bf1ed76651c14756a061d662f580ff4de43b49fa82d80a4b80f8434a",
       "a69f73cca23a9ac5c8b567dc185a756e97c982164fe25859e0d1dcc1475c80a615b2123af1f5f94c11e3e9402c3ac558f500199d95b6d3e301758586281dcd26",
       "7f9c2ba4e88f827d616045507605853ed73b8093f6efbc88eb1a6eacfa66ef26",
       "46b9dd2b0ba88d13233b3feb743eeb243fcd52ea62b81b82b50c27646ed5762f"},
      {1, "2767f15c8af2f2c7225d5273fdd683edc714110a987d1054697c348aed4e6cc7",
       "c46af35fa4594a247543c33e52e17572f94c48d2bdc42e0a2e861b805a28820e762a493b9d2660247198bae31ac510903c282ee224f15003cfdfaf402a19cb91",
       "44b9b48dabe99470cabbdcd4a155cf1bcd86452388b0a6d5b67e86833677c082",
       "94da6280b240ea6a2ab2cfdf0fb301fd77153d5b748baf796190856803d977ba"},
      {71, "aafa2e2f4746cfcc1a31ba621158b308ec63a50f0f1acc1d823b1eff15dd349e",
       "d2c00274096847d2e74f7b3fdb19c40fe651eda4395af70e4e794e833e7281d62818bed7892ba033d82e64508a14428458e07f2bb5388431e2c76b322b26d9ec",
       "85d03c6e2a49be85246951725c9fe5b4dcc61e9ba0b2326e90cedabd08fa7200",
       "6b803fb40d98d79fca0dd20bfbe560abc4dfe0572c6e66875dc55579b02ffd1c"},
      {72, "7796d7a2fce02aa7c70d5db54402df5420c85dc47eabbd3d488042aacb7749fa",
       "989e46300429cb030c1a886c59307235500c614342a7162900caea4a72ed1b89df5d35b6ccc70f573e24cc3c9229c5cfe12cd9b252c2a845507606b75599030e",
       "0884291abe5e35d851009592b214ae1c8240634484c1a49433e583c40db93e7d",
       "e6e476ec78e55bb4ec24b19ed7a4796ca829666c1b5a41cc36da7a757c7a0026"},
      {73, "97b580e86811948e0768530ec4a124967b179a1889e05cb2b3a2b0b8a5634527",
       "63f46e3c720e29175ef7592fc580efc626de330529ee94672979ba2fa36852ae26c2c4147b9c22b7ad85a6f635f6acafc3bfc4c39c7200089426fe1e499bee0d",
       "2cd92c943a6628f759a7626e97d631570e760d18ed72dc5a8b0976f33a9b9f57",
       "09cbfd5937f9b3a6a3daad6644231ae304e24b04e3117e42f0eb81b509545baa"},
      {135, "56f494932ae2da10e8ea949a1e1603f582138bc998d2a7fbce6a29dd2179c7e3",
       "da7b6171f15f258ef7c2c25c21813edf805aa3fccfc54f7c24aceaf428338c971ffa3c0dd32602a8e30d12d4f67029f753d3b2e0f2cbccea321b91ed980ba75c",
       "f031d54327451aa97ac0dbb8c0af505dc1e3380f04a1580c68e7175b436c785c",
       "a9ece951a04dc3457bf7acaf1e4b305e5c8a5ff932773156bbff24a00427a96a"},
      {136, "aedb4892f583c08987c32c0d3f2a397dd6b2bb829069866bd23c53c11840515f",
       "799015e4c2821ac17e6712c5b41e5e0d763475b17d5090c2c6c6ee527c6b220559c0609881595e021307d1cf1b314ac4ed67181568bddc0554f26824286087be",
       "2c614b9a4b71cab1aaa022e9aec499859e659e81a721e46eee5563aac7e816e8",
       "49532c71fa0656e6fc2c6b23d1d9d1eb37bbbb150fed0fe242015ee40b61fcb7"},
      {137, "aca5fab9212bf48e22436f8013635c9e3e0b05f1c7d42be26eb9769270bbc4e9",
       "cfa69248dde7d641662e9988d77b3a5d130bfe13b17ee27b129fd57dee1bb4d0ee3b97f4ebf7672f2f241d2b2dad8792bf3e151776db1bb150c30897c6f92509",
       "5fa48f8dc5c1b72cb6dbad3216a17f54b92ea683ef8d297768ee2c8a998feff5",
       "dc8d3d035e868fafc3996b061dc3ec6954355ea1caa8edfe36fd8098274d9087"},
      {167, "f8000e5712214705bca29a9b97e92aaec7b5fc10dfc9ec38fb59a7b7036dc6b2",
       "c555cad5a6b055ff97c23f1033e929599bce82029d7d1233c6cd4fdcc70c8b23adcfe8c5408d3e9c068af38bb0d55bcf52b714c74f2834491fdc4dff02789098",
       "a84ec629905a8368a05f35e66646a6796d2acbd15db799d1198981a53af36ea5",
       "411e839cb7c92e71360f1e2c0faec00f35a11fbfac1a24480bdfa62426727edb"},
      {168, "8a2bf3422013f913008ccb5c9f59e29d99ffd786ecc352a04d2dd201bdc2a295",
       "52a5ef142645155762cf860bfd0822522e3d7ac25192019af97987aa539ae8928d1270c7f38114cc57e0e66253555aaef9d401d47b7d5434c99c598b386d5789",
       "34ec0181e65e67a403e7bd3e50d7f72a97f33391580f457862d0963d1ea5e051",
       "e2e0891de7e581339795760eb6600e7e690ef7c9338cda1000d650227584a1c1"},
      {169, "e54c20e5cbc72534efae58ba8d81cc4d3fd5e8393a1d039732c6021d23be43f5",
       "d042a7e3c7cd824a5f86e1d9f719ce968f836c7b02b1f5a15cf7a961f6265ba5afba2e7ecf092d407f2b50125c8f718eaf2ee1cec10fdd5384bf95287ce94032",
       "560908994903f55ac3d55604e3509f006e5fb34eb63f442a6424b7e6e8977c0f",
       "8d1efccdfc9bc237c43ed9ede04cebf81e12a7545269b7ad88e0d1626101c7cb"},
      {300, "a02fd7b42435e33b67243a0a02112e26ca420f751d883a45268cf8def880755c",
       "f00cdef49ae52831f916f85890fff9ccc5762be4ab8f4d60024e402a953683a34ac683c958c8106edb33067f0703e103e3c5cd4be1b9ed13ab864e446aad8862",
       "d0e5c8ae5d07c95b6aa9b0626ce0058ac29076b25e93d2639e69949f30ea7d27",
       "30e167233c41ddf2954b3ab6f226ed7a283f0003a971aa6c7ee5dc557223dff0"},
    };
    for (const Answer& answer : ANSWERS)
    {
      const Bytes message = SequenceBytes(answer.messageBytes);
      Assert::IsTrue(OutputOf(KeccakFunction::Sha3With256Bits, message, 32) == BytesFromHex(answer.sha3With256Bits));
      Assert::IsTrue(OutputOf(KeccakFunction::Sha3With512Bits, message, 64) == BytesFromHex(answer.sha3With512Bits));
      Assert::IsTrue(OutputOf(KeccakFunction::Shake128, message, 32) == BytesFromHex(answer.shake128));
      Assert::IsTrue(OutputOf(KeccakFunction::Shake256, message, 32) == BytesFromHex(answer.shake256));
    }
  }

  TEST_METHOD(DividingWhatGoesInOrComesOutChangesNothing)
  {
    const Bytes message = SequenceBytes(300);
    const Bytes whole = OutputOf(KeccakFunction::Shake128, message, 400);
    for (const std::size_t pieceBytes : {1u, 7u, 167u, 168u, 169u})
    {
      Crypto::Keccak sponge(KeccakFunction::Shake128);
      for (std::size_t offset = 0; offset < message.size(); offset += pieceBytes)
      {
        sponge.Add(std::span(message).subspan(offset, std::min(pieceBytes, message.size() - offset)));
      }
      Bytes output(whole.size());
      for (std::size_t offset = 0; offset < output.size(); offset += pieceBytes)
      {
        sponge.Squeeze(std::span(output).subspan(offset, std::min(pieceBytes, output.size() - offset)));
      }
      Assert::IsTrue(output == whole);
    }
  }
};

} // namespace Neuron::CryptoTests
