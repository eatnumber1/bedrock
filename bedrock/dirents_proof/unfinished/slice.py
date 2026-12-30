import re,sys,subprocess,time
Z=open('/tmp/w/zpath').read().strip()
def cone(f,mode):
    L=open(f).read().split('\n'); defs={}; asserts=[]; pre=[]
    for l in L:
        m=re.match(r'\(define-fun (t\d+) ',l)
        if m: defs[m.group(1)]=re.findall(r'\bt\d+\b',l)[1:]
        elif l.startswith('(assert'): asserts.append(l)
    memo={}
    def leaves(t):
        st=[t];seen=set();out=set()
        while st:
            x=st.pop()
            if x in seen: continue
            seen.add(x)
            if x in defs and defs[x]: st+=defs[x]
            else: out.add(x)
        return out
    al=[(a,set().union(*[leaves(x) for x in set(re.findall(r'\bt\d+\b',a))] or [set()])) for a in asserts]
    V=al[-1][1]
    keep=[a for a,v in al if v and v<=V] if mode==0 else [a for a,v in al if v&V]
    ks=set(keep); ks.add(asserts[-1])
    # drop unneeded defs too
    need=set(); st=[x for a in ks for x in re.findall(r'\bt\d+\b',a)]
    while st:
        x=st.pop()
        if x in need: continue
        need.add(x); st+=defs.get(x,[])
    out=[l for l in L if (l.startswith('(assert') and l in ks) or (not l.startswith('(assert') and not((m:=re.match(r'\((?:define-fun|declare-\w+) (t\d+)',l)) and m.group(1) not in need))]
    return '\n'.join(out),len(asserts),len(ks)
for f in sys.argv[1:]:
    for mode in (0,1):
        s,n,k=cone(f,mode); t=time.time()
        r=subprocess.run([Z,'-in','-T:5'],input=s,capture_output=True,text=True).stdout.strip()[:60]
        print(f[-12:],mode,n,k,len(s),r,round(time.time()-t,2))
