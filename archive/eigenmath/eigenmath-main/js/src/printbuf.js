// Colors are emitted as CSS classes so the host page can theme them.
// Any host page that does not define these classes still gets the original
// black/blue/red appearance from the fallback declarations below.

const BLACK = 1;
const BLUE = 2;
const RED = 3;

function
printbuf(s, color)
{
	s = s.replace(/&/g, "&amp;");
	s = s.replace(/</g, "&lt;");
	s = s.replace(/>/g, "&gt;");
	s = s.replace(/\n/g, "<br>");
	s = s.replace(/\r/g, "");

	if (!s.endsWith("<br>"))
		s += "<br>";

	switch (color) {

	case BLACK:
		s = "<span class='eigenmath-output' style='color:currentColor;font-family:courier'>" + s + "</span>";
		break;

	case BLUE:
		s = "<span class='eigenmath-info' style='color:blue;font-family:courier'>" + s + "</span>";
		break;

	case RED:
		s = "<span class='eigenmath-error' style='color:red;font-family:courier'>" + s + "</span>";
		break;
	}

	stdout.innerHTML += s;
}
