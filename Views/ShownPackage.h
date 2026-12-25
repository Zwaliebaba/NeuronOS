// Views/ShownPackage.h
//
// What there is to show of an app that somebody brings in (ADR-142): how the door stands, and once a package is here,
// all that the question before publishing it may say. Every word of it comes from the bytes that would be published, or
// from what this device knows of the apps you have. What `Intake` said is in none of it.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/AppManifest.h"
#include "PCode/InterfaceEncoding.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Neuron::Views
{

enum class PackageStep : std::uint8_t
{
  Shut,
  Opening,
  Open,
  Reading, // a package is on its way in, or is held against what you have
  Arrived, // it waits for you
  Publishing,
  Published
};

/// Why the door is shut without a package.
enum class PackageEnd : std::uint8_t
{
  None, // it was not opened yet, or you shut it
  // ── No door ──
  NotHere, // only a home device that you sit at has one
  TooSoon, // after the one before
  NameTaken,
  NotStarted,
  // ── Nothing came ──
  NobodyCame,
  NothingWhole, // a program used the door and brought no whole package
  // ── What was wrong with what came ──
  TooLarge,
  NotAPackage,
  ForLaterVersion,
  WrongSignature,
  WrongComponent,
  WrongLinks,
  AsksTooMuch,
  AlreadyNewest, // you have it
  // ── After it came ──
  Broken,           // Intake said something else than there is: a fault of ours, or an attack
  ComponentRefused, // an instance did, after your yes: the same
  NotInStore,       // a version that was to be published again can't be read here
  Expired
};

/// Another kind of thing that an app can call. `shape` is in the role in which the app has it.
struct PackageImport
{
  PCode::InterfaceShape shape;
  bool isNeuronCores = false; // else it leads to an object that you choose later
  bool isNew = false;         // no version that this one follows asked for it

  bool operator==(const PackageImport&) const = default;
};

/// A version of an app that you have.
struct PackageVersion
{
  Crypto::Hash256 change{};
  Crypto::Hash256 number{}; // of its manifest
  std::string name;
  std::uint64_t version = 0; // the maker's count

  bool operator==(const PackageVersion&) const = default;
};

/// An app that you have.
struct PackageApp
{
  Crypto::Hash256 app{};
  std::string name;
  std::optional<Encoding::AppPublisher> publisher;
  std::uint64_t version = 0;

  bool operator==(const PackageApp&) const = default;
};

/// The names that the versions of an app you have call themselves by.
struct PackageAppNames
{
  Crypto::Hash256 app{};
  std::vector<std::string> names;

  bool operator==(const PackageAppNames&) const = default;
};

/// An object made for the app, in which the code of the new version will run.
struct PackageObject
{
  Crypto::Hash256 object{};
  Crypto::Hash256 task{};
  bool isTaskSensitive = true;
  bool mayRunOnNode = false;
  bool isRead = true; // else nothing is known here of what it was made for, and it may be this app

  bool operator==(const PackageObject&) const = default;
};

/// What the question says. Your yes is to exactly this: where any of it is something else by then, you are asked again.
struct PackageFacts
{
  Crypto::Hash256 number{}; // of the manifest, which HandIn printed too
  Encoding::AppManifest manifest;
  Crypto::Hash256 task{}; // in which a new app is made
  bool isFromStore = false;
  /// The app that it is a version of, and none for a new one.
  std::optional<Crypto::Hash256> app;
  std::vector<Crypto::Hash256> follows; // the changes, in ascending order
  std::vector<PackageVersion> before;   // the versions they made
  bool isLowerThanYours = false;        // by the maker's count
  /// A publisher is known by the versions that are by their app's maker. Any device of yours can write one that is not.
  bool isPublisherKnown = false;
  std::vector<Encoding::AppPublisher> knownPublishers;
  std::vector<PackageAppNames> knownApps; // all that you have, so that one with a name like another's is told from it
  /// The apps that it may be a version of. Where nobody signed it, it is one of them only when you pick that.
  std::vector<PackageApp> candidates;
  /// Those that have its mark and are by somebody else, or by nobody. It is no version of them.
  std::vector<PackageApp> bearsMarkOf;
  std::vector<PackageImport> imports;
  std::vector<PackageObject> objects;
  std::size_t unreadAppCount = 0; // apps of yours that can't be read here now, so it may be a version of one

  bool operator==(const PackageFacts&) const = default;
};

struct PackageTrouble
{
  std::uint32_t outcome = 0; // a PCode::Outcome
  std::uint32_t detail = 0;

  bool operator==(const PackageTrouble&) const = default;
};

/// What an interface that NeuronCore stands behind is for, so that a question can say it.
enum class InterfaceUse : std::uint8_t
{
  Console = 1,
  Counter,
  Value,
  Keeper,
  Watch,
  View
};
struct KnownInterface
{
  Crypto::Hash256 hash{};
  InterfaceUse use = InterfaceUse::Console;

  bool operator==(const KnownInterface&) const = default;
};

/// One of the versions of an app you have that matter: those the next one follows, and the one before.
struct ShownAppVersion
{
  Crypto::Hash256 change{};
  Crypto::Hash256 number{}; // of its manifest
  std::string name;         // the maker's word, as the rest
  std::optional<Encoding::AppPublisher> publisher;
  std::uint64_t version = 0;
  bool isNewest = false;              // the next one follows it. Two of these were published apart
  bool isByMaker = false;             // by the hand that made the app, so it can be published once more
  std::vector<PackageImport> imports; // new where another of the newest ones doesn't ask for it

  bool operator==(const ShownAppVersion&) const = default;
};

struct ShownApp
{
  Crypto::Hash256 app{};
  std::vector<ShownAppVersion> versions;
  bool isByStranger = false; // the version that counts is not by the maker of the app, so nothing of it is opened

  bool operator==(const ShownApp&) const = default;
};

/// An object that a view can be handed, and the app that it is of.
struct ShownFit
{
  Crypto::Hash256 object{};
  Crypto::Hash256 app{};

  bool operator==(const ShownFit&) const = default;
};

/// A kind of object that the view of an app asks for (ADR-128).
struct ShownViewNeed
{
  PCode::InterfaceShape shape;
  bool isOwn = false;                    // of the same app, else another's
  bool canBeMade = false;                // here, by a press
  bool isBeingMade = false;              // since a press here
  std::vector<ShownFit> fitting;         // the objects of the task that it can have
  std::optional<Crypto::Hash256> object; // the one it gets

  bool operator==(const ShownViewNeed&) const = default;
};

/// An app of a task that has something to show there.
struct ShownView
{
  Crypto::Hash256 app{};
  bool isFit = true; // else it asks for what no view can have
  std::vector<ShownViewNeed> needs;

  bool operator==(const ShownView&) const = default;
};

struct ShownPackage
{
  Crypto::Hash256 task{};
  PackageStep step = PackageStep::Shut;
  PackageEnd end = PackageEnd::None;
  std::optional<PackageFacts> facts;     // from Arrived on
  bool isAskedAgain = false;             // something the question said is no longer so
  std::optional<PackageTrouble> trouble; // why publishing it did not work the last time

  bool operator==(const ShownPackage&) const = default;
};

} // namespace Neuron::Views
