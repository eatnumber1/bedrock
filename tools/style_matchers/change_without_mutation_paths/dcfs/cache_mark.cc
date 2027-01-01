// Fixture of change_without_mutation.query for a file that writes only what is
// dcfs's own, which the matcher exempts by its path: nothing is reported.
#include <fcntl.h>

namespace bedrock {
int BackingUnlinkat(int dir, const char *path, int flags);
int BackingOpenat(int dir, const char *path, int flags, int mode = 0);
}  // namespace bedrock

namespace dcfs {

int Remake(int dir) {
  bedrock::BackingUnlinkat(dir, "mark", 0);
  return bedrock::BackingOpenat(dir, "mark", O_WRONLY | O_CREAT, 0600);
}

}  // namespace dcfs
