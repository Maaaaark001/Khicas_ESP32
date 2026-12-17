
text = open('logs/ux/hpguide.txt', encoding='utf-8').read()
def page(n):
    a = text.index('===== PAGE %d =====' % n)
    b = text.index('===== PAGE %d =====' % (n + 1))
    return text[a:b]
print(page(53)[:2400])
print('=' * 70)
print(page(54)[:1800])
