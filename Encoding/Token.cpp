// Encoding/Token.cpp
#include "pch.h"
#include "Encoding/Token.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<PrincipalKind>
{
  static constexpr PrincipalKind VALUE = PrincipalKind::ActiveObject;
};

template <> struct LastNumber<TargetKind>
{
  static constexpr TargetKind VALUE = TargetKind::Component;
};

namespace
{

/// Kinds in order, and each once but for the revokers, which are in the order of their names.
[[nodiscard]] bool ComesAfter(const Caveat& _caveat, const Caveat& _previous) noexcept
{
  if (_caveat.index() != _previous.index())
  {
    return _caveat.index() > _previous.index();
  }
  const auto* revoker = std::get_if<RevokerCaveat>(&_caveat);
  const auto* previousRevoker = std::get_if<RevokerCaveat>(&_previous);
  return revoker != nullptr && previousRevoker != nullptr && previousRevoker->revoker < revoker->revoker;
}

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Principal>& _principal) noexcept
{
  _archive.Enumerated(_principal.kind);
  DescribeName(_archive, _principal.name);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TokenTarget>& _target) noexcept
{
  _archive.Enumerated(_target.kind);
  DescribeName(_archive, _target.name);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RevokerCaveat>& _caveat) noexcept
{
  DescribeName(_archive, _caveat.revoker);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BudgetCaveat>& _caveat) noexcept
{
  _archive.U64(_caveat.costMicrocentsMax);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Token>& _token) noexcept
{
  Describe(_archive, _token.issuer);
  Describe(_archive, _token.signer);
  DescribeLogPosition(_archive, _token.position);
  const bool isIssuerDevice = _token.issuer.kind == PrincipalKind::Device;
  _archive.Require(!isIssuerDevice || _token.issuer.name == _token.signer.device, EncodingFault::Contradiction);

  _archive.Optional(_token.authority,
                    [&_archive, &_token](auto& _authority)
                    {
                      Describe(_archive, _authority);
                      const bool isIssuerHosted = _token.issuer.kind == PrincipalKind::ActiveObject;
                      _archive.Require(_authority.hostingDecision.has_value() == isIssuerHosted, EncodingFault::Contradiction);
                    });
  // Only a device has authority that nobody delegated to it.
  _archive.Require(isIssuerDevice || _token.authority.has_value(), EncodingFault::Contradiction);

  Describe(_archive, _token.holder);
  Describe(_archive, _token.target);
  _archive.U32(_token.rights);
  _archive.Require(_token.rights != 0 && (_token.rights & ~RIGHTS_ALL) == 0, EncodingFault::UnknownNumber);

  std::optional<Caveat> previous;
  _archive.List(_token.caveats, 0, CAVEATS_MAX,
                [&_archive, &previous](auto& _caveat)
                {
                  DescribeChoice(_archive, _caveat);
                  _archive.Require(!previous || ComesAfter(_caveat, *previous), EncodingFault::NotInOrder);
                  previous = _caveat;
                });
  DescribeLifetime(_archive, _token.issuedAtNanoseconds, _token.expiresAtNanoseconds);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteToken(const Token& _token) noexcept
{
  return WriteRecord(_token, TOKEN_VERSION, TOKEN_BYTES_MAX);
}

std::expected<Token, EncodingFault> ReadToken(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<Token>(_bytes, TOKEN_VERSION, TOKEN_BYTES_MAX);
}

} // namespace Neuron::Encoding
