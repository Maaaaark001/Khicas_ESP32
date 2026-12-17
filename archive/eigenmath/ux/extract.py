
import pymupdf, re, sys
doc = pymupdf.open(r"C:\Program Files\HP\HP Prime Virtual Calculator\docs\User_Guide_EN_2018_01_12_1.pdf")
out = []
for i, page in enumerate(doc):
    out.append('\n===== PAGE %d =====\n' % (i + 1))
    out.append(page.get_text())
text = ''.join(out)
open('logs/ux/hpguide.txt', 'w', encoding='utf-8').write(text)
print('pages', len(doc), 'chars', len(text))
# where is history discussed
for m in re.finditer(r'[Hh]istory', text):
    s = text.rfind('===== PAGE', 0, m.start())
    p = text[s:s+20].strip()
    if p.endswith('=====') or True:
        pass
hits = {}
for m in re.finditer(r'[Hh]istory', text):
    s = text.rfind('===== PAGE', 0, m.start())
    pg = text[s+11:text.find('=', s+12)].strip()
    hits[int(pg)] = hits.get(int(pg), 0) + 1
print('pages mentioning history:', sorted(hits.items()))
