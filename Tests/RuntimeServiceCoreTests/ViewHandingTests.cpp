// Tests/RuntimeServiceCoreTests/ViewHandingTests.cpp
//
// What the view of an app is handed in a task, and what has to be made or chosen first (ADR-128).
#include "pch.h"

#include "CppUnitTest.h"

#include "RuntimeServiceCore/ViewHanding.h"
#include "Tests/RuntimeServiceCoreTests/World.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using RuntimeServiceCore::ViewChoices;
using RuntimeServiceCore::ViewObject;

/// What there is, or a test that fails.
template <class Result> [[nodiscard]] auto Held(Result _result)
{
  if (!_result.has_value())
  {
    Assert::Fail(L"there is nothing here");
  }
  return *std::move(_result);
}

[[nodiscard]] ViewObject ObjectOf(std::uint8_t _number, const Crypto::Hash256& _app, std::uint8_t _component)
{
  return {.object = NameOf(40, _number),
          .binding = {.app = _app, .component = ComponentName(_component), .exportedInterface = TALLY_INTERFACE}};
}

[[nodiscard]] Encoding::AppManifest Made(const std::vector<std::vector<std::uint8_t>>& _files)
{
  return MakeApp(_files).manifest;
}

const Crypto::Hash256 OTHER_APP = NameOf(41, 1);

} // namespace

TEST_CLASS(ViewHandingTests)
{
public:
  TEST_METHOD(AnAppHasAViewWhereExactlyOneComponentShowsSomething)
  {
    const auto interfaces = TestInterfaces();
    Assert::IsFalse(ViewOf(Made({{TALLY_COMPONENT}, {CALLER_COMPONENT}}), interfaces).has_value());
    const Encoding::AppManifest one = Made({{TALLY_COMPONENT}, {VIEW_COMPONENT}});
    const std::uint32_t view = Held(ViewOf(one, interfaces));
    Assert::IsTrue(one.components[view].builds[0].component == ComponentName(VIEW_COMPONENT));
    Encoding::AppManifest two = one;
    two.components.push_back(two.components[view]);
    Assert::IsFalse(ViewOf(two, interfaces).has_value(), L"nobody can say which of two is meant");
  }

  TEST_METHOD(AnObjectOfItsOwnIsTakenAndOneOfSeveralIsChosen)
  {
    const auto interfaces = TestInterfaces();
    const Encoding::AppManifest manifest = Made({{TALLY_COMPONENT}, {VIEW_COMPONENT}});
    const ViewObject first = ObjectOf(1, APP, TALLY_COMPONENT);
    const ViewObject second = ObjectOf(2, APP, TALLY_COMPONENT);
    const std::vector<ViewObject> strangers{ObjectOf(3, OTHER_APP, TALLY_COMPONENT), ObjectOf(4, APP, WRONG_COMPONENT)};

    const auto none = Held(PlanView(manifest, APP, strangers, {{TALLY_INTERFACE, strangers[0].object}}, interfaces));
    Assert::IsTrue(none.isFit && none.needs.size() == 1 && none.needs[0].fitting.empty() && !none.needs[0].object);
    Assert::IsFalse(ImportsOfView(manifest, none, interfaces).has_value(), L"it was handed something that it does not lead to");

    const auto alone = Held(PlanView(manifest, APP, std::vector{first}, {}, interfaces));
    Assert::IsTrue(alone.needs[0].object == first.object);
    const auto imports = Held(ImportsOfView(manifest, alone, interfaces));
    Assert::AreEqual(std::size_t{1}, imports.size());
    const auto* const handed = std::get_if<Encoding::ActiveObjectImport>(&imports[0]);
    Assert::IsTrue(handed != nullptr && handed->capability.object == first.object && handed->interfaceHash == TALLY_INTERFACE);

    const std::vector both{second, first};
    Assert::IsFalse(Held(PlanView(manifest, APP, both, {}, interfaces)).needs[0].object.has_value(), L"one of two was taken unasked");
    Assert::IsTrue(Held(PlanView(manifest, APP, both, {{TALLY_INTERFACE, second.object}}, interfaces)).needs[0].object == second.object);
    Assert::IsFalse(Held(PlanView(manifest, APP, both, {{TALLY_INTERFACE, NameOf(40, 9)}}, interfaces)).needs[0].object.has_value(),
                    L"what was chosen is no longer there");
  }

  TEST_METHOD(AnotherAppsObjectIsNeverTakenUnasked)
  {
    const auto interfaces = TestInterfaces();
    const Encoding::AppManifest manifest = Made({{VIEW_COMPONENT}});
    const std::vector objects{ObjectOf(1, OTHER_APP, TALLY_COMPONENT)};
    const auto unasked = Held(PlanView(manifest, APP, objects, {}, interfaces));
    Assert::IsTrue(unasked.needs.size() == 1 && !unasked.needs[0].exporter && unasked.needs[0].fitting.size() == 1);
    Assert::IsFalse(unasked.needs[0].object.has_value());
    const auto asked = Held(PlanView(manifest, APP, objects, {{TALLY_INTERFACE, objects[0].object}}, interfaces));
    Assert::IsTrue(asked.needs[0].object == objects[0].object);
  }

  TEST_METHOD(AnObjectIsMadeOnlyWhereItsComponentCallsNoOther)
  {
    const auto interfaces = TestInterfaces();
    const Encoding::AppManifest manifest = Made({{VAULT_COMPONENT}, {TALLY_COMPONENT}, {VIEW_COMPONENT}});
    const Crypto::Hash256 task = NameOf(30, 1);
    for (std::uint32_t index = 0; index < manifest.components.size(); ++index)
    {
      const std::uint8_t name = manifest.components[index].builds[0].component == ComponentName(VAULT_COMPONENT) ? VAULT_COMPONENT : 0;
      const auto made = ObjectFor(manifest, APP, index, VAULT_INTERFACE, task, EDGE, interfaces);
      Assert::AreEqual(name == VAULT_COMPONENT, made.has_value());
      if (name == VAULT_COMPONENT)
      {
        const Encoding::CreateObject creation = Held(made);
        const auto* const mode = std::get_if<Encoding::DecidedByOneDevice>(&creation.mode);
        Assert::IsTrue(mode != nullptr && mode->device == EDGE && creation.owningTask == task && creation.binding.has_value());
        // A value is written whole each time, and its creation says so, in a way that every reader takes (ADR-130).
        Assert::IsTrue(creation.isEachVersionWhole && Encoding::MayEachVersionBeWhole(creation));
      }
    }
  }

  TEST_METHOD(AnObjectWithLargeContentIsDecidedByThisDevice)
  {
    const auto interfaces = TestInterfaces();
    Encoding::AppManifest manifest = Made({{VAULT_COMPONENT}});
    std::erase_if(manifest.components[0].interfaces,
                  [&interfaces](const PCode::InterfaceShape& _shape) { return _shape.hash == interfaces.value; });
    Assert::AreEqual(std::size_t{2}, manifest.components[0].interfaces.size(), L"what is left is its content and its own");
    const Encoding::CreateObject creation = Held(ObjectFor(manifest, APP, 0, VAULT_INTERFACE, NameOf(30, 1), EDGE, interfaces));
    const auto* const mode = std::get_if<Encoding::DecidedByOneDevice>(&creation.mode);
    Assert::IsTrue(mode != nullptr && mode->device == EDGE);
    Assert::IsTrue(creation.isEachVersionWhole && Encoding::MayEachVersionBeWhole(creation));
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
