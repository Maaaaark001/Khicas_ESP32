p='giac-port/global.h'
s=open(p,encoding='utf-8',errors='replace').read()
old='#if defined FXCG || defined TICE\n  stdostream * logptr(GIAC_CONTEXT);'
new='#if defined FXCG || defined TICE\n  stdostream * logptr(GIAC_CONTEXT);'
assert old in s
# ESP32_PORT also defines TICE-like behaviour but uses my_ostream
s=s.replace('#if defined FXCG || defined TICE\n  stdostream * logptr','#if (defined FXCG || defined TICE) && !defined(ESP32_PORT)\n  stdostream * logptr',1)
open(p,'w',encoding='utf-8',newline='').write(s)

p='giac-port/first.h'
s=open(p,encoding='utf-8',errors='replace').read()
old='''#if defined ESP32_PORT
#define clock() 0'''
new='''#if defined ESP32_PORT
/* newlib declares clock() as a function; a function-like macro of the same name
   breaks <time.h>. ESP32_PORT uses the real clock() from newlib instead. */
#define CLOCK_T clock_t
#define CIN std::cin
#define COUT std::cout
#define CERR std::cerr
#if 0
#define clock() 0'''
assert old in s
s=s.replace(old,new,1)
s=s.replace('''#define CERR std::cerr
#elif defined FXCG || defined TICE''','''#define CERR std::cerr
#endif
#elif defined FXCG || defined TICE''',1)
open(p,'w',encoding='utf-8',newline='').write(s)
print('patched')