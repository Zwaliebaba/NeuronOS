// Nc/Nc.h
//
// What NeuronCore adds to C, for every interface (Design/Components.md, "Writing an interface"). For ncc each marker
// is an attribute (Design/Compiler.md, "What the compiler knows beyond a header"); for any other compiler it is
// nothing, so the same header compiles under a reference compiler.
#pragma once

#include <stdint.h>

#ifdef __NCC__
#   define NC_INTERFACE(kind) [[nc::interface(kind)]]
#   define NC_FUSED fused
#   define NC_SPLITTABLE splittable
#   define NC_STATES(type) [[nc::states(type)]]
#   define NC_READ [[nc::read]]
#   define NC_WRITE [[nc::write]]
#   define NC_PROTOCOL(from, done, none) [[nc::protocol(from, done, none)]]
#   define NC_COUNT(countName) [[nc::count(countName)]]
#   define NC_ROOM(roomName, outCountName) [[nc::room(roomName, outCountName)]]
#   define NC_LEND [[nc::lend]]
#   define NC_GIVE [[nc::give]]
#   define NC_BUILTIN [[nc::builtin]]
#   define NC_IMPORT(type) __nc_import(type)
#   define NC_RETRY(call) __nc_retry(call)
#   define NC_LOOK_UP(call) __nc_look_up(call)
#else
#   define NC_INTERFACE(kind)
#   define NC_FUSED
#   define NC_SPLITTABLE
#   define NC_STATES(type)
#   define NC_READ
#   define NC_WRITE
#   define NC_PROTOCOL(from, done, none)
#   define NC_COUNT(countName)
#   define NC_ROOM(roomName, outCountName)
#   define NC_LEND
#   define NC_GIVE
#   define NC_BUILTIN
#endif

/// The fixed outcomes of a call, in the order of Design/Failure.md.
typedef enum NcOutcome : uint32_t
{
  NcOutcomeDone = 1,
  NcOutcomeNotYetSynced = 2,
  NcOutcomeNotConfirmed = 3,
  NcOutcomeWaitingForApproval = 4,
  NcOutcomeNotAvailableOffline = 5,
  NcOutcomeNotCommitted = 6,
  NcOutcomeConflict = 7,
  NcOutcomeBusy = 8,
  NcOutcomeUnreachable = 9,
  NcOutcomeRejected = 10,
  NcOutcomeUnsupportedVersion = 11,
  NcOutcomeNotTrusted = 12,
  NcOutcomeTimedOut = 13,
  NcOutcomeNeedsChecking = 14
} NcOutcome;

/// What every operation returns: 8 bytes, the outcome in the low half.
typedef struct [[nodiscard]] NcResult
{
  NcOutcome outcome;
  uint32_t detail;
} NcResult;

/// The details NeuronCore gives itself. An interface's own begin at NC_DETAIL_FIRST.
typedef enum NcDetail : uint32_t
{
  NcDetailNone = 0,
  NcDetailNoSuchHandle = 1,
  NcDetailWrongInterface = 2,
  NcDetailClosed = 3,
  NcDetailOutOfOrder = 4,
  NcDetailUnresolved = 5,
  NcDetailNothingToRetry = 6,
  NcDetailRetryDiffers = 7,
  NcDetailBadValue = 8,
  NcDetailTooLarge = 9,
  NcDetailResultTooLarge = 10,
  NcDetailCapabilityInvalid = 11,
  NcDetailCapabilityExpired = 12,
  NcDetailCapabilityRevoked = 13,
  NcDetailFaulted = 14,
  NcDetailNotPublished = 15,
  NcDetailLinkMismatch = 16,
  NcDetailNeverHappened = 17,
  NcDetailStillUnknown = 18,
  NcDetailRetryAllowed = 19,
  NcDetailRestsOnItsWord = 20
} NcDetail;

constexpr uint32_t NC_DETAIL_FIRST = 256;

/// As a next state: the handle is closed.
constexpr uint32_t NC_STATE_CLOSED = 255;
