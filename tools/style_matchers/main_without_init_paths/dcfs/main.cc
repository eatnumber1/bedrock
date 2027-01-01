// Known-bad input of main_without_init.query: a program that we ship, by the
// name of its file, whose main sets up nothing.
int main() {  // HIT
  return 0;
}
