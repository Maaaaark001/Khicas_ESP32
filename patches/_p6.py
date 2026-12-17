def rw(p, pairs):
    s=open(p,encoding='utf-8',errors='replace').read()
    for old,new in pairs:
        if new in s: continue
        if old not in s: print('MISS',p,old[:50]); continue
        s=s.replace(old,new)
    open(p,'w',encoding='utf-8',newline='').write(s)
rw('giac-port/kgen.cc',[
 ('(((size_t) _VECTptr->begin()) &stack_mask)','(((size_t) &*_VECTptr->begin()) &stack_mask)'),
])
print('patched kgen')