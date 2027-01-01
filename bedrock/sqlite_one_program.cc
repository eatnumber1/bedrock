// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/sqlite_one_program.h"

#include <fcntl.h>
#include <sqlite3.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/base/thread_annotations.h"
#include "absl/container/fixed_array.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_builder.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/strings/strip.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/not_held.h"
#include "bedrock/span_of.h"
#include "bedrock/sqlite.h"
#include "bedrock/sqlite_files_at.h"
#include "bedrock/sqlite_index_locks.h"
#include "bedrock/sqlite_log_syncs.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"

// SQLite as it is copies the header of the index while another thread writes
// it. The patches bring this file (third_party/sqlite/README.md).
#if !__has_include(<sqlite3_wal_header.h>)
#error "SQLite lacks the patches; fix: third_party/sqlite/README.md of bedrock"
#endif

namespace bedrock::sqlite3 {

namespace {

// Locks the byte of a database's -shm by which SQLite tells who uses it. A file
// that another has stays open here for the next try, at most once: to close any
// descriptor of a file drops all POSIX locks that this process has on it
// (fcntl(2)). SQLite's are such, so a connection that SQLite's own VFS has open
// in this process would lose them.
class ShmLocks {
 public:
  // SQLite's code; `locked` is the file if that is SQLITE_OK, and then has to
  // stay open for as long as the lock is needed. `database` is the database's,
  // whose mode and owner a new file gets, as SQLite does it.
  //
  // The caller's connection shares the lock of the database file, and SQLite
  // removes a -shm only with that lock for itself (sqlite3WalClose). So `path`
  // is the same file until the end of this.
  int Lock(const SqliteFilesAt::Place &path, const struct stat &database,
           std::optional<FileDescriptor> &locked)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_) {
    // For all of it: two that try at once would open the file twice.
    absl::MutexLock lock(mutex_);
    std::optional<FileDescriptor> file = Take(path);
    if (!file.has_value()) {
      absl::StatusOr<FileDescriptor> opened =
          BackingOpenat(path.dir, path.name, O_RDWR | O_CREAT | O_NOFOLLOW,
                        database.st_mode & (S_IRWXU | S_IRWXG | S_IRWXO));
      if (!opened.ok()) {
        LogIfFailed(opened, "the lock of a database's -shm");
        return SQLITE_CANTOPEN;
      }
      file = *std::move(opened);
    }
    // EPERM: only root can give a file away.
    LogIfFailed(OkIfErrno(BackingFchownat(*file, "", database.st_uid,
                                          database.st_gid, AT_EMPTY_PATH),
                          EPERM),
                "the owner of a database's -shm");
    // UNIX_SHM_DMS: behind the eight locks, which begin at byte 120.
    constexpr off_t kUse = 120 + SQLITE_SHM_NLOCK;
    absl::Status done =
        syscalls::fcntl<F_OFD_SETLK>(*file, {.l_type = F_WRLCK,
                                             .l_whence = SEEK_SET,
                                             .l_start = kUse,
                                             .l_len = 1,
                                             .l_pid = 0});
    if (!done.ok()) {
      LogIfFailed(OkIfErrno(done, EAGAIN), "the lock of a database's -shm");
      Keep(*std::move(file));
      // Another has it until it ends. SQLite takes SQLITE_BUSY alone for a
      // lock that is soon free, and tries for ten seconds (walTryBeginRead).
      return SQLITE_BUSY_RECOVERY;
    }
    // Nobody else has a lock there now, so its end may close it.
    locked = std::move(file);
    return SQLITE_OK;
  }

 private:
  // If it cannot be told, that of no file, which is not removed either.
  static struct stat StatOf(const FileDescriptor &file) {
    struct stat unknown = {};
    unknown.st_nlink = 1;
    absl::StatusOr<struct stat> stat = BackingFstat(file);
    LogIfFailed(stat, "which of a database's -shm is the one that is kept");
    return stat.value_or(unknown);
  }

  // The one that `path` is now, if it is kept: a new file may have its name.
  std::optional<FileDescriptor> Take(const SqliteFilesAt::Place &path)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_) {
    absl::StatusOr<struct stat> wanted = BackingFstatat(path.dir, path.name);
    if (!wanted.ok()) {
      LogIfFailed(OkIfErrno(wanted.status(), ENOENT),
                  "whether a database's -shm is the one that is kept");
      return std::nullopt;
    }
    auto found = absl::c_find_if(kept_, [&](const FileDescriptor &file) {
      struct stat here = StatOf(file);
      return std::pair(here.st_dev, here.st_ino) ==
             std::pair(wanted->st_dev, wanted->st_ino);
    });
    if (found == kept_.end()) return std::nullopt;
    FileDescriptor taken = std::move(*found);
    kept_.erase(found);
    return taken;
  }

  void Keep(FileDescriptor file) ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_) {
    // Nobody had those any more that SQLite has removed.
    std::erase_if(kept_, [](const FileDescriptor &kept) {
      return StatOf(kept).st_nlink == 0;
    });
    kept_.push_back(std::move(file));
  }

  absl::Mutex mutex_;
  std::vector<FileDescriptor> kept_ ABSL_GUARDED_BY(mutex_);
};

// Of the process, as the locks are.
ShmLocks &TheShmLocks() {
  static absl::NoDestructor<ShmLocks> locks;
  return *locks;
}

// The index of the log and its syncs, for all connections.
class Index {
 public:
  // `path` is the database's, as SQLite names it.
  explicit Index(std::string path) : path_(std::move(path)) {}
  Index(const Index &) = delete;
  Index &operator=(const Index &) = delete;
  Index(Index &&) = delete;
  Index &operator=(Index &&) = delete;
  ~Index() = default;

  const std::string &path() const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return path_;
  }
  SqliteIndexLocks &locks() ABSL_ATTRIBUTE_LIFETIME_BOUND { return locks_; }

  // What `sync`, a sync of the log, says, unless an earlier one failed.
  int SyncLog(absl::FunctionRef<int()> sync)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!sync_mutex_) {
    // Else one could open the log and sync it between a failure and its note.
    // In WAL mode only a checkpoint's sync can meet a commit's here.
    absl::MutexLock lock(sync_mutex_);
    return log_syncs_.Sync(sync);
  }

  // A connection begins to use it. SQLite's code.
  int Join() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_) {
    absl::MutexLock lock(mutex_);
    if (users_ == 0) {
      int code = KeepOthersOut();
      if (code != SQLITE_OK) return code;
    }
    ++users_;
    return SQLITE_OK;
  }

  // The place of region `region`, or null if it is not there and not to be
  // made. SQLite gives one size for all (WALINDEX_PGSZ in wal.c).
  void volatile *absl_nullable Region(size_t region, size_t size, bool make)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_) {
    absl::MutexLock lock(mutex_);
    if (region >= regions_.size()) {
      if (!make) return nullptr;
      regions_.resize(region + 1);
    }
    std::vector<uint64_t> &words = regions_[region];
    if (words.empty()) words.resize(size / sizeof(uint64_t));
    return words.data();
  }

  // One that has joined ends, and has no lock any more. If it is the last one
  // it may `remove` the file.
  void Leave(bool remove) ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_) {
    absl::MutexLock lock(mutex_);
    if (--users_ > 0) return;
    // Another program may now change the database, so the next one of ours has
    // to begin with an empty index.
    regions_.clear();
    if (remove) {
      std::string file = FilePath();
      SqliteFilesAt::Place place = SqliteFilesAt::PlaceOf(file);
      LogIfFailed(BackingUnlinkat(place.dir, place.name, 0),
                  "a database's -shm stays");
    }
    others_out_.reset();
  }

 private:
  // As SQLite does it for a moment while it empties the file. Its lock of the
  // database file keeps out a program in exclusive mode, which looks at no
  // index.
  int KeepOthersOut() ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_) {
    SqliteFilesAt::Place file = SqliteFilesAt::PlaceOf(path_);
    absl::StatusOr<struct stat> database = BackingFstatat(file.dir, file.name);
    if (!database.ok()) {
      LogIfFailed(database, "the mode of a database's -shm");
      return SQLITE_IOERR_FSTAT;
    }
    std::string index = FilePath();
    return TheShmLocks().Lock(SqliteFilesAt::PlaceOf(index), *database,
                              others_out_);
  }

  std::string FilePath() const { return absl::StrCat(path_, "-shm"); }

  std::string path_;
  SqliteIndexLocks locks_;
  absl::Mutex sync_mutex_;
  SqliteLogSyncs log_syncs_ ABSL_GUARDED_BY(sync_mutex_);
  absl::Mutex mutex_;
  int users_ ABSL_GUARDED_BY(mutex_) = 0;
  // While there are users.
  std::optional<FileDescriptor> others_out_ ABSL_GUARDED_BY(mutex_);
  // Each stays where it is as more are added. SQLite reads and writes it
  // without the mutex.
  std::deque<std::vector<uint64_t>> regions_ ABSL_GUARDED_BY(mutex_);
};

// What a connection's file of the database, and of its log, has behind SQLite's
// own part. The file's methods are this, so that each of them finds it.
struct File : sqlite3_io_methods {
  File(const sqlite3_io_methods &methods,
       Index &index_of_all ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : sqlite3_io_methods(methods), of_unix(&methods), index(&index_of_all) {}

  const sqlite3_io_methods *absl_nonnull of_unix;
  Index *absl_nonnull index;
  // The rest is the database's alone.
  SqliteIndexLocks::Held held;
  bool has_joined = false;
};
// SQLite frees it with its own part.
static_assert(std::is_trivially_destructible_v<File>);

File &Of(sqlite3_file *absl_nonnull file) {
  // Vfs::Open made it, and nothing there is const.
  return *const_cast<File *>(static_cast<const File *>(file->pMethods));
}

int SyncLog(sqlite3_file *absl_nonnull file, int flags) {
  File &own = Of(file);
  return own.index->SyncLog([&] { return own.of_unix->xSync(file, flags); });
}

int Map(sqlite3_file *absl_nonnull file, int region, int size, int extend,
        void volatile *absl_nullable *absl_nonnull out) {
  File &own = Of(file);
  *out = nullptr;
  if (!own.has_joined) {
    int code = own.index->Join();
    if (code != SQLITE_OK) return code;
    own.has_joined = true;
  }
  *out = own.index->Region(static_cast<size_t>(region),
                           static_cast<size_t>(size), extend != 0);
  return SQLITE_OK;
}

int Lock(sqlite3_file *absl_nonnull file, int first, int count, int flags) {
  File &own = Of(file);
  return own.index->locks().Lock(own.held, first, count, flags);
}

void Barrier(sqlite3_file *absl_nonnull file) {
  Of(file).index->locks().Barrier();
}

int Unmap(sqlite3_file *absl_nonnull file, int remove) {
  File &own = Of(file);
  if (!own.has_joined) return SQLITE_OK;
  own.index->locks().UnlockAll(own.held);
  own.has_joined = false;
  own.index->Leave(remove != 0);
  return SQLITE_OK;
}

}  // namespace

// SQLite's own VFS "unix", but for the index of one database.
class OneProgramDatabase::Vfs {
 public:
  Vfs(sqlite3_vfs &unix, std::string path)
      : unix_(unix),
        index_(std::move(path)),
        name_(absl::StrCat("one-program-",
                           absl::Hex(reinterpret_cast<uintptr_t>(this)))),
        vfs_(unix) {
    // Those of its functions that stay make no use of the VFS that they are
    // given.
    vfs_.pNext = nullptr;
    vfs_.zName = name_.c_str();
    vfs_.pAppData = this;
    vfs_.szOsFile = static_cast<int>(OwnPart() + sizeof(File));
    vfs_.xOpen = Open;
  }
  Vfs(const Vfs &) = delete;
  Vfs &operator=(const Vfs &) = delete;
  Vfs(Vfs &&) = delete;
  Vfs &operator=(Vfs &&) = delete;
  ~Vfs() { sqlite3_vfs_unregister(&vfs_); }

  int Register() { return sqlite3_vfs_register(&vfs_, /*makeDflt=*/0); }
  const std::string &name() const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return name_;
  }

 private:
  // Where File begins.
  size_t OwnPart() const {
    size_t size = static_cast<size_t>(unix_.szOsFile);
    return (size + alignof(File) - 1) / alignof(File) * alignof(File);
  }

  static int Open(sqlite3_vfs *absl_nonnull vfs, const char *absl_nullable name,
                  sqlite3_file *absl_nonnull file, int flags,
                  int *absl_nullable out_flags) {
    std::string_view path = absl::NullSafeStringView(name);
    Vfs &self = *static_cast<Vfs *>(vfs->pAppData);
    int code = self.unix_.xOpen(&self.unix_, name, file, flags, out_flags);
    // Another database that is attached has an index and a log of its own.
    bool is_ours =
        (flags & SQLITE_OPEN_MAIN_DB) != 0 && path == self.index_.path();
    bool is_log = (flags & SQLITE_OPEN_WAL) != 0 &&
                  absl::StripSuffix(path, "-wal") == self.index_.path();
    if (code != SQLITE_OK || !(is_ours || is_log)) return code;
    std::span<std::byte> whole =
        SpanOf(reinterpret_cast<std::byte *>(file),
               static_cast<size_t>(self.vfs_.szOsFile));
    File *own = new (whole.subspan(self.OwnPart()).data())
        File(*file->pMethods, self.index_);
    if (is_log) {
      own->xSync = SyncLog;
    } else {
      own->xShmMap = Map;
      own->xShmLock = Lock;
      own->xShmBarrier = Barrier;
      own->xShmUnmap = Unmap;
    }
    file->pMethods = own;
    return SQLITE_OK;
  }

  sqlite3_vfs &unix_;
  Index index_;
  std::string name_;
  sqlite3_vfs vfs_;
};

absl::StatusOr<absl_nonnull std::unique_ptr<OneProgramDatabase>>
OneProgramDatabase::Make(ConnectionFactory factory) {
  if (factory.only_user || factory.only_look || !factory.vfs_name.empty() ||
      (factory.flags & SQLITE_OPEN_URI) != 0) {
    return InvalidArgumentErrorBuilder() << "a database of one program takes "
                                            "neither only_user nor only_look, "
                                            "a VFS or a URI: "
                                         << factory.path;
  }
  // It also starts SQLite, if nothing has.
  sqlite3_vfs *unix = sqlite3_vfs_find("unix");
  if (unix == nullptr) {
    return InternalErrorBuilder() << "SQLite has no VFS \"unix\"";
  }
  absl::FixedArray<char> buffer(static_cast<size_t>(unix->mxPathname) + 1);
  int code =
      unix->xFullPathname(unix, factory.path.c_str(),
                          static_cast<int>(buffer.size()), buffer.data());
  // Or SQLITE_OK_SYMLINK.
  constexpr int kPrimaryCode = 0xff;
  if ((code & kPrimaryCode) != SQLITE_OK) {
    return absl::StatusBuilder(Sqlite3ErrorCodeToStatus(code))
           << "the name of " << factory.path;
  }
  std::string path = buffer.data();
  auto vfs = std::make_unique<Vfs>(*unix, path);
  LogIfFailed(Sqlite3ErrorCodeToStatus(vfs->Register()),
              "Connect finds no VFS for a database of one program");
  factory.path = std::move(path);
  factory.vfs_name = vfs->name();
  return std::unique_ptr<OneProgramDatabase>(
      new OneProgramDatabase(std::move(factory), std::move(vfs)));
}

OneProgramDatabase::OneProgramDatabase(ConnectionFactory factory,
                                       absl_nonnull std::unique_ptr<Vfs> vfs)
    : factory_(std::move(factory)), vfs_(std::move(vfs)) {}

OneProgramDatabase::~OneProgramDatabase() = default;

absl::StatusOr<Connection> OneProgramDatabase::Connect() {
  return factory_.Open();
}

}  // namespace bedrock::sqlite3
