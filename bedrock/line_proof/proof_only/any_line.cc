// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// ComputeLine with any tasks that wait and any that run: what each function
// changes and returns, and that it leaves the rest. That a list gives its
// oldest is proven in bedrock/list_proof.
//
// Each claim is of one call. What holds over many calls is only argued here:
// Add puts a task in the list that is as urgent, and nothing changes how urgent
// one is, so the first of a list is as urgent as the list. Start adds what a
// task takes, and Finish takes it away, so running_ is the sum of those that
// run, if the caller gives Finish what the task had.
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "bedrock/compute_line.h"
#include "bedrock/equivalence/object.h"
#include "bedrock/intrusive_list.h"

namespace bedrock {

using Entry = ComputeLine::Entry;
using List = IntrusiveList<Entry, &Entry::links>;
using Lists = std::array<List, kUrgencies>;

// source: the smallest power of two that has all of ComputeLine.
constexpr size_t kAlignment = 128;
// chosen: as a list's objects are, so that two are the same or have no byte in
// common.
constexpr size_t kOfTask = 64;

// NOLINTBEGIN(misc-use-internal-linkage): in an anonymous namespace, what is
// said of these would have no name for the specs.
struct alignas(kOfTask) Task {
  Entry entry;
};
struct alignas(kAlignment) Line {
  ComputeLine line;
};
// NOLINTEND(misc-use-internal-linkage)

namespace {

// What is private. An explicit instantiation may name it.
template <ComputeLimits ComputeLine::*kLimits, Lists ComputeLine::*kWaiting,
          ComputeLimit ComputeLine::*kRunning>
struct OfLine {
  friend const ComputeLimits &LimitsOf(const Line &line) {
    return line.line.*kLimits;
  }
  friend const Lists &WaitingOf(const Line &line) {
    return line.line.*kWaiting;
  }
  friend const ComputeLimit &RunningOf(const Line &line) {
    return line.line.*kRunning;
  }
};
const ComputeLimits &LimitsOf(const Line &line ABSL_ATTRIBUTE_LIFETIME_BOUND);
const Lists &WaitingOf(const Line &line ABSL_ATTRIBUTE_LIFETIME_BOUND);
const ComputeLimit &RunningOf(const Line &line ABSL_ATTRIBUTE_LIFETIME_BOUND);
template struct OfLine<&ComputeLine::limits_, &ComputeLine::waiting_,
                       &ComputeLine::running_>;

using End = Entry *absl_nullable List::*;
template <End kFirst, End kLast>
struct Ends {
  friend Entry *absl_nullable FirstOf(const List &list) { return list.*kFirst; }
  friend Entry *absl_nullable LastOf(const List &list) { return list.*kLast; }
};
Entry *absl_nullable FirstOf(const List &list);
Entry *absl_nullable LastOf(const List &list);
template struct Ends<&List::first_, &List::last_>;

// Both ask for all of them at once, where && and || make a way for each.
bool All(std::same_as<bool> auto... each) {
  return (static_cast<uint32_t>(each) & ...) != 0;
}
bool Any(std::same_as<bool> auto... each) {
  return (static_cast<uint32_t>(each) | ...) != 0;
}

uintptr_t AddressOf(const void *absl_nullable place) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): as a number.
  return reinterpret_cast<uintptr_t>(place);
}

size_t NumberOf(const Entry &entry) {
  return static_cast<size_t>(entry.urgency);
}

// Whether there can be such a task: in no line.
bool IsTask(const Line &line, const Entry *absl_nullable entry) {
  return All(entry != nullptr, AddressOf(entry) % kOfTask == 0,
             AddressOf(entry) / kAlignment != AddressOf(&line) / kAlignment);
}
bool MayBe(const Line &line, const Entry *absl_nullable entry) {
  return Any(entry == nullptr, IsTask(line, entry));
}
bool AreNextTasks(const Line &line, const Entry &entry) {
  return All(MayBe(line, entry.links.previous), MayBe(line, entry.links.next));
}

// Whether its bool is one, as clang relies on.
bool HasBool(const Entry &entry) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): as a byte.
  return *reinterpret_cast<const unsigned char *>(&entry.links.in_list) <= 1;
}

template <Urgency kUrgency>
const List &WaitingLike(const Line &line ABSL_ATTRIBUTE_LIFETIME_BOUND) {
  return std::get<static_cast<size_t>(kUrgency)>(WaitingOf(line));
}

template <Urgency kUrgency>
bool Waits(const Line &line) {
  return FirstOf(WaitingLike<kUrgency>(line)) != nullptr;
}

bool IsEmpty(const Line &line) {
  return !Waits<Urgency::kAwaited>(line) && !Waits<Urgency::kAhead>(line) &&
         !Waits<Urgency::kBackground>(line);
}

// The first of those that wait is as urgent as its list.
template <Urgency kUrgency>
bool HasFirst(const Line &line) {
  const List &list = WaitingLike<kUrgency>(line);
  const Entry *first = FirstOf(list);
  if (!All(MayBe(line, first), MayBe(line, LastOf(list)))) return false;
  if (!All(HasObjectIfAny(first), HasObjectIfAny(LastOf(list)))) return false;
  if (first == nullptr) return true;
  return HasBool(*first) && HasObjectIfAny(first->links.next) &&
         All(first->links.in_list, first->urgency == kUrgency,
             first->links.previous == nullptr, MayBe(line, first->links.next));
}

// Whether that many run, and take that much.
bool Run(const Line &line, size_t tasks, uint64_t bytes) {
  return All(RunningOf(line).tasks == tasks, RunningOf(line).bytes == bytes,
             line.line.running() == tasks);
}

// Whether `next` should start: there is room for it and all that run, or none
// runs.
template <Urgency kUrgency>
bool ShouldStart(const Line &line, const Entry &next) {
  const ComputeLimit &running = RunningOf(line);
  const ComputeLimit &limit =
      std::get<static_cast<size_t>(kUrgency)>(LimitsOf(line));
  uint64_t together = running.bytes + next.bytes;
  bool overflows = together < next.bytes;
  return Any(running.tasks == 0, All(running.tasks < limit.tasks, !overflows,
                                     together <= limit.bytes));
}

// Whether Start does what it should where `kUrgency` is the most urgent that
// waits.
template <Urgency kUrgency>
bool StartTakesFirstOf(Line &line, const Entry &x) {
  bool x_waited = x.links.in_list;
  size_t tasks = RunningOf(line).tasks;
  uint64_t bytes = RunningOf(line).bytes;
  Entry *next = FirstOf(WaitingLike<kUrgency>(line));
  // It is so already. This tells the proof which limit is read.
  next->urgency = kUrgency;
  bool starts = ShouldStart<kUrgency>(line, *next);
  const Entry *started = line.line.Start();
  if (!starts) {
    return All(started == nullptr, Run(line, tasks, bytes),
               x.links.in_list == x_waited);
  }
  return All(started == next, Run(line, tasks + 1, bytes + next->bytes),
             x.links.in_list == All(x_waited, &x != next));
}

template <Urgency kUrgency>
bool AddPutsItLastOf(Line &line, Entry &entry) {
  size_t tasks = RunningOf(line).tasks;
  uint64_t bytes = RunningOf(line).bytes;
  entry.urgency = kUrgency;
  line.line.Add(entry);
  return All(LastOf(WaitingLike<kUrgency>(line)) == &entry, entry.links.in_list,
             Run(line, tasks, bytes));
}

// Whether the list of `kOther` has the same ends once one of `kUrgency` came.
template <Urgency kUrgency, Urgency kOther>
bool AddLeaves(Line &line, Entry &entry) {
  const List &other = WaitingLike<kOther>(line);
  const Entry *first = FirstOf(other);
  const Entry *last = LastOf(other);
  entry.urgency = kUrgency;
  line.line.Add(entry);
  return All(FirstOf(other) == first, LastOf(other) == last);
}

template <Urgency kUrgency>
bool RemoveTakesItFrom(Line &line, Entry &entry) {
  bool waited = entry.links.in_list;
  size_t tasks = RunningOf(line).tasks;
  uint64_t bytes = RunningOf(line).bytes;
  entry.urgency = kUrgency;
  bool removed = line.line.Remove(entry);
  return All(removed == waited, !entry.links.in_list, Run(line, tasks, bytes));
}

// What nothing but the constructor sets, one by one, which costs the solver
// less than a loop.
struct Kept {
  explicit Kept(const Line &line)
      : awaited(LimitOf<Urgency::kAwaited>(line)),
        ahead(LimitOf<Urgency::kAhead>(line)),
        background(LimitOf<Urgency::kBackground>(line)) {}

  bool IsIn(const Line &line) const {
    return All(IsSame(awaited, LimitOf<Urgency::kAwaited>(line)),
               IsSame(ahead, LimitOf<Urgency::kAhead>(line)),
               IsSame(background, LimitOf<Urgency::kBackground>(line)));
  }

  template <Urgency kUrgency>
  static const ComputeLimit &LimitOf(
      const Line &line ABSL_ATTRIBUTE_LIFETIME_BOUND) {
    return std::get<static_cast<size_t>(kUrgency)>(LimitsOf(line));
  }
  static bool IsSame(const ComputeLimit &a, const ComputeLimit &b) {
    return All(a.tasks == b.tasks, a.bytes == b.bytes);
  }

  ComputeLimit awaited;
  ComputeLimit ahead;
  ComputeLimit background;
};

template <Urgency kUrgency>
bool AddKeepsTheRest(Line &line, Entry &entry) {
  Kept kept(line);
  uint64_t bytes = entry.bytes;
  entry.urgency = kUrgency;
  line.line.Add(entry);
  return All(kept.IsIn(line), entry.bytes == bytes, entry.urgency == kUrgency);
}

// Of the limits, what `entry` takes, and the list of `kOther`.
template <Urgency kUrgency, Urgency kOther>
bool RemoveKeepsTheRest(Line &line, Entry &entry) {
  Kept kept(line);
  uint64_t bytes = entry.bytes;
  const List &other = WaitingLike<kOther>(line);
  const Entry *first = FirstOf(other);
  const Entry *last = LastOf(other);
  entry.urgency = kUrgency;
  line.line.Remove(entry);
  return All(kept.IsIn(line), entry.bytes == bytes, entry.urgency == kUrgency,
             FirstOf(other) == first, LastOf(other) == last);
}

template <Urgency kOther>
bool FinishKeepsTheRest(Line &line, uint64_t bytes) {
  Kept kept(line);
  const List &other = WaitingLike<kOther>(line);
  const Entry *first = FirstOf(other);
  const Entry *last = LastOf(other);
  line.line.Finish(bytes);
  return All(kept.IsIn(line), FirstOf(other) == first, LastOf(other) == last);
}

// Where `kUrgency` is the most urgent that waits: also that its list begins
// with the one after `next`, if that started.
template <Urgency kUrgency, Urgency kOther>
bool StartKeepsTheRest(Line &line) {
  Kept kept(line);
  const List &other = WaitingLike<kOther>(line);
  const Entry *first = FirstOf(other);
  const Entry *last = LastOf(other);
  Entry *next = FirstOf(WaitingLike<kUrgency>(line));
  next->urgency = kUrgency;  // as in StartTakesFirstOf
  uint64_t bytes = next->bytes;
  const Entry *after = next->links.next;
  bool started = line.line.Start() != nullptr;
  return All(kept.IsIn(line), FirstOf(other) == first, LastOf(other) == last,
             next->bytes == bytes, next->urgency == kUrgency,
             FirstOf(WaitingLike<kUrgency>(line)) == (started ? after : next));
}

}  // namespace

// The names that any_line.txt has.
extern "C" {
bool IsThere(const Line *absl_nullable line);
bool AwaitedHasFirst(const Line *absl_nonnull line);
bool AheadHasFirst(const Line *absl_nonnull line);
bool BackgroundHasFirst(const Line *absl_nonnull line);
bool EntryIsThere(const Line *absl_nonnull line,
                  const Entry *absl_nullable entry);
bool XIsThere(const Line *absl_nonnull line, const Entry *absl_nullable x);
bool EntryIsNew(const Entry *absl_nonnull entry);
bool LimitsAreThere(const ComputeLimits *absl_nullable limits);
bool ANewLineIsEmpty(const ComputeLimits *absl_nonnull limits);
bool StartTakesAwaited(Line *absl_nonnull line, const Entry *absl_nonnull x);
bool StartTakesAhead(Line *absl_nonnull line, const Entry *absl_nonnull x);
bool StartTakesBackground(Line *absl_nonnull line, const Entry *absl_nonnull x);
bool StartOfNoneTakesNone(Line *absl_nonnull line);
bool AddPutsItLast(Line *absl_nonnull line, Entry *absl_nonnull entry);
bool AddLeavesTheOthers(Line *absl_nonnull line, Entry *absl_nonnull entry,
                        uint32_t is_next);
bool RemoveTakesItBack(Line *absl_nonnull line, Entry *absl_nonnull entry);
bool FinishGivesItsMemoryBack(Line *absl_nonnull line, uint64_t bytes);
bool NoLessUrgentPassesAwaited(Line *absl_nonnull line);
bool NoLessUrgentPassesAhead(Line *absl_nonnull line);
bool StartOfAwaitedKeepsTheRest(Line *absl_nonnull line, uint32_t is_next);
bool StartOfAheadKeepsTheRest(Line *absl_nonnull line, uint32_t is_next);
bool StartOfBackgroundKeepsTheRest(Line *absl_nonnull line, uint32_t is_next);
bool AddKeepsLimitsAndEntry(Line *absl_nonnull line, Entry *absl_nonnull entry);
bool RemoveKeepsLimitsAndOthers(Line *absl_nonnull line,
                                Entry *absl_nonnull entry, uint32_t is_next);
bool FinishKeepsLimitsAndLists(Line *absl_nonnull line, uint64_t bytes,
                               uint32_t which);
}

bool IsThere(const Line *absl_nullable line) {
  return All(line != nullptr, AddressOf(line) % kAlignment == 0) &&
         HasObject(line);
}
bool AwaitedHasFirst(const Line *absl_nonnull line) {
  return HasFirst<Urgency::kAwaited>(*line);
}
bool AheadHasFirst(const Line *absl_nonnull line) {
  return HasFirst<Urgency::kAhead>(*line);
}
bool BackgroundHasFirst(const Line *absl_nonnull line) {
  return HasFirst<Urgency::kBackground>(*line);
}
bool EntryIsThere(const Line *absl_nonnull line,
                  const Entry *absl_nullable entry) {
  return IsTask(*line, entry) && HasBool(*entry) &&
         All(NumberOf(*entry) < kUrgencies, AreNextTasks(*line, *entry)) &&
         All(HasObject(entry), HasObjectIfAny(entry->links.previous),
             HasObjectIfAny(entry->links.next));
}
bool XIsThere(const Line *absl_nonnull line, const Entry *absl_nullable x) {
  return IsTask(*line, x) && HasBool(*x) && HasObject(x);
}
bool EntryIsNew(const Entry *absl_nonnull entry) {
  return !entry->links.in_list;
}

bool LimitsAreThere(const ComputeLimits *absl_nullable limits) {
  return All(limits != nullptr,
             AddressOf(limits) % alignof(ComputeLimits) == 0) &&
         HasObject(limits);
}
bool ANewLineIsEmpty(const ComputeLimits *absl_nonnull limits) {
  Line line = {.line = ComputeLine(*limits)};
  return IsEmpty(line) && Run(line, 0, 0);
}

// One for each list, as the solver is faster when it does them side by side.
bool StartTakesAwaited(Line *absl_nonnull line, const Entry *absl_nonnull x) {
  if (Waits<Urgency::kAwaited>(*line)) {
    return StartTakesFirstOf<Urgency::kAwaited>(*line, *x);
  }
  return true;
}
bool StartTakesAhead(Line *absl_nonnull line, const Entry *absl_nonnull x) {
  if (!Waits<Urgency::kAwaited>(*line) && Waits<Urgency::kAhead>(*line)) {
    return StartTakesFirstOf<Urgency::kAhead>(*line, *x);
  }
  return true;
}
bool StartTakesBackground(Line *absl_nonnull line,
                          const Entry *absl_nonnull x) {
  if (!Waits<Urgency::kAwaited>(*line) && !Waits<Urgency::kAhead>(*line) &&
      Waits<Urgency::kBackground>(*line)) {
    return StartTakesFirstOf<Urgency::kBackground>(*line, *x);
  }
  return true;
}
bool StartOfNoneTakesNone(Line *absl_nonnull line) {
  if (!IsEmpty(*line)) return true;
  size_t tasks = RunningOf(*line).tasks;
  uint64_t bytes = RunningOf(*line).bytes;
  return line->line.Start() == nullptr && Run(*line, tasks, bytes);
}

bool AddPutsItLast(Line *absl_nonnull line, Entry *absl_nonnull entry) {
  switch (entry->urgency) {
    case Urgency::kAwaited:
      return AddPutsItLastOf<Urgency::kAwaited>(*line, *entry);
    case Urgency::kAhead:
      return AddPutsItLastOf<Urgency::kAhead>(*line, *entry);
    case Urgency::kBackground:
      return AddPutsItLastOf<Urgency::kBackground>(*line, *entry);
  }
}

bool AddLeavesTheOthers(Line *absl_nonnull line, Entry *absl_nonnull entry,
                        uint32_t is_next) {
  using enum Urgency;
  switch (entry->urgency) {
    case kAwaited:
      return is_next != 0 ? AddLeaves<kAwaited, kAhead>(*line, *entry)
                          : AddLeaves<kAwaited, kBackground>(*line, *entry);
    case kAhead:
      return is_next != 0 ? AddLeaves<kAhead, kBackground>(*line, *entry)
                          : AddLeaves<kAhead, kAwaited>(*line, *entry);
    case kBackground:
      return is_next != 0 ? AddLeaves<kBackground, kAwaited>(*line, *entry)
                          : AddLeaves<kBackground, kAhead>(*line, *entry);
  }
}

bool RemoveTakesItBack(Line *absl_nonnull line, Entry *absl_nonnull entry) {
  switch (entry->urgency) {
    case Urgency::kAwaited:
      return RemoveTakesItFrom<Urgency::kAwaited>(*line, *entry);
    case Urgency::kAhead:
      return RemoveTakesItFrom<Urgency::kAhead>(*line, *entry);
    case Urgency::kBackground:
      return RemoveTakesItFrom<Urgency::kBackground>(*line, *entry);
  }
}

bool FinishGivesItsMemoryBack(Line *absl_nonnull line, uint64_t bytes) {
  size_t tasks = RunningOf(*line).tasks;
  uint64_t before = RunningOf(*line).bytes;
  line->line.Finish(bytes);
  return Run(*line, tasks - 1, before - bytes);
}

// StartTakesAwaited and StartTakesAhead say this too, but a Start that goes on
// to the less urgent is one of which the solver says nothing there.
bool NoLessUrgentPassesAwaited(Line *absl_nonnull line) {
  if (!Waits<Urgency::kAwaited>(*line)) return true;
  const Entry &next = *FirstOf(WaitingLike<Urgency::kAwaited>(*line));
  if (ShouldStart<Urgency::kAwaited>(*line, next)) return true;
  return line->line.Start() == nullptr;
}
bool NoLessUrgentPassesAhead(Line *absl_nonnull line) {
  if (Waits<Urgency::kAwaited>(*line)) return true;
  if (!Waits<Urgency::kAhead>(*line)) return true;
  const Entry &next = *FirstOf(WaitingLike<Urgency::kAhead>(*line));
  if (ShouldStart<Urgency::kAhead>(*line, next)) return true;
  return line->line.Start() == nullptr;
}

bool StartOfAwaitedKeepsTheRest(Line *absl_nonnull line, uint32_t is_next) {
  using enum Urgency;
  if (!Waits<kAwaited>(*line)) return true;
  return is_next != 0 ? StartKeepsTheRest<kAwaited, kAhead>(*line)
                      : StartKeepsTheRest<kAwaited, kBackground>(*line);
}
bool StartOfAheadKeepsTheRest(Line *absl_nonnull line, uint32_t is_next) {
  using enum Urgency;
  if (Waits<kAwaited>(*line) || !Waits<kAhead>(*line)) return true;
  return is_next != 0 ? StartKeepsTheRest<kAhead, kBackground>(*line)
                      : StartKeepsTheRest<kAhead, kAwaited>(*line);
}
bool StartOfBackgroundKeepsTheRest(Line *absl_nonnull line, uint32_t is_next) {
  using enum Urgency;
  if (Waits<kAwaited>(*line) || Waits<kAhead>(*line)) return true;
  if (!Waits<kBackground>(*line)) return true;
  return is_next != 0 ? StartKeepsTheRest<kBackground, kAwaited>(*line)
                      : StartKeepsTheRest<kBackground, kAhead>(*line);
}

bool AddKeepsLimitsAndEntry(Line *absl_nonnull line,
                            Entry *absl_nonnull entry) {
  switch (entry->urgency) {
    case Urgency::kAwaited:
      return AddKeepsTheRest<Urgency::kAwaited>(*line, *entry);
    case Urgency::kAhead:
      return AddKeepsTheRest<Urgency::kAhead>(*line, *entry);
    case Urgency::kBackground:
      return AddKeepsTheRest<Urgency::kBackground>(*line, *entry);
  }
}

bool RemoveKeepsLimitsAndOthers(Line *absl_nonnull line,
                                Entry *absl_nonnull entry, uint32_t is_next) {
  using enum Urgency;
  switch (entry->urgency) {
    case kAwaited:
      return is_next != 0
                 ? RemoveKeepsTheRest<kAwaited, kAhead>(*line, *entry)
                 : RemoveKeepsTheRest<kAwaited, kBackground>(*line, *entry);
    case kAhead:
      return is_next != 0
                 ? RemoveKeepsTheRest<kAhead, kBackground>(*line, *entry)
                 : RemoveKeepsTheRest<kAhead, kAwaited>(*line, *entry);
    case kBackground:
      return is_next != 0
                 ? RemoveKeepsTheRest<kBackground, kAwaited>(*line, *entry)
                 : RemoveKeepsTheRest<kBackground, kAhead>(*line, *entry);
  }
}

bool FinishKeepsLimitsAndLists(Line *absl_nonnull line, uint64_t bytes,
                               uint32_t which) {
  using enum Urgency;
  if (which == 0) return FinishKeepsTheRest<kAwaited>(*line, bytes);
  if (which == 1) return FinishKeepsTheRest<kAhead>(*line, bytes);
  return FinishKeepsTheRest<kBackground>(*line, bytes);
}

}  // namespace bedrock
