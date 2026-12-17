function
emit_points()
{
	// The curve is emitted as a single <path> instead of one <circle> per
	// sample. Stroke width 4 with round caps and joins reproduces the
	// original "r=2 dot" appearance while producing far less markup
	// (a 300 point plot used to emit 300 <circle> elements).
	//
	// The color is currentColor so the curve follows the text color of the
	// host page and stays visible on dark backgrounds.

	var d, i, n, px, py, x, y, pen;

	n = draw_buf.length;

	d = "";
	pen = 0; // 1 when the pen is currently down on a visible run

	for (i = 0; i < n; i++) {

		x = draw_buf[i].x;
		y = draw_buf[i].y;

		if (!inrange(x, y)) {
			pen = 0; // leave a gap instead of drawing across the break
			continue;
		}

		x += DRAW_LEFT_PAD;
		y = DRAW_HEIGHT - y + DRAW_TOP_PAD;

		if (!pen) {
			// A lone point would draw nothing with a round cap, so give it
			// a zero length segment.
			d += "M " + x + " " + y + " L " + x + " " + y;
			px = x;
			py = y;
			pen = 1;
			continue;
		}

		if (x == px && y == py)
			continue; // skip duplicate samples

		d += " L " + x + " " + y;

		px = x;
		py = y;
	}

	if (d == "")
		return;

	outbuf += "<path d='" + d +
		"' fill='none' stroke='currentColor' stroke-width='4'" +
		" stroke-linecap='round' stroke-linejoin='round'/>\n";
}
