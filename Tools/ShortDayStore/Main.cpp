// Tools/ShortDayStore/Main.cpp
//
// The object store with a day of three seconds, for the run that shows old versions going on real machines
// (Design/Demonstrator.md, "Old versions, with short days"). It drops what the product's store would drop in 90 days in
// under five minutes, SO IT IS FOR FIXTURE INSTALLATIONS ALONE. The length of a day is in the code: nothing it is started
// with changes it, and the product's store has no such setting (ADR-130). The test package holds it under the store's
// name, so the launcher starts it confined as it starts the store. It is in no installation of NeuronCore.
#include "pch.h"

#include "ObjectStoreCore/ObjectStore.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"
#include "Tools/ShortDayStore/ShortDays.h"

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return static_cast<int>(Neuron::ObjectStoreCore::EXIT_NOT_STARTED);
  }
  [[maybe_unused]] const auto written =
    (*port)->WriteLine("TEST STORE: a day lasts three seconds here. Never start it on an installation you want to keep.");
  Neuron::ObjectStoreCore::ObjectStore store(**port, Neuron::ObjectStoreCore::HELD_BYTES_MAX, Neuron::ObjectStoreCore::RewriteRule{},
                                             Neuron::ObjectStoreCore::HistoryRule{}, Neuron::ShortDayStore::SHORT_DAYS);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, store));
}
