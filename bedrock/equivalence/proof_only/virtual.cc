// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// How clang calls a virtual function, for types_test.cc.
namespace bedrock {
namespace {

class Shape {
 public:
  Shape() = default;
  Shape(const Shape &) = delete;
  Shape &operator=(const Shape &) = delete;
  Shape(Shape &&) = delete;
  Shape &operator=(Shape &&) = delete;
  virtual ~Shape() = default;
  virtual int Sides() const = 0;
  virtual int Area() const = 0;
};

class Square final : public Shape {
 public:
  explicit Square(int side) : side_(side) {}
  int Sides() const override { return kSides; }
  int Area() const override { return side_ * side_; }

 private:
  // source: a square has four sides.
  static constexpr int kSides = 4;
  int side_;
};

// A table of another class, which ends before the number of Area().
class Named {
 public:
  Named() = default;
  Named(const Named &) = delete;
  Named &operator=(const Named &) = delete;
  Named(Named &&) = delete;
  Named &operator=(Named &&) = delete;
  virtual ~Named() = default;
  virtual int Name() const { return 1; }
};

int AreaOf(const Shape &shape) { return shape.Area(); }
int NameOf(const Named &named) { return named.Name(); }

[[gnu::used]] int AreaAndName(int side) {
  Square square(side);
  Named named;
  return AreaOf(square) + NameOf(named);
}

}  // namespace
}  // namespace bedrock
