// RuntimeServiceCore/AppVersions.cpp
#include "pch.h"
#include "RuntimeServiceCore/AppVersions.h"

#include <algorithm>
#include <cstdint>

namespace Neuron::RuntimeServiceCore
{

namespace
{

constexpr std::size_t WORD_BITS = 64;

/// For each version, one bit for every one that came before it. What a version follows is followed through those that
/// count for nothing.
class Ancestry
{
public:
  explicit Ancestry(std::span<const AppVersion> _versions) noexcept
    : m_before(_versions.size(), std::vector<std::uint64_t>((_versions.size() + WORD_BITS - 1) / WORD_BITS, 0))
  {
    for (std::size_t index = 0; index < _versions.size(); ++index)
    {
      std::vector<std::uint64_t>& before = m_before[index];
      for (const std::size_t followed : _versions[index].follows)
      {
        before[followed / WORD_BITS] |= std::uint64_t{1} << (followed % WORD_BITS);
        for (std::size_t word = 0; word < before.size(); ++word)
        {
          before[word] |= m_before[followed][word];
        }
      }
    }
  }

  [[nodiscard]] bool IsBefore(std::size_t _earlier, std::size_t _later) const noexcept
  {
    return ((m_before[_later][_earlier / WORD_BITS] >> (_earlier % WORD_BITS)) & 1u) != 0;
  }

private:
  std::vector<std::vector<std::uint64_t>> m_before;
};

[[nodiscard]] std::vector<std::size_t> AdmittedOf(std::span<const AppVersion> _versions) noexcept
{
  std::vector<std::size_t> admitted;
  for (std::size_t index = 0; index < _versions.size(); ++index)
  {
    if (_versions[index].isAdmitted)
    {
      admitted.push_back(index);
    }
  }
  return admitted;
}

} // namespace

std::vector<std::size_t> VersionsInLine(std::span<const AppVersion> _versions) noexcept
{
  const Ancestry ancestry(_versions);
  const std::vector<std::size_t> admitted = AdmittedOf(_versions);
  std::vector<std::size_t> line;
  for (const std::size_t index : admitted)
  {
    if (std::ranges::all_of(admitted, [&ancestry, index](std::size_t _other)
                            { return _other == index || ancestry.IsBefore(_other, index) || ancestry.IsBefore(index, _other); }))
    {
      line.push_back(index);
    }
  }
  return line;
}

std::vector<Crypto::Hash256> WhatToFollow(const Crypto::Hash256& _app, std::span<const AppVersion> _versions) noexcept
{
  const Ancestry ancestry(_versions);
  const std::vector<std::size_t> admitted = AdmittedOf(_versions);
  std::vector<Crypto::Hash256> followed;
  for (const std::size_t index : admitted)
  {
    if (std::ranges::none_of(admitted, [&ancestry, index](std::size_t _other) { return ancestry.IsBefore(index, _other); }))
    {
      followed.push_back(_versions[index].change);
    }
  }
  if (followed.empty())
  {
    followed.push_back(_app);
  }
  std::ranges::sort(followed);
  return followed;
}

} // namespace Neuron::RuntimeServiceCore
