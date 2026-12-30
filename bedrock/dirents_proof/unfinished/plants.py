import subprocess,shutil,sys
h='/tmp/w/bw/bedrock/dirents.h'
P=[("a_byte_past_the_end","reclen > records.size()","reclen > records.size() + 1"),
("a_byte_of_the_offset_in_the_number","records.subspan(kInoAt)","records.subspan(kInoAt + 1)"),
("a_byte_of_the_length_in_the_offset","records.subspan(kOffAt)","records.subspan(kOffAt + 1)"),
("the_name_for_the_type","records.subspan(kTypeAt)","records.subspan(kTypeAt + 1)"),
("what_follows_the_name","field.substr(0, length)","field.substr(length)"),
("the_name_with_its_padding","field.substr(0, length)","field"),
("the_first_record_alone","records = records.subspan(reclen);","records = {};"),
("a_rest_left_unread","while (!records.empty()) {","while (records.size() > kNameAt) {"),
("another_error","EIO, absl::StrCat(","ENOENT, absl::StrCat("),
("an_error_of_the_kernels","ProducedErrnoToStatus(EIO, \"getdents64: a name","ErrnoToStatus(EIO, \"getdents64: a name"),
("the_parent_visited"," && dirent.name != \"..\"",""),
("a_name_that_begins_with_dots","dirent.name != \"..\"","!dirent.name.starts_with(\"..\")"),
("the_offset_for_the_number","visit(dirent.ino, dirent.name)","visit(static_cast<uint64_t>(dirent.next), dirent.name)"),
("the_directory_visited","dirent.name != \".\" && ",""),
("the_first_byte_of_a_name","{ visit(name); }","{ visit(name.substr(0, 1)); }")]
s=open(h).read()
try:
  for n,a,b in P:
    assert s.count(a)==1,(n,s.count(a))
    open(h,'w').write(s.replace(a,b))
    r=subprocess.run('timeout 100 bash /tmp/w/bb.sh build --config=remote --jobs=64 --remote_download_outputs=toplevel //bedrock/dirents_proof:any_listing_text',shell=True,capture_output=True,text=True)
    print(n,r.stdout.strip()[:300],flush=True)
    if 'exit 0' in r.stdout: shutil.copy('/tmp/w/bw/bazel-bin/bedrock/dirents_proof/any_listing_text.ll',f'/tmp/w/pl_{n}.ll')
finally: open(h,'w').write(s)
