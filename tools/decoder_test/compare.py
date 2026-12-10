import sys,re
ref={}; mine={}
for l in open(sys.argv[1]):
    k,v=l.rstrip('\n').split('\t'); ref[k.replace('ß','ss')]=v
for l in open(sys.argv[2]):
    if l.startswith('CFG'): continue
    k,v=l.rstrip('\n').split('\t'); mine[k.replace('/heizung/burner/data/','').replace('/','.')]=v
bad=0
for k in sorted(set(ref)|set(mine)):
    a,b=ref.get(k),mine.get(k)
    try:
        if a is not None and b is not None and abs(float(a)-float(b))<1e-9: continue
    except: pass
    if a!=b:
        bad+=1; print("DIFF",k,"js=",repr(a),"c++=",repr(b))
print("keys js=%d c++=%d differences=%d"%(len(ref),len(mine),bad))
