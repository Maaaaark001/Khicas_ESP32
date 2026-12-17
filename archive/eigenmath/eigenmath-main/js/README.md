# Eigenmath for the browser

`eigenmath.js` is a Javascript program for evaluating Eigenmath scripts in a browser.

Scripts are read from `document.getElementById("stdin").value`

Results are written to `document.getElementById("stdout").innerHTML`

For example (click [here](https://georgeweigt.github.io/sinc.html) to try)

```
<!DOCTYPE html>
<html>
<body>

<script src="https://georgeweigt.github.io/eigenmath.js"></script>

<textarea id="stdin" rows="24" cols="80" style="font-family:courier;font-size:1em">
f = sin(x) / x
f
yrange = (-1,1)
draw(f,x)
</textarea>

<button onclick="run()">Run</button><br>

<div id="stdout"></div>

</body>
</html>
```

## 现成的界面：`index.html`

`index.html` 是随引擎一起提供的完整界面，**零依赖**，直接双击用浏览器打开即可
（`file://` 协议下也能正常工作，不需要架设服务器）。

功能：

- 带行号的脚本编辑区，`Ctrl` / `⌘` + `Enter` 运行
- 12 个内置示例脚本，顶栏下拉框一键载入
- 浅色 / 深色 / 跟随系统三种主题，选择会被记住
- 可拖拽的左右分栏；窄屏自动变成上下堆叠
- 结果区渲染公式与函数图像（SVG），错误信息红色高亮
- 状态栏显示运行耗时与结果条数

### URL 参数

| 参数 | 取值 | 说明 |
|---|---|---|
| `theme` | `light` / `dark` / `auto` | 指定初始主题 |
| `example` | 1 – 12 | 载入第几个内置示例 |
| `script` | URL 编码的脚本 | 直接指定脚本，换行用 `\n` |
| `autorun` | `1` | 载入后立即运行 |

```
index.html?theme=dark&example=5&autorun=1
index.html?script=integral(x%5E2%2Cx)&autorun=1
```

## 主题适配

引擎输出的 SVG 使用 `currentColor` 作为文字与线条颜色，因此公式和函数图像会**自动跟随
所在容器的文字颜色**。只要给结果容器设置 `color`，就能同时适配浅色与深色背景：

```css
#stdout          { color: #131a2a; }  /* 浅色背景 */
.dark #stdout    { color: #e8eefc; }  /* 深色背景 */
#stdout svg      { max-width: 100%; height: auto; }
#stdout span     { font-family: ui-monospace, monospace; }
#stdout .eigenmath-error { color: #c92a2a; }
```

引擎还会给输出加上类名，便于自定义样式：

| 类名 | 用途 |
|---|---|
| `eigenmath-output` | 普通结果 |
| `eigenmath-info` | 提示信息 |
| `eigenmath-error` | 错误信息 |

## 构建

`eigenmath.js` 由 `LICENSE` 与 `src/*.js` 按文件名顺序拼接而成：

```
make
```

等价于 `cat LICENSE src/*.js > eigenmath.js`。
