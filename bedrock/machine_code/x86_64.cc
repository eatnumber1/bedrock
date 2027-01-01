// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/machine_code/x86_64.h"

#include <sys/syscall.h>
// include-cleaner looks for the SIG* macros in <signal.h>, not <csignal>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros' header
#include <signal.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"

namespace bedrock {
namespace {

// The numbers below are those of AMD64 Architecture Programmer's Manual, volume
// 3: chapter 1 has the parts of an instruction, appendix A the opcodes.

// The bits of an operand of 8 bytes, and of a byte.
constexpr uint32_t kWordBits = 2 * kHalfBits;
constexpr uint32_t kByteBits = kWordBits / kWordBytes;
constexpr int kWordBitsLog2 = std::countr_zero(kWordBits);
constexpr size_t kHalfBytes = kHalfBits / kByteBits;

// Parts of a byte.
constexpr uint8_t kThreeBits = 0b111;  // of a register
constexpr uint8_t kFourBits = 0b1111;  // of a condition
// Where the second field begins, and the third.
constexpr uint32_t kMiddle = 3;  // of ModRM, SIB and an opcode
constexpr uint32_t kTop = 6;     // of ModRM and SIB

enum class Prefix : uint8_t {
  kCs = 0x2e,
  kDs = 0x3e,
  kFs = 0x64,
  kOperandSize = 0x66,
  kAddressSize = 0x67,
  kLock = 0xf0,
  kRepeat = 0xf3,
};
// The high half of a REX prefix; the low one has its four bits.
constexpr uint8_t kRex = 0x40;
constexpr uint8_t kRexW = 0b1000;  // operands of 8 bytes
constexpr uint8_t kRexR = 0b0100;  // for the middle field of ModRM
constexpr uint8_t kRexX = 0b0010;
constexpr uint8_t kRexB = 0b0001;
// Without one, the number of the first register of a byte that is the second
// byte of another.
constexpr uint8_t kSecondBytes = 4;
// What a bit of REX adds to the number of a register.
constexpr uint8_t kNewRegisters = 8;

// The first byte of an opcode of two.
constexpr uint8_t kTwoBytes = 0x0f;

enum class Opcode : uint8_t {
  kMoveSigned = 0x63,
  kByteArithmeticWithByte = 0x80,
  kArithmeticWithNumber = 0x81,
  kArithmeticWithByte = 0x83,
  kTest = 0x85,
  kExchange = 0x87,
  kStore = 0x89,
  kLoad = 0x8b,
  kLea = 0x8d,
  kNop = 0x90,
  kExtendRax = 0x98,
  kShift = 0xc1,
  kRet = 0xc3,
  kStoreNumber = 0xc7,
  kLeave = 0xc9,
  kX87 = 0xd9,
  kCall = 0xe8,
  kJump = 0xe9,
  kShortJump = 0xeb,
  kTestByte = 0xf6,
  kTestWithNumber = 0xf7,
  kGroup5 = 0xff,
};
// The first of eight opcodes, whose low three bits are a register or a
// condition.
enum class FirstOfEight : uint8_t {
  kPush = 0x50,
  kPop = 0x58,
  kJumpIf = 0x70,
  kJumpIfToo = 0x78,
  kSetNumber = 0xb8,
};
// Below this, an opcode is an Operation and, in the low three bits, a form.
constexpr uint8_t kAfterArithmetic = 0x40;
constexpr uint8_t kByteToOperand = 0b000;
constexpr uint8_t kToOperand = 0b001;
constexpr uint8_t kToRegister = 0b011;   // the operand is read
constexpr uint8_t kNumberToRax = 0b101;  // the other is a number

// The second byte after kTwoBytes. Of the last three, the first of 16, whose
// low four bits are a condition.
constexpr uint8_t kSyscall = 0x05;          // SYSCALL
constexpr uint8_t kLongNop = 0x1f;          // NOP with a ModRM
constexpr uint8_t kControl = 0xae;          // LDMXCSR and STMXCSR
constexpr uint8_t kEndbr = 0x1e;            // ENDBR64
constexpr uint8_t kEndbr64 = 0xfa;          // the third byte
constexpr uint8_t kBitInRegister = 0xa3;    // and, in the bits 3 and 4, which:
constexpr uint8_t kWhichOfBit = 0b1'1000;   // those two
constexpr uint8_t kBitOfNumber = 0xba;      // which, ModRM says
constexpr uint8_t kCompareExchange = 0xb1;  // CMPXCHG
constexpr uint8_t kExchangeAdd = 0xc1;      // XADD
constexpr uint8_t kMoveIf = 0x40;           // CMOVcc
constexpr uint8_t kLongJumpIf = 0x80;       // Jcc
constexpr uint8_t kSetIf = 0x90;            // SETcc

// What is done to a bit, by the bits 3 to 5 of the opcode, or the middle field
// of ModRM.
enum class BitOperation : uint8_t {
  kTest = 4,   // BT
  kSet = 5,    // BTS
  kReset = 6,  // BTR
};

// The same of an opcode of arithmetic.
enum class Operation : uint8_t {
  kAdd = 0,
  kOr = 1,
  kAddWithCarry = 2,
  kSubtractWithCarry = 3,
  kAnd = 4,
  kSubtract = 5,
  kXor = 6,
  kCompare = 7,
};
// The same field of a kShift, a kX87, a kControl and a kGroup5.
constexpr uint8_t kLeft = 0;
constexpr uint8_t kRight = 1;
constexpr uint8_t kShiftLeft = 4;         // SHL
constexpr uint8_t kLoadEnvironment = 4;   // FLDENV
constexpr uint8_t kStoreEnvironment = 6;  // FNSTENV
constexpr uint8_t kLoadMxcsr = 2;         // LDMXCSR
constexpr uint8_t kStoreMxcsr = 3;        // STMXCSR
constexpr uint8_t kIncrement = 0;
constexpr uint8_t kDecrement = 1;
constexpr uint8_t kCallOperand = 2;
constexpr uint8_t kJumpToOperand = 4;  // of a kGroup5

// The high three of the four bits of a condition: the lowest negates it.
enum class Condition : uint8_t {
  kOverflow = 0,
  kBelow = 1,
  kEqual = 2,
  kBelowOrEqual = 3,
  kSign = 4,
  kParity = 5,
  kLess = 6,
  kLessOrEqual = 7,
};

// ModRM's first field: what follows it.
enum class Mode : uint8_t {
  kNothing = 0b00,
  kByte = 0b01,
  kNumber = 0b10,
  kRegister = 0b11,
};
// Numbers of registers that mean something else there: a SIB byte follows, no
// register, and no index.
constexpr uint8_t kSib = 0b100;
constexpr uint8_t kNoRegister = 0b101;  // in ModRM or SIB
constexpr uint8_t kNoIndex = 0b100;     // in SIB

// The bytes of a number in an instruction.
constexpr uint64_t kNumberBytes = sizeof(uint32_t);

// The bits of x87's control word that mask its exceptions, which FNSTENV sets
// once it has stored it (volume 5).
constexpr uint32_t kX87Masks = 0b11'1111;
// The bits of these that are ones whatever FLDENV loads.
constexpr uint32_t kX87Ones = 0xffff'0000;
// The bytes of an instruction, one after another.
class Reader {
 public:
  Reader(const Program &program, uint64_t rip) {
    for (const Code &code : program.code) {
      uint64_t at = rip - program.base - code.offset;
      if (at < code.bytes.size()) rest_ = code.bytes.subspan(at);
    }
  }

  // Whether every byte that was asked for was there.
  bool valid() const { return valid_; }
  uint64_t taken() const { return taken_; }
  bool empty() const { return rest_.empty(); }

  uint8_t Peek() const { return rest_.empty() ? 0 : rest_.front(); }
  uint8_t Byte() {
    if (rest_.empty()) {
      valid_ = false;
      return 0;
    }
    uint8_t byte = rest_.front();
    rest_ = rest_.subspan(1);
    ++taken_;
    return byte;
  }
  // A number of one or of four bytes, with its sign.
  uint64_t Signed8() {
    return static_cast<uint64_t>(int64_t{static_cast<int8_t>(Byte())});
  }
  uint64_t Signed32() {
    uint32_t number = 0;
    for (uint32_t i = 0; i < sizeof(number); ++i) {
      number |= uint32_t{Byte()} << (i * kByteBits);
    }
    return static_cast<uint64_t>(int64_t{static_cast<int32_t>(number)});
  }

 private:
  std::span<const uint8_t> rest_;
  uint64_t taken_ = 0;
  bool valid_ = true;
};

// How wide the operands are: a half is the low four bytes of a word.
enum class Width : uint8_t { kByte, kHalf, kWord };

uint32_t BitsOf(Width width) {
  if (width == Width::kByte) return kByteBits;
  return width == Width::kWord ? kWordBits : kHalfBits;
}

uint64_t Low(uint64_t value, Width width) {
  if (width == Width::kByte) return uint64_t{static_cast<uint8_t>(value)};
  return width == Width::kWord ? value : uint64_t{static_cast<uint32_t>(value)};
}

bool SignOf(uint64_t value, Width width) {
  return (value >> (BitsOf(width) - 1) & 1) != 0;
}

// The low half of `value`, with its sign, as a word.
uint64_t Extended(uint64_t value) {
  return static_cast<uint64_t>(int64_t{static_cast<int32_t>(value)});
}

// What a ModRM byte names: a register, or memory.
struct Operand {
  bool in_memory = false;
  // The number of the register, or the address.
  uint64_t place = 0;
};

// The prefixes that are here.
struct Prefixes {
  bool fs = false;
  bool operand_size = false;
  bool repeat = false;
  bool address_size = false;
  bool lock = false;
  uint8_t rex = 0;

  Width width() const {
    return (rex & kRexW) != 0 ? Width::kWord : Width::kHalf;
  }
  // The high bit of the numbers of the registers in ModRM's reg and rm fields.
  uint8_t reg() const { return (rex & kRexR) != 0 ? kNewRegisters : 0; }
  uint8_t index() const { return (rex & kRexX) != 0 ? kNewRegisters : 0; }
  uint8_t rm() const { return (rex & kRexB) != 0 ? kNewRegisters : 0; }
};

// One instruction. A step that fails sets the outcome, and what follows it does
// no harm, as nobody uses the state then.
class Instruction {
 public:
  Instruction(const Program &program ABSL_ATTRIBUTE_LIFETIME_BOUND,
              std::span<const Region> memory ABSL_ATTRIBUTE_LIFETIME_BOUND,
              Cpu &cpu ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : program_(program),
        memory_(memory),
        cpu_(cpu),
        reader_(program, cpu.rip) {}

  Outcome Run() {
    if (reader_.empty()) return Outcome::kLeft;
    cpu_.constant = 0;
    ReadPrefixes();
    uint8_t opcode = reader_.Byte();
    // The linker fills a call up with it, where it does nothing.
    if (prefixes_.address_size &&
        static_cast<Opcode>(opcode) != Opcode::kCall) {
      return Outcome::kUnknownInstruction;
    }
    if (opcode == kTwoBytes) {
      TwoBytes(reader_.Byte());
    } else {
      OneByte(opcode);
    }
    // The CPU refuses it where nothing in memory is changed, and so is all else
    // here that does not know of it.
    bool takes_lock = may_lock_ && operand_.in_memory;
    if (!reader_.valid() || (prefixes_.lock && !takes_lock)) {
      return Outcome::kUnknownInstruction;
    }
    if (!jumped_) cpu_.rip = Next();
    return outcome_;
  }

 private:
  void Fail(Outcome outcome) {
    if (outcome_ == Outcome::kDone) outcome_ = outcome;
  }
  void Unknown() { Fail(Outcome::kUnknownInstruction); }

  // Whether `byte` is a prefix other than REX.
  bool ReadPrefix(uint8_t byte) {
    switch (static_cast<Prefix>(byte)) {
      case Prefix::kCs:
      case Prefix::kDs:  // They do nothing.
        return true;
      case Prefix::kFs:
        prefixes_.fs = true;
        return true;
      case Prefix::kOperandSize:
        prefixes_.operand_size = true;
        return true;
      case Prefix::kAddressSize:
        prefixes_.address_size = true;
        return true;
      case Prefix::kLock:
        prefixes_.lock = true;
        return true;
      case Prefix::kRepeat:
        prefixes_.repeat = true;
        return true;
    }
    return false;
  }
  void ReadPrefixes() {
    while (ReadPrefix(reader_.Peek())) reader_.Byte();
    if ((reader_.Peek() & ~kFourBits) == kRex) prefixes_.rex = reader_.Byte();
  }

  // The address of what follows the instruction, whose last `more` bytes are
  // not read yet.
  uint64_t Next(uint64_t more = 0) const {
    return cpu_.rip + reader_.taken() + more;
  }

  // Reads ModRM, and what belongs to it. `immediate` is how many bytes of the
  // instruction come after that.
  void ReadModRm(uint64_t immediate = 0) {
    uint8_t byte = reader_.Byte();
    auto mode = static_cast<Mode>(byte >> kTop);
    uint8_t rm = byte & kThreeBits;
    field_ = byte >> kMiddle & kThreeBits;
    if (mode == Mode::kRegister) {
      operand_ = {.place = uint64_t{rm} | prefixes_.rm()};
      return;
    }
    bool from_rip = rm == kNoRegister && mode == Mode::kNothing;
    uint8_t base = rm;
    uint64_t index = 0;
    if (rm == kSib) {
      uint8_t sib = reader_.Byte();
      base = sib & kThreeBits;
      uint8_t number = (sib >> kMiddle & kThreeBits) | prefixes_.index();
      if (number != kNoIndex) {
        index = cpu_.registers.at(number) << (sib >> kTop);
      }
    }
    uint64_t address = 0;
    if (base == kNoRegister && mode == Mode::kNothing) {
      address = reader_.Signed32();
      if (from_rip) address += Next(immediate);
    } else {
      address = cpu_.registers.at(base | prefixes_.rm());
      if (mode == Mode::kByte) address += reader_.Signed8();
      if (mode == Mode::kNumber) address += reader_.Signed32();
    }
    operand_ = {.in_memory = true, .place = address + index};
  }

  uint64_t &Reg() { return cpu_.registers.at(field_ | prefixes_.reg()); }

  // The word of memory that has `address`, or null.
  uint64_t *absl_nullable WordAt(uint64_t address, Width width) {
    for (const Region &region : memory_) {
      uint64_t offset = address - region.base;
      if (offset / kWordBytes >= region.words.size()) continue;
      uint64_t within = offset % kWordBytes;
      if (within % (BitsOf(width) / kByteBits) != 0) break;
      shift_ = static_cast<uint32_t>(within) * kByteBits;
      return &region.words[offset / kWordBytes];
    }
    return nullptr;
  }

  // What the program itself has at `address`, such as a table of jumps.
  uint64_t Constant(uint64_t address, Width width) {
    Reader reader(program_, address);
    uint64_t value = reader.Signed32();
    if (width != Width::kHalf || !reader.valid()) Fail(Outcome::kNoSuchMemory);
    cpu_.constant = address;
    return Low(value, width);
  }

  uint64_t Load(uint64_t address, Width width) {
    const uint64_t *word = WordAt(address, width);
    if (word == nullptr) return Constant(address, width);
    return Low(shift_ == 0 ? *word : *word >> shift_, width);
  }

  void Store(uint64_t address, uint64_t value, Width width) {
    uint64_t *word = WordAt(address, width);
    if (word == nullptr) {
      Fail(Outcome::kNoSuchMemory);
    } else if (width == Width::kWord) {
      *word = value;
    } else if (width == Width::kByte) {
      *word = (*word & ~(Low(~uint64_t{0}, width) << shift_)) |
              Low(value, width) << shift_;
    } else if (shift_ != 0) {
      *word = Low(*word, width) | value << kHalfBits;
    } else {
      *word = *word >> kHalfBits << kHalfBits | Low(value, width);
    }
  }

  uint64_t EffectiveAddress() const {
    return operand_.place + (prefixes_.fs ? cpu_.fs_base : 0);
  }
  uint64_t Get(Width width) {
    if (operand_.in_memory) return Load(EffectiveAddress(), width);
    return Low(cpu_.registers.at(operand_.place), width);
  }
  // A half that goes to a register clears the other half. A byte would leave
  // the rest, and of some numbers be the second byte of another register.
  void Set(uint64_t value, Width width) {
    if (operand_.in_memory) {
      Store(EffectiveAddress(), value, width);
    } else if (width == Width::kByte) {
      Unknown();
    } else {
      cpu_.registers.at(operand_.place) = Low(value, width);
    }
  }

  void Push(uint64_t value) {
    cpu_.At(Register::kRsp) -= kWordBytes;
    Store(cpu_.At(Register::kRsp), value, Width::kWord);
  }
  uint64_t Pop() {
    uint64_t value = Load(cpu_.At(Register::kRsp), Width::kWord);
    cpu_.At(Register::kRsp) += kWordBytes;
    return value;
  }

  uint64_t Add(uint64_t a, uint64_t b, Width width) {
    uint64_t sum = Low(a + b, width);
    SetFlags(sum, width, sum < Low(a, width),
             SignOf((a ^ sum) & (b ^ sum), width));
    return sum;
  }
  uint64_t Subtract(uint64_t a, uint64_t b, Width width) {
    uint64_t difference = Low(a - b, width);
    SetFlags(difference, width, Low(a, width) < Low(b, width),
             SignOf((a ^ b) & (a ^ difference), width));
    return difference;
  }
  uint64_t Logic(uint64_t value, Width width) {
    uint64_t low = Low(value, width);
    SetFlags(low, width, /*carry=*/false, /*overflow=*/false);
    return low;
  }
  void SetFlags(uint64_t result, Width width, bool carry, bool overflow) {
    cpu_.flags = {.carry_known = true,
                  .others_known = true,
                  .carry = carry,
                  .zero = result == 0,
                  .sign = SignOf(result, width),
                  .overflow = overflow};
  }

  // Whether the condition of a Jcc or a CMOVcc holds: the low four bits of its
  // `opcode`.
  bool Holds(uint8_t opcode) {
    const Flags &flags = cpu_.flags;
    auto condition = static_cast<Condition>(opcode >> 1 & kThreeBits);
    bool reads_carry =
        condition == Condition::kBelow || condition == Condition::kBelowOrEqual;
    bool known = (flags.carry_known || !reads_carry) &&
                 (flags.others_known || condition == Condition::kBelow);
    if (!known) Fail(Outcome::kUnknownFlags);
    bool holds = false;
    switch (condition) {
      case Condition::kOverflow:
        holds = flags.overflow;
        break;
      case Condition::kBelow:
        holds = flags.carry;
        break;
      case Condition::kEqual:
        holds = flags.zero;
        break;
      case Condition::kBelowOrEqual:
        holds = flags.carry || flags.zero;
        break;
      case Condition::kSign:
        holds = flags.sign;
        break;
      case Condition::kLess:
        holds = flags.sign != flags.overflow;
        break;
      case Condition::kLessOrEqual:
        holds = flags.zero || flags.sign != flags.overflow;
        break;
      case Condition::kParity:
        Unknown();
        break;
    }
    return holds != ((opcode & 1) != 0);
  }

  void Arithmetic(Operation operation, uint64_t a, uint64_t b, bool to_operand,
                  Width width) {
    uint64_t result = 0;
    switch (operation) {
      case Operation::kAdd:
        result = Add(a, b, width);
        break;
      case Operation::kOr:
        result = Logic(a | b, width);
        break;
      case Operation::kAnd:
        result = Logic(a & b, width);
        break;
      case Operation::kSubtract:
      case Operation::kCompare:
        result = Subtract(a, b, width);
        break;
      case Operation::kXor:
        result = Logic(a ^ b, width);
        break;
      case Operation::kAddWithCarry:
      case Operation::kSubtractWithCarry:
        Unknown();
        break;
    }
    if (operation == Operation::kCompare) return;
    if (to_operand) {
      may_lock_ = true;
      Set(result, width);
    } else {
      Reg() = result;
    }
  }
  static Operation OperationOf(uint8_t opcode) {
    return static_cast<Operation>(opcode >> kMiddle);
  }
  void ArithmeticWithRegister(uint8_t opcode) {
    ReadModRm();
    Width width = prefixes_.width();
    uint64_t operand = Get(width);
    uint64_t reg = Low(Reg(), width);
    Operation operation = OperationOf(opcode);
    if ((opcode & kThreeBits) == kToOperand) {
      Arithmetic(operation, operand, reg, /*to_operand=*/true, width);
    } else {
      Arithmetic(operation, reg, operand, /*to_operand=*/false, width);
    }
  }
  void ByteArithmeticWithRegister(uint8_t opcode) {
    ReadModRm();
    // Without a REX prefix, some numbers are the second byte of a register.
    if (prefixes_.rex == 0 && field_ >= kSecondBytes) Unknown();
    Arithmetic(OperationOf(opcode), Get(Width::kByte), Low(Reg(), Width::kByte),
               /*to_operand=*/true, Width::kByte);
  }
  void ArithmeticWithRax(uint8_t opcode) {
    operand_ = {};
    uint64_t number = reader_.Signed32();
    Arithmetic(OperationOf(opcode), Get(prefixes_.width()), number,
               /*to_operand=*/true, prefixes_.width());
  }
  void ArithmeticWithNumber(bool is_byte, Width width) {
    ReadModRm(is_byte ? 1 : kNumberBytes);
    uint64_t operand = Get(width);
    uint64_t number = is_byte ? reader_.Signed8() : reader_.Signed32();
    Arithmetic(static_cast<Operation>(field_), operand, number,
               /*to_operand=*/true, width);
  }
  // INC and DEC, which leave the carry as it was.
  void Count(Width width) {
    Flags before = cpu_.flags;
    Arithmetic(field_ == kIncrement ? Operation::kAdd : Operation::kSubtract,
               Get(width), 1, /*to_operand=*/true, width);
    cpu_.flags.carry_known = before.carry_known;
    cpu_.flags.carry = before.carry;
  }

  void Exchange() {
    ReadModRm();
    may_lock_ = true;
    Width width = prefixes_.width();
    uint64_t operand = Get(width);
    uint64_t reg = Reg();
    Reg() = operand;
    Set(reg, width);
  }
  void ExchangeAdd() {
    ReadModRm();
    Width width = prefixes_.width();
    uint64_t operand = Get(width);
    uint64_t reg = Low(Reg(), width);
    Reg() = operand;
    Arithmetic(Operation::kAdd, operand, reg, /*to_operand=*/true, width);
  }
  // Whether it is equal or not, the CPU writes to the operand. Of a register
  // that would clear a half.
  void CompareExchange() {
    ReadModRm();
    if (!operand_.in_memory) Unknown();
    may_lock_ = true;
    Width width = prefixes_.width();
    uint64_t operand = Get(width);
    uint64_t &rax = cpu_.At(Register::kRax);
    bool is_equal = Subtract(Low(rax, width), operand, width) == 0;
    Set(is_equal ? Reg() : operand, width);
    rax = is_equal ? rax : operand;
  }

  void Shift() {
    ReadModRm(1);
    uint32_t count = reader_.Byte();
    Width width = prefixes_.width();
    bool rotates = field_ == kLeft || field_ == kRight;
    if (count == 0 || count >= BitsOf(width) ||
        (rotates ? width != Width::kWord : field_ != kShiftLeft)) {
      Unknown();
      return;
    }
    uint64_t value = Get(width);
    if (rotates) {
      uint32_t left = field_ == kLeft ? count : kWordBits - count;
      Set(value << left | value >> (kWordBits - left), width);
    } else {
      Set(value << count, width);
    }
    cpu_.flags = {};
  }

  void Lea() {
    ReadModRm();
    if (!operand_.in_memory) Unknown();
    Reg() = Low(operand_.place, prefixes_.width());
  }
  void StoreNumber() {
    ReadModRm(kNumberBytes);
    if (field_ != 0) Unknown();
    Set(reader_.Signed32(), prefixes_.width());
  }
  void TestWithNumber() {
    ReadModRm(kNumberBytes);
    if (field_ != 0) Unknown();
    uint64_t operand = Get(prefixes_.width());
    Logic(operand & reader_.Signed32(), prefixes_.width());
  }
  void TestByte() {
    ReadModRm(1);
    // Without a REX prefix, some numbers are the second byte of a register.
    if (field_ != 0 || !operand_.in_memory) Unknown();
    uint64_t operand = Get(Width::kByte);
    Logic(operand & reader_.Byte(), Width::kByte);
  }
  // The sign of a half goes into a word. Neither has a use without REX.W.
  void MoveSigned() {
    ReadModRm();
    if (prefixes_.width() != Width::kWord) Unknown();
    Reg() = Extended(Get(Width::kHalf));
  }
  void ExtendRax() {
    if (prefixes_.width() != Width::kWord) Unknown();
    uint64_t &rax = cpu_.At(Register::kRax);
    rax = Extended(rax);
  }

  // FLDENV has no fault here for an exception that waits and is not masked.
  void X87() {
    ReadModRm();
    if (!operand_.in_memory ||
        (field_ != kLoadEnvironment && field_ != kStoreEnvironment)) {
      Unknown();
      return;
    }
    uint64_t address = EffectiveAddress();
    for (size_t i = 0; i < cpu_.x87.size(); ++i) {
      uint32_t &half = cpu_.x87.at(i);
      if (field_ == kLoadEnvironment) {
        auto loaded = static_cast<uint32_t>(Load(address, Width::kHalf));
        if (i < kX87Kept) half = loaded | kX87Ones;
      } else {
        Store(address, half, Width::kHalf);
      }
      address += kHalfBytes;
    }
    if (field_ == kStoreEnvironment) cpu_.x87.front() |= kX87Masks;
  }
  void Control() {
    ReadModRm();
    if (!operand_.in_memory ||
        (field_ != kLoadMxcsr && field_ != kStoreMxcsr)) {
      Unknown();
    } else if (field_ == kStoreMxcsr) {
      Set(cpu_.mxcsr, Width::kHalf);
    } else {
      cpu_.mxcsr = static_cast<uint32_t>(Get(Width::kHalf));
      if (cpu_.mxcsr > kMxcsrBits) Unknown();
    }
  }

  // rt_sigprocmask(SIG_BLOCK, nullptr, old), which only asks, and
  // rt_sigprocmask(SIG_SETMASK, new, nullptr).
  void SignalMask() {
    uint64_t how = cpu_.At(Register::kRdi);
    uint64_t new_mask = cpu_.At(Register::kRsi);
    uint64_t old_mask = cpu_.At(Register::kRdx);
    if (how == SIG_BLOCK && new_mask == 0) {
      Store(old_mask, cpu_.signal_mask, Width::kWord);
    } else if (how == SIG_SETMASK && old_mask == 0) {
      cpu_.signal_mask = Load(new_mask, Width::kWord) & ~kNeverBlocked;
    } else {
      Unknown();
    }
  }
  void Syscall() {
    if (cpu_.At(Register::kRax) != SYS_rt_sigprocmask ||
        cpu_.At(Register::kR10) != sizeof(cpu_.signal_mask)) {
      Unknown();
      return;
    }
    SignalMask();
    cpu_.At(Register::kRax) = 0;
    cpu_.At(Register::kRcx) = Next();
    cpu_.At(Register::kR11) = cpu_.after_syscall;
  }

  void Leave() {
    cpu_.At(Register::kRsp) = cpu_.At(Register::kRbp);
    cpu_.At(Register::kRbp) = Pop();
  }

  void Jump(uint64_t target) {
    cpu_.rip = target;
    jumped_ = true;
  }
  // To `distance` after this instruction, which has been read.
  void JumpBy(uint64_t distance) { Jump(Next() + distance); }
  void JumpByIf(uint64_t distance, uint8_t opcode) {
    JumpBy(Holds(opcode) ? distance : 0);
  }
  void Call() {
    uint64_t distance = reader_.Signed32();
    Push(Next());
    JumpBy(distance);
  }
  void Group5() {
    ReadModRm();
    if (field_ == kIncrement || field_ == kDecrement) {
      Count(prefixes_.width());
    } else {
      CallOrJump();
    }
  }
  void CallOrJump() {
    uint64_t target = Get(Width::kWord);
    if (field_ != kCallOperand && field_ != kJumpToOperand) Unknown();
    if (field_ == kCallOperand) Push(Next());
    Jump(target);
  }

  void OneByte(uint8_t opcode) {
    // Two bytes wide, or a repeated string: not here, but for a NOP.
    bool nop = static_cast<Opcode>(opcode) == Opcode::kNop;
    if (prefixes_.repeat || (prefixes_.operand_size && !nop)) {
      Unknown();
      return;
    }
    uint8_t form = opcode & kThreeBits;
    if (opcode < kAfterArithmetic &&
        (form == kToOperand || form == kToRegister)) {
      ArithmeticWithRegister(opcode);
      return;
    }
    if (opcode < kAfterArithmetic && form == kByteToOperand) {
      ByteArithmeticWithRegister(opcode);
      return;
    }
    if (opcode < kAfterArithmetic && form == kNumberToRax) {
      ArithmeticWithRax(opcode);
      return;
    }
    uint64_t &numbered = cpu_.registers.at(form | prefixes_.rm());
    switch (static_cast<FirstOfEight>(opcode & ~kThreeBits)) {
      case FirstOfEight::kPush:
        Push(numbered);
        return;
      case FirstOfEight::kPop:
        numbered = Pop();
        return;
      case FirstOfEight::kJumpIf:
      case FirstOfEight::kJumpIfToo:
        JumpByIf(reader_.Signed8(), opcode);
        return;
      case FirstOfEight::kSetNumber:
        // With REX.W the number has eight bytes.
        if (prefixes_.width() == Width::kWord) Unknown();
        numbered = Low(reader_.Signed32(), Width::kHalf);
        return;
    }
    Other(static_cast<Opcode>(opcode));
  }

  // The opcodes that are one of a kind.
  void Other(Opcode opcode) {
    Width width = prefixes_.width();
    switch (opcode) {
      case Opcode::kArithmeticWithNumber:
        ArithmeticWithNumber(/*is_byte=*/false, width);
        return;
      case Opcode::kArithmeticWithByte:
        ArithmeticWithNumber(/*is_byte=*/true, width);
        return;
      case Opcode::kByteArithmeticWithByte:
        ArithmeticWithNumber(/*is_byte=*/true, Width::kByte);
        return;
      case Opcode::kExchange:
        Exchange();
        return;
      case Opcode::kTest:
        ReadModRm();
        Logic(Get(width) & Reg(), width);
        return;
      case Opcode::kTestWithNumber:
        TestWithNumber();
        return;
      case Opcode::kStore:
        ReadModRm();
        Set(Reg(), width);
        return;
      case Opcode::kLoad:
        ReadModRm();
        Reg() = Get(width);
        return;
      case Opcode::kStoreNumber:
        StoreNumber();
        return;
      case Opcode::kLea:
        Lea();
        return;
      case Opcode::kNop:
        // With REX.B it is an XCHG.
        if (prefixes_.rex != 0) Unknown();
        return;
      case Opcode::kShift:
        Shift();
        return;
      case Opcode::kMoveSigned:
        MoveSigned();
        return;
      case Opcode::kExtendRax:
        ExtendRax();
        return;
      case Opcode::kX87:
        X87();
        return;
      case Opcode::kTestByte:
        TestByte();
        return;
      case Opcode::kLeave:
        Leave();
        return;
      case Opcode::kRet:
        Jump(Pop());
        return;
      case Opcode::kCall:
        Call();
        return;
      case Opcode::kJump:
        JumpBy(reader_.Signed32());
        return;
      case Opcode::kShortJump:
        JumpBy(reader_.Signed8());
        return;
      case Opcode::kGroup5:
        Group5();
        return;
    }
    Unknown();
  }

  void MoveIf(uint8_t opcode) {
    ReadModRm();
    uint64_t value = Get(prefixes_.width());
    // Where the condition does not hold, a half is cleared all the same.
    Reg() = Holds(opcode) ? value : Low(Reg(), prefixes_.width());
  }

  // To the low byte of a register, which keeps the others.
  void SetIf(uint8_t opcode) {
    ReadModRm();
    // Without a REX prefix, some numbers are the second byte of a register.
    if (operand_.in_memory ||
        (prefixes_.rex == 0 && operand_.place >= kSecondBytes)) {
      Unknown();
      return;
    }
    uint64_t &reg = cpu_.registers.at(operand_.place);
    reg = reg >> kByteBits << kByteBits | uint64_t{Holds(opcode)};
  }

  // A bit of memory is counted from the operand on, also over its end and, as
  // the number has a sign, before it.
  void BitInRegister(uint8_t opcode) {
    ReadModRm();
    if (prefixes_.width() != Width::kWord) Unknown();
    uint64_t bit = Reg();
    if (operand_.in_memory) {
      // Down to the word that has it, also of a number below 0.
      int64_t words = static_cast<int64_t>(bit) >> kWordBitsLog2;
      operand_.place += static_cast<uint64_t>(words) * kWordBytes;
    }
    ChangeBit(static_cast<BitOperation>(opcode >> kMiddle & kThreeBits), bit);
  }
  // Of a number only the low bits count, so it is a bit of the operand.
  void BitOfNumber() {
    ReadModRm(/*immediate=*/1);
    if (prefixes_.width() != Width::kWord) Unknown();
    ChangeBit(static_cast<BitOperation>(field_), reader_.Byte());
  }
  void ChangeBit(BitOperation operation, uint64_t number) {
    uint64_t word = Get(Width::kWord);
    uint64_t bit = uint64_t{1} << (number % kWordBits);
    cpu_.flags = {.carry_known = true, .carry = (word & bit) != 0};
    may_lock_ = operation != BitOperation::kTest;
    switch (operation) {
      case BitOperation::kTest:
        return;
      case BitOperation::kSet:
        Set(word | bit, Width::kWord);
        return;
      case BitOperation::kReset:
        Set(word & ~bit, Width::kWord);
        return;
    }
    Unknown();
  }

  void TwoBytes(uint8_t opcode) {
    if (prefixes_.repeat && opcode == kEndbr && reader_.Byte() == kEndbr64) {
      return;
    }
    if (opcode == kLongNop && !prefixes_.repeat) {
      ReadModRm();
      return;
    }
    if (prefixes_.repeat || prefixes_.operand_size) {
      Unknown();
      return;
    }
    switch (opcode & ~kFourBits) {
      case kMoveIf:
        MoveIf(opcode);
        return;
      case kLongJumpIf:
        JumpByIf(reader_.Signed32(), opcode);
        return;
      case kSetIf:
        SetIf(opcode);
        return;
      default:
        OtherOfTwoBytes(opcode);
    }
  }

  void OtherOfTwoBytes(uint8_t opcode) {
    if (opcode == kSyscall) {
      Syscall();
    } else if (opcode == kControl) {
      Control();
    } else if ((opcode & ~kWhichOfBit) == kBitInRegister) {
      BitInRegister(opcode);
    } else if (opcode == kBitOfNumber) {
      BitOfNumber();
    } else if (opcode == kExchangeAdd) {
      ExchangeAdd();
    } else if (opcode == kCompareExchange) {
      CompareExchange();
    } else {
      Unknown();
    }
  }

  const Program &program_;
  std::span<const Region> memory_;
  Cpu &cpu_;
  Reader reader_;
  Prefixes prefixes_;
  // The middle field of ModRM: a register, or more of the opcode.
  uint8_t field_ = 0;
  Operand operand_;
  // Whether it may have the prefix `lock`, if its operand is in memory.
  bool may_lock_ = false;
  // Where in its word what was asked for begins, in bits.
  uint32_t shift_ = 0;
  // Whether it has set `rip` itself.
  bool jumped_ = false;
  Outcome outcome_ = Outcome::kDone;
};

}  // namespace

Outcome Step(const Program &program, std::span<const Region> memory, Cpu &cpu) {
  return Instruction(program, memory, cpu).Run();
}

}  // namespace bedrock
