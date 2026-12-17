
text = open('logs/ux/hpguide.txt', encoding='utf-8').read()
def page(n):
    a = text.index('===== PAGE %d =====' % n)
    b = text.index('===== PAGE %d =====' % (n + 1))
    return text[a:b]
for n in (76, 77, 78):
    print(page(n)[:2600])
    print('-' * 70)
