import re,os,shutil
src=open('/tmp/w/plants.py').read(); exec(src[src.index('P=['):src.index('s=open(h)')])
R='/tmp/w/bw/'; S=R+'scratch_pl/'; shutil.rmtree(S,ignore_errors=True); os.makedirs(S)
h=open(R+'bedrock/dirents.h').read(); c=open(R+'bedrock/dirents_proof/proof_only/any_listing.cc').read()
b=R+'bedrock/dirents_proof/proof_only/'
A=['EachIsVisited','NoDotsAreVisited','OnlyDotsAreLeftOut','NoDotsAreNamed','OnlyDotsAreNotNamed']
for t,k in dict(d=A[:1],e=A[1:3],n=A[3:]).items():
    ls=open(b+'any_listing.txt').read().split('\n')
    open(S+t+'.txt','w').write('\n'.join(l for l in ls if not any(x in l for x in A if x not in k)))
o='load("@rules_cc//cc:defs.bzl", "cc_library")\nload("//bedrock/equivalence:equivalence.bzl","property_test","program_text")\npackage(default_testonly=True)\n'
for i,(n,a,z) in enumerate([('none','','')]+P):
    os.makedirs(S+n); assert n=='none' or h.count(a)==1
    open(S+n+'/dirents.h','w').write(h.replace(a,z) if a else h)
    open(S+n+'/any_listing.cc','w').write(c.replace('"bedrock/dirents.h"',f'"scratch_pl/{n}/dirents.h"'))
    o+=f'''cc_library(name="l_{n}",srcs=["{n}/any_listing.cc","{n}/dirents.h"],deps=["//bedrock:dirents","//bedrock:span_of","//bedrock:status","//bedrock:syscalls","@absl//absl/strings","@absl//absl/base:nullability","@absl//absl/status"],features=["-layering_check"])
program_text(name="t_{n}",dep=":l_{n}")
'''
    ts='' if i==0 else 'd' if i<=10 else 'n' if n in('the_first_byte_of_a_name','the_directory_visited') else 'e'
    for t in ts: o+=f'property_test(name="{t}_{n}",program=":t_{n}.ll",spec="{t}.txt")\n'
open(S+'BUILD.bazel','w').write(o)
