# prof.sh ENGINE SPEC SECONDS: runs with a log; lists the slowest questions
D=/tmp/w/z_$2; rm -rf $D; mkdir -p $D
cat > $D/z3log <<X
#!/bin/bash
S=\$(date +%s%N); cat > $D/in.\$\$
$(cat /tmp/w/zpath) "\$@" < $D/in.\$\$ | tee $D/out.\$\$
echo "\$\$ \$(( (\$(date +%s%N)-S)/1000000 )) \$(head -c 7 $D/out.\$\$)" >> $D/log
X
chmod +x $D/z3log; cd /tmp/w/uu; rm -f pr_$2; timeout $3 /tmp/w/$1 $D/z3log ${LL:-/tmp/w/dl.ll} $2 pr_$2 > $D/err 2>&1
echo "$2 exit $? questions $(wc -l < $D/log) ms $(awk '{s+=$2}END{print s}' $D/log)"; cut -c1-300 $D/err | head -3
[ -f pr_$2 ] && grep -v ^assumed pr_$2 | head -20 | cut -c1-600
sort -k2,2nr $D/log | head -${N:-8}
