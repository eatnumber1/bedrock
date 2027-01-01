// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What clang says of the type of each store, for types_test.cc.
typedef void function(void);

struct operations {
  function *run;
  void *data;
};

union either {
  const int *number;
  function *function;
};

// Such a use may be of an object of any type.
typedef const int *of_any __attribute__((may_alias));

void ran(void);
void only_data(void);
void set_members(struct operations *operations);
void run(const struct operations *operations);
void stores_number(const int **at, const int *value);
void stores_function(function **at, function *value);
void stores_void(void **at, void *value);
void stores_by_any_type(of_any *at, const int *value);
void stores_in_union(union either *at, const int *value);
void stores_atomic(const int **at, const int *value);

void ran(void) {}
void only_data(void) {}

// clang has one name for the types of both members.
void set_members(struct operations *operations) {
  operations->run = ran;
  operations->data = (void *)only_data;
}
void run(const struct operations *operations) { operations->run(); }

// No load of the address of a function sees this.
void stores_number(const int **at, const int *value) { *at = value; }

// But one may see these.
void stores_function(function **at, function *value) { *at = value; }
void stores_void(void **at, void *value) { *at = value; }
void stores_by_any_type(of_any *at, const int *value) { *at = value; }
void stores_in_union(union either *at, const int *value) { at->number = value; }
void stores_atomic(const int **at, const int *value) {
  __atomic_store_n(at, value, __ATOMIC_RELAXED);
}
