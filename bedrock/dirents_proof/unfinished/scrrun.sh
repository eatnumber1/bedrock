# copies bw's work (over its base) into the detached tree /tmp/w/sx, a third worktree, and runs scratch_pl there
set -e
cd /tmp/w/bw; [ -d /tmp/w/sx ] || git worktree add --detach /tmp/w/sx HEAD >/dev/null 2>&1
python3 /tmp/w/scr.py; rm -rf /tmp/w/sx/scratch_pl /tmp/w/sx/bedrock; cp -r scratch_pl /tmp/w/sx/; cp -r bedrock /tmp/w/sx/; rm -rf scratch_pl
cd /tmp/w/sx; export BAZELISK_BASE_URL=https://github.com/bazelbuild/bazel/releases/download
~/.cache/dcfs/bazelisk-v1.29.0 test --config=remote --jobs=64 -k --noshow_progress --color=no --curses=no --test_output=errors ${1:-//scratch_pl/...} > /tmp/w/scr.out 2>&1
