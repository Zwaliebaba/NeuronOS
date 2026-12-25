// Platform/SecurityKey.cpp
#include "pch.h"

#include "Platform/SecurityKey.h"

#include <algorithm>

namespace Neuron::Platform
{

namespace
{

[[nodiscard]] bool IsPrintable(std::string_view _text) noexcept
{
  return !_text.empty() && _text.size() <= SECURITY_KEY_TEXT_BYTES_MAX &&
         std::ranges::all_of(_text, [](char _character) { return _character >= ' ' && _character <= '~'; });
}

} // namespace

bool IsSecurityKeyQuestion(const SecurityKeyQuestion& _question) noexcept
{
  const bool isSigning = _question.task == SecurityKeyTask::Sign;
  const bool isMaking = _question.task == SecurityKeyTask::MakeCredential;
  if (!isSigning && !isMaking && _question.task != SecurityKeyTask::GiveSecret)
    return false;
  return IsPrintable(_question.name) && IsPrintable(_question.title) && !_question.clientData.empty() &&
         _question.clientData.size() <= SECURITY_KEY_CLIENT_DATA_BYTES_MAX &&
         (isMaking || !_question.credentials.empty() || (isSigning && _question.isPinRequired)) &&
         (isMaking || !_question.isDiscoverable) && _question.credentials.size() <= SECURITY_KEY_CREDENTIAL_COUNT_MAX &&
         std::ranges::all_of(_question.credentials,
                             [](std::span<const std::uint8_t> _id) { return !_id.empty() && _id.size() <= SECURITY_KEY_ID_BYTES_MAX; }) &&
         _question.number.size() == (isSigning ? 0 : SECURITY_KEY_NUMBER_BYTES) && (isSigning || _question.isPinRequired);
}

SecurityKeyOutcome JudgeSecurityKey(SecurityKeyTask _task, bool _isDiscoverable, const SecurityKeySaid& _said) noexcept
{
  if (_said.way != SecurityKeyWay::Usb && _said.way != SecurityKeyWay::Nfc)
    return SecurityKeyOutcome::NotASecurityKey;
  const auto fits = [](std::span<const std::uint8_t> _part, std::size_t _bytesMax) { return !_part.empty() && _part.size() <= _bytesMax; };
  if (!fits(_said.authenticatorData, SECURITY_KEY_DATA_BYTES_MAX))
    return SecurityKeyOutcome::Refused;
  const bool isWhole = _task == SecurityKeyTask::MakeCredential
                         ? (_isDiscoverable ? _said.isDiscoverable : _said.canGiveSecrets) && _said.credential.empty() &&
                             _said.signature.empty() && _said.secret.empty()
                         : fits(_said.credential, SECURITY_KEY_ID_BYTES_MAX) && fits(_said.signature, SECURITY_KEY_SIGNATURE_BYTES_MAX) &&
                             _said.secret.size() == (_task == SecurityKeyTask::GiveSecret ? SECURITY_KEY_NUMBER_BYTES : 0);
  return isWhole ? SecurityKeyOutcome::Answered : SecurityKeyOutcome::Refused;
}

} // namespace Neuron::Platform
