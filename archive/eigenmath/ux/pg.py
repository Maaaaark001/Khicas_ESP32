
import re
text = open('logs/ux/hpguide.txt', encoding='utf-8').read()
def page(n):
    a = text.index('===== PAGE %d =====' % n)
    b = text.index('===== PAGE %d =====' % (n + 1))
    return text[a:b]
for n in (89, 90, 91):
    print(page(n)[:3200])
    print('-' * 60)
