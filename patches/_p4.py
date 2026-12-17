p='giac-port/first.h'
s=open(p,encoding='utf-8',errors='replace').read()
old='#define CLOCK_T clock_t\n#define CIN std::cin'
new='#define CLOCK clock\n#define CLOCK_T clock_t\n#define CIN std::cin'
assert old in s
s=s.replace(old,new,1)
open(p,'w',encoding='utf-8',newline='').write(s)
print('ok')