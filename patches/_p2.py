import re
p='giac-port/global.h'
s=open(p,encoding='utf-8',errors='replace').read()
old='#if defined(FXCG) || defined TICE // defined(GIAC_HAS_STO_38) || defined(ConnectivityKit)'
new='#if defined(FXCG) || defined TICE || defined(ESP32_PORT) // defined(GIAC_HAS_STO_38) || defined(ConnectivityKit)'
assert old in s
s=s.replace(old,new)
open(p,'w',encoding='utf-8',newline='').write(s)
print('ok')