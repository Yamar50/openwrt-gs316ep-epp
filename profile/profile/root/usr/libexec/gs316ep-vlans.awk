# Only the identity of the management device and the membership of the five
# ep1rt sets may vary. The caller verifies a digest of every remaining byte.
function deny() { bad=1; exit 1 }
function valid(n) { return length(n)<=15 && n ~ /^[a-zA-Z0-9_][a-zA-Z0-9_.-]*$/ }
function one(path,   v,junk) {
    if ((getline v <path)!=1 || (getline junk <path)!=0) deny()
    close(path)
    return v
}
function idx(n,    i) {
    i=one(net "/" n "/ifindex")
    if (i !~ /^[1-9][0-9]*$/ || length(i)>10 || i+0>2147483647) deny()
    return i
}
BEGIN {
    if (!valid(mgmt) || !net || !dest) deny()
    mid=idx(mgmt)
    FS="|"
}
# First input must be /proc/net/vlan/config, never infer a VID from a name.
FILENAME==ARGV[1] {
    if (FNR<=2) next
    if (NF!=3) deny()
    for (c=1;c<=3;c++) gsub(/^[ \t]+|[ \t]+$/,"",$c)
    if ($1 in parent) deny()
    parent[$1]=$3
    tag[$1]=$2
    next
}
function members(str,   n,a,i,j,id,list,svi,br,si) {
    n=split(str,a,/[ \t]*,[ \t]*/)
    if (n<2 || n>64) deny()
    for (i=1;i<=n;i++) {
        if (a[i] !~ /^"[^"]+"$/) deny()
        svi=substr(a[i],2,length(a[i])-2)
        br=parent[svi]
        if (!valid(svi) || !valid(br) || br==mgmt || svi==mgmt || svi==br) deny()
        if (tag[svi] !~ /^[1-9][0-9]*$/ || tag[svi]+0>4094) deny()
        id=tag[svi]+0
        if (!bridge) {
            bridge=br
            lower=idx(br)
            if (lower==mid || one(net "/" br "/bridge/vlan_filtering")!="1") deny()
        }
        if (br!=bridge) deny()
        if (!sets) {
            if (id in names) deny()
            si=idx(svi)
            if (si==lower || si==mid || si in used) deny()
            if (one(net "/" svi "/iflink")!=lower) deny()
            used[si]=1
            names[id]=svi
            bound[id]=si
        } else if (names[id]!=svi) deny()
        j=i
        while (j>1 && ids[j-1]>id) { ids[j]=ids[j-1]; j-- }
        if (j>1 && ids[j-1]==id) deny()
        ids[j]=id
    }
    list=""
    for (i=1;i<=n;i++) list=list " " ids[i] ":" bound[ids[i]]
    if (++sets==1) vlans=list
    if (vlans!=list) deny()
}
/^[ \t]+[io]ifname \{ "/ {
    line=$0
    while (index(line," }")==0) {
        if (length(line)>4096 || (getline extra)<=0 || extra !~ /^[ \t]+"/) deny()
        sub(/^[ \t]+/,"",extra)
        line=line extra
    }
    start=index(line,"{ ")+2
    stop=index(line," }")
    members(substr(line,start,stop-start))
    print substr(line,1,start-1) "@routed@" substr(line,stop)
    next
}
/^[ \t]+[io]ifname "/ {
    i0=index($0,"\"")
    if (substr($0,i0,length(mgmt)+2)!="\"" mgmt "\"") deny()
    print substr($0,1,i0-1) "@management@" substr($0,i0+length(mgmt)+2)
    mcount++
    next
}
{ print }
END {
    if (bad || (mcount!=5 && mcount!=6) || sets!=5 || vlans=="" || lower==0) exit 1
    print "allow " lower vlans >dest
    close(dest)
}
