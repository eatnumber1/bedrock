// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/known_bits.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "bedrock/equivalence/term.h"

namespace bedrock {
namespace {

// source: KnownBits, whose numbers are uint64_t.
constexpr int kMost = 64;

KnownBits Lowest(const KnownBits &a, int width) {
  uint64_t all = MostOf(width);
  return {.zeros = a.zeros & all, .ones = a.ones & all, .kept = a.kept & all};
}

// The bits of parts of a number that was made from `old`.
class Finder {
 public:
  explicit Finder(TermRef old) : old_(old) {}

  // NOLINTBEGIN(misc-no-recursion): these go as deep as terms are in terms.
  // Of `term`, whose lowest bit is beside bit `at` of the old number.
  KnownBits Find(TermRef term, int at) {
    if (term->width > kMost) return {};
    uint64_t all = MostOf(term->width);
    if (term == old_) return {.kept = at == 0 ? all : 0};
    if (IsConstant(term)) {
      return {.zeros = ~term->value & all, .ones = term->value};
    }
    if (term->op == Op::kExtract) {
      return Lowest(FromBit(term, static_cast<int>(term->value), at),
                    term->width);
    }
    if (term->op == Op::kShiftRight) return ShiftedDown(term, at);
    if (term->op == Op::kLinear) return ShiftedUp(term, at);
    if (term->op == Op::kConcat) return SideBySide(term, at);
    if (term->op == Op::kZeroExtend) {
      KnownBits bits = Argument(term, 0, at);
      bits.zeros |= all & ~MostOf(term->arguments[0]->width);
      return bits;
    }
    return BitByBit(term, at);
  }

 private:
  KnownBits Argument(TermRef term, size_t i, int at) {
    return Find(term->arguments[i], at);
  }
  // Of what makes each bit of those in its place. Of all else any bit may
  // depend on any other.
  KnownBits BitByBit(TermRef term, int at) {
    if (term->op == Op::kAnd) {
      return BitsOfAnd(Argument(term, 0, at), Argument(term, 1, at));
    }
    if (term->op == Op::kOr) {
      return BitsOfOr(Argument(term, 0, at), Argument(term, 1, at));
    }
    if (term->op == Op::kXor) {
      return BitsOfXor(Argument(term, 0, at), Argument(term, 1, at));
    }
    if (term->op == Op::kChoose) {
      return BitsOfEither(Argument(term, 1, at), Argument(term, 2, at));
    }
    return {};
  }
  // Of the first argument, from bit `first` on.
  KnownBits FromBit(TermRef term, int first, int at) {
    return BitsShiftedDown(Argument(term, 0, at - first), first);
  }
  KnownBits ShiftedDown(TermRef term, int at) {
    TermRef by = term->arguments[1];
    if (!IsConstant(by) || std::cmp_greater_equal(by->value, term->width)) {
      return {};
    }
    int first = static_cast<int>(by->value);
    KnownBits bits = FromBit(term, first, at);
    bits.zeros |= MostOf(term->width) & ~(MostOf(term->width) >> first);
    return bits;
  }
  // A number times a power of two, which is how terms have a shift.
  KnownBits ShiftedUp(TermRef term, int at) {
    if (term->value != 0 || term->arguments.size() != 1 ||
        !std::has_single_bit(term->coefficients[0])) {
      return {};
    }
    int by = std::countr_zero(term->coefficients[0]);
    return Lowest(BitsShiftedUp(Argument(term, 0, at + by), by), term->width);
  }
  KnownBits SideBySide(TermRef term, int at) {
    KnownBits all = {};
    int begin = 0;
    for (TermRef part : term->arguments) {
      KnownBits bits = BitsShiftedUp(Find(part, at + begin), begin);
      // Beside the part nothing is said.
      uint64_t place = MostOf(part->width) << begin;
      all.zeros |= bits.zeros & place;
      all.ones |= bits.ones & place;
      all.kept |= bits.kept & place;
      begin += part->width;
    }
    return all;
  }
  // NOLINTEND(misc-no-recursion)

  TermRef old_;
};

}  // namespace

KnownBits BitsOfAnd(const KnownBits &a, const KnownBits &b) {
  return {.zeros = a.zeros | b.zeros,
          .ones = a.ones & b.ones,
          .kept = (a.kept & b.ones) | (b.kept & a.ones) | (a.kept & b.kept)};
}
KnownBits BitsOfOr(const KnownBits &a, const KnownBits &b) {
  return {.zeros = a.zeros & b.zeros,
          .ones = a.ones | b.ones,
          .kept = (a.kept & b.zeros) | (b.kept & a.zeros) | (a.kept & b.kept)};
}
KnownBits BitsOfXor(const KnownBits &a, const KnownBits &b) {
  return {.zeros = (a.zeros & b.zeros) | (a.ones & b.ones) | (a.kept & b.kept),
          .ones = (a.zeros & b.ones) | (a.ones & b.zeros),
          .kept = (a.kept & b.zeros) | (b.kept & a.zeros)};
}
KnownBits BitsOfEither(const KnownBits &a, const KnownBits &b) {
  return {.zeros = a.zeros & b.zeros,
          .ones = a.ones & b.ones,
          .kept = a.kept & b.kept};
}
KnownBits BitsShiftedUp(const KnownBits &a, int by) {
  uint64_t empty = (uint64_t{1} << by) - 1;
  return {.zeros = (a.zeros << by) | empty,
          .ones = a.ones << by,
          .kept = a.kept << by};
}
KnownBits BitsShiftedDown(const KnownBits &a, int by) {
  return {.zeros = a.zeros >> by, .ones = a.ones >> by, .kept = a.kept >> by};
}

KnownBits KnownBitsOf(TermRef number, TermRef old) {
  return Finder(old).Find(number, 0);
}

}  // namespace bedrock
