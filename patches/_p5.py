def rw(p, pairs):
    s=open(p,encoding='utf-8',errors='replace').read()
    for old,new in pairs:
        if new in s:
            continue
        if old not in s:
            print('MISS', p, old[:50]); continue
        s=s.replace(old,new,1)
    open(p,'w',encoding='utf-8',newline='').write(s)

rw('giac-port/global.h',[
 ('#if 0 //ndef GIAC_VECTOR\n    dbgprint_vector(const typename std::vector<T>::const_iterator & b',
  '#if defined(ESP32_PORT) || 0 //ndef GIAC_VECTOR\n    dbgprint_vector(const typename std::vector<T>::const_iterator & b'),
])
rw('giac-port/gen.h',[
 ('  inline stdostream & operator << (stdostream & os,const gen & a){ return os<<a.print(context0); }',
  '#if defined(ESP32_PORT)\n  // stdostream is the CE display type; ESP32 streams through std::ostream\n#else\n  inline stdostream & operator << (stdostream & os,const gen & a){ return os<<a.print(context0); }\n#endif'),
])
rw('giac-port/misc.h',[('void copy_clipboard(const ustl::string & s,bool status);','void copy_clipboard(const std::string & s,bool status);')])
print('patched')