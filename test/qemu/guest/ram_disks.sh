#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# ram_disks.sh: qemu_test's ram_disks. The test's disks are in the guest's
# memory, not files of the host: a loop device over a file of the tmpfs that
# guest/init made (guest/init_ram_disks.h), with the file system that the target
# declares, which mounts and holds a file.

failed=0
check() {
  if [ "$2" = "$3" ]; then
    echo "TEST $1 PASS"
  else
    echo "TEST $1 FAIL (want '$3', got '$2')"
    failed=1
  fi
}

check_disk() {
  number=$(stat -c '%t:%T' "/dev/$1")
  major=$((0x${number%%:*}))
  minor=$((0x${number##*:}))
  file=$(cat "/sys/dev/block/$major:$minor/loop/backing_file")
  check "$1-is-in-memory" "$file" "/ramdisks/$1.img"
  mkdir -p "/mnt/$1"
  mount -t "$2" "/dev/$1" "/mnt/$1"
  check "$1-mounts" "$?" 0
  echo text >"/mnt/$1/file"
  umount "/mnt/$1"
  mount -t "$2" "/dev/$1" "/mnt/$1"
  check "$1-keeps-a-file" "$(cat "/mnt/$1/file")" text
  umount "/mnt/$1"
}

check_disk vdb ext4
check_disk vdc xfs
exit $failed
