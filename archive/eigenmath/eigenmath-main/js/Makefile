eigenmath.js: LICENSE src/*.js
	cat LICENSE src/*.js > eigenmath.js

# NOTE: the file order produced by the shell glob is significant and must be
# preserved. In the C locale, `src/*.js` expands with `bignum.js` sorted AFTER
# `bignum_add.js` (underscore sorts before letters), so the bundle declares
# `bignum_add` before `const BIGM`. That is the shipped layout and it is fine:
# the whole bundle is evaluated before run() is ever called, so BIGM is
# initialised by then.
#
# Do not rebuild this file with a locale-aware sort (for example PowerShell's
# `Get-ChildItem | Sort-Object Name`, or `sort`), which places `bignum.js`
# before `bignum_add.js` and yields a byte-different bundle.
